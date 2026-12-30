#!/usr/bin/env python3
# (c) JasperDev and contributors
# SPDX-License-Identifier: MIT
"""Two browser tabs of a web game keep each other's files (engine/platform/emscripten/user_data.js):
runs the script under node, each tab with a memory file system of its own and one database for both
(the few IndexedDB and Emscripten FS calls the script makes, with a browser's transaction rules)."""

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
const failure = (name) => Object.assign(new Error(name), { name });

// one database: path -> entry; one readwrite transaction at a time, requests answered in later ticks
const database = new Map(), order = [], unreadable = new Set();
let quota = Infinity, connection = 1;
// the player clears the site's data: the browser closes the open connections, and as Chrome can do, says
// nothing to a transaction that had just begun
const connections = [];
const clearSite = () => {
  database.clear(); connection++;
  order.splice(0).forEach((tx) => { tx.over = true; });
  setImmediate(() => connections.splice(0).forEach((db) => db.onclose && db.onclose()));
};
class Transaction {
  constructor(page) { this.page = page; this.work = new Map(); this.queue = []; order.push(this); setImmediate(() => pump()); }
  // a page that is gone gets no answers
  tell(handler, event) { if (handler && !this.page.dead) handler(event); }
  objectStore() {
    const request = (run) => {
      if (this.committed || this.over) throw failure("InvalidStateError");
      const r = {};
      this.queue.push(() => run(r));
      return r;
    };
    const answer = (r, result) => { r.result = result; this.tell(r.onsuccess, { target: r }); };
    // an error ends the transaction unless its handler prevents that; after commit() nothing prevents it
    const fail = (r, name) => {
      let handled = false;
      r.error = failure(name);
      this.tell(r.onerror, { target: r, preventDefault() { handled = true; }, stopPropagation() {} });
      if (!handled || this.committed) { this.error = r.error; this.abort(); }
    };
    const cursor = (entries) => request((r) => {
      let i = 0;
      const step = () => this.queue.push(() => answer(r, entries()[i] ? { ...entries()[i], continue() { i++; step(); } } : null));
      step();
    });
    const rows = () => [...this.view()].sort((a, b) => a[0] < b[0] ? -1 : 1);
    const keys = (only) => () => rows().filter((row) => !only || +row[1].timestamp == +only).map((row) => ({ primaryKey: row[0], key: row[1].timestamp }));
    return {
      get: (path) => request((r) => unreadable.has(path) ? fail(r, "DataError") : answer(r, this.view().get(path))),
      getAllKeys: () => request((r) => answer(r, rows().map((row) => row[0]))),
      put: (value, path) => request(() => this.work.set(path, value)),
      delete: (path) => request(() => this.work.set(path, null)),
      add: (value, path) => request((r) => this.view().has(path) ? fail(r, "ConstraintError") : this.work.set(path, value)),
      openCursor: () => cursor(() => rows().map((row) => ({ key: row[0], value: row[1] }))),
      index: () => ({ openKeyCursor: (range) => cursor(keys(range)) }),
    };
  }
  view() { const all = new Map(database); this.work.forEach((v, k) => v ? all.set(k, v) : all.delete(k)); return all; }
  commit() { this.committed = true; }
  abort() {
    if (this.over) throw failure("InvalidStateError");
    this.over = true;
    order.splice(order.indexOf(this), 1);
    setImmediate(() => { this.tell(this.onabort); pump(); });
  }
}
function pump() {
  const tx = order[0];
  if (!tx) return;
  if (tx.page.dead && !tx.committed) return tx.abort();
  const next = tx.queue.shift();
  if (next) { next(); return setImmediate(pump); }
  const size = [...tx.view().values()].reduce((n, v) => n + (v.contents ? v.contents.length : 0), 0);
  if (size > quota) { tx.error = failure("QuotaExceededError"); return tx.abort(); }
  tx.work.forEach((v, k) => v ? database.set(k, v) : database.delete(k));
  tx.over = true;
  order.shift();
  tx.tell(tx.oncomplete);
  setImmediate(pump);
}

