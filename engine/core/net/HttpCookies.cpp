// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "net/HttpBackend.h"
#include "net/HttpStreaming.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>

using namespace jasperengine;

namespace jasperengine::HttpUtil {

    int64_t parseHttpDate(const std::string& date){
        for (const char* format : {"%a, %d %b %Y %H:%M:%S GMT", "%a, %d-%b-%Y %H:%M:%S GMT",
                                   "%A, %d-%b-%y %H:%M:%S GMT", "%a %b %d %H:%M:%S %Y"}){
            std::tm parsed{};
            std::istringstream input(date);
            input.imbue(std::locale::classic());
            if (input >> std::get_time(&parsed, format)){
                if (parsed.tm_year < 70) return 0;
#ifdef _WIN32
                return (int64_t)_mkgmtime(&parsed);
#else
                return (int64_t)timegm(&parsed);
#endif
            }
        }
        return -1;
    }

    static std::string cookieTrim(const std::string& value){
        const auto first = value.find_first_not_of(" \t");
        return first == std::string::npos ? std::string() : value.substr(first, value.find_last_not_of(" \t") - first + 1);
    }

    static std::string cookieOrigin(const Url& url){
        return url.scheme + "://[" + lower(url.host) + "]:" + std::to_string(url.port);
    }
}

struct HttpCookieJar::Store {
    struct Cookie {
        std::string origin, name, value, path;
        int64_t expires = INT64_MAX;
        bool secure = false;
    };
    std::mutex mutex;
    std::vector<Cookie> cookies;

    void expire(){
        const auto now = std::time(nullptr);
        cookies.erase(std::remove_if(cookies.begin(), cookies.end(),
                      [now](const Cookie& c){ return c.expires <= now; }), cookies.end());
    }
};

HttpCookieJar::HttpCookieJar(): store(std::make_shared<Store>()) {}

bool HttpCookieJar::set(const std::string& url, const std::string& setCookie){
    HttpUtil::Url parsed;
    if (!HttpUtil::parseUrl(url, parsed) || setCookie.size() > 4096) return false;
    for (unsigned char c : setCookie) if ((c < 32 && c != '\t') || c == 127) return false;
    const auto path = parsed.target.substr(0, parsed.target.find('?'));
    Store::Cookie cookie;
    cookie.origin = HttpUtil::cookieOrigin(parsed);
    cookie.path = path.substr(0, std::max<size_t>(1, path.rfind('/')));
    std::istringstream parts(setCookie);
    std::string part;
    if (!std::getline(parts, part, ';')) return false;
    auto eq = part.find('=');
    if (eq == std::string::npos) return false;
    cookie.name = HttpUtil::cookieTrim(part.substr(0, eq));
    cookie.value = HttpUtil::cookieTrim(part.substr(eq + 1));
    if (!HttpUtil::isToken(cookie.name)) return false;
    int64_t maxAge = -1;
    bool domain = false, explicitPath = false;
    while (std::getline(parts, part, ';')){
        eq = part.find('=');
        const auto key = HttpUtil::lower(HttpUtil::cookieTrim(part.substr(0, eq)));
        auto value = eq == std::string::npos ? std::string() : HttpUtil::cookieTrim(part.substr(eq + 1));
        if (key == "secure") cookie.secure = true;
        if (key == "domain"){
            domain = true;
            if (!value.empty() && value.front() == '.') value.erase(0, 1);
            // Never make a response an authority for sibling origins or entire public suffixes.
            if (HttpUtil::lower(value) != HttpUtil::lower(parsed.host)) return false;
        }
        if (key == "path" && !value.empty() && value.front() == '/'){
            cookie.path = value;
            explicitPath = true;
        }
        if (key == "max-age" && !value.empty()){
            char* end = nullptr;
            const auto n = std::strtoll(value.c_str(), &end, 10);
            if (end != value.c_str() && *end == 0) maxAge = std::max<int64_t>(0, n);
        }
        if (key == "expires"){
            const auto expires = HttpUtil::parseHttpDate(value);
            if (expires >= 0) cookie.expires = expires;
        }
    }
    if (cookie.secure && parsed.scheme != "https") return false;
    if (cookie.name.rfind("__Secure-", 0) == 0 && !cookie.secure) return false;
    if (cookie.name.rfind("__Host-", 0) == 0 && (!cookie.secure || domain || !explicitPath || cookie.path != "/")) return false;
    const int64_t now = std::time(nullptr);
    if (maxAge >= 0) cookie.expires = now + std::min(maxAge, INT64_MAX - now);
    std::lock_guard<std::mutex> lock(store->mutex);
    store->expire();
    auto& cookies = store->cookies;
    for (auto it = cookies.begin(); it != cookies.end(); ++it){
        if (it->origin == cookie.origin && it->name == cookie.name && it->path == cookie.path){
            if (cookie.expires <= now) cookies.erase(it);
            else *it = std::move(cookie);
            return true;
        }
    }
    if (cookie.expires <= now) return true;
    if (cookies.size() >= 256) cookies.erase(cookies.begin());
    cookies.push_back(std::move(cookie));
    return true;
}

std::string HttpCookieJar::get(const std::string& url) const{
    HttpUtil::Url parsed;
    if (!HttpUtil::parseUrl(url, parsed)) return {};
    const auto origin = HttpUtil::cookieOrigin(parsed);
    const auto path = parsed.target.substr(0, parsed.target.find('?'));
    std::lock_guard<std::mutex> lock(store->mutex);
    store->expire();
    std::vector<const Store::Cookie*> matched;
    for (const auto& cookie : store->cookies){
        if (cookie.origin != origin || (cookie.secure && parsed.scheme != "https")) continue;
        if (path.compare(0, cookie.path.size(), cookie.path) != 0) continue;
        if (path.size() > cookie.path.size() && cookie.path.back() != '/' && path[cookie.path.size()] != '/') continue;
        matched.push_back(&cookie);
    }
    std::stable_sort(matched.begin(), matched.end(), [](const auto* a, const auto* b){ return a->path.size() > b->path.size(); });
    std::string result;
    for (const auto* cookie : matched){
        if (!result.empty()) result += "; ";
        result += cookie->name + "=" + cookie->value;
    }
    return result;
}

void HttpCookieJar::clear(){
    std::lock_guard<std::mutex> lock(store->mutex);
    store->cookies.clear();
}

size_t HttpCookieJar::size() const{
    std::lock_guard<std::mutex> lock(store->mutex);
    store->expire();
    return store->cookies.size();
}

void HttpTransfer::applyCookies(){
    if (!m_cookieJar) return;
    for (const auto& header : headers) if (HttpUtil::lower(header.first) == "cookie") return;
    auto value = m_cookieJar->get(url);
    if (value.empty()) return;
    headers.emplace_back("Cookie", std::move(value));
    m_autoCookie = true;
}

void HttpTransfer::storeCookies(const HttpHeaders& responseHeaders){
    if (!m_cookieJar || isCancelled()) return;
    for (const auto& pair : responseHeaders){
        if (HttpUtil::lower(pair.first) == "set-cookie") m_cookieJar->set(url, pair.second);
    }
}
