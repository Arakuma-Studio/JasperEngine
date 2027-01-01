// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What a material's shader costs on a phone, under its rows (docs/specs/S108-shader-cost.md R21), and the picker's way
// to set the measuring up.

#include "ecs/Entity.h"
#include "shader/ShaderBuildTypes.h"
#include "shadercost/ShaderCostRows.h"
#include "window/dialog/ShaderCostSetupDialog.h"

#include <functional>
#include <map>
#include <optional>
#include <tuple>

namespace jasperengine {
    class Scene;
}

namespace jasperengine::editor {

    class Project;

    class InspectorShaderCost {
    public:
        InspectorShaderCost();

        // What the row is of: a scene's GameObject, and its submesh or -1 - its component's ShaderType. NULL_ENTITY: the
        // scene's post-processing pass of that index
        using Target = std::tuple<const Scene*, Entity, int>;
        // One line under a shader's rows; nothing without malioc or before the first measurement ends. `variant` is
        // asked only when there is something to show, and a few times a second at most: it resolves the scene for the
        // phone's tier.
        void row(Project* project, const Target& target, const std::function<std::optional<ShaderKey>()>& variant);
        // At the end of a shader picker's list, only while malioc is missing
        void pickerEntry(Project* project);
        // The setup dialog, once a frame
        void show();

    private:
        struct Variant {
            std::optional<ShaderKey> key;
            double asked = 0.0;
        };
        shadercost::ShaderCostRows rows;
        std::map<Target, Variant> variants;
        ShaderCostSetupDialog setup;
    };

}
