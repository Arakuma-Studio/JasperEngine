// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The files an undo step writes whole, and whether another program changed one since (#1640): undoing
// or redoing the step would put stored bytes over that change, which nothing else keeps.

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jasperengine::editor {

    // A file as a step left it and as the undo (or the redo) leaves it; no text: no file. The texts are the
    // command's own: one that keeps them elsewhere compares by itself (`changed`), a file at a time.
    struct StepFile {
        std::filesystem::path path;                 // absolute
        std::optional<std::string_view> left;
        std::optional<std::string_view> next;
        // set: the command compared it by itself, true when it is another program's version
        std::optional<bool> changed{};
        // the key of the file the step sets, when it leaves the rest as it is
        std::string part{};
        // the step made it: its undo removes it
        bool made = false;
    };

    // A file read or written whole, "" or absent: no file
    inline std::optional<std::string_view> stepText(const std::string& text, bool exists = true) {
        return exists ? std::optional<std::string_view>(text) : std::nullopt;
    }
    inline std::optional<std::string_view> stepText(const std::optional<std::string>& text) {
        return text ? std::optional<std::string_view>(*text) : std::nullopt;
    }

    // What a step that writes over `file` or removes it keeps for its undo: the whole text, or none when there
    // is no file. False, with the file in `error`, when there is one that can't be read whole: the step leaves
    // it then, its undo could not bring it back.
    bool readStepText(const std::filesystem::path& file, std::optional<std::string>& text, std::string& error);
    // What a refused delete adds to that `error`: the editor can't keep the file for undo, the user can still do without
    inline constexpr const char* DELETE_UNREADABLE_HINT = ": delete it in the file manager";

    // The files among them that hold neither what the step left there nor what it is about to write, each
    // once. In the order the step works: a file it writes twice is compared with its first entry. A file
    // that is gone holds nothing to lose, nor does one that only the editor's own writes tell from those
    // (assetio::noteOwnWrite: its GUID, a texture's inferred import settings).
    std::vector<std::filesystem::path> changedStepFiles(const std::vector<StepFile>& files);

}
