// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a cost says to change (docs/specs/S108-shader-cost.md R22 `next`, R23), from saved reports of the engine's
// sprite and Lit shaders and from single changes to them.

#include "shadercost/ShaderCostFindings.h"

#include "shadercost/MaliocProvider.h"
#include "vcs/ProcessExec.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace ShaderCostFindingsTest_cpp {

using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;

namespace {

    ShaderStageCost saved(const std::string& name, CostStage stage = CostStage::Fragment) {
        std::ifstream in(std::filesystem::path(JASPER_TEST_FIXTURES_DIR) / "shadercost" / name, std::ios::binary);
        vcs::ProcessResult result;
        result.exitCode = 0;
        result.out = std::string(std::istreambuf_iterator<char>(in), {});
        ShaderStageCost cost;
        CostError error;
        EXPECT_TRUE(readMaliocResult(result, stage, "Mali-G57", cost, error)) << name << ": " << error.message;
        cost.loops.emplace();
        return cost;
    }

    std::vector<std::string> codes(const ShaderStageCost& cost) {
        std::vector<std::string> found;
        for (const CostFinding& finding : costFindings(cost)) {
            EXPECT_FALSE(finding.message.empty() || finding.change.empty()) << finding.code;
            found.push_back(finding.code);
        }
        return found;
    }

    // a fragment stage of one unit, everything else unknown
    ShaderStageCost limitedBy(const std::string& unit, double cycles) {
        ShaderStageCost cost;
        cost.gpu = "Mali-G57";
        cost.loops.emplace();   // read, and there are none
        HardwareUnit hardware;
        hardware.id = unit;
        hardware.label = unit;
        hardware.shortest = hardware.longest = hardware.total = cycles;
        CostProgram program;
        program.name = "Main";
        program.units.push_back(hardware);
        cost.programs.push_back(program);
        return cost;
    }

    void setStatistic(ShaderStageCost& cost, const char* id, double value) {
        CostStatistic statistic;
        statistic.id = id;
        statistic.value = value;
        cost.programs.front().statistics.push_back(statistic);
    }

}

TEST(ShaderCostFindings, SavedReports) {
    // the sprite: pow in the sRGB conversion, all of it at 32 bits
    EXPECT_EQ(codes(saved("sprite.fragment.Mali-G57.json")), (std::vector<std::string>{"limited_by_special_functions", "low_16bit_share"}));
    // Lit with shadows: the spill makes the memory traffic, so it goes first
    const ShaderStageCost lit = saved("lit_shadows.fragment.Mali-G57.json");
    const std::vector<std::string> found = codes(lit);
    ASSERT_GE(found.size(), 5u);
    EXPECT_EQ(std::vector<std::string>(found.begin(), found.begin() + 4),
              (std::vector<std::string>{"spill", "limited_by_load_store", "low_thread_occupancy", "longest_path_unknown"}));
    EXPECT_EQ(found.back(), "uniform_computation");
    EXPECT_NE(costFindings(lit).front().message.find("116 bytes"), std::string::npos) << costFindings(lit).front().message;
}

TEST(ShaderCostFindings, EveryUnit) {
    const std::pair<const char*, const char*> units[] = {
        {"arith_sfu", "limited_by_special_functions"}, {"arith_fma", "limited_by_arithmetic"}, {"arith_cvt", "limited_by_arithmetic"},
        {"arith_total", "limited_by_arithmetic"},      {"texture", "limited_by_texture"},      {"varying", "limited_by_varyings"},
        {"load_store", "limited_by_load_store"}};
    for (const auto& [unit, code] : units) EXPECT_EQ(codes(limitedBy(unit, 3.0)), std::vector<std::string>{code}) << unit;
}

// A number malioc did not give is no finding, and no advice to stop
TEST(ShaderCostFindings, UnknownIsNotAProblemNorCheap) {
    ShaderStageCost cost = limitedBy("texture", 3.0);
    cost.programs.front().units.front().longest.reset();
    cost.programs.front().units.front().total.reset();
    EXPECT_EQ(codes(cost), std::vector<std::string>{"longest_path_unknown"});
    EXPECT_EQ(costNext({"mesh:Ult", "", "", &cost}), "");
    EXPECT_EQ(costNext({"mesh:Ult", "", "", nullptr}), "");
}

// 16-bit advice only where arithmetic is what limits, and coverage only for a fragment
TEST(ShaderCostFindings, OnlyWhereItHelps) {
    ShaderStageCost cost = limitedBy("texture", 3.0);
    setStatistic(cost, kFp16Share, 0.0);
    setStatistic(cost, kThreadOccupancy, 100.0);
    setStatistic(cost, kSpillBytes, 0.0);
    EXPECT_EQ(codes(cost), std::vector<std::string>{"limited_by_texture"});
    cost.flags.push_back({kChangesCoverage, "", true});
    EXPECT_EQ(codes(cost), (std::vector<std::string>{"limited_by_texture", "changes_coverage"}));
    cost.stage = CostStage::Vertex;
    EXPECT_EQ(codes(cost), std::vector<std::string>{"limited_by_texture"});

    ShaderStageCost arithmetic = limitedBy("arith_fma", 3.0);
    setStatistic(arithmetic, kFp16Share, 50.0);
    EXPECT_EQ(codes(arithmetic), std::vector<std::string>{"limited_by_arithmetic"}) << "half of it already is";
}

