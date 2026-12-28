// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The generator's input that an open scene and Project's topics hold or return by value: apart from
// Generator.h, so that the sources that read their headers do not bring the generator

#pragma once

#include "registry/TagManager.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace jasperengine::editor {

    struct ScriptPropertyInfo {
        std::string name;
        bool isPtr;
        std::string ptrTypeName;
    };

    struct SceneScriptSource {
        fs::path path;
        fs::path headerPath;
        std::string className;
        std::vector<ScriptPropertyInfo> properties;
    };

    struct PrefabSceneInfo {
        std::filesystem::path prefabPath; // relative path of the .prefab file
        std::string guid;                 // the prefab's asset GUID (the path follows it)
    };

    // Values must stay in sync with the JASPERENGINE_WINDOW_MODE macro consumed by
    // the engine platform backends (0 = windowed, 1 = maximized, 2 = fullscreen).
    enum class WindowMode {
        WINDOWED = 0,
        MAXIMIZED = 1,
        FULLSCREEN = 2
    };

    // Initial window state for generated/exported desktop builds.
    // Web and mobile targets ignore these settings.
    struct WindowSettings {
        WindowMode mode = WindowMode::WINDOWED;
        unsigned int width = 1280;
        unsigned int height = 720;
        bool resizable = true;
        std::string title = "JasperEngine";
    };

    // Layer Collision Matrix of Project Settings > Physics or Physics 2D: index = layer,
    // bit j set when that layer and layer j collide (kept symmetric)
    using LayerCollisionRows = std::array<uint32_t, MAX_LAYERS>;

}
