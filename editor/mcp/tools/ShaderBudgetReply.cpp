// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "ShaderBudgetReply.h"

#include "Project.h"
#include "mcp/McpRefs.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace jasperengine::editor::mcp {

using namespace shadercost;

namespace {

    constexpr size_t kShownOffenders = 10;
    constexpr size_t kShownSentences = 4;

    Json analyzeCall(const Json& arguments) {
        return {{"tool", "analyze_shader"}, {"arguments", arguments}};
    }

    double hundredths(double value) {
        return std::round(value * 100.0) / 100.0;
    }

    Json checkJson(const BudgetCheck& check) {
        Json json = {{"metric", check.metric}, {"gpu", check.gpu}, {"limit", check.limit}, {"value", check.value ? Json(hundredths(*check.value)) : Json()},
                     {"status", budgetStateName(check.state)}};
        if (!check.tier.empty()) json["device_tier"] = check.tier;
        if (!check.problem.empty()) json["problem"] = check.problem;
        if (!check.unknown.empty()) json["incomplete"] = check.unknown;
        return json;
    }

    void addOffenders(Project* project, const BudgetReport& report, const SceneBudget& scene, const BudgetCheck& check, Json& offenders) {
        for (const BudgetShader& shader : check.shaders) {
            if (offenders.size() >= kShownOffenders) return;
            const BudgetSubject& subject = scene.subjects[shader.shader];
            const bool known = std::any_of(offenders.begin(), offenders.end(), [&](const Json& o) { return o["shader"] == subject.name && o["gpu"] == check.gpu; });
            if (known) continue;   // a costlier variant of it, or its cost over the other limit
            Json offender = {{"shader", subject.name}, {"gpu", check.gpu}, {"cycles", hundredths(shader.cycles)}, {"basis", basisName(shader.basis)},
                             {"drawn_by", subject.users}, {"next", analyzeCall(analyzeArguments(report, {{"shader", subject.name}}, check.gpu))}};
            if (shader.share) offender["frame_share"] = hundredths(*shader.share);
            SceneProject* open = project->getScene(subject.sceneId);
            if (open && open->scene && subject.entity != NULL_ENTITY) offender["entity"] = McpRefs::entityPath(open, subject.entity);
            offenders.push_back(std::move(offender));
        }
    }

    std::string sentences(const std::vector<std::string>& lines) {
        std::string text;
        for (size_t i = 0; i < lines.size() && i < kShownSentences; i++) text += (i ? ". " : "") + lines[i];
        if (lines.size() > kShownSentences) text += ". " + std::to_string(lines.size() - kShownSentences) + " more in shader_cost.checks";
        return text;
    }

}

ShaderBudgetReply shaderBudgetReply(Project* project, const BudgetReport& report) {
    ShaderBudgetReply reply;
    if (!report.limits) {
        reply.cost = {{"status", "skipped"}};
        reply.passed = "Shader cost skipped: no cycle limit is set (max_shader_cycles, max_frame_cycles of quality.shader_cost.gpus)";
        return reply;
    }
    Json checks = Json::array();
    bool over = false, unchecked = false;
    for (const BudgetCheck& check : report.general) {
        checks.push_back(checkJson(check));
        unchecked = true;
    }
    Json scene;
    Json arguments;   // of the next call
    bool byShader = false;
    for (const SceneBudget& budget : report.scenes) {
        scene = budget.sceneId;
        for (const BudgetCheck& check : budget.checks) {
            checks.push_back(checkJson(check));
            unchecked = unchecked || check.state == BudgetState::Unchecked;
            if (check.state != BudgetState::Over) continue;
            over = true;
            reply.violations.push_back({{"metric", check.metric}, {"gpu", check.gpu}, {"value", hundredths(*check.value)}, {"limit", check.limit},
                                        {"over_fraction", *check.value / check.limit - 1.0}, {"code", "shader-over-budget"}});
            // one shader over its own limit is the first to fix, and usually what fills the frame
            if (!byShader && check.metric == kShaderCyclesMetric) {
                arguments = analyzeArguments(report, {{"shader", budget.subjects[check.shaders.front().shader].name}}, check.gpu);
                byShader = true;
            } else if (arguments.is_null()) {
                arguments = analyzeArguments(report, {{"scene", budget.sceneId}}, check.gpu);
            }
            addOffenders(project, report, budget, check, reply.offenders);
        }
    }
    reply.cost = {{"status", over ? "over" : unchecked ? "cannot_be_checked" : "within"}, {"unit", "estimated cycles per pixel, not time"}, {"checks", checks}};
    if (report.tool) reply.cost["tool_version"] = report.tool->version;
    if (report.error) reply.cost["error"] = toJson(report.error);

    std::vector<std::string> failed, passed;
    for (const BudgetFinding& finding : budgetFindings(report)) {
        const bool failure = finding.kind == BudgetFinding::Kind::Over || finding.kind == BudgetFinding::Kind::Unchecked;
        (failure ? failed : passed).push_back(finding.text);
    }
    if (failed.empty()) {
        reply.passed = "Shader cost: " + sentences(passed);
        return reply;
    }
    reply.failure = sentences(failed);
    if (arguments.is_null()) arguments = scene.is_null() ? Json::object() : Json{{"scene", scene}};
    if (over || report.error) {
        reply.next = analyzeCall(arguments);
        reply.failure += ". Next: analyze_shader " + arguments.dump() + (over ? " says what limits it and what to change" :
                         " gives the steps to install it. Ask the user before installing: it means accepting Arm's licence");
    }
    return reply;
}

}
