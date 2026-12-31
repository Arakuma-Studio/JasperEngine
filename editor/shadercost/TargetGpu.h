// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <string>

namespace jasperengine::editor::shadercost {

    // One GPU of Project Settings > Quality > Shader Cost (ShaderCostSettings.h)
    struct TargetGpu {
        std::string core;     // malioc's name: "Mali-G57", "Mali G1" (case and space matter to it)
        bool main = false;    // the one that sorts lists and decides "cheaper"; exactly one of a list

        bool operator==(const TargetGpu&) const = default;
    };

}
