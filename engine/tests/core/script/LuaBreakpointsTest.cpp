// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Lua breakpoints and logpoints (engine/core/script/LuaBreakpoints.h, docs/specs/script-debugging.md
// AC14, AC17): a hit's snapshot, conditions, hit counts, logpoints, coroutines, lines with code,
// Debug.breakPlay() and the pause request, no hook without a breakpoint, and the line hook's cost.

#include "debug/PlayBreak.h"
#include "script/LuaBinding.h"
#include "script/LuaBreakpoints.h"
#include "script/LuaHooks.h"
#include "support/AllocationCounter.h"
#include "LogCapture.h"

#include "lua.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <set>
#include <string>

namespace LuaBreakpointsTest_cpp {

using namespace jasperengine;
using jasperengine::test::LogCapture;

namespace {

    const char* const SCRIPT =
        "local count = 0\n"                         // 1
        "local Mover = {__name = 'Mover'}\n"         // 2
        "function Mover:step(dt)\n"                  // 3
        "    local speed = 2 * dt\n"                 // 4
        "    count = count + 1\n"                    // 5
        "    self.x = (self.x or 0) + speed\n"       // 6
        "    return self.x\n"                        // 7
        "end\n"                                      // 8
        "\n"                                         // 9
        "mover = setmetatable({x = 1, name = 'm'}, {__index = Mover})\n"  // 10
        "function moverLoop() while true do mover:step(0.5) coroutine.yield() end end\n";  // 11

    LuaBreakpoint at(uint32_t id, int line) {
        LuaBreakpoint breakpoint;
        breakpoint.id = id;
        breakpoint.file = "scripts/Mover.lua";
        breakpoint.sources = {"@scripts/Mover.lua"};
        breakpoint.line = line;
        return breakpoint;
    }

    class LuaBreakpointsTest : public ::testing::Test {
    protected:
        lua_State* L = nullptr;

        void SetUp() override {
            L = LuaBinding::getLuaState();
            ASSERT_NE(L, nullptr);
            LuaBreakpoints::set({});
            LuaBreakpoints::clearHits();
            PlayBreak::setEnabled(true);
            PlayBreak::take();
            ASSERT_EQ(load(SCRIPT), "");
        }

        void TearDown() override {
            LuaBreakpoints::set({});
            LuaBreakpoints::clearHits();
            PlayBreak::setEnabled(false);
            run("mover, moverLoop, moverCo = nil, nil, nil; collectgarbage()");
        }

        std::string load(const std::string& code) {
            if (luaL_loadbuffer(L, code.data(), code.size(), "@scripts/Mover.lua") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
                std::string message = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
                lua_pop(L, 1);
                return message;
            }
            return "";
        }

        std::string run(const std::string& code) {
            if (luaL_loadbuffer(L, code.data(), code.size(), "=test") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
                std::string message = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
                lua_pop(L, 1);
                return message;
            }
            return "";
        }

