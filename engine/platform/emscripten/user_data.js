// The user data folder of a web game (/datafs) in IndexedDB, linked with --pre-js. The database is
// Emscripten's IDBFS one (same names, same entries), but a store writes what this tab changed instead
// of making the database equal to this tab's memory, so tabs of one site keep each other's files:
//  - a tab stores the files it wrote, the last one stored stays. Two saves do not have one name: on the
//    web a generation is the time of the write (nextWebGeneration, SaveGameStore.cpp). Should it happen
//    all the same, the stored one stays and the other tab is told that its save is not stored;
//  - it deletes the files it had itself and removed, only while the stored one is still the one it knows,
//    and tells the other tabs, which let go of that very file once it is no longer stored: a store that
//    failed (a full storage) deleted nothing. A file that is missing without a word (a tab with an older
//    build stored without it, the site's data was cleared) is stored again;
//  - it loads what other tabs of this game stored, before each store and when it is shown again;
//  - one readwrite transaction does all of it, and the browser runs those of a site one at a time;
//  - a store that failed is tried again without waiting for the game's next write.
// A game whose earlier builds saved under another name has those slots copied before all that (bring). While they
// cannot be copied (a full storage) it has them in memory, and a store writes a note that the copy is not done
// instead of them: whatever this game stores meanwhile, the next start still finishes the copy.
// A game whose name ends in ._web (a project made since there are such names) has a place of its own: what its paths
// call /datafs/x is the entry /datafs/<name>/files/x, and it loads and deletes nothing of other games. Those that
// share /datafs leave such folders alone by that ending. Older builds of them load every entry of the site, and fail
// on one whose parent folders are not stored.
(function () {
  var M = typeof Module != "undefined" ? Module : {}, ROOT = "/datafs", FILES = "FILE_DATA";
  var known = {};            // file -> time of the stored one as this tab last loaded or stored it
  var folders = {};          // folder -> time of its stored entry
  var sending = {};          // file -> time of the one that a transaction of this tab is storing
  var gone = {};             // file -> { time, at }: the one another tab said it deletes, and when it said so
  var back = {};             // file -> when this tab stored it again because it was missing
  var mine = {};             // file -> time of the one this tab deleted
  var news = {};             // files a tab of this game stored meanwhile
  var unusable = {};         // file -> time of the one that could not be loaded or stored: said once
  var unsaved = null;        // why this session stores nothing: the stored files were not loaded, so its own may not replace them
  var running = null, waiting = [], channel = null, game = "", onLoaded = null, onRefused = null;
  var home = "", own = false;  // this game's folder in ROOT, and whether its other files are in there too
  // stores that failed since the last one that did not, whether somebody waited for one of them; the next try's timer
  var failures = 0, failureTold = false, retrying = null;
  // The copy of the older name's slots is not done: { files: path -> time of each slot file that is only in memory and
  // under the older name, without: {"<older name>/saves/<file>": true} what the player removed of them, written: the
  // text of the stored note }. The note is the entry UNDONE in this game's folder; it is never in memory
  var undone = null, UNDONE = "/.jasperengine-older", DONE = "/.jasperengine-saves";

  // a path in memory <-> the key of its entry; null for one that is no business of this game
  function keyOf(path) { return !own || path === home || path.indexOf(home + "/") === 0 ? path : home + "/files" + path.slice(ROOT.length); }
  function pathOf(key) {
    if (!own) return /^\/datafs\/[^\/]*\._web(\/|$)/.test(key) ? null : key;
    if ((key + "/").indexOf(home + "/files/") === 0) return ROOT + key.slice(home.length + 6);
    return (key + "/").indexOf(home + "/") === 0 ? key : null;
  }
  // the time of a file in memory, 0 for a folder
  function modified(path) {
    try { var stat = FS.lstat(path); return FS.isDir(stat.mode) ? 0 : stat.mtime.getTime(); } catch (e) { return undefined; }
  }
  // path -> modified(path) of everything in memory (ROOT itself has an entry in a place of its own)
  function scan() {
    var out = {}, open = [ROOT];
    if (own) out[ROOT] = 0;
    while (open.length) {
      var folder = open.pop();
      FS.readdir(folder).forEach(function (name) {
        if (name == "." || name == "..") return;
        var path = folder + "/" + name;
        out[path] = modified(path);
        if (out[path] === 0) open.push(path);
      });
    }
    return out;
  }
  function entry(path) {
    var stat = FS.lstat(path), value = { timestamp: stat.mtime, mode: stat.mode };
    if (!FS.isDir(stat.mode)) value.contents = FS.readFile(path);
    return value;
  }
  function load(path, value) {
    if (FS.isDir(value.mode)) {
      FS.mkdirTree(path);
      folders[path] = value.timestamp.getTime();
    } else {
      FS.mkdirTree(path.slice(0, path.lastIndexOf("/")));
      FS.writeFile(path, value.contents);
      FS.utime(path, value.timestamp, value.timestamp);
      known[path] = modified(path);
    }
    FS.chmod(path, value.mode);
  }
  // the folders a path is in, the data folder itself not
  function parents(path) {
    var out = [];
    for (var end = path.lastIndexOf("/"); end > ROOT.length; end = path.lastIndexOf("/", end - 1)) out.push(path.slice(0, end));
    return out;
  }
  function textOf(value) { return value && value.contents ? new TextDecoder().decode(value.contents) : ""; }
  // the older name whose slots were copied, by the marker beside saves/
  function copiedFrom(marker) { return (textOf(marker).match(/^from: (.+)$/m) || [])[1]; }
  function addWithout(without, note) {
    textOf(note).replace(/^without: (.+)$/mg, function (line, file) { without[file] = true; });
  }
  function isHidden() { return typeof document != "undefined" && document.hidden; }
  function isSave(path) { return /\.jsave$/.test(path); }
  function warn(path, time, what) {
    if (unusable[path] === time) return;
    unusable[path] = time;
    console.warn("data:/" + path.slice(ROOT.length) + " " + what);
  }
  // what this game can need of the files another tab stored: not another game's, nor what it can download or make again
  function wanted(path) {
    if (path.slice(-UNDONE.length) === UNDONE) return false;
    return path.indexOf(home + "/") === 0 || ((own || news[path]) && !/^\/datafs\/(bundles|\.cache)\//.test(path));
  }

  function isUndone(path, time) { return !!undone && undone.files[path] === time; }
  function olderFile(path) { return undone.from + path.slice(home.length); }
  function noteRemoved(here) {
    Object.keys(undone.files).forEach(function (path) { if (here[path] !== undone.files[path]) undone.without[olderFile(path)] = true; });
  }
  function noteEntry(text) { return { timestamp: new Date(), mode: 33206, contents: new TextEncoder().encode(text) }; }
  function undoneNote() {
    return "saves of an older name of this game are not copied to saves/ yet: the next start does it\n" +
      Object.keys(undone.without).sort().map(function (file) { return "without: " + file + "\n"; }).join("");
  }

  function store(job) {
    job.reading = true;
    // A database that does not open for 30 s fails the store: whoever waits hears of it, and the next store
    // asks again. Counted second by second, as the clock goes on while the browser freezes the page
    var seconds = 0, opening = setInterval(function () {
      if (++seconds < 30) return;
      clearInterval(opening);
      finish(job, new Error("the browser's storage does not open"));
    }, 1000);
    IDBFS.getDB(ROOT, function (error, db) {
      clearInterval(opening);
      if (running !== job) return;
      if (error) return finish(job, error);
      var tx, files, here, stored = {}, written = {}, again = {}, removed = [], dropped = [], loaded = [];
      try {
        tx = job.tx = db.transaction([FILES], "readwrite");
      } catch (e) {
        // the browser closed the connection (the site's data was cleared): once more with a new one
        if (job.reopened || !IDBFS.dbs[ROOT]) return finish(job, e);
        job.reopened = true;
        delete IDBFS.dbs[ROOT];
        return store(job);
      }
      files = tx.objectStore(FILES);
      // Chrome can close the connection without a word to a transaction that had just begun: it starts again
      db.onclose = function () {
        if (IDBFS.dbs[ROOT] === db) delete IDBFS.dbs[ROOT];
        if (running && running.db === db) store(running);
      };
      job.db = db;
      // a request that fails (a full quota) aborts the whole store: nothing counts as stored
      tx.onabort = function () {
        if (job.tx !== tx) return;
        Object.keys(written).forEach(function (path) {
          delete sending[path];
          // (a closing page puts saves into stored folders only: this one is not, nor is the note that goes with it)
          if (undone && here[path] === 0) delete folders[path];
        });
        if (!job.again) return finish(job, job.failure || tx.error || new Error("the store was aborted"));
        job.again = false;
        store(job);
      };
      tx.oncomplete = function () {
        if (job.tx !== tx) return;
        var failure = null;
        try { settle(); } catch (e) { failure = e; }
        finish(job, failure);
      };
      function attempt(step) {
        try { step(); } catch (e) {
          job.failure = e;
          tx.abort();
        }
      }
      files.index("timestamp").openKeyCursor().onsuccess = function (event) {
        var cursor = event.target.result;
        if (!cursor) return attempt(undone ? compareUndone : compare);
        var path = pathOf(cursor.primaryKey);
        if (path !== null) stored[path] = cursor.key.getTime();
        cursor.continue();
      };

      // What other tabs did to the older name's slots this tab has in memory only. Once one of them (or a later
      // start) finished the copy, they are files like any other: the stored ones are this tab's, the rest is gone
      function compareUndone() {
        read(home + DONE, function (marker) {
          read(home + UNDONE, function (note) {
            attempt(function () {
              var copied = job.copied = !!copiedFrom(marker), now = scan();
              undone.written = textOf(note);
              job.note = "";
              addWithout(undone.without, note);
              Object.keys(undone.files).forEach(function (path) {
                var time = undone.files[path];
                if (copied && stored[path] === time) {
                  known[path] = time;
                  delete undone.files[path];
                } else if (now[path] === time && (copied || undone.without[olderFile(path)])) dropped.push(path);
              });
              noteRemoved(now);
              compare();
            });
          });
        });
      }
      // this tab's removals and what to load; then the kind of each stored entry a file of this tab would go
      // under or replace, where this tab does not know it
      function compare() {
        here = scan();
        Object.keys(known).forEach(function (path) {
          var same = stored[path] === known[path], told = isGone(path) && here[path] === known[path];
          if (told && same) {
            // the other tab's store is over, as this one runs. Either this tab stored the file again after
            // that delete, or the delete failed and its word means nothing
            if (back[path] >= gone[path].at) remove(path, known[path]);
            else delete gone[path];
          }
          if (told && !(path in stored)) dropped.push(path);
          if (!here[path] && same) remove(path, known[path]);
        });
        // another tab that had not heard of the delete stored the file again
        Object.keys(mine).forEach(function (path) { if (!here[path] && stored[path] === mine[path]) remove(path, mine[path]); });
        Object.keys(folders).sort().reverse().forEach(function (path) {
          if (here[path] !== 0 && path in stored && !hasFiles(path)) remove(path);
        });
        if (!isHidden()) Object.keys(stored).forEach(function (path) {
          var time = stored[path], changed = here[path] && here[path] !== known[path];
          if (changed || time === known[path] || time === folders[path] || time === unusable[path] || !wanted(path)) return;
          read(path, function (value) { loaded.push({ path: path, value: value }); });
        });
        var puts = Object.keys(here).filter(function (path) {
          if (here[path] === 0) return !(path in stored);
          if (isUndone(path, here[path])) return false;
          if (isSave(path) && here[path] !== known[path] && path in stored) {
            if (unusable[path] !== here[path]) onRefused(path, "another tab stored another save under this name");
            unusable[path] = here[path];
            read(path, function (value) { loaded.push({ path: path, value: value }); });
            return false;
          }
          if (here[path] === stored[path]) known[path] = here[path];
          return here[path] !== known[path] || (!(path in stored) && !isGone(path));
        }).sort();
        var looked = {}, open = 1;
        function answered() { if (--open === 0) attempt(function () { write(puts); }); }
        puts.forEach(function (path) {
          parents(path).concat(path).forEach(function (at) {
            if (!(at in stored) || looked[at] || stored[at] === known[at] || stored[at] === folders[at]) return;
            looked[at] = true;
            open++;
            read(at, function (value) {
              if (value && FS.isDir(value.mode)) folders[at] = stored[at];
              answered();
            });
          });
        });
        answered();
      }
      // the entry, or null when the browser cannot read it, which must not end the store
      function read(path, done) {
        var request = files.get(keyOf(path));
        request.onsuccess = function () { done(request.result); };
        request.onerror = function (event) {
          event.preventDefault();
          event.stopPropagation();
          done(null);
        };
      }
      function hasFiles(folder) {
        return Object.keys(stored).some(function (path) { return path.indexOf(folder + "/") === 0; });
      }
      function isGone(path) { return !!gone[path] && gone[path].time === known[path]; }
      function isStoredFolder(path) { return path in stored && folders[path] === stored[path]; }
      // The word goes out before the transaction ends: a page that dies after it leaves no tab that would
      // store the file again
      function remove(path, time) {
        files.delete(keyOf(path));
        delete stored[path];
        removed.push(path);
        if (channel && time) channel.postMessage({ gone: keyOf(path), time: time, at: Date.now() });
      }
      function write(puts) {
        // the game removed one of them since (a newer save pruned it): the store looks again
        if (puts.some(function (path) { return modified(path) === undefined; })) {
          job.again = true;
          return tx.abort();
        }
        puts.forEach(function (path) {
          // a file and a folder of one name would stop Emscripten's own restore, in every game of the site
          var clash = parents(path).filter(function (at) { return at in stored && !isStoredFolder(at); })[0];
          if (!clash && here[path] && (isStoredFolder(path) || hasFiles(path))) clash = path;
          if (clash) {
            var what = "another tab or game of this site has a " + (clash === path ? "folder" : "file") + " data:/" + clash.slice(ROOT.length);
            if (isSave(path) && unusable[path] !== here[path]) onRefused(path, what);
            warn(path, here[path], "is not stored: " + what);
            return;
          }
          var value = entry(path);
          files.put(value, keyOf(path));
          if (here[path] && here[path] === known[path]) again[path] = Date.now();
          written[path] = stored[path] = value.timestamp.getTime();
          if (here[path] === 0) folders[path] = stored[path];
          else sending[path] = stored[path];
        });
        // in the same transaction as the first thing under this game's name
        var note = undone && !job.copied && home in stored ? undoneNote() : "";
        if (note && note !== undone.written) files.put(noteEntry(job.note = note), home + UNDONE);
        job.reading = false;
      }
      function settle() {
        var changed = false;
        Object.keys(written).forEach(function (path) {
          if (here[path]) known[path] = written[path];
          delete sending[path];
        });
        Object.assign(back, again);
        removed.forEach(function (path) {
          if (known[path]) mine[path] = known[path];
          delete known[path];
          delete folders[path];
        });
        if (channel && (removed.length || Object.keys(written).length)) channel.postMessage({ game: game, stored: Object.keys(written).map(keyOf) });
        // what the game wrote since this store began is not touched: the next store decides
        dropped.forEach(function (path) {
          if (modified(path) !== here[path]) return;
          FS.unlink(path);
          delete known[path];
          if (undone) delete undone.files[path];
          changed = true;
        });
        loaded.forEach(function (item) {
          var path = item.path;
          if (modified(path) !== here[path]) return;
          try {
            load(path, item.value);
            if (path in known) changed = true;
          } catch (e) { warn(path, stored[path], "is not loaded (" + (e.message || e) + "); it stays stored"); }
        });
        if (job.copied) undone = null;
        else if (undone && job.note) undone.written = job.note;
        if (changed) onLoaded();
      }
    });
  }

  function finish(job, error) {
    running = null;
    clearInterval(retrying);
    failures = error ? failures + 1 : 0;
    if (error) retry(performance.now() + Math.min(1000 * Math.pow(2, failures - 1), 60000));
    var asked = job.done.filter(Boolean), told = failureTold;
    failureTold = !!error && (told || asked.length > 0);
    asked.forEach(function (done) { done(error, told); });
    if (!running && waiting.length) begin();
  }
  // One try at `time`: its failure waits twice as long for the next, up to a minute, as each writes every file
  // not stored yet. A hidden tab tried when it was hidden, and does again once it is shown
  function retry(time) {
    retrying = setInterval(function () {
      if (performance.now() < time || running || isHidden()) return;
      clearInterval(retrying);
      M.jasperengineUserData.store(null);
    }, 500);
  }
  function begin() {
    running = { done: waiting };
    waiting = [];
    store(running);
  }

  // The box over the page while the stored files take long to load: a game that started without them
  // would show a returning player an empty list of saves. `give`: its button's action, once it has one.
  // Made here as the crash overlay is (crash_pre.js), so a custom shell has it too; a page gives its own
  // texts, or a translation, in window.jasperengine.userDataText
  function waitBox() {
    var box = null, choice = null, page = (typeof window != "undefined" && window.jasperengine) || {}, texts = page.userDataText || {};
    return {
      show: function (loaded, give) {
        if (typeof document == "undefined" || !document.body) return;
        if (!box) {
          box = document.createElement("div");
          box.id = "jasperengine-user-data";
          box.style.cssText = "position:fixed;inset:0;z-index:2147483646;display:flex;flex-direction:column;" +
            "align-items:center;justify-content:center;gap:12px;background:#1a1a1a;color:#ccc;font:16px sans-serif";
          box.setAttribute("role", "status");
          box.appendChild(document.createElement("div"));
          document.body.appendChild(box);
        }
        box.firstChild.textContent = (texts.loading || "Loading your saved games...") + (loaded ? " (" + loaded + ")" : "");
        if (give && !choice) {
          choice = document.createElement("div");
          choice.style.cssText = "display:flex;flex-direction:column;align-items:center;gap:12px;max-width:32em;padding:0 16px;text-align:center";
          var text = document.createElement("div"), button = document.createElement("button");
          text.textContent = texts.choice || "This is taking long. You can keep waiting, or play now without your saved games: nothing you do " +
            "in this session will be saved. The games you saved before are kept for the next time.";
          button.textContent = texts.play || "Play without saving";
          button.style.cssText = "font:inherit;padding:12px 20px";
          button.onclick = give;
          choice.appendChild(text);
          choice.appendChild(button);
          box.appendChild(choice);
        } else if (!give && choice) {
          choice.remove();
          choice = null;
        }
      },
      hide: function () { if (box) box.remove(); }
    };
  }

  M.jasperengineUserData = {
    // The names this game's earlier builds may have saved under, and what a file of their saves/ is
    // (jasper_web_older_slot), for the copy in restore(); then the name its slots came from, or will once there is
    // space for them. false: the copy failed before it knew one, so the settings wait for the next start too
    olderNames: [],
    olderSlot: null,
    olderTaken: null,
    // The stored files into memory, once, at the start; done(error) once they are there, however long it
    // takes. The player sees the wait after 3 s, and after 10 s without a file (at once when the restore broke
    // off, which is tried again) may play without saves: that session stores nothing and an answer that comes
    // later is dropped, so the two never mix. `loaded()` runs whenever a later store loaded files another tab
    // of this game (gameId) stored, refused(path, why) when a store does not keep a save: before the answer
    // of the store the save's writer asks for, which has no error of its own
    restore: function (gameId, loaded, refused, done) {
      game = gameId;
      home = ROOT + "/" + game;
      own = /\._web$/.test(game);
      if (own) FS.mkdirTree(home);
      onLoaded = loaded;
      onRefused = refused;
      var ready = false, brought = !M.jasperengineUserData.olderNames.length, breaks = 0, tx = null, count = 0, broken = false, retry = Infinity, began = performance.now(), moved = began, box = waitBox();
      if (typeof BroadcastChannel != "undefined") {
        channel = new BroadcastChannel("jasperengine-user-data");
        channel.onmessage = function (event) {
          var data = event.data || {};
          if (data.gone) return void (gone[pathOf(data.gone)] = data);
          if (data.game !== game) return;
          (data.stored || []).forEach(function (key) { news[pathOf(key)] = true; });
          // a hidden tab loads it when it is shown again: a browser may freeze it, and a frozen
          // tab with an open transaction would hold back every other tab's stores
          if (ready && !isHidden()) M.jasperengineUserData.store(null);
        };
      }
      function end(error) {
        if (!done) return;
        var answer = done;
        done = null;
        ready = !error;
        unsaved = error;
        clearInterval(timer);
        box.hide();
        answer(error);
      }
      // no half of the files: a slot could show an old generation as its newest
      function forget() {
        Object.keys(known).forEach(function (path) { FS.unlink(path); });
        known = {};
        folders = {};
        count = 0;
      }
      function giveUp() {
        forget();
        end(Object.assign(new Error("the player chose to play without the stored files"), { declined: true }));
        if (tx) try { tx.abort(); } catch (e) {}
      }
      function tick() {
        var now = performance.now();
        if (now >= retry) {
          retry = Infinity;
          read();
        }
        if (broken || now - began >= 3000) box.show(count, broken || now - moved >= 10000 ? giveUp : null);
      }
      // the browser ended the restore: again in 2 s, with a new connection
      function again(error) {
        if (!done) return;
        if (!broken) console.warn("The saved files are not loaded yet (" + (error && error.message) + "); trying again");
        broken = true;
        forget();
        if (IDBFS.dbs[ROOT]) try { IDBFS.dbs[ROOT].close(); } catch (e) {}
        delete IDBFS.dbs[ROOT];
        retry = performance.now() + 2000;
        tick();
      }
      var timer = setInterval(tick, 500);
      function read() {
        if (!done) return;
        // a database that does not open at all, as in some private windows, is no reason to ask the player
        function failed(error) { if (broken) again(error); else end(error); }
        IDBFS.getDB(ROOT, function (error, db) {
          if (!done) return;
          if (error) return failed(error);
          if (!brought) try {
            return bring(db);
          } catch (e) { return failed(e); }
          try {
            tx = db.transaction([FILES], "readonly");
            var files = tx.objectStore(FILES), isParent = {};
            tx.onabort = function () { again(tx.error || new Error("the restore was aborted")); };
            tx.oncomplete = function () {
              if (undone) showOlder();
              end(null);
            };
            files.getAllKeys().onsuccess = function (event) {
              var paths = event.target.result.map(pathOf).filter(Boolean);
              paths.forEach(function (path) { parents(path).forEach(function (at) { isParent[at] = true; }); });
              // one after the other: all at once would hold every file twice
              (function next(i) {
                if (i === paths.length || !done) return;
                var path = paths[i], request = files.get(keyOf(path));
                function skip(time, why) { warn(path, time, "is not loaded (" + why + "); it stays stored"); }
                request.onsuccess = function () {
                  if (!done) return;
                  var value = request.result;
                  count++;
                  moved = performance.now();
                  try {
                    if (path.slice(-UNDONE.length) === UNDONE) ;
                    else if (isParent[path] && !FS.isDir(value.mode)) skip(value.timestamp.getTime(), "a folder has the same name");
                    else load(path, value);
                  } catch (e) { skip(value && value.timestamp && value.timestamp.getTime(), e.message || e); }
                  next(i + 1);
                };
                request.onerror = function (event) {
                  event.preventDefault();
                  if (!done || request.error.name === "AbortError") return;
                  skip(0, request.error.message);
                  next(i + 1);
                };
              })(0);
            };
          } catch (e) { failed(e); }
        });
      }
      // The slots that could not be copied, from the older name's folder in memory: the game has them as if they were
      function showOlder() {
        var old = ROOT + "/" + undone.from + "/saves/", shown = [], why = undone.why;
        try {
          undone.plan.forEach(function (item) {
            // (the game would set it aside under a new name, which a store then has to find space for)
            if (item.damaged) return;
            var path = home + "/saves/" + item.file;
            shown.push(path);
            load(path, entry(old + item.file));
            undone.files[path] = known[path];
            delete known[path];
          });
        } catch (e) {
          shown.forEach(function (path) {
            if (modified(path)) FS.unlink(path);
            delete known[path];
          });
          undone.files = {};
          shown = [];
        }
        console.error("Saves: cannot copy the older saves of this game (" + why + "). They stay where they are; " +
          (shown.length ? "the game shows them from there, and " : "") + "the next start tries again");
      }
      // The slots of the older name of this game that was saved under last, into its own folder: once, in one
      // transaction, so all or none, and another tab that starts now waits and finds it done. The older ones are
      // only read. No copy when this game has a saves/ of its own or had one (the marker beside it, as on
      // desktops: a player who deletes every slot gets no old ones back), unless the note beside it says that an
      // earlier start could not copy them: then come those of the slots this game has no save of its own in, without
      // what the player removed since. A slot that names another game stays
      function bring(db) {
        var names = M.jasperengineUserData.olderNames, now = new Date();
        var said = [], failure = null, taken = null, files = null, marked = false, ownOnly = false, own = [], plan = [], without = {}, written = "";
        // how many starts in a row the browser could not read an older file: {"<name>/saves/<file>": starts}
        var unreadKey = game + "/" + String.fromCharCode(1) + "jasperengine:unread";
        // most starts find the marker: they read beside each other, and a tab the browser froze holds none back
        tx = db.transaction([FILES], "readonly");
        tx.onabort = broke;
        look(tx.objectStore(FILES), function (isDone) {
          tx.oncomplete = function () {
            if (!done) return;
            if (isDone) return go();
            try { copy(); } catch (e) { again(e); }
          };
        });
        // whether nothing is left to copy: the marker is there, and no note (the marker that names the copied slots
        // counts beside one: another game's tab can store a note again that the copy removed)
        function look(files, then) {
          files.get(home + DONE).onsuccess = function (event) {
            var marker = event.target.result, from = copiedFrom(marker);
            if (from) taken = from;
            if (from) return then(true);
            files.get(home + UNDONE).onsuccess = function (event) {
              var note = event.target.result;
              without = {};
              written = textOf(note);
              addWithout(without, note);
              then(!!marker && !note, !!note);
            };
          };
        }
        function go() {
          brought = true;
          M.jasperengineUserData.olderTaken = taken;
          read();
        }
        function broke() {
          if (!done) return;
          var error = tx.error || new Error("the browser ended it");
          // no space is no reason to wait; a connection the browser closed is, once
          if (!failure && error.name !== "QuotaExceededError" && !breaks++) return again(error);
          if (!ownOnly) undone = { files: {}, without: without, written: written, from: taken, plan: taken ? plan : [], why: failure || error.message || error.name };
          if (!taken) taken = false;
          go();
        }
        function put(path, value) { files.put(value, path); }
        function folder(path) { put(path, { timestamp: now, mode: 16895 }); }
        function mark(from) {
          marked = true;
          var text = "saves/ was here: older saves are not copied to this folder again\n" + (from ? "from: " + from + "\n" : "");
          put(home + DONE, { timestamp: now, mode: 33206, contents: new TextEncoder().encode(text) });
          files.delete(home + UNDONE);
        }
        function refuse(why) {
          failure = why;
          tx.abort();
        }
        // One failed read can be another time's success, and the file can be the newest save: nothing is copied then.
        // From the third start in a row on, the browser never reads it, and the others go without it
        function unreadStarts(missing) {
          var before = {}, now = {};
          try { before = JSON.parse(window.localStorage.getItem(unreadKey)) || {}; } catch (e) {}
          var waits = missing.filter(function (item) {
            var file = item.at.name + "/saves/" + item.file;
            now[file] = (+before[file] || 0) + 1;
            return now[file] < 3;
          });
          // (when localStorage does not work or is full, every start is the first)
          try {
            if (missing.length) window.localStorage.setItem(unreadKey, JSON.stringify(now));
            else window.localStorage.removeItem(unreadKey);
          } catch (e) {}
          return waits;
        }
        function unread(item) { refuse("cannot read " + item.file + " of \"" + item.at.name + "\""); }
        function copy() {
          tx = db.transaction([FILES], "readwrite");
          files = tx.objectStore(FILES);
          tx.oncomplete = function () {
            said.forEach(function (line) { console.info(line); });
            if (marked) try { window.localStorage.removeItem(unreadKey); } catch (e) {}
            // a tab that has the older slots from memory looks at once
            if (marked && channel) channel.postMessage({ game: game, stored: [home + DONE] });
            if (done) go();
          };
          tx.onabort = broke;
          // (another tab may have been first)
          look(files, function (isDone, noted) {
            if (!isDone) files.getAllKeys().onsuccess = function (event) { choose(event.target.result, noted); };
          });
        }
        function choose(paths, noted) {
          function has(path) { return paths.some(function (at) { return at === path || at.indexOf(path + "/") === 0; }); }
          ownOnly = has(home + "/saves") && !noted;
          if (ownOnly) return mark();
          paths.forEach(function (path) { if (path.indexOf(home + "/saves/") === 0) own.push(slotOf(path.slice(home.length + 7))); });
          var stock = names.map(function (name) { return { name: name, files: [], newest: -1, others: 0, damaged: [] }; }), all = [], missing = [];
          stock.forEach(function (at) {
            var old = ROOT + "/" + at.name + "/saves/";
            paths.forEach(function (path) { if (path.indexOf(old) === 0 && path.indexOf("/", old.length) < 0) all.push({ at: at, file: path.slice(old.length) }); });
          });
          each(all, function (item, value) {
            if (!value || FS.isDir(value.mode)) return;
            var time = M.jasperengineUserData.olderSlot(item.file, value.contents || new Uint8Array(0));
            if (time === -2) item.at.others++;
            if (time < 0 && time !== -3) return;
            // it will be damaged at every start: it chooses no name and comes along as it is, so the game says so
            item.damaged = time === -3;
            if (item.damaged) item.at.damaged.push(item.file);
            item.at.files.push(item);
            item.at.newest = Math.max(item.at.newest, time);
          }, function (item) { missing.push(item); }, function () {
            var waits = unreadStarts(missing);
            if (waits.length) return unread(waits[0]);
            if (missing.length) said.push("Saves: left out, because the browser could not read them at three starts: " +
              missing.map(function (item) { return item.file + " of \"" + item.at.name + "\""; }).join(", "));
            stock.forEach(function (at) {
              if (at.others) said.push("Saves: " + at.others + " slot files of \"" + at.name + "\" name another game: left alone");
            });
            // the name with the newest save, never slots of two names; the first in the list when they are equal
            var have = stock.filter(function (at) { return at.files.length; });
            if (!have.length) return void (noted && has(home + "/saves") && mark());
            var from = have.reduce(function (best, at) { return at.newest > best.newest ? at : best; });
            // no marker: when the developer adds a forgotten name later, its good slots still come
            if (from.newest < 0) return void said.push("Saves: every slot under \"" + from.name + "\" is damaged, so none is copied: " + from.damaged.join(", "));
            taken = from.name;
            // (a file of the folder's name: another game's data://)
            files.get(home).onsuccess = function (event) {
              var value = event.target.result, slots = {}, kept = {};
              plan = from.files.filter(function (item) {
                var slot = slotOf(item.file), file = from.name + "/saves/" + item.file;
                // (noted too: when the player deletes the game's own save, the older one does not come in its place)
                if (own.indexOf(slot) >= 0) return !(kept[slot] = without[file] = true);
                return !without[file] && (slots[slot] = true);
              });
              var count = Object.keys(slots).length, damaged = from.damaged.filter(function (file) { return slotOf(file) in slots; });
              var left = have.filter(function (at) { return at !== from; }).map(function (at) { return "\"" + at.name + "\""; });
              if (value && !FS.isDir(value.mode)) return refuse("a file has the name \"" + game + "\"");
              if (Object.keys(kept).length) said.push("Saves: not copied, because \"" + game + "\" has a newer save in the slot; they stay stored under \"" + from.name + "\": " + Object.keys(kept).join(", "));
              each(plan, function (item, value) { put(home + "/saves/" + item.file, value); }, unread, function () {
                if (!value) folder(home);
                folder(home + "/saves");
                mark(from.name);
                if (count) said.push("Saves: copied " + count + (count === 1 ? " slot" : " slots") + " of \"" + from.name + "\", an older name of this game, to \"" + game + "\"" +
                  (left.length ? "; left alone, with no newer save: " + left.join(", ") : ""));
                if (damaged.length) said.push("Saves: damaged under \"" + from.name + "\" already, copied as they are: " + damaged.join(", "));
              });
            };
          });
        }
        function slotOf(file) { return file.replace(/\.g\d+\.jsave(\.corrupt)?$/, ""); }
        // the entries one after the other: all at once would hold every file twice
        function each(items, step, failed, end) {
          (function next(i) {
            if (!done) return;
            if (i === items.length) return end();
            var item = items[i], request = files.get(ROOT + "/" + item.at.name + "/saves/" + item.file);
            request.onerror = function (event) {
              event.preventDefault();
              if (!done || request.error.name === "AbortError") return;
              moved = performance.now();
              failed(item);
              if (!failure) next(i + 1);
            };
            request.onsuccess = function () {
              if (!done) return;
              moved = performance.now();
              step(item, request.result);
              next(i + 1);
            };
          })(0);
        }
      }
      read();
    },
    // This tab's changes into IndexedDB, and other tabs' into memory; done(error, told), or null. `told`: a store
    // before it failed too, and somebody was told. A failed store is tried again by itself
    store: function (done) {
      if (unsaved) return void (done && done(unsaved));
      waiting.push(done);
      if (!running) begin();
    },
    // The page is being hidden or closed and may not live to see an answer: what surely has a place (a
    // file stored before, a save) goes at once, then a store does the rest and has the answer
    storeClosing: function (done) {
      if (unsaved) return void done(unsaved);
      if (running && running.reading) {
        // it has written nothing yet: it starts again, after the write below
        if (running.tx && !running.again) {
          running.again = true;
          try { running.tx.abort(); } catch (e) {}                 // its connection was closed
        }
        running.done = running.done.concat(waiting, done);
        waiting = [];
      } else if (running && running.tx.commit) try { running.tx.commit(); } catch (e) {}
      IDBFS.getDB(ROOT, function (error, db) {
        if (!error) try {
          var tx = db.transaction([FILES], "readwrite"), here = scan(), files = tx.objectStore(FILES), sent = [], made = {};
          // no save of this game is stored yet, and older slots wait: its first ones go with their folders and the
          // note. Added, never put: where another tab or game stored something meanwhile, the store below decides
          var first = undone && !((home + "/saves") in folders);
          Object.keys(here).forEach(function (path) {
            if (!here[path] || isUndone(path, here[path]) || here[path] === known[path] || here[path] === sending[path]) return;
            if (path in known) files.put(entry(path), keyOf(path));
            else if (isSave(path) && (parents(path)[0] in folders || (first && parents(path)[0] === home + "/saves"))) files.add(entry(path), keyOf(path));
            else return;
            sent.push(path);
            sending[path] = here[path];
          });
          if (first && sent.length) {
            [home, home + "/saves"].forEach(function (path) {
              if (path in folders) return;
              var value = entry(path);
              files.add(value, path);
              made[path] = value.timestamp.getTime();
            });
            noteRemoved(here);
            // (a note this tab knows of stays: after commit() a failed add would end the transaction, handled or not)
            if (!undone.written) files.add(noteEntry(undoneNote()), home + UNDONE);
          }
          tx.onabort = function () { sent.forEach(function (path) { delete sending[path]; }); };
          tx.oncomplete = function () {
            sent.forEach(function (path) { known[path] = here[path]; });
            Object.assign(folders, made);
            tx.onabort();
          };
          if (tx.commit) tx.commit();
        } catch (e) {}                                             // the store below says what failed
      });
      if (!running || running.done.indexOf(done) < 0) M.jasperengineUserData.store(done);
    },
    // a store is on its way, or the last one failed: files may not be stored
    pending: function () { return !!running || failures > 0; },
    // the player plays without the saves, and nothing of this session is to be stored
    declined: function () { return !!unsaved && !!unsaved.declined; }
  };
})();
