# Client networking in Lua

Served as `jasper://docs/networking`. Use `Http` for HTTP(S), `WebSocket` for persistent
connections across platforms, `Tcp` and `Udp` for native sockets, and `WebTransport` for
supporting browsers. `Network.peer` adds optional multiplayer channels. No game C++ is required.

The default HTTP stacks are libcurl on Linux, WinHTTP on Windows, NSURLSession on macOS and
iOS, OkHttp on Android and `fetch()` in browsers. Progressive reads on Windows, macOS and iOS
can use a direct HTTP/1.1 connection. Editor Play uses the desktop's stack. Without libcurl on
Linux, `Http.isAvailable()` is false and requests fail with `unsupported`.

## The rules

1. **One completion callback on the main thread.** `Http.get(url, function(res) ... end)` returns at once;
   the callback runs exactly once, in a later frame, right before `onUpdate` (never inside the
   call, never on another thread). It does not run while the game or the editor's Play is
   paused (the transfer goes on), and runs at `Engine.timeScale = 0`.
2. **Errors are values.** The callback always gets an `HttpResponse`: check `res.ok`, then
   `res.errorCode` / `res.error`. Only wrong argument types raise Lua errors
   (`Http.get(42)`). A 404 is `ok = false, errorCode = "http", status = 404` with its body.
3. **Owners.** Pass `owner = self` in a script of a scene: when the script goes (GameObject
   destroyed, scene unloaded, Play stopped) the request is cancelled and **no callback runs**
   (the callback would touch destroyed objects). `owner` can also be a GameObject (any
   EntityHandle) or a Scene. An owner moved by `DontDestroyOnLoad` (or to another scene) keeps
   its requests. Without an owner a request is global: it survives scene loads and
   ends with its response, `cancel()`, `Http.cancelAll()`, Play stop or the app quitting. In an
   HTML UI document's `<script type="text/lua">` there is no `self`: pass `owner = document`
   (its GameObject).
4. **Plain HTTP is off.** `http://` to any host but `localhost`, `127.0.0.1` and `::1` fails
   with `insecure_http` everywhere, editor Play included, also for a redirect to such a URL.
   Turn it on with Project Settings > Player > Other Settings > **Allow Insecure HTTP**
   (`player.allow_insecure_http`); exports then set Android's cleartext policy and iOS/macOS
   App Transport Security to match.
5. **Timeouts are wall-clock seconds** (default `timeout = Http.timeout` = 30 for the whole
   request including redirects, `connectTimeout = 15`), not scaled by `Engine.timeScale`.

## HTTP API

| Function | Meaning |
|---|---|
| `Http.get(url [, options] [, callback])` | GET. Either may be left out; a function in the options place is the callback. |
| `Http.head(url [, options] [, callback])` | HEAD: status and headers, empty body. |
| `Http.delete(url [, options] [, callback])` | DELETE. |
| `Http.post(url, body [, options] [, callback])` | POST. `body`: a string is sent as is (`Content-Type: application/octet-stream` unless `headers` set one, on every platform), a table as JSON (`Content-Type: application/json`), `nil` sends nothing. |
| `Http.put(...)` / `Http.patch(...)` | the same for PUT / PATCH. |
| `Http.request(options)` | Requires `url`. Accepts any HTTP method token (default `"GET"`, uppercased), `onComplete` and the options below, subject to the platform's protocol rules. |
| `Http.unavailableReason()` | Explains why the HTTP backend is unavailable. |
| `Http.getStats()` | Active, queued, finished, failed and cancelled counts, `retries`, `bytesReceived`, `offline` and `lastFailures`. |
| `Http.download(url, path [, options] [, callback])` | GET into a file: `path` is `data://...` (a bare relative path means `data://`) or an absolute path inside `System.getUserDataPath()`; missing folders are made. The bytes go to `<path>.part`, renamed to `path` on success: an existing file is replaced only by a complete download, a failed or cancelled one leaves no `.part`. Big files stream to disk (no memory limit). One download per file at a time: a second one to a path being downloaded fails at once with `errorCode = "file"` ("... is being downloaded already (request N)"). |
| `Http.getTexture(url [, options] [, callback])` | GET and decode an image (PNG, JPEG, BMP, TGA, GIF first frame) off the main thread: `res.textureData` (a `TextureData`). Not an image: `errorCode = "decode"`. |
| `Http.cancelAll()` | cancels every request; their callbacks run with `"cancelled"`. |
| `Http.isAvailable()` | false only when the platform's stack cannot work (Linux without libcurl). |
| `Http.encodeUrl(s)` / `Http.decodeUrl(s)` | percent-encoding (letters, digits and `-._~` stay); `decodeUrl` turns `+` into a space. |
| `Http.maxConcurrentRequests` | rw, 1..64, default 8: more requests wait in order (`HttpState.Queued`). |
| `Http.userAgent` | rw: default `JasperEngine/<version> (<platform>)`; `""` restores it. On HTML5 the browser supplies the default and may block overrides. |
| `Http.timeout` | rw: the default total timeout in seconds (30). |
| `Http.logFailures` | rw, default false: each failed request (not a cancel) logs `HTTP GET https://... failed: <error>` as a warning. Off by default: games retry and probe connectivity on purpose (agents read `get_play_state.http`). |

