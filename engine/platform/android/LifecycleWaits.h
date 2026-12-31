// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANDROID_LIFECYCLE_WAITS_H
#define ANDROID_LIFECYCLE_WAITS_H

// The waits of Android's UI thread on the game's thread when the game leaves the screen or its activity
// is destroyed, with a time limit. The glue (android_native_app_glue.c) waits without one in
// onNativeWindowDestroyed, onStop, onSaveInstanceState and onDestroy, which Android calls one after
// another in one message of the UI thread. The game reads its commands between two frames, so a long
// frame held the UI thread for all its length, and Android raises an ANR after 5 s of it (#1365).
// Templates on the glue's android_app, without Android headers, so the core tests run them on any host.

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <pthread.h>
#include <unistd.h>

namespace jasperengine::android {

// Each of these waits. Together they stay under those 5 s.
inline constexpr std::chrono::milliseconds LIFECYCLE_WAIT_LIMIT{1000};

// The glue's mutex, held by the UI thread.
template <typename App>
class GlueLock {
public:
    explicit GlueLock(App* app): mApp(app) { pthread_mutex_lock(&mApp->mutex); }
    ~GlueLock() { pthread_mutex_unlock(&mApp->mutex); }
    GlueLock(const GlueLock&) = delete;
    GlueLock& operator=(const GlueLock&) = delete;

    // Waits until done(), which the game's thread announces on the glue's condition. False when the
    // limit passed first.
    template <typename Done>
    bool waitUntil(std::chrono::milliseconds limit, Done done) {
        timespec end{};
        clock_gettime(CLOCK_REALTIME, &end); // the clock of the glue's condition
        const int64_t nanoseconds = end.tv_nsec + std::chrono::nanoseconds(limit).count();
        end.tv_sec += static_cast<time_t>(nanoseconds / 1000000000);
        end.tv_nsec = static_cast<long>(nanoseconds % 1000000000);
        while (!done()) {
            if (pthread_cond_timedwait(&mApp->cond, &mApp->mutex, &end) == ETIMEDOUT)
                return done();
        }
        return true;
    }

private:
    App* mApp;
};

template <typename App>
bool postCommand(App* app, int8_t command) {
    ssize_t written;
    do {
        written = write(app->msgwrite, &command, sizeof(command));
    } while (written == -1 && errno == EINTR);
    return written == static_cast<ssize_t>(sizeof(command));
}

// onNativeWindowDestroyed: posts the window's end and waits until the game has let the window go. When
// it has not in time, keepWindow() runs before the UI thread drops its reference: the game may still
// use the window until it reads the command.
template <typename App, typename KeepWindow>
bool endWindow(App* app, int8_t termWindow, std::chrono::milliseconds limit, KeepWindow keepWindow) {
    GlueLock<App> lock(app);
    if (app->pendingWindow != nullptr)
        postCommand(app, termWindow);
    app->pendingWindow = nullptr;
    if (lock.waitUntil(limit, [app] { return app->window == nullptr; }))
        return true;
    keepWindow();
    return false;
}

// onStop: when the game reads the stop, it has finished with the pause before it, which writes the
// saved data.
template <typename App>
bool stopActivity(App* app, int8_t stop, std::chrono::milliseconds limit) {
    GlueLock<App> lock(app);
    postCommand(app, stop);
    return lock.waitUntil(limit, [app, stop] { return app->activityState == stop; });
}

// onSaveInstanceState: hands the game's state to give(data, size). Without an answer in time there is
// no state; the glue frees a late one at the next resume.
template <typename App, typename Give>
bool saveState(App* app, int8_t save, std::chrono::milliseconds limit, Give give) {
    GlueLock<App> lock(app);
    app->stateSaved = 0;
    postCommand(app, save);
    if (!lock.waitUntil(limit, [app] { return app->stateSaved != 0; }))
        return false;
    if (app->savedState != nullptr) {
        give(static_cast<const char*>(app->savedState), app->savedStateSize);
        std::free(app->savedState);
        app->savedState = nullptr;
        app->savedStateSize = 0;
    }
    return true;
}

// onDestroy: asks the game's thread to end its run. False when it has not ended in time: the glue's
// android_app stays its until it has (waitForRunEnd), and only then may the glue free it.
template <typename App>
bool endRun(App* app, int8_t destroy, std::chrono::milliseconds limit) {
    GlueLock<App> lock(app);
    postCommand(app, destroy);
    return lock.waitUntil(limit, [app] { return app->destroyed != 0; });
}

// For any thread but Android's UI thread.
template <typename App>
void waitForRunEnd(App* app) {
    GlueLock<App> lock(app);
    while (!app->destroyed)
        pthread_cond_wait(&app->cond, &app->mutex);
}

// AndroidMain.cpp: the windows endWindow() kept. The game's thread calls it once it has let its window go.
void releaseKeptWindows();

}

#endif //ANDROID_LIFECYCLE_WAITS_H
