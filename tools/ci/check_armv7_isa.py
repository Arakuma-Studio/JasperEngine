#!/usr/bin/env python3
# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""No instruction of an armeabi-v7a library that an ARMv7 CPU lacks.

Android's armeabi-v7a is ARMv7-A with Thumb-2, VFPv3 and NEON (developer.android.com/ndk/guides/abis).
One instruction beyond that (ARMv8's VSEL and VRINT, VFPv4's VFMA, SDIV) kills the game with SIGILL on
the CPUs without it, often while the library loads. The NDK's llvm-objdump disassembles each library
limited to that baseline: what it cannot read there (<unknown>) is beyond it.

    python3 -I tools/ci/check_armv7_isa.py [--ndk-bin DIR] PATH...

PATH: an unstripped .so (a stripped one has lost which bytes are ARM, Thumb and data), a static
library, or a directory, searched for armeabi-v7a/*.so. DIR: the NDK's LLVM bin folder; by default the
newest NDK of ANDROID_HOME, as in the Android build image. A function that runs only after its library
asked the CPU for the instructions is listed in RUNTIME_DISPATCHED. Exit 1 when a library has such an
instruction elsewhere or cannot be read, or when nothing was checked; 2 on bad arguments.
"""

from __future__ import annotations

import argparse
import collections
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# Features the ABI does not promise. +neon first: dav1d's assembly says it needs none
BASELINE = "+neon,-vfp4,-fp-armv8,-fp16,-hwdiv,-hwdiv-arm,-crc,-crypto,-dotprod,-i8mm,-acquire-release"
EVERYTHING = "+neon,+fp-armv8,+fp16,+hwdiv,+hwdiv-arm,+crc,+crypto,+dotprod,+i8mm,+acquire-release"
# (function names, who asks the CPU before calling them)
RUNTIME_DISPATCHED = (
    (re.compile(r"^dav1d_\w+_(dotprod|i8mm)$"), "dav1d: dav1d_get_cpu_flags_arm (src/arm/cpu.c)"),
)
# Bytes as objdump prints them (Thumb as halfwords, ARM as a word), and whether the baseline has them:
# every run proves with these that this objdump tells the two apart
CONTROLS = (("fe0a ba07", False), ("fef7 7a67", False), ("eea0 0a81", False), ("fb90 f0f1", False), ("e710f110", False),
            ("ee30 0a20", True), ("ef00 0d42", True), ("e0800001", True))

FUNCTION = re.compile(r"^(?:[0-9a-f]+ )?<(.+)>:$")
UNKNOWN = re.compile(r"^\s*[0-9a-f]+:\s+((?:[0-9a-f]{4,8} ?)+)\s*<unknown>")


class Unreadable(Exception):
    pass


def ndk_bin() -> Path | None:
    home = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if not home:
        return None
    found = list(Path(home).glob("ndk/*/toolchains/llvm/prebuilt/*/bin/llvm-objdump*"))
    version = lambda path: [int(part) if part.isdigit() else 0 for part in path.parents[5].name.split(".")]
    return max(found, key=version).parent if found else None


def scan(lines) -> tuple[int, dict[str, collections.Counter]]:
    """A disassembly's functions, and the encodings beyond the baseline in each (objdump's lines)."""
    functions, beyond, name = 0, {}, "?"
    for line in lines:
        if line.endswith(">:\n"):
            if found := FUNCTION.match(line.strip()):
                functions, name = functions + 1, found.group(1)
        elif "<unknown>" in line and (found := UNKNOWN.match(line)):
            beyond.setdefault(name, collections.Counter())[found.group(1).strip()] += 1
    return functions, beyond


def dispatched(name: str) -> bool:
    return any(pattern.match(name) for pattern, _ in RUNTIME_DISPATCHED)


def disassemble(tools: Path, path: Path, features: str, reader, only: str = ""):
    """reader's result over llvm-objdump's lines, those that match the grep pattern `only`"""
    with tempfile.TemporaryFile("w+", errors="replace") as errors:
        process = subprocess.Popen([tools / "llvm-objdump", "-d", f"--mattr={features}", path], stdout=subprocess.PIPE, stderr=errors)
        # (grep: Python alone takes four times as long over a library's ten million lines)
        kept = subprocess.Popen(["grep", "-aE", only], stdin=process.stdout, stdout=subprocess.PIPE, text=True, errors="replace",
                                env={**os.environ, "LC_ALL": "C"})
        process.stdout.close()
        result = reader(kept.stdout)
        kept.wait()
        if process.wait() != 0:
            errors.seek(0)
            raise Unreadable(f"llvm-objdump failed: {errors.read().strip()[:300]}")
    return result


def mnemonics(tools: Path, encodings, features: str = EVERYTHING) -> dict[str, str]:
    """What each encoding is: assembled as raw words, disassembled with the features"""
    encodings = sorted(encodings)
    source = [".syntax unified", ".text"]
    for index, encoding in enumerate(encodings):
        words = encoding.split()
        arm = len(words[0]) == 8
        width = "" if arm else ".w" if len(words) == 2 else ".n"
        source += [".arm" if arm else ".thumb", ".balign 4", f"e{index}:", f".inst{width} 0x{''.join(words)}"]
    with tempfile.TemporaryDirectory() as scratch:
        assembly, built = Path(scratch) / "a.s", Path(scratch) / "a.o"
        assembly.write_text("\n".join(source) + "\n", encoding="utf-8")
        run = subprocess.run([tools / "clang", "--target=armv7a-linux-androideabi24", "-c", assembly, "-o", built], capture_output=True, text=True)
        if run.returncode != 0:
            raise Unreadable(f"clang could not assemble the encodings: {run.stderr.strip()[:300]}")
        listing = disassemble(tools, built, features, lambda lines: lines.read())
    read = dict(re.findall(r"<e(\d+)>:\n[^\t]*\t(.*)", listing))
    return {encoding: read[str(index)].strip() for index, encoding in enumerate(encodings)}


def check_controls(tools: Path) -> None:
    read = mnemonics(tools, [encoding for encoding, _ in CONTROLS], BASELINE)
    for encoding, known in CONTROLS:
        if (read[encoding] != "<unknown>") != known:
            raise Unreadable(f"this llvm-objdump reads {encoding} as '{read[encoding]}' with {BASELINE}: the check cannot trust it")


def check(tools: Path, path: Path) -> str:
    """'' when the library keeps to the baseline, else what is wrong with it"""
    headers = subprocess.run([tools / "llvm-readelf", "-hS", path], capture_output=True, text=True, errors="replace")
    machines = set(re.findall(r"^\s*Machine:\s+(.+?)\s*$", headers.stdout, re.M))
    if headers.returncode != 0 or machines != {"ARM"}:
        raise Unreadable(f"not a 32-bit ARM library ({', '.join(sorted(machines)) or headers.stderr.strip()[:200]})")
    if " .symtab " not in headers.stdout:
        raise Unreadable("stripped: give the library before stripping (merged_native_libs, a symbols archive)")
    functions, beyond = disassemble(tools, path, BASELINE, scan, ">:$|<unknown>")
    if not functions:
        raise Unreadable("no function in it")
    allowed = [name for name in beyond if dispatched(name)]
    bad = {name: found for name, found in beyond.items() if name not in allowed}
    note = f", {len(allowed)} more behind a run-time CPU check" if allowed else ""
    if not bad:
        print(f"ok: {path}: {functions} functions, all ARMv7-A with VFPv3 and NEON{note}")
        return ""
    names = mnemonics(tools, {encoding for found in bad.values() for encoding in found})
    kinds = collections.Counter()
    for found in bad.values():
        for encoding, count in found.items():
            kinds[names[encoding].split()[0]] += count
    text = [f"{path}: {sum(kinds.values())} instructions in {len(bad)} of {functions} functions are not in every ARMv7 CPU{note}",
            "  " + ", ".join(f"{kind} {count}" for kind, count in kinds.most_common(12))]
    worst = sorted(bad.items(), key=lambda item: -sum(item[1].values()))
    readable = subprocess.run([tools / "llvm-cxxfilt"], input="\n".join(name for name, _ in worst[:20]), capture_output=True, text=True).stdout.splitlines()
    text += [f"  {sum(found.values()):6} {names[next(iter(found))]} in {name[:160]}" for (_, found), name in zip(worst, readable)]
    if len(worst) > 20:
        text.append(f"  and {len(worst) - 20} more functions")
    return "\n".join(text).replace("\t", " ")


def libraries(paths: list[Path]) -> list[Path]:
    found = []
    for path in paths:
        found += sorted(path.rglob("armeabi-v7a/*.so")) if path.is_dir() else [path]
    return found


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ndk-bin", type=Path, default=ndk_bin())
    parser.add_argument("paths", nargs="+", type=Path)
    args = parser.parse_args(argv)
    if not args.ndk_bin or not args.ndk_bin.is_dir():
        parser.error("no NDK: run it in the Android build image (tools/build.sh exec android ...) or pass --ndk-bin")
    failures = []
    try:
        check_controls(args.ndk_bin)
    except Unreadable as error:
        failures.append(str(error))
    found = libraries(args.paths)
    if not found:
        failures.append(f"no armeabi-v7a library in {', '.join(map(str, args.paths))}")
    for path in found if not failures else []:
        try:
            if problem := check(args.ndk_bin, path):
                failures.append(problem + "\n  fix: the -mfpu, -march or -mcpu of the target that built it (engine/CMakeLists.txt sets the ABI's)")
        except Unreadable as error:
            failures.append(f"{path}: {error}")
    for failure in failures:
        print(f"FAIL: {failure}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
