"""HTTP client (spec 2026-10-31-http section 9, MCP e2e): a played Lua script GETs JSON, POSTs a
table, downloads a file and loads a texture into an Image from a local Python HTTP server
(127.0.0.1, so plain http is allowed); eval_lua reads the results, the screenshot shows the
downloaded image, get_play_state has the http block, configure_game_view {network: "offline"}
makes requests fail with "offline", stopping Play while a slow request runs leaves no error and
no late callback, and set_project_settings round-trips player.allow_insecure_http and
android.internet_access. No internet is needed."""

from __future__ import annotations

import asyncio
import base64
import hashlib
import json
import ssl
import struct
import subprocess
import tempfile
import threading
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from harness import Editor
from htmlui_pixels import decode_png

EDITOR = {"create": True, "name": "Http Test"}
CI = True


def solid_png(width: int, height: int, rgb: tuple[int, int, int]) -> bytes:
    raw = b"".join(b"\x00" + bytes(rgb) * width for _ in range(height))

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


PNG = solid_png(64, 64, (255, 0, 0))
BLOB = bytes(i % 251 for i in range(200_000))


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def send(self, status: int, body: bytes, content_type: str = "text/plain"):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            self.wfile.write(b"\xef\xbb\xbf: hello\r\nid: 9\revent: score\ndata: 1\r\ndata: 2\r\n\r\n")
            self.wfile.flush()
            # The Lua reader must see the first event before the response is closed.
            self.server.release.wait()
            self.wfile.write(b"data: done\n\ndata: unfinished")
        elif self.path == "/retry":
            self.server.tries += 1
            self.send(503 if self.server.tries == 1 else 200, b"again")
        elif self.path == "/cookies":
            self.send_response(200)
            self.send_header("Set-Cookie", "theme=dark; Path=/")
            self.send_header("Set-Cookie", "other=x; Path=/other")
            self.end_headers()
            self.wfile.write(self.headers.get("Cookie", "").encode())
        elif (self.path in ("/play?a=1&a=2", "/resume", "/oversize", "/bad-text", "/session")
              and self.headers.get("Upgrade", "").lower() == "websocket"):
            self.websocket()
        elif self.path == "/json":
            self.send(200, b'{"name":"jasper","coins":7,"list":[1,2,3]}', "application/json")
        elif self.path == "/icon.png":
            self.send(200, PNG, "image/png")
        elif self.path == "/blob.bin":
            self.send(200, BLOB, "application/octet-stream")
        elif self.path.startswith("/slow"):
            self.server.loop.call_soon_threadsafe(self.server.slow_started.set)
            self.server.release.wait()
            try:
                self.send(200, b"late")
            except OSError:
                pass  # Stop closed the socket
            finally:
                self.server.loop.call_soon_threadsafe(self.server.slow_done.set)
        else:
            self.send(404, b"no " + self.path.encode())

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(length)
        echo = {"method": "POST", "content_type": self.headers.get("Content-Type", ""), "body": body.decode("utf-8", "replace")}
        self.send(200, json.dumps(echo).encode(), "application/json")

    def do_CUSTOM(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.send(200, json.dumps([self.path, self.headers["X-Game"], self.headers["Content-Type"],
                                  body.decode("latin-1")]).encode(), "application/json")

    def websocket(self):
        if self.path == "/session" and (self.headers.get_all("Host") != ["match.example:8443"] or
                                        self.headers.get_all("Cookie") != ["theme=dark"] or
                                        self.headers.get_all("X-Tag") != ["a", "b"]):
            self.send_response(403)
            self.send_header("X-Reason", "join")
            self.end_headers()
            return
        if self.headers.get("X-Game") != "test" or self.headers.get("Sec-WebSocket-Protocol") != "game":
            self.send(400, b"missing WebSocket options")
            return
        key = self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        accept = base64.b64encode(hashlib.sha1(key.encode()).digest())
        greeting = b"\x01\x02he\x89\x01?\x80\x03llo"
        if self.path == "/resume":
            self.server.upgrades += 1
            greeting = b""
        elif self.path == "/oversize":
            greeting = b"\x02\x03abc\x80\x03def"
        elif self.path == "/bad-text":
            greeting = b"\x81\x01\xff"
        cookie = b"Set-Cookie: theme=light; Path=/\r\n" if self.path == "/session" else b""
        self.wfile.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" + cookie +
                         b"X-Game-Mode: duel\r\nSec-WebSocket-Protocol: game\r\nSec-WebSocket-Accept: " + accept + b"\r\n\r\n" + greeting)
        if self.path == "/resume" and self.server.upgrades == 1:
            return  # abrupt EOF after a successful handshake
        self.connection.settimeout(10)
        while True:
            header = self.rfile.read(2)
            if len(header) != 2 or not (header[1] & 128):
                return
            length = header[1] & 127
            if length >= 126:
                length = int.from_bytes(self.rfile.read(2 if length == 126 else 8), "big")
            if length > 1 << 20:
                return
            mask = self.rfile.read(4)
            if len(mask) != 4:
                return
            data = bytes(b ^ mask[i % 4] for i, b in enumerate(self.rfile.read(length)))
            opcode = header[0] & 15
            if opcode == 10:
                self.server.pong = data
                continue
            if opcode == 9:
                opcode = 10
            size = bytes([length]) if length < 126 else (b"\x7e" + struct.pack(">H", length)
                                                         if length <= 65535 else b"\x7f" + struct.pack(">Q", length))
            # Browsers may split a single binary send across continuation frames.
            fin = header[0] & 0x80
            self.wfile.write(bytes([fin | opcode]) + size + data)
            if opcode == 8:
                return


