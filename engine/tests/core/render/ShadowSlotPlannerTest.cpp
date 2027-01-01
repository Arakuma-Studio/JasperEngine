// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The shadow slot planner (spec S10 R15, AC16): packing per-light resolutions without overlap,
// slots by importance, sticky slots with the challenge margin and cooldown, and the memory
// budget (static layers dropped first, then resolutions halved).

#include "render/shadow/ShadowSlotPlanner.h"
#include "render/shadow/ShadowTiers.h"
#include "../support/AllocationCounter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace ShadowSlotPlannerTest_cpp {

using namespace jasperengine;

namespace {

    ShadowLightRequest shadowSlotPlannerLight(uint32_t id, ShadowLightKind kind, float importance, unsigned int resolution, bool wantsStatic = false){
        ShadowLightRequest r;
        r.id = id;
        r.kind = kind;
        r.importance = importance;
        r.resolution = resolution;
        r.slots = (kind == ShadowLightKind::DIRECTIONAL) ? 4u : (kind == ShadowLightKind::POINT ? 6u : 1u);
        r.wantsStatic = wantsStatic;
        return r;
    }

    bool overlap(const ShadowRect& a, const ShadowRect& b){
        return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
    }

    void expectPacked(const ShadowAtlasLayout& layout){
        for (size_t i = 0; i < layout.rects.size(); i++){
            const ShadowRect& a = layout.rects[i];
            if (a.empty())
                continue;
            EXPECT_GE(a.x, 0);
            EXPECT_GE(a.y, 0);
            EXPECT_LE(a.x + a.width, (int)layout.width);
            EXPECT_LE(a.y + a.height, (int)layout.height);
            for (size_t j = i + 1; j < layout.rects.size(); j++){
                if (!layout.rects[j].empty()){
                    EXPECT_FALSE(overlap(a, layout.rects[j])) << i << " and " << j;
                }
            }
        }
    }

}

TEST(ShadowSlotPlanner, PacksMixedResolutionsTightly){
    // 2 x 1024 + 4 x 512: three 1024 squares of area, 2048 x 1536 without waste
    ShadowAtlasLayout layout;
    ASSERT_TRUE(ShadowSlotPlanner::pack({1024, 1024, 512, 512, 512, 512, 0, 0, 0}, 16384, layout));
    expectPacked(layout);
    EXPECT_EQ((uint64_t)layout.width * layout.height, 3ull * 1024 * 1024);
    EXPECT_TRUE(layout.rects[6].empty());

    // one size alone
    ASSERT_TRUE(ShadowSlotPlanner::pack({0, 2048}, 16384, layout));
    EXPECT_EQ(layout.width, 2048u);
    EXPECT_EQ(layout.height, 2048u);
    EXPECT_EQ(layout.rects[1], (ShadowRect{0, 0, 2048, 2048}));

    // too large for the device
    EXPECT_FALSE(ShadowSlotPlanner::pack({8192}, 4096, layout));

    // many small ones stay within the area of their sum plus a row
    std::vector<unsigned int> sizes(24, 256);
    ASSERT_TRUE(ShadowSlotPlanner::pack(sizes, 16384, layout));
    expectPacked(layout);
    EXPECT_EQ((uint64_t)layout.width * layout.height, 24ull * 256 * 256);
}

TEST(ShadowSlotPlanner, PowerOfTwoResolutions){
    EXPECT_EQ(ShadowSlotPlanner::powerOfTwoResolution(1000, 256, 4096), 512u);
    EXPECT_EQ(ShadowSlotPlanner::powerOfTwoResolution(1024, 256, 4096), 1024u);
    EXPECT_EQ(ShadowSlotPlanner::powerOfTwoResolution(8192, 256, 2048), 2048u);
    EXPECT_EQ(ShadowSlotPlanner::powerOfTwoResolution(16, 256, 2048), 256u);
}

TEST(ShadowSlotPlanner, GivesSlotsByImportanceSunFirst){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    std::vector<ShadowLightRequest> requests;
    for (uint32_t i = 0; i < 8; i++){
        requests.push_back(shadowSlotPlannerLight(100 + i, ShadowLightKind::SPOT, 1.0f + (float)i, 512));
    }
    requests.push_back(shadowSlotPlannerLight(1, ShadowLightKind::DIRECTIONAL, 0.1f, 2048));
    const ShadowPlan& plan = planner.plan(requests, limits, 0);
    // the sun takes 4 slots, the 5 most important spots the other 5
    EXPECT_EQ(plan.lights[8].firstSlot, 0);
    int assigned = 0;
    for (int i = 0; i < 8; i++){
        if (plan.lights[i].firstSlot >= 0){
            assigned++;
            EXPECT_GE(i, 3) << "a less important spot got a slot";
        }
    }
    EXPECT_EQ(assigned, 5);
    expectPacked(plan.projective);
}

