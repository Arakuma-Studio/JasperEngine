// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's shaders: custom shader files (forks), the variant lists scenes and builds need, the warm-up list,
// Shader Globals and Shader Creation, reached as project->shaders(). Apart from Project.h: a new method here
// rebuilds the sources that use them, not every reader of Project.

#pragma once

#include "Project.h"
#include "project/ShaderListTypes.h"
#include "shader/ShaderBuildTypes.h"
#include "util/ImplPtr.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace jasperengine{
    struct ShaderGlobalDecl;
}

namespace jasperengine::editor{

    struct CustomShaderPaths;   // editor/util/Util.h
    struct ShaderVariantContent;    // editor/shader/ShaderVariantCollector.h
    struct ShaderCreationProjectSettings;   // editor/Generator.h
    struct ShaderOverrides;     // editor/project/ProjectSettingsTypes.h

    class ProjectShaders{
    private:
        ImplRef<Project::Impl> impl;   // it holds no state: Project's private part does
        Project& facade();
        const Project& facade() const;
        // ShaderVariantCollector::collectScene with what the project's scripts and settings add
        void collectContentShaderKeys(Scene* scene, const std::vector<Entity>& entities, const Project::ShaderKeyPrefabs& prefabs,
                                      std::set<ShaderKey>& shaderKeys) const;

    public:
        explicit ProjectShaders(Project::Impl& impl): impl(impl) {}
        ProjectShaders(const ProjectShaders&) = delete;
        ProjectShaders& operator=(const ProjectShaders&) = delete;

        static constexpr bool defaultRuntimeShadersEnabled = true;

        // ---- The project's shader list (docs/specs/S64-shader-lists.md). One source for an export,
        // generate_shaders, get_build_info, Play's startup and the Build Settings window:
        // refreshClosedSceneShaderKeys (not needed right after an export's saves), then
        // collectBuildShaderKeys, then finishBuildShaderKeys.
        //
        // Makes each closed scene's shaderKeys what an export would find: its file's keys and what
        // its content needs, computed from its file as an export's load and save do, without
        // drawing or any GPU work. Cached by the file's hash (ShaderListCache): an unchanged
        // project reads no scene. Main thread; a scene read is a load's stall, so what can take long
        // goes through `limit` and comes again for what is pending. Unreadable scenes are named.
        ShaderListStatus refreshClosedSceneShaderKeys(const ShaderListLimit& limit = {});
        // What the scenes need, normalized: each one's keys, and what an open one has loaded and
        // needs now. Any thread an export runs on. Keys of project forks whose sources are gone
        // are left out (the build could only fail on them), their names added to deadForks.
        // `onlyScenes`: those scenes alone (a content bundle's, content-bundles.md R4).
        // `onlyDrawn`: takes the variants an open scene drew that its content does not give: the
        // list lacks them once the scene is closed
        void collectBuildShaderKeys(std::set<ShaderKey>& keys, std::set<std::string>* deadForks = nullptr,
                                    const std::set<uint32_t>* onlyScenes = nullptr, std::set<ShaderKey>* onlyDrawn = nullptr) const;
        // The list of a build from what the scenes need: what every build ships, the additions and
        // the warm-up list in (a deleted fork's left out, named in deadForks), the exclusions out.
        // `onlyPlayed`: takes the warm-up list's variants nothing else gives
        std::set<ShaderKey> finishBuildShaderKeys(const std::set<ShaderKey>& sceneKeys, const std::set<ShaderKey>& additions,
                                                  const std::set<ShaderKey>& exclusions,
                                                  std::set<std::string>* deadForks = nullptr, std::set<ShaderKey>* onlyPlayed = nullptr) const;

        // Runs `work` with the settings of a build that decide its variants (Shadow, Terrain and Device Tiers,
        // Light Mode, mobile material effects) in the project's place: a Build Profile's snapshot has its own. Main thread,
        // whose next frame sees the project's again
        void withSettingsOf(const Project& build, const std::function<void()>& work);

