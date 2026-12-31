// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "export/LuaFileWrites.h"

#include <algorithm>
#include <regex>
#include <utility>

using namespace jasperengine;

namespace {

    // "[[" or "[==[" at `at`: the length of the bracket, else 0
    size_t luaLongBracket(const std::string& text, size_t at) {
        size_t end = at + 1;
        while (end < text.size() && text[end] == '=') end++;
        return at < text.size() && text[at] == '[' && end < text.size() && text[end] == '[' ? end + 1 - at : 0;
    }

    // a "(" inside a quoted string, so that text which quotes a call is no call
    constexpr char LUA_QUOTED_PAREN = '\x01';

    // `source` with its comments and long strings blanked, the line breaks kept
    std::string luaCodeOnly(std::string source) {
        for (size_t i = 0; i < source.size();) {
            const char c = source[i];
            if (c == '"' || c == '\'') {
                for (i++; i < source.size() && source[i] != c && source[i] != '\n'; i++) {
                    if (source[i] == '\\') i++;
                    else if (source[i] == '(') source[i] = LUA_QUOTED_PAREN;
                }
                i++;
                continue;
            }
            const bool comment = source.compare(i, 2, "--") == 0;
            const size_t bracket = luaLongBracket(source, comment ? i + 2 : i);
            if (!comment && !bracket) {
                i++;
                continue;
            }
            size_t end = std::min(source.find('\n', i), source.size());
            if (bracket) {
                const std::string close = "]" + std::string(bracket - 2, '=') + "]";
                const size_t found = source.find(close, i);
                end = found == std::string::npos ? source.size() : found + close.size();
            }
            std::replace_if(source.begin() + i, source.begin() + end, [](char blank) { return blank != '\n'; }, ' ');
            i = end;
        }
        return source;
    }

}

std::vector<editor::LuaFileWrite> editor::findLuaFileWrites(const std::string& source) {
    // io.open("name", "w"), io.open('saves/' .. slot, "a+b"), io.output("name")
    static const std::regex write(R"re(\bio\s*\.\s*(?:open\s*\(\s*(["'])([^"'\n]*)\1[^,()\n]*,\s*["'][^"'\n]*[wa+]|output\s*\(\s*(["'])([^"'\n]+)\3))re");
    std::vector<LuaFileWrite> out;
    const std::string code = luaCodeOnly(source);
    for (std::sregex_iterator it(code.begin(), code.end(), write), end; it != end; ++it) {
        std::string path = (*it)[2].matched ? (*it)[2].str() : (*it)[4].str();
        std::replace(path.begin(), path.end(), LUA_QUOTED_PAREN, '(');
        out.push_back({1 + static_cast<int>(std::count(code.begin(), code.begin() + it->position(), '\n')), std::move(path)});
    }
    return out;
}
