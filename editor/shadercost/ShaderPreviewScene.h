// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The scene the `preview` view of a comparison draws (docs/specs/S108-shader-cost.md R30): one version of a mesh shader
// on a sphere and on a quad, private to the comparison, so no open scene changes. Each version has one, built alike.
//
// The objects are given the vertex data, lights, fog and environment that make the engine pick the variant that was
// measured. mismatch() says when it picked another one (a terrain's, an instanced mesh's): what is drawn is then not the
// code that was measured.
//
// Main thread, in the editor's frame.

#include "math/Vector3.h"
#include "render/OffscreenDraw.h"
#include "shader/ShaderBuildTypes.h"
#include "shader/ShaderUniforms.h"
#include "shadercost/ImageCompare.h"
#include "shadercost/ShaderCostTier.h"
#include "texture/Material.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace jasperengine {
    struct PostProcessingSettings;
}

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    inline constexpr int kPreviewSize = 512;
    inline constexpr double kPreviewTimes[] = {0.0, 1.7, 1000.0};

    // What the objects draw with beside the shader
    struct PreviewMaterial {
        Material material;
        ShaderUniformValues uniforms;                       // the mesh's own values, for a fork without a manifest
        std::shared_ptr<const PostProcessingSettings> post; // of the scene it is from
        bool fromScene = false;                             // else made up: test textures and default values
    };
    // Of the first GameObject of the open scenes that draws `key` on a phone of `device`'s tier; else a made up one
    PreviewMaterial previewMaterial(Project* project, ShaderKey key, const CostDevice& device = {});

    struct PreviewView {
        enum class Shape { Sphere, Quad };
        Shape shape = Shape::Sphere;
        int lights = 0;          // 0: a directional light on dark; 1: a point light beside it on a bright background
        double time = 0.0;       // the shader time
        bool random = false;     // random parameters instead of the material's

        std::string name() const;   // "sphere, lights 1, 1.7 s, random values"
    };

    class ShaderPreviewScene {
    public:
        // `shader`: the version's name with its features; it draws where `key` (the measured variant) is drawn.
        // `directionalLights`: in a scene of directional lights alone, so the views have no point light
        ShaderPreviewScene(Project* project, ShaderKey key, const std::string& shader, const PreviewMaterial& material, bool directionalLights = false);
        ~ShaderPreviewScene();
        ShaderPreviewScene(const ShaderPreviewScene&) = delete;
        ShaderPreviewScene& operator=(const ShaderPreviewScene&) = delete;

        // The same `seed` gives every version the same random values. Wait: call again on a later frame.
        OffscreenDraw draw(const PreviewView& view, uint32_t seed, FloatImage& image, std::string& waitingFor);
        // How the drawn variant differs from the measured one; "" when it is the same. Once it drew. Both as a phone
        // of `device`'s tier draws them (costTier)
        std::string mismatch(const CostDevice& device = {}) const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    // Random values for a material inside the ranges its shader declares (its colours and factors, for one without a manifest)
    void randomizeMaterial(Material& material, const std::string& shader, uint32_t seed);

}