        // The standalone build reads shaders from the editor cache (JASPERENGINE_SHADER_PATH)
        // and cannot compile, so a variant the editor never draws with is missing there. The
        // keys are read from the scenes (main thread), the build runs anywhere. The same list as
        // an export's, whichever scenes are open (S64).
        std::set<ShaderKey> collectStandaloneShaderKeys();

        // Live-derive the shader keys a scene needs from its current components
        // (used at scene save and by the Export window's pre-populated list). With
        // includeRuntimeEntities, also every GameObject made during Play (scripts, prefab spawns)
        void collectSceneShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys,
                                    bool includeRuntimeEntities = false) const;
        // Removes the keys of project forks whose sources no longer resolve (deleted forks: what
        // the export's shader build would fail on), adding their names to deadForks
        void dropDeadForkKeys(std::set<ShaderKey>& shaderKeys, std::set<std::string>* deadForks = nullptr) const;
        // a project script sets the scene's maxLightsPerObject (the export then ships the lit
        // variants of every light capacity tier, see ShaderVariantCollector)
        bool scriptsSetLightCapacity() const;
        // a script sets the 2D ambient or the Light Steps (S78: variants of the 2D-lit meshes)
        bool scriptsSetLight2D() const;
        // a project script sets the scene's shadow quality
        bool scriptsSetShadowQuality() const;
        // a scene or a script of the build asks for High or Ultra shadows itself, not through a
        // platform's tier (Quality Auto): its build carries the High filters for every backend.
        // During an export, once the scenes have been loaded (Exporter::resolveShaderKeys)
        bool buildAsksForHighShadows() const;
        // every shadow quality the build's scenes and scripts can set (a bit per ShadowQuality)
        uint32_t buildShadowQualities() const;
        // a project script sets the scene's post-processing (both states of its colour variant bit ship)
        bool scriptsSetPostProcessing() const;
        // the PostProcessingSettings switches project scripts name (ShaderVariantCollector::
        // getScriptableEffectFields, getScriptableCavityFields), for the uber and Cavity variants
        // an export ships
        std::vector<std::string> scriptsPostProcessingFields() const;
        // a project script contains text
        bool scriptsMention(const char* text) const;
        // The shader keys a loaded scene needs, derived from content without drawing anything:
        // its GameObjects and every prefab of the build (one a script spawns into it), in every
        // lighting setup they can make (see ShaderVariantCollector)
        void collectRequiredShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys) const;
        // The build's prefabs as those keys read them (every scene's the same): gathered once for a
        // pass over many scenes, and what the gathering loaded goes with it
        std::unique_ptr<Project::ShaderKeyPrefabs, void (*)(Project::ShaderKeyPrefabs*)> gatherShaderKeyPrefabs() const;
        void collectRequiredShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys, const Project::ShaderKeyPrefabs& prefabs) const;
        // The shader keys a playing scene needs as its scripts left it: its GameObjects, those made
        // during Play too, in every lighting setup and Device Tier, as collectRequiredShaderKeys gives
        // for a scene that holds them. What it drew with (collectSceneShaderKeys) is this computer's alone
        void collectPlayedShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys, const Project::ShaderKeyPrefabs& prefabs) const;
        // the terrain Quality tiers the build's prefabs ask for (ProjectCook::getTerrainTiersOf)
        uint32_t prefabTerrainTiers() const;
        // The shader keys a save writes into the scene file (shaderKeys): what the content needs
        // (collectRequiredShaderKeys) and the keys it had (its file's), never what
        // has drawn, so the same scene saves the same list whatever rendered before
        void collectSavedShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys, const Project::ShaderKeyPrefabs* prefabs = nullptr) const;

        // Project Settings > Build > Runtime Shader Compilation: an exported build carries
        // the shader compiler and builds the variants it does not ship precompiled
        // (scripted meshes and materials) instead of leaving out what draws with them.
        // The editor always compiles.
        void setRuntimeShadersEnabled(bool enabled);
        bool isRuntimeShadersEnabled() const;

        // Project Settings > Graphics > Shader Globals. Setting them validates nothing (callers
        // do: ShaderGlobals::validate) and declares them to the engine's ShaderGlobals (the
        // Scene and Game views and a running Play read them at once)
        void setShaderGlobals(const std::vector<ShaderGlobalDecl>& decls);
        const std::vector<ShaderGlobalDecl>& getShaderGlobals() const;
        void applyShaderGlobals() const;
        // a Play starts and stops with the declared defaults (the values scripts set are gone)
        void resetPlayShaderGlobals() const;

        // Shader fork files. A fork path (customShader, a material's shader, an include) is
        // project-relative; one the project root does not have is looked up in the assets
        // directory, the assets-relative spelling ("shaders/x" for "assets/shaders/x"). The
        // game resolves both alike: its asset root holds the assets directory and, at their
        // project-relative paths, every shader source (Exporter::copyCustomShaderSources,
        // which wins on a clash, as the project root wins here). The one place of the rule:
        // the absolute file, or empty when neither root has it.
        static std::filesystem::path findShaderFile(const std::filesystem::path& projectRoot, const std::filesystem::path& assetsRoot,
                                                    const std::string& relative);
        // the project-relative path of the file a fork path resolves to (as given when none has
        // it), to show, open and match it
        std::string resolveShaderFile(const std::string& relative) const;
        // Util::resolveCustomShaderPaths with each entry point through resolveShaderFile
        CustomShaderPaths resolveCustomShaderFiles(const std::string& customShader) const;
        // reads a fork file as the shader compilers and manifests see it
        bool readShaderFile(const std::string& relative, std::string& content) const;

        ShaderOverrides& getShaderOverrides();
        const ShaderOverrides& getShaderOverrides() const;

        // Project Settings > Graphics > Shader Creation (spec S32): the budget and warm draws apply
        // to the editor at once, asynchronous creation on its next start; exports bake them in
        const ShaderCreationProjectSettings& getShaderCreationSettings() const;
        void setShaderCreationSettings(const ShaderCreationProjectSettings& settings);
        // the project's shader warm-up list (ShaderWarmup), next to project.yaml
        std::filesystem::path getShaderWarmupPath() const;
        // Stop of a Play that recorded: the run's entries merged into the list file
        void finishShaderWarmupRecording();
        // What a Play session of a scene gives the builds
        struct PlayedShaderKeys {
            std::set<ShaderKey> drawn;      // the variants it drew with
            std::set<ShaderKey> reachable;  // those its objects can draw with elsewhere (collectPlayedShaderKeys)
        };
        // Stop: the variants of a Play session that the played scenes' own lists lack go to the
        // warm-up list (S98 REQ-27), never into a scene file; the reachable ones no Play drew with are
        // listed to ship alone. `played`: by the editor scene each ran for
        void addPlayShaderKeysToWarmup(const std::map<uint32_t, PlayedShaderKeys>& played);
        // `recorded` (a list's text, or empty), `variants` and `shipOnly` ones merged into the list
        // file, which is written (sorted, atomically) only when that changes it; true when it was written
        bool mergeIntoShaderWarmup(const std::string& recorded, const std::set<ShaderKey>& variants, const std::set<ShaderKey>& shipOnly = {});
        // empties the list file (and a recording in progress)
        bool clearShaderWarmup();

        // Flushes compiled forked-shader caches and flags meshes that use a custom
        // shader for reload, so editing a shader source file updates the viewport.
        void invalidateCustomShaders();
        // Only the forks `which` names (their custom shader name): the hot reload of some shader
        // files keeps every other fork bound (S05 R11)
        void invalidateCustomShaders(const std::function<bool(const std::string& fork)>& which);
    };

}