        static std::string valueOf(const std::vector<std::pair<std::string, std::string>>& values, const std::string& name) {
            for (const auto& [key, value] : values) {
                if (key == name) return value;
            }
            return "<none>";
        }
    };

}

TEST_F(LuaBreakpointsTest, NoBreakpointNoHook) {
    EXPECT_FALSE(LuaHooks::armed(LuaHooks::Client::Breakpoints));
    LuaBreakpoints::set({at(1, 5)});
    EXPECT_TRUE(LuaHooks::armed(LuaHooks::Client::Breakpoints));
    LuaBreakpoint disabled = at(1, 5);
    disabled.enabled = false;
    LuaBreakpoints::set({disabled});
    EXPECT_FALSE(LuaHooks::armed(LuaHooks::Client::Breakpoints));
}

TEST_F(LuaBreakpointsTest, AHitRecordsItsSnapshotAndAsksForThePause) {
    LogCapture log;
    LuaBreakpoints::set({at(1, 6)});
    ASSERT_EQ(run("mover:step(0.5)"), "");
    const std::vector<LuaBreakpointHit> hits = LuaBreakpoints::recentHits(10);
    ASSERT_EQ(hits.size(), 1u);
    const LuaBreakpointHit& hit = hits[0];
    EXPECT_EQ(hit.kind, "break");
    EXPECT_EQ(hit.file, "scripts/Mover.lua");
    EXPECT_EQ(hit.line, 6);
    EXPECT_EQ(hit.function, "step");
    EXPECT_EQ(hit.hit, 1u);
    EXPECT_EQ(valueOf(hit.locals, "dt"), "0.5");
    EXPECT_EQ(valueOf(hit.locals, "speed"), "1");
    EXPECT_EQ(valueOf(hit.upvalues, "count"), "1");
    EXPECT_EQ(valueOf(hit.selfFields, "x"), "1");
    EXPECT_EQ(valueOf(hit.selfFields, "name"), "\"m\"");
    EXPECT_NE(hit.traceback.find("scripts/Mover.lua:6"), std::string::npos) << hit.traceback;
    std::string reason;
    EXPECT_TRUE(PlayBreak::take(&reason));
    EXPECT_EQ(reason, "breakpoint scripts/Mover.lua:6");
    EXPECT_EQ(log.count(D_LOG_WARN, "Breakpoint hit at scripts/Mover.lua:6 in step (hit 1)"), 1u);
    EXPECT_EQ(LuaBreakpoints::hitsOf(1), 1u);
}

TEST_F(LuaBreakpointsTest, AFalseConditionSkipsTheHit) {
    LuaBreakpoint breakpoint = at(1, 5);
    breakpoint.condition = "self.x > 2";
    LuaBreakpoints::set({breakpoint});
    ASSERT_EQ(run("mover:step(0.5)"), "");   // x 1: skipped
    EXPECT_EQ(LuaBreakpoints::hitTotal(), 0u);
    ASSERT_EQ(run("mover:step(0.5) mover:step(0.5)"), "");   // x 2 then 3
    EXPECT_EQ(LuaBreakpoints::hitTotal(), 1u);
}

TEST_F(LuaBreakpointsTest, AHitCountActsFromThatHitOn) {
    LuaBreakpoint breakpoint = at(1, 7);
    breakpoint.hitCount = 3;
    LuaBreakpoints::set({breakpoint});
    ASSERT_EQ(run("for i = 1, 2 do mover:step(1) end"), "");
    EXPECT_EQ(LuaBreakpoints::hitTotal(), 0u);
    EXPECT_FALSE(PlayBreak::take());
    ASSERT_EQ(run("mover:step(1)"), "");
    ASSERT_EQ(LuaBreakpoints::hitTotal(), 1u);
    EXPECT_EQ(LuaBreakpoints::recentHits(1)[0].hit, 3u);
    EXPECT_TRUE(PlayBreak::take());
}

TEST_F(LuaBreakpointsTest, ALogpointLogsAndGoesOn) {
    LogCapture log;
    LuaBreakpoint breakpoint = at(1, 7);
    breakpoint.logMessage = "x is {self.x}, dt {dt}, {{literal}}, {nope +}";
    LuaBreakpoints::set({breakpoint});
    ASSERT_EQ(run("mover:step(0.5)"), "");
    EXPECT_FALSE(PlayBreak::take());
    ASSERT_EQ(LuaBreakpoints::hitTotal(), 1u);
    const LuaBreakpointHit hit = LuaBreakpoints::recentHits(1)[0];
    EXPECT_EQ(hit.kind, "log");
    EXPECT_EQ(hit.message.rfind("x is 2, dt 0.5, {literal}, {nope +: ", 0), 0u) << hit.message;
    EXPECT_TRUE(hit.locals.empty());
    EXPECT_TRUE(log.contains("x is 2, dt 0.5"));
}

TEST_F(LuaBreakpointsTest, ABreakpointHitsInACoroutineMadeBeforeIt) {
    ASSERT_EQ(run("moverCo = coroutine.create(moverLoop)\ncoroutine.resume(moverCo)"), "");
    LuaBreakpoints::set({at(1, 4)});
    ASSERT_EQ(run("coroutine.resume(moverCo)"), "");
    ASSERT_EQ(LuaBreakpoints::hitTotal(), 1u);
    EXPECT_EQ(LuaBreakpoints::recentHits(1)[0].line, 4);
}

TEST_F(LuaBreakpointsTest, NearestCodeLineCoversNestedFunctions) {
    std::set<int> lines;
    std::string error;
    ASSERT_TRUE(LuaBreakpoints::codeLines(SCRIPT, "@scripts/Mover.lua", lines, error)) << error;
    // inside the nested function Mover:step
    EXPECT_TRUE(lines.count(4));
    EXPECT_TRUE(lines.count(6));
    EXPECT_FALSE(lines.count(9));
    EXPECT_EQ(LuaBreakpoints::nearestCodeLine(lines, 9), 10);
    EXPECT_EQ(LuaBreakpoints::nearestCodeLine(lines, 4), 4);
    EXPECT_EQ(LuaBreakpoints::nearestCodeLine(lines, 500), *lines.rbegin());
    EXPECT_FALSE(LuaBreakpoints::codeLines("local = 1", "@bad.lua", lines, error));
    EXPECT_NE(error.find("bad.lua:1"), std::string::npos) << error;
}

TEST_F(LuaBreakpointsTest, BreakPlayRecordsAHitAndAsksForThePause) {
    LogCapture log;
    ASSERT_EQ(load("local function stop()\n  local why = 'door'\n  Debug.breakPlay()\nend\nstop()"), "");
    std::string reason;
    ASSERT_TRUE(PlayBreak::take(&reason));
    EXPECT_EQ(reason, "Debug.breakPlay() at scripts/Mover.lua:3");
    ASSERT_EQ(LuaBreakpoints::hitTotal(), 1u);
    const LuaBreakpointHit hit = LuaBreakpoints::recentHits(1)[0];
    EXPECT_EQ(hit.kind, "break_play");
    EXPECT_EQ(valueOf(hit.locals, "why"), "\"door\"");
    EXPECT_TRUE(log.contains("Debug.breakPlay() at scripts/Mover.lua:3"));
    // outside Play: nothing
    PlayBreak::setEnabled(false);
    ASSERT_EQ(load("Debug.breakPlay()"), "");
    EXPECT_FALSE(PlayBreak::take());
    EXPECT_EQ(LuaBreakpoints::hitTotal(), 1u);
}

// R33: a breakpoint in another file costs the line hook's bitset test per line
class LuaBreakpointsBench : public LuaBreakpointsTest {};

TEST_F(LuaBreakpointsBench, AnUnrelatedBreakpointCostsLittle) {
    ASSERT_EQ(run("function benchLoop() local x = 0 for i = 1, 1000000 do x = x + i end return x end"), "");
    auto measure = [&]() {
        double best = 1e9;
        for (int round = 0; round < 3; round++) {
            const auto start = std::chrono::steady_clock::now();
            lua_getglobal(L, "benchLoop");
            EXPECT_EQ(lua_pcall(L, 0, 1, 0), LUA_OK);
            lua_pop(L, 1);
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        return best;
    };
    const double none = measure();
    LuaBreakpoint other = at(1, 4);
    other.sources = {"@scripts/Other.lua"};
    LuaBreakpoints::set({other});
    const double one = measure();
    std::printf("[bench] 10^6 Lua lines: %.2f ms without a breakpoint, %.2f ms with one elsewhere (x%.2f)\n", none, one, one / none);
    if (const double slack = testsupport::perfSlack(); slack > 0.0) {
        EXPECT_LE(one, 4.0 * none * slack);
    }
    run("benchLoop = nil");
}

}  // namespace LuaBreakpointsTest_cpp
