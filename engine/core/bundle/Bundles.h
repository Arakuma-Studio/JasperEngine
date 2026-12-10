// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Content bundles in a running game (docs/specs/content-bundles.md R42): what Lua's Bundles table
// calls, for C++ games too. Without bundles (no bundles/index.json in the build) every call says
// so and nothing else runs (R34). Main thread.
//
// Status values: active, superseded, pending_restart, disabled, locked, needs_update,
// needs_app_update, wrong_platform, bad_signature, bad_key, corrupt. Error codes: those, plus
// restart_required and not_in_bundle_directory, and not_available for what this player does not
// do (Apply Updates: When Mounted, a remembered key without the project content key). Every error
// message names the fix.

#include "Export.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine {

    struct BundleError {
        std::string code;                      // "" when nothing went wrong
        std::string message;
        explicit operator bool() const { return !code.empty(); }
    };

    // One bundle the game knows: built in, or a file of data://bundles/
    struct BundleInfo {
        std::string name;
        int64_t stamp = 0;
        std::string version;
        std::string source;                    // "embedded" | "file"
        std::string path;                      // "data://bundles/<file>", "" when embedded
        std::string status;
        std::map<std::string, std::string> data;
        std::vector<std::string> scenes;       // names
        std::vector<std::string> privateModules;   // the modules it runs its own copy of (R21)
        std::string reason;
    };

    // Bundles.info: a file read without mounting it
    struct BundleFileInfo {
        std::string name;
        int64_t stamp = 0;
        std::string version;
        std::string platform;
        std::string shaderLanguage;
        std::map<std::string, std::string> data;
        std::vector<std::string> scenes;
        uint64_t downloadSize = 0;             // the file
        uint64_t unpackedSize = 0;             // what the game reads of it
        bool locked = false;                   // a key of its own not given: only the envelope is known (R52)
        bool compatible = false;               // this player can mount it (R25)
        std::string reason;                    // why not
    };

    struct BundleMountOptions {
        std::string apply;                     // "next_start" | "when_mounted"; "" the project's Apply Updates
        std::string key;                       // a key of its own (R54), 64 hex digits; "" none
        bool remember = false;                 // keep that key for later starts
    };

    struct BundleMountResult {
        BundleError error;
        std::string name;
        int64_t stamp = 0;
        std::string status;                    // the bundle's, after the mount
        std::vector<std::string> activated;    // bundles that became active
        std::vector<std::string> reloaded;     // hot reloaded (When Mounted)
        std::vector<std::string> failedToReload;
        std::vector<std::string> waitingForRestart;
        std::vector<std::string> scenes;       // scene names it made loadable
    };

    // One row of Bundles.compare (R66)
    struct BundleCompareRow {
        std::string name;
        std::string file;
        std::string version;
        uint64_t downloadSize = 0;
        uint64_t unpackedSize = 0;
        std::string sha256;
        std::map<std::string, std::string> data;
        int64_t installedStamp = 0;
        int64_t catalogStamp = 0;
        bool ownKey = false;
        std::string status;                    // not_installed, update_available, up_to_date, installed_newer, disabled, incompatible
        std::string code;                      // with incompatible: needs_app_update | wrong_platform
        std::string reason;
    };

    class JASPERENGINE_API Bundles {
    public:
        static constexpr const char* DIRECTORY = "data://bundles/";

        // whether the game has bundles at all (its build embeds a bundle index)
        static bool enabled();

        // every bundle the game knows, by name, the newest build of a name first
        static std::vector<BundleInfo> list();
        // the one of that name in use, else the newest the game knows
        static std::optional<BundleInfo> get(const std::string& name);
        // a file of data:// read without mounting it
        static BundleError info(const std::string& path, BundleFileInfo& out);
        // R66: a catalog file's bytes, or a data:// path to one
        static BundleError compare(const std::vector<uint8_t>& catalog, std::vector<BundleCompareRow>& rows);
        static BundleError compareFile(const std::string& path, std::vector<BundleCompareRow>& rows);

        // R19: verifies a file of data://bundles/ on a job, then mounts it on the main thread and
        // calls back there (also for an error)
        using MountCallback = std::function<void(const BundleMountResult& result)>;
        static void mount(const std::string& path, const BundleMountOptions& options, MountCallback callback);
        // the same, all of it now on the calling (main) thread
        static BundleMountResult mountNow(const std::string& path, const BundleMountOptions& options);

        // R54: a locked bundle's key, from the game's server
        static BundleMountResult unlock(const std::string& name, const std::string& key, bool remember);
        static BundleError forget(const std::string& name);
        // deletes that name's files (one mounted now stays until the game ends)
        static BundleError remove(const std::string& name);
        // R30: a disabled bundle goes back on probation
        static BundleError enable(const std::string& name);
        // R30: the start is healthy now; false when nothing was on probation
        static bool markHealthy();
    };

}
