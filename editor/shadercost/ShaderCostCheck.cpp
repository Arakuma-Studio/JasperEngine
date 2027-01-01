// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostCheck.h"

#include "Project.h"
#include "shadercost/ShaderCostBaseline.h"
#include "shadercost/ShaderCostBudget.h"

#include <cstdio>
#include <filesystem>
#include <set>
#include <system_error>
#include <utility>

namespace jasperengine::editor::shadercost {

namespace {

    constexpr const char* kSetupCommand = "jasperengine-editor shader-cost setup";
    constexpr const char* kUpdateOption = "--update-baseline";

    class Check {
    public:
        Check(Project* project, const ShaderCostCheckOptions& options, ShaderCostService& service): project(project), options(options), service(service) {}

        ShaderCostCheckRun run;

        void all() {
            const std::filesystem::path file = project->getProjectPath() / kBaselineFile;
            std::error_code ec;
            const bool saved = std::filesystem::exists(file, ec);
            ShaderCostBaseline before;
            bool readable = false;
            if (saved && !options.updateBaseline) {
                std::string text, why;
                readable = ProjectChecks::readFile(file, text);
                if (!readable) why = "it cannot be read";
                else readable = parseBaseline(text, before, why);
                if (!readable) add("error", "shader-baseline-invalid", std::string("the baseline is damaged: ") + why, kBaselineFile, rewrite());
            } else if (!saved && !options.updateBaseline && options.maxRegression) {
                add("error", "shader-baseline-missing", std::string("there is no ") + kBaselineFile + " to compare with", "", rewrite());
            }

            BudgetRequest request;
            request.everything = options.updateBaseline || readable;
            request.scenes = buildScenes(project);
            request.progress = [this](const std::string& step) {
                // the same step is told many times
                if (step != lastStep) say(step);
                lastStep = step;
                return true;
            };
            const BudgetReport report = runBudgets(project, request, service);
            std::set<ShaderKey> measured;
            for (const SceneBudget& scene : report.scenes)
                for (const ShaderCostEntry& entry : scene.report.shaders)
                    if (!entry.costs.empty()) measured.insert(entry.key);
            run.shaders = measured.size();

            budgets(report);
            if (request.everything) baseline(report, before, file);
        }

    private:
        Project* project;
        const ShaderCostCheckOptions& options;
        ShaderCostService& service;
        std::string lastStep;

        void say(const std::string& line) {
            if (options.say) options.say("shader cost: " + line);
        }

        void add(const char* severity, const char* code, const std::string& message, const std::string& path = {}, const std::string& suggestion = {}) {
            run.findings.push_back({"shader_cost", path, 0, 0, severity, message, code, suggestion});
        }

        static std::string rewrite() {
            return std::string("check --shader-cost ") + kUpdateOption + " writes it";
        }

        void budgets(const BudgetReport& report) {
            if (!report.limits) {
                add("info", "shader-cost-skipped", "cycle limits skipped: none is set (Project Settings > Quality > Shader Cost, max_shader_cycles and "
                                                   "max_frame_cycles of quality.shader_cost.gpus)");
                return;
            }
            for (const BudgetFinding& finding : budgetFindings(report)) {
                switch (finding.kind) {
                    case BudgetFinding::Kind::Over:
                        add("error", "shader-over-budget", finding.text, finding.file,
                            "analyze_shader " + analyzeArguments(report, finding.shader.empty() ? nlohmann::json{{"scene", finding.scene}} : nlohmann::json{{"shader", finding.shader}}, finding.gpu).dump());
                        break;
                    case BudgetFinding::Kind::Unchecked: add("error", "shader-cost-unchecked", finding.text, finding.file, uncheckedFix(report, finding)); break;
                    case BudgetFinding::Kind::Incomplete: add("info", "shader-cost-incomplete", finding.text, finding.file); break;
                    case BudgetFinding::Kind::Within: say(finding.text); break;
                }
            }
        }

        static std::string uncheckedFix(const BudgetReport& report, const BudgetFinding& finding) {
            if (report.error) return kSetupCommand;
            // an editor with a graphics device counts the frame this process cannot
            if (finding.metric == kFrameCyclesMetric && finding.text.find("were not counted") != std::string::npos)
                return "jasperengine-editor call --project <dir> check_render_budgets --platform mobile --scene " + nlohmann::json(finding.scene.empty() ? "<scene>" : finding.scene).dump();
            return "";
        }

