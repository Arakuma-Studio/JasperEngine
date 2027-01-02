// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The cycle limits and the baseline (docs/specs/S108-shader-cost.md R42-R45; AC21, AC22) with a fake malioc: what is
// over, what is met, what cannot be checked, and that nothing starts without a limit.

#include "shadercost/ShaderCostBudget.h"

#include "Project.h"
#include "TempDir.h"
#include "asset/AssetTypes.h"
#include "command/type/CreateEntityCmd.h"
#include "component/PointsComponent.h"
#include "device/Device.h"
#include "jobs/JobSystem.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "shadercost/ShaderCostBaseline.h"
#include "shadercost/ShaderCostCheck.h"
#include "support/EditorTestSupport.h"
#include "support/ExporterTestAccess.h"
#include "support/PosixCompat.h"
#include "support/QueuedEditorHost.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace ShaderCostBudgetTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

namespace {

    ShaderStageCost fragmentCost(const std::string& gpu, std::optional<double> longest, std::optional<double> total) {
        ShaderStageCost cost;
        cost.stage = CostStage::Fragment;
        cost.gpu = gpu;
        cost.tool = "Mali Offline Compiler";
        HardwareUnit unit;
        unit.id = "texture";
        unit.label = "texture samples";
        unit.shortest = unit.longest = longest;
        unit.total = total;
        cost.programs.push_back({"Main", {unit}, {}});
        return cost;
    }

    struct Drawn {
        std::optional<double> fragments;
        std::optional<double> cycles;
        bool bounded = true;    // malioc knows its longest path
    };

    struct Scene1 {
        ShaderTargets targets;
        ShaderCostReport report;

        explicit Scene1(const std::vector<Drawn>& shaders, double pixels = 1000.0) {
            targets.framePixels = pixels;
            if (pixels == 0.0) targets.frameError = "There is no graphics device.";
            for (const Drawn& item : shaders) {
                DrawnShader drawn;
                drawn.key = ShaderPool::getShaderKey(ShaderType::MESH, targets.shaders.size());
                if (pixels > 0.0) drawn.fragments = item.fragments;
                if (!drawn.fragments) drawn.uncounted = "this kind of draw is not counted";
                targets.shaders.push_back(drawn);
                ShaderCostEntry entry;
                entry.key = drawn.key;
                if (item.cycles) entry.costs = {fragmentCost("Mali-G57", item.bounded ? item.cycles : std::nullopt, item.cycles)};
                else entry.failures = {{"Mali-G57", CostStage::Fragment, {CostErrorKind::Timeout, "it took too long."}}};
                report.shaders.push_back(entry);
            }
        }

        BudgetCheck check(double maxShader, double maxFrame) const {
            TargetGpu gpu{"Mali-G57", true};
            gpu.maxShaderCycles = maxShader;
            gpu.maxFrameCycles = maxFrame;
            const std::vector<BudgetCheck> checks = checkBudgets({gpu}, targets, report);
            EXPECT_EQ(checks.size(), 1u);
            return checks.empty() ? BudgetCheck() : checks.front();
        }
    };

    bool contains(const std::string& text, const std::string& part) {
        return text.find(part) != std::string::npos;
    }

}

TEST(ShaderCostBudget, TheWorstShaderAgainstItsLimit) {
    const Scene1 scene({{100.0, 3.0}, {100.0, 9.0}, {0.0, 12.0}});
    const BudgetCheck over = scene.check(8.0, 0.0);
    EXPECT_EQ(over.state, BudgetState::Over);
    EXPECT_EQ(over.value, 12.0);
    ASSERT_EQ(over.shaders.size(), 2u) << "every shader over it, the worst first";
    EXPECT_EQ(over.shaders[0].shader, 2u);
    EXPECT_EQ(over.shaders[1].cycles, 9.0);
    const BudgetCheck met = scene.check(12.0, 0.0);
    EXPECT_EQ(met.state, BudgetState::Within) << "the limit itself is allowed";
    EXPECT_EQ(met.shaders.size(), 1u);

    // one that could not be measured is no pass, and hides no failure
    const Scene1 failed({{100.0, 3.0}, {100.0, std::nullopt}});
    const BudgetCheck unknown = failed.check(8.0, 0.0);
    EXPECT_EQ(unknown.state, BudgetState::Unchecked);
    EXPECT_TRUE(contains(unknown.problem, "it took too long)")) << unknown.problem;
    EXPECT_EQ(failed.check(2.0, 0.0).state, BudgetState::Over);
    EXPECT_EQ(failed.check(2.0, 0.0).unknown.size(), 1u);

    // no device counts no frame: this limit needs none
    EXPECT_EQ(Scene1({{std::nullopt, 9.0}}, 0.0).check(8.0, 0.0).state, BudgetState::Over);
}

