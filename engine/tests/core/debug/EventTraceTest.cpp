// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The `events` log category (engine/core/debug/EventTrace.h, docs/specs/script-debugging.md AC3,
// AC8, AC9, AC12): opt-in under a global level, one line per Event and CancellableEvent dispatch
// naming the sender, its field, the listeners, the arguments and the canceller, the failures
// whatever the level, the engine events of scripts, release builds, and no allocation while off.

#include "Engine.h"
#include "debug/EventTrace.h"
#include "log/LogSink.h"
#include "log/Logger.h"
#include "script/LuaBinding.h"
#include "support/AllocationCounter.h"

#include "lua.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace EventTraceTest_cpp {

using namespace jasperengine;

namespace {

    struct Captured {
        LogLevel level;
        std::string text;
    };

    // the `events` records, as they are logged
    class EventsSink : public LogSink {
    public:
        std::vector<Captured>* out;
        explicit EventsSink(std::vector<Captured>* out): out(out) {}
        void write(const LogRecord& record) override {
            if (record.category == &logCategoryEvents()) out->push_back({record.level, std::string(record.text)});
        }
        Delivery delivery() const override { return Delivery::Inline; }
        const char* name() const override { return "test-events"; }
    };

    class EventTraceTest : public ::testing::Test {
    protected:
        lua_State* L = nullptr;
        std::vector<Captured> records;
        Logger::SinkId sink = 0;
        bool development = false;
        LogLevel defaultLevel = LogLevel::Info;

        void SetUp() override {
            L = LuaBinding::getLuaState();
            ASSERT_NE(L, nullptr);
            development = Engine::isDevelopmentBuild();
            defaultLevel = Logger::defaultLevel();
            Engine::setDevelopmentBuild(true);
            sink = Logger::addSink(std::make_unique<EventsSink>(&records));
        }

        void TearDown() override {
            EventTrace::setLogging(false);
            Logger::removeSink(sink);
            Logger::setDefaultLevel(defaultLevel);
            Engine::setDevelopmentBuild(development);
            lua("door, light, guard, ev = nil, nil, nil, nil; collectgarbage()");
        }

        std::string lua(const std::string& code) {
            if (luaL_loadbuffer(L, code.data(), code.size(), "@scripts/Door.lua") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
                std::string message = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
                lua_pop(L, 1);
                return message;
            }
            return "";
        }

        std::vector<std::string> lines(LogLevel level) const {
            std::vector<std::string> out;
            for (const Captured& captured : records) {
                if (captured.level == level) out.push_back(captured.text);
            }
            return out;
        }

        // a door script that owns `opened` and two listener scripts (plain tables shaped like
        // script instances, with no scene)
        void makeScripts() {
            ASSERT_EQ(lua("door = {__name = 'Door', opened = Event(), veto = CancellableEvent()}\n"
                          "function door:open(n) self.opened:invoke(true, n, 'hello') end\n"
                          "function door:tryOpen() return self.veto:invoke() end\n"
                          "light = {__name = 'Light'}\n"
                          "function light:setOn(on) end\n"
                          "guard = {__name = 'Guard'}\n"
                          "function guard:check(e) e:cancel() end\n"
                          "door.opened:addListener(light, 'setOn')\n"
                          "door.opened:addListener(function() end)\n"
                          "door.veto:addListener(guard, 'check')"), "");
        }
    };

}

TEST_F(EventTraceTest, OffByDefaultAndUnderAGlobalLevel) {
    EXPECT_EQ(Logger::categoryLevel(logCategoryEvents()), LogLevel::Warn);
    EXPECT_TRUE(Logger::isOptIn(logCategoryEvents()));
    EXPECT_FALSE(EventTrace::enabled());
    Logger::setDefaultLevel(LogLevel::Trace);
    EXPECT_FALSE(EventTrace::enabled());
    ASSERT_TRUE(Logger::applyLevelSpec("debug"));
    EXPECT_FALSE(EventTrace::enabled());
    makeScripts();
    ASSERT_EQ(lua("door:open(1)"), "");
    EXPECT_TRUE(lines(LogLevel::Info).empty());
    ASSERT_TRUE(Logger::applyLevelSpec("events=info"));
    EXPECT_TRUE(EventTrace::enabled());
}

TEST_F(EventTraceTest, ADispatchLogsOneLineWithSenderFieldListenersAndArguments) {
    makeScripts();
    EventTrace::setLogging(true);
    ASSERT_EQ(lua("door:open(3)"), "");
    const std::vector<std::string> info = lines(LogLevel::Info);
    ASSERT_EQ(info.size(), 1u);
    const std::string& line = info[0];
    EXPECT_EQ(line.rfind("t=", 0), 0u) << line;
    EXPECT_NE(line.find(".opened(true, 3, \"hello\") ->"), std::string::npos) << line;
    EXPECT_NE(line.find("Light:setOn"), std::string::npos) << line;
    EXPECT_NE(line.find("function scripts/Door.lua:9"), std::string::npos) << line;
}

