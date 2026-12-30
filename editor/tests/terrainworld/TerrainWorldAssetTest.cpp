// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A Terrain World's folder in a project and in a build (T4 R38, R48-R53; AC28's files, AC30's web
// limits, AC32, AC33's cook, AC35's determinism)

#include <gtest/gtest.h>

#include "asset/AssetType.h"
#include "asset/AssetTypes.h"
#include "Exporter.h"
#include "Project.h"
#include "Scene.h"
#include "component/TerrainWorldComponent.h"
#include "component/Transform.h"
#include "cook/TerrainWorldCooker.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "terrain/world/TerrainTileFormat.h"
#include "terrain/world/TerrainWorldData.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "terrainworld/TerrainWorldPanel.h"
#include "util/AssetDatabase.h"

#include "support/EditorTestSupport.h"
#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace TerrainWorldAssetTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::terraincore;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

namespace {

    struct TerrainWorldAssetScratchDir {
        fs::path path;
        TerrainWorldAssetScratchDir() {
            std::random_device device;
            path = fs::temp_directory_path() / ("je-terrainworld-" + std::to_string(device()) + "-" +
                                                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(path);
        }
        ~TerrainWorldAssetScratchDir() {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    };

    std::string readScratchFile(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();
        return text.str();
    }

    WorldManifest smallManifest(int tileQuads = 64) {
        WorldManifest manifest;
        manifest.lattice.tileQuads = tileQuads;
        manifest.lattice.spacing = 1.0f;
        manifest.maps.maxHeight = 80.0f;
        manifest.maps.baseHeight = 1000;
        return manifest;
    }

    std::vector<TileCoord> grid(int low, int high) {
        std::vector<TileCoord> tiles;
        for (int z = low; z <= high; z++) {
            for (int x = low; x <= high; x++) tiles.emplace_back(x, z);
        }
        return tiles;
    }

}

TEST(TerrainWorldAsset, AssetTypeValueIs31) {
    // stored in assetmap.bin: a file format (programme D22)
    EXPECT_EQ(static_cast<int>(AssetType::TerrainWorld), 31);
    EXPECT_STREQ(assetTypeName(AssetType::TerrainWorld), "terrain_world");
    EXPECT_EQ(assetTypeFromName("terrain_world"), AssetType::TerrainWorld);
    EXPECT_EQ(assetTypeFromName("tree_data"), AssetType::TreeData);
    const AssetTypeInfo* info = AssetTypes::find("assets/worlds/Island.terrainworld", "assets");
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->type, AssetType::TerrainWorld);
    EXPECT_EQ(info->identity, AssetIdentity::InFile);
    EXPECT_EQ(AssetTypes::find("assets/worlds/Island.terrainworld/tiles/0_0.jtile", "assets"), nullptr) << "a tile is no asset";
    EXPECT_TRUE(AssetTypes::isFolderAsset("Island.terrainworld"));
    EXPECT_FALSE(AssetTypes::isFolderAsset(".terrainworld"));
    EXPECT_EQ(AssetTypes::identityFileOf("a/Island.terrainworld"), fs::path("a/Island.terrainworld/manifest.yaml"));
}

TEST(TerrainWorldAsset, TerrainWorldIsOneAsset) {
    TerrainWorldAssetScratchDir dir;
    const fs::path project = dir.path / "project";
    fs::create_directories(project / "assets");
    std::ofstream(project / "project.yaml") << "name: worlds\n";
    WorldManifest manifest = smallManifest();
    std::string error;
    ASSERT_TRUE(createWorldFolder(project / "assets" / "Island.terrainworld", manifest, grid(0, 1), error)) << error;
    ASSERT_FALSE(manifest.guid.empty());

    AssetDatabase database;
    database.open(project, "assets");
    // R48: the folder is one asset, its GUID the manifest's, and nothing inside it is tracked
    EXPECT_EQ(database.getAssetGuid("assets/Island.terrainworld").str(), manifest.guid);
    EXPECT_EQ(database.assetCount(), 1u);
    for (const auto& entry : fs::recursive_directory_iterator(project / "assets" / "Island.terrainworld")) {
        EXPECT_FALSE(AssetTypes::isMetaFile(entry.path())) << entry.path();
    }
    // moved, it keeps its GUID: it is in the manifest
    fs::rename(project / "assets" / "Island.terrainworld", project / "assets" / "Moved.terrainworld");
    AssetDatabase reopened;
    reopened.open(project, "assets");
    EXPECT_EQ(reopened.getAssetGuid("assets/Moved.terrainworld").str(), manifest.guid);
}

TEST(TerrainWorldAsset, ManifestRoundTrip) {
    TerrainWorldAssetScratchDir dir;
    WorldManifest manifest = smallManifest(128);
    manifest.guid = "0123456789abcdef0123456789abcdef";
    manifest.maps.blendMaps = 2;
    manifest.maps.blendFill[1][0] = 0.25f;
    manifest.maps.hasHoles = true;
    manifest.maps.densityMaps = 3;
    manifest.layerHash = 0xfeedbeefcafe1234ull;
    std::string error;
    ASSERT_TRUE(createWorldFolder(dir.path / "W.terrainworld", manifest, grid(0, 0), error)) << error;
    WorldManifest back;
    ASSERT_TRUE(readWorldManifest(dir.path / "W.terrainworld", back, error)) << error;
    EXPECT_EQ(back.guid, manifest.guid);
    EXPECT_EQ(back.lattice, manifest.lattice);
    EXPECT_EQ(back.maps.maxHeight, 80.0f);
    EXPECT_EQ(back.maps.baseHeight, 1000);
    EXPECT_EQ(back.maps.blendMaps, 2);
    EXPECT_EQ(back.maps.blendFill[1][0], 0.25f);
    EXPECT_TRUE(back.maps.hasHoles);
    EXPECT_EQ(back.maps.densityMaps, 3);
    EXPECT_EQ(back.layerHash, manifest.layerHash);
    ASSERT_EQ(back.tiles.size(), 1u);
    EXPECT_EQ(back.tiles[0].minHeight, 1000);
    // S03 R23: a newer manifest is refused, so nothing overwrites it
    std::string text = readScratchFile(dir.path / "W.terrainworld" / "manifest.yaml");
    text.replace(text.find("formatVersion: 1"), 16, "formatVersion: 9");
    std::ofstream(dir.path / "W.terrainworld" / "manifest.yaml", std::ios::binary) << text;
    EXPECT_FALSE(readWorldManifest(dir.path / "W.terrainworld", back, error));
    EXPECT_NE(error.find("newer"), std::string::npos);
}

TEST(TerrainWorldAsset, TileListIsFiles) {
    // R48: tiles added on two branches merge with no manifest change: the set is the files present
    TerrainWorldAssetScratchDir dir;
    WorldManifest manifest = smallManifest();
    std::string error;
    const fs::path folder = dir.path / "W.terrainworld";
    ASSERT_TRUE(createWorldFolder(folder, manifest, {TileCoord(0, 0)}, error)) << error;
    const std::string manifestBefore = readScratchFile(folder / "manifest.yaml");
    WorldTile branchA, branchB;
    initTile(branchA, manifest.lattice, TileCoord(5, -3), 2000);
    initTile(branchB, manifest.lattice, TileCoord(-4, 7), 3000);
    ASSERT_TRUE(writeTileFile(folder, branchA, error)) << error;
    ASSERT_TRUE(writeTileFile(folder, branchB, error)) << error;
    EXPECT_EQ(readScratchFile(folder / "manifest.yaml"), manifestBefore);
    WorldManifest back;
    ASSERT_TRUE(readWorldManifest(folder, back, error)) << error;
    ASSERT_EQ(back.tiles.size(), 3u);
    EXPECT_EQ(scanWorldTiles(folder).size(), 3u);
    // a stray file is not a tile
    std::ofstream(folder / "tiles" / "notes.txt") << "x";
    std::ofstream(folder / "tiles" / "1_x.jtile") << "x";
    EXPECT_EQ(scanWorldTiles(folder).size(), 3u);
    ASSERT_TRUE(removeTileFile(folder, TileCoord(5, -3), error)) << error;
    EXPECT_EQ(scanWorldTiles(folder).size(), 2u);
}

TEST(TerrainWorldCook, DeterministicPackAndSeamRepair) {
    TerrainWorldAssetScratchDir dir;
    WorldManifest manifest = smallManifest();
    std::string error;
    const fs::path folder = dir.path / "W.terrainworld";
    ASSERT_TRUE(createWorldFolder(folder, manifest, grid(0, 1), error)) << error;
    // AC33: a hand-corrupted border sample of the higher tile
    {
        std::vector<uint8_t> bytes;
        const std::string raw = readScratchFile(folder / terrainWorldTileName(TileCoord(1, 0)));
        WorldTile tile;
        ASSERT_EQ(decodeTile(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()), terrainWorldEditorCodec(), tile),
                  TileError::None);
        tile.setSample(1, 10, 40000);
        ASSERT_TRUE(writeTileFile(folder, tile, error)) << error;
    }
    TerrainWorldCookReport first, second;
    ASSERT_TRUE(TerrainWorldCooker::cook(folder, dir.path / "out1" / "W.terrainworld", false, first, error)) << error;
    ASSERT_TRUE(TerrainWorldCooker::cook(folder, dir.path / "out2" / "W.terrainworld", false, second, error)) << error;
    EXPECT_EQ(first.tiles, 4);
    EXPECT_EQ(first.seamRepairs, 1) << "the lower (x, z) wins, reported once";
    EXPECT_FALSE(first.warnings.empty());
    // same input, same bytes (R53)
    for (const char* name : {"world.bin", "overview.jtile", "tiles/0_0.jtile", "tiles/1_0.jtile"}) {
        EXPECT_EQ(readScratchFile(dir.path / "out1" / "W.terrainworld" / name), readScratchFile(dir.path / "out2" / "W.terrainworld" / name)) << name;
    }
    EXPECT_FALSE(fs::exists(dir.path / "out1" / "W.terrainworld" / "manifest.yaml")) << "the player reads world.bin";
    // the cooked world reads back as the player reads it, its seam closed
    CookedWorldSource cooked((dir.path / "out1" / "W.terrainworld").generic_string());
    WorldManifest shipped;
    ASSERT_TRUE(cooked.manifest(shipped, error)) << error;
    EXPECT_EQ(shipped.tiles.size(), 4u);
    const std::string tileBytes = readScratchFile(dir.path / "out1" / "W.terrainworld" / "tiles" / "1_0.jtile");
    WorldTile repaired;
    ASSERT_EQ(decodeTile(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(tileBytes.data()), tileBytes.size()), terrainWorldDecodeCodec(), repaired),
              TileError::None);
    EXPECT_EQ(repaired.sample(1, 10), 1000);
    // the source folder is untouched: the cook repairs a copy
    EXPECT_GT(TerrainWorldCooker::cook(folder, dir.path / "out3" / "W.terrainworld", false, second, error), false);
    EXPECT_EQ(second.seamRepairs, 1);
}