TEST(ShadowSlotPlanner, SlotsAreStickyWithMarginAndCooldown){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    limits.projectiveSlots = 1;
    std::vector<ShadowLightRequest> requests = {shadowSlotPlannerLight(1, ShadowLightKind::SPOT, 1.0f, 512)};
    EXPECT_EQ(planner.plan(requests, limits, 0).lights[0].firstSlot, 0);

    // a challenger 20 % stronger does not take it, a 30 % stronger one only after the cooldown
    requests.push_back(shadowSlotPlannerLight(2, ShadowLightKind::SPOT, 1.2f, 512));
    EXPECT_EQ(planner.plan(requests, limits, 1).lights[0].firstSlot, 0);
    requests[1].importance = 1.3f;
    EXPECT_EQ(planner.plan(requests, limits, 10).lights[0].firstSlot, 0);
    const ShadowPlan& plan = planner.plan(requests, limits, 31);
    EXPECT_EQ(plan.lights[0].firstSlot, -1);
    EXPECT_EQ(plan.lights[1].firstSlot, 0);
    // and keeps it while the old holder is back to slightly stronger
    requests[0].importance = 1.5f;
    EXPECT_EQ(planner.plan(requests, limits, 32).lights[1].firstSlot, 0);
}

TEST(ShadowSlotPlanner, PointLightsTakeAlignedFaceGroups){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    std::vector<ShadowLightRequest> requests;
    for (uint32_t i = 0; i < 5; i++){
        requests.push_back(shadowSlotPlannerLight(10 + i, ShadowLightKind::POINT, 1.0f + (float)i, 256));
    }
    const ShadowPlan& plan = planner.plan(requests, limits, 0);
    int assigned = 0;
    for (const ShadowLightAssignment& a : plan.lights){
        if (a.firstSlot >= 0){
            EXPECT_EQ(a.firstSlot % 6, 0);
            assigned++;
        }
    }
    EXPECT_EQ(assigned, 4);
    EXPECT_EQ(plan.lights[0].firstSlot, -1);
    expectPacked(plan.point);
}

TEST(ShadowSlotPlanner, MemoryBudgetDropsStaticLayersThenHalves){
    // the bench scene of the spec at each tier: 1 sun, 4 spots, 2 point lights
    for (int t = 0; t < 4; t++){
        const ShadowTier tier = static_cast<ShadowTier>(t);
        const ShadowTierSettings& settings = ShadowTiers::getSettings(tier);
        ShadowSlotPlanner planner;
        ShadowSlotPlanner::Limits limits;
        limits.maxResolution = settings.slotResolution;
        limits.memoryBytes = settings.memoryBytes;
        std::vector<ShadowLightRequest> requests;
        ShadowLightRequest sun = shadowSlotPlannerLight(1, ShadowLightKind::DIRECTIONAL, 3.0f, settings.slotResolution, true);
        sun.slots = settings.maxCascades;
        requests.push_back(sun);
        for (uint32_t i = 0; i < 4; i++)
            requests.push_back(shadowSlotPlannerLight(10 + i, ShadowLightKind::SPOT, 1.0f + (float)i, settings.spotResolution, true));
        for (uint32_t i = 0; i < 2; i++)
            requests.push_back(shadowSlotPlannerLight(20 + i, ShadowLightKind::POINT, 1.0f + (float)i, settings.pointResolution, true));
        const ShadowPlan& plan = planner.plan(requests, limits, 0);
        EXPECT_LE(plan.memoryBytes, settings.memoryBytes) << ShadowTiers::getName(tier);
        for (const ShadowLightAssignment& a : plan.lights){
            EXPECT_GE(a.firstSlot, 0) << ShadowTiers::getName(tier);
        }
        expectPacked(plan.projective);
        expectPacked(plan.point);
        expectPacked(plan.projectiveStatic);
        expectPacked(plan.pointStatic);
        // the sun keeps the tier's resolution: what gives way is less important
        EXPECT_EQ(plan.lights[0].resolution[0], settings.slotResolution) << ShadowTiers::getName(tier);
    }

    // a budget below the atlases halves the least important first
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    limits.memoryBytes = 2ull * 1024 * 1024 * 4 - 1;
    std::vector<ShadowLightRequest> requests = {
        shadowSlotPlannerLight(1, ShadowLightKind::SPOT, 2.0f, 1024, true),
        shadowSlotPlannerLight(2, ShadowLightKind::SPOT, 1.0f, 1024, true)};
    const ShadowPlan& plan = planner.plan(requests, limits, 0);
    EXPECT_LE(plan.memoryBytes, limits.memoryBytes);
    EXPECT_EQ(plan.lights[0].resolution[0], 1024u);
    EXPECT_LT(plan.lights[1].resolution[0], 1024u);
    EXPECT_TRUE(plan.reducedResolution);
}

