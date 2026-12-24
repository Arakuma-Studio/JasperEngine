// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// CONNECT_ONLY gives us a nonblocking, verified TLS stream with exactly the same
// trust store and TLS stack as HTTP. No OpenSSL dependency or libcurl build headers.
#if (defined(__linux__) || defined(__FreeBSD__)) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)

#include "net/SocketNative.h"
#include "net/CurlApi.h"
#include "net/Http.h"

#include <algorithm>
#include <dlfcn.h>

namespace jasperengine::sockets {

    struct CurlStreamApi {
        curlapi::Api api;
        curlapi::CURLcode (*perform)(curlapi::CURL*) = nullptr;
        curlapi::CURLcode (*send)(curlapi::CURL*, const void*, size_t, size_t*) = nullptr;
        curlapi::CURLcode (*recv)(curlapi::CURL*, void*, size_t, size_t*) = nullptr;
    };

    static CurlStreamApi socketApi;

    // Called after curl_global_init on the main thread. The HTTP backend keeps the
    // system library loaded even across Play stops and engine restarts.
    void initCurlStreams(void* library, const curlapi::Api& api){
        static std::once_flag once;
        std::call_once(once, [&] {
            socketApi.api = api;
            socketApi.perform = reinterpret_cast<decltype(socketApi.perform)>(dlsym(library, "curl_easy_perform"));
            socketApi.send = reinterpret_cast<decltype(socketApi.send)>(dlsym(library, "curl_easy_send"));
            socketApi.recv = reinterpret_cast<decltype(socketApi.recv)>(dlsym(library, "curl_easy_recv"));
        });
    }

    bool tlsAvailable(){
        return Http::isAvailable() && socketApi.perform && socketApi.send && socketApi.recv;
    }

    // Stable libcurl ABI, as in CurlApi.h.
    static constexpr int curlAgain = 81;
    static constexpr int connectOnly = 141;
    static constexpr int httpVersion = 84;
    static constexpr int interfaceName = curlapi::CURLOPTTYPE_OBJECTPOINT + 62;
    static constexpr int localPort = 139;
    static constexpr int ipResolve = 113;
    static constexpr int progressFunction = curlapi::CURLOPTTYPE_FUNCTIONPOINT + 56;
    static constexpr int progressData = curlapi::CURLOPTTYPE_OBJECTPOINT + 57;
    static constexpr int activeSocket = 0x500000 + 44; // CURLINFO_ACTIVESOCKET, since 7.45

    class CurlStream final : public TlsChannel {
        curlapi::CURL* easy = nullptr;
        const curlapi::Api& api = socketApi.api;
        char error[curlapi::CURL_ERROR_SIZE] = {};

        static int cancelled(void* data, double, double, double, double){
            return static_cast<NativeStream*>(data)->expired() ? 1 : 0;
        }

    public:
        ~CurlStream() override{
            if (easy) api.easy_cleanup(easy);
        }

        bool handshake(NativeStream& stream) override{
            const auto& opt = stream.link.options;
            if (!socketApi.perform || !socketApi.send || !socketApi.recv) return false;
            easy = api.easy_init();
            if (!easy) return false;
            const std::string authority = opt.host.find(':') == std::string::npos ? opt.host : "[" + opt.host + "]";
            const std::string url = "https://" + authority + ":" + std::to_string(opt.port) + "/";
            if (api.easy_setopt(easy, curlapi::CURLOPT_URL, url.c_str()) ||
                api.easy_setopt(easy, curlapi::CURLOPT_ERRORBUFFER, error) ||
                api.easy_setopt(easy, curlapi::CURLOPT_NOSIGNAL, 1L) ||
                api.easy_setopt(easy, curlapi::CURLOPT_SSL_VERIFYPEER, 1L) ||
                api.easy_setopt(easy, curlapi::CURLOPT_SSL_VERIFYHOST, 2L) ||
                api.easy_setopt(easy, httpVersion, 2L) || // HTTP/1.1, never negotiate h2
                api.easy_setopt(easy, connectOnly, 1L) ||
                api.easy_setopt(easy, curlapi::CURLOPT_NOPROGRESS, 0L) ||
                api.easy_setopt(easy, progressFunction, &cancelled) ||
                api.easy_setopt(easy, progressData, &stream)) return false;
            if (opt.localPort && api.easy_setopt(easy, localPort, (long)opt.localPort)) return false;
            if (!opt.localAddress.empty() && api.easy_setopt(easy, interfaceName, opt.localAddress.c_str())) return false;
            if (opt.family && api.easy_setopt(easy, ipResolve, opt.family == 4 ? 1L : 2L)) return false;
            if (opt.connectTimeout > 0 && api.easy_setopt(easy, curlapi::CURLOPT_CONNECTTIMEOUT_MS,
                    std::max(1L, (long)(opt.connectTimeout * 1000)))) return false;
            const auto result = socketApi.perform(easy);
            if (result != curlapi::CURLE_OK){
                stream.detail = error[0] ? error : api.easy_strerror(result);
                if (result == curlapi::CURLE_COULDNT_RESOLVE_HOST || result == curlapi::CURLE_COULDNT_CONNECT || result == curlapi::CURLE_OPERATION_TIMEDOUT)
                    stream.link.fail(result == curlapi::CURLE_COULDNT_RESOLVE_HOST ? "dns" :
                                     result == curlapi::CURLE_COULDNT_CONNECT ? "connect" : "timeout", stream.detail);
                return false;
            }
            int fd = -1;
            if (api.easy_getinfo(easy, activeSocket, &fd) != curlapi::CURLE_OK || fd < 0) return false;
            stream.fd = fd;
            stream.owned = false;
            return stream.configure();
        }

        int read(char* data, int length) override{
            size_t n = 0;
            const auto rc = socketApi.recv(easy, data, (size_t)length, &n);
            return rc == curlapi::CURLE_OK ? (int)n : rc == curlAgain ? wouldBlock : ioError;
        }

        int write(const char* data, int length) override{
            size_t n = 0;
            const auto rc = socketApi.send(easy, data, (size_t)length, &n);
            return rc == curlapi::CURLE_OK ? (int)n : rc == curlAgain ? wouldBlock : ioError;
        }
    };

    std::unique_ptr<TlsChannel> createTls(){
        return std::make_unique<CurlStream>();
    }
}

#endif
