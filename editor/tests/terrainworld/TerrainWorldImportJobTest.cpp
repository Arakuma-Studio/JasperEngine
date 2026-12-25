// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Import Heightmap on a Terrain World as a job (T4 R32, R41; AC29's undo and cancel): the swap is one
// undo step that puts the files back byte for byte, both ways, and a cancel leaves the world's folder
// and the project's trash as they were.

#include "../terrain/TerrainProjectFixture.h"

#include "command/type/TerrainMapDeltaCmd.h"
#include "support/QueuedEditorHost.h"
#include "component/TerrainWorldComponent.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrain/TerrainOps.h"
#include "terrain/TerrainOpsUndo.h"
#include "terrainworld/TerrainWorldEditor.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "terrainworld/TerrainWorldImport.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

namespace TerrainWorldImportJobTest_cpp {

using namespace terrainprojecttest;
using namespace jasperengine::terraincore;

namespace {

    std::map<std::string, std::string> importFolderFiles(const fs::path& folder) {
        std::map<std::string, std::string> out;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            std::ifstream file(it->path(), std::ios::binary);
            std::ostringstream bytes;
            bytes << file.rdbuf();
            out[FileUtils::pathToGenericUtf8(it->path().lexically_relative(folder))] = bytes.str();
        }
        return out;
    }

    class TerrainWorldImportJobTest : public TerrainProjectFixture {
    protected:
        jasperengine::editor::test::QueuedEditorHost host;
        Entity world = NULL_ENTITY;
        fs::path folder;

        void SetUp() override {
            TerrainProjectFixture::SetUp();
            setEditorHost(&host);
            installTerrainWorldHost(project.get());
            TerrainWorldSettings settings;
            settings.name = "Imported";
            settings.tileQuads = 64;
            settings.maxHeight = 32.0f;
            std::string error;
            world = createTerrainWorld(project.get(), scene->id, NULL_ENTITY, settings, error);
            ASSERT_NE(world, NULL_ENTITY) << error;
            folder = project->resolveAssetPath(FileUtils::pathFromUtf8(scene->scene->getComponent<TerrainWorldComponent>(world).worldData.path));
            // 129 x 129 16-bit samples, a ramp along x: tiles (0, 0) to (1, 1), three of them new
            std::ofstream raw(project->getAssetsPath() / "ramp.r16", std::ios::binary);
            for (int z = 0; z < 129; z++) {
                for (int x = 0; x < 129; x++) {
                    const uint16_t value = static_cast<uint16_t>(x * 300 + z * 7);
                    raw.put(static_cast<char>(value & 0xFF));
                    raw.put(static_cast<char>(value >> 8));
                }
            }
        }

        void TearDown() override {
            TerrainWorldSystem::setHost(TerrainWorldSystem::Host());
            setEditorHost(nullptr);
            TerrainProjectFixture::TearDown();
        }

        TerrainWorldRuntime* runtime() {
            std::string error;
            TerrainWorldRuntime* made = terrainWorldRuntimeOf(scene->scene, world, error);
            EXPECT_NE(made, nullptr) << error;
            return made;
        }

        TerrainWorldImportPlan plan() {
            TerrainWorldImportRequest request;
            request.path = "ramp.r16";
            TerrainWorldImportPlan out;
            std::string error;
            EXPECT_TRUE(planTerrainWorldImport(project.get(), *runtime(), request, out, error)) << error;
            return out;
        }

        fs::path stashRoot() const { return project->getProjectInternalPath() / "trash" / "terrain-world-import"; }
    };

}

