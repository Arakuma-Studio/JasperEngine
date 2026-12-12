// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "player/RunControl.h"
#include "debug/ConsoleCommands.h"
#include "io/AtomicFile.h"
#include "Engine.h"
#include "Log.h"
#include "TempDir.h"

#include <fstream>
#include <string>
#include <vector>

namespace RunControlTest_cpp {

using namespace jasperengine;
using namespace jasperengine::player;

namespace {

    struct RunControlFixture : public ::testing::Test {
        void TearDown() override { RunControl::reset(); }
    };

    // no shader is being created: these tests draw no real frames, so the GPU creation an earlier
    // GPU suite left pending would never finish and hold every screenshot (S32)
    bool gpuIdle() { return true; }

    // configure, with the GPU creation reported idle (configure forgets any probe)
    void configureIdle(const LaunchOptions& options) {
        RunControl::configure(options);
        RunControl::setGpuCreationIdleProbe(&gpuIdle);
    }

    // a 2x2 frame: red, green / blue, white
    FrameReader fakeFrame(int* reads) {
        return [reads](std::vector<uint8_t>& rgba, int& width, int& height, std::string&) {
            (*reads)++;
            width = 2;
            height = 2;
            rgba = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 0};
            return true;
        };
    }

}

TEST_F(RunControlFixture, InactiveWithoutFrameOptions) {
    LaunchOptions options;
    options.headless = true;
    configureIdle(options);
    EXPECT_FALSE(RunControl::isActive());
    EXPECT_FALSE(RunControl::wantsOffscreenFrame());
    EXPECT_EQ(RunControl::finish(), EXIT_OK);
}

TEST_F(RunControlFixture, QuitsAfterExactlyNFrames) {
    LaunchOptions options;
    options.quitAfter = 120;
    configureIdle(options);
    for (int frame = 1; frame <= 119; frame++) {
        RunControl::frameDrawn(false, {});
        ASSERT_FALSE(RunControl::quitRequested()) << frame;
    }
    RunControl::frameDrawn(false, {});
    EXPECT_TRUE(RunControl::quitRequested());
    EXPECT_EQ(RunControl::countedFrames(), 120u);
    EXPECT_EQ(RunControl::finish(), EXIT_OK);
}

TEST_F(RunControlFixture, AfterReadyCountsFromTheReadyFrame) {
    LaunchOptions options;
    options.afterReady = true;
    options.quitAfter = 3;
    configureIdle(options);
    EXPECT_TRUE(RunControl::wantsReadySignal());
    for (int i = 0; i < 50; i++) RunControl::frameDrawn(false, {});
    EXPECT_EQ(RunControl::countedFrames(), 0u);
    RunControl::frameDrawn(true, {});
    EXPECT_EQ(RunControl::countedFrames(), 1u);
    RunControl::frameDrawn(true, {});
    EXPECT_FALSE(RunControl::quitRequested());
    RunControl::frameDrawn(true, {});
    EXPECT_TRUE(RunControl::quitRequested());
}

TEST_F(RunControlFixture, ReadyTimeoutExitsSix) {
    LaunchOptions options;
    options.afterReady = true;
    options.readyTimeout = 0.001;
    configureIdle(options);
    RunControl::engineStarted();
    // (two clock reads a few hundred ns apart are under any timeout: the wait has to pass)
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    RunControl::frameDrawn(false, {});
    EXPECT_TRUE(RunControl::quitRequested());
    EXPECT_EQ(RunControl::finish(), EXIT_NOT_READY);
}

TEST_F(RunControlFixture, ScreenshotAtItsFrameIsAnOpaquePng) {
    test::TempDir dir;
    LaunchOptions options;
    options.quitAfter = 5;
    options.screenshotFrame = 3;
    options.screenshot = dir.path() / "shot.png";
    configureIdle(options);
    int reads = 0;
    std::vector<bool> offscreen;
    for (int frame = 1; frame <= 5; frame++) {
        const bool wanted = RunControl::wantsOffscreenFrame();
        offscreen.push_back(wanted);
        RunControl::frameDrawn(false, wanted ? fakeFrame(&reads) : FrameReader());
    }
    EXPECT_EQ(offscreen, (std::vector<bool>{false, false, true, false, false}));
    EXPECT_EQ(reads, 1);
    const std::string png = dir.read("shot.png");
    ASSERT_GT(png.size(), 8u);
    EXPECT_EQ(png.substr(1, 3), "PNG");
    EXPECT_EQ(RunControl::finish(), EXIT_OK);
}

