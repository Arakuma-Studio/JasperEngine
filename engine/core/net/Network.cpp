// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "net/Network.h"
#include "net/HttpBackend.h"
#include "net/SocketBackend.h"
#include "thread/MainThreadQueue.h"
#include "util/StringUtils.h"
#include "Log.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace jasperengine::sockets {

    bool Link::send(Packet packet){
        std::lock_guard<std::mutex> lock(mutex);
        if (closed || stopped) return false;
        // Reserve room for the close handshake even under back pressure.
        if (packet.opcode != 8 && (sendCount >= options.maxPendingMessages ||
            packet.data.size() > options.maxPendingBytes - sendBytes)) return false;
        sendBytes += packet.data.size();
        sendCount++;
        outgoing.push_back(std::move(packet));
        return true;
    }

    bool Link::next(Packet& packet){
        std::lock_guard<std::mutex> lock(mutex);
        if (outgoing.empty() || stopped || closed) return false;
        packet = std::move(outgoing.front());
        outgoing.pop_front();
        return true;
    }

    void Link::sent(size_t bytes){
        std::lock_guard<std::mutex> lock(mutex);
        sendBytes -= bytes;
        sendCount--;
    }

    size_t Link::bufferedAmount(){
        std::lock_guard<std::mutex> lock(mutex);
        return sendBytes;
    }

    bool Link::emit(SocketEvent event){
        std::lock_guard<std::mutex> lock(mutex);
        if (closed || stopped) return false;
        // Open is metadata, so a one-message queue can hold the initial greeting.
        const size_t count = incoming.size() - (!incoming.empty() && incoming.front().type == SocketEvent::Type::Open ? 1 : 0);
        if (event.type != SocketEvent::Type::Close &&
            (count >= options.maxPendingMessages ||
             event.data.size() > options.maxPendingBytes - receiveBytes)){
            event = SocketEvent{};
            event.type = SocketEvent::Type::Close;
            event.code = 1009;
            event.errorCode = "backpressure";
            event.data = "socket receive queue full";
        }
        closed = event.type == SocketEvent::Type::Close;
        receiveBytes += event.data.size();
        incoming.push_back(std::move(event));
        return !closed;
    }

    std::deque<SocketEvent> Link::take(){
        std::lock_guard<std::mutex> lock(mutex);
        std::deque<SocketEvent> result;
        result.swap(incoming);
        receiveBytes = 0;
        return result;
    }

    void Link::open(){
        emit(SocketEvent{});
    }

    void Link::fail(const std::string& code, const std::string& detail, int status){
        close(status, detail, false, code);
    }

    void Link::close(int code, std::string reason, bool clean, std::string errorCode){
        SocketEvent event;
        event.type = SocketEvent::Type::Close;
        event.code = code;
        event.data = std::move(reason);
        event.clean = clean;
        event.errorCode = std::move(errorCode);
        emit(std::move(event));
    }

    bool validCloseCode(int code){
        return (code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006) ||
               (code >= 3000 && code <= 4999);
    }

    std::string closePayload(int code, const std::string& reason){
        return std::string{(char)(code >> 8), (char)code} + reason;
    }

    bool validHost(const std::string& host){
        if (host.empty() || host.find_first_of("/?#@\\[]") != std::string::npos) return false;
        for (unsigned char c : host) if (c <= 32 || c == 127) return false;
        return true;
    }

    const char* selectTransport(SocketOptions& opt, const Network::Capabilities& caps){
        const bool tcp = opt.transport == SocketTransport::Tcp;
        const bool udp = opt.transport == SocketTransport::Udp;
        if ((tcp && !caps.tcp) || (udp && !caps.udp)){
            if (caps.webTransport && !opt.webTransportUrl.empty()){
                opt.transport = SocketTransport::WebTransport;
                opt.datagrams = udp;
                opt.url = opt.webTransportUrl;
            } else if (caps.webSocket && !opt.webSocketUrl.empty()){
                opt.transport = SocketTransport::WebSocket;
                opt.url = opt.webSocketUrl;
            } else {
                return "raw sockets are unavailable here; supply a compatible webTransportUrl or webSocketUrl";
            }
        }
        const bool ws = opt.transport == SocketTransport::WebSocket;
        const bool wt = opt.transport == SocketTransport::WebTransport;
        // Hashes belong to the configured WebTransport URL, even when the browser
        // can only use the separate WebSocket URL supplied for TCP or UDP.
        const bool hasWebTransportUrl = wt || ((tcp || udp) && !opt.webTransportUrl.empty());
        if ((ws && !caps.webSocket) || (wt && !caps.webTransport) ||
            (ws && !opt.headers.empty() && !caps.webSocketHeaders) ||
            (opt.cookieJar && (!ws || !caps.webSocketHeaders)) ||
            (opt.pingInterval > 0 && (!ws || !caps.webSocketPing)) ||
            (wt && ((!opt.headers.empty() && !caps.webTransportHeaders) ||
                    (!opt.protocols.empty() && !caps.webTransportProtocols))) ||
            (!hasWebTransportUrl && !opt.serverCertificateHashes.empty()) ||
            (opt.unconnected && !caps.udp)){
            return "transport, handshake headers, protocols or ping unavailable on this platform";
        }
        return nullptr;
    }

    bool validParameters(const SocketOptions& opt, std::string& error){
        auto seconds = [](double x){ return x >= 0 && x <= 86400 && std::isfinite(x); };
        if (!seconds(opt.connectTimeout) || !seconds(opt.writeTimeout) || !seconds(opt.closeTimeout) || !seconds(opt.idleTimeout) ||
            !seconds(opt.pingInterval) || !seconds(opt.pongTimeout) || !seconds(opt.reconnectDelay) ||
            !seconds(opt.reconnectMaxDelay) || !std::isfinite(opt.reconnectFactor) || opt.reconnectFactor < 1 ||
            opt.reconnectAttempts < -1){
            error = "invalid socket timeout or reconnect policy";
        } else if (opt.maxPendingBytes == 0 || opt.maxPendingMessages == 0 || opt.maxMessageSize == 0 ||
                   opt.maxPendingBytes > (1u << 30) || opt.maxMessageSize > (1u << 30) ||
                   opt.maxPendingMessages > (1u << 20)){
            error = "invalid socket queue or message limit";
        } else if ((opt.family != 0 && opt.family != 4 && opt.family != 6) ||
                   opt.localPort < 0 || opt.localPort > 65535 ||
                   (!opt.localAddress.empty() && !validHost(opt.localAddress)) ||
                   (!opt.multicastGroup.empty() && (!opt.unconnected || !validHost(opt.multicastGroup))) ||
                   (!opt.multicastInterface.empty() && (opt.family == 6 || opt.multicastInterfaceIndex ||
                       opt.multicastInterface.find_first_not_of("0123456789.") != std::string::npos)) ||
                   opt.multicastInterfaceIndex < 0 || (opt.multicastInterfaceIndex && opt.family == 4) ||
                   (opt.transport != SocketTransport::Udp && (!opt.multicastInterface.empty() ||
                       opt.multicastInterfaceIndex || !opt.multicastLoop || opt.multicastTtl != 1)) ||
                   opt.sendBufferSize < 0 || opt.receiveBufferSize < 0 ||
                   opt.multicastTtl < 0 || opt.multicastTtl > 255){
            error = "invalid local address, address family, buffer size or multicast option";
        }
        return error.empty();
    }

    bool validHandshake(const SocketOptions& opt, std::string& error){
        std::set<std::string> seen;
        bool hasHost = false;
        size_t size = 0;
        if (!StringUtils::isValidUtf8(opt.url)){
            error = "socket URL must be UTF-8";
            return false;
        }
        for (const auto& name : opt.protocols){
            if (!HttpUtil::isToken(name) || !seen.insert(name).second){
                error = "WebSocket protocols must be distinct HTTP tokens";
                return false;
            }
            size += name.size() + 2;
        }
        for (const auto& [key, value] : opt.headers){
            const auto lower = HttpUtil::lower(key);
            if (opt.transport == SocketTransport::WebTransport && !StringUtils::isValidUtf8(value)){
                error = "WebTransport header must be UTF-8";
                return false;
            }
            if (lower == "host"){
                HttpUtil::Url authority;
                if (opt.transport != SocketTransport::WebSocket || hasHost || value.find_first_of("/?#@") != std::string::npos ||
                    !HttpUtil::parseUrl("https://" + value, authority)){
                    error = "expected one WebSocket Host with a hostname and optional port";
                    return false;
                }
                hasHost = true;
            }
            if (!HttpUtil::isToken(key) || lower == "connection" || lower == "upgrade" ||
                lower == "content-length" || lower == "transfer-encoding" || lower.rfind("sec-websocket-", 0) == 0){
                error = "invalid or protocol-managed WebSocket header: " + key;
                return false;
            }
            for (unsigned char c : value){
                if ((c < 32 && c != '\t') || c == 127){
                    error = "invalid WebSocket header value";
                    return false;
                }
            }
            size += key.size() + value.size() + 4;
        }
        if (size + opt.url.size() > 65536){
            error = "WebSocket handshake exceeds 64 KiB";
            return false;
        }
        return true;
    }
}

