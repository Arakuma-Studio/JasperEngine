// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include <game-activity/native_app_glue/android_native_app_glue.h>

#include <android/log.h>
#include <android/native_window.h>
#include <errno.h>
#include <jni.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <vector>

#include "LifecycleWaits.h"
#include "NativeEngine.h"
#include "util/EngineRunGuard.h"

extern "C" {
void android_main(struct android_app* state);
};

namespace {

    // MainActivity.isEngineDeferred(): set by the activity before its native side starts (it
    // decides in onCreate, before GameActivity starts this thread), so this thread reads the
    // value of its own instance
    bool engineDeferred(struct android_app* app) {
        JavaVM* vm = app->activity->vm;
        JNIEnv* env = nullptr;
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return false;
        bool deferred = false;
        jclass activityClass = env->GetObjectClass(app->activity->javaGameActivity);
        jmethodID method = env->GetMethodID(activityClass, "isEngineDeferred", "()Z");
        if (method) {
            deferred = env->CallBooleanMethod(app->activity->javaGameActivity, method) == JNI_TRUE;
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            deferred = false;
        }
        env->DeleteLocalRef(activityClass);
        vm->DetachCurrentThread();
        return deferred;
    }

    // The glue's onPause blocks the UI thread until this thread reads APP_CMD_PAUSE
    // (android_app_set_activity_state), so a frame stuck in the GPU driver (a swap waiting on a
    // slow GPU) held the UI thread past the window's focus loss, and Android raised an ANR
    // (#1274). The wait guarded nothing: the glue releases the UI thread as soon as the command is
    // read, before NativeEngine pauses, and the window stays valid until onSurfaceDestroyed, which
    // waits. The command keeps its place in the pipe, ahead of the stop and the window's end.
    void postPauseWithoutWaiting(GameActivity* activity) {
        auto* app = static_cast<struct android_app*>(activity->instance);
        if (!jasperengine::android::postCommand(app, APP_CMD_PAUSE)) {
            __android_log_print(ANDROID_LOG_ERROR, "JasperEngine", "could not post the pause to the native thread: %s",
                                strerror(errno));
        }
    }

    std::mutex keptWindowsMutex;
    std::vector<ANativeWindow*> keptWindows;

    std::chrono::milliseconds waitedSince(std::chrono::steady_clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    }

    std::atomic<bool> projectStarting{false};

    // the instance whose game did not answer in time as it left the screen, and as it came back (UI thread only)
    struct android_app* lateGame = nullptr;
    struct android_app* lateReturn = nullptr;

    std::chrono::milliseconds waitLimit(bool late = false) {
        return late || projectStarting ? std::chrono::milliseconds(0) : jasperengine::android::LIFECYCLE_WAIT_LIMIT;
    }

    void logLateGame(const char* callback, std::chrono::steady_clock::time_point start) {
        const auto waited = waitedSince(start);
        if (waited < jasperengine::android::LIFECYCLE_WAIT_LIMIT / 2) return; // it was given no time
        __android_log_print(ANDROID_LOG_WARN, "JasperEngine",
                            "[android] %s waited %d ms for the game, which is in a long frame, and went on without it",
                            callback, static_cast<int>(waited.count()));
    }

    // onStart, onResume and onNativeWindowCreated, one after the other: a game late for one gets no more for the next
    template <typename Wait>
    void returnWithLimit(const char* callback, GameActivity* activity, Wait wait) {
        auto* app = static_cast<struct android_app*>(activity->instance);
        const auto start = std::chrono::steady_clock::now();
        if (wait(app, waitLimit(app == lateReturn)))
            return;
        lateReturn = app;
        logLateGame(callback, start);
    }

    void startWithLimit(GameActivity* activity) {
        lateGame = lateReturn = nullptr; // (it came back since)
        returnWithLimit("onStart", activity, [](struct android_app* app, std::chrono::milliseconds limit) {
            return jasperengine::android::setActivityState(app, APP_CMD_START, limit);
        });
    }

    void resumeWithLimit(GameActivity* activity) {
        returnWithLimit("onResume", activity, [](struct android_app* app, std::chrono::milliseconds limit) {
            return jasperengine::android::setActivityState(app, APP_CMD_RESUME, limit);
        });
    }

    void beginWindowWithLimit(GameActivity* activity, ANativeWindow* window) {
        returnWithLimit("surfaceCreated", activity, [window](struct android_app* app, std::chrono::milliseconds limit) {
            return jasperengine::android::beginWindow(app, APP_CMD_TERM_WINDOW, APP_CMD_INIT_WINDOW, window, limit);
        });
        lateReturn = nullptr; // (the last of the three)
    }

    // Android has disconnected the window by then: what a late frame draws or swaps on it fails with an
    // EGL error, and the reference kept here holds its memory
    void endWindowWithLimit(GameActivity* activity, ANativeWindow* window) {
        const auto start = std::chrono::steady_clock::now();
        const bool ended = jasperengine::android::endWindow(
            static_cast<struct android_app*>(activity->instance), APP_CMD_TERM_WINDOW, waitLimit(), [window] {
                ANativeWindow_acquire(window);
                std::lock_guard<std::mutex> lock(keptWindowsMutex);
                keptWindows.push_back(window);
            });
        if (!ended) logLateGame("surfaceDestroyed", start);
    }

    void stopWithLimit(GameActivity* activity) {
        const auto start = std::chrono::steady_clock::now();
        if (!jasperengine::android::setActivityState(static_cast<struct android_app*>(activity->instance), APP_CMD_STOP,
                                                     waitLimit())) {
            lateGame = static_cast<struct android_app*>(activity->instance);
            logLateGame("onStop", start);
        }
    }