TEST_F(RunControlFixture, ScreenshotDefaultsToTheLastFrame) {
    test::TempDir dir;
    LaunchOptions options;
    options.quitAfter = 4;
    options.screenshot = dir.path() / "last.png";
    configureIdle(options);
    int reads = 0;
    for (int frame = 1; frame <= 4; frame++) {
        const bool wanted = RunControl::wantsOffscreenFrame();
        EXPECT_EQ(wanted, frame == 4) << frame;
        RunControl::frameDrawn(false, wanted ? fakeFrame(&reads) : FrameReader());
    }
    EXPECT_EQ(reads, 1);
    EXPECT_TRUE(dir.exists("last.png"));
}

// --screenshot-at (#989): the player's own frames at wall-clock times since launch, whatever the
// window (none headless): every time passed is written from the next offscreen frame, a later one
// waits for its time, and the run draws offscreen while one is pending
TEST_F(RunControlFixture, TimedScreenshotsAreThePlayersFramesAtTheirTimes) {
    test::TempDir dir;
    LaunchOptions options;
    options.headless = true;
    options.screenshotsAt = {0.0, 0.0, 0.05, 1000.0};
    options.screenshotDir = dir.path();
    configureIdle(options);
    EXPECT_TRUE(RunControl::isActive());
    EXPECT_TRUE(RunControl::wantsScreenshot()) << "drawn offscreen from the first frame";
    // a frame drawn on screen (no reader) writes nothing: the next offscreen one does
    RunControl::frameDrawn(false, FrameReader());
    EXPECT_FALSE(dir.exists("at-0.png"));
    int reads = 0;
    ASSERT_TRUE(RunControl::wantsOffscreenFrame());
    RunControl::frameDrawn(false, fakeFrame(&reads));
    EXPECT_EQ(reads, 1) << "one read for every shot due";
    EXPECT_TRUE(dir.exists("at-0.png"));
    EXPECT_TRUE(dir.exists("at-1.png"));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    ASSERT_TRUE(RunControl::wantsOffscreenFrame());
    RunControl::frameDrawn(false, fakeFrame(&reads));
    const std::string png = dir.read("at-2.png");
    ASSERT_GT(png.size(), 8u);
    EXPECT_EQ(png.substr(1, 3), "PNG");
    EXPECT_FALSE(RunControl::wantsOffscreenFrame()) << "1000 s is not due";
    EXPECT_TRUE(RunControl::wantsScreenshot()) << "still pending";
    RunControl::frameDrawn(false, fakeFrame(&reads));
    EXPECT_FALSE(dir.exists("at-3.png"));
    EXPECT_EQ(reads, 2) << "no read while nothing is due";
    // a run stopped before a shot is not a failed run: the caller reports the missing shot
    EXPECT_EQ(RunControl::finish(), EXIT_OK);
}

namespace {
    // shaders still being created for the first frames asked (spec S32)
    int pendingProbes = 0;
    bool creationIdleAfterProbes() { return pendingProbes-- <= 0; }
}

