#!/usr/bin/env python3
# (c) JasperDev and contributors
# SPDX-License-Identifier: MIT
"""Two browser tabs of a web game keep each other's files (engine/platform/emscripten/user_data.js):
runs the script under node, each tab with a memory file system of its own and one database for both
(the few IndexedDB and Emscripten FS calls the script makes, with a browser's transaction rules)."""

import json
import os
import re
import shutil
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPT = os.path.join(ROOT, "engine", "platform", "emscripten", "user_data.js")

SETTINGS_SOURCE = os.path.join(ROOT, "engine", "platform", "emscripten", "JasperEngineWeb.cpp")

# UserSettings' JavaScript (jasper_settings_install) with a localStorage of `room` characters
SETTINGS_HARNESS = r"""
const [source, entries, calls, room, older, olderTaken, game] = [process.argv[1], ...process.argv.slice(2).map(JSON.parse)];
const values = new Map(Object.entries(entries)), said = [];
const used = () => [...values].reduce((sum, [k, v]) => sum + k.length + v.length, 0);
const localStorage = {
  get length() { return values.size; }, key: (i) => [...values.keys()][i], getItem: (k) => values.has(k) ? values.get(k) : null,
  setItem: (k, v) => { if (used() + k.length + v.length - (values.get(k) || "").length > room) throw new Error("full"); values.set(k, v); }, removeItem: (k) => values.delete(k),
};
const Module = { jasperengineUserData: { declined: () => false, olderTaken } };
new Function("Module", "window", "UTF8ToString", "olderIds", "console", source)(Module, { localStorage }, (s) => s, older,
  { info: (text) => said.push(text), error: (text) => said.push("ERROR " + text) });
const out = calls.map(([name, ...rest]) => Module.jasperSettings[name](game, ...rest));
process.stdout.write(JSON.stringify({ out, said, stored: Object.fromEntries(values) }));
"""

