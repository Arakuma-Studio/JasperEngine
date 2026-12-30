// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Infinities and NaN have one text on every system (engine/libs/lua/PATCHES.md 7).

#include "lua.hpp"

#include <gtest/gtest.h>

#include <string>

namespace LuaNumberTextTest_cpp {

namespace {

    std::string run(const std::string& expression){
        lua_State* L = luaL_newstate();
        luaL_openlibs(L);
        const std::string code = "local nan, inf = 0/0, 1/0 return " + expression;
        EXPECT_EQ(luaL_dostring(L, code.c_str()), LUA_OK) << lua_tostring(L, -1);
        const char* text = lua_tostring(L, -1);
        const std::string result = text ? text : "(nil)";
        lua_close(L);
        return result;
    }

}

// C writes 0/0 as "-nan" on x86 Linux, "nan" on the web and "-nan(ind)" on Windows
TEST(LuaNumberText, NotANumberHasNoSign){
    EXPECT_EQ(run("tostring(nan)"), "nan");
    EXPECT_EQ(run("tostring(-nan)"), "nan");
    EXPECT_EQ(run("'x' .. nan"), "xnan");
    EXPECT_EQ(run("string.format('%s %f %.2f %g %e %a', nan, nan, -nan, nan, -nan, nan)"), "nan nan nan nan nan nan");
    EXPECT_EQ(run("string.format('%+f|% f|%G|%E|%A', nan, nan, nan, nan, nan)"), "nan|nan|NAN|NAN|NAN");
}

TEST(LuaNumberText, InfinitiesKeepTheirSign){
    EXPECT_EQ(run("tostring(inf) .. ' ' .. tostring(-inf)"), "inf -inf");
    EXPECT_EQ(run("string.format('%f %.1f %g %e %a', inf, -inf, inf, -inf, inf)"), "inf -inf inf -inf inf");
    EXPECT_EQ(run("string.format('%+f|% g|%G|%A', inf, inf, -inf, inf)"), "+inf| inf|-INF|INF");
}

TEST(LuaNumberText, WidthsHoldAndZerosDoNotPad){
    EXPECT_EQ(run("string.format('[%8.3f][%-8.3f][%08.3f]', nan, nan, nan)"), "[     nan][nan     ][     nan]");
    EXPECT_EQ(run("string.format('[%8.3f][%-8g][%08.3f]', -inf, -inf, inf)"), "[    -inf][-inf    ][     inf]");
}

TEST(LuaNumberText, FiniteNumbersAreUnchanged){
    EXPECT_EQ(run("string.format('%08.3f|%+.1f|%g|%e', 3.14159, 2.0, 1e20, 0.5)"), "0003.142|+2.0|1e+20|5.000000e-01");
    EXPECT_EQ(run("tostring(2^53) .. ' ' .. tostring(1.0) .. ' ' .. tostring(-0.0)"), "9.007199254741e+15 1.0 -0.0");
}

}  // namespace LuaNumberTextTest_cpp
