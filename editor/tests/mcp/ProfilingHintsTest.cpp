// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// get_frame_times' hint (docs/specs/release-performance-and-gpu-quirks.md R34, AC10): when the
// frame thread's CPU (its thread clock) is under 60 % of the frame's CPU time, the frame waits more
// than it computes, and the agent is told where to look; nothing otherwise, nothing on the web.

#include <gtest/gtest.h>

#include "mcp/tools/ProfilingHints.h"

namespace ProfilingHintsTest_cpp {

using namespace jasperengine::editor::mcp;

TEST(ProfilingHints, WaitingWhenThreadCpuIsUnder60Percent){
    EXPECT_EQ(frameTimesHint(30.0, 10.0),
              "The frame thread waits more than it computes (driver, locks, I/O): see get_gpu_passes and the Timeline's Wait band.");
    EXPECT_EQ(frameTimesHint(30.0, 25.0), "");
    EXPECT_EQ(frameTimesHint(30.0, 18.0), "") << "60 % exactly computes enough";
    // the web has no thread clock
    EXPECT_EQ(frameTimesHint(30.0, -1.0), "");
}

// docs/specs/profiler-attribution.md AC5: the top allocating Lua callback, or recapture with deep_lua
TEST(ProfilingHints, GcAllocNamesTheLuaCallback){
    EXPECT_EQ(gcAllocHint(0, "", 0, 0), "");
    const std::string named = gcAllocHint(64 * 1024, "Lua main.lua:12", 48 * 1024, 1200);
    EXPECT_EQ(named.rfind("main.lua:12 allocated 48.0 KB in 1200 allocations", 0), 0u) << named;
    EXPECT_NE(named.find("reuse"), std::string::npos);
    const std::string recapture = gcAllocHint(2048, "", 0, 0);
    EXPECT_NE(recapture.find("deep_lua: true"), std::string::npos) << recapture;
}

// AC8: the costly GameObject and the tools that reduce it
TEST(ProfilingHints, RenderCostNamesModelTools){
    const std::string withModel = renderCostHint("Tree", 7, 4, 8, 120000, "models/tree.glb");
    EXPECT_NE(withModel.find("inspect_models {paths: [\"models/tree.glb\"]}"), std::string::npos) << withModel;
    EXPECT_NE(withModel.find("set_model_import_settings"), std::string::npos);
    EXPECT_NE(withModel.find("Cast Shadows"), std::string::npos) << "more shadow draws than draws";
    const std::string without = renderCostHint("Wall", 3, 2, 0, 12, "");
    EXPECT_NE(without.find("inspect_models"), std::string::npos);
    EXPECT_EQ(without.find("Cast Shadows"), std::string::npos);
}

// AC13: a late load and its two fixes
TEST(ProfilingHints, LateLoadPointsToPreload){
    const std::string hint = lateLoadHint("textures/boss.png", 812, 14.24, 14.24, 3);
    EXPECT_EQ(hint.rfind("textures/boss.png loaded during gameplay in frame 812 (14.2 ms, 14.2 ms on the main thread, read 3 times)", 0), 0u)
        << hint;
    EXPECT_NE(hint.find("reference it from the scene"), std::string::npos);
    EXPECT_NE(hint.find("SceneManager.preloadScene"), std::string::npos);
    EXPECT_NE(hint.find("AudioSystem.preload"), std::string::npos);
}

// AC14: the longest phase, and the asset that held the main thread
TEST(ProfilingHints, LoadTimingNamesThePhase){
    const std::string hint = loadTimingHint("Load Assets", 820.0, "models/city.glb", 120.0);
    EXPECT_EQ(hint.rfind("Load Assets took the longest (820.0 ms). models/city.glb held the main thread 120.0 ms", 0), 0u) << hint;
    EXPECT_NE(loadTimingHint("Start Scripts", 300.0, "", 0.0).find("scripts' init"), std::string::npos);
}

}  // namespace ProfilingHintsTest_cpp
