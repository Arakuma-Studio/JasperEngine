// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// LuaBridge's local changes 7, 8 and 9 (engine/libs/luabridge3/PATCHES.md) on classes of their own:
// a NaN or infinite float crosses into Lua and back (it raised "can't fit inside a lua number"); a
// class-typed member read from Lua (a data member, a member function returning a reference) holds
// its object, so a kept `hit.point` no longer reads freed memory once the hit is collected; a class
// may refuse an object as the object of a member call, before the call runs.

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

    // counts the Hits alive, Lua's included
    struct Hit {
        static int live;
        Vec point;
        Vec normal;
        Hit() { ++live; }
        Hit(const Hit& other) : point(other.point), normal(other.normal) { ++live; }
        Hit& operator=(const Hit&) = default;
        ~Hit() { --live; }
        Vec& pointRef() { return point; }
        const Vec& normalRef() const { return normal; }
    };
    int Hit::live = 0;

    Hit makeHit() {
        Hit hit;
        hit.point = {1, 2, 3};
        hit.normal = {0, 1, 0};
        return hit;
    }

    float echo(float value) { return value; }

    // refused as the object of a member call while closed
    struct Gate {
        bool open = true;
        int calls = 0;
        int knock() { return ++calls; }
        int count() const { return calls; }
    };

    bool luabridgeRefuseSelf(lua_State* L, const Gate* gate) {
        if (gate->open)
            return false;
        lua_pushliteral(L, "the gate is closed");
        return true;
    }

    void bind(lua_State* L) {
        luabridge::getGlobalNamespace(L)
            .beginClass<Vec>("Vec")
                .addConstructor<void()>()
                .addProperty("x", &Vec::x, &Vec::x)
                .addProperty("y", &Vec::y, &Vec::y)
                .addProperty("z", &Vec::z, &Vec::z)
            .endClass()
            .beginClass<Hit>("Hit")
                .addProperty("point", &Hit::point, &Hit::point)
                .addProperty("normal", &Hit::normalRef)
                .addFunction("pointRef", &Hit::pointRef)
            .endClass()
            .beginClass<Gate>("Gate")
                .addFunction("knock", &Gate::knock)
                .addProperty("count", &Gate::count)
                .addFunction("proxyKnock", +[](Gate* gate) { return gate->knock(); })
                .addFunction("functorKnock", [](Gate& gate) { return gate.knock(); })
            .endClass()
            .addFunction("makeHit", &makeHit)
            .addFunction("echo", &echo)
            .addFunction("liveHits", +[]() { return Hit::live; });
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

TEST(LuaBridgePatches, MemberViewKeepsItsObjectAlive) {
    LuaState state;
    EXPECT_EQ(state.run(R"LUA(
        local hit = makeHit()
        local point, normal, ref = hit.point, hit.normal, hit:pointRef()
        hit = nil
        collectgarbage()
        collectgarbage()
        assert(liveHits() == 1, "the views hold the hit: " .. liveHits())
        assert(point.x == 1 and point.y == 2 and point.z == 3, "point")
        assert(normal.y == 1 and ref.z == 3, "member function results")
        point, normal = nil, nil
        collectgarbage()
        assert(liveHits() == 1, "one view still holds it")
        ref = nil
        collectgarbage()
        collectgarbage()
        assert(liveHits() == 0, "collected with its last view: " .. liveHits())

        -- a view still writes through
        hit = makeHit()
        hit.point.x = 5
        assert(hit.point.x == 5 and hit:pointRef().x == 5, "write through")
        hit = nil
        collectgarbage()
        collectgarbage()
    )LUA"), "");
    EXPECT_EQ(Hit::live, 0);
}

TEST(LuaBridgePatches, RefusedObjectRaisesBeforeTheCall) {
    LuaState state;
    Gate gate;
    luabridge::setGlobal(state.L, &gate, "gate");
    ASSERT_EQ(state.run("assert(gate:knock() == 1 and gate:proxyKnock() == 2 and gate:functorKnock() == 3 and gate.count == 3)"), "");

    gate.open = false;
    EXPECT_EQ(state.run(R"LUA(
        for _, call in ipairs({ function() return gate:knock() end, function() return gate:proxyKnock() end,
                                function() return gate:functorKnock() end, function() return gate.count end }) do
            local ok, message = pcall(call)
            assert(not ok and tostring(message):find("the gate is closed", 1, true), tostring(message))
        end
        -- other classes are not checked
        local v = Vec()
        v.x = 2
        assert(v.x == 2)
    )LUA"), "");
    EXPECT_EQ(gate.calls, 3) << "no refused call ran";
}

}  // namespace LuaBridgePatchesTest_cpp
