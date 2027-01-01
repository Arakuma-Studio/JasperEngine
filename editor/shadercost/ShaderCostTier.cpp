// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostTier.h"

#include "Engine.h"
#include "Project.h"
#include "device/Device.h"
#include "project/ProjectSettings.h"
#include "shadercost/ShaderCostSettings.h"

#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace jasperengine::editor::shadercost {

namespace {

    // the rules are regular expressions, and the Inspector asks every frame
    DeviceTier detectedTier(const std::string& gpu) {
        static std::mutex mutex;
        static std::map<std::string, DeviceTier> known;
        const std::lock_guard<std::mutex> lock(mutex);
        const auto [it, inserted] = known.try_emplace(gpu, DeviceTier::Medium);
        if (inserted) {
            DeviceSpecs phone;
            phone.gpuName = gpu;
            phone.platform = static_cast<int>(Platform::Android);
            it->second = Device::detectTier(phone, GpuTierDatabase::builtIn()).tier;
        }
        return it->second;
    }

}

const char* tierSourceName(CostTier::Source source) {
    switch (source) {
        case CostTier::Source::Gpu: return "gpu";
        case CostTier::Source::Forced: return "forced";
        case CostTier::Source::Simulated: return "simulated";
        case CostTier::Source::Device: return "device";
    }
    return "";
}

DeviceTier gpuTier(const std::string& gpu, const DeviceSettings& settings) {
    DeviceDetection detection;
    detection.detected = true;
    detection.tier = detectedTier(gpu);
    const std::optional<DeviceTier>& forced = settings.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)];
    return Device::pickTier(std::nullopt, std::nullopt, true, forced, detection).value_or(detection.tier);
}

const std::vector<TargetGpu>& targetGpus(Project* project) {
    return effectiveTargetGpus(project->settings().getShaderCostGpus());
}

DeviceTier gpuTier(const std::string& gpu, Project* project) {
    return gpuTier(gpu, project->settings().getDeviceSettings());
}

CostTier costTier(Project* project, const CostDevice& device) {
    if (device.tier) return {*device.tier, CostTier::Source::Device, device.gpu};
    const std::string& gpu = device.gpu;
    CostTier tier;
    tier.gpu = gpu.empty() ? mainGpu(effectiveTargetGpus(project->settings().getShaderCostGpus())) : coreFromName(gpu, knownCores({}));
    if (tier.gpu.empty()) tier.gpu = gpu;
    if (Device::isTierApplied()) {
        tier.tier = Device::getTier();
        tier.source = CostTier::Source::Simulated;
        return tier;
    }
    const DeviceSettings& settings = project->settings().getDeviceSettings();
    tier.tier = gpuTier(tier.gpu, settings);
    if (settings.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)]) tier.source = CostTier::Source::Forced;
    return tier;
}

std::string tierText(const CostTier& tier) {
    const std::string label = DeviceNames::tierLabel(tier.tier);
    switch (tier.source) {
        case CostTier::Source::Gpu:
        case CostTier::Source::Device: break;
        case CostTier::Source::Forced: return "as an Android " + label + " device draws it (the project's Forced Tier)";
        case CostTier::Source::Simulated: return "as an Android " + label + " device draws it (the tier Play runs at)";
    }
    return "as an Android " + label + " device draws it (" + tier.gpu + ")";
}

std::string otherTiersText(const CostTier& tier, const std::vector<std::string>& gpus, const DeviceSettings& settings) {
    std::vector<std::pair<std::string, std::string>> others;
    for (const std::string& gpu : gpus)
        if (const DeviceTier own = gpuTier(gpu, settings); own != tier.tier) others.push_back({gpu, DeviceNames::tierLabel(own)});
    std::string text;
    for (size_t i = 0; i < others.size(); i++) {
        if (i > 0) text += i + 1 == others.size() ? " and " : ", ";
        text += others[i].first + (i == 0 ? " is a " : " a ") + others[i].second + (i == 0 ? " device" : " one");
    }
    if (others.empty()) return "";
    return text + (others.size() == 1 ? ": it may draw other variants." : ": they may draw other variants.");
}

}
