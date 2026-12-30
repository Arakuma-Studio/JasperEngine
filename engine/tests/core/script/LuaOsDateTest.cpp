// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// os.date takes the same formats on every system and writes the same text (engine/libs/lua/PATCHES.md 7).

#include "lua.hpp"

#include <gtest/gtest.h>

#include <string>
#include <utility>

namespace LuaOsDateTest_cpp {

namespace {

    // os.date("!%<option>", 2026-07-04 03:05:07 UTC), or the error's text
    std::string luaDate(lua_State* L, const std::string& option){
        lua_settop(L, 0);
        lua_getglobal(L, "os");
        lua_getfield(L, -1, "date");
        lua_pushstring(L, ("!%" + option).c_str());
        lua_pushinteger(L, 1783134307);
        lua_pcall(L, 2, 1, 0);
        return lua_tostring(L, -1);
    }

}

TEST(LuaOsDate, TakesEveryFormatOnEverySystem){
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    // what the Windows runtime, glibc, musl, bionic and Apple's libc write in the C locale
    const std::pair<const char*, const char*> formats[] = {
        {"a", "Sat"}, {"A", "Saturday"}, {"b", "Jul"}, {"B", "July"}, {"c", "Sat Jul  4 03:05:07 2026"}, {"C", "20"}, {"d", "04"},
        {"D", "07/04/26"}, {"e", " 4"}, {"F", "2026-07-04"}, {"g", "26"}, {"G", "2026"}, {"h", "Jul"}, {"H", "03"}, {"I", "03"},
        {"j", "185"}, {"m", "07"}, {"M", "05"}, {"n", "\n"}, {"p", "AM"}, {"r", "03:05:07 AM"}, {"R", "03:05"}, {"S", "07"},
        {"t", "\t"}, {"T", "03:05:07"}, {"u", "6"}, {"U", "26"}, {"V", "27"}, {"w", "6"}, {"W", "26"}, {"x", "07/04/26"},
        {"X", "03:05:07"}, {"y", "26"}, {"Y", "2026"}, {"%", "%"},
        {"Ec", "Sat Jul  4 03:05:07 2026"}, {"EC", "20"}, {"Ex", "07/04/26"}, {"EX", "03:05:07"}, {"Ey", "26"}, {"EY", "2026"},
        {"Od", "04"}, {"Oe", " 4"}, {"OH", "03"}, {"OI", "03"}, {"Om", "07"}, {"OM", "05"}, {"OS", "07"}, {"Ou", "6"}, {"OU", "26"},
        {"OV", "27"}, {"Ow", "6"}, {"OW", "26"}, {"Oy", "26"},
        {"#c", "Saturday, July 04, 2026 03:05:07"}, {"#x", "Saturday, July 04, 2026"}, {"#d", "4"}, {"#H", "3"}, {"#I", "3"},
        {"#j", "185"}, {"#m", "7"}, {"#M", "5"}, {"#S", "7"}, {"#U", "26"}, {"#w", "6"}, {"#W", "26"}, {"#y", "26"}, {"#Y", "2026"}};
    for (const auto& [option, text] : formats)
        EXPECT_EQ(luaDate(L, option), text) << "%" << option;
    // the system's own name of the time zone: accepted everywhere
    for (const char* option : {"z", "Z"})
        EXPECT_EQ(luaDate(L, option).find("invalid conversion"), std::string::npos) << "%" << option;
    // still refused, with the option named
    EXPECT_NE(luaDate(L, "Q").find("invalid conversion specifier '%Q'"), std::string::npos);
    lua_settop(L, 0);
    // one zero stays
    ASSERT_EQ(luaL_dostring(L, "return os.date('!%#H:%#M', 0)"), LUA_OK);
    EXPECT_STREQ(lua_tostring(L, -1), "0:0");
    lua_close(L);
}

}  // namespace LuaOsDateTest_cpp
