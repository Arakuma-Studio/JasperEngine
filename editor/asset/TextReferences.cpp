// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TextReferences.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <string>
#include <utility>

using namespace jasperengine::editor;

namespace {

    uint32_t lineAt(const std::string& text, size_t offset, size_t& lastOffset, uint32_t& lastLine) {
        // (an attribute found before another of its tag: the later one's line, never counted twice)
        if (offset < lastOffset) return lastLine;
        for (size_t i = lastOffset; i < offset && i < text.size(); i++) {
            if (text[i] == '\n') lastLine++;
        }
        lastOffset = offset;
        return lastLine;
    }

    std::string stripQuery(std::string target) {
        const size_t cut = target.find_first_of("?#");
        if (cut != std::string::npos) {
            target.erase(cut);
        }
        return target;
    }

    // the entities an attribute value may quote its CSS with (style="url(&quot;a.png&quot;)")
    std::string decodeAttributeEntities(const std::string& value) {
        std::string result;
        for (size_t i = 0; i < value.size(); i++) {
            if (value[i] == '&') {
                static const std::pair<const char*, char> entities[] = {{"&quot;", '"'}, {"&apos;", '\''}, {"&#39;", '\''}, {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}};
                bool decoded = false;
                for (const auto& [name, character] : entities) {
                    if (value.compare(i, std::char_traits<char>::length(name), name) == 0) {
                        result += character;
                        i += std::char_traits<char>::length(name) - 1;
                        decoded = true;
                        break;
                    }
                }
                if (decoded) continue;
            }
            result += value[i];
        }
        return result;
    }

    bool startsWithNoCase(const std::string& text, size_t at, const char* word) {
        for (size_t i = 0; word[i]; i++) {
            if (at + i >= text.size() || std::tolower(static_cast<unsigned char>(text[at + i])) != word[i]) {
                return false;
            }
        }
        return true;
    }