TEST_F(TerrainWorldImportJobTest, UndoRedoByteIdentical) {
    const TerrainWorldImportPlan made = plan();
    EXPECT_EQ(made.width, 129);
    EXPECT_TRUE(made.banded) << "a 16-bit raw is read in bands";
    EXPECT_EQ(made.covered.size(), 4u);
    EXPECT_EQ(made.made, 3);
    EXPECT_EQ(made.changed.size(), 7u) << "the covered tiles and the three that were there beside them";
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();

    bool called = false;
    TerrainWorldImportResult result;
    std::shared_ptr<TerrainWorldImportTask> task = startTerrainWorldImport(project.get(), scene->id, world, made, [&](const TerrainWorldImportResult& r) {
        result = r;
        called = true;
    });
    ASSERT_TRUE(host.runUntil(called));
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_TRUE(task->finished());
    EXPECT_EQ(history()->position(), steps + 1) << "one undo step";
    const auto after = importFolderFiles(folder);
    EXPECT_NE(after, before);
    EXPECT_TRUE(after.count("tiles/1_1.jtile"));
    // the file's samples, normalized over its range: x = 64 is at 64 * 300 + 7 * z of 128 * 300 + 7 * 128
    TerrainWorldRuntime* live = runtime();
    ASSERT_TRUE(live);
    const float expected = 32.0f * (64.0f * 300.0f + 7.0f * 10.0f) / (128.0f * 300.0f + 7.0f * 128.0f);
    EXPECT_NEAR(live->query(64.0f, 10.0f, true).height, expected, 0.01f);

    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(importFolderFiles(folder), before) << "undo puts every file back, byte for byte";
    EXPECT_EQ(live->tileState(TileCoord(1, 1)), TileState::Absent);
    ASSERT_TRUE(history()->redo());
    EXPECT_EQ(importFolderFiles(folder), after) << "redo writes the import's files again";
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(importFolderFiles(folder), before);
}

// #1660: edit_terrain's first hole on a World makes the map as its tiles' sections, not a blank image of
// the whole lattice, in one undo step; and an op without a shape is about the tiles there are
TEST_F(TerrainWorldImportJobTest, EditTerrainMakesAMapOfTheWorlds) {
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    const auto before = importFolderFiles(folder);
    Op cut;
    cut.type = OpType::CutHoles;
    cut.shape.type = ShapeType::Circle;
    cut.shape.center = Vector2(0.0f, 0.0f);
    cut.shape.radius = 5.0f;
    Op raise;
    raise.type = OpType::Raise;
    raise.delta = 2.0f;
    const std::vector<Op> ops = {cut, raise};
    const size_t start = history()->position();
    const TerrainOpResult preview = previewTerrainOps(project.get(), scene, world, ops, OpOptions());
    ASSERT_TRUE(preview.ok) << preview.error;
    EXPECT_EQ(preview.createdMaps, (std::vector<MapId>{MapId{MapKind::Hole, 0}}));
    TerrainOpResult reported;
    std::string error;
    ASSERT_TRUE(applyTerrainOpsWithUndo(project.get(), scene, world, ops, OpOptions(), preview, "Edit Terrain", reported, error)) << error;
    EXPECT_EQ(history()->position(), start + 1);
    EXPECT_EQ(reported.ops[1].changedTexels, 129 * 129) << "the four tiles, their shared borders once";
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto edited = importFolderFiles(folder);
    EXPECT_FALSE(live->store().tiles().tile(TileCoord(0, 0))->holes.empty());
    EXPECT_NE(edited.at("tiles/0_0.jtile"), before.at("tiles/0_0.jtile"));

    ASSERT_TRUE(history()->undo());
    std::vector<uint8_t> texels(100);
    const TexelRect own = live->store().tileRect(MapId{MapKind::Hole, 0}, TileCoord(0, 0));
    ASSERT_TRUE(live->store().readBytes(MapId{MapKind::Hole, 0}, TexelRect{own.x - 5, own.y - 5, 10, 10}, texels));
    EXPECT_EQ(std::count(texels.begin(), texels.end(), 255), 100) << "the undo closes the hole";
    ASSERT_TRUE(history()->redo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder), edited);
}

