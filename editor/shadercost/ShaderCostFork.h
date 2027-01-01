// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Copying a listed shader into the project to change it: what fork_shader takes for a row of analyze_shader, and the
// Shader Cost window's Fork, one undo step for every GameObject that draws with the shader. And what an older copy of Lit
// does not have yet.

#include "ecs/Entity.h"
#include "render/Render.h"
#include "shadercost/ShaderCostFindings.h"
#include "shadercost/ShaderCostTargets.h"
#include "shadercost/ShaderVersions.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class ForkShaderCmd;
    class Project;
    struct SceneProject;
}

namespace jasperengine::editor::shadercost {

    struct ForkTarget {
        enum class Kind {
            None,          // a project's shader already, or an engine pass nothing points at
            Component,     // the component's Custom Shader
            Material,      // the submesh's material shader (a library shader)
            PostProcess    // a pass of the scene
        };
        struct Use {
            Entity entity = NULL_ENTITY;
            int submesh = 0;    // Material
        };
        Kind kind = Kind::None;
        ShaderType type = ShaderType::MESH;
        std::string library;        // "library:water" to copy; "" copies the built-in one of `type`
        std::vector<Use> uses;      // Component and Material: what points at the copy, the first drawn first
        int pass = -1;              // PostProcess
    };

    // `scene` is the one of the shader's entities; null for a shader asked for by name
    ForkTarget forkTarget(SceneProject* scene, const DrawnShader& drawn);

    // Writes the copy into `directory` (project-relative) and points every use at it, as one step. nullptr for None or
    // without a use. `materialChanged`: called for each submesh whose material names another shader now, by the step, its
    // undo and its redo: a material linked to a .material file has to be written there each time, as the Inspector does.
    std::unique_ptr<ForkShaderCmd> forkCommand(Project* project, SceneProject* scene, const ForkTarget& target, const std::filesystem::path& directory,
                                               const std::string& name, bool forkIncludes,
                                               const std::function<void(const ForkTarget::Use&)>& materialChanged = nullptr);

    // ---- Lit's variant without point and spot light code, for a scene of directional lights alone. A fork takes it by a
    // line of its .frag (RenderSystem::supportsDirectionalOnly), which the forks made before it do not have.

    // The variant `version` draws with in such a scene, where the project's files draw with `key`
    ShaderKey directionalVariant(ShaderKey key, const ShaderVersion& version);
    // What a row of the list gains from that line; nullopt when it has the line, has no use for it or is no copy of Lit
    std::optional<CostFinding> directionalVariantMissing(const DrawnShader& drawn, const ShaderVersion& version);

}
