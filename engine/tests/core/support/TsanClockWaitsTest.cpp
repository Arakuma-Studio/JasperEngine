// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// libstdc++'s steady-clock waits under GCC's ThreadSanitizer (engine/cmake/TsanClockWaits.c,
// docs/testing.md "Sanitizers"). Without the shim the runtime misses the unlock inside a
// condition_variable::wait_for and the lock of a timed_mutex::try_lock_for, and these tests end the
// binary with a TSan report (double lock, unlock of an unlocked mutex); in other builds they pass
// as plain checks of the waits.

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace TsanClockWaitsTest_cpp {

// The notifier can only take the mutex once the waiter is inside wait_for, which released it
TEST(TsanClockWaits, ConditionWaitForReleasesTheMutexInside){
    std::mutex mutex;
    std::condition_variable changed;
    bool ready = false;
    std::unique_lock<std::mutex> lock(mutex);
    std::thread notifier([&]{
        {
            std::lock_guard<std::mutex> inside(mutex);
            ready = true;
        }
        changed.notify_all();
    });
    const bool woke = changed.wait_for(lock, std::chrono::seconds(30), [&]{ return ready; });
    lock.unlock();
    notifier.join();
    EXPECT_TRUE(woke);
}

// A lock taken with a deadline is held until its unlock, and another thread takes it after
TEST(TsanClockWaits, TimedMutexTryLockForHoldsTheLock){
    std::timed_mutex mutex;
    ASSERT_TRUE(mutex.try_lock_for(std::chrono::seconds(30)));
    mutex.unlock();
    bool taken = false;
    std::thread other([&]{
        taken = mutex.try_lock_for(std::chrono::seconds(30));
        if (taken) mutex.unlock();
    });
    other.join();
    EXPECT_TRUE(taken);
}

}  // namespace TsanClockWaitsTest_cpp
