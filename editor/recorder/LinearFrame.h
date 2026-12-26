// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A frame of an EXR take (docs/specs/S27-editor-tools.md): RenderSystem::getFloatScene as read back
// (RGBA16F, colours encoded with the engine's 2.2 power, includes/srgb.glsl) to linear halves and
// to an OpenEXR file of its R, G and B (ZIP, scanlines). No engine state and no GPU: an encode job's.

#include <cstdint>
#include <string>
#include <vector>

namespace jasperengine::editor::recorder {

    // the highest finite half
    constexpr float kMaxHalf = 65504.0f;

    // the pixels a frame could not store as drawn
    struct LinearFrameStats {
        uint64_t invalid = 0;   // not a number or negative in some channel: 0 in the file
        uint64_t clamped = 0;   // over kMaxHalf in some channel: kMaxHalf in the file
    };

    // the linear half of an encoded one
    uint16_t linearHalf(uint16_t encoded);

    // `rgba16f`: width * height * 8 bytes, rows top first. False with `error`
    bool encodeLinearExr(const std::vector<uint8_t>& rgba16f, int width, int height, std::string& bytes, LinearFrameStats& stats,
                         std::string& error);

}
