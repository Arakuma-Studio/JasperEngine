// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The rules of AnrReport.h: no Android header, no JNI.

#include "AnrReport.h"
#include "CrashHandler.h"

#include "io/AtomicFile.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <utility>

using namespace jasperengine;
namespace fs = std::filesystem;

namespace je_anr {

    using namespace jasperengine::diag;

    constexpr std::string_view kSummaryHeader = "je1";
    constexpr std::string_view kFolderSuffix = "-anr";
    // a summary's texts but the scene's name, so the numbers and they always fit
    constexpr size_t kVersionBytes = 20;
    constexpr size_t kBuildBytes = 12;
    constexpr size_t kCallbackBytes = 32;

    constexpr int64_t kMinIntervalMs = 1000;
    constexpr int64_t kRefreshMs = 60000;
    constexpr int kMaxLevel = 7;   // 64 s

    std::atomic<bool> pending{false};
    std::function<void()>& collectedCallback() {
        static std::function<void()>* callback = new std::function<void()>();
        return *callback;
    }

    std::string_view cutUtf8(std::string_view text, size_t bytes) {
        if (text.size() <= bytes) return text;
        while (bytes > 0 && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80) bytes--;
        return text.substr(0, bytes);
    }

    std::string singleLine(std::string_view text) {
        std::string out(text);
        for (char& c : out) {
            if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
        }
        return out;
    }

    // a value between two spaces of the summary
    std::string word(std::string_view text, size_t bytes) {
        std::string out(cutUtf8(text, bytes));
        for (char& c : out) {
            if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F) c = '_';
        }
        return out;
    }

    // 0 below 1 s, then 1, 2, 3 ... at 1, 2, 4 ... 64 s
    int stallLevel(int64_t ms) {
        int level = 0;
        for (int64_t limit = 1000; ms >= limit && level < kMaxLevel; limit *= 2) level++;
        return level;
    }

    std::tm utc(int64_t timestampMs) {
        const std::time_t seconds = static_cast<std::time_t>(timestampMs / 1000);
        std::tm out{};
#if defined(_WIN32)
        gmtime_s(&out, &seconds);
#else
        gmtime_r(&seconds, &out);
#endif
        return out;
    }

    std::string recordKey(const anr::ExitRecord& record) {
        return std::to_string(record.timestampMs) + "-" + std::to_string(record.pid);
    }

    std::string reasonName(int reason) {
        static const char* const names[] = {"UNKNOWN", "EXIT_SELF", "SIGNALED", "LOW_MEMORY", "CRASH", "CRASH_NATIVE", "ANR",
                                            "INITIALIZATION_FAILURE", "PERMISSION_CHANGE", "EXCESSIVE_RESOURCE_USAGE", "USER_REQUESTED",
                                            "USER_STOPPED", "DEPENDENCY_DIED", "OTHER", "FREEZER", "PACKAGE_STATE_CHANGE", "PACKAGE_UPDATED"};
        if (reason >= 0 && static_cast<size_t>(reason) < sizeof(names) / sizeof(names[0])) return names[reason];
        return std::to_string(reason);
    }

    // RunningAppProcessInfo.IMPORTANCE_*: whether the player was looking at it
    std::string importanceName(int importance) {
        const char* name = importance <= 0 ? "unknown" : importance <= 100 ? "foreground" : importance <= 125 ? "foreground service"
            : importance <= 200 ? "visible" : importance <= 230 ? "perceptible" : importance <= 300 ? "service"
            : importance <= 350 ? "background" : importance <= 400 ? "cached" : "gone";
        return std::string(name) + " (" + std::to_string(importance) + ")";
    }

    // "Subject: Input dispatching timed out ...", in the lines newer systems put before the stacks:
    // why it was an ANR, also when the process ended for another reason
    std::string subjectOf(std::string_view trace) {
        constexpr std::string_view kSubject = "Subject: ";
        const std::string_view head = trace.substr(0, 4096);
        const bool first = head.compare(0, kSubject.size(), kSubject) == 0;
        size_t at = first ? 0 : head.find("\nSubject: ");
        if (at == std::string_view::npos) return {};
        at += kSubject.size() + (first ? 0 : 1);
        return anr::redactDescription(trace.substr(at, trace.find('\n', at) - at));
    }

    bool isTokenChar(char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    }

}

namespace jasperengine::diag::anr {

