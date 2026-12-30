// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Sources a project shader draws with instead of its files: how Shader Cost draws two versions of one shader in the same
// state (docs/specs/S108-shader-cost.md R29, R33). ShaderBuilder and the shader manifests ask here first.
//
// - Only what the editor draws follows an override: an export, the shader lists and check_shader read the files.
// - An overridden build is never read from or written to the shader disk cache.
// - A name no file has ("shaders/water~before") works too: a private scene draws it beside the real one.
//
// Whoever sets or removes one then calls ProjectShaders::invalidateCustomShaders for that shader. Set on the main thread;
// read on any.

#include "shader/ShaderVariantCompiler.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>

namespace jasperengine::editor {

    struct ShaderSourceOverride {
        // every project file of the shader, by the path its reader is asked for; one that is not here does not exist for it
        std::map<std::string, std::string> files;
        ShaderVariantCompiler::SpirvFilterFn filter;   // empty: none

        bool read(const std::string& path, std::string& content) const;
    };

    class ShaderSourceOverrides {
    public:
        // `base`: the shader without its features; null removes it
        static void set(const std::string& base, std::shared_ptr<const ShaderSourceOverride> sources);
        // Of a custom shader name, features included; null when it draws its own files
        static std::shared_ptr<const ShaderSourceOverride> find(const std::string& customShader);
        // The file as the shader overriding it has it; false when none does
        static bool readFile(const std::string& path, std::string& content);
        static size_t count();
    };

}
