// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The linked-folder walk of the assets, Lua and shader sources (Exporter::walkTree, S68): a folder
// it cannot list fails the export, named (export-pipeline 5.2), never a folder shipped in part;
// a missing assets folder ships none.
//
// And the build's first step, its wait for the model cooks a reimport's reload needs (#1138).

#include "Exporter.h"
#include "Project.h"

#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace ExportTreeWalkTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

TEST(ExportTreeWalk, ASubfolderItCannotListFailsTheWalk) {
    TestTempDir dir("export-tree-walk");
    TestTempDir::write(dir / "assets/a/one.png", "png");
    TestTempDir::write(dir / "assets/b/two.png", "png");
    Exporter exporter;
    std::vector<std::string> visited;
    std::error_code ec;
    ExporterTestAccess::walkTree(exporter, dir / "assets",
        [&](const fs::directory_entry&, const fs::path& relPath, bool isDirectory, const fs::path&) {
            visited.push_back(relPath.generic_string());
            // listed, then a file put in its place before it is entered: ENOTDIR
            if (isDirectory && relPath == "a") {
                fs::remove_all(dir / "assets/a");
                TestTempDir::write(dir / "assets/a", "now a file");
            }
            return ExporterTestAccess::TreeStep::Enter;
        }, ec);
    EXPECT_TRUE(ec) << "the walk failed";
    EXPECT_EQ(ExporterTestAccess::treeListFailure(exporter).filename(), "a");
    ASSERT_FALSE(visited.empty());
    EXPECT_EQ(visited.back(), "a") << "nothing is visited after the folder it could not list";
}

// Git keeps no empty folder: a clone of a project whose assets folder held nothing has none
// (tools/fixtures/html-ui). Its build ships no assets instead of failing (red: "Assets directory
// does not exist").
TEST(ExportTreeWalk, AMissingAssetsFolderShipsNoAssets) {
    TestTempDir dir("export-tree-walk-no-assets");
    TestTempDir::write(dir / "game/project.yaml", "name: NoAssets\nassetsDir: assets\nluaDir: scripts\n");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    ASSERT_FALSE(fs::exists(dir / "game/assets"));
    Exporter exporter;
    std::string error;
    EXPECT_TRUE(ExporterTestAccess::copyAssets(exporter, &project, dir / "export", error)) << error;
    EXPECT_TRUE(fs::is_directory(dir / "export/project/assets"));
    EXPECT_TRUE(fs::is_empty(dir / "export/project/assets"));
    EXPECT_FALSE(fs::exists(dir / "game/assets")) << "the export writes nothing into the project";
}

// The editor's own atomic write in flight (io/AtomicFile.h, ".<name>.<pid>-<n>.je-tmp") is renamed
// over its file a moment later: the walk never hands it to the copy (a game port's export failed
// "Failed to copy .../.p09.png.meta.7850-1782.je-tmp ...: No such file or directory").
TEST(ExportTreeWalk, AnAtomicWriteInFlightIsNotVisited) {
    TestTempDir dir("export-tree-walk-temp");
    TestTempDir::write(dir / "assets/notes/p09.png", "png");
    TestTempDir::write(dir / "assets/notes/.p09.png.meta.7850-1782.je-tmp", "half a meta");
    TestTempDir::write(dir / "assets/.project.yaml.7850-3.je-tmp", "half a project");
    Exporter exporter;
    std::vector<std::string> visited;
    std::error_code ec;
    ExporterTestAccess::walkTree(exporter, dir / "assets",
        [&](const fs::directory_entry&, const fs::path& relPath, bool, const fs::path&) {
            visited.push_back(relPath.generic_string());
            return ExporterTestAccess::TreeStep::Enter;
        }, ec);
    EXPECT_FALSE(ec) << ec.message();
    std::sort(visited.begin(), visited.end());
    EXPECT_EQ(visited, (std::vector<std::string>{"notes", "notes/p09.png"}));
}

