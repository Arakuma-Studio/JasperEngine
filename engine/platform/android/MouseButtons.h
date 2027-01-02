// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Input.h"
#include "System.h"

// A mouse on Android, for games with Engine::isAndroidMouseEvents: which buttons went down and up,
// from the buttons each motion event says are held, and what Java is asked for a MouseMode. Plain C++
// (the NDK's constants are repeated here), so a desktop test runs it.
namespace jasperengine::android {

    // AMOTION_EVENT_ACTION_*
    enum MouseAction : int {
        MOUSE_ACTION_DOWN = 0,
        MOUSE_ACTION_UP = 1,
        MOUSE_ACTION_CANCEL = 3
    };

    // AMOTION_EVENT_CLASSIFICATION_TWO_FINGER_SWIPE: two fingers on a touchpad (Android 14 and
    // later), sent as one finger that drags
    constexpr int MOUSE_CLASSIFICATION_SWIPE = 3;

    class MouseButtons {
    public:
        // AMOTION_EVENT_BUTTON_PRIMARY, SECONDARY, TERTIARY, BACK and FORWARD, by engine button
        static constexpr int BUTTONS[] = {1, 2, 4, 8, 16};

        // The buttons held after an event: the event's own, except that some devices press with no
        // button named (a tap on a touchpad): that is the left one until the pointer comes up
        int heldAfter(int action, int buttonState) {
            if (action == MOUSE_ACTION_CANCEL) buttonState = 0;
            if (action == MOUSE_ACTION_DOWN) unnamed = buttonState == 0;
            else if (action == MOUSE_ACTION_UP || action == MOUSE_ACTION_CANCEL) unnamed = false;
            return unnamed ? buttonState | BUTTONS[0] : buttonState;
        }

        // down(button) and up(button) for what changed since the last call, releases first
        template <class Down, class Up>
        void update(int nowHeld, Down&& down, Up&& up) {
            const int before = held;
            held = nowHeld;
            for (int button = 0; button < COUNT; button++)
                if ((before & BUTTONS[button]) && !(nowHeld & BUTTONS[button])) up(D_MOUSE_BUTTON_1 + button);
            for (int button = 0; button < COUNT; button++)
                if (!(before & BUTTONS[button]) && (nowHeld & BUTTONS[button])) down(D_MOUSE_BUTTON_1 + button);
        }

        // the engine let every button go (the window lost the focus)
        void forget() { held = 0; unnamed = false; }

    private:
        static constexpr int COUNT = sizeof(BUTTONS) / sizeof(BUTTONS[0]);
        int held = 0;
        bool unnamed = false;
    };

    // Android says whether it captured the pointer (View.requestPointerCapture, Android 8). With Android
    // Mouse Events off and on older versions nothing is locked, and a game that waits for the lock plays
    // on: it is told LOCKED, as it was before there was a lock here
    inline PointerLockSupport pointerLockSupport(bool mouseEvents, int apiLevel) {
        return mouseEvents && apiLevel >= 26 ? PointerLockSupport::REPORTED : PointerLockSupport::IMMEDIATE;
    }

    // Engine::setMouseMode, as a request to JasperPointer.java: only what changes is sent, since a game may
    // set the mode every frame and each request is a message to the UI thread
    class PointerRequest {
    public:
        // JasperPointer's NORMAL, HIDDEN and CAPTURED
        enum : int { UNCHANGED = -1, NORMAL = 0, HIDDEN = 1, CAPTURED = 2 };

        int next(MouseMode mode, bool mouseEvents, int apiLevel) {
            int wanted = NORMAL;  // (CONFINED too: nothing confines Android's pointer)
            if (mouseEvents && mode == MouseMode::HIDDEN) wanted = HIDDEN;
            if (mouseEvents && mode == MouseMode::CAPTURED)
                wanted = pointerLockSupport(mouseEvents, apiLevel) == PointerLockSupport::REPORTED ? CAPTURED : HIDDEN;
            if (wanted == sent) return UNCHANGED;
            sent = wanted;
            return wanted;
        }

        // Android ended the capture: the next MouseMode::CAPTURED asks again
        void captureEnded() { if (sent == CAPTURED) sent = UNCHANGED; }

    private:
        int sent = NORMAL;
    };

}