TEST(ShadowSlotPlanner, MemoryFitTellsWhatTheBudgetTakes){
    // three 1024 spots need 12 MiB
    std::vector<ShadowLightRequest> requests;
    for (uint32_t i = 0; i < 3; i++)
        requests.push_back(shadowSlotPlannerLight(1 + i, ShadowLightKind::SPOT, 3.0f - (float)i, 1024, true));
    ShadowSlotPlanner::Limits limits;
    limits.minResolution = 256;
    const uint64_t MiB = 1024 * 1024;

    // room for the maps but not for the static layers, which only save time: nothing looks worse
    limits.memoryBytes = 16 * MiB;
    ShadowSlotPlanner::MemoryFit fit = ShadowSlotPlanner::memoryFit(requests, limits);
    EXPECT_EQ(fit.neededBytes, 12 * MiB);
    EXPECT_TRUE(fit.fits());

    limits.memoryBytes = 8 * MiB;
    fit = ShadowSlotPlanner::memoryFit(requests, limits);
    EXPECT_EQ(fit.neededBytes, 12 * MiB);
    ASSERT_FALSE(fit.reduced.empty());
    EXPECT_EQ(std::count(fit.reduced.begin(), fit.reduced.end(), 3u), 1) << "the least important gives way first";
    EXPECT_TRUE(fit.dropped.empty());

    // not even the smallest maps of all three
    limits.memoryBytes = MiB / 2;
    fit = ShadowSlotPlanner::memoryFit(requests, limits);
    EXPECT_EQ(std::count(fit.dropped.begin(), fit.dropped.end(), 3u), 1);
    EXPECT_FALSE(fit.fits());

    // no budget
    limits.memoryBytes = 0;
    EXPECT_TRUE(ShadowSlotPlanner::memoryFit(requests, limits).fits());
}

// a GPU with small textures lowers maps whose memory is there: nothing for the project to raise
TEST(ShadowSlotPlanner, ASmallTextureLimitIsNotShortOfMemory){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    limits.maxTextureSize = 1024;
    limits.memoryBytes = 2ull * 1024 * 1024;
    std::vector<ShadowLightRequest> requests;
    for (uint32_t i = 0; i < 3; i++)
        requests.push_back(shadowSlotPlannerLight(1 + i, ShadowLightKind::SPOT, 9.0f - (float)i, 1024));
    for (uint64_t update = 0; update < 5; update++){
        const ShadowPlan& plan = planner.plan(requests, limits, update);
        EXPECT_TRUE(plan.reducedResolution);
        EXPECT_FALSE(plan.shortOfMemory) << "update " << update;
        EXPECT_TRUE(ShadowSlotPlanner::memoryFit(plan, requests).fits());
    }

    // a point light's six maps, the smallest there are, no longer fit beside the spots'
    requests.push_back(shadowSlotPlannerLight(7, ShadowLightKind::POINT, 1.0f, 1024));
    const ShadowPlan& plan = planner.plan(requests, limits, 5);
    EXPECT_TRUE(plan.shortOfMemory);
    const ShadowSlotPlanner::MemoryFit fit = ShadowSlotPlanner::memoryFit(plan, requests);
    EXPECT_GT(fit.neededBytes, limits.memoryBytes);
    EXPECT_LE(plan.memoryBytes, limits.memoryBytes);
    EXPECT_EQ(fit.dropped, std::vector<uint32_t>{7});
}

TEST(ShadowSlotPlanner, NoLightsPlanOnce){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    const std::vector<ShadowLightRequest> none;
    const std::vector<ShadowLightRequest> sun = {shadowSlotPlannerLight(1, ShadowLightKind::DIRECTIONAL, 1.0f, 1024)};

    EXPECT_EQ(planner.plan(none, limits, 1).projective.rects.size(), (size_t)limits.projectiveSlots);
    {
        testsupport::ThreadAllocationCount allocations;
        for (uint64_t frame = 2; frame < 62; frame++) planner.plan(none, limits, frame);
        if (testsupport::countsAllocations()){
            EXPECT_EQ(allocations.count(), 0u);
        }
    }

    // a light that comes gets its slots, and gives them back when it goes
    EXPECT_GE(planner.plan(sun, limits, 62).lights[0].firstSlot, 0);
    EXPECT_GT(planner.getPlan().memoryBytes, 0u);
    EXPECT_TRUE(planner.plan(none, limits, 63).lights.empty());
    EXPECT_EQ(planner.getPlan().memoryBytes, 0u);

    // other slot counts plan again
    limits.projectiveSlots = 4;
    limits.pointSlots = 6;
    EXPECT_EQ(planner.plan(none, limits, 64).projective.rects.size(), 4u);
    EXPECT_EQ(planner.getPlan().point.rects.size(), 6u);
}

