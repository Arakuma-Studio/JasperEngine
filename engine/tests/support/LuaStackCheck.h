// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPER_TEST_LUA_STACK_CHECK_H
#define JASPER_TEST_LUA_STACK_CHECK_H

#include <gtest/gtest.h>

namespace jasperengine::test {

    // Fails a test that ends with more or fewer values on the engine's Lua stack than it started with, and
    // puts the height back. The process shares one Lua state: what a test, or the engine code it calls,
    // leaves there is found by a later test that has nothing to do with it (#1580), and in a game it adds
    // up until the stack overflows. TestMain installs it in every test binary.
    class LuaStackCheck : public ::testing::EmptyTestEventListener {
    public:
        void OnTestStart(const ::testing::TestInfo&) override;
        void OnTestEnd(const ::testing::TestInfo&) override;
    };

}

#endif
