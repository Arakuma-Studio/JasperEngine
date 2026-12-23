// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Project window's Back and Forward, as a file browser's: the folders shown, newest last. A
// folder visited after going back drops what was ahead of it.

#include <filesystem>
#include <vector>

namespace jasperengine::editor {

    class FolderHistory {
    public:
        static constexpr size_t MAX_FOLDERS = 50;

        void clear() {
            folders.clear();
            position = 0;
        }

        // The folder now shown, however it was reached (the one of the last visit, or of back(),
        // changes nothing)
        void visit(const std::filesystem::path& folder) {
            if (!folders.empty() && folders[position] == folder) return;
            if (!folders.empty()) folders.resize(position + 1);
            folders.push_back(folder);
            if (folders.size() > MAX_FOLDERS) folders.erase(folders.begin());
            position = folders.size() - 1;
        }

        bool canGo(int steps) const {
            const long long target = static_cast<long long>(position) + steps;
            return steps != 0 && target >= 0 && target < static_cast<long long>(folders.size());
        }

        // Moves by `steps` (negative: back) and returns the folder there; empty when there is none.
        // The caller drops a folder that is gone (drop) and tries again
        std::filesystem::path go(int steps) {
            if (!canGo(steps)) return {};
            position = static_cast<size_t>(static_cast<long long>(position) + steps);
            return folders[position];
        }

        // Forgets every visit to `folder` (deleted or moved); the position stays on the folder it was
        // on, or on the one before when that one is forgotten
        void drop(const std::filesystem::path& folder) {
            std::vector<std::filesystem::path> kept;
            size_t at = 0;
            for (size_t i = 0; i < folders.size(); i++) {
                if (folders[i] != folder && (kept.empty() || kept.back() != folders[i])) kept.push_back(folders[i]);
                if (i == position) at = kept.empty() ? 0 : kept.size() - 1;
            }
            folders = std::move(kept);
            position = at;
        }

        const std::vector<std::filesystem::path>& all() const { return folders; }
        size_t current() const { return position; }

    private:
        std::vector<std::filesystem::path> folders;
        size_t position = 0;
    };

}
