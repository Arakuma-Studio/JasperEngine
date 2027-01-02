// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Device Tier the editor says a phone has: of the phone the Game view simulates, and of the GPUs Shader Cost
// measures for. As the game detects it (Device::detectTier), the project's Device Detection rules included.

#include "device/DeviceTypes.h"

#include <string>

namespace jasperengine {
    enum class Platform;
    struct DeviceDetectionSettings;
}

namespace jasperengine::editor {

    struct PhoneTier {
        DeviceTier tier = DeviceTier::Medium;
        // The editor knows a phone by its GPU, not by the memory and cores it reports to the game, and a rule that asks
        // for those holds for none. Here the first one (1: the first rule) that could give such a phone another tier;
        // 0: none
        int unsureRule = 0;
    };
    // Any thread, every frame: an answer is kept until the settings are others
    PhoneTier detectPhoneTier(const std::string& gpu, jasperengine::Platform platform, const DeviceDetectionSettings& settings);
    // "rule 2 of Device Detection asks for memory or CPU cores, which are not known here: a real one may get another tier"
    std::string unsureRuleText(int rule);

}