def start_server() -> tuple[ThreadingHTTPServer, str]:
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    server.loop = asyncio.get_running_loop()
    server.slow_started = asyncio.Event()
    server.release = threading.Event()
    server.slow_done = asyncio.Event()
    server.tries = 0
    server.upgrades = 0
    server.pong = None
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, f"http://127.0.0.1:{server.server_address[1]}"


PROBE = """---@class HttpProbe : ScriptInstance
local HttpProbe = { properties = {} }

function HttpProbe:init()
    local base = "%(base)s"
    httpDone = false
    httpResults = {}
    local pending = 4
    local function done()
        pending = pending - 1
        if pending == 0 then httpDone = true end
    end
    local image = Image(self.scene, self.entity)
    image:setSize(300, 300)
    Http.get(base .. "/json", {responseType = "json", owner = self}, function(res)
        httpResults.json = res.ok and res.data.name .. ":" .. res.data.coins .. ":" .. #res.data.list or res.error
        done()
    end)
    Http.post(base .. "/echo", {player = "p1", score = 3}, {owner = self}, function(res)
        local echo = res:json()
        httpResults.post = res.ok and echo.content_type .. "|" .. echo.body or res.error
        done()
    end)
    Http.download(base .. "/blob.bin", "data://downloads/blob.bin", {owner = self, onProgress = function(req, got, total)
        httpResults.progress = got .. "/" .. total
    end}, function(res)
        httpResults.download = res.ok and res.file .. ":" .. res.bytesReceived or res.error
        done()
    end)
    Http.getTexture(base .. "/icon.png", {owner = self}, function(res)
        if res.ok then image:setTexture(res.url, res.textureData) end
        httpResults.texture = res.ok and res.textureData:getWidth() .. "x" .. res.textureData:getHeight() or res.error
        done()
    end)
end

return HttpProbe
"""


async def lua(ed: Editor, code: str, **args):
    return (await ed.call("eval_lua", code=code, **args))["values"]


async def test_project_settings_keys(ed: Editor):
    ed.require_tools("get_project_settings", "set_project_settings")
    got = (await ed.call("get_project_settings", keys=["player.allow_insecure_http", "android.internet_access"]))["settings"]
    ed.check_eq(got, {"player.allow_insecure_http": False, "android.internet_access": "auto"})
    await ed.call("set_project_settings", values={"player.allow_insecure_http": True, "android.internet_access": "require"})
    got = (await ed.call("get_project_settings", keys=["player.allow_insecure_http", "android.internet_access"]))["settings"]
    ed.check_eq(got, {"player.allow_insecure_http": True, "android.internet_access": "require"})
    await ed.check_error("set_project_settings", values={"android.internet_access": "always"}, contains="require")
    await ed.call("save_project")
    project_yaml = (ed.project / "project.yaml").read_text()
    ed.check_in("allowInsecureHttp: true", project_yaml)
    ed.check_in("internetAccess: require", project_yaml)
    await ed.call("set_project_settings", values={"player.allow_insecure_http": False, "android.internet_access": "auto"})
    await ed.call("save_project")
    project_yaml = (ed.project / "project.yaml").read_text()
    ed.check("allowInsecureHttp" not in project_yaml and "internetAccess" not in project_yaml, "defaults are omitted")