TEST(ShaderCostBudget, TheFrameAgainstItsLimit) {
    // 1000 pixels: 2000 x 2 + 100 x 10 = 5 cycles each
    const Scene1 scene({{100.0, 10.0}, {2000.0, 2.0}, {0.0, 90.0}});
    EXPECT_EQ(scene.check(0.0, 5.0).state, BudgetState::Within);
    const BudgetCheck over = scene.check(0.0, 4.0);
    EXPECT_EQ(over.state, BudgetState::Over);
    EXPECT_EQ(over.value, 5.0);
    ASSERT_EQ(over.shaders.size(), 2u) << "what shades nothing has no part";
    EXPECT_EQ(over.shaders[0].shader, 1u);
    EXPECT_EQ(over.shaders[0].share, 0.8);

    // unknown pixels are never zero: said beside a met limit, and no help when what is known is over it
    const Scene1 uncounted({{1000.0, 3.0}, {std::nullopt, 2.0}});
    const BudgetCheck met = uncounted.check(0.0, 4.0);
    EXPECT_EQ(met.state, BudgetState::Within);
    ASSERT_EQ(met.unknown.size(), 1u);
    EXPECT_TRUE(contains(met.unknown[0], "this kind of draw is not counted")) << met.unknown[0];
    EXPECT_EQ(uncounted.check(0.0, 2.0).state, BudgetState::Over);

    // a drawn shader with no cost, and no frame at all: no pass
    EXPECT_EQ(Scene1({{1000.0, 3.0}, {10.0, std::nullopt}}).check(0.0, 4.0).state, BudgetState::Unchecked);
    EXPECT_EQ(Scene1({{0.0, std::nullopt}, {10.0, 1.0}}).check(0.0, 4.0).state, BudgetState::Within) << "what shades nothing costs nothing";
    const BudgetCheck none = Scene1({{std::nullopt, 3.0}}, 0.0).check(0.0, 4.0);
    EXPECT_EQ(none.state, BudgetState::Unchecked);
    EXPECT_TRUE(contains(none.problem, "There is no graphics device")) << none.problem;
    EXPECT_FALSE(none.value);
}

TEST(ShaderCostBudget, UnlistedShadersAndTotalsAreSaid) {
    Scene1 scene({{1000.0, 3.0, false}});
    scene.targets.unlisted = {"Title Art is not listed."};
    SceneBudget budget;
    budget.targets = scene.targets;
    budget.subjects = {{"shaders/Loop", "shaders/Loop.frag", "Rock", NULL_ENTITY, 1}};
    for (const auto& [shader, frame] : {std::pair<double, double>{2.0, 0.0}, {4.0, 0.0}, {0.0, 2.0}, {0.0, 4.0}}) {
        const BudgetCheck check = scene.check(shader, frame);
        EXPECT_EQ(check.unknown, std::vector<std::string>{"Title Art is not listed"});
        EXPECT_TRUE(contains(checkText(budget, check), "all of ")) << "its longest path has no bound: " << checkText(budget, check);
    }
}

// A limit is of the worst case, so a cost counted at a loop's maximum fails it, and its text says "at most"
TEST(ShaderCostBudget, ALoopAtItsMaximumFailsTheLimitAndIsSaid) {
    Scene1 scene({{1000.0, 9.0}, {1000.0, 1.0}});
    scene.report.shaders[0].costs[0].loops = {{LoopCount::Uniform, 64}};
    scene.report.shaders[1].costs[0].loops = {{LoopCount::Constant, 4}};
    SceneBudget budget;
    budget.name = "Level";
    budget.targets = scene.targets;
    budget.subjects = {{"shaders/March", "shaders/March.frag", "Fog", NULL_ENTITY, 1}, {"shaders/Rock", "shaders/Rock.frag", "Rock", NULL_ENTITY, 1}};
    const auto said = [&budget](const BudgetCheck& check, BudgetState state) {
        EXPECT_EQ(check.state, state);
        BudgetReport report;
        report.limits = true;
        report.scenes = {budget};
        report.scenes[0].checks = {check};
        const std::vector<BudgetFinding> findings = budgetFindings(report);
        return findings.empty() ? std::string() : findings[0].text;
    };
    const std::string loops = ", with the loops of shaders/March at the most turns they can take";
    EXPECT_EQ(said(scene.check(6.0, 0.0), BudgetState::Over),
              "max_shader_cycles on Mali-G57: shaders/March costs at most 9.00 cycles a pixel, the limit is 6 (+50%), drawn by Fog in Level");
    EXPECT_EQ(said(scene.check(12.0, 0.0), BudgetState::Within),
              "max_shader_cycles on Mali-G57: the costliest is shaders/March, at most 9.00 of 12 cycles a pixel, in Level");
    EXPECT_EQ(said(scene.check(0.0, 5.0), BudgetState::Over),
              "max_frame_cycles on Mali-G57: at most 10.00 cycles per screen pixel, the limit is 5 (+100%)" + loops +
                  ", in Level, most of it shaders/March (90%), shaders/Rock (10%)");

    // draws that are not counted would add to it
    scene.targets.unlisted = {"Title Art is not listed."};
    const std::string both = checkText(budget, scene.check(0.0, 5.0));
    EXPECT_TRUE(contains(both, ": 10.00 cycles") && contains(both, loops)) << both;
    scene.report.shaders[0].costs[0].loops = {{LoopCount::Constant, 64}};
    const std::string least = checkText(budget, scene.check(0.0, 5.0));
    EXPECT_TRUE(contains(least, ": at least 10.00 cycles") && !contains(least, "turns")) << least;
}

