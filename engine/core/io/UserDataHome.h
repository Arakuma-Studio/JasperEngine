// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Which folder a desktop game's data:// is (docs/saved-data.md, "Platforms and folders"), and how it finds
// what a build of the other method saved. A prebuilt player keeps data:// in the folder it is started
// in, a compiled game in a per-user folder named after its id: a game that changes its build method
// looks in the other place, and the saves are never changed or deleted where they were.
//
// Both places can hold progress. A compiled game with slots of its own keeps them; the other folder's
// take their place only on proof, never by a time: the record (RECORD_FILE, in the per-user folder) says a
// prebuilt build of this engine chose the game's folder, it was saved in since, and here nobody saved. A
// prebuilt player only chooses which folder it reads: there the times in the slots may decide, when they
// hold together (Side::timesSound), and otherwise it stays where it was and the log names both.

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
    // and records the choice (under a lock another starting copy of the game waits for). Logs nothing:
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
    // saves that later ones took the place of: "replaced-saves-1", "-2", ... laid out as the data folder
    constexpr const char* REPLACED_PREFIX = "replaced-saves-";

}
