// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// 16-bit maths on a GPU that has none (docs/specs/S108-shader-cost.md R33). A desktop GPU runs `mediump` as 32-bit, so
// a precision cut looks perfect in the editor and can break on a phone. roundHalfPrecision rewrites a compiled SPIR-V
// module so that every reduced-precision result is rounded to what 16 bits hold, before it is translated to the
// editor's graphics API.
//
// The rounding is bit maths (a small function added to the module), not OpQuantizeToF16: SPIRV-Cross translates that
// one to packHalf2x16, which GLSL 4.1 does not have, and does not translate it for HLSL at all.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    struct HalfPrecisionCount {
        size_t reduced = 0;      // results the module computes with reduced precision (RelaxedPrecision)
        size_t unsupported = 0;  // of those, the ones of a type that cannot be rounded here (a whole array or struct)
    };

    // Counts a module's reduced-precision results; false for a damaged module
    bool countHalfPrecision(const std::vector<uint32_t>& spirv, HalfPrecisionCount& count);

    // Rounds every reduced-precision float to the nearest 16-bit one (ties to even; over 65504 is infinity, under
    // 2^-14 is 0, as a GPU may do) and wraps every reduced-precision integer to 16 bits. A module without any stays as
    // it is. False for a damaged module, which is left alone.
    bool roundHalfPrecision(std::vector<uint32_t>& spirv, HalfPrecisionCount& count);

}
