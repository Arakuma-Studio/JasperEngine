// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// When a screenshot's waits give up (#1441): a given timeout_seconds is a wall-clock cap; the
// default one waits on past its 30 s while its progress stamp moves, gives up after 10 frames in a
// row without progress, and always before 110 s. Content that may never say it is loaded gets 6 s of its
// own once nothing else loads, then is shot as it is (#1629).

#include <gtest/gtest.h>

#include "mcp/tools/CaptureDeadline.h"

#include <cstdint>

namespace CaptureDeadlineTest_cpp {

using jasperengine::editor::mcp::CaptureDeadline;

namespace {

    // a wait started at 1 s, stamp 100; frames 3 s apart (software GL under load), each one check
    struct Wait {
        CaptureDeadline d;
        long long now = 1000;
        explicit Wait(bool explicitLimit) {
            d.limitMs = 30000;
            d.explicitLimit = explicitLimit;
            d.start(now, 100);
        }
        bool frameWith(uint64_t stamp, long long ms = 3000) {
            now += ms;
            return d.expired(now, stamp);
        }
        // a drawn frame of the view, as a shot judges it
        bool view(bool loading, bool contentLoaded) {
            const bool ready = d.contentReady(loading, contentLoaded, now);
            return d.viewReady(ready ? "" : loading ? "texture loads" : "objects");
        }
        long long waited() const { return now - 1000; }
    };

}

TEST(CaptureDeadline, KeepsWaitingPastItsTimeWhileItsWorkMoves) {
    Wait w(false);
    // shaders made one after another for a minute (the first shot of new variants)
    uint64_t stamp = 100;
    while (w.waited() < 66000)
        EXPECT_FALSE(w.frameWith(++stamp)) << "at " << w.waited() << " ms";
}

TEST(CaptureDeadline, ASecondRoundOfWorkAfterASettledFrameKeepsIt) {
    Wait w(false);
    uint64_t stamp = 100;
    while (w.waited() < 30000) EXPECT_FALSE(w.frameWith(++stamp));
    // settled for a few frames, then a frame asks for more shaders
    for (int i = 0; i < CaptureDeadline::kStalledFrames - 2; i++) EXPECT_FALSE(w.frameWith(stamp));
    for (int i = 0; i < 5; i++) EXPECT_FALSE(w.frameWith(++stamp)) << "the second round counts again";
    for (int i = 0; i < CaptureDeadline::kStalledFrames - 1; i++) EXPECT_FALSE(w.frameWith(stamp));
    EXPECT_TRUE(w.frameWith(stamp)) << "then 10 frames without progress";
}

TEST(CaptureDeadline, GivesUpAfterTenFramesWithoutProgress) {
    Wait w(false);
    // nothing moves: a view that never settles fails at about 30 s, as before
    while (w.waited() + 3000 < 30000) EXPECT_FALSE(w.frameWith(100));
    EXPECT_TRUE(w.frameWith(100)) << "at " << w.waited() << " ms";
    EXPECT_LE(w.waited(), 33000);
}

TEST(CaptureDeadline, AGoodFramePastItsTimeGetsTheFramesItLacks) {
    Wait w(false);
    w.d.startView();
    // nothing the stamp counts moves, and the view is good only from past 30 s on
    while (w.waited() + 3000 < 30000) {
        EXPECT_FALSE(w.d.viewReady("objects"));
        EXPECT_FALSE(w.frameWith(100));
    }
    for (int i = 1; i < CaptureDeadline::kReadyFrames; i++) {
        EXPECT_FALSE(w.d.viewReady(""));
        EXPECT_FALSE(w.frameWith(100)) << "good frame " << i;
    }
    EXPECT_TRUE(w.d.viewReady("")) << "shot";
    EXPECT_TRUE(w.frameWith(100)) << "a wait after it gives up by the same rule";
}

TEST(CaptureDeadline, AViewIsNotGivenUpForTheFramesBeforeIt) {
    Wait w(false);
    // the wait before the view's ends past 30 s, one stalled frame short of giving up
    EXPECT_FALSE(w.frameWith(101));
    for (int i = 1; i < CaptureDeadline::kStalledFrames; i++) EXPECT_FALSE(w.frameWith(101, 4000));
    ASSERT_GT(w.waited(), 30000);
    w.d.startView();
    EXPECT_FALSE(w.frameWith(101)) << "the view's first frame, which is not judged";
    for (int i = 1; i < CaptureDeadline::kReadyFrames; i++) {
        EXPECT_FALSE(w.d.viewReady(""));
        EXPECT_FALSE(w.frameWith(101)) << "good frame " << i;
    }
    EXPECT_TRUE(w.d.viewReady("")) << "shot";
}

TEST(CaptureDeadline, AViewThatKeepsTurningBadGivesUpOnABadFrame) {
    Wait w(false);
    w.d.startView();
    bool gaveUp = false;
    int frame = 0;
    while (!gaveUp && w.waited() < CaptureDeadline::kMaxMs) {
        const bool good = ++frame % 3 != 0;  // two good, one bad
        EXPECT_FALSE(w.d.viewReady(good ? "" : "objects"));
        gaveUp = w.frameWith(100);
        EXPECT_FALSE(gaveUp && good);
    }
    EXPECT_TRUE(gaveUp);
    EXPECT_LE(w.waited(), 39000);
}

TEST(CaptureDeadline, ContentThatSettlesPastItsTimeGetsItsWait) {
    Wait w(false);
    w.d.startView();
    // a texture loads until 27 s, then an object is not there yet: 6 s of its own, past the 30 s
    while (w.waited() < 27000) {
        EXPECT_FALSE(w.view(true, false));
        EXPECT_FALSE(w.frameWith(100, 500));
    }
    while (w.waited() < 27000 + CaptureDeadline::kSettleMs - 500) {
        EXPECT_FALSE(w.view(false, false));
        EXPECT_FALSE(w.frameWith(100, 500)) << "gave up at " << w.waited() << " ms, the object still in its 6 s";
    }
    // there at last: shot, whole
    for (int i = 1; i < CaptureDeadline::kReadyFrames; i++) {
        EXPECT_FALSE(w.view(false, true));
        EXPECT_FALSE(w.frameWith(100, 500)) << "good frame " << i;
    }
    EXPECT_TRUE(w.view(false, true));
    EXPECT_FALSE(w.d.stillSettling);
}

TEST(CaptureDeadline, ContentThatNeverSettlesIsShotAfterItsWait) {
    Wait w(false);
    w.d.startView();
    while (w.waited() < 27000) {
        EXPECT_FALSE(w.view(true, false));
        EXPECT_FALSE(w.frameWith(100, 500));
    }
    bool shot = false;
    while (!shot && w.waited() < 60000) {
        shot = w.view(false, false);
        if (!shot) {
            ASSERT_FALSE(w.frameWith(100, 500)) << "gave up at " << w.waited() << " ms";
        }
    }
    EXPECT_TRUE(shot);
    EXPECT_TRUE(w.d.stillSettling) << "the reply says that parts may be missing";
    EXPECT_LE(w.waited(), 27000 + CaptureDeadline::kSettleMs + 1000);
}

TEST(CaptureDeadline, ALoadDoesNotUseUpTheContentsWait) {
    Wait w(false);
    w.d.startView();
    // an object is not there yet, and for 10 s a texture loads
    for (int i = 0; i < 4; i++) {
        EXPECT_FALSE(w.view(false, false));
        EXPECT_FALSE(w.frameWith(100, 500));
    }
    for (int i = 0; i < 20; i++) {
        EXPECT_FALSE(w.view(true, false));
        EXPECT_FALSE(w.frameWith(100, 500));
    }
    // then the object has what is left of its 6 s, not none
    for (int i = 0; i < 4; i++) {
        EXPECT_FALSE(w.d.contentReady(false, false, w.now)) << "shot without the object";
        EXPECT_FALSE(w.d.viewReady("objects"));
        EXPECT_FALSE(w.frameWith(100, 500));
    }
    // and content that keeps turning unloaded between loads is still shot in the end
    int frame = 0;
    while (!w.d.stillSettling && w.waited() < 30000) {
        const bool loading = ++frame % 5 == 0;
        w.view(loading, false);
        w.frameWith(100, 500);
    }
    EXPECT_TRUE(w.d.stillSettling);
}

TEST(CaptureDeadline, AViewHiddenWhileItSettledIsGivenUp) {
    Wait w(false);
    w.d.startView();
    EXPECT_FALSE(w.view(false, false));
    EXPECT_FALSE(w.frameWith(100));
    while (w.waited() + 3000 < 30000) {
        EXPECT_FALSE(w.d.viewReady("the view shown"));
        EXPECT_FALSE(w.frameWith(100));
    }
    EXPECT_FALSE(w.d.viewReady("the view shown"));
    EXPECT_TRUE(w.frameWith(100)) << "at " << w.waited() << " ms: it waits for the view, not for its content";
}

TEST(CaptureDeadline, SaysWhatAGivenUpViewLacked) {
    Wait w(false);
    w.d.startView();
    EXPECT_FALSE(w.d.viewReady("objects"));
    EXPECT_FALSE(w.frameWith(101));
    EXPECT_FALSE(w.d.viewReady(""));
    EXPECT_FALSE(w.frameWith(101));
    EXPECT_FALSE(w.d.viewReady("texture loads"));
    EXPECT_FALSE(w.frameWith(101));
    EXPECT_EQ(w.d.describeView(w.now), "waited 9000 ms, 3 frames, at most 1 good in a row of the 3 needed, "
                                       "last progress 6000 ms before the end, frame 3 still lacked: texture loads");
}

TEST(CaptureDeadline, EndsAtItsCapWithItsWorkStillMoving) {
    Wait w(false);
    uint64_t stamp = 100;
    while (w.waited() + 3000 < CaptureDeadline::kMaxMs) EXPECT_FALSE(w.frameWith(++stamp));
    EXPECT_TRUE(w.frameWith(++stamp)) << "never past 110 s in all";
    EXPECT_EQ(w.d.armMs(1000), CaptureDeadline::kMaxMs);
}

TEST(CaptureDeadline, AGivenTimeoutIgnoresProgress) {
    Wait w(true);
    uint64_t stamp = 100;
    while (w.waited() + 3000 < 30000) EXPECT_FALSE(w.frameWith(++stamp));
    EXPECT_TRUE(w.frameWith(++stamp)) << "a wall-clock cap, as always";
    EXPECT_EQ(w.d.armMs(1000), 30000);
}

}  // namespace CaptureDeadlineTest_cpp
