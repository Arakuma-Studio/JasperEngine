// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "VoxelProjectSettings.h"

#include "Engine.h"
#include "cook/VoxelVolumeCook.h"
#include "device/Device.h"
#include "subsystem/VoxelSystem.h"

#include <algorithm>
#include <optional>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    constexpr int64_t kMiB = 1024 * 1024;

    int readPositive(const YAML::Node& node, const char* key) {
        const YAML::Node value = node[key];
        if (!value || !value.IsScalar()) return 0;
        try {
            return std::max(value.as<int>(), 0);
        } catch (const YAML::Exception&) {
            return 0;
        }
    }

}

YAML::Node editor::encodeVoxelProjectSettings(const VoxelProjectSettings& settings) {
    YAML::Node node(YAML::NodeType::Map);
    if (settings.ignoreDimensionLimits) node["ignoreDimensionLimits"] = true;
    if (settings.maxDimension > 0) node["maxDimension"] = settings.maxDimension;
    if (settings.cpuBudgetMB > 0) node["cpuBudgetMB"] = settings.cpuBudgetMB;
    if (settings.meshBudgetMB > 0) node["meshBudgetMB"] = settings.meshBudgetMB;
    return node;
}

VoxelProjectSettings editor::decodeVoxelProjectSettings(const YAML::Node& node) {
    VoxelProjectSettings settings;
    if (!node || !node.IsMap()) return settings;
    if (const YAML::Node ignore = node["ignoreDimensionLimits"]; ignore && ignore.IsScalar()) {
        settings.ignoreDimensionLimits = ignore.as<bool>(false);
    }
    settings.maxDimension = readPositive(node, "maxDimension");
    settings.cpuBudgetMB = readPositive(node, "cpuBudgetMB");
    settings.meshBudgetMB = readPositive(node, "meshBudgetMB");
    return settings;
}

namespace {

    BuildPlatform voxelTargetOf(jasperengine::Platform platform) {
        switch (platform) {
            case jasperengine::Platform::Windows: return BuildPlatform::Windows;
            case jasperengine::Platform::MacOS: return BuildPlatform::MacOS;
            case jasperengine::Platform::iOS: return BuildPlatform::IOS;
            case jasperengine::Platform::Android: return BuildPlatform::Android;
            case jasperengine::Platform::Web: return BuildPlatform::Web;
            case jasperengine::Platform::Linux: break;
        }
        return BuildPlatform::Linux;
    }

}

VoxelLimits editor::voxelTargetLimits(BuildPlatform target) {
    switch (target) {
        case BuildPlatform::Windows: return voxelPlatformLimits(jasperengine::Platform::Windows);
        case BuildPlatform::Linux: return voxelPlatformLimits(jasperengine::Platform::Linux);
        case BuildPlatform::MacOS: return voxelPlatformLimits(jasperengine::Platform::MacOS);
        case BuildPlatform::IOS: return voxelPlatformLimits(jasperengine::Platform::iOS);
        case BuildPlatform::Android: return voxelPlatformLimits(jasperengine::Platform::Android);
        case BuildPlatform::Web: return voxelPlatformLimits(jasperengine::Platform::Web);
    }
    return VoxelLimits();
}

VoxelLimits editor::lowerVoxelLimits(const VoxelLimits& base, const VoxelProjectSettings& settings) {
    VoxelLimits limits = base;
    if (settings.maxDimension > 0) limits.maxDimension = std::min(limits.maxDimension, settings.maxDimension);
    if (settings.cpuBudgetMB > 0) limits.cpuBudget = std::min(limits.cpuBudget, settings.cpuBudgetMB * kMiB);
    if (settings.meshBudgetMB > 0) limits.meshBudget = std::min(limits.meshBudget, settings.meshBudgetMB * kMiB);
    return limits;
}

void editor::applyVoxelProjectSettings(const VoxelProjectSettings& settings) {
    setVoxelLimitsOverride(lowerVoxelLimits(voxelPlatformLimits(), settings));
    // what the simulated platform's game does not load for its memory, Play does not show either: a volume
    // the open scene holds is loaded already, and its file here is not the one of the build
    const std::optional<jasperengine::Platform> simulated = Device::getSimulation().platform;
    if (!simulated) {
        VoxelAssets::setPlayCheck(nullptr);
        return;
    }
    VoxelAssets::setPlayCheck([target = voxelTargetOf(*simulated), settings](const VoxelAsset& asset, bool runtimeGeneration) {
        return cook::voxelMemoryProblem(asset, runtimeGeneration, target, settings);
    });
}

std::string editor::voxelDimensionProblem(const std::string& volumeName, const voxel::Int3& dimensions, BuildPlatform target,
                                          const VoxelProjectSettings& settings) {
    if (settings.ignoreDimensionLimits) return "";
    const int limit = lowerVoxelLimits(voxelTargetLimits(target), settings).maxDimension;
    const struct { const char* axis; int value; } axes[] = {{"X", dimensions.x}, {"Y", dimensions.y}, {"Z", dimensions.z}};
    for (const auto& [axis, value] : axes) {
        if (value > limit) {
            return "Voxel Volume \"" + volumeName + "\" is " + std::to_string(value) + " voxels along " + axis + ", over the limit of " +
                   std::to_string(limit) + " for " + buildPlatformName(target) +
                   ". Make it smaller, or turn on Project Settings > Voxels > Ignore Dimension Limits.";
        }
    }
    return "";
}