async def test_play_requests_offline_and_stop(ed: Editor):
    ed.require_tools("play", "wait", "eval_lua", "configure_game_view", "get_play_state", "create_script")
    server, base = start_server()
    try:
        made = await ed.call("create_scene", name="HttpMain", type="2D", path="scenes/HttpMain")
        scene = made["scene"]["id"]
        ent = await ed.call("create_entity", scene=scene, type="image", name="Icon")
        await ed.call("create_script", kind="lua", name="HttpProbe", content=PROBE % {"base": base}, scene=scene,
                      entity=ent["entity_id"])
        await ed.call("save_scene", scene=scene)
        cursor = (await ed.call("read_console", limit=1))["next_cursor"]

        view = await ed.call("configure_game_view")
        ed.check_eq(view["network"], "online")

        await ed.call("play", action="start", scene=scene)
        try:
            waited = await ed.call("wait", **{"until": "httpDone", "timeout_seconds": 30})
            ed.check_eq(waited.get("reason"), "condition", f"{waited}")
            results = (await lua(ed, "return Json.encode(httpResults)"))[0]
            results = json.loads(results)
            ed.check_eq(results["json"], "jasper:7:3")
            ed.check_eq(results["post"], 'application/json|{"player":"p1","score":3}')
            ed.check_eq(results["download"], "data://downloads/blob.bin:200000")
            ed.check_eq(results["progress"], "200000/200000")
            ed.check_eq(results["texture"], "64x64")
            downloaded = ed.project / ".jasperengine" / "user" / "rundata" / "downloads" / "blob.bin"
            ed.check_eq(downloaded.read_bytes(), BLOB, "the downloaded file")
            ed.check(not downloaded.with_name("blob.bin.part").exists(), "no .part left")

            state = await ed.call("get_play_state")
            http = state.get("http")
            ed.check(isinstance(http, dict), f"get_play_state has http: {state}")
            ed.check_eq((http["finished"], http["failed"], http["active"], http["offline"]), (4, 0, 0, False))

            # the downloaded texture is on screen
            await ed.call("wait", frames=5)
            width, height, channels, rows = decode_png(await ed.screenshot("game"))
            red = sum(1 for y in range(0, height, 4) for x in range(0, width, 4)
                      if rows[y][x * channels] > 200 and rows[y][x * channels + 1] < 60 and rows[y][x * channels + 2] < 60)
            ed.check(red > 50, f"the red icon is drawn ({red} red samples)")

            # offline simulation, while playing
            off = await ed.call("configure_game_view", network="offline")
            ed.check_eq(off["network"], "offline")
            ed.check_in("network", off["changed"])
            await lua(ed, "offlineCode = nil; localOk = nil; tried = {}\n"
                          "Http.get('https://example.invalid/x', {retryCount=2, retryDelay=0, "
                          "onRetry=function(r) tried[#tried+1]=r.attempts end}, "
                          "function(r) offlineCode = r.errorCode; totalAttempts=r.attempts end)\n"
                          f"Http.get('{base}/json', function(r) localOk = r.ok end)")
            await ed.call("wait", **{"until": "offlineCode ~= nil and localOk ~= nil", "timeout_seconds": 15})
            ed.check_eq(await lua(ed, "return offlineCode, localOk"), ["offline", True])
            ed.check_eq(await lua(ed, "return table.concat(tried,','), totalAttempts"), ["1,2", 3])
            http = (await ed.call("get_play_state"))["http"]
            ed.check_eq(http["offline"], True)
            ed.check_eq(http["last_failures"][-1]["error_code"], "offline")
            ed.check_eq(http["last_failures"][-1]["url"], "https://example.invalid/x")
            await ed.call("configure_game_view", network="online")

            # plain http to another host is refused (player.allow_insecure_http is off)
            await lua(ed, "insecureCode = nil; Http.get('http://example.invalid/', function(r) insecureCode = r.errorCode end)")
            await ed.call("wait", **{"until": "insecureCode ~= nil", "timeout_seconds": 15})
            ed.check_eq(await lua(ed, "return insecureCode"), ["insecure_http"])

            # a slow request when Play stops: its callback never runs
            await lua(ed, f"Http.get('{base}/slow', function(r) error('late http callback after stop') end)")
            await server.slow_started.wait()
            ed.check_eq((await ed.call("get_play_state"))["http"]["active"], 1)
        finally:
            await ed.call("play", action="stop")
        server.release.set()
        await server.slow_done.wait()
        errors = (await ed.call("read_console", since=cursor, types=["error"]))["entries"]
        ed.check(not errors, f"no error, no late callback: {errors}")

        # the next Play starts clean
        await ed.call("play", action="start", scene=scene)
        try:
            await ed.call("wait", **{"until": "httpDone", "timeout_seconds": 30})
            http = (await ed.call("get_play_state"))["http"]
            ed.check_eq((http["finished"], http["failed"], http["cancelled"]), (4, 0, 0))
        finally:
            await ed.call("play", action="stop")
        errors = (await ed.call("read_console", since=cursor, types=["error"]))["entries"]
        ed.check(not errors, f"unexpected errors: {errors}")
    finally:
        server.release.set()
        server.shutdown()
        server.server_close()


POLICY = """---@class PolicyProbe : ScriptInstance
local PolicyProbe = { properties = {} }

function PolicyProbe:init()
    policyCode = nil
    -- sent from init: the project's plain-HTTP policy is already the one of this Play
    Http.get("http://example.invalid/", {timeout = 5, owner = self}, function(res) policyCode = res.errorCode end)
end

return PolicyProbe
"""


