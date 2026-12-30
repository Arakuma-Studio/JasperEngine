#!/usr/bin/env python3
# (c) JasperDev and contributors
# SPDX-License-Identifier: MIT
"""The web crash hooks (engine/platform/emscripten/crash_pre.js), run under node:

- they read the Gameplay Journal's ring from the heap at any address: a wasm heap past 2 GiB
  (memory64-free builds reach 4 GiB) puts its counters at pointers >= 2^31, which a signed shift
  turns into negative indices (a sparse heap, a Proxy, so no 2 GiB array is made);
- a dead game is a crash (overlay and onCrash), an error the game survived is not."""

import json
import os
import shutil
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOOK = os.path.join(ROOT, "engine", "platform", "emscripten", "crash_pre.js")

# the ring holds two whole entries; cursor and written are u64 counters in the heap
SCRIPT = r"""
const fs = require("fs");
const cells = new Map();
const heap = (bytes) => new Proxy({}, {
  get: (_, key) => { const i = Number(key); return cells.get(bytes + ":" + i) || 0; },
  set: (_, key, value) => { cells.set(bytes + ":" + Number(key), value); return true; },
});
globalThis.HEAPU8 = heap(1);
globalThis.HEAPU32 = heap(4);
const errors = [];
console.error = (...args) => errors.push(args.join(" "));
globalThis.Module = {};
eval(fs.readFileSync(process.argv[1], "utf8"));

const base = Number(process.argv[2]);
const ring = base + 0x1000, cursor = base + 0x10, written = base + 0x18;
const text = "+1.00 first\n+2.00 second\n";
for (let i = 0; i < text.length; i++) HEAPU8[ring + i] = text.charCodeAt(i);
HEAPU32[cursor / 4] = text.length;
HEAPU32[written / 4] = 2;
Module.jasperengineCrash.configure({ journal: { ring, capacity: 4096, cursor, written, header: "journal\n" } });
Module.jasperengineCrash.report("test");
process.stdout.write(JSON.stringify(errors.join("\n")));
"""


# A page with the engine's script (the hook, a real wasm module that traps, the main loop) and
# another site's script. argv[2]: what happens to the page; prints what the hook made of it.
PAGE = r"""
const fs = require("fs"), vm = require("vm");
const listeners = {}, seen = { overlay: false, reports: [], warnings: [] };
let queue = [];
globalThis.window = globalThis;
globalThis.addEventListener = (type, listener) => { listeners[type] = listener; };
globalThis.requestAnimationFrame = (callback) => { queue.push(callback); };
globalThis.ErrorEvent = class { constructor(message, filename) { this.message = message; this.filename = filename; } };
globalThis.document = {
  currentScript: { src: "https://game.example/Game.js" },
  createElement: () => ({ style: {}, appendChild() {} }),
  body: { appendChild(element) { seen.overlay = element.id == "jasperengine-crash"; } },
};
globalThis.jasperengine = { onCrash: (report) => seen.reports.push(report.message) };
for (const name of ["log", "info", "debug", "error"]) console[name] = () => {};
console.warn = (text) => seen.warnings.push(text);
globalThis.HEAPU8 = new Uint8Array(64);
globalThis.HEAPU32 = new Uint32Array(HEAPU8.buffer);
globalThis.Module = {};
// (func (export "f") unreachable)
globalThis.trapBytes = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 4, 1, 96, 0, 0, 3, 2, 1, 0, 7, 5, 1, 1, 102, 0, 0, 10, 5, 1, 3, 0, 0, 11]);
const trapSource = "function trap() { new WebAssembly.Instance(new WebAssembly.Module(trapBytes)).exports.f(); }";
vm.runInThisContext(fs.readFileSync(process.argv[1], "utf8") + `
  ${trapSource}
  var inLoop = null;
  function tick() { HEAPU32[4]++; if (inLoop) inLoop(); requestAnimationFrame(tick); }
  function start() { Module.jasperengineCrash.configure({ frames: 16 }); requestAnimationFrame(tick); }
  var engine = { trap: trap, error: function () { undefined.x; } };`, { filename: "https://game.example/Game.js" });
globalThis.other = vm.runInThisContext(`(function () { ${trapSource} return { trap: trap, error: function () { undefined.x; } }; })()`,
  { filename: "https://ads.example/ad.js" });

const uncaught = (error, filename = "") => listeners.error({ message: "Uncaught " + (error && error.message), error, filename });
const attempt = (f, filename) => { try { f(); } catch (error) { uncaught(error, filename); } };
const rejected = (reason) => listeners.unhandledrejection({ reason });
const frames = (count) => {
  for (let i = 0; i < count; i++) { const due = queue; queue = []; due.forEach((callback) => attempt(() => callback(0))); }
};
const caught = (f) => { try { f(); } catch (error) { return error; } };
const cases = {
  // a dead game
  abort: () => Module.onAbort("out of memory"),
  trap_in_the_loop: () => { inLoop = engine.trap; },
  trap_in_a_callback: () => attempt(engine.trap),
  script_error_in_the_loop: () => { inLoop = engine.error; },
  hidden_error_that_ends_the_loop: () => { queue = []; listeners.error({ message: "Script error.", error: null, filename: "" }); },
  trap_in_a_thread: () => uncaught(new ErrorEvent("Uncaught RuntimeError: unreachable", "https://game.example/Game.js"), "https://game.example/Game.js"),
  loading_trap: () => rejected(caught(engine.trap)),
  loading_error: () => rejected(caught(engine.error)),
  // a game that goes on
  other_script_error: () => attempt(other.error, "https://ads.example/ad.js"),
  other_script_trap: () => attempt(other.trap, "https://ads.example/ad.js"),
  other_script_hidden_error: () => listeners.error({ message: "Script error.", error: null, filename: "" }),
  other_script_rejection: () => rejected(new TypeError("Failed to fetch")),
  refused_pointer_lock: () => rejected(new DOMException("Pointer lock cannot be acquired immediately after the user has exited the lock.", "SecurityError")),
  engine_error_outside_the_loop: () => attempt(engine.error, "https://game.example/Game.js"),
  loading_other_script_error: () => attempt(other.error, "https://ads.example/ad.js"),
  loading_refused_audio: () => rejected(new DOMException("play() failed", "NotAllowedError")),
  error_after_quit: () => { queue = []; Module.jasperengineCrash.configure({ ended: true }); attempt(other.error); },
};
const name = process.argv[2];
if (!name.startsWith("loading_")) { start(); frames(3); }
cases[name]();
frames(5);
if (name.startsWith("loading_")) { start(); frames(5); }
process.stdout.write(JSON.stringify(seen));
"""


