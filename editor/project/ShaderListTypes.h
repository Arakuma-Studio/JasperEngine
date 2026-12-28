// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What reading the closed scenes' shader keys takes and says (ProjectShaders::refreshClosedSceneShaderKeys).
// Apart from ProjectShaders.h for ExportWindow.h, which holds a status and which many sources read.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace jasperengine::editor{

    // A scene of the project whose file cannot be read: the shader list holds what it last knew of it
    struct UnreadableScene {
        std::string name;
        std::string path;   // project-relative
        std::string error;
    };

    // How much ProjectShaders::refreshClosedSceneShaderKeys may read before it stops and says what is left
    struct ShaderListLimit {
        size_t maxScenes = SIZE_MAX;
        std::int64_t maxMillis = -1;  // -1: no limit
        std::uintmax_t maxFileBytes = UINTMAX_MAX;
    };

    struct ShaderListStatus {
        std::vector<std::string> pendingScenes;   // not read yet (their names): their keys are the last known
        std::vector<UnreadableScene> unreadableScenes;
        size_t scenesRead = 0;
        size_t filesHashed = 0;                   // closed scene files hashed to tell whether they changed
        bool complete() const { return pendingScenes.empty(); }
    };

}