namespace jasperengine {

    struct NetworkCore {
        using Clock = sockets::Clock;
        using Type = SocketEvent::Type;
        struct Entry {
            std::shared_ptr<NetworkSocket> socket = std::make_shared<NetworkSocket>();
            SocketOptions options;
            SocketCallback callback;
            AsyncOwner owner;
            std::shared_ptr<sockets::Link> link;
            std::string target, authority;
            Clock::time_point started, received, lastPing, closing, nextAttempt;
            std::string pingPayload;
            bool pendingPing = false;
            bool local = false;
            bool userClosed = false;
            bool forced = false;
            SocketEvent terminal;
        };
        using Connection = std::shared_ptr<Entry>;

        std::map<uint32_t, Connection> entries;
        Network::Stats totals;
        uint32_t lastId = 0;
        bool posted = false;
        uint64_t epoch = 0;

        static NetworkCore& instance(){
            static NetworkCore* core = new NetworkCore();
            return *core;
        }

        static double elapsed(Clock::time_point from, Clock::time_point now){
            return std::chrono::duration<double>(now - from).count();
        }

        static void release(Entry& entry){
            if (!entry.link) return;
            sockets::stop(*entry.link);
            entry.link.reset();
        }

        static void force(Entry& entry, int code, const std::string& reason, const std::string& error = {}){
            release(entry);
            entry.forced = true;
            entry.terminal.type = Type::Close;
            entry.terminal.code = code;
            entry.terminal.data = reason;
            entry.terminal.errorCode = error;
            entry.terminal.clean = error.empty() && code != 1006;
            entry.socket->m_state = SocketState::Closing;
        }

