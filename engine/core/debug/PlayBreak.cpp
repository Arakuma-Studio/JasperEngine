// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "debug/PlayBreak.h"

#include <atomic>

using namespace jasperengine;

namespace {
    std::atomic<bool> playBreakEnabled{false};
    // main thread
    bool playBreakPending = false;
    std::string playBreakReason;
}

void PlayBreak::setEnabled(bool enabled) {
    playBreakEnabled.store(enabled, std::memory_order_relaxed);
    if (!enabled) {
        playBreakPending = false;
        playBreakReason.clear();
    }
}

bool PlayBreak::isEnabled() {
    return playBreakEnabled.load(std::memory_order_relaxed);
}

bool PlayBreak::request(const std::string& reason) {
    if (!isEnabled()) return false;
    if (!playBreakPending) {
        playBreakPending = true;
        playBreakReason = reason;
    }
    return true;
}

bool PlayBreak::take(std::string* reason) {
    if (!playBreakPending) return false;
    playBreakPending = false;
    if (reason) *reason = playBreakReason;
    playBreakReason.clear();
    return true;
}
