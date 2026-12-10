// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "LuaBreakpoints.h"

#include "Engine.h"
#include "LuaHooks.h"
#include "LuaValueSummary.h"
#include "debug/PlayBreak.h"
#include "log/Logger.h"

#include "lua.hpp"

#include <algorithm>
#include <cstring>
#include <deque>

using namespace jasperengine;

namespace {

    struct BreakpointEntry {
        LuaBreakpoint breakpoint;
        uint64_t hits = 0;
        // the chunk name it matched last (Lua keeps a chunk's source string while the chunk lives)
        const char* matchedSource = nullptr;
        bool conditionErrorLogged = false;
    };

    std::vector<LuaBreakpoint> breakpointList;
    std::vector<BreakpointEntry> breakpointEntries;
    // lines with an enabled breakpoint (any file): the hook's first test
    std::vector<uint8_t> breakpointLines;
    std::deque<LuaBreakpointHit> breakpointHits;
    uint64_t breakpointHitTotal = 0;
    uint64_t nextBreakpointHitId = 1;

    const LuaValueSummary::Limits BREAKPOINT_SNAPSHOT_LIMITS{64, 1, 8};

    std::string breakpointFileOf(const char* source) {
        if (!source) return "";
        return source[0] == '@' || source[0] == '=' ? std::string(source + 1) : std::string(source);
    }

    bool breakpointMatches(BreakpointEntry& entry, const char* source) {
        if (!source) return false;
        if (source == entry.matchedSource) return true;
        for (const std::string& name : entry.breakpoint.sources) {
            if (name == source) {
                entry.matchedSource = source;
                return true;
            }
        }
        return false;
    }

    void logBreakpointAt(LogLevel level, const std::string& file, int line, const std::string& text) {
        const LogSource where{file.c_str(), "", static_cast<uint32_t>(std::max(0, line))};
        Logger::write(level, logCategoryLua(), text, &where, LogFlagLua | LogFlagNoBacktrace);
    }

    // the frame's locals (temporaries left out), upvalues (_ENV left out) and self's fields
    void snapshotFrame(lua_State* L, lua_Debug* ar, LuaBreakpointHit& hit) {
        const int top = lua_gettop(L);
        if (!lua_checkstack(L, 8)) return;
        for (int n = 1; hit.locals.size() < LuaBreakpoints::MAX_LOCALS; n++) {
            const char* name = lua_getlocal(L, ar, n);
            if (!name) break;
            if (name[0] != '(') {
                hit.locals.emplace_back(name, LuaValueSummary::describe(L, -1, BREAKPOINT_SNAPSHOT_LIMITS));
                if (std::strcmp(name, "self") == 0 && lua_istable(L, -1) && hit.selfFields.empty()) {
                    const int self = lua_gettop(L);
                    lua_pushnil(L);
                    while (lua_next(L, self) != 0 && hit.selfFields.size() < LuaBreakpoints::MAX_SELF_FIELDS) {
                        if (lua_type(L, -2) == LUA_TSTRING) {
                            const char* field = lua_tostring(L, -2);
                            if (field[0] != '_') hit.selfFields.emplace_back(field, LuaValueSummary::describe(L, -1, LuaValueSummary::Limits{64, 0, 8}));
                        }
                        lua_pop(L, 1);
                    }
                    lua_settop(L, self);
                }
            }
            lua_pop(L, 1);
        }
        lua_settop(L, top);
        if (lua_getinfo(L, "f", ar)) {
            const int function = lua_gettop(L);
            for (int n = 1; hit.upvalues.size() < LuaBreakpoints::MAX_LOCALS; n++) {
                const char* name = lua_getupvalue(L, function, n);
                if (!name) break;
                if (name[0] && std::strcmp(name, "_ENV") != 0) hit.upvalues.emplace_back(name, LuaValueSummary::describe(L, -1, BREAKPOINT_SNAPSHOT_LIMITS));
                lua_pop(L, 1);
            }
        }
        lua_settop(L, top);
        luaL_traceback(L, L, nullptr, 0);
        size_t length = 0;
        const char* text = lua_tolstring(L, -1, &length);
        if (text) hit.traceback.assign(text, std::min(length, LuaBreakpoints::MAX_TRACEBACK));
        lua_settop(L, top);
    }

