// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Why each asset ships (docs/specs/build-size-tools.md R3, R9, R22): the breadth-first walk from
// project.yaml and the scripts, its tie-breaks, the chains it gives and its cost.

#include <gtest/gtest.h>

#include "cook/BuildReport.h"
#include "cook/Reachability.h"
#include "cook/SceneMemory.h"
#include "support/EditorTestSupport.h"
#include "texture/TextureCookCache.h"
#include "texture/TextureData.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace ReachabilityTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    BuildReportFile shipped(const std::string& path, const std::string& asset, uint64_t bytes) {
        BuildReportFile file;
        file.path = path;
        file.category = BuildReport::categoryOf(path);
        file.bytes = bytes;
        file.asset = asset;
        return file;
    }

}

TEST(ReachabilityTest, ChainsAndRoots) {
    const std::vector<ReachEdge> edges = {
        // listed out of order: the walk sorts by referrer, field, target
        {"materials/wall.material", "textures/wall.png", "material/baseColorTexture", "MaterialTexture", ""},
        {"scenes/level.scene", "materials/wall.material", "entity:7/MeshComponent.submeshes[0].material", "MeshMaterialFile", "Level/Wall"},
        {"project.yaml", "scenes/level.scene", "project/scenes[0]", "SceneList", ""},
        // two referrers of the same texture at the same depth: the first field wins
        {"scenes/level.scene", "textures/shared.png", "entity:9/SpriteComponent.texture", "SceneComponent", "Level/B"},
        {"scenes/level.scene", "textures/shared.png", "entity:8/SpriteComponent.texture", "SceneComponent", "Level/A"},
        {"main.lua", "ui/hud.lua", "text:3", "LuaRequire", ""},
    };
    const auto reached = computeReachability(edges, {"project.yaml", "main.lua", "ui/hud.lua"});
    ASSERT_TRUE(reached.count("textures/wall.png"));
    EXPECT_EQ(reached.at("textures/wall.png").via, "materials/wall.material");
    EXPECT_EQ(reached.at("textures/shared.png").field, "entity:8/SpriteComponent.texture") << "ties broken by field locator";
    EXPECT_EQ(reached.at("textures/shared.png").object, "Level/A");
    EXPECT_EQ(reached.at("ui/hud.lua").kind, "root") << "a shipped script is a root itself";
    EXPECT_EQ(reached.at("project.yaml").kind, "root");
    EXPECT_FALSE(reached.count("textures/orphan.png"));

    BuildReport report;
    report.addFile(shipped("assets/textures/wall.png", "textures/wall.png", 4000));
    report.addFile(shipped("assets/textures/orphan.png", "textures/orphan.png", 9000));
    BuildReportFile map = shipped("assets/je-asset-map.json", "", 10);
    map.origin = "generated";
    report.addFile(map);
    report.reachability = reached;

    const BuildReportReferrers wall = report.referencedBy("assets/textures/wall.png");
    EXPECT_EQ(wall.reason, "reached");
    ASSERT_EQ(wall.chain.size(), 4u);
    EXPECT_EQ(wall.chain[0].asset, "textures/wall.png");
    EXPECT_EQ(wall.chain[0].kind, "MaterialTexture");
    EXPECT_EQ(wall.chain[1].asset, "materials/wall.material");
    EXPECT_EQ(wall.chain[1].object, "Level/Wall");
    EXPECT_EQ(wall.chain[2].asset, "scenes/level.scene");
    EXPECT_EQ(wall.chain[2].field, "project/scenes[0]");
    EXPECT_EQ(wall.chain[3].asset, "project.yaml");
    EXPECT_EQ(wall.chain[3].kind, "root");
    // by its asset path too
    EXPECT_EQ(report.referencedBy("textures/wall.png").chain.size(), 4u);

    const BuildReportReferrers orphan = report.referencedBy("assets/textures/orphan.png");
    EXPECT_EQ(orphan.reason, "unreferenced");
    EXPECT_TRUE(orphan.chain.empty());
    EXPECT_EQ(report.referencedBy("assets/je-asset-map.json").reason, "generated");
    ASSERT_EQ(report.unreferenced().size(), 1u);
    EXPECT_EQ(report.unreferenced()[0]->path, "assets/textures/orphan.png");

    // a cycle ends the chain at the repeat
    BuildReport looped;
    looped.reachability = std::map<std::string, BuildReportReach>{{"a", {"b", "f", "Other", ""}}, {"b", {"a", "f", "Other", ""}}};
    EXPECT_EQ(looped.chainOf("a").size(), 2u);
}