    std::string formatSummary(const StateSummary& state) {
        std::string out(je_anr::kSummaryHeader);
        if (!state.version.empty()) out += " v=" + je_anr::word(state.version, je_anr::kVersionBytes);
        if (!state.build.empty()) out += " b=" + je_anr::word(state.build, je_anr::kBuildBytes);
        out += " up=" + std::to_string(std::min<uint64_t>(state.uptimeS, 99999999));
        out += " f=" + std::to_string(std::min<uint64_t>(state.frame, 9999999999));
        if (state.frameAgeMs >= 0) out += " age=" + std::to_string(std::min<int64_t>(state.frameAgeMs, 999999999));
        if (!state.callback.empty()) {
            out += " cb=" + je_anr::word(state.callback, je_anr::kCallbackBytes) + ":" +
                std::to_string(std::clamp<int64_t>(state.callbackMs, 0, 999999999));
        }
        // never both: the summary has room for one
        if (state.callback.empty() && !state.pastCallback.empty()) {
            out += " pc=" + je_anr::word(state.pastCallback, je_anr::kCallbackBytes) + ":" +
                std::to_string(std::clamp<int64_t>(state.pastCallbackMs, 0, 999999999));
        }
        // last: its name may hold spaces, and it is what a long summary loses
        if (!state.scene.empty() && out.size() + 3 < kMaxSummaryBytes) {
            out += " s=";
            out += je_anr::singleLine(je_anr::cutUtf8(state.scene, kMaxSummaryBytes - out.size()));
        }
        return out;
    }

    std::optional<StateSummary> parseSummary(std::string_view bytes) {
        const std::string text(bytes.substr(0, kMaxSummaryBytes));
        if (text.compare(0, je_anr::kSummaryHeader.size(), je_anr::kSummaryHeader) != 0) return std::nullopt;
        if (text.size() > je_anr::kSummaryHeader.size() && text[je_anr::kSummaryHeader.size()] != ' ') return std::nullopt;
        StateSummary out;
        size_t at = je_anr::kSummaryHeader.size();
        while (at < text.size()) {
            const size_t start = at + 1;
            const size_t equals = text.find('=', start);
            if (equals == std::string::npos) break;
            const std::string key = text.substr(start, equals - start);
            const size_t end = key == "s" ? text.size() : std::min(text.find(' ', equals), text.size());
            const std::string value = text.substr(equals + 1, end - equals - 1);
            if (key == "v") out.version = value;
            else if (key == "b") out.build = value;
            else if (key == "up") out.uptimeS = std::strtoull(value.c_str(), nullptr, 10);
            else if (key == "f") out.frame = std::strtoull(value.c_str(), nullptr, 10);
            else if (key == "age") out.frameAgeMs = std::strtoll(value.c_str(), nullptr, 10);
            else if (key == "s") out.scene = je_anr::singleLine(value);
            else if (key == "cb" || key == "pc") {
                const size_t colon = value.rfind(':');
                const int64_t ms = colon != std::string::npos ? std::strtoll(value.c_str() + colon + 1, nullptr, 10) : 0;
                (key == "cb" ? out.callback : out.pastCallback) = value.substr(0, colon);
                (key == "cb" ? out.callbackMs : out.pastCallbackMs) = ms;
            }
            at = end;
        }
        return out;
    }

    std::optional<std::string> SummaryPublisher::update(int64_t nowMs, bool onScreen, StateSummary state) {
        // the first call, a new frame, or back on screen: the age counts from here
        if (!started || state.frame != lastFrame || (onScreen && !wasOnScreen)) lastFrameAt = nowMs;
        started = true;
        lastFrame = state.frame;
        wasOnScreen = onScreen;
        state.frameAgeMs = onScreen ? nowMs - lastFrameAt : -1;
        if (!state.callback.empty() && state.callbackMs >= std::max(kLongCallbackMs, longCallbackMs)) {
            longCallback = state.callback;
            longCallbackMs = state.callbackMs;
        }
        state.pastCallback = longCallback;
        state.pastCallbackMs = longCallbackMs;
        const int level = je_anr::stallLevel(std::max(state.frameAgeMs, state.callback.empty() ? int64_t(0) : state.callbackMs));
        const std::string key = std::string(onScreen ? "1" : "0") + "\n" + state.callback + "\n" + state.scene;
        const bool due = !sent || key != sentKey || level > sentLevel || (level == 0 && sentLevel > 0) ||
            nowMs - sentAt >= je_anr::kRefreshMs;
        if (!due || (sent && nowMs - sentAt < je_anr::kMinIntervalMs)) return std::nullopt;
        sent = true;
        sentAt = nowMs;
        sentLevel = level;
        sentKey = key;
        return formatSummary(state);
    }