    // The quoted (or, for CSS url(), unquoted) value starting at text[at]
    bool readValue(const std::string& text, size_t at, std::string& value, size_t& end, bool allowUnquoted) {
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) at++;
        if (at >= text.size()) return false;
        const char quote = text[at];
        if (quote == '"' || quote == '\'') {
            const size_t close = text.find(quote, at + 1);
            if (close == std::string::npos) return false;
            value = text.substr(at + 1, close - at - 1);
            end = close + 1;
            return true;
        }
        if (!allowUnquoted) return false;
        size_t close = at;
        while (close < text.size() && text[close] != ')' && !std::isspace(static_cast<unsigned char>(text[close]))) close++;
        value = text.substr(at, close - at);
        end = close;
        return !value.empty();
    }

    struct HtmlReferenceAttribute {
        std::string name;   // lower case
        std::string value;  // as written
        size_t offset = 0;  // of its name
    };

    struct HtmlReferenceTag {
        std::string name;   // lower case
        std::vector<HtmlReferenceAttribute> attributes;
        size_t end = 0;     // its '>'
    };

    std::string lowerHtmlText(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // The start tag whose '<' is text[at], its attribute values quoted or not (a quoted one may hold a '>');
    // false when text[at] starts none, or nothing closes it
    bool readHtmlReferenceTag(const std::string& text, size_t at, HtmlReferenceTag& tag) {
        const auto space = [&](size_t i) { return std::isspace(static_cast<unsigned char>(text[i])) != 0; };
        const size_t size = text.size();
        size_t i = at + 1;
        if (i >= size || !std::isalpha(static_cast<unsigned char>(text[i]))) return false;
        while (i < size && !space(i) && text[i] != '/' && text[i] != '>') i++;
        tag.name = lowerHtmlText(text.substr(at + 1, i - at - 1));
        while (i < size && text[i] != '>') {
            if (space(i) || text[i] == '/') {
                i++;
                continue;
            }
            HtmlReferenceAttribute attribute;
            attribute.offset = i++;
            while (i < size && !space(i) && text[i] != '=' && text[i] != '/' && text[i] != '>') i++;
            attribute.name = lowerHtmlText(text.substr(attribute.offset, i - attribute.offset));
            size_t next = i;
            while (next < size && space(next)) next++;
            if (next < size && text[next] == '=') {
                next++;
                while (next < size && space(next)) next++;
                if (next >= size) return false;
                const char quote = text[next];
                if (quote == '"' || quote == '\'') {
                    const size_t close = text.find(quote, next + 1);
                    if (close == std::string::npos) return false;
                    attribute.value = text.substr(next + 1, close - next - 1);
                    i = close + 1;
                } else {
                    i = next;
                    while (i < size && !space(i) && text[i] != '>') i++;
                    attribute.value = text.substr(next, i - next);
                    // <img src=a.png/>
                    if (i < size && text[i] == '>' && !attribute.value.empty() && attribute.value.back() == '/') attribute.value.pop_back();
                }
            }
            tag.attributes.push_back(std::move(attribute));
        }
        tag.end = i;
        return i < size;
    }

    // where the text of a <style> or <script> that begins at `at` ends
    size_t htmlRawTextEnd(const std::string& text, size_t at, const std::string& name) {
        const std::string closing = "</" + name;
        for (size_t i = text.find("</", at); i != std::string::npos; i = text.find("</", i + 2)) {
            if (startsWithNoCase(text, i, closing.c_str())) return i;
        }
        return text.size();
    }

    // a <script> whose text the HTML UI runs (HeadTransform's handleScript)
    bool isLuaScriptTag(const HtmlReferenceTag& tag) {
        bool lua = false;
        for (const HtmlReferenceAttribute& attribute : tag.attributes) {
            if (attribute.name == "src" && !attribute.value.empty()) return false;
            if (attribute.name != "type") continue;
            std::string type = lowerHtmlText(attribute.value.substr(0, attribute.value.find(';')));
            type.erase(0, std::min(type.size(), type.find_first_not_of(" \t\r\n")));
            type.erase(type.find_last_not_of(" \t\r\n") + 1);
            lua = type == "text/lua" || type == "lua" || type == "application/lua" || type == "text/x-lua";
        }
        return lua;
    }

    // the files of a srcset ("a.png 1x, b.png 2x"), as the HTML UI splits it
    std::vector<std::string> srcsetTargets(const std::string& srcset) {
        std::vector<std::string> targets;
        const auto space = [&](size_t i) { return std::isspace(static_cast<unsigned char>(srcset[i])) != 0; };
        for (size_t i = 0; i < srcset.size();) {
            if (space(i) || srcset[i] == ',') {
                i++;
                continue;
            }
            const size_t begin = i;
            while (i < srcset.size() && !space(i)) i++;
            std::string target = srcset.substr(begin, i - begin);
            if (target.back() == ',') {
                target.erase(target.find_last_not_of(',') + 1);
            } else {
                i = std::min(srcset.size(), srcset.find(',', i));
            }
            targets.push_back(std::move(target));
        }
        return targets;
    }

    // the strings of a data-attr-src expression that name a file by themselves ("on ? 'a.png' : 'b.png'"):
    // one joined to something else ('icons/' + name) is only a part of a path
    std::vector<std::string> wholeExpressionLiterals(const std::string& expression) {
        std::vector<std::string> literals;
        const auto joined = [&](size_t i, int step) {
            while (i < expression.size() && std::isspace(static_cast<unsigned char>(expression[i]))) i += static_cast<size_t>(step);
            return i < expression.size() && expression[i] == '+';
        };
        for (size_t i = 0; i < expression.size(); i++) {
            const char quote = expression[i];
            if (quote != '"' && quote != '\'') continue;
            const size_t close = expression.find(quote, i + 1);
            if (close == std::string::npos) break;
            const std::string literal = expression.substr(i + 1, close - i - 1);
            const bool part = (i > 0 && joined(i - 1, -1)) || joined(close + 1, 1);
            if (!part && literal.find('.') != std::string::npos) literals.push_back(literal);
            i = close;
        }
        return literals;
    }

}

bool TextReferences::isLocalTarget(const std::string& target) {
    if (target.empty() || target[0] == '#' || target[0] == '/' || target[0] == '\\') {
        return false;
    }
    const size_t colon = target.find(':');
    const size_t slash = target.find('/');
    if (colon != std::string::npos && (slash == std::string::npos || colon < slash)) {
        return false; // a scheme: http:, https:, data:, file:, mailto:, javascript:
    }
    return target.find("{{") == std::string::npos && target.find("${") == std::string::npos;
}

