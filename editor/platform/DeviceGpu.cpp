// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "platform/DeviceGpu.h"

#include "device/DeviceSettings.h"

#include <cstring>

namespace jasperengine::editor::platform {

namespace {

    std::string gpuTrimmed(const std::string& text) {
        const size_t first = text.find_first_not_of(" \t\r\n");
        return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    }

    // what follows `before` in `text`, up to `until` or the end; "" without it
    std::string gpuBetween(const std::string& text, const char* before, const char* until, bool last = false) {
        size_t at = last ? text.rfind(before) : text.find(before);
        if (at == std::string::npos) return "";
        at += std::strlen(before);
        return gpuTrimmed(text.substr(at, text.find(until, at) - at));
    }

}

void DeviceGpu::read(const std::string& line) {
    // Engine::systemViewLoaded; a line of the game's own that starts the same comes later
    if (const size_t at = line.find("Graphics: "); gpuName.empty() && at != std::string::npos) {
        const size_t version = line.find("; ", at);
        const size_t device = version == std::string::npos ? version : line.find("; ", version + 2);
        if (device != std::string::npos) gpuName = gpuTrimmed(line.substr(device + 2));
        return;
    }
    // Device.cpp's lines
    const size_t at = line.find("Device tier: ");
    if (at == std::string::npos) return;
    const std::string text = line.substr(at);
    int rank = 1;
    std::string label;
    if (text.find("(Device.setTier or --device-tier)") != std::string::npos) rank = 3;
    else if (text.find("(forced by ") != std::string::npos) rank = 2;
    if (rank > 1) {
        label = gpuBetween(text, "Device tier: ", " (");
    } else if (label = gpuBetween(text, "the project forces ", "\n"); !label.empty()) {
        rank = 2;
    } else {
        label = gpuBetween(text, ", tier ", " (", true);
    }
    // the detection names the GPU too: in a browser it knows the real one, "Graphics:" the generic "WebKit WebGL"
    for (const char* after : {", rule ", ", unknown GPU"})
        if (const std::string detected = text.find(after) == std::string::npos ? "" : gpuBetween(text, "Device tier: ", after);
            !detected.empty() && detected != "No GPU name")
            gpuName = detected;
    DeviceTier tier = DeviceTier::Low;
    if (rank < tierRank || !DeviceNames::tierFromName(label.c_str(), tier)) return;
    tierRank = rank;
    tierName = DeviceNames::tier(tier);
}

}