        void baseline(const BudgetReport& report, const ShaderCostBaseline& before, const std::filesystem::path& file) {
            const std::string what = options.updateBaseline ? "the baseline was not written: " : "the baseline cannot be checked: ";
            if (report.error) {
                add("error", "shader-cost-unchecked", what + report.error.message, kBaselineFile, kSetupCommand);
                return;
            }
            ShaderCostBaseline now;
            std::vector<std::string> failed;
            std::set<std::string> seen;
            for (const SceneBudget& scene : report.scenes) {
                addToBaseline(now, scene.report, scene.tier);
                if (!scene.problem.empty()) failed.push_back(scene.name + " (" + scene.problem + ")");
                for (const ShaderCostEntry& entry : scene.report.shaders) {
                    if (!seen.insert(scene.tier + " " + entry.shader).second) continue;   // of these GPUs
                    std::string why = entry.error.message;
                    for (const ShaderCostEntry::Failure& failure : entry.failures)
                        if (why.empty() && failure.stage == CostStage::Fragment) why = failure.gpu + ": " + failure.error.message;
                    for (const ShaderStageCost& cost : entry.costs)
                        if (why.empty() && cost.stage == CostStage::Fragment && !cost.cost()) why = cost.gpu + ": malioc gave no cost for it";
                    if (!why.empty()) failed.push_back(entry.shader + " (" + why + ")");
                }
            }
            if (report.tool) now.toolVersion = report.tool->version;
            if (report.scenes.empty()) failed.push_back("the build has no scene");
            const bool other = !options.updateBaseline && before.toolVersion != now.toolVersion;
            if (!failed.empty() && !other) add("error", "shader-cost-unchecked", what + "not measured: " + namesText(failed), kBaselineFile);

            if (options.updateBaseline) {
                std::string error;
                if (!failed.empty()) return;
                if (writeBaseline(file, now, error)) say(std::string("wrote ") + kBaselineFile + ", " + std::to_string(now.shaders.size()) + " variants");
                else add("error", "shader-cost-unchecked", what + error, kBaselineFile);
                return;
            }
            const double tolerance = options.maxRegression.value_or(kDefaultMaxRegression);
            const BaselineComparison comparison = compareBaseline(before, now, tolerance);
            if (!comparison.comparable) {
                add("warning", "shader-baseline-not-comparable", "not comparable: the baseline is of Mali Offline Compiler " + before.toolVersion + ", this is " +
                    now.toolVersion + ". No shader was compared", kBaselineFile, rewrite());
                return;
            }
            for (const BaselineChange& change : comparison.rises) {
                char text[160];
                std::snprintf(text, sizeof(text), " on %s: %.2f cycles a pixel, %.2f in the baseline (+%.1f%%, over %.6g%%)%s", change.gpu.c_str(), change.now, change.before,
                              change.percent(), tolerance, change.basis == CostBasis::Total ? ", all of its code" : "");
                add("error", "shader-cost-regression", change.shader + text, fileOf(report, change.shader), nextFor(report, change.shader, change.gpu));
            }
            if (!comparison.otherTiers.empty())
                add("warning", "shader-baseline-not-comparable", "not comparable: a device of another tier draws other variants. Not compared: " +
                    namesText(comparison.otherTiers), kBaselineFile, rewrite());
            if (!comparison.newGpus.empty())
                add("info", "shader-baseline-new", "not in the baseline, so nothing was compared on " + namesText(comparison.newGpus), kBaselineFile, rewrite());
            if (!comparison.added.empty())
                add("info", "shader-baseline-new", "not in the baseline, so not compared: " + namesText(comparison.added), kBaselineFile, rewrite());
            if (!comparison.uncompared.empty())
                add("info", "shader-baseline-new", "the baseline has no cost of the same kind, so not compared: " + namesText(comparison.uncompared), kBaselineFile, rewrite());
            if (!comparison.goneGpus.empty())
                add("info", "shader-baseline-gone", "in the baseline, and no target GPU now, so not compared: " + namesText(comparison.goneGpus), kBaselineFile, rewrite());
            if (!comparison.gone.empty() && failed.empty())
                add("info", "shader-baseline-gone", "in the baseline, and drawn by no scene of the build now: " + namesText(comparison.gone), kBaselineFile, rewrite());
            say(std::to_string(comparison.compared) + " costs compared with the baseline");
        }

        static const BudgetSubject* subjectOf(const BudgetReport& report, const std::string& variant) {
            for (const SceneBudget& scene : report.scenes)
                for (size_t i = 0; i < scene.report.shaders.size() && i < scene.subjects.size(); i++)
                    if (scene.report.shaders[i].shader == variant) return &scene.subjects[i];
            return nullptr;
        }

        static std::string fileOf(const BudgetReport& report, const std::string& variant) {
            const BudgetSubject* subject = subjectOf(report, variant);
            return subject ? subject->file : "";
        }

        static std::string nextFor(const BudgetReport& report, const std::string& variant, const std::string& gpu) {
            const BudgetSubject* subject = subjectOf(report, variant);
            return "analyze_shader " + analyzeArguments(report, {{"shader", subject ? subject->name : variant}}, gpu).dump();
        }
    };

}

ShaderCostCheckRun checkShaderCost(Project* project, const ShaderCostCheckOptions& options, ShaderCostService& service) {
    Check check(project, options, service);
    check.all();
    return std::move(check.run);
}

}
