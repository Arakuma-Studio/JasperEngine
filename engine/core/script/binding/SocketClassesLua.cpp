// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LuaBinding.h"
#include "lua.hpp"
#include "LuaBridge.h"

#include "Log.h"
#include "net/Network.h"
#include "script/binding/NetClassesLua.h"
#include "script/binding/NetworkPeer.h"
#include "script/binding/NetLuaValues.h"

#include <array>
#include <cassert>
#include <limits>
#include <string_view>

#ifndef DISABLE_LUA_BINDINGS
namespace jasperengine::netlua {

    using Event = SocketEvent::Type;
    constexpr const char* handlerNames[] = {
        "onOpen", "onMessage", "onPing", "onPong", "onError", "onReconnect", "onClose", "onUpdate"
    };

    struct SocketCallbacks {
        LuaRegistrySlot self;
        std::array<LuaRegistrySlot, std::size(handlerNames)> handlers;
        void dispatch(const SocketEvent& event){
            assert(LuaBinding::isLuaThread());
            lua_State* L = LuaBinding::getLuaState();
            if (!L || !self.isSet()) return;
            const int top = lua_gettop(L);
            const auto idx = (size_t)event.type;
            if (!handlers[idx].push(L)) return;
            switch (event.type){
                case Event::Open:
                    break;
                case Event::Message:
                    pushString(L, event.data);
                    lua_pushboolean(L, event.binary);
                    break;
                case Event::Ping:
                case Event::Pong:
                    pushString(L, event.data);
                    break;
                case Event::Error:
                    pushString(L, event.errorCode);
                    pushString(L, event.data);
                    break;
                case Event::Reconnect:
                    lua_pushinteger(L, event.code);
                    lua_pushnumber(L, event.delay);
                    break;
                case Event::Update:
                    lua_pushnumber(L, event.time);
                    break;
                case Event::Close:
                    lua_pushinteger(L, event.code);
                    pushString(L, event.data);
                    lua_pushboolean(L, event.clean);
                    break;
            }
            self.push(L);
            if (event.type == Event::Message && !event.address.empty()){
                pushString(L, event.address);
                lua_pushinteger(L, event.port);
            }
            if (LuaBinding::pcallWithTraceback(L, lua_gettop(L) - top - 1, 0) != LUA_OK){
                Log::error("Lua error in socket %s: %s", handlerNames[idx], LuaBinding::getLuaStackErrorString(L, -1).c_str());
            }
            lua_settop(L, top);
        }
    };

    struct SocketLua : std::enable_shared_from_this<SocketLua> {
        std::shared_ptr<NetworkSocket> socket;
        bool unconnected = false;
        // The network entry owns the registry slots. The userdata may outlive that
        // entry without keeping the handlers (which can capture self) alive.
        std::weak_ptr<SocketCallbacks> callbacks;
        uint32_t getId() const { return socket->id(); }
        std::string getProtocol() const { return socket->protocol(); }
        int getHandshakeStatus() const { return socket->handshakeStatus(); }
        std::string getLastError() const { return socket->lastError(); }
        std::string getLocalAddress() const { return socket->localAddress(); }
        int getLocalPort() const { return socket->localPort(); }
        std::string getRemoteAddress() const { return socket->remoteAddress(); }
        int getRemotePort() const { return socket->remotePort(); }
        size_t getBufferedAmount() const { return socket->bufferedAmount(); }
        size_t getMaxDatagramSize() const { return socket->maxDatagramSize(); }
        bool isOpen() const { return socket->isOpen(); }
        bool isDone() const { return socket->isDone(); }
        void abort(){ socket->abort(); }

        std::string getState() const{
            static const char* names[] = {"connecting", "open", "reconnecting", "closing", "closed"};
            return names[(size_t)socket->state()];
        }

        std::string getTransport() const{
            static const char* names[] = {"websocket", "tcp", "udp", "webtransport"};
            return names[(size_t)socket->transport()];
        }
    };

    static SocketLua* checkSocket(lua_State* L){
        if (luabridge::isInstance<SocketLua>(L, 1)){
            auto object = luabridge::get<SocketLua*>(L, 1);
            if (object && object.value()) return object.value();
        }
        luaL_error(L, "expected a NetworkSocket (call methods with ':')");
        return nullptr;
    }

    template<Event event>
    static int getCallback(lua_State* L){
        auto callbacks = checkSocket(L)->callbacks.lock();
        if (!callbacks || !callbacks->handlers[(size_t)event].push(L)) lua_pushnil(L);
        return 1;
    }

