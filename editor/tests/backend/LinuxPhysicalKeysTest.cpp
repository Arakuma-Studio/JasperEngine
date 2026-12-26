// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "backend/KeyPositions.h"
#include "backend/LinuxPhysicalKeys.h"
#include "window/PlayInput.h"

#include <gtest/gtest.h>

namespace LinuxPhysicalKeysTest_cpp {

using namespace jasperengine::editor;

// Standard XKB physical key names: keycodes here are from the evdev map used by
// Xorg and XWayland. Changing the layout changes the symbols, not these names.
TEST(LinuxPhysicalKeys, FlyThroughUsesPositionsOnAzerty) {
    LinuxPhysicalKeys keys;
    struct Case {
        unsigned int code;
        const char* name;
        ImGuiKey qwerty;
        ImGuiKey azerty;
    };
    const Case cases[] = {
        {25, "AD02", ImGuiKey_W, ImGuiKey_Z},
        {38, "AC01", ImGuiKey_A, ImGuiKey_Q},
        {39, "AC02", ImGuiKey_S, ImGuiKey_S},
        {40, "AC03", ImGuiKey_D, ImGuiKey_D},
        {24, "AD01", ImGuiKey_Q, ImGuiKey_A},
        {26, "AD03", ImGuiKey_E, ImGuiKey_E},
        {52, "AB01", ImGuiKey_Z, ImGuiKey_W},
    };
    for (const Case& c : cases) keys.setPosition(c.code, c.name);
    for (const Case& c : cases) {
        SCOPED_TRACE(c.name);
        EXPECT_EQ(keys.keyAt(c.code), c.qwerty);
        keys.setDown(c.code, true);
        EXPECT_EQ(keys.down(c.qwerty), true);
        if (c.azerty != c.qwerty) {
            EXPECT_EQ(keys.down(c.azerty), false);
        }
        keys.setDown(c.code, false);
        EXPECT_EQ(keys.down(c.qwerty), false);
    }
}

TEST(LinuxPhysicalKeys, HeldKeysRepeatReleaseAndFocusLoss) {
    LinuxPhysicalKeys keys;
    keys.setPosition(25, "AD02");
    keys.setPosition(38, "AC01");
    keys.setDown(25, true);
    keys.setDown(38, true);
    keys.setDown(25, true); // an auto-repeat does not toggle the held key
    EXPECT_EQ(keys.down(ImGuiKey_W), true);
    EXPECT_EQ(keys.down(ImGuiKey_A), true);
    keys.setDown(25, false);
    EXPECT_EQ(keys.down(ImGuiKey_W), false);
    EXPECT_EQ(keys.down(ImGuiKey_A), true);
    keys.clear(); // FocusOut without the release event
    EXPECT_EQ(keys.down(ImGuiKey_A), false);
    EXPECT_EQ(keys.keyAt(38), ImGuiKey_A); // the mapping survives focus loss
}

TEST(LinuxPhysicalKeys, MissingPositionsAllowLogicalFallback) {
    LinuxPhysicalKeys keys;
    keys.setPosition(25, "AD02");
    keys.setPosition(52, "UNKN");
    keys.setDown(52, true);
    keys.setDown(256, true);
    EXPECT_EQ(keys.keyAt(256), ImGuiKey_None);
    EXPECT_EQ(keys.keyAt(52), ImGuiKey_None);
    EXPECT_EQ(keys.down(ImGuiKey_W), false);
    EXPECT_FALSE(keys.down(ImGuiKey_A).has_value());
}

// #1626: what Listen captures for a game binding, and Play forwards, is where the key was pressed
TEST(KeyPositions, AGameKeyIsWhereItWasPressed) {
    EXPECT_EQ(PlayInput::engineKey(ImGuiKey_Z), D_KEY_Z) << "a backend that notes nothing";
    KeyPositions::note(ImGuiKey_Z, D_KEY_W);
    EXPECT_EQ(PlayInput::engineKey(ImGuiKey_Z), D_KEY_W);
    EXPECT_EQ(PlayInput::engineKey(ImGuiKey_W), D_KEY_W);
    KeyPositions::note(ImGuiKey_Z, D_KEY_UNKNOWN);
    EXPECT_EQ(PlayInput::engineKey(ImGuiKey_Z), D_KEY_Z);
    KeyPositions::note(ImGuiKey_None, D_KEY_W);
    EXPECT_EQ(KeyPositions::engineKeyAt(ImGuiKey_None), D_KEY_UNKNOWN);
}

} // namespace LinuxPhysicalKeysTest_cpp
