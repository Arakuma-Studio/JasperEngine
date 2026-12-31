// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANDROID_PROJECT_START_H
#define ANDROID_PROJECT_START_H

// When the game's project (its init, which makes the first scene) starts on Android: with the first
// window the game can draw in, once its thread has read the commands sent until then. Android's UI
// thread waits in onStart, onResume and surfaceCreated until that thread reads their command, so a
// project started before the first read held it for as long as the first scene took to make, and
// Android raises an ANR after 5 s of it. Plain C++, so the core tests run it on any host.

#include <cstdint>
#include <vector>

namespace jasperengine::android {

class ProjectStart {
public:
    bool started() const { return mStarted; }

    // A command for the engine: true while the project has not started. It is kept for start(): the
    // project's scripts hear what they would have heard had they been there.
    bool hold(int32_t command) {
        if (mStarted) return false;
        mHeld.push_back(command);
        return true;
    }

    // Starts the project, then hands over the commands held, in order.
    template <typename Start, typename Handle>
    void start(Start startProject, Handle handle) {
        if (mStarted) return;
        startProject();
        mStarted = true;
        for (int32_t command : mHeld) handle(command);
        mHeld = {};
    }

private:
    bool mStarted = false;
    std::vector<int32_t> mHeld;
};

}

#endif //ANDROID_PROJECT_START_H
