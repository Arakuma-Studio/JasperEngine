// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// App::reportLoadingProgress: the loading UI a long project load pumps between its steps.
// App::beforeFrame: what a project that opened needs before its first frame runs a call.

#include "App.h"
#include "Backend.h"
#include "Platform.h"
#include "Project.h"
#include "subsystem/MeshSystem.h"
#include "support/ManualClock.h"
#include "support/SystemTestAccess.h"
#include "support/TestTempDir.h"
#include "support/TwoPartGltf.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace jasperengine::editor {
    struct AppTestAccess {
        static void endLoading(App& app) { app.projectLoading = false; }
    };
}

namespace AppLoadingTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

TEST(AppLoading, ASlowProgressFrameLeavesTheLoadWorkTime) {
    App& app = Backend::getApp();
    // the test binary's App never finishes a startup load
    ASSERT_TRUE(app.isProjectLoading());
    using std::chrono::milliseconds;
    // The test App and its last progress frame survive --gtest_repeat.
    static std::chrono::nanoseconds now = std::chrono::seconds(1);
    int frames = 0;
    struct PumpReset {
        App& app;
        ~PumpReset() {
            app.setLoadingPump(nullptr);
            loadtiming::setClockForTest(nullptr);
        }
    } reset{app};
    loadtiming::setClockForTest([] { return now.count(); });
    app.setLoadingPump([&](bool) {
        ++frames;
        now += milliseconds(50);  // software rendering took longer than the interval
    });
    // The load gets the entire 33 ms after a frame finishes, even when it reports continuously.
    for (int frame = 1; frame <= 4; ++frame) {
        app.reportLoadingProgress();
        ASSERT_EQ(frames, frame);
        app.reportLoadingProgress();
        EXPECT_EQ(frames, frame);
        now += milliseconds(32);
        app.reportLoadingProgress();
        EXPECT_EQ(frames, frame);
        now += milliseconds(1);
    }
}

// In a child process: the App opens a project
void opensAProjectWithAScaledModel(const std::filesystem::path& dir) {
    App& app = Backend::getApp();
    Project* project = app.getProject();
    editor::Platform platform(project);
    // the test binary's engine is TestMain's: this System is swapped in
    SystemTestAccess::swap(&platform);
    if (!project->loadProject(dir, false)) std::_Exit(2);
    AppTestAccess::endLoading(app);
    if (MeshSystem::isModelCookPending("scaled.gltf")) std::_Exit(3);
    app.beforeFrame();
    const bool waits = MeshSystem::isModelCookPending("scaled.gltf");
    // without its static destructors: its jobs may still read the App
    std::_Exit(waits ? 0 : 4);
}

// A call can open a scene in the first frame of its project, and that frame already draws it: a model whose
// import Scale Factor its cook applies waits for the cook by then, instead of loading at its source's size
TEST(AppLoadingDeathTest, AModelWaitsForItsCookFromTheFirstFrameOfItsProject) {
    jasperengine::test::TestTempDir dir{"app-loading-scaled"};
    std::ofstream(dir.path() / "project.yaml") << "name: scaled\nassetsDir: assets\n";
    jasperengine::editor::test::writeTwoPartGltf(dir.path() / "assets", "scaled");
    std::ofstream(dir.path() / "assets" / "scaled.gltf.meta") << "metaVersion: 1\nguid: 0123456789abcdef0123456789abcdef\nimport:\n  modelImporter:\n    version: 1\n    scaleFactor: 100\n";
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(opensAProjectWithAScaledModel(dir.path()), ::testing::ExitedWithCode(0), "");
}

}  // namespace AppLoadingTest_cpp
