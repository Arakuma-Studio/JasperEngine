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
