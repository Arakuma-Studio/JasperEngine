// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The maps folder's collector (TerrainEditWindow::collectUnusedTerrainMaps), which runs as a project
// closes, never in a save: it keeps every file a document or a scene backup on disk names, with its
// sidecar, and only those (T1 R32, T3 R29, T5 R61)

#include "TerrainProjectFixture.h"
#include "SceneBackup.h"
#include "command/type/PropertyCmd.h"
#include "command/type/SetAssetMetaCmd.h"
#include "foliage/TreeDataFile.h"
#include "io/AtomicFile.h"
#include "texture/TextureImportSettings.h"
#include "window/TerrainEditWindow.h"
#include "util/AssetDatabase.h"

#include <yaml-cpp/yaml.h>

namespace TerrainMapCleanupTest_cpp {

using namespace terrainprojecttest;

namespace {

    class TerrainMapCleanupTest : public TerrainProjectFixture {
    protected:
        fs::path absoluteOf(const std::string& assetPath) { return project->resolveAssetPath(assetPath); }

        fs::path scenePath() { return project->getProjectPath() / "Terrain.scene"; }
        bool save() { return project->saveSceneToPath(scene->id, scenePath()); }

        // A map file no scene holds
        fs::path strayMap(const std::string& name) {
            const fs::path file = project->getTerrainMapsDir() / name;
            fs::create_directories(file.parent_path());
            jasperengine::test::TestTempDir::write(file, "stray");
            return file;
        }

        // Another scene's file, which names these maps
        void nameInAScene(const std::vector<fs::path>& files) {
            std::string text = "maps:\n";
            for (const fs::path& file : files) text += "  - terrain_maps/" + file.filename().string() + "\n";
            jasperengine::test::TestTempDir::write(project->getProjectPath() / "Names.scene", text);
        }

        // The database picks the new files up, as the editor's poll does: each gets its meta
        void refreshAssets() { project->getAssetDatabase().refresh(); }
    };

}

// Cleared in the Inspector, which keeps no pixels: undo has the file alone to bring the map back from
TEST_F(TerrainMapCleanupTest, ASaveKeepsTheMapUndoBringsBack) {
    giveHeight16(16);
    terrain().foliageLayers.resize(1);
    giveFileMap(TerrainMapRef(TerrainMapTarget::DensityMap), 16, ColorFormat::RED, 1, [](size_t i) { return i; });
    settleFiles();
    ASSERT_TRUE(save());
    const fs::path height = fileOf(HEIGHT_MAP);
    const fs::path density = fileOf(DENSITY_MAP);
    const std::vector<TerrainFoliageLayer> layers;
    ASSERT_TRUE(history()->addCommand(new PropertyCmd<Texture>(project.get(), scene->id, terrainEntity, ComponentType::TerrainComponent, "heightMap", Texture())));
    ASSERT_TRUE(history()->addCommand(new PropertyCmd<std::vector<TerrainFoliageLayer>>(project.get(), scene->id, terrainEntity, ComponentType::TerrainComponent, "foliageLayers", layers)));
    ASSERT_EQ(terrain().heightMap.getPath(0), "");

    ASSERT_TRUE(save());
    EXPECT_TRUE(fs::exists(height)) << "the save deleted the height map undo names";
    EXPECT_TRUE(fs::exists(density)) << "the save deleted the density map undo names";

    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(fileOf(HEIGHT_MAP), height);
    ASSERT_TRUE(history()->redo());
    ASSERT_TRUE(history()->redo());
    ASSERT_TRUE(save());
    project->endProjectSession();
    EXPECT_FALSE(fs::exists(height)) << "nothing can bring it back any more";
    EXPECT_FALSE(fs::exists(density));
}

// The scene closes without its last changes: its file still names the map they took away
TEST_F(TerrainMapCleanupTest, KeepsTheMapsOfASceneClosedWithoutSaving) {
    giveHeight16(16);
    ASSERT_TRUE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, TerrainMapRef(TerrainMapTarget::HoleMap), 16, false));
    madeIds.push_back(terrain().holeMap.getId());
    settleFiles();
    const fs::path height = fileOf(HEIGHT_MAP);
    const fs::path hole = absoluteOf(terrain().holeMap.getPath(0));
    ASSERT_TRUE(fs::exists(hole)) << hole;
    ASSERT_TRUE(save());
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    terrain().heightMap = Texture();
    terrain().holeMap = Texture();
    scene->isModified = true;

    project->endProjectSession();

    EXPECT_TRUE(fs::exists(height));
    EXPECT_TRUE(fs::exists(hole));
    EXPECT_FALSE(fs::exists(stray)) << "the collector did not run";
}

