// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// LuaBridge's local change 7 (engine/libs/luabridge3/PATCHES.md) on classes of their own:
// a NaN or infinite float crosses into Lua and back (it raised "can't fit inside a lua number").

#include "script/LuaBinding.h"

#include "lua.hpp"
#include "LuaBridge.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>

namespace LuaBridgePatchesTest_cpp {

namespace patchtypes {

    struct Vec {
        float x = 0;
        float y = 0;
        float z = 0;
    };

    float echo(float value) { return value; }

    void bind(lua_State* L) {
        luabridge::getGlobalNamespace(L)
            .beginClass<Vec>("Vec")
                .addConstructor<void()>()
                .addProperty("x", &Vec::x, &Vec::x)
                .addProperty("y", &Vec::y, &Vec::y)
                .addProperty("z", &Vec::z, &Vec::z)
            .endClass()
            .addFunction("echo", &echo);
    }

    struct LuaState {
        lua_State* L = luaL_newstate();
        LuaState() { luaL_openlibs(L); bind(L); }
        ~LuaState() { lua_close(L); }
        LuaState(const LuaState&) = delete;
        LuaState& operator=(const LuaState&) = delete;

        // "" on success, else the error message
        std::string run(const std::string& code) {
            if (luaL_loadbuffer(L, code.data(), code.size(), "patches") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
                std::string error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error)";
                lua_pop(L, 1);
                return error;
            }
            return std::string();
        }
    };

}

using namespace patchtypes;

TEST(LuaBridgePatches, NonFiniteFloatsCrossBothWays) {
    LuaState state;
    Vec values{std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
               -std::numeric_limits<float>::infinity()};
    luabridge::setGlobal(state.L, &values, "values");
    EXPECT_EQ(state.run(R"LUA(
        assert(values.x ~= values.x, "NaN reads NaN: " .. tostring(values.x))
        assert(values.y == math.huge and values.z == -math.huge, "the infinities")
        local nan = echo(0 / 0)
        assert(nan ~= nan and echo(math.huge) == math.huge and echo(-math.huge) == -math.huge, "arguments and results")
        values.x = 1.5
        values.y = 0 / 0
        values.z = math.huge
        -- a finite number no float holds still raises
        assert(not pcall(echo, 1e300), "1e300 is no float")
    )LUA"), "");
    EXPECT_EQ(values.x, 1.5f);
    EXPECT_TRUE(std::isnan(values.y));
    EXPECT_TRUE(std::isinf(values.z) && values.z > 0);
}

}  // namespace LuaBridgePatchesTest_cpp