### Options (all optional; an unknown key logs a warning once, e.g. `timout`)

| Key | Type, default | Meaning |
|---|---|---|
| `headers` | `{["Name"] = "value"}` or `{{"Name", "value"}, ...}` | By default the stack manages `Host`, `Content-Length`, `Transfer-Encoding`, `Connection` and `Accept-Encoding`. Overrides log a warning or fail with `strictHeaders`. |
| `http1` | boolean, automatic | True for exact native HTTP/1.1 fields and framing. False forces the platform stack. Check `Network.capabilities().http1`. |
| `query` | Map of strings, numbers or booleans, or ordered pairs | Appends percent-encoded values to the URL. |
| `body` | string | the raw body (binary-safe), for `request`; `Content-Type: application/octet-stream` unless set. |
| `json` | any JSON value | encoded with `Json.encode` (an encode error raises: it is a bug), `Content-Type: application/json` unless set. |
| `form` | Map or ordered pairs | `application/x-www-form-urlencoded`. |
| `timeout` | number, `Http.timeout` | seconds for the whole request; `0` = none. |
| `connectTimeout` | number, 15 | seconds to connect. |
| `redirects` | boolean or integer, `true` | `true` = up to 10 hops, `false`/`0` = a 3xx is the response (`ok = false, errorCode = "http"`), `n` = at most n (past it `too_many_redirects`). 301/302/303 turn a POST into a GET without its body (303 any method but HEAD), 307/308 keep both; a hop to another origin drops `Authorization` and `Cookie`. |
| `verifyTls` | boolean, true | `false` accepts any certificate (logs a warning once per host; ignored on the web). Use it only for a test server. |
| `responseType` | `"text"` (default), `"binary"`, `"json"`, `"texture"` | `text` and `binary` both fill `res.body` (Lua strings hold any bytes). `json` also fills `res.data` (decoded on a worker thread; invalid JSON in a 2xx is `errorCode = "decode"`). |
| `maxBodySize` | integer bytes, 64 MiB | in-memory bodies (not downloads); past it `too_large`. `0` = no limit. |
| `onProgress` | `function(request, received, total)` | at most once a frame, always before the callback; `total` is -1 while unknown (a compressed or chunked body). |
| `owner` | `self`, a GameObject / EntityHandle, a Scene | rule 3. |
| `file` | string | write the body to this file (as `Http.download`; not with `responseType`). |
| `resume` | boolean, false | a download continues an existing `<path>.part`: it sends `Range: bytes=<size>-` with `If-Range` (the ETag or Last-Modified the part was written with, kept in `<path>.part.meta`) and `Accept-Encoding: identity`; a 206 appends, a 200 (the file changed) starts over, a 416 removes the `.part` and fails. A part without a validator starts over. The byte counts include the part. |
| `keepPartial` | boolean, false | a failed or cancelled download keeps its `<path>.part` (to `resume` later). |
| `expectedSha256` | 64 hexadecimal digits | Verify a file download including any resumed prefix before replacing the destination. |

### Custom HTTP requests and uploads

`Http.request` accepts a method token. Use `preserveMethodCase = true` to preserve a custom
method's spelling where supported. Use one of `body`, `json`, `form` or `multipart`. Maps are
sorted by key. Give an array of two-element pairs for repeated fields or explicit ordering.
HTTP stacks can combine or normalize headers. Set `strictHeaders = true` to fail with
`unsupported` when a field is invalid or reserved. `sensitiveHeaders` names extra headers
that native clients must drop when following a redirect to another origin. Browser requests
with this option refuse redirects because the intermediate URLs are hidden.

```lua
local fields = {
    {name = "round", value = 14},
    {name = "replay", filename = "round.bin", data = replayBytes,
     contentType = "application/octet-stream", headers = {["X-Format"] = "v2"}}
}
Http.request{
    url = "https://game.example/replays", method = "POST", owner = self,
    headers = {{"X-Game-Version", "2"}, {"Accept", "application/json"}},
    strictHeaders = true, query = {{"tag", "ranked"}, {"tag", "duo"}},
    multipart = fields, responseType = "json",
    onComplete = function(res)
        if res.ok then self.replayId = res.data.id else Log.warn(res.error) end
    end
}
```

A part takes a scalar `value` or binary string `data`. The client builds the multipart body in
memory and sets its content type. Omit `boundary` to generate one. To inspect or reuse the
encoded bytes, `local bytes, typeName = Http.encodeMultipart(fields [, boundary])` returns the
body and its Content-Type. `res.headerList` contains the name/value pairs the platform returned.
`res:headerValues(name)` returns all values for a case-insensitive name.

### Exact HTTP/1.1 fields

