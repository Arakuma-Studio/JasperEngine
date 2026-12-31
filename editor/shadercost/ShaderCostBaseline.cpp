// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostBaseline.h"

#include "io/AtomicFile.h"
#include "shadercost/ShaderCostService.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace jasperengine::editor::shadercost {

using nlohmann::json;

namespace {

    constexpr int kBaselineVersion = 1;
    // below what the file keeps
    constexpr double kSameCycles = 1e-6;

    std::optional<double> rounded(const std::optional<double>& cycles) {
        return cycles ? std::optional<double>(std::round(*cycles * 1e6) / 1e6) : std::nullopt;
    }

    json numberOrNull(const std::optional<double>& cycles) {
        return cycles ? json(*cycles) : json();
    }

    bool readCycles(const json& costs, const char* key, std::optional<double>& cycles) {
        if (!costs.contains(key) || costs[key].is_null()) return true;
        if (!costs[key].is_number() || !(costs[key].get<double>() >= 0.0)) return false;
        cycles = costs[key].get<double>();
        return true;
    }

    std::set<std::string> gpusOf(const ShaderCostBaseline& baseline) {
        std::set<std::string> gpus;
        for (const auto& [shader, costs] : baseline.shaders)
            for (const auto& [gpu, cost] : costs) gpus.insert(gpu);
        return gpus;
    }

}

void addToBaseline(ShaderCostBaseline& baseline, const ShaderCostReport& report) {
    if (report.tool) baseline.toolVersion = report.tool->version;
    for (const ShaderCostEntry& entry : report.shaders) {
        for (const ShaderStageCost& cost : entry.costs) {
            if (cost.stage != CostStage::Fragment || !cost.cost()) continue;
            baseline.tool = cost.tool;
            baseline.shaders[entry.shader][cost.gpu] = {rounded(cost.cost(CostBasis::Longest)), rounded(cost.cost(CostBasis::Total))};
        }
    }
}

std::string baselineText(const ShaderCostBaseline& baseline) {
    std::string text = "{\n  \"version\": " + std::to_string(kBaselineVersion) + ",\n  \"tool\": " + json(baseline.tool).dump() +
                       ",\n  \"tool_version\": " + json(baseline.toolVersion).dump() + ",\n  \"unit\": \"cycles per pixel, fragment stage\",\n  \"shaders\": {";
    const char* separator = "\n";
    for (const auto& [shader, costs] : baseline.shaders) {
        text += separator + ("    " + json(shader).dump()) + ": {";
        const char* comma = "";
        for (const auto& [gpu, cost] : costs) {
            text += comma + json(gpu).dump() + ": {\"longest\": " + numberOrNull(cost.longest).dump() + ", \"total\": " + numberOrNull(cost.total).dump() + "}";
            comma = ", ";
        }
        text += "}";
        separator = ",\n";
    }
    return text + (baseline.shaders.empty() ? "}\n}\n" : "\n  }\n}\n");
}

bool parseBaseline(const std::string& text, ShaderCostBaseline& baseline, std::string& error) {
    baseline = ShaderCostBaseline();
    const json root = json::parse(text, nullptr, false);
    const auto damaged = [&](const std::string& what) {
        baseline = ShaderCostBaseline();
        error = what;
        return false;
    };
    if (root.is_discarded() || !root.is_object()) return damaged("it is not a JSON object");
    if (!root.contains("version") || !root["version"].is_number_integer()) return damaged("it has no version");
    if (root["version"].get<int64_t>() != kBaselineVersion) return damaged("its version is " + root["version"].dump() + ", this editor reads version " + std::to_string(kBaselineVersion));
    if (!root.contains("tool_version") || !root["tool_version"].is_string() || !root.contains("shaders") || !root["shaders"].is_object())
        return damaged("tool_version or shaders is missing");
    if (root.contains("tool") && root["tool"].is_string()) baseline.tool = root["tool"].get<std::string>();
    baseline.toolVersion = root["tool_version"].get<std::string>();
    for (const auto& [shader, gpus] : root["shaders"].items()) {
        if (!gpus.is_object()) return damaged("\"" + shader + "\" is not {GPU: {longest, total}}");
        for (const auto& [gpu, costs] : gpus.items()) {
            BaselineCost cost;
            if (!costs.is_object() || !readCycles(costs, "longest", cost.longest) || !readCycles(costs, "total", cost.total) || (!cost.longest && !cost.total))
                return damaged("\"" + shader + "\" on " + gpu + " is not {longest, total} in cycles");
            baseline.shaders[shader][gpu] = cost;
        }
    }
    return true;
}

bool writeBaseline(const std::filesystem::path& file, const ShaderCostBaseline& baseline, std::string& error) {
    io::AtomicWriteOptions options;
    options.skipIfUnchanged = true;
    const io::WriteResult written = io::writeFileAtomic(file, baselineText(baseline), options);
    if (!written.ok()) error = io::describeWriteError(written);
    return written.ok();
}

BaselineComparison compareBaseline(const ShaderCostBaseline& before, const ShaderCostBaseline& now, double maxRegression) {
    BaselineComparison comparison;
    comparison.comparable = before.toolVersion == now.toolVersion;
    if (!comparison.comparable) return comparison;
    const std::set<std::string> knownGpus = gpusOf(before);
    const std::set<std::string> measuredGpus = gpusOf(now);
    for (const std::string& gpu : measuredGpus)
        if (!knownGpus.count(gpu)) comparison.newGpus.push_back(gpu);
    for (const std::string& gpu : knownGpus)
        if (!measuredGpus.count(gpu)) comparison.goneGpus.push_back(gpu);
    for (const auto& [shader, costs] : now.shaders) {
        const auto known = before.shaders.find(shader);
        if (known == before.shaders.end()) {
            comparison.added.push_back(shader);
            continue;
        }
        for (const auto& [gpu, cost] : costs) {
            const auto old = known->second.find(gpu);
            if (old == known->second.end()) {
                if (knownGpus.count(gpu)) comparison.uncompared.push_back(shader + " on " + gpu);
                continue;
            }
            const bool longest = cost.longest && old->second.longest;
            const std::optional<double>& was = longest ? old->second.longest : old->second.total;
            const std::optional<double>& is = longest ? cost.longest : cost.total;
            if (!was || !is) {
                comparison.uncompared.push_back(shader + " on " + gpu);
                continue;
            }
            if (*is > *was * (1.0 + maxRegression / 100.0) + kSameCycles)
                comparison.rises.push_back({shader, gpu, *was, *is, longest ? CostBasis::Longest : CostBasis::Total});
        }
        for (const auto& [gpu, cost] : known->second)
            if (measuredGpus.count(gpu) && !costs.count(gpu)) comparison.uncompared.push_back(shader + " on " + gpu);
    }
    for (const auto& [shader, costs] : before.shaders)
        if (!now.shaders.count(shader)) comparison.gone.push_back(shader);
    std::stable_sort(comparison.rises.begin(), comparison.rises.end(), [](const BaselineChange& a, const BaselineChange& b) { return a.percent() > b.percent(); });
    return comparison;
}

}
