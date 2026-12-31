// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Whether this editor's GPU and graphics API really round what HalfPrecision.h tells them to
// (docs/specs/S108-shader-cost.md R33): one small draw whose right answer is known, read back. A comparison believes
// its 16-bit pictures only after it passed; otherwise a precision cut stays "unverified".

#include <memory>
#include <string>

namespace jasperengine::editor::shadercost {

    class HalfPrecisionProbe {
    public:
        enum class State { Waiting, Works, Fails };

        // `round` false draws the same without the rounding: what a GPU that ignores it answers (tests)
        explicit HalfPrecisionProbe(bool round = true);
        ~HalfPrecisionProbe();
        HalfPrecisionProbe(const HalfPrecisionProbe&) = delete;
        HalfPrecisionProbe& operator=(const HalfPrecisionProbe&) = delete;

        // Main thread, in a frame and outside a render pass; again on a later frame while it is Waiting
        State advance();
        const std::string& problem() const { return why; }   // with Fails

    private:
        struct Gpu;
        State fail(const std::string& what);

        std::unique_ptr<Gpu> gpu;
        State state = State::Waiting;
        bool round;
        std::string why;
    };

}