async def test_policy_applies_before_init(ed: Editor):
    ed.require_tools("play", "wait", "eval_lua", "create_script", "set_project_settings")
    made = await ed.call("create_scene", name="PolicyMain", type="2D", path="scenes/PolicyMain")
    scene = made["scene"]["id"]
    ent = await ed.call("create_entity", scene=scene, type="empty", name="Probe")
    await ed.call("create_script", kind="lua", name="PolicyProbe", content=POLICY, scene=scene, entity=ent["entity_id"])
    await ed.call("save_scene", scene=scene)

    async def play_code() -> str:
        await ed.call("play", action="start", scene=scene)
        try:
            await ed.call("wait", **{"until": "policyCode ~= nil", "timeout_seconds": 20})
            return (await lua(ed, "return policyCode"))[0]
        finally:
            await ed.call("play", action="stop")

    await ed.call("set_project_settings", values={"player.allow_insecure_http": True})
    try:
        # allowed: the request goes out (example.invalid does not resolve), it is not refused
        code = await play_code()
        ed.check(code not in ("insecure_http", ""), f"allowed on the first Play: {code}")
        await ed.call("set_project_settings", values={"player.allow_insecure_http": False})
        ed.check_eq(await play_code(), "insecure_http", "refused after turning it off")
        await ed.call("set_project_settings", values={"player.allow_insecure_http": True})
        code = await play_code()
        ed.check(code not in ("insecure_http", ""), f"allowed again: {code}")
    finally:
        await ed.call("set_project_settings", values={"player.allow_insecure_http": False})


async def test_custom_http_and_live_stream(ed: Editor):
    ed.require_tools("play", "wait", "eval_lua")
    server, base = start_server()
    try:
        made = await ed.call("create_scene", name="Streaming", type="2D", path="scenes/Streaming")
        await ed.call("play", action="start", scene=made["scene"]["id"])
        try:
            await lua(ed, r'''
                local base = "%s"
                stream = { events={}, bytes="", attempts={} }
                Http.request{
                    url=base .. "/upload", method="CUSTOM", query={{"tag","a b"},{"tag",2}},
                    headers={{"X-Game","client"}}, boundary="TestBoundary",
                    multipart={{name="key",value="abc"}, {name="file",filename="save.dat",
                        contentType="application/octet-stream", data="a\0b", headers={["X-Part"]="123"}}},
                    responseType="json", onComplete=function(r) stream.upload = r.data or r.error end
                }
                Http.get(base .. "/retry", { retryCount=1, retryDelay=0, retryStatuses={503},
                    onRetry=function(r,delay,req) table.insert(stream.attempts,r.status) end
                }, function(r) stream.retry = {r.status, r.attempts} end)
                local jar = Http.newCookieJar()
                Http.get(base .. "/cookies", {cookieJar=jar}, function(r)
                    stream.cookies = r:headerValues("Set-Cookie")
                    Http.get(base .. "/cookies", {cookieJar=jar}, function(c) stream.sent = c.body end)
                end)
                Http.get(base .. "/events", {
                    onHeaders=function(status,headers,url,req) stream.type = headers["content-type"] end,
                    onChunk=function(bytes,req) stream.bytes = stream.bytes .. bytes end,
                    onEvent=function(e,req) table.insert(stream.events, {e.event,e.id,e.data}) end
                },function(r) stream.complete = {r.ok, #r.body, r.bytesReceived} end)
            ''' % base)
            await ed.call("wait", **{"until": "#stream.events > 0 or stream.complete ~= nil", "timeout_seconds": 10})
            ed.check_eq(await lua(ed, "return #stream.events, stream.complete == nil"), [1, True])
            server.release.set()
            await ed.call("wait", **{"until": "stream.complete and stream.sent and stream.retry and stream.upload ~= nil",
                                     "timeout_seconds": 10})
            values = json.loads((await lua(ed, "return Json.encode(stream)"))[0])
            ed.check_eq(values["upload"][:3], ["/upload?tag=a%20b&tag=2", "client", "multipart/form-data; boundary=TestBoundary"])
            ed.check_in('name="file"; filename="save.dat"', values["upload"][3])
            ed.check_in("X-Part: 123\r\n", values["upload"][3])
            ed.check_in("\r\n\r\na\x00b\r\n--TestBoundary--\r\n", values["upload"][3])
            ed.check_eq(values["type"], "text/event-stream")
            ed.check_eq(values["events"], [["score", "9", "1\n2"], ["message", "9", "done"]])
            ed.check_eq(values["complete"], [True, 0, len(values["bytes"].encode())])
            ed.check_eq(values["retry"], [200, 2])
            ed.check_eq(values["attempts"], [503])
            ed.check_eq(values["cookies"], ["theme=dark; Path=/", "other=x; Path=/other"])
            ed.check_eq(values["sent"], "theme=dark")
            ed.check_eq(await lua(ed, "local s=Http.getStats(); return s.finished,s.retries,s.active"), [5, 1, 0])
        finally:
            await ed.call("play", action="stop")
    finally:
        server.release.set()
        server.shutdown()
        server.server_close()


