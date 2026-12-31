// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Android's UI thread waiting for the game when it leaves the screen
// (engine/platform/android/LifecycleWaits.h) and when it starts (ProjectStart.h), with a stand-in for
// the glue's android_app. Plain C++ and pthreads, so it runs on any host that has them.

#ifndef _WIN32

#include "LifecycleWaits.h"
#include "ProjectStart.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace AndroidLifecycleWaitsTest_cpp {

using namespace jasperengine::android;
using namespace std::chrono_literals;

namespace {

    enum Command : int8_t { TERM_WINDOW = 1, PAUSE, STOP, SAVE_STATE, DESTROY };

    // long enough that a game that answers always does so in time; the tests with a stuck game wait
    // for all of a short one
    constexpr std::chrono::milliseconds LONG = 60s;
    constexpr std::chrono::milliseconds SHORT = 20ms;

    // the members of the glue's android_app that the waits use, and the glue's side of the game's thread
    struct FakeApp {
        pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
        pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
        int* window = nullptr;
        int* pendingWindow = nullptr;
        int activityState = 0;
        int stateSaved = 0;
        int destroyed = 0;
        void* savedState = nullptr;
        size_t savedStateSize = 0;
        int msgread = -1;
        int msgwrite = -1;

        int surface = 0;
        std::vector<int> handled;

        FakeApp() {
            int ends[2] = {-1, -1};
            EXPECT_EQ(pipe(ends), 0);
            msgread = ends[0];
            msgwrite = ends[1];
            window = pendingWindow = &surface;
        }
        ~FakeApp() {
            std::free(savedState);
            close(msgread);
            close(msgwrite);
        }

        // android_app_destroy, once android_main has returned
        void endRun() {
            pthread_mutex_lock(&mutex);
            destroyed = 1;
            pthread_cond_broadcast(&cond);
            pthread_mutex_unlock(&mutex);
        }

        // android_app_pre_exec_cmd, the engine's handler and android_app_post_exec_cmd for one command
        void handleNext() {
            int8_t command = 0;
            ASSERT_EQ(read(msgread, &command, 1), 1);
            if (command == SAVE_STATE) {
                savedState = strdup("state");
                savedStateSize = 5;
            }
            pthread_mutex_lock(&mutex);
            handled.push_back(command);
            if (command == TERM_WINDOW) window = nullptr;
            if (command == PAUSE || command == STOP) activityState = command;
            if (command == SAVE_STATE) stateSaved = 1;
            pthread_cond_broadcast(&cond);
            pthread_mutex_unlock(&mutex);
        }
    };

}

TEST(AndroidLifecycleWaits, TheWindowsEndWaitsForAGameThatReadsItsCommands) {
    FakeApp app;
    bool kept = false;
    std::thread game([&app] { app.handleNext(); });
    EXPECT_TRUE(endWindow(&app, TERM_WINDOW, LONG, [&kept] { kept = true; }));
    EXPECT_EQ(app.window, nullptr);
    EXPECT_FALSE(kept);
    game.join();
}

TEST(AndroidLifecycleWaits, TheWindowsEndLeavesAGameInALongFrameAndKeepsItsWindow) {
    FakeApp app;
    int* kept = nullptr;
    EXPECT_FALSE(endWindow(&app, TERM_WINDOW, SHORT, [&] { kept = app.window; }));
    EXPECT_EQ(kept, &app.surface);
    EXPECT_EQ(app.window, &app.surface) << "the game has not read the command yet";
    app.handleNext(); // the frame ends
    EXPECT_EQ(app.handled, std::vector<int>{TERM_WINDOW});
    EXPECT_EQ(app.window, nullptr);
}

