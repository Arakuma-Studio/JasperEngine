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