HARNESS = r"""
const fs = require("fs");
const source = fs.readFileSync(process.argv[1], "utf8");
let clock = 1000;
const now = () => new Date(clock += 1000);
// the page's wall clock and its running time, its timers and its body: a slow storage without waiting for one
let wall = 0, running = 0, stalled = false, texts = null;
Date.now = () => wall;
performance.now = () => running;
const timers = new Set(), body = [];
const element = () => ({
  style: {}, children: [], appendChild(e) { this.children.push(e); e.parent = this; }, get firstChild() { return this.children[0]; },
  setAttribute() {}, remove() { const from = this.parent ? this.parent.children : body; from.splice(from.indexOf(this), 1); },
});
const pass = async (ms) => { for (const end = running + ms; running < end;) { running += 500; wall += 500; [...timers].forEach((t) => t()); await new Promise(setImmediate); } };
const shown = () => body.map((box) => box.children.flatMap((e) => e.children.length ? e.children : e).map((e) => e.textContent));
const failure = (name) => Object.assign(new Error(name), { name });

// one database: path -> entry; one readwrite transaction at a time, requests answered in later ticks
let local = new Map();
Object.assign(local, { getItem: (k) => local.has(k) ? local.get(k) : null, setItem: (k, v) => local.set(k, v), removeItem: (k) => local.delete(k) });
const database = new Map(), order = [], unreadable = new Set();
let quota = Infinity, connection = 1, begun = 0;
let committed = () => {}, reads = () => {};      // a test looks, or does something, at that moment
// the player clears the site's data: the browser closes the open connections, and as Chrome can do, says
// nothing to a transaction that had just begun
const connections = [];
const clearSite = () => {
  database.clear(); connection++;
  order.splice(0).forEach((tx) => { tx.over = true; });
  const closed = connections.splice(0);
  setImmediate(() => closed.forEach((db) => db.onclose && db.onclose()));
};
class Transaction {
  constructor(page) { begun++; this.page = page; this.work = new Map(); this.queue = []; order.push(this); setImmediate(() => pump()); }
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
      if (!this.over && (!handled || this.committed)) { this.error = r.error; this.abort(); }
    };
    const cursor = (entries) => request((r) => {
      let i = 0;
      const step = () => this.queue.push(() => answer(r, entries()[i] ? { ...entries()[i], continue() { i++; step(); } } : null));
      step();
    });
    const rows = () => [...this.view()].sort((a, b) => a[0] < b[0] ? -1 : 1);
    const keys = (only) => () => rows().filter((row) => !only || +row[1].timestamp == +only).map((row) => ({ primaryKey: row[0], key: row[1].timestamp }));
    return {
      get: (path) => request((r) => reads(path) ? fail(r, "AbortError") : unreadable.has(path) ? fail(r, "DataError") : answer(r, this.view().get(path))),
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
const size = (entries) => [...entries.values()].reduce((sum, value) => sum + (value.contents || "").length, 0);
function pump() {
  const tx = order[0];
  if (!tx || stalled) return;
  if (tx.page.dead && !tx.committed) return tx.abort();
  if (tx.page.unheard) return setImmediate(pump);
  const next = tx.queue.shift();
  if (next) { next(); return setImmediate(pump); }
  const full = size(tx.view()) > quota;
  if (tx.work.size && full) { tx.error = failure("QuotaExceededError"); return tx.abort(); }
  tx.work.forEach((v, k) => v ? database.set(k, v) : database.delete(k));
  tx.over = true;
  order.shift();
  committed();
  // the page hears of it a moment later: it can die before that, and another page's transaction can begin
  tx.page.unheard = (tx.page.unheard || 0) + 1;
  setImmediate(() => { tx.page.unheard--; tx.tell(tx.oncomplete); });
  setImmediate(pump);
}

const channels = [], modes = [];
let late = null;            // messages that have not arrived yet, while it is a list
class Channel {
  constructor() { channels.push(this); }
  postMessage(data) {
    const send = () => channels.forEach((c) => c !== this && setImmediate(() => c.onmessage({ data })));
    if (late) late.push(send); else send();
  }
}
const FOLDER = 16895, isFolder = (n) => n && (n.mode & 61440) === 16384;
function tab(broadcast = true, game = "game", opening = null, olderNames = null) {
  const nodes = new Map([["/datafs", { mode: FOLDER, mtime: now() }]]), warnings = [], said = [];
  const need = (p) => { if (!nodes.has(p)) throw new Error("ENOENT " + p); return nodes.get(p); };
  const place = (p) => { if (!isFolder(need(p.slice(0, p.lastIndexOf("/"))))) throw new Error("ENOTDIR " + p); };
  const FS = {
    isDir: (mode) => (mode & 61440) === 16384, lstat: need,
    readdir: (p) => [".", "..", ...[...nodes.keys()].filter((k) => k.startsWith(p + "/") && !k.slice(p.length + 1).includes("/")).map((k) => k.slice(p.length + 1))],
    readFile: (p) => need(p).contents, chmod: need,
    writeFile: (p, contents) => {
      place(p);
      if (isFolder(nodes.get(p))) throw new Error("EISDIR " + p);
      if (contents.startsWith && contents.startsWith("huge")) throw new RangeError("Array buffer allocation failed");
      nodes.set(p, { mode: 33206, mtime: now(), contents });
    },
    utime: (p, a, m) => { need(p).mtime = m; },
    unlink: (p) => { need(p); nodes.delete(p); }, rename: (a, b) => { nodes.set(b, need(a)); nodes.delete(a); },
    mkdirTree: (p) => { let at = ""; p.split("/").slice(1).forEach((part) => { at += "/" + part; if (!nodes.has(at)) { if (at !== "/datafs") place(at); nodes.set(at, { mode: FOLDER, mtime: now() }); } }); },
  };
  const Module = {}, page = { hidden: false, dead: false, body: { appendChild: (e) => body.push(e) }, createElement: element }, IDBFS = { dbs: {}, getDB: (name, cb) => {
    const mine = connection;                                   // Emscripten caches it, closed or not
    if (!IDBFS.dbs[name]) connections.push(IDBFS.dbs[name] = { transaction: (stores, mode) => {
      modes.push(mode);
      if (mine !== connection) throw failure("InvalidStateError");
      return new Transaction(page);
    } });
    const answer = () => cb(null, IDBFS.dbs[name]);
    if (page.shut) page.shut.push(answer);
    else if (opening && !opening.length) opening.push(answer); else answer();
  } };
  new Function("Module", "FS", "IDBFS", "BroadcastChannel", "IDBKeyRange", "document", "console", "setInterval", "clearInterval", "window", source)(
    Module, FS, IDBFS, broadcast ? class extends Channel { constructor() { super(); this.page = page; } } : undefined, { only: (v) => v }, page, { warn: (text) => warnings.push(text), info: (text) => said.push(text), error: (text) => said.push("ERROR " + text) },
    (t) => (timers.add(t), t), (t) => timers.delete(t), { jasperengine: texts && { userDataText: texts }, get localStorage() { if (!local) throw failure("SecurityError"); return local; } });
  const api = Module.jasperengineUserData, refused = {};
  if (olderNames) {
    api.olderNames = olderNames;
    // jasper_web_older_slot: a slot's text has "@<game>" when it names one and "#<time>" when it knows when it was
    // saved, and is empty or begins with "damaged" when it is no save
    api.olderSlot = (name, text) => {
      const named = /@(\w+)/.exec(text), time = /#(\d+)/.exec(text);
      if (!/\.g\d+\.jsave$/.test(name)) return -1;
      if (named && ![game, ...olderNames].includes(named[1])) return -2;
      return !text.length || text.startsWith("damaged") ? -3 : time ? +time[1] : 0;
    };
  }
  let events = 0;
  const loaded = () => events++, refuse = (path, why) => { refused[path.slice(8)] = why; };
  // SaveGameStore: a store without an error confirms a save unless that file was refused
  const confirm = (name) => (told) => {
    const why = refused[name];
    delete refused[name];
    return told === "stored" && why ? "refused: " + why : told;
  };
  const answer = (start) => Promise.race([new Promise((r) => start((e) => r(e ? e.name : "stored"))), new Promise((r) => setTimeout(() => r("never answered"), 500))]);
  return {
    FS, warnings, said, page, refused, events: () => events, taken: () => api.olderTaken,
    open: () => answer((r) => api.restore(game, loaded, refuse, r)),
    openSlowly: (done) => api.restore(game, loaded, refuse, done),
    store: () => answer((r) => api.store(r)),
    confirmed: (name, how = "store") => answer((r) => api[how](r)).then(confirm(name)),
    ask: (tell) => api.store((e) => tell(e ? e.message : "stored")),
    // the answer, and whether the store before it failed too (nobody logs that again)
    storeTold: () => new Promise((r) => api.store((e, told) => r([e ? e.name : "stored", told]))),
    pending: () => api.pending(),
    hide: () => { page.hidden = true; return answer((r) => api.storeClosing(r)); },
    close: () => { api.storeClosing(() => {}); page.dead = true; return settle(); },
    // a tab with an older build: FS.syncfs makes the database equal to the tab's memory
    syncfs: () => { database.clear(); nodes.forEach((n, p) => p !== "/datafs" && database.set(p, { ...n, timestamp: n.mtime })); },
    write: (name, text) => { FS.mkdirTree(("/datafs/" + name).replace(/\/[^/]*$/, "")); FS.writeFile("/datafs/" + name, text); },
    remove: (...names) => names.forEach((name) => FS.unlink("/datafs/" + name)),
    files: () => Object.fromEntries([...nodes].filter(([, n]) => n.contents !== undefined).map(([k, n]) => [k.slice(8), n.contents])),
  };
}
const tick = () => new Promise(setImmediate);
// until every store and message has ended
const settle = async () => { for (let quiet = 0; quiet < 12; quiet = order.length ? 0 : quiet + 1) await tick(); };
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
// three generations of slot1, and two tabs that have loaded them
async function three() {
  const first = tab();
  await first.open();
  for (const n of [1, 2, 3]) first.write(slot(n), "good " + n);
  await first.store(); await first.close();
  const a = tab(), b = tab();
  await a.open(); await b.open();
  return [a, b];
}
const forget = () => { committed = () => {}; database.clear(); channels.length = order.length = 0; quota = Infinity; };
async function nextStart() { const next = tab(); return { start: await next.open(), files: next.files(), warnings: next.warnings }; }
async function history(seed, log) {
  // Park-Miller, warmed up: seeds next to each other differ
  let random = seed * 7919 + 1;
  const below = (n) => (random = random * 48271 % 2147483647) % n;
  below(2); below(2);
  forget(); connections.length = 0; late = null;
  const cleared = below(8) === 0, name = /^game\/saves\/(s\d)\.g(\d+)\.jsave$/;
  const generations = (files, s) => Object.keys(files).map((path) => path.match(name)).filter((m) => m && m[1] === s).map((m) => +m[2]).sort((a, b) => a - b);
  // slot -> the last save a tab was told is stored; slot -> the newest generation a tab deleted
  const latest = {}, nthOf = {}, deletedTo = {}, deleted = [];
  const wrong = [], answers = [], tabs = [];
  let time = 1767132000, digits = 0, count = 0;
  const open = async () => {
    const t = Object.assign(tab(), { digits: digits++, highest: 0, untold: [] });
    const start = await t.open();
    if (start !== "stored") wrong.push("a start: " + start);
    tabs.push(t); log.push("open " + t.digits);
  };
  const store = (t) => {
    const how = t.page.hidden ? "hide" : "store", covers = t.untold;
    t.untold = []; log.push(t.digits + " " + how);
    const answer = { t, how, came: false };
    answers.push(answer);
    t[how]().then((told) => {
      answer.came = true;
      if (told === "stored") covers.forEach((note) => note());
      else if (!t.page.dead && told !== "QuotaExceededError" && !(cleared && told !== "never answered")) wrong.push(t.digits + " " + how + ": " + told);
    });
  };
  // SaveGameStore: a number above every known one, Backups Kept 2
  const save = (t, s) => {
    const known = generations(t.files(), s), number = Math.max(time += 1 + below(3) * below(400), Math.floor(Math.max(t.highest, ...known) / 1000) + 1) * 1000 + t.digits;
    const nth = ++count;
    t.highest = number; nthOf[number] = nth;
    t.write(slot(number, s), "x".repeat(5 + below(30)));
    known.slice(0, -2).forEach((old) => t.remove(slot(old, s)));
    t.untold.push(() => { if (!latest[s] || latest[s].nth < nth) latest[s] = { nth, number }; });
    log.push(t.digits + " save " + s + " " + number);
  };
  const remove = (t, s) => {
    const known = generations(t.files(), s);
    t.highest = Math.max(t.highest, ...known);
    deletedTo[s] = Math.max(deletedTo[s] || 0, ...known);
    known.forEach((n) => t.remove(slot(n, s)));
    t.untold.push(() => known.forEach((n) => deleted.push({ t, path: slot(n, s) })));
    log.push(t.digits + " delete " + s + " " + known);
  };
  // at every moment: the slot has the last save a tab was told is stored, or a later one
  committed = () => {
    const files = stored();
    for (const [s, last] of cleared ? [] : Object.entries(latest)) {
      const newest = generations(files, s).pop();
      if (!(nthOf[newest] >= last.nth) && last.number > (deletedTo[s] || 0)) wrong.push(s + " " + last.number + " was told stored, the newest is " + newest);
    }
  };
  const leave = (t) => { tabs.splice(tabs.indexOf(t), 1); channels.splice(channels.findIndex((c) => c.page === t.page), 1); };
  const words = () => { const send = late || []; late = null; send.forEach((f) => f()); };
  await open();
  for (let step = 8 + below(25); step > 0; step--) {
    const t = tabs[below(tabs.length)], s = "s" + (1 + below(2)), what = below(25);
    wall += below(3);
    if (!t) await open();
    else if (what < 7) { save(t, s); if (below(4)) store(t); }
    else if (what < 9) { remove(t, s); if (below(3)) save(t, s); store(t); }
    else if (what < 11) { if (tabs.length < 3) await open(); }
    else if (what < 13) { t.page.hidden = true; store(t); }
    else if (what < 15) { t.page.hidden = false; store(t); }
    else if (what < 16) { log.push(t.digits + " closes"); t.close(); leave(t); }
    else if (what < 17) { log.push(t.digits + " dies"); t.page.dead = true; leave(t); }
    else if (what < 18) { log.push(late ? "words arrive" : "words wait"); if (late) words(); else late = []; }
    else if (what < 21) { quota = quota === Infinity ? size(database) + below(40) : Infinity; log.push("quota " + quota); }
    else if (what < 22 && cleared) { log.push("site data cleared"); clearSite(); }
    else for (let n = below(60); n > 0; n--) await tick();
  }
  words(); quota = Infinity;
  await settle();
  tabs.forEach((t) => { t.page.hidden = false; });
  for (const t of [...tabs, ...tabs]) { store(t); await settle(); }
  answers.forEach(({ t, how, came }) => { if (!came && !t.page.dead) wrong.push(t.digits + " " + how + " was never answered"); });
  tabs.forEach((t) => Object.keys(t.refused).forEach((path) => wrong.push(path + " was refused")));
  const files = stored();
  if (cleared) return wrong;                // what no open tab held is gone
  deleted.forEach(({ t, path }) => { if (path in files && tabs.includes(t)) wrong.push(path + " was deleted"); });
  for (const s of ["s1", "s2"]) for (const t of tabs)
    if (String(generations(t.files(), s)) !== String(generations(files, s))) wrong.push(t.digits + " has " + s + " " + generations(t.files(), s) + ", stored is " + generations(files, s));
  return wrong;
}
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
  // the storage answers after 60 s: the page waits and has the save
  async slow_restore(broadcast) {
    await pair(broadcast);
    const slow = tab(broadcast), seen = [];
    let told = "waits";
    stalled = true;
    const opened = new Promise((r) => slow.openSlowly((error) => { told = error; r(); }));
    for (const ms of [2000, 2000, 56000]) { await pass(ms); seen.push(shown()); }
    const early = told;
    stalled = false; pump();
    await opened;
    const after = shown();
    // with the texts of the page
    texts = { loading: "Laden", choice: "Oder", play: "Los" }; stalled = true;
    tab(broadcast).openSlowly(() => {});
    await pass(11000);
    return { seen, early, told, files: slow.files(), after, own: shown() };
  },
  // the player gives up, plays and saves; then the storage answers after all, in the middle of the
  // files or (`opening`) with the database itself: neither side reaches the other
  async restore_given_up(broadcast) {
    await pair(broadcast);
    const out = [];
    for (const opening of [null, []]) {
      const slow = tab(broadcast, "game", opening);
      let error;
      slow.openSlowly((e) => { error = e; });
      while (!opening && !Object.keys(slow.files()).length) await new Promise(setImmediate);
      stalled = true;
      await pass(12000);
      const choice = body[0].children[1];
      const text = choice.children[0].textContent;
      choice.children[1].onclick();
      await settle();
      const empty = slow.files();
      slow.write(slot(901), "this session"); slow.write("progress.json", "this session");
      stalled = false; if (opening) opening.forEach((answer) => answer()); pump(); await settle();
      const told = [await slow.store(), await slow.hide()];
      await settle();
      out.push({ text, error: error && error.message, empty, files: slow.files(), told, next: await nextStart(), after: shown() });
    }
    return out;
  },
  // two games with a place of their own beside one that shares, all with the same file names
  async own_place(broadcast) {
    const [shared] = await pair(broadcast);
    const before = JSON.stringify([...database]);
    const a = tab(broadcast, "A._web"), b = tab(broadcast, "B._web");
    await a.open(); await b.open();
    const first = [a.files(), b.files()], same = now();
    const wrote = (t, text) => { for (const name of ["progress.json", "old.json", "extra.json"]) t.write(name, text); t.FS.utime("/datafs/old.json", 0, same); };
    wrote(a, "a"); a.write("A._web/saves/slot1.g1.jsave", "a1"); await a.store();
    wrote(b, "b"); b.write("bundles/new/x.bin", "b"); await b.hide(); b.page.hidden = false;
    // B has a file of this name and this very time, and keeps it
    a.remove("old.json"); await a.store(); await settle(); await b.store();
    a.remove("extra.json"); await a.hide(); a.page.hidden = false;
    // a second tab of A, and the first one sees what it stores
    const again = tab(broadcast, "A._web");
    await again.open();
    again.write("A._web/saves/slot1.g2.jsave", "a2"); again.write("progress.json", "a, later"); await again.store(); await a.store(); await settle();
    const own = [...database].filter(([key]) => key.includes("._web"));
    const orphans = own.map(([key]) => key.replace(/\/[^/]*$/, "")).filter((parent) => parent !== "/datafs" && !database.has(parent));
    const untouched = JSON.stringify([...database].filter(([key]) => !key.includes("._web"))) === before;
    // the shared game goes on: it removes and writes only what is its own, and its next start loads none of theirs
    shared.write("progress.json", "new"); await shared.store(); await shared.hide(); await settle();
    const next = tab(broadcast, "A._web");
    await next.open();
    return { first, stored: stored(), orphans, untouched, a: a.files(), b: b.files(), next: next.files(), events: [a.events(), b.events()], shared: [shared.files(), (await nextStart()).files] };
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
      b.page.hidden = how === "hide";
      const told = await b.confirmed(slot(901), how === "hide" ? "storeClosing" : "store");
      b.page.hidden = false;
      b.write(slot(905), "from b, later");
      out.push({ first, told, then: await b.confirmed(slot(905)), b: b.files(), stored: stored() });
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
  // a store fails, then the storage has room again: nothing is written and nobody asks
  async tried_again(broadcast) {
    const [a] = await pair(broadcast), out = [];
    for (const n of [902, 903]) {                 // the second time as the first
      quota = 20;
      a.write(slot(n), "x".repeat(50));
      const told = await a.storeTold(), pending = a.pending();
      quota = Infinity;
      await pass(500); await settle();
      const early = slot(n) in stored();
      await pass(1000); await settle();
      out.push({ told, pending, early, then: slot(n) in stored(), after: a.pending() });
    }
    return out;
  },
  // the storage stays full for ten minutes, and the game saves once more
  async tried_again_in_vain(broadcast) {
    const [a] = await pair(broadcast), tries = [];
    quota = 20;
    a.write(slot(902), "x".repeat(50));
    const first = await a.storeTold(), from = running;
    for (let last = begun; running < from + 600000; last = begun) { await pass(500); await settle(); if (begun > last) tries.push(...Array(begun - last).fill((running - from) / 1000)); }
    a.write("options.json", "volume");
    const second = await a.storeTold();
    quota = Infinity;
    await pass(60500); await settle();
    return { first, tries, second, then: Object.keys(stored()) };
  },
  // the first store that fails is one that nobody waits for: another tab's word began it
  async fails_unasked() {
    const [a, b] = await pair(true);
    b.write("large.json", "x".repeat(50));
    quota = 40; a.write("options.json", "volume"); await a.store(); await settle();
    return { pending: b.pending(), told: [await b.storeTold(), await b.storeTold()] };
  },
  // a store failed, then the page is hidden: `room` by then or still not, until it is shown again
  async hidden_after_a_failure(broadcast) {
    const out = [];
    for (const room of [true, false]) {
      const [a] = await pair(broadcast);
      quota = 20;
      a.write(slot(902), "x".repeat(50));
      await a.store();
      if (room) quota = Infinity;
      const told = await a.hide(), hidden = slot(902) in stored(), before = begun;
      await settle(); await pass(300000); await settle();
      const tries = begun - before;
      quota = Infinity; a.page.hidden = false;
      await pass(1000); await settle();
      out.push({ told, hidden, tries, shown: slot(902) in stored(), pending: a.pending() });
      await settle(); forget();
    }
    return out;
  },
  // a save under another tab's name in a store that fails for something else: refused once, not at each try
  async refused_in_a_store_that_fails(broadcast) {
    const [a, b] = await pair(broadcast);
    let times = 0;
    a.write(slot(901), "a"); await a.store(); await settle();
    b.write(slot(901), "b"); b.write("large.json", "x".repeat(50));
    quota = 40;
    Object.defineProperty(b.refused, slot(901), { set: () => { times++; }, configurable: true });
    const told = await b.store();
    for (let n = 0; n < 40; n++) { await pass(500); await settle(); }
    return { told, times };
  },
  // the storage is full: three saves that prune, or New Game, fail in one tab; then the other stores a small file
  async full_beside_another_tab() {
    const out = [];
    for (const newGame of [false, true]) {
      const [a, b] = await three(), told = [];
      quota = 60;
      for (const n of [1, 2, 3]) {
        a.remove(slot(n));
        if (newGame && n < 3) continue;
        a.write(slot(900 + n), "x".repeat(70));
        told.push(await a.store());
      }
      b.write("options.json", "volume");
      told.push(await b.store());
      const between = stored(), kept = b.files();
      quota = Infinity;
      // a tab with an older build stored without one of them: that word meant nothing
      database.delete("/datafs/" + slot(3)); await b.store();
      const again = stored();
      told.push(await a.store()); await settle(); await b.store(); await settle();
      out.push({ told, between, kept, again, then: Object.keys(stored()), b: Object.keys(b.files()) });
      await settle(); forget();
    }
    return out;
  },
  // while a store reads, the game saves again and prunes what that store was to write (another game made the
  // folder, so the store asks what it is first)
  async pruned_during_a_store() {
    const x = tab(true, "x"), y = tab(true, "y");
    await x.open(); await y.open();
    x.write("shared/x.json", "x"); await x.store(); await settle();
    y.write("shared/slot1.g4.jsave", "4");
    reads = () => { reads = () => {}; y.remove("shared/slot1.g4.jsave"); y.write("shared/slot1.g5.jsave", "5"); };
    return { told: await y.store(), stored: stored() };
  },
  // a tab stored a file again that an older build had dropped; then another tab's delete of it fails
  async failed_delete_of_a_file_stored_again() {
    const [a, b] = await three();
    database.delete("/datafs/" + slot(1)); b.write("options.json", "volume"); await b.store(); await settle();
    wall += 5;
    quota = 60; a.remove(slot(1)); a.write(slot(901), "x".repeat(70));
    const told = await a.store(); await settle();
    await b.store();
    return { told, stored: Object.keys(stored()) };
  },
  // the page dies at every step of a store that saves and deletes; `held`: its words arrive after the other
  // tab has stored
  async dies_in_a_store() {
    const out = [];
    for (const held of [false, true]) for (let steps = 0; steps < 20; steps++) {
      const [a, b] = await three();
      for (const n of [1, 2, 3]) a.remove(slot(n));
      a.write(slot(900), "new game");
      if (held) late = [];
      a.store();
      for (let i = 0; i < steps; i++) await tick();
      a.page.dead = true;
      if (!held) await settle();
      await b.store();
      if (held) { const words = late; late = null; words.forEach((send) => send()); }
      await settle(); await b.store(); await settle();
      out.push(Object.keys(stored()));
      await settle(); forget();
    }
    return out;
  },
  // the other tab stored the file again because the word had not arrived; the deleting tab closed or stays
  async stored_again_after_a_delete() {
    const out = [];
    for (const stays of [false, true]) {
      const [a, b] = await three(), c = tab();
      a.remove(slot(1)); late = [];
      await a.store(); await b.store(); await c.open();
      const words = late;
      if (stays) { late = null; await a.store(); } else { await a.close(); late = null; words.forEach((send) => send()); }
      await settle(); await b.store(); await settle(); await c.store(); await settle();
      out.push({ stored: Object.keys(stored()), b: Object.keys(b.files()), c: Object.keys(c.files()) });
      await settle(); forget();
    }
    return out;
  },
  // seed, count: random histories of up to three tabs that save, prune, delete, hide, close and die, with a storage
  // that is full, words that arrive late and site data that is cleared
  async random(seed, count) {
    const failed = [];
    for (let i = 0; i < count; i++) {
      const at = seed + i, log = [];
      const wrong = await history(at, log).catch((e) => [e.message]);
      if (wrong.length) failed.push("seed " + at + ": " + wrong.join("; ") + " after " + log.join(", "));
    }
    return failed;
  },
  // game x stores the file "save", game y the folder "save"
  async file_and_folder(broadcast) {
    const x = tab(broadcast, "x"), y = tab(broadcast, "y"), other = tab(broadcast, "y"), told = [];
    await x.open(); await y.open(); await other.open();
    x.write("save", "x"); y.write("save/slot1.json", "y"); y.write("other.json", "y");
    told.push(await x.store(), await y.store()); await settle();
    x.write("x.json", "x"); y.write("save/slot2.json", "y");
    told.push(await x.store(), await y.store()); await settle();
    // the other way round, a save at the place of another game's file, and a page that closes
    x.write("y", "x"); await x.store();
    y.write("y/saves/slot1.g9.jsave", "y"); y.write("later.json", "y");
    // a store that nobody waits for finds the save first
    other.write("y.json", "y"); await other.store(); await settle();
    const refused = await y.confirmed("y/saves/slot1.g9.jsave");
    y.write("late.json/a", "y"); const then = await y.store();
    x.write("late.json", "x"); await x.close();
    return { told, refused, then, warnings: y.warnings, stored: stored(), next: await nextStart() };
  },
  // A save that is not stored, `other` one of the same tab that is. It is written: after the store for the
  // other one began; in the same frame, before that store; and its writer asks only when that store has ended
  async refused_save(broadcast) {
    const out = [];
    for (const clash of ["name", "folder"]) for (const when of ["later", "same frame", "asks late"]) {
      const [a, b] = await pair(broadcast), x = tab(broadcast, "x"), other = slot(905, "slot2"), mine = clash === "name" ? slot(901) : "blocked/slot1.g9.jsave";
      await x.open();
      if (clash === "name") { a.write(mine, "a"); await a.store(); } else { x.write("blocked", "x"); await x.store(); }
      await settle();
      b.write(other, "fine");
      if (when !== "later") b.write(mine, "b");
      const first = b.confirmed(other);
      if (when === "later") b.write(mine, "b");
      if (when === "asks late") await first;
      const second = b.confirmed(mine), told = [await first, (await second).split(":")[0]];
      b.write("options.json", "volume"); told.push(await b.store());
      out.push({ told, other: stored()[other], mine: stored()[mine] === "b" });
      await settle(); forget();
    }
    return out;
  },
  // the connection is lost and the database does not open again, until much later
  async never_opens_again(broadcast) {
    const [, b] = await pair(broadcast), told = [[], []];
    b.write(slot(901), "b");
    const late = b.page.shut = [], seen = [];
    b.ask((answer) => told[0].push(answer)); b.ask((answer) => told[1].push(answer));
    for (const ms of [10000, 10000, 20000]) { await pass(ms); seen.push(JSON.stringify(told)); }
    b.page.shut = null;
    late.forEach((answer) => answer()); await settle();
    return { seen, told, stored: stored()[slot(901)], then: await b.store(), after: stored()[slot(901)] };
  },
  // the browser ends the restore after two files, and once more after one; or never lets it end
  async restore_breaks_off(broadcast) {
    await pair(broadcast);
    const out = [];
    for (const lasts of [[4, 1, 99], [4, 1, 1, 1]]) {
      const t = tab(broadcast), seen = [];
      let told = "waits";
      reads = () => {
        if (lasts[0]-- > 0) return false;
        lasts.shift();
        order[0].error = failure("AbortError");
        order[0].abort();
        return true;
      };
      t.openSlowly((error) => { told = error ? error.message : "loaded"; });
      await settle();
      seen.push(shown().map((box) => box[2]), t.files(), told);
      await pass(2500); await settle(); await pass(2500); await settle();
      if (told === "waits") body[0].children[1].children[1].onclick();
      out.push({ seen, told, files: t.files(), after: shown(), store: await t.store(), warnings: t.warnings });
      reads = () => {};
    }
    return out;
  },
  // the computer's clock is set forward or back during the restore
  async clock_set_during_the_restore(broadcast) {
    await pair(broadcast);
    const out = [];
    for (const jump of [3600000, -3600000]) {
      const t = tab(broadcast);
      stalled = true;
      t.openSlowly(() => {});
      await pass(1000); wall += jump; await pass(1000); out.push(shown());
      await pass(2000); out.push(shown().map((box) => box.length)); await pass(8000); out.push(shown().map((box) => box.length));
      stalled = false; pump(); await settle();
    }
    return out;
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
  // a game whose earlier builds had the names "Old" and "Older": one start after the other, each with what it said
  async older_name(entries, { full = 0, ends = 0, unread = "", never = [], starts = [1, 1, 1], bare = [], storage = true, once = false } = {}) {
    Object.entries(entries).forEach(([name, text]) => put(name, text));
    bare.forEach((name) => database.set("/datafs/" + name, { timestamp: now(), mode: 33206 }));
    if (unread) unreadable.add("/datafs/" + unread);
    never.forEach((name) => unreadable.add("/datafs/" + name));
    if (!storage) local = null;
    const before = stored(), out = [];
    const next = async () => {
      const t = tab(true, "game", null, ["Old", "Older"]);
      let told = "never";
      await settle();
      modes.length = 0;
      t.openSlowly((error) => { told = error ? error.message : "loaded"; });
      await settle(); await pass(2500); await settle();
      out.push({ told, files: t.files(), said: t.said, modes: modes.join(), taken: t.taken(), notes: local && [...local], marker: String(t.files()["game/.jasperengine-saves"] && new TextDecoder().decode(t.files()["game/.jasperengine-saves"])), stored: stored(), kept: Object.entries(before).every(([path, text]) => stored()[path] === text) });
      return t;
    };
    if (full) quota = size(database) + full;
    reads = () => ends > 0 && (ends--, order[0].error = failure("AbortError"), order[0].abort(), true);
    let t = await next();
    if (once) return out;
    if (never.length) {
      for (const start of starts.slice(1)) {
        // 1: the browser cannot read those; 0: it can, and the storage is full
        never.forEach((name) => start ? unreadable.add("/datafs/" + name) : unreadable.delete("/datafs/" + name));
        quota = start ? Infinity : size(database) + 5;
        await next();
      }
      return out;
    }
    quota = Infinity;
    unreadable.clear();
    t.write(slot(900, "played"), "p"); t.remove(slot(900, "played")); await t.store();
    // (a session that kept no save leaves no folder of its own)
    if (!Object.keys(t.files()).some((path) => path.startsWith("game/"))) t.FS.unlink("/datafs/game/saves"), await t.store();
    t = await next();
    // the player deletes every slot in the game
    t.remove(...Object.keys(t.files()).filter((path) => /^game\/saves\//.test(path)));
    await t.store();
    await next();
    return out;
  },
  // the same game while the storage has `room` for that much more: tabs and starts as `steps` say
  async older_name_full(entries, steps) {
    Object.entries(entries).forEach(([name, text]) => put(name, text));
    const before = stored(), tabs = {}, out = [];
    for (const [step, who, ...rest] of steps) {
      const t = tabs[who];
      if (step === "room") quota = who === null ? Infinity : size(database) + who;
      else if (step === "unread") { unreadable.clear(); if (who) unreadable.add("/datafs/" + who); }
      else if (step === "start") {
        const next = tabs[who] = tab(true, "game", null, ["Old", "Older"]);
        let told = "never";
        next.openSlowly((error) => { told = error ? error.message : "loaded"; });
        await settle(); await pass(2500); await settle();
        if (told !== "loaded") throw new Error("start: " + told);
      } else if (step === "save") { try { t.write(...rest); } catch (e) { out.push(e.message); } }
      else if (step === "delete") t.remove(...Object.keys(t.files()).filter((path) => path.startsWith("game/saves/" + rest[0] + ".g")));
      else if (step === "store") { out.push(await t.store()); await settle(); }
      else if (step === "hide") { out.push(await t.hide()); await settle(); t.page.hidden = false; }
      else if (step === "close") { await t.close(); channels.splice(channels.findIndex((c) => c.page === t.page), 1); }
      else if (step === "put") put(who, rest[0]);
      else if (step === "wait") { await pass(who); await settle(); }
      else if (step === "look") out.push({ files: t.files(), said: t.said, warnings: t.warnings, events: t.events(), refused: t.refused });
      else if (step === "stored") out.push(Object.fromEntries([...database].filter(([, v]) => v.contents !== undefined).map(([k, v]) => [k.slice(8), typeof v.contents === "string" ? v.contents : new TextDecoder().decode(v.contents)])));
    }
    return { out, kept: Object.entries(before).every(([path, text]) => stored()[path] === text) };
  },
  async older_name_two_tabs(entries) {
    Object.entries(entries).forEach(([name, text]) => put(name, text));
    const tabs = [1, 2].map(() => tab(true, "game", null, ["Old"]));
    const told = await Promise.all(tabs.map((t) => t.open()));
    return { told, said: tabs.map((t) => t.said), files: tabs.map((t) => t.files()), stored: stored() };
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
cases[process.argv[2]](...process.argv.slice(3).map(JSON.parse)).then((out) => process.stdout.write(JSON.stringify(out), () => process.exit(0)));
"""


