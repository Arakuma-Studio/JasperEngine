// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The frame rate of an Android device Swappy refuses (engine/platform/android/DisplayRate.h), and when the
// engine asks the system for the screen's rates

#include "DisplayRate.h"

#include "Engine.h"
#include "TestSystem.h"

#include <gtest/gtest.h>

namespace AndroidDisplayRateTest_cpp {

using namespace jasperengine;
using test::TestSystem;
using android::displayRateFor;
using android::FallbackPacing;
using android::fallbackPacing;

TEST(AndroidDisplayRate, TheGamesRateIsNeverRoundedDownToTheScreens) {
    // 60 fps, which gave 45 at 90 Hz and 55 at 165 Hz
    EXPECT_EQ(fallbackPacing(60, 90.0), (FallbackPacing{1, 60.0}));
    EXPECT_EQ(fallbackPacing(60, 144.0), (FallbackPacing{2, 60.0}));
    EXPECT_EQ(fallbackPacing(60, 165.0), (FallbackPacing{2, 60.0}));
    EXPECT_EQ(fallbackPacing(45, 60.0), (FallbackPacing{1, 45.0}));
    EXPECT_EQ(fallbackPacing(50, 120.0), (FallbackPacing{2, 50.0}));
}

TEST(AndroidDisplayRate, AnEvenShareOfTheScreensRateNeedsNoLimiter) {
    EXPECT_EQ(fallbackPacing(60, 60.0), (FallbackPacing{1, 0.0}));
    EXPECT_EQ(fallbackPacing(60, 59.94), (FallbackPacing{1, 0.0}));
    EXPECT_EQ(fallbackPacing(60, 119.88), (FallbackPacing{2, 0.0}));
    EXPECT_EQ(fallbackPacing(30, 90.0), (FallbackPacing{3, 0.0}));
    EXPECT_EQ(fallbackPacing(90, 90.0), (FallbackPacing{1, 0.0}));
    // more than the screen does: every vblank
    EXPECT_EQ(fallbackPacing(120, 60.0), (FallbackPacing{1, 0.0}));
}

TEST(AndroidDisplayRate, TheScreenIsAskedForTheGamesRate) {
    EXPECT_EQ(displayRateFor(120, 60.0, {60.0, 90.0, 120.0}), 120.0);
    EXPECT_EQ(displayRateFor(90, 60.0, {60.0, 90.0, 120.0}), 90.0);
    // an even rate over the current one's limiter
    EXPECT_EQ(displayRateFor(60, 90.0, {60.0, 90.0}), 60.0);
    EXPECT_EQ(displayRateFor(60, 144.0, {48.0, 60.0, 144.0}), 60.0);
}

TEST(AndroidDisplayRate, AScreenThatIsRightAsItIsStaysThere) {
    EXPECT_EQ(displayRateFor(60, 120.0, {60.0, 120.0}), 120.0);
    EXPECT_EQ(displayRateFor(60, 59.94, {59.94, 119.88}), 59.94);
    EXPECT_EQ(displayRateFor(30, 90.0, {60.0, 90.0}), 90.0);
    // no list (an exception in Java)
    EXPECT_EQ(displayRateFor(120, 60.0, {}), 60.0);
}

TEST(AndroidDisplayRate, ARateTheGameAskedForIsGivenBack) {
    // 120 fps in the menu, then 60 in the game
    EXPECT_EQ(displayRateFor(60, 120.0, {60.0, 120.0}, true), 60.0);
    EXPECT_EQ(displayRateFor(120, 120.0, {60.0, 120.0}, true), 120.0);
    EXPECT_EQ(displayRateFor(60, 90.0, {90.0}, true), 90.0);
}

TEST(AndroidDisplayRate, SettingTheSameRateEveryFrameAsksTheSystemOnce) {
    TestSystem& system = TestSystem::get();
    const int rate = Engine::getTargetFrameRate();
    const int vSync = Engine::getVSyncCount();
    const int before = system.maxRefreshRateReads;
    for (int frame = 0; frame < 100; frame++) {
        Engine::setTargetFrameRate(rate == 90 ? 120 : 90);
        Engine::setVSyncCount(vSync == 1 ? 2 : 1);
    }
    EXPECT_EQ(system.maxRefreshRateReads - before, 2) << "one for each change";
    Engine::setTargetFrameRate(rate);
    Engine::setVSyncCount(vSync);
    EXPECT_EQ(system.maxRefreshRateReads - before, 4);
}

TEST(AndroidDisplayRate, WithoutAnEvenRateItIsOneTheLimiterCanLower) {
    EXPECT_EQ(displayRateFor(60, 90.0, {90.0}), 90.0);
    EXPECT_EQ(displayRateFor(75, 60.0, {60.0, 90.0}), 90.0);
    EXPECT_EQ(displayRateFor(120, 60.0, {60.0, 90.0}), 90.0);
}

}