    template<Event event>
    static int setCallback(lua_State* L){
        auto* self = checkSocket(L);
        if (!lua_isfunction(L, 2) && !lua_isnil(L, 2))
            return luaL_error(L, "%s must be a function or nil", handlerNames[(size_t)event]);
        if (auto callbacks = self->callbacks.lock()){
            auto& slot = callbacks->handlers[(size_t)event];
            if (lua_isnil(L, 2)) slot.reset();
            else slot.set(L, 2);
            if constexpr (event == Event::Update) self->socket->setUpdatesEnabled(slot.isSet());
        }
        return 0;
    }

    static int sentResult(lua_State* L, const NetworkSocket& socket, bool ok){
        lua_pushboolean(L, ok);
        if (ok) return 1;
        pushString(L, socket.lastError());
        return 2;
    }

    static int socketSend(lua_State* L){
        auto& socket = *checkSocket(L)->socket;
        luaL_checktype(L, 2, LUA_TSTRING);
        if (!lua_isnoneornil(L, 3)) luaL_checktype(L, 3, LUA_TBOOLEAN);
        const auto data = luaString(L, 2);
        return sentResult(L, socket, lua_isnoneornil(L, 3) ? socket.send(data) : socket.send(data, lua_toboolean(L, 3) != 0));
    }

    static int socketSendBinary(lua_State* L){
        auto& socket = *checkSocket(L)->socket;
        luaL_checktype(L, 2, LUA_TSTRING);
        return sentResult(L, socket, socket.send(luaString(L, 2), true));
    }

    static int socketSendTo(lua_State* L){
        auto& socket = *checkSocket(L)->socket;
        luaL_checktype(L, 2, LUA_TSTRING);
        const auto port = luaL_checkinteger(L, 3);
        if (port < 1 || port > 65535) return luaL_error(L, "expected a port in 1..65535");
        luaL_checktype(L, 4, LUA_TSTRING);
        return sentResult(L, socket, socket.sendTo(luaString(L, 2), (int)port, luaString(L, 4)));
    }

    static int socketPing(lua_State* L){
        auto& socket = *checkSocket(L)->socket;
        if (!lua_isnoneornil(L, 2)) luaL_checktype(L, 2, LUA_TSTRING);
        return sentResult(L, socket, socket.ping(luaString(L, 2)));
    }

    static int socketClose(lua_State* L){
        auto& socket = *checkSocket(L)->socket;
        const auto code = luaL_optinteger(L, 2, 1000);
        if (!lua_isnoneornil(L, 3)) luaL_checktype(L, 3, LUA_TSTRING);
        return sentResult(L, socket, socket.close(code >= 0 && code <= 4999 ? (int)code : 0, luaString(L, 3)));
    }

    static int socketHeaders(lua_State* L){
        pushHeaders(L, checkSocket(L)->socket->headers());
        return 1;
    }

    static int socketHeaderList(lua_State* L){
        pushPairs(L, checkSocket(L)->socket->headers());
        return 1;
    }

    static int socketStats(lua_State* L){
        const auto& stats = checkSocket(L)->socket->stats();
        lua_createtable(L, 0, 6);
        integerField(L, "bytesSent", stats.bytesSent);
        integerField(L, "bytesReceived", stats.bytesReceived);
        integerField(L, "messagesSent", stats.messagesSent);
        integerField(L, "messagesReceived", stats.messagesReceived);
        integerField(L, "reconnects", stats.reconnects);
        lua_pushnumber(L, stats.roundTripTime);
        lua_setfield(L, -2, "roundTripTime");
        return 1;
    }

    static int networkStats(lua_State* L){
        const auto stats = Network::getStats();
        lua_createtable(L, 0, 8);
        integerField(L, "active", stats.active);
        integerField(L, "opened", stats.opened);
        integerField(L, "closed", stats.closed);
        integerField(L, "failed", stats.failed);
        integerField(L, "reconnects", stats.reconnects);
        integerField(L, "bytesSent", stats.bytesSent);
        integerField(L, "bytesReceived", stats.bytesReceived);
        boolField(L, "offline", Http::isOfflineSimulated());
        return 1;
    }

