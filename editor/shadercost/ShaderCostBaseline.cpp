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

}

void addToBaseline(ShaderCostBaseline& baseline, const ShaderCostReport& report, const std::string& tier) {
    if (report.tool) baseline.toolVersion = report.tool->version;
    for (const ShaderCostEntry& entry : report.shaders) {
        for (const ShaderStageCost& cost : entry.costs) {
            if (cost.stage != CostStage::Fragment || !cost.cost()) continue;
            baseline.tool = cost.tool;
            baseline.tiers[cost.gpu] = tier;
            baseline.shaders[entry.shader][cost.gpu] = {rounded(cost.cost(CostBasis::Longest)), rounded(cost.cost(CostBasis::Total))};
        }
    }
}

std::string baselineText(const ShaderCostBaseline& baseline) {
    std::string text = "{\n  \"version\": " + std::to_string(kBaselineVersion) + ",\n  \"tool\": " + json(baseline.tool).dump() +
                       ",\n  \"tool_version\": " + json(baseline.toolVersion).dump() + ",\n  \"unit\": \"cycles per pixel, fragment stage\",\n  \"tiers\": {";
    const char* separator = "";
    for (const auto& [gpu, tier] : baseline.tiers) {
        text += separator + json(gpu).dump() + ": " + json(tier).dump();
        separator = ", ";
    }
    text += "},\n  \"shaders\": {";
    separator = "\n";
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
    if (!root.contains("tiers") || !root["tiers"].is_object()) return damaged("tiers is missing");
    for (const auto& [gpu, tier] : root["tiers"].items()) {
        if (!tier.is_string()) return damaged("the tier of " + gpu + " is not a name");
        baseline.tiers[gpu] = tier.get<std::string>();
    }
    if (root.contains("tool") && root["tool"].is_string()) baseline.tool = root["tool"].get<std::string>();
    baseline.toolVersion = root["tool_version"].get<std::string>();
    for (const auto& [shader, gpus] : root["shaders"].items()) {
        if (!gpus.is_object()) return damaged("\"" + shader + "\" is not {GPU: {longest, total}}");
        for (const auto& [gpu, costs] : gpus.items()) {
            BaselineCost cost;
            if (!costs.is_object() || !readCycles(costs, "longest", cost.longest) || !readCycles(costs, "total", cost.total) || (!cost.longest && !cost.total))
                return damaged("\"" + shader + "\" on " + gpu + " is not {longest, total} in cycles");
            if (!baseline.tiers.count(gpu)) return damaged("tiers does not name " + gpu);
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
    std::set<std::string> gpus;   // the ones to compare
    for (const auto& [gpu, tier] : now.tiers) {
        const auto known = before.tiers.find(gpu);
        if (known == before.tiers.end()) comparison.newGpus.push_back(gpu);
        else if (known->second != tier) comparison.otherTiers.push_back(gpu + " (" + tier + ", " + known->second + " in the baseline)");
        else gpus.insert(gpu);
    }
    for (const auto& [gpu, tier] : before.tiers)
        if (!now.tiers.count(gpu)) comparison.goneGpus.push_back(gpu);

    // variants only one side has: whole ones by their name, the others with their GPU
    const auto onlyIn = [&gpus](const ShaderCostBaseline& one, const ShaderCostBaseline& other, std::vector<std::string>& names) {
        for (const auto& [shader, costs] : one.shaders) {
            const auto known = other.shaders.find(shader);
            bool whole = true;
            std::vector<std::string> missing;
            for (const auto& [gpu, cost] : costs) {
                if (!gpus.count(gpu)) continue;
                if (known != other.shaders.end() && known->second.count(gpu)) whole = false;
                else missing.push_back(shader + " on " + gpu);
            }
            if (missing.empty()) continue;
            if (whole) names.push_back(shader);
            else names.insert(names.end(), missing.begin(), missing.end());
        }
    };
    onlyIn(now, before, comparison.added);
    onlyIn(before, now, comparison.gone);

    for (const auto& [shader, costs] : now.shaders) {
        const auto known = before.shaders.find(shader);
        if (known == before.shaders.end()) continue;
        for (const auto& [gpu, cost] : costs) {
            const auto old = known->second.find(gpu);
            if (!gpus.count(gpu) || old == known->second.end()) continue;
            const bool longest = cost.longest && old->second.longest;
            const std::optional<double>& was = longest ? old->second.longest : old->second.total;
            const std::optional<double>& is = longest ? cost.longest : cost.total;
            if (!was || !is) {
                comparison.uncompared.push_back(shader + " on " + gpu);
                continue;
            }
            comparison.compared++;
            if (*is > *was * (1.0 + maxRegression / 100.0) + kSameCycles)
                comparison.rises.push_back({shader, gpu, *was, *is, longest ? CostBasis::Longest : CostBasis::Total});
        }
    }
    std::stable_sort(comparison.rises.begin(), comparison.rises.end(), [](const BaselineChange& a, const BaselineChange& b) { return a.percent() > b.percent(); });
    return comparison;
}

}
