// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "recorder/FrameAccumulator.h"

#include "jobs/JobSystem.h"
#include "texture/TexturePrepare.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace jasperengine::editor::recorder {

namespace {

    constexpr float kEncoding = 2.2f;   // includes/srgb.glsl

    struct DecodeTables {
        std::vector<float> byte;
        std::vector<float> half;            // (0 for what is no colour)
        std::vector<uint8_t> halfInvalid;

        DecodeTables() : byte(256), half(65536), halfInvalid(65536) {
            for (int i = 0; i < 256; i++) byte[(size_t)i] = std::pow((float)i / 255.0f, kEncoding);
            for (uint32_t i = 0; i < 65536; i++) {
                const float encoded = jasperengine::halfToFloat((uint16_t)i);
                if (encoded >= 0.0f) half[i] = std::pow(encoded, kEncoding);
                else halfInvalid[i] = 1;
            }
        }
    };

    const DecodeTables& decodeTables() {
        static const DecodeTables tables;
        return tables;
    }

    // `body` for each row, over the job workers
    template <typename Body>
    void forRows(int height, Body&& body) {
        jobs::parallelFor((size_t)height, [&](size_t y) { body(y); });
    }

}

void FrameAccumulator::begin(int newWidth, int newHeight, bool halfFloat) {
    width = std::max(newWidth, 0);
    height = std::max(newHeight, 0);
    half = halfFloat;
    added = 0;
    invalid = 0;
    sum.assign((size_t)width * (size_t)height * 4, 0.0f);
}

void FrameAccumulator::release() {
    std::vector<float>().swap(sum);
    width = height = added = 0;
    invalid = 0;
}

bool FrameAccumulator::add(const std::vector<uint8_t>& pixels) {
    const size_t row = (size_t)width * 4;
    const size_t channel = half ? 2 : 1;
    if (sum.empty() || pixels.size() != row * (size_t)height * channel) return false;
    const DecodeTables& tables = decodeTables();
    const bool first = added == 0;
    std::atomic<uint64_t> bad{0};
    forRows(height, [&](size_t y) {
        float* to = sum.data() + y * row;
        const uint8_t* from = pixels.data() + y * row * channel;
        if (first) std::fill(to, to + row, 0.0f);
        if (!half) {
            for (size_t i = 0; i < row; i += 4) {
                for (size_t c = 0; c < 3; c++) to[i + c] += tables.byte[from[i + c]];
                to[i + 3] += (float)from[i + 3];
            }
            return;
        }
        uint64_t rowBad = 0;
        for (size_t i = 0; i < row; i += 4) {
            uint16_t texel[4];
            std::memcpy(texel, from + i * 2, sizeof(texel));
            for (size_t c = 0; c < 3; c++) to[i + c] += tables.half[texel[c]];
            to[i + 3] += jasperengine::halfToFloat(texel[3]);
            rowBad += (tables.halfInvalid[texel[0]] | tables.halfInvalid[texel[1]] | tables.halfInvalid[texel[2]]) ? 1 : 0;
        }
        if (rowBad) bad.fetch_add(rowBad, std::memory_order_relaxed);
    });
    invalid += bad.load();
    added++;
    return true;
}

std::vector<uint8_t> FrameAccumulator::resolve() {
    const size_t row = (size_t)width * 4;
    const size_t channel = half ? 2 : 1;
    std::vector<uint8_t> pixels(row * (size_t)height * channel);
    if (added == 0) return pixels;
    const float scale = 1.0f / (float)added;
    forRows(height, [&](size_t y) {
        const float* from = sum.data() + y * row;
        uint8_t* to = pixels.data() + y * row * channel;
        for (size_t i = 0; i < row; i += 4) {
            float value[4];
            for (size_t c = 0; c < 3; c++) value[c] = std::pow(from[i + c] * scale, 1.0f / kEncoding);
            value[3] = from[i + 3] * scale;
            if (half) {
                uint16_t texel[4];
                for (size_t c = 0; c < 4; c++) texel[c] = jasperengine::floatToHalf(value[c]);
                std::memcpy(to + i * 2, texel, sizeof(texel));
            } else {
                for (size_t c = 0; c < 3; c++) to[i + c] = (uint8_t)std::lround(std::clamp(value[c], 0.0f, 1.0f) * 255.0f);
                to[i + 3] = (uint8_t)std::lround(std::clamp(value[3], 0.0f, 255.0f));
            }
        }
    });
    added = 0;
    return pixels;
}

}
