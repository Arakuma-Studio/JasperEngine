#!/usr/bin/env python3
# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""Where the game of device_loss.py crashes on a runner: many short runs, each way of them changing one
thing, with the stacks of the crashes. Run after device_loss.py, on its copy of the game.

    python3 tools/ci/device_loss_study.py <copied game folder>
"""

from __future__ import annotations

import collections
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from device_loss import RECOVERED, crash_report  # noqa: E402

RUNS = 12
SECONDS = 900       # for all of it
LOSE = {"JASPER_LOSE_DEVICE_AT": 20, "JASPER_LOSE_DEVICE_TIMES": 99}
LOAD = {"JASPER_LOSE_DEVICE_AT": 1000000}
# (a way whose name starts with "cold" runs without the system's own Direct3D shader cache)
WAYS = {
    "every device lost, no wait for the last frame": {**LOSE, "JASPER_ON12_NO_WAIT": 1},
    "every device lost": LOSE,
    "cold, the system's device, no loss": {},
    "cold, stand-in, no loss": LOAD,
    "cold, stand-in, no loss, shaders made on the render thread": {**LOAD, "JASPER_ASYNC_SHADERS": "sync"},
    "cold, stand-in, no loss, one shader thread": {**LOAD, "JASPER_GPU_COMPILE_THREADS": 1},
    "cold, every device lost": LOSE,
}
SYSTEM_CACHE = Path(os.environ.get("LOCALAPPDATA", ".")) / "D3DSCache"


def threads(log: str) -> str:
    """Every thread's stack from the minidump, with the system's public symbols."""
    debugger = Path(os.environ.get("ProgramFiles(x86)", "")) / "Windows Kits/10/Debuggers/x64/cdb.exe"
    found = re.search(r"JASPERENGINE CRASH: .* report=(.+)", log)
    if not debugger.is_file() or not found:
        return f"(no threads: {debugger} there: {debugger.is_file()})"
    dump = Path(found.group(1).strip()) / "crash.dmp"
    symbols = f"srv*{Path(os.environ.get('RUNNER_TEMP', '.')) / 'symbols'}*https://msdl.microsoft.com/download/symbols"
    try:
        done = subprocess.run([str(debugger), "-z", str(dump), "-y", symbols, "-c", ".ecxr; k 40; .echo ALL THREADS; ~*k 24; q"],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
        text = done.stdout.decode("utf-8", "replace")
    except (OSError, subprocess.TimeoutExpired) as problem:
        return f"(no threads: {problem})"
    return "\n".join(text.splitlines()[:400])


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
        for _ in range(RUNS):
            if time.monotonic() > end:
                break
            if way.startswith("cold"):
                shutil.rmtree(SYSTEM_CACHE, ignore_errors=True)
            env = dict(os.environ, **{key: str(value) for key, value in variables.items()})
            started = time.monotonic()
            try:
                run = subprocess.run([str(game), "--headless", "--after-ready", "--quit-after", "120" if "JASPER_LOSE_DEVICE_TIMES" in variables else "20",
                                      "--fixed-fps", "60"], cwd=game.parent, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
                log, code = run.stdout.decode("utf-8", "replace"), run.returncode
            except subprocess.TimeoutExpired as stuck:
                log, code = (stuck.stdout or b"").decode("utf-8", "replace"), "stuck"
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
    for place, count in shown.most_common():
        print(f"== {count} x {place}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
