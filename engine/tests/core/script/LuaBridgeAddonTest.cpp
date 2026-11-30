// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The engine's enum Stack (EnumWrapper, engine/core/script/LuaBridgeAddon.h) on a real property,
// Points.depthWrite. A misspelled enum member is nil, and every value that was not a number read
// the enum's 0 with no word (the port's R698: MaterialDepthWrite.OFF, a missing member, turned
// depth writes on). nil still reads 0, with a warning naming the line once; a string, a boolean or
// a table raises.

#include "Scene.h"
#include "object/Points.h"
#include "script/LuaBinding.h"
#include "LogCapture.h"

#include "lua.hpp"
#include "LuaBridge.h"

#include <gtest/gtest.h>

#include <string>

namespace LuaBridgeAddonTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

TEST(LuaBridgeAddon, EnumWarnsOnNilAndRefusesOtherValues){
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_NE(L, nullptr);
    Scene scene;
    Points points(&scene);
    luabridge::setGlobal(L, &points, "enumPoints");

    LogCapture log;
    const std::string code = R"(
        enumPoints.depthWrite = MaterialDepthWrite.DISABLED
        assert(enumPoints.depthWrite == MaterialDepthWrite.DISABLED, "a member")
        enumPoints.depthWrite = MaterialDepthWrite.OFF -- no such member
        assert(enumPoints.depthWrite == MaterialDepthWrite.AUTO, "nil reads 0, as before")
        for _, wrong in ipairs({ "DISABLED", true, {} }) do
            enumPoints.depthWrite = MaterialDepthWrite.DISABLED
            local ok, message = pcall(function() enumPoints.depthWrite = wrong end)
            assert(not ok, "refused: " .. tostring(wrong))
            assert(enumPoints.depthWrite == MaterialDepthWrite.DISABLED, "unchanged by " .. tostring(wrong))
        end
        for i = 1, 3 do enumPoints.depthWrite = nil end -- one line: one warning
        enumPoints = nil
    )";
    if (luaL_loadstring(L, code.c_str()) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK){
        ADD_FAILURE() << lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    EXPECT_EQ(points.getDepthWrite(), MaterialDepthWrite::AUTO);
    const auto warnings = log.entries(D_LOG_WARN, "nil given for an enum");
    ASSERT_EQ(warnings.size(), 2u);
    EXPECT_NE(warnings[0].message.find(":4:"), std::string::npos) << warnings[0].message;
    EXPECT_NE(warnings[1].message.find(":12:"), std::string::npos) << warnings[1].message;
}

}  // namespace LuaBridgeAddonTest_cpp
