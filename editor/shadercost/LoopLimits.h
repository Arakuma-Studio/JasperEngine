// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Loops a cost counts at their maximum (docs/specs/S108-shader-cost.md). The engine's idiom is
//     for (int i = 0; i < LIGHT_CAPACITY; i++) { if (i >= pixelLightCount()) break; ... }
// and an offline compiler, which cannot know the uniform, counts LIGHT_CAPACITY turns. Its numbers do not show that:
// where it unrolls the loop, the longest path and all the code both hold every copy. The SPIR-V does: here the loops
// are as the source wrote them, since nothing optimises the module before it is translated.
//
// Not seen: a turn that a `continue` skips by a uniform. It is no exit, so such a loop counts as constant.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    // What decides how many turns a loop takes
    enum class LoopCount {
        Constant,   // constants alone: the count is the real one
        Pixel,      // the pixel's own data ends it early (a march that hits): the maximum is some pixel's cost
        PixelCount, // a count that each pixel reads, such as the lights of its tile: the scene decides
        Uniform,    // a uniform, or another value that is the same for the whole draw: the scene decides
        Unknown     // something this reader does not follow
    };

    struct ShaderLoop {
        LoopCount count = LoopCount::Unknown;
        std::optional<uint32_t> maximum;   // the turns it cannot pass, where constants say so
        // A fingerprint of the code that decides when it ends, the same in two modules whatever their ids; 0: none was made.
        // It tells whether a loop with no known maximum is still the same one.
        uint64_t end = 0;

        bool operator==(const ShaderLoop&) const = default;
    };

    // The module's loops, in its order; nullopt for a damaged module
    std::optional<std::vector<ShaderLoop>> shaderLoops(const std::vector<uint32_t>& spirv);

    // The shader's answer: what its loops are, Uniform first, then PixelCount (both: the cost is a ceiling), then
    // Unknown, so that one loop that is not followed hides no other; nullopt (no module) is Unknown
    LoopCount shaderLoopCount(const std::optional<std::vector<ShaderLoop>>& loops);

    // The loops a cost counts at a maximum or in a way nobody knows: neither Constant nor Pixel
    std::vector<ShaderLoop> boundedLoops(const std::optional<std::vector<ShaderLoop>>& loops);

    // "8 and 4 turns", "a maximum that is not known", "no such loop": the turns those loops are counted at, the most first
    std::string loopTurnsText(const std::vector<ShaderLoop>& bounded);

    // How the turns that two versions of a shader are counted at differ. Same: their cycles compare.
    enum class LoopTurns { Same, Fewer, More, Other };
    LoopTurns compareLoopTurns(const std::optional<std::vector<ShaderLoop>>& before, const std::optional<std::vector<ShaderLoop>>& after);

}