TEST_F(TerrainWorldImportJobTest, CancelLeavesFolderUntouched) {
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();
    bool called = false;
    TerrainWorldImportResult result;
    std::shared_ptr<TerrainWorldImportTask> task = startTerrainWorldImport(project.get(), scene->id, world, plan(), [&](const TerrainWorldImportResult& r) {
        result = r;
        called = true;
    });
    // before the swap runs on the main thread, wherever the job has got to
    task->cancel();
    ASSERT_TRUE(host.runUntil(called));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.cancelled);
    EXPECT_EQ(history()->position(), steps) << "no undo step";
    EXPECT_EQ(importFolderFiles(folder), before) << "the world's folder is untouched";
    std::error_code ec;
    EXPECT_TRUE(!fs::exists(stashRoot(), ec) || fs::is_empty(stashRoot(), ec)) << "the job's own tiles are gone";
}

TEST_F(TerrainWorldImportJobTest, EditDuringTheJobRefusesTheSwap) {
    const TerrainWorldImportPlan made = plan();
    const size_t steps = history()->position();
    bool called = false;
    TerrainWorldImportResult result;
    startTerrainWorldImport(project.get(), scene->id, world, made, [&](const TerrainWorldImportResult& r) {
        result = r;
        called = true;
    });
    // a tile the import changes is edited and saved before the swap: the import would lose it
    TerrainWorldRuntime* live = runtime();
    ASSERT_TRUE(live);
    const int m = live->lattice().heightOrigin();
    std::vector<float> values(4, 0.9f);
    ASSERT_TRUE(live->store().write(MapId{MapKind::Height, 0}, TexelRect{m + 10, m + 10, 2, 2}, values).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto edited = importFolderFiles(folder);
    ASSERT_TRUE(host.runUntil(called));
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("changed while"), std::string::npos) << result.error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(importFolderFiles(folder), edited);
}

// A map made in the editor (a World's first hole, its first painted layer) is one of the world's: the
// renderer asks the world for holes, and so does whoever opens it again
TEST_F(TerrainWorldImportJobTest, AMadeMapIsOneOfTheWorlds) {
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    ASSERT_FALSE(live->manifest().maps.hasHoles);
    const MapId hole{MapKind::Hole, 0}, blend{MapKind::Blend, 0};
    ASSERT_TRUE(live->store().createMap(hole, MapFormat(), 1.0f).ok);
    ASSERT_TRUE(live->store().createMap(blend, MapFormat(), 0.0f).ok);
    EXPECT_TRUE(live->manifest().maps.hasHoles) << "the hole is not drawn";
    const TexelRect cut = live->store().tileRect(hole, TileCoord(0, 0)), painted = live->store().tileRect(blend, TileCoord(0, 0));
    ASSERT_TRUE(live->store().writeBytes(hole, TexelRect{cut.x + 4, cut.y + 4, 2, 2}, std::vector<uint8_t>(4, 0)).ok);
    ASSERT_TRUE(live->store().writeBytes(blend, TexelRect{painted.x + 4, painted.y + 4, 2, 2}, std::vector<uint8_t>(16, 200)).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));

    std::string text = importFolderFiles(folder)["manifest.yaml"];
    EXPECT_NE(text.find("hasHoles: true"), std::string::npos) << text;
    EXPECT_NE(text.find("blendMaps: 1"), std::string::npos) << text;

    // a world saved without them has the maps its tiles hold
    for (const auto& [saved, lost] : {std::pair<std::string, std::string>{"hasHoles: true", "hasHoles: false"}, {"blendMaps: 1", "blendMaps: 0"}}) {
        const size_t at = text.find(saved);
        if (at != std::string::npos) text.replace(at, saved.size(), lost);
    }
    std::ofstream(folder / "manifest.yaml", std::ios::binary | std::ios::trunc) << text;
    WorldManifest back;
    std::string error;
    ASSERT_TRUE(readWorldManifest(folder, back, error)) << error;
    EXPECT_TRUE(back.maps.hasHoles);
    EXPECT_EQ(back.maps.blendMaps, 1);
    EXPECT_EQ(back.maps.densityMaps, 0);
    EXPECT_EQ(back.maps.blendFill[0][3], 1.0f);
}

