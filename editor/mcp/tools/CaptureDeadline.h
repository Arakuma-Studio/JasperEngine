// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>

namespace jasperengine::editor::mcp {

    // When a screenshot's waits give up (#1441). A timeout_seconds the caller gave is a wall-clock
    // cap, as always. The default one (30 s) gives up past its time only after kStalledFrames frames
    // in a row without progress: a progress stamp (the shader work, the loads and uploads, the
    // preview being current) that did not change. Under a loaded software renderer the first shot of
    // new shader variants needs a minute of creations; a view that settles nowhere still ends at 30 s.
    // kMaxMs in all ends it too, before a client's 120 s wait for the reply (docs/mcp/cli.md). The
    // waits are checked once an editor frame: an editor drawing no frames answers once it draws again.
    struct CaptureDeadline {
        static constexpr long long kMaxMs = 110000;
        // room for the 3 good frames in a row a settled view needs once its work stopped
        static constexpr int kStalledFrames = 10;

        long long limitMs = 30000;
        bool explicitLimit = true;
        long long startMs = 0;
        uint64_t lastStamp = 0;
        int stalledFrames = 0;

        void start(long long nowMs, uint64_t stamp) {
            startMs = nowMs;
            lastStamp = stamp;
            stalledFrames = 0;
        }

        // a frame's check, with the time and the progress stamp now: true when the waits give up
        bool expired(long long nowMs, uint64_t stamp) {
            stalledFrames = stamp == lastStamp ? stalledFrames + 1 : 0;
            lastStamp = stamp;
            const long long waited = nowMs - startMs;
            if (explicitLimit)
                return waited >= limitMs;
            if (waited >= kMaxMs)
                return true;
            return waited >= limitMs && stalledFrames >= kStalledFrames;
        }

        // the longest a wait may be armed for (each one re-checks expired() every frame)
        long long armMs(long long nowMs) const {
            const long long cap = explicitLimit ? limitMs : kMaxMs;
            const long long left = startMs + cap - nowMs;
            return left > 50 ? left : 50;
        }
    };

}