std::string TextReferences::assetRootTarget(const std::string& target) {
    // the HTML UI reads "/x" and "asset://x" from the assets directory (compat UrlResolver,
    // RootRelative); "//host/x" is a URL
    std::string rest;
    if (target.size() > 1 && target[0] == '/' && target[1] != '/') {
        rest = target.substr(1);
    } else if (target.size() > 8 && (target.compare(0, 8, "asset://") == 0 || target.compare(0, 8, "ASSET://") == 0)) {
        rest = target.substr(8);
    }
    return isLocalTarget(rest) ? rest : std::string();
}

bool TextReferences::isUiTarget(const std::string& target) {
    return isLocalTarget(target) || !assetRootTarget(target).empty();
}

std::string TextReferences::luaModulePath(const std::string& module) {
    std::string path = module;
    std::replace(path.begin(), path.end(), '.', '/');
    return path + ".lua";
}

std::vector<TextReference> TextReferences::scanHtml(const std::string& text) {
    std::vector<TextReference> found;
    size_t lastOffset = 0;
    uint32_t lastLine = 1;
    const auto addCss = [&](const std::string& css, size_t offset) {
        const uint32_t baseLine = lineAt(text, offset, lastOffset, lastLine);
        for (TextReference reference : scanCss(css)) {
            reference.line += baseLine - 1;
            found.push_back(reference);
        }
    };
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] != '<') continue;
        if (text.compare(i, 4, "<!--") == 0) {
            const size_t close = text.find("-->", i + 4);
            if (close == std::string::npos) break;
            i = close + 2;
            continue;
        }
        HtmlReferenceTag tag;
        if (!readHtmlReferenceTag(text, i, tag)) continue;
        // a stylesheet link, else any src / href is an image or another document, and a video's
        // poster an image (the HTML UI reads it from its source file, so an export ships it)
        const bool stylesheet = tag.name == "link" && std::any_of(tag.attributes.begin(), tag.attributes.end(), [](const HtmlReferenceAttribute& attribute) {
            return lowerHtmlText(attribute.value).find("stylesheet") != std::string::npos;
        });
        for (const HtmlReferenceAttribute& attribute : tag.attributes) {
            const auto add = [&](const std::string& target, DepEdgeKind kind) {
                const std::string path = stripQuery(target);
                if (isUiTarget(path)) found.push_back({path, lineAt(text, attribute.offset, lastOffset, lastLine), kind});
            };
            if (attribute.name == "href" || attribute.name == "src" || attribute.name == "poster") {
                add(attribute.value, stylesheet && attribute.name == "href" ? DepEdgeKind::UIStylesheet : DepEdgeKind::UIImage);
            } else if (attribute.name == "srcset") {
                for (const std::string& candidate : srcsetTargets(attribute.value)) add(candidate, DepEdgeKind::UIImage);
            } else if (attribute.name == "data-attr-src" || attribute.name == "data-attr-href" || attribute.name == "data-attr-poster") {
                for (const std::string& literal : wholeExpressionLiterals(decodeAttributeEntities(attribute.value))) add(literal, DepEdgeKind::UIImage);
            } else if (attribute.name == "style") {
                addCss(decodeAttributeEntities(attribute.value), attribute.offset);
            }
        }
        i = tag.end;
        if (tag.name != "style" && tag.name != "script") continue;
        // raw text: a sheet, or a script whose strings may hold markup ("<img src='a.png'>")
        const size_t bodyBegin = tag.end + 1;
        const size_t bodyEnd = htmlRawTextEnd(text, bodyBegin, tag.name);
        const std::string body = text.substr(bodyBegin, bodyEnd - bodyBegin);
        if (tag.name == "style") {
            addCss(body, tag.end);
        } else {
            size_t from = 0;
            for (const std::string& literal : scanStringLiterals(body, isLuaScriptTag(tag))) {
                const size_t at = body.find(literal, from);
                if (at != std::string::npos) from = at + literal.size();
                if (literal.find('<') == std::string::npos) continue;
                std::string markup;
                for (size_t c = 0; c < literal.size(); c++) {
                    if (literal[c] == '\\' && c + 1 < literal.size() && (literal[c + 1] == '"' || literal[c + 1] == '\'')) continue;
                    markup += literal[c];
                }
                const uint32_t baseLine = lineAt(text, bodyBegin + (at == std::string::npos ? 0 : at), lastOffset, lastLine);
                for (TextReference reference : scanHtml(markup)) {
                    reference.line += baseLine - 1;
                    found.push_back(reference);
                }
            }
        }
        i = bodyEnd - 1;
    }
    return found;
}