// A game refuses to start a world whose tiles are past its platform's limit (TerrainWorldRuntime::start),
// so an export for it stops when a shipped scene uses one. Red before: a prebuilt build checked nothing
// (only the compiled web export did), and shipped a game without ground. The limits are the runtime's
// own (worldPlatformBudget), so the sizes here follow them
TEST(TerrainWorldExport, ATargetThatCannotRunAUsedWorldFailsTheExport) {
    editor::test::ensureEngine();
    TestTempDir dir("terrain-world-targets");
    TestTempDir::write(dir / "game/project.yaml", "name: Worlds\nassetsDir: assets\nluaDir: scripts\n");
    const int webLimit = terrainWorldMaxTileQuads(BuildPlatform::Web);
    const int desktopLimit = terrainWorldMaxTileQuads(BuildPlatform::Linux);
    ASSERT_LT(webLimit, desktopLimit);
    std::string error;
    for (const auto& [name, quads] : {std::pair<const char*, int>{"Fits", webLimit}, {"Large", webLimit * 2}, {"Largest", desktopLimit}, {"Unused", webLimit * 2}}) {
        WorldManifest manifest = smallManifest(quads);
        ASSERT_TRUE(createWorldFolder(dir / "game/assets" / (std::string(name) + ".terrainworld"), manifest, {TileCoord(0, 0)}, error)) << error;
    }
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    std::map<std::string, uint32_t> scenes;
    for (const std::string name : {"Fits", "Large", "Largest"}) {
        const uint32_t id = project.createSceneNow(name, SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard);
        SceneProject* sceneProject = project.getScene(id);
        Scene* scene = sceneProject->scene;
        const Entity world = scene->createEntity();
        sceneProject->entities.push_back(world);
        scene->addComponent<Transform>(world, Transform{});
        TerrainWorldComponent component;
        component.enabled = false;      // the reference is what ships; no runtime is made here
        component.worldData = AssetRef(name + ".terrainworld");
        scene->addComponent<TerrainWorldComponent>(world, component);
        scenes[name] = id;
    }
    // the export of the build whose only scene is `scene`
    auto exported = [&](const std::string& scene, ExportMode mode, BuildPlatform platform, std::vector<BuildWarning>& warnings) {
        Exporter exporter;
        std::string failure;
        const bool ok = ExporterTestAccess::copyAssetsFor(exporter, &project, dir / "export", mode, platform, {scenes.at(scene)}, warnings, failure);
        EXPECT_EQ(ok, failure.empty()) << failure;
        return failure;
    };
    const std::map<std::string, int> sizes = {{"Fits", webLimit}, {"Large", webLimit * 2}, {"Largest", desktopLimit}};
    for (const auto& [mode, platform] : {std::pair{ExportMode::Player, BuildPlatform::Web}, {ExportMode::Web, BuildPlatform::Web}, {ExportMode::Player, BuildPlatform::Android},
                                         {ExportMode::Player, BuildPlatform::IOS}, {ExportMode::Player, BuildPlatform::Windows}}) {
        const int limit = terrainWorldMaxTileQuads(platform);
        for (const auto& [scene, quads] : sizes) {
            const std::string where = scene + " (" + std::to_string(quads) + ") on " + buildPlatformName(platform);
            std::vector<BuildWarning> warnings;
            const std::string failure = exported(scene, mode, platform, warnings);
            if (quads <= limit) {
                EXPECT_EQ(failure, "") << where;
                continue;
            }
            for (const std::string& part : {scene + ".terrainworld has tiles of " + std::to_string(quads) + " quads", std::to_string(limit) + " on " + buildPlatformName(platform),
                                            "make it again with " + std::to_string(limit) + " or less"})
                EXPECT_NE(failure.find(part), std::string::npos) << where << ", " << part << ": " << failure;
        }
    }
    auto named = [](const std::vector<BuildWarning>& warnings, const std::string& world, const std::string& text) {
        return std::count_if(warnings.begin(), warnings.end(), [&](const BuildWarning& warning) {
            return warning.code == "W-TERRAIN-WORLD-TILE-SIZE" && warning.message.find(world + ".terrainworld has") != std::string::npos &&
                   warning.message.find(text) != std::string::npos;
        });
    };
    const std::string webText = std::to_string(webLimit) + " on web";
    // a world no shipped scene uses ships as before, named in a warning: that game works
    std::vector<BuildWarning> warnings;
    EXPECT_EQ(exported("Fits", ExportMode::Player, BuildPlatform::Web, warnings), "");
    EXPECT_EQ(named(warnings, "Unused", webText), 1);
    EXPECT_EQ(named(warnings, "Fits", ""), 0);
    // a source project opens on every platform: said, not refused
    warnings.clear();
    EXPECT_EQ(exported("Large", ExportMode::SourceCode, hostBuildPlatform(), warnings), "");
    EXPECT_EQ(named(warnings, "Large", webText), 1);
    editor::test::closeProject(project);
}

