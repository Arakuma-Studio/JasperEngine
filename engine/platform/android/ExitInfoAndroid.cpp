// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The native side of JasperExitInfo.java: Android's process exit records as ANR reports. The rules
// are core/diag/AnrReport.cpp; here is only what crosses JNI. Every function but beginNative (the UI
// thread, before the reporter starts) runs on the reporter's thread.

#include "Log.h"
#include "diag/AnrReport.h"
#include "diag/CrashHandler.h"
#include "diag/HangWatchdog.h"
#include "thread/MainThreadQueue.h"

#include <jni.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>

using namespace jasperengine;

namespace {

    // a start that draws nothing for this long reads its records anyway
    constexpr int64_t EXIT_RECORDS_LATEST_MS = 10000;

    std::chrono::steady_clock::time_point reporterStart;
    diag::anr::SummaryPublisher summaryPublisher;
    std::unique_ptr<diag::anr::Collector> exitCollector;

    int64_t sinceReporterStartMs() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - reporterStart).count();
    }

    std::string bytesOf(JNIEnv* env, jbyteArray array) {
        if (!array) return {};
        std::string out(static_cast<size_t>(env->GetArrayLength(array)), '\0');
        env->GetByteArrayRegion(array, 0, static_cast<jsize>(out.size()), reinterpret_cast<jbyte*>(out.data()));
        return out;
    }

}

extern "C" JNIEXPORT void JNICALL
Java_com_jaspergameengine_jasperengine_JasperExitInfo_beginNative(JNIEnv*, jclass) {
    reporterStart = std::chrono::steady_clock::now();
    diag::anr::beginCollecting();
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_jaspergameengine_jasperengine_JasperExitInfo_summaryNative(JNIEnv* env, jclass, jbyteArray version, jboolean onScreen,
                                                                     jbyteArray callback, jlong callbackMs) {
    diag::anr::StateSummary state;
    state.version = bytesOf(env, version);
    // install() writes it before the handler counts as installed
    if (diag::crash::isInstalled()) state.build = diag::crash::buildId();
    const int64_t now = sinceReporterStartMs();
    state.uptimeS = static_cast<uint64_t>(now / 1000);
    state.frame = diag::watchdog::frame();
    state.callback = bytesOf(env, callback);
    state.callbackMs = callbackMs;
    state.scene = diag::watchdog::context(diag::ContextSlot::Scene);
    const std::optional<std::string> summary = summaryPublisher.update(now, onScreen == JNI_TRUE, std::move(state));
    if (!summary) return nullptr;
    jbyteArray out = env->NewByteArray(static_cast<jsize>(summary->size()));
    if (out) env->SetByteArrayRegion(out, 0, static_cast<jsize>(summary->size()), reinterpret_cast<const jbyte*>(summary->data()));
    return out;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_jaspergameengine_jasperengine_JasperExitInfo_readyNative(JNIEnv*, jclass) {
    // the second frame begun: the first one was drawn
    const bool drawn = diag::watchdog::frame() > 1;
    if (diag::crash::isInstalled()) {
        if (!drawn && sinceReporterStartMs() < EXIT_RECORDS_LATEST_MS) return 0;
        exitCollector = std::make_unique<diag::anr::Collector>(
            diag::crash::reportsDirectory().parent_path(),
            diag::anr::Identity{diag::crash::product(), diag::crash::platformName(), diag::crash::buildId()});
        return 1;
    }
    if (!drawn) return 0;
    MainThreadQueue::post([]() { diag::anr::collected(); });
    return -1;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_jaspergameengine_jasperengine_JasperExitInfo_wantsNative(JNIEnv*, jclass, jlong timestamp, jint pid, jint reason) {
    diag::anr::ExitRecord record;
    record.timestampMs = timestamp;
    record.pid = pid;
    record.reason = reason;
    return exitCollector->wants(record) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_jaspergameengine_jasperengine_JasperExitInfo_storeNative(JNIEnv* env, jclass, jlong timestamp, jint pid, jint reason,
                                                                   jint importance, jbyteArray process, jbyteArray description,
                                                                   jbyteArray state, jbyteArray trace) {
    diag::anr::ExitRecord record;
    record.timestampMs = timestamp;
    record.pid = pid;
    record.reason = reason;
    record.importance = importance;
    record.process = bytesOf(env, process);
    record.description = bytesOf(env, description);
    record.state = bytesOf(env, state);
    std::optional<std::string> text;
    if (trace) text = bytesOf(env, trace);
    if (exitCollector->store(record, text)) {
        Log::warn("The game did not respond (ANR) in an earlier session: report %s saved (%s)",
                  diag::anr::folderName(record.timestampMs, record.pid).c_str(), text ? "with the system's trace" : "the system has no trace");
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_jaspergameengine_jasperengine_JasperExitInfo_finishNative(JNIEnv*, jclass) {
    exitCollector->finish();
    exitCollector.reset();
    MainThreadQueue::post([]() { diag::anr::collected(); });
}
