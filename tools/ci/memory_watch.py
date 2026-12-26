#!/usr/bin/env python3
"""Runs a googletest binary and says how much memory it took, in which test, and which suites kept it.

    python3 -I tools/ci/memory_watch.py [--log FILE] -- <binary> [args...]

The output (stdout and stderr, merged) and the exit status are the command's; one killed by signal N exits
128+N, as a shell says it. After it come the process's peak resident memory with the test running then, and
the suites after whose tests it had grown most: a sanitizer run is one process for every test, so what one
keeps, all the later ones pay. --log has the memory after each test (tab-separated, MB). When the kernel
killed the process for lack of memory, it says so (/proc/vmstat's oom_kill): nothing else in the log does.
Linux only (/proc); standard library only.
"""

from __future__ import annotations

import argparse
import os
import re
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

RUN_RE = re.compile(rb"\[ RUN      \] (\S+)")
END_RE = re.compile(rb"\[ {2}(?: {5}OK|FAILED|SKIPPED) {1,2}\] (\S+) \(\d+ ms\)")
SAMPLE_SECONDS = 0.25
SUITES = 15


def proc_values(path: str, keys: tuple[str, ...]) -> dict[str, int]:
    """The numbers of `key value` lines of a /proc file (kB in status and meminfo); 0 when unreadable."""
    values = dict.fromkeys(keys, 0)
    try:
        for line in Path(path).read_text().splitlines():
            key, _, rest = line.replace(":", " ", 1).partition(" ")
            if key in values:
                values[key] = int(rest.split()[0])
    except (OSError, ValueError, IndexError):
        pass
    return values


def resident_mb(pid: int) -> int:
    values = proc_values(f"/proc/{pid}/status", ("VmRSS", "VmSwap"))
    return (values["VmRSS"] + values["VmSwap"]) // 1024


def oom_kills() -> int:
    return proc_values("/proc/vmstat", ("oom_kill",))["oom_kill"]


def verdict(signum: int, oom: int, test: str, at_gb: float, machine_gb: float) -> str:
    """What the process died of: the shell, which would say it, sees only this script's exit status."""
    where = f"in {test} at {at_gb:.2f} GB, of a machine's {machine_gb:.1f} GB"
    if signum != signal.SIGKILL:
        return f"ended by {signal.Signals(signum).name} {where}"
    if oom > 0:
        return f"out of memory: the kernel killed the test process {where}"
    return f"killed (SIGKILL) {where}; the kernel counted no out-of-memory kill"


class Watch:
    def __init__(self, pid: int, out):
        self.pid, self.out = pid, out
        self.test = "start-up"
        self.last = self.peak = 0
        self.peak_test = self.test
        self.rows: list[tuple[str, int]] = []
        self.done = threading.Event()

    def sample(self) -> int:
        mb = resident_mb(self.pid)
        if mb > 0:  # 0: the process has ended
            self.last = mb
            if mb > self.peak:
                self.peak, self.peak_test = mb, self.test
        return self.last

    def poll(self) -> None:
        while not self.done.wait(SAMPLE_SECONDS):
            self.sample()

    def copy(self, fd: int) -> None:
        """The command's output, passed on as it comes; its lines say which test runs."""
        rest = b""
        while chunk := os.read(fd, 65536):
            self.out.write(chunk)
            self.out.flush()
            *lines, rest = (rest + chunk).split(b"\n")
            for line in lines:
                if m := RUN_RE.search(line):
                    self.test = m[1].decode(errors="replace")
                if m := END_RE.search(line):
                    self.rows.append((m[1].decode(errors="replace"), self.sample()))

    def grown(self) -> list[tuple[int, str, int]]:
        """(MB, suite, tests) by what the process had grown after each suite's tests, most first."""
        suites: dict[str, list[int]] = {}
        before = None
        for test, mb in self.rows:
            entry = suites.setdefault(test.partition(".")[0], [0, 0])
            entry[0] += mb - before if before is not None else 0
            entry[1] += 1
            before = mb
        return sorted(((mb, suite, n) for suite, (mb, n) in suites.items()), key=lambda s: (-s[0], s[1]))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--log", type=Path, help="the memory after each test (tab-separated)")
    parser.add_argument("--drain", type=float, default=10.0, metavar="SECONDS",
                        help="how long a process the command left behind may hold its output open (default 10)")
    parser.add_argument("command", nargs="+")
    args = parser.parse_args()

    kills = oom_kills()
    machine_gb = proc_values("/proc/meminfo", ("MemTotal",))["MemTotal"] / 1024 ** 2
    start = time.monotonic()
    proc = subprocess.Popen(args.command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    watch = Watch(proc.pid, sys.stdout.buffer)
    threading.Thread(target=watch.poll, daemon=True).start()
    copier = threading.Thread(target=watch.copy, args=(proc.stdout.fileno(),), daemon=True)
    copier.start()
    status = proc.wait()
    copier.join(args.drain)
    watch.done.set()

    lines = [""]
    if status < 0:
        lines.append(f"memory_watch: {verdict(-status, oom_kills() - kills, watch.test, watch.last / 1024, machine_gb)}")
    lines.append(f"memory_watch: peak {watch.peak / 1024:.2f} GB in {watch.peak_test}, of a machine's {machine_gb:.1f} GB "
                 f"({len(watch.rows)} tests, {time.monotonic() - start:.0f} s)")
    grown = [g for g in watch.grown() if g[0] > 0][:SUITES]
    if grown:
        lines.append("memory_watch: suites after whose tests the process had grown most:")
        lines += [f"  +{mb / 1024:.2f} GB  {suite} ({n} test{'' if n == 1 else 's'})" for mb, suite, n in grown]
    sys.stdout.buffer.write(("\n".join(lines) + "\n").encode())
    sys.stdout.buffer.flush()
    if args.log:
        args.log.parent.mkdir(parents=True, exist_ok=True)
        args.log.write_text("".join(f"{n}\t{t}\t{mb}\n" for n, t, mb in [("n", "test", "MB after it"), *(
            (k, t, mb) for k, (t, mb) in enumerate(watch.rows, 1))]))
    return 128 - status if status < 0 else status


if __name__ == "__main__":
    sys.exit(main())
