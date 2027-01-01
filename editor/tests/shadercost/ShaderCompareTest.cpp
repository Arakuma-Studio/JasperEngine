// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a comparison of two shader versions decides (docs/specs/S108-shader-cost.md R31, R32, R34, AC14, AC17), without a
// GPU: the picture tolerances, the costs and the verdict. The drawing is tools/mcp/tests/test_shader_cost.py's.

#include "shadercost/ShaderCompare.h"

#include "mcp/McpJobs.h"
#include "mcp/tools/ShaderCostTools.h"
#include "pool/ShaderPool.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "shadercost/ShaderPreviewScene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ShaderCompareTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;

namespace {

    FloatImage picture(float r, float g, float b, int size = 64) {
        FloatImage image;
        image.width = image.height = size;
        for (int i = 0; i < size * size; i++) image.rgba.insert(image.rgba.end(), {r, g, b, 1.0f});
        return image;
    }

    CompareCost cost(const std::string& gpu, double before, double after, CostStage stage = CostStage::Fragment) {
        CompareCost out;
        out.gpu = gpu;
        out.stage = stage;
        out.before = before;
        out.after = after;
        out.costWorse = after > before * 1.01;
        return out;
    }

    // the same, and the cycles of the cheapest path
    CompareCost paths(const std::string& gpu, double before, double after, double cheapestBefore, double cheapestAfter, CostStage stage = CostStage::Fragment) {
        CompareCost out = cost(gpu, before, after, stage);
        out.cheapestBefore = cheapestBefore;
        out.cheapestAfter = cheapestAfter;
        return out;
    }

    CompareImage view(double largest, bool sixteenBits = false) {
        CompareImage image;
        image.view = sixteenBits ? "quad at 16 bits" : "sphere";
        image.sixteenBits = sixteenBits;
        image.difference.comparable = image.noise.comparable = true;
        image.difference.largest = largest;
        image.passed = withinTolerance(image.difference, image.noise, ImageTolerance::Identical);
        return image;
    }

    // The tint fix of the sprite shader (Part A): half the cycles, at most 1/255 apart
    ShaderCompareReport spriteFix() {
        ShaderCompareReport report;
        report.shader = "shaders/sprite";
        report.variants = {"mesh:Ult,Uv1,Vc4,Txr"};
        report.mainGpu = "Mali-G57";
        report.costs = {cost("Mali-G57", 1.5, 0.75), cost("Mali-G57", 2.0, 2.0, CostStage::Vertex), cost("Mali-G710", 0.5, 0.5)};
        report.images = {view(1.0 / 255.0), view(0.0)};
        return report;
    }

    std::vector<std::string> codes(const ShaderCompareReport& report) {
        std::vector<std::string> out;
        for (const CompareReason& reason : report.reasons) out.push_back(reason.code);
        return out;
    }

    bool hasCode(const ShaderCompareReport& report, const std::string& code) {
        const std::vector<std::string> all = codes(report);
        return std::find(all.begin(), all.end(), code) != all.end();
    }

    ShaderStageCost stageCost(std::optional<double> longest, double total, double spill, double occupancy) {
        ShaderStageCost cost;
        cost.gpu = "Mali-G57";
        cost.loops.emplace();   // read, and there are none
        CostProgram program;
        HardwareUnit unit;
        unit.id = "arith_sfu";
        unit.label = "special functions";
        unit.longest = longest;
        unit.total = total;
        program.units = {unit};
        program.statistics = {{kSpillBytes, "", "", true, spill}, {kThreadOccupancy, "", "", false, occupancy}};
        cost.programs = {program};
        return cost;
    }

}

TEST(ShaderCompare, CheaperAndTheSameIsKept) {
    ShaderCompareReport report = spriteFix();
    decide(report);
    EXPECT_EQ(report.verdict, CompareVerdict::Keep) << verdictText(report);
    EXPECT_EQ(codes(report), (std::vector<std::string>{"cheaper", "looks_the_same"}));
    EXPECT_NE(verdictText(report).find("1.50 to 0.75 cycles per pixel (-50%)"), std::string::npos) << verdictText(report);

    report.precision = ShaderPrecision::Emulated;
    report.images.push_back(view(0.0, true));
    decide(report);
    EXPECT_EQ(report.verdict, CompareVerdict::Keep) << verdictText(report);
}

