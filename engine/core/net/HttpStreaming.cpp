// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "net/HttpStreaming.h"

#include "net/HttpBackend.h"
#include "util/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <ctime>

using namespace jasperengine;

namespace jasperengine::HttpUtil {

    static int64_t unsignedDecimal(const std::string& value){
        if (value.empty()) return -1;
        int64_t n = 0;
        for (char c : value){
            if (c < '0' || c > '9' || n > (INT64_MAX - 9) / 10) return -1;
            n = n * 10 + c - '0';
        }
        return n;
    }

    bool retryable(const HttpRetryPolicy& policy, const HttpResponse& response, bool eventStream){
        if (response.attempts > policy.count || response.errorCode == "cancelled") return false;
        if (response.ok) return eventStream && response.status != 204;
        if (response.errorCode == "http"){
            if (policy.statuses){
                const auto& statuses = *policy.statuses;
                return std::find(statuses.begin(), statuses.end(), response.status) != statuses.end();
            }
            return response.status == 408 || response.status == 425 || response.status == 429 ||
                   (response.status >= 500 && response.status <= 599);
        }
        const auto& code = response.errorCode;
        if (policy.errors){
            const auto& errors = *policy.errors;
            return std::find(errors.begin(), errors.end(), code) != errors.end();
        }
        return code == "connect" || code == "network" || code == "dns" || code == "offline" || code == "timeout";
    }

    double retryDelay(const HttpRetryPolicy& policy, const HttpResponse& response, int64_t eventRetry){
        double delay = policy.delay == 0 ? 0 : policy.delay * std::pow(policy.factor, response.attempts - 1);
        if (eventRetry >= 0) delay = (double)eventRetry / 1000;
        if (policy.respectRetryAfter){
            if (const auto* after = response.header("retry-after")){
                int64_t seconds = unsignedDecimal(*after);
                if (seconds < 0){
                    const auto when = parseHttpDate(*after);
                    if (when >= 0) seconds = std::max<int64_t>(0, when - std::time(nullptr));
                }
                if (seconds >= 0) delay = std::max(delay, (double)seconds);
            }
        }
        return std::min(delay, policy.maxDelay);
    }
}

HttpStreamQueue::HttpStreamQueue(const HttpListeners& listeners, size_t maxPending, size_t maxEvent,
                                 std::string lastId, int64_t retryMs)
    : lastId(std::move(lastId)), retryMs(retryMs), wantHeaders((bool)listeners.onHeaders),
      chunks((bool)listeners.onChunk), events((bool)listeners.onEvent),
      maxPending(maxPending), maxEvent(maxEvent), id(this->lastId) {}

bool HttpStreamQueue::enqueue(Item item, size_t size){
    std::lock_guard<std::mutex> lock(mutex);
    if (size > maxPending - pending || queue.size() >= 16384){
        error = "backpressure";
        return false;
    }
    pending += size;
    queue.push_back(std::move(item));
    return true;
}

std::deque<HttpStreamQueue::Item> HttpStreamQueue::take(){
    std::lock_guard<std::mutex> lock(mutex);
    std::deque<Item> batch;
    queue.swap(batch);
    pending = 0;
    return batch;
}

bool HttpStreamQueue::begin(int status, const HttpHeaders& headers, const std::string& url){
    if (wantHeaders){
        Item item;
        item.kind = Item::Kind::Headers;
        item.status = status;
        item.headers = headers;
        item.bytes = url;
        if (!enqueue(std::move(item), 0)) return false;
    }
    if (!events) return true;
    if (status < 200 || status >= 300 || status == 204){
        events = false;
        return true;
    }
    for (const auto& pair : headers){
        if (pair.first != "content-type") continue;
        auto media = HttpUtil::lower(pair.second.substr(0, pair.second.find(';')));
        media.erase(media.find_last_not_of(" \t") + 1);
        if (media == "text/event-stream") return true;
    }
    error = "decode";
    return false;
}

bool HttpStreamQueue::parseLine(){
    if (first){
        first = false;
        if (line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
    }
    if (line.empty()){
        lastId = id;
        if (hasData){
            Item item;
            item.kind = Item::Kind::Event;
            item.event.event = type.empty() ? "message" : std::move(type);
            item.event.data = std::move(data);
            item.event.id = lastId;
            item.event.retry = retryMs;
            const size_t size = item.event.data.size() + item.event.event.size() + item.event.id.size();
            if (!enqueue(std::move(item), size)) return false;
        }
        type.clear();
        data.clear();
        hasData = false;
        return true;
    }
    if (line.front() == ':') return true;
    const size_t colon = line.find(':');
    const std::string name = line.substr(0, colon);
    size_t start = colon == std::string::npos ? line.size() : colon + 1;
    if (start < line.size() && line[start] == ' ') ++start;
    const auto value = StringUtils::repairUtf8(std::string_view(line).substr(start));
    if (name == "data"){
        if (hasData) data += '\n';
        data += value;
        hasData = true;
    } else if (name == "event"){
        type = value;
    } else if (name == "id" && value.find('\0') == std::string::npos){
        id = value;
    } else if (name == "retry"){
        const auto ms = HttpUtil::unsignedDecimal(value);
        if (ms >= 0) retryMs = ms;
    }
    if (data.size() + type.size() + id.size() > maxEvent){
        error = "too_large";
        return false;
    }
    return true;
}

bool HttpStreamQueue::write(const char* bytes, size_t count){
    if (chunks){
        if (count > maxPending){ error = "backpressure"; return false; }
        Item item;
        item.bytes.assign(bytes, count);
        if (!enqueue(std::move(item), count)) return false;
    }
    if (!events) return true;
    // LF, CR and CRLF (even across network reads). No dispatch at EOF without a blank line.
    for (size_t i = 0; i < count; ++i){
        const char c = bytes[i];
        if (afterCR && c == '\n'){ afterCR = false; continue; }
        afterCR = c == '\r';
        if (afterCR || c == '\n'){
            if (!parseLine()) return false;
            line.clear();
        } else {
            if (line.size() >= maxEvent){ error = "too_large"; return false; }
            line += c;
        }
    }
    return true;
}
