// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifdef __EMSCRIPTEN__

#include "net/SocketBackend.h"
#include "json.hpp"

#include <emscripten.h>
#include <unordered_map>

EM_JS_DEPS(jasper_sockets, "$UTF8ToString,$stringToNewUTF8");

EM_JS(int, jasper_socket_support, (), {
    var supported = typeof WebSocket === "function" ? 1 : 0;
    if (typeof WebTransport === "function") {
        supported |= 2;
        if ("responseHeaders" in WebTransport.prototype) supported |= 4;
        if ("protocol" in WebTransport.prototype) supported |= 8;
    }
    return supported;
});

EM_JS(int, jasper_socket_start, (int id, const char* urlText, const char* config,
                                  int webTransport, int datagrams, int maxSize), {
    var url = UTF8ToString(urlText);
    var options = JSON.parse(UTF8ToString(config));
    var sockets = Module.jasperSockets || (Module.jasperSockets = {});
    // WebTransport uses the Fetch request guard. Check it before opening a
    // session, since the browser otherwise drops forbidden fields silently.
    if (webTransport && options.headers.length) {
        try {
            var allowed = new Request(url, {headers: options.headers}).headers;
            for (var i = 0; i < options.headers.length; ++i) {
                var name = options.headers[i][0];
                if (name.toLowerCase() === "wt-available-protocols" || !allowed.has(name)) return i + 1;
            }
        } catch (e) { return -1; }
    }
    var state = {transport: !!webTransport, outstanding: [], first: 0, bytes: 0, buffered: 0,
                 pending: 0, lastProgress: 0, done: false, error: false};
    sockets[id] = state;
    var active = function() { return !state.done && sockets[id] === state; };
    var end = function(code, reason, clean) {
        if (!active()) return;
        state.done = true;
        var data = new TextEncoder().encode(reason || "");
        var ptr = _malloc(data.length || 1);
        HEAPU8.set(data, ptr);
        _jasper_socket_close(id, code, ptr, data.length, clean ? 1 : 0);
        _free(ptr);
    };
    var fail = function(error) {
        end(1006, error && error.message || "browser transport failed", false);
    };
    state.fail = fail;
    var opened = function(protocol, limit) {
        if (!active()) return;
        var ptr = stringToNewUTF8(protocol || "");
        var headers = stringToNewUTF8(JSON.stringify(state.transport && state.socket.responseHeaders ?
            Array.from(state.socket.responseHeaders.entries()) : []));
        _jasper_socket_open(id, ptr, limit || 0, headers);
        _free(headers);
        _free(ptr);
    };
    var message = function(data, binary) {
        if (!active()) return false;
        if (data.length > maxSize) {
            end(1009, "message too large", false);
            return false;
        }
        var ptr = _malloc(data.length || 1);
        HEAPU8.set(data, ptr);
        var keep = _jasper_socket_data(id, ptr, data.length, binary ? 1 : 0);
        _free(ptr);
        if (!keep) state.done = true;
        return !!keep;
    };
    try {
        if (!webTransport) {
            var ws = state.socket = new WebSocket(url, options.protocols);
            ws.binaryType = "arraybuffer";
            ws.onopen = function() { opened(ws.protocol, 0); };
            ws.onmessage = function(e) {
                if (typeof e.data === "string") message(new TextEncoder().encode(e.data), false);
                else message(new Uint8Array(e.data), true);
            };
            ws.onerror = function() { state.error = true; };
            ws.onclose = function(e) { end(e.code, e.reason || (state.error ? "WebSocket connection failed" : ""), e.wasClean); };
        } else {
            if (options.serverCertificateHashes) {
                options.serverCertificateHashes = options.serverCertificateHashes.map(function(hash) {
                    var value = new Uint8Array(32);
                    for (var i = 0; i < 32; ++i) value[i] = parseInt(hash.substr(2*i, 2), 16);
                    return {algorithm:"sha-256", value:value};
                });
            }
            var wt = state.socket = new WebTransport(url, options);
            wt.closed.then(function(info) { end(info.closeCode || 1000, info.reason, true); }, fail);
            wt.ready.then(function() {
                if (!active()) return;
                return datagrams ? wt.datagrams : wt.createBidirectionalStream();
            }).then(function(stream) {
                if (!stream || !active()) return;
                var reader = state.reader = stream.readable.getReader();
                state.writer = stream.writable.getWriter();
                opened(wt.protocol, datagrams ? stream.maxDatagramSize : 0);
                var read = function() {
                    if (!active()) return;
                    reader.read().then(function(result) {
                        if (result.done) {
                            if (!state.closing) end(1000, "", true);
                            return;
                        }
                        for (var i = 0; i < result.value.length || i === 0; i += maxSize) {
                            if (!message(datagrams ? result.value : result.value.subarray(i, i + maxSize), true)) return;
                            if (datagrams) break;
                        }
                        read();
                    }, function(error) {
                        // Closing the session also rejects a pending datagram read.
                        // The session's closed promise carries its actual result.
                        if (!state.closing) fail(error);
                    });
                };
                read();
            }).catch(fail);
        }
    } catch (e) { fail(e); }
    return 0;
});

EM_JS(int, jasper_socket_flush, (int id, double timeout), {
    var state = Module.jasperSockets[id];
    if (!state || state.done || !state.pending) return 0;
    var now = performance.now();
    if (!state.transport) {
        // A busy socket can drain continuously without ever reaching zero.
        // Count complete messages even when the next one is partly buffered.
        var left = state.socket.bufferedAmount;
        if (left < state.buffered) state.lastProgress = now;
        state.buffered = left;
        var queue = state.outstanding;
        while (state.first < queue.length && state.bytes - queue[state.first] >= left) {
            var size = queue[state.first++];
            state.bytes -= size;
            --state.pending;
            _jasper_socket_sent(id, size);
        }
        if (state.first && state.first * 2 >= queue.length) {
            state.outstanding = queue.slice(state.first);
            state.first = 0;
        }
    }
    return state.pending && timeout > 0 && now - state.lastProgress >= timeout * 1000 ? 1 : 0;
});