TEST(ReachabilityTest, TenThousandAssetsWithinBudget) {
    // R22: 10,000 assets and 60,000 edges walked in at most 50 ms
    std::vector<ReachEdge> edges;
    edges.reserve(60000);
    char from[64], to[64];
    for (int i = 0; i < 60000; i++) {
        const int a = i % 10000, b = (a * 31 + (i / 10000) * 977 + 7) % 10000;
        std::snprintf(from, sizeof(from), "folder%02d/asset%05d.material", a % 50, a);
        std::snprintf(to, sizeof(to), "folder%02d/asset%05d.material", b % 50, b);
        edges.push_back({from, to, "material/field" + std::to_string(i % 6), "MaterialTexture", ""});
    }
    edges.push_back({"project.yaml", "folder00/asset00000.material", "project/scenes[0]", "SceneList", ""});
    // the best of three runs: a shared builder's load comes and goes
    double ms = 1e9;
    std::map<std::string, BuildReportReach> reached;
    for (int run = 0; run < 3; run++) {
        const auto start = std::chrono::steady_clock::now();
        reached = computeReachability(edges, {"project.yaml"});
        ms = std::min(ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::printf("[ PERF ] reachability of 10000 assets, 60001 edges: %.2f ms (budget 50 ms)\n", ms);
    EXPECT_GT(reached.size(), 9000u);
    if (editor::test::perfSlack() > 0.0) { EXPECT_LE(ms, 50.0 * editor::test::perfSlack()); }
}

constexpr uint64_t MB = 1ull << 20;

// What each scene needs of the target's memory limits: its own references and its child scenes', not the
// next level's, and what the export says from 80%
TEST(SceneMemoryTest, EachSceneAgainstTheTargetsLimits) {
    const std::vector<ReachEdge> edges = {
        {"scenes/town.scene", "materials/wall.material", "", "mesh_material_file", ""},
        {"materials/wall.material", "textures/wall.png", "", "material_texture", ""},
        {"materials/wall.material", "scenes/town.scene", "", "other", ""},      // a loop ends
        {"scenes/town.scene", "scenes/shop.scene", "", "child_scene", ""},
        {"scenes/shop.scene", "textures/shop.png", "", "scene_component", ""},
        {"scenes/town.scene", "scenes/cave.scene", "", "script_property", ""},  // the next level
        {"scenes/cave.scene", "textures/cave.png", "", "scene_component", ""},
        {"scenes/cave.scene", "worlds/deep.terrainworld", "", "scene_component", ""},
        {"scenes/cave.scene", "worlds/small.terrainworld", "", "scene_component", ""},
        {"scenes/cave.scene", "caves/a.voxelvolume", "", "scene_component", ""},
        {"scenes/cave.scene", "caves/b.voxelvolume", "", "scene_component", ""},
    };
    AssetMemory memory;
    // the shop's keeps its size, the others can give most of theirs back
    memory.textures = {{"textures/wall.png", {300 * MB, 1 * MB}}, {"textures/shop.png", {220 * MB, 220 * MB}},
                       {"textures/cave.png", {100 * MB, 1 * MB}}, {"textures/unused.png", {900 * MB, 900 * MB}}};
    memory.worlds = {{"worlds/deep.terrainworld", {30 * MB, 32 * MB}}, {"worlds/small.terrainworld", {40 * MB, 128 * MB}}};
    memory.voxels = {{"caves/a.voxelvolume", 30 * MB}, {"caves/b.voxelvolume", 40 * MB}};
    AssetMemoryLimits limits;
    limits.textures = 512 * MB;
    limits.voxels = 64 * MB;
    const std::vector<std::string> scenes = {"scenes/town.scene", "scenes/shop.scene", "scenes/cave.scene"};
    const std::vector<BuildReportSceneMemory> rows = sceneMemoryRows(edges, scenes, memory, limits);
    std::map<std::string, BuildReportSceneMemory> byKey;
    for (const BuildReportSceneMemory& row : rows) byKey[row.scene + "|" + row.kind] = row;
    ASSERT_EQ(rows.size(), 5u);
    for (size_t i = 1; i < rows.size(); i++)
        EXPECT_GE((double)rows[i - 1].bytes / rows[i - 1].limitBytes, (double)rows[i].bytes / rows[i].limitBytes) << "the nearest its limit first: " << i;

    const BuildReportSceneMemory& town = byKey["scenes/town.scene|textures"];
    EXPECT_EQ(town.bytes, 520 * MB) << "with the child scene's, without the next level's";
    EXPECT_EQ(town.largest, "textures/wall.png");
    const std::string text = sceneMemoryText(town, "Android");
    for (const char* part : {"scenes/town.scene", "520.0 MB", "512.0 MB", "Android", "textures/wall.png"}) EXPECT_NE(text.find(part), std::string::npos) << part << ": " << text;

    EXPECT_NE(text.find("less sharp"), std::string::npos) << text;
    BuildReportSceneMemory pixelArt = town;
    pixelArt.leastBytes = 515 * MB;
    const std::string stays = sceneMemoryText(pixelArt, "Android");
    EXPECT_NE(stays.find("The game goes over the limit"), std::string::npos) << stays;
    EXPECT_EQ(stays.find("less sharp"), std::string::npos) << "they cannot give it back: " << stays;

    EXPECT_EQ(byKey["scenes/shop.scene|textures"].bytes, 220 * MB);
    EXPECT_TRUE(sceneMemoryText(byKey["scenes/shop.scene|textures"], "Android").empty()) << "under 80%";
    const BuildReportSceneMemory& world = byKey["scenes/cave.scene|terrain_world"];
    EXPECT_EQ(world.bytes, 30 * MB) << "the world nearest to its own limit, not the sum";
    EXPECT_EQ(world.limitBytes, 32 * MB);
    EXPECT_EQ(world.largest, "worlds/deep.terrainworld");
    EXPECT_EQ(world.overBytes(), 0u);
    EXPECT_NE(sceneMemoryText(world, "Android").find("Over the limit"), std::string::npos) << "said before it is over";
    EXPECT_EQ(byKey["scenes/cave.scene|voxels"].bytes, 70 * MB) << "the volumes share one limit";

    // one a kind: the scene nearest the limit, and how many others are near or over
    limits.textures = 110 * MB;
    const std::vector<SceneMemoryNotice> notices = sceneMemoryNotices(sceneMemoryRows(edges, scenes, memory, limits), "Android");
    ASSERT_EQ(notices.size(), 3u);
    EXPECT_EQ(notices[0].code, "W-TEXTURE-MEMORY");
    EXPECT_NE(notices[0].text.find("Scene scenes/town.scene"), std::string::npos) << notices[0].text;
    EXPECT_NE(notices[0].text.find("2 other scenes are near or over"), std::string::npos) << notices[0].text;
    EXPECT_EQ(notices[1].code, "") << "30 of 32 MB fit: a note";
    EXPECT_NE(notices[1].text.find("worlds/deep.terrainworld"), std::string::npos) << notices[1].text;
    EXPECT_EQ(notices[1].text.find("other scene"), std::string::npos) << notices[1].text;
    EXPECT_EQ(notices[2].code, "W-VOXEL-EDIT-MEMORY") << "not the code of a volume the game leaves out";

    limits.textures = 0;
    for (const BuildReportSceneMemory& row : sceneMemoryRows(edges, scenes, memory, limits)) EXPECT_NE(row.kind, "textures") << "no limit, no row";
}

// A scene that fits works as it should: a developer's script that stops on a listed warning does not stop on it
TEST(SceneMemoryTest, OnlyASceneOverItsLimitIsAWarning) {
    struct Case {
        uint64_t bytes;     // of 100 MB
        size_t notices;
        bool warns;
    };
    const std::vector<Case> cases = {{79 * MB, 0, false}, {85 * MB, 1, false}, {100 * MB, 1, false}, {105 * MB, 1, true}};
    for (const auto& [kind, code] : {std::pair{"textures", "W-TEXTURE-MEMORY"}, std::pair{"terrain_world", "W-TERRAIN-WORLD-MEMORY"}, std::pair{"voxels", "W-VOXEL-EDIT-MEMORY"}}) {
        for (const Case& c : cases) {
            const BuildReportSceneMemory row{"scenes/a.scene", kind, "a", c.bytes, 100 * MB, 0};
            const std::vector<SceneMemoryNotice> notices = sceneMemoryNotices({row}, "Android");
            ASSERT_EQ(notices.size(), c.notices) << kind << ", " << c.bytes / MB << " MB";
            if (notices.empty()) continue;
            EXPECT_EQ(notices[0].code, c.warns ? code : "") << kind << ", " << c.bytes / MB << " MB";
            EXPECT_EQ(notices[0].text, sceneMemoryText(row, "Android"));
        }
        // the worst is over and the other only near: one warning
        const std::vector<SceneMemoryNotice> both = sceneMemoryNotices({{"scenes/a.scene", kind, "a", 105 * MB, 100 * MB, 0},
                                                                         {"scenes/b.scene", kind, "b", 85 * MB, 100 * MB, 0}}, "Android");
        ASSERT_EQ(both.size(), 1u) << kind;
        EXPECT_EQ(both[0].code, code);
        EXPECT_NE(both[0].text.find("1 other scene is near or over"), std::string::npos) << both[0].text;
    }
}

// As the game's texture pool counts it: only a streamable texture gives levels back, never its last one
TEST(SceneMemoryTest, ATextureTakesWhatThePoolCounts) {
    struct Case {
        const char* name;
        int side, levels;
        uint32_t flags;
        int quality;
        uint64_t bytes, leastBytes;
    };
    // a byte a texel: a full chain of 1024 is 1,398,101 bytes, its first level 1,048,576
    const auto chain = [](int side, int levels) {
        uint64_t bytes = 0;
        for (int level = 0; level < levels; level++) bytes += (uint64_t)std::max(side >> level, 1) * std::max(side >> level, 1);
        return bytes;
    };
    const std::vector<Case> cases = {
        {"streamable", 1024, 11, TEXTURE_FLAG_STREAMABLE, 0, chain(1024, 11), chain(64, 7)},
        {"streamable at Half", 1024, 11, TEXTURE_FLAG_STREAMABLE, 1, chain(512, 10), chain(64, 7)},
        {"Read/Write on, or Streamable off", 1024, 11, TEXTURE_FLAG_CPU_READABLE, 2, chain(1024, 11), chain(1024, 11)},
        {"pixel art, with no mip maps", 1024, 1, 0, 2, chain(1024, 1), chain(1024, 1)},
        {"fewer levels than the quality leaves out", 1024, 2, TEXTURE_FLAG_STREAMABLE, 3, chain(512, 1), chain(512, 1)},
        {"small already", 32, 6, TEXTURE_FLAG_STREAMABLE, 0, chain(32, 6), chain(32, 6)},
    };
    for (const Case& c : cases) {
        TextureCookRecord record;
        record.width = record.height = c.side;
        record.levels = c.levels;
        record.flags = c.flags;
        record.gpuBytes = chain(c.side, c.levels);
        const AssetMemory::Texture memory = textureMemoryOf(record, c.quality);
        EXPECT_NEAR((double)memory.bytes, (double)c.bytes, 1.0) << c.name;
        EXPECT_NEAR((double)memory.leastBytes, (double)c.leastBytes, 1.0) << c.name;
    }
}

}  // namespace ReachabilityTest_cpp
