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
    };
    for (const Case& test : cases) {
        ShaderCompareReport report = spriteFix();
        test.change(report);
        decide(report);
        EXPECT_EQ(report.verdict, test.verdict) << test.name << ": " << verdictText(report);
        EXPECT_TRUE(hasCode(report, test.code)) << test.name << ": " << verdictText(report);
    }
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