def run(case, *arguments):
    node = shutil.which("node") or shutil.which("nodejs")
    if not node:
        raise AssertionError("node is not on PATH: the lint lane's runner has it (install nodejs locally)")
    out = subprocess.run([node, "-e", HARNESS, SCRIPT, case, *map(json.dumps, arguments)], capture_output=True, text=True, timeout=30)
    if out.returncode != 0 or not out.stdout:
        raise AssertionError(f"{case}: {out.stderr[-2000:] or 'no answer: a store never ended'}")
    return json.loads(out.stdout)


def settings(entries, calls, room=10**6, older="Old,Older", taken=None, game="game"):
    """The answers of the game's calls, what it said, and localStorage after them"""
    with open(SETTINGS_SOURCE, encoding="utf-8") as source:
        script = re.search(r"EM_JS\(void, jasper_settings_install, \(const char\* olderIds\), \{\n(.*?)\n\}\);", source.read(), re.S).group(1)
    out = subprocess.run([shutil.which("node") or shutil.which("nodejs") or "node", "-e", SETTINGS_HARNESS, script, *map(json.dumps, (entries, calls, room, older, taken, game))],
                         capture_output=True, text=True, timeout=30)
    if out.returncode != 0:
        raise AssertionError(out.stderr[-2000:])
    return json.loads(out.stdout)


