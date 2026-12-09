// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "RemoteConsole.h"

// (the whole file: a build without JASPERENGINE_REMOTE_CONSOLE, as the Xcode workspace, compiles nothing)
#if JASPERENGINE_REMOTE_CONSOLE

#include "ConsoleCommands.h"

#include "Log.h"
#include "thread/ThreadUtil.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#elif !defined(__EMSCRIPTEN__)
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

using namespace jasperengine;

namespace jasperengine::console::remote {

nlohmann::json handle(const nlohmann::json& request){
    const nlohmann::json id = request.is_object() && request.contains("id") ? request["id"] : nlohmann::json(nullptr);
    if (request.is_object() && request.contains("command") && request["command"].is_string()){
        const Result result = execute(request["command"].get<std::string>(), Source::Agent);
        return {{"id", id}, {"result", resultJson(result)}};
    }
    if (request.is_object() && request.contains("complete") && request["complete"].is_string()){
        const std::string line = request["complete"].get<std::string>();
        size_t cursor = line.size();
        if (request.contains("cursor") && request["cursor"].is_number_unsigned())
            cursor = std::min(line.size(), request["cursor"].get<size_t>());
        return {{"id", id}, {"completion", completionJson(complete(line, cursor))}};
    }
    return {{"id", id}, {"error", "a request is {\"id\", \"command\"} or {\"id\", \"complete\", \"cursor\"}"}};
}

}  // namespace jasperengine::console::remote

#if defined(__EMSCRIPTEN__)

// The web player's entry (R17): the page's reporter calls it with a request the editor's web server
// handed it, between frames on the main thread; the answer stays valid until the next call
extern "C" EMSCRIPTEN_KEEPALIVE const char* jasperengine_remote_console(const char* json){
    static std::string answer;
    const nlohmann::json request = nlohmann::json::parse(json ? json : "", nullptr, false);
    answer = jasperengine::console::remote::handle(request.is_discarded() ? nlohmann::json(nullptr) : request).dump();
    return answer.c_str();
}

namespace jasperengine::console::remote {

bool start(const std::string&, std::string* error){
    if (error)
        *error = "a web player has no socket: its page relays the requests";
    return false;
}
void stop(){}
bool running(){ return false; }
int port(){ return 0; }
bool pending(){ return false; }
void serviceRequests(){}

}

#else

namespace jasperengine::console::remote {

namespace {

#if defined(_WIN32)
    using RemoteSocket = SOCKET;
    using RemoteIoLength = int;
    const RemoteSocket REMOTE_NO_SOCKET = INVALID_SOCKET;
    void remoteClose(RemoteSocket s){ ::closesocket(s); }
    int remoteSendFlags(){ return 0; }
#else
    using RemoteIoLength = size_t;
    using RemoteSocket = int;
    const RemoteSocket REMOTE_NO_SOCKET = -1;
    void remoteClose(RemoteSocket s){ ::close(s); }
    // a client gone while we answer must not end the game (SIGPIPE)
    int remoteSendFlags(){
#if defined(MSG_NOSIGNAL)
        return MSG_NOSIGNAL;
#else
        return 0;
#endif
    }
#endif

    constexpr int REMOTE_ACCEPT_WAIT_MS = 200;
    // a client that says nothing this long is closed (the editor connects per request)
    constexpr int REMOTE_CLIENT_IDLE_MS = 60000;
    // how long a request waits for the main thread (a game held in a breakpoint, a long load)
    constexpr int REMOTE_ANSWER_WAIT_MS = 30000;

    struct RemoteWaiting {
        uint64_t serial = 0;
        nlohmann::json request;
    };

    struct RemoteServer {
        std::string token;
        RemoteSocket listener = REMOTE_NO_SOCKET;
        std::atomic<int> port{0};
        std::atomic<bool> running{false};
        std::thread thread;
        std::mutex mutex;
        std::condition_variable answered;
        std::deque<RemoteWaiting> waiting;
        std::map<uint64_t, nlohmann::json> answers;
        uint64_t nextSerial = 1;
    };

    RemoteServer* remoteServer = nullptr;
    std::atomic<bool> remoteRequestsWaiting{false};

    // -1 error, 0 timeout, 1 readable
    int remoteWaitReadable(RemoteSocket s, int timeoutMs){
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s, &set);
        timeval timeout;
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_usec = (timeoutMs % 1000) * 1000;
#if defined(_WIN32)
        return ::select(0, &set, nullptr, nullptr, &timeout);
#else
        return ::select(s + 1, &set, nullptr, nullptr, &timeout);
#endif
    }

