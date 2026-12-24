// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_SOCKETNATIVE_H
#define JASPERENGINE_SOCKETNATIVE_H

#include "net/SocketBackend.h"

namespace jasperengine::sockets {

    constexpr int wouldBlock = -2;
    constexpr int ioError = -1;

    // All operations run on the connection's worker. A TLS channel returns plaintext
    // byte counts; 0 means EOF on a read, wouldBlock retries with the same buffer.
    struct NativeStream;
    class TlsChannel {
    public:
        virtual ~TlsChannel() = default;
        virtual bool handshake(NativeStream& stream) = 0;
        virtual int read(char* data, int length) = 0;
        virtual int write(const char* data, int length) = 0;
    };

    std::unique_ptr<TlsChannel> createTls();
    bool tlsAvailable();

    struct NativeStream {
        explicit NativeStream(Link& link): link(link) {}
        ~NativeStream();
        Link& link;
        intptr_t fd = -1;
        bool owned = true;
        Clock::time_point started = Clock::now();
        std::unique_ptr<TlsChannel> tls;
        std::string detail;
        bool connectSocket();
        bool configure();
        bool expired() const;
        bool wait(bool writing, int millis);
        int readRaw(char* bytes, int size);
        int writeRaw(const char* bytes, int size);
        bool writeAll(const char* bytes, int size);
        int readHandshake(char* bytes, int size);
    };
}

#endif
