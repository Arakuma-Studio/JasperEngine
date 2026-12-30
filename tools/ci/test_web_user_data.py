#!/usr/bin/env python3
# (c) JasperDev and contributors
# SPDX-License-Identifier: MIT
"""Two browser tabs of a web game keep each other's files (engine/platform/emscripten/user_data.js):
runs the script under node, each tab with a memory file system of its own and one database for both
(the few IndexedDB and Emscripten FS calls the script makes, with IndexedDB's transaction order)."""

import json
import os
import shutil
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPT = os.path.join(ROOT, "engine", "platform", "emscripten", "user_data.js")

HARNESS = r"""
const fs = require("fs");
const source = fs.readFileSync(process.argv[1], "utf8");
let clock = 1000;
const now = () => new Date(clock += 1000);

// one database: path -> entry; one readwrite transaction at a time, requests answered in later ticks
const database = new Map(), order = [];
let quota = Infinity;
class Transaction {
  constructor() { this.work = new Map(); this.queue = []; this.state = "waiting"; order.push(this); setImmediate(() => pump()); }
  objectStore() {
    const request = (run) => { const r = {}; this.queue.push(() => run(r)); return r; };
    const cursor = (entries) => request((r) => {
      let i = 0;
      const step = () => this.queue.push(() => r.onsuccess({ target: { result: entries()[i] ? { ...entries()[i], continue() { i++; step(); } } : null } }));
      step();
    });
    const rows = () => [...this.view()].sort((a, b) => a[0] < b[0] ? -1 : 1);
    const keys = (only) => () => rows().filter((row) => !only || +row[1].timestamp == +only).map((row) => ({ primaryKey: row[0], key: row[1].timestamp }));
    return {
      get: (path) => request((r) => r.onsuccess({ target: { result: this.view().get(path) } })),
      put: (value, path) => request(() => this.work.set(path, value)),
      delete: (path) => request(() => this.work.set(path, null)),
      add: (value, path) => request((r) => {
        if (!this.view().has(path)) return this.work.set(path, value);
        let handled = false;
        r.onerror({ preventDefault() { handled = true; }, stopPropagation() {} });
        if (!handled) this.abort();
      }),
      openCursor: () => cursor(() => rows().map((row) => ({ key: row[0], value: row[1] }))),
      index: () => ({ openKeyCursor: (range) => cursor(keys(range)) }),
    };
  }
  view() { const all = new Map(database); this.work.forEach((v, k) => v ? all.set(k, v) : all.delete(k)); return all; }
  commit() {}
  abort() { this.state = "over"; order.splice(order.indexOf(this), 1); setImmediate(() => { this.onabort && this.onabort(); pump(); }); }
}
function pump() {
  const tx = order[0];
  if (!tx) return;
  const next = tx.queue.shift();
  if (next) { next(); return setImmediate(pump); }
  const size = [...tx.view().values()].reduce((n, v) => n + (v.contents ? v.contents.length : 0), 0);
  if (size > quota) { tx.error = Object.assign(new Error("full"), { name: "QuotaExceededError" }); return tx.abort(); }
  tx.work.forEach((v, k) => v ? database.set(k, v) : database.delete(k));
  order.shift();
  tx.oncomplete();
  setImmediate(pump);
}

const channels = [];
class Channel {
  constructor() { channels.push(this); }
  postMessage(data) { channels.forEach((c) => c !== this && setImmediate(() => c.onmessage({ data }))); }
}
function tab(broadcast = true) {
  const nodes = new Map([["/datafs", { mode: 16895, mtime: now() }]]);
  const need = (p) => { if (!nodes.has(p)) throw new Error("ENOENT " + p); return nodes.get(p); };
  const FS = {
    isDir: (mode) => (mode & 61440) === 16384, lstat: need,
    readdir: (p) => [".", "..", ...[...nodes.keys()].filter((k) => k.startsWith(p + "/") && !k.slice(p.length + 1).includes("/")).map((k) => k.slice(p.length + 1))],
    readFile: (p) => need(p).contents, chmod() {},
    writeFile: (p, contents) => nodes.set(p, { mode: 33206, mtime: now(), contents }),
    utime: (p, a, m) => { need(p).mtime = m; },
    unlink: (p) => { need(p); nodes.delete(p); }, rename: (a, b) => { nodes.set(b, need(a)); nodes.delete(a); },
    mkdirTree: (p) => { let at = ""; p.split("/").slice(1).forEach((part) => { at += "/" + part; if (!nodes.has(at)) nodes.set(at, { mode: 16895, mtime: now() }); }); },
  };
  const Module = {}, IDBFS = { getDB: (_, cb) => cb(null, { transaction: () => new Transaction() }) };
  new Function("Module", "FS", "IDBFS", "BroadcastChannel", "IDBKeyRange", source)(Module, FS, IDBFS, broadcast ? Channel : undefined, { only: (v) => v });
  const api = Module.jasperengineUserData, events = [];
  return {
    FS, events, api,
    open: () => new Promise((r) => api.restore("game", (same) => events.push(same), r)),
    store: () => new Promise((r) => api.store(r)),
    write: (name, text) => { FS.mkdirTree(("/datafs/" + name).replace(/\/[^/]*$/, "")); FS.writeFile("/datafs/" + name, text); },
    remove: (name) => FS.unlink("/datafs/" + name),
    files: () => Object.fromEntries([...nodes].filter(([, n]) => n.contents !== undefined).map(([k, n]) => [k.slice(8), n.contents])),
  };
}
const settle = () => new Promise((r) => setTimeout(r, 60));
const stored = () => Object.fromEntries([...database].filter(([, v]) => v.contents !== undefined).map(([k, v]) => [k.slice(8), v.contents]).sort());

// two tabs opened on slot1 generation 1, a shared file and a file only the first will remove
async function pair(broadcast) {
  const first = tab(broadcast);
  await first.open();
  first.write("game/saves/slot1.g1.jsave", "one"); first.write("progress.json", "old"); first.write("extra.json", "x");
  await first.store();
  const a = tab(broadcast), b = tab(broadcast);
  await a.open(); await b.open();
  return [a, b];
}
const cases = {
  // the older tab stores something of its own after the newer one saved
  async older_tab_keeps_newer(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write("game/saves/slot1.g2.jsave", "two"); a.write("game/saves/slot2.g1.jsave", "new slot"); a.write("progress.json", "new");
    await a.store();
    b.write("options.json", "volume");
    await b.store(); await settle();
    return { stored: stored(), b: b.files(), events: b.events };
  },
  async same_number(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write("game/saves/slot1.g2.jsave", "from a"); b.write("game/saves/slot1.g2.jsave", "from b");
    await a.store(); await b.store(); await settle();
    return { stored: stored() };
  },
  async same_number_closing(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write("game/saves/slot1.g2.jsave", "from a"); b.write("game/saves/slot1.g2.jsave", "from b");
    await a.store();
    await new Promise((r) => b.api.storeClosing(r)); await settle();
    return { stored: stored() };
  },
  async removed_stays_removed(broadcast) {
    const [a, b] = await pair(broadcast);
    a.remove("extra.json"); await a.store();
    b.write("options.json", "volume"); await b.store(); await settle();
    return { stored: stored(), b: b.files() };
  },
  // the file a tab removes was stored anew by the other meanwhile
  async removed_but_newer(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write("extra.json", "newer"); b.remove("extra.json");
    await a.store(); await b.store(); await settle();
    return { stored: stored() };
  },
  // SaveGame.delete of a slot the other tab saved again meanwhile: only the known generation goes
  async deleted_slot_but_newer(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write("game/saves/slot1.g2.jsave", "newer"); b.remove("game/saves/slot1.g1.jsave");
    await a.store(); await b.store(); await settle();
    return { stored: stored(), b: b.files() };
  },
  // SaveGame.delete stores at once: in the older tab, it leaves the slot the newer one made meanwhile
  async deleted_slot_beside_a_new_one(broadcast) {
    const [a, b] = await pair(broadcast);
    b.write("game/saves/slot2.g1.jsave", "new slot"); await b.store();
    a.remove("game/saves/slot1.g1.jsave"); await a.store(); await settle();
    const next = tab(broadcast);
    await next.open();
    return { next: next.files() };
  },
  async removed_closing(broadcast) {
    const [a] = await pair(broadcast);
    a.remove("extra.json");
    await new Promise((r) => a.api.storeClosing(r));
    return { stored: stored() };
  },
  // the page closes while a store still reads
  async closing_takes_over(broadcast) {
    const [a] = await pair(broadcast);
    a.write("progress.json", "last");
    const done = [];
    a.api.store((e) => done.push(e));
    a.api.storeClosing((e) => done.push(e));
    await settle();
    return { stored: stored(), done };
  },
  async full(broadcast) {
    const [a] = await pair(broadcast);
    quota = 20;
    a.write("game/saves/big.g1.jsave", "x".repeat(50));
    const error = await a.store();
    quota = Infinity;
    const again = await a.store();
    return { error: error && error.name, again, stored: stored() };
  },
};
cases[process.argv[2]](process.argv[3] == "1").then((out) => process.stdout.write(JSON.stringify(out)));
"""


