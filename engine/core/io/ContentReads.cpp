// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ContentReads.h"

#include <array>
#include <atomic>

using namespace jasperengine;

namespace {

    std::array<std::atomic<ContentReads::Observer>, 2> contentReadsObservers{};

}

void ContentReads::setObserver(Observer observer, Slot slot) {
    contentReadsObservers[static_cast<size_t>(slot)].store(observer, std::memory_order_release);
}

void ContentReads::opened(const char* path) {
    for (const std::atomic<Observer>& slot : contentReadsObservers)
        if (const Observer observer = slot.load(std::memory_order_acquire)) observer(path);
}
