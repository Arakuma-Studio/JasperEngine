// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Android's ANR reports (diag/AnrReport.h, docs/crash-diagnostics.md "ANR reports") without a
// device: the state summary and when it is sent, what is stored of an exit record, the limits, and
// that no record is stored twice. The hook's side runs in jasperengine-crash-test (CrashReportsTest.cpp).

#include "diag/AnrReport.h"
#include "diag/CrashHandler.h"
#include "diag/HangWatchdog.h"
#include "TempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace AnrReportTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;
namespace fs = std::filesystem;
namespace anr = jasperengine::diag::anr;
namespace crash = jasperengine::diag::crash;

namespace {

    constexpr int64_t EXIT_MS = 1798624800123;   // 2026-12-30T10:00:00.123Z
    const std::string TRACE = "----- pid 4242 at 2026-12-30 10:00:00 -----\nCmd line: com.example.game\n\"main\" prio=5 tid=1 Native\n";

    anr::Identity identity() {
        return {"Test Game", "android-arm64", "0123456789abcdef0123"};
    }

    anr::ExitRecord anrRecord(int64_t timestampMs = EXIT_MS, int pid = 4242) {
        anr::ExitRecord record;
        record.timestampMs = timestampMs;
        record.pid = pid;
        record.reason = anr::kReasonAnr;
        record.importance = 100;
        record.process = "com.example.game";
        record.description = "user request after error: Input dispatching timed out";
        return record;
    }

    // one start: the system's records, newest first, each with its trace; how many were stored
    size_t collect(const TempDir& dir, const std::vector<anr::ExitRecord>& records, const std::optional<std::string>& trace = TRACE) {
        anr::Collector collector(dir.path(), identity());
        for (const anr::ExitRecord& record : records) {
            if (collector.wants(record)) collector.store(record, trace);
        }
        return collector.finish();
    }

    std::vector<std::string> folders(const TempDir& dir) {
        std::vector<std::string> out;
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(dir.path() / "reports", ec)) out.push_back(entry.path().filename().string());
        std::sort(out.begin(), out.end());
        return out;
    }

    anr::StateSummary playing(uint64_t frame) {
        anr::StateSummary state;
        state.frame = frame;
        state.scene = "forest-2";
        return state;
    }

}

TEST(AnrSummary, IsReadBack) {
    anr::StateSummary state;
    state.version = "1.4.2 beta";
    state.build = "0123456789abcdef";
    state.uptimeS = 532;
    state.frame = 31920;
    state.frameAgeMs = 5310;
    state.callback = "onStop";
    state.callbackMs = 4200;
    state.scene = "Forest 2=night";
    const std::string text = anr::formatSummary(state);
    const std::optional<anr::StateSummary> read = anr::parseSummary(text);
    ASSERT_TRUE(read) << text;
    EXPECT_EQ(read->version, "1.4.2_beta") << "a value has no space";
    EXPECT_EQ(read->build, "0123456789ab");
    EXPECT_EQ(read->uptimeS, 532u);
    EXPECT_EQ(read->frame, 31920u);
    EXPECT_EQ(read->frameAgeMs, 5310);
    EXPECT_EQ(read->callback, "onStop");
    EXPECT_EQ(read->callbackMs, 4200);
    EXPECT_EQ(read->scene, "Forest 2=night");

    const std::optional<anr::StateSummary> empty = anr::parseSummary(anr::formatSummary({}));
    ASSERT_TRUE(empty);
    EXPECT_EQ(empty->frameAgeMs, -1);
    EXPECT_TRUE(empty->callback.empty());
    EXPECT_TRUE(empty->scene.empty());
}

TEST(AnrSummary, FitsTheSystemsLimit) {
    anr::StateSummary state;
    state.version = std::string(300, '9');
    state.build = std::string(300, 'b');
    state.uptimeS = std::numeric_limits<uint64_t>::max();
    state.frame = std::numeric_limits<uint64_t>::max();
    state.frameAgeMs = std::numeric_limits<int64_t>::max();
    state.callback = std::string(300, 'c');
    state.callbackMs = std::numeric_limits<int64_t>::max();
    state.scene = std::string(300, 's');
    EXPECT_LE(anr::formatSummary(state).size(), anr::kMaxSummaryBytes);
    std::swap(state.callback, state.pastCallback);
    std::swap(state.callbackMs, state.pastCallbackMs);
    EXPECT_LE(anr::formatSummary(state).size(), anr::kMaxSummaryBytes);
    // a two-byte character is not cut in half, wherever the limit falls
    for (size_t pad = 0; pad < 2; pad++) {
        anr::StateSummary accents;
        accents.scene = std::string(pad, 'x');
        for (int i = 0; i < 100; i++) accents.scene += "\xC3\xA9";
        const std::string text = anr::formatSummary(accents);
        EXPECT_LE(text.size(), anr::kMaxSummaryBytes);
        EXPECT_GE(text.size(), anr::kMaxSummaryBytes - 1);
        EXPECT_EQ(static_cast<unsigned char>(text.back()), 0xA9u);
    }
}