    // Evaluates `expression` with the frame's locals and upvalues in scope (then _G): its value is
    // left on the stack (true) or the error is given (false)
    bool evaluateInFrame(lua_State* L, lua_Debug* ar, const std::string& expression, std::string& error) {
        const std::string code = "return (" + expression + ")";
        if (luaL_loadbuffer(L, code.data(), code.size(), "=breakpoint") != LUA_OK) {
            error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "does not compile";
            lua_pop(L, 1);
            return false;
        }
        const int chunk = lua_gettop(L);
        lua_newtable(L);
        const int env = lua_gettop(L);
        // upvalues first: a local of the same name shadows one
        if (lua_getinfo(L, "f", ar)) {
            const int function = lua_gettop(L);
            for (int n = 1;; n++) {
                const char* name = lua_getupvalue(L, function, n);
                if (!name) break;
                if (name[0] && std::strcmp(name, "_ENV") != 0) {
                    lua_setfield(L, env, name);
                } else {
                    lua_pop(L, 1);
                }
            }
            lua_settop(L, env);
        }
        for (int n = 1;; n++) {
            const char* name = lua_getlocal(L, ar, n);
            if (!name) break;
            if (name[0] != '(') {
                lua_setfield(L, env, name);
            } else {
                lua_pop(L, 1);
            }
        }
        lua_newtable(L);
        lua_pushglobaltable(L);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, env);
        if (!lua_setupvalue(L, chunk, 1)) lua_pop(L, 1);
        if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
            error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
            lua_pop(L, 1);
            return false;
        }
        return true;
    }

    // a logpoint's message: each {expression} evaluated ("{{" and "}}" are braces)
    std::string interpolateLogMessage(lua_State* L, lua_Debug* ar, const std::string& message) {
        std::string out;
        for (size_t i = 0; i < message.size();) {
            if (message[i] == '{' && i + 1 < message.size() && message[i + 1] == '{') {
                out += '{';
                i += 2;
                continue;
            }
            if (message[i] == '}' && i + 1 < message.size() && message[i + 1] == '}') {
                out += '}';
                i += 2;
                continue;
            }
            if (message[i] != '{') {
                out += message[i++];
                continue;
            }
            const size_t close = message.find('}', i + 1);
            if (close == std::string::npos) {
                out += message.substr(i);
                break;
            }
            const std::string expression = message.substr(i + 1, close - i - 1);
            std::string error;
            if (evaluateInFrame(L, ar, expression, error)) {
                if (lua_type(L, -1) == LUA_TSTRING) {
                    out += lua_tostring(L, -1);
                } else {
                    out += LuaValueSummary::describe(L, -1, BREAKPOINT_SNAPSHOT_LIMITS);
                }
                lua_pop(L, 1);
            } else {
                out += "{" + expression + ": " + error + "}";
            }
            i = close + 1;
        }
        return out;
    }

    void keepBreakpointHit(LuaBreakpointHit&& hit) {
        breakpointHitTotal++;
        breakpointHits.push_back(std::move(hit));
        while (breakpointHits.size() > LuaBreakpoints::MAX_HITS) breakpointHits.pop_front();
    }

    std::string snapshotPairsText(const char* title, const std::vector<std::pair<std::string, std::string>>& values) {
        if (values.empty()) return "";
        std::string text = std::string("\n") + title + ":";
        for (const auto& [name, value] : values) text += "\n  " + name + " = " + value;
        return text;
    }

    LuaBreakpointHit makeBreakpointHit(lua_State* L, lua_Debug* ar, uint32_t breakpoint, const char* kind) {
        LuaBreakpointHit hit;
        hit.id = nextBreakpointHitId++;
        hit.breakpoint = breakpoint;
        hit.kind = kind;
        hit.file = breakpointFileOf(ar->source);
        hit.line = ar->currentline;
        if (lua_getinfo(L, "n", ar) && ar->name) hit.function = ar->name;
        hit.gameTime = Engine::getGameTime();
        hit.frame = Engine::getFrameIndex();
        return hit;
    }

    void actOnBreakpoint(lua_State* L, lua_Debug* ar, BreakpointEntry& entry) {
        const LuaBreakpoint& breakpoint = entry.breakpoint;
        if (!breakpoint.condition.empty()) {
            std::string error;
            if (evaluateInFrame(L, ar, breakpoint.condition, error)) {
                const bool truthy = lua_toboolean(L, -1) != 0;
                lua_pop(L, 1);
                if (!truthy) return;
            } else if (!entry.conditionErrorLogged) {
                // counts as true (the hit shows where the condition failed)
                entry.conditionErrorLogged = true;
                logBreakpointAt(LogLevel::Warn, breakpoint.file, breakpoint.line,
                      "Breakpoint " + breakpoint.file + ":" + std::to_string(breakpoint.line) + ": its condition failed (" + error +
                      "); it stops as if it were true");
            }
        }
        entry.hits++;
        if (breakpoint.hitCount > 0 && entry.hits < static_cast<uint64_t>(breakpoint.hitCount)) return;

        if (!breakpoint.logMessage.empty()) {
            LuaBreakpointHit hit = makeBreakpointHit(L, ar, breakpoint.id, "log");
            hit.hit = entry.hits;
            hit.message = interpolateLogMessage(L, ar, breakpoint.logMessage);
            logBreakpointAt(LogLevel::Info, hit.file, hit.line, hit.message);
            keepBreakpointHit(std::move(hit));
            return;
        }

        LuaBreakpointHit hit = makeBreakpointHit(L, ar, breakpoint.id, "break");
        hit.hit = entry.hits;
        snapshotFrame(L, ar, hit);
        const bool pauses = PlayBreak::isEnabled();
        hit.message = "Breakpoint hit at " + hit.file + ":" + std::to_string(hit.line) +
                      (hit.function.empty() ? std::string() : " in " + hit.function) + " (hit " + std::to_string(hit.hit) + ")" +
                      (pauses ? ": Play pauses after this frame (the values below are as of this line)" : "");
        logBreakpointAt(LogLevel::Warn, hit.file, hit.line,
              hit.message + snapshotPairsText("locals", hit.locals) + snapshotPairsText("upvalues", hit.upvalues) + snapshotPairsText("self", hit.selfFields) +
              (hit.traceback.empty() ? std::string() : "\n" + hit.traceback));
        PlayBreak::request("breakpoint " + hit.file + ":" + std::to_string(hit.line));
        keepBreakpointHit(std::move(hit));
    }

    void breakpointLineHook(lua_State* L, lua_Debug* ar) {
        const int line = ar->currentline;
        if (line <= 0 || static_cast<size_t>(line) >= breakpointLines.size() || !breakpointLines[static_cast<size_t>(line)]) return;
        if (!lua_getinfo(L, "S", ar)) return;
        for (BreakpointEntry& entry : breakpointEntries) {
            if (!entry.breakpoint.enabled || entry.breakpoint.line != line || !breakpointMatches(entry, ar->source)) continue;
            actOnBreakpoint(L, ar, entry);
        }
    }

}

