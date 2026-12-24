// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_NETWORK_H
#define JASPERENGINE_NETWORK_H

#include "Export.h"
#include "script/AsyncOwner.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine {

    class HttpCookieJar;

    enum class SocketTransport { WebSocket, Tcp, Udp, WebTransport };
    enum class SocketState { Connecting, Open, Reconnecting, Closing, Closed };

    struct SocketOptions {
        SocketTransport transport = SocketTransport::WebSocket;
        std::string url;                    // ws[s]:// or https:// for WebTransport
        std::string host;                   // TCP/UDP (no scheme)
        int port = 0;
        bool tls = false;                   // TCP; WebSocket takes this from the scheme
        bool datagrams = true;              // WebTransport: false opens a bidirectional stream
        bool allowPooling = false;
        bool requireUnreliable = true;      // datagrams require HTTP/3 by default
        std::string congestionControl = "default";
        std::vector<std::string> serverCertificateHashes; // WebTransport SHA-256 hex fingerprints
        std::string webSocketUrl;           // explicit browser alternatives for TCP/UDP
        std::string webTransportUrl;
        std::vector<std::pair<std::string, std::string>> query;
        std::vector<std::pair<std::string, std::string>> headers;
        std::shared_ptr<HttpCookieJar> cookieJar; // opt-in, native WebSocket handshake
        std::vector<std::string> protocols; // WebSocket, in preference order
        double connectTimeout = 15;         // seconds, includes the handshake
        double writeTimeout = 30;           // seconds without progress writing
        double closeTimeout = 5;
        double idleTimeout = 0;             // seconds without receiving anything, 0 disables it
        double pingInterval = 0;            // WebSocket control frames (native), 0 disables them
        double pongTimeout = 10;
        int reconnectAttempts = 0;          // after a failure, -1 unlimited
        double reconnectDelay = 0.5;
        double reconnectMaxDelay = 30;
        double reconnectFactor = 2;
        size_t maxMessageSize = 8u << 20;   // bytes, including every fragment
        size_t maxPendingBytes = 16u << 20; // each queue, including sends in flight
        size_t maxPendingMessages = 1024;
        std::string localAddress;           // native sockets
        int localPort = 0;
        int family = 0;                     // 0 auto, 4 IPv4, 6 IPv6
        int sendBufferSize = 0;             // OS default when 0
        int receiveBufferSize = 0;
        bool noDelay = true;
        bool keepAlive = false;
        bool unconnected = false;           // Udp.open: sendTo, receive from any peer
        bool broadcast = false;
        std::string multicastGroup;
        std::string multicastInterface;     // IPv4 interface address, independent of the bind address
        int multicastInterfaceIndex = 0;    // IPv6, 0 lets the OS choose
        bool multicastLoop = true;
        int multicastTtl = 1;
    };

    struct SocketEvent {
        enum class Type { Open, Message, Ping, Pong, Error, Reconnect, Close, Update };
        Type type = Type::Open;
        std::string data;                   // bytes, close reason or error text
        bool binary = false;
        std::string address;                // source of a datagram
        int port = 0;
        std::string errorCode;
        int code = 0;                       // close code or reconnect attempt number
        bool clean = false;
        double delay = 0;                   // seconds until reconnect
        double time = 0;                    // monotonic time on Update
    };

    struct SocketStats {
        uint64_t bytesSent = 0;
        uint64_t bytesReceived = 0;
        uint64_t messagesSent = 0;
        uint64_t messagesReceived = 0;
        uint32_t reconnects = 0;
        double roundTripTime = -1;          // seconds, last WebSocket ping, -1 unknown
    };

    // The main thread owns the handle and every callback. A socket stays alive until it
    // closes, its AsyncOwner ends or Play stops, even if Lua drops its last reference.
    class JASPERENGINE_API NetworkSocket {
    public:
        uint32_t id() const { return m_id; }
        SocketState state() const { return m_state; }
        SocketTransport transport() const { return m_transport; }
        bool isOpen() const { return m_state == SocketState::Open; }
        bool isDone() const { return m_state == SocketState::Closed; }
        const std::string& protocol() const { return m_protocol; }
        int handshakeStatus() const { return m_handshakeStatus; }
        const std::string& localAddress() const { return m_localAddress; }
        int localPort() const { return m_localPort; }
        const std::string& remoteAddress() const { return m_remoteAddress; }
        int remotePort() const { return m_remotePort; }
        const std::vector<std::pair<std::string, std::string>>& headers() const { return m_headers; }
        const SocketStats& stats() const { return m_stats; }
        size_t bufferedAmount() const;
        size_t maxDatagramSize() const { return m_datagramSize; }
        const std::string& lastError() const { return m_lastError; }

        // A false return leaves the message with the caller (lastError explains why).
        bool send(const std::string& bytes);
        bool send(const std::string& bytes, bool binary);
        void setUpdatesEnabled(bool enabled){ m_updates = enabled; }
        bool sendTo(const std::string& host, int port, const std::string& bytes);
        bool ping(const std::string& bytes = {});
        bool close(int code = 1000, const std::string& reason = {});
        void abort();

    private:
        friend struct NetworkCore;
        friend class Network;
        bool enqueue(const std::string& bytes, int opcode, const std::string& host, int port);
        uint32_t m_id = 0;
        bool m_updates = false;
        bool m_binary = false;
        SocketState m_state = SocketState::Connecting;
        SocketTransport m_transport = SocketTransport::WebSocket;
        std::string m_protocol;
        int m_handshakeStatus = 0;
        std::string m_localAddress, m_remoteAddress;
        int m_localPort = 0, m_remotePort = 0;
        std::vector<std::pair<std::string, std::string>> m_headers;
        size_t m_datagramSize = 0;
        std::string m_lastError;
        SocketStats m_stats;
    };

    using SocketCallback = std::function<void(const SocketEvent&)>;

    class JASPERENGINE_API Network {
    public:
        struct Capabilities {
            bool webSocket = false;
            bool webSocketHeaders = false;
            bool webSocketPing = false;
            bool tcp = false;
            bool udp = false;
            bool tls = false;
            bool webTransport = false;
            bool webTransportHeaders = false;
            bool webTransportProtocols = false;
        };
        struct Stats {
            uint32_t active = 0;
            uint32_t opened = 0;
            uint32_t closed = 0;
            uint32_t failed = 0;
            uint32_t reconnects = 0;
            uint64_t bytesSent = 0;
            uint64_t bytesReceived = 0;
        };

        // Main thread. Events run before onUpdate, never inline. Errors arrive through
        // Error followed by Reconnect or Close. Explicit close never reconnects.
        static std::shared_ptr<NetworkSocket> connect(SocketOptions options, SocketCallback callback, AsyncOwner owner = {});
        static Capabilities capabilities();
        // Android 17+ apps targeting API 37 need a runtime grant before connecting to the LAN.
        // Apple and browser prompts are controlled by the system on first use.
        static std::string localNetworkPermission();
        static std::string requestLocalNetworkPermission();
        static double time();               // monotonic seconds, independent of the game clock
        static Stats getStats();
        static void closeAll();
        static void simulateOffline();
        static void shutdown();             // Play stop: silent, non-blocking
        static void terminate();            // Engine shutdown: join workers
    };
}

#endif