When a protocol requires a particular field order, repeated headers or a virtual host, pass
`http1 = true` on native platforms. TLS still verifies the host in the URL. This mode uses
one direct connection per hop, with no HTTP connection pool or automatic decompression.
Browsers return `unsupported`. The usual URL policy, callbacks, cookies, downloads, timeouts,
redirects and retries apply. A redirect to a new origin drops an explicit Host.

```lua
Http.request{
    url = "https://game.example/turn", method = "POST", http1 = true, owner = self,
    headers = {
        {"Host", "game.example"}, {"X-Tag", "round"}, {"X-Tag", "ranked"},
        {"Content-Type", "application/octet-stream"}, {"Transfer-Encoding", "chunked"},
        {"Connection", "close"}
    },
    body = turnBytes, onComplete = function(res) self:finishTurn(res) end
}
```

In this mode, a raw binary body has no default Content-Type or User-Agent. Omitted Host and
necessary Content-Length fields are filled in. A supplied length must match the bytes, and
`Transfer-Encoding: chunked` lets the engine frame them instead. Invalid fields, duplicate
Host or framing fields, conflicting lengths and `verifyTls = false` fail with `unsupported`.
Use `Tcp.connect` for a custom byte protocol or an upgrade that takes over the stream.

Native cookies are opt-in. Pass the same `local jar = Http.newCookieJar()` as `cookieJar = jar`
on related requests. This in-memory jar matches the exact origin and path scope and respects
Secure and expiry. It holds up to 256 cookies of at most 4096 bytes each. `jar:set(url, line)`
accepts one Set-Cookie value, `jar:get(url)` returns the Cookie header value, `jar.size` counts
live entries and `jar:clear()` removes them. A manual Cookie header takes precedence. On HTML5
use `credentials = "same-origin"` (default), `"include"` or `"omit"` with the browser's cookie
store. The browser hides Set-Cookie. The browser-only `cache` option defaults to `"no-store"`
and also accepts `"default"`, `"reload"`, `"no-cache"`, `"force-cache"` or `"only-if-cached"`.

### Progressive reads, server-sent events and retries

`onHeaders(status, headers, url, request)` runs before `onChunk(bytes, request)`. Chunk boundaries
are arbitrary. For a `text/event-stream` response, `onEvent(event, request)` receives complete
events across chunks. The event has `event` (default `"message"`), `data`, `id` and optional
`retry` in milliseconds. Use `req:cancel()` to unsubscribe.

```lua
self.feed = Http.get("https://game.example/scores", {
    owner = self, retryCount = 2, retryDelay = 1, retryMaxDelay = 15,
    onEvent = function(event, request)
        if event.event == "score" then self.score = tonumber(event.data) end
    end,
    onRetry = function(response, delay, request) self.retryIn = delay end
}, function(response) self.feed = nil end)
```

With `onHeaders` or `onChunk`, the default on iOS, macOS and Windows uses a direct HTTP/1.1
connection and requests uncompressed data. Normal header rules still apply. NSURLSession
can buffer short chunks, and WinHTTP under Wine can report a 103 response as final.
Set `http1 = false` to force the platform stack for automatic decompression, a system
proxy or HTTP/2. With TLS verification disabled, only the platform stack is available.

On HTML5, `onHeaders` runs when Fetch exposes the response. Firefox can wait for the first
byte of the body. Have the server send the start of the body before waiting for a client
acknowledgment, or use a WebSocket for two-way messages.

With `onEvent` the timeout defaults to 0. With either streaming handler text and binary
responses default to `retainBody = false` so long feeds can run without accumulating the body.
The queue limits undelivered chunks and events to `maxPendingBytes` (4 MiB) and 16384 items.
Overflow ends the request with `backpressure`. `maxEventBytes` (1 MiB) limits an event or line.
An SSE retry sends Last-Event-ID and honors the stream's retry delay. A 204 ends the feed.

`retryCount` defaults to 0. Set it only for requests safe to repeat. The defaults for
`retryStatuses` are 408, 425, 429 and 500–599. The defaults for `retryErrors` are `timeout`,
`connect`, `network`, `dns` and `offline`. Pass arrays to replace either list. A stream with
`onChunk` alone stops retrying after receiving bytes to avoid duplicate delivery. Each attempt
has its own timeout. The first `retryDelay` is 0.5 seconds, `retryFactor` is 2,
`respectRetryAfter` defaults to true and `retryMaxDelay` caps the wait at 30 seconds.
`req.attempts` and `res.attempts` count attempts. `onComplete` receives the final result once.

A resumed download includes the saved prefix in `res.bytesReceived`. `Http.getStats().bytesReceived`
counts only the bytes read from the network. A short response with a known total fails with
`network` and leaves the installed file intact. To resume on a retry, set both `keepPartial` and
`resume`. For cross-origin downloads, expose `ETag`, `Content-Range` and `Content-Encoding` with
CORS and allow `If-Range`. When the size is unknown, `expectedSha256` can verify the full file.

### `HttpRequest` (what every call returns; keeping it is optional)

