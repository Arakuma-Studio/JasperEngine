// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LuaStackCheck.h"

#include "script/LuaBinding.h"

#include "lua.hpp"

#include <string>

namespace {

    struct LuaStackMark {
        uint64_t generation = 0;
        int height = 0;
    };

    LuaStackMark& luaStackAtTestStart(){
        static LuaStackMark mark;
        return mark;
    }

    LuaStackMark readLuaStack(){
        lua_State* L = jasperengine::LuaBinding::getLuaState();
        return {jasperengine::LuaBinding::getLuaStateGeneration(), L ? lua_gettop(L) : 0};
    }

}

void jasperengine::test::LuaStackCheck::OnTestStart(const ::testing::TestInfo&){
    luaStackAtTestStart() = readLuaStack();
}

void jasperengine::test::LuaStackCheck::OnTestEnd(const ::testing::TestInfo&){
    const LuaStackMark start = luaStackAtTestStart();
    const LuaStackMark now = readLuaStack();
    // a state made during the test starts empty
    const int expected = now.generation == start.generation ? start.height : 0;
    if (now.height == expected)
        return;
    lua_State* L = LuaBinding::getLuaState();
    std::string left;
    for (int i = expected + 1; i <= now.height && i <= expected + 8; i++)
        left += std::string("\n  ") + luaL_typename(L, i);
    if (now.height > expected)
        lua_settop(L, expected);
    // (OnTestEnd runs before googletest stops counting results as this test's)
    ADD_FAILURE() << "the test ends with " << now.height << " value(s) on the engine's Lua stack, it started with " << expected << left;
}