        static void begin(Entry& entry){
            auto& opt = entry.options;
            if (Http::isOfflineSimulated() && !entry.local){
                force(entry, 1006, "offline (simulated)", "offline");
                return;
            }
            entry.started = entry.received = entry.lastPing = Clock::now();
            entry.pendingPing = false;
            auto& socket = *entry.socket;
            socket.m_state = SocketState::Connecting;
            socket.m_protocol.clear();
            socket.m_handshakeStatus = 0;
            socket.m_headers.clear();
            socket.m_remoteAddress.clear();
            socket.m_localAddress.clear();
            socket.m_localPort = socket.m_remotePort = 0;
            auto link = std::make_shared<sockets::Link>(opt);
            link->id = socket.id();
            link->target = entry.target;
            link->authority = entry.authority;
            entry.link = link;
            sockets::start(link);
        }

        static void prepare(Entry& entry){
            auto& opt = entry.options;
            auto& socket = *entry.socket;
            const auto caps = sockets::capabilities();
            std::string error;
            if (!sockets::validParameters(opt, error)){
                force(entry, 1006, error, "invalid_option");
                return;
            }
            const auto* unsupported = sockets::selectTransport(opt, caps);
            socket.m_binary = socket.m_transport != opt.transport && opt.transport == SocketTransport::WebSocket;
            socket.m_transport = opt.transport;
            if (unsupported){
                force(entry, 1006, unsupported, "unsupported");
                return;
            }
            const bool ws = opt.transport == SocketTransport::WebSocket;
            const bool wt = opt.transport == SocketTransport::WebTransport;
            if (wt){
                if ((opt.allowPooling && !opt.serverCertificateHashes.empty()) ||
                    (opt.congestionControl != "default" && opt.congestionControl != "low-latency" && opt.congestionControl != "throughput")){
                    force(entry, 1006, "invalid WebTransport pooling or congestion control option", "invalid_option");
                    return;
                }
                for (const auto& hash : opt.serverCertificateHashes){
                    if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos){
                        force(entry, 1006, "WebTransport certificate fingerprints must be 64 hex digits", "invalid_option");
                        return;
                    }
                }
            }
            if (ws || wt){
                opt.url = HttpUtil::appendQuery(opt.url, opt.query);
                std::string url = opt.url;
                if (ws){
                    const auto scheme = HttpUtil::lower(url.substr(0, url.find(':')));
                    if (scheme != "ws" && scheme != "wss"){
                        force(entry, 1006, "expected ws:// or wss://", "invalid_url");
                        return;
                    }
                    url.replace(0, scheme.size(), scheme == "ws" ? "http" : "https");
                }
                HttpUtil::Url parsed;
                if (!HttpUtil::parseUrl(url, parsed) || !sockets::validHost(parsed.host) ||
                    (wt && parsed.scheme != "https") || url.find('#') != std::string::npos ||
                    url.find('\\') != std::string::npos ||
                    url.find('@', url.find("://") + 3) < url.find_first_of("/?", url.find("://") + 3)){
                    force(entry, 1006, "invalid socket URL", "invalid_url");
                    return;
                }
                opt.host = parsed.host;
                opt.port = parsed.port;
                opt.tls = parsed.scheme == "https";
                entry.target = parsed.target;
                entry.authority = opt.host.find(':') == std::string::npos ? opt.host : "[" + opt.host + "]";
                if (parsed.explicitPort) entry.authority += ":" + std::to_string(opt.port);
                if (!opt.tls && !Http::isInsecureHttpAllowed() && !HttpUtil::isLocalHost(opt.host)){
                    force(entry, 1006, "plain WebSocket disabled; use wss:// or enable player.allow_insecure_http", "insecure_http");
                    return;
                }
                if (!sockets::validHandshake(opt, error)){
                    force(entry, 1006, error, "invalid_option");
                    return;
                }
            } else if (!(opt.transport == SocketTransport::Udp && opt.unconnected) && (!sockets::validHost(opt.host) || opt.port < 1 || opt.port > 65535)){
                force(entry, 1006, "expected a host and a port in 1..65535", "invalid_address");
                return;
            }
            // Browsers handle wss:// internally even though raw TLS is unavailable.
            if (opt.tls && !wt && (!ws || caps.tcp) && (opt.transport == SocketTransport::Udp || !caps.tls)){
                force(entry, 1006, "TLS unavailable for this transport", "unsupported");
                return;
            }
            // Udp.open has no peer. Only an explicit loopback bind restricts
            // incoming datagrams to this machine during offline simulation.
            entry.local = HttpUtil::isLocalHost(opt.unconnected ? opt.localAddress : opt.host);
            begin(entry);
        }