def run(case, broadcast):
    node = shutil.which("node") or shutil.which("nodejs")
    if not node:
        raise AssertionError("node is not on PATH: the lint lane's runner has it (install nodejs locally)")
    out = subprocess.run([node, "-e", HARNESS, SCRIPT, case, "1" if broadcast else "0"], capture_output=True, text=True, timeout=30)
    if out.returncode != 0 or not out.stdout:
        raise AssertionError(f"{case}: {out.stderr[-2000:] or 'no answer: a store never ended'}")
    return json.loads(out.stdout)


class WebUserData(unittest.TestCase):
    def each(self, case):
        # with and without BroadcastChannel, which only makes a tab load the others' files sooner
        return [run(case, broadcast) for broadcast in (True, False)]

    def test_an_older_tab_keeps_what_a_newer_one_stored(self):
        for out in self.each("older_tab_keeps_newer"):
            self.assertEqual(out["stored"], {"extra.json": "x", "game/saves/slot1.g1.jsave": "one", "game/saves/slot1.g2.jsave": "two",
                                             "game/saves/slot2.g1.jsave": "new slot", "options.json": "volume", "progress.json": "new"})
            self.assertEqual(out["b"], out["stored"])
            self.assertIn(True, out["events"])

    def test_two_saves_of_one_number_are_both_kept(self):
        for case in ("same_number", "same_number_closing"):
            for out in self.each(case):
                self.assertEqual(out["stored"]["game/saves/slot1.g2.jsave"], "from a")
                self.assertEqual(out["stored"]["game/saves/slot1.g3.jsave"], "from b")

    def test_a_removed_file_stays_removed(self):
        for out in self.each("removed_stays_removed"):
            self.assertNotIn("extra.json", out["stored"])
            self.assertNotIn("extra.json", out["b"])
        for out in self.each("removed_closing"):
            self.assertNotIn("extra.json", out["stored"])

    def test_a_removal_leaves_a_newer_file_of_another_tab(self):
        for out in self.each("removed_but_newer"):
            self.assertEqual(out["stored"]["extra.json"], "newer")
        for out in self.each("deleted_slot_but_newer"):
            for files in (out["stored"], out["b"]):
                self.assertEqual({path: text for path, text in files.items() if "slot1" in path}, {"game/saves/slot1.g2.jsave": "newer"})

    def test_a_delete_leaves_the_slot_another_tab_made(self):
        for out in self.each("deleted_slot_beside_a_new_one"):
            self.assertEqual(out["next"], {"extra.json": "x", "game/saves/slot2.g1.jsave": "new slot", "progress.json": "old"})

    def test_a_closing_page_stores_what_a_running_store_had_not(self):
        for out in self.each("closing_takes_over"):
            self.assertEqual(out["stored"]["progress.json"], "last")
            self.assertEqual(out["done"], [None, None])

    def test_a_full_storage_is_an_error_and_a_later_store_retries(self):
        for out in self.each("full"):
            self.assertEqual(out["error"], "QuotaExceededError")
            self.assertIsNone(out["again"])
            self.assertIn("game/saves/big.g1.jsave", out["stored"])


if __name__ == "__main__":
    unittest.main()