TEST(ShaderCostFindings, LoopsCountedAtTheirMaximum) {
    using Loops = std::vector<ShaderLoop>;
    const std::string uniform = "The cycles are a maximum: a loop ends at a uniform and is counted at ";
    const std::string unknown = "What ends one of its loops is unknown, so the real cost may be lower than the cycles.";
    struct LoopsCase {
        const char* name;
        std::optional<Loops> loops;
        std::vector<std::string> codes;
        CostBound bound;
        std::string text;
    };
    const LoopsCase cases[] = {
        {"constant and the pixel's own", Loops{{LoopCount::Constant, 8}, {LoopCount::Pixel, 13}}, {}, CostBound::None, ""},
        {"uniform", Loops{{LoopCount::Uniform, 8}}, {"counted_at_maximum"}, CostBound::AtMost, uniform + "8 turns."},
        {"several", Loops{{LoopCount::Uniform, 4}, {LoopCount::Constant, 3}, {LoopCount::Uniform, 64}}, {"counted_at_maximum"}, CostBound::AtMost,
         "The cycles are a maximum: 2 loops end at a uniform and are counted at 64 and 4 turns."},
        {"the lights of a tile", Loops{{LoopCount::PixelCount, 32}}, {"counted_at_maximum"}, CostBound::AtMost,
         "The cycles are a maximum: a loop ends at a count that each pixel reads (such as the lights of its tile) and is counted at 32 turns."},
        {"unknown", Loops{{LoopCount::Unknown, {}}}, {"loop_count_unknown"}, CostBound::Unknown, unknown},
        {"an unknown hides no uniform", Loops{{LoopCount::Unknown, {}}, {LoopCount::Uniform, 8}}, {"counted_at_maximum", "loop_count_unknown"}, CostBound::AtMost,
         uniform + "8 turns. " + unknown},
        {"nobody read them", std::nullopt, {"loop_count_unknown"}, CostBound::Unknown, "Its loops are unknown, so the real cost may be lower than the cycles."},
    };
    for (const LoopsCase& c : cases) {
        ShaderStageCost cost = limitedBy("texture", 9.0);
        cost.loops = c.loops;
        std::vector<std::string> expected = c.codes;
        expected.insert(expected.begin(), "limited_by_texture");   // what to fix stays first
        EXPECT_EQ(codes(cost), expected) << c.name;
        EXPECT_EQ(boundText(costFindings(cost)), c.text) << c.name;
        EXPECT_EQ(costBound(cost), c.bound) << c.name;
        EXPECT_EQ(costText(cost), std::string(c.bound == CostBound::AtMost ? "at most " : "") + "9.00 cycles, limited by texture") << c.name;
        EXPECT_NE(costNext({"mesh:Ult", "", "{\"entity\":3}", &cost}).find("Take fewer texture samples"), std::string::npos) << c.name;
    }

    // the advice differs by who decides
    ShaderStageCost tiled = limitedBy("texture", 9.0), scene = tiled;
    tiled.loops = Loops{{LoopCount::PixelCount, 32}};
    scene.loops = Loops{{LoopCount::Uniform, 32}};
    EXPECT_NE(costFindings(tiled).back().change, costFindings(scene).back().change);

    // all the code is no maximum of a path
    scene.programs.front().units.front().longest.reset();
    EXPECT_EQ(codes(scene), (std::vector<std::string>{"limited_by_texture", "longest_path_unknown", "counted_at_maximum"}));
    EXPECT_EQ(costBound(scene), CostBound::Unknown);
    EXPECT_EQ(boundText(costFindings(scene)), "The cycles do not say how many turns it takes: a loop ends at a uniform, at most 32 turns.");
    scene.loops = Loops{{LoopCount::Uniform, {}}};
    EXPECT_EQ(boundText(costFindings(scene)), "The cycles do not say how many turns it takes: a loop ends at a uniform.");
}

TEST(ShaderCostFindings, Next) {
    const ShaderStageCost cheap = limitedBy("texture", kCheapFragmentCycles);
    EXPECT_EQ(costNext({"library:toon", "", "{\"entity\":3}", &cheap}).rfind("Stop: library:toon is cheap (2.00 cycles", 0), 0u);
    const ShaderStageCost dear = limitedBy("texture", 9.0);
    // the project's own shader is edited, the engine's is copied first, and a pass without a fork is neither
    const std::string own = costNext({"shaders/Rock", "assets/shaders/Rock.frag", "", &dear});
    EXPECT_EQ(own.rfind("In assets/shaders/Rock.frag, one change at a time: Take fewer texture samples", 0), 0u) << own;
    EXPECT_NE(own.find("analyze_shader with shader \"shaders/Rock\""), std::string::npos) << own;
    EXPECT_NE(costNext({"shaders/Rock", "assets/shaders/Rock.frag", "", &dear, "s0123456789ab"}).find("compare_to \"s0123456789ab\""), std::string::npos);
    const std::string older = costNext({"shaders/Rock", "assets/shaders/Rock.frag", "", &dear, "", CostFinding{"older", "It is an older copy.", "Add the line."}});
    EXPECT_NE(older.find("one change at a time: Add the line. Then"), std::string::npos) << "before what its cost says: " << older;
    const std::string engine = costNext({"mesh:Ult", "", "{\"entity\":3}", &dear});
    EXPECT_NE(engine.find("fork_shader {\"entity\":3} and change the copy"), std::string::npos) << engine;
    const std::string pass = costNext({"bloom", "", "", &dear});
    EXPECT_NE(pass.find("engine pass with no fork"), std::string::npos) << pass;
    EXPECT_EQ(pass.find("fork_shader"), std::string::npos) << pass;
}

}