async def test_exact_http1(ed: Editor):
    """Inspect the actual HTTP/1.1 bytes, before a request parser can normalize the fields."""
    ed.require_tools("play", "wait", "eval_lua")
    received = {}

    async def serve(reader, writer):
        try:
            head = await reader.readuntil(b"\r\n\r\n")
            path = head.split(b" ")[1]
            received[path] = head
            if path == b"/upload" and b"Transfer-Encoding: chunked" in head:
                received[path] += await reader.readuntil(b"\r\n0\r\n\r\n")
            if path == b"/short":
                writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nabc")
            else:
                writer.write(b"HTTP/1.1 103 Early Hints\r\nX-Stage: early\r\n\r\n"
                             b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nX-Stage: 1\r\nX-Stage: 2\r\n\r\n"
                             b"2;part=one\r\na\x00\r\n1\r\nb\r\n0\r\nX-End: yes\r\n\r\n")
            await writer.drain()
        finally:
            writer.close()

    server = await asyncio.start_server(serve, "127.0.0.1", 0)
    try:
        made = await ed.call("create_scene", name="ExactHttp", type="2D", path="scenes/ExactHttp")
        await ed.call("play", action="start", scene=made["scene"]["id"])
        try:
            await lua(ed, r'''
                local base="http://127.0.0.1:%d"
                exact={}
                Http.request{
                    url=base.."/upload", http1=true, method="myVerb", preserveMethodCase=true,
                    headers={{"Host","match.local"},{"X-Key","one"},{"x-Key","two"},{"Accept-Encoding","identity"},
                             {"Connection","close"},{"Transfer-Encoding","chunked"}},
                    body="a\0b", onComplete=function(r)
                        exact.data = r.ok and r.body=="a\0b" and table.concat(r:headerValues("x-stage"))=="12" or false
                    end
                }
                Http.get(base.."/short", {http1=true}, function(r) exact.short=r.errorCode end)
                Http.post(base.."/bad","abc",{http1=true,headers={["Content-Length"]="4"}},
                    function(r) exact.length=r.errorCode end)
            ''' % server.sockets[0].getsockname()[1])
            await ed.call("wait", **{"until": "exact.data~=nil and exact.short~=nil and exact.length~=nil", "timeout_seconds": 10})
            ed.check_eq(await lua(ed, "return exact.data,exact.short,exact.length"), [True, "network", "unsupported"])
            ed.check_eq(received[b"/upload"], b"myVerb /upload HTTP/1.1\r\nHost: match.local\r\nX-Key: one\r\n"
                        b"x-Key: two\r\nAccept-Encoding: identity\r\nConnection: close\r\nTransfer-Encoding: chunked\r\n\r\n"
                        b"3\r\na\x00b\r\n0\r\n\r\n")
            ed.check(b"/bad" not in received, "a mismatched Content-Length must fail before sending")
        finally:
            await ed.call("play", action="stop")
    finally:
        server.close()
        await server.wait_closed()


class EchoPackets(asyncio.DatagramProtocol):
    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        self.transport.sendto(data, addr)


async def echo_bytes(reader, writer):
    try:
        while data := await reader.read(8192):
            writer.write(data)
            await writer.drain()
    finally:
        writer.close()


