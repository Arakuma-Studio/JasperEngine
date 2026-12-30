// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// os.clock() is real time on every system (engine/libs/lua/PATCHES.md 6).

#include "lua.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

namespace LuaOsClockTest_cpp {

namespace {

    struct OsLuaState {
        lua_State* L = luaL_newstate();
        OsLuaState(){ luaL_openlibs(L); }
        ~OsLuaState(){ lua_close(L); }

        double clock(){
            EXPECT_EQ(luaL_dostring(L, "return os.clock()"), LUA_OK) << lua_tostring(L, -1);
            const double value = lua_tonumber(L, -1);
            lua_settop(L, 0);
            return value;
        }
    };

    double realSeconds(){
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

}

// C's clock() is processor time on Linux, macOS and phones: a sleeping process uses none
TEST(LuaOsClock, CountsRealTime){
    OsLuaState state;
    const double outerStart = realSeconds();
    const double first = state.clock();
    const double innerStart = realSeconds();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const double innerEnd = realSeconds();
    const double second = state.clock();
    const double outerEnd = realSeconds();
    // (a millisecond for two clocks of the system that do not tick together)
    EXPECT_GE(first, 0.0);
    EXPECT_GE(second - first, innerEnd - innerStart - 0.001);
    EXPECT_LE(second - first, outerEnd - outerStart + 0.001);

    // another state goes on from the same start
    OsLuaState later;
    EXPECT_GE(later.clock(), second);
}

}  // namespace LuaOsClockTest_cpp