TEST(ShaderCompare, WhatIsNotKept) {
    struct Case {
        const char* name;
        std::function<void(ShaderCompareReport&)> change;
        CompareVerdict verdict;
        const char* code;
        const char* text = "";
    };
    const Case cases[] = {
        {"not cheaper", [](ShaderCompareReport& r) { r.costs[0].after = 1.5; }, CompareVerdict::Revert, "not_cheaper"},
        {"dearer", [](ShaderCompareReport& r) { r.costs[0] = cost("Mali-G57", 1.5, 2.0); }, CompareVerdict::Revert, "not_cheaper"},
        {"another hue", [](ShaderCompareReport& r) { r.images[1] = view(0.4); }, CompareVerdict::Revert, "looks_different"},
        {"one bad view of many", [](ShaderCompareReport& r) { r.images.assign(23, view(0.0)); r.images.push_back(view(0.02)); }, CompareVerdict::Revert, "looks_different"},
        {"a NaN", [](ShaderCompareReport& r) { r.images[0].passed = false; r.images[0].difference.comparable = false; r.images[0].difference.problem = "a NaN"; }, CompareVerdict::Revert, "not_finite"},
        {"only at 16 bits", [](ShaderCompareReport& r) { r.precision = ShaderPrecision::Emulated; r.images.push_back(view(0.3, true)); }, CompareVerdict::Revert, "breaks_at_16_bits"},
        {"it does not compile", [](ShaderCompareReport& r) { r.compileError = "syntax error"; }, CompareVerdict::Revert, "does_not_compile"},
        {"the main GPU was not measured", [](ShaderCompareReport& r) { r.costs[0].after.reset(); }, CompareVerdict::Revert, "not_cheaper"},
        {"dearer on another GPU", [](ShaderCompareReport& r) { r.costs[2] = cost("Mali-G710", 0.5, 0.6); }, CompareVerdict::Review, "worse_elsewhere"},
        {"spills on another GPU", [](ShaderCompareReport& r) { r.costs[2].spillWorse = true; }, CompareVerdict::Review, "worse_elsewhere"},
        {"a dearer vertex shader", [](ShaderCompareReport& r) { r.costs[1] = cost("Mali-G57", 2.0, 3.0, CostStage::Vertex); }, CompareVerdict::Review, "worse_on_main"},
        {"another GPU was not measured", [](ShaderCompareReport& r) { r.costs[2].after.reset(); }, CompareVerdict::Review, "not_measured"},
        {"unverified precision", [](ShaderCompareReport& r) { r.precision = ShaderPrecision::Unverified; }, CompareVerdict::Review, "precision_unverified"},
        {"no pictures", [](ShaderCompareReport& r) { r.images.clear(); }, CompareVerdict::Review, "not_looked_at"},
        {"another variant was drawn", [](ShaderCompareReport& r) { r.otherVariant = "without Fog"; }, CompareVerdict::Review, "other_variant"},
        // what every pixel pays at least
        {"a cheaper cheapest path", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 10); }, CompareVerdict::Keep, "cheapest_path_cheaper",
         "Mali-G57: 18.00 to 10.00 cycles (-44%). The longest path: 442.00 before, 442.00 after."},
        {"and a longest path within 1%", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 446, 18, 10); }, CompareVerdict::Keep, "cheapest_path_cheaper"},
        {"and a dearer longest path", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 474, 18, 10); }, CompareVerdict::Review, "worse_on_main", "Mali-G57: 442.00 to 474.00 cycles."},
        {"and it spills", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 10); r.costs[0].spillBefore = 0; r.costs[0].spillAfter = 16; r.costs[0].spillWorse = true; },
         CompareVerdict::Review, "worse_on_main", "spills 16.00 bytes"},
        {"and fewer threads", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 10); r.costs[0].occupancyBefore = 100; r.costs[0].occupancyAfter = 50; r.costs[0].occupancyWorse = true; },
         CompareVerdict::Review, "worse_on_main", "runs 50.00% of its threads"},
        {"and a dearer one on another GPU", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 10); r.costs[2] = paths("Mali-G710", 400, 400, 8, 9); }, CompareVerdict::Review,
         "worse_elsewhere", "its cheapest path takes 9.00 cycles, 8.00 before"},
        {"and another picture", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 10); r.images[1] = view(0.4); }, CompareVerdict::Revert, "looks_different"},
        {"and nobody looked", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 10); r.images.clear(); }, CompareVerdict::Review, "not_looked_at"},
        {"a cheapest path within 1%", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 17.9); }, CompareVerdict::Revert, "not_cheaper"},
        {"a dearer cheapest path", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 442, 18, 20); }, CompareVerdict::Revert, "not_cheaper"},
        {"a cheaper longest path, whatever the cheapest", [](ShaderCompareReport& r) { r.costs[0] = paths("Mali-G57", 442, 400, 18, 20); }, CompareVerdict::Keep, "cheaper"},
        {"a cheaper cheapest path of a vertex", [](ShaderCompareReport& r) { r.costs[0].after = 1.5; r.costs[1] = paths("Mali-G57", 10, 10, 8, 4, CostStage::Vertex); }, CompareVerdict::Revert, "not_cheaper"},
    };
    for (const Case& test : cases) {
        ShaderCompareReport report = spriteFix();
        test.change(report);
        decide(report);
        EXPECT_EQ(report.verdict, test.verdict) << test.name << ": " << verdictText(report);
        EXPECT_TRUE(hasCode(report, test.code)) << test.name << ": " << verdictText(report);
        EXPECT_NE(verdictText(report).find(test.text), std::string::npos) << test.name << ": " << verdictText(report);
    }
}

