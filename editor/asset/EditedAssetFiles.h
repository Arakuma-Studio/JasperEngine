// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The files beside a scene that hold what the editor edits in it: navigation grids (.navgrid), Vertex
// Colors (.vcolors) and voxel volumes (.voxelvolume). One that another program changed since the
// editor read or wrote it is not written over until the user chooses (#1632), as for the scene, its
// prefabs and project.yaml: the write is refused, the edits stay in memory and the Scene view's bar asks.

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>

namespace jasperengine::editor {

    class Project;
    struct SceneProject;

    // Any thread (Vertex Colors write on the io-write channel), but for what takes a Project
    class EditedAssetFiles {
    public:
        // whether the file's bytes are those the edits were made on
        using AsRead = std::function<bool(std::span<const uint8_t>)>;

        static EditedAssetFiles& get();

        enum class Written { Yes, Changed, Failed };
        // An atomic write of the edits of `file`. Whether another program changed it is asked right
        // before the new file takes its place. `error`: why it was not written
        Written write(const std::filesystem::path& file, std::span<const uint8_t> bytes, const AsRead& asRead, std::string* error);
        // The same question without writing. A file that is gone is no change: it is written again
        bool askIfChanged(const std::filesystem::path& file, const AsRead& asRead);
        // askIfChanged for every file with unsaved edits of the scene: whether one has to wait
        bool askForScene(Project& project, SceneProject& sceneProject);
        // the bytes now in `file` are the editor's own (a write made another way)
        void noteWritten(const std::filesystem::path& file, std::span<const uint8_t> bytes);

        // The files waiting for the user's choice (absolute)
        std::set<std::filesystem::path> waiting() const;
        // Those of a scene, prefab stages included
        std::set<std::filesystem::path> waiting(Project& project, SceneProject& sceneProject) const;
        // Keep Mine: the next save writes over the file as it is now
        void keepMine(const std::filesystem::path& file);
        void keepMine(Project& project, SceneProject& sceneProject);
        // Reload: the file is read again, the edits and their undo steps go
        void reload(Project& project, const std::filesystem::path& file);
        // The files nobody has unsaved edits of any more have nothing to ask
        void update(Project& project);
        void clear();
        // how often a write or a save was refused for this (MCP tells the call that met it)
        uint64_t refusals() const { return refused; }

    private:
        std::set<std::string> asked;
        // hashContent64 of the bytes the editor wrote last, or that Keep Mine accepted
        std::map<std::string, uint64_t> own;
        std::atomic<uint64_t> refused{0};
        mutable std::mutex mutex;

        bool changed(const std::string& key, std::span<const uint8_t> onDisk, const AsRead& asRead) const;
        void ask(const std::string& key);
    };

}
