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

// Windows' own calls stop at 1970 and at the year 3000, a 32-bit time_t at 1901 and 2038
TEST(LuaOsDate, TakesTheSameYearsOnEverySystem){
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    const auto run = [L](const std::string& code) -> std::string {
        lua_settop(L, 0);
        EXPECT_EQ(luaL_dostring(L, code.c_str()), LUA_OK) << code << ": " << lua_tostring(L, -1);
        const char* text = lua_tostring(L, -1);
        return text ? text : "";
    };
    const struct { const char* time; const char* date; const char* day; } dates[] = {
        {"-1", "1969-12-31 23:59:59", "Wed 365 01 1970"},
        {"-14182940", "1969-07-20 20:17:40", "Sun 201 29 1969"},
        {"-2208988801", "1899-12-31 23:59:59", "Sun 365 52 1899"},
        {"-11676096000", "1600-01-01 00:00:00", "Sat 001 52 1599"},
        {"-62135596800", "1-01-01 00:00:00", "Mon 001 01 1"},
        {"-62167219200", "0-01-01 00:00:00", "Sat 001 52 -1"},
        {"-62167219201", "-1-12-31 23:59:59", "Fri 365 52 -1"},
        {"2147483648", "2038-01-19 03:14:08", "Tue 019 03 2038"},
        {"32535216000", "3001-01-01 00:00:00", "Thu 001 01 3001"},
        {"253402300799", "9999-12-31 23:59:59", "Fri 365 52 9999"},
        {"253402300800", "10000-01-01 00:00:00", "Sat 001 52 9999"},
        {"67768036191676799", "2147485547-12-31 23:59:59", "Wed 365 01 2147485548"}};
    for (const auto& [time, date, day] : dates){
        EXPECT_EQ(run(std::string("return os.date('!%F %T', ") + time + ")"), date) << time;
        EXPECT_EQ(run(std::string("return os.date('!%a %j %V %G', ") + time + ")"), day) << time;
        EXPECT_EQ(run(std::string("return os.date('!%Y %C%y', ") + time + ")").substr(0, 1), std::string(date).substr(0, 1)) << time;
    }
    EXPECT_EQ(run("return os.date('!%c', -14182940)"), "Sun Jul 20 20:17:40 1969");
    EXPECT_EQ(run("return os.date('!%c|%x|%D|%Ex', 253402300800)"), "Sat Jan  1 00:00:00 10000|01/01/00|01/01/00|01/01/00");
    EXPECT_EQ(run("return os.date('!%#c', 253402300800)"), "Saturday, January 01, 10000 00:00:00");

    // a local date gives back its time, a summer and a winter one
    for (const char* time : {"-1", "-14182940", "-30000000", "-3000000000", "-62135596800", "4102444800", "4118000000", "32550000000", "253402300800"})
        EXPECT_EQ(run(std::string("local t = os.date('*t', ") + time + ") return os.time(t)"), time);
    EXPECT_EQ(run("local t = {year = 1969, month = 14, day = -3, hour = 25} os.time(t) return t.year .. '-' .. t.month .. '-' .. t.day .. ' ' .. t.hour"),
              "1970-1-29 1");
    EXPECT_EQ(run("return os.difftime(os.time{year = 1950, month = 1, day = 2}, os.time{year = 1950, month = 1, day = 1})"), "86400.0");
    // past the years an int holds
    EXPECT_EQ(run("return tostring(pcall(os.date, '!%Y', 67768036191676800))"), "false");
    for (const char* time : {"math.mininteger", "math.maxinteger"})
        for (const char* format : {"!%Y", "%Y"})
            EXPECT_EQ(run(std::string("return tostring(pcall(os.date, '") + format + "', " + time + "))"), "false") << time;
    EXPECT_EQ(run("return tostring(pcall(os.time, {year = 2147483647 + 1900, month = 12, day = 40}))"), "false");
    lua_close(L);
}

}  // namespace LuaOsDateTest_cpp
