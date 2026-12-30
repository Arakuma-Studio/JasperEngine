// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

namespace jasperengine::editor::mcp {

    // When a screenshot's waits give up (#1441). A timeout_seconds the caller gave is a wall-clock
    // cap, as always. The default one (30 s) gives up past its time only after kStalledFrames frames
    // in a row without progress: a progress stamp (the shader work, the loads and uploads, the
    // preview being current) that did not change. Under a loaded software renderer the first shot of
    // new shader variants needs a minute of creations; a view that settles nowhere still ends at 30 s.
    // kMaxMs in all ends it too, before a client's 120 s wait for the reply (docs/mcp/cli.md). The
    // waits are checked once an editor frame: an editor drawing no frames answers once it draws again.
    // A stopped view is shot after kReadyFrames good frames in a row (viewReady). The default time
    // never ends on a good frame: the frames left are drawn, or the next bad one gives up. Nor does it
    // end while the rest of the content settles (contentReady), which ends by itself (#1629).
    struct CaptureDeadline {
        static constexpr long long kMaxMs = 110000;
        // room for the good frames in a row a settled view needs once its work stopped
        static constexpr int kStalledFrames = 10;
        static constexpr int kReadyFrames = 3;
        // how long a shot waits for the rest of its content once nothing it always waits for loads
        // (objects, HTML UI documents drawn once, stateful effects replaying: some never report it)
        static constexpr long long kSettleMs = 6000;

        long long limitMs = 30000;
        bool explicitLimit = true;
        long long startMs = 0;
        uint64_t lastStamp = 0;
        int stalledFrames = 0;
        long long lastProgressMs = 0;
        // the view's frames (viewReady)
        int frames = 0;
        int readyFrames = 0;
        int mostReadyFrames = 0;
        int lastUnreadyFrame = 0;
        std::string lastUnmet;
        // the rest of the content (contentReady): the time waited for it so far, the last of the
        // view's frames that waited and when, and whether the shot goes on without it
        long long settledMs = 0;
        int settleFrame = -1;
        long long settleFrameMs = 0;
        bool stillSettling = false;

        void start(long long nowMs, uint64_t stamp) {
            startMs = nowMs;
            lastStamp = stamp;
            stalledFrames = 0;
            lastProgressMs = nowMs;
        }

        // whether the content of the frame viewReady judges next can be shot: nothing it always waits
        // for loads, and the rest is loaded or was waited for kSettleMs. The time of a load is not
        // the rest's: an object that waits behind a slow texture still gets its own
        bool contentReady(bool loading, bool contentLoaded, long long nowMs) {
            stillSettling = false;
            if (loading || contentLoaded) return !loading;
            if (settling()) settledMs += nowMs - settleFrameMs;
            if (settledMs >= kSettleMs) return stillSettling = true;
            settleFrame = frames + 1;
            settleFrameMs = nowMs;
            return false;
        }

        // the last frame judged waited for the rest of its content
        bool settling() const { return settleFrame == frames; }

        // a view's own frames start: what stalled before them (the wait for the shaders of any view)
        // does not count against it
        void startView() {
            stalledFrames = 0;
            frames = readyFrames = mostReadyFrames = lastUnreadyFrame = 0;
            settleFrame = -1;
            lastUnmet.clear();
        }

        // a drawn frame of the view, with what it still lacked (empty: a good frame): true when the
        // view can be shot
        bool viewReady(std::string unmet) {
            frames++;
            if (!unmet.empty()) {
                readyFrames = 0;
                lastUnreadyFrame = frames;
                lastUnmet = std::move(unmet);
                return false;
            }
            mostReadyFrames = std::max(mostReadyFrames, ++readyFrames);
            if (readyFrames < kReadyFrames) return false;
            readyFrames = 0;  // the waits after it (the readback) give up by their own frames
            return true;
        }

        // a frame's check, with the time and the progress stamp now: true when the waits give up
        bool expired(long long nowMs, uint64_t stamp) {
            stalledFrames = stamp == lastStamp ? stalledFrames + 1 : 0;
            if (stamp != lastStamp) lastProgressMs = nowMs;
            lastStamp = stamp;
            const long long waited = nowMs - startMs;
            if (explicitLimit)
                return waited >= limitMs;
            if (waited >= kMaxMs)
                return true;
            return waited >= limitMs && stalledFrames >= kStalledFrames && readyFrames == 0 && !settling();
        }

        // the longest a wait may be armed for (each one re-checks expired() every frame)
        long long armMs(long long nowMs) const {
            const long long cap = explicitLimit ? limitMs : kMaxMs;
            const long long left = startMs + cap - nowMs;
            return left > 50 ? left : 50;
        }

        // for the error of a view that was given up
        std::string describeView(long long nowMs) const {
            std::string out = "waited " + std::to_string(nowMs - startMs) + " ms, " + std::to_string(frames) +
                              " frames, at most " + std::to_string(mostReadyFrames) + " good in a row of the " +
                              std::to_string(kReadyFrames) + " needed, last progress " +
                              std::to_string(nowMs - lastProgressMs) + " ms before the end";
            if (lastUnreadyFrame > 0) out += ", frame " + std::to_string(lastUnreadyFrame) + " still lacked: " + lastUnmet;
            return out;
        }
    };

}
