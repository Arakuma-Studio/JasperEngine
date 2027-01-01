// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// What a script hears when it asks about the GPU before the game's view exists, as the first scene's
// init and onEnable do: a default, and a warning that says when to ask. The answers while a view is
// lost: engine/tests/htmlui/TestViewLoss.cpp.

#include "Engine.h"
#include "Log.h"
#include "device/Device.h"
#include "script/LuaBinding.h"

#include "LogCapture.h"

#include "lua.hpp"

#include <gtest/gtest.h>

#include <string>

namespace LuaDeviceQuestionsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    std::string runDeviceLua(const std::string& code){
        lua_State* L = LuaBinding::getLuaState();
        if (luaL_loadstring(L, code.c_str()) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK){
            std::string error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error)";
            lua_pop(L, 1);
            return error;
        }
        return std::string();
    }

    // the GPU suites of this process leave their view loaded and their device detected
    struct BeforeTheView {
        const bool loaded = Engine::isViewLoaded();
        const DeviceDetection detection = Device::getDetection();
        BeforeTheView(){
            if (loaded) Engine::systemViewDestroyed();
            Device::setDetection(DeviceDetection());
        }
        ~BeforeTheView(){
            Device::resetTier();
            Device::setDetection(detection);
            if (!loaded) return;
            Engine::systemViewLoaded();
            Engine::systemViewChanged();
        }
    };

}

TEST(LuaDeviceBeforeTheView, DeviceAnswersWithDefaultsAndOneWarning){
    const BeforeTheView before;
    ASSERT_FALSE(Device::isTierApplied());
    LogCapture log;
    // a tier that is set does not need the GPU
    EXPECT_EQ(runDeviceLua(R"(
        Device.setTier(DeviceTier.Low)
        assert(Device.tier == DeviceTier.Low and Device.tierApplied == true)
        Device.resetTier()
    )"), "");
    EXPECT_EQ(log.count(D_LOG_WARN, "when the GPU is not known yet"), 0u);

    EXPECT_EQ(runDeviceLua(R"(
        for i = 1, 2 do
            assert(Device.tier == DeviceTier.High and Device.tierApplied == false)
            assert(Device.gpuName == "" and Device.tierReason == "" and Device.gpuDriver == "")
            assert(type(Device.gpuQuirks) == "table")
        end
    )"), "");
    EXPECT_EQ(log.count(D_LOG_WARN, "Device.tier was read before the game's view exists, when the GPU is not known yet"), 1u);
    EXPECT_EQ(log.count(D_LOG_WARN, "when the GPU is not known yet"), 1u) << "one warning for all of Device";
}

TEST(LuaDeviceBeforeTheView, TextureFormatsAreANoWithOneWarning){
    const BeforeTheView before;
    LogCapture log;
    EXPECT_EQ(runDeviceLua(R"(
        for i = 1, 2 do assert(Engine.isTextureFormatSupported("RGBA8") == false) end
        assert(Engine.isTextureFormatSupported("no format") == false)
    )"), "");
    EXPECT_EQ(log.count(D_LOG_WARN, "Engine.isTextureFormatSupported() was asked before the game's view exists"), 1u);
}

TEST(LuaDeviceBeforeTheView, GpuTimingSaysWhenToSetIt){
    const BeforeTheView before;
    LogCapture log;
    EXPECT_EQ(runDeviceLua(R"(
        for i = 1, 2 do
            Profiler.gpuTiming = true
            assert(Profiler.gpuTiming == false)
        end
    )"), "");
    EXPECT_EQ(log.count(D_LOG_WARN, "Profiler.gpuTiming stays false: the game has no view now"), 1u);
}

}
