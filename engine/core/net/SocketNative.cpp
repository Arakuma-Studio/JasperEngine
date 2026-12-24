// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef __EMSCRIPTEN__

#ifdef _WIN32
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <winsock2.h>
    #include <ws2tcpip.h>
#else
    #include <arpa/inet.h>
    #include <fcntl.h>
    #include <netdb.h>
    #include <netinet/in.h>
    #include <netinet/tcp.h>
    #include <poll.h>
    #include <sys/socket.h>
    #include <unistd.h>
#endif

#include "net/SocketNative.h"
#ifdef JASPERENGINE_TEST_RECEIPTS
    #include "../../tests/core/support/AsyncReceipts.h"
#endif
#include "net/WebSocketCodec.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <future>
#include <thread>

namespace jasperengine::sockets {

#ifdef _WIN32
    using SocketFd = SOCKET;
    using SocketSize = int;
    static constexpr int sendFlags = 0;
    static bool socketInit(){
        struct Winsock {
            WSADATA data{};
            bool ready = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        };
        static Winsock api;
        return api.ready;
    }
    static void closeFd(SocketFd fd){ closesocket(fd); }
    static bool nonblocking(SocketFd fd){
        u_long mode = 1;
        return ioctlsocket(fd, FIONBIO, &mode) == 0;
    }
    static bool pendingIo(){
        const int e = WSAGetLastError();
        return e == WSAEINPROGRESS || e == WSAEWOULDBLOCK || e == WSAEINTR;
    }
#else
    using SocketFd = int;
    using SocketSize = socklen_t;
#ifdef MSG_NOSIGNAL
    static constexpr int sendFlags = MSG_NOSIGNAL;
#else
    static constexpr int sendFlags = 0;
#endif
    static bool socketInit(){ return true; }
    static void closeFd(SocketFd fd){ ::close(fd); }
    static bool nonblocking(SocketFd fd){
        return fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) == 0 &&
               fcntl(fd, F_SETFD, FD_CLOEXEC) == 0;
    }
    static bool pendingIo(){
        return errno == EINPROGRESS || errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    }
#endif

    template<class T>
    static bool setOption(SocketFd fd, int level, int name, const T& value){
        return setsockopt(fd, level, name, (const char*)&value, (SocketSize)sizeof(value)) == 0;
    }

    static void describeAddress(const sockaddr_storage& addr, SocketSize size, std::string& host, int& port){
        char addrText[NI_MAXHOST] = {}, service[NI_MAXSERV] = {};
        if (getnameinfo((const sockaddr*)&addr, size, addrText, sizeof(addrText), service, sizeof(service),
                        NI_NUMERICHOST | NI_NUMERICSERV) == 0){
            host = addrText;
            port = std::atoi(service);
        }
    }

    static void endpoints(NativeStream& stream){
        sockaddr_storage addr{};
        SocketSize size = sizeof(addr);
        if (getsockname((SocketFd)stream.fd, (sockaddr*)&addr, &size) == 0){
            describeAddress(addr, size, stream.link.localAddress, stream.link.localPort);
        }
        size = sizeof(addr);
        if (getpeername((SocketFd)stream.fd, (sockaddr*)&addr, &size) == 0){
            describeAddress(addr, size, stream.link.remoteAddress, stream.link.remotePort);
        }
    }

    static int addressFamily(const SocketOptions& opt){
        if (opt.family) return opt.family == 6 ? AF_INET6 : AF_INET;
        if (opt.multicastInterfaceIndex) return AF_INET6;
        if (!opt.multicastInterface.empty()) return AF_INET;
        if (!opt.localAddress.empty()) return opt.localAddress.find(':') == std::string::npos ? AF_INET : AF_INET6;
        if (opt.unconnected) return opt.multicastGroup.find(':') == std::string::npos ? AF_INET : AF_INET6;
        return AF_UNSPEC;
    }

#ifdef JASPERENGINE_TEST_RECEIPTS
    static std::function<void()> beforeLookup;

    void setLookupProbeForTests(std::function<void()> probe){
        beforeLookup = std::move(probe);
    }
