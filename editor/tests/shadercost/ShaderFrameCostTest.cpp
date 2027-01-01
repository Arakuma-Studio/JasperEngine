// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Which shaders matter in a frame (docs/specs/S108-shader-cost.md R38, R39): pixels times cycles, shares that add up,
// and what is unknown named after them instead of counted as free.

#include "shadercost/ShaderFrameCost.h"

#include "pool/ShaderPool.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace ShaderFrameCostTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor::shadercost;

namespace {

    struct FrameCase {
        const char* name;
        std::optional<double> fragments;
        std::optional<double> cycles;
    };

    ShaderStageCost stageCost(const std::string& gpu, double cycles) {
        ShaderStageCost cost;
        cost.gpu = gpu;
        cost.loops.emplace();   // read, and there are none
        HardwareUnit unit;
        unit.id = "texture";
        unit.label = "texture samples";
        unit.shortest = unit.longest = unit.total = cycles;
        cost.programs.push_back({"Main", {unit}, {}});
        return cost;
    }

    void makeFrame(const std::vector<FrameCase>& cases, double pixels, ShaderTargets& targets, ShaderCostReport& report) {
        report.mainGpu = "Mali-G57";
        report.gpus = {"Mali-G57", "Mali-G52"};
        targets.framePixels = pixels;
        for (const FrameCase& item : cases) {
            DrawnShader drawn;
            drawn.key = ShaderPool::getShaderKey(ShaderType::MESH, targets.shaders.size());
            drawn.fragments = item.fragments;
            if (!item.fragments) drawn.uncounted = "this kind of draw is not counted";
            targets.shaders.push_back(drawn);
            ShaderCostEntry entry;
            entry.shader = item.name;
            if (item.cycles) entry.costs = {stageCost("Mali-G57", *item.cycles), stageCost("Mali-G52", *item.cycles * 3.0)};
            report.shaders.push_back(entry);
        }
    }

    std::vector<std::string> namesOf(const FrameCost& cost, const ShaderCostReport& report) {
        std::vector<std::string> names;
        for (const FrameCostRow& row : cost.rows) names.push_back(report.shaders[row.shader].shader);
        return names;
    }

}

TEST(ShaderFrameCost, SortsByPixelsTimesCyclesAndNamesTheUnknown) {
    ShaderTargets targets;
    ShaderCostReport report;
    makeFrame({{"hidden", 0.0, 90.0},          // the dearest shader shades nothing
               {"small", 100.0, 8.0},          // 800
               {"documents", std::nullopt, 2.0},
               {"floor", 1000.0, 1.0},         // 1000
               {"smoke", 2200.0, 1.0},         // 2200, drawn over and over
               {"broken", 500.0, std::nullopt}},
              1000.0, targets, report);
    const FrameCost cost = frameCost(targets, report);
    EXPECT_EQ(namesOf(cost, report), (std::vector<std::string>{"smoke", "floor", "small", "documents", "broken", "hidden"}));
    EXPECT_TRUE(cost.counted);
    EXPECT_DOUBLE_EQ(cost.work, 4000.0);
    EXPECT_DOUBLE_EQ(cost.cyclesPerPixel, 4.0);
    EXPECT_EQ(cost.unknown, 2u);
    EXPECT_DOUBLE_EQ(*cost.rows[0].share, 0.55);
    EXPECT_FALSE(cost.rows[3].share) << "its pixels are unknown: not zero";
    EXPECT_FALSE(cost.rows[4].share) << "its cycles are unknown: not zero";
    EXPECT_DOUBLE_EQ(*cost.rows[5].share, 0.0);
    double shares = 0.0;
    for (const FrameCostRow& row : cost.rows) shares += row.share.value_or(0.0);
    EXPECT_NEAR(shares, 1.0, 1e-9);

    EXPECT_EQ(frameShareText(cost, cost.rows[0], targets.shaders[cost.rows[0].shader]), "55% of the frame's shading, 220% of the screen");
    EXPECT_EQ(frameShareText(cost, cost.rows[3], targets.shaders[cost.rows[3].shader]), "its pixels are unknown: this kind of draw is not counted");
    EXPECT_EQ(frameShareText(cost, cost.rows[4], targets.shaders[cost.rows[4].shader]), "50% of the screen, its cost is unknown");
    EXPECT_EQ(frameShareText(cost, cost.rows[5], targets.shaders[cost.rows[5].shader]), "not on screen");
}

