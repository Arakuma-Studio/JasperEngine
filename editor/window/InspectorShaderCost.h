// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What a material's shader costs on a phone, under its rows (docs/specs/S108-shader-cost.md R21), and the picker's way
// to set the measuring up.

#include "shader/ShaderBuildTypes.h"
#include "shadercost/ShaderCostRows.h"
#include "window/dialog/ShaderCostSetupDialog.h"

#include <functional>
#include <optional>

namespace jasperengine::editor {

    class Project;

    class InspectorShaderCost {
    public:
        InspectorShaderCost();

        // One line under a shader's rows; nothing without malioc or before the first measurement ends. `variant` is
        // asked only when there is something to show.
        void row(Project* project, const std::function<std::optional<ShaderKey>()>& variant);
        // At the end of a shader picker's list, only while malioc is missing
        void pickerEntry(Project* project);
        // The setup dialog, once a frame
        void show();

    private:
        shadercost::ShaderCostRows rows;
        ShaderCostSetupDialog setup;
    };

}