Read-only: `id` (unique, increasing), `url` (as sent, with the query), `method`, `state`
(`HttpState.Queued`, `Running`, `Done`, `Cancelled`), `progress` (0..1, -1 unknown),
`bytesReceived`, `bytesTotal` (-1 unknown), `response` (the `HttpResponse` once done or
cancelled, else nil). Methods: `req:isDone()` (Done or Cancelled), `req:cancel()` (idempotent:
a queued or running request ends as cancelled at once and its callback runs with
`errorCode = "cancelled"` in a following frame; once the response has arrived, even if its
callback has not run yet, cancel does nothing).

With coroutines, `Coroutine.waitFor(req)` (any object with `isDone`) waits for it; then read
`req.response`.

### `HttpResponse` (read-only)

| Field | Meaning |
|---|---|
| `ok` | true only for status 200-299, read whole (and decoded, for `json` / textures) |
| `status` | the HTTP status; 0 when no response came (timeout, dns, ...) |
| `errorCode` | `""` when ok; see the table below |
| `error` | `""` when ok; what failed and the URL: `"timeout after 10 s: https://x/y"` |
| `headers` | a new table: lowercase name -> value (repeated headers joined with `", "`, `set-cookie` with `"\n"`) |
| `body` | the body as a string (`""` for HEAD, downloads and textures; a failed download's error body is here) |
| `data` | `responseType = "json"`: the decoded body, else nil |
| `textureData` | `Http.getTexture`: the image, else nil |
| `file` | a download's path (as given) |
| `url`, `redirected` | the final URL; a redirect was followed |
| `method`, `elapsed`, `bytesReceived` | the request's method; seconds from start to end; body bytes |
| `res:json()` | `Json.decode(res.body)`: the value, or `nil, message` |
| `res:header(name)` | one header, any case, or nil |

`tostring(res)` is `HttpResponse(200 GET https://...)`.

### Error codes (stable strings)

| `errorCode` | Meaning |
|---|---|
| `http` | a response that is not 2xx (`status` says which; `body` has the server's text) |
| `timeout` | the request took longer than `timeout` (or could not connect within `connectTimeout`) |
| `dns` | the host name did not resolve (no network often looks like this) |
| `connect` | could not connect (nothing listening, refused, unreachable) |
| `tls` | the TLS handshake or the certificate failed |
| `network` | another transport failure (connection reset, the server hung up); on the web also CORS |
| `cancelled` | `req:cancel()` / `Http.cancelAll()` |
| `offline` | the Game view's Network is set to Offline, or the OS says there is no connection |
| `insecure_http` | plain `http://` refused (rule 4), or blocked by iOS App Transport Security |
| `too_many_redirects` | more hops than `redirects` allows |
| `redirect_blocked` | a public host redirected to a loopback, private or link-local address (127.0.0.0/8, 10/8, 172.16/12, 192.168/16, 169.254/16, ::1, fc00::/7, fe80::/10, localhost: browsers' Private Network Access; a local host may redirect there), or, on the web, `redirects = false` and the server redirected (browsers hide the 3xx) |
| `invalid_url` | not `http[s]://host[:port]/...` (spaces must be encoded: `Http.encodeUrl`) |
| `file` | a download path outside `data://`, or the file could not be written |
| `decode` | `getTexture` got no image, `responseType = "json"` got no JSON |
| `too_large` | An in-memory body or SSE event exceeds its limit. |
| `backpressure` | The game's stream reader fell behind. |
| `checksum` | A file download failed its SHA-256 check. |
| `unsupported` | no HTTP stack (Linux without libcurl), or an invalid method |

## HTTP examples

```lua
-- GET a CSV with a 10 s timeout (Unity: UnityWebRequest.Get + timeout)
Http.get("https://gamedata.example.com/AdData.csv", {timeout = 10, owner = self}, function(res)
    if res.ok then self:parseCsv(res.body) else Log.warn("config: " .. res.error) end
end)

-- POST JSON analytics (a table body is JSON)
Http.post("https://backend.example.com/Interact/Welcome", {playerID = self.playerId}, function(res)
    if not res.ok then Log.warn("analytics " .. res.errorCode) end
end)

-- server time as JSON
Http.get("https://backend.example.com/Now", {responseType = "json", owner = self}, function(res)
    if res.ok then self.serverTime = res.data.time end
end)

-- connectivity check every 10 s (from onUpdate with an unscaled timer, or a coroutine)
Http.head("https://www.google.com", {timeout = 5, owner = self}, function(res)
    self.online = res.ok
end)

-- a chain of endpoints: errors are values, so "try the next one" is a plain if
local endpoints = {"https://a.example/geo", "https://b.example/geo", "https://c.example/geo"}
local function tryGeo(self, i)
    if i > #endpoints then return end
    Http.get(endpoints[i], {timeout = 5, responseType = "json", owner = self}, function(res)
        if res.ok and res.data.country then self.country = res.data.country else tryGeo(self, i + 1) end
    end)
end
tryGeo(self, 1)

-- an ad video and its icon, with progress
local id = "promo42"
Http.download("https://cdn.example.com/ads/" .. id .. ".mp4", "data://ads/" .. id .. ".mp4", {
    owner = self,
    onProgress = function(req, got, total) if total > 0 then self.bar.value = got / total end end,
}, function(res) self.videoReady = res.ok end)

-- a texture from a URL into an Image (Unity: UnityWebRequestTexture.GetTexture + Sprite.Create)
Http.getTexture("https://cdn.example.com/icons/" .. id .. ".png", {owner = self}, function(res)
    if res.ok then Image(self.scene, self.iconEntity):setTexture(res.url, res.textureData) end
end)
-- or, once downloaded: image:setTexture("data://ads/" .. id .. ".png")
```

`TextureData` follows the engine's rule: its pixels belong to the texture that uses it
(`setTexture(id, textureData)`; the id names it in the texture pool, so use the URL or another
unique name). A `textureData` read but never used keeps its pixels until
`textureData:releaseImageData()`; one never read is freed with the response.

### C++ scripts

```cpp
#include "net/Http.h"

HttpRequestDesc desc;
desc.url = "https://backend.example.com/Now";
desc.timeout = 10;
Http::send(desc, [this](const HttpResponse& r) {
    if (r.ok) Log::print("now: %s", std::string(r.body.begin(), r.body.end()).c_str());
}, {}, AsyncOwners::fromScript(this));   // cancelled with this script (or fromEntity(getScene(), getEntity()))
```

`HttpRequestDesc` has `method`, `url`, `headers`, `query`, `body`, `timeout`, `connectTimeout`,
`maxRedirects`, `verifyTls`, `responseType` (`Text`, `Binary`, `Json`, `Texture`, `File`),
`filePath`, `maxBodySize`, `resume`, `keepPartial`; `Http::send` returns a
`std::shared_ptr<HttpRequestHandle>` (`state()`, `isDone()`, `progress()`, `cancel()`,
`response()`). Callbacks run at the same point as Lua's. Other engine work that finishes on
another thread uses the same delivery: `MainThreadQueue::post(task)` (engine/core/thread)
runs `task` on the main thread before the next `onUpdate`, and `AsyncOwners` (engine/core/script)
gives it the same owner rules.

## Live connections from Lua

Use `WebSocket.connect` for one client protocol on all six targets. The game can handle
messages with Lua alone in a prebuilt player. The server must already understand the chosen
transport and message format. Check `Network.capabilities()` at run time, especially on HTML5.

```lua
self.link = WebSocket.connect("wss://game.example/play", {
    owner = self,
    protocols = {"match.v1"},
    query = {region = "eu"},
    reconnectAttempts = 4,
    onOpen = function(s)
        local queued, why = s:send(Json.encode({action = "join", room = self.room}))
        if not queued then Log.warn(why) end
    end,
    onMessage = function(bytes, binary, s)
        if binary then self:readSnapshot(bytes) else self:readEvent(Json.decode(bytes)) end
    end,
    onReconnect = function(attempt, delay, s) self.nextAttempt = Network.time() + delay end,
    onError = function(code, message, s)
        if s.handshakeStatus == 403 then self.joinDenied = true end
        Log.warn(code .. " " .. message)
    end,
    onClose = function(code, reason, clean, s) self.link = nil end
})
```

All connect calls return a `NetworkSocket` immediately. Send after `onOpen`. You can also assign
the handlers on the socket or clear them with `nil`. Pass `owner = self` to release the connection
silently with the script. `owner = document` works from HTML UI. A socket without an owner
stays active even if you drop the Lua variable. Close it explicitly.

- `WebSocket.connect(url [, options])` takes `ws://` or `wss://`. The plain HTTP project setting
  also governs `ws://`. Specify `protocols` in preference order and `query` as for HTTP. Native
  clients accept `headers`, including repeated fields and a single Host override. TLS still
  verifies the URL host. The handshake owns Upgrade, Connection, Content-Length,
  Transfer-Encoding and Sec-WebSocket-*. Pass the same `cookieJar` to `Http.get` and
  `WebSocket.connect` to reuse cookies for the URL's HTTP or HTTPS origin. Each native
  connection attempt reads the jar unless you supplied Cookie. A successful upgrade stores
  Set-Cookie fields before `onOpen`.
  Browser WebSockets only accept the URL and subprotocols. Custom headers or control pings
  there result in `unsupported`. Put application heartbeats in the message protocol.
- `Tcp.connect(host, port [, options])` handles a native byte stream. Set `tls = true` for
  certificate and hostname verification. A read can split one write or combine several.
  Use a length prefix or another framing rule. You control the bytes sent to a custom protocol.
- `Udp.connect(host, port [, options])` sends and receives individual datagrams for one peer.
  Native `Udp.open({localAddress = "0.0.0.0", localPort = 9000})` accepts multiple sources.
  Use `s:sendTo(host, port, bytes)` on that socket. The last two arguments of `onMessage` give
  the sender's address and port for datagrams. Check `s.maxDatagramSize` after opening.
  Raw UDP and plain TCP provide no confidentiality.
- `WebTransport.connect("https://game.example/play" [, options])` is browser-only. It defaults
  to datagrams with `requireUnreliable = true`. Set `datagrams = false` for one bidirectional
  byte stream. `congestionControl` accepts `"default"`, `"low-latency"` or `"throughput"`.
  `allowPooling` defaults to false. With pooling off you can specify `serverCertificateHashes`
  as SHA-256 certificate hashes in hex, subject to the browser's certificate rules.
  Check `webTransportHeaders` and `webTransportProtocols` before using those options.
  The browser filters WebTransport headers like Fetch. Fields it blocks, such as
  `Accept-Encoding`, return `unsupported` before connecting. For `WT-Available-Protocols`,
  use the `protocols` array. Read the selected protocol from `s.protocol` and the response
  headers exposed by the browser from `s.headers` or `s.headerList`.

HTML5 has no raw TCP or UDP sockets. Provide a compatible secure endpoint in `webTransportUrl`
or `webSocketUrl` on `Tcp.connect` or `Udp.connect`. When raw sockets are unavailable the engine
chooses WebTransport first if supported and configured, otherwise the supplied WebSocket.
`serverCertificateHashes` applies only to the WebTransport endpoint. A browser without
WebTransport uses its normal certificate checks for the separate `wss://` endpoint.
A failed handshake reports the error without trying another endpoint.
A WebSocket carries reliable, ordered messages even
when used for snapshots. It cannot reach an ordinary UDP port. The fallback endpoints need
to accept the game's binary messages. With neither alternative the socket reports `unsupported`.
The actual transport is `s.transport`.

### Sending, limits and callbacks

`s:send(data [, binary])` defaults to UTF-8 text for a direct WebSocket and bytes for other
connections. `s:sendBinary(bytes)` preserves every byte, including zero. Use `string.pack` and
`string.unpack` for binary layouts. On success a send returns true when queued. On failure it
returns `false, reason` such as `not_open`, `invalid_utf8`, `invalid_address`, `too_large` or
`backpressure`. Keep a rejected reliable message for later or discard a stale snapshot.
`s.bufferedAmount` reports pending bytes. Each direction has limits of `maxPendingBytes`
(16 MiB) and `maxPendingMessages` (1024). An overflowing input queue ends the connection with
`backpressure`. `maxMessageSize` defaults to 8 MiB.

`s:ping([bytes])` sends a native WebSocket control ping of up to 125 bytes. The engine responds
to pings automatically. Use `onPing(bytes, s)` and `onPong(bytes, s)` to observe them.
`pingInterval` defaults to 0 (off) and `pongTimeout` to 10 seconds. `onUpdate(now, s)` runs once
per frame while open. Its clock is `Network.time()` in monotonic seconds.

`s:close([code, reason])` requests an orderly close, default code 1000. Use a UTF-8 reason
up to 123 bytes and code 1000 or 3000–4999 across platforms. `s:abort()` drops pending data.
`Network.closeAll()` closes all sockets. State is `connecting`, `open`, `reconnecting`, `closing`
or `closed`. Check `s.state`, `s:isOpen()`, `s:isDone()`, `s.lastError` and the negotiated
`s.protocol`. For a native WebSocket, `s.handshakeStatus`, `s.headers` and `s.headerList` give
the upgrade response even in `onError` after a refusal. Status is 0 when unavailable. Addresses and ports
are `localAddress`, `localPort`, `remoteAddress`, `remotePort` where available.

Times are seconds. `connectTimeout` defaults to 15, `writeTimeout` to 30, `closeTimeout` to 5
and `idleTimeout` to 0 (off). `reconnectAttempts` defaults to 0, or use -1 for no limit.
A connection, DNS, timeout, network or offline error calls `onError`, then `onReconnect` if
another attempt is available. The initial `reconnectDelay` is 0.5, `reconnectFactor` is 2 and
`reconnectMaxDelay` is 30. Rejoin the match in `onOpen` on each connection. In-flight data is
discarded. `onClose` runs at the end of the last attempt.

Native socket options include `family` (0 auto, 4 IPv4, 6 IPv6), `localAddress`, `localPort`,
`sendBufferSize`, `receiveBufferSize`, TCP `noDelay` and `keepAlive`, UDP `broadcast`,
`multicastGroup` and `multicastTtl`. OS, TLS provider and local network permissions apply.

### Local matches and device discovery

For multicast discovery, bind a port with `Udp.open` and give the group and interface
separately. Leave `localAddress` unset to receive group packets on the wildcard address.
Select the IPv4 adapter with `multicastInterface` or the IPv6 adapter with
`multicastInterfaceIndex`. Omitting both lets the OS choose. `multicastLoop` defaults to
true. Set `multicastTtl` to 0 for local testing, or 1 for the local subnet.

For a game that connects to other devices on the LAN, declare the permissions it uses.

- On Android 17 and later, games targeting API 37 or later need `access_local_network` in
  `android.permissions`. Call `Network.requestLocalNetworkPermission()` when the player chooses
  a local match. While the result is `"pending"`, check `Network.localNetworkPermission()` on
  later frames. Proceed on `"granted"` or `"not_required"`. Before requesting, the state can
  be `"not_requested"`. Handle `"denied"`, `"not_declared"` and `"unavailable"` in the UI.
  Add `change_wifi_multicast_state` for Wi-Fi multicast. Each `Udp.open` with a
  `multicastGroup` then holds a Wi-Fi multicast lock until its worker exits.
- On Apple platforms, set `NSLocalNetworkUsageDescription` in `ios.plist_entries` and
  `macos.plist_entries` to explain why the game needs local connections. For iOS multicast
  or broadcast, obtain the multicast entitlement from Apple and add
  `<key>com.apple.developer.networking.multicast</key><true/>` to `ios.entitlements_xml`.
  The macOS Xcode export enables outgoing connections for detected network clients and
  incoming connections for UDP. The sandbox checks both directions for UDP.
- Both permission functions return `"system"` on Apple platforms and in browsers. The system
  handles prompts when a connection needs access. Handle connection errors if the player
  declines. Windows and Linux return `"not_required"`.

### Multiplayer channels

`Network.peer(socket [, options])` takes over `onMessage` and `onUpdate` on a dedicated
connecting or connected socket. Both endpoints must implement the packet format below.
For a server with its own protocol, use the socket directly.

```lua
local link = Udp.connect("game.example", 9000, {
    owner = self,
    webTransportUrl = "https://game.example/match",
    webSocketUrl = "wss://game.example/match"
})
self.match = Network.peer(link, {
    onOpen = function(peer)
        local ok, seq = peer:send(1, "ready", true)
        if not ok then Log.warn(seq) end
    end,
    onMessage = function(channel, bytes, reliable, peer, sequence)
        if channel == 2 and #bytes == 8 then
            local x, y = string.unpack(">ff", bytes)
            self:applyPosition(x, y)
        end
    end,
    onError = function(code, message) Log.warn(code .. " " .. message) end
})
-- On a later update while connected, let a newer position supersede older snapshots.
-- self.match:send(2, string.pack(">ff", x, y), false)
```

`peer:send(channel, value [, reliable])` returns `true, sequence` or `false, reason`.
Use independent channels in 0..65535. Reliable delivery defaults to true and preserves order
per channel. False accepts newer snapshots and drops stale or repeated ones. Custom codecs
are `encode(value, channel, reliable)` returning bytes and `decode(bytes, channel, reliable)`.
`peer:ping()`, `onPong(seconds, peer)` and `peer:getStats()` expose `roundTripTime`, `jitter`
in seconds, `packetLoss` as a fraction of completed probes, `unreliableLost` as gaps in snapshot
sequences, `pending`, `pendingBytes`, `duplicates` and `retransmissions`. `pingInterval` defaults
to 1 second (0 disables probes), `pingTimeout` to 5. `peer:close()` closes `peer.socket`.
When the remote stream ends partway through a packet, the peer reports `protocol` and
calls `onClose` with code 1002 and `clean = false`. Use `peer:close()` to stop reading locally.

Default limits are `windowSize = 256`, `maxChannels = 256`, `maxPendingBytes = 4194304`,
`maxMessageSize = 1048576`. A datagram must also fit its transport, including the header.
Reliable datagrams use acknowledgements and retry after at least `resendDelay` (0.15 s),
adjusted for round trips and jitter. The delay doubles up to `resendMaxDelay` (2 s). After
`maxRetries` (10) the peer reports `delivery_timeout` and closes. A new connection starts
a new sequence space.

The 14-byte header is `string.pack(">c2BBI2I4I4", "JP", 1, kind, channel, sequence, #payload)`
followed by the payload. All integers are unsigned, big-endian. Sequences start at 1 per
direction, channel and data kind, wrapping at 2^32. One datagram or binary WebSocket message
holds one packet. Streams use the length to separate packets. Kind 0 is a snapshot, 1 ordered
data, 2 an acknowledgement echoing channel and sequence, 3 a ping and 4 its pong on channel 0.
Kinds 2–4 have empty payloads. Acknowledge ordered datagrams, including duplicates. Reliable
streams and WebSockets need no packet acknowledgements.

## Platforms

- **Web**: requests are the browser's `fetch()`, so **CORS** applies: a server of another origin
  must send `Access-Control-Allow-Origin` or the request fails with `network` ("network error or
  CORS refused"). The browser sets `Cookie`, `Referer` and other reserved fields. A request
  header overrides `Http.userAgent` where Fetch allows a custom `User-Agent`. Use
  `strictHeaders = true` to get `unsupported` when the browser filters the requested field.
  The browser always checks certificates (`verifyTls` is ignored).
  `redirects = false` gives `redirect_blocked`; a numeric hop limit is the browser's (20).
  A download waits for the saved files to be restored (`System.isUserDataLoaded()`) and is
  stored in IndexedDB when it completes. The page is `https://` on most hosts: browsers block
  `http://` requests from it (mixed content) whatever the setting.
- **Android**: the export adds the INTERNET permission (with ACCESS_NETWORK_STATE, so a failure
  without a network reads `offline`) for networking calls in Lua, HTML UI scripts and C++.
  The scan recognizes `Http`, `Network`, `WebSocket`, `Tcp`, `Udp` and `WebTransport` in Lua.
  Project Settings > Android > **Internet Access** `Require`
  (`android.internet_access: "require"`) always adds it (needed when only a native plugin uses
  the network). Android 7.0 and older get the Let's Encrypt roots (ISRG Root X1/X2) added to
  their trust store. The cleartext policy follows Allow Insecure HTTP
  (`res/xml/network_security_config.xml`; localhost always allowed).
- **iOS / macOS**: App Transport Security follows Allow Insecure HTTP (`NSAllowsArbitraryLoads`
  when on, else `NSAllowsLocalNetworking` for localhost; a macOS export built without Xcode gets
  the same dictionary embedded in its executable). Requests with `verifyTls = false` use a
  session of their own, so a connection that skipped the check never serves a verified request. iOS may suspend transfers in the
  background. They can end with `network` or `timeout`, delivered after resume. The engine
  separates repeated `Set-Cookie` fields combined by NSURLSession, keeping expiry dates intact.
- **Linux**: needs the system libcurl (`libcurl.so.4` or `libcurl-gnutls.so.4`; Debian/Ubuntu
  `libcurl4`). Certificates are the distribution's.
- **Windows** uses the system certificate store. WinHTTP follows the system proxy. Direct
  HTTP/1.1 uses Schannel for TLS. Under Wine, if an HTTPS response ends only by closing the
  connection, Lua can receive the bytes and then report `network`. Use `Content-Length` or
  chunked transfer coding on the server, or set `http1 = false` to use WinHTTP in Lua.

## Testing (editor and MCP)

- **Offline**: the Game view toolbar's Network button (wifi icon) > Offline (simulated), or MCP
  `configure_game_view {network: "offline"}` (works while playing): HTTP requests and socket connections to a host
  other than localhost fail with `offline`, including active connections.
  Bind `Udp.open` explicitly to `127.0.0.1` or `::1` to keep testing locally. In offline mode
  `sendTo` rejects external destinations and wildcard listeners close.
  Editor only, never in builds; back to Online when the editor restarts.
- **A local server**: plain `http://127.0.0.1:<port>/` and `http://localhost` always work, e.g.
  `python3 -m http.server 8000` in a folder.
- **`get_play_state`** has an `http` block while playing: `active`, `queued`, `finished`,
  `failed`, `cancelled`, `offline` and `last_failures` (the last 5: `method`, `url`, `status`,
  `error_code`, `error`). `Http.logFailures = true` logs each failure to the Console.
- The Game view's Network menu shows HTTP and socket counts and socket bytes in each direction.
  `get_play_state.network` reports active sockets, opens, closes, failures, reconnections and
  bytes sent and received. From Lua use `Network.getStats()` and `s:getStats()` for an individual
  socket. Sent counts measure data accepted for sending, without transport overhead.
- Stopping Play ends requests and sockets silently.

## Unity -> JasperEngine

| Unity | JasperEngine |
|---|---|
| `UnityWebRequest.Get(url)` + `SendWebRequest()` | `Http.get(url, callback)` |
| `UnityWebRequest.Post / Put / Delete / Head` | `Http.post(url, body, cb)` / `Http.put` / `Http.delete` / `Http.head` |
| `new UnityWebRequest(url, method)` | `Http.request{url = url, method = method, onComplete = cb}` |
| `SetRequestHeader(name, value)` | `options.headers = {[name] = value}` |
| `timeout` (seconds) | `options.timeout` (seconds) |
| `redirectLimit` | `options.redirects` |
| `certificateHandler` (accept all) | `options.verifyTls = false` |
| `DownloadHandlerBuffer.text` / `.data` | `res.body` |
| `DownloadHandlerFile` | `Http.download(url, "data://...")` |
| `DownloadHandlerTexture` / `UnityWebRequestTexture.GetTexture` + `Sprite.Create` | `Http.getTexture(url, cb)`, `image:setTexture(res.url, res.textureData)` |
| `downloadProgress` | `req.progress`, `options.onProgress` |
| `Abort()` | `req:cancel()` |
| `result` / `error` / `responseCode` | `res.ok` + `res.errorCode`, `res.error`, `res.status` |
| `GetResponseHeader(name)` | `res:header(name)` |
| `yield return www.SendWebRequest()` | `Coroutine.waitFor(req)` (coroutines), then `req.response` |
| `UnityWebRequest.EscapeURL` / `UnEscapeURL` | `Http.encodeUrl` / `Http.decodeUrl` |
| Player setting *Internet Access* | `android.internet_access` (`auto` / `require`) |
| Player setting *Allow downloads over HTTP* | `player.allow_insecure_http` |
