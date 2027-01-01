#!/usr/bin/env python3
# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""Where the game of device_loss.py crashes on a runner: many short runs, each way of them changing one
thing, with the stacks of the crashes. Run after device_loss.py, on its copy of the game.

    python3 tools/ci/device_loss_study.py <copied game folder>
"""

from __future__ import annotations

import collections
import ctypes
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from device_loss import RECOVERED, crash_report  # noqa: E402

RUNS = 15
SECONDS = 900       # for all of it
STUCK = 30          # a run takes about 3
EVERY = {"JASPER_LOSE_DEVICE_AT": 20, "JASPER_LOSE_DEVICE_TIMES": 99}
# (a way whose name starts with "cold" runs without the system's own Direct3D shader cache)
WAYS = {
    "every device lost": EVERY,
    "cold, every device lost": EVERY,
    "cold, every device lost, one shader thread": {**EVERY, "JASPER_GPU_COMPILE_THREADS": 1},
    "every device lost while shaders load": {**EVERY, "JASPER_LOSE_DEVICE_AT": 3},
    "one device lost, none for half a second": {"JASPER_LOSE_DEVICE_AT": 20, "JASPER_NO_DEVICE_MS": 500},
    "control: the lost device forgotten late, as in the round before": {**EVERY, "JASPER_LATE_RESET": 1},
}
SYSTEM_CACHE = Path(os.environ.get("LOCALAPPDATA", ".")) / "D3DSCache"


def debugger(*arguments: str) -> str:
    """What cdb says of a dump or a running game, with the system's public symbols."""
    cdb = Path(os.environ.get("ProgramFiles(x86)", "")) / "Windows Kits/10/Debuggers/x64/cdb.exe"
    symbols = f"srv*{Path(os.environ.get('RUNNER_TEMP', '.')) / 'symbols'}*https://msdl.microsoft.com/download/symbols"
    try:
        done = subprocess.run([str(cdb), "-y", symbols, *arguments], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    except (OSError, subprocess.TimeoutExpired) as problem:
        return f"(no threads: {problem})"
    return "\n".join(done.stdout.decode("utf-8", "replace").splitlines()[:400])


def threads(log: str) -> str:
    found = re.search(r"JASPERENGINE CRASH: .* report=(.+)", log)
    if not found:
        return "(no threads: the log names no report)"
    return debugger("-z", str(Path(found.group(1).strip()) / "crash.dmp"), "-c", ".ecxr; k 40; .echo ALL THREADS; ~*k 24; q")


def processor_seconds(run: subprocess.Popen) -> float:
    times = [ctypes.c_uint64() for _ in range(4)]
    ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(run._handle)), *[ctypes.byref(each) for each in times])
    return (times[2].value + times[3].value) / 1e7


def windows_of(run: subprocess.Popen) -> list[int]:
    """The game's own windows, without those the system adds for text input."""
    found = []
    user = ctypes.windll.user32

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def each(window, _):
        owner = ctypes.c_uint32()
        user.GetWindowThreadProcessId(ctypes.c_void_p(window), ctypes.byref(owner))
        name = ctypes.create_unicode_buffer(100)
        user.GetClassNameW(ctypes.c_void_p(window), name, 100)
        if owner.value == run.pid and "jasper" in name.value.lower():
            found.append(window)
        return True

    user.EnumWindows(each, None)
    return found


