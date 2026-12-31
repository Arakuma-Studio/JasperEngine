// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANDROID_LIFECYCLE_WAITS_H
#define ANDROID_LIFECYCLE_WAITS_H

// The waits of Android's UI thread on the game's thread when the game leaves the screen, comes back to it
// or its activity is destroyed, with a time limit. The glue (android_native_app_glue.c) waits without one
// in onNativeWindowDestroyed, onStop, onSaveInstanceState and onDestroy, and in onStart, onResume and
// onNativeWindowCreated: Android calls those of a kind one after another. The game reads its commands
// between two frames, so a long frame held the UI thread for all its length, and Android raises an ANR
// after 5 s of it (#1365). A command the UI thread did not wait for stays in the pipe, in its order.
// Templates on the glue's android_app, without Android headers, so the core tests run them on any host.

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <pthread.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace jasperengine::android {

// Each of these waits; a return's three have it together. All of a kind stay under those 5 s.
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

// onNativeWindowCreated. The game takes the window that is there when it reads the command: one that came
// and went meanwhile it never sees.
template <typename App, typename Window>
bool beginWindow(App* app, int8_t termWindow, int8_t initWindow, Window* window, std::chrono::milliseconds limit) {
    GlueLock<App> lock(app);
    if (app->pendingWindow != nullptr)
        postCommand(app, termWindow);
    app->pendingWindow = window;
    postCommand(app, initWindow);
    return lock.waitUntil(limit, [app, window] { return app->window == window; });
}

// onStart, onResume and onStop: when the game reads the stop, it has finished with the pause before it,
// which writes the saved data. The pipe is empty by then: the state alone could be that of an earlier
// command the UI thread did not wait for.
template <typename App>
bool setActivityState(App* app, int8_t state, std::chrono::milliseconds limit) {
    GlueLock<App> lock(app);
    postCommand(app, state);
    return lock.waitUntil(limit, [app, state] {
        int unread = 0;
        return app->activityState == state && ioctl(app->msgread, FIONREAD, &unread) == 0 && unread == 0;
    });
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

// AndroidMain.cpp: the project starts (its init, which makes the first scene) or has started. Until it has,
// the game reads no command, and has nothing to save: the UI thread does not wait.
void setProjectStarting(bool starting);

// AndroidMain.cpp: the windows endWindow() kept. The game's thread calls it once it has let its window go.
void releaseKeptWindows();

}

#endif //ANDROID_LIFECYCLE_WAITS_H