    static int networkCaps(lua_State* L){
        const auto caps = Network::capabilities();
        lua_createtable(L, 0, 12);
        boolField(L, "webSocket", caps.webSocket);
        boolField(L, "webSocketHeaders", caps.webSocketHeaders);
        boolField(L, "webSocketPing", caps.webSocketPing);
        boolField(L, "tcp", caps.tcp);
        boolField(L, "udp", caps.udp);
        boolField(L, "tls", caps.tls);
        boolField(L, "webTransport", caps.webTransport);
        boolField(L, "webTransportHeaders", caps.webTransportHeaders);
        boolField(L, "webTransportProtocols", caps.webTransportProtocols);
        boolField(L, "http", Http::isAvailable());
        boolField(L, "http1", caps.tcp && Http::isAvailable());
        boolField(L, "browser",
#ifdef __EMSCRIPTEN__
                  true
#else
                  false
#endif
        );
        return 1;
    }

    template<class T>
    struct OptionField {
        const char* name;
        T SocketOptions::*field;
    };

    static bool socketOption(lua_State* L, const std::string& key, SocketOptions& opt, SocketCallbacks& callbacks,
                             AsyncOwner& owner, std::string& error){
        const int type = lua_type(L, -1);
        for (size_t i = 0; i < std::size(handlerNames); ++i){
            if (key != handlerNames[i]) continue;
            if (type != LUA_TFUNCTION) return false;
            callbacks.handlers[i].set(L, -1);
            return true;
        }
        if (key == "owner") return AsyncOwners::fromLua(L, -1, owner, error);
        if (key == "cookieJar"){
            opt.cookieJar = readCookieJar(L, -1);
            if (!opt.cookieJar) error = "expected Http.newCookieJar()";
            return (bool)opt.cookieJar;
        }
        if (key == "query" || key == "headers")
            return type == LUA_TTABLE && readPairs(L, -1, key, key == "query" ? opt.query : opt.headers, error);
        if (key == "protocols" || key == "serverCertificateHashes"){
            if (!denseArray(L, -1)) return false;
            auto& strings = key == "protocols" ? opt.protocols : opt.serverCertificateHashes;
            const int n = (int)lua_rawlen(L, -1);
            for (int i = 1; i <= n; i++){
                lua_rawgeti(L, -1, i);
                if (lua_type(L, -1) != LUA_TSTRING) return false;
                strings.push_back(luaString(L, -1));
                lua_pop(L, 1);
            }
            return true;
        }
        static const OptionField<double> seconds[] = {
            {"connectTimeout", &SocketOptions::connectTimeout}, {"writeTimeout", &SocketOptions::writeTimeout},
            {"closeTimeout", &SocketOptions::closeTimeout}, {"idleTimeout", &SocketOptions::idleTimeout},
            {"pingInterval", &SocketOptions::pingInterval}, {"pongTimeout", &SocketOptions::pongTimeout},
            {"reconnectDelay", &SocketOptions::reconnectDelay}, {"reconnectMaxDelay", &SocketOptions::reconnectMaxDelay},
            {"reconnectFactor", &SocketOptions::reconnectFactor}
        };
        for (const auto& field : seconds){
            if (key != field.name) continue;
            if (type != LUA_TNUMBER) return false;
            opt.*field.field = lua_tonumber(L, -1);
            return true;
        }
        static const OptionField<size_t> limits[] = {
            {"maxMessageSize", &SocketOptions::maxMessageSize}, {"maxPendingBytes", &SocketOptions::maxPendingBytes},
            {"maxPendingMessages", &SocketOptions::maxPendingMessages}
        };
        for (const auto& field : limits){
            if (key != field.name) continue;
            const auto n = lua_tointeger(L, -1);
            if (!lua_isinteger(L, -1) || n < 1 || n > (1 << 30)) return false;
            opt.*field.field = (size_t)n;
            return true;
        }
        static const OptionField<int> integers[] = {
            {"reconnectAttempts", &SocketOptions::reconnectAttempts}, {"localPort", &SocketOptions::localPort},
            {"family", &SocketOptions::family}, {"sendBufferSize", &SocketOptions::sendBufferSize},
            {"receiveBufferSize", &SocketOptions::receiveBufferSize}, {"multicastTtl", &SocketOptions::multicastTtl},
            {"multicastInterfaceIndex", &SocketOptions::multicastInterfaceIndex}
        };
        for (const auto& field : integers){
            if (key != field.name) continue;
            const auto n = lua_tointeger(L, -1);
            if (!lua_isinteger(L, -1) || n < -1 || n > std::numeric_limits<int>::max()) return false;
            opt.*field.field = (int)n;
            return true;
        }
        static const OptionField<bool> flags[] = {
            {"allowPooling", &SocketOptions::allowPooling}, {"requireUnreliable", &SocketOptions::requireUnreliable},
            {"tls", &SocketOptions::tls}, {"noDelay", &SocketOptions::noDelay}, {"keepAlive", &SocketOptions::keepAlive},
            {"broadcast", &SocketOptions::broadcast}, {"datagrams", &SocketOptions::datagrams},
            {"multicastLoop", &SocketOptions::multicastLoop}
        };
        for (const auto& field : flags){
            if (key != field.name) continue;
            if (type != LUA_TBOOLEAN) return false;
            opt.*field.field = lua_toboolean(L, -1) != 0;
            return true;
        }
        static const OptionField<std::string> strings[] = {
            {"congestionControl", &SocketOptions::congestionControl},
            {"localAddress", &SocketOptions::localAddress}, {"multicastGroup", &SocketOptions::multicastGroup},
            {"multicastInterface", &SocketOptions::multicastInterface},
            {"webSocketUrl", &SocketOptions::webSocketUrl}, {"webTransportUrl", &SocketOptions::webTransportUrl}
        };
        for (const auto& field : strings){
            if (key != field.name) continue;
            if (type != LUA_TSTRING) return false;
            opt.*field.field = luaString(L, -1);
            return true;
        }
        error = "unknown socket option '" + key + "'";
        return false;
    }