TEST(ShaderCostBaseline, RisesOverTheTolerance) {
    const auto baseline = [](double cycles) {
        ShaderCostBaseline made;
        made.toolVersion = "2026.7.0";
        made.tiers["Mali-G57"] = "low";
        made.shaders["mesh:Ult"]["Mali-G57"] = {cycles, cycles * 2.0};
        return made;
    };
    const ShaderCostBaseline before = baseline(10.0);
    const auto rises = [&](const ShaderCostBaseline& now, double tolerance = kDefaultMaxRegression) { return compareBaseline(before, now, tolerance).rises.size(); };
    EXPECT_EQ(rises(baseline(10.6)), 1u) << "6%";
    EXPECT_EQ(rises(baseline(10.4)), 0u) << "4%";
    EXPECT_EQ(rises(baseline(10.5)), 0u) << "the tolerance itself";
    EXPECT_EQ(rises(baseline(10.4), 3.0), 1u);
    EXPECT_EQ(rises(baseline(5.0)), 0u);

    ShaderCostBaseline other = baseline(99.0);
    other.toolVersion = "2026.8.0";
    const BaselineComparison foreign = compareBaseline(before, other, 5.0);
    EXPECT_FALSE(foreign.comparable);
    EXPECT_TRUE(foreign.rises.empty()) << "another malioc counts otherwise";
    other = baseline(99.0);
    other.tiers["Mali-G57"] = "medium";
    const BaselineComparison tier = compareBaseline(before, other, 5.0);
    EXPECT_TRUE(tier.rises.empty()) << "another tier draws other variants";
    EXPECT_EQ(tier.compared, 0u);
    EXPECT_EQ(tier.otherTiers, std::vector<std::string>{"Mali-G57 (medium, low in the baseline)"});

    // a loop malioc cannot bound now: all of the code against all of the code, 20 before
    ShaderCostBaseline loop = before;
    loop.shaders["mesh:Ult"]["Mali-G57"] = {std::nullopt, 20.4};
    EXPECT_EQ(rises(loop), 0u);
    loop.shaders["mesh:Ult"]["Mali-G57"] = {std::nullopt, 24.0};
    const BaselineComparison totals = compareBaseline(before, loop, 5.0);
    ASSERT_EQ(totals.rises.size(), 1u);
    EXPECT_EQ(totals.rises[0].basis, CostBasis::Total);
    EXPECT_NEAR(totals.rises[0].percent(), 20.0, 1e-9);

    ShaderCostBaseline renamed;
    renamed.toolVersion = before.toolVersion;
    renamed.tiers = {{"Mali-G57", "low"}, {"Mali-G52", "low"}};
    renamed.shaders["mesh:Uv1"] = {{"Mali-G57", {90.0, 90.0}}, {"Mali-G52", {1.0, 1.0}}};
    const BaselineComparison changed = compareBaseline(before, renamed, 5.0);
    EXPECT_TRUE(changed.rises.empty());
    EXPECT_EQ(changed.added, std::vector<std::string>{"mesh:Uv1"});
    EXPECT_EQ(changed.gone, std::vector<std::string>{"mesh:Ult"});
    EXPECT_EQ(changed.newGpus, std::vector<std::string>{"Mali-G52"});
    EXPECT_EQ(compareBaseline(renamed, baseline(1.0), 5.0).goneGpus, std::vector<std::string>{"Mali-G52"});

    // no cost of the same kind on both sides: said, never a silent pass
    ShaderCostBaseline bounded = before;
    bounded.shaders["mesh:Ult"]["Mali-G57"] = {10.0, std::nullopt};
    const BaselineComparison unlike = compareBaseline(bounded, loop, 5.0);
    EXPECT_TRUE(unlike.rises.empty());
    EXPECT_EQ(unlike.uncompared, std::vector<std::string>{"mesh:Ult on Mali-G57"});
    ShaderCostBaseline partial = renamed;
    partial.shaders["mesh:Ult"]["Mali-G52"] = {1.0, 1.0};
    EXPECT_EQ(compareBaseline(renamed, partial, 5.0).uncompared, std::vector<std::string>());
    partial.shaders["mesh:Uv1"].erase("Mali-G57");
    partial.tiers.erase("Mali-G57");
    EXPECT_EQ(compareBaseline(renamed, partial, 5.0).goneGpus, std::vector<std::string>{"Mali-G57"});
    partial.shaders["mesh:Ult"]["Mali-G57"] = {1.0, 1.0};
    partial.tiers["Mali-G57"] = "low";
    const BaselineComparison some = compareBaseline(renamed, partial, 5.0);
    EXPECT_EQ(some.gone, std::vector<std::string>{"mesh:Uv1 on Mali-G57"});
    EXPECT_EQ(some.added, std::vector<std::string>{"mesh:Ult"});
    EXPECT_EQ(some.compared, 1u) << "mesh:Uv1 on Mali-G52";
}

