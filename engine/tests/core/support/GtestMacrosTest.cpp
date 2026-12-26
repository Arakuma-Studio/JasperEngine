// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// googletest's macros on MSVC (libs/googletest/README.jasper.md, "Ours"): a const local initialised from a
// lambda with an EXPECT_ in it was, where its value was used, a constant the compiler made up: what the
// lambda's variable held before the EXPECT_

#include <gtest/gtest.h>

namespace GtestMacrosTest_cpp {

namespace {

    // (volatile: a value no compiler knows. Not in the lambda, where it would keep MSVC from evaluating it)
    volatile float offset = 0.0f;

    bool readAt(int at, float& out) {
        out = static_cast<float>(at) + offset;
        return true;
    }

}

TEST(GtestMacros, AConstTakesWhatALambdaWithAnExpectReturns) {
    const auto read = [&](int at) {
        float out = -1.0f;
        EXPECT_TRUE(readAt(at, out));
        return out;
    };
    const float number = read(30);
    const int whole = static_cast<int>(read(20));
    // (by value: a reference, as EXPECT_EQ takes, reads the variable, which was right)
    EXPECT_FLOAT_EQ(number, 30.0f);
    EXPECT_EQ(whole + 1, 21);
}

}
