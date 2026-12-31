// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "RealClock.h"

#if defined(_WIN32)
#include <chrono>
#else
#include <time.h>
#endif

using namespace jasperengine;

uint64_t RealClock::now(){
#if defined(_WIN32)
    // QueryPerformanceCounter: it counts the sleep
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#else
#if defined(__linux__)
    const clockid_t clock = CLOCK_BOOTTIME;     // Android too: CLOCK_MONOTONIC stops in a sleep
#else
    const clockid_t clock = CLOCK_MONOTONIC;    // Apple's counts the sleep
#endif
    struct timespec time;
    clock_gettime(clock, &time);
    return static_cast<uint64_t>(time.tv_sec) * 1000000000u + static_cast<uint64_t>(time.tv_nsec);
#endif
}