std::string TextReferences::inlineLua(const std::string& html) {
    std::string lua;
    for (size_t i = 0; i < html.size(); i++) {
        if (html[i] != '<') continue;
        if (html.compare(i, 4, "<!--") == 0) {
            const size_t close = html.find("-->", i + 4);
            if (close == std::string::npos) break;
            i = close + 2;
            continue;
        }
        HtmlReferenceTag tag;
        if (!readHtmlReferenceTag(html, i, tag)) continue;
        i = tag.end;
        if (tag.name != "style" && tag.name != "script") continue;
        const size_t bodyBegin = tag.end + 1;
        const size_t bodyEnd = htmlRawTextEnd(html, bodyBegin, tag.name);
        if (tag.name == "script" && isLuaScriptTag(tag)) {
            if (lua.empty()) {
                lua.assign(html.size(), ' ');
                for (size_t c = 0; c < html.size(); c++) {
                    if (html[c] == '\n') lua[c] = '\n';
                }
            }
            std::copy(html.begin() + static_cast<std::ptrdiff_t>(bodyBegin), html.begin() + static_cast<std::ptrdiff_t>(bodyEnd), lua.begin() + static_cast<std::ptrdiff_t>(bodyBegin));
        }
        i = bodyEnd - 1;
    }
    return lua;
}

std::vector<TextReference> TextReferences::scanCss(const std::string& text) {
    std::vector<TextReference> found;
    size_t lastOffset = 0;
    uint32_t lastLine = 1;
    int imageSetDepth = 0;   // open parentheses, inside an image-set()
    for (size_t i = 0; i < text.size(); i++) {
        if (text.compare(i, 2, "/*") == 0) {
            const size_t close = text.find("*/", i + 2);
            if (close == std::string::npos) break;
            i = close + 1;
            continue;
        }
        if (text[i] == '@' && startsWithNoCase(text, i + 1, "import")) {
            size_t at = i + 7;
            while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) at++;
            std::string value;
            size_t end = 0;
            if (startsWithNoCase(text, at, "url(")) {
                if (!readValue(text, at + 4, value, end, true)) continue;
            } else if (!readValue(text, at, value, end, false)) {
                continue;
            }
            value = stripQuery(value);
            if (isUiTarget(value)) {
                found.push_back({value, lineAt(text, i, lastOffset, lastLine), DepEdgeKind::UIStylesheet});
            }
            i = end;
            continue;
        }
        if (text[i] == '@' && startsWithNoCase(text, i + 1, "spritesheet")) {
            // @spritesheet name { src: atlas.png; ... }: the atlas, beside the sheet
            const size_t open = text.find('{', i);
            const size_t close = open == std::string::npos ? std::string::npos : text.find('}', open);
            if (close == std::string::npos) break;
            for (size_t at = text.find("src", open); at != std::string::npos && at < close; at = text.find("src", at + 3)) {
                if (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '-') continue;
                size_t colon = at + 3;
                while (colon < close && std::isspace(static_cast<unsigned char>(text[colon]))) colon++;
                if (colon >= close || text[colon] != ':') continue;
                size_t begin = colon + 1;
                while (begin < close && std::isspace(static_cast<unsigned char>(text[begin]))) begin++;
                size_t stop = begin;
                while (stop < close && text[stop] != ';') stop++;
                std::string value = text.substr(begin, stop - begin);
                while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
                if (value.size() >= 2 && (value[0] == '"' || value[0] == '\'') && value.back() == value[0]) value = value.substr(1, value.size() - 2);
                value = stripQuery(value);
                if (isUiTarget(value)) {
                    found.push_back({value, lineAt(text, begin, lastOffset, lastLine), DepEdgeKind::UIImage});
                }
                break;
            }
            i = close;
            continue;
        }
        // image-set("a.png" 1x, url(b.png) 2x): a string of its own is a file, one inside type() is not
        if (imageSetDepth > 0) {
            if (text[i] == '(') imageSetDepth++;
            if (text[i] == ')') imageSetDepth--;
            if (text[i] == '"' || text[i] == '\'') {
                std::string value;
                size_t end = 0;
                if (!readValue(text, i, value, end, false)) break;
                value = stripQuery(value);
                if (imageSetDepth == 1 && isUiTarget(value)) {
                    found.push_back({value, lineAt(text, i, lastOffset, lastLine), DepEdgeKind::UIImage});
                }
                i = end - 1;
                continue;
            }
        } else if (startsWithNoCase(text, i, "image-set(")) {
            imageSetDepth = 1;
            i += 9;
            continue;
        }
        // RCSS decorators: image(path ...) and svg(path ...), when the first token is a path (else a sprite's name)
        bool decorated = false;
        for (const char* decorator : {"image(", "svg("}) {
            const size_t length = std::char_traits<char>::length(decorator);
            if (!startsWithNoCase(text, i, decorator) || (i > 0 && (std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '-' || text[i - 1] == '_'))) continue;
            size_t begin = i + length;
            while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) begin++;
            std::string value;
            size_t end = begin;
            if (begin < text.size() && (text[begin] == '"' || text[begin] == '\'')) {
                if (!readValue(text, begin, value, end, false)) break;
            } else {
                while (end < text.size() && text[end] != ')' && text[end] != ',' && !std::isspace(static_cast<unsigned char>(text[end]))) end++;
                value = text.substr(begin, end - begin);
            }
            value = stripQuery(value);
            if ((value.find('.') != std::string::npos || value.find('/') != std::string::npos) && isUiTarget(value)) {
                found.push_back({value, lineAt(text, i, lastOffset, lastLine), DepEdgeKind::UIImage});
            }
            i = end > i ? end - 1 : i;
            decorated = true;
            break;
        }
        if (decorated) continue;
        if (startsWithNoCase(text, i, "url(") && (i == 0 || !std::isalnum(static_cast<unsigned char>(text[i - 1])))) {
            std::string value;
            size_t end = 0;
            if (!readValue(text, i + 4, value, end, true)) continue;
            value = stripQuery(value);
            if (isUiTarget(value)) {
                found.push_back({value, lineAt(text, i, lastOffset, lastLine), DepEdgeKind::UIImage});
            }
            i = end;
            // (past its own parenthesis, which image-set() would count as the one that closes it)
            if (imageSetDepth > 0) i = std::min(text.size(), text.find(')', end));
        }
    }
    return found;
}