#endif

    static bool socketExpired(const Link& link, Clock::time_point since, double timeout){
        return link.stopped || (timeout > 0 && std::chrono::duration<double>(Clock::now() - since).count() >= timeout);
    }

    struct Addresses {
        struct Free {
            void operator()(addrinfo* list) const{ freeaddrinfo(list); }
        };
        using List = std::unique_ptr<addrinfo, Free>;
        List first;

        static List lookup(const std::string& host, int port, int family, bool udp, int flags){
            addrinfo hints{};
            hints.ai_family = family;
            hints.ai_socktype = udp ? SOCK_DGRAM : SOCK_STREAM;
            hints.ai_protocol = udp ? IPPROTO_UDP : IPPROTO_TCP;
            hints.ai_flags = AI_NUMERICSERV | flags;
            addrinfo* result = nullptr;
            if (getaddrinfo(host.empty() ? nullptr : host.c_str(), std::to_string(port).c_str(), &hints, &result)) return {};
            return List(result);
        }

        bool local(const std::string& host, int port, int family, bool udp){
            first = lookup(host, port, family, udp, AI_NUMERICHOST | AI_PASSIVE);
            return first != nullptr;
        }

        bool remote(Link& link, const std::string& host, int port, Clock::time_point since, double timeout){
            const int family = addressFamily(link.options);
            const bool udp = link.options.transport == SocketTransport::Udp;
            first = lookup(host, port, family, udp, AI_NUMERICHOST);
            if (first) return true;

            // getaddrinfo cannot be cancelled portably. Only the lookup may outlive
            // the connection. It owns its arguments and any late result, never a Link.
            static std::atomic<int> resolving{0};
#ifdef JASPERENGINE_TEST_RECEIPTS
            auto probe = beforeLookup;
#endif
            std::packaged_task<List()> resolve([=]{
                struct Release { ~Release(){ --resolving; } } release;
#ifdef JASPERENGINE_TEST_RECEIPTS
                if (probe) probe();
#endif
                return lookup(host, port, family, udp, 0);
            });
            auto ready = resolve.get_future();
            // Bound even the lookups abandoned by cancelled or retried connections.
            if (++resolving > 128){
                --resolving;
                link.fail("limit", "too many DNS lookups (128)");
                return false;
            }
            std::thread resolver;
            try {
                resolver = std::thread(std::move(resolve));
            } catch (...){
                --resolving;
                throw;
            }
            while (!socketExpired(link, since, timeout)){
                if (ready.wait_for(std::chrono::milliseconds(10)) == std::future_status::ready) break;
            }
            if (socketExpired(link, since, timeout)){
                resolver.detach();
                link.fail("timeout", "socket DNS timeout");
                return false;
            }
            resolver.join();
            first = ready.get();
            if (!first){
                link.fail("dns", "cannot resolve socket host");
                return false;
            }
            return true;
        }
    };

    NativeStream::~NativeStream(){
        tls.reset();
        if (owned && fd != -1) closeFd((SocketFd)fd);
    }

    bool NativeStream::expired() const{
        return socketExpired(link, started, link.options.connectTimeout);
    }

    bool NativeStream::wait(bool writing, int millis){
        // Network.framework owns its descriptor and completes I/O asynchronously.
        if (fd == -1){
            std::this_thread::sleep_for(std::chrono::milliseconds(millis));
            return true;
        }
#ifdef _WIN32
        // Winsock reports a failed nonblocking connect in exceptfds. Older WSAPoll
        // versions miss it, consuming the timeout before trying the next address.
        fd_set ready, errors;
        FD_ZERO(&ready);
        FD_ZERO(&errors);
        FD_SET((SocketFd)fd, &ready);
        FD_SET((SocketFd)fd, &errors);
        timeval timeout{millis / 1000, (millis % 1000) * 1000};
        return select(0, writing ? nullptr : &ready, writing ? &ready : nullptr, &errors, &timeout) > 0;
#else
        pollfd handle{(SocketFd)fd, (short)(writing ? POLLOUT : POLLIN), 0};
        return poll(&handle, 1, millis) > 0;
#endif
    }

    bool NativeStream::configure(){
        const auto& opt = link.options;
        const auto s = (SocketFd)fd;
        if (!nonblocking(s)) return false;
#ifdef SO_NOSIGPIPE
        if (!setOption(s, SOL_SOCKET, SO_NOSIGPIPE, 1)) return false;
#endif
        if (opt.sendBufferSize && !setOption(s, SOL_SOCKET, SO_SNDBUF, opt.sendBufferSize)) return false;
        if (opt.receiveBufferSize && !setOption(s, SOL_SOCKET, SO_RCVBUF, opt.receiveBufferSize)) return false;
        if (opt.transport == SocketTransport::Udp){
            if (opt.broadcast && !setOption(s, SOL_SOCKET, SO_BROADCAST, 1)) return false;
            if (!opt.multicastGroup.empty() && !setOption(s, SOL_SOCKET, SO_REUSEADDR, 1)) return false;
        } else {
            if (!setOption(s, IPPROTO_TCP, TCP_NODELAY, opt.noDelay ? 1 : 0)) return false;
            if (opt.keepAlive && !setOption(s, SOL_SOCKET, SO_KEEPALIVE, 1)) return false;
        }
        return true;
    }

    static bool multicastOptions(SocketFd fd, int family, const SocketOptions& opt){
        const bool join = !opt.multicastGroup.empty();
        if (!join && opt.multicastInterface.empty() && !opt.multicastInterfaceIndex &&
            opt.multicastTtl == 1 && opt.multicastLoop) return true;
        if (family == AF_INET6){
            ipv6_mreq group{};
            group.ipv6mr_interface = (unsigned int)opt.multicastInterfaceIndex;
            if (group.ipv6mr_interface && !setOption(fd, IPPROTO_IPV6, IPV6_MULTICAST_IF, group.ipv6mr_interface)) return false;
            if (!setOption(fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, opt.multicastTtl) ||
                !setOption(fd, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, opt.multicastLoop ? 1 : 0)) return false;
            return !join || (inet_pton(AF_INET6, opt.multicastGroup.c_str(), &group.ipv6mr_multiaddr) == 1 &&
                             setOption(fd, IPPROTO_IPV6, IPV6_JOIN_GROUP, group));
        }
        ip_mreq group{};
        const auto& address = opt.multicastInterface.empty() ? opt.localAddress : opt.multicastInterface;
        if (!address.empty() && (inet_pton(AF_INET, address.c_str(), &group.imr_interface) != 1 ||
            !setOption(fd, IPPROTO_IP, IP_MULTICAST_IF, group.imr_interface))) return false;
        // Darwin takes a byte for both options. Winsock expects a DWORD.
#ifdef _WIN32
        using MulticastValue = DWORD;
#else
        using MulticastValue = unsigned char;
#endif
        if (!setOption(fd, IPPROTO_IP, IP_MULTICAST_TTL, (MulticastValue)opt.multicastTtl) ||
            !setOption(fd, IPPROTO_IP, IP_MULTICAST_LOOP, (MulticastValue)opt.multicastLoop)) return false;
        return !join || (inet_pton(AF_INET, opt.multicastGroup.c_str(), &group.imr_multiaddr) == 1 &&
                         setOption(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, group));
    }

    bool NativeStream::connectSocket(){
        const auto& opt = link.options;
        const bool udp = opt.transport == SocketTransport::Udp;
        Addresses addresses;
        const bool local = udp && opt.unconnected;
        if (local && !addresses.local(opt.localAddress, opt.localPort, addressFamily(opt), udp)){
            link.fail("invalid_address", "invalid local address");
            return false;
        }
        if (!local && !addresses.remote(link, opt.host, opt.port, started, opt.connectTimeout)) return false;
        for (auto* a = addresses.first.get(); a && !expired(); a = a->ai_next){
            if (fd != -1) closeFd((SocketFd)fd);
            fd = (intptr_t)socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (fd == -1 || !configure()) continue;
            const auto s = (SocketFd)fd;
            const auto size = (SocketSize)a->ai_addrlen;
            if (local){
                if (bind(s, a->ai_addr, size) != 0 || !multicastOptions(s, a->ai_family, opt)) continue;
            } else {
                if (opt.localPort || !opt.localAddress.empty()){
                    Addresses bindAddr;
                    if (!bindAddr.local(opt.localAddress, opt.localPort, a->ai_family, udp) ||
                        bind(s, bindAddr.first->ai_addr, (SocketSize)bindAddr.first->ai_addrlen) != 0) continue;
                }
                if (udp && !multicastOptions(s, a->ai_family, opt)) continue;
                if (::connect(s, a->ai_addr, size) != 0){
                    if (!pendingIo()) continue;
                    while (!expired() && !wait(true, 20)) {}
                    int error = 0;
                    SocketSize n = sizeof(error);
                    if (expired() || getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&error, &n) != 0 || error) continue;
                }
            }
            if (udp) link.datagramSize = 65507;
            return true;
        }
        if (expired()) link.fail("timeout", "socket connect timeout");
        else link.fail("connect", "socket connection, binding or configuration failed");
        return false;
    }

    int NativeStream::readRaw(char* bytes, int size){
        const int result = (int)recv((SocketFd)fd, bytes, size, 0);
        return result >= 0 ? result : pendingIo() ? wouldBlock : ioError;
    }

    int NativeStream::writeRaw(const char* bytes, int size){
        const int result = (int)::send((SocketFd)fd, bytes, size, sendFlags);
        return result >= 0 ? result : pendingIo() ? wouldBlock : ioError;
    }

    bool NativeStream::writeAll(const char* bytes, int size){
        const auto since = Clock::now();
        while (size > 0 && !link.stopped){
            const int result = writeRaw(bytes, size);
            if (result == wouldBlock){
                if (std::chrono::duration<double>(Clock::now() - since).count() >= link.options.writeTimeout &&
                    link.options.writeTimeout > 0) return false;
                wait(true, 10);
            } else if (result <= 0){
                return false;
            } else {
                size -= result;
                bytes += result;
            }
        }
        return size == 0;
    }

    int NativeStream::readHandshake(char* bytes, int size){
        while (!expired()){
            const int result = readRaw(bytes, size);
            if (result != wouldBlock) return result;
            wait(false, 10);
        }
        return ioError;
    }

    static int sendPacket(NativeStream& stream, const Packet& packet, Clock::time_point since){
        const auto& bytes = packet.data;
        if (packet.host.empty()) return stream.writeRaw(bytes.data(), (int)bytes.size());
        Addresses addresses;
        if (!addresses.remote(stream.link, packet.host, packet.port, since, stream.link.options.writeTimeout)) return ioError;
        const auto* dest = addresses.first.get();
        const int result = (int)sendto((SocketFd)stream.fd, bytes.data(), (int)bytes.size(), sendFlags,
                                       dest->ai_addr, (SocketSize)dest->ai_addrlen);
        return result >= 0 ? result : pendingIo() ? wouldBlock : ioError;
    }

    static void localClose(Link& link, const Packet& packet){
        const auto& bytes = packet.data;
        link.close(((uint8_t)bytes[0] << 8) | (uint8_t)bytes[1], bytes.substr(2), true);
    }

    static void packets(NativeStream& stream){
        Link& link = stream.link;
        std::array<char, 65536> input;
        Packet packet;
        bool writing = false;
        auto since = Clock::now();
        while (!link.stopped){
            if (!writing && link.next(packet)){
                writing = true;
                since = Clock::now();
            }
            bool busy = false;
            if (writing){
                if (packet.opcode == 8) return localClose(link, packet);
                const int n = sendPacket(stream, packet, since);
                if (n == wouldBlock){
                    const double timeout = link.options.writeTimeout;
                    if (timeout > 0 && std::chrono::duration<double>(Clock::now() - since).count() >= timeout){
                        return link.fail("timeout", "datagram write timeout");
                    }
                } else {
                    if (n < 0 || (size_t)n != packet.data.size()) return link.fail("network", "datagram send failed");
                    link.sent(packet.data.size());
                    writing = false;
                    busy = true;
                }
            }
            sockaddr_storage addr{};
            SocketSize size = sizeof(addr);
            const int n = (int)recvfrom((SocketFd)stream.fd, input.data(), (int)input.size(), 0, (sockaddr*)&addr, &size);
            if (n >= 0){
                if ((size_t)n > link.options.maxMessageSize) return link.fail("too_large", "datagram too large", 1009);
                SocketEvent event;
                event.type = SocketEvent::Type::Message;
                event.data.assign(input.data(), (size_t)n);
                event.binary = true;
                describeAddress(addr, size, event.address, event.port);
                if (!link.emit(std::move(event))) return;
            } else if (!pendingIo()){
                return link.fail("network", "datagram receive failed");
            } else if (!busy){
                stream.wait(writing, 4);
            }
        }
    }

    static void exchange(NativeStream& stream){
        Link& link = stream.link;
        const auto& opt = link.options;
        const bool ws = opt.transport == SocketTransport::WebSocket;
        WebSocketCodec codec(link);
        std::array<char, 16384> input;
        Packet packet;
        std::string output;
        size_t offset = 0, payloadSize = 0;
        bool applicationSend = false;
        auto lastWrite = Clock::now();
        if (ws){
            if (!codec.request(output)) return;
        } else {
            link.open();
        }
        while (!link.stopped){
            if (output.empty()){
                offset = 0;
                lastWrite = Clock::now();
                if (!codec.replies.empty()){
                    output.swap(codec.replies);
                } else if (codec.done()){
                    return codec.finish();
                } else if ((!ws || codec.isOpen()) && link.next(packet)){
                    payloadSize = packet.data.size();
                    applicationSend = true;
                    if (ws){
                        if (!codec.frame(packet.opcode, packet.data, output)) return;
                    } else {
                        if (packet.opcode == 8) return localClose(link, packet);
                        output = std::move(packet.data);
                    }
                }
            }
            bool busy = false;
            if (offset < output.size()){
                const int size = (int)std::min<size_t>(output.size() - offset, 16384);
                const char* data = output.data() + offset;
                const int n = stream.tls ? stream.tls->write(data, size) : stream.writeRaw(data, size);
                if (n > 0){
                    offset += (size_t)n;
                    lastWrite = Clock::now();
                    busy = true;
                } else if (n != wouldBlock){
                    return link.fail("network", "socket write failed");
                } else if (opt.writeTimeout > 0 && std::chrono::duration<double>(Clock::now() - lastWrite).count() >= opt.writeTimeout){
                    return link.fail("timeout", "socket write timeout");
                }
            }
            if (offset == output.size()){
                output.clear();
                if (applicationSend){
                    link.sent(payloadSize);
                    applicationSend = false;
                }
            }
            if (codec.done()){
                if (!busy && !output.empty()) stream.wait(true, 4);
                continue;
            }
            const int length = ws ? (int)input.size() : (int)std::min<size_t>(input.size(), opt.maxMessageSize);
            const int n = stream.tls ? stream.tls->read(input.data(), length) : stream.readRaw(input.data(), length);
            if (n > 0){
                if (ws){
                    if (!codec.read(input.data(), (size_t)n)) return;
                } else {
                    SocketEvent event;
                    event.type = SocketEvent::Type::Message;
                    event.binary = true;
                    event.data.assign(input.data(), (size_t)n);
                    if (!link.emit(std::move(event))) return;
                }
            } else if (n == 0 && !ws){
                return link.close(1000, {}, true);
            } else if (n != wouldBlock){
                return link.fail("network", ws && !n ? "WebSocket ended without a close frame" : "socket read failed");
            } else if (!busy){
                stream.wait(!output.empty(), 4);
            }
        }
    }

    static void runConnection(Link& link){
        NativeStream stream(link);
        if (link.options.tls){
            stream.tls = createTls();
            if (!stream.tls) return link.fail("unsupported", "TLS stack unavailable");
            if (!stream.tls->handshake(stream)){
                return link.fail(stream.expired() ? "timeout" : "tls",
                                 stream.detail.empty() ? "TLS connection failed" : stream.detail);
            }
        } else if (!stream.connectSocket()){
            return;
        }
        if (link.stopped) return;
        if (stream.fd != -1) endpoints(stream);
        if (link.options.transport == SocketTransport::Udp){
            link.open();
            packets(stream);
        } else {
            exchange(stream);
        }
    }

    struct Worker {
        std::shared_ptr<Link> link;
        std::thread thread;
#ifdef __ANDROID__
        bool multicastLock = false;
#endif
    };

    static std::vector<Worker>& workers(){
        static auto* list = new std::vector<Worker>();
        return *list;
    }

    Network::Capabilities capabilities(){
        const bool ready = socketInit();
        return {ready, ready, ready, ready, ready, ready && tlsAvailable(), false};
    }

    void start(const std::shared_ptr<Link>& link){
        reap(false);
        auto& list = workers();
        if (list.size() >= 128) return link->fail("limit", "too many active socket workers (128)");
        list.push_back({link, {}});
#ifdef __ANDROID__
        if (!link->options.multicastGroup.empty()) list.back().multicastLock = androidMulticastLock(true);
#endif
        try {
            list.back().thread = std::thread([link] {
                try {
                    runConnection(*link);
                } catch (const std::exception& e){
                    link->fail("network", e.what());
                } catch (...){
                    link->fail("network", "socket worker failed");
                }
                link->finished = true;
            });
        } catch (const std::exception& e){
#ifdef __ANDROID__
            if (list.back().multicastLock) androidMulticastLock(false);
#endif
            list.pop_back();
            link->fail("limit", e.what());
        }
    }

    void update(Link&){}

    void stop(Link& link){
        link.stopped = true;
    }

    bool reap(bool wait){
        auto& list = workers();
        for (auto it = list.begin(); it != list.end();){
            if (wait || it->link->finished){
                it->thread.join();
#ifdef __ANDROID__
                if (it->multicastLock) androidMulticastLock(false);
#endif
                it = list.erase(it);
            } else {
                ++it;
            }
        }
        return !list.empty();
    }
}

#endif