TEST(AnrSummary, RefusesWhatItDidNotWrite) {
    EXPECT_FALSE(anr::parseSummary(""));
    EXPECT_FALSE(anr::parseSummary("a game's own bytes"));
    EXPECT_FALSE(anr::parseSummary("je10 up=1"));
    // cut or damaged: what is readable, never a fault
    for (const char* text : {"je1", "je1 ", "je1 cb", "je1 cb=", "je1 cb=:", "je1 up=x f=", "je1 =", "je1 s="}) {
        EXPECT_TRUE(anr::parseSummary(text)) << text;
    }
}

TEST(AnrSummary, IsSentOnAChangeAndAsAStallGrows) {
    anr::SummaryPublisher publisher;
    uint64_t frame = 1;
    EXPECT_TRUE(publisher.update(0, true, playing(frame))) << "the first one at once";
    int sent = 0;
    int64_t now = 0;
    // a minute of play, polled twice a second: nothing changes but the frame
    for (; now < 59500; now += 500) {
        if (publisher.update(now, true, playing(++frame))) sent++;
    }
    EXPECT_EQ(sent, 0);
    now += 500;
    EXPECT_TRUE(publisher.update(now, true, playing(++frame))) << "once a minute";

    // the game stops drawing
    const int64_t stalled = now;
    std::vector<int64_t> ages;
    for (now += 500; now <= stalled + 40000; now += 500) {
        if (const auto summary = publisher.update(now, true, playing(frame))) ages.push_back(anr::parseSummary(*summary)->frameAgeMs);
    }
    EXPECT_EQ(ages, (std::vector<int64_t>{1000, 2000, 4000, 8000, 16000, 32000}));

    // and draws again: a summary that says so
    const auto recovered = publisher.update(now, true, playing(++frame));
    ASSERT_TRUE(recovered);
    EXPECT_EQ(anr::parseSummary(*recovered)->frameAgeMs, 0);
}

TEST(AnrSummary, SendsAtMostOnceASecond) {
    anr::SummaryPublisher publisher;
    int sent = 0;
    for (int64_t now = 0; now < 10000; now += 50) {
        anr::StateSummary state = playing(static_cast<uint64_t>(now));
        state.callback = (now / 50) % 2 == 0 ? "onPause" : "onResume";
        if (publisher.update(now, true, state)) sent++;
    }
    EXPECT_LE(sent, 10);
    EXPECT_GE(sent, 9);
}

TEST(AnrSummary, SaysWhereARecoveredGameHadHung) {
    anr::SummaryPublisher publisher;
    int64_t now = 0;
    const auto in = [&](const char* callback, int64_t lasts) {
        for (int64_t ms = 0; ms <= lasts; ms += 500, now += 500) {
            anr::StateSummary state = playing(10);
            state.callback = callback;
            state.callbackMs = ms;
            publisher.update(now, false, state);
        }
        now += 1000;
        const auto summary = publisher.update(now, true, playing(11));
        return summary ? anr::parseSummary(*summary) : std::nullopt;
    };
    const auto quick = in("onPause", 4500);
    ASSERT_TRUE(quick);
    EXPECT_EQ(quick->pastCallback, "") << "no ANR yet";
    in("onStart", 36000);
    const auto later = in("onStop", 6000);
    ASSERT_TRUE(later);
    EXPECT_EQ(later->callback, "");
    EXPECT_EQ(later->pastCallback, "onStart") << "the longest";
    EXPECT_EQ(later->pastCallbackMs, 36000);
}