std::vector<TextReference> TextReferences::scanLua(const std::string& text) {
    std::vector<TextReference> found;
    uint32_t line = 1;
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        if (c == '\n') {
            line++;
            continue;
        }
        if (c == '-' && text.compare(i, 2, "--") == 0) {
            // a comment to the end of the line, or a --[[ ]] block
            if (text.compare(i, 4, "--[[") == 0) {
                const size_t close = text.find("]]", i + 4);
                const size_t stop = close == std::string::npos ? text.size() : close + 2;
                line += static_cast<uint32_t>(std::count(text.begin() + static_cast<std::ptrdiff_t>(i), text.begin() + static_cast<std::ptrdiff_t>(stop), '\n'));
                i = stop - 1;
            } else {
                const size_t newline = text.find('\n', i);
                i = (newline == std::string::npos ? text.size() : newline) - 1;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            // skip string literals that are not require arguments
            const size_t close = text.find(c, i + 1);
            if (close == std::string::npos) break;
            i = close;
            continue;
        }
        if (text.compare(i, 7, "require") != 0 || (i > 0 && (std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '_' || text[i - 1] == '.'))) {
            continue;
        }
        size_t at = i + 7;
        if (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '_')) continue;
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) at++;
        if (at < text.size() && text[at] == '(') at++;
        std::string value;
        size_t end = 0;
        if (readValue(text, at, value, end, false) && !value.empty()) {
            found.push_back({value, line, DepEdgeKind::LuaRequire});
            i = end - 1;
        }
    }
    return found;
}