// A crashed editor's backup, which the user has not answered for yet
TEST_F(TerrainMapCleanupTest, KeepsTheMapsOnlyABackupNames) {
    giveHeight16(16);
    const fs::path ofScene = strayMap("terrain_edit_9_9_height_1.png");
    const fs::path ofUntitled = strayMap("terrain_edit_9_9_blend0_2.png");
    const fs::path backups[] = {
        SceneBackups::backupPath(project->getProjectPath(), BackupKind::Scene, "Other.scene"),
        SceneBackups::backupPath(project->getProjectPath(), BackupKind::Untitled, {}, 77)};
    fs::create_directories(backups[0].parent_path());
    fs::create_directories(backups[1].parent_path());
    jasperengine::test::TestTempDir::write(backups[0], "heightMap: terrain_maps/" + ofScene.filename().string() + "\n");
    jasperengine::test::TestTempDir::write(backups[1], "blendMap: terrain_maps/" + ofUntitled.filename().string() + "\n");

    ASSERT_TRUE(save());
    EXPECT_TRUE(fs::exists(ofScene)) << "another scene's save deleted a map of the backup";
    EXPECT_TRUE(fs::exists(ofUntitled));
    project->endProjectSession();
    EXPECT_TRUE(fs::exists(ofScene)) << "the close deleted a map of the backup";
    EXPECT_TRUE(fs::exists(ofUntitled));

    fs::remove(backups[0]);
    fs::remove(backups[1]);
    ASSERT_TRUE(save());
    project->endProjectSession();
    EXPECT_FALSE(fs::exists(ofScene));
    EXPECT_FALSE(fs::exists(ofUntitled));
}

// A deleted scene, the old files of a revert, and a component preset: all can name a map no scene does
TEST_F(TerrainMapCleanupTest, KeepsTheMapsOfFilesThatCanComeBack) {
    giveHeight16(16);
    const fs::path root = project->getProjectPath();
    const fs::path files[] = {root / ".trash" / "Gone.scene", root / ".trash" / "Levels" / "Old.prefab",
                              project->getVcsBackupDir() / "1-2-0" / "before" / "game" / "Reverted.scene", root / "Hills.preset"};
    std::vector<fs::path> maps;
    for (const fs::path& file : files) {
        maps.push_back(strayMap("terrain_edit_9_9_height_" + std::to_string(maps.size() + 1) + ".png"));
        fs::create_directories(file.parent_path());
        jasperengine::test::TestTempDir::write(file, "heightMap: terrain_maps/" + maps.back().filename().string() + "\n");
    }
    // (big files go to the trash too: only documents are read there)
    const fs::path stray = strayMap("terrain_edit_9_9_hole_9.png");
    jasperengine::test::TestTempDir::write(root / ".trash" / "notes.txt", stray.filename().string());

    ASSERT_TRUE(save());
    project->endProjectSession();
    for (size_t i = 0; i < maps.size(); i++) EXPECT_TRUE(fs::exists(maps[i])) << files[i] << " names it";
    EXPECT_FALSE(fs::exists(stray)) << "the collector did not run";

    for (const fs::path& file : files) fs::remove(file);
    ASSERT_TRUE(save());
    project->endProjectSession();
    for (const fs::path& map : maps) EXPECT_FALSE(fs::exists(map)) << map;
}

// Opening a project and closing it again changes none of its files
TEST_F(TerrainMapCleanupTest, ASessionThatSavedNothingDeletesNothing) {
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    project->endProjectSession();
    EXPECT_TRUE(fs::exists(stray));
}

