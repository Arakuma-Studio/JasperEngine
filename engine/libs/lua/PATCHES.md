# Lua: local patches

Lua 5.4.7 from [lua.org](https://www.lua.org/ftp/), compiled as C (`CMakeLists.txt`). Every local
change is listed here and marked in the sources by a `JasperEngine (PATCHES.md <n>)` comment. An
upgrade takes the new upstream sources and applies each change again, in this order, then runs the
tests named with it.

## 1. `lua_savepoint` / `lua_rollback` (#562)

The editor runs Lua callbacks under a crash guard (`engine/core/util/CrashGuard.h`,
`CrashHook::runGuarded`): a native fault in a C function a Lua function called is recovered with
`siglongjmp` (SEH on Windows), which jumps over every `lua_pcall` in between. No pcall restores the
thread's C-call depth (`nCcalls`), `CallInfo`, stack top, error handler and `errorJmp`, so each
such crash leaked a level of depth, and after `LUAI_MAXCCALLS` of them every call failed with
"C stack overflow".

- `lua.h`: the `lua_Savepoint` struct (opaque to the engine) and the two functions.
- `lapi.c`, at the end: `lua_savepoint` records those fields; `lua_rollback` puts them back,
  closes the open upvalues and to-be-closed variables above the recorded top
  (`luaD_closeprotected`, as `luaD_pcall` does on an error), sets the top back and shrinks the
  stack and its `CallInfo` list.
- Used by `engine/core/script/LuaBinding.cpp` (`enterGuardedLuaCall`, `leaveGuardedLuaCall`).
- Test: `FunctionSubscribeCompatTest.CrashInsideALuaCallLeavesTheLuaStateUsable`
  (`engine/tests/core/util/FunctionSubscribeCompatTest.cpp`).

## 2. A resumed thread takes the main thread's hook (script-debugging R20)

A Lua thread copies its creator's hook once, in `lua_newthread`; the engine's hooks (the hang
watchdog, `eval_lua`'s timeout, breakpoints: `engine/core/script/LuaHooks.h`) are armed on the main
thread, so a coroutine made earlier never saw them, and one made under a scoped hook kept it after
the scope ended.

- `ldo.c`, `lua_resume`: before `luai_userstateresume`, a thread whose hook, mask or count differs
  from its main thread's gets the main thread's (`lua_sethook`).
- Used by `engine/core/script/LuaHooks.cpp` (every client reaches every coroutine);
  `editor/util/ProjectChecks.cpp`'s isolated states now step their coroutines too.
- Tests: `LuaHooks.ACoroutineMadeEarlierRunsUnderAHookArmedLater`,
  `CoroutineTest.OnlyTheFirstSegmentRunsUnderTheCallersHook` (`editor/tests/ScriptSchedulerTest.cpp`).

## 3. `lua_getalllines` (script-debugging R26)

`lua_getinfo(L, ">L")` lists the active lines of one function, not of the functions nested in it,
and no API reaches those. A breakpoint on a line without code is refused with the nearest line that
has code, which needs every line of the chunk.

- `lua.h`: the declaration; `ldebug.c`, beside `collectvalidlines`: `collectalllines` walks a
  prototype and its nested prototypes (`p->p`) with the same line rules, `lua_getalllines` pushes the
  table for the Lua function on top (nil for a C function).
- Used by `engine/core/script/LuaBreakpoints.cpp` (`LuaBreakpoints::codeLines`).
- Test: `LuaBreakpoints.NearestCodeLineCoversNestedFunctions`
  (`engine/tests/core/script/LuaBreakpointsTest.cpp`).

