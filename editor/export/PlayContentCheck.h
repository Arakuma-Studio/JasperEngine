// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Check Build Content in Play (docs/specs/scene-check-presets-build-content.md R12-R17, D7): while
// editor Play runs, every file the game loads is compared with what a build would ship. On when the
// project strips anything: Asset Stripping is Referenced Only, Exclude From Build has a glob, or the
// active Build Profile excludes paths or labels; otherwise Play sets nothing up. The plan is the
// exporter's (AssetStrippingPlan), cached by a key of the dependency index, the asset database,
// the in-memory edges of unsaved documents, the sources the plan reads (Lua, C++, JSON,
// project.yaml), the stripping settings, the scenes in build and the active profile, so a Play start
// with an unchanged key reuses it. The first load of each left-out path logs one Console warning
// (the Lua traceback of the load when Lua made it) and joins the session's list, which agents read
// from the play stop result and get_build_report.

#include "export/AssetStripping.h"
#include "buildprofile/BuildProfile.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;

    struct PlayContentLoad {
        std::string path;        // project-relative
        std::string reason;      // "unreferenced", "excluded: <glob>", "profile: <name> (<why>)"
        std::string scene;       // the scene that played
        std::string traceback;   // the Lua stack of the load, "" when the engine loaded it
    };

    class PlayContentCheck {
    public:
        // the Console warning's first words: its row actions key on them
        static constexpr const char* PREFIX = "Check Build Content: ";
        static constexpr size_t kMaxLoads = 500;

        static PlayContentCheck& get();

        // R12: whether the project strips anything a build ships
        static bool strips(Project& project);
        // At Play start (main thread): sets the engine's check when strips(); false (and nothing
        // set up) otherwise. Clears the last session's list either way
        bool begin(Project& project, const std::string& sceneName);
        // At Stop: the check is off, the list stays until the next begin (R17)
        void end();

        // the last (or current) session ran the check
        bool ran() const;
        std::vector<PlayContentLoad> loads() const;
        // every left-out load, past kMaxLoads too
        size_t count() const;
        // plans made since the editor started (a cached start makes none)
        uint64_t plansMade() const;

        // the setting that ships it: "Always Include (player.always_include)", the Exclude From
        // Build glob, or the profile
        static std::string settingFor(const std::string& reason);
        // the path a Console warning names, "" for another line
        static std::string pathOfMessage(const std::string& message);
        // R16: Add to Always Include, one undo step on the project history; false when it is in
        // already or the path is not left out as unreferenced
        static bool addToAlwaysInclude(Project& project, const std::string& projectRelative);

        // R22: the rows for agents ({path, reason, scene, traceback}, at most `limit`), and the
        // `next` naming the setting to change ("" without rows)
        mcp::Json rowsJson(size_t limit) const;
        std::string next(Project& project) const;

    private:
        class Checker;

        mutable std::mutex mutex;
        std::vector<PlayContentLoad> rows;
        size_t total = 0;
        bool checked = false;
        std::string sessionScene;
        // the cached plan and its key
        std::string planKey;
        std::shared_ptr<const AssetStrippingPlan> plan;
        uint64_t planCount = 0;

        void record(const std::string& path, const std::string& reason, const std::string& traceback);
        static std::string keyOf(Project& project);
    };

}
