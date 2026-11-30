// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The frame's draw counters (Engine::FrameStats): a draw of more than one instance counts as an
// instanced draw whoever made it instanced, a VAT crowd or an instanced mesh as much as GPU
// Instancing's batches (#105: the Game view's Stats said "Instanced: 0" for 500 VAT instances).

#include "Engine.h"

#include <gtest/gtest.h>

namespace FrameStatsTest_cpp {

using namespace jasperengine;

TEST(FrameStats, InstancedDrawsCountEveryDrawOfSeveralInstances) {
    Engine::beginFrameStats();   // a frame of its own, whatever the earlier tests drew
    Engine::addDrawStats(500, 500 * 12, 500 * 36);   // the crowd: one draw
    Engine::addDrawStats(1, 12, 36);
    Engine::addDrawStats(0, 12, 36);                 // a non-instanced draw
    Engine::addDrawStats(3, 3 * 12, 3 * 36);
    Engine::beginFrameStats();
    const Engine::FrameStats& stats = Engine::getFrameStats();
    EXPECT_EQ(stats.drawCalls, 4u);
    EXPECT_EQ(stats.instancedDraws, 2u);
    EXPECT_EQ(stats.instancedInstances, 503u);
    Engine::beginFrameStats();
}

}  // namespace FrameStatsTest_cpp