def slot(number, name="slot1"):
    return f"game/saves/{name}.g{number}.jsave"


OLD = {"extra.json": "x", slot(1): "one", "progress.json": "old"}


MARKER = "game/.jasperengine-saves"
NOTE = "game/.jasperengine-older"
OLDER_SAVES = {"Old/saves/slot1.g1.jsave": "one", "Old/saves/slot1.g2.jsave": "two", "Old/saves/slot2.g5.jsave": "five",
               "Old/saves/theirs.g7.jsave": "seven@another", "Old/saves/notes.txt": "n", "Older/saves/old.g1.jsave": "older"}


def own(files):
    """The game's slots: {file name: text}"""
    return {path.rsplit("/", 1)[1]: text for path, text in files.items() if path.startswith("game/saves/")}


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

    def test_a_slow_restore_is_waited_for(self):
        for out in self.each("slow_restore"):
            wait = "Loading your saved games..."
            self.assertEqual(out["seen"][:2], [[], [[wait]]])
            self.assertEqual([len(out["seen"][2]), out["seen"][2][0][0], out["seen"][2][0][2]], [1, wait, "Play without saving"])
            self.assertEqual((out["early"], out["told"], out["after"]), ("waits", None, []))
            self.assertEqual(out["own"], [["Laden", "Oder", "Los"]])
            self.assertEqual(out["files"], OLD)

    def test_a_player_may_start_without_a_storage_that_never_answers(self):
        session = {slot(901): "this session", "progress.json": "this session"}
        for runs in self.each("restore_given_up"):
            for out in runs:
                self.assertIn("nothing you do in this session will be saved", out["text"])
                self.assertIn("without the stored files", out["error"])
                self.assertEqual((out["empty"], out["after"]), ({}, []))
                self.assertEqual(out["files"], session, "a late answer changed the session's files")
                self.assertEqual(out["told"], ["Error", "Error"])
                self.assertEqual(out["next"]["files"], OLD, "the session reached the stored files")

    def test_a_game_with_a_place_of_its_own_neither_sees_nor_changes_the_others(self):
        for out in self.each("own_place"):
            self.assertEqual(out["first"], [{}, {}])
            slots = {"A._web/saves/slot1.g1.jsave": "a1", "A._web/saves/slot1.g2.jsave": "a2"}
            b = {"bundles/new/x.bin": "b", "extra.json": "b", "old.json": "b", "progress.json": "b"}
            shared = {**OLD, "progress.json": "new"}
            self.assertEqual(out["stored"], {**shared, **slots, "A._web/files/progress.json": "a, later",
                                             **{"B._web/files/" + path: text for path, text in b.items()}})
            self.assertEqual((out["a"], out["b"], out["next"]), ({**slots, "progress.json": "a, later"}, b, {**slots, "progress.json": "a, later"}))
            self.assertEqual(out["shared"], [shared, shared])
            self.assertEqual(out["orphans"], [], "an older build's page cannot load a file without its folders' entries")
            self.assertTrue(out["untouched"])
            self.assertGreater(out["events"][0], 0)
            self.assertEqual(out["events"][1], 0)

    def test_a_save_under_a_name_another_tab_used_is_not_told_stored(self):
        for out in self.each("one_name"):
            for one in out:
                self.assertEqual([one["first"], one["told"], one["then"]], ["stored", "refused: another tab stored another save under this name", "stored"])
                self.assertEqual(one["stored"], {**OLD, slot(901): "from a", slot(905): "from b, later", "progress.json": "from b"})
                self.assertEqual(one["b"], one["stored"])

    def test_a_store_that_failed_is_tried_again_without_a_write(self):
        for out in self.each("tried_again"):
            self.assertEqual(out, [{"told": ["QuotaExceededError", False], "pending": True, "early": False, "then": True, "after": False}] * 2)

    def test_a_store_that_keeps_failing_is_tried_less_and_less_and_told_once(self):
        for out in self.each("tried_again_in_vain"):
            self.assertEqual((out["first"], out["second"]), (["QuotaExceededError", False], ["QuotaExceededError", True]))
            waits = [b - a for a, b in zip([0] + out["tries"], out["tries"])]
            self.assertEqual(waits[:7], [1, 2, 4, 8, 16, 32, 60])
            self.assertEqual(set(waits[7:]), {60})
            self.assertEqual(len(waits), 14)
            self.assertLessEqual({slot(902), "options.json"}, set(out["then"]))

    def test_a_failure_nobody_waited_for_is_told_with_the_next(self):
        self.assertEqual(run("fails_unasked", True), {"pending": True, "told": [["QuotaExceededError", False], ["QuotaExceededError", True]]})

    def test_a_page_hidden_after_a_failure_tries_once_more(self):
        for room, full in self.each("hidden_after_a_failure"):
            self.assertEqual(room, {"told": "stored", "hidden": True, "tries": 0, "shown": True, "pending": False})
            self.assertEqual(full, {"told": "QuotaExceededError", "hidden": False, "tries": 0, "shown": True, "pending": False})

    def test_a_save_refused_in_a_store_that_fails_is_told_once(self):
        for out in self.each("refused_in_a_store_that_fails"):
            self.assertEqual(out, {"told": "QuotaExceededError", "times": 1})

    def test_a_full_storage_is_an_error_and_a_later_store_retries(self):
        for out in self.each("full"):
            for number, one in zip((902, 903), out):
                self.assertEqual(one["told"], "QuotaExceededError")
                self.assertEqual(one["again"], "stored")
                self.assertIn(slot(number), one["stored"])
            self.assertEqual(out[0]["then"], len(OLD))

    def test_a_store_that_failed_deletes_nothing_in_another_tab(self):
        good = {slot(number): f"good {number}" for number in (1, 2, 3)}
        saves, new_game = run("full_beside_another_tab")
        for out, failed in ((saves, 3), (new_game, 1)):
            self.assertEqual(out["told"], ["QuotaExceededError"] * failed + ["stored"] * 2)
            for files in (out["between"], out["kept"], out["again"]):
                self.assertEqual(files, {**good, "options.json": "volume"})
            self.assertEqual(sorted(out["b"]), sorted(out["then"]))
        self.assertEqual(sorted(saves["then"]), sorted([slot(901), slot(902), slot(903), "options.json"]))
        self.assertEqual(sorted(new_game["then"]), sorted([slot(903), "options.json"]))

    def test_a_delete_that_failed_leaves_a_file_another_tab_stored_again(self):
        out = run("failed_delete_of_a_file_stored_again")
        self.assertEqual(out["told"], "QuotaExceededError")
        self.assertIn(slot(1), out["stored"])

    def test_a_save_pruned_while_a_store_reads_does_not_stop_it(self):
        out = run("pruned_during_a_store")
        self.assertEqual(out, {"told": "stored", "stored": {"shared/x.json": "x", "shared/slot1.g5.jsave": "5"}})

    def test_a_page_that_dies_in_a_store_has_stored_all_of_it_or_nothing(self):
        out = run("dies_in_a_store")
        before, after = [slot(1), slot(2), slot(3)], [slot(900)]
        for files in out:
            self.assertIn(files, (before, after))
        for half in (out[:20], out[20:]):
            self.assertEqual((half[0], half[-1]), (before, after))

    def test_a_deleted_file_that_another_tab_stored_again_goes(self):
        for out in run("stored_again_after_a_delete"):
            for files in out.values():
                self.assertEqual(sorted(files), [slot(2), slot(3)])

    def test_random_histories_lose_no_save_and_return_none(self):
        self.assertEqual(run("random", 1, 2000), [])

    def test_a_file_and_a_folder_of_one_name_are_never_both_stored(self):
        for out in self.each("file_and_folder"):
            self.assertEqual(out["told"], ["stored"] * 4)
            self.assertEqual([out["refused"], out["then"]], ["refused: another tab or game of this site has a file data://y", "stored"])
            self.assertEqual(out["stored"], {"save": "x", "x.json": "x", "other.json": "y", "y": "x", "later.json": "y", "late.json/a": "y", "y.json": "y"})
            self.assertEqual(out["next"]["start"], "stored")
            self.assertEqual(out["next"]["files"], out["stored"])
            self.assertEqual(sum("save/slot1.json is not stored" in text for text in out["warnings"]), 1)

    def test_a_save_that_is_not_stored_is_told_to_its_own_writer(self):
        for out in self.each("refused_save"):
            self.assertEqual(out, [{"told": ["stored", "refused", "stored"], "other": "fine", "mine": False}] * 6)

    def test_a_restore_that_breaks_off_starts_no_game_with_half_the_files(self):
        for healed, never in self.each("restore_breaks_off"):
            for out in (healed, never):
                self.assertEqual(out["seen"], [["Play without saving"], {}, "waits"])
                self.assertEqual([text.split(" (")[0] for text in out["warnings"]], ["The saved files are not loaded yet"])
                self.assertEqual(out["after"], [])
            self.assertEqual((healed["told"], healed["files"], healed["store"]), ("loaded", OLD, "stored"))
            self.assertEqual((never["told"], never["files"]), ("the player chose to play without the stored files", {}))
            self.assertNotEqual(never["store"], "stored")

    def test_a_database_that_does_not_open_again_is_told(self):
        for out in self.each("never_opens_again"):
            error = "the browser's storage does not open"
            self.assertEqual(out["seen"], ["[[],[]]", json.dumps([[error], []], separators=(",", ":")), json.dumps([[error], [error]], separators=(",", ":"))])
            self.assertEqual((out["told"], out["then"], out["after"]), ([[error], [error]], "stored", "b"))

    def test_the_wait_does_not_follow_the_computers_clock(self):
        for out in self.each("clock_set_during_the_restore"):
            self.assertEqual(out, [[], [1], [3]] * 2)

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

    def test_the_slots_of_an_older_name_are_copied_once(self):
        first, second, third = run("older_name", OLDER_SAVES)
        slots = {"slot1.g1.jsave": "one", "slot1.g2.jsave": "two", "slot2.g5.jsave": "five"}
        self.assertEqual(own(first["files"]), slots)
        self.assertEqual(first["said"], ['Saves: 1 slot files of "Old" name another game: left alone',
                                         'Saves: copied 2 slots of "Old", an older name of this game, to "game"; left alone, with no newer save: "Older"'])
        self.assertEqual((own(second["files"]), second["said"]), (slots, []))
        # the player deleted them all: none comes back
        self.assertEqual((own(third["files"]), third["said"]), ({}, []))
        self.assertTrue(first["kept"] and second["kept"] and third["kept"], "the older ones are only read")
        self.assertIn(MARKER, first["stored"])
        self.assertEqual(own(run("older_name", {"Older/saves/old.g1.jsave": "older"})[0]["files"]), {"old.g1.jsave": "older"})
        # the marker is there: every later start only reads
        self.assertEqual((first["modes"], second["modes"], third["modes"]), ("readonly,readwrite,readonly", "readonly,readonly", "readonly,readonly"))
        # a slot names its game since builds store the name: this one's, or an older one of it
        for named, files in (("x@game", 1), ("x@Old", 1), ("x@Older", 1), ("x@another", 0)):
            self.assertEqual(len(own(run("older_name", {"Old/saves/s.g1.jsave": named})[0]["files"])), files, named)

    def test_of_two_older_names_the_one_saved_under_last_is_copied(self):
        for old, older, wins in (("a#100", "b#200", "Older"), ("a#200", "b#100", "Old"), ("a", "b#1", "Older"), ("a#5", "b#5", "Old"), ("a", "b", "Old"),
                                 ("damaged", "b#1", "Older"), ("a#100", "damaged#900", "Old"), ("a#100", "b#900@another", "Old")):
            # each name has a slot of its own too: slots of two names never come together
            first = run("older_name", {"Old/saves/s.g1.jsave": old, "Old/saves/old.g1.jsave": "first", "Older/saves/s.g2.jsave": older, "Older/saves/older.g1.jsave": "last@Older"})[0]
            text, other = {"Old": ({"s.g1.jsave": old, "old.g1.jsave": "first"}, "Older"), "Older": ({"s.g2.jsave": older, "older.g1.jsave": "last@Older"}, "Old")}[wins]
            self.assertEqual((own(first["files"]), first["kept"]), (text, True), (old, older))
            self.assertIn(f'copied 2 slots of "{wins}", an older name of this game, to "game"; left alone, with no newer save: "{other}"', first["said"][-1])
            self.assertEqual(first["taken"], wins)
            self.assertIn(f"from: {wins}", first["marker"])
        only_damaged = {"Old/saves/s.g1.jsave": "damaged", "Older/saves/s.g2.jsave": "b"}
        self.assertEqual(own(run("older_name", only_damaged)[0]["files"]), {"s.g2.jsave": "b"})

    def test_the_games_own_slots_win(self):
        mine = {**OLDER_SAVES, "game/saves/slot1.g9.jsave": "mine"}
        for out in run("older_name", mine)[:2]:
            self.assertEqual((own(out["files"]), out["said"], out["kept"]), ({"slot1.g9.jsave": "mine"}, [], True))

    def test_older_slots_that_cannot_be_copied_stay_and_the_next_start_tries_again(self):
        for options, why in (({"full": 5}, "QuotaExceededError"), ({"unread": "Old/saves/slot1.g2.jsave"}, 'cannot read slot1.g2.jsave of "Old"'), ({"ends": 2}, "AbortError")):
            first, second, _ = run("older_name", OLDER_SAVES, options)
            # with a full storage the game shows them all the same
            self.assertEqual((first["told"], len(own(first["files"])), first["kept"]), ("loaded", 3 if "full" in options else 0, True), why)
            self.assertNotIn(MARKER, first["stored"], why)
            self.assertEqual(first["taken"], "Old" if "full" in options else False, why)
            self.assertEqual(first["said"][-1], f"ERROR Saves: cannot copy the older saves of this game ({why}). They stay where they are; {'the game shows them from there, and ' if 'full' in options else ''}the next start tries again")
            self.assertEqual(len(own(second["files"])), 3, why)
        # the browser ended it once: the same start tries again
        self.assertEqual(len(own(run("older_name", OLDER_SAVES, {"ends": 1})[0]["files"])), 3)
        clash = run("older_name", {**OLDER_SAVES, "game": "a file"}, {"once": True})[0]
        self.assertEqual((clash["kept"], own(clash["stored"])), (True, {}))

    FULL = {f"Old/saves/{name}.jsave": name + "@Old" + "." * 1000 for name in ("slot1.g1", "slot1.g2", "slot2.g5", "slot3.g6")}

    def slots(self, files):
        """{"slot1": [1, 2]}: the generations of this game's slots"""
        slots = {}
        for name in sorted(own(files)):
            slots.setdefault(name.split(".g")[0], []).append(int(re.search(r"\.g(\d+)", name).group(1)))
        return slots

    def older_full(self, *steps, entries=None):
        got = run("older_name_full", entries or self.FULL, steps)
        self.assertTrue(got["kept"], "the older ones are only read")
        return got["out"]

    def test_a_save_made_while_the_older_slots_cannot_be_copied_does_not_hide_them(self):
        """Renamed, and the storage has room for a save but not for the copy: the game has the older slots at every start,
        and what the player does to them stays done, until a start can copy the rest"""
        for how in ("store", "hide"):
            told, first, full, again, done, after, last = self.older_full(
                ["room", 600], ["start", "a"], ["save", "a", slot(900), "new"], ["delete", "a", "slot2"], [how, "a"], ["stored"], ["close", "a"],
                ["start", "b"], ["look", "b"], ["close", "b"], ["start", "b"], ["look", "b"], ["close", "b"],
                ["room", None], ["start", "c"], ["look", "c"], ["stored"], ["close", "c"], ["start", "d"], ["look", "d"])
            self.assertEqual((told, self.slots(first)), ("stored", {"slot1": [900]}), "the save, and not half of a copy")
            self.assertEqual([self.slots(look["files"]) for look in (full, again, done, last)], [{"slot1": [900], "slot3": [6]}] * 4, how)
            self.assertIn("(QuotaExceededError). They stay where they are; the game shows them from there, and the next start tries again", full["said"][-1])
            self.assertEqual(done["said"], ['Saves: not copied, because "game" has a newer save in the slot; they stay stored under "Old": slot1',
                                            'Saves: copied 1 slot of "Old", an older name of this game, to "game"'])
            self.assertEqual((self.slots(after), NOTE in first, NOTE in after, "from: Old" in after[MARKER], last["said"]), ({"slot1": [900], "slot3": [6]}, True, False, True, []))
            self.assertFalse([name for look in (full, again, done, last) for name in look["files"] if name == NOTE])

    def test_older_slots_deleted_while_the_storage_is_full_stay_deleted(self):
        everything = self.older_full(["room", 600], ["start", "a"], *(["delete", "a", f"slot{n}"] for n in (1, 2, 3)), ["store", "a"], ["close", "a"],
                                     ["start", "b"], ["look", "b"], ["close", "b"], ["room", None], ["start", "c"], ["look", "c"], ["close", "c"], ["start", "d"], ["look", "d"])
        self.assertEqual([self.slots(look["files"]) for look in everything[1:]], [{}, {}, {}])

    def test_a_first_save_goes_in_beside_a_note_that_is_stored_already(self):
        """An older file could not be read, so no older slot is shown, and the game stored a file of its own but no save:
        the note is there and saves/ is not. Then the first save, and the page closes at once"""
        unread = ["unread", "Old/saves/slot1.g2.jsave"]
        for between in ([], [["close", "a"], ["start", "a"]]):
            told, before, left, files = self.older_full(unread, ["start", "a"], ["save", "a", "game/options.json", "o"], ["store", "a"], ["stored"], *between,
                                                        ["save", "a", slot(900, "mine"), "new"], ["close", "a"], ["stored"], ["unread", ""], ["start", "b"], ["look", "b"])
            self.assertEqual((told, NOTE in before, self.slots(before)), ("stored", True, {}))
            self.assertEqual((self.slots(left), NOTE in left), ({"mine": [900]}, True))
            self.assertEqual(self.slots(files["files"]), {"mine": [900], "slot1": [1, 2], "slot2": [5], "slot3": [6]})

    def test_another_games_file_with_this_games_name_is_never_replaced(self):
        """The first save of a page that closes makes this game's folders: not over a file, loaded or not"""
        entries = {**self.FULL, "game": "another game's file"}
        for unread, told in (("", 1), ("game", 0)):
            out = self.older_full(["unread", unread], ["start", "a"], ["save", "a", slot(900), "new"], ["close", "a"], ["stored"], entries=entries)
            self.assertEqual(len(out) - 1, told, "a file in memory lets the game make no folder of its name")
            self.assertEqual((out[-1]["game"], self.slots(out[-1]), NOTE in out[-1]), ("another game's file", {}, False))
        # another game stores it while this one runs
        out = self.older_full(["room", 600], ["start", "a"], ["put", "game", "another game's file"], ["save", "a", slot(900), "new"], ["close", "a"], ["stored"])
        self.assertEqual((out[-1]["game"], self.slots(out[-1]), NOTE in out[-1]), ("another game's file", {}, False))

    def test_a_damaged_older_slot_is_not_shown_while_the_storage_is_full(self):
        """The game sets a damaged slot aside under another name: a store would need space for it beside the player's save"""
        full, done = self.older_full(["room", 600], ["start", "a"], ["look", "a"], ["close", "a"], ["room", None], ["start", "b"], ["look", "b"],
                                     entries={**self.FULL, "Old/saves/bad.g9.jsave": "damaged" + "." * 1000})
        self.assertEqual((self.slots(full["files"]), self.slots(done["files"])), ({"slot1": [1, 2], "slot2": [5], "slot3": [6]}, {"bad": [9], "slot1": [1, 2], "slot2": [5], "slot3": [6]}))

    def test_a_save_deleted_while_the_storage_is_full_does_not_bring_the_older_one_back(self):
        # "new" took the place of the older slot1; a later session, that never saw the older one, deletes it
        _, _, done = self.older_full(["room", 600], ["start", "a"], ["save", "a", slot(900), "new"], ["store", "a"], ["close", "a"],
                                     ["start", "b"], ["delete", "b", "slot1"], ["store", "b"], ["close", "b"], ["room", None], ["start", "c"], ["look", "c"])
        self.assertEqual(self.slots(done["files"]), {"slot2": [5], "slot3": [6]})

    def test_a_game_with_saves_of_its_own_gets_no_older_ones_when_the_marker_has_no_room(self):
        entries = {**self.FULL, slot(7, "mine"): "mine"}
        full, told, done = self.older_full(["room", 5], ["start", "a"], ["look", "a"], ["room", None], ["save", "a", slot(900, "mine"), "new"], ["store", "a"], ["close", "a"],
                                           ["start", "b"], ["look", "b"], entries=entries)
        self.assertEqual((self.slots(full["files"]), told, self.slots(done["files"])), ({"mine": [7]}, "stored", {"mine": [7, 900]}))
        self.assertEqual((full["said"], done["said"]), ([], []))

    def test_a_save_without_any_room_is_stored_later_with_the_note(self):
        told, nothing, then, done = self.older_full(["room", 5], ["start", "a"], ["save", "a", slot(900), "x" * 50], ["store", "a"], ["stored"], ["room", 600], ["wait", 3000], ["stored"],
                                                    ["close", "a"], ["room", None], ["start", "b"], ["look", "b"])
        self.assertEqual((told, self.slots(nothing), NOTE in nothing), ("QuotaExceededError", {}, False))
        self.assertEqual((self.slots(then), NOTE in then), ({"slot1": [900]}, True))
        self.assertEqual(self.slots(done["files"]), {"slot1": [900], "slot2": [5], "slot3": [6]})
        # a page that closes at once after its first save keeps it, with the note, beside what it deleted
        left, full, files = self.older_full(["room", 600], ["start", "a"], ["save", "a", slot(900), "new"], ["delete", "a", "slot2"], ["close", "a"], ["stored"],
                                            ["start", "b"], ["look", "b"], ["close", "b"], ["room", None], ["start", "c"], ["look", "c"])
        self.assertEqual((self.slots(left), NOTE in left), ({"slot1": [900]}, True))
        self.assertEqual([self.slots(look["files"]) for look in (full, files)], [{"slot1": [900], "slot3": [6]}] * 2)
        # a page that closes after a store failed leaves no save without the note, however little room there is
        for room in (5, 60, 100, 150, 200, 300):
            told, left, files = self.older_full(["room", 5], ["start", "a"], ["save", "a", slot(900), "x" * 50], ["store", "a"], ["room", room], ["save", "a", slot(901), "x"], ["close", "a"],
                                                ["stored"], ["room", None], ["start", "b"], ["look", "b"])
            self.assertEqual((told, NOTE in left), ("QuotaExceededError", bool(self.slots(left))), room)
            self.assertEqual({name: numbers for name, numbers in self.slots(files["files"]).items() if name != "slot1"}, {"slot2": [5], "slot3": [6]}, room)

    def test_tabs_that_could_not_copy_the_older_slots_agree(self):
        """Both show the older slots from memory: what one deletes is gone in the other, and a later start that copies them
        makes them files like any other in both"""
        _, _, b, stored, _, a, c, _, _, end, last = self.older_full(
            ["room", 900], ["start", "a"], ["start", "b"], ["save", "a", slot(900), "new"], ["delete", "a", "slot2"], ["store", "a"],
            ["delete", "b", "slot1"], ["save", "b", slot(901), "b"], ["store", "b"], ["look", "b"], ["stored"],
            ["room", None], ["start", "c"], ["store", "a"], ["look", "a"], ["look", "c"],
            ["delete", "a", "slot3"], ["store", "a"], ["store", "b"], ["stored"], ["start", "d"], ["look", "d"])
        self.assertEqual((self.slots(b["files"]), self.slots(stored)), ({"slot1": [901], "slot3": [6]}, {"slot1": [901]}))
        self.assertEqual((a["refused"], a["warnings"], b["refused"]), ({}, [], {}))
        self.assertEqual([self.slots(look["files"]) for look in (a, c)], [{"slot1": [901], "slot3": [6]}] * 2)
        self.assertEqual((self.slots(end), NOTE in end, self.slots(last["files"])), ({"slot1": [901]}, False, {"slot1": [901]}))

    def test_a_slot_saved_while_an_older_one_could_not_be_read_stays_and_the_other_slots_come(self):
        """The player did not see the older slots: a slot of the same name has the new save, and the console says where the older one is"""
        first, _, second, stored = self.older_full(["unread", "Old/saves/slot1.g2.jsave"], ["start", "a"], ["look", "a"], ["save", "a", slot(900), "new"], ["store", "a"], ["close", "a"],
                                                   ["unread", ""], ["start", "b"], ["look", "b"], ["stored"])
        self.assertEqual(self.slots(first["files"]), {})
        self.assertEqual(self.slots(second["files"]), {"slot1": [900], "slot2": [5], "slot3": [6]})
        self.assertIn('they stay stored under "Old": slot1', second["said"][0])
        self.assertIn("from: Old", stored[MARKER])

    def test_a_damaged_older_slot_comes_along_as_it_is(self):
        # it is damaged at every start: it neither stops the good ones nor chooses the name
        saves = {"Old/saves/slot1.g1.jsave": "one", "Old/saves/slot2.g5.jsave": "damaged#900", "Older/saves/s.g1.jsave": "older#5", "Older/saves/t.g1.jsave": "damaged"}
        first = run("older_name", saves)[0]
        self.assertEqual((own(first["files"]), first["kept"]), ({"s.g1.jsave": "older#5", "t.g1.jsave": "damaged"}, True))
        self.assertEqual(first["said"][-1], 'Saves: damaged under "Older" already, copied as they are: t.g1.jsave')
        # with nothing else there it stays where it is, without the marker: a name the developer adds later may have good ones
        only = run("older_name", {"Old/saves/s.g1.jsave": "damaged"})[0]
        self.assertEqual((own(only["files"]), only["kept"], only["taken"]), ({}, True, None))
        self.assertNotIn(MARKER, only["stored"])
        self.assertEqual(only["said"], ['Saves: every slot under "Old" is damaged, so none is copied: s.g1.jsave'])

    def test_an_older_file_the_browser_never_reads_is_left_out_at_the_third_start(self):
        key = "game/\u0001jasperengine:unread"
        # it could be the newest save: two starts copy nothing, and the count is per file
        saves = {"Old/saves/s.g1.jsave": "one#5", "Old/saves/t.g1.jsave": "lost#900", "Older/saves/u.g1.jsave": "older#9"}
        *waits, third, fourth = run("older_name", saves, {"never": ["Old/saves/t.g1.jsave"], "starts": [1, 1, 1, 1]})
        for number, start in enumerate(waits, 1):
            self.assertEqual((own(start["files"]), start["taken"], start["kept"]), ({}, False, True))
            self.assertEqual(start["notes"], [[key, json.dumps({"Old/saves/t.g1.jsave": number}, separators=(",", ":"))]])
            self.assertIn('cannot read t.g1.jsave of "Old"', start["said"][-1])
        self.assertEqual((own(third["files"]), third["taken"], third["kept"], third["notes"]), ({"u.g1.jsave": "older#9"}, "Older", True, []))
        self.assertEqual(third["said"][0], 'Saves: left out, because the browser could not read them at three starts: t.g1.jsave of "Old"')
        self.assertEqual((own(fourth["files"]), fourth["said"]), (own(third["files"]), []))
        # one start that can read it begins the count again, also when nothing could be copied then
        *_, full, again = run("older_name", saves, {"never": ["Old/saves/t.g1.jsave"], "starts": [1, 1, 0, 1]})
        self.assertIn("QuotaExceededError", full["said"][-1])
        self.assertEqual((full["notes"], own(again["files"]), MARKER in again["stored"]), ([], {}, False))
        self.assertEqual(again["notes"], waits[0]["notes"])
        # none of them can be read: no marker, so a name the developer adds later still counts
        last = run("older_name", {"Old/saves/s.g1.jsave": "one"}, {"never": ["Old/saves/s.g1.jsave"]})[-1]
        self.assertEqual((own(last["files"]), last["taken"], MARKER in last["stored"]), ({}, None, False))
        # nothing to count with: every start tries again
        for start in run("older_name", saves, {"never": ["Old/saves/t.g1.jsave"], "starts": [1, 1, 1, 1], "storage": False}):
            self.assertEqual((own(start["files"]), start["taken"]), ({}, False))

    def test_an_older_file_without_contents_that_is_no_save_is_ignored(self):
        only = run("older_name", {}, {"bare": ["Old/saves/notes.txt"], "once": True})[0]
        self.assertEqual((only["said"], MARKER in only["stored"]), ([], False))
        # a slot without contents is a damaged one
        slot = run("older_name", {}, {"bare": ["Old/saves/s.g1.jsave"], "once": True})[0]
        self.assertEqual(slot["said"], ['Saves: every slot under "Old" is damaged, so none is copied: s.g1.jsave'])

    def test_two_tabs_that_start_at_once_copy_older_slots_once(self):
        out = run("older_name_two_tabs", OLDER_SAVES)
        self.assertEqual(out["told"], ["stored", "stored"])
        self.assertEqual([len([line for line in said if "copied" in line]) for said in out["said"]], [1, 0])
        for files in (*out["files"], out["stored"]):
            self.assertEqual(len(own(files)), 3)

    def test_other_games_files_are_not_loaded(self):
        for out in self.each("other_games"):
            self.assertEqual(sorted(out["a"]), sorted([*OLD, "options.json"]))
            self.assertEqual(out["events"], 0)
            self.assertIn("bundles/big.jbundle", out["stored"])