// What a scene draws is what is measured: the engine's defines are in no manifest, and a fork of Lit has none
TEST(ShaderCompare, AForkKeepsTheDefinesItDrawsWith) {
    ShaderManifests::setForkReader([](const std::string& path, std::string& content) {
        content = path.find("glow") == std::string::npos ? "#version 450\nvoid main() {}\n"
                                                         : "#version 450\n// @shader mesh\n// @state blend=additive\n// @feature RIM \"Rim\" default=on\nvoid main() {}\n";
        return path == "shaders/lit.frag" || path == "shaders/glow.frag";
    });
    const auto variantOf = [](const std::string& name, ShaderType type = ShaderType::MESH) {
        const ShaderKey key = comparedVariant(ShaderPool::getShaderKey(type, 5, ShaderPool::registerCustomShader(name)));
        EXPECT_EQ(ShaderPool::getPropertiesFromKey(key), 5u) << name;
        return ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key));
    };
    struct Variant {
        const char* asked;
        const char* measured;
    };
    const Variant variants[] = {
        {"shaders/lit", "shaders/lit"},
        {"shaders/lit#USE_LIT_QUALITY", "shaders/lit#USE_LIT_QUALITY"},
        {"shaders/lit#FOG_SLICES,PBR_CLEARCOAT,USE_AREA_LIGHTS,USE_LIT_QUALITY", "shaders/lit#FOG_SLICES,PBR_CLEARCOAT,USE_AREA_LIGHTS,USE_LIT_QUALITY"},
        // by name alone: as its manifest says
        {"shaders/glow", "shaders/glow#BLEND_ADDITIVE,RIM"},
        {"shaders/glow#FOG_SLICES", "shaders/glow#BLEND_ADDITIVE,FOG_SLICES,RIM"},
        {"shaders/glow#BLEND_NONE", "shaders/glow#BLEND_NONE"},
        {"library:unlit", "library:unlit"},
    };
    for (const Variant& variant : variants) EXPECT_EQ(variantOf(variant.asked), variant.measured);
    EXPECT_EQ(variantOf("shaders/glow", ShaderType::UI), "shaders/glow") << "no mesh shader";

    // two that differ in nothing else have two names in the answer
    ShaderCompareRequest request;
    for (const char* name : {"shaders/lit#USE_LIT_QUALITY", "shaders/lit#PBR_CLEARCOAT,USE_LIT_QUALITY"})
        request.shaders.push_back(ShaderPool::getShaderKey(ShaderType::MESH, 0, ShaderPool::registerCustomShader(name)));
    request.compareTo = "s000000000000";
    request.view = CompareView::None;
    const std::shared_ptr<ShaderComparison> comparison = ShaderComparison::start(nullptr, request);
    const std::vector<std::string> names = comparison->report().variants;
    comparison->cancel();
    ASSERT_EQ(names.size(), 2u);
    EXPECT_NE(names[0].find("#USE_LIT_QUALITY"), std::string::npos) << names[0];
    EXPECT_NE(names[1].find("#PBR_CLEARCOAT,USE_LIT_QUALITY"), std::string::npos) << names[1];
    ShaderManifests::setForkReader(nullptr);
}