TEST(AnrSummary, OffScreenNoFrameIsExpected) {
    anr::SummaryPublisher publisher;
    publisher.update(0, true, playing(10));
    const auto left = publisher.update(2000, false, playing(10));
    ASSERT_TRUE(left);
    EXPECT_EQ(anr::parseSummary(*left)->frameAgeMs, -1);
    EXPECT_FALSE(publisher.update(30000, false, playing(10))) << "time in the background is no stall";
    // onStop takes long: the callback says it, not the frame
    anr::StateSummary stopping = playing(10);
    stopping.callback = "onStop";
    stopping.callbackMs = 4000;
    const auto stuck = publisher.update(34000, false, stopping);
    ASSERT_TRUE(stuck);
    EXPECT_EQ(anr::parseSummary(*stuck)->callbackMs, 4000);
    EXPECT_EQ(anr::parseSummary(*stuck)->frameAgeMs, -1);
    // back on screen: the time away is not the age of the last frame
    const auto back = publisher.update(3600000, true, playing(10));
    ASSERT_TRUE(back);
    EXPECT_EQ(anr::parseSummary(*back)->frameAgeMs, 0);
}

TEST(AnrReport, StoresTheRecordAndItsTrace) {
    TempDir dir;
    anr::ExitRecord record = anrRecord();
    anr::StateSummary state;
    state.version = "1.4";
    state.build = "0123456789ab";
    state.uptimeS = 60;
    state.frame = 3000;
    state.frameAgeMs = 4000;
    state.callback = "onStart";
    state.callbackMs = 4100;
    state.scene = "forest-2";
    record.state = anr::formatSummary(state);
    ASSERT_EQ(collect(dir, {record}), 1u);

    const std::string id = "20261230T100000Z-4242-anr";
    ASSERT_EQ(folders(dir), std::vector<std::string>{id});
    EXPECT_EQ(dir.read("reports/" + id + "/anr-trace.txt"), TRACE);
    EXPECT_EQ(dir.read("reports/" + id + "/anr.txt"),
              "JasperEngine ANR report v1\nproduct: Test Game\nversion: 1.4\nbuild_id: 0123456789abcdef0123\nplatform: android-arm64\n"
              "time: 2026-12-30T10:00:00Z\nprocess: com.example.game\npid: 4242\nexit_reason: ANR\nimportance: foreground (100)\n"
              "description: user request after error: Input dispatching timed out\n"
              "trace: anr-trace.txt (" + std::to_string(TRACE.size()) + " bytes)\n"
              "uptime_s: 60\nframe: 3000\nlast_frame_age_ms: 4000\ncallback: onStart\ncallback_ms: 4100\nscene: forest-2\n");

    const std::optional<crash::ReportInfo> report = crash::readReport(dir.path() / "reports" / id);
    ASSERT_TRUE(report);
    EXPECT_EQ(report->kind, "anr");
    EXPECT_EQ(report->reason, "ANR in onStart: user request after error: Input dispatching timed out");
    EXPECT_EQ(report->time, "2026-12-30T10:00:00Z");
    EXPECT_EQ(report->version, "1.4");
    EXPECT_EQ(report->files.size(), 2u);
}

TEST(AnrReport, WithoutATraceOrASummaryStoresTheRest) {
    TempDir dir;
    ASSERT_EQ(collect(dir, {anrRecord()}, std::nullopt), 1u);
    const std::string id = folders(dir).at(0);
    EXPECT_FALSE(dir.exists("reports/" + id + "/anr-trace.txt"));
    const std::string text = dir.read("reports/" + id + "/anr.txt");
    EXPECT_NE(text.find("\ntrace: none\n"), std::string::npos) << text;
    EXPECT_NE(text.find("\nversion: unknown\nbuild_id: none\n"), std::string::npos) << text;
    EXPECT_EQ(text.find("scene:"), std::string::npos) << text;
    EXPECT_EQ(crash::readReport(dir.path() / "reports" / id)->reason, "ANR: user request after error: Input dispatching timed out");
}

TEST(AnrReport, IsStoredOnce) {
    TempDir dir;
    const std::vector<anr::ExitRecord> records = {anrRecord()};
    EXPECT_EQ(collect(dir, records), 1u);
    EXPECT_EQ(collect(dir, records), 0u) << "the second start reads the same record";
    EXPECT_EQ(folders(dir).size(), 1u);
    // the system keeps the record long after the folder was handled and removed
    fs::remove_all(dir.path() / "reports" / folders(dir).at(0));
    EXPECT_EQ(collect(dir, records), 0u);
    EXPECT_TRUE(folders(dir).empty());
    // a new one is stored
    EXPECT_EQ(collect(dir, {anrRecord(EXIT_MS + 60000, 4300), anrRecord()}), 1u);
}