    static int connectImpl(lua_State* L, SocketTransport transport, bool unconnected){
        auto fail = [&](const std::string& error){ pushString(L, error); return -1; };
        SocketOptions opt;
        opt.transport = transport;
        opt.unconnected = unconnected;
        int options = 1;
        if (!unconnected){
            if (transport == SocketTransport::WebSocket || transport == SocketTransport::WebTransport){
                if (lua_type(L, 1) != LUA_TSTRING) return fail("expected a URL string");
                opt.url = luaString(L, 1);
                options = 2;
            } else {
                const auto port = lua_tointeger(L, 2);
                if (lua_type(L, 1) != LUA_TSTRING || !lua_isinteger(L, 2) || port < 1 || port > 65535)
                    return fail("expected a host string and a port in 1..65535");
                opt.host = luaString(L, 1);
                opt.port = (int)port;
                options = 3;
            }
        }
        auto callbacks = std::make_shared<SocketCallbacks>();
        AsyncOwner owner;
        if (lua_gettop(L) > options) return fail("unexpected argument after socket options");
        if (!lua_isnoneornil(L, options)){
            if (!lua_istable(L, options)) return fail("expected a socket options table");
            lua_pushnil(L);
            while (lua_next(L, options)){
                if (lua_type(L, -2) != LUA_TSTRING) return fail("socket option names must be strings");
                const auto key = luaString(L, -2);
                std::string error;
                if (!socketOption(L, key, opt, *callbacks, owner, error)){
                    return fail(error.empty() ? "invalid value for socket option '" + key + "'" : error);
                }
                lua_pop(L, 1);
            }
        }
        auto object = std::make_shared<SocketLua>();
        object->unconnected = unconnected;
        object->callbacks = callbacks;
        object->socket = Network::connect(std::move(opt), [callbacks](const SocketEvent& event) {
            callbacks->dispatch(event);
        }, owner);
        object->socket->setUpdatesEnabled(callbacks->handlers[(size_t)Event::Update].isSet());
        if (!luabridge::push(L, object)){
            object->socket->abort();
            return fail("cannot create NetworkSocket");
        }
        callbacks->self.set(L, -1);
        return 1;
    }

    template<SocketTransport transport, bool unconnected = false>
    static int connectLua(lua_State* L){
        // lua_error may longjmp. Destroy all C++ locals in connectImpl first.
        return connectImpl(L, transport, unconnected) < 0 ? lua_error(L) : 1;
    }

