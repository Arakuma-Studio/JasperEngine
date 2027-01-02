// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef DEVICERULES_H
#define DEVICERULES_H

#include "Export.h"
#include "device/DeviceTypes.h"

#include <string>
#include <vector>

namespace jasperengine {

    struct DeviceSpecs;

    enum class DeviceRulePlatform : int { Any, Android, Apple, PC, Web };

    // One rule of Project Settings > Quality > Device Detection: a device that meets every condition
    // gets the tier, whatever the built-in GPU database says. An empty condition is not one
    struct JASPERENGINE_API DeviceTierRule {
        DeviceRulePlatform platform = DeviceRulePlatform::Any;
        // GPU names or patterns, separated by commas, as gpu_tiers.json writes them: words, \d for a
        // digit, [0-3] for one of a range, . for any character; upper case, (TM) and dashes do not matter
        std::string gpu;
        std::string vendor;       // of GpuTierDatabase::getVendorNames
        int memoryFromMB = 0;     // both ends included; 0: no limit
        int memoryToMB = 0;
        int coresFrom = 0;
        int coresTo = 0;
        DeviceTier tier = DeviceTier::Medium;
        // the JSON of a rule this version cannot read (a hand edit, a newer editor's condition): it holds
        // for no device, and is written back as it was
        std::string unreadable;

        bool hasConditions() const;   // more than its platform
        // false with what is wrong: such a rule holds for no device
        bool validate(std::string& error) const;
        // `platform` as GpuTierDatabase names it; a condition on a value the device does not report
        // does not hold
        bool matches(const DeviceSpecs& specs, const std::string& platform, const std::string& vendor) const;
        // "Android, adreno 6[0-3]\d, up to 4096 MB"
        std::string describe() const;

        bool sameConditions(const DeviceTierRule& other) const;
        bool operator==(const DeviceTierRule& other) const;
        bool operator!=(const DeviceTierRule& other) const { return !(*this == other); }
    };

    // The tier of a GPU neither a rule nor the database knows
    struct DeviceTierThresholds {
        int mobileLowMB = 3072;       // Low under it
        int mobileMediumMB = 6144;    // Medium under it, else High
        DeviceTier mobileUnknown = DeviceTier::Medium;   // the memory is not reported
        int webLowMB = 4096;          // Low under it, else Medium (also when it is not reported)
        int desktopMediumCores = 2;   // Medium up to it, else High
        bool operator==(const DeviceTierThresholds& other) const;
        bool operator!=(const DeviceTierThresholds& other) const { return !(*this == other); }
    };

    struct JASPERENGINE_API DeviceDetectionSettings {
        std::vector<DeviceTierRule> rules;   // the first that holds wins
        DeviceTierThresholds thresholds;

        // the rule that decides the tier, or -1
        int find(const DeviceSpecs& specs, const std::string& platform, const std::string& vendor) const;
        // an earlier rule that takes every device of this one, or -1: the same conditions, or a
        // platform alone (nothing cleverer: two patterns are not compared)
        int shadowedBy(size_t rule) const;
        bool operator==(const DeviceDetectionSettings& other) const;
        bool operator!=(const DeviceDetectionSettings& other) const { return !(*this == other); }
    };

    class JASPERENGINE_API DeviceRules {
    public:
        static constexpr size_t MAX_RULES = 256;
        static constexpr int MAX_MEMORY_MB = 1024 * 1024;
        static constexpr int MAX_CORES = 1024;

        static const char* platform(DeviceRulePlatform platform);        // "android", as saved
        static const char* platformLabel(DeviceRulePlatform platform);   // "Android"
        static bool platformFromName(const std::string& name, DeviceRulePlatform& platform);
        // a rule's `gpu` as the matcher reads it, one entry a comma; false with what is wrong
        static bool parsePatterns(const std::string& text, std::vector<std::string>& patterns, std::string& error);
    };

}

#endif // DEVICERULES_H
