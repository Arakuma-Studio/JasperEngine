// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Inspector's cost line (docs/specs/S108-shader-cost.md R21) without the drawing: asks for each variant once, keeps
// the answer, and asks again when a fork's file, the target GPUs or malioc change. Nothing runs while malioc is missing.

#include "shader/ShaderBuildTypes.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostTier.h"
#include "shadercost/TargetGpu.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    struct ShaderCostRow {
        std::string text;      // "Mali-G57: 1.50 cycles, limited by special functions (pow, sqrt, sin...)"
        std::string details;   // the other GPUs, registers, spill and 16-bit share
    };

    // A finished report's one shader as a row; nullopt when the tool is missing or the run was cancelled
    // `tier`: whose variant it is; `settings`: the project's, for the other GPUs' tiers
    std::optional<ShaderCostRow> costRow(const ShaderCostReport& report, const CostTier& tier, const DeviceSettings& settings);

    class ShaderCostRows {
    public:
        explicit ShaderCostRows(ShaderCostService& service): service(service) {}

        // malioc is installed. Looks for it once, in the background; cheap enough for every frame. Main thread.
        bool ready(Project* project);
        // Call it every frame the row shows. nullopt: no malioc, or the first measurement is still running.
        // `sourceRevision`: ShaderBuilder::getCustomSourceRevision(). Main thread.
        std::optional<ShaderCostRow> row(Project* project, ShaderKey key, uint32_t sourceRevision);
        // malioc was looked for and is not there: what a picker offers to set up. Looks once. Main thread.
        bool toolMissing(Project* project);

    private:
        struct Entry {
            std::shared_ptr<ShaderCostJob> job;
            std::optional<ShaderCostRow> shown;    // stays while a newer one is measured
            uint32_t revision = 0;
            std::vector<TargetGpu> gpus;
            std::string tool;
            CostTier tier;
            uint64_t used = 0;
        };

        ShaderCostService& service;
        Project* owner = nullptr;
        std::map<ShaderKey, Entry> entries;
        uint64_t clock = 0;
    };

}
