// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Device Tier whose variants Shader Cost measures (docs/specs/S108-shader-cost.md R22): what an object draws with on
// a phone depends on it (tiles or object lists for the lights, shadow filters, volumetric fog...), so a cost is of one
// tier. It is the main GPU's, never this computer's: gpu_tiers.json knows a phone by its GPU, and the project may force
// one. While Play simulates a tier, that one is drawn and measured.

#include "device/DeviceTypes.h"

#include <string>
#include <vector>

namespace jasperengine {
    struct DeviceSettings;
}

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    struct CostTier {
        enum class Source {
            Gpu,         // gpu_tiers.json's for `gpu`
            Forced,      // the project's Forced Tier for mobile
            Simulated    // the running Play's
        };
        DeviceTier tier = DeviceTier::Medium;
        Source source = Source::Gpu;
        std::string gpu;   // whose tier was asked for: a core as malioc names it

        bool operator==(const CostTier&) const = default;
    };
    const char* tierSourceName(CostTier::Source source);   // "gpu" "forced" "simulated"

    // The tier an Android phone with this GPU gets, by the engine's own rules. A GPU gpu_tiers.json does not know gets
    // the one of a phone of unknown memory. Any thread.
    DeviceTier gpuTier(const std::string& gpu, const DeviceSettings& settings);
    // The tier to measure at. `gpu`: the one that decides, "" for the project's main one. Main thread.
    CostTier costTier(Project* project, const std::string& gpu = {});

    // "as an Android Low device draws it (Mali-G57)"
    std::string tierText(const CostTier& tier);
    // The GPUs of the list whose phones have another tier: their number is of this tier's variants. "" for none.
    // "Mali-G615 is a Medium device and Immortalis-G925 a High one: they may draw other variants."
    std::string otherTiersText(const CostTier& tier, const std::vector<std::string>& gpus, const DeviceSettings& settings);

}