void LuaBreakpoints::set(const std::vector<LuaBreakpoint>& list) {
    std::vector<BreakpointEntry> next;
    next.reserve(list.size());
    breakpointLines.clear();
    bool any = false;
    for (const LuaBreakpoint& breakpoint : list) {
        BreakpointEntry entry;
        entry.breakpoint = breakpoint;
        for (const BreakpointEntry& old : breakpointEntries) {
            if (old.breakpoint.id == breakpoint.id && old.breakpoint.line == breakpoint.line && old.breakpoint.file == breakpoint.file) {
                entry.hits = old.hits;
            }
        }
        if (breakpoint.enabled && breakpoint.line > 0) {
            if (breakpointLines.size() <= static_cast<size_t>(breakpoint.line)) breakpointLines.resize(static_cast<size_t>(breakpoint.line) + 1, 0);
            breakpointLines[static_cast<size_t>(breakpoint.line)] = 1;
            any = true;
        }
        next.push_back(std::move(entry));
    }
    breakpointEntries = std::move(next);
    breakpointList = list;
    if (any) {
        LuaHooks::arm(LuaHooks::Client::Breakpoints, LUA_MASKLINE, 0, breakpointLineHook);
    } else {
        LuaHooks::disarm(LuaHooks::Client::Breakpoints);
    }
}