def run_node(script, *args):
    node = shutil.which("node") or shutil.which("nodejs")
    if not node:
        raise AssertionError("node is not on PATH: the lint lane's runner has it (install nodejs locally)")
    out = subprocess.run([node, "-e", script, HOOK, *args], capture_output=True, text=True, check=True)
    return json.loads(out.stdout)


def run_hook(base):
    return run_node(SCRIPT, str(base))


class CrashPreJournal(unittest.TestCase):
    def test_reads_the_journal_below_2_gib(self):
        report = run_hook(0x100000)
        self.assertIn("--- journal ---", report)
        self.assertIn("+2.00 second", report)

    def test_reads_the_journal_past_2_gib(self):
        report = run_hook(0x90000000)
        self.assertIn("--- journal ---", report, "counters at a pointer >= 2^31 read as index < 0")
        self.assertIn("+1.00 first", report)
        self.assertIn("dropped: 0", report)


class CrashPreFatal(unittest.TestCase):
    def test_a_dead_game_is_a_crash(self):
        for case in ("abort", "trap_in_the_loop", "trap_in_a_callback", "script_error_in_the_loop", "hidden_error_that_ends_the_loop",
                     "trap_in_a_thread", "loading_trap", "loading_error"):
            with self.subTest(case):
                seen = run_node(PAGE, case)
                self.assertTrue(seen["overlay"], seen)
                self.assertEqual(len(seen["reports"]), 1, seen)

    def test_an_error_the_game_survived_is_a_warning(self):
        for case in ("other_script_error", "other_script_trap", "other_script_hidden_error", "other_script_rejection",
                     "refused_pointer_lock", "engine_error_outside_the_loop", "loading_other_script_error", "loading_refused_audio",
                     "error_after_quit"):
            with self.subTest(case):
                seen = run_node(PAGE, case)
                self.assertFalse(seen["overlay"], seen)
                self.assertEqual(seen["reports"], [], seen)
                self.assertEqual(len(seen["warnings"]), 1, seen)


if __name__ == "__main__":
    unittest.main()