TEST(ShaderCostBaseline, TextIsStableAndReadBack) {
    ShaderCostBaseline baseline;
    baseline.tool = "Mali Offline Compiler";
    baseline.toolVersion = "2026.7.0";
    EXPECT_EQ(baselineText(baseline), "{\n  \"version\": 1,\n  \"tool\": \"Mali Offline Compiler\",\n  \"tool_version\": \"2026.7.0\",\n"
                                      "  \"unit\": \"cycles per pixel, fragment stage\",\n  \"tiers\": {},\n  \"shaders\": {}\n}\n");
    baseline.tiers = {{"Mali-G57", "low"}, {"Mali-G52", "low"}};
    baseline.shaders["mesh:Uv1"]["Mali-G57"] = {std::nullopt, 2.5};
    baseline.shaders["mesh:Ult"] = {{"Mali-G57", {1.5, 1.75}}, {"Mali-G52", {3.0, 3.0}}};
    const std::string text = baselineText(baseline);
    EXPECT_TRUE(contains(text, "  \"tiers\": {\"Mali-G52\": \"low\", \"Mali-G57\": \"low\"},\n")) << text;
    EXPECT_TRUE(contains(text, "    \"mesh:Ult\": {\"Mali-G52\": {\"longest\": 3.0, \"total\": 3.0}, \"Mali-G57\": {\"longest\": 1.5, \"total\": 1.75}},\n"
                               "    \"mesh:Uv1\": {\"Mali-G57\": {\"longest\": null, \"total\": 2.5}}\n")) << text;
    ShaderCostBaseline read;
    std::string error;
    ASSERT_TRUE(parseBaseline(text, read, error)) << error;
    EXPECT_EQ(read, baseline);
    for (const char* damaged : {"", "[]", "{\"version\": 2, \"tool_version\": \"1\", \"tiers\": {}, \"shaders\": {}}", "{\"version\": 1, \"shaders\": {}}",
                                "{\"version\": 1, \"tool_version\": \"1\", \"shaders\": {}}",
                                "{\"version\": 1, \"tool_version\": \"1\", \"tiers\": {}, \"shaders\": {\"a\": {\"Mali-G57\": {\"longest\": 3}}}}",
                                "{\"version\": 1, \"tool_version\": \"1\", \"tiers\": {\"Mali-G57\": \"low\"}, \"shaders\": {\"a\": {\"Mali-G57\": {\"longest\": \"3\"}}}}",
                                "{\"version\": 1, \"tool_version\": \"1\", \"tiers\": {\"Mali-G57\": \"low\"}, \"shaders\": {\"a\": {\"Mali-G57\": {}}}}"}) {
        EXPECT_FALSE(parseBaseline(damaged, read, error)) << damaged;
        EXPECT_FALSE(error.empty());
        EXPECT_TRUE(read.shaders.empty()) << "nothing of a damaged file is used";
    }

    // the project's, not an asset of it
    EXPECT_TRUE(AssetTypes::isExcludedFile(kBaselineFile));
    EXPECT_FALSE(AssetTypes::isExcludedFile(fs::path("data") / kBaselineFile));
}

namespace {

    struct BudgetTool {
        std::atomic<bool> installed{true};
        std::atomic<int> looks{0};
        std::atomic<int> runs{0};
        std::string version = "2026.7.0";
        fs::path program;
    };

    // Its cost is the number the source ends with
    class BudgetProvider : public ShaderCostProvider {
    public:
        explicit BudgetProvider(BudgetTool& tool): tool(tool) {}

        ToolDetection find(const ToolSearch&) override {
            // the real one starts malioc
            EXPECT_FALSE(jobs::isMainThread());
            tool.looks++;
            ToolDetection detection;
            if (tool.installed) detection.install = ToolInstall{tool.program, "path", tool.version, "1"};
            else detection.problem = "not installed";
            return detection;
        }
        bool listGpus(const ToolInstall&, std::vector<std::string>& gpus, CostError&) override {
            gpus = {"Mali-G52", "Mali-G57", "Mali-G615"};
            return true;
        }
        bool analyze(const ToolInstall& install, CostStage stage, const std::string& source, const std::string& gpu, const jobs::CancelToken*,
                     ShaderStageCost& cost, CostError&) override {
            EXPECT_FALSE(jobs::isMainThread());
            tool.runs++;
            const double cycles = std::stod(source.substr(source.rfind(' ')));
            cost = fragmentCost(gpu, cycles, cycles);
            cost.stage = stage;
            cost.toolVersion = install.version;
            return true;
        }

    private:
        BudgetTool& tool;
    };

    class ShaderCostBudgetRunTest : public ::testing::Test {
    protected:
        void SetUp() override {
            editor::test::ensureEngine();
            ASSERT_TRUE(jobs::isMainThread()) << "as the command line is";
            tool.program = dir.write("bin/malioc", "program");
            fs::create_directories(dir.path() / "game" / "assets");
            dir.write("game/project.yaml", "name: budget\nassetsDir: assets\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path() / "game", false));
            std::string error;
            scene = project.createSceneNow("Level", SceneType::SCENE_3D, "Level.scene", false, UnsavedChoice::Discard, &error);
            ASSERT_NE(project.getScene(scene), nullptr) << error;
            service = std::make_unique<ShaderCostService>(std::make_unique<BudgetProvider>(tool), [this](ShaderKey key, Project*, const SpirvLoopReader&) {
                ShaderData data;
                for (ShaderStageType type : {ShaderStageType::VERTEX, ShaderStageType::FRAGMENT}) {
                    ShaderStage stage;
                    stage.type = type;
                    stage.source = "source " + std::to_string(key.properties) + " " + std::to_string(cycles);
                    data.stages.push_back(stage);
                }
                return data;
            });
        }

        void limit(const std::string& core, double maxShader, double maxFrame) {
            TargetGpu gpu{core, true};
            gpu.maxShaderCycles = maxShader;
            gpu.maxFrameCycles = maxFrame;
            project.settings().setShaderCostGpus({gpu});
        }

        ShaderCostCheckRun check(bool update = false, std::optional<double> maxRegression = std::nullopt) {
            ShaderCostCheckOptions options;
            options.updateBaseline = update;
            options.maxRegression = maxRegression;
            return checkShaderCost(&project, options, *service);
        }

        void lookAgain() {
            std::thread([this]() { service->lookNow(ShaderCostService::searchFor(&project), true); }).join();
        }

        // "error shader-over-budget", sorted
        static std::vector<std::string> codes(const ShaderCostCheckRun& run) {
            std::vector<std::string> codes;
            for (const ProjectChecks::Finding& finding : run.findings) codes.push_back(finding.severity + " " + finding.code);
            std::sort(codes.begin(), codes.end());
            codes.erase(std::unique(codes.begin(), codes.end()), codes.end());
            return codes;
        }

        jasperengine::test::TempDir dir;
        BudgetTool tool;
        double cycles = 10.0;
        Project project;
        uint32_t scene = 0;
        std::unique_ptr<ShaderCostService> service;
    };