// the screenshot's frame comes with shaders still being created off the render thread (S32): the
// game is held, the frames drawn meanwhile are not counted, and the capture (and the quit after
// it) wait until the creation is over, as the editor's screenshots do: the image is the frame's
TEST_F(RunControlFixture, ScreenshotWaitsForPendingGpuCreation) {
    test::TempDir dir;
    LaunchOptions options;
    options.quitAfter = 3;
    options.screenshot = dir.path() / "waited.png";
    RunControl::configure(options);
    pendingProbes = 3;
    RunControl::setGpuCreationIdleProbe(&creationIdleAfterProbes);
    const bool heldBefore = Engine::areGameEventsPaused();
    int reads = 0;
    for (int frame = 1; frame <= 3; frame++) {
        const bool wanted = RunControl::wantsOffscreenFrame();
        RunControl::frameDrawn(false, wanted ? fakeFrame(&reads) : FrameReader());
    }
    EXPECT_FALSE(dir.exists("waited.png")) << "captured while shaders were still being created";
    EXPECT_FALSE(RunControl::quitRequested()) << "quit before the screenshot";
    EXPECT_TRUE(Engine::areGameEventsPaused()) << "the game is held while the capture waits";
    int drawn = 0;
    while (!RunControl::quitRequested() && drawn < 10) {
        ASSERT_TRUE(RunControl::wantsOffscreenFrame()) << "the waiting frames draw offscreen";
        RunControl::frameDrawn(false, fakeFrame(&reads));
        drawn++;
    }
    EXPECT_EQ(drawn, 3) << "two more frames pending, the third idle";
    EXPECT_TRUE(dir.exists("waited.png"));
    EXPECT_EQ(reads, 1);
    EXPECT_EQ(RunControl::countedFrames(), 3u) << "the waiting frames are not counted";
    EXPECT_EQ(Engine::areGameEventsPaused(), heldBefore) << "the game is released after the capture";
    EXPECT_EQ(RunControl::finish(), EXIT_OK);
    RunControl::setGpuCreationIdleProbe(nullptr);
}

TEST_F(RunControlFixture, FailedCaptureExitsFour) {
    test::TempDir dir;
    LaunchOptions options;
    options.quitAfter = 1;
    options.screenshot = dir.path() / "x.png";
    configureIdle(options);
    RunControl::frameDrawn(false, [](std::vector<uint8_t>&, int&, int&, std::string& error) {
        error = "no GPU";
        return false;
    });
    EXPECT_EQ(RunControl::finish(), EXIT_SCREENSHOT_FAILED);
}

// --screenshot over an earlier run's image: a write that fails leaves that image whole
TEST_F(RunControlFixture, ScreenshotThatFailsToWriteKeepsTheEarlierImage) {
    test::TempDir dir;
    const std::filesystem::path shot = dir.write("shot.png", "the earlier image");
    LaunchOptions options;
    options.quitAfter = 1;
    options.screenshot = shot;
    configureIdle(options);
    io::setAtomicFileFaultInjector([](std::string_view step, const std::filesystem::path&) -> std::error_code {
        return step == "rename" ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
    });
    int reads = 0;
    RunControl::frameDrawn(false, fakeFrame(&reads));
    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_EQ(reads, 1);
    EXPECT_EQ(dir.read("shot.png"), "the earlier image");
    EXPECT_EQ(RunControl::finish(), EXIT_SCREENSHOT_FAILED);
}

TEST_F(RunControlFixture, ScreenshotNeverTakenExitsFour) {
    test::TempDir dir;
    LaunchOptions options;
    options.quitAfter = 10;
    options.screenshot = dir.path() / "x.png";
    configureIdle(options);
    RunControl::frameDrawn(false, {});
    EXPECT_EQ(RunControl::finish(), EXIT_SCREENSHOT_FAILED);
}

TEST_F(RunControlFixture, FailOnErrorExitsThree) {
    LaunchOptions options;
    options.failOnError = true;
    options.quitAfter = 2;
    configureIdle(options);
    RunControl::engineStarted();
    RunControl::frameDrawn(false, {});
    Log::error("a deliberate test error (RunControlFixture.FailOnErrorExitsThree)");
    RunControl::frameDrawn(false, {});
    EXPECT_EQ(RunControl::finish(), EXIT_ERROR_LOGGED);
}

TEST_F(RunControlFixture, FirstQuitCodeWins) {
    LaunchOptions options;
    options.quitAfter = 100;
    configureIdle(options);
    RunControl::requestQuit(7);
    RunControl::requestQuit(0);
    EXPECT_EQ(RunControl::finish(), 7);
}