// Play makes a World's runtime again when it starts and when it stops, and the steps taken before it
// stay in the history: they undo on the store the World has now
TEST_F(TerrainWorldImportJobTest, StepsUndoAfterTheWorldRestarts) {
    const MapId height{MapKind::Height, 0};
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    live->store().options().autoAddTiles = true;
    live->store().options().largeEditTexels = 16;
    const auto before = importFolderFiles(folder);
    const int m = live->lattice().heightOrigin();
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(world);

    // a stroke past the edge, which makes tile (1, 0)
    {
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, terrain);
        OverlayMapStore overlay(store);
        ASSERT_TRUE(overlay.write(height, TexelRect{m + 64 + 10, m + 10, 4, 4}, std::vector<float>(16, 0.75f)).ok);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, false);
        overlay.discard();
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(live->store().tiles().present(TileCoord(1, 0))) << "the stroke made no tile";
    // an edit past the size kept as a delta, on tile (0, 0)
    {
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, terrain);
        const TexelRect rect{m + 20, m + 20, 8, 8};
        std::shared_ptr<TerrainLargeEdit> edit = store.beginLarge(height, rect);
        ASSERT_NE(edit, nullptr);
        ASSERT_TRUE(store.write(height, rect, std::vector<float>(64, 0.5f)).ok);
        OverlayMapStore overlay(store);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, true);
        step->addLargeEdit(edit);
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto after = importFolderFiles(folder);
    ASSERT_NE(after, before);

    for (int round = 0; round < 2; round++) {
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        ASSERT_NE(live = runtime(), nullptr);
        ASSERT_TRUE(history()->undo());
        ASSERT_TRUE(history()->undo());
        EXPECT_FALSE(live->store().tiles().present(TileCoord(1, 0))) << "the tile the stroke made is still there";
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
        EXPECT_EQ(importFolderFiles(folder), before) << "round " << round;

        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        ASSERT_NE(live = runtime(), nullptr);
        ASSERT_TRUE(history()->redo());
        ASSERT_TRUE(history()->redo());
        EXPECT_TRUE(live->store().tiles().present(TileCoord(1, 0)));
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
        EXPECT_EQ(importFolderFiles(folder), after) << "round " << round;
    }
}

// With its component off a World has no store: a step on it stays in the history until there is one
TEST_F(TerrainWorldImportJobTest, StepsWaitWhileTheWorldIsOff) {
    const MapId height{MapKind::Height, 0};
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    live->store().options().largeEditTexels = 16;
    const auto before = importFolderFiles(folder);
    const int m = live->lattice().heightOrigin();
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(world);
    {
        // past the size kept as a delta: the step holds no delta that would refuse it
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, terrain);
        const TexelRect rect{m + 20, m + 20, 8, 8};
        std::shared_ptr<TerrainLargeEdit> edit = store.beginLarge(height, rect);
        ASSERT_NE(edit, nullptr);
        ASSERT_TRUE(store.write(height, rect, std::vector<float>(64, 0.5f)).ok);
        OverlayMapStore overlay(store);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, true);
        step->addLargeEdit(edit);
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto after = importFolderFiles(folder);
    ASSERT_NE(after, before);

    const auto turn = [&](bool on) {
        scene->scene->getComponent<TerrainWorldComponent>(world).enabled = on;
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        scene->scene->getSystem<TerrainWorldSystem>()->ensureRuntime(world);
        EXPECT_EQ(terrain.world != nullptr, on);
    };
    turn(false);
    EXPECT_FALSE(history()->undo()) << "the step left the history without being undone";
    turn(true);
    ASSERT_TRUE(history()->undo());
    ASSERT_NE(live = runtime(), nullptr);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder), before);

    turn(false);
    EXPECT_FALSE(history()->redo());
    turn(true);
    ASSERT_TRUE(history()->redo());
    ASSERT_NE(live = runtime(), nullptr);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder), after);
}

}  // namespace TerrainWorldImportJobTest_cpp