    using Codes = std::vector<std::string>;

    // JASPER_MALIOC set to nothing, or to a program; as it was afterwards
    struct NoMalioc {
        std::optional<std::string> before;
        explicit NoMalioc(const std::string& program = "") {
            if (const char* value = std::getenv("JASPER_MALIOC")) before = value;
            setenv("JASPER_MALIOC", program.c_str(), 1);
        }
        ~NoMalioc() {
            if (before) setenv("JASPER_MALIOC", before->c_str(), 1);
            else unsetenv("JASPER_MALIOC");
        }
    };

}

// AC21: exceeded, met, unset, and set without malioc
TEST_F(ShaderCostBudgetRunTest, ExceededMetUnsetAndUncheckable) {
    EXPECT_EQ(codes(check()), Codes{"info shader-cost-skipped"});
    EXPECT_EQ(tool.looks, 0) << "without a limit and a baseline nothing starts";
    EXPECT_EQ(tool.runs, 0);

    limit("Mali-G57", 8.0, 0.0);
    const ShaderCostCheckRun over = check();
    EXPECT_EQ(codes(over), Codes{"error shader-over-budget"});
    EXPECT_GT(over.shaders, 0u);
    ASSERT_FALSE(over.findings.empty());
    EXPECT_TRUE(contains(over.findings[0].message, "costs 10.00 cycles a pixel, the limit is 8 (+25%), drawn by ")) << over.findings[0].message;
    EXPECT_TRUE(contains(over.findings[0].message, "in Level")) << over.findings[0].message;
    EXPECT_TRUE(contains(over.findings[0].suggestion, "analyze_shader {\"shader\":")) << over.findings[0].suggestion;

    limit("Mali-G57", 11.0, 0.0);
    EXPECT_EQ(codes(check()), Codes{}) << check().findings.front().message;

    // this process has no graphics device: the frame's limit is an error, and the shaders' is still checked
    limit("Mali-G57", 8.0, 5.0);
    const ShaderCostCheckRun both = check();
    EXPECT_EQ(codes(both), (Codes{"error shader-cost-unchecked", "error shader-over-budget"}));
    for (const ProjectChecks::Finding& finding : both.findings)
        if (finding.code == "shader-cost-unchecked") {
            EXPECT_TRUE(contains(finding.message, "max_frame_cycles on Mali-G57 cannot be checked")) << finding.message;
            EXPECT_TRUE(contains(finding.suggestion, "check_render_budgets")) << finding.suggestion;
        }

    tool.installed = false;
    fs::remove(tool.program);
    limit("Mali-G57", 11.0, 0.0);
    const ShaderCostCheckRun missing = check();
    EXPECT_EQ(codes(missing), Codes{"error shader-cost-unchecked"}) << "never a pass";
    EXPECT_TRUE(contains(missing.findings.at(0).suggestion, "shader-cost setup"));
}

TEST_F(ShaderCostBudgetRunTest, AnUnsupportedGpuIsNoPass) {
    TargetGpu dropped{"Mali-G0", false};
    dropped.maxShaderCycles = 100.0;
    TargetGpu main{"Mali-G57", true};
    main.maxShaderCycles = 100.0;
    project.settings().setShaderCostGpus({main, dropped});
    const ShaderCostCheckRun run = check();
    EXPECT_EQ(codes(run), Codes{"error shader-cost-unchecked"});
    ASSERT_EQ(run.findings.size(), 1u);
    EXPECT_TRUE(contains(run.findings[0].message, "Mali-G0")) << run.findings[0].message;
    // without a limit of its own it is only skipped
    dropped.maxShaderCycles = 0.0;
    project.settings().setShaderCostGpus({main, dropped});
    EXPECT_EQ(codes(check()), Codes{});
}

TEST_F(ShaderCostBudgetRunTest, ClosedScenesAreMeasuredAndUnloaded) {
    const uint32_t second = project.createSceneNow("Second", SceneType::SCENE_3D, "Second.scene", true, UnsavedChoice::Discard);
    ASSERT_NE(second, scene);
    ASSERT_NE(project.getScene(scene), nullptr);
    ASSERT_EQ(project.getScene(scene)->scene, nullptr) << "closed";
    limit("Mali-G57", 8.0, 0.0);
    BudgetRequest request;
    request.scenes = buildScenes(&project);
    const BudgetReport report = runBudgets(&project, request, *service);
    ASSERT_EQ(report.scenes.size(), 2u);
    for (const SceneBudget& budget : report.scenes) EXPECT_FALSE(budget.targets.shaders.empty()) << budget.name;
    EXPECT_EQ(project.getScene(scene)->scene, nullptr) << "as it was";
    EXPECT_NE(project.getScene(second)->scene, nullptr);
    // one line for a shader in both scenes
    const std::vector<BudgetFinding> findings = budgetFindings(report);
    ASSERT_FALSE(findings.empty());
    EXPECT_TRUE(contains(findings[0].text, "in Level, Second")) << findings[0].text;

    // nobody can be asked again after a cancel
    request.progress = [](const std::string&) { return false; };
    const BudgetReport cancelled = runBudgets(&project, request, *service);
    EXPECT_TRUE(cancelled.cancelled);
    EXPECT_TRUE(cancelled.scenes.empty());
}

// A phone's tier decides which variants it draws: each GPU's limit is held to its own
TEST_F(ShaderCostBudgetRunTest, EachDeviceTierIsMeasuredForItsGpus) {
    std::vector<TargetGpu> gpus{{"Mali-G57", true}, {"Mali-G615", false}, {"Mali-G52", false}};
    for (TargetGpu& gpu : gpus) gpu.maxShaderCycles = 8.0;
    BudgetRequest request;
    request.scenes = {scene};
    request.gpus = gpus;
    const BudgetReport report = runBudgets(&project, request, *service);
    ASSERT_EQ(report.scenes.size(), 2u);
    const std::vector<std::pair<std::string, std::vector<std::string>>> wanted{{"low", {"Mali-G57", "Mali-G52"}}, {"medium", {"Mali-G615"}}};
    for (size_t i = 0; i < 2; i++) {
        const SceneBudget& budget = report.scenes[i];
        EXPECT_EQ(budget.tier, wanted[i].first);
        ASSERT_TRUE(budget.targets.tier);
        EXPECT_EQ(DeviceNames::tier(budget.targets.tier->tier), wanted[i].first) << "the variants are of that tier";
        ASSERT_EQ(budget.checks.size(), wanted[i].second.size());
        for (size_t c = 0; c < budget.checks.size(); c++) {
            EXPECT_EQ(budget.checks[c].gpu, wanted[i].second[c]);
            EXPECT_EQ(budget.checks[c].tier, wanted[i].first);
            EXPECT_EQ(budget.checks[c].state, BudgetState::Over);
        }
    }

    // a game that plays as another device draws that one's variants: no pass for these phones
    Device::setTier(DeviceTier::High);
    const BudgetReport playing = runBudgets(&project, request, *service);
    Device::resetTier();
    ASSERT_EQ(playing.scenes.size(), 2u);
    for (const SceneBudget& budget : playing.scenes)
        for (const BudgetCheck& budgetCheck : budget.checks) {
            EXPECT_EQ(budgetCheck.state, BudgetState::Unchecked);
            EXPECT_TRUE(contains(budgetCheck.problem, "as a high device")) << budgetCheck.problem;
        }

    // what to call next measures the GPU whose limit it is: alone, analyze_shader shows the main one's variants
    project.settings().setShaderCostGpus({{"Mali-G57", true}, {"Mali-G615", false, 8.0}});
    const ShaderCostCheckRun other = check();
    ASSERT_FALSE(other.findings.empty());
    for (const ProjectChecks::Finding& finding : other.findings)
        EXPECT_TRUE(contains(finding.suggestion, "analyze_shader {\"gpus\":[\"Mali-G615\"],\"shader\":")) << finding.suggestion;
    project.settings().setShaderCostGpus(gpus);

    check(true);
    EXPECT_TRUE(contains(dir.read(std::string("game/") + kBaselineFile), "\"Mali-G57\": \"low\", \"Mali-G615\": \"medium\"")) << dir.read(std::string("game/") + kBaselineFile);
}

TEST_F(ShaderCostBudgetRunTest, ASceneWithoutACameraHasNoFrameOfItsOwn) {
    limit("Mali-G57", 0.0, 5.0);
    const auto unchecked = [this]() {
        std::vector<std::string> texts;
        for (const ProjectChecks::Finding& finding : check().findings)
            if (finding.code == "shader-cost-unchecked") texts.push_back(finding.message);
        return texts;
    };
    const std::vector<std::string> alone = unchecked();
    ASSERT_EQ(alone.size(), 1u) << "no scene has a frame: that is no pass";
    EXPECT_TRUE(contains(alone[0], "The scene has no camera, in Level")) << alone[0];

    const uint32_t second = project.createSceneNow("Second", SceneType::SCENE_3D, "Second.scene", true, UnsavedChoice::Discard);
    ASSERT_TRUE(CreateEntityCmd(&project, second, "Eye", EntityCreationType::CAMERA).execute());
    const std::vector<std::string> beside = unchecked();
    ASSERT_EQ(beside.size(), 1u);
    EXPECT_TRUE(contains(beside[0], ", in Second")) << beside[0];
    EXPECT_FALSE(contains(beside[0], "Level")) << beside[0];
}

// AC22
TEST_F(ShaderCostBudgetRunTest, BaselineInTheProject) {
    const std::string file = std::string("game/") + kBaselineFile;
    EXPECT_EQ(codes(check(false, 3.0)), (Codes{"error shader-baseline-missing", "info shader-cost-skipped"})) << "asked for, and there is none";
    EXPECT_EQ(codes(check(true)), Codes{"info shader-cost-skipped"});
    const std::string written = dir.read(file);
    ASSERT_TRUE(contains(written, "\"tool_version\": \"2026.7.0\"")) << written;
    EXPECT_TRUE(contains(written, "\"Mali-G52\": {\"longest\": 10.0, \"total\": 10.0}, \"Mali-G57\"")) << "every GPU of the project: " << written;
    EXPECT_FALSE(contains(written, dir.str())) << "no path of this computer";
    EXPECT_EQ(codes(check()), Codes{"info shader-cost-skipped"});
    check(true);
    EXPECT_EQ(dir.read(file), written) << "the same costs, the same bytes";

    cycles = 10.4;
    EXPECT_EQ(codes(check()), Codes{"info shader-cost-skipped"}) << "4%";
    EXPECT_EQ(codes(check(false, 3.0)), (Codes{"error shader-cost-regression", "info shader-cost-skipped"}));
    cycles = 10.6;
    const ShaderCostCheckRun risen = check();
    EXPECT_EQ(codes(risen), (Codes{"error shader-cost-regression", "info shader-cost-skipped"})) << "6%";
    EXPECT_EQ(dir.read(file), written) << "a check writes nothing";

    // what cannot be compared: another malioc, a variant it does not have
    tool.version = "2026.8.0";
    dir.write("bin/malioc", "another program");
    lookAgain();
    EXPECT_EQ(codes(check()), (Codes{"info shader-cost-skipped", "warning shader-baseline-not-comparable"}));
    tool.version = "2026.7.0";
    lookAgain();
    dir.write(file, "{\"version\": 1, \"tool_version\": \"2026.7.0\", \"tiers\": {\"Mali-G57\": \"low\"}, \"shaders\": {\"mesh:Gone\": {\"Mali-G57\": {\"longest\": 1, \"total\": 1}}}}");
    EXPECT_EQ(codes(check()), (Codes{"info shader-baseline-gone", "info shader-baseline-new", "info shader-cost-skipped"}));
    dir.write(file, "{\"version\": 1");
    EXPECT_EQ(codes(check()), (Codes{"error shader-baseline-invalid", "info shader-cost-skipped"}));

    // nothing is written of what was not measured
    tool.installed = false;
    fs::remove(tool.program);
    EXPECT_EQ(codes(check(true)), (Codes{"error shader-cost-unchecked", "info shader-cost-skipped"}));
    EXPECT_EQ(dir.read(file), "{\"version\": 1");
}

// R45, AC21: malioc turned off stands for what a build machine without it does
TEST_F(ShaderCostBudgetRunTest, BuildAction) {
    const NoMalioc off;
    limit("Mali-G57", 8.0, 0.0);
    const auto build = [this](BudgetAction action, BuildPlatform platform, std::vector<std::string>& warnings, std::string& error) {
        project.settings().setShaderCostBuildAction(action);
        Exporter exporter;
        return ExporterTestAccess::checkShaderBudgets(exporter, &project, platform, warnings, error);
    };
    std::vector<std::string> warnings;
    std::string error;
    const std::shared_ptr<const ShaderCostStatus> before = ShaderCostService::get().status();
    EXPECT_TRUE(build(BudgetAction::Off, BuildPlatform::Android, warnings, error));
    EXPECT_TRUE(build(BudgetAction::Fail, BuildPlatform::Linux, warnings, error)) << "phones' limits stop no desktop build";
    EXPECT_TRUE(warnings.empty());
    EXPECT_EQ(ShaderCostService::get().status(), before) << "off: nobody looked for malioc";

    EXPECT_TRUE(build(BudgetAction::Warn, BuildPlatform::Web, warnings, error)) << error;
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_TRUE(contains(warnings[0], "W-SHADER-BUDGET max_shader_cycles on Mali-G57 cannot be checked: ")) << warnings[0];
    EXPECT_FALSE(build(BudgetAction::Fail, BuildPlatform::Android, warnings, error));
    EXPECT_TRUE(contains(error, "Shader budget: max_shader_cycles on Mali-G57 cannot be checked")) << error;

    project.settings().setShaderCostGpus({});
    EXPECT_TRUE(build(BudgetAction::Fail, BuildPlatform::Android, warnings, error)) << "no limit: skipped";
    EXPECT_TRUE(warnings.empty());
}

// A build of a Build Profile is held to the limits with the variants it ships: the tiers and the GPUs are the
// profile's (red before: the open project's tier was measured, so Fail stopped or passed a build for another's shaders)
TEST_F(ShaderCostBudgetRunTest, ABuildProfilesOwnTiersAreMeasured) {
    limit("Mali-G57", 8.0, 0.0);
    project.settings().setShaderCostBuildAction(BudgetAction::Warn);
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(project);
    DeviceSettings devices = profile->settings().getDeviceSettings();
    devices.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)] = DeviceTier::Medium;
    profile->settings().setDeviceSettings(devices);
    profile->settings().setShaderCostGpus({{"Mali-G615", true, 8.0}});

    BudgetRequest request;
    request.scenes = {scene};
    const auto measured = [&](Project* settings) {
        request.settings = settings;
        const BudgetReport report = runBudgets(&project, request, *service);
        EXPECT_EQ(report.scenes.size(), 1u);
        return report.mainGpu + " " + (report.scenes.empty() ? "" : report.scenes[0].tier + " " + report.scenes[0].problem);
    };
    EXPECT_EQ(measured(nullptr), "Mali-G57 low ");
    EXPECT_EQ(measured(profile.get()), "Mali-G615 medium ");
    EXPECT_FALSE(project.settings().getDeviceSettings().forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)]) << "as it was";