TEST(ExportTreeWalk, TheAssetsCopyShipsNoAtomicWriteInFlight) {
    TestTempDir dir("export-tree-walk-temp-copy");
    TestTempDir::write(dir / "game/project.yaml", "name: TempSibling\nassetsDir: assets\nluaDir: scripts\n");
    TestTempDir::write(dir / "game/assets/Textures/notes/p09.png", "png");
    TestTempDir::write(dir / "game/assets/Textures/notes/data.txt", "text");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    // written once the project is open, as the editor's save would be
    TestTempDir::write(dir / "game/assets/Textures/notes/.data.txt.7850-1782.je-tmp", "half a save");
    Exporter exporter;
    std::string error;
    EXPECT_TRUE(ExporterTestAccess::copyAssets(exporter, &project, dir / "export", error)) << error;
    EXPECT_TRUE(fs::exists(dir / "export/project/assets/Textures/notes/data.txt"));
    EXPECT_FALSE(fs::exists(dir / "export/project/assets/Textures/notes/.data.txt.7850-1782.je-tmp")) << "never shipped";
}

// The native plugins' sources and the editor-only scripts never ship, whatever form the walk's paths have.
// Red before on Windows (the walk's long form, \\?\C:\..., is below no plain path) and, for a project opened
// through a link, everywhere: both were in the build, a plugin's keys file too
TEST(ExportTreeWalk, NativePluginsAndEditorScriptsStayOutOfTheTrees) {
    TestTempDir dir("export-tree-walk-plugins");
    TestTempDir::write(dir / "game/project.yaml", "name: Plugins\nassetsDir: .\nluaDir: .\n");
    TestTempDir::write(dir / "game/plugins/native/android/Ads.kt", "object Ads");
    TestTempDir::write(dir / "game/plugins/native/android/google-services.json", "{}");
    TestTempDir::write(dir / "game/Editor/Menu.lua", "---@menu Tools/Say\nfunction say() end\n");
    TestTempDir::write(dir / "game/Editor/Runtime.lua", "return 1\n");
    TestTempDir::write(dir / "game/art/note.txt", "shipped");
    std::vector<fs::path> opened{dir / "game"};
    // (Windows makes a link only for a user who may)
    std::error_code linkError;
    fs::create_directory_symlink(dir / "game", dir / "linked", linkError);
    if (!linkError) opened.push_back(dir / "linked");
    for (const fs::path& path : opened) {
        const fs::path target = dir / ("export-" + path.filename().string());
        // what an older editor's export left in the folder goes too
        TestTempDir::write(target / "project/assets/plugins/native/android/Ads.kt", "object Ads");
        TestTempDir::write(target / "project/lua/Editor/Menu.lua", "old");
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(path, false)) << path;
        Exporter exporter;
        std::string error;
        EXPECT_TRUE(ExporterTestAccess::copyLuaAndAssets(exporter, &project, target, error)) << error;
        EXPECT_FALSE(fs::exists(target / "project/assets/plugins/native")) << path;
        EXPECT_FALSE(fs::exists(target / "project/lua/plugins")) << path;
        for (const char* tree : {"assets", "lua"}) EXPECT_FALSE(fs::exists(target / "project" / tree / "Editor/Menu.lua")) << path << " " << tree;
        EXPECT_TRUE(fs::exists(target / "project/lua/Editor/Runtime.lua")) << path;
        EXPECT_TRUE(fs::exists(target / "project/assets/art/note.txt")) << path;
    }
}