TEST(AnrReport, AStartThatEndedBeforeRememberingStoresItOnceToo) {
    TempDir dir;
    {
        anr::Collector killed(dir.path(), identity());
        ASSERT_TRUE(killed.wants(anrRecord()));
        ASSERT_TRUE(killed.store(anrRecord(), TRACE));
        // (no finish: exit-records.txt was not written)
    }
    dir.write("reports/" + folders(dir).at(0) + "/handled", "");
    EXPECT_EQ(collect(dir, {anrRecord()}), 0u);
    EXPECT_TRUE(dir.exists("reports/" + folders(dir).at(0) + "/handled"));
}

TEST(AnrReport, AHalfStoredReportIsMadeWholeOrRemoved) {
    TempDir dir;
    const std::string id = "20261230T100000Z-4242-anr";
    dir.write("reports/" + id + "/anr-trace.txt", "half");
    // the system forgot this one's record
    dir.write("reports/20261229T100000Z-9-anr/anr-trace.txt", "half");
    EXPECT_EQ(collect(dir, {anrRecord()}), 1u);
    EXPECT_EQ(folders(dir), std::vector<std::string>{id});
    EXPECT_EQ(dir.read("reports/" + id + "/anr-trace.txt"), TRACE);
    EXPECT_TRUE(dir.exists("reports/" + id + "/anr.txt"));

    TempDir none;
    none.write("reports/" + id + "/anr-trace.txt", "half");
    EXPECT_EQ(collect(none, {}), 0u);
    EXPECT_TRUE(folders(none).empty()) << "a trace nobody can list does not stay on the device";
}

TEST(AnrReport, KeepsOtherExitsOut) {
    TempDir dir;
    anr::ExitRecord killed = anrRecord(EXIT_MS, 1);
    killed.reason = 10;
    EXPECT_EQ(collect(dir, {killed}, std::nullopt), 0u) << "the user closed it: no ANR";
    // the same exit with a trace: the game recovered from an ANR and ended later
    anr::ExitRecord recovered = anrRecord(EXIT_MS, 2);
    recovered.reason = 10;
    EXPECT_EQ(collect(dir, {recovered}), 1u);
    EXPECT_NE(dir.read("reports/" + folders(dir).at(0) + "/anr.txt").find("exit_reason: USER_REQUESTED\n"), std::string::npos);
    // its own description says nothing of the ANR: the trace's first lines and the summary do
    anr::ExitRecord stopped = anrRecord(EXIT_MS + 1000, 4);
    stopped.reason = 10;
    stopped.description = "stop com.example.game due to from pid 9";
    anr::StateSummary state;
    state.pastCallback = "onStart";
    state.pastCallbackMs = 36000;
    stopped.state = anr::formatSummary(state);
    EXPECT_EQ(collect(dir, {stopped}, "Subject: Input dispatching timed out (Waited 5001ms)\nRssKb: 1\n\n" + TRACE), 1u);
    const std::string id = folders(dir).back();
    const std::string text = dir.read("reports/" + id + "/anr.txt");
    EXPECT_NE(text.find("\nanr: Input dispatching timed out (Waited 5001ms)\n"), std::string::npos) << text;
    EXPECT_NE(text.find("\ncallback: onStart\ncallback_ms: 36000\ncallback_ended: true\n"), std::string::npos) << text;
    EXPECT_EQ(crash::readReport(dir.path() / "reports" / id)->reason, "ANR in onStart: Input dispatching timed out (Waited 5001ms)");
    // a native crash's "trace" is a tombstone
    anr::ExitRecord crashed = anrRecord(EXIT_MS, 3);
    crashed.reason = anr::kReasonCrashNative;
    EXPECT_FALSE(anr::Collector(dir.path(), identity()).wants(crashed));
}

