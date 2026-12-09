// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// LuaBridge's local changes 7, 8, 9, 10 and 11 (engine/libs/luabridge3/PATCHES.md) on classes of their own:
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

    // a class, its derived class and an unrelated one (the class identity of change 10)
    struct Shape {
        int sides = 3;
        int getSides() const { return sides; }
        void setSides(int value) { sides = value; }
    };
    struct Square : Shape {
        Square() { sides = 4; }
    };
    struct Other {
        int value = 7;
    };
    int sidesOf(const Shape* shape) { return shape->getSides(); }
    void grow(Shape* shape) { shape->sides++; }

    // change 11: a torn Ticket is refused as an argument, still usable as a member call's object
    struct Ticket {
        bool torn = false;
        bool isTorn() const { return torn; }
    };
    struct Booth {
        Ticket ticket;
        Booth() = default;
        explicit Booth(const Ticket& t) : ticket(t) {}
    };
    int punch(const Ticket& ticket) { return ticket.torn ? -1 : 1; }
    int punchFor(const Ticket* ticket, std::string name) { return ticket ? static_cast<int>(name.size()) : 0; }
    const char* luabridgeRefuseArgument(const Ticket* ticket) {
        return ticket->torn ? "the ticket was torn" : nullptr;
    }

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
            .beginClass<Shape>("Shape")
                .addConstructor<void()>()
                .addFunction("getSides", &Shape::getSides)
                .addFunction("setSides", &Shape::setSides)
            .endClass()
            .deriveClass<Square, Shape>("Square")
                .addConstructor<void()>()
            .endClass()
            .beginClass<Other>("Other")
                .addConstructor<void()>()
            .endClass()
            .beginClass<Ticket>("Ticket")
                .addConstructor<void()>()
                .addFunction("isTorn", &Ticket::isTorn)
            .endClass()
            .beginClass<Booth>("Booth")
                .addConstructor<void (*) (), void (*) (const Ticket&)>()
                .addProperty("ticket", &Booth::ticket, &Booth::ticket)
            .endClass()
            .addFunction("punch", &punch)
            .addFunction("punchFor", &punchFor)
            .addFunction("sidesOf", &sidesOf)
            .addFunction("grow", &grow)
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

// Change 10 (#104): an object of exactly the class asked for is confirmed from its metatable's own
// key; a derived object, a const one, a class table and an unrelated object take the walk they took
// before, with its results and messages
TEST(LuaBridgePatches, ClassIdentityConfirmsOnlyTheExactClass) {
    LuaState state;
    Shape constShape;
    constShape.sides = 5;
    luabridge::setGlobal(state.L, static_cast<const Shape*>(&constShape), "constShape");
    EXPECT_EQ(state.run(R"LUA(
        local shape, square = Shape(), Square()
        assert(shape:getSides() == 3 and sidesOf(shape) == 3, "the exact class")
        grow(shape)
        shape:setSides(shape:getSides() + 1)
        assert(shape:getSides() == 5, "its member calls and arguments")
        assert(square:getSides() == 4 and sidesOf(square) == 4, "a derived object where its base is asked for")
        grow(square)
        assert(square:getSides() == 5, "a derived object as a non-const argument")
        assert(constShape:getSides() == 5 and sidesOf(constShape) == 5, "a const object where a const one is allowed")

        local ok, message = pcall(grow, constShape)
        assert(not ok and tostring(message):find("const", 1, true), "a const object refused as non-const: " .. tostring(message))
        ok, message = pcall(function() return constShape:setSides(1) end)
        assert(not ok, "a const object refused as a non-const self: " .. tostring(message))
        ok, message = pcall(sidesOf, Other())
        assert(not ok and tostring(message):find("Shape", 1, true), "an unrelated object refused: " .. tostring(message))
        ok, message = pcall(Shape.getSides, Shape)
        assert(not ok, "a class table is no object: " .. tostring(message))
    )LUA"), "");
    EXPECT_EQ(constShape.sides, 5) << "the const object was not written";
}

// Change 11 (#417): a class refuses an object as an argument, in an in-place decode (raised at
// once), a decode holding memory (raised once it is destroyed), a property's value and a
// constructor's argument; the object is still a member call's object; nil still passes as a pointer
TEST(LuaBridgePatches, RefusedArgumentRaisesAtTheDecode) {
    LuaState state;
    Ticket torn;
    torn.torn = true;
    luabridge::setGlobal(state.L, &torn, "torn");
    EXPECT_EQ(state.run(R"LUA(
        local good = Ticket()
        assert(punch(good) == 1 and punchFor(good, "ada") == 3 and punchFor(nil, "ada") == 0, "a usable ticket")
        local booth = Booth(good)
        booth.ticket = good
        for _, call in ipairs({ function() return punch(torn) end, function() return punchFor(torn, "ada") end,
                                function() booth.ticket = torn end, function() return Booth(torn) end }) do
            local ok, message = pcall(call)
            assert(not ok and tostring(message):find("the ticket was torn", 1, true), tostring(message))
        end
        assert(torn:isTorn(), "still a member call's object")
    )LUA"), "");
}

}  // namespace LuaBridgePatchesTest_cpp