def without_a_device(game: Path, way: str, options: list[str], variables: dict, minimize: bool) -> None:
    """A game that gets no device any more: its processor time in 10 s, and whether its window closes."""
    env = dict(os.environ, **{key: str(value) for key, value in variables.items()})
    run = subprocess.Popen([str(game), "--after-ready", "--quit-after", "1000000", *options], cwd=game.parent, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        time.sleep(8)
        windows = windows_of(run)
        if minimize:
            for window in windows:
                ctypes.windll.user32.ShowWindowAsync(ctypes.c_void_p(window), 6)
            time.sleep(2)
        iconic = [bool(ctypes.windll.user32.IsIconic(ctypes.c_void_p(window))) for window in windows]
        before = processor_seconds(run)
        time.sleep(10)
        used = processor_seconds(run) - before
        if run.poll() is None and "--headless" in options:
            print(debugger("-p", str(run.pid), "-c", "~0k 24; qd"))
        closing = time.monotonic()
        for window in windows:
            ctypes.windll.user32.PostMessageW(ctypes.c_void_p(window), 0x10, None, None)
        try:
            run.wait(20)
            end = f"closed {(time.monotonic() - closing) * 1000:.0f} ms after WM_CLOSE, exit {run.returncode}"
        except subprocess.TimeoutExpired:
            end = "DID NOT CLOSE within 20 s"
        print(f"== {way}: {len(windows)} windows, minimized {iconic}, {used:.2f} s of processor time in 10 s, {end}")
    finally:
        run.kill()
        print("\n".join(f"      {line}" for line in run.communicate()[0].decode("utf-8", "replace").splitlines()[-25:]), flush=True)


def main() -> int:
    sys.stdout.reconfigure(errors="replace")
    game = next(Path(sys.argv[1]).glob("*.exe"))
    end = time.monotonic() + SECONDS
    shown = collections.Counter()
    print(f"the system's shader cache: {[path.name for path in SYSTEM_CACHE.glob('*')]}")
    for name in ("still", "lost", "waited", "again"):
        log = (game.parent / f"{name}.log").read_text(encoding="utf-8", errors="replace")
        if crash_report(log):
            print(f"== the threads of {name}")
            print(threads(log))
    for way, variables in WAYS.items():
        crashes, others, seconds, recoveries, done = 0, [], 0.0, 0, 0
        stuck = 0
        for _ in range(RUNS):
            if time.monotonic() > end:
                break
            if way.startswith("cold"):
                shutil.rmtree(SYSTEM_CACHE, ignore_errors=True)
            env = dict(os.environ, **{key: str(value) for key, value in variables.items()})
            started = time.monotonic()
            run = subprocess.Popen([str(game), "--headless", "--after-ready", "--quit-after", "120", "--fixed-fps", "60"],
                                   cwd=game.parent, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            try:
                output, code = run.communicate(timeout=STUCK)[0], run.returncode
            except subprocess.TimeoutExpired:
                stuck += 1
                if stuck <= 2:
                    print(f"   stuck {stuck} of {way}")
                    print(debugger("-p", str(run.pid), "-c", "~*k 24; qd"))
                run.kill()
                output, code = run.communicate()[0], "stuck"
                if stuck <= 2:
                    print("\n".join(f"      {line}" for line in output.decode("utf-8", "replace").splitlines()[-40:]))
            log = output.decode("utf-8", "replace")
            seconds += time.monotonic() - started
            done += 1
            recoveries += log.count(RECOVERED)
            report = crash_report(log)
            if not report:
                others.append(code)
                continue
            crashes += 1
            stack = [line for line in report if line.startswith("#")]
            place = " < ".join(stack[:5])
            shown[place] += 1
            print(f"   crash {crashes}, log lines {len(log.splitlines())}, recoveries {log.count(RECOVERED)}, "
                  f"last line before it: {[line for line in log.splitlines() if 'JASPERENGINE CRASH' not in line][-1:]}")
            if shown[place] == 1:
                for line in report:
                    print(f"      {line}")
                if len(shown) <= 5:
                    print(threads(log))
        print(f"== {way}: {crashes} of {done} crashed, the others ended {dict(collections.Counter(others))}, "
              f"{recoveries} recoveries, {seconds:.0f} s", flush=True)
    never = {"JASPER_LOSE_DEVICE_AT": 20, "JASPER_NO_DEVICE_MS": 10000000}
    for way, options, variables, minimize in (
            ("no device any more, off screen", ["--headless"], never, False),
            ("no device any more, in a window", [], {**never, "JASPER_IN_WINDOW": 1}, False),
            ("no device any more, minimized", [], {**never, "JASPER_IN_WINDOW": 1}, True),
            ("with a device, minimized", [], {"JASPER_LOSE_DEVICE_AT": 100000000, "JASPER_IN_WINDOW": 1}, True)):
        try:
            without_a_device(game, way, options, variables, minimize)
        except Exception as problem:  # the study's last part: what it finds out is kept whatever fails
            print(f"== {way}: not run: {problem!r}")
    for place, count in shown.most_common():
        print(f"== {count} x {place}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