// With the project itself as the Lua folder, the data files scripts read ship with them, but not those of
// plugins/native. Red before: google-services.json was in the game's Lua folder, on every platform
TEST(ExportTreeWalk, NativePluginDataStaysOutOfTheLuaTree) {
    TestTempDir dir("export-tree-walk-plugin-data");
    TestTempDir::write(dir / "game/project.yaml", "name: PluginData\nassetsDir: assets\nluaDir: .\n");
    TestTempDir::write(dir / "game/assets/note.txt", "an asset");
    const std::vector<std::string> data{"plugins/native/android/google-services.json", "plugins/native/Ads/ios/settings.json", "plugins/native/Ads/notes.txt"};
    const std::vector<std::string> shipped{"plugins/native/Ads/mocks/Ads.lua", "main.lua", "data/levels.json", "plugins/table.json"};
    for (const std::string& file : data) TestTempDir::write(dir / "game" / file, "{}");
    for (const std::string& file : shipped) TestTempDir::write(dir / "game" / file, "{}");
    // one file named in a string, one only in a comment
    TestTempDir::write(dir / "game/main.lua", "-- see plugins/native/Ads/notes.txt first\nlocal path = \"lua://plugins/native/Ads/ios/settings.json\"\n");
    TestTempDir::write(dir / "game/plugins/native/Ads/plugin.yaml", "name: Ads\n");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    // a new folder, then one an older editor's export left them in
    for (const char* name : {"new", "again"}) {
        const fs::path lua = dir / name / "project/lua";
        if (std::string(name) == "again") {
            for (const std::string& file : data) TestTempDir::write(lua / file, "{}");
        }
        Exporter exporter;
        std::string error;
        EXPECT_TRUE(ExporterTestAccess::copyLuaAndAssets(exporter, &project, dir / name, error)) << error;
        for (const std::string& file : data) EXPECT_FALSE(fs::exists(lua / file)) << name << ": " << file;
        for (const std::string& file : shipped) EXPECT_TRUE(fs::exists(lua / file)) << name << ": " << file;
        const ExportResult result = exporter.getResult();
        ASSERT_EQ(result.notes.size(), 1u) << name;
        for (const std::string& file : data) EXPECT_NE(result.notes[0].find(file), std::string::npos) << result.notes[0];
        EXPECT_NE(result.notes[0].find("move it to a folder outside plugins/native"), std::string::npos) << result.notes[0];
        ASSERT_EQ(result.warnings.size(), 1u) << name;
        EXPECT_EQ(result.warnings[0].code, "W-NATIVE-PLUGIN-DATA");
        EXPECT_EQ(result.warnings[0].message.rfind("main.lua names plugins/native/Ads/ios/settings.json,", 0), 0u) << result.warnings[0].message;
    }
}

// #1138: a build started while a reimported model's reload waits for its model cook waits for that cook
// before it reloads the scenes' models (flushFbxReloads): its progress says how many, it does not go
// on while one is pending, and it returns once none is, or when the export is cancelled
TEST(ExportModelCookWait, WaitsForPendingModelCooksAndStopsOnCancel) {
    auto until = [](const std::function<bool()>& state) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!state() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return state();
    };
    std::atomic<int> waiting{2};
    std::atomic<int> asked{0};
    std::atomic<bool> returned{false};
    auto count = [&]() {
        asked++;
        return waiting.load();
    };

    Exporter exporter;
    std::thread build([&]() {
        ExporterTestAccess::waitForModelCooks(exporter, count);
        returned = true;
    });
    EXPECT_TRUE(until([&]() { return exporter.getProgress().currentStep == "Waiting for 2 model cook(s)..."; }))
        << exporter.getProgress().currentStep;
    const int before = asked.load();
    EXPECT_TRUE(until([&]() { return asked.load() >= before + 3; }));
    EXPECT_FALSE(returned.load()) << "it does not go on while a cook is pending";
    waiting = 1;
    EXPECT_TRUE(until([&]() { return exporter.getProgress().currentStep == "Waiting for 1 model cook(s)..."; }))
        << exporter.getProgress().currentStep;
    waiting = 0;
    EXPECT_TRUE(until([&]() { return returned.load(); })) << "it goes on once no cook is pending";
    build.join();

    // a cancelled export stops waiting
    Exporter cancelled;
    waiting = 3;
    returned = false;
    std::thread stopped([&]() {
        ExporterTestAccess::waitForModelCooks(cancelled, count);
        returned = true;
    });
    EXPECT_TRUE(until([&]() { return cancelled.getProgress().currentStep == "Waiting for 3 model cook(s)..."; }))
        << cancelled.getProgress().currentStep;
    cancelled.cancelExport();
    EXPECT_TRUE(until([&]() { return returned.load(); })) << "a cancel ends the wait";
    stopped.join();

    // nothing pending: no wait and no progress line
    Exporter idle;
    ExporterTestAccess::waitForModelCooks(idle, []() { return 0; });
    EXPECT_EQ(idle.getProgress().currentStep, "");
}

}  // namespace ExportTreeWalkTest_cpp
