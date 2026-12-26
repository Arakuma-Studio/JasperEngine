// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The sub-frames of one recorded frame averaged in linear light (Settings::samples,
// docs/specs/S27-editor-tools.md R27b): one float image for the whole take, so its memory does not
// grow with the samples. The average goes back to the format of what was added, so what encodes a
// frame need not know it is one.

#include <cstdint>
#include <vector>

namespace jasperengine::editor::recorder {

    class FrameAccumulator {
    public:
        // RGBA8 frames, or RGBA16F ones with `halfFloat`: colours encoded with the engine's 2.2
        // power, rows in any order. Allocates width * height * 16 bytes
        void begin(int width, int height, bool halfFloat);
        void release();

        // false when the frame is not of begin()'s size and format
        bool add(const std::vector<uint8_t>& pixels);
        int count() const { return added; }
        // the average of the frames added since the last one, in their format; none are left after
        std::vector<uint8_t> resolve();

        // the pixels added so far that were negative or not a number (half floats): they counted as 0
        uint64_t invalidPixels() const { return invalid; }

    private:
        std::vector<float> sum;
        int width = 0;
        int height = 0;
        bool half = false;
        int added = 0;
        uint64_t invalid = 0;
    };

}