// Loops counted at another maximum: the cycles alone are never a gain, and never a keep
TEST(ShaderCompare, AnotherLoopMaximum) {
    using Loops = std::vector<ShaderLoop>;
    struct Numbers {
        double cycles, cheapest, spill, occupancy;
        std::optional<Loops> loops;
    };
    const Loops eight = {{LoopCount::Uniform, 8}}, one = {{LoopCount::Uniform, 1}}, two = {{LoopCount::Uniform, 8}, {LoopCount::Uniform, 4}},
                crossed = {{LoopCount::Uniform, 16}, {LoopCount::Uniform, 2}}, unknown = {{LoopCount::Unknown, {}, 7}}, other = {{LoopCount::Unknown, {}, 9}};
    struct TurnsCase {
        const char* name;
        Numbers before, after;
        CompareVerdict verdict;
        const char* code;
        const char* text;
    };
    const auto keep = CompareVerdict::Keep, review = CompareVerdict::Review, revert = CompareVerdict::Revert;
    const TurnsCase cases[] = {
        {"the same maximum", {64, 3, 48, 50, eight}, {40, 3, 48, 50, eight}, keep, "cheaper", "64.00 to 40.00 cycles per pixel"},
        {"lower, and nothing else moved", {64, 3, 48, 50, eight}, {12, 3, 48, 50, one}, review, "loop_maximum_changed", "8 turns before, 1 turn after."},
        {"lower, and registers came free", {64, 3, 48, 50, eight}, {12, 3, 0, 100, one}, review, "better_in_the_rest", "spills 0.00 bytes to memory, 48.00 before, runs 100.00% of its threads"},
        {"lower, and a cheaper cheapest path", {64, 3, 48, 50, eight}, {12, 2, 48, 50, one}, review, "better_in_the_rest", "its cheapest path takes 2.00 cycles, 3.00 before"},
        {"lower, and it spills", {64, 3, 0, 50, eight}, {12, 3, 48, 50, one}, revert, "not_cheaper", "something got worse, and nothing better"},
        {"lower, and a dearer cheapest path", {64, 3, 0, 50, eight}, {12, 4, 0, 50, one}, revert, "worse_on_main", "its cheapest path takes 4.00 cycles, 3.00 before"},
        {"lower, and still dearer", {64, 3, 48, 50, eight}, {70, 3, 0, 100, one}, revert, "not_cheaper", "although its loops are counted at fewer turns: 64.00 cycles before, 70.00 after"},
        {"higher, and cheaper", {64, 3, 0, 100, one}, {40, 3, 0, 100, eight}, review, "loop_maximum_changed", "1 turn before, 8 turns after"},
        {"higher, cheaper and it spills", {64, 3, 0, 100, one}, {40, 3, 16, 100, eight}, review, "worse_on_main", "spills 16.00 bytes"},
        {"higher, and dearer", {12, 3, 0, 100, one}, {64, 3, 0, 100, eight}, review, "loop_maximum_changed", "cannot be compared"},
        {"mixed", {64, 3, 48, 100, eight}, {12, 3, 0, 50, one}, review, "worse_on_main", "runs 50.00% of its threads"},
        {"one lower, one higher", {64, 3, 0, 100, two}, {30, 3, 0, 100, crossed}, review, "loop_maximum_changed", "8 and 4 turns before, 16 and 2 turns after"},
        {"a loop less", {64, 3, 0, 100, eight}, {12, 3, 0, 100, Loops{}}, review, "loop_maximum_changed", "8 turns before, no such loop after"},
        {"the same loop, its maximum unknown", {64, 3, 0, 100, unknown}, {40, 3, 0, 100, unknown}, keep, "cheaper", "64.00 to 40.00"},
        {"another loop, its maximum unknown", {64, 3, 0, 100, unknown}, {40, 3, 0, 100, other}, review, "loop_maximum_changed", "what ends its loops changed"},
        {"a version nobody read", {64, 3, 0, 100, std::nullopt}, {40, 3, 0, 100, Loops{}}, review, "loop_maximum_changed", "cannot be compared"},
    };
    const auto costOf = [](const Numbers& n) {
        ShaderStageCost cost = stageCost(n.cycles, n.cycles, n.spill, n.occupancy);
        cost.programs.front().units.front().shortest = n.cheapest;
        cost.loops = n.loops;
        return cost;
    };
    for (const TurnsCase& c : cases) {
        ShaderCompareReport report = spriteFix();
        const ShaderStageCost before = costOf(c.before), after = costOf(c.after);
        report.costs[0] = compareCost("Mali-G57", CostStage::Fragment, 0, &before, &after);
        decide(report);
        EXPECT_EQ(report.verdict, c.verdict) << c.name << ": " << verdictText(report);
        EXPECT_TRUE(hasCode(report, c.code)) << c.name << ": " << verdictText(report);
        EXPECT_NE(verdictText(report).find(c.text), std::string::npos) << c.name << ": " << verdictText(report);
        // whatever the count fell by, no reason sells it
        EXPECT_EQ(hasCode(report, "cheaper"), c.verdict == keep) << c.name << ": " << verdictText(report);
        EXPECT_EQ(toJson(report)["costs"][0].value("cycles_comparable", true), c.verdict == keep) << c.name;
        // a percentage only for the same maximum, and for more cycles in fewer turns
        const CompareCost& cost = report.costs[0];
        EXPECT_EQ(changeText(cost).find("not comparable") != 0, c.verdict == keep || cost.costWorse) << c.name << ": " << changeText(cost);
    }

    // a vertex shader's loops leave a cheaper pixel to a person too
    ShaderCompareReport report = spriteFix();
    const ShaderStageCost before = costOf({20, 3, 0, 100, eight}), after = costOf({5, 3, 0, 100, one});
    report.costs[1] = compareCost("Mali-G57", CostStage::Vertex, 0, &before, &after);
    decide(report);
    EXPECT_EQ(report.verdict, review) << verdictText(report);
    EXPECT_NE(verdictText(report).find("The cycles of Mali-G57 vertex cannot be compared"), std::string::npos) << verdictText(report);
    EXPECT_NE(verdictText(report).find("Mali-G57: 1.50 to 0.75 cycles"), std::string::npos) << verdictText(report);
}

