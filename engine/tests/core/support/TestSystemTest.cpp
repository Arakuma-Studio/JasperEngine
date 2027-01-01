// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TestSystem.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

namespace TestSystemTest_cpp {

using jasperengine::test::TestSystem;

// A file still loading asks for the paths on an I/O thread while its test ends: what the provider
// captured (an editor test's project) goes next
TEST(TestSystemPaths, ClearingTheProviderWaitsForTheCallThatRuns){
    TestSystem& system = TestSystem::get();
    std::atomic<bool> entered{false}, left{false};
    system.setPathProvider({[&entered, &left]() {
        std::atomic<bool>& end = left;  // (a provider cleared under its call has lost its captures)
        entered = true;
        // long enough that a clear which does not wait returns first
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        end = true;
        return std::string("/project/assets");
    }, nullptr, nullptr});
    std::string path;
    std::thread reader([&system, &path]() { path = system.getAssetPath(); });
    while (!entered) std::this_thread::yield();
    system.clearPathProvider();
    EXPECT_TRUE(left) << "the provider still ran once it was cleared";
    reader.join();
    EXPECT_EQ(path, "/project/assets");
    EXPECT_NE(system.getAssetPath(), "/project/assets");
}

}  // namespace TestSystemTest_cpp