std::vector<std::string> TextReferences::scanStringLiterals(const std::string& text, bool lua) {
    std::vector<std::string> found;
    // Lua's long brackets: [[, [=[, [==[ ... (also after "--", a block comment)
    auto longBracket = [&](size_t at, size_t& level) {
        if (at >= text.size() || text[at] != '[') return false;
        size_t i = at + 1;
        while (i < text.size() && text[i] == '=') i++;
        if (i >= text.size() || text[i] != '[') return false;
        level = i - at - 1;
        return true;
    };
    auto longClose = [&](size_t from, size_t level) { return text.find("]" + std::string(level, '=') + "]", from); };
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        size_t level = 0;
        if (lua && c == '-' && text.compare(i, 2, "--") == 0) {
            if (longBracket(i + 2, level)) {
                const size_t close = longClose(i + 4 + level, level);
                i = close == std::string::npos ? text.size() : close + level + 1;
            } else {
                const size_t newline = text.find('\n', i);
                i = newline == std::string::npos ? text.size() : newline;
            }
            continue;
        }
        if (!lua && c == '/' && text.compare(i, 2, "//") == 0) {
            const size_t newline = text.find('\n', i);
            i = newline == std::string::npos ? text.size() : newline;
            continue;
        }
        if (!lua && c == '/' && text.compare(i, 2, "/*") == 0) {
            const size_t close = text.find("*/", i + 2);
            i = close == std::string::npos ? text.size() : close + 1;
            continue;
        }
        if (lua && longBracket(i, level)) {
            const size_t begin = i + 2 + level;
            const size_t close = longClose(begin, level);
            if (close == std::string::npos) break;
            found.push_back(text.substr(begin, close - begin));
            i = close + level + 1;
            continue;
        }
        if (c != '"' && c != '\'') continue;
        size_t end = i + 1;
        while (end < text.size() && text[end] != c && text[end] != '\n') end += text[end] == '\\' ? 2 : 1;
        if (end >= text.size()) break;
        if (text[end] == c) found.push_back(text.substr(i + 1, end - i - 1));
        i = end;
    }
    return found;
}

namespace {

    struct ConcatToken {
        enum Kind { String, Name, Concat, Other } kind = Other;
        std::string text;       // a string's value as written, a name, else the character
        uint32_t line = 1;
    };

    // Lua source as strings, names (dotted: a.b.c), `..` and single characters, comments skipped
    std::vector<ConcatToken> concatTokens(const std::string& text) {
        std::vector<ConcatToken> tokens;
        uint32_t line = 1;
        auto longBracket = [&](size_t at, size_t& level) {
            if (at >= text.size() || text[at] != '[') return false;
            size_t i = at + 1;
            while (i < text.size() && text[i] == '=') i++;
            if (i >= text.size() || text[i] != '[') return false;
            level = i - at - 1;
            return true;
        };
        auto countLines = [&](size_t from, size_t to) {
            line += static_cast<uint32_t>(std::count(text.begin() + static_cast<std::ptrdiff_t>(from), text.begin() + static_cast<std::ptrdiff_t>(std::min(to, text.size())), '\n'));
        };
        for (size_t i = 0; i < text.size();) {
            const char c = text[i];
            size_t level = 0;
            if (c == '\n') {
                line++;
                i++;
            } else if (std::isspace(static_cast<unsigned char>(c))) {
                i++;
            } else if (c == '-' && text.compare(i, 2, "--") == 0) {
                if (longBracket(i + 2, level)) {
                    const size_t close = text.find("]" + std::string(level, '=') + "]", i + 4 + level);
                    const size_t stop = close == std::string::npos ? text.size() : close + level + 2;
                    countLines(i, stop);
                    i = stop;
                } else {
                    const size_t newline = text.find('\n', i);
                    i = newline == std::string::npos ? text.size() : newline;
                }
            } else if (longBracket(i, level)) {
                const size_t begin = i + 2 + level;
                const size_t close = text.find("]" + std::string(level, '=') + "]", begin);
                const size_t stop = close == std::string::npos ? text.size() : close;
                tokens.push_back({ConcatToken::String, text.substr(begin, stop - begin), line});
                countLines(i, stop);
                i = close == std::string::npos ? text.size() : close + level + 2;
            } else if (c == '"' || c == '\'') {
                size_t end = i + 1;
                while (end < text.size() && text[end] != c && text[end] != '\n') end += text[end] == '\\' ? 2 : 1;
                end = std::min(end, text.size());
                tokens.push_back({ConcatToken::String, text.substr(i + 1, end - i - 1), line});
                i = end + 1;
            } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                size_t end = i;
                while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_' ||
                                             (text[end] == '.' && end + 1 < text.size() && text[end + 1] != '.'))) end++;
                tokens.push_back({ConcatToken::Name, text.substr(i, end - i), line});
                i = end;
            } else if (std::isdigit(static_cast<unsigned char>(c))) {
                size_t end = i;
                while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || (text[end] == '.' && text.compare(end, 2, "..") != 0))) end++;
                tokens.push_back({ConcatToken::Other, text.substr(i, end - i), line});
                i = end;
            } else if (text.compare(i, 3, "...") == 0) {
                tokens.push_back({ConcatToken::Other, "...", line});
                i += 3;
            } else if (text.compare(i, 2, "..") == 0) {
                tokens.push_back({ConcatToken::Concat, "..", line});
                i += 2;
            } else {
                tokens.push_back({ConcatToken::Other, std::string(1, c), line});
                i++;
            }
        }
        return tokens;
    }

    bool isConcatOther(const std::vector<ConcatToken>& tokens, size_t at, const char* text) {
        return at < tokens.size() && tokens[at].kind == ConcatToken::Other && tokens[at].text == text;
    }

}

