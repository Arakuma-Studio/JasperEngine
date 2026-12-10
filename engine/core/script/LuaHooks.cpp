// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LuaHooks.h"

#include "LuaBinding.h"
#include "lua.hpp"

#include <algorithm>
#include <atomic>
#include <climits>

using namespace jasperengine;

namespace {

    constexpr size_t kHookClients = static_cast<size_t>(LuaHooks::Client::Count);

    struct HookClientState {
        LuaHooks::Callback callback = nullptr;
        int mask = 0;
        int count = 0;
        // instructions counted toward this client's next count call
        int credit = 0;
    };

    // main thread
    HookClientState hookClients[kHookClients];
    // any thread (armAsync)
    std::atomic<LuaHooks::Callback> hookAsyncCallbacks[kHookClients];
    std::atomic<bool> hookAsyncPending{false};
    // what install() put on the main thread last (armAsync adds the count to it)
    std::atomic<int> hookInstalledMask{0};
    std::atomic<int> hookInstalledCount{0};

    void hookDispatch(lua_State* L, lua_Debug* ar);

    void putHook(lua_State* target, int mask, int count) {
        if (mask == 0) {
            lua_sethook(target, nullptr, 0, 0);
        } else {
            lua_sethook(target, hookDispatch, mask, count);
        }
    }

    void installHooks() {
        int mask = 0;
        int count = INT_MAX;
        for (const HookClientState& client : hookClients) {
            if (!client.callback) continue;
            mask |= client.mask;
            if (client.mask & LUA_MASKCOUNT) count = std::min(count, std::max(1, client.count));
        }
        if (!(mask & LUA_MASKCOUNT)) count = 0;
        hookInstalledMask.store(mask);
        hookInstalledCount.store(count);
        lua_State* L = LuaBinding::getLuaState();
        if (!L) return;
        putHook(L, mask, count);
        // an armAsync from the watchdog thread between the two stores above and here keeps its
        // count of 1: it stored the flag before it set the hook, so one of the two sees the other
        if (hookAsyncPending.load()) putHook(L, mask | LUA_MASKCOUNT, 1);
    }

    void callHookClient(LuaHooks::Callback callback, lua_State* L, lua_Debug* ar) {
        // the callback may raise (luaL_error): nothing of this frame needs unwinding
        callback(L, ar);
    }

    void hookDispatch(lua_State* L, lua_Debug* ar) {
        lua_State* main = LuaBinding::getLuaState();
        // a coroutine keeps the hook it was resumed with: it takes the main thread's settings at
        // its next event (a client disarmed meanwhile stops costing it anything)
        if (main && L != main) {
            const lua_Hook mainHook = lua_gethook(main);
            if (mainHook != lua_gethook(L) || lua_gethookmask(main) != lua_gethookmask(L) ||
                lua_gethookcount(main) != lua_gethookcount(L)) {
                lua_sethook(L, mainHook, lua_gethookmask(main), lua_gethookcount(main));
            }
        }
        const int event = ar->event;
        if (event == LUA_HOOKCOUNT) {
            const int ran = std::max(1, lua_gethookcount(L));
            if (hookAsyncPending.exchange(false)) {
                // back to the steady hook first: a callback below may raise
                if (main) putHook(main, hookInstalledMask.load(), hookInstalledCount.load());
                if (L != main) putHook(L, hookInstalledMask.load(), hookInstalledCount.load());
                for (size_t i = 0; i < kHookClients; i++) {
                    if (LuaHooks::Callback callback = hookAsyncCallbacks[i].exchange(nullptr)) callHookClient(callback, L, ar);
                }
            }
            for (size_t i = 0; i < kHookClients; i++) {
                HookClientState& client = hookClients[i];
                if (!client.callback || !(client.mask & LUA_MASKCOUNT)) continue;
                client.credit += ran;
                if (client.credit < client.count) continue;
                client.credit = 0;
                callHookClient(client.callback, L, ar);
            }
            return;
        }
        int bit = 0;
        switch (event) {
            case LUA_HOOKLINE: bit = LUA_MASKLINE; break;
            case LUA_HOOKCALL:
            case LUA_HOOKTAILCALL: bit = LUA_MASKCALL; break;
            case LUA_HOOKRET: bit = LUA_MASKRET; break;
            default: return;
        }
        for (size_t i = 0; i < kHookClients; i++) {
            HookClientState& client = hookClients[i];
            if (client.callback && (client.mask & bit)) callHookClient(client.callback, L, ar);
        }
    }

}

void LuaHooks::arm(Client client, int mask, int count, Callback callback) {
    const size_t index = static_cast<size_t>(client);
    if (index >= kHookClients) return;
    HookClientState& state = hookClients[index];
    state.callback = mask ? callback : nullptr;
    state.mask = callback ? mask : 0;
    state.count = std::max(1, count);
    state.credit = 0;
    installHooks();
}

void LuaHooks::disarm(Client client) {
    const size_t index = static_cast<size_t>(client);
    if (index >= kHookClients || !hookClients[index].callback) return;
    hookClients[index] = HookClientState();
    installHooks();
}

bool LuaHooks::armed(Client client) {
    const size_t index = static_cast<size_t>(client);
    return index < kHookClients && hookClients[index].callback != nullptr;
}

void LuaHooks::armAsync(Client client, Callback callback) {
    const size_t index = static_cast<size_t>(client);
    if (index >= kHookClients || !callback) return;
    hookAsyncCallbacks[index].store(callback);
    hookAsyncPending.store(true);
    // lua_sethook may be called from another thread (engine/libs/lua/ldebug.c)
    if (lua_State* L = LuaBinding::getLuaState()) lua_sethook(L, hookDispatch, hookInstalledMask.load() | LUA_MASKCOUNT, 1);
}

void LuaHooks::sync(lua_State* thread) {
    lua_State* main = LuaBinding::getLuaState();
    if (!thread || !main || thread == main) return;
    lua_sethook(thread, lua_gethook(main), lua_gethookmask(main), lua_gethookcount(main));
}

void LuaHooks::stateCreated() {
    installHooks();
}

void LuaHooks::stateClosing() {
    if (lua_State* L = LuaBinding::getLuaState()) lua_sethook(L, nullptr, 0, 0);
    hookAsyncPending.store(false);
    for (auto& callback : hookAsyncCallbacks) callback.store(nullptr);
}

void* LuaHooks::dispatcher() {
    return reinterpret_cast<void*>(&hookDispatch);
}