#ifndef _WIN32
    // the export asks for its own: what it says of a game that plays as another device names the profile's tier
    profile->settings().setShaderCostGpus(project.settings().getShaderCostGpus());
    const fs::path program = dir.write("real/malioc", "#!/bin/sh\n"
                                                      "case \"$1\" in\n"
                                                      "--version) echo 'Mali Offline Compiler v2026.7.0 (Build 39474b)' ;;\n"
                                                      "--list) echo '{\"schema\":{\"name\":\"list\",\"version\":0},\"cores\":[{\"core\":\"Mali-G57\",\"apis\":[\"OpenGL ES\"]}]}' ;;\n"
                                                      "esac\n");
    fs::permissions(program, fs::perms::owner_all);
    const NoMalioc fake(program.string());
    Device::setTier(DeviceTier::High);
    for (const auto& [settings, tier] : {std::pair<Project*, std::string>{nullptr, "low"}, {profile.get(), "medium"}}) {
        Exporter exporter;
        std::vector<std::string> warnings;
        std::string error;
        EXPECT_TRUE(ExporterTestAccess::checkShaderBudgets(exporter, &project, BuildPlatform::Android, warnings, error, settings)) << error;
        EXPECT_EQ(warnings.size(), 1u);
        if (!warnings.empty()) {
            EXPECT_TRUE(contains(warnings[0], "phones with this GPU are " + tier + " ones")) << warnings[0];
        }
    }
    // and its own When Over Budget: off, this build is not checked
    profile->settings().setShaderCostBuildAction(BudgetAction::Off);
    Exporter unchecked;
    std::vector<std::string> warnings;
    std::string error;
    EXPECT_TRUE(ExporterTestAccess::checkShaderBudgets(unchecked, &project, BuildPlatform::Android, warnings, error, profile.get())) << error;
    EXPECT_TRUE(warnings.empty());
    Device::resetTier();