const channels = [];
let late = null;            // messages that have not arrived yet, while it is a list
class Channel {
  constructor() { channels.push(this); }
  postMessage(data) {
    const send = () => channels.forEach((c) => c !== this && setImmediate(() => c.onmessage({ data })));
    if (late) late.push(send); else send();
  }
}
const FOLDER = 16895, isFolder = (n) => n && (n.mode & 61440) === 16384;
function tab(broadcast = true, game = "game") {
  const nodes = new Map([["/datafs", { mode: FOLDER, mtime: now() }]]), warnings = [];
  const need = (p) => { if (!nodes.has(p)) throw new Error("ENOENT " + p); return nodes.get(p); };
  const place = (p) => { if (!isFolder(need(p.slice(0, p.lastIndexOf("/"))))) throw new Error("ENOTDIR " + p); };
  const FS = {
    isDir: (mode) => (mode & 61440) === 16384, lstat: need,
    readdir: (p) => [".", "..", ...[...nodes.keys()].filter((k) => k.startsWith(p + "/") && !k.slice(p.length + 1).includes("/")).map((k) => k.slice(p.length + 1))],
    readFile: (p) => need(p).contents, chmod: need,
    writeFile: (p, contents) => {
      place(p);
      if (isFolder(nodes.get(p))) throw new Error("EISDIR " + p);
      if (contents.startsWith("huge")) throw new RangeError("Array buffer allocation failed");
      nodes.set(p, { mode: 33206, mtime: now(), contents });
    },
    utime: (p, a, m) => { need(p).mtime = m; },
    unlink: (p) => { need(p); nodes.delete(p); }, rename: (a, b) => { nodes.set(b, need(a)); nodes.delete(a); },
    mkdirTree: (p) => { let at = ""; p.split("/").slice(1).forEach((part) => { at += "/" + part; if (!nodes.has(at)) { if (at !== "/datafs") place(at); nodes.set(at, { mode: FOLDER, mtime: now() }); } }); },
  };
  const Module = {}, page = { hidden: false, dead: false }, IDBFS = { dbs: {}, getDB: (name, cb) => {
    const mine = connection;                                   // Emscripten caches it, closed or not
    if (!IDBFS.dbs[name]) connections.push(IDBFS.dbs[name] = { transaction: () => {
      if (mine !== connection) throw failure("InvalidStateError");
      return new Transaction(page);
    } });
    cb(null, IDBFS.dbs[name]);
  } };
  new Function("Module", "FS", "IDBFS", "BroadcastChannel", "IDBKeyRange", "document", "console", source)(
    Module, FS, IDBFS, broadcast ? Channel : undefined, { only: (v) => v }, page, { warn: (text) => warnings.push(text) });
  const api = Module.jasperengineUserData;
  let events = 0;
  const answer = (start) => Promise.race([new Promise((r) => start((e) => r(e ? e.name : "stored"))), new Promise((r) => setTimeout(() => r("never answered"), 500))]);
  return {
    FS, warnings, page, events: () => events,
    open: () => answer((r) => api.restore(game, () => events++, r)),
    store: () => answer((r) => api.store(r)),
    hide: () => { page.hidden = true; return answer((r) => api.storeClosing(r)); },
    close: () => { api.storeClosing(() => {}); page.dead = true; return settle(); },
    // a tab with an older build: FS.syncfs makes the database equal to the tab's memory
    syncfs: () => { database.clear(); nodes.forEach((n, p) => p !== "/datafs" && database.set(p, { ...n, timestamp: n.mtime })); },
    write: (name, text) => { FS.mkdirTree(("/datafs/" + name).replace(/\/[^/]*$/, "")); FS.writeFile("/datafs/" + name, text); },
    remove: (...names) => names.forEach((name) => FS.unlink("/datafs/" + name)),
    files: () => Object.fromEntries([...nodes].filter(([, n]) => n.contents !== undefined).map(([k, n]) => [k.slice(8), n.contents])),
  };
}
const settle = () => new Promise((r) => setTimeout(r, 60));
const stored = () => Object.fromEntries([...database].filter(([, v]) => v.contents !== undefined).map(([k, v]) => [k.slice(8), v.contents]).sort());
const put = (name, contents) => database.set("/datafs/" + name, contents === null ? { timestamp: now(), mode: FOLDER } : { timestamp: now(), mode: 33206, contents });
const slot = (n, name = "slot1") => "game/saves/" + name + ".g" + n + ".jsave";

