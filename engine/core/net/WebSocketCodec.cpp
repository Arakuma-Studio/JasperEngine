// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef __EMSCRIPTEN__

#include "net/WebSocketCodec.h"

#include "net/HttpBackend.h"
#include "util/Base64.h"
#include "util/Sha1Digest.h"
#include "util/StringUtils.h"

#if defined(_WIN32)
    #include <windows.h>
    #include <bcrypt.h>
#elif defined(__ANDROID__) || defined(__APPLE__)
    #include <stdlib.h>
#else
    #include <unistd.h>
#endif

#include <algorithm>
#include <array>

namespace jasperengine::sockets {

    static bool randomMask(uint8_t* bytes, size_t size){
#if defined(_WIN32)
        return BCryptGenRandom(nullptr, bytes, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__ANDROID__) || defined(__APPLE__)
        arc4random_buf(bytes, size);
        return true;
#else
        return getentropy(bytes, size) == 0;
#endif
    }

    static std::string handshakeUrl(const Link& link){
        return (link.options.tls ? "https://" : "http://") + link.authority + link.target;
    }

    bool WebSocketCodec::request(std::string& bytes){
        uint8_t nonce[16];
        if (!randomMask(nonce, sizeof(nonce))){
            link.fail("network", "cannot obtain WebSocket nonce");
            return false;
        }
        const auto key = Base64::encode(nonce, sizeof(nonce));
        const auto hash = sha1Digest(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
        expectedAccept = Base64::encode(hash.data(), hash.size());
        bytes = "GET " + link.target + " HTTP/1.1\r\n";
        bool host = false, cookie = false;
        for (const auto& pair : link.options.headers){
            const auto name = HttpUtil::lower(pair.first);
            host |= name == "host";
            cookie |= name == "cookie";
            bytes += pair.first + ": " + pair.second + "\r\n";
        }
        if (!host) bytes += "Host: " + link.authority + "\r\n";
        if (link.options.cookieJar && !cookie){
            const auto value = link.options.cookieJar->get(handshakeUrl(link));
            if (!value.empty()) bytes += "Cookie: " + value + "\r\n";
        }
        bytes += "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key + "\r\n";
        const auto& protocols = link.options.protocols;
        if (!protocols.empty()){
            bytes += "Sec-WebSocket-Protocol: ";
            for (size_t i = 0; i < protocols.size(); i++){
                if (i) bytes += ", ";
                bytes += protocols[i];
            }
            bytes += "\r\n";
        }
        bytes += "\r\n";
        if (bytes.size() > 65536){
            link.fail("too_large", "WebSocket request headers exceed 64 KiB");
            return false;
        }
        return true;
    }

    static bool includesToken(const std::string& value, const char* token){
        for (size_t pos = 0; pos < value.size();){
            const auto next = value.find(',', pos);
            const auto field = value.substr(pos, next - pos);
            const auto begin = field.find_first_not_of(" \t");
            if (begin != std::string::npos &&
                HttpUtil::lower(field.substr(begin, field.find_last_not_of(" \t") - begin + 1)) == token) return true;
            if (next == std::string::npos) break;
            pos = next + 1;
        }
        return false;
    }

    bool WebSocketCodec::handshake(const std::string& head){
        int status = 0;
        link.headers = HttpUtil::parseHeaderBlock(head, &status);
        link.handshakeStatus = status;
        bool upgrade = false, connection = false, accept = false, valid = true;
        const auto& protocols = link.options.protocols;
        for (auto& [key, value] : link.headers){
            key = HttpUtil::lower(key);
            if (key == "upgrade") upgrade |= includesToken(value, "websocket");
            if (key == "connection") connection |= includesToken(value, "upgrade");
            if (key == "sec-websocket-extensions") valid = false;  // no extensions offered
            if (key == "sec-websocket-accept"){
                if (accept || value != expectedAccept) valid = false;
                accept = true;
            }
            if (key == "sec-websocket-protocol"){
                if (!link.protocol.empty() || std::find(protocols.begin(), protocols.end(), value) == protocols.end()) valid = false;
                link.protocol = value;
            }
        }
        if (head.compare(0, 12, "HTTP/1.1 101") != 0 || status != 101 || !upgrade || !connection || !accept || !valid){
            link.fail("handshake", "WebSocket upgrade refused or invalid (HTTP " + std::to_string(status) + ")");
            return false;
        }
        if (link.options.cookieJar && !link.stopped){
            const auto url = handshakeUrl(link);
            for (const auto& [key, value] : link.headers){
                if (key == "set-cookie") link.options.cookieJar->set(url, value);
            }
        }
        open = true;
        link.open();
        return true;
    }

    bool WebSocketCodec::frame(int opcode, const std::string& data, std::string& bytes){
        uint8_t mask[4];
        if (!randomMask(mask, sizeof(mask))){
            link.fail("network", "cannot obtain WebSocket mask");
            return false;
        }
        if (opcode == 8) closing = true;
        const uint64_t size = data.size();
        bytes.reserve(bytes.size() + data.size() + 14);
        bytes += (char)(128 | opcode);
        const int length = size < 126 ? 0 : (size < 65536 ? 2 : 8);
        bytes += (char)(128 | (length == 0 ? (int)size : length == 2 ? 126 : 127));
        for (int i = length - 1; i >= 0; --i) bytes += (char)(size >> (8 * i));
        bytes.append((const char*)mask, 4);
        const size_t first = bytes.size();
        bytes.resize(first + data.size());
        for (size_t i = 0; i < data.size(); ++i) bytes[first + i] = (char)(data[i] ^ mask[i % 4]);
        return true;
    }

    bool WebSocketCodec::reject(int code, const char* message){
        ended = true;
        closeCode = code;
        closeReason = message;
        errorCode = code == 1009 ? "too_large" : "protocol";
        return closing || frame(8, closePayload(code, message), replies);
    }

    bool WebSocketCodec::receive(int opcode, bool final, std::string data){
        if (opcode == 8){
            if (data.size() == 1) return reject(1002, "invalid WebSocket close");
            if (!data.empty()){
                closeCode = ((uint8_t)data[0] << 8) | (uint8_t)data[1];
                closeReason = data.substr(2);
                if (!validCloseCode(closeCode)) return reject(1002, "invalid WebSocket close code");
                if (!StringUtils::isValidUtf8(closeReason)) return reject(1007, "invalid UTF-8 close reason");
            }
            ended = true;
            return closing || frame(8, data, replies);
        }
        if (closing) return true;
        SocketEvent event;
        if (opcode == 9 || opcode == 10){
            if (opcode == 9 && !frame(10, data, replies)) return false;
            event.type = opcode == 9 ? SocketEvent::Type::Ping : SocketEvent::Type::Pong;
        } else {
            if (opcode == 0){
                fragments += data;
                if (!final) return true;
                opcode = fragmented;
                fragmented = 0;
                data.clear();
                data.swap(fragments);
            } else if (!final){
                fragmented = opcode;
                fragments = std::move(data);
                return true;
            }
            if (opcode == 1 && !StringUtils::isValidUtf8(data)) return reject(1007, "invalid WebSocket text");
            event.type = SocketEvent::Type::Message;
            event.binary = opcode == 2;
        }
        event.data = std::move(data);
        return link.emit(std::move(event));
    }

    bool WebSocketCodec::read(const char* bytes, size_t count){
        pending.append(bytes, count);
        size_t pos = 0;
        if (!open){
            const auto end = pending.find("\r\n\r\n");
            if ((end == std::string::npos ? pending.size() : end) > 65536){
                link.fail("handshake", "WebSocket response headers exceed 64 KiB");
                return false;
            }
            if (end == std::string::npos) return true;
            pos = end + 4;
            if (!handshake(pending.substr(0, pos))) return false;
        }
        while (!ended && pending.size() - pos >= 2){
            const auto* at = (const uint8_t*)pending.data() + pos;
            const int opcode = at[0] & 15;
            const bool final = (at[0] & 128) != 0;
            uint64_t size = at[1] & 127;
            if ((at[0] & 112) || (at[1] & 128) || (opcode > 2 && opcode < 8) || opcode > 10 ||
                (opcode >= 8 && (!final || size > 125)) ||
                (opcode < 8 && (opcode == 0) != (fragmented != 0))){
                return reject(1002, "invalid WebSocket frame");
            }
            const size_t extra = size == 126 ? 2 : (size == 127 ? 8 : 0);
            if (pending.size() - pos < 2 + extra) break;
            if (extra){
                size = 0;
                for (size_t i = 0; i < extra; ++i) size = (size << 8) | at[2 + i];
                if (size < 126 || (extra == 8 && (size < 65536 || (at[2] & 128))))
                    return reject(1002, "invalid WebSocket frame length");
            }
            if (opcode < 8 && size > link.options.maxMessageSize - fragments.size())
                return reject(1009, "WebSocket message too large");
            if (size > pending.size() - pos - 2 - extra) break;
            pos += 2 + extra;
            if (!receive(opcode, final, pending.substr(pos, (size_t)size))) return false;
            pos += (size_t)size;
        }
        pending.erase(0, pos);
        return true;
    }

    void WebSocketCodec::finish(){
        link.close(closeCode, std::move(closeReason), errorCode.empty(), errorCode);
    }
}

#endif