    bool remoteSendAll(RemoteSocket s, const std::string& data){
        size_t sent = 0;
        while (sent < data.size()){
            const auto n = ::send(s, data.data() + sent, static_cast<RemoteIoLength>(data.size() - sent), remoteSendFlags());
            if (n <= 0)
                return false;
            sent += static_cast<size_t>(n);
        }
        return true;
    }

    // one line from the client (without the newline); false when it went, said nothing for
    // REMOTE_CLIENT_IDLE_MS, sent a line past MAX_REQUEST_BYTES, or the server stops
    bool remoteReadLine(RemoteServer& server, RemoteSocket client, std::string& buffer, std::string& line, bool& tooLong){
        tooLong = false;
        int idle = 0;
        while (true){
            const size_t newline = buffer.find('\n');
            if (newline != std::string::npos){
                line = buffer.substr(0, newline);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                buffer.erase(0, newline + 1);
                return true;
            }
            if (buffer.size() > MAX_REQUEST_BYTES){
                tooLong = true;
                return false;
            }
            if (!server.running.load())
                return false;
            const int ready = remoteWaitReadable(client, REMOTE_ACCEPT_WAIT_MS);
            if (ready < 0)
                return false;
            if (ready == 0){
                idle += REMOTE_ACCEPT_WAIT_MS;
                if (idle >= REMOTE_CLIENT_IDLE_MS)
                    return false;
                continue;
            }
            char chunk[4096];
            const auto n = ::recv(client, chunk, static_cast<RemoteIoLength>(sizeof(chunk)), 0);
            if (n <= 0)
                return false;
            buffer.append(chunk, static_cast<size_t>(n));
            idle = 0;
        }
    }

    // the same length and bytes, in a time that does not tell where they differ
    bool remoteSameToken(const std::string& given, const std::string& expected){
        if (given.size() != expected.size())
            return false;
        unsigned char difference = 0;
        for (size_t i = 0; i < given.size(); i++)
            difference |= static_cast<unsigned char>(given[i] ^ expected[i]);
        return difference == 0;
    }

    // a request to the main thread and its answer back (empty when the server stops first)
    nlohmann::json remoteAsk(RemoteServer& server, nlohmann::json request){
        std::unique_lock<std::mutex> lock(server.mutex);
        const uint64_t serial = server.nextSerial++;
        server.waiting.push_back({serial, std::move(request)});
        remoteRequestsWaiting.store(true);
        const bool got = server.answered.wait_for(lock, std::chrono::milliseconds(REMOTE_ANSWER_WAIT_MS), [&server, serial](){
            return server.answers.count(serial) > 0 || !server.running.load();
        });
        if (!got || !server.answers.count(serial)){
            for (auto it = server.waiting.begin(); it != server.waiting.end(); ++it){
                if (it->serial == serial){
                    server.waiting.erase(it);
                    break;
                }
            }
            return nlohmann::json();
        }
        nlohmann::json answer = std::move(server.answers[serial]);
        server.answers.erase(serial);
        return answer;
    }

    void remoteServeClient(RemoteServer& server, RemoteSocket client){
        std::string buffer, line;
        bool tooLong = false;
        // the token first
        if (!remoteReadLine(server, client, buffer, line, tooLong))
            return;
        const nlohmann::json hello = nlohmann::json::parse(line, nullptr, false);
        const bool trusted = hello.is_object() && hello.contains("token") && hello["token"].is_string() &&
                             remoteSameToken(hello["token"].get<std::string>(), server.token);
        if (!trusted){
            remoteSendAll(client, nlohmann::json({{"ok", false}, {"error", "bad token"}}).dump() + "\n");
            return;
        }
        if (!remoteSendAll(client, nlohmann::json({{"ok", true}}).dump() + "\n"))
            return;
        while (server.running.load()){
            if (!remoteReadLine(server, client, buffer, line, tooLong)){
                if (tooLong)
                    remoteSendAll(client, nlohmann::json({{"id", nullptr}, {"error", "a request line holds at most 64 KB"}}).dump() + "\n");
                return;
            }
            if (line.empty())
                continue;
            nlohmann::json request = nlohmann::json::parse(line, nullptr, false);
            nlohmann::json answer;
            if (request.is_discarded() || !request.is_object()){
                answer = {{"id", nullptr}, {"error", "a request is one JSON object a line"}};
            }else{
                const nlohmann::json id = request.contains("id") ? request["id"] : nlohmann::json(nullptr);
                answer = remoteAsk(server, std::move(request));
                if (answer.is_null())
                    answer = {{"id", id}, {"error", "the game did not run the request (it stopped, or its main thread is held)"}};
            }
            if (!remoteSendAll(client, answer.dump() + "\n"))
                return;
        }
    }

