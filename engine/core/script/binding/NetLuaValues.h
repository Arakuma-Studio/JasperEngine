// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_NETLUAVALUES_H
#define JASPERENGINE_NETLUAVALUES_H

#include "net/HttpBackend.h"
#include "lua.hpp"

namespace jasperengine::netlua {

    std::string luaString(lua_State* L, int index);
    bool denseArray(lua_State* L, int index);
    bool scalarText(lua_State* L, int index, std::string& out);
    std::shared_ptr<HttpCookieJar> readCookieJar(lua_State* L, int index);
    bool readPairs(lua_State* L, int index, const std::string& what, HttpHeaders& out, std::string& error);
    void pushPairs(lua_State* L, const HttpHeaders& headers);
    void pushHeaders(lua_State* L, const HttpHeaders& headers);
    bool multipart(lua_State* L, int index, std::string boundary, std::vector<uint8_t>& body,
                   std::string& contentType, std::string& error);
    void registerSockets(lua_State* L);

    inline void pushString(lua_State* L, const std::string& value){
        lua_pushlstring(L, value.data(), value.size());
    }

    inline void integerField(lua_State* L, const char* name, lua_Integer value){
        lua_pushinteger(L, value);
        lua_setfield(L, -2, name);
    }

    inline void boolField(lua_State* L, const char* name, bool value){
        lua_pushboolean(L, value);
        lua_setfield(L, -2, name);
    }

    inline void stringField(lua_State* L, const char* name, const std::string& value){
        pushString(L, value);
        lua_setfield(L, -2, name);
    }
}

#endif
