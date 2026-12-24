// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_WEBSOCKETCODEC_H
#define JASPERENGINE_WEBSOCKETCODEC_H

#include "net/SocketBackend.h"

namespace jasperengine::sockets {

    // RFC 6455 client. One instance per native connection, on its worker. Browsers
    // implement the entire protocol themselves.
    class WebSocketCodec {
    public:
        explicit WebSocketCodec(Link& link): link(link) {}
        bool request(std::string& bytes);
        bool frame(int opcode, const std::string& data, std::string& bytes);
        bool read(const char* bytes, size_t count);
        bool isOpen() const { return open; }
        bool done() const { return ended; }
        std::string replies;
        void finish();

    private:
        Link& link;
        std::string expectedAccept, pending, fragments;
        int fragmented = 0;
        bool open = false, closing = false, ended = false;
        int closeCode = 1005;
        std::string closeReason, errorCode;

        bool handshake(const std::string& head);
        bool receive(int opcode, bool final, std::string data);
        bool reject(int code, const char* message);
    };
}

#endif
