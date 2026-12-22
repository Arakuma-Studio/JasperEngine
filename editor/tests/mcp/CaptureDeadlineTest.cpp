// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// When a screenshot's waits give up (#1441): a given timeout_seconds is a wall-clock cap; the
// default one waits on past its 30 s for a few frames on a slow renderer, ends with no frame for
// 60 s, and always before 110 s.

#include <gtest/gtest.h>

#include "mcp/tools/CaptureDeadline.h"

#include <cstdint>

namespace CaptureDeadlineTest_cpp {

using jasperengine::editor::mcp::CaptureDeadline;

namespace {

    CaptureDeadline deadline(bool explicitLimit) {
        CaptureDeadline d;
        d.limitMs = 30000;
        d.explicitLimit = explicitLimit;
        d.start(1000, 500);
        return d;
    }

}

TEST(CaptureDeadline, AGivenTimeoutIsAWallClockCap) {
    CaptureDeadline d = deadline(true);
    EXPECT_FALSE(d.expired(1000 + 29999, 501));
    EXPECT_TRUE(d.expired(1000 + 30000, 502)) << "one frame in 30 s: it gives up, as always";
    EXPECT_EQ(d.armMs(1000), 30000);
}

TEST(CaptureDeadline, TheDefaultGivesUpAtItsTimeOnAFastRenderer) {
    CaptureDeadline d = deadline(false);
    EXPECT_FALSE(d.expired(1000 + 29999, 500 + 900));
    EXPECT_TRUE(d.expired(1000 + 30000, 500 + 1800)) << "a view that never gets ready still fails at 30 s";
}

TEST(CaptureDeadline, TheDefaultWaitsForFramesOnASlowRenderer) {
    CaptureDeadline d = deadline(false);
    // a frame every 9 s (software GL under load): 4 frames in 30 s
    uint64_t frame = 500;
    long long now = 1000;
    for (int i = 0; i < 4; i++) {
        now += 9000;
        EXPECT_FALSE(d.expired(now, ++frame));
    }
    EXPECT_GT(now - 1000, 30000);
    EXPECT_FALSE(d.expired(now, frame)) << "past 30 s with 4 frames: it waits on";
    while (frame < 500 + CaptureDeadline::kMinFrames - 1) {
        now += 9000;
        EXPECT_FALSE(d.expired(now, ++frame));
    }
    now += 9000;
    EXPECT_TRUE(d.expired(now, ++frame)) << "and gives up once it saw kMinFrames frames";
    EXPECT_LT(now - 1000, CaptureDeadline::kMaxMs);
    EXPECT_EQ(d.armMs(1000), CaptureDeadline::kMaxMs);
}

TEST(CaptureDeadline, TheDefaultEndsWithNoFrameAndAtItsCap) {
    CaptureDeadline stalled = deadline(false);
    EXPECT_FALSE(stalled.expired(1000 + 59999, 500));
    EXPECT_TRUE(stalled.expired(1000 + 60000, 500)) << "no frame for 60 s (wait's rule)";

    CaptureDeadline slow = deadline(false);
    uint64_t frame = 500;
    long long now = 1000;
    // a frame every 20 s: never 10 frames before the cap
    while (now - 1000 + 20000 < CaptureDeadline::kMaxMs) {
        now += 20000;
        EXPECT_FALSE(slow.expired(now, ++frame));
    }
    EXPECT_TRUE(slow.expired(1000 + CaptureDeadline::kMaxMs, frame + 1)) << "never past 110 s in all";
}

}  // namespace CaptureDeadlineTest_cpp