// --after-ready --fixed-fps: the game's update events wait for the ready frame, so every run's
// frames are the same whatever the frames before ready took (S30 AC1's goldens)
TEST_F(RunControlFixture, FixedFpsAfterReadyHoldsGameEventsUntilReady) {
    LaunchOptions options;
    options.afterReady = true;
    options.fixedFps = 60.0;
    options.quitAfter = 5;
    configureIdle(options);
    RunControl::engineStarted();
    EXPECT_TRUE(Engine::areGameEventsPaused());
    RunControl::frameDrawn(false, {});
    EXPECT_TRUE(Engine::areGameEventsPaused());
    RunControl::frameDrawn(true, {});
    EXPECT_FALSE(Engine::areGameEventsPaused());
    RunControl::reset();
    Engine::setFixedDeltatime(0.0);

    // without --after-ready nothing is held
    options.afterReady = false;
    configureIdle(options);
    RunControl::engineStarted();
    EXPECT_FALSE(Engine::areGameEventsPaused());
    Engine::setFixedDeltatime(0.0);
}

// --command (dev-console-for-agents R16): nothing before the ready frame, then one line a frame in
// order, each result logged; the frames count from the one after the last command
TEST_F(RunControlFixture, CommandsRunAfterReadyOnePerFrame) {
    console::reset();
    console::setCommandsEnabled(true);
    std::vector<std::string> ran;
    console::CommandSpec give;
    give.name = "give";
    give.maxArgs = 2;
    give.run = [&ran](console::Call& call) { ran.push_back("give " + call.words()[0]); };
    ASSERT_TRUE(console::add(give));
    LaunchOptions options;
    options.commands = {"give gold", "give gem"};
    options.quitAfter = 2;
    configureIdle(options);
    EXPECT_TRUE(RunControl::isActive());
    EXPECT_TRUE(RunControl::wantsReadySignal()) << "the commands wait for the ready line";
    for (int i = 0; i < 10; i++) RunControl::frameDrawn(false, {});
    EXPECT_TRUE(ran.empty()) << "not before ready";
    const uint64_t logged = Log::getLastId();
    RunControl::frameDrawn(true, {});
    EXPECT_EQ(ran, (std::vector<std::string>{"give gold"}));
    RunControl::frameDrawn(true, {});
    EXPECT_EQ(ran, (std::vector<std::string>{"give gold", "give gem"}));
    EXPECT_EQ(RunControl::countedFrames(), 0u) << "the command frames are not counted";
    bool reported = false;
    for (const LogEntry& entry : Log::getEntries(0, LOG_LEVELS_ALL, logged))
        reported = reported || entry.message == "[command] give gem: ok";
    EXPECT_TRUE(reported);
    RunControl::frameDrawn(true, {});
    EXPECT_FALSE(RunControl::quitRequested());
    RunControl::frameDrawn(true, {});
    EXPECT_TRUE(RunControl::quitRequested()) << "--quit-after counts from the last command";
    EXPECT_EQ(RunControl::finish(), EXIT_OK);
    console::reset();
}

// a command that is not ok logs an error (--fail-on-error: exit 3); commands off: exit 2
TEST_F(RunControlFixture, FailedCommandLogsAnError) {
    console::reset();
    console::setCommandsEnabled(true);
    LaunchOptions options;
    options.commands = {"nope"};
    options.failOnError = true;
    options.quitAfter = 1;
    configureIdle(options);
    RunControl::engineStarted();
    const uint64_t logged = Log::getLastId();
    RunControl::frameDrawn(true, {});
    RunControl::frameDrawn(true, {});
    bool reported = false;
    for (const LogEntry& entry : Log::getEntries(0, logLevelBit(LogLevel::Error), logged))
        reported = reported || entry.message.rfind("[command] nope: unknown (unknown command 'nope'", 0) == 0;
    EXPECT_TRUE(reported);
    EXPECT_EQ(RunControl::finish(), EXIT_ERROR_LOGGED);
    RunControl::reset();

    console::setCommandsEnabled(false);
    options.failOnError = false;
    configureIdle(options);
    RunControl::frameDrawn(false, {});
    EXPECT_TRUE(RunControl::quitRequested()) << "refused at the first frame, before ready";
    EXPECT_EQ(RunControl::finish(), EXIT_BAD_ARGUMENTS);
    bool refusal = false;
    for (const LogEntry& entry : Log::getEntries(0, logLevelBit(LogLevel::Error), logged))
        refusal = refusal || entry.message == commandsOffRefusal();
    EXPECT_TRUE(refusal);
    console::reset();
}

}  // namespace RunControlTest_cpp