TEST(AnrReport, BoundsNumberAndSize) {
    TempDir dir;
    std::vector<anr::ExitRecord> records;
    for (int i = 0; i < 16; i++) records.push_back(anrRecord(EXIT_MS - i * 60000, 5000 + i));
    EXPECT_EQ(collect(dir, records), anr::kMaxReports) << "a first start after an update: the newest";
    EXPECT_EQ(folders(dir), (std::vector<std::string>{"20261230T095800Z-5002-anr", "20261230T095900Z-5001-anr", "20261230T100000Z-5000-anr"}));
    EXPECT_EQ(collect(dir, records), 0u) << "the older ones do not come in at the next start";
    EXPECT_EQ(collect(dir, {anrRecord(EXIT_MS + 60000, 6000)}), 1u);
    EXPECT_EQ(folders(dir).size(), anr::kMaxReports);
    EXPECT_EQ(folders(dir).back(), "20261230T100100Z-6000-anr");

    // the trace is cut at a line's end, and anr.txt says so
    TempDir big;
    std::string trace;
    while (trace.size() <= anr::kMaxTraceBytes) trace += "  at com.example.game.Something.method(Something.java:12)\n";
    ASSERT_EQ(collect(big, {anrRecord()}, trace.substr(0, anr::kMaxTraceBytes + 1)), 1u);
    const std::string kept = big.read("reports/" + folders(big).at(0) + "/anr-trace.txt");
    EXPECT_LE(kept.size(), anr::kMaxTraceBytes);
    EXPECT_GT(kept.size(), anr::kMaxTraceBytes - 100);
    EXPECT_EQ(kept.back(), '\n');
    EXPECT_NE(big.read("reports/" + folders(big).at(0) + "/anr.txt").find("cut"), std::string::npos);

    // exit-records.txt stays small, the newest records in it
    TempDir many;
    for (int i = 0; i < 100; i++) collect(many, {anrRecord(EXIT_MS + i * 1000, 7000)}, std::nullopt);
    const std::string seen = many.read("exit-records.txt");
    EXPECT_EQ(static_cast<size_t>(std::count(seen.begin(), seen.end(), '\n')), anr::kMaxSeenRecords);
    EXPECT_NE(seen.find(std::to_string(EXIT_MS + 99000) + "-7000\n"), std::string::npos);
}

TEST(AnrReport, NeverPushesACrashReportOut) {
    TempDir dir;
    for (int day = 1; day <= 5; day++) dir.write("reports/2026010" + std::to_string(day) + "T120000Z-10/crash.txt", "x");
    ASSERT_EQ(collect(dir, {anrRecord()}), 1u);
    crash::pruneReports(dir.path() / "reports", 5, 50ull << 20, 0);
    EXPECT_EQ(folders(dir).size(), 6u);
}

TEST(AnrReport, LeavesOutWhatNamesAnInstallOrAPlayer) {
    EXPECT_EQ(anr::redactTrace("  native: #00 pc 0001 /data/app/~~AbC-_9xYzAbCdEfGhIjKlg==/com.example.game-AAAAAAAAAAAAAAAAAAAAAA==/lib/arm64/libgame.so\n"),
              "  native: #00 pc 0001 /data/app/com.example.game/lib/arm64/libgame.so\n");
    EXPECT_EQ(anr::redactTrace("/mnt/expand/57f8f4bc-abf4-655f-bf67-946fc0f9f25b/app/x"), "/mnt/expand/app/x");
    // what looks a little like it stays
    for (const char* text : {"", "-", "/~~", "/~~abc", "a-b == c", "/data/app/com.example.game-1/base.apk", "~~~~^~~~", "/mnt/expand/"}) {
        EXPECT_EQ(anr::redactTrace(text), text);
    }
    EXPECT_EQ(anr::redactDescription("Broadcast of Intent { act=android.intent.action.VIEW dat=https://example.com/join?token=secret flg=0x10 }\nx"),
              "Broadcast of Intent { act=android.intent.action.VIEW dat=<removed> flg=0x10 } x");
    EXPECT_EQ(anr::redactTrace("Subject: Broadcast of Intent { dat=game://join?token=secret }\n\n\"main\" prio=5"),
              "Subject: Broadcast of Intent { dat=<removed> }\n\n\"main\" prio=5");
    EXPECT_LE(anr::redactDescription(std::string(5000, 'x')).size(), anr::kMaxDescriptionBytes);
}

TEST(AnrCollect, TellsAWaitingGameOnce) {
    int calls = 0;
    anr::beginCollecting();
    EXPECT_TRUE(anr::collecting());
    anr::whenCollected([&calls]() { calls++; });
    anr::collected();
    EXPECT_FALSE(anr::collecting());
    EXPECT_EQ(calls, 1);
    anr::collected();
    EXPECT_EQ(calls, 1);
}

TEST(AnrCollect, ReadsTheSceneFromAnyThread) {
    const std::string before = diag::watchdog::context(diag::ContextSlot::Scene);
    diag::watchdog::setContext(diag::ContextSlot::Scene, "forest-2");
    EXPECT_EQ(diag::watchdog::context(diag::ContextSlot::Scene), "forest-2");
    diag::watchdog::setContext(diag::ContextSlot::Scene, before);
}

} // namespace AnrReportTest_cpp
