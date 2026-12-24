// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "script/binding/NetLuaValues.h"

#include <algorithm>
#include <map>

#ifndef DISABLE_LUA_BINDINGS
namespace jasperengine::netlua {

    std::string luaString(lua_State* L, int index){
        size_t n = 0;
        const char* s = lua_tolstring(L, index, &n);
        return s ? std::string(s, n) : std::string();
    }

    // a string, a number (as Lua prints it) or a boolean as text
    bool scalarText(lua_State* L, int index, std::string& out){
        switch (lua_type(L, index)){
            case LUA_TSTRING:
                out = luaString(L, index);
                return true;
            case LUA_TNUMBER:
                if (lua_isinteger(L, index)){
                    out = std::to_string((long long)lua_tointeger(L, index));
                } else {
                    lua_pushvalue(L, index);
                    out = luaString(L, -1);
                    lua_pop(L, 1);
                }
                return true;
            case LUA_TBOOLEAN:
                out = lua_toboolean(L, index) ? "true" : "false";
                return true;
            default:
                return false;
        }
    }

    // name -> scalar pairs of a table, sorted by name (determinism)
    bool scalarPairs(lua_State* L, int index, const std::string& what, HttpHeaders& out, std::string& error){
        index = lua_absindex(L, index);
        out.clear();
        lua_pushnil(L);
        while (lua_next(L, index) != 0){
            if (lua_type(L, -2) != LUA_TSTRING){
                lua_pop(L, 2);
                error = what + " keys must be strings";
                return false;
            }
            std::string value;
            if (!scalarText(L, -1, value)){
                error = what + "." + luaString(L, -2) + " must be a string, a number or a boolean, got " + luaL_typename(L, -1);
                lua_pop(L, 2);
                return false;
            }
            out.emplace_back(luaString(L, -2), std::move(value));
            lua_pop(L, 1);
        }
        std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return true;
    }

