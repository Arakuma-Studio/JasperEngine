#!/usr/bin/env python3
# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""Unit tests of tools/ci/check_armv7_isa.py (python3 tools/ci/test_check_armv7_isa.py).

LISTING is llvm-objdump's own output, limited to the ABI's baseline, of an armeabi-v7a library built
with -mfpu=fp-armv8. The runs against the NDK's tools need the Android image: every run of the check
proves its disassembler first (CONTROLS).
"""

from __future__ import annotations

import importlib.util
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("check_armv7_isa", HERE / "check_armv7_isa.py")
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

LISTING = """
lib.so:\tfile format elf32-littlearm

Disassembly of section .text:

000586a0 <_ZNK3JPH4Vec46SinCosERS0_S1_>:
   5881e: ee3c aa26    \tvadd.f32\ts20, s24, s13
   58822: fe0a ba07    \t<unknown>
   58826: fe07 7a0a    \t<unknown>
   5882a: fe0a ba07    \t<unknown>

000589c0 <dav1d_put_8tap_neon>:
   589c0: ef00 0d42    \tvadd.f32\tq0, q0, q1

000589d0 <arm_code>:
   589d0: e710f110     \t<unknown>
   589d4: e12fff1e     \tbx\tlr
""".splitlines(keepends=True)


class CheckArmv7IsaTest(unittest.TestCase):
    def test_a_listing_names_the_functions_and_encodings_beyond_the_baseline(self):
        functions, beyond = check.scan(LISTING)
        self.assertEqual(functions, 3)
        self.assertEqual({name: dict(found) for name, found in beyond.items()},
                         {"_ZNK3JPH4Vec46SinCosERS0_S1_": {"fe0a ba07": 2, "fe07 7a0a": 1}, "arm_code": {"e710f110": 1}})

    def test_only_functions_behind_a_cpu_check_are_exempt(self):
        self.assertTrue(check.dispatched("dav1d_put_8tap_regular_8bpc_dotprod"))
        self.assertFalse(check.dispatched("dav1d_put_8tap_regular_8bpc_neon"))
        self.assertFalse(check.dispatched("_ZNK3JPH4Vec46SinCosERS0_S1_"))

    def test_nothing_to_check_is_not_a_pass(self):
        self.assertEqual(check.libraries([HERE / "fixtures"]), [])


if __name__ == "__main__":
    unittest.main()