class WebUserSettings(unittest.TestCase):
    maxDiff = None
    MARK = "\u0001jasperengine:"
    OLD = {"Old/volume": "0.5", "Old/lang": "es", f"Old/{MARK}v2": "1", "Old/gone": f"{MARK}deleted", "gone": "bare", "bare": "b", "Older/volume": "9", "Oldest/volume": "8"}

    def test_a_game_with_a_place_of_its_own_reads_no_bare_key(self):
        bare = {"volume": "9", "lang": "es"}
        calls = [["get", "volume"], ["set", "volume", "1"], ["get", "volume"], ["remove", "volume"], ["get", "volume"]]
        out = settings(bare, calls, older="", game="Box-1a2b3c4d._web")
        self.assertEqual(out["out"], [None, 1, "1", 1, None])
        self.assertEqual(out["stored"], {**bare, f"Box-1a2b3c4d._web/{self.MARK}v2": "1"})
        self.assertEqual(settings(bare, calls, older="")["out"], ["9", 1, "1", 1, None])

    def test_the_settings_of_an_older_name_are_copied_once(self):
        got = settings(self.OLD, [["get", "volume"], ["get", "lang"], ["get", "gone"], ["get", "bare"], ["set", "volume", "0.7"], ["remove", "lang"]])
        self.assertEqual(got["out"][:4], ["0.5", "es", None, "b"])
        self.assertEqual(got["said"], ['UserSettings: copied 3 settings of "Old", an older name of this game, to "game"'])
        self.assertEqual(got["stored"], {**self.OLD, "game/volume": "0.7", f"game/{self.MARK}v2": "1", f"game/{self.MARK}older": "1", "game/gone": f"{self.MARK}deleted"})
        again = settings(got["stored"], [["get", "volume"], ["get", "lang"], ["clear"]])
        self.assertEqual((again["out"][:2], again["said"]), (["0.7", None], []))
        # all deleted in the game: none comes back
        self.assertEqual(settings(again["stored"], [["get", "volume"]])["out"], [None])
        self.assertEqual(settings(self.OLD, [["get", "volume"]], older="")["out"], [None])
        # the slots came from that name: so do the settings, and from no other
        self.assertEqual(settings(self.OLD, [["get", "volume"]], taken="Older")["out"], ["9"])
        self.assertEqual(settings({"Old/volume": "0.5"}, [["get", "volume"]], taken="Older")["out"], [None])
        # the copy of the slots failed before a name was chosen: the next start brings both from one name
        waits = settings(self.OLD, [["get", "volume"]], taken=False)
        self.assertEqual((waits["out"], waits["stored"]), ([None], self.OLD))

    def test_the_games_own_settings_win(self):
        mine = {**self.OLD, "game/lang": "fr"}
        got = settings(mine, [["get", "lang"], ["get", "volume"], ["remove", "lang"]])
        self.assertEqual((got["out"][:2], got["said"]), (["fr", None], []))
        # removed one by one: none comes back
        self.assertEqual(settings(got["stored"], [["get", "lang"]])["out"], [None])
        # a start under the new name that set nothing, before the older name was written into the project
        started = settings(self.OLD, [["get", "volume"]], older="")["stored"]
        self.assertIn(f"game/{self.MARK}v2", started)
        self.assertEqual(settings(started, [["get", "volume"]])["out"], ["0.5"])

    def test_settings_that_do_not_fit_leave_nothing_behind(self):
        size = sum(len(key) + len(value) for key, value in self.OLD.items())
        got = settings(self.OLD, [["get", "volume"]], room=size + 60)
        self.assertEqual((got["out"], got["stored"]), ([None], self.OLD))
        self.assertIn('ERROR UserSettings: cannot copy the settings of "Old" to "game" (full)', got["said"][0])

    def test_a_page_that_ended_in_the_middle_is_done_again(self):
        got = settings({**self.OLD, f"game/{self.MARK}copying": "1", "game/volume": "0.5"}, [["get", "lang"]])
        self.assertEqual(got["out"], ["es"])
        self.assertNotIn(f"game/{self.MARK}copying", got["stored"])
        # the saves' count of unreadable files is no setting: not of this game, and not of an older name
        for name in ("game", "Old"):
            counted = settings({**self.OLD, f"{name}/{self.MARK}unread": "{}"}, [["get", "volume"]])
            self.assertEqual((counted["out"], f"game/{self.MARK}unread" in counted["stored"]), (["0.5"], name == "game"))
        # half a copy under an older name: the next one has the whole
        half = settings({**self.OLD, f"Old/{self.MARK}copying": "1"}, [["get", "volume"]])
        self.assertEqual(half["out"], ["9"])


if __name__ == "__main__":
    unittest.main()