std::vector<LuaConcatenation> TextReferences::scanLuaConcatenations(const std::string& text) {
    const std::vector<ConcatToken> tokens = concatTokens(text);

    // a local assigned once in the file, to a lone literal: its value is known
    std::unordered_map<std::string, int> assignments;
    std::unordered_map<std::string, std::string> literals;
    for (size_t i = 0; i + 1 < tokens.size(); i++) {
        if (tokens[i].kind != ConcatToken::Name || !isConcatOther(tokens, i + 1, "=") || isConcatOther(tokens, i + 2, "=")) continue;
        if (i > 0 && tokens[i - 1].kind == ConcatToken::Other && std::string("=~<>").find(tokens[i - 1].text) != std::string::npos) continue;
        assignments[tokens[i].text]++;
        const bool local = i > 0 && tokens[i - 1].kind == ConcatToken::Name && tokens[i - 1].text == "local";
        if (local && i + 2 < tokens.size() && tokens[i + 2].kind == ConcatToken::String && (i + 3 >= tokens.size() || tokens[i + 3].kind != ConcatToken::Concat)) {
            literals[tokens[i].text] = tokens[i + 2].text;
        }
    }
    // (a loop variable or a parameter of the same name is a second assignment too)
    for (size_t i = 0; i + 1 < tokens.size(); i++) {
        if (tokens[i].kind == ConcatToken::Name && (tokens[i].text == "for" || tokens[i].text == "function")) {
            for (size_t j = i + 1; j < tokens.size() && !(tokens[j].kind == ConcatToken::Name && (tokens[j].text == "in" || tokens[j].text == "do")) &&
                                   !isConcatOther(tokens, j, ")") && !isConcatOther(tokens, j, "="); j++) {
                if (tokens[j].kind == ConcatToken::Name) assignments[tokens[j].text] += 2;
            }
        }
    }

    // one operand at `at`: its value when known; `next` after it; false when there is none
    auto operand = [&](size_t at, std::optional<std::string>& value, size_t& next) {
        if (at >= tokens.size()) return false;
        const ConcatToken& token = tokens[at];
        next = at + 1;
        auto skipGroups = [&](size_t from) {
            size_t i = from;
            while (i < tokens.size() && (isConcatOther(tokens, i, "(") || isConcatOther(tokens, i, "[") || isConcatOther(tokens, i, ":") || tokens[i].kind == ConcatToken::String ||
                                         isConcatOther(tokens, i, "{"))) {
                if (isConcatOther(tokens, i, ":")) {
                    i += 2;
                    continue;
                }
                if (tokens[i].kind == ConcatToken::String) {
                    i++;
                    continue;
                }
                const std::string open = tokens[i].text;
                const std::string close = open == "(" ? ")" : open == "[" ? "]" : "}";
                int depth = 0;
                for (; i < tokens.size(); i++) {
                    if (isConcatOther(tokens, i, open.c_str())) depth++;
                    else if (isConcatOther(tokens, i, close.c_str()) && --depth == 0) break;
                }
                i++;
            }
            return i;
        };
        if (token.kind == ConcatToken::String) {
            value = token.text;
            return true;
        }
        static const char* const keywords[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in",
                                               "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
        if (token.kind == ConcatToken::Name && std::find_if(std::begin(keywords), std::end(keywords), [&](const char* word) { return token.text == word; }) != std::end(keywords)) {
            return false;
        }
        if (token.kind == ConcatToken::Name) {
            next = skipGroups(at + 1);
            const auto known = literals.find(token.text);
            if (next == at + 1 && known != literals.end() && assignments[token.text] == 1) value = known->second;
            else value.reset();
            return true;
        }
        if (isConcatOther(tokens, at, "(") || (token.kind == ConcatToken::Other && std::isdigit(static_cast<unsigned char>(token.text[0])))) {
            next = isConcatOther(tokens, at, "(") ? skipGroups(at) : at + 1;
            value.reset();
            return true;
        }
        return false;
    };

    // the call each token is an argument of (its name as written, "" outside any call)
    std::vector<std::string> enclosing(tokens.size());
    {
        std::vector<std::string> calls;
        for (size_t i = 0; i < tokens.size(); i++) {
            enclosing[i] = calls.empty() ? std::string() : calls.back();
            if (isConcatOther(tokens, i, "(")) calls.push_back(i > 0 && tokens[i - 1].kind == ConcatToken::Name ? tokens[i - 1].text : std::string());
            else if (isConcatOther(tokens, i, ")") && !calls.empty()) calls.pop_back();
        }
    }
    // tokens [first, end) are one whole argument of the call around them
    auto wholeArgument = [&](size_t first, size_t end) {
        return first > 0 && (isConcatOther(tokens, first - 1, "(") || isConcatOther(tokens, first - 1, ",")) &&
               (isConcatOther(tokens, end, ")") || isConcatOther(tokens, end, ",")) && !enclosing[first].empty();
    };

    std::vector<LuaConcatenation> found;
    for (size_t i = 0; i < tokens.size();) {
        LuaConcatenation chain;
        chain.line = tokens[i].line;
        bool literal = false;
        size_t at = i;
        std::optional<std::string> value;
        size_t next = i + 1;
        while (operand(at, value, next)) {
            literal = literal || tokens[at].kind == ConcatToken::String;
            chain.parts.push_back(value);
            at = next;
            if (at >= tokens.size() || tokens[at].kind != ConcatToken::Concat) break;
            at++;
        }
        const size_t parts = chain.parts.size();
        if (parts >= 2 && literal) {
            // the calls it is handed to: as an argument, or through a local assigned it once
            if (wholeArgument(i, at)) chain.callees.push_back(enclosing[i]);
            if (i >= 3 && isConcatOther(tokens, i - 1, "=") && tokens[i - 2].kind == ConcatToken::Name && tokens[i - 3].kind == ConcatToken::Name &&
                    tokens[i - 3].text == "local" && assignments[tokens[i - 2].text] == 1) {
                for (size_t j = 0; j < tokens.size(); j++) {
                    if (j != i - 2 && tokens[j].kind == ConcatToken::Name && tokens[j].text == tokens[i - 2].text && wholeArgument(j, j + 1))
                        chain.callees.push_back(enclosing[j]);
                }
            }
            found.push_back(std::move(chain));
        }
        // (a lone operand, a call say, is stepped into: a chain may be one of its arguments)
        i = parts >= 2 ? std::max(at, i + 1) : i + 1;
    }
    return found;
}

std::vector<TextReference> TextReferences::scanShader(const std::string& text) {
    std::vector<TextReference> found;
    uint32_t line = 1;
    for (size_t begin = 0; begin < text.size();) {
        size_t end = text.find('\n', begin);
        if (end == std::string::npos) end = text.size();
        size_t at = begin;
        while (at < end && (text[at] == ' ' || text[at] == '\t')) at++;
        if (at < end && text[at] == '#') {
            at++;
            while (at < end && (text[at] == ' ' || text[at] == '\t')) at++;
            if (text.compare(at, 7, "include") == 0) {
                at += 7;
                while (at < end && (text[at] == ' ' || text[at] == '\t')) at++;
                if (at < end && (text[at] == '"' || text[at] == '<')) {
                    const char close = text[at] == '"' ? '"' : '>';
                    const size_t stop = text.find(close, at + 1);
                    if (stop != std::string::npos && stop < end) {
                        found.push_back({text.substr(at + 1, stop - at - 1), line, DepEdgeKind::ShaderInclude});
                    }
                }
            }
        }
        line++;
        begin = end + 1;
    }
    return found;
}
