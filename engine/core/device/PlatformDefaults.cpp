// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "PlatformDefaults.h"

#include <atomic>
#include <cstring>
#include <initializer_list>

using namespace jasperengine;

namespace {
    // a job may ask while the editor opens a project
    std::atomic<PlatformDefaultsMode> platformDefaultsMode{PlatformDefaultsMode::PER_PLATFORM};
}

void PlatformDefaults::setMode(PlatformDefaultsMode mode){
    platformDefaultsMode.store(mode, std::memory_order_relaxed);
}

PlatformDefaultsMode PlatformDefaults::getMode(){
    return platformDefaultsMode.load(std::memory_order_relaxed);
}

const char* PlatformDefaults::getName(PlatformDefaultsMode mode){
    return mode == PlatformDefaultsMode::EQUAL ? "equal" : "per_platform";
}

bool PlatformDefaults::fromName(const char* name, PlatformDefaultsMode& mode){
    for (PlatformDefaultsMode candidate : {PlatformDefaultsMode::PER_PLATFORM, PlatformDefaultsMode::EQUAL}){
        if (name && std::strcmp(name, getName(candidate)) == 0){
            mode = candidate;
            return true;
        }
    }
    return false;
}
