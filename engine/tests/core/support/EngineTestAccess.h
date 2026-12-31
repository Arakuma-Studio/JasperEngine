// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Engine.h"

#include "sokol_time.h"

#include <cstdint>
#include <utility>

namespace jasperengine {
    // TEST-ONLY seam (Engine.h befriends it): the run loop's frame state without a frame. One
    // definition for the whole test binary (unity builds and the ODR)
    struct EngineTestAccess {
        // the frame counter, advanced as the run loop does each frame
        static void nextFrame(){ Engine::frameIndex++; }
        // the frame counter Engine::systemDraw advances after the latch
        static void countGameFrame(){ Engine::gameFrames++; Engine::totalGameFrames++; Engine::gameFrameCounted = true; }
        // a frame's start, before its count (the input latch's callbacks run here)
        static void beginFrame(){ Engine::gameFrameCounted = false; }
        // the last frame started `seconds` earlier (not before the clock's start: 1 tick at least)
        static void rewindFrameClock(double seconds){
            const uint64_t ticks = (uint64_t)(seconds / stm_sec(1));
            Engine::lastTime = Engine::lastTime > ticks ? Engine::lastTime - ticks : 1;
        }
        // the delta of the current frame, which a script's move outside the fixed step takes; returns the last one
        static double setDeltatime(double seconds){ return std::exchange(Engine::deltatime, seconds); }
    };
}
