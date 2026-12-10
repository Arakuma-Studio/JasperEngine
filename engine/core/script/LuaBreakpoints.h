// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef LUABREAKPOINTS_H
#define LUABREAKPOINTS_H

// Lua breakpoints and logpoints (docs/specs/script-debugging.md R21-R26, D9-D11). The editor hands
// the user's list over (set); with an enabled one the shared hook (LuaHooks, client Breakpoints)
// gets the line mask, and each line event tests its line in a bitset before anything else. A
// breakpoint hit evaluates its condition and hit count, then records a snapshot (locals, upvalues,
// self's fields, the traceback), logs it with its file and line and asks Play to pause at the end
// of the frame (PlayBreak); a logpoint logs its message with {expressions} evaluated and goes on.
// Debug.breakPlay() records a hit of its own. No breakpoint: no hook. Main thread only.

#include "Export.h"

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

typedef struct lua_State lua_State;

namespace jasperengine {

    struct LuaBreakpoint {
        uint32_t id = 0;
        std::string file;                   // as the user named it (project-relative)
        std::vector<std::string> sources;   // the chunk names it is loaded as ("@scripts/Player.lua")
        int line = 0;                       // 1-based
        std::string condition;              // a Lua expression; empty: always
        std::string logMessage;             // not empty: a logpoint
        int hitCount = 0;                   // > 0: acts from that counted hit on
        bool enabled = true;
    };

    struct LuaBreakpointHit {
        uint64_t id = 0;                    // increasing from 1
        uint32_t breakpoint = 0;            // 0: Debug.breakPlay()
        std::string kind;                   // "break", "log", "break_play"
        std::string file;
        int line = 0;
        std::string function;
        uint64_t hit = 0;                   // the breakpoint's counted hit
        double gameTime = 0.0;
        uint64_t frame = 0;
        std::vector<std::pair<std::string, std::string>> locals;
        std::vector<std::pair<std::string, std::string>> upvalues;
        std::vector<std::pair<std::string, std::string>> selfFields;
        std::string traceback;
        std::string message;
    };

    class JASPERENGINE_API LuaBreakpoints {
    public:
        static constexpr size_t MAX_HITS = 64;
        static constexpr size_t MAX_LOCALS = 32;
        static constexpr size_t MAX_SELF_FIELDS = 16;
        static constexpr size_t MAX_TRACEBACK = 2048;

        // the whole list (the editor's); counts of breakpoints that keep their id stay
        static void set(const std::vector<LuaBreakpoint>& breakpoints);
        static const std::vector<LuaBreakpoint>& list();
        // counted hits of a breakpoint
        static uint64_t hitsOf(uint32_t id);
        // the newest `max` hits, oldest first
        static std::vector<LuaBreakpointHit> recentHits(size_t max);
        static uint64_t hitTotal();
        static void clearHits();

        // The lines with code of a chunk and of every function in it (engine/libs/lua/PATCHES.md 3),
        // from its text, without running it. False with the syntax error otherwise.
        static bool codeLines(const std::string& code, const std::string& chunkName, std::set<int>& lines, std::string& error);
        // the line of `lines` nearest to `line` (the later one on a tie); 0 when there is none
        static int nearestCodeLine(const std::set<int>& lines, int line);

        // Lua's Debug.breakPlay(): a break_play hit at the calling Lua line and the pause request;
        // nothing when Play is not running (PlayBreak not enabled)
        static void breakPlay(lua_State* L);
    };

}

#endif // LUABREAKPOINTS_H
