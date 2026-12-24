// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "net/Http.h"
#include "net/Network.h"
#include "support/AsyncReceipts.h"
#include "thread/MainThreadQueue.h"

#include <gtest/gtest.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <memory>
#include <string>

namespace NetworkTest_cpp {

using namespace jasperengine;

namespace {

    struct BlockedLookup {
        jobs::Event entered, release, abandoned, done;

        void hold(){
            entered.set();
            // Hang guard for a regression that waits for DNS even during shutdown.
            if (!release.waitFor(5000)) abandoned.set();
            done.set();
        }
    };

    class NetworkDns : public ::testing::Test {
    protected:
        std::shared_ptr<BlockedLookup> lookup = std::make_shared<BlockedLookup>();

        void SetUp() override{
            MainThreadQueue::setMainThread();
            sockets::setLookupProbeForTests([held = lookup] { held->hold(); });
        }

        void TearDown() override{
            lookup->release.set();
            Network::terminate();
            Http::terminate();
            sockets::setLookupProbeForTests({});
            MainThreadQueue::clear();
        }

        void expectStillBlocked(){
            EXPECT_FALSE(lookup->abandoned.isSet());
            lookup->release.set();
            EXPECT_TRUE(lookup->done.waitFor(5000));
        }

        HttpRequestDesc direct(){
            HttpRequestDesc desc;
            desc.url = "http://localhost:1/";
            desc.http1 = true;
            return desc;
        }
    };
}

TEST_F(NetworkDns, TerminateLeavesTheLookupBehind){
    SocketOptions options;
    options.transport = SocketTransport::Tcp;
    options.host = "localhost";
    options.port = 1;
    Network::connect(options, {});
    ASSERT_TRUE(lookup->entered.waitFor(5000));
    Network::terminate();
    expectStillBlocked();
}

TEST_F(NetworkDns, DirectHttpShutdownLeavesTheLookupBehind){
    Http::send(direct(), {});
    ASSERT_TRUE(lookup->entered.waitFor(5000));
    Http::terminate();
    expectStillBlocked();
}

TEST_F(NetworkDns, ConnectTimeoutCoversLookup){
    auto desc = direct();
    desc.connectTimeout = 0.1;
    std::string error;
    Http::send(desc, [&](const HttpResponse& response){ error = response.errorCode; });
    ASSERT_TRUE(lookup->entered.waitFor(5000));
    HttpTesting::runningTransfers(HttpTesting::Wait::Idle);
    MainThreadQueue::drain();
    EXPECT_EQ(error, "timeout");
    expectStillBlocked();
}

namespace {

    // The editor's HTTP server uses POSIX APIs. Exercise the native HTTP stack
    // in the core suite too, including WinHTTP on the Windows PR runner.
    struct LoopbackSocket {
#ifdef _WIN32
        SOCKET fd = INVALID_SOCKET;
        using Size = int;
        bool valid() const{ return fd != INVALID_SOCKET; }
        ~LoopbackSocket(){ if (valid()) closesocket(fd); }
#else
        int fd = -1;
        using Size = socklen_t;
        bool valid() const{ return fd >= 0; }
        ~LoopbackSocket(){ if (valid()) ::close(fd); }
#endif
        bool readable() const{
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(fd, &ready);
            timeval guard{5, 0};
            return select((int)fd + 1, &ready, nullptr, nullptr, &guard) > 0;
        }
    };

    class NetworkHttp : public ::testing::Test {
    protected:
        void TearDown() override{
            Http::terminate();
            MainThreadQueue::clear();
        }
    };
}

TEST_F(NetworkHttp, GzipUsesTheDecodedLength){
    MainThreadQueue::setMainThread();
    ASSERT_TRUE(Network::capabilities().tcp); // initializes Winsock
    LoopbackSocket listener{::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    ASSERT_TRUE(listener.valid());
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ASSERT_EQ(::bind(listener.fd, (sockaddr*)&local, sizeof(local)), 0);
    ASSERT_EQ(::listen(listener.fd, 1), 0);
    LoopbackSocket::Size size = sizeof(local);
    ASSERT_EQ(getsockname(listener.fd, (sockaddr*)&local, &size), 0);
    HttpRequestDesc desc;
    desc.url = "http://127.0.0.1:" + std::to_string(ntohs(local.sin_port)) + "/";
    desc.http1 = false;
    HttpResponse response;
    Http::send(desc, [&](const HttpResponse& r){ response = r; });
    ASSERT_TRUE(listener.readable());
    {
        LoopbackSocket client{::accept(listener.fd, nullptr, nullptr)};
        ASSERT_TRUE(client.valid());
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos){
            ASSERT_TRUE(client.readable());
            char chunk[1024];
            const int n = (int)::recv(client.fd, chunk, sizeof(chunk), 0);
            ASSERT_GT(n, 0);
            request.append(chunk, (size_t)n);
        }
        // gzip.compress(b"hello from Jasper " * 100, mtime=0)
        static constexpr char reply[] =
            "HTTP/1.1 200 OK\r\nContent-Length: 53\r\nContent-Encoding: gzip\r\nConnection: close\r\n\r\n"
            "\x1f\x8b\x08\x00\x00\x00\x00\x00\x02\x03\xcb\x48\xcd\xc9\xc9\x57\x48\x2b"
            "\xca\xcf\x55\xf0\x4a\x2c\x2e\x48\x2d\x52\xc8\x18\x15\x19\x15\x19\x15\x19"
            "\x15\x19\x15\x19\x15\x19\x31\x22\x00\x73\x72\x73\xe8\x08\x07\x00\x00";
        constexpr int length = sizeof(reply) - 1;
        ASSERT_EQ(::send(client.fd, reply, length, 0), length);
    }
    HttpTesting::runningTransfers(HttpTesting::Wait::Idle);
    MainThreadQueue::drain();
    ASSERT_TRUE(response.ok) << response.error;
    std::string expected;
    for (int i = 0; i < 100; ++i) expected += "hello from Jasper ";
    EXPECT_EQ(std::string(response.body.begin(), response.body.end()), expected);
    EXPECT_EQ(response.bytesReceived, expected.size());
}

}
