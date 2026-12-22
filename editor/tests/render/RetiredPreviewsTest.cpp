// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A preview dropped while the uploads its worker queued still wait (the Project window's model
// thumbnail at a project switch or the editor's exit): it goes once the render queue ran past its
// token, on a later frame, and what is left goes with the holder; each exactly once.

#include "render/preview/RetiredPreviews.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>

namespace RetiredPreviewsTest_cpp {

using jasperengine::editor::RetiredPreviews;

namespace {

    // counts its frees; a second one of the same object would be a double free under ASan
    struct Preview {
        int* freed;
        explicit Preview(int* freed): freed(freed) {}
        ~Preview() { ++*freed; }
    };

    // the queue ran every command up to `completed`
    struct Queue {
        uint64_t completed = 0;
        RetiredPreviews::Complete complete() {
            return [this](uint64_t token) { return completed >= token; };
        }
    };

}

TEST(RetiredPreviews, GoesAtOnceWhenTheQueueRanItsUploads) {
    Queue queue;
    queue.completed = 7;
    RetiredPreviews retired(queue.complete());
    int freed = 0;
    retired.retire(std::make_shared<Preview>(&freed), 7);
    EXPECT_EQ(freed, 1);
    EXPECT_EQ(retired.size(), 0u);
}

TEST(RetiredPreviews, WaitsForALaterFrameWhileItsUploadsWait) {
    Queue queue;
    queue.completed = 3;
    RetiredPreviews retired(queue.complete());
    int freed = 0;
    int other = 0;
    retired.retire(std::make_shared<Preview>(&freed), 5);
    retired.retire(std::make_shared<Preview>(&other), 9);
    retired.release();
    EXPECT_EQ(freed, 0) << "its uploads have not run: their pixels stay";
    EXPECT_EQ(retired.size(), 2u);

    queue.completed = 5;
    retired.release();
    EXPECT_EQ(freed, 1);
    EXPECT_EQ(other, 0);
    retired.release();
    EXPECT_EQ(freed, 1) << "freed once";

    queue.completed = 9;
    retired.release();
    EXPECT_EQ(other, 1);
    EXPECT_EQ(retired.size(), 0u);
}

TEST(RetiredPreviews, WhatIsLeftGoesOnceWithTheHolder) {
    Queue queue;
    int freed = 0;
    {
        RetiredPreviews retired(queue.complete());
        retired.retire(std::make_shared<Preview>(&freed), 4);
        retired.release();
        EXPECT_EQ(freed, 0);
    }
    EXPECT_EQ(freed, 1) << "a preview never released (the editor exits) is still freed, once";
}

}  // namespace RetiredPreviewsTest_cpp
