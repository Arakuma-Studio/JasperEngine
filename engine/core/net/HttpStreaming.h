// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_HTTPSTREAMING_H
#define JASPERENGINE_HTTPSTREAMING_H

#include "net/Http.h"

#include <deque>
#include <mutex>

namespace jasperengine {

    // One hop's final headers, chunks and SSE events in arrival order. Only the pump
    // sees the callbacks. The worker owns the incremental parser and the retry cursor.
    struct HttpStreamQueue {
        struct Item {
            enum class Kind { Headers, Chunk, Event };
            Kind kind = Kind::Chunk;
            int status = 0;
            HttpHeaders headers;
            std::string bytes;       // URL for Headers
            HttpServerEvent event;
        };

        HttpStreamQueue(const HttpListeners& listeners, size_t maxPending, size_t maxEvent,
                        std::string lastId, int64_t retryMs);
        bool begin(int status, const HttpHeaders& headers, const std::string& url);
        bool write(const char* bytes, size_t count);
        std::deque<Item> take();
        bool wantsHeadersOrChunks() const { return wantHeaders || chunks; }

        std::string error;
        std::string lastId;
        int64_t retryMs;

    private:
        bool wantHeaders = false, chunks = false, events = false;
        size_t maxPending, maxEvent;
        std::mutex mutex;
        std::deque<Item> queue;
        size_t pending = 0;
        bool first = true, afterCR = false, hasData = false;
        std::string line, id, type, data;

        bool parseLine();
        bool enqueue(Item item, size_t size);
    };

    namespace HttpUtil {
        // IMF-fixdate and cookie dates, Unix seconds, -1 if invalid
        int64_t parseHttpDate(const std::string& date);
        double retryDelay(const HttpRetryPolicy& policy, const HttpResponse& response, int64_t eventRetry);
        bool retryable(const HttpRetryPolicy& policy, const HttpResponse& response, bool eventStream);
    }
}

#endif
