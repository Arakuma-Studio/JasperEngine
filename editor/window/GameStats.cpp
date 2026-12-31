// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/GameStats.h"

#include "imgui.h"

#include <cstdarg>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    void addStatsLine(std::vector<std::string>& lines, const char* format, ...) IM_FMTARGS(2);

    void addStatsLine(std::vector<std::string>& lines, const char* format, ...) {
        char line[256];
        va_list args;
        va_start(args, format);
        std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        lines.push_back(line);
    }

}

std::vector<std::string> editor::gameStatsLines(const GameStatsInput& in) {
    std::vector<std::string> lines;
    addStatsLine(lines, "Statistics");
    addStatsLine(lines, "Graphics: %.1f FPS (%.1f ms)%s", in.fps, in.fps > 0.0f ? 1000.0f / in.fps : 0.0f, in.paused ? "  (paused)" : "");
    // the frame's CPU time, and its GPU time while something times the passes (the Profiler)
    if (in.cpuMs >= 0.0f && in.gpuMs >= 0.0f) addStatsLine(lines, "CPU %.2f ms  GPU %.2f ms", in.cpuMs, in.gpuMs);
    else if (in.cpuMs >= 0.0f) addStatsLine(lines, "CPU %.2f ms", in.cpuMs);
    addStatsLine(lines, "Draw calls: %u   SetPass calls: %u   Tris: %llu", in.frame.drawCalls, in.frame.setPassCalls,
                 (unsigned long long)in.frame.triangles);
    lines.insert(lines.end(), in.meshLines.begin(), in.meshLines.end());
    std::string msaa;
    if (in.msaaRequested > 1) {
        msaa = "  MSAA: " + (in.msaaUsed > 1 ? std::to_string(in.msaaUsed) + "x" : std::string("none"));
        if (in.msaaUsed < in.msaaRequested) msaa += " (" + std::to_string(in.msaaRequested) + "x asked for)";
    }
    addStatsLine(lines, "Screen: %dx%d%s", in.width, in.height, msaa.c_str());
    // Engine.targetFrameRate / vSyncCount of the playing game (-1: the platform's rate)
    if (in.targetFps > 0) addStatsLine(lines, "Target: %d fps  VSync: %d", in.targetFps, in.vSyncCount);
    else addStatsLine(lines, "Target: default  VSync: %d", in.vSyncCount);
    // the main view's and the shadow maps' share (S55 R7), and what GPU Instancing and the visible
    // lists saved (Unity's "Saved by batching")
    addStatsLine(lines, "Main: %u draws, %llu tris  Shadows: %u draws, %llu tris", in.render.mainDraws, (unsigned long long)in.render.mainTriangles,
                 in.render.shadowDraws, (unsigned long long)in.render.shadowTriangles);
    // every draw of several instances (instanced meshes, VAT crowds, the batches); saved: by the batches
    addStatsLine(lines, "Instanced: %u draws, %u instances (saved %u)  Visible: %u  Culled: %u", in.frame.instancedDraws, in.frame.instancedInstances,
                 in.render.batchedInstances > in.render.instancedDraws ? in.render.batchedInstances - in.render.instancedDraws : 0u, in.render.visible,
                 in.render.culled);
    // the main thread's own CPU per frame over the last full second (its thread clock: without
    // the waits CPU above includes), and the Performance sampler's window while it samples
    if (in.mainThreadCpuMs >= 0.0) addStatsLine(lines, "Main Thread CPU: %.2f ms", in.mainThreadCpuMs);
    else addStatsLine(lines, "Main Thread CPU: measuring...");
    if (in.sampling)
        addStatsLine(lines, "Sampling: %.0f s \xC2\xB7 p50 %.0f fps \xC2\xB7 p10 %.0f fps", in.sampling->seconds, in.sampling->fpsP50, in.sampling->fpsP10);
    if (!in.device.empty()) addStatsLine(lines, "Device: %s", in.device.c_str());
    // the Device Tier in effect and the thermal response (S56)
    if (!in.deviceTier.empty()) addStatsLine(lines, "Device tier: %s", in.deviceTier.c_str());
    addStatsLine(lines, "Safe area: %g,%g %gx%g", in.safeArea[0], in.safeArea[1], in.safeArea[2], in.safeArea[3]);
    // Dynamic Batching (Unity's Stats: Batches, Saved by batching) of the scene's last frame in the
    // view the game draws
    if (in.batching) addStatsLine(lines, "Batches: %u   Saved by batching: %u", in.batching->batches, in.batching->savedByBatching());
    // Culling Groups and Simulation Culling, when the scene has any
    if (in.culling && in.culling->groups > 0)
        addStatsLine(lines, "Culling groups: %u (%u spheres, %u visible)", in.culling->groups, in.culling->spheres, in.culling->visible);
    if (in.culling && in.culling->components > 0)
        addStatsLine(lines, "Simulation: %u full, %u reduced, %u culled (%u ground)  Script updates skipped: %u", in.culling->full, in.culling->reduced,
                     in.culling->culled, in.culling->groundNotLoaded, in.culling->scriptUpdatesSkipped);
    // the scene's HTML UI documents (their offscreen passes are not in the counters above)
    if (in.htmlUi) {
        const HtmlUIRenderStats& ui = *in.htmlUi;
        addStatsLine(lines, "HTML UI: %u passes, %u draws (%u merged), %u instances", ui.passes, ui.drawCalls, ui.runsMerged, ui.instancesDrawn);
        addStatsLine(lines, "HTML UI: %u stencil draws, glyph atlas %.1f MiB", ui.stencilDraws, (double)ui.atlasBytes / (1024.0 * 1024.0));
        // S92: frames kept unchanged (no pass), the layer result cache and the composite's area
        addStatsLine(lines, "HTML UI: %s, %ux MSAA, cache %u hits %.1f MiB, composite %.2f MP", ui.framesKept ? "kept" : "drawn", ui.samples,
                     ui.layerCacheHits, (double)ui.layerCacheBytes / (1024.0 * 1024.0), (double)ui.compositePixels / 1.0e6);
    }
    // the spatial queries and raycasts of the last frame, when any ran
    if (in.physicsQueries > 0)
        addStatsLine(lines, "Physics queries: %llu (%llu hits)", (unsigned long long)in.physicsQueries, (unsigned long long)in.physicsQueryHits);
    // S48: the game frozen by a hit-stop, and for how long still
    if (in.hitStop >= 0.0f) addStatsLine(lines, "HIT STOP %.2f s", in.hitStop);
    return lines;
}
