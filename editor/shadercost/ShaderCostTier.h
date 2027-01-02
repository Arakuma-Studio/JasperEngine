// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Device Tier whose variants Shader Cost measures (docs/specs/S108-shader-cost.md R22): what an object draws with on
// a phone depends on it (tiles or object lists for the lights, shadow filters, volumetric fog...), so a cost is of one
// tier. It is the main GPU's, never this computer's: the project's rules and gpu_tiers.json know a phone by its GPU, and the
// project may force one. While Play simulates a tier, that one is drawn and measured. A comparison on a phone (R48) measures at the tier
// that phone plays at.

#include "device/DeviceTypes.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine {
    struct DeviceSettings;
}

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    struct TargetGpu;

    struct CostTier {
        enum class Source {
            Gpu,         // the one a phone with `gpu` detects: a rule of the project's, else gpu_tiers.json's
            Forced,      // the project's Forced Tier for mobile
            Simulated,   // the running Play's
            Device       // what a game logged on the phone `gpu` is of
        };
        DeviceTier tier = DeviceTier::Medium;
        Source source = Source::Gpu;
        std::string gpu;   // whose tier was asked for: a core as malioc names it, or as the phone's driver does (Device)
        int unsureRule = 0;   // PhoneTier::unsureRule (Gpu)

        bool operator==(const CostTier&) const = default;
    };
    const char* tierSourceName(CostTier::Source source);   // "gpu" "forced" "simulated" "device"

    // Whose tier to measure at: a GPU's, "" for the project's main one, or a phone's that a game told
    struct CostDevice {
        CostDevice() = default;
        CostDevice(std::string gpu): gpu(std::move(gpu)) {}
        CostDevice(const char* gpu): gpu(gpu) {}
        CostDevice(std::string gpu, DeviceTier tier): gpu(std::move(gpu)), tier(tier) {}

        std::string gpu;
        std::optional<DeviceTier> tier;
    };

    // The tier an Android phone with this GPU gets, by the project's rules and the engine's. A GPU neither knows gets the
    // one of a phone of unknown memory. Any thread.
    DeviceTier gpuTier(const std::string& gpu, const DeviceSettings& settings);
    // The project's target GPUs, and the tier its settings give one of them. For sources that need nothing else of
    // ProjectSettings.h, whose users check_fanout.py limits. Main thread.
    const std::vector<TargetGpu>& targetGpus(Project* project);
    DeviceTier gpuTier(const std::string& gpu, Project* project);
    // The tier to measure at. Main thread.
    CostTier costTier(Project* project, const CostDevice& device = {});

    // "as an Android Low device draws it (Mali-G57)"
    std::string tierText(const CostTier& tier);
    // The GPUs of the list whose phones have another tier: their number is of this tier's variants. "" for none.
    // "Mali-G615 is a Medium device and Immortalis-G925 a High one: they may draw other variants."
    std::string otherTiersText(const CostTier& tier, const std::vector<std::string>& gpus, const DeviceSettings& settings);

}
