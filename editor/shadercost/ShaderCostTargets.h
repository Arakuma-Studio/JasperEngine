// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What to measure (docs/specs/S108-shader-cost.md R21, R22): the shader variants a GameObject, a scene or a shader's
// name stands for, as an Android build draws them. Main thread, over a loaded scene; nothing here compiles.

#include "ecs/ComponentFwd.h"
#include "ecs/Entity.h"
#include "render/Render.h"
#include "shader/ShaderBuildTypes.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine {
    class Scene;
}

namespace jasperengine::editor {
    class Project;
    struct SceneProject;
}

namespace jasperengine::editor::shadercost {

    // Whose source a shader is: what can be done about its cost depends on it
    enum class ShaderSource { Engine, Library, Project };
    const char* sourceName(ShaderSource source);   // "engine" "library" "project"

    // One variant, and what draws with it
    struct DrawnShader {
        ShaderKey key;
        // "color" "extra_pass" for a GameObject's, the pass's type for a scene's ("post_process", "bloom", "ssao")
        std::string pass = "color";
        std::vector<Entity> entities;   // empty: a full-screen pass, or a shader asked for by name
        int submesh = -1;               // of the first entity, when it draws a mesh
        bool material = false;          // that submesh's own material names the shader, not its mesh or its scene
        uint32_t sceneId = 0;           // the entities' scene, when it is not the one asked for (a layer drawn over it)
        // Of a counted frame (frameShaders): the pixels it shades, every overlap counted. nullopt with `uncounted`,
        // why, when they are not known: never zero
        std::optional<double> fragments;
        std::string uncounted;
    };

    struct ShaderTargets {
        std::vector<DrawnShader> shaders;
        // shaders the scene may draw with that are not in the list, a sentence each: never counted as free
        std::vector<std::string> unlisted;
        double framePixels = 0.0;       // of the counted frame; 0: no frame was counted
        std::string frameError;         // why it was not, when one was asked for
    };

    // One shader of a drawn frame (ShaderCoverage.h), as the editor drew it
    struct FrameShader {
        ShaderKey key;
        bool fullScreen = false;
        std::optional<double> fragments;
        std::string uncounted;
        Entity entity = NULL_ENTITY;     // of its first draw
        const Scene* scene = nullptr;
    };

    // The variant an Android build draws where the editor draws `key`: no editor views, no High shadow filters unless
    // the project cooks them for GLES3
    ShaderKey phoneVariant(ShaderKey key);
    ShaderSource sourceOf(ShaderKey key);
    // The project's or the library's shader without its features, "" for a built-in one
    std::string shaderBase(ShaderKey key);

    // The name analyze_shader takes: shaderBase, or a built-in variant's spec, "mesh:Ult,Uv1"
    std::string shaderName(ShaderKey key);
    // The project's fragment file, project-relative; "" for an engine or library shader
    std::string shaderFile(Project* project, ShaderKey key);

    // Who draws with it: "Rock and 3 more", "the bloom pass", "Hud (Overlay)" in a layer; `sceneId` is the scene asked for
    std::string usersText(Project* project, uint32_t sceneId, const DrawnShader& drawn);

    // Every mesh and shader the scene asked for is there
    bool sceneLoaded(Scene* scene);
    // The submeshes of a GameObject's mesh, 0 without a mesh
    unsigned int submeshCount(Scene* scene, Entity entity);

    // The colour variant submesh `submesh` of a loaded mesh draws with on a phone (the mobile lobes of the built-in
    // Lit); nullopt while the mesh loads
    std::optional<ShaderKey> submeshShader(Project* project, Scene* scene, const MeshComponent& mesh, unsigned int submesh);

    // The variant a GameObject's UI, points, line, trail or sky component draws with; nullopt without one of that type
    std::optional<ShaderKey> componentShader(Scene* scene, Entity entity, ShaderType type);

    // The colour variants of a GameObject, its extra pass included; a mesh that is not loaded gives the ones it will
    // load with. One that draws nothing itself gives its children's. `submesh` -1: all of them. Its shadow and depth passes are shared with other objects: not listed.
    ShaderTargets entityShaders(Project* project, SceneProject* sceneProject, Entity entity, int submesh = -1);
    // Every colour variant of a scene's GameObjects (foliage and splines included) and its full-screen passes, once each
    ShaderTargets sceneShaders(Project* project, SceneProject* sceneProject);
    // The shaders of the scenes a frame drew, the first the one asked for, with what each covers: 0 for one the frame did
    // not draw, and a shader the frame drew that no scene lists is added
    ShaderTargets frameShaders(Project* project, const std::vector<SceneProject*>& scenes, const std::vector<FrameShader>& drawn, double framePixels);
    // For a frame counted before its scene had loaded: a shader it did not draw may only be late, so its pixels are not
    // known, and the list says that it can change
    void countedWhileLoading(ShaderTargets& targets);
    // The shaders every open scene draws, and the project's own shaders no open scene uses, in their default variant
    ShaderTargets projectShaders(Project* project);
    // A fork's path (with or without .vert or .frag), "library:<name>", a UI effect's .frag or a built-in spec
    // ("mesh:Ult,Uv1"). One the open scenes draw gives the variants they draw; else its default one.
    // Empty with `error` when it is none of them.
    ShaderTargets namedShaders(Project* project, const std::string& shader, std::string& error);

    // ---- a scene's meshes and systems for the rest of Shader Cost, so that this source alone includes them
    // (tools/check_fanout.py)

    // The submeshes whose material draws with a project or library shader, whatever its features
    std::vector<int> submeshesUsing(Scene* scene, Entity entity, const std::string& shader);
    void updateForDrawing(Scene* scene);
    void releaseView(Scene* scene, uint32_t viewId);

}