TEST_F(EventTraceTest, ACancellableDispatchNamesItsCanceller) {
    makeScripts();
    EventTrace::setLogging(true);
    ASSERT_EQ(lua("assert(door:tryOpen() == true)"), "");
    const std::vector<std::string> info = lines(LogLevel::Info);
    ASSERT_EQ(info.size(), 1u);
    EXPECT_NE(info[0].find(".veto() -> Guard:check; cancelled by Guard:check"), std::string::npos) << info[0];
}

TEST_F(EventTraceTest, AnInvokeOutsideAMethodNamesItsCallSite) {
    EventTrace::setLogging(true);
    ASSERT_EQ(lua("ev = Event()\nev:addListener(function() end)\nev:invoke(Vector3(1, 2, 3), {1, 2})"), "");
    const std::vector<std::string> info = lines(LogLevel::Info);
    ASSERT_EQ(info.size(), 1u);
    EXPECT_NE(info[0].find("scripts/Door.lua:3.Event(Vector3(1, 2, 3), {2}) ->"), std::string::npos) << info[0];
}

TEST_F(EventTraceTest, FailuresAreLoggedWhateverTheLevel) {
    ASSERT_EQ(lua("ev = Event()\nev:addListener(function() error('boom') end)\nev:invoke()"), "");
    const std::vector<std::string> errors = lines(LogLevel::Error);
    ASSERT_EQ(errors.size(), 1u);
    EXPECT_NE(errors[0].find("Lua Event listener failed: "), std::string::npos) << errors[0];
    EXPECT_NE(errors[0].find("boom"), std::string::npos) << errors[0];
    EXPECT_TRUE(lines(LogLevel::Info).empty());

    // a listener whose script was released before the release reached the Event
    ASSERT_EQ(lua("light = {__name = 'Light'}\nfunction light:setOn() end\n"
                  "ev = Event()\nev:addListener(light, 'setOn')\nlight.__released = true\nev:invoke()"), "");
    const std::vector<std::string> warnings = lines(LogLevel::Warn);
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_NE(warnings[0].find("Event listener Light:setOn skipped: its script was released"), std::string::npos) << warnings[0];

    // the trace marks them
    records.clear();
    EventTrace::setLogging(true);
    ASSERT_EQ(lua("ev = Event()\nev:addListener(function() error('boom') end)\nev:invoke()"), "");
    const std::vector<std::string> info = lines(LogLevel::Info);
    ASSERT_EQ(info.size(), 1u);
    EXPECT_NE(info[0].find("[failed]"), std::string::npos) << info[0];
}

TEST_F(EventTraceTest, EngineEventsOfScripts) {
    EventTrace::setLogging(true);
    // a component event (FunctionSubscribe) through RegisterEvent, and Engine.onUpdate through
    // RegisterEngineEvent: only the first is traced
    ASSERT_EQ(lua("probe = {__name = 'Probe'}\n"
                  "function probe:onLog(message, trace, level) end\n"
                  "function probe:onUpdate() end\n"
                  "RegisterEvent(probe, Log.onMessageReceived, 'onLog')\n"
                  "RegisterEngineEvent(probe, 'onUpdate')"), "");
    records.clear();
    Log::onMessageReceived.call("a message", "", 2);
    Engine::onUpdate.call();
    const std::vector<std::string> info = lines(LogLevel::Info);
    ASSERT_EQ(info.size(), 1u);
    EXPECT_NE(info[0].find("engine event onLog(\"a message\", \"\", 2) -> Probe:onLog"), std::string::npos) << info[0];
    ASSERT_EQ(lua("UnregisterEvent(probe, Log.onMessageReceived, 'onLog')\nUnregisterEngineEvent(probe, 'onUpdate')\nprobe = nil"), "");
}

TEST_F(EventTraceTest, ReleaseBuildNeverTraces) {
    Engine::setDevelopmentBuild(false);
    EventTrace::setLogging(true);
    EXPECT_FALSE(EventTrace::enabled());
    makeScripts();
    ASSERT_EQ(lua("door:open(1)"), "");
    EXPECT_TRUE(lines(LogLevel::Info).empty());
}

TEST_F(EventTraceTest, OffDispatchAllocatesNothing) {
    makeScripts();
    ASSERT_EQ(lua("function eventProbe() for i = 1, 100 do door.opened:invoke(i) end end"), "");
    lua_getglobal(L, "eventProbe");
    ASSERT_EQ(lua_pcall(L, 0, 0, 0), LUA_OK);
    testsupport::ThreadAllocationCount allocations;
    lua_getglobal(L, "eventProbe");
    ASSERT_EQ(lua_pcall(L, 0, 0, 0), LUA_OK);
    if (testsupport::countsAllocations()) {
        EXPECT_EQ(allocations.count(), 0u);
    }
    lua("eventProbe = nil");
}

}  // namespace EventTraceTest_cpp