    std::string folderName(int64_t timestampMs, int pid) {
        const std::tm tm = je_anr::utc(timestampMs);
        char text[96];
        std::snprintf(text, sizeof(text), "%04d%02d%02dT%02d%02d%02dZ-%d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                      tm.tm_hour, tm.tm_min, tm.tm_sec, pid);
        return std::string(text) + std::string(je_anr::kFolderSuffix);
    }

    bool isAnrFolder(std::string_view name) {
        const std::string_view suffix = je_anr::kFolderSuffix;
        return name.size() > suffix.size() && name.substr(name.size() - suffix.size()) == suffix;
    }

    std::string redactTrace(std::string_view trace) {
        std::string out;
        out.reserve(trace.size());
        size_t at = 0;
        while (at < trace.size()) {
            const std::string_view rest = trace.substr(at);
            // "/~~<random>==/": the whole folder goes
            if (rest.size() > 3 && rest.compare(0, 3, "/~~") == 0) {
                size_t end = 3;
                while (end < rest.size() && je_anr::isTokenChar(rest[end])) end++;
                while (end < rest.size() && rest[end] == '=') end++;
                if (end < rest.size() && rest[end] == '/') {
                    at += end;
                    continue;
                }
            }
            // "<package>-<22 characters>==": 16 random bytes in base64
            if (rest[0] == '-' && rest.size() >= 25 && rest.compare(23, 2, "==") == 0 &&
                std::all_of(rest.begin() + 1, rest.begin() + 23, je_anr::isTokenChar)) {
                at += 25;
                continue;
            }
            constexpr std::string_view kData = "dat=";
            if (rest.compare(0, kData.size(), kData) == 0 && (at == 0 || trace[at - 1] == ' ' || trace[at - 1] == '{')) {
                out += "dat=<removed>";
                while (at < trace.size() && trace[at] != ' ' && trace[at] != '\n') at++;
                continue;
            }
            constexpr std::string_view kExpand = "/mnt/expand/";
            if (rest.compare(0, kExpand.size(), kExpand) == 0) {
                out += kExpand;
                at += kExpand.size();
                while (at < trace.size() && je_anr::isTokenChar(trace[at])) at++;
                if (at < trace.size() && trace[at] == '/') at++;
                continue;
            }
            out += trace[at++];
        }
        return out;
    }

    std::string redactDescription(std::string_view description) {
        return std::string(je_anr::cutUtf8(je_anr::singleLine(redactTrace(description)), kMaxDescriptionBytes));
    }

    Collector::Collector(fs::path rootFolder, Identity who): root(std::move(rootFolder)), identity(std::move(who)) {
        std::ifstream in(root / "exit-records.txt", std::ios::binary);
        for (std::string line; std::getline(in, line) && seen.size() < kMaxSeenRecords;) {
            if (!line.empty()) seen.push_back(line);
        }
    }

    bool Collector::isSeen(const std::string& key) const {
        return std::find(seen.begin(), seen.end(), key) != seen.end();
    }

    void Collector::markSeen(const std::string& key) {
        if (isSeen(key)) return;
        seen.push_back(key);
        seenChanged = true;
    }

    bool Collector::wants(const ExitRecord& record) {
        const std::string key = je_anr::recordKey(record);
        if (isSeen(key)) return false;
        std::error_code ec;
        // a native crash has its own report; past the limit the older ones would only be pruned; a
        // folder without its line here is a start that ended between the two writes
        if (record.reason == kReasonCrashNative || stored >= kMaxReports ||
            fs::exists(root / "reports" / folderName(record.timestampMs, record.pid) / "anr.txt", ec)) {
            markSeen(key);
            return false;
        }
        return true;
    }

    bool Collector::store(const ExitRecord& record, const std::optional<std::string>& trace) {
        const std::string key = je_anr::recordKey(record);
        const bool hasTrace = trace && !trace->empty();
        if (record.reason != kReasonAnr && !hasTrace) {
            markSeen(key);
            return false;
        }

        io::AtomicWriteOptions options;
        options.durability = io::Durability::Cache;
        const fs::path folder = root / "reports" / folderName(record.timestampMs, record.pid);
        std::string traceLine = "none";
        std::string subject;
        if (hasTrace) {
            std::string_view kept(*trace);
            const bool cut = kept.size() > kMaxTraceBytes;
            if (cut) {
                kept = kept.substr(0, kMaxTraceBytes);
                const size_t lastLine = kept.rfind('\n');
                if (lastLine != std::string_view::npos) kept = kept.substr(0, lastLine + 1);
            }
            const std::string text = redactTrace(kept);
            subject = je_anr::subjectOf(text);
            if (!io::writeFileAtomic(folder / "anr-trace.txt", text, options).ok()) return false;
            traceLine = "anr-trace.txt (" + std::to_string(text.size()) + " bytes" + (cut ? ", cut: the system's is longer)" : ")");
        }

        const std::optional<StateSummary> state = parseSummary(record.state);
        const std::tm tm = je_anr::utc(record.timestampMs);
        char time[80];
        std::snprintf(time, sizeof(time), "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                      tm.tm_min, tm.tm_sec);
        std::string build = state ? state->build : std::string();
        if (!build.empty() && identity.buildId.compare(0, build.size(), build) == 0) build = identity.buildId;

        std::string text = "JasperEngine ANR report v1\n";
        text += "product: " + identity.product + "\n";
        text += "version: " + (state && !state->version.empty() ? state->version : std::string("unknown")) + "\n";
        text += "build_id: " + (build.empty() ? std::string("none") : build) + "\n";
        text += "platform: " + identity.platform + "\n";
        text += std::string("time: ") + time + "\n";
        text += "process: " + je_anr::singleLine(record.process) + "\n";
        text += "pid: " + std::to_string(record.pid) + "\n";
        text += "exit_reason: " + je_anr::reasonName(record.reason) + "\n";
        text += "importance: " + je_anr::importanceName(record.importance) + "\n";
        text += "description: " + redactDescription(record.description) + "\n";
        if (!subject.empty()) text += "anr: " + subject + "\n";
        text += "trace: " + traceLine + "\n";
        if (state) {
            text += "uptime_s: " + std::to_string(state->uptimeS) + "\n";
            text += "frame: " + std::to_string(state->frame) + "\n";
            text += "last_frame_age_ms: " + (state->frameAgeMs >= 0 ? std::to_string(state->frameAgeMs) : std::string("not on screen")) + "\n";
            const bool past = state->callback.empty() && !state->pastCallback.empty();
            const std::string& callback = past ? state->pastCallback : state->callback;
            text += "callback: " + (callback.empty() ? std::string("none") : callback) + "\n";
            if (!callback.empty()) text += "callback_ms: " + std::to_string(past ? state->pastCallbackMs : state->callbackMs) + "\n";
            if (past) text += "callback_ended: true\n";
            text += "scene: " + state->scene + "\n";
        }
        // last: a folder is an ANR report once anr.txt is there
        if (!io::writeFileAtomic(folder / "anr.txt", text, options).ok()) {
            std::error_code removeError;
            fs::remove_all(folder, removeError);
            return false;
        }
        markSeen(key);
        stored++;
        return true;
    }

    size_t Collector::finish() {
        if (seenChanged) {
            if (seen.size() > kMaxSeenRecords) seen.erase(seen.begin(), seen.end() - static_cast<std::ptrdiff_t>(kMaxSeenRecords));
            std::string text;
            for (const std::string& key : seen) text += key + "\n";
            io::AtomicWriteOptions options;
            options.durability = io::Durability::Cache;
            seenChanged = !io::writeFileAtomic(root / "exit-records.txt", text, options).ok();
        }
        if (stored > 0) crash::pruneAnrReports(root / "reports");
        return stored;
    }

    void beginCollecting() {
        je_anr::pending.store(true, std::memory_order_release);
    }

    bool collecting() {
        return je_anr::pending.load(std::memory_order_acquire);
    }

    void collected() {
        je_anr::pending.store(false, std::memory_order_release);
        crash::deliverPendingReports();
        const std::function<void()> fn = std::exchange(je_anr::collectedCallback(), nullptr);
        if (fn) fn();
    }

    void whenCollected(std::function<void()> fn) {
        je_anr::collectedCallback() = std::move(fn);
    }

}
