// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Everything a game does differently by platform or Device Tier, one row each (docs/device-tiers.md,
// "Differences between platforms"): what the player notices, the values on two devices, and the setting
// that decides it. The project's settings go through the functions the engine itself asks, under a
// simulation (DeviceQualityScope), so a row cannot say one thing while the game does another. The Device
// Preview window and the Game view's label read it. A new per-platform default needs a row here.

#include "ShippingTypes.h"
#include "device/DeviceTypes.h"
#include "mcp/McpJson.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine {
    class Scene;
    enum class Platform;
    struct DeviceDetectionSettings;
    struct DeviceSettings;
    struct DeviceSimulation;
}

namespace jasperengine::editor {

    class Project;

    // In the order the rows are listed: what can be missing from the game first
    enum class DeviceDifferenceKind {
        Missing,    // content that is refused, or not all there
        Gameplay,   // what the player can stand on, hit or walk through
        Look,
        Memory,     // sharpness and detail that go when it is full
        Speed
    };
    const char* deviceDifferenceKindLabel(DeviceDifferenceKind kind);
    // "missing", "gameplay", "look", "memory", "speed"
    const char* deviceDifferenceKindName(DeviceDifferenceKind kind);

    // A device to read the values of: a platform (none: this computer) at a Device Tier (none: no
    // tier's overrides)
    struct DeviceTarget {
        std::optional<jasperengine::Platform> platform;
        std::optional<DeviceTier> tier;
        bool isThisComputer() const { return !platform && !tier; }
    };
    // What a build for the platform runs on; its tier is each device's own
    DeviceTarget deviceTargetOf(BuildPlatform platform);

    struct DeviceDifference {
        std::string id;          // "shadow_quality"
        std::string label;       // "Shadow Quality"
        std::string what;        // what a lower value means for the player
        DeviceDifferenceKind kind = DeviceDifferenceKind::Look;
        std::string here;        // on this computer: "High, 100 m"
        std::string there;       // on the target
        std::string setting;     // the SettingsRegistry key that decides the target's value ("" fixed)
        std::string settingHere; // the key that decides this computer's (often the same one)
        std::string notInPlay;   // why Play does not show it with the target simulated ("" it does)
        bool isDifferent() const { return here != there; }
    };

    // Every row, the ones that differ or not, in the order of their kind
    std::vector<DeviceDifference> compareDevice(const Project& project, const DeviceTarget& target);
    size_t countDeviceDifferences(const std::vector<DeviceDifference>& rows);

    struct DeviceComparison {
        std::vector<DeviceDifference> rows;
        size_t different = 0;
    };
    // compareDevice's rows, read again only once a setting they read, or the device in effect
    // (QualityResolver::getRevision), changed: for what draws them every frame. Main thread.
    std::shared_ptr<const DeviceComparison> latestDeviceDifferences(const Project& project, const DeviceTarget& target);

    // The settings that give the target this computer's value of the row, as ProjectSettingsValuesCmd
    // takes them; none when no setting can: a value the engine fixes (Platform Defaults), memory and
    // speed, which a phone cannot take from a computer, or a Device Tier's cell
    std::vector<std::pair<std::string, mcp::Json>> equalizeDeviceDifference(Project& project, const DeviceDifference& row, const DeviceTarget& target);

    // "Android", "Android, Low", "Low" (this computer at a tier), "This Computer"
    std::string deviceTargetLabel(const DeviceTarget& target);

    // Whether an exported game draws the scene, as its main one, at a fixed resolution: the scene's own,
    // else the project's (Project Settings > Quality); a width that follows the view is the project
    // canvas's aspect here
    bool sceneFixedResolution(const Project& project, const Scene& scene, int& width, int& height);

    // The project's rules for which device gets which tier (Project Settings > Quality > Device Detection)
    const DeviceDetectionSettings& projectDeviceDetection(const Project& project);

    // What the Device Tiers table makes of a Simulation Culling distance (m), one line a platform family with a
    // Simulation Distance cell: "Mobile: Low 38.4 m, Medium 51.2 m". Empty without one
    std::string simulationDistancePerTier(const DeviceSettings& settings, float distance);
    std::string simulationDistancePerTier(const Project& project, float distance);

    // What no simulation on this computer shows: said wherever the differences are
    const char* deviceNotShownText();

}