    // rawlen alone silently drops sparse entries and named keys, including
    // sensitiveHeaders which must apply to every redirect.
    bool denseArray(lua_State* L, int index){
        if (!lua_istable(L, index)) return false;
        index = lua_absindex(L, index);
        const auto n = (lua_Integer)lua_rawlen(L, index);
        lua_Integer count = 0;
        lua_pushnil(L);
        while (lua_next(L, index)){
            if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 || lua_tointeger(L, -2) > n){
                lua_pop(L, 2);
                return false;
            }
            ++count;
            lua_pop(L, 1);
        }
        return count == n;
    }

    // {["Name"] = "value"} or {{"Name", "value"}, ...}
    bool readPairs(lua_State* L, int index, const std::string& what, HttpHeaders& out, std::string& error){
        index = lua_absindex(L, index);
        out.clear();
        lua_rawgeti(L, index, 1);
        const bool isArray = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (isArray){
            if (!denseArray(L, index)){
                error = what + " must be a map or an array of pairs, without mixed keys";
                return false;
            }
            const lua_Integer n = (lua_Integer)lua_rawlen(L, index);
            for (lua_Integer i = 1; i <= n; i++){
                lua_rawgeti(L, index, i);
                const int pair = lua_gettop(L);
                std::string name, value;
                bool ok = denseArray(L, pair) && lua_rawlen(L, pair) == 2;
                if (ok){
                    lua_rawgeti(L, pair, 1);
                    lua_rawgeti(L, pair, 2);
                    ok = lua_type(L, -2) == LUA_TSTRING && scalarText(L, -1, value);
                    if (ok) name = luaString(L, -2);
                    lua_pop(L, 2);
                }
                lua_pop(L, 1);
                if (!ok){
                    error = what + "[" + std::to_string((long long)i) + "] must be a {string name, scalar value} pair";
                    return false;
                }
                out.emplace_back(std::move(name), std::move(value));
            }
            return true;
        }
        return scalarPairs(L, index, what, out, error);
    }

    void pushPairs(lua_State* L, const HttpHeaders& headers){
        lua_createtable(L, (int)headers.size(), 0);
        int i = 0;
        for (const auto& [key, value] : headers){
            lua_createtable(L, 2, 0);
            pushString(L, key);
            lua_rawseti(L, -2, 1);
            pushString(L, value);
            lua_rawseti(L, -2, 2);
            lua_rawseti(L, -2, ++i);
        }
    }

    void pushHeaders(lua_State* L, const HttpHeaders& headers){
        std::map<std::string, std::string> merged;
        for (const auto& [key, value] : headers){
            auto [it, added] = merged.emplace(key, value);
            if (!added) it->second += (key == "set-cookie" ? "\n" : ", ") + value;
        }
        lua_createtable(L, 0, (int)merged.size());
        for (const auto& pair : merged){
            pushString(L, pair.first);
            pushString(L, pair.second);
            lua_rawset(L, -3);
        }
    }

    static bool validPartText(const std::string& value){
        for (unsigned char c : value) if (c < 32 || c == 127) return false;
        return true;
    }

    static std::string quotePart(const std::string& value){
        std::string result = "\"";
        for (char c : value){
            if (c == '"' || c == '\\') result += '\\';
            result += c;
        }
        result += '"';
        return result;
    }

    struct MultipartPart {
        std::string head, bytes;
    };

    static bool readPart(lua_State* L, int index, MultipartPart& out, std::string& error){
        std::string name, filename, contentType;
        HttpHeaders headers;
        bool hasData = false, hasFilename = false;
        auto fail = [&](const std::string& reason){ error = reason; return false; };
        lua_pushnil(L);
        while (lua_next(L, index)){
            if (lua_type(L, -2) != LUA_TSTRING) return fail("expected named part fields");
            const auto key = luaString(L, -2);
            if (key == "headers"){
                if (!lua_istable(L, -1)) return fail("headers must be a table");
                if (!readPairs(L, -1, "headers", headers, error)) return false;
            } else if (key == "data" || key == "value"){
                if (hasData) return fail("give data or value once");
                if ((key == "data" && lua_type(L, -1) != LUA_TSTRING) || !scalarText(L, -1, out.bytes))
                    return fail("data must be a binary string or value a scalar");
                hasData = true;
            } else if (key == "name" || key == "filename" || key == "contentType"){
                if (lua_type(L, -1) != LUA_TSTRING || !validPartText(luaString(L, -1)))
                    return fail(key + " must be a string without control characters");
                if (key == "name") name = luaString(L, -1);
                else if (key == "filename"){ hasFilename = true; filename = luaString(L, -1); }
                else contentType = luaString(L, -1);
            } else {
                return fail("unknown field " + key);
            }
            lua_pop(L, 1);
        }
        if (name.empty() || !hasData) return fail("expected name and data or value");
        out.head = "Content-Disposition: form-data; name=" + quotePart(name);
        if (hasFilename) out.head += "; filename=" + quotePart(filename);
        out.head += "\r\n";
        if (!contentType.empty()) out.head += "Content-Type: " + contentType + "\r\n";
        for (const auto& pair : headers){
            const auto lower = HttpUtil::lower(pair.first);
            if (!HttpUtil::isToken(pair.first) || !validPartText(pair.second) || lower == "content-disposition" ||
                (lower == "content-type" && !contentType.empty())) return fail("invalid or duplicate part header " + pair.first);
            out.head += pair.first + ": " + pair.second + "\r\n";
        }
        out.head += "\r\n";
        return true;
    }

    bool multipart(lua_State* L, int index, std::string boundary, std::vector<uint8_t>& body,
                   std::string& contentType, std::string& error){
        index = lua_absindex(L, index);
        const int top = lua_gettop(L);
        auto fail = [&](const std::string& reason){ lua_settop(L, top); error = reason; return false; };
        if (!denseArray(L, index) || lua_rawlen(L, index) == 0) return fail("must be an array of parts");
        if (boundary.size() > 70 || (!boundary.empty() &&
            boundary.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789'._+-") != std::string::npos))
            return fail("boundary must be 1..70 letters, digits or '._+-");
        const auto count = (lua_Integer)lua_rawlen(L, index);
        std::vector<MultipartPart> parts;
        for (lua_Integer i = 1; i <= count; ++i){
            lua_rawgeti(L, index, i);
            if (!lua_istable(L, -1)) return fail("expected a table for part " + std::to_string(i));
            parts.emplace_back();
            if (!readPart(L, lua_gettop(L), parts.back(), error)) return fail("part " + std::to_string(i) + ": " + error);
            lua_pop(L, 1);
        }
        const bool automatic = boundary.empty();
        static uint64_t serial = 0; // Lua runs on the main thread
        for (;;){
            if (automatic) boundary = "----JasperFormBoundary" + std::to_string(++serial);
            const auto marker = "--" + boundary;
            const bool clash = std::any_of(parts.begin(), parts.end(), [&](const MultipartPart& part) {
                return part.bytes.find(marker) != std::string::npos || part.head.find(marker) != std::string::npos;
            });
            if (!clash) break;
            if (!automatic) return fail("boundary occurs inside a part");
        }
        contentType = "multipart/form-data; boundary=" + boundary;
        body.clear();
        auto append = [&](const std::string& text){ body.insert(body.end(), text.begin(), text.end()); };
        for (const auto& part : parts){
            append("--" + boundary + "\r\n");
            append(part.head);
            append(part.bytes);
            append("\r\n");
        }
        append("--" + boundary + "--\r\n");
        return true;
    }
}
#endif