// a scene that had not finished loading: what the frame did not draw may only be late
TEST(ShaderFrameCost, CountedWhileLoading) {
    ShaderTargets targets;
    ShaderCostReport report;
    makeFrame({{"floor", 1000.0, 1.0}, {"late", 0.0, 90.0}}, 1000.0, targets, report);
    countedWhileLoading(targets);
    const FrameCost cost = frameCost(targets, report);
    EXPECT_EQ(cost.unknown, 1u);
    EXPECT_DOUBLE_EQ(*cost.rows[0].share, 1.0);
    EXPECT_FALSE(cost.rows[1].share) << "not zero";
    EXPECT_EQ(targets.shaders[1].uncounted, "the scene was still loading");
    EXPECT_EQ(targets.unlisted.size(), 1u) << "the list says so";
}

// A share is a maximum only while nothing else in the frame may be less than counted
TEST(ShaderFrameCost, SharesOfLoopsAtTheirMaximum) {
    using Loops = std::vector<ShaderLoop>;
    const std::optional<Loops> constant = Loops{}, uniform = Loops{{LoopCount::Uniform, 64}}, unknown = Loops{{LoopCount::Unknown, {}}};
    struct ShareCase {
        const char* name;
        std::optional<Loops> fog, floor;
        const char* fogText;
        const char* floorText;
    };
    const ShareCase cases[] = {
        {"none", constant, constant, "75% of the frame's shading", "25% of the frame's shading"},
        {"one", uniform, constant, "at most 75% of the frame's shading", "25% of the frame's shading"},
        {"both", uniform, uniform, "75% of the frame's shading if every loop takes its maximum", "25% of the frame's shading if every loop takes its maximum"},
        {"one beside an unknown", uniform, unknown, "75% of the frame's shading if every loop takes its maximum", "25% of the frame's shading if its loops take the turns counted"},
        {"nobody read them", std::nullopt, constant, "75% of the frame's shading if its loops take the turns counted", "25% of the frame's shading"},
    };
    for (const ShareCase& c : cases) {
        ShaderTargets targets;
        ShaderCostReport report;
        // the hidden one's loops weigh on nobody
        makeFrame({{"fog", 100.0, 30.0}, {"floor", 1000.0, 1.0}, {"hidden", 0.0, 90.0}}, 1000.0, targets, report);
        report.shaders[0].costs[0].loops = c.fog;
        report.shaders[1].costs[0].loops = c.floor;
        report.shaders[2].costs[0].loops = uniform;
        const FrameCost cost = frameCost(targets, report);
        EXPECT_EQ(shareText(cost.rows[0]), c.fogText) << c.name;
        EXPECT_EQ(shareText(cost.rows[1]), c.floorText) << c.name;
        EXPECT_EQ(cost.rows[2].shareBound, CostBound::None) << c.name;
        EXPECT_EQ(frameShareText(cost, cost.rows[0], targets.shaders[0]), std::string(c.fogText) + ", 10% of the screen") << c.name;
    }
}

TEST(ShaderFrameCost, AnotherGpu) {
    ShaderTargets targets;
    ShaderCostReport report;
    makeFrame({{"floor", 1000.0, 1.0}}, 1000.0, targets, report);
    EXPECT_DOUBLE_EQ(frameCost(targets, report, "Mali-G52").cyclesPerPixel, 3.0);
    EXPECT_EQ(frameCost(targets, report, "Mali-G615").unknown, 1u) << "a GPU nothing was measured on";
}

// No camera, or a shader asked for by name: by cycles, with no share
TEST(ShaderFrameCost, WithoutACountedFrame) {
    ShaderTargets targets;
    ShaderCostReport report;
    makeFrame({{"broken", std::nullopt, std::nullopt}, {"cheap", std::nullopt, 1.0}, {"dear", std::nullopt, 9.0}}, 0.0, targets, report);
    const FrameCost cost = frameCost(targets, report);
    EXPECT_FALSE(cost.counted);
    EXPECT_EQ(namesOf(cost, report), (std::vector<std::string>{"dear", "cheap", "broken"}));
    EXPECT_FALSE(cost.rows[0].share);
    EXPECT_EQ(cost.unknown, 0u);
    EXPECT_EQ(frameShareText(cost, cost.rows[0], targets.shaders[2]), "");
}

}