        void schedule(bool stillReaping = false){
            if ((entries.empty() && !stillReaping) || (posted && epoch == MainThreadQueue::epoch())) return;
            posted = true;
            epoch = MainThreadQueue::epoch();
            MainThreadQueue::post([] { instance().pump(); });
        }

        bool alive(Entry& entry){
            if (entry.socket->isDone()) return false;
            if (AsyncOwners::alive(entry.owner)) return true;
            release(entry);
            entry.socket->m_state = SocketState::Closed;
            entries.erase(entry.socket->id());
            return false;
        }

        void notify(Entry& entry, const SocketEvent& event){
            if (!entry.callback) return;
            try {
                entry.callback(event);
            } catch (const std::exception& e){
                Log::error("Socket callback: %s", e.what());
            } catch (...){
                Log::error("Socket callback raised an unknown exception");
            }
        }

        void end(Entry& entry, SocketEvent event){
            release(entry);
            auto& socket = *entry.socket;
            socket.m_state = SocketState::Closing;
            if (!event.errorCode.empty()){
                socket.m_lastError = event.errorCode;
                totals.failed++;
                SocketEvent error = event;
                error.type = Type::Error;
                notify(entry, error);
                if (!alive(entry)) return;
            }
            const auto& opt = entry.options;
            const bool retry = !event.clean && (event.errorCode == "connect" || event.errorCode == "dns" ||
                event.errorCode == "network" || event.errorCode == "timeout" || event.errorCode == "offline");
            if (!entry.userClosed && retry &&
                (opt.reconnectAttempts < 0 || socket.m_stats.reconnects < (uint32_t)opt.reconnectAttempts)){
                const auto attempt = socket.m_stats.reconnects++;
                totals.reconnects++;
                event.type = Type::Reconnect;
                event.code = (int)attempt + 1;
                event.delay = opt.reconnectDelay == 0 ? 0 :
                    std::min(opt.reconnectMaxDelay, opt.reconnectDelay * std::pow(opt.reconnectFactor, attempt));
                entry.nextAttempt = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(event.delay));
                socket.m_state = SocketState::Reconnecting;
                notify(entry, event);
                return;
            }
            socket.m_state = SocketState::Closed;
            totals.closed++;
            entries.erase(socket.id());
            notify(entry, event);
        }

        void tick(Entry& entry){
            if (!alive(entry)) return;
            const auto now = Clock::now();
            auto& socket = *entry.socket;
            const auto& opt = entry.options;
            if (socket.state() == SocketState::Reconnecting && now >= entry.nextAttempt) begin(entry);
            if (entry.forced){
                entry.forced = false;
                end(entry, std::move(entry.terminal));
                return;
            }
            auto link = entry.link;
            if (!link) return;
            sockets::update(*link);
            auto events = link->take();
            for (auto& event : events){
                entry.received = now;
                if (event.type == Type::Open || (event.type == Type::Close && event.errorCode == "handshake")){
                    socket.m_handshakeStatus = link->handshakeStatus;
                    socket.m_headers = link->headers;
                }
                if (event.type == Type::Close){
                    end(entry, std::move(event));
                    return;
                }
                if (entry.userClosed) continue;
                if (event.type == Type::Open){
                    socket.m_state = SocketState::Open;
                    socket.m_lastError.clear();
                    socket.m_protocol = link->protocol;
                    socket.m_localAddress = link->localAddress;
                    socket.m_remoteAddress = link->remoteAddress;
                    socket.m_localPort = link->localPort;
                    socket.m_remotePort = link->remotePort;
                    socket.m_datagramSize = link->datagramSize;
                    totals.opened++;
                    entry.lastPing = now;
                } else if (event.type == Type::Message){
                    socket.m_stats.messagesReceived++;
                    socket.m_stats.bytesReceived += event.data.size();
                    totals.bytesReceived += event.data.size();
                } else if (event.type == Type::Pong && entry.pendingPing && event.data == entry.pingPayload){
                    entry.pendingPing = false;
                    socket.m_stats.roundTripTime = elapsed(entry.lastPing, now);
                }
                notify(entry, event);
                if (!alive(entry) || entry.forced) return;
            }
            if (socket.state() == SocketState::Connecting && opt.connectTimeout > 0 &&
                elapsed(entry.started, now) >= opt.connectTimeout){
                force(entry, 1006, "connection timed out", "timeout");
            } else if (socket.state() == SocketState::Closing && elapsed(entry.closing, now) >= opt.closeTimeout){
                force(entry, 1006, "close handshake timed out", "timeout");
            } else if (socket.isOpen()){
                if ((opt.idleTimeout > 0 && elapsed(entry.received, now) >= opt.idleTimeout) ||
                    (entry.pendingPing && opt.pongTimeout > 0 && elapsed(entry.lastPing, now) >= opt.pongTimeout)){
                    force(entry, 1006, "socket idle or pong timeout", "timeout");
                } else if (opt.pingInterval > 0 && !entry.pendingPing && elapsed(entry.lastPing, now) >= opt.pingInterval){
                    socket.ping(std::to_string(now.time_since_epoch().count()));
                }
            }
            if (socket.isOpen() && socket.m_updates){
                SocketEvent update;
                update.type = Type::Update;
                update.time = Network::time();
                notify(entry, update);
            }
        }

        void pump(){
            posted = false;
            // A callback may start another connection, stop Play, or destroy an owner.
            std::vector<Connection> snapshot;
            snapshot.reserve(entries.size());
            for (const auto& pair : entries) snapshot.push_back(pair.second);
            for (const auto& entry : snapshot) tick(*entry);
            schedule(sockets::reap(false));
        }
    };

    std::shared_ptr<NetworkSocket> Network::connect(SocketOptions options, SocketCallback callback, AsyncOwner owner){
        auto& core = NetworkCore::instance();
        auto entry = std::make_shared<NetworkCore::Entry>();
        entry->options = std::move(options);
        entry->callback = std::move(callback);
        entry->owner = owner;
        auto& socket = *entry->socket;
        do { ++core.lastId; } while (!core.lastId || core.entries.count(core.lastId));
        socket.m_id = core.lastId;
        socket.m_transport = entry->options.transport;
        core.entries.emplace(socket.id(), entry);
        if (core.alive(*entry)){
            NetworkCore::prepare(*entry);
            core.schedule();
        }
        return entry->socket;
    }

    Network::Capabilities Network::capabilities(){
        return sockets::capabilities();
    }

    std::string Network::localNetworkPermission(){
#if defined(__ANDROID__)
        return sockets::androidLocalNetworkPermission(false);
#elif defined(__APPLE__) || defined(__EMSCRIPTEN__)
        return "system";
#else
        return "not_required";
#endif
    }

    std::string Network::requestLocalNetworkPermission(){
#if defined(__ANDROID__)
        return sockets::androidLocalNetworkPermission(true);
#else
        return localNetworkPermission();
#endif
    }

    double Network::time(){
        return std::chrono::duration<double>(sockets::Clock::now().time_since_epoch()).count();
    }

    Network::Stats Network::getStats(){
        auto& core = NetworkCore::instance();
        auto stats = core.totals;
        stats.active = (uint32_t)core.entries.size();
        return stats;
    }

    void Network::closeAll(){
        for (auto& pair : NetworkCore::instance().entries) pair.second->socket->close();
    }

    void Network::simulateOffline(){
        for (auto& pair : NetworkCore::instance().entries){
            auto& entry = *pair.second;
            if (!entry.local && !entry.userClosed) NetworkCore::force(entry, 1006, "offline (simulated)", "offline");
        }
    }

    void Network::shutdown(){
        auto& core = NetworkCore::instance();
        for (auto& pair : core.entries){
            NetworkCore::release(*pair.second);
            pair.second->socket->m_state = SocketState::Closed;
        }
        core.entries.clear();
        core.totals = {};
        core.posted = false;
        sockets::reap(false);
    }

    void Network::terminate(){
        shutdown();
        sockets::reap(true);
    }

    size_t NetworkSocket::bufferedAmount() const{
        const auto& entries = NetworkCore::instance().entries;
        const auto it = entries.find(m_id);
        return it != entries.end() && it->second->link ? it->second->link->bufferedAmount() : 0;
    }

    bool NetworkSocket::enqueue(const std::string& bytes, int opcode, const std::string& host, int port){
        auto fail = [&](const char* reason){ m_lastError = reason; return false; };
        if (!isOpen()) return fail("not_open");
        auto& core = NetworkCore::instance();
        auto& entry = *core.entries.at(m_id);
        const auto& opt = entry.options;
        if (opcode == 9){
            if (m_transport != SocketTransport::WebSocket || !Network::capabilities().webSocketPing) return fail("unsupported");
            if (bytes.size() > 125) return fail("too_large");
        } else {
            if (bytes.size() > opt.maxMessageSize || (m_datagramSize && bytes.size() > m_datagramSize)) return fail("too_large");
            if (opcode == 1 && !StringUtils::isValidUtf8(bytes)) return fail("invalid_utf8");
            if (opt.unconnected != !host.empty() || (!host.empty() &&
                (!sockets::validHost(host) || port < 1 || port > 65535 || m_transport != SocketTransport::Udp)))
                return fail("invalid_address");
            if (opt.unconnected && Http::isOfflineSimulated() && !HttpUtil::isLocalHost(host)) return fail("offline");
        }
        if (!entry.link->send({opcode, bytes, host, port})) return fail("backpressure");
        m_lastError.clear();
        if (opcode == 9){
            entry.pendingPing = true;
            entry.lastPing = sockets::Clock::now();
            entry.pingPayload = bytes;
        } else {
            core.totals.bytesSent += bytes.size();
            m_stats.bytesSent += bytes.size();
            m_stats.messagesSent++;
        }
        return true;
    }

    bool NetworkSocket::send(const std::string& bytes){
        return send(bytes, m_binary);
    }

    bool NetworkSocket::send(const std::string& bytes, bool binary){
        return enqueue(bytes, binary || m_transport != SocketTransport::WebSocket ? 2 : 1, {}, 0);
    }

    bool NetworkSocket::sendTo(const std::string& host, int port, const std::string& bytes){
        if (host.empty()){ m_lastError = "invalid_address"; return false; }
        return enqueue(bytes, 2, host, port);
    }

    bool NetworkSocket::ping(const std::string& bytes){
        return enqueue(bytes, 9, {}, 0);
    }

    bool NetworkSocket::close(int code, const std::string& reason){
        if (isDone()) return true;
        if (!sockets::validCloseCode(code) || reason.size() > 123 || !StringUtils::isValidUtf8(reason)
#ifdef __EMSCRIPTEN__
            || (m_transport == SocketTransport::WebSocket && code != 1000 && code < 3000)
#endif
        ){
            m_lastError = "invalid_close";
            return false;
        }
        auto& entry = *NetworkCore::instance().entries.at(m_id);
        entry.userClosed = true;
        if (m_state == SocketState::Closing) return true;
        if (!isOpen()){
            NetworkCore::force(entry, code, reason);
        } else {
            entry.closing = sockets::Clock::now();
            m_state = SocketState::Closing;
            entry.link->send({8, sockets::closePayload(code, reason), {}, 0});
        }
        return true;
    }

    void NetworkSocket::abort(){
        if (isDone()) return;
        auto& entry = *NetworkCore::instance().entries.at(m_id);
        entry.userClosed = true;
        NetworkCore::force(entry, 1006, "aborted");
    }
}
