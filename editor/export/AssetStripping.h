// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What a build ships (docs/specs/S98-editor-tooling-gaps.md REQ-8 to REQ-12, D3): Project Settings
// > Player > Build > Asset Stripping. Ship All Assets ships the assets folder as before; Referenced
// Only ships the closure, over the dependency index, of the build's scenes, project.yaml, every Lua
// and C++ source, the files their string literals name, what the paths a Lua script builds at
// runtime may name (AssetIndex::RuntimePath), and Always Include. Exclude From Build
// leaves its matches out under either mode and wins over Always Include. Lua sources, shader
// sources, scenes and data files always ship (only the file types below can be stripped).

#include "Project.h"
#include "util/BuildGlob.h"

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor {

    // MCP and the Build Report: "ship_all", "referenced_only"
    const char* assetStrippingModeName(AssetStrippingMode mode);
    bool assetStrippingModeFromName(const std::string& name, AssetStrippingMode& mode);

    // The settings with one glob added (on) or removed (off) from Always Include or Exclude From
    // Build: the Project window's toggles
    AssetStrippingSettings withBuildGlob(const AssetStrippingSettings& settings, bool exclude, const std::string& glob, bool on);

    // What a path a shipped script builds at runtime made Referenced Only keep: every strippable
    // asset its pattern ("assets/ui/icons/*.png") matches. A broad one (a prefix that names no
    // folder below the assets folder) keeps all under it, and the build warns.
    struct RuntimePathKept {
        std::string script;     // project-relative
        uint32_t line = 1;
        std::string pattern;    // project-relative, '*' the runtime part
        bool broad = false;
        size_t count = 0;
        uint64_t bytes = 0;
    };

    class AssetStrippingPlan {
    public:
        // Main thread (the dependency index and its overlay of unsaved documents). Under Ship All
        // Assets it runs no closure (REQ-43).
        static AssetStrippingPlan make(Project& project);

        bool referencedOnly() const { return settings.mode == AssetStrippingMode::ReferencedOnly; }
        // "" when the file ships, else "unreferenced" or "excluded: <glob>"
        std::string leftOutReason(const std::string& projectRelative) const;
        // a reference found after the closure (an FBX import's linked textures)
        void keep(const std::string& projectRelative);
        const std::set<std::string>& referenced() const { return kept; }
        // the runtime-built paths of the shipped scripts and what they kept, in script order
        const std::vector<RuntimePathKept>& runtimePathsKept() const { return runtimeKept; }
        // W-RUNTIME-PATH-BROAD: what each broad one keeps and what the user can do about it
        std::vector<std::string> broadRuntimePathWarnings() const;

        // The file types Referenced Only may leave out: textures, models, audio, video, fonts,
        // materials, prefabs, UI documents and stylesheets, animation and particle assets, sprite
        // and tile assets, Title Art, voxel volumes, .mesh assets
        static bool isStrippable(const std::string& projectRelative, const std::string& assetsDir);

        // make() in slices: Check Build Content in Play plans a large project over several editor
        // frames instead of stalling Play's start (scene-check-presets-build-content R29). Main
        // thread, like make(); the constructor reads the build's scenes, so it runs at once.
        class Builder {
        public:
            explicit Builder(Project& project);
            ~Builder();
            Builder(const Builder&) = delete;
            Builder& operator=(const Builder&) = delete;
            // works until `budgetMs` has passed (at least one unit of work); true once the plan is whole
            bool step(double budgetMs);
            bool done() const;
            AssetStrippingPlan take();

        private:
            struct State;
            std::unique_ptr<State> state;
        };

    private:
        AssetStrippingSettings settings;
        std::string assetsDir;
        std::set<std::string> kept;
        std::vector<RuntimePathKept> runtimeKept;
    };

}
