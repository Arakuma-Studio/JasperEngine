// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Which mouse buttons went down and up on Android (engine/platform/android/MouseButtons.h), from the
// events a mouse and a touchpad send there, and what a MouseMode asks of Android.

#include "MouseButtons.h"

#include <gtest/gtest.h>

#include <string>

namespace AndroidMouseButtonsTest_cpp {

using namespace jasperengine;
using android::MouseButtons;
using android::PointerRequest;

namespace {

    constexpr int DOWN = 0, UP = 1, MOVE = 2, CANCEL = 3, HOVER = 7, BUTTON_PRESS = 11, BUTTON_RELEASE = 12;
    constexpr int PRIMARY = 1, SECONDARY = 2, TERTIARY = 4, BACK = 8, FORWARD = 16;

    // what the game hears of one event: "+0" the left button down, "-1" the right one up
    std::string heard(MouseButtons& buttons, int action, int state) {
        std::string out;
        buttons.update(buttons.heldAfter(action, state), [&](int button) { out += "+" + std::to_string(button); },
                       [&](int button) { out += "-" + std::to_string(button); });
        return out;
    }

}

TEST(AndroidMouseButtons, EachButtonIsItsOwn) {
    MouseButtons buttons;
    EXPECT_EQ(heard(buttons, DOWN, SECONDARY), "+1");
    EXPECT_EQ(heard(buttons, BUTTON_PRESS, SECONDARY), "") << "the same press, told again";
    EXPECT_EQ(heard(buttons, MOVE, SECONDARY), "");
    // a second button while the first is held brings no DOWN
    EXPECT_EQ(heard(buttons, BUTTON_PRESS, SECONDARY | PRIMARY), "+0");
    EXPECT_EQ(heard(buttons, BUTTON_RELEASE, PRIMARY), "-1");
    EXPECT_EQ(heard(buttons, BUTTON_RELEASE, 0), "-0");
    EXPECT_EQ(heard(buttons, UP, 0), "");
    EXPECT_EQ(heard(buttons, DOWN, TERTIARY), "+2");
    EXPECT_EQ(heard(buttons, UP, 0), "-2");
    EXPECT_EQ(heard(buttons, HOVER, BACK), "+3");
    EXPECT_EQ(heard(buttons, HOVER, FORWARD), "-3+4");
}

TEST(AndroidMouseButtons, APressWithoutAButtonIsTheLeftOne) {
    MouseButtons buttons;
    EXPECT_EQ(heard(buttons, DOWN, 0), "+0");
    EXPECT_EQ(heard(buttons, MOVE, 0), "") << "held until the pointer comes up";
    EXPECT_EQ(heard(buttons, UP, 0), "-0");
    EXPECT_EQ(heard(buttons, HOVER, 0), "");
}

TEST(AndroidMouseButtons, ACancelledPressAndALostFocusLeaveNothingHeld) {
    MouseButtons buttons;
    EXPECT_EQ(heard(buttons, DOWN, PRIMARY), "+0");
    EXPECT_EQ(heard(buttons, CANCEL, PRIMARY), "-0") << "a cancel may still name the button";
    EXPECT_EQ(heard(buttons, DOWN, PRIMARY), "+0");
    buttons.forget();
    EXPECT_EQ(heard(buttons, MOVE, 0), "") << "the engine released it with the focus";
    EXPECT_EQ(heard(buttons, DOWN, PRIMARY), "+0");
}

// Android Mouse Events off is a game made before there was a lock on Android: it is told LOCKED, as it
// was, and Java is asked for nothing (no lock, no hidden icon). So is a device before Android 8
TEST(AndroidPointerRequest, WithoutMouseEventsAGameIsToldWhatItWas) {
    for (const int api : {24, 25, 26, 34}) {
        EXPECT_EQ(android::pointerLockSupport(false, api), PointerLockSupport::IMMEDIATE) << api;
        PointerRequest request;
        for (const MouseMode mode : {MouseMode::CAPTURED, MouseMode::HIDDEN, MouseMode::CONFINED, MouseMode::NORMAL})
            EXPECT_EQ(request.next(mode, false, api), PointerRequest::UNCHANGED) << api;
    }
    EXPECT_EQ(android::pointerLockSupport(true, 25), PointerLockSupport::IMMEDIATE);
    EXPECT_EQ(android::pointerLockSupport(true, 26), PointerLockSupport::REPORTED);
}

// A game may set its mode every frame: Java hears of a change, and of a capture that Android ended
TEST(AndroidPointerRequest, OnlyAChangeIsAskedFor) {
    PointerRequest request;
    EXPECT_EQ(request.next(MouseMode::CAPTURED, true, 34), PointerRequest::CAPTURED);
    EXPECT_EQ(request.next(MouseMode::CAPTURED, true, 34), PointerRequest::UNCHANGED);
    request.captureEnded();
    EXPECT_EQ(request.next(MouseMode::CAPTURED, true, 34), PointerRequest::CAPTURED) << "it ended: asked for again";
    EXPECT_EQ(request.next(MouseMode::CAPTURED, false, 34), PointerRequest::NORMAL) << "the setting went off: given back";
    EXPECT_EQ(request.next(MouseMode::CAPTURED, true, 25), PointerRequest::HIDDEN) << "no capture before Android 8";
    EXPECT_EQ(request.next(MouseMode::HIDDEN, true, 34), PointerRequest::UNCHANGED);
    request.captureEnded();
    EXPECT_EQ(request.next(MouseMode::HIDDEN, true, 34), PointerRequest::UNCHANGED) << "no capture to end";
    EXPECT_EQ(request.next(MouseMode::CONFINED, true, 34), PointerRequest::NORMAL);
}

}
