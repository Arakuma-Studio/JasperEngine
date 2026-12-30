// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// System.supports, and the line a call without effect logs in a development build
// (engine/core/util/PlatformRules.h, PlatformSupport).

#include "Engine.h"
#include "LogCapture.h"
#include "System.h"
#include "util/PlatformRules.h"

#include "lua.hpp"
#include "script/LuaBinding.h"

#include <gtest/gtest.h>

#include <set>
#include <string>

namespace PlatformSupportTest_cpp {

using namespace jasperengine;
using jasperengine::test::LogCapture;

namespace {

    // a call's notes and the build kind, back as they were after the test
    struct DevelopmentBuild {
        const bool before = Engine::isDevelopmentBuild();
        explicit DevelopmentBuild(bool development){
            Engine::setDevelopmentBuild(development);
            PlatformSupport::forgetNotes();
        }
        ~DevelopmentBuild(){
            Engine::setDevelopmentBuild(before);
            PlatformSupport::forgetNotes();
        }
    };

    size_t notes(const LogCapture& log, const std::string& name){
        size_t found = 0;
        for (const auto& entry : log.entries()) found += entry.message.find(name + " does nothing on ") != std::string::npos;
        return found;
    }

    std::string luaSupports(const std::string& name){
        lua_State* L = LuaBinding::getLuaState();
        const std::string code = "return tostring(System.supports('" + name + "'))";
        EXPECT_EQ(luaL_dostring(L, code.c_str()), LUA_OK) << lua_tostring(L, -1);
        const std::string result = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
        lua_pop(L, 1);
        return result;
    }

}

TEST(PlatformSupport, AnswersPerPlatform){
    EXPECT_TRUE(PlatformSupport::supports("System.setWindowSize", Platform::Windows));
    EXPECT_FALSE(PlatformSupport::supports("System.setWindowSize", Platform::Android));
    EXPECT_FALSE(PlatformSupport::supports("System.setWindowSize", Platform::Web));
    EXPECT_FALSE(PlatformSupport::supports("setWindowSize", Platform::iOS)) << "a System function without its class";
    EXPECT_TRUE(PlatformSupport::supports("System.requestFullscreen", Platform::Web));
    EXPECT_FALSE(PlatformSupport::supports("Screen.sleepTimeout", Platform::Linux));
    EXPECT_TRUE(PlatformSupport::supports("Screen.sleepTimeout", Platform::Web));
    EXPECT_TRUE(PlatformSupport::supports("Engine.runInBackground", Platform::Linux));
    EXPECT_FALSE(PlatformSupport::supports("Engine.runInBackground", Platform::Android)) << "a phone always pauses";
    EXPECT_FALSE(PlatformSupport::supports("io.popen", Platform::Android));
    EXPECT_TRUE(PlatformSupport::supports("System.getLocale", Platform::Android)) << "what is not listed works everywhere";
    EXPECT_EQ(PlatformSupport::find("setMousePosition"), nullptr) << "Engine's, so it needs its class";
}

// an entry that every platform has, or none, says nothing
TEST(PlatformSupport, EveryEntryIsPartialAndListedOnce){
    std::set<std::string_view> names;
    for (const PlatformSupport::Entry& entry : PlatformSupport::entries()){
        EXPECT_TRUE(names.insert(entry.name).second) << entry.name;
        EXPECT_NE(entry.platforms, 0) << entry.name;
        EXPECT_NE(entry.platforms, 0x3F) << entry.name;
        EXPECT_NE(entry.name.find('.'), std::string_view::npos) << entry.name;
    }
}

// the test system overrides no window function, as a phone's does not
TEST(PlatformSupport, ACallWithoutEffectSaysSoOnceInADevelopmentBuild){
    DevelopmentBuild build(true);
    LogCapture log;
    System::instance().maximizeWindow();
    System::instance().maximizeWindow();
    System::instance().setWindowSize(640, 360);
    EXPECT_EQ(notes(log, "System.maximizeWindow"), 1u);
    EXPECT_EQ(notes(log, "System.setWindowSize"), 1u);
}

TEST(PlatformSupport, AReleaseBuildSaysNothing){
    DevelopmentBuild build(false);
    LogCapture log;
    System::instance().maximizeWindow();
    System::instance().vibrate(10);
    EXPECT_EQ(notes(log, "System."), 0u);
}

TEST(PlatformSupport, LuaAsksByName){
    ASSERT_NE(LuaBinding::getLuaState(), nullptr);
    LogCapture log;
    EXPECT_EQ(luaSupports("System.getLocale"), "true");
    EXPECT_EQ(luaSupports("getLocale"), "true");
    EXPECT_EQ(luaSupports("Engine.setMousePosition"), PlatformSupport::supports("Engine.setMousePosition", Engine::getPlatform()) ? "true" : "false");
    EXPECT_EQ(luaSupports("getAndroidApiLevel"), "false") << "no test runs on Android";
    EXPECT_TRUE(log.warnings().empty());
    EXPECT_EQ(luaSupports("setWindowSiez"), "false");
    EXPECT_EQ(luaSupports("Nothing.here"), "false");
    EXPECT_EQ(log.count(D_LOG_WARN, "there is no such function or property"), 2u);
}

}  // namespace PlatformSupportTest_cpp
