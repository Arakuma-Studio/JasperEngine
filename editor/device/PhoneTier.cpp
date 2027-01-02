// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "device/PhoneTier.h"

#include "Engine.h"
#include "device/Device.h"
#include "device/DeviceRules.h"
#include "device/GpuTierDatabase.h"

#include <map>
#include <mutex>
#include <utility>

namespace jasperengine::editor {

namespace {

    int findUnsureRule(const DeviceSpecs& phone, const DeviceDetection& detection, const DeviceDetectionSettings& settings) {
        const std::string platform = Device::databasePlatform(phone.platform);
        const int own = settings.find(phone, platform, detection.vendor);
        const size_t end = own >= 0 ? static_cast<size_t>(own) : settings.rules.size();
        for (size_t i = 0; i < end; i++) {
            DeviceTierRule rule = settings.rules[i];
            std::string error;
            if (rule.tier == detection.tier || !rule.validate(error)) continue;
            // the rule without its ranges; one of ranges alone needs a platform to be one still
            rule.memoryFromMB = rule.memoryToMB = rule.coresFrom = rule.coresTo = 0;
            if (rule.platform == DeviceRulePlatform::Any) DeviceRules::platformFromName(platform, rule.platform);
            if (rule.matches(phone, platform, detection.vendor)) return static_cast<int>(i) + 1;
        }
        return 0;
    }

}

PhoneTier detectPhoneTier(const std::string& gpu, jasperengine::Platform platform, const DeviceDetectionSettings& settings) {
    // the Game view and the Inspector ask every frame, and the GPU list is long
    static std::mutex mutex;
    static DeviceDetectionSettings knownSettings;
    static std::map<std::pair<jasperengine::Platform, std::string>, PhoneTier> known;
    const std::lock_guard<std::mutex> lock(mutex);
    if (settings != knownSettings) {
        known.clear();
        knownSettings = settings;
    }
    const auto [it, inserted] = known.try_emplace({platform, gpu});
    if (inserted) {
        DeviceSpecs phone;
        phone.gpuName = gpu;
        phone.platform = static_cast<int>(platform);
        const DeviceDetection detection = Device::detectTier(phone, GpuTierDatabase::builtIn(), settings);
        it->second = {detection.tier, findUnsureRule(phone, detection, settings)};
    }
    return it->second;
}

std::string unsureRuleText(int rule) {
    return "rule " + std::to_string(rule) + " of Device Detection asks for memory or CPU cores, which are not known here: a real one may get another tier";
}

}