EM_JS(int, jasper_socket_send, (int id, int opcode, const char* bytes, int size), {
    var state = Module.jasperSockets[id];
    if (!state || state.done) return 0;
    var copy = HEAPU8.slice(bytes, bytes + size);
    var text = function(data) { return new TextDecoder("utf-8", {ignoreBOM:true}).decode(data); };
    try {
        if (opcode === 8) {
            var code = (copy[0] << 8) | copy[1], reason = text(copy.subarray(2));
            if (state.transport) {
                state.closing = true;
                state.writer.close().then(function() {
                    if (!state.done) state.socket.close({closeCode:code, reason:reason});
                }, state.fail);
            } else state.socket.close(code, reason);
            return 0;
        }
        if (!state.pending++) state.lastProgress = performance.now();
        if (state.transport) {
            state.writer.write(copy).then(function() {
                if (!state.done && Module.jasperSockets[id] === state) {
                    --state.pending;
                    state.lastProgress = performance.now();
                    _jasper_socket_sent(id, size);
                }
            }, state.fail);
        } else {
            state.socket.send(opcode === 2 ? copy : text(copy));
            state.outstanding.push(size);
            state.bytes += size;
            state.buffered += size;
        }
        return 1;
    } catch (e) { state.fail(e); return 0; }
});

EM_JS(void, jasper_socket_stop, (int id), {
    var state = Module.jasperSockets && Module.jasperSockets[id];
    if (!state) return;
    delete Module.jasperSockets[id];
    state.done = true;
    if (state.socket) {
        if (!state.transport) state.socket.onopen = state.socket.onmessage = state.socket.onerror = state.socket.onclose = null;
        try { state.socket.close(); } catch (e) {}
    }
});

namespace jasperengine::sockets {

    static std::unordered_map<uint32_t, std::shared_ptr<Link>>& connections(){
        static auto* links = new std::unordered_map<uint32_t, std::shared_ptr<Link>>();
        return *links;
    }

    static Link* webConnection(uint32_t id){
        const auto it = connections().find(id);
        return it == connections().end() ? nullptr : it->second.get();
    }

    extern "C" {

        EMSCRIPTEN_KEEPALIVE void jasper_socket_open(uint32_t id, const char* protocol, int limit, const char* headers){
            if (auto* link = webConnection(id)){
                link->protocol = protocol;
                link->headers = nlohmann::json::parse(headers).get<decltype(link->headers)>();
                link->datagramSize = (size_t)limit;
                link->open();
            }
        }

        EMSCRIPTEN_KEEPALIVE int jasper_socket_data(uint32_t id, const char* data, int length, int binary){
            auto* link = webConnection(id);
            if (!link) return 0;
            SocketEvent event;
            event.type = SocketEvent::Type::Message;
            event.data.assign(data, (size_t)length);
            event.binary = binary != 0;
            return link->emit(std::move(event)) ? 1 : 0;
        }

        EMSCRIPTEN_KEEPALIVE void jasper_socket_sent(uint32_t id, int size){
            if (auto* link = webConnection(id)) link->sent((size_t)size);
        }

        EMSCRIPTEN_KEEPALIVE void jasper_socket_close(uint32_t id, int code, const char* reason, int length, int clean){
            if (auto* link = webConnection(id)){
                link->close(code, std::string(reason, (size_t)length), clean != 0,
                            clean ? "" : code == 1009 ? "too_large" : "network");
            }
        }
    }

    Network::Capabilities capabilities(){
        const int support = jasper_socket_support();
        return {(support & 1) != 0, false, false, false, false, false, (support & 2) != 0,
                (support & 4) != 0, (support & 8) != 0};
    }

    void start(const std::shared_ptr<Link>& link){
        connections()[link->id] = link;
        const auto& opt = link->options;
        nlohmann::json config = {{"protocols", opt.protocols}};
        if (opt.transport == SocketTransport::WebTransport){
            config["headers"] = opt.headers;
            config["allowPooling"] = opt.allowPooling;
            config["congestionControl"] = opt.congestionControl;
            config["requireUnreliable"] = opt.datagrams && opt.requireUnreliable;
            if (!opt.serverCertificateHashes.empty()) config["serverCertificateHashes"] = opt.serverCertificateHashes;
        }
        const auto json = config.dump();
        const int rejected = jasper_socket_start((int)link->id, opt.url.c_str(), json.c_str(),
                                                 opt.transport == SocketTransport::WebTransport, opt.datagrams, (int)opt.maxMessageSize);
        if (rejected > 0) link->fail("unsupported", "browser controls WebTransport header: " + opt.headers[rejected - 1].first);
        if (rejected < 0) link->fail("invalid_option", "browser rejected WebTransport headers");
    }

    void update(Link& link){
        if (jasper_socket_flush((int)link.id, link.options.writeTimeout)){
            return link.fail("timeout", "socket write timeout");
        }
        Packet packet;
        while (link.next(packet)){
            if (!jasper_socket_send((int)link.id, packet.opcode, packet.data.data(), (int)packet.data.size())) break;
        }
    }

    void stop(Link& link){
        link.stopped = true;
        jasper_socket_stop((int)link.id);
        connections().erase(link.id);
    }

    bool reap(bool){ return false; }
}
#endif
