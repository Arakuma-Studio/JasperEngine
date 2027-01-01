#!/usr/bin/env python3
# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""A Direct3D 11 game whose graphics device goes while it runs, as in a driver restart: it must make
another one and go on with the same picture and no jump in time. No driver restarts: the device of
the game alone answers as one that Windows removed (tools/ci/d3d11/RemovableDevice.cpp).

    python3 tools/ci/device_loss.py <game folder> [--dll <d3d11.dll>] [--out <dir>]

Runs on Windows, in a Visual C++ environment (cl builds the DLL) unless --dll names one built
before. Works on a copy of the folder. Exit 0 when every case passes, 1 when one fails, 2 on bad
arguments. Standard library only.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "mcp"))

import pngdiff  # noqa: E402

FRAMES = 240        # drawn after the ready frame
LOSE_AT = 120       # the device's frame it goes at: before the last one whatever the load took
NO_DEVICE_MS = 2000
TIMEOUT = 120
LOG_LINES = 80      # of a failed case, printed, and of its crash report
RECOVERED = "The graphics device was made again"
GIVEN_UP = "The graphics device was lost 4 times within a minute"


def build_dll(out: Path) -> Path:
    source = ROOT / "tools" / "ci" / "d3d11"
    subprocess.run(["cl", "/nologo", "/std:c++20", "/EHsc", "/W4", "/O1", "/LD", "/D_CRT_SECURE_NO_WARNINGS",
                    str(source / "RemovableDevice.cpp"), "/link", f"/DEF:{source / 'RemovableDevice.def'}",
                    "/OUT:d3d11.dll"], cwd=out, check=True)
    return out / "d3d11.dll"


class Run:
    def __init__(self, game: Path, name: str, options: list[str], **variables: int):
        self.name = name
        self.picture = game.parent / f"{name}.png"
        env = dict(os.environ, **{key: str(value) for key, value in variables.items()})
        started = time.monotonic()
        command = [str(game), "--headless", "--after-ready", "--quit-after", str(FRAMES), "--screenshot", self.picture.name, *options]
        try:
            done = subprocess.run(command, cwd=game.parent, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
            output, self.code = done.stdout, str(done.returncode)
        except subprocess.TimeoutExpired as stuck:
            output, self.code = stuck.stdout or b"", f"never: stopped after {TIMEOUT} s"
        self.seconds = time.monotonic() - started
        self.log = output.decode("utf-8", "replace")
        (game.parent / f"{name}.log").write_text(self.log, encoding="utf-8")
        found = re.search(r"game time ([0-9.]+) s", self.log)
        self.game_time = float(found.group(1)) if found else None
        print(f"-- {name}: exit {self.code}, {self.seconds:.1f} s, game time {self.game_time}, "
              f"{self.log.count(RECOVERED)} recoveries", flush=True)
        for line in self.log.splitlines():
            if "[removable device]" in line:
                print(f"   {line}", flush=True)


def crash_report(log: str) -> list[str]:
    """The crash report a game wrote, without its module list; nothing when it did not crash."""
    found = re.search(r"JASPERENGINE CRASH: .* report=(.+)", log)
    if not found:
        return []
    try:
        text = (Path(found.group(1).strip()) / "crash.txt").read_text(encoding="utf-8", errors="replace")
    except OSError as problem:
        return [f"no crash report to read: {problem}"]
    report, _, modules = text.partition("\nmodules:")
    for path, base in re.findall(r"^(.+) (0x[0-9a-f]+) size=", modules, re.MULTILINE):
        report = report.replace(f"module@{base}+", path.replace("\\", "/").rsplit("/", 1)[-1] + "+")
    return report.splitlines()


def check(game: Path) -> list[str]:
    """Every case runs, also after one that failed: a runner's log is all there is to read."""
    problems = []
    failed = {}

    def expect(ok: bool, run: Run, what: str) -> None:
        if not ok:
            problems.append(f"{run.name}: {what}")
            failed[run.name] = run

    fixed = ["--fixed-fps", "60"]
    still = Run(game, "still", fixed)
    expect(still.code == "0", still, f"the game without a loss exited {still.code}")

    # the same frames, the device gone on the way: the same picture
    lost = Run(game, "lost", fixed, JASPER_LOSE_DEVICE_AT=LOSE_AT)
    expect("[removable device] removed" in lost.log, lost, "the device was never removed: the test proves nothing")
    expect(lost.log.count(RECOVERED) == 1 and lost.code == "0", lost, f"the game did not go on (exit {lost.code})")
    try:
        same, fraction, diff = pngdiff.compare(pngdiff.decode(still.picture.read_bytes()), pngdiff.decode(lost.picture.read_bytes()), 8, 0.001)
        if diff:
            (game.parent / "lost-diff.png").write_bytes(diff)
        expect(same, lost, f"{fraction * 100:.2f} % of the picture differs from the run without a loss")
    except (OSError, ValueError) as problem:
        expect(False, lost, f"no picture to compare: {problem}")

    # in real time, and no device for a while: the game's clock leaves that time out
    waited = Run(game, "waited", [], JASPER_LOSE_DEVICE_AT=LOSE_AT, JASPER_NO_DEVICE_MS=NO_DEVICE_MS)
    expect(waited.log.count(RECOVERED) == 1 and waited.code == "0", waited, f"the game did not go on (exit {waited.code})")
    expect(waited.game_time is not None and waited.game_time < waited.seconds - NO_DEVICE_MS / 1000 * 0.9, waited,
           f"the game's clock ran while there was no device: {waited.game_time} s of game in {waited.seconds:.1f} s")

    # each new device goes too: the game gives up, before Windows stops the computer
    again = Run(game, "again", fixed, JASPER_LOSE_DEVICE_AT=20, JASPER_LOSE_DEVICE_TIMES=99)
    expect(again.log.count(RECOVERED) == 3 and GIVEN_UP in again.log and again.code != "0", again,
           f"{again.log.count(RECOVERED)} recoveries, exit {again.code}: not 3 and an error")
    for run in failed.values():
        lines = run.log.splitlines()
        print(f"-- the log of {run.name}, its last {min(len(lines), LOG_LINES)} of {len(lines)} lines:")
        for line in lines[-LOG_LINES:] + crash_report(run.log)[:LOG_LINES]:
            print(f"   {line}")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", type=Path)
    parser.add_argument("--dll", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "ci-device-loss")
    args = parser.parse_args()
    # a game's log may hold what the console's code page cannot print
    sys.stdout.reconfigure(errors="replace")
    games = [path for path in sorted(args.game.glob("*.exe"))]
    if len(games) != 1:
        parser.error(f"{args.game} has {len(games)} executables, not one")
    shutil.rmtree(args.out, ignore_errors=True)
    shutil.copytree(args.game, args.out / "game")
    dll = args.dll or build_dll(args.out)
    shutil.copy(dll, args.out / "game" / "d3d11.dll")
    problems = check(args.out / "game" / games[0].name)
    for problem in problems:
        print(f"FAIL: {problem}")
    if not problems:
        print("ok: the game outlives its graphics device")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