// A scene cut short may have lost the name of a map, and a map that waits for its write is not settled
TEST_F(TerrainMapCleanupTest, DeletesNothingWhenSomethingCannotBeReadOrWritten) {
    giveHeight16(16);
    settleFiles();
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    const fs::path broken = project->getProjectPath() / "Broken.scene";
    for (const char* text : {"entities: [", ""}) {
        SCOPED_TRACE(text);
        jasperengine::test::TestTempDir::write(broken, text);
        TerrainEditWindow::collectUnusedTerrainMaps(project.get());
        EXPECT_TRUE(fs::exists(stray));
    }
    fs::remove(broken);
    // (a build's scenes are no documents of the project)
    jasperengine::test::TestTempDir::write(project->getProjectPath() / "build" / "Cooked.scene", "cooked");

    io::setAtomicFileFaultInjector([](std::string_view step, const fs::path& file) -> std::error_code {
        return step == "rename" && file.filename().string().rfind("terrain_edit_", 0) == 0 ? std::make_error_code(std::errc::io_error) : std::error_code();
    });
    giveHeight16(16, 0x50);
    EXPECT_FALSE(save()) << "a save still says that a map was not written";
    EXPECT_TRUE(scene->isModified);
    TerrainEditWindow::collectUnusedTerrainMaps(project.get());
    EXPECT_TRUE(fs::exists(stray));

    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_TRUE(save());
    TerrainEditWindow::collectUnusedTerrainMaps(project.get());
    EXPECT_FALSE(fs::exists(stray));
    EXPECT_TRUE(fs::exists(fileOf(HEIGHT_MAP)));
}

// A map's .meta holds what is not in the map: its import settings, labels and GUID. A file in use
// keeps it; in-session the database would write a meta again, with the GUID but nothing else.
TEST_F(TerrainMapCleanupTest, KeepsTheSidecarOfAFileInUse) {
    giveHeight16(16);
    settleFiles();
    const fs::path height = fileOf(HEIGHT_MAP);
    const std::string treePath = TreeDataFile::makePath(project.get(), scene->id, terrainEntity);
    const fs::path trees = absoluteOf(treePath);
    ASSERT_EQ(io::writeFileAtomic(trees, std::string_view("trees")).error, io::WriteError::None);
    terrain().treeData = AssetRef(treePath);
    refreshAssets();

    YAML::Node settings;
    settings["mipmaps"] = false;
    SetAssetMetaCmd setImport(project.get(), project->normalizeToProjectRelative(height), TextureImportSettings::metaKey, settings);
    ASSERT_TRUE(setImport.execute());
    const fs::path heightMeta = SetAssetMetaCmd::metaPathOf(height);
    const fs::path treesMeta = SetAssetMetaCmd::metaPathOf(trees);
    ASSERT_TRUE(fs::exists(heightMeta));
    ASSERT_TRUE(fs::exists(treesMeta));
    const std::string treesGuid = project->getAssetDatabase().getGuid(project->normalizeToProjectRelative(trees));
    ASSERT_FALSE(treesGuid.empty());
    nameInAScene({height, trees});

    TerrainEditWindow::collectUnusedTerrainMaps(project.get());

    EXPECT_TRUE(fs::exists(height));
    EXPECT_TRUE(fs::exists(trees));
    ASSERT_TRUE(fs::exists(heightMeta)) << "the height map's import settings were deleted";
    ASSERT_TRUE(fs::exists(treesMeta)) << "the tree file's GUID was deleted";
    const YAML::Node kept = SetAssetMetaCmd::read(height, TextureImportSettings::metaKey);
    ASSERT_TRUE(kept.IsMap());
    EXPECT_FALSE(kept["mipmaps"].as<bool>());
    EXPECT_EQ(YAML::LoadFile(treesMeta.string())["guid"].as<std::string>(), treesGuid);
}

// What nothing names goes, its sidecar with it: keeping sidecars is only for files in use
TEST_F(TerrainMapCleanupTest, CollectsAnOrphanWithItsSidecar) {
    giveHeight16(16);
    settleFiles();
    const fs::path orphan = project->getTerrainMapsDir() / "terrain_edit_orphan_height_1.png";
    ASSERT_EQ(io::writeFileAtomic(orphan, std::string_view("orphan")).error, io::WriteError::None);
    refreshAssets();
    const fs::path orphanMeta = SetAssetMetaCmd::metaPathOf(orphan);
    ASSERT_TRUE(fs::exists(orphanMeta));
    nameInAScene({fileOf(HEIGHT_MAP)});

    TerrainEditWindow::collectUnusedTerrainMaps(project.get());

    EXPECT_FALSE(fs::exists(orphan));
    EXPECT_FALSE(fs::exists(orphanMeta));
    EXPECT_TRUE(fs::exists(fileOf(HEIGHT_MAP)));
    EXPECT_TRUE(fs::exists(SetAssetMetaCmd::metaPathOf(fileOf(HEIGHT_MAP))));
}

}  // namespace TerrainMapCleanupTest_cpp
