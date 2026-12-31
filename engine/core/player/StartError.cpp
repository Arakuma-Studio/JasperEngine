// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "StartError.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <vector>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

using namespace jasperengine;

namespace {
    // a damaged copy can miss every file: the box names the first ones
    constexpr size_t SHOWN_REASONS = 5;

    struct StartErrorState {
        std::vector<std::string> reasons;
        std::string advice;
        bool watched = false;
        bool started = false;
    };

    StartErrorState& startErrorState() {
        static StartErrorState state;
        return state;
    }
}

void player::StartError::add(const std::string& reason) {
    std::fprintf(stderr, "%s\n", reason.c_str());
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_ERROR, "JasperEngine", "%s", reason.c_str());
#endif
    StartErrorState& state = startErrorState();
    if (!state.started) state.reasons.push_back(reason);
}

void player::StartError::addf(const char* format, ...) {
    char text[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    add(text);
}

void player::StartError::setAdvice(const std::string& advice) {
    if (startErrorState().advice.empty()) startErrorState().advice = advice;
}

void player::StartError::started() {
    startErrorState() = StartErrorState();
    startErrorState().started = true;
}

bool player::StartError::isWatched(const LaunchOptions& options) {
    return !options.headless && options.quitAfter == 0 && !options.verifyContent && !options.runTests && options.screenshot.empty() &&
           options.screenshotsAt.empty() && options.inputScript.empty() && options.commands.empty() && options.perfSummary.empty() &&
           options.remoteConsoleToken.empty();
}

void player::StartError::setWatched(bool watched) {
    startErrorState().watched = watched;
}

std::string player::StartError::message() {
    const StartErrorState& state = startErrorState();
    if (!state.watched || state.reasons.empty()) return "";
    std::string text = "The game could not start.";
    if (!state.advice.empty()) text += " " + state.advice;
    text += "\n";
    for (size_t i = 0; i < std::min(state.reasons.size(), SHOWN_REASONS); i++) {
        const std::string& reason = state.reasons[i];
        text += "\n" + (reason.rfind("Error: ", 0) == 0 ? reason.substr(7) : reason);
    }
    if (state.reasons.size() > SHOWN_REASONS) text += "\n(" + std::to_string(state.reasons.size() - SHOWN_REASONS) + " more)";
    return text;
}

void player::StartError::reset() {
    startErrorState() = StartErrorState();
}