TEST(TerrainWorldExport, TheDialogsNameEachTargetsLimit) {
    const int webLimit = terrainWorldMaxTileQuads(BuildPlatform::Web), desktopLimit = terrainWorldMaxTileQuads(BuildPlatform::Linux);
    const uint8_t web = ProjectSettings::targetPlatformBit(BuildPlatform::Web), linuxOnly = ProjectSettings::targetPlatformBit(BuildPlatform::Linux);
    const TerrainWorldTileSizeNote note = terrainWorldTileSizeNote(desktopLimit, ProjectSettings::allTargetPlatforms);
    EXPECT_EQ(note.limits.rfind("Largest tiles: " + std::to_string(desktopLimit) + " on Windows, Linux, macOS, iOS", 0), 0u) << note.limits;
    EXPECT_NE(note.limits.find(std::to_string(webLimit) + " on Web"), std::string::npos) << note.limits;
    EXPECT_NE(note.limits.find("Android"), std::string::npos) << note.limits;
    EXPECT_NE(note.problem.find("Web refuse a world with tiles of " + std::to_string(desktopLimit) + " quads."), std::string::npos) << note.problem;
    EXPECT_EQ(terrainWorldTileSizeNote(webLimit * 2, web).problem, "Builds for Web refuse a world with tiles of " + std::to_string(webLimit * 2) + " quads.");
    EXPECT_EQ(terrainWorldTileSizeNote(desktopLimit, linuxOnly).problem, "") << "no target of the project";
    EXPECT_EQ(terrainWorldTileSizeNote(webLimit, ProjectSettings::allTargetPlatforms).problem, "");
}

}  // namespace TerrainWorldAssetTest_cpp
