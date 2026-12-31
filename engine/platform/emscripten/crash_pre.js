// JasperEngine web crash hooks (docs/crash-diagnostics.md), linked with --pre-js so custom shells
// keep them. The first fatal event logs "JASPERENGINE CRASH: <message>", the stack and the last 200
// console lines with console.error (then the Gameplay Journal, read from the heap), calls
// window.jasperengine.onCrash(report) when the page defines it, and shows
// "The game stopped working." unless the overlay is off. Nothing is sent anywhere.
// Fatal: an abort; a trap of the engine's wasm; the end of an engine thread by an uncaught error; an
// uncaught error after which the main loop no longer runs, or of the engine before the loop started.
// Any other uncaught error or unhandled rejection (an ad's script, a refused pointer lock) leaves a
// running game: it is logged as a warning.
(function () {
  var M = typeof Module != "undefined" ? Module : {};
  var tail = [], fired = false, cfg = { overlay: M.jasperengineCrashOverlay !== false, buildHash: "", product: "" };
  // this file's own URL ("" when a page inlines it) and its wasm's: whose error a stack shows
  var script = typeof document != "undefined" && document.currentScript, own = (script && script.src) || "";
  var ownWasm = own.replace(/\.js(\?.*)?$/, ".wasm");
  var noted = {}, notes = 0;
  var con = typeof console != "undefined" ? console : null, errorOut = con ? con.error.bind(con) : function () {};
  function keep(args) {
    var line = Array.prototype.map.call(args, String).join(" ");
    tail.push(line.length > 2000 ? line.slice(0, 2000) : line);
    if (tail.length > 200) tail.shift();
  }
  ["log", "info", "warn", "error", "debug"].forEach(function (name) {
    if (!con || !con[name]) return;
    var original = con[name].bind(con);
    con[name] = function () { keep(arguments); original.apply(null, arguments); };
  });
  function overlay() {
    if (!cfg.overlay || typeof document == "undefined" || !document.body) return;
    var box = document.createElement("div");
    box.id = "jasperengine-crash";
    box.style.cssText = "position:fixed;inset:0;z-index:2147483647;display:flex;flex-direction:column;" +
      "align-items:center;justify-content:center;gap:12px;background:rgba(0,0,0,.8);color:#fff;font:16px sans-serif";
    box.textContent = "The game stopped working.";
    var button = document.createElement("button");
    button.textContent = "Reload";
    button.onclick = function () { location.reload(); };
    box.appendChild(button);
    document.body.appendChild(box);
  }
  // journal.txt from the Gameplay Journal's ring in the heap (diag/Journal.h): the header, then
  // the whole entries oldest first (a torn oldest one dropped, as the native handlers do)
  function journalText() {
    var j = cfg.journal;
    if (!j || !j.ring || !j.capacity || typeof HEAPU8 == "undefined" || typeof HEAPU32 == "undefined") return "";
    var cursor = HEAPU32[j.cursor >>> 2] + HEAPU32[(j.cursor >>> 2) + 1] * 4294967296;
    var written = HEAPU32[j.written >>> 2] + HEAPU32[(j.written >>> 2) + 1] * 4294967296;
    if (!cursor) return "";
    var begin = cursor > j.capacity ? cursor - j.capacity : 0, bytes = [], i;
    for (i = begin; i < cursor; i++) bytes.push(HEAPU8[j.ring + (i % j.capacity)]);
    var text = new TextDecoder().decode(new Uint8Array(bytes));
    if (cursor > j.capacity) text = text.slice(text.indexOf("\n") + 1);
    var lines = text.split("\n").filter(function (line, index, all) { return index < all.length - 1 && line.charAt(0) == "+"; });
    if (!lines.length) return "";
    return j.header + "dropped: " + Math.max(0, written - lines.length) + "\n---\n" + lines.join("\n") + "\n";
  }
  function crash(message, stack) {
    if (fired) return;
    fired = true;
    message = String(message || "unknown error");
    stack = String(stack || new Error().stack || "");
    var journal = "";
    try { journal = journalText(); } catch (e) { journal = ""; }
    var report = { message: message, stack: stack, logTail: tail.join("\n"), buildHash: cfg.buildHash, product: cfg.product,
      userAgent: typeof navigator != "undefined" ? navigator.userAgent : "", time: new Date().toISOString(), journal: journal };
    errorOut("JASPERENGINE CRASH: " + message + "\n" + stack + "\n--- log tail ---\n" + report.logTail +
      (journal ? "\n--- journal ---\n" + journal : ""));
    try {
      var api = typeof window != "undefined" && window.jasperengine;
      if (api && typeof api.onCrash == "function") api.onCrash(report);
    } catch (e) {
      errorOut("jasperengine.onCrash failed: " + e);
    }
    overlay();
  }
  function ours(text) {
    return !!own && (text.indexOf(own) >= 0 || text.indexOf(ownWasm) >= 0);
  }
  function note(message, stack) {
    if (fired || noted[message] || notes >= 50 || !con || !con.warn) return;
    noted[message] = true;
    notes++;
    con.warn("JasperEngine: an uncaught error on the page; the game goes on: " + message + (stack ? "\n" + stack : ""));
  }
  // the frames the main loop has begun (JasperEngineWeb.cpp counts them in the heap)
  function frames() {
    return cfg.frames && typeof HEAPU32 != "undefined" ? HEAPU32[cfg.frames >>> 2] : 0;
  }
  function uncaught(message, error, file, rejected) {
    var stack = String((error && error.stack) || ""), from = stack + "\n" + (file || "");
    var wasm = typeof WebAssembly == "object" && error instanceof WebAssembly.RuntimeError;
    // Emscripten throws a thread's uncaught error again here, as the worker's ErrorEvent
    var thread = typeof ErrorEvent != "undefined" && error instanceof ErrorEvent;
    if ((wasm || thread) && (ours(from) || !own)) return crash(thread ? error.message : message, stack);
    if (cfg.ended) return note(message, stack);
    if (!frames()) {
      // still loading: main() runs in a promise, so its error is a rejection. A refused browser
      // request (a DOMException: audio, storage) is one too, and stops nothing
      var refused = rejected && typeof DOMException != "undefined" && error instanceof DOMException;
      return ours(from) && !refused ? crash(message, stack) : note(message, stack);
    }
    // the loop asks for its next frame before two more have passed, else it ended with the error
    var before = frames();
    requestAnimationFrame(function () {
      requestAnimationFrame(function () {
        if (frames() == before && !cfg.ended) crash(message, stack);
        else note(message, stack);
      });
    });
  }
  var previousAbort = M.onAbort;
  M.onAbort = function (what) {
    crash("abort: " + what);
    if (typeof previousAbort == "function") previousAbort(what);
  };
  M.jasperengineCrash = {
    configure: function (options) { for (var key in options) cfg[key] = options[key]; },
    report: crash
  };
  if (typeof window != "undefined" && window.addEventListener) {
    window.addEventListener("error", function (event) {
      uncaught(String(event.message || (event.error && event.error.message) || "unknown error"), event.error, event.filename, false);
    });
    window.addEventListener("unhandledrejection", function (event) {
      var reason = event.reason;
      uncaught("unhandled rejection: " + (reason && reason.message ? reason.message : reason), reason, "", true);
    });
  }
})();