const std::vector<LuaBreakpoint>& LuaBreakpoints::list() {
    return breakpointList;
}

uint64_t LuaBreakpoints::hitsOf(uint32_t id) {
    for (const BreakpointEntry& entry : breakpointEntries) {
        if (entry.breakpoint.id == id) return entry.hits;
    }
    return 0;
}

std::vector<LuaBreakpointHit> LuaBreakpoints::recentHits(size_t max) {
    const size_t first = breakpointHits.size() > max ? breakpointHits.size() - max : 0;
    return std::vector<LuaBreakpointHit>(breakpointHits.begin() + static_cast<std::ptrdiff_t>(first), breakpointHits.end());
}

uint64_t LuaBreakpoints::hitTotal() {
    return breakpointHitTotal;
}

void LuaBreakpoints::clearHits() {
    breakpointHits.clear();
    breakpointHitTotal = 0;
    for (BreakpointEntry& entry : breakpointEntries) {
        entry.hits = 0;
        entry.conditionErrorLogged = false;
    }
}

bool LuaBreakpoints::codeLines(const std::string& code, const std::string& chunkName, std::set<int>& lines, std::string& error) {
    lines.clear();
    lua_State* S = luaL_newstate();
    if (!S) {
        error = "out of memory";
        return false;
    }
    bool ok = false;
    if (luaL_loadbuffer(S, code.data(), code.size(), chunkName.c_str()) != LUA_OK) {
        error = lua_tostring(S, -1) ? lua_tostring(S, -1) : "does not compile";
    } else {
        lua_getalllines(S);
        if (lua_istable(S, -1)) {
            lua_pushnil(S);
            while (lua_next(S, -2) != 0) {
                if (lua_isinteger(S, -2)) lines.insert(static_cast<int>(lua_tointeger(S, -2)));
                lua_pop(S, 1);
            }
        }
        ok = true;
    }
    lua_close(S);
    return ok;
}

int LuaBreakpoints::nearestCodeLine(const std::set<int>& lines, int line) {
    if (lines.empty()) return 0;
    auto after = lines.lower_bound(line);
    if (after == lines.end()) return *lines.rbegin();
    if (*after == line || after == lines.begin()) return *after;
    const int later = *after;
    const int earlier = *std::prev(after);
    return (later - line) <= (line - earlier) ? later : earlier;
}

void LuaBreakpoints::breakPlay(lua_State* L) {
    if (!PlayBreak::isEnabled()) return;
    lua_Debug ar;
    std::memset(&ar, 0, sizeof(ar));
    if (!lua_getstack(L, 1, &ar) || !lua_getinfo(L, "Sl", &ar)) {
        PlayBreak::request("Debug.breakPlay()");
        return;
    }
    LuaBreakpointHit hit = makeBreakpointHit(L, &ar, 0, "break_play");
    snapshotFrame(L, &ar, hit);
    hit.message = "Debug.breakPlay() at " + hit.file + ":" + std::to_string(hit.line) + ": Play pauses after this frame";
    logBreakpointAt(LogLevel::Info, hit.file, hit.line, hit.message);
    PlayBreak::request("Debug.breakPlay() at " + hit.file + ":" + std::to_string(hit.line));
    keepBreakpointHit(std::move(hit));
}
