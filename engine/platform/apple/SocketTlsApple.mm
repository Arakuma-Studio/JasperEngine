// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Network.framework performs DNS, SNI, TLS and trust evaluation for both TCP and WSS.
// Only the worker touches NativeStream. A cancelled connection can still complete its
// last send or receive, so the blocks capture a separate, bounded buffer.
#if defined(__APPLE__)

#import <Foundation/Foundation.h>
#import <Network/Network.h>

#include "net/SocketNative.h"

#include <algorithm>
#include <arpa/inet.h>
#include <condition_variable>
#include <cstring>

namespace jasperengine::sockets {

    struct AppleIO {
        std::mutex mutex;
        std::condition_variable changed;
        bool ready = false, failed = false, eof = false;
        bool receiving = false, sending = false;
        std::string input;
        int sent = 0;
        std::string detail;
    };

    static void appleEndpoint(nw_endpoint_t endpoint, std::string& host, int& port){
        if (!endpoint || nw_endpoint_get_type(endpoint) != nw_endpoint_type_address) return;
        char* text = nw_endpoint_copy_address_string(endpoint);
        if (text){
            host = text;
            free(text);
        }
        port = nw_endpoint_get_port(endpoint);
    }

    static nw_endpoint_t appleBind(const SocketOptions& opt){
        const auto& address = opt.localAddress;
        if (opt.family == 6 || address.find(':') != std::string::npos){
            sockaddr_in6 addr{};
            addr.sin6_family = AF_INET6;
            addr.sin6_len = sizeof(addr);
            addr.sin6_port = htons((uint16_t)opt.localPort);
            if (!address.empty() && inet_pton(AF_INET6, address.c_str(), &addr.sin6_addr) != 1) return nil;
            return nw_endpoint_create_address((const sockaddr*)&addr);
        }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_len = sizeof(addr);
        addr.sin_port = htons((uint16_t)opt.localPort);
        if (!address.empty() && inet_pton(AF_INET, address.c_str(), &addr.sin_addr) != 1) return nil;
        return nw_endpoint_create_address((const sockaddr*)&addr);
    }

    class AppleStream final : public TlsChannel {
        nw_connection_t connection = nil;
        std::shared_ptr<AppleIO> io = std::make_shared<AppleIO>();
        int sendSize = 16384, receiveSize = 16384;

    public:
        ~AppleStream() override{
            if (connection) nw_connection_cancel(connection);
        }

