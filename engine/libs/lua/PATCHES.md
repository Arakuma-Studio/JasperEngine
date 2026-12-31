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

## 2. A resumed thread takes the main thread's hook, when the engine owns it (script-debugging R20)

A Lua thread copies its creator's hook once, in `lua_newthread`; the engine's hooks (the hang
watchdog, `eval_lua`'s timeout, breakpoints: `engine/core/script/LuaHooks.h`) are armed on the main
thread, so a coroutine made earlier never saw them, and one made under a scoped hook kept it after
the scope ended.

- `lstate.h`: `global_State::ownedhook`, the embedder's test of the hooks it owns (NULL in a new
  state, set in `lstate.c`'s `lua_newstate`); `lua.h`, `ldebug.c`: `lua_setownedhook` sets it.
- `ldo.c`, `lua_resume`: before `luai_userstateresume`, with a test set, a thread whose hook is not
  the main thread's takes the main thread's hook, mask and count (`lua_sethook`) when its own hook is
  none or owned and the main thread's is none or owned. A hook a script set on a thread
  (`debug.sethook(co, ...)`) is never replaced, and a thread already under the main thread's hook
  keeps its own mask (breakpoints keep a mask per thread). States without a test (an isolated
  `ProjectChecks` state, a test host's) behave as upstream.
- Used by `engine/core/script/LuaHooks.cpp` (`LuaHooks::stateCreated` sets the test).
- Tests: `LuaHooksTest.ACoroutineMadeEarlierRunsUnderAHookArmedLater`,
  `LuaHooksTest.AScriptsOwnCoroutineHookSurvivesAResume`,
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

## 4. `lua_dumpkeeplines` (content bundles R55)

A protected build ships its Lua as bytecode without the names of locals and upvalues but with
the chunk name and line numbers, so errors and crash reports still read `path:line:`
(`docs/specs/content-bundles.md` R55, D29). Stock `lua_dump` keeps all the debug information or,
with `strip`, none of it. The chunk this writes is in the official format: the stock `lundump.c`
loads it (no local or upvalue names, as after `strip`).

- `ldump.c`: `DumpState` has `stripnames`, which `dumpDebug` reads for the local and upvalue
  names where it read `strip`; `luaU_dump`'s body is `dumpChunk`, which `luaU_dump` calls with
  `stripnames = strip` (unchanged for every caller) and `luaU_dumpkeeplines` with `strip = 0`,
  `stripnames = 1`.
- `lundump.h`: `luaU_dumpkeeplines`. `lua.h`, `lapi.c` (at the end): `lua_dumpkeeplines`, as
  `lua_dump` with that mode.
- Used by `editor/bundle/LuaBytecode.cpp` (`lua_bytecode::compile`).
- Tests: `LuaDumpKeepLines.*` (`engine/tests/core/script/LuaDumpKeepLinesTest.cpp`), and the
  bytecode cases of `LuaBytecodeLoad.*`, `LuaReloadTest.Bytecode*` and `LuaBytecode.*`
  (`editor/tests/bundle/LuaBytecodeTest.cpp`).

## 5. 64-bit integers with `LUA_USE_C89` (content bundles R55)

Android compiles Lua with `-DLUA_USE_C89` (`engine/CMakeLists.txt`), which turned on
`LUA_C89_NUMBERS` and so made `lua_Integer` a `long`: 4 bytes on armeabi-v7a and x86, 8 on every
other target. Scripts then overflowed at 2^31 on those phones only, and they refused the bytecode
the editor compiles once for every target ("integer size mismatch"). Every target now has a
`long long` `lua_Integer` and a `double` `lua_Number`; the rest of what `LUA_USE_C89` selects
(`sprintf`, Lua's own hexadecimal float conversion) is unchanged. Windows
already ran with `LUA_USE_C89` and these types (`LUA_USE_WINDOWS` kept `LUA_C89_NUMBERS` off).

- `luaconf.h`: `LUA_C89_NUMBERS` is defined as 0, with no condition.
- Guarded by the `static_assert` on the sizes in `engine/core/script/LuaBinding.cpp`, which fails
  the build of any target where they differ.
- Tests: the armeabi-v7a build (`ANDROID_ABIS=armeabi-v7a tools/build.sh android`) compiling
  that `static_assert`; `LuaBytecode.*` (`editor/tests/bundle/LuaBytecodeTest.cpp`).

## 6. `os.clock()` is real time on every system

Upstream returns C's `clock()`: processor time on Linux, macOS, iOS and Android, real time on
Windows and the web, where a 32-bit `clock_t` stopped it after about 36 minutes. A script's one
second cooldown lasted one second on some systems and, on the others, as long as the game took to use one
second of processor. It is now the monotonic real time since the process first opened the `os`
library, one start for all its Lua states (the clock does not go back when the engine makes a
new one).

- `loslib.c`: `l_realclock` (`QueryPerformanceCounter`; `CLOCK_BOOTTIME` on Linux and Android,
  where `CLOCK_MONOTONIC` stops while the device sleeps; else `CLOCK_MONOTONIC`) and
  `l_startclock`, which `luaopen_os` runs once a process; `os_clock` returns `l_realclock`.
- Test: `LuaOsClock.CountsRealTime` (`engine/tests/core/script/LuaOsClockTest.cpp`).

## 7. `os.date` takes the same formats on every system

Upstream has three lists of valid conversion specifiers: C89's (Android here, 5), Windows' with its `#`
options, and C99's. A script written with `%F`, `%T` or `%e` raised "invalid conversion
specifier" on Windows and Android players, and one with `%#d` everywhere but Windows. One list now holds them all.
The Windows runtime and Android's have had C99's `strftime` for years.

- `loslib.c`: one `LUA_STRFTIMEOPTIONS`; `l_strftime` writes the `#` options where `strftime` has
  none (a number without its leading zeros, the long date), as the Windows runtime does in the C locale.
- `%z` and `%Z` are still the system's own names of the time zone.
- Test: `LuaOsDate.*` (`engine/tests/core/script/LuaOsDateTest.cpp`).

## 8. `os.date` and `os.time` have the same range on every system

They use the system's `gmtime`, `localtime` and `mktime`. Windows' refuse every time before 1970
and after the year 3000, and a 32-bit `time_t` (armeabi-v7a) every one before 1901 and after 2038:
`os.time{year=1969, month=7, day=20}` raised an error there. Every system now takes the same years, the ones an
`int` holds.

- `loslib.c`: where the system has no answer, `l_utcdate` counts the calendar's days itself, and
  `l_localdate` and `l_maketime` ask the system about the same date in a year it knows with the same
  calendar (`l_likeyear`). `l_strfdate` writes the years outside 1000 to 9999 itself: each `strftime`
  pads them its own way, and Windows' ends the process beyond 9999. Times are `lua_Integer`, never a
  narrower `time_t`, and -1 is a time like any other.
- The hour of a local time follows the summer time rules the system has for that year: Windows applies today's to
  every year, the others know the past ones. UTC (`"!..."`) is the same everywhere.
- Test: `LuaOsDate.*` (`engine/tests/core/script/LuaOsDateTest.cpp`).

## 9. Infinities and NaN have one text on every system

Upstream writes a float with C's `printf`, which leaves the text of a NaN to the C library: 0/0 was
"-nan" on x86 Linux, "nan" on the web and "-nan(ind)" on Windows, so a script that shows or compares it
behaved differently. It is now "nan", without a sign, and "inf" or "-inf"; `string.format`'s `%A`, `%E`
and `%G` give "NAN" and "INF". The width and the flags `-`, `+` and space apply (never a sign before a
NaN), `0` and a precision do not. Finite numbers and `%q` are unchanged.

- `lobject.c`: `tostringbuff` (`tostring`, `print`, `..`). `lstrlib.c`: `formatnonfinite`, which
  `str_format` asks first for `a`, `A`, `f`, `e`, `E`, `g` and `G`.
- Tests: `LuaNumberText.*` (`engine/tests/core/script/LuaNumberTextTest.cpp`).
