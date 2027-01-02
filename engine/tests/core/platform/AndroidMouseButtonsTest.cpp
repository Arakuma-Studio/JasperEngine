// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Which mouse buttons went down and up on Android (engine/platform/android/MouseButtons.h), from the
// events a mouse and a touchpad send there.

#include "MouseButtons.h"

#include <gtest/gtest.h>

#include <string>

namespace AndroidMouseButtonsTest_cpp {

using namespace jasperengine;
using android::MouseButtons;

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

}