    void remoteAcceptLoop(RemoteServer* server){
        while (server->running.load()){
            const int ready = remoteWaitReadable(server->listener, REMOTE_ACCEPT_WAIT_MS);
            if (ready <= 0)
                continue;
            const RemoteSocket client = ::accept(server->listener, nullptr, nullptr);
            if (client == REMOTE_NO_SOCKET)
                continue;
#if defined(__APPLE__)
            int one = 1;
            ::setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
            remoteServeClient(*server, client);
            remoteClose(client);
        }
    }

    bool remoteOpenListener(RemoteServer& server, std::string& error){
#if defined(_WIN32)
        WSADATA data;
        if (::WSAStartup(MAKEWORD(2, 2), &data) != 0){
            error = "Winsock did not start";
            return false;
        }
        server.listener = ::WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
#elif defined(SOCK_CLOEXEC)
        server.listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
#else
        server.listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (server.listener != REMOTE_NO_SOCKET)
            ::fcntl(server.listener, F_SETFD, FD_CLOEXEC);
#endif
        if (server.listener == REMOTE_NO_SOCKET){
#if defined(_WIN32)
            error = "no socket (" + std::to_string(::WSAGetLastError()) + ")";
#else
            error = "no socket (errno " + std::to_string(errno) + ")";
#endif
            return false;
        }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        // loopback only: never reachable from another machine
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;
        if (::bind(server.listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || ::listen(server.listener, 4) != 0){
            error = "cannot listen on 127.0.0.1";
            remoteClose(server.listener);
            server.listener = REMOTE_NO_SOCKET;
            return false;
        }
        sockaddr_in bound{};
#if defined(_WIN32)
        int length = sizeof(bound);
#else
        socklen_t length = sizeof(bound);
#endif
        ::getsockname(server.listener, reinterpret_cast<sockaddr*>(&bound), &length);
        server.port = ntohs(bound.sin_port);
        return true;
    }

}

bool start(const std::string& token, std::string* error){
    std::string why;
    if (remoteServer){
        why = "it is already listening";
    }else if (token.size() < 16){
        why = "the token is too short (16 characters or more)";
    }else{
        auto* server = new RemoteServer();
        server->token = token;
        if (remoteOpenListener(*server, why)){
            server->running = true;
            remoteServer = server;
            server->thread = thread::spawnNamed("je-remote-console", [server](){ remoteAcceptLoop(server); });
            Log::print("%s%d", LISTENING_PREFIX, server->port.load());
            return true;
        }
        delete server;
    }
    Log::error("Remote console: %s", why.c_str());
    if (error)
        *error = why;
    return false;
}

void stop(){
    RemoteServer* server = remoteServer;
    if (!server)
        return;
    {
        std::lock_guard<std::mutex> lock(server->mutex);
        server->running = false;
    }
    server->answered.notify_all();
    if (server->thread.joinable())
        server->thread.join();
    remoteClose(server->listener);
#if defined(_WIN32)
    ::WSACleanup();
#endif
    remoteServer = nullptr;
    remoteRequestsWaiting.store(false);
    delete server;
}

bool running(){
    return remoteServer && remoteServer->running.load();
}

int port(){
    return remoteServer ? remoteServer->port.load() : 0;
}

bool pending(){
    return remoteRequestsWaiting.load(std::memory_order_relaxed);
}

void serviceRequests(){
    RemoteServer* server = remoteServer;
    if (!server)
        return;
    for (int i = 0; i < REQUESTS_PER_FRAME; i++){
        RemoteWaiting next;
        {
            std::lock_guard<std::mutex> lock(server->mutex);
            if (server->waiting.empty()){
                remoteRequestsWaiting.store(false);
                return;
            }
            next = std::move(server->waiting.front());
            server->waiting.pop_front();
            remoteRequestsWaiting.store(!server->waiting.empty());
        }
        // (outside the lock: a command may log, and a log line must not wait for a client)
        nlohmann::json answer = handle(next.request);
        {
            std::lock_guard<std::mutex> lock(server->mutex);
            server->answers[next.serial] = std::move(answer);
        }
        server->answered.notify_all();
    }
}

}  // namespace jasperengine::console::remote

#endif

#endif // JASPERENGINE_REMOTE_CONSOLE
