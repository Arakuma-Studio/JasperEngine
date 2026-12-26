// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The files a step made, which its undo removes (Command::stepFiles): what another program put into
// them since is lost with them.

#pragma once

#include "asset/AssetFileWrite.h"
#include "command/StepFiles.h"

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor {

    // Copies: files whose bytes the step does not keep, known by their content when it ended
    class MadeFiles {
    public:
        // The entry at `path` as it is now, a folder with all it holds. A .meta goes with its file: the
        // editor writes it when it likes, so it is never a change
        void add(const std::filesystem::path& path);
        void clear() { files.clear(); folders.clear(); hashedBytes = 0; }

        // For Command::stepFiles, each compared (written again with the same bytes: the same, except past
        // HASHED_BYTES). `removed`: the undo removes them
        std::vector<StepFile> stepFiles(bool removed = true) const;
        // Removes them with their metas, then the folders left empty: what was put there since stays. Returns
        // what is still there and why, "" when nothing is
        std::string remove() const;

        size_t memoryBytes() const;

    private:
        struct File {
            std::filesystem::path path;
            assetio::ReadStamp stamp;
            uint64_t hash = 0;
            bool compared = false;   // a link, a .meta or a file that could not be read is not
            bool hashed = false;     // else its size and time alone tell
        };
        // How much of a step's files is hashed, on the thread that runs it: about 40 ms, where a copy of
        // 1 GB would take longer to hash than to copy
        static constexpr uint64_t HASHED_BYTES = 64ull * 1024 * 1024;

        // The folders that are none now, or lie in such a one: a link in a folder's place (a shared library)
        // leads to files that are not the step's
        std::set<std::filesystem::path> replacedFolders() const;

        uint64_t hashedBytes = 0;
        std::vector<File> files;
        std::vector<std::filesystem::path> folders;   // parents first
    };

    // Documents a step made and the editor saves since (a prefab, a material): a save of what the step or
    // an earlier save left there is no other program's change. One over anything else is: the document
    // took that change in when it was read again. Any thread
    class MadeDocuments {
    public:
        static void made(const std::filesystem::path& file);
        // The file holds what the step or the editor's saves since left there
        static bool holds(const std::filesystem::path& file);
        // After a save; `held`: holds() before it
        static void saved(const std::filesystem::path& file, bool held);
    };

}