TEST(ShaderCompare, TheSamePixelCostMayGainInTheVertexShader) {
    ShaderCompareReport report = spriteFix();
    report.costs[0].after = 1.5;
    report.costs[1].after = 1.0;
    decide(report);
    EXPECT_EQ(report.verdict, CompareVerdict::Keep) << verdictText(report);
}

TEST(ShaderCompare, CostsCompareOnOneBasisAndUnknownIsNotZero) {
    const ShaderStageCost before = stageCost(1.0, 5.0, 0.0, 100.0), loop = stageCost(std::nullopt, 4.0, 16.0, 50.0);
    const CompareCost mixed = compareCost("Mali-G57", CostStage::Fragment, 0, &before, &loop);
    EXPECT_EQ(mixed.basis, CostBasis::Total);
    EXPECT_EQ(mixed.before, 5.0) << "the longest path of one is never compared with all the code of the other";
    EXPECT_FALSE(mixed.costWorse);
    EXPECT_TRUE(mixed.spillWorse);
    EXPECT_TRUE(mixed.occupancyWorse);

    const ShaderStageCost close = stageCost(1.009, 5.0, 0.0, 100.0), over = stageCost(1.011, 5.0, 0.0, 100.0);
    EXPECT_FALSE(compareCost("", CostStage::Fragment, 0, &before, &close).worse()) << "within 1%";
    EXPECT_TRUE(compareCost("", CostStage::Fragment, 0, &before, &over).costWorse);
    EXPECT_FALSE(compareCost("", CostStage::Fragment, 0, &before, nullptr).after.has_value());

    ShaderStageCost dear = stageCost(442.0, 500.0, 0.0, 100.0), cheap = dear;
    dear.programs[0].units[0].shortest = 18.0;
    EXPECT_FALSE(cheapestBetter(compareCost("", CostStage::Fragment, 0, &dear, &cheap))) << "unknown is no gain";
    cheap.programs[0].units[0].shortest = 10.0;
    EXPECT_TRUE(cheapestBetter(compareCost("", CostStage::Fragment, 0, &dear, &cheap)));
}

