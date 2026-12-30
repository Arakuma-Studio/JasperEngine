// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's C++ and Lua scripts: the properties their files declare, the files an entry names, what a C++ build
// compiles, its reload during Play and the Lua breakpoints, reached as project->scripts(). Apart from
// Project.h: a new method here rebuilds the sources that use them, not every reader of Project.

#pragma once

#include "GeneratorTypes.h"
#include "Project.h"
#include "util/ImplPtr.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace jasperengine{
    struct ScriptEntry;
}

namespace jasperengine::editor{

    class ScriptBreakpoints;    // editor/util/ScriptBreakpoints.h
    class ScriptPropertyCache;  // editor/util/ScriptPropertyCache.h

    class ProjectScripts{
    private:
        ImplRef<Project::Impl> impl;   // it holds no state: Project's private part does
        Project& facade();
        const Project& facade() const;

    public:
        explicit ProjectScripts(Project::Impl& impl): impl(impl) {}
        ProjectScripts(const ProjectScripts&) = delete;
        ProjectScripts& operator=(const ProjectScripts&) = delete;

        // The C++ scripts the build compiles: every scene's and the build prefabs'
        std::vector<SceneScriptSource> getBuildCppScripts() const;
        // the C++ scripts a loaded scene's Script components name, into its list
        void updateSceneCppScripts(SceneProject* sceneProject);
        // Writes what a C++ build of the scripts needs (scene and prefab sources, the generated
        // CMakeLists.txt), as Play does before it builds, without playing: the C++ script lists
        // of the loaded scenes are collected again first. An open scene is cooked again only when
        // something its cook reads changed. Returns the scripts the build compiles.
        // Main thread, not while playing (MCP compile_scripts).
        std::vector<SceneScriptSource> prepareScriptBuild();

        // What the Play library and the exports compile: project->settings().getScriptDirs() plus plugins/native/cpp
        // (the C++ native plugins) when that folder exists
        std::vector<std::filesystem::path> getBuildScriptDirs() const;
        // Before a C++ build: a project whose C++ or CMake names an engine library its engine-api
        // copy was synced without gets every library's headers (util/EngineApiSync.h)
        void ensureEngineLibraryHeaders();
        // plugins/native/cpp has C++ sources (the Play library is built for them)
        bool hasNativeCppPlugins() const;

        // The user's Lua breakpoints (docs/specs/script-debugging.md R27): per user, kept in the
        // workspace file, handed to the engine on every change (ScriptBreakpoints::apply)
        ScriptBreakpoints& getScriptBreakpoints();
        const ScriptBreakpoints& getScriptBreakpoints() const;

        // the declared properties of every script in the scene, from the saved files (one cache
        // for the pass when none is given)
        void updateAllScriptsProperties(uint32_t sceneId, ScriptPropertyCache* cache = nullptr, bool markModified = true);
        // Returns true when a script property definition changed. inMemoryContent: the code being
        // edited of the file at inMemoryPath. cache: shared by the calls of one pass. markModified
        // false: the lists only follow the script files (written with the next save, as a load does)
        // A value that held its property's old default takes the new one (logged: by the cache's
        // pass when one is given, else at once)
        bool updateScriptProperties(SceneProject* sceneProject, Entity entity, std::vector<ScriptEntry>& scripts, const std::string& inMemoryContent = "",
                                    const std::string& inMemoryPath = "", ScriptPropertyCache* cache = nullptr, bool markModified = true);
        // Every script of a registry (a prefab asset's) refreshed the same way; owner names it in the log
        bool updateRegistryScriptProperties(EntityRegistry* registry, const std::string& owner, ScriptPropertyCache* cache);
        // Where a script entry's properties come from (absolute, normalised): the Lua file, or the
        // C++ header; empty when it names none
        std::filesystem::path scriptPropertyFile(const ScriptEntry& entry) const;
        // the C++ source of an entry (the Lua file of a Lua one), absolute and normalised
        std::filesystem::path scriptSourceFile(const ScriptEntry& entry) const;
        // entry reads its properties from, or runs, the file at `absolute`
        bool scriptEntryUsesFile(const ScriptEntry& entry, const std::filesystem::path& absolute) const;

        // ---- C++ scripts reloaded during Play (S23 R10-R13; ScriptReloadService drives it)
        // Play loaded a C++ script library
        bool hasCppPlayLibrary() const;
        // Starts the rebuild of the scripts (the old library keeps running); false and why
        // when it cannot (no library, the generation cap, a build already running)
        bool startCppReload(const std::vector<std::filesystem::path>& changed, std::chrono::steady_clock::time_point firstSeen, std::string& error);
        // Every frame while it builds, at the frame boundary: the new library is checked,
        // loaded next to the old one and swapped in once the build ends
        void updateCppReload();
        // Cancel Build: the reload's build stops (the old library keeps running)
        void cancelCppReload();

        // ---- The C++ scripts of closed scenes, from their files
        // A closed scene's C++ scripts (Play builds them: SceneManager can load the scene while
        // playing), read from its file once per version of it (its write time): a scene without
        // any, as in a Lua-only project, would otherwise be decoded again on every Play. True if
        // it read the file now.
        bool collectClosedSceneCppScripts(SceneProject& sceneProject);
        // The C++ script list the scene file's header has (what it had when saved), as a closed
        // scene gets at project load; forgets collectClosedSceneCppScripts' read of it
        void readSceneFileCppScripts(SceneProject& sceneProject);
        // How many times that read a scene file (tests)
        size_t getClosedSceneScriptReads() const;
    };

}
