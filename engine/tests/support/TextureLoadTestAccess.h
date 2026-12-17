// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPER_TEST_TEXTURE_LOAD_TEST_ACCESS_H
#define JASPER_TEST_TEXTURE_LOAD_TEST_ACCESS_H

#include "jobs/JobSystem.h"
#include "pool/TextureDataPool.h"

#include <gtest/gtest.h>
#include <mutex>
#include <string>

namespace jasperengine {

    struct TextureLoadTestAccess {
        static size_t stoppingCount(){
            std::lock_guard<std::mutex> lock(TextureDataPool::cacheMutex);
            return TextureDataPool::stoppedBuilds.size();
        }

        static jobs::TaskRef pending(const std::string& id, bool replacement = false){
            std::lock_guard<std::mutex> lock(TextureDataPool::cacheMutex);
            const auto& builds = replacement ? TextureDataPool::backgroundBuilds : TextureDataPool::pendingBuilds;
            const auto it = builds.find(id);
            if (it == builds.end()) return {};
            return it->second.task;
        }

        // Waiting on the handle leaves the pixels unclaimed. A second load or a frame would adopt them.
        static void wait(const std::string& id, bool replacement = false){
            const auto task = pending(id, replacement);
            ASSERT_TRUE(task) << id;
            task.wait();
            EXPECT_EQ(task.status(), jobs::TaskStatus::Completed);
        }
    };

}

#endif