TEST(AndroidLifecycleWaits, AWindowThatHasEndedIsNotEndedAgain) {
    FakeApp app;
    app.window = app.pendingWindow = nullptr;
    EXPECT_TRUE(endWindow(&app, TERM_WINDOW, LONG, [] { ADD_FAILURE() << "nothing to keep"; }));
    ASSERT_TRUE(postCommand(&app, PAUSE));
    app.handleNext();
    EXPECT_EQ(app.handled, std::vector<int>{PAUSE});
}

TEST(AndroidLifecycleWaits, TheStopWaitsUntilThePauseBeforeItIsHandled) {
    FakeApp app;
    ASSERT_TRUE(postCommand(&app, PAUSE));
    std::thread game([&app] {
        app.handleNext();
        app.handleNext();
    });
    EXPECT_TRUE(stopActivity(&app, STOP, LONG));
    game.join();
    EXPECT_EQ(app.handled, (std::vector<int>{PAUSE, STOP}));
}

TEST(AndroidLifecycleWaits, TheStopLeavesAGameInALongFrame) {
    FakeApp app;
    EXPECT_FALSE(stopActivity(&app, STOP, SHORT));
    app.handleNext();
    EXPECT_EQ(app.activityState, STOP);
}

TEST(AndroidLifecycleWaits, TheStateIsHandedOverOnceTheGameSavedIt) {
    FakeApp app;
    std::string given;
    std::thread game([&app] { app.handleNext(); });
    EXPECT_TRUE(saveState(&app, SAVE_STATE, LONG, [&given](const char* data, size_t size) { given.assign(data, size); }));
    game.join();
    EXPECT_EQ(given, "state");
    EXPECT_EQ(app.savedState, nullptr);
    EXPECT_EQ(app.savedStateSize, 0u);
}

TEST(AndroidLifecycleWaits, TheDestroyWaitsForTheEndOfTheRun) {
    FakeApp app;
    std::thread game([&app] {
        app.handleNext();
        app.endRun();
    });
    EXPECT_TRUE(endRun(&app, DESTROY, LONG));
    game.join();
    EXPECT_EQ(app.handled, std::vector<int>{DESTROY});
}

TEST(AndroidLifecycleWaits, TheDestroyLeavesAGameInItsStartAndItsEndIsWaitedForElsewhere) {
    FakeApp app;
    EXPECT_FALSE(endRun(&app, DESTROY, SHORT));
    EXPECT_FALSE(endRun(&app, DESTROY, 0ms));
    std::atomic<bool> over{false};
    std::thread waiter([&app, &over] {
        waitForRunEnd(&app);
        EXPECT_TRUE(over) << "the glue would free what the game still uses";
    });
    app.handleNext(); // the project has started; the run ends
    over = true;
    app.endRun();
    waiter.join();
}

TEST(AndroidLifecycleWaits, ALateStateIsLeftToTheGlue) {
    FakeApp app;
    EXPECT_FALSE(saveState(&app, SAVE_STATE, SHORT, [](const char*, size_t) { ADD_FAILURE() << "no state yet"; }));
    app.handleNext();
    EXPECT_EQ(app.stateSaved, 1);
    EXPECT_NE(app.savedState, nullptr) << "android_app_post_exec_cmd frees it at APP_CMD_RESUME";
}

// The project starts once, with what the engine was told before it handed over in order; later
// commands are not held
TEST(AndroidProjectStart, TheProjectHearsWhatCameBeforeItInOrder) {
    ProjectStart project;
    std::vector<int> events;
    const auto start = [&] { events.push_back(0); };
    const auto handle = [&](int32_t command) {
        EXPECT_TRUE(project.started());
        events.push_back(command);
    };
    EXPECT_TRUE(project.hold(PAUSE));
    EXPECT_TRUE(project.hold(STOP));
    EXPECT_FALSE(project.started());
    project.start(start, handle);
    EXPECT_FALSE(project.hold(PAUSE));
    project.start(start, handle);
    EXPECT_EQ(events, (std::vector<int>{0, PAUSE, STOP}));
}

} // namespace AndroidLifecycleWaitsTest_cpp

#endif
