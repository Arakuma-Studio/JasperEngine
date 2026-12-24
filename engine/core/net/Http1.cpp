// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Direct, one-request HTTP/1.1 connections for clients that need exact header
// order, spelling and framing. Reuse the sockets' verified TLS and HttpTransfer's
// response, redirect, ownership, streaming and download rules.
#ifndef __EMSCRIPTEN__

#include "net/HttpBackend.h"
#include "net/SocketNative.h"
#include "thread/MainThreadQueue.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <thread>

namespace jasperengine::http1 {

    static bool number(std::string_view text, uint64_t& value, int base = 10){
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value, base);
        return parsed.ec == std::errc{} && parsed.ptr == end;
    }

    static std::string_view stripped(std::string_view value){
        const size_t start = value.find_first_not_of(" \t");
        if (start == std::string_view::npos) return value.substr(0, 0);
        return value.substr(start, value.find_last_not_of(" \t") + 1 - start);
    }

    static bool validValue(const std::string& value){
        return std::none_of(value.begin(), value.end(), [](unsigned char c){ return (c < 32 && c != '\t') || c == 127; });
    }

    struct Framing {
        uint64_t bytes = 0;
        bool length = false, chunked = false;

        bool field(const std::string& name, const std::string& value){
            if (name == "content-length"){
                if (length || chunked || !number(stripped(value), bytes)) return false;
                length = true;
            } else if (name == "transfer-encoding"){
                if (chunked || length || stripped(HttpUtil::lower(value)) != "chunked") return false;
                chunked = true;
            }
            return true;
        }
    };

    static bool requestHead(const HttpTransfer& t, const HttpUtil::Url& url, std::string& head, Framing& framing){
        head = t.method + " " + url.target + " HTTP/1.1\r\n";
        bool host = false;
        for (const auto& pair : t.headers){
            const auto name = HttpUtil::lower(pair.first);
            if (!HttpUtil::isToken(name) || !validValue(pair.second) || !framing.field(name, pair.second)) return false;
            if (name == "host"){
                if (host || stripped(pair.second).empty()) return false;
                host = true;
            }
            head += pair.first + ": " + pair.second + "\r\n";
        }
        if (!host){
            head += "Host: " + (url.host.find(':') == std::string::npos ? url.host : "[" + url.host + "]");
            if (url.explicitPort) head += ":" + std::to_string(url.port);
            head += "\r\n";
        }
        if (framing.length && framing.bytes != t.body.size()) return false;
        if (!framing.length && !framing.chunked &&
            (!t.body.empty() || t.method == "POST" || t.method == "PUT" || t.method == "PATCH")){
            head += "Content-Length: " + std::to_string(t.body.size()) + "\r\n";
        }
        head += "\r\n";
        return true;
    }

    class Exchange {
        HttpTransfer& transfer;
        sockets::NativeStream stream;
        std::array<char, 32768> buffer;
        size_t pos = 0, end = 0;
        bool eof = false;

        bool fail(const std::string& reason, const std::string& code = "network"){
            transfer.fail(code, reason);
            return false;
        }

        bool active(){
            if (transfer.isCancelled() || stream.link.stopped) return false;
            return transfer.remainingTimeout() > 0 || fail("HTTP/1.1 timed out", "timeout");
        }

        bool send(const char* data, size_t size){
            while (size){
                if (!active()) return false;
                const int count = (int)std::min<size_t>(size, 16384);
                const int n = stream.tls ? stream.tls->write(data, count) : stream.writeRaw(data, count);
                if (n == sockets::wouldBlock){
                    stream.wait(true, 10);
                    continue;
                }
                if (n <= 0) return fail("HTTP/1.1 write failed");
                data += n;
                size -= (size_t)n;
            }
            return true;
        }

        bool upload(bool chunked){
            if (!transfer.body.empty()){
                if (chunked){
                    char hex[2 * sizeof(size_t)];
                    const auto size = std::to_chars(hex, hex + sizeof(hex), transfer.body.size(), 16);
                    if (!send(hex, (size_t)(size.ptr - hex)) || !send("\r\n", 2)) return false;
                }
                if (!send(reinterpret_cast<const char*>(transfer.body.data()), transfer.body.size())) return false;
                if (chunked && !send("\r\n", 2)) return false;
            }
            return !chunked || send("0\r\n\r\n", 5);
        }

        bool readMore(){
            if (pos < end) return true;
            while (active()){
                const int n = stream.tls ? stream.tls->read(buffer.data(), (int)buffer.size()) :
                                           stream.readRaw(buffer.data(), (int)buffer.size());
                if (n == sockets::wouldBlock){
                    stream.wait(false, 10);
                    continue;
                }
                if (n < 0) return fail("HTTP/1.1 read failed");
                if (!n){ eof = true; return false; }
                pos = 0;
                end = (size_t)n;
                return true;
            }
            return false;
        }

        bool line(std::string& out, size_t& budget){
            out.clear();
            while (readMore()){
                const auto start = buffer.data() + pos;
                const auto stop = std::find(start, buffer.data() + end, '\n');
                const size_t len = (size_t)(stop - start);
                if (len >= budget) return fail("HTTP/1.1 metadata exceeds the limit", "too_large");
                budget -= len;
                out.append(start, len);
                pos += len;
                if (pos == end) continue;
                ++pos;
                --budget;
                if (out.empty() || out.back() != '\r') return fail("invalid HTTP/1.1 line ending");
                out.pop_back();
                return validValue(out) || fail("invalid HTTP/1.1 field value");
            }
            return eof ? fail("incomplete HTTP/1.1 line") : false;
        }

        bool bodyBytes(uint64_t bytes){
            while (bytes){
                if (!readMore()) return eof ? fail("incomplete HTTP/1.1 body") : false;
                const size_t n = (size_t)std::min<uint64_t>(bytes, end - pos);
                if (!transfer.write(buffer.data() + pos, n)) return false;
                pos += n;
                bytes -= n;
            }
            return true;
        }

        bool chunkedBody(){
            std::string text;
            while (true){
                size_t budget = 8192;
                if (!line(text, budget)) return false;
                uint64_t size = 0;
                if (!number(stripped(std::string_view(text).substr(0, text.find(';'))), size, 16))
                    return fail("invalid HTTP/1.1 chunk size");
                if (!size) break;
                if (!bodyBytes(size) || !line(text, budget)) return false;
                if (!text.empty()) return fail("invalid HTTP/1.1 chunk terminator");
            }
            // Trailers cannot replace the final headers already delivered to onHeaders.
            size_t budget = 65536;
            do {
                if (!line(text, budget)) return false;
            } while (!text.empty());
            return true;
        }

        bool response(){
            size_t budget = 65536;
            std::string text;
            while (true){
                if (!line(text, budget)) return false;
                uint64_t status = 0;
                if (text.size() < 12 || (text.compare(0, 9, "HTTP/1.1 ") && text.compare(0, 9, "HTTP/1.0 ")) ||
                    (text.size() > 12 && text[12] != ' ') || !number(std::string_view(text).substr(9, 3), status) ||
                    status < 100 || status > 599) return fail("invalid HTTP/1.1 status");
                HttpHeaders fields;
                Framing framing;
                std::string location;
                while (true){
                    if (!line(text, budget)) return false;
                    if (text.empty()) break;
                    const size_t colon = text.find(':');
                    const std::string name = HttpUtil::lower(text.substr(0, colon));
                    if (colon == std::string::npos || !HttpUtil::isToken(name)) return fail("invalid HTTP/1.1 header");
                    const std::string value(stripped(std::string_view(text).substr(colon + 1)));
                    if (!framing.field(name, value)) return fail("invalid HTTP/1.1 response framing");
                    if (name == "location") location = value;
                    fields.emplace_back(name, value);
                }
                if (status == 101) return fail("use WebSocket or Tcp for an upgrade", "unsupported");
                if (status < 200) continue;
                if (HttpTransfer::isRedirectStatus((int)status) && !location.empty()){
                    auto action = transfer.redirect((int)status, location, fields);
                    if (action == HttpRedirect::Action::Follow){ follow = true; return true; }
                    if (action == HttpRedirect::Action::Fail) return false;
                }
                if (!transfer.begin((int)status, std::move(fields))) return false;
                if (transfer.head || status == 204 || status == 304) return true;
                if (framing.chunked) return chunkedBody();
                if (framing.length) return bodyBytes(framing.bytes);
                while (readMore()){
                    if (!transfer.write(buffer.data() + pos, end - pos)) return false;
                    pos = end;
                }
                return eof;
            }
        }

    public:
        bool follow = false;
        Exchange(HttpTransfer& t, sockets::Link& link): transfer(t), stream(link) {}

        bool run(const HttpUtil::Url& url){
            std::string head;
            Framing framing;
            if (!requestHead(transfer, url, head, framing))
                return fail("invalid HTTP/1.1 headers, transfer coding or body length", "unsupported");
            if (!active()) return false;
            if (stream.link.options.tls) stream.tls = sockets::createTls();
            if (stream.link.options.tls && !stream.tls) return fail("TLS unavailable", "unsupported");
            if (!(stream.tls ? stream.tls->handshake(stream) : stream.connectSocket())){
                if (!active()) return false;
                const auto events = stream.link.take();
                if (!events.empty()) return fail(events.front().data, events.front().errorCode);
                if (stream.expired()) return fail("connection timed out", "timeout");
                return fail(stream.detail, stream.tls ? "tls" : "connect");
            }
            return send(head.data(), head.size()) && upload(framing.chunked) && response();
        }
    };

    struct Job {
        uint64_t id;
        std::thread thread;
        std::atomic<bool> done{false};
        std::mutex mutex;
        std::weak_ptr<sockets::Link> current;

        void cancel(){
            std::lock_guard<std::mutex> lock(mutex);
            if (auto link = current.lock()) link->stopped = true;
        }

        void run(HttpTransfer& transfer){
            while (!transfer.isCancelled()){
                HttpUtil::Url url;
                if (!HttpUtil::parseUrl(transfer.url, url)) return transfer.fail("invalid_url", transfer.url);
                SocketOptions options;
                options.transport = SocketTransport::Tcp;
                options.host = url.host;
                options.port = url.port;
                options.tls = url.scheme == "https";
                options.connectTimeout = transfer.remainingTimeout();
                if (transfer.connectTimeout > 0) options.connectTimeout = std::min(options.connectTimeout, transfer.connectTimeout);
                auto link = std::make_shared<sockets::Link>(std::move(options));
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    current = link;
                }
                Exchange hop(transfer, *link);
                if (!hop.run(url) || !hop.follow) return;
            }
        }
    };

    // The main thread owns the jobs. The pump may deliver a response before its
    // worker has exited, so reap separately without retaining a completed transfer.
    class Backend final : public HttpBackend {
        std::unique_ptr<HttpBackend> platform;
        using Jobs = std::vector<std::unique_ptr<Job>>;
        std::shared_ptr<Jobs> jobs;

        static void reap(Jobs& list){
            for (auto it = list.begin(); it != list.end();){
                if (!(*it)->done){ ++it; continue; }
                (*it)->thread.join();
                it = list.erase(it);
            }
        }

    public:
        explicit Backend(HttpBackend* backend): platform(backend) {}

        bool available(std::string& reason) override{
            return platform->available(reason);
        }

        void start(const std::shared_ptr<HttpTransfer>& transfer) override{
            if (!transfer->http1) return platform->start(transfer);
            if (!sockets::capabilities().tcp) return transfer->finish("unsupported", "native TCP unavailable");
            if (!jobs) jobs = std::make_shared<Jobs>();
            reap(*jobs);
            jobs->push_back(std::make_unique<Job>());
            Job* job = jobs->back().get();
            job->id = transfer->id;
            try {
                job->thread = std::thread([job, transfer, weak = std::weak_ptr<Jobs>(jobs)] {
                    try {
                        job->run(*transfer);
                    } catch (const std::exception& e){
                        transfer->fail("network", e.what());
                    }
                    transfer->finish("");
                    job->done = true;
                    MainThreadQueue::post([weak]{ if (auto list = weak.lock()) reap(*list); });
                });
            } catch (const std::exception& e){
                jobs->pop_back();
                transfer->finish("network", e.what());
            }
        }

        void cancel(uint64_t id) override{
            if (jobs){
                for (auto& job : *jobs){
                    if (job->id == id) return job->cancel();
                }
            }
            platform->cancel(id);
        }

        void shutdown() override{
            if (jobs){
                for (auto& job : *jobs) job->cancel();
                for (auto& job : *jobs) job->thread.join();
                jobs.reset();
            }
            platform->shutdown();
        }
    };
}

jasperengine::HttpBackend* jasperengine::withHttp1(HttpBackend* platform){
    return new http1::Backend(platform);
}

#endif