        bool handshake(NativeStream& stream) override{
            @autoreleasepool {
                const auto& opt = stream.link.options;
                // The system sizes the TCP windows. Limit the application I/O submitted
                // to it as well as the separate engine send and receive queues.
                if (opt.sendBufferSize) sendSize = std::min(sendSize, opt.sendBufferSize);
                if (opt.receiveBufferSize) receiveSize = std::min(receiveSize, opt.receiveBufferSize);
                nw_endpoint_t peer = nw_endpoint_create_host(opt.host.c_str(), std::to_string(opt.port).c_str());
                const bool noDelay = opt.noDelay, keepAlive = opt.keepAlive;
                nw_parameters_t parameters = nw_parameters_create_secure_tcp(
                    NW_PARAMETERS_DEFAULT_CONFIGURATION, ^(nw_protocol_options_t tcp) {
                        nw_tcp_options_set_no_delay(tcp, noDelay);
                        nw_tcp_options_set_enable_keepalive(tcp, keepAlive);
                    });
                if (!parameters || !peer) return false;
                if (opt.family){
                    auto stack = nw_parameters_copy_default_protocol_stack(parameters);
                    auto ip = nw_protocol_stack_copy_internet_protocol(stack);
                    nw_ip_options_set_version(ip, opt.family == 6 ? nw_ip_version_6 : nw_ip_version_4);
                }
                if (!opt.localAddress.empty() || opt.localPort){
                    nw_endpoint_t local = appleBind(opt);
                    if (!local){
                        stream.link.fail("invalid_address", "invalid local address");
                        return false;
                    }
                    nw_parameters_set_local_endpoint(parameters, local);
                }
                connection = nw_connection_create(peer, parameters);
                if (!connection) return false;
                const auto shared = io;
                nw_connection_set_queue(connection, dispatch_queue_create("com.jaspergameengine.tls", DISPATCH_QUEUE_SERIAL));
                nw_connection_set_state_changed_handler(connection, ^(nw_connection_state_t state, nw_error_t error) {
                    std::lock_guard<std::mutex> lock(shared->mutex);
                    if (state == nw_connection_state_ready) shared->ready = true;
                    // A certificate rejection can arrive as waiting with a TLS error.
                    // Keep waiting for path changes only when the handshake has not failed.
                    const bool tlsError = state == nw_connection_state_waiting && error &&
                                          nw_error_get_error_domain(error) == nw_error_domain_tls;
                    if (tlsError || state == nw_connection_state_failed || state == nw_connection_state_cancelled){
                        shared->failed = true;
                        if (error) shared->detail = "Network.framework connection failed (" + std::to_string(nw_error_get_error_code(error)) + ")";
                    }
                    shared->changed.notify_all();
                });
                nw_connection_start(connection);
                {
                    std::unique_lock<std::mutex> lock(io->mutex);
                    while (!io->ready && !io->failed && !stream.expired())
                        io->changed.wait_for(lock, std::chrono::milliseconds(20));
                    if (!io->ready || io->failed){
                        stream.detail = io->detail;
                        return false;
                    }
                }
                auto path = nw_connection_copy_current_path(connection);
                if (path){
                    appleEndpoint(nw_path_copy_effective_local_endpoint(path), stream.link.localAddress, stream.link.localPort);
                    appleEndpoint(nw_path_copy_effective_remote_endpoint(path), stream.link.remoteAddress, stream.link.remotePort);
                }
                return true;
            }
        }

        int read(char* data, int length) override{
            std::lock_guard<std::mutex> lock(io->mutex);
            if (!io->input.empty()){
                const int count = std::min(length, (int)io->input.size());
                std::memcpy(data, io->input.data(), (size_t)count);
                io->input.erase(0, (size_t)count);
                return count;
            }
            if (io->failed) return ioError;
            if (io->eof) return 0;
            if (!io->receiving){
                io->receiving = true;
                const auto shared = io;
                nw_connection_receive(connection, 1, (uint32_t)receiveSize,
                    ^(dispatch_data_t content, nw_content_context_t, bool complete, nw_error_t error) {
                        std::lock_guard<std::mutex> guard(shared->mutex);
                        shared->receiving = false;
                        if (content){
                            dispatch_data_apply(content, ^bool(dispatch_data_t, size_t, const void* bytes, size_t size) {
                                shared->input.append((const char*)bytes, size);
                                return true;
                            });
                        }
                        if (complete) shared->eof = true;
                        if (error) shared->failed = true;
                    });
            }
            return wouldBlock;
        }

        int write(const char* data, int length) override{
            std::lock_guard<std::mutex> lock(io->mutex);
            if (io->failed) return ioError;
            if (io->sent) return std::exchange(io->sent, 0);
            if (!io->sending){
                io->sending = true;
                const auto shared = io;
                const int count = std::min(length, sendSize);
                // DEFAULT copies the bytes before the worker can reuse its buffer.
                dispatch_data_t bytes = dispatch_data_create(data, (size_t)count, nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
                nw_connection_send(connection, bytes, NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, true, ^(nw_error_t error) {
                    std::lock_guard<std::mutex> guard(shared->mutex);
                    shared->sending = false;
                    if (error) shared->failed = true;
                    else shared->sent = count;
                });
            }
            return wouldBlock;
        }
    };

    bool tlsAvailable(){ return true; }
    std::unique_ptr<TlsChannel> createTls(){ return std::make_unique<AppleStream>(); }
}

#endif
