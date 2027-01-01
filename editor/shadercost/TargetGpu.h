// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <string>

namespace jasperengine::editor::shadercost {

    // One GPU of Project Settings > Quality > Shader Cost (ShaderCostSettings.h)
    struct TargetGpu {
        std::string core;     // malioc's name: "Mali-G57", "Mali G1" (case and space matter to it)
        bool main = false;    // the one that sorts lists and decides "cheaper"; exactly one of a list
        double maxShaderCycles = 0.0;   // the limit of any one fragment shader, in cycles per pixel; 0: none
        double maxFrameCycles = 0.0;    // the limit of a frame, in cycles per screen pixel; 0: none

        bool operator==(const TargetGpu&) const = default;
    };

    // What an Android or web build does over those limits, or when they cannot be checked
    enum class BudgetAction { Off, Warn, Fail };

}
