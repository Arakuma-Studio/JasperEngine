// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DeviceLossLimit.h"

#include <gtest/gtest.h>

namespace DeviceLossLimitTest_cpp {

using jasperengine::DeviceLossLimit;

// Windows allows 5 driver restarts within a minute before it stops the computer (TdrLimitCount, TdrLimitTime)
TEST(DeviceLossLimit, GivesUpBeforeWindowsStopsTheComputer){
    DeviceLossLimit losses;
    EXPECT_TRUE(losses.recover(100.0));
    EXPECT_TRUE(losses.recover(103.0));
    EXPECT_TRUE(losses.recover(106.0));
    EXPECT_FALSE(losses.recover(109.0));
}

TEST(DeviceLossLimit, ALossNowAndThenIsAlwaysRecovered){
    DeviceLossLimit losses;
    for (int i = 0; i < 20; i++)
        EXPECT_TRUE(losses.recover(i * 25.0)) << i;
}

}
