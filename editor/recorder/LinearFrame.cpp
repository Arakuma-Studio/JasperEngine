// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "recorder/LinearFrame.h"

#include "texture/TexturePrepare.h"
#include "util/FloatImage.h"

#include <cmath>
#include <cstring>

namespace jasperengine::editor::recorder {

namespace {

    enum : uint8_t { kInvalid = 1, kClamped = 2 };

    // every half decoded once: 65,536 powers in place of three a pixel
    struct LinearTable {
        std::vector<uint16_t> value;
        std::vector<uint8_t> flags;

        LinearTable() : value(65536), flags(65536) {
            for (uint32_t i = 0; i < 65536; i++) {
                const float encoded = jasperengine::halfToFloat((uint16_t)i);
                float linear = 0.0f;
                if (std::isnan(encoded) || encoded < 0.0f) {
                    flags[i] = kInvalid;
                } else if (encoded > 0.0f) {
                    linear = std::pow(encoded, 2.2f);
                    if (!(linear <= kMaxHalf)) {
                        linear = kMaxHalf;
                        flags[i] = kClamped;
                    }
                }
                value[i] = jasperengine::floatToHalf(linear);
            }
        }
    };

    const LinearTable& linearTable() {
        static const LinearTable table;
        return table;
    }

}

uint16_t linearHalf(uint16_t encoded) {
    return linearTable().value[encoded];
}

bool encodeLinearExr(const std::vector<uint8_t>& rgba16f, int width, int height, std::string& bytes, LinearFrameStats& stats, std::string& error) {
    stats = LinearFrameStats();
    const size_t count = width > 0 && height > 0 ? (size_t)width * (size_t)height : 0;
    if (count == 0 || rgba16f.size() != count * 8) {
        error = "the frame is not width * height half-float pixels";
        return false;
    }
    const LinearTable& table = linearTable();
    std::vector<uint16_t> planes[3] = {std::vector<uint16_t>(count), std::vector<uint16_t>(count), std::vector<uint16_t>(count)};
    for (size_t p = 0; p < count; p++) {
        uint16_t pixel[4];
        std::memcpy(pixel, rgba16f.data() + p * 8, sizeof(pixel));
        uint8_t flags = 0;
        for (int c = 0; c < 3; c++) {
            planes[c][p] = table.value[pixel[c]];
            flags |= table.flags[pixel[c]];
        }
        if (flags & kInvalid) stats.invalid++;
        if (flags & kClamped) stats.clamped++;
    }
    return encodeExrHalfRgb(planes[0].data(), planes[1].data(), planes[2].data(), width, height, bytes, &error);
}

}
