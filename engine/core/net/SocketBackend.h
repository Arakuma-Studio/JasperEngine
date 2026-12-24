// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_SOCKETBACKEND_H
#define JASPERENGINE_SOCKETBACKEND_H

#include "net/Network.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>

namespace jasperengine::sockets {

    using Clock = std::chrono::steady_clock;

    // One connection attempt. Only data crosses the worker boundary. No references to
    // Lua, the game, its callbacks or a previous attempt are owned by this object.
    struct Packet {
        int opcode = 2;
        std::string data;
        std::string host;
        int port = 0;
    };

    struct Link {
        explicit Link(SocketOptions options): options(std::move(options)) {}
        const SocketOptions options;
        uint32_t id = 0;
        std::string target;                 // WebSocket path and query
        std::string authority;              // Host header including brackets and port
        std::atomic<bool> stopped{false};
        std::atomic<bool> finished{false};

        // Published with Open, or Close when an HTTP upgrade is refused.
        int handshakeStatus = 0;
        std::string protocol;
        std::vector<std::pair<std::string, std::string>> headers;
        std::string localAddress, remoteAddress;
        int localPort = 0, remotePort = 0;
        size_t datagramSize = 0;

        bool send(Packet packet);
        bool next(Packet& packet);
        void sent(size_t bytes);
        size_t bufferedAmount();
        bool emit(SocketEvent event);
        std::deque<SocketEvent> take();
        void open();
        void fail(const std::string& code, const std::string& detail, int status = 1006);
        void close(int code, std::string reason, bool clean, std::string errorCode = {});

    private:
        std::mutex mutex;
        std::deque<Packet> outgoing;
        std::deque<SocketEvent> incoming;
        size_t sendBytes = 0, sendCount = 0, receiveBytes = 0;
        bool closed = false;
    };

    Network::Capabilities capabilities();
    // Select once, before connecting. Never switch endpoints after a handshake failure.
    JASPERENGINE_API const char* selectTransport(SocketOptions& options, const Network::Capabilities& caps);
    void start(const std::shared_ptr<Link>& link);
    void update(Link& link);
    void stop(Link& link);
    bool reap(bool wait);

#ifdef __ANDROID__
    std::string androidLocalNetworkPermission(bool request);
    bool androidMulticastLock(bool acquire);
#endif

    bool validCloseCode(int code);
    std::string closePayload(int code, const std::string& reason);
}

#endif
