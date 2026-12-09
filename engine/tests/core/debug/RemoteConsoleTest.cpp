// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The remote console's player side (docs/specs/console-variables-and-remote-console.md AC10):
// one request's answer, and the loopback listener that needs the run's token and hands its
// requests to the main thread.

#include "debug/ConsoleCommands.h"
#include "debug/RemoteConsole.h"

#include "Log.h"

#include "LogCapture.h"

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace RemoteConsoleTest_cpp {

using namespace jasperengine;
using namespace jasperengine::console;
using jasperengine::test::LogCapture;

#if JASPERENGINE_REMOTE_CONSOLE

namespace {

    class RemoteConsole : public ::testing::Test {
    protected:
        void SetUp() override{
            console::reset();
            console::setCommandsEnabled(true);
            CommandSpec ping;
            ping.name = "ping";
            ping.args = {ArgSpec{"times", ArgType::Int, true, "1", 1, 5, {}}};
            ping.run = [](Call& call){
                call.print("pong x" + std::to_string(call.args()[0].i));
                call.setValue(call.args()[0].i);
            };
            ASSERT_TRUE(console::add(ping));
        }
        void TearDown() override{
            remote::stop();
            console::reset();
        }
    };

#if defined(_WIN32)
    using ClientSocket = SOCKET;
    const ClientSocket NO_CLIENT = INVALID_SOCKET;
    void closeClient(ClientSocket s){ closesocket(s); }
#else
    using ClientSocket = int;
    const ClientSocket NO_CLIENT = -1;
    void closeClient(ClientSocket s){ close(s); }
#endif

    // a client of the listener: one line out, one line in
    struct Client {
        ClientSocket socket = NO_CLIENT;
        std::string buffer;

        bool connectTo(int port){
            socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_port = htons(static_cast<uint16_t>(port));
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            return socket != NO_CLIENT && ::connect(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
        }
        void send(const std::string& line){
            const std::string data = line + "\n";
            ::send(socket, data.data(), static_cast<int>(data.size()), 0);
        }
        // the next line, "" at the end of the stream
        std::string receive(){
            while (buffer.find('\n') == std::string::npos){
                char chunk[1024];
                const auto n = ::recv(socket, chunk, static_cast<int>(sizeof(chunk)), 0);
                if (n <= 0)
                    return std::string();
                buffer.append(chunk, static_cast<size_t>(n));
            }
            const size_t newline = buffer.find('\n');
            const std::string line = buffer.substr(0, newline);
            buffer.erase(0, newline + 1);
            return line;
        }
        ~Client(){
            if (socket != NO_CLIENT)
                closeClient(socket);
        }
    };

    // the main thread's frames while `client` runs: a request is answered only by serviceRequests
    void serveWhile(std::thread& client, std::atomic<bool>& done){
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!done.load() && std::chrono::steady_clock::now() < until){
            if (remote::pending())
                remote::serviceRequests();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        client.join();
    }

    const std::string token = "0123456789abcdef0123456789abcdef";

}

// AC10: a command answers {id, result} with the console's result, a completion {id, completion},
// anything else {id, error}; the gate applies (the source is Agent)
TEST_F(RemoteConsole, HandleRunsCommandsAndCompletes){
    nlohmann::json answer = remote::handle({{"id", 3}, {"command", "ping 2"}});
    EXPECT_EQ(answer["id"], 3);
    EXPECT_EQ(answer["result"]["status"], "ok");
    EXPECT_EQ(answer["result"]["lines"], (nlohmann::json{"pong x2"}));
    EXPECT_EQ(answer["result"]["value"], 2);
    answer = remote::handle({{"id", 4}, {"command", "ping 9"}});
    EXPECT_EQ(answer["result"]["status"], "usage");
    EXPECT_EQ(answer["result"]["usage"], "ping [times=1]");

    answer = remote::handle({{"id", 5}, {"complete", "pi"}, {"cursor", 2}});
    EXPECT_EQ(answer["completion"]["replacement"], "ping ");
    EXPECT_EQ(answer["completion"]["start"], 0);
    answer = remote::handle({{"id", 6}, {"complete", "pi"}});
    EXPECT_EQ(answer["completion"]["candidates"], (nlohmann::json{"ping"})) << "no cursor: the end";

    answer = remote::handle({{"id", 7}, {"nonsense", true}});
    EXPECT_TRUE(answer.contains("error"));
    EXPECT_EQ(answer["id"], 7);

    console::setCommandsEnabled(false);
    answer = remote::handle({{"id", 8}, {"command", "ping"}});
    EXPECT_EQ(answer["result"]["status"], "disabled") << "Console Commands gates the remote console";
}

// AC10: the listener says its port (never the token), closes a client with another token, and
// answers one holding the token once the main thread serviced its request
TEST_F(RemoteConsole, LoopbackListenerNeedsTheToken){
    LogCapture log;
    std::string error;
    EXPECT_FALSE(remote::start("short", &error));
    EXPECT_NE(error.find("too short"), std::string::npos);
    EXPECT_FALSE(remote::running());
    log = LogCapture();

    ASSERT_TRUE(remote::start(token, &error)) << error;
    ASSERT_TRUE(remote::running());
    const int port = remote::port();
    ASSERT_GT(port, 0);
    EXPECT_TRUE(log.contains(std::string(remote::LISTENING_PREFIX) + std::to_string(port)));
    EXPECT_FALSE(log.contains(token)) << "the token is never logged";
    EXPECT_FALSE(remote::pending());

    {
        Client stranger;
        ASSERT_TRUE(stranger.connectTo(port));
        stranger.send(nlohmann::json({{"token", "ffffffffffffffffffffffffffffffff"}}).dump());
        const nlohmann::json refused = nlohmann::json::parse(stranger.receive(), nullptr, false);
        EXPECT_EQ(refused.value("ok", true), false);
        EXPECT_EQ(refused.value("error", ""), "bad token");
        EXPECT_EQ(stranger.receive(), "") << "then the connection closes";
    }
    EXPECT_FALSE(remote::pending()) << "nothing reached the main thread";

    std::atomic<bool> done{false};
    nlohmann::json hello, answer, completion, malformed;
    std::thread client([&](){
        Client editor;
        if (editor.connectTo(port)){
            editor.send(nlohmann::json({{"token", token}}).dump());
            hello = nlohmann::json::parse(editor.receive(), nullptr, false);
            editor.send(nlohmann::json({{"id", 1}, {"command", "ping 3"}}).dump());
            answer = nlohmann::json::parse(editor.receive(), nullptr, false);
            editor.send(nlohmann::json({{"id", 2}, {"complete", "pin"}, {"cursor", 3}}).dump());
            completion = nlohmann::json::parse(editor.receive(), nullptr, false);
            editor.send("not json");
            malformed = nlohmann::json::parse(editor.receive(), nullptr, false);
        }
        done = true;
    });
    serveWhile(client, done);
    EXPECT_EQ(hello, (nlohmann::json{{"ok", true}}));
    EXPECT_EQ(answer["id"], 1);
    EXPECT_EQ(answer["result"]["lines"], (nlohmann::json{"pong x3"}));
    EXPECT_EQ(answer["result"]["ok"], true);
    EXPECT_EQ(completion["completion"]["replacement"], "ping ");
    EXPECT_TRUE(malformed.contains("error")) << malformed.dump();

    remote::stop();
    EXPECT_FALSE(remote::running());
    EXPECT_EQ(remote::port(), 0);
    Client late;
    EXPECT_FALSE(late.connectTo(port) && !late.receive().empty()) << "nothing listens once stopped";
}

#endif

}  // namespace RemoteConsoleTest_cpp
