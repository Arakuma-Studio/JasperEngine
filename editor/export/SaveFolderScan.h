// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The scripts that open files of the game's data folder with Lua's own io and os functions. The engine
// follows a file from the folder another build method saved in when the game asks for it as data://
// (io/UserDataHome.h); Lua's functions never ask it.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace jasperengine::editor {

    struct SaveFolderUse {
        std::vector<uint32_t> folderLines;      // of System.getUserDataPath
        bool rawFiles = false;                  // calls io.open, io.lines, io.input, io.output, os.remove or os.rename
    };

    SaveFolderUse scanSaveFolderUse(const std::string& source);

    // "Save.lua:12", sorted: the uses of the folder in the .lua files below `root`; none while no script
    // of them calls Lua's file functions (a path only the engine gets is followed)
    std::vector<std::string> saveFolderRawUses(const std::filesystem::path& root);
    // The build's warning for them, "" for none
    std::string saveFolderWarning(const std::vector<std::string>& uses);

}
