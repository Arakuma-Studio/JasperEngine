// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What Compare With... of the Shader Cost window offers (docs/specs/S108-shader-cost.md R35): the versions a project
// shader can be compared to. Main thread.

#include "render/Render.h"
#include "shader/ShaderBuildTypes.h"
#include "shadercost/ShaderVersions.h"

#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    struct CompareChoice {
        std::string id;      // ShaderCompareRequest::compareTo
        std::string label;   // "Measured 2026-12-31 14:05"
    };

    // The versions measured before, the newest first and without the one the files have now, then what it was copied from
    // and the last commit
    std::vector<CompareChoice> compareChoices(Project* project, const std::string& shader, ShaderType type);

    // The sources of a project shader as they are now, to keep once they are measured; nullopt for another's shader
    std::optional<ShaderVersion> versionToKeep(Project* project, ShaderKey key);

}
