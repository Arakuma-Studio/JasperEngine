// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A GameObject handle that outlives what it names. Kept by Lua past its scene's deletion (a module
// table across a scene load, the port's S335) its scene pointer dangles: every call was a
// use-after-free. Kept past its GameObject's destruction (WS44) each call logged an engine error
// even inside pcall. Both now raise a Lua error before the call, nothing logged; `exists`,
// `entity`, `scene` and `entityOwned` still answer (engine/libs/luabridge3/PATCHES.md, change 9).

#include "Scene.h"
#include "object/EntityHandle.h"
#include "object/GameObject.h"
#include "script/LuaBinding.h"
#include "../ecs/EcsTestUtil.h"
#include "LogCapture.h"

#include "lua.hpp"
#include "LuaBridge.h"

#include <gtest/gtest.h>

#include <string>

namespace EntityHandleTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // runs a chunk; "" on success, else the error message
    std::string runHandleLua(const std::string& code){
        lua_State* L = LuaBinding::getLuaState();
        if (luaL_loadstring(L, code.c_str()) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK){
            std::string error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error)";
            lua_pop(L, 1);
            return error;
        }
        return std::string();
    }

    void setEntityGlobal(Entity entity){
        lua_State* L = LuaBinding::getLuaState();
        lua_pushinteger(L, static_cast<lua_Integer>(entity));
        lua_setglobal(L, "handleEntity");
    }

}

TEST(EntityHandle, CopiesWatchTheirScene){
    Scene* scene = new Scene();
    const Entity entity = makeTransformEntity(*scene);
    GameObject observer(scene, entity);
    GameObject copy(observer);
    GameObject assigned(scene, NULL_ENTITY);
    assigned = observer;
    for (const GameObject* handle : {&observer, &copy, &assigned}){
        EXPECT_EQ(handle->getScene(), scene);
        EXPECT_TRUE(static_cast<bool>(*handle));
    }

    delete scene;
    for (const GameObject* handle : {&observer, &copy, &assigned}){
        // checked first: a handle that still holds the deleted scene would read it next
        ASSERT_EQ(handle->getScene(), nullptr) << "no dangling scene pointer";
        EXPECT_FALSE(static_cast<bool>(*handle));
        EXPECT_EQ(handle->getEntity(), entity);
    }
}

TEST(EntityHandle, LuaCallOnAHandleOfADeletedSceneRaises){
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_NE(L, nullptr);
    Scene* scene = new Scene();
    const Entity entity = makeTransformEntity(*scene);
    scene->setEntityName(entity, "Kept");
    luabridge::setGlobal(L, GameObject(scene, entity), "keptHandle");
    setEntityGlobal(entity);
    ASSERT_EQ(runHandleLua("assert(keptHandle.name == 'Kept')"), "");
    delete scene;

    LogCapture log;
    EXPECT_EQ(runHandleLua(R"(
        -- a property getter, a member function and a lambda bound as a member: refused before
        -- they touch the deleted scene
        local ok, message = pcall(function() return keptHandle.name end)
        assert(not ok and tostring(message):find("its scene was unloaded", 1, true), "name: " .. tostring(message))
        ok, message = pcall(keptHandle.setActive, keptHandle, false)
        assert(not ok and tostring(message):find("no longer exists", 1, true), "setActive: " .. tostring(message))
        ok, message = pcall(keptHandle.getWorldPosition, keptHandle)
        assert(not ok and tostring(message):find("no longer exists", 1, true), "getWorldPosition: " .. tostring(message))
        ok, message = pcall(function() keptHandle.name = "Other" end)
        assert(not ok, "a property setter")
        -- what still answers
        assert(keptHandle.exists == false, "exists")
        assert(keptHandle.scene == nil, "no scene")
        assert(keptHandle.entity == handleEntity, "entity")
        assert(keptHandle.entityOwned == false, "entityOwned")
        GameObject.destroy(keptHandle)   -- nothing left to destroy
        keptHandle = nil
    )"), "");
    EXPECT_EQ(log.errors().size(), 0u) << log.describeErrors();
}

TEST(EntityHandle, LuaCallOnADestroyedGameObjectRaisesWithoutLogging){
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_NE(L, nullptr);
    Scene scene;
    const Entity live = makeTransformEntity(scene);
    const Entity gone = makeTransformEntity(scene);
    scene.setEntityName(live, "Live");
    luabridge::setGlobal(L, &scene, "handleScene");
    luabridge::setGlobal(L, GameObject(&scene, live), "liveHandle");
    luabridge::setGlobal(L, GameObject(&scene, gone), "staleHandle");
    setEntityGlobal(gone);
    scene.destroyEntity(gone);

    LogCapture log;
    EXPECT_EQ(runHandleLua(R"(
        assert(liveHandle.exists and liveHandle.name == "Live", "a live handle works")
        assert(staleHandle.exists == false, "exists")
        local ok, message = pcall(function() return staleHandle.name end)
        assert(not ok and tostring(message):find("it was destroyed", 1, true), "name: " .. tostring(message))
        ok, message = pcall(staleHandle.getWorldPosition, staleHandle)
        assert(not ok and tostring(message):find("it was destroyed", 1, true), "getWorldPosition: " .. tostring(message))
        -- wrapping a stale id is a probe
        local wrapped = GameObject(handleScene, handleEntity)
        assert(wrapped.exists == false and wrapped.entity == handleEntity, "wrapped stale id")
        ok, message = pcall(wrapped.isActive, wrapped)
        assert(not ok and tostring(message):find("GameObject " .. handleEntity, 1, true), "names the id: " .. tostring(message))
        staleHandle = nil
        liveHandle = nil
        handleScene = nil
    )"), "");
    EXPECT_EQ(log.errors().size(), 0u) << log.describeErrors();
}

}  // namespace EntityHandleTest_cpp
