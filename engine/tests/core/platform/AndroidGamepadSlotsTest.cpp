// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Which gamepad an Android input device is, and what the game hears when it comes and goes
// (engine/platform/android/GamepadSlots.h). Plain C++: the Java side's lists are written here.

#include "GamepadSlots.h"

#include "Engine.h"
#include "Input.h"
#include "input/InputScheme.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace AndroidGamepadSlotsTest_cpp {

using namespace jasperengine;
using android::GamepadSlots;

namespace {

    const char* tag = "core-tests-android-gamepad-slots";

    class AndroidGamepadSlots : public ::testing::Test {
    protected:
        GamepadSlots slots;
        std::vector<std::string> events;

        void SetUp() override {
            Input::reset();
            Engine::onGamepadConnect.add(tag, [this](int id) { events.push_back("connect " + std::to_string(id) + " " + Input::getGamepadName(id)); });
            Engine::onGamepadDisconnect.add(tag, [this](int id) { events.push_back("disconnect " + std::to_string(id)); });
        }

        void TearDown() override {
            Engine::onGamepadConnect.remove(tag);
            Engine::onGamepadDisconnect.remove(tag);
            slots.clear();
            Input::reset();
        }

        void present(std::vector<android::InputDeviceInfo> devices) {
            slots.post(std::move(devices));
            slots.update();
        }

        std::vector<std::string> taken() { return std::exchange(events, {}); }
    };

    const android::InputDeviceInfo touchscreen{1, "Touchscreen", false};

}

using Events = std::vector<std::string>;

TEST_F(AndroidGamepadSlots, AControllerConnectsWhenItIsPluggedInAndDisconnectsWhenItGoes) {
    present({touchscreen});
    EXPECT_EQ(taken(), Events{});

    present({touchscreen, {7, "Wireless Controller", true}});
    EXPECT_EQ(taken(), Events{"connect 0 Wireless Controller"});
    EXPECT_TRUE(Input::isGamepadConnected(0));

    present({touchscreen});
    EXPECT_EQ(taken(), Events{"disconnect 0"});
    EXPECT_FALSE(Input::isGamepadConnected(0));
}

// "Wireless Controller" is all that many PlayStation controllers call themselves: the icons follow the
// maker's number, and the game still gets the plain name
TEST_F(AndroidGamepadSlots, TheMakerDecidesTheButtonIcons) {
    present({{7, "Wireless Controller", true, 0x054c}, {8, "", true, 0x045e}, {9, "Wireless Controller", true}});
    EXPECT_EQ(taken(), (Events{"connect 0 Wireless Controller", "connect 1 Gamepad", "connect 2 Wireless Controller"}));
    EXPECT_EQ(InputSchemeTracker::familyOfPad(0), GamepadFamily::PlayStation);
    EXPECT_EQ(InputSchemeTracker::familyOfPad(1), GamepadFamily::Xbox);
    EXPECT_EQ(InputSchemeTracker::familyOfPad(2), GamepadFamily::Generic) << "Android does not know its maker";
}

TEST_F(AndroidGamepadSlots, AButtonHeldAsItGoesIsReleased) {
    present({{7, "Pad", true}});
    Engine::systemGamepadButtonDown(slots.slotOf(7), D_GAMEPAD_BUTTON_A);
    ASSERT_TRUE(Input::isGamepadButtonPressed(0, D_GAMEPAD_BUTTON_A));

    present({});
    EXPECT_FALSE(Input::isGamepadButtonPressed(0, D_GAMEPAD_BUTTON_A));
}

TEST_F(AndroidGamepadSlots, PluggedInAgainItTakesItsSlotBackHoweverOften) {
    present({{7, "Pad", true}, {8, "Other", true}});
    taken();
    // Android gives it a new id every time
    for (int id = 9; id < 30; id++) {
        present({{8, "Other", true}});
        present({{8, "Other", true}, {id, "Pad", true}});
        EXPECT_EQ(slots.slotOf(id), 0);
        EXPECT_EQ(slots.slotOf(8), 1);
        EXPECT_EQ(taken(), (Events{"disconnect 0", "connect 0 Pad"}));
    }
    // out and in again between two frames
    present({{8, "Other", true}, {30, "Pad", true}});
    EXPECT_EQ(slots.slotOf(30), 0);
    EXPECT_EQ(taken(), (Events{"disconnect 0", "connect 0 Pad"}));
}

TEST_F(AndroidGamepadSlots, WhatAGoneControllerStillSendsConnectsNothing) {
    present({{7, "Pad", true}});
    present({});
    taken();
    EXPECT_EQ(slots.slotOf(7), -1);
    EXPECT_EQ(taken(), Events{});

    // the same device enabled again keeps its id
    present({{7, "Pad", true}});
    EXPECT_EQ(slots.slotOf(7), 0);
    EXPECT_EQ(taken(), Events{"connect 0 Pad"});
}

TEST_F(AndroidGamepadSlots, AnyOtherDeviceConnectsWithItsFirstGamepadEvent) {
    present({{3, "Remote", false}, {7, "Pad", true}});
    EXPECT_EQ(taken(), Events{"connect 0 Pad"});
    EXPECT_EQ(slots.slotOf(3), 1);
    // an injected event has no device: no list drops it
    EXPECT_EQ(slots.slotOf(-1), 2);
    EXPECT_EQ(taken(), (Events{"connect 1 Remote", "connect 2 Gamepad"}));

    present({});
    EXPECT_EQ(taken(), (Events{"disconnect 0", "disconnect 1"}));
}

TEST_F(AndroidGamepadSlots, TheTriggersOfANewControllerRest) {
    present({{7, "Pad", true}});
    GamepadSlots::Pad& pad = slots.pad(slots.slotOf(7));
    EXPECT_EQ(pad.axes[D_GAMEPAD_AXIS_LEFT_TRIGGER], -1.0f);
    EXPECT_EQ(pad.axes[D_GAMEPAD_AXIS_RIGHT_TRIGGER], -1.0f);
    EXPECT_EQ(pad.axes[D_GAMEPAD_AXIS_LEFT_X], 0.0f);
}

TEST_F(AndroidGamepadSlots, TheEndOfARunIsSilentAndTheNextOneConnectsAgain) {
    present({{7, "Pad", true}});
    taken();
    slots.clear();
    EXPECT_EQ(taken(), Events{});
    EXPECT_FALSE(Input::isGamepadConnected(0));

    present({{7, "Pad", true}});
    EXPECT_EQ(taken(), Events{"connect 0 Pad"});
}

// the button icons of a run follow the controllers of that run
TEST_F(AndroidGamepadSlots, TheNextRunShowsTheIconsOfItsOwnController) {
    present({{7, "Pad", true}, {8, "Other", true}});
    present({{8, "Other", true}});
    slots.clear();

    InputSchemeTracker::reset(false);   // what Engine::systemInit does
    present({{9, "Wireless Controller", true, 0x054c}});
    EXPECT_EQ(slots.slotOf(9), 0);
    InputSchemeTracker::latch();
    EXPECT_EQ(InputSchemeTracker::getGamepadFamily(), GamepadFamily::PlayStation);
}

}