// A game's frame: the camera moves, so the local lights' importance changes and the slots are planned again
TEST(ShadowSlotPlanner, PlanningEveryFrameAllocatesNothing){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    std::vector<ShadowLightRequest> requests = {shadowSlotPlannerLight(1, ShadowLightKind::DIRECTIONAL, 1.0f, 2048, true)};
    for (uint32_t i = 0; i < 8; i++)   // more than the slots hold: one always challenges
        requests.push_back(shadowSlotPlannerLight(10 + i, i < 6 ? ShadowLightKind::SPOT : ShadowLightKind::POINT, 1.0f, 512, true));
    auto frames = [&](uint64_t first, uint64_t count){
        for (uint64_t frame = first; frame < first + count; frame++){
            for (size_t i = 1; i < requests.size(); i++)
                requests[i].importance = 1.0f + (float)((frame / 50 + i) % 7);
            planner.plan(requests, limits, frame);
        }
    };
    frames(1, 400);
    testsupport::ThreadAllocationCount allocations;
    frames(401, 400);
    if (testsupport::countsAllocations()){
        EXPECT_EQ(allocations.count(), 0u);
    }
}

// The same lights asked for again get the plan they have, but a challenger waiting for a holder's cooldown
// gets its turn though no request changes
TEST(ShadowSlotPlanner, AnUnchangedFrameStillEndsACooldown){
    ShadowSlotPlanner planner;
    ShadowSlotPlanner::Limits limits;
    limits.projectiveSlots = 1;
    const std::vector<ShadowLightRequest> one = {shadowSlotPlannerLight(1, ShadowLightKind::SPOT, 1.0f, 512)};
    const std::vector<ShadowLightRequest> two = {one[0], shadowSlotPlannerLight(2, ShadowLightKind::SPOT, 10.0f, 512)};
    EXPECT_EQ(planner.plan(one, limits, 100).lights[0].firstSlot, 0);
    EXPECT_EQ(planner.plan(one, limits, 101).lights[0].firstSlot, 0);
    for (uint64_t frame = 102; frame < 100 + limits.cooldownFrames; frame++){
        EXPECT_EQ(planner.plan(two, limits, frame).lights[0].firstSlot, 0) << frame;
        EXPECT_EQ(planner.getPlan().lights[1].firstSlot, -1) << frame;
    }
    EXPECT_EQ(planner.plan(two, limits, 100 + limits.cooldownFrames).lights[0].firstSlot, -1);
    EXPECT_EQ(planner.getPlan().lights[1].firstSlot, 0);

    // what a plan depends on besides the requests is looked at too
    limits.maxResolution = 256;
    EXPECT_EQ(planner.plan(two, limits, 200).lights[1].resolution[0], 256u);
    planner.reset();
    EXPECT_EQ(planner.plan(one, limits, 201).lights[0].firstSlot, 0);
}

TEST(ShadowTiers, APlatformsShadowMemoryReplacesItsTiers){
    struct Restore {
        int before = ShadowTiers::getPlatformMemoryMiB(3);
        ~Restore(){ ShadowTiers::setPlatformMemoryMiB(3, before); }
    } restore;
    ShadowTiers::setPlatformMemoryMiB(3, 0);
    EXPECT_EQ(ShadowTiers::memoryBytes(ShadowTier::LOW, 3), ShadowTiers::getSettings(ShadowTier::LOW).memoryBytes);
    ShadowTiers::setPlatformMemoryMiB(3, 40);
    EXPECT_EQ(ShadowTiers::memoryBytes(ShadowTier::LOW, 3), 40ull * 1024 * 1024);
    EXPECT_EQ(ShadowTiers::memoryBytes(ShadowTier::LOW, 1), ShadowTiers::getSettings(ShadowTier::LOW).memoryBytes) << "another platform";
    ShadowTiers::setPlatformMemoryMiB(3, 1 << 20);
    EXPECT_EQ(ShadowTiers::getPlatformMemoryMiB(3), ShadowTiers::MAX_MEMORY_MIB);
}

}  // namespace ShadowSlotPlannerTest_cpp