TEST(ShaderCompare, IdenticalAllowsOneStepAndTheNoise) {
    const FloatImage base = picture(0.5f, 0.25f, 0.75f);
    const ImageDifference none = compareImages(base, base, false);
    FloatImage step = base, more = base;
    step.rgba[40] += 1.0f / 255.0f;
    more.rgba[41] += 2.0f / 255.0f;
    EXPECT_TRUE(withinTolerance(compareImages(base, step, false), none, ImageTolerance::Identical));
    const ImageDifference two = compareImages(base, more, false);
    EXPECT_FALSE(withinTolerance(two, none, ImageTolerance::Identical));
    EXPECT_EQ(two.x, 10);
    EXPECT_TRUE(withinTolerance(two, two, ImageTolerance::Identical)) << "no more than the setup itself differs";
}

TEST(ShaderCompare, NanAndInfinityAlwaysFail) {
    const FloatImage base = picture(0.5f, 0.5f, 0.5f);
    for (float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        FloatImage broken = base;
        broken.rgba[101] = bad;
        const ImageDifference both = compareImages(broken, broken, true);
        EXPECT_FALSE(both.comparable);
        EXPECT_FALSE(both.problem.empty());
        for (ImageTolerance tolerance : {ImageTolerance::Identical, ImageTolerance::Similar})
            EXPECT_FALSE(withinTolerance(both, both, tolerance)) << "even where both versions have it";
    }
    EXPECT_FALSE(compareImages(base, picture(0.5f, 0.5f, 0.5f, 32), false).comparable);
}

TEST(ShaderCompare, SimilarForgivesNoiseAndNotASmallBrokenArea) {
    FloatImage base = picture(0.4f, 0.5f, 0.6f, 128), grain = base, hole = base;
    for (size_t i = 0; i < grain.rgba.size(); i += 4) grain.rgba[i + (i / 4) % 3] += (i / 4) % 2 ? 3.0f / 255.0f : -3.0f / 255.0f;
    for (int y = 60; y < 66; y++)
        for (int x = 60; x < 66; x++)
            for (int c = 0; c < 3; c++) hole.rgba[(static_cast<size_t>(y) * 128 + x) * 4 + c] = c == 0 ? 1.0f : 0.0f;
    const ImageDifference none = compareImages(base, base, true), small = compareImages(base, grain, true), broken = compareImages(base, hole, true);
    EXPECT_EQ(none.flipMean, 0.0);
    EXPECT_FALSE(withinTolerance(small, none, ImageTolerance::Identical));
    EXPECT_TRUE(withinTolerance(small, none, ImageTolerance::Similar)) << small.flipMean << " " << small.flipP99 << " " << small.flipPeak;
    EXPECT_LT(broken.flipMean, kSimilarMean) << "its mean hides it";
    EXPECT_FALSE(withinTolerance(broken, none, ImageTolerance::Similar)) << broken.flipPeak;
}

