// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The allocation counter itself (AllocationCounter.h): the zero-allocation tests are only as
// good as its counts

#include "AllocationCounter.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <memory>
#include <string>
#include <thread>

TEST(AllocationCounter, CountsTheCallingThreadsAllocations) {
    if (!testsupport::countsAllocations()) GTEST_SKIP() << "this binary cannot count allocations";
    testsupport::ThreadAllocationCount count;
    auto value = std::make_unique<std::string>(100, 'x');
    EXPECT_GE(count.count(), 1u);
    testsupport::ThreadAllocationCount none;
    volatile int sum = 0;
    for (int i = 0; i < 10; i++) sum = sum + i;
    EXPECT_EQ(none.count(), 0u);
}

TEST(AllocationCounter, OtherThreadsDoNotCountForTheCaller) {
    if (!testsupport::countsAllocations()) GTEST_SKIP() << "this binary cannot count allocations";
    // starting a thread allocates on this thread: its state (libstdc++), and under ASan what
    // the sanitizer's pthread_create interceptor allocates; measured with a body that allocates
    // nothing
    testsupport::ThreadAllocationCount start;
    std::thread([]() {}).join();
    const uint64_t startCost = start.count();

    testsupport::AllocationCountScope process;
    testsupport::ThreadAllocationCount mine;
    // the body allocates twice (the string and its buffer)
    std::thread([]() { auto value = std::make_unique<std::string>(100, 'z'); }).join();
    EXPECT_GE(process.count(), startCost + 2u);
    EXPECT_LE(mine.count(), startCost) << "the other thread's allocations counted for the caller";
}

// a drawn frame is counted without its driver's allocations, and with everything the engine makes itself
TEST(AllocationCounter, WhatALibraryAllocatesForItselfIsNotTheProgramsOwn) {
    if (!testsupport::countsAllocations()) GTEST_SKIP() << "this binary cannot count allocations";
    testsupport::OwnAllocationCount own;
    // the C library allocates the stream's state inside fopen
    FILE* file = std::fopen("/dev/null", "r");
    ASSERT_NE(file, nullptr);
    std::fclose(file);
    EXPECT_EQ(own.count(), 0u);
#if defined(JASPERENGINE_SANITIZE_ADDRESS)
    EXPECT_GE(own.libraries(), 1u) << "ASan counts every allocation: the library's has to be told apart";
#endif

    testsupport::OwnAllocationCount mine;
    auto value = std::make_unique<std::string>(100, 'x');
    // (grown inside libstdc++)
    value->append(1000, 'y');
    EXPECT_GE(mine.count(), 3u);
    EXPECT_EQ(mine.libraries(), 0u);
}