    static int networkPeer(lua_State* L){
        if (checkSocket(L)->unconnected) return luaL_error(L, "Network.peer needs Udp.connect or a connected stream");
        if (lua_gettop(L) > 2) return luaL_error(L, "expected Network.peer(socket, options?)");
        // Parse once on first use in this Lua state. Nothing is installed in _G.
        static const char key = 0;
        const int args = lua_gettop(L);
        if (lua_rawgetp(L, LUA_REGISTRYINDEX, &key) == LUA_TNIL){
            lua_pop(L, 1);
            if (luaL_loadbufferx(L, peerSource, sizeof(peerSource) - 1, "=Network.peer", "t") != LUA_OK)
                return lua_error(L);
            lua_call(L, 0, 1);
            lua_pushvalue(L, -1);
            lua_rawsetp(L, LUA_REGISTRYINDEX, &key);
        }
        lua_insert(L, 1);
        lua_call(L, args, 1);
        return 1;
    }

    struct WebSocketLua {};
    struct TcpLua {};
    struct UdpLua {};
    struct WebTransportLua {};

    void registerSockets(lua_State* L){
        luabridge::getGlobalNamespace(L)
            .beginClass<SocketLua>("NetworkSocket")
            .addProperty("id", &SocketLua::getId)
            .addProperty("state", &SocketLua::getState)
            .addProperty("transport", &SocketLua::getTransport)
            .addProperty("protocol", &SocketLua::getProtocol)
            .addProperty("handshakeStatus", &SocketLua::getHandshakeStatus)
            .addProperty("headers", &socketHeaders)
            .addProperty("headerList", &socketHeaderList)
            .addProperty("lastError", &SocketLua::getLastError)
            .addProperty("localAddress", &SocketLua::getLocalAddress)
            .addProperty("localPort", &SocketLua::getLocalPort)
            .addProperty("remoteAddress", &SocketLua::getRemoteAddress)
            .addProperty("remotePort", &SocketLua::getRemotePort)
            .addProperty("bufferedAmount", &SocketLua::getBufferedAmount)
            .addProperty("maxDatagramSize", &SocketLua::getMaxDatagramSize)
            .addProperty("onOpen", &getCallback<Event::Open>, &setCallback<Event::Open>)
            .addProperty("onMessage", &getCallback<Event::Message>, &setCallback<Event::Message>)
            .addProperty("onError", &getCallback<Event::Error>, &setCallback<Event::Error>)
            .addProperty("onClose", &getCallback<Event::Close>, &setCallback<Event::Close>)
            .addProperty("onReconnect", &getCallback<Event::Reconnect>, &setCallback<Event::Reconnect>)
            .addProperty("onPing", &getCallback<Event::Ping>, &setCallback<Event::Ping>)
            .addProperty("onUpdate", &getCallback<Event::Update>, &setCallback<Event::Update>)
            .addProperty("onPong", &getCallback<Event::Pong>, &setCallback<Event::Pong>)
            .addFunction("isOpen", &SocketLua::isOpen)
            .addFunction("isDone", &SocketLua::isDone)
            .addFunction("send", &socketSend)
            .addFunction("sendBinary", &socketSendBinary)
            .addFunction("sendTo", &socketSendTo)
            .addFunction("ping", &socketPing)
            .addFunction("close", &socketClose)
            .addFunction("abort", &SocketLua::abort)
            .addFunction("getStats", &socketStats)
            .endClass();
        luabridge::getGlobalNamespace(L)
            .beginClass<WebSocketLua>("WebSocket")
            .addStaticFunction("connect", &connectLua<SocketTransport::WebSocket>)
            .endClass();
        luabridge::getGlobalNamespace(L)
            .beginClass<TcpLua>("Tcp")
            .addStaticFunction("connect", &connectLua<SocketTransport::Tcp>)
            .endClass();
        luabridge::getGlobalNamespace(L)
            .beginClass<UdpLua>("Udp")
            .addStaticFunction("connect", &connectLua<SocketTransport::Udp>)
            .addStaticFunction("open", &connectLua<SocketTransport::Udp, true>)
            .endClass();
        luabridge::getGlobalNamespace(L)
            .beginClass<WebTransportLua>("WebTransport")
            .addStaticFunction("connect", &connectLua<SocketTransport::WebTransport>)
            .endClass();
        luabridge::getGlobalNamespace(L)
            .beginClass<Network>("Network")
            .addStaticFunction("time", &Network::time)
            .addStaticFunction("localNetworkPermission", &Network::localNetworkPermission)
            .addStaticFunction("requestLocalNetworkPermission", &Network::requestLocalNetworkPermission)
            .addStaticFunction("peer", &networkPeer)
            .addStaticFunction("getStats", &networkStats)
            .addStaticFunction("capabilities", &networkCaps)
            .addStaticFunction("closeAll", &Network::closeAll)
            .endClass();
    }
}
#endif
