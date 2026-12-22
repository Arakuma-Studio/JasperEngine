// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>

namespace jasperengine::editor::mcp {

    // When a screenshot's waits give up (#1441). A timeout_seconds the caller gave is a wall-clock
    // cap, as always. The default one gives up only once the wait has also seen kMinFrames frames:
    // under a loaded software renderer a frame takes seconds, and the 30 s held too few of them. It
    // still ends with no frame for kNoFrameMs (wait's rule) and at kMaxMs in all, before a client's
    // 120 s wait for the reply (docs/mcp/cli.md).
    struct CaptureDeadline {
        static constexpr long long kNoFrameMs = 60000;
        static constexpr long long kMaxMs = 110000;
        static constexpr uint64_t kMinFrames = 10;

        long long limitMs = 30000;
        bool explicitLimit = true;
        long long startMs = 0;
        uint64_t startFrame = 0;
        long long lastFrameMs = 0;
        uint64_t lastFrame = 0;

        void start(long long nowMs, uint64_t frame) {
            startMs = lastFrameMs = nowMs;
            startFrame = lastFrame = frame;
        }

        // the time and frame index now: true when the waits give up
        bool expired(long long nowMs, uint64_t frame) {
            if (frame != lastFrame) {
                lastFrame = frame;
                lastFrameMs = nowMs;
            }
            const long long waited = nowMs - startMs;
            if (explicitLimit)
                return waited >= limitMs;
            if (waited >= kMaxMs || nowMs - lastFrameMs >= kNoFrameMs)
                return true;
            return waited >= limitMs && frame - startFrame >= kMinFrames;
        }

        // the longest a wait may be armed for (each one re-checks expired() every frame)
        long long armMs(long long nowMs) const {
            const long long cap = explicitLimit ? limitMs : kMaxMs;
            const long long left = startMs + cap - nowMs;
            return left > 50 ? left : 50;
        }
    };

}
