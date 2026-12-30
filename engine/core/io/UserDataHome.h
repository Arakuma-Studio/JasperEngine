// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Which folder a desktop game's data:// is (docs/saved-data.md, "Platforms and folders"), and how a game whose
// build method changed finds its saves. Nothing is ever replaced or deleted, and no date is asked:
//
// - A compiled game uses the per-user folder named after its id. When that has no slot file at all, the
//   slots and settings of the folder the game is started in, or else of the game's own, are copied, once.
// - A prebuilt player uses the folder it is started in. It uses the per-user one only while the record there
//   (RECORD_FILE) proves that it holds the copy of this very folder, and no slot here changed since. Asked at
//   each start.

#include "Export.h"

#include <filesystem>
#include <string>

namespace jasperengine::userdata {

    enum class Method { Prebuilt, Compiled };

    struct Places {
        Method method = Method::Prebuilt;
        // The game's id (PlatformConfig::userDataId), which its slots name
        std::string id;
        // The per-user folder; empty: the game has no id (engine tests, a project run from outside the editor)
        std::filesystem::path perUser;
        // The folder the game is started in, and what data:// is called there
        std::filesystem::path start = ".";
        // The folder that holds the game (beside a macOS .app): saves there are this game's. In another
        // start folder (a home folder) only the slots that name this game are
        std::filesystem::path game;
    };

    // What data:// is, before anything reads it: copies the saves a compiled game's prebuilt builds left
    // and records it (under a lock another starting copy of the game waits for). Logs nothing:
    // report() does
    JASPERENGINE_API std::filesystem::path open(const Places& places);
    // Logs what open() and requested() had to say: the platform calls it once the log has its file
    // (System::installLogSinks), a file that is asked for does too
    JASPERENGINE_API void report();
    // open()'s answer without a copy, a record or a log line (the editor's run_build)
    JASPERENGINE_API std::filesystem::path inspect(const Places& places);
    // The per-user data folder of a desktop game with that id (UTF-8): %APPDATA%\<id>,
    // ~/Library/Application Support/<id>, FileUtils::xdgDataFolder(<id>); "" elsewhere or without a home
    JASPERENGINE_API std::string perUserFolder(const std::string& id);
    // The platform layers' call: `compiledId` is a compiled game's, empty in a prebuilt player, whose
    // game.json names it (PlatformConfig::userDataId). Returns the UTF-8 path, "." for the start folder
    JASPERENGINE_API std::string openForGame(const std::string& compiledId, std::string (*folderOf)(const std::string& id) = perUserFolder);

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
