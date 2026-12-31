// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What the project's shaders cost when somebody last agreed to it (docs/specs/S108-shader-cost.md R44): a file in the
// project, for git, that `check --shader-cost` compares with. One line per variant in a stable order, no path of any
// machine.

#include "shadercost/ShaderCostTypes.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    struct ShaderCostReport;

    // In the project folder. Never an asset, never shipped.
    inline constexpr const char* kBaselineFile = "shader-cost.baseline.json";
    inline constexpr double kDefaultMaxRegression = 5.0;   // percent

    // A fragment shader's cycles per pixel
    struct BaselineCost {
        std::optional<double> longest;   // nullopt: malioc cannot bound it
        std::optional<double> total;

        bool operator==(const BaselineCost&) const = default;
    };

    struct ShaderCostBaseline {
        std::string tool;
        std::string toolVersion;
        std::map<std::string, std::string> tiers;   // GPU -> the device tier whose variants were measured: "low"
        // ShaderCostEntry::shader ("mesh:Ult,Uv1", "mesh_shaders_Rock_40b02e3b_Ult") -> GPU -> cost
        std::map<std::string, std::map<std::string, BaselineCost>> shaders;

        bool operator==(const ShaderCostBaseline&) const = default;
    };

    // Adds what `report` measured of the variants of one device tier; a variant drawn by several scenes is there once
    void addToBaseline(ShaderCostBaseline& baseline, const ShaderCostReport& report, const std::string& tier);

    std::string baselineText(const ShaderCostBaseline& baseline);
    bool parseBaseline(const std::string& text, ShaderCostBaseline& baseline, std::string& error);
    bool writeBaseline(const std::filesystem::path& file, const ShaderCostBaseline& baseline, std::string& error);

    struct BaselineChange {
        std::string shader;
        std::string gpu;
        double before = 0.0;
        double now = 0.0;
        CostBasis basis = CostBasis::Longest;   // of both

        double percent() const { return before > 0.0 ? (now / before - 1.0) * 100.0 : 100.0; }
    };

    struct BaselineComparison {
        bool comparable = false;                // both of one malioc version
        size_t compared = 0;                    // costs, of one variant on one GPU
        std::vector<BaselineChange> rises;      // over the tolerance, the largest first
        // "variant", or "variant on GPU" when another GPU of another tier has it on both sides
        std::vector<std::string> added;         // the baseline does not have them: nothing to compare them with
        std::vector<std::string> gone;          // it has them, and nothing draws them now
        std::vector<std::string> newGpus;       // measured, not in the baseline
        std::vector<std::string> goneGpus;      // in the baseline, not measured now
        std::vector<std::string> otherTiers;    // "Mali-G57 (medium, low in the baseline)": other variants, so not compared
        std::vector<std::string> uncompared;    // "variant on GPU" that both have, without a cost of the same basis
    };

    // `maxRegression` in percent. Longest paths compare with longest paths, else all of the code with all of the code.
    BaselineComparison compareBaseline(const ShaderCostBaseline& before, const ShaderCostBaseline& now, double maxRegression);

}