#endif
}

namespace {

    // Draws an open scene for the budget, as its pixel count does with a graphics device: the main thread runs nothing
    // for the export after the budget began without the variant the draw loaded being there
    class DrawingHost : public EditorHost {
    public:
        const Exporter* exporter = nullptr;
        PointsComponent* drawn = nullptr;
        uint64_t variant = 0;

        void enqueueMainThreadTask(std::function<void()> task) override {
            if (contains(exporter->getProgress().currentStep, "Mali Offline Compiler")) {
                drawn->loaded = true;
                drawn->shaderProperties = variant;
            }
            task();
        }
    };

}

// The count draws open scenes, and a variant only a drawn scene has makes a build keep the runtime shader compiler
TEST_F(ShaderCostBudgetRunTest, TheBuildIsTheSameWithTheBudgetOnAndOff) {
    const NoMalioc off;
    limit("Mali-G57", 8.0, 8.0);
    SceneProject* open = project.getScene(scene);
    ASSERT_TRUE(CreateEntityCmd(&project, scene, "Dots", EntityCreationType::GAMEOBJECT).execute());
    const Entity dots = open->entities.back();
    open->scene->addComponent<PointsComponent>(dots, PointsComponent());
    PointsComponent& points = open->scene->getComponent<PointsComponent>(dots);

    struct Build {
        std::set<ShaderKey> shaders;
        std::vector<std::string> modules;
        size_t budgetWarnings = 0;
    };
    const auto build = [&](BudgetAction action, const char* folder) {
        project.settings().setShaderCostBuildAction(action);
        points.loaded = false;
        Exporter exporter;
        DrawingHost host;
        host.exporter = &exporter;
        host.drawn = &points;
        host.variant = shaderPropertyBit(0);
        const editor::test::HostScope scope(host);
        Build made;
        made.modules = ExporterTestAccess::compiledModules(exporter, &project, dir.path() / folder, ExportMode::Web);
        made.shaders = ExporterTestAccess::shaderKeys(exporter);
        for (const BuildWarning& warning : exporter.getResult().warnings) made.budgetWarnings += warning.code == "W-SHADER-BUDGET";
        return made;
    };
    const Build without = build(BudgetAction::Off, "off");
    EXPECT_FALSE(points.loaded) << "off: nothing was drawn";
    const Build with = build(BudgetAction::Warn, "warn");
    EXPECT_GT(with.budgetWarnings, 0u) << "the budget ran";
    ASSERT_FALSE(without.shaders.empty());
    EXPECT_EQ(with.shaders, without.shaders);
    EXPECT_EQ(with.modules, without.modules);
    EXPECT_EQ(std::count(with.modules.begin(), with.modules.end(), "runtimeshaders"), 0);

    // that draw is one a list made after it would have
    points.loaded = true;
    points.shaderProperties = shaderPropertyBit(0);
    Exporter after;
    const std::vector<std::string> modules = ExporterTestAccess::compiledModules(after, &project, dir.path() / "after", ExportMode::Web);
    EXPECT_NE(ExporterTestAccess::shaderKeys(after), without.shaders);
    EXPECT_EQ(std::count(modules.begin(), modules.end(), "runtimeshaders"), 1);
    points.loaded = false;
}

}
