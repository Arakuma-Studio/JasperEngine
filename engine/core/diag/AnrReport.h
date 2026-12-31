// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef DIAG_ANRREPORT_H
#define DIAG_ANRREPORT_H

// Android's "app not responding" (ANR) as a report folder (docs/crash-diagnostics.md): from API 30
// the system keeps a record of how each process ended (ActivityManager.getHistoricalProcessExitReasons),
// with every thread's stack when it was an ANR. The next start stores each new one:
//
//   <root>/reports/<yyyymmddThhmmssZ of the exit>-<pid>-anr/anr.txt        key: value lines
//                                                           anr-trace.txt  the system's trace, when it has one
//   <root>/exit-records.txt                                                the records already read
//
// and the process describes itself in the record beforehand (a state summary: 128 bytes the system hands
// back with it). Android's part is JasperExitInfo.java and ExitInfoAndroid.cpp; the rules are here, in
// plain C++, so the core tests run them on any host.

#include "Export.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jasperengine::diag::anr {

    // ActivityManager.setProcessStateSummary refuses more
    constexpr size_t kMaxSummaryBytes = 128;
    // What anr-trace.txt keeps of a trace, and the folders kept (apart from the crash reports' limit)
    constexpr size_t kMaxTraceBytes = 1u << 20;
    constexpr size_t kMaxReports = 3;
    constexpr size_t kMaxDescriptionBytes = 1024;
    // The records exit-records.txt remembers: the system keeps 16 of a package
    constexpr size_t kMaxSeenRecords = 64;

    // Android's input timeout: a callback that took less was no ANR
    constexpr int64_t kLongCallbackMs = 5000;

    // ApplicationExitInfo.REASON_*
    constexpr int kReasonCrashNative = 5;
    constexpr int kReasonAnr = 6;

    // ---- the state summary

    struct StateSummary {
        std::string version;             // the app's
        std::string build;               // the start of the engine library's build id
        uint64_t uptimeS = 0;
        uint64_t frame = 0;              // frames drawn (0: none yet)
        int64_t frameAgeMs = -1;         // since the last one; -1 while the game is not on screen
        std::string callback;            // the activity callback the UI thread is in; empty: none
        int64_t callbackMs = 0;
        // while in none: the longest one that ended after kLongCallbackMs or more. A game that recovered from
        // its ANR and ended later says so where it had hung
        std::string pastCallback;
        int64_t pastCallbackMs = 0;
        std::string scene;
    };
    // At most kMaxSummaryBytes, whatever the texts hold: the scene's name is cut first
    JASPERENGINE_API std::string formatSummary(const StateSummary& state);
    // nullopt for bytes formatSummary did not write (a game's own summary)
    JASPERENGINE_API std::optional<StateSummary> parseSummary(std::string_view bytes);

    // When a summary goes to the system, which may throttle an app that sends too many: on a change
    // (scene, callback, on screen), as a stall of the game or of a callback reaches 1, 2, 4 ... 64 s, once
    // it ended, else once a minute; never twice in a second.
    class JASPERENGINE_API SummaryPublisher {
    public:
        // The state now; the summary to send, or nullopt. frameAgeMs and pastCallback are this class's to
        // fill: the frame number says when the last frame was, at the precision of the calls
        std::optional<std::string> update(int64_t nowMs, bool onScreen, StateSummary state);

    private:
        bool sent = false;
        int64_t sentAt = 0;
        int sentLevel = 0;
        std::string sentKey;
        bool started = false;
        bool wasOnScreen = false;
        uint64_t lastFrame = 0;
        int64_t lastFrameAt = 0;
        std::string longCallback;
        int64_t longCallbackMs = 0;
    };

    // ---- the exit records

    struct ExitRecord {
        int64_t timestampMs = 0;         // when the process ended
        int pid = 0;
        int reason = 0;
        int importance = 0;
        std::string process;
        std::string description;
        std::string state;               // the state summary's bytes
    };
    // Who anr.txt says it is of
    struct Identity {
        std::string product;
        std::string platform;
        std::string buildId;             // this run's: written whole when the record's starts it
    };

    // Reads the system's records once a start, on one thread. For each, newest first: wants(), then
    // store() with the trace, and finish() at the end.
    class JASPERENGINE_API Collector {
    public:
        Collector(std::filesystem::path root, Identity identity);
        // False for one already read, and for what is no ANR whatever its trace says (a native crash's is
        // a tombstone). The trace of any other is worth opening: the system attaches it too when the
        // game recovered from the ANR and ended later for another reason
        bool wants(const ExitRecord& record);
        // Stores an ANR; true when a folder was written. trace: at most kMaxTraceBytes + 1 bytes of it
        bool store(const ExitRecord& record, const std::optional<std::string>& trace);
        // Remembers what was read and prunes the folders; how many this start stored
        size_t finish();

    private:
        bool isSeen(const std::string& key) const;
        void markSeen(const std::string& key);
        std::filesystem::path root;
        Identity identity;
        std::vector<std::string> seen;   // oldest first
        bool seenChanged = false;
        size_t stored = 0;
    };

    // The folder's name: listed, dated and pruned as any report's
    JASPERENGINE_API std::string folderName(int64_t timestampMs, int pid);
    JASPERENGINE_API bool isAnrFolder(std::string_view name);
    // What identifies an install or a player goes: the random parts of install paths
    // (/data/app/~~<random>==/<package>-<random>==/, an SD card's /mnt/expand/<uuid>/), and an Intent's data
    // URI (dat=...: a deep link)
    JASPERENGINE_API std::string redactTrace(std::string_view trace);
    // The same in one line of at most kMaxDescriptionBytes
    JASPERENGINE_API std::string redactDescription(std::string_view description);

    // ---- this start's collection (Android)

    // The records are read a while after the start, on their own thread: collecting() until then
    JASPERENGINE_API void beginCollecting();
    JASPERENGINE_API bool collecting();
    // Main thread, once finish() returned: offers the new reports to the hook, then calls fn
    JASPERENGINE_API void collected();
    // Main thread: called once by collected(); replaces the one before, nullptr drops it
    JASPERENGINE_API void whenCollected(std::function<void()> fn);

}

#endif // DIAG_ANRREPORT_H