def untrusted_server_context() -> ssl.SSLContext:
    # Serve a matching leaf without its issuer. A name match alone must never suffice.
    with tempfile.TemporaryDirectory() as folder:
        def openssl(*args):
            subprocess.run(["openssl", *args], cwd=folder, check=True, capture_output=True)

        openssl("req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                "-subj", "/CN=Jasper Test Issuer", "-keyout", "ca.key", "-out", "ca.pem")
        openssl("req", "-new", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=127.0.0.1",
                "-keyout", "leaf.key", "-out", "leaf.csr")
        root = Path(folder)
        (root / "extensions").write_text("subjectAltName=IP:127.0.0.1\nextendedKeyUsage=serverAuth\n")
        openssl("x509", "-req", "-days", "1", "-in", "leaf.csr", "-CA", "ca.pem", "-CAkey", "ca.key",
                "-set_serial", "1", "-extfile", "extensions", "-out", "leaf.pem")
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(root / "leaf.pem", root / "leaf.key")
        return context


async def check_untrusted_issuer(ed: Editor):
    received = []

    async def observe(reader, writer):
        try:
            if await reader.read(1):
                received.append("client sent application data")
        except ConnectionError:
            pass
        finally:
            writer.close()

    context = await asyncio.to_thread(untrusted_server_context)
    async with await asyncio.start_server(observe, "127.0.0.1", 0, ssl=context) as server:
        await lua(ed, '''
            untrusted = {}
            local port = %d
            local function options(key)
                return {tls=true, onOpen=function(s) untrusted[key]="accepted"; s:close() end,
                        onError=function(code) untrusted[key]=code end}
            end
            Tcp.connect("127.0.0.1",port,options("tcp"))
            WebSocket.connect("wss://127.0.0.1:"..port.."/",options("wss"))
            Http.get("https://127.0.0.1:"..port.."/",{http1=true},function(r)
                untrusted.http=r.ok and "accepted" or r.errorCode
            end)
        ''' % server.sockets[0].getsockname()[1])
        await ed.call("wait", **{"until": "untrusted.tcp and untrusted.wss and untrusted.http ~= nil", "timeout_seconds": 10})
        ed.check_eq(await lua(ed, "return untrusted.tcp, untrusted.wss, untrusted.http"), ["tls", "tls", "tls"])
        ed.check_eq(received, [])


async def test_client_sockets(ed: Editor):
    ed.require_tools("play", "wait", "eval_lua", "configure_game_view", "get_play_state")
    server, base = start_server()
    tcp = await asyncio.start_server(echo_bytes, "127.0.0.1", 0)
    udp, _ = await asyncio.get_running_loop().create_datagram_endpoint(EchoPackets, local_addr=("127.0.0.1", 0))
    try:
        made = await ed.call("create_scene", name="Sockets", type="2D", path="scenes/Sockets")
        await ed.call("play", action="start", scene=made["scene"]["id"])
        try:
            await lua(ed, r'''
                local caps = Network.capabilities()
                assert(caps.webSocket and caps.tcp and caps.udp and caps.http1)
                local permission = Network.localNetworkPermission()
                assert(permission=="not_required" or permission=="system")
                assert(Network.requestLocalNetworkPermission()==permission)
                sockets = {tcp=""}
                local function failed(code,reason) sockets.error = code .. " " .. reason end
                local ws=WebSocket.connect("%s/play", {
                    query={{"a",1},{"a",2}}, headers={["X-Game"]="test"}, protocols={"game"}, onError=failed
                })
                ws.onOpen=function(s)
                    sockets.protocol=s.protocol
                    assert(s:ping("test"))
                    assert(s:send("text"))
                    assert(s:sendBinary(string.rep("x",70000).."\0"))
                end
                ws.onPong=function(data) sockets.pong=data end
                ws.onMessage=function(data,binary,s)
                    if binary then
                        sockets.binary = (data == string.rep("x",70000).."\0")
                        s:close(1000,"ok")
                    else sockets.text = (sockets.text or "")..data end
                end
                ws.onClose=function(code,reason,clean) sockets.closed={code,reason,clean} end
                Tcp.connect("127.0.0.1", %d, {onError=failed,
                    onOpen=function(s) assert(s:send("a\0b")) end,
                    onMessage=function(bytes,binary,s)
                        sockets.tcp = sockets.tcp .. bytes
                        if #sockets.tcp == 3 then s:close() end
                    end})
                Udp.connect("127.0.0.1", %d, {onError=failed,
                    webTransportUrl="https://example.invalid/", serverCertificateHashes={string.rep("ab",32)},
                    onOpen=function(s) assert(s:send("z\0y")) end,
                    onMessage=function(bytes,binary,s) sockets.udp = bytes; s:close() end})
            ''' % (base.replace("http://", "ws://"), tcp.sockets[0].getsockname()[1], udp.get_extra_info("sockname")[1]))
            await ed.call("wait", **{"until": "sockets.error ~= nil or Network.getStats().active == 0",
                                     "timeout_seconds": 15})
            results = json.loads((await lua(ed, "return Json.encode(sockets)"))[0])
            ed.check_eq(results, {"closed": [1000, "ok", True], "pong": "test", "text": "hellotext",
                                  "binary": True, "protocol": "game", "tcp": "a\0b", "udp": "z\0y"})
            ed.check_eq(server.pong, b"?")
            state = (await ed.call("get_play_state"))["network"]
            ed.check_eq((state["active"], state["opened"], state["failed"]), (0, 3, 0))
            await lua(ed, r'''
                local origin = "%s"
                local url = origin:gsub("^http", "ws").."/session"
                local jar = Http.newCookieJar()
                session = {}
                WebSocket.connect(url, {onError=function(code, reason, s)
                    session.denied = {code, s.handshakeStatus, s.headers["x-reason"]}
                end})
                Http.get(origin.."/cookies", {cookieJar=jar}, function(r)
                    assert(r.ok)
                    WebSocket.connect(url, {
                        cookieJar=jar, protocols={"game"},
                        headers={{"Host","match.example:8443"},{"X-Game","test"},{"X-Tag","a"},{"X-Tag","b"}},
                        onOpen=function(s)
                            session.joined = {s.handshakeStatus, jar:get(origin)}
                            s:close()
                        end,
                        onError=function(code) session.joined = code end
                    })
                end)
            ''' % base)
            await ed.call("wait", **{"until": "session.denied and session.joined and Network.getStats().active == 0",
                                     "timeout_seconds": 10})
            ed.check_eq(json.loads((await lua(ed, "return Json.encode(session)"))[0]),
                        {"denied": ["handshake", 403, "join"], "joined": [101, "theme=light"]})
            await lua(ed, r'''
                local base = "%s"
                recovery = {opens=0, retries=0, errors=0}
                local function connect(path, size)
                    local s = WebSocket.connect(base .. path, {
                        headers={["X-Game"]="test"}, protocols={"game"}, reconnectAttempts=1,
                        reconnectDelay=0, maxMessageSize=size, maxPendingBytes=8
                    })
                    s.onError=function(code) recovery[path]=code; recovery.errors=recovery.errors+1 end
                    return s
                end
                local link = connect("/resume", 32)
                link.onOpen=function(s)
                    assert(s.protocol=="game" and s.headers["x-game-mode"]=="duel")
                    recovery.opens=recovery.opens+1
                    if recovery.opens==2 then
                        assert(not s:sendBinary("123456789") and s.lastError=="backpressure")
                        assert(not s:send("\255") and s.lastError=="invalid_utf8")
                        assert(s:send("joined"))
                    end
                end
                link.onReconnect=function(attempt,delay,s)
                    assert(attempt==1 and delay==0 and s.state=="reconnecting")
                    recovery.retries=recovery.retries+1
                end
                link.onMessage=function(data,binary,s)
                    assert(not binary and data=="joined")
                    s:close(3001,"left")
                end
                link.onClose=function(code,reason,clean,s) recovery.close={code,reason,clean,s:getStats().reconnects} end
                for _,path in ipairs({"/oversize","/bad-text"}) do
                    local s = connect(path,5)
                    s.onClose=function(code,reason,clean) recovery[path.."-closed"]={code,clean} end
                end
                local port = %d
                Udp.open({localAddress="127.0.0.1",
                    onOpen=function(s)
                        assert(s.localPort>0 and s.localAddress=="127.0.0.1" and s.maxDatagramSize>=512)
                        assert(not s:send("missing address") and s.lastError=="invalid_address")
                        assert(s:sendTo("127.0.0.1",port,"a\0b"))
                    end,
                    onMessage=function(bytes,binary,s,host,sender)
                        recovery.packet=binary and host=="127.0.0.1" and sender==port and bytes=="a\0b"
                        s:close()
                    end})
            ''' % (base.replace("http://", "ws://"), udp.get_extra_info("sockname")[1]))
            await ed.call("wait", **{"until": "Network.getStats().active == 0", "timeout_seconds": 10})
            ed.check_eq(server.upgrades, 2)
            ed.check_eq(json.loads((await lua(ed, "return Json.encode(recovery)"))[0]), {
                "opens": 2, "retries": 1, "errors": 3, "packet": True, "/resume": "network",
                "close": [3001, "left", True, 1], "/oversize": "too_large", "/oversize-closed": [1009, False],
                "/bad-text": "protocol", "/bad-text-closed": [1007, False],
            })
            await check_untrusted_issuer(ed)
            await ed.call("configure_game_view", network="offline")
            await lua(ed, 'WebSocket.connect("wss://example.invalid/", {onError=function(c) offlineSocket=c end})')
            await lua(ed, r'''
                Udp.open({localAddress="127.0.0.1",
                    onOpen=function(s)
                        local ok, err=s:sendTo("example.invalid", 9000, "offline")
                        if not ok then offlineSend=err end
                        assert(s:sendTo("127.0.0.1", %d, "local"))
                    end,
                    onMessage=function(bytes, binary, s) offlineEcho=bytes; s:close() end,
                    onError=function(code) offlineEcho=code end})
            ''' % udp.get_extra_info("sockname")[1])
            await ed.call("wait", **{"until": "offlineSocket ~= nil and offlineEcho ~= nil", "timeout_seconds": 5})
            ed.check_eq(await lua(ed, "return offlineSocket, offlineEcho, offlineSend"), ["offline", "local", "offline"])
            await ed.call("configure_game_view", network="online")
            await lua(ed, 'Tcp.connect("127.0.0.1", %d, {onOpen=function() live=true end, '
                      'onClose=function() error("late socket callback") end})' % tcp.sockets[0].getsockname()[1])
            await ed.call("wait", **{"until": "live == true", "timeout_seconds": 5})
            ed.check_eq(await lua(ed, "return Network.getStats().active"), [1])
        finally:
            await ed.call("configure_game_view", network="online")
            await ed.call("play", action="stop")
        ed.check_eq((await ed.call("get_play_state"))["network"]["active"], 0)
    finally:
        udp.close()
        tcp.close()
        await tcp.wait_closed()
        server.shutdown()
        server.server_close()


class LossyPackets(EchoPackets):
    """The first ordered packet goes missing, the second arrives twice. Drop one snapshot too."""
    dropped = False

    def datagram_received(self, data, addr):
        magic, version, kind, channel, sequence, size = struct.unpack_from(">2sBBHII", data)
        if magic != b"JP" or version != 1 or size != len(data) - 14:
            return
        if channel == 10:
            return  # the peer must eventually stop waiting for acknowledgement
        if kind == 1 and channel == 7:
            if sequence == 1 and not self.dropped:
                self.dropped = True
                return
            if sequence == 2:
                self.transport.sendto(data, addr)
        if kind == 0 and sequence == 2:
            return
        self.transport.sendto(data, addr)


async def test_multiplayer_peer(ed: Editor):
    ed.require_tools("play", "wait", "eval_lua")
    tcp = await asyncio.start_server(echo_bytes, "127.0.0.1", 0)
    udp, fixture = await asyncio.get_running_loop().create_datagram_endpoint(LossyPackets, local_addr=("127.0.0.1", 0))
    try:
        made = await ed.call("create_scene", name="Channels", type="2D", path="scenes/Channels")
        await ed.call("play", action="start", scene=made["scene"]["id"])
        try:
            await lua(ed, r'''
                local function failed(code,reason) peerError = code .. " " .. reason end
                packets = {[7]="", [8]="", [9]=""}
                local raw = Udp.connect("127.0.0.1", %d, {onError=failed})
                peer = Network.peer(raw, {
                    resendDelay=0.04, pingInterval=0, onError=failed,
                    onOpen=function(p)
                        assert(p:send(7, "a\0", true))
                        assert(p:send(7, "b", true))
                        assert(p:send(8, "c", true))
                        assert(p:send(9, "1", false))
                        assert(p:send(9, "2", false))
                        assert(p:send(9, "3", false))
                        assert(p:ping())
                    end,
                    onMessage=function(ch, bytes, reliable, p, sequence)
                        assert(reliable == (ch ~= 9) and p == peer and sequence > 0)
                        packets[ch] = packets[ch] .. bytes
                    end,
                    onPong=function(rtt) measured = rtt >= 0 end
                })
                assert(not pcall(Network.peer,raw))
                assert(not pcall(function() peer:send(-1, "bad", true) end))
                local text = string.rep("a\0", 35000)
                streamPeer = Network.peer(Tcp.connect("127.0.0.1", %d, {onError=failed}), {
                    pingInterval=0, onError=failed,
                    onOpen=function(p)
                        assert(p:send(2, text, true))
                        assert(p:send(2, "last", true))
                    end,
                    onMessage=function(ch, bytes, reliable, p)
                        assert(ch == 2 and reliable)
                        if not first then first = bytes == text
                        else last = bytes == "last"; p:close() end
                    end
                })
            ''' % (udp.get_extra_info("sockname")[1], tcp.sockets[0].getsockname()[1]))
            await ed.call("wait", **{"until": "peerError or (last and measured and peer:getStats().pending == 0 "
                                     "and packets[9] == '13' and #packets[7] == 3)", "timeout_seconds": 10})
            ed.check(fixture.dropped, "the loopback server exercised a retransmission")
            ed.check_eq(await lua(ed, '''
                assert(not peerError,peerError)
                local s=peer:getStats()
                peer:close()
                return packets[7], packets[8], packets[9], s.retransmissions > 0, s.duplicates > 0,
                       s.unreliableLost, s.roundTripTime >= 0, s.jitter >= 0, first and last
            '''), ["a\0b", "c", "13", True, True, 1, True, True, True])
            await ed.call("wait", **{"until": "Network.getStats().active == 0", "timeout_seconds": 5})
            await lua(ed, r'''
                limits = {}
                local link = Udp.connect("127.0.0.1", %d)
                Network.peer(link, {pingInterval=0, resendDelay=0.01, maxRetries=0, windowSize=1, maxMessageSize=4,
                    encode=function(data,ch) assert(ch==10); return data[1] end,
                    onOpen=function(p)
                        local ok,reason=p:send(10, {"oversize"})
                        assert(not ok and reason=="too_large")
                        assert(p:send(10, {"send"}))
                        limits.full={p:send(10, {"more"})}
                    end,
                    onError=function(code) limits.code=code end,
                    onClose=function(code,reason,clean,p) limits.closed=not clean and p:getStats().pending==0 end
                })
            ''' % udp.get_extra_info("sockname")[1])
            await ed.call("wait", **{"until": "Network.getStats().active == 0", "timeout_seconds": 5})
            ed.check_eq(json.loads((await lua(ed, "return Json.encode(limits)"))[0]),
                        {"full": [False, "backpressure"], "code": "delivery_timeout", "closed": True})

            async def finish_frame(reader, writer):
                try:
                    frame = await reader.readexactly(15)
                    writer.write(frame[:{b"h": 4, b"b": 14, b"c": 15}[frame[-1:]]])
                    await writer.drain()
                finally:
                    writer.close()

            # A TCP FIN is orderly for the socket, but a peer must report an incomplete packet.
            async with await asyncio.start_server(finish_frame, "127.0.0.1", 0) as ending:
                await lua(ed, r'''
                    endings = {}
                    for _,key in ipairs({"h","b","c"}) do
                        local errorCode, delivered = "", ""
                        Network.peer(Tcp.connect("127.0.0.1", %d), {
                            pingInterval=0,
                            onOpen=function(p) assert(p:send(1,key)) end,
                            onError=function(code) errorCode=code end,
                            onMessage=function(ch, bytes) delivered=bytes end,
                            onClose=function(code, reason, clean)
                                endings[key]={code,clean,errorCode,delivered}
                            end
                        })
                    end
                ''' % ending.sockets[0].getsockname()[1])
                await ed.call("wait", **{"until": "Network.getStats().active == 0", "timeout_seconds": 5})
                ed.check_eq(json.loads((await lua(ed, "return Json.encode(endings)"))[0]),
                            {"h": [1002, False, "protocol", ""], "b": [1002, False, "protocol", ""],
                             "c": [1000, True, "", "c"]})
        finally:
            await ed.call("play", action="stop")
    finally:
        udp.close()
        tcp.close()
        await tcp.wait_closed()