// two tabs opened on slot1 generation 1, a shared file and a file only the first will remove
async function pair(broadcast) {
  const first = tab(broadcast);
  await first.open();
  first.write(slot(1), "one"); first.write("progress.json", "old"); first.write("extra.json", "x");
  await first.store();
  await first.close();
  const a = tab(broadcast), b = tab(broadcast);
  await a.open(); await b.open();
  return [a, b];
}
async function nextStart() { const next = tab(); return { start: await next.open(), files: next.files(), warnings: next.warnings }; }
const cases = {
  // the older tab stores something of its own after the newer one saved
  async older_tab_keeps_newer(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write(slot(2), "two"); a.write(slot(1, "slot2"), "new slot"); a.write("progress.json", "new");
    await a.store();
    b.write("options.json", "volume");
    await b.store(); await settle();
    return { stored: stored(), b: b.files(), events: b.events() };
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
    a.write(slot(2), "newer"); b.remove(slot(1));
    await a.store(); await b.store(); await settle();
    return { stored: stored(), b: b.files() };
  },
  // SaveGame.delete stores at once: in the older tab, it leaves the slot the newer one made meanwhile
  async deleted_slot_beside_a_new_one(broadcast) {
    const [a, b] = await pair(broadcast);
    b.write(slot(1, "slot2"), "new slot"); await b.store();
    a.remove(slot(1)); await a.store(); await settle();
    return { next: await nextStart() };
  },
  async removed_closing(broadcast) {
    const [a] = await pair(broadcast);
    a.remove("extra.json");
    await a.hide();
    return { stored: stored() };
  },
  // a tab with an older build removes what it does not know; this tab still has it
  async removed_by_an_older_build(broadcast) {
    const [a, b] = await pair(broadcast);
    b.write(slot(1, "slot2"), "new slot"); await b.store();
    const old = tab(false);
    await old.open(); old.remove(slot(1, "slot2")); old.syncfs();
    const between = stored();
    b.write("options.json", "volume"); await b.store(); await settle();
    return { between, next: await nextStart() };
  },
  async site_data_cleared(broadcast) {
    const [a] = await pair(broadcast);
    clearSite();
    a.write("options.json", "volume");
    return { told: await a.store(), next: await nextStart() };
  },
  async site_data_cleared_during_a_store(broadcast) {
    const [a] = await pair(broadcast);
    a.write("options.json", "volume");
    const told = a.store();
    clearSite();
    const hidden = a.hide();
    a.page.hidden = false; a.write("late.json", "x");
    return { told: [await told, await hidden, await a.store()], next: await nextStart() };
  },
  // the other tab was hidden while this one deleted, then is shown, hidden, shown, and stores
  async deleted_beside_a_hidden_tab(broadcast) {
    const [a, b] = await pair(broadcast);
    await b.hide();
    a.remove(slot(1)); await a.store(); await settle();
    const hidden = b.files();
    b.page.hidden = false; await b.store(); await b.hide(); b.page.hidden = false; await b.store();
    b.write("options.json", "volume"); await b.store(); await settle();
    return { hidden, b: b.files(), next: await nextStart() };
  },
  // the other tab was frozen: shown again, it stores before it gets the word
  async deleted_and_told_late(broadcast) {
    const [a, b] = await pair(broadcast);
    late = [];
    a.remove(slot(1)); await a.store(); await b.store();
    const words = late, between = stored();
    late = null; words.forEach((send) => send());
    await settle(); await settle();
    return { between, a: a.files(), b: b.files(), next: await nextStart() };
  },
  // the page closes while a store still reads
  async closing_takes_over(broadcast) {
    const [a] = await pair(broadcast);
    a.write("progress.json", "last");
    const first = a.store(), told = await a.hide();
    return { told: [await first, told], stored: stored() };
  },
  // New Game (delete, save) with other files changed, and the page is gone before an answer
  async new_game_closing(broadcast) {
    const [a] = await pair(broadcast);
    a.remove(slot(1)); a.write(slot(900), "new game"); a.write("progress.json", "new game");
    await a.close();
    return { next: await nextStart() };
  },
  async closing_beside_another_save(broadcast) {
    const [a, b] = await pair(broadcast);
    a.write(slot(901), "from a"); b.write(slot(902), "from b"); b.write("progress.json", "from b");
    await a.store();
    return { told: await b.hide(), stored: stored() };
  },
  // two tabs gave their saves one name: the same millisecond and the same three digits
  async one_name(broadcast) {
    const out = [];
    for (const how of ["store", "hide"]) {
      const [a, b] = await pair(broadcast);
      a.write(slot(901), "from a"); b.write(slot(901), "from b"); b.write("progress.json", "from b");
      b.FS.utime("/datafs/" + slot(901), 0, a.FS.lstat("/datafs/" + slot(901)).mtime);
      const first = await a.store();
      if (how === "hide") await settle();
      const told = await b[how]();
      b.page.hidden = false;
      b.write(slot(905), "from b, later");
      out.push({ first, told, then: await b.store(), b: b.files(), stored: stored() });
      await a.close(); await b.close(); channels.length = 0; database.clear();
    }
    return out;
  },
  // hidden and closed: two closing stores before the first one has ended
  async closing_twice(broadcast) {
    const [a] = await pair(broadcast);
    a.write(slot(901), "first");
    a.hide();
    a.write("progress.json", "last");
    await a.close();
    return { stored: stored() };
  },
  async full(broadcast) {
    const [a, b] = await pair(broadcast), out = [];
    for (const [t, how] of [[a, "store"], [b, "hide"]]) {
      quota = 20;
      t.write(slot(how === "hide" ? 903 : 902), "x".repeat(50));
      const told = await t[how](), then = Object.keys(stored()).length;
      quota = Infinity;
      out.push({ told, then, again: await t.store(), stored: stored() });
    }
    return out;
  },
  // game x stores the file "save", game y the folder "save"
  async file_and_folder(broadcast) {
    const x = tab(broadcast, "x"), y = tab(broadcast, "y"), told = [];
    await x.open(); await y.open();
    x.write("save", "x"); y.write("save/slot1.json", "y"); y.write("other.json", "y");
    told.push(await x.store(), await y.store()); await settle();
    x.write("x.json", "x"); y.write("save/slot2.json", "y");
    told.push(await x.store(), await y.store()); await settle();
    // the other way round, a save at the place of another game's file, and a page that closes
    x.write("y", "x"); await x.store();
    y.write("y/saves/slot1.g9.jsave", "y"); y.write("later.json", "y");
    const refused = await y.store();
    y.write("late.json/a", "y"); await y.store();
    x.write("late.json", "x"); await x.close();
    return { told, refused, warnings: y.warnings, stored: stored(), next: await nextStart() };
  },
  // such a pair, and an entry the browser cannot read, are in the database already
  async restore_goes_on(broadcast) {
    put("a.json", "a"); put("bad.json", "bad"); put("save", "x"); put("save/slot1.json", "y"); put("z.json", "z");
    unreadable.add("/datafs/bad.json");
    const t = tab(broadcast), start = await t.open();
    t.write("mine.json", "t");
    return { start, files: t.files(), warnings: t.warnings, told: [await t.store(), await t.store()], after: t.warnings.length, stored: stored() };
  },
  // a file of another tab does not fit in memory
  async load_fails(broadcast) {
    const [a, b] = await pair(broadcast);
    put(slot(902, "big"), "huge"); put(slot(903), "from b");
    a.write("options.json", "volume");
    const told = [await a.store()], warned = a.warnings.length;
    a.write("options.json", "more"); told.push(await a.store());
    return { told, warned: [warned, a.warnings.length], a: a.files(), stored: stored() };
  },
  // what other games of the site store while this one runs
  async other_games(broadcast) {
    const [a] = await pair(broadcast), other = tab(broadcast, "other");
    await other.open();
    other.write("other/saves/slot1.g9.jsave", "o"); other.write("bundles/big.jbundle", "o"); other.write("root.json", "o");
    await other.store(); await settle();
    a.write("options.json", "volume"); await a.store();
    return { a: Object.keys(a.files()), events: a.events(), stored: Object.keys(stored()) };
  },
};
cases[process.argv[2]](process.argv[3] == "1").then((out) => process.stdout.write(JSON.stringify(out), () => process.exit(0)));
"""


def run(case, broadcast):
    node = shutil.which("node") or shutil.which("nodejs")
    if not node:
        raise AssertionError("node is not on PATH: the lint lane's runner has it (install nodejs locally)")
    out = subprocess.run([node, "-e", HARNESS, SCRIPT, case, "1" if broadcast else "0"], capture_output=True, text=True, timeout=30)
    if out.returncode != 0 or not out.stdout:
        raise AssertionError(f"{case}: {out.stderr[-2000:] or 'no answer: a store never ended'}")
    return json.loads(out.stdout)


def slot(number, name="slot1"):
    return f"game/saves/{name}.g{number}.jsave"


OLD = {"extra.json": "x", slot(1): "one", "progress.json": "old"}


class WebUserData(unittest.TestCase):
    maxDiff = None

    def each(self, case):
        # with and without BroadcastChannel
        return [run(case, broadcast) for broadcast in (True, False)]

    def test_an_older_tab_keeps_what_a_newer_one_stored(self):
        for broadcast in (True, False):
            out = run("older_tab_keeps_newer", broadcast)
            self.assertEqual(out["stored"], {**OLD, slot(2): "two", slot(1, "slot2"): "new slot", "options.json": "volume", "progress.json": "new"})
            # without the channel nobody says that progress.json is this game's: it is loaded at the next start
            self.assertEqual(out["b"], out["stored"] if broadcast else {**out["stored"], "progress.json": "old"})
            self.assertGreater(out["events"], 0)

    def test_a_removed_file_stays_removed(self):
        out = run("removed_stays_removed", True)
        self.assertNotIn("extra.json", out["stored"])
        self.assertNotIn("extra.json", out["b"])
        # without BroadcastChannel no tab can say that it deleted a file: it returns, as a lost one does
        self.assertIn("extra.json", run("removed_stays_removed", False)["stored"])
        for out in self.each("removed_closing"):
            self.assertNotIn("extra.json", out["stored"])

    def test_a_removal_leaves_a_newer_file_of_another_tab(self):
        for out in self.each("removed_but_newer"):
            self.assertEqual(out["stored"]["extra.json"], "newer")
        for out in self.each("deleted_slot_but_newer"):
            for files in (out["stored"], out["b"]):
                self.assertEqual({path: text for path, text in files.items() if "slot1" in path}, {slot(2): "newer"})

    def test_a_delete_leaves_the_slot_another_tab_made(self):
        for out in self.each("deleted_slot_beside_a_new_one"):
            self.assertEqual(out["next"]["files"], {"extra.json": "x", slot(1, "slot2"): "new slot", "progress.json": "old"})

    def test_a_deleted_slot_stays_deleted_beside_a_hidden_tab(self):
        out = run("deleted_beside_a_hidden_tab", True)
        self.assertIn(slot(1), out["hidden"])
        for files in (out["b"], out["next"]["files"]):
            self.assertEqual(files, {"extra.json": "x", "options.json": "volume", "progress.json": "old"})

    def test_a_deleted_slot_goes_when_the_word_comes_late(self):
        out = run("deleted_and_told_late", True)
        self.assertIn(slot(1), out["between"])
        for files in (out["a"], out["b"], out["next"]["files"]):
            self.assertEqual(files, {"extra.json": "x", "progress.json": "old"})

    def test_a_file_that_is_only_missing_is_stored_again(self):
        for out in self.each("removed_by_an_older_build"):
            self.assertNotIn(slot(1, "slot2"), out["between"])
            self.assertEqual(out["next"]["files"][slot(1, "slot2")], "new slot")
        for out in self.each("site_data_cleared"):
            self.assertEqual(out["told"], "stored")
            self.assertEqual(out["next"]["files"], {**OLD, "options.json": "volume"})
        for out in self.each("site_data_cleared_during_a_store"):
            self.assertEqual(out["told"], ["stored"] * 3)
            self.assertEqual(out["next"]["files"], {**OLD, "options.json": "volume", "late.json": "x"})

    def test_a_closing_page_stores_what_a_running_store_had_not(self):
        for out in self.each("closing_takes_over"):
            self.assertEqual(out["stored"]["progress.json"], "last")
            self.assertEqual(out["told"], ["stored", "stored"])

    def test_a_page_that_is_gone_at_once_leaves_its_save(self):
        for out in self.each("new_game_closing"):
            self.assertEqual(out["next"]["files"][slot(900)], "new game")
            self.assertEqual(out["next"]["files"]["progress.json"], "new game")
        for out in self.each("closing_beside_another_save"):
            self.assertEqual(out["told"], "stored")
            self.assertEqual(out["stored"], {**OLD, slot(901): "from a", slot(902): "from b", "progress.json": "from b"})

        for out in self.each("closing_twice"):
            self.assertEqual(out["stored"], {**OLD, slot(901): "first", "progress.json": "last"})

    def test_a_save_under_a_name_another_tab_used_is_not_told_stored(self):
        for out in self.each("one_name"):
            for one in out:
                self.assertEqual([one["first"], one["told"], one["then"]], ["stored", "ConstraintError", "stored"])
                self.assertEqual(one["stored"], {**OLD, slot(901): "from a", slot(905): "from b, later", "progress.json": "from b"})
                self.assertEqual(one["b"], one["stored"])

    def test_a_full_storage_is_an_error_and_a_later_store_retries(self):
        for out in self.each("full"):
            for number, one in zip((902, 903), out):
                self.assertEqual(one["told"], "QuotaExceededError")
                self.assertEqual(one["again"], "stored")
                self.assertIn(slot(number), one["stored"])
            self.assertEqual(out[0]["then"], len(OLD))

    def test_a_file_and_a_folder_of_one_name_are_never_both_stored(self):
        for out in self.each("file_and_folder"):
            self.assertEqual(out["told"], ["stored"] * 4)
            self.assertEqual(out["refused"], "ConstraintError")
            self.assertEqual(out["stored"], {"save": "x", "x.json": "x", "other.json": "y", "y": "x", "later.json": "y", "late.json/a": "y"})
            self.assertEqual(out["next"]["start"], "stored")
            self.assertEqual(out["next"]["files"], out["stored"])
            self.assertEqual(sum("save/slot1.json is not stored" in text for text in out["warnings"]), 1)

    def test_a_restore_goes_on_without_what_it_cannot_load(self):
        for out in self.each("restore_goes_on"):
            self.assertEqual(out["start"], "stored")
            self.assertEqual(out["files"], {"a.json": "a", "save/slot1.json": "y", "z.json": "z", "mine.json": "t"})
            self.assertEqual([text.split(" is not")[0] for text in out["warnings"]], ["data://bad.json", "data://save"])
            self.assertEqual(out["told"], ["stored", "stored"])
            self.assertEqual(out["after"], 2)
            self.assertEqual(out["stored"], {"a.json": "a", "bad.json": "bad", "save": "x", "save/slot1.json": "y", "z.json": "z", "mine.json": "t"})

    def test_a_file_that_cannot_be_loaded_does_not_stop_the_stores(self):
        for out in self.each("load_fails"):
            self.assertEqual(out["told"], ["stored", "stored"])
            self.assertEqual(out["warned"], [1, 1])
            self.assertEqual(out["a"], {**OLD, slot(903): "from b", "options.json": "more"})
            self.assertEqual(out["stored"], {**out["a"], slot(902, "big"): "huge"})

    def test_other_games_files_are_not_loaded(self):
        for out in self.each("other_games"):
            self.assertEqual(sorted(out["a"]), sorted([*OLD, "options.json"]))
            self.assertEqual(out["events"], 0)
            self.assertIn("bundles/big.jbundle", out["stored"])


if __name__ == "__main__":
    unittest.main()
