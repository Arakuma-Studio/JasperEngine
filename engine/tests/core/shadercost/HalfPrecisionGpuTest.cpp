// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S108 R33: the 16-bit emulation on a real graphics API. It lives in this tree because only this one has a device for a
// test (docs/testing.md); the editor's sources it uses need nothing of the editor.

#include "../../../../editor/shadercost/HalfPrecisionProbe.h"

#include "GpuEnvironment.h"

#include <gtest/gtest.h>

namespace HalfPrecisionGpuTest_cpp {

using jasperengine::editor::shadercost::HalfPrecisionProbe;
using jasperengine::test::GpuEnvironment;

namespace {

    HalfPrecisionProbe::State run(HalfPrecisionProbe& probe) {
        HalfPrecisionProbe::State state = probe.advance();
        while (state == HalfPrecisionProbe::State::Waiting) {
            GpuEnvironment::drawFrames(1);
            state = probe.advance();
        }
        return state;
    }

}

TEST(HalfPrecisionGpu, TheRewrittenShaderRoundsLikeASixteenBitFloat) {
    JASPER_REQUIRE_GPU();
    HalfPrecisionProbe probe;
    EXPECT_EQ(run(probe), HalfPrecisionProbe::State::Works) << probe.problem();
}

TEST(HalfPrecisionGpu, ADesktopGpuRunsMediumpAt32BitsWithoutIt) {
    JASPER_REQUIRE_GPU();
    if (!GpuEnvironment::isReferenceRenderer()) return;   // some hardware has 16-bit maths of its own
    HalfPrecisionProbe probe(false);
    EXPECT_EQ(run(probe), HalfPrecisionProbe::State::Fails);
    EXPECT_NE(probe.problem().find("did not round"), std::string::npos) << probe.problem();
}

}
