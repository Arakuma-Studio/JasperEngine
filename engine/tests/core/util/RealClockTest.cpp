// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "util/RealClock.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>
#include <time.h>

namespace RealClockTest_cpp {

using namespace jasperengine;

TEST(RealClock, CountsRealTime){
    using Clock = std::chrono::steady_clock;
    const Clock::time_point outerStart = Clock::now();
    const uint64_t first = RealClock::now();
    const Clock::time_point innerStart = Clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const Clock::time_point innerEnd = Clock::now();
    const uint64_t second = RealClock::now();
    const Clock::time_point outerEnd = Clock::now();
    const double elapsed = (double)(second - first) / 1e9;
    // (a millisecond for two clocks of the system that do not tick together)
    EXPECT_GE(elapsed, std::chrono::duration<double>(innerEnd - innerStart).count() - 0.001);
    EXPECT_LE(elapsed, std::chrono::duration<double>(outerEnd - outerStart).count() + 0.001);
}

#if defined(__linux__)
// a test cannot put the machine to sleep: it is the system's clock that counts it
TEST(RealClock, IsTheClockThatCountsTheSleep){
    auto bootTime = []{
        struct timespec time;
        clock_gettime(CLOCK_BOOTTIME, &time);
        return (uint64_t)time.tv_sec * 1000000000u + (uint64_t)time.tv_nsec;
    };
    const uint64_t before = bootTime();
    const uint64_t now = RealClock::now();
    EXPECT_GE(now, before);
    EXPECT_LE(now, bootTime());
}
#endif

}  // namespace RealClockTest_cpp