// The paper's own anchors: nothing between equal pictures, the largest of all between black and white
TEST(ShaderCompare, FlipIsZeroToOne) {
    const std::vector<float> opposite = flipMap(picture(0.0f, 0.0f, 0.0f), picture(1.0f, 1.0f, 1.0f));
    ASSERT_EQ(opposite.size(), 64u * 64u);
    EXPECT_GT(opposite[32 * 64 + 32], 0.9f);
    EXPECT_LE(*std::max_element(opposite.begin(), opposite.end()), 1.0f + 1e-5f);
    const float hue = flipMap(picture(0.8f, 0.3f, 0.3f), picture(0.3f, 0.8f, 0.3f))[32 * 64 + 32];
    const float shade = flipMap(picture(0.8f, 0.3f, 0.3f), picture(0.76f, 0.3f, 0.3f))[32 * 64 + 32];
    EXPECT_GT(hue, shade * 3.0f);
}

TEST(ShaderCompare, AShaderThatDrawsNothingStillCompiles) {
    ShaderKey key;
    std::string error;
    ASSERT_TRUE(ShaderPool::parseShaderSpec("mesh:Ult,Uv1,Vc4,Txr", key, &error)) << error;
    ShaderData data;
    ASSERT_TRUE(ShaderVariantCompiler::compile(key, ShaderBackend::GLCore, nullptr, data, &error, nullptr, {}, {},
                                               [](ShaderStageType, std::vector<uint32_t>& spirv, std::string&) { return drawNothing(spirv); })) << error;
    for (const ShaderStage& stage : data.stages)
        EXPECT_EQ(stage.source.find("discard") != std::string::npos, stage.type == ShaderStageType::FRAGMENT);
}

// The random values of the preview: a version that lacks a property is still given the other one's for the rest
TEST(ShaderCompare, RandomValuesGoByName) {
    const auto speedWith = [](const std::string& other) {
        ShaderManifests::setDrawnFork("shaders/valued", [other](const std::string& path, std::string& content) {
            content = "#version 450\n// @shader mesh\n" + other + "// @property speed range(0, 1) 0.5 \"Speed\"\nvoid main() {}\n";
            return path == "shaders/valued.frag";
        });
        const ShaderManifests::DrawnScope drawing;
        Material material;
        randomizeMaterial(material, "shaders/valued", 7);
        return ShaderUniforms::get(material.shaderParams, "speed").x;
    };
    const float before = speedWith("// @property scale range(0, 1) 0.5 \"Scale\"\n"), after = speedWith("");
    ShaderManifests::setDrawnFork("shaders/valued", nullptr);
    EXPECT_NE(before, 0.0f);
    EXPECT_FLOAT_EQ(before, after);
}

// The jobs of an editor's last 50 calls stay listed: a comparison holds two pictures of the size of the Game view
TEST(ShaderCompare, AFinishedJobKeepsNoPictures) {
    mcp::McpJobs jobs;
    const mcp::JobPtr job = jobs.create("shader_compare", "Comparing");
    ShaderCompareRequest request;
    request.shaders = {ShaderPool::getShaderKey(ShaderType::MESH, 0, ShaderPool::registerCustomShader("shaders/kept"))};
    request.compareTo = "s000000000000";
    request.view = CompareView::None;
    std::shared_ptr<ShaderComparison> comparison = ShaderComparison::start(nullptr, request);
    ASSERT_FALSE(comparison->done()) << comparison->report().error;
    mcp::followComparison(job, comparison, [](mcp::McpJob& ended, const ShaderCompareReport& report) { ended.fail(report.error); });
    const std::weak_ptr<ShaderComparison> alive = comparison;
    comparison.reset();
    ASSERT_FALSE(alive.expired()) << "it runs on its own";

    job->requestCancel();
    EXPECT_TRUE(job->finished());
    EXPECT_EQ(jobs.list().size(), 1u);
    EXPECT_TRUE(alive.expired()) << "the listed job keeps it";
}

}
