// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Versions of a project shader's sources, to compare and to put back (docs/specs/S108-shader-cost.md R27, R28):
//
// - the files as they are now;
// - a snapshot: what an analysis measured, kept under an id in the project's .jasperengine/shadercost/snapshots, the last
//   kSnapshotLimit of them. The same sources have the same id;
// - "engine": what the fork was copied from, found by comparing its lines with the engine's shaders of its type;
// - "committed": the version control's baseline.
//
// Snapshots are files of this computer: never an asset, never exported or committed.

#include "render/Render.h"
#include "vcs/IVcsProvider.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
    struct ShaderSourceOverride;
}

namespace jasperengine::editor::shadercost {

    struct ShaderVersion {
        std::string shader;                         // the project shader, without its features ("shaders/water")
        ShaderType type = ShaderType::MESH;
        std::string vertFile, fragFile;             // its entry points, as the project names them; a UI effect has no vertFile
        std::map<std::string, std::string> files;   // every project file it is made of, entry points and includes, by that path

        bool sameSources(const ShaderVersion& other) const { return files == other.files; }
    };

    struct ShaderSnapshotInfo {
        std::string id;
        std::string shader;
        std::filesystem::file_time_type used{};     // when it was last measured
    };

    inline constexpr size_t kSnapshotLimit = 32;

    class ShaderVersions {
    public:
        using Reader = std::function<bool(const std::string& path, std::string& content)>;

        // The version `read` gives; false with what is missing. Any thread `read` runs on.
        static bool read(const std::string& shader, ShaderType type, const Reader& read, ShaderVersion& out, std::string& error);
        // As the project's files are now. Main thread.
        static bool current(Project* project, const std::string& shader, ShaderType type, ShaderVersion& out, std::string& error);
        // What `version` was forked from, on its own files' paths; `origin`: "mesh.frag", "library:water". False when no
        // engine shader of its type has half of its lines.
        static bool engine(const ShaderVersion& version, ShaderVersion& out, std::string& origin, std::string& error);
        // Reads the baseline in the background; `done` runs on the main thread. Main thread.
        using Done = std::function<void(bool ok, const ShaderVersion& version, const std::string& error)>;
        static void committed(Project* project, const std::string& shader, ShaderType type, Done done);

        // The version as the sources of another shader, `alias`, in the same folder (ShaderSourceOverrides)
        static std::shared_ptr<ShaderSourceOverride> as(const ShaderVersion& version, const std::string& alias);
        // Where the project has the version's file `path`, normalized
        static std::filesystem::path fileOf(const Project* project, const std::string& shader, const std::string& path);
        // A name beside the shader for a version of it: "shaders/water~before"
        static std::string aliasOf(const std::string& shader, const std::string& suffix);

        // ---- snapshots

        // Its id, "" when it cannot be written (`error`). Prunes to kSnapshotLimit, the longest unused first.
        static std::string save(const std::filesystem::path& folder, const ShaderVersion& version, std::string& error);
        static bool load(const std::filesystem::path& folder, const std::string& id, ShaderVersion& out, std::string& error);
        static std::vector<ShaderSnapshotInfo> list(const std::filesystem::path& folder, bool names = true);   // the newest first; names: `shader` too
        static std::string idOf(const ShaderVersion& version);
        static std::filesystem::path folderOf(const Project* project);

        // Writes the version's files back as one undo step of the project; files that are so already make none, and `changed`
        // is false. False when it failed. Main thread.
        static bool restore(Project* project, const ShaderVersion& version, std::string& error, bool* changed = nullptr);
    };

}
