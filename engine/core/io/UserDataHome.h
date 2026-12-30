// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Where a compiled desktop game keeps its data:// (docs/saved-data.md, "Platforms and folders"): the per-user
// folder named after its id. The game's prebuilt builds save in the folder they are started in, always, and
// ask nothing here. When the per-user folder has no slot file at all, the slots and settings left there, or
// else in the game's own folder, are copied, once. Nothing is ever replaced or deleted, no date is asked, and
// the old folder is only read.

#include "Export.h"

#include <filesystem>
#include <string>

namespace jasperengine::userdata {

    struct Places {
        // The game's id (PlatformConfig::userDataId), which its slots name
        std::string id;
        std::filesystem::path perUser;
        // The folder the game is started in, and what data:// is called there
        std::filesystem::path start = ".";
        // The folder that holds the game (beside a macOS .app): saves there are this game's. In another
        // start folder (a home folder) only the slots that name this game are
        std::filesystem::path game;
    };

    // What data:// is, before anything reads it: the per-user folder, with the saves of the game's prebuilt
    // builds copied there (under a lock another starting copy of the game waits for), or the folder they are in
    // when that failed. Logs nothing: report() does
    JASPERENGINE_API std::filesystem::path open(const Places& places);
    // Logs what open() and requested() had to say: the platform calls it once the log has its file
    // (System::installLogSinks), a file that is asked for does too
    JASPERENGINE_API void report();
    // The platform layers' call in a compiled game: its id and the per-user folder of that name (UTF-8, "" when
    // the user has none). Returns the UTF-8 path of data://, "." for the start folder
    JASPERENGINE_API std::string openForGame(const std::string& id, const std::string& folder);

    // A file the game wrote itself (data://save.json) that only the other place has is copied when the
    // game first asks for it; `relative` is the path below data://. Returns the path to use: the one in
    // the data folder, or the old one when the copy failed. Thread-safe; one check when there is nothing to do
    JASPERENGINE_API std::filesystem::path requested(const std::string& relative, const std::filesystem::path& inDataFolder);
    // The same for an absolute path inside the data folder (System.getUserDataPath() .. "/save.json")
    JASPERENGINE_API std::string requestedAbsolute(const std::string& systemPath);
    // Whether that name directly below data:// is a player's saves or what open() keeps beside them: in a
    // build's folder, somebody played there (a release leaves it out)
    JASPERENGINE_API bool isPlayerData(const std::string& name);
    // Tests: open() was never called
    JASPERENGINE_API void forget();

    // <per-user folder>/...
    constexpr const char* RECORD_FILE = ".jasperengine-saves.json";
    // every compiled build makes it, those of older engines too: UserSettings.xml was looked for once
    constexpr const char* SETTINGS_MARKER = ".jasperengine-migrated";

}
