// The user data folder of a web game (/datafs) in IndexedDB, linked with --pre-js. The database is
// Emscripten's IDBFS one (same names, same entries), but a store writes what this tab changed instead
// of making the database equal to this tab's memory, so tabs of one site keep each other's files:
//  - a tab stores the files it wrote and deletes those it had itself and removed, a file only while
//    the stored one is still the one this tab last loaded or stored;
//  - each store first loads what other tabs stored; a file changed on both sides is the last writer's,
//    but a save (slot.gN.jsave) never replaces another: this tab's takes the next free number;
//  - one readwrite transaction does all of it, and the browser runs those of a site one at a time.
(function () {
  var M = typeof Module != "undefined" ? Module : {}, ROOT = "/datafs", FILES = "FILE_DATA";
  var known = {};            // path -> time of the stored file as this tab last loaded or stored it (a folder: 0)
  var running = null, waiting = [], channel = null, game = "", onLoaded = null;
  var sameGame = false;      // another tab of this game stored something since this tab last loaded

  function isFolder(path) { return FS.isDir(FS.lstat(path).mode); }
  function modified(path) {
    try { var stat = FS.lstat(path); return FS.isDir(stat.mode) ? 0 : stat.mtime.getTime(); } catch (e) { return undefined; }
  }
  // path -> time of every file and folder in memory
  function scan() {
    var out = {}, folders = [ROOT];
    while (folders.length) {
      var folder = folders.pop();
      FS.readdir(folder).forEach(function (name) {
        if (name == "." || name == "..") return;
        var path = folder + "/" + name;
        out[path] = modified(path);
        if (isFolder(path)) folders.push(path);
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
    if (FS.isDir(value.mode)) FS.mkdirTree(path);
    else {
      FS.mkdirTree(path.slice(0, path.lastIndexOf("/")));
      FS.writeFile(path, value.contents);
      FS.utime(path, value.timestamp, value.timestamp);
    }
    FS.chmod(path, value.mode);
  }
  var SAVE = /^(.*\/saves\/.*\.g)(\d+)(\.jsave)$/;
  // this tab's save under the slot's next number that is free here and in `taken`
  function renumber(path, taken) {
    var parts = SAVE.exec(path), number = Number(parts[2]), names = Object.assign({}, taken, scan());
    Object.keys(names).forEach(function (other) {
      var match = SAVE.exec(other);
      if (match && match[1] == parts[1]) number = Math.max(number, Number(match[2]));
    });
    var next = parts[1] + (number + 1) + parts[3];
    FS.rename(path, next);
    return next;
  }

  // One store. `closing`: the page is being hidden or closed and may not live to see an answer
  function store(job) {
    IDBFS.getDB(ROOT, function (error, db) {
      if (error) return finish(job, error);
      var tx, files, written = {}, removed = [], loaded = [], here;
      try {
        tx = db.transaction([FILES], "readwrite");
      } catch (e) {
        return finish(job, e);
      }
      files = tx.objectStore(FILES);
      job.tx = tx;
      job.written = written;
      // a request that fails (a full quota) aborts the whole store: nothing counts as stored
      tx.onabort = function () {
        finish(job, job.failure || tx.error || new Error("the store was aborted"));
      };
      function put(path) {
        written[path] = modified(path);
        return files.put(entry(path), path);
      }
      tx.oncomplete = function () {
        Object.keys(written).forEach(function (path) { known[path] = written[path]; });
        removed.forEach(function (path) { delete known[path]; });
        var changed = false;
        loaded.forEach(function (item) {
          // written by the game since this store began: the next store decides
          if (modified(item.path) !== here[item.path]) return;
          changed = true;
          if (item.value) {
            load(item.path, item.value);
            known[item.path] = modified(item.path);
          } else {
            FS.unlink(item.path);
            delete known[item.path];
          }
        });
        if (channel && (removed.length || Object.keys(written).length)) channel.postMessage({ game: game });
        if (changed) {
          var same = sameGame || loaded.some(function (item) { return item.path.indexOf(ROOT + "/" + game + "/") === 0; });
          sameGame = false;
          onLoaded(same);
        }
        finish(job, null);
      };

      if (job.closing) {
        // no answer is waited for: `add` refuses a save another tab stored under the same number
        here = scan();
        var before = Object.assign({}, known, job.issued), refused = false, checks = 0;
        Object.keys(here).forEach(function (path) {
          if (here[path] === before[path]) return;
          if (!SAVE.test(path)) return void put(path);
          var time = here[path];
          files.add(entry(path), path).onerror = function (event) {
            event.preventDefault();
            event.stopPropagation();
            delete written[path];
            refused = true;
          };
          written[path] = time;
        });
        Object.keys(before).forEach(function (path) {
          if (path in here || !before[path]) return;
          checks++;
          files.index("timestamp").openKeyCursor(IDBKeyRange.only(new Date(before[path]))).onsuccess = function (event) {
            var cursor = event.target.result;
            if (cursor && cursor.primaryKey !== path) return cursor.continue();
            if (cursor) { files.delete(path); removed.push(path); }
            if (--checks === 0 && tx.commit) tx.commit();
          };
        });
        if (!checks && tx.commit) tx.commit();
        job.after = function () { if (refused) M.jasperengineUserData.store(function () {}); };
        return;
      }

      var stored = {};
      job.reading = true;
      files.index("timestamp").openKeyCursor().onsuccess = function (event) {
        var cursor = event.target.result;
        if (cursor) {
          stored[cursor.primaryKey] = cursor.key.getTime();
          return cursor.continue();
        }
        job.reading = false;
        try { merge(); } catch (e) {
          job.failure = e;
          tx.abort();
        }
      };
      function pull(path) {
        files.get(path).onsuccess = function (event) { loaded.push({ path: path, value: event.target.result }); };
      }
      function merge() {
        here = scan();
        Object.keys(stored).forEach(function (path) {
          if (!(path in here) && known[path] === 0) return;        // a folder: below
          if (here[path] === 0) return void (known[path] = 0);
          if (stored[path] === known[path]) return;
          // another tab stored it
          if (path in here && here[path] !== known[path]) {
            if (!SAVE.test(path)) return;                          // the last writer's: put below
            var moved = renumber(path, stored);
            here[moved] = here[path];
            delete here[path];
          }
          pull(path);
        });
        Object.keys(here).forEach(function (path) {
          if (here[path] === 0) {
            if (!(path in stored)) put(path);
          } else if (here[path] !== known[path]) {
            put(path);
          } else if (!(path in stored)) {
            loaded.push({ path: path, value: null });              // another tab deleted it
          }
        });
        Object.keys(known).forEach(function (path) {
          if (path in here) return;
          if (known[path] === 0) {
            var used = Object.keys(stored).some(function (other) {
              return other.indexOf(path + "/") === 0 && (other in here || stored[other] !== known[other]);
            });
            if (used) return;
          } else if (stored[path] !== known[path]) {
            return;                                                // a newer one was stored since, or it is gone
          }
          files.delete(path);
          removed.push(path);
        });
      }
    });
  }

  function finish(job, error) {
    if (job.over) return;
    job.over = true;
    if (running === job) running = null;
    job.done.forEach(function (done) { done(error); });
    if (job.after) job.after();
    if (!running && waiting.length) {
      running = { done: waiting };
      waiting = [];
      store(running);
    }
  }

  M.jasperengineUserData = {
    // The stored files into memory, once, at the start. `loaded(sameGame)` runs whenever a later
    // store found files of another tab and loaded them; sameGame: a tab of this game (gameId)
    restore: function (gameId, loaded, done) {
      game = gameId;
      onLoaded = loaded;
      IDBFS.getDB(ROOT, function (error, db) {
        if (error) return done(error);
        try {
          var tx = db.transaction([FILES], "readonly");
          tx.onabort = function () {
            if (done) done(tx.error || new Error("the restore was aborted"));
            done = null;
          };
          tx.objectStore(FILES).openCursor().onsuccess = function (event) {
            var cursor = event.target.result;
            if (!cursor) return;
            load(cursor.key, cursor.value);
            known[cursor.key] = modified(cursor.key);
            cursor.continue();
          };
          tx.oncomplete = function () {
            if (typeof BroadcastChannel != "undefined") {
              channel = new BroadcastChannel("jasperengine-user-data");
              channel.onmessage = function (event) {
                if (event.data && event.data.game === game) sameGame = true;
                // a hidden tab loads it when it is shown again: a browser may freeze it, and a frozen
                // tab with an open transaction would hold back every other tab's stores
                if (typeof document == "undefined" || !document.hidden) M.jasperengineUserData.store(function () {});
              };
            }
            if (done) done(null);
            done = null;
          };
        } catch (e) {
          if (done) done(e);
          done = null;
        }
      });
    },
    // This tab's changes into IndexedDB, and other tabs' into memory; done(error)
    store: function (done) {
      if (running) return void waiting.push(done);
      running = { done: [done] };
      store(running);
    },
    // The page is being hidden or closed: what is not stored yet goes now, without waiting for an
    // answer. A store that is still reading has written nothing: this one takes its place
    storeClosing: function (done) {
      var job = { closing: true, done: done ? [done] : [], issued: {} };
      if (running && running.reading) {
        running.over = true;
        running.tx.abort();
        job.done = running.done.concat(waiting, job.done);
      } else if (running) {
        job.issued = running.written || {};
        if (running.tx && running.tx.commit) try { running.tx.commit(); } catch (e) {}
        job.done = waiting.concat(job.done);
      }
      waiting = [];
      running = job;
      store(job);
    },
    busy: function () { return !!running; }
  };
})();