    void saveStateWithLimit(GameActivity* activity, SaveInstanceStateRecallback recallback, void* context) {
        const auto start = std::chrono::steady_clock::now();
        if (!jasperengine::android::saveState(
                static_cast<struct android_app*>(activity->instance), APP_CMD_SAVE_STATE, waitLimit(),
                [recallback, context](const char* data, size_t size) {
                    recallback(data, static_cast<int>(size), context);
                }))
            logLateGame("onSaveInstanceState", start);
    }

    // An instance without the engine until it is destroyed (MainActivity recreates it once the
    // run of the other instance has ended): the glue's commands are acknowledged, so the activity's
    // lifecycle on the UI thread never waits on this thread (android_native_app_glue.c's
    // android_app_set_activity_state and android_app_set_window block until they are), and its
    // input is dropped. Nothing is drawn: the window stays as the system made it.
    void runWithoutEngine(struct android_app* app) {
        app->onAppCmd = nullptr;
        while (!app->destroyRequested) {
            int events;
            struct android_poll_source* source = nullptr;
            // input is not signalled through the looper: emptied every 100 ms
            if (ALooper_pollOnce(100, nullptr, &events, (void**) &source) >= 0 && source != nullptr) {
                source->process(app, source);
            }
            struct android_input_buffer* input = android_app_swap_input_buffers(app);
            if (input != nullptr) {
                android_app_clear_motion_events(input);
                android_app_clear_key_events(input);
            }
            app->textInputState = 0;
        }
    }

}

void jasperengine::android::setProjectStarting(bool starting) {
    projectStarting = starting;
}

void jasperengine::android::releaseKeptWindows() {
    std::lock_guard<std::mutex> lock(keptWindowsMutex);
    for (ANativeWindow* window : keptWindows)
        ANativeWindow_release(window);
    keptWindows.clear();
}

// MainActivity.endProcessNative: the end of the process of a game that quit (End Process On Quit),
// once its engine run has ended. _exit, not exit: no C++ static destructor runs (a native game's
// global Scene, while the system's and the libraries' threads still live), no Java shutdown hook;
// the system records a self exit with status 0, not a crash
extern "C" JNIEXPORT void JNICALL
Java_com_jaspergameengine_jasperengine_MainActivity_endProcessNative(JNIEnv*, jclass) {
    _exit(0);
}

// MainActivity.terminateNativeCode: GameActivity's own, after it, waits for the end of the engine run
// without a limit and then frees what the game's thread uses. False: the run goes on, and MainActivity
// calls that one later, once waitForRunEndNative (on a thread of its own) has returned.
extern "C" JNIEXPORT jboolean JNICALL
Java_com_jaspergameengine_jasperengine_MainActivity_endRunNative(JNIEnv*, jclass, jlong handle) {
    // the handle is GameActivity.cpp's NativeCode, which is a GameActivity
    auto* app = static_cast<struct android_app*>(reinterpret_cast<GameActivity*>(handle)->instance);
    const auto start = std::chrono::steady_clock::now();
    // a game that was late for onStop, a moment ago in the same message of the UI thread, gets no more
    const auto limit = waitLimit(app == lateGame);
    lateGame = nullptr;
    if (jasperengine::android::endRun(app, APP_CMD_DESTROY, limit)) return JNI_TRUE;
    logLateGame("onDestroy", start);
    return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_jaspergameengine_jasperengine_MainActivity_waitForRunEndNative(JNIEnv*, jclass, jlong handle) {
    jasperengine::android::waitForRunEnd(static_cast<struct android_app*>(reinterpret_cast<GameActivity*>(handle)->instance));
}

void android_main(struct android_app* app) {
    // before this thread reads APP_CMD_START, which the glue's first onStart waits for: the callbacks after
    // it on the UI thread read what this thread wrote.
    app->activity->callbacks->onStart = startWithLimit;
    app->activity->callbacks->onResume = resumeWithLimit;
    app->activity->callbacks->onNativeWindowCreated = beginWindowWithLimit;
    app->activity->callbacks->onPause = postPauseWithoutWaiting;
    app->activity->callbacks->onNativeWindowDestroyed = endWindowWithLimit;
    app->activity->callbacks->onStop = stopWithLimit;
    app->activity->callbacks->onSaveInstanceState = saveStateWithLimit;
    if (engineDeferred(app)) {
        __android_log_print(ANDROID_LOG_INFO, "JasperEngine",
                            "engine run deferred: another MainActivity instance holds the engine (this one starts it once that run has ended)");
        runWithoutEngine(app);
        return;
    }
    // the native side's own guard, whatever the activities decided: never a second run on the
    // process-wide state
    if (!jasperengine::EngineRunGuard::tryEnter()) {
        __android_log_print(ANDROID_LOG_ERROR, "JasperEngine",
                            "engine run refused: another run is live in this process (a second MainActivity started one "
                            "without waiting); this activity shows nothing");
        runWithoutEngine(app);
        return;
    }
    __android_log_print(ANDROID_LOG_INFO, "JasperEngine", "engine run started (live runs: %d)",
                        jasperengine::EngineRunGuard::liveRuns());
    NativeEngine *engine = new NativeEngine(app);
    engine->gameLoop();
    delete engine;
    jasperengine::EngineRunGuard::leave();
    __android_log_print(ANDROID_LOG_INFO, "JasperEngine", "engine run ended (live runs: %d)",
                        jasperengine::EngineRunGuard::liveRuns());
}
