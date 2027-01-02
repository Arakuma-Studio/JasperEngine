// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The maps folder's collector (TerrainEditWindow::collectUnusedTerrainMaps), which runs as a project
// closes, never in a save: it keeps every file a document, a script or a scene backup on disk names, with
// its sidecar, and moves the others to the map backups (T1 R32, T3 R29, T5 R61)

#include "TerrainProjectFixture.h"
#include "AppSettings.h"
#include "DocumentFile.h"
#include "SceneBackup.h"
#include "SymlinkSupport.h"
#include "command/type/PropertyCmd.h"
#include "command/type/SetAssetMetaCmd.h"
#include "foliage/TreeDataFile.h"
#include "io/AtomicFile.h"
#include "jobs/JobSystem.h"
#include "texture/TextureImportSettings.h"
#include "window/TerrainEditWindow.h"
#include "util/AssetDatabase.h"

#include <yaml-cpp/yaml.h>

#include <atomic>
#include <chrono>
#include <future>
#include <thread>

namespace TerrainMapCleanupTest_cpp {

using namespace terrainprojecttest;

namespace {

    class TerrainMapCleanupTest : public TerrainProjectFixture {
    protected:
        TerrainMapCleanupTest() { locksProject = true; }

        // What a later close does (the first one gave the lock back)
        void closeAgain() { TerrainEditWindow::collectUnusedTerrainMaps(project.get()); }
        fs::path backups() const { return project->getProjectPath() / ".jasperengine" / "backup" / "terrain-maps"; }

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
    closeAgain();
    EXPECT_FALSE(fs::exists(ofScene));
    EXPECT_FALSE(fs::exists(ofUntitled));
}

// A close that keeps the Auto Save copies (the project opens again, an agent's editor ends) while one is being
// written: it names a map no file did before
TEST_F(TerrainMapCleanupTest, KeepsTheMapsOfAnAutoSaveStillBeingWritten) {
    // (a project right in the temporary folder is the editor's own and has no backups)
    const fs::path game = dir.path() / "Game";
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", game, fs::copy_options::recursive);
    ASSERT_TRUE(project->loadProject(game, false));
    scene = project->getScene(project->findSceneByPath(game / "Main Scene.scene"));
    if (!scene || !scene->scene) {
        ASSERT_TRUE(project->loadScene(game / "Main Scene.scene", true, false, true));
        scene = project->getScene(project->findSceneByPath(game / "Main Scene.scene"));
    }
    ASSERT_NE(scene, nullptr);
    ASSERT_FALSE(scene->entities.empty());
    ASSERT_TRUE(save());
    const fs::path unsaved = strayMap("terrain_edit_9_9_height_1.png");
    scene->scene->setEntityName(scene->entities.front(), unsaved.filename().string());
    scene->isModified = true;

    const fs::path copy = SceneBackups::backupPath(project->getProjectPath(), BackupKind::Scene, "Terrain.scene");
    std::promise<fs::path> writing;
    std::atomic<bool> closed{false};
    io::setAtomicFileFaultInjector([&, held = false](std::string_view step, const fs::path& file) mutable {
        // (before its temporary file is there: that one names the map, and the close reads it too)
        if (step == "open" && io::temporarySiblingTarget(file).filename() == copy.filename() && !held) {
            held = true;
            writing.set_value(file);
            // the write outlasts the close, or ends as the close takes the map (half a minute, if neither comes)
            for (int i = 0; i < 3000 && !closed && fs::exists(unsaved); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return std::error_code();
    });
    const bool autosave = AppSettings::isAutosaveEnabled();
    AppSettings::setAutosaveEnabled(true);
    const float interval = project->getAutosaveInterval(scene->id);
    for (int i = 0; i < 2; i++) project->tickAutosave(interval + 2.0f, false);   // the first one starts the interval
    AppSettings::setAutosaveEnabled(autosave);
    std::future<fs::path> temporary = writing.get_future();
    const bool handedOver = temporary.wait_for(std::chrono::seconds(30)) == std::future_status::ready;
    EXPECT_TRUE(handedOver) << "Auto Save writes no copy";

    project->endProjectSession(true);
    EXPECT_FALSE(fs::exists(copy)) << "the copy's write was over before the close was";
    EXPECT_FALSE(handedOver && fs::exists(temporary.get())) << "the copy's write had begun before the close was over";
    closed = true;
    jobs::system().ioWriteChannel().submit([] {}).wait();
    io::setAtomicFileFaultInjector(nullptr);

    std::string text;
    ASSERT_TRUE(DocumentFiles::readBytes(copy, text));
    EXPECT_NE(text.find(unsaved.filename().string()), std::string::npos) << "the copy names the map";
    EXPECT_TRUE(fs::exists(unsaved)) << "the close took a map of the copy it keeps";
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
    const fs::path stray = strayMap("terrain_edit_9_9_hole_9.png");
    // (images go to the trash too, and are not searched)
    jasperengine::test::TestTempDir::write(root / ".trash" / "image.bin", std::string("\0", 1) + stray.filename().string());

    ASSERT_TRUE(save());
    project->endProjectSession();
    for (size_t i = 0; i < maps.size(); i++) EXPECT_TRUE(fs::exists(maps[i])) << files[i] << " names it";
    EXPECT_FALSE(fs::exists(stray)) << "the collector did not run";

    for (const fs::path& file : files) fs::remove(file);
    closeAgain();
    for (const fs::path& map : maps) EXPECT_FALSE(fs::exists(map)) << map;
}

// Where the editor looks for no assets there can still be a scene, and a script can name a map
TEST_F(TerrainMapCleanupTest, KeepsTheMapsNamedInAnyFolder) {
    giveHeight16(16);
    settleFiles();
    const fs::path root = project->getProjectPath();
    jasperengine::test::TestTempDir::write(root / "Tests" / "tests.yaml", "version: 1\n");
    fs::create_directories(root / "samples" / "other");
    jasperengine::test::TestTempDir::write(root / "samples" / "other" / "project.yaml", "name: Other\n");
    ASSERT_TRUE(project->isNonAssetDir(root / "Tests"));
    ASSERT_TRUE(project->isNonAssetDir(root / "samples" / "other"));
    // the last one: a folder nobody enters, found by project.yaml's list alone
    const fs::path listed = fs::path(".drafts") / "Listed.scene";
    const fs::path files[] = {root / "Tests" / "Arena.scene", root / "levels" / "build" / "Tower.scene", root / "node_modules" / "pack" / "Pack.prefab",
                              root / "Recordings" / "Take.scene", root / "EditorSettings" / "Layout.material", root / "samples" / "other" / "Other.scene",
                              root / "scripts" / "Reload.lua", root / "notes.txt", root / listed};
    std::vector<fs::path> maps;
    for (const fs::path& file : files) {
        maps.push_back(strayMap("terrain_edit_9_9_height_" + std::to_string(maps.size() + 1) + ".png"));
        fs::create_directories(file.parent_path());
        jasperengine::test::TestTempDir::write(file, "map: terrain_maps/" + maps.back().filename().string() + "\n");
    }
    const fs::path stray = strayMap("terrain_edit_9_9_hole_9.png");
    // (a build's copy of a script says nothing, and its cooked scenes need not parse)
    fs::create_directories(root / "build");
    jasperengine::test::TestTempDir::write(root / "build" / "Copy.lua", stray.filename().string());
    jasperengine::test::TestTempDir::write(root / "build" / "Cooked.scene", "cooked: [");
    SceneProject entry;
    entry.id = 4242;
    entry.filepath = listed;
    project->getScenes().push_back(entry);

    closeAgain();

    for (size_t i = 0; i < maps.size(); i++) EXPECT_TRUE(fs::exists(maps[i])) << files[i] << " names it";
    EXPECT_FALSE(fs::exists(stray)) << "the collector did not run";
    project->getScenes().pop_back();
}

// A map renamed in the Project window while the scene that uses it is closed: the scene keeps the old name
// and finds the file by its GUID (S04 R13). A script can name it that way too
TEST_F(TerrainMapCleanupTest, KeepsAMapNamedByItsGuidAlone) {
    const fs::path maps[] = {strayMap("terrain_edit_9_9_height_1.png"), strayMap("terrain_edit_9_9_height_2.png"), strayMap("terrain_edit_9_9_height_3.png")};
    refreshAssets();
    std::vector<std::string> guids;
    for (const fs::path& map : maps) {
        ASSERT_TRUE(fs::exists(SetAssetMetaCmd::metaPathOf(map)));
        guids.push_back(project->getAssetDatabase().getGuid(project->normalizeToProjectRelative(map)));
        ASSERT_EQ(guids.back().size(), 32u);
    }
    const fs::path root = project->getProjectPath();
    jasperengine::test::TestTempDir::write(root / "Closed.scene", "heightMap:\n  path: terrain_maps/terrain_edit_9_9_height_7.png\n  guid: " + guids[0] + "\n");
    jasperengine::test::TestTempDir::write(root / "scripts" / "Swap.lua", "local map = '" + guids[1] + "'\n");
    // (a longer run of digits is a checksum)
    jasperengine::test::TestTempDir::write(root / "scripts" / "Sums.txt", guids[2] + "0123abcd\n");

    closeAgain();

    EXPECT_TRUE(fs::exists(maps[0])) << "a closed scene names it";
    EXPECT_TRUE(fs::exists(SetAssetMetaCmd::metaPathOf(maps[0])));
    EXPECT_TRUE(fs::exists(maps[1])) << "a script names it";
    EXPECT_FALSE(fs::exists(maps[2])) << "the collector did not run";
}

// What is not there now may name a map: a scene project.yaml lists, a folder linked from another drive
TEST_F(TerrainMapCleanupTest, MovesNothingWhileAListedSceneOrALinkedFolderIsMissing) {
    giveHeight16(16);
    settleFiles();
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    project->addUnresolvedScene(1, "levels/Gone.scene");
    closeAgain();
    EXPECT_TRUE(fs::exists(stray)) << "a listed scene is missing";
    ASSERT_TRUE(project->clearUnresolvedScene("levels/Gone.scene"));

    if (tests::symlinksPermitted()) {
        fs::create_directory_symlink(dir.path().parent_path() / "no-such-drive", project->getProjectPath() / "shared");
        closeAgain();
        EXPECT_TRUE(fs::exists(stray)) << "a linked folder cannot be reached";
        fs::remove(project->getProjectPath() / "shared");
    }
#ifdef __linux__
    // a read error, which a stream iterator throws on
    fs::create_symlink("/proc/self/mem", project->getProjectPath() / "Damaged.scene");
    EXPECT_NO_THROW(closeAgain());
    EXPECT_TRUE(fs::exists(stray)) << "a scene could not be read";
    fs::remove(project->getProjectPath() / "Damaged.scene");
#endif
    closeAgain();
    EXPECT_FALSE(fs::exists(stray));
}

// One that lost a part may have lost the name of a map. Most are told by their text, without a parse
TEST_F(TerrainMapCleanupTest, MovesNothingWhileASceneOrPrefabIsNotWhole) {
    const struct { const char* what; const char* file; std::string text; bool whole; } cases[] = {
        {"nothing in it", "Level.scene", "", false},
        {"an empty line", "Level.scene", "\n", false},
        {"an empty prefab", "Crate.prefab", "", false},
        {"zero bytes", "Level.scene", "name: Level\nid: " + std::string(64, '\0') + "\nnextEntity: 4\n", false},
        {"zero bytes in a prefab", "Crate.prefab", "version: 12\nname: " + std::string(64, '\0') + "\nmembers: []\n", false},
        {"the conflicts of a merge", "Level.scene", "name: Level\n<<<<<<< ours\nid: 3\n=======\nid: 4\n>>>>>>> theirs\n", false},
        {"the conflicts of a merge in a prefab", "Crate.prefab", "version: 12\n<<<<<<< .mine\nname: A\n=======\nname: B\n>>>>>>> .r7\n", false},
        {"cut short, and it parses", "Level.scene", "name: Level\nentities:\n  - heightMap: terrain_maps/terr", false},
        {"a prefab cut short", "Crate.prefab", "version: 12\nmembers: [", false},
        {"a Git LFS pointer", "Level.scene", "version https://git-lfs.github.com/spec/v1\noid sha256:4d7a2146\nsize 12345\n", false},
        {"a scene", "Level.scene", "name: Level\nid: 3\n", true},
        {"a scene of a Windows checkout", "Level.scene", "name: Level\r\nid: 3\r\n", true},
        {"a scene somebody wrote", "Level.scene", "{name: Level, id: 3}\n", true},
        {"a prefab as the editor saves it", "Crate.prefab", "version: 12\nmembers: []", true},
    };
    for (const auto& c : cases) {
        SCOPED_TRACE(c.what);
        const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
        const fs::path file = project->getProjectPath() / c.file;
        jasperengine::test::TestTempDir::write(file, c.text);
        closeAgain();
        EXPECT_NE(fs::exists(stray), c.whole);
        fs::remove(file);
    }
#ifdef __linux__
    // a file whose size is not what was read of it, as of one that grows meanwhile
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    fs::create_symlink("/proc/uptime", project->getProjectPath() / "Notes.txt");
    closeAgain();
    EXPECT_TRUE(fs::exists(stray)) << "it changed while it was read";
#endif
}

// A document can spell a name of other characters in another way (an escape, %20): no such file is looked for,
// so none is moved. The names the editor gives have none
TEST_F(TerrainMapCleanupTest, LeavesAMapSomebodyNamed) {
    const fs::path directory = project->getTerrainMapsDir();
    const fs::path renamed[] = {directory / fs::path(u8"terrain_edit_cliffs_\u00e9.png"), directory / "terrain_edit_9_9_height_1 (1).png", directory / "terrain_edit_cliffs-old.png"};
    fs::create_directories(directory);
    for (const fs::path& file : renamed) {
        jasperengine::test::TestTempDir::write(file, "renamed");
        jasperengine::test::TestTempDir::write(fs::path(file) += ".meta", "labels: []\n");
    }
    jasperengine::test::TestTempDir::write(project->getProjectPath() / "Level.scene",
        "map: \"terrain_maps/terrain_edit_cliffs_\\xE9.png\"\npage: terrain_maps/terrain_edit_9_9_height_1%20(1).png\nquoted: \"terrain_maps/terrain_edit_9_9_height_2.png\"\n");
    const fs::path quoted = strayMap("terrain_edit_9_9_height_2.png"), stray = strayMap("terrain_edit_9_9_height_3.png");

    closeAgain();

    for (const fs::path& file : renamed) {
        EXPECT_TRUE(fs::exists(file)) << file;
        EXPECT_TRUE(fs::exists(fs::path(file) += ".meta")) << file;
    }
    EXPECT_TRUE(fs::exists(quoted));
    EXPECT_FALSE(fs::exists(stray)) << "the collector did not run";

    std::vector<std::string> given = {TreeDataFile::makePath(project.get(), scene->id, terrainEntity)};
    for (const TerrainMapTarget target : {TerrainMapTarget::HeightMap, TerrainMapTarget::HoleMap, TerrainMapTarget::BlendMap, TerrainMapTarget::DensityMap}) {
        given.push_back(TerrainMapUtils::makeEditableTexturePath(project.get(), scene->id, terrainEntity, TerrainMapRef(target)));
    }
    for (const std::string& path : given) {
        EXPECT_EQ(fs::path(path).stem().string().find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_"), std::string::npos) << path;
    }
}

// Without the lock another editor may have the project open, and maps only its memory names
TEST_F(TerrainMapCleanupTest, ASessionWithoutTheProjectLockMovesNothing) {
    project->endProjectSession();
    ASSERT_FALSE(project->holdsProjectLock());
    giveHeight16(16);
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    ASSERT_TRUE(save());
    project->endProjectSession();
    EXPECT_TRUE(fs::exists(stray));
}

// A wrong guess loses nothing: the file waits in the map backups, beside one of the same name
TEST_F(TerrainMapCleanupTest, MovesAFileToTheMapBackupsAndDeletesItLater) {
    const auto old = fs::file_time_type::clock::now() - TerrainMapUtils::MAP_BACKUP_TIME * 2;
    const std::string name = "terrain_edit_9_9_height_1.png";
    for (const char* content : {"first", "second"}) {
        const fs::path file = strayMap(name);
        jasperengine::test::TestTempDir::write(file, content);
        jasperengine::test::TestTempDir::write(fs::path(file) += ".meta", std::string(content) + " meta");
        fs::last_write_time(file, old);   // painted long ago
        closeAgain();
        EXPECT_FALSE(fs::exists(file));
        EXPECT_FALSE(fs::exists(fs::path(file) += ".meta"));
    }
    const auto text = [&](const std::string& file) {
        std::string bytes;
        EXPECT_TRUE(DocumentFiles::readBytes(backups() / file, bytes)) << file;
        return bytes;
    };
    EXPECT_EQ(text(name), "first");
    EXPECT_EQ(text(name + ".meta"), "first meta");
    EXPECT_EQ(text("terrain_edit_9_9_height_1 (1).png"), "second");
    EXPECT_EQ(text("terrain_edit_9_9_height_1 (1).png.meta"), "second meta");
    EXPECT_EQ(TerrainMapUtils::mapBackupNote(*project, "terrain_maps/" + name), " A copy is in .jasperengine/backup/terrain-maps/" + name + ".");
    EXPECT_EQ(TerrainMapUtils::mapBackupNote(*project, "terrain_maps/other.png"), "");

    // a new map does not take the name a scene of another branch may still use
    const std::string made = TerrainMapUtils::makeEditableTexturePath(project.get(), scene->id, terrainEntity, TerrainMapRef(TerrainMapTarget::HeightMap));
    const size_t digits = made.rfind('_') + 1;
    const std::string next = fs::path(made.substr(0, digits) + std::to_string(std::stoull(made.substr(digits)) + 1) + ".png").filename().string();
    jasperengine::test::TestTempDir::write(backups() / next, "kept");
    EXPECT_NE(fs::path(TerrainMapUtils::makeEditableTexturePath(project.get(), scene->id, terrainEntity, TerrainMapRef(TerrainMapTarget::HeightMap))).filename().string(), next);

    fs::last_write_time(backups() / name, old);
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    EXPECT_FALSE(fs::exists(backups() / name)) << "kept past its time";
    EXPECT_TRUE(fs::exists(backups() / "terrain_edit_9_9_height_1 (1).png")) << "deleted by the time it was painted";
}

// A folder that cannot be written: the file stays
TEST_F(TerrainMapCleanupTest, AFileThatCannotBeMovedStays) {
    const fs::path stray = strayMap("terrain_edit_9_9_height_1.png");
    jasperengine::test::TestTempDir::write(fs::path(stray) += ".meta", "meta");
    fs::create_directories(backups().parent_path());
    jasperengine::test::TestTempDir::write(backups(), "a file in the folder's place");
    closeAgain();
    EXPECT_TRUE(fs::exists(stray));
    EXPECT_TRUE(fs::exists(fs::path(stray) += ".meta"));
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
