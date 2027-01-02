// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The web's low-memory warning: a phone's browser ends the page long before WebAssembly's limit, so
// a budget decides, and memory that only grows warns more than once.

#include "WebMemoryPressure.h"

#include <gtest/gtest.h>

namespace WebMemoryPressureTest_cpp {

using namespace jasperengine::web;

TEST(WebMemoryPressure, APhoneHasASmallerBudgetUnlessTheProjectSetsOne) {
    const uint64_t limit = 2048ull << 20;
    EXPECT_EQ(memoryBudget(0, false, limit), limit);
    EXPECT_EQ(memoryBudget(0, true, limit), PHONE_MEMORY_BUDGET);
    EXPECT_EQ(memoryBudget(512, true, limit), 512ull << 20);
    EXPECT_EQ(memoryBudget(512, false, limit), 512ull << 20);
    EXPECT_EQ(memoryBudget(4096, true, limit), limit) << "never past what the page may have";
}

TEST(WebMemoryPressure, WarnsAtNinetyPercentAndForEachFurtherTen) {
    MemoryPressure pressure;
    EXPECT_FALSE(pressure.update(0.89));
    EXPECT_TRUE(pressure.update(0.91));
    EXPECT_FALSE(pressure.update(0.91)) << "once for the same use";
    EXPECT_FALSE(pressure.update(1.0));
    EXPECT_TRUE(pressure.update(1.02));
    EXPECT_TRUE(pressure.update(1.5));
    EXPECT_FALSE(pressure.update(0.79));
    EXPECT_TRUE(pressure.update(0.95)) << "a use that fell and rose again";
}

}
