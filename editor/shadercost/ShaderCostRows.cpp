// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostRows.h"

#include "Project.h"
#include "device/DeviceSettings.h"
#include "project/ProjectSettings.h"
#include "shadercost/ShaderCostFindings.h"
#include "shadercost/ShaderCostSettings.h"

#include <algorithm>
#include <cstdio>

namespace jasperengine::editor::shadercost {

namespace {

    // An Inspector shows a few materials at a time; a finished one costs nothing to keep
    constexpr size_t kMaxRows = 64;

    void addStatistic(std::string& text, const ShaderStageCost& cost, const char* id, const char* name, const char* unit) {
        char line[96];
        const std::optional<double> value = cost.statistic(id);
        if (value) std::snprintf(line, sizeof(line), "\n%s: %.0f%s", name, *value, unit);
        else std::snprintf(line, sizeof(line), "\n%s: unknown", name);
        text += line;
    }

}

std::optional<ShaderCostRow> costRow(const ShaderCostReport& report, const CostTier& tier, const DeviceSettings& settings) {
    if (report.error.kind == CostErrorKind::ToolMissing || report.error.kind == CostErrorKind::ToolDisabled ||
        report.error.kind == CostErrorKind::Cancelled)
        return std::nullopt;
    if (report.error) return ShaderCostRow{"Shader cost: not measured", report.error.message};
    if (report.shaders.empty()) return std::nullopt;
    const ShaderCostEntry& entry = report.shaders.front();
    if (entry.error) return ShaderCostRow{report.mainGpu + ": not measured", entry.error.message};

    ShaderCostRow row;
    const ShaderStageCost* main = entry.cost(report.mainGpu, CostStage::Fragment);
    row.text = report.mainGpu + ": " + (main ? costText(*main) : "not measured");
    row.details = "Estimated GPU cycles per pixel, " + tierText(tier) + ", measured by Mali Offline Compiler " +
                  (report.tool ? report.tool->version : std::string()) + ". Not a frame time.\n";
    if (main) {
        if (main->basis() == CostBasis::Total) row.details += "\nThe longest path is unknown: the cycles add up all the code.";
        if (const std::string text = boundText(costFindings(*main)); !text.empty()) row.details += "\n" + text;
        addStatistic(row.details, *main, kWorkRegisters, "Work registers", "");
        addStatistic(row.details, *main, kSpillBytes, "Spilled to memory", " bytes");
        addStatistic(row.details, *main, kFp16Share, "16-bit arithmetic", "%");
    }
    std::string others;
    for (const std::string& gpu : report.gpus) {
        if (gpu == report.mainGpu) continue;
        const ShaderStageCost* cost = entry.cost(gpu, CostStage::Fragment);
        others += "\n" + gpu + ": " + (cost ? costText(*cost) : "not measured");
    }
    if (!others.empty()) row.details += "\n" + others;
    if (const std::string text = otherTiersText(tier, report.gpus, settings); !text.empty()) row.details += "\n" + text;
    for (const ShaderCostEntry::Failure& failure : entry.failures)
        row.details += "\n\n" + failure.gpu + ", " + stageName(failure.stage) + ": " + failure.error.message;
    return row;
}

bool ShaderCostRows::ready(Project* project) {
    service.look(ShaderCostService::searchFor(project));
    return service.status()->state == ShaderCostStatus::State::Ready;
}

bool ShaderCostRows::toolMissing(Project* project) {
    service.look(ShaderCostService::searchFor(project));
    return service.status()->state == ShaderCostStatus::State::Missing;
}

std::optional<ShaderCostRow> ShaderCostRows::row(Project* project, ShaderKey key, uint32_t sourceRevision) {
    if (project != owner) {
        entries.clear();
        owner = project;
    }
    if (!ready(project)) return std::nullopt;
    const std::shared_ptr<const ShaderCostStatus> status = service.status();
    if (!status->detection.install) return std::nullopt;   // it went away since

    const std::vector<TargetGpu>& gpus = effectiveTargetGpus(project->settings().getShaderCostGpus());
    const std::string& tool = status->detection.install->version;
    const CostTier tier = costTier(project);
    Entry& entry = entries[key];
    entry.used = ++clock;
    if (entry.job && entry.job->done()) {
        entry.shown = costRow(entry.job->report(), entry.tier, project->settings().getDeviceSettings());
        entry.job.reset();
        if (!entry.shown) entry.tool.clear();   // no answer (malioc went away): asked again when it is back
    }
    const bool stale = entry.tool.empty() || entry.revision != sourceRevision || entry.gpus != gpus || entry.tool != tool || !(entry.tier == tier);
    if (stale && !entry.job) {
        entry.revision = sourceRevision;
        entry.gpus = gpus;
        entry.tool = tool;
        entry.tier = tier;
        ShaderCostRequest request;
        request.shaders = {key};
        entry.job = service.analyze(project, request);
    }
    std::optional<ShaderCostRow> shown = entry.shown;
    if (shown && entry.job) shown->text += " (measuring again)";
    if (entries.size() > kMaxRows) {
        entries.erase(std::min_element(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
    }
    return shown;
}

}
