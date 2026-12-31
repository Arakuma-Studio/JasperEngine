// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The text of the Game view's Stats box, from what the frame counted: one line per subject, most of
// them only when there is something to tell, so a list with no fixed length.

#include "Engine.h"
#include "htmlui/HtmlUIRenderStats.h"
#include "profiler/PerfSampler.h"
#include "render/DrawBatcher.h"
#include "render/RenderStats.h"
#include "subsystem/CullingSystem.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {

    struct GameStatsInput {
        float fps = 0.0f;
        bool paused = false;
        Engine::FrameStats frame;
        RenderStats render;
        // vertices, detail levels and mesh memory (appendMeshStatsLines)
        std::vector<std::string> meshLines;
        int width = 0;
        int height = 0;
        // the scene's MSAA: asked for and drawn with (1: none)
        int msaaRequested = 1;
        int msaaUsed = 1;
        int targetFps = -1;
        int vSyncCount = 0;
        // < 0: not measured
        float cpuMs = -1.0f;
        float gpuMs = -1.0f;
        double mainThreadCpuMs = -1.0;
        std::optional<PerfSummary> sampling;
        // the simulated device and how it is turned, the tier line
        std::string device;
        std::string deviceTier;
        double safeArea[4] = {};    // x, y, width, height in canvas units
        std::optional<BatchStats> batching;
        std::optional<CullingSystem::Stats> culling;
        std::optional<HtmlUIRenderStats> htmlUi;
        uint64_t physicsQueries = 0;
        uint64_t physicsQueryHits = 0;
        // seconds of hit stop left, < 0: none
        float hitStop = -1.0f;
    };

    // the first GAME_STATS_SUMMARY lines (the title, the frame rate, its times, the draws) say the most:
    // what a view too small for all of them shows
    constexpr size_t GAME_STATS_SUMMARY = 4;
    std::vector<std::string> gameStatsLines(const GameStatsInput& in);

}
