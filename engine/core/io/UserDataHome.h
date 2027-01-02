// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Where a desktop game keeps its data:// (docs/saved-data.md, "Platforms and folders") when it is compiled, or its
// Save Location is User Folder: the per-user folder named after its id. Its other prebuilt builds save in the
// folder they are started in, always, and ask nothing here. While the per-user folder has no saves/, the slots those builds left are copied to a folder
// beside it, which one rename then makes saves/: they appear together or not at all, and then the next start tries
// again. Only a slot file that cannot be read stays behind alone; the log names it. The old folder is only read.

#include "Export.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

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

    // What data:// is, before anything reads it: the per-user folder (the start folder only when that cannot be
    // made), with the older slots and settings when they could be copied. Logs nothing: report() does
    JASPERENGINE_API std::filesystem::path open(const Places& places);
    // Logs what open() had to say, once the log has its file (System::installLogSinks)
    JASPERENGINE_API void report();
    // The id of a game that keeps its data:// in the per-user folder; "" for one that keeps it in the folder it is
    // started in. compiledId: what a compiled build has built in (JASPERENGINE_APP_IDENTIFIER), "" in a prebuilt
    // player, which goes by its game.json (PlatformConfig)
    JASPERENGINE_API std::string perUserId(const std::string& compiledId);
    // The platform layers' call in such a game: its id, the per-user folder of that name ("" when the user
    // has none) and Places::game. Returns the path of data://, "." for the start folder. All paths are UTF-8
    JASPERENGINE_API std::string openForGame(const std::string& id, const std::string& folder, const std::string& gameFolder);
    // What a file directly in a saves/ folder is
    struct SlotFile {
        // The slot whose file it is; "": it is none
        std::string slot;
        // The game it names; "": none, as those of older engines
        std::string game;
        bool readable = false;      // a save of this or a newer engine, not one put aside as damaged
        int64_t savedAtMs = 0;      // 0: not known
    };
    // `head`: its first bytes, savegame::MAX_HEADER_BYTES are enough
    JASPERENGINE_API SlotFile slotFile(std::string_view name, std::string_view head);
    // The same for a web game that looks under its older names (engine/platform/emscripten/user_data.js): when the
    // save was saved (Unix milliseconds, 0: not known), or one of these. `names`: the game's own, with commas
    constexpr int64_t NO_SLOT = -1;
    constexpr int64_t ANOTHER_GAMES_SLOT = -2;
    constexpr int64_t DAMAGED_SLOT = -3;
    JASPERENGINE_API int64_t olderWebSlot(std::string_view name, std::string_view head, const std::string& names);
    // Whether that name directly below data:// is a player's saves or what open() keeps beside them: in a
    // build's folder, somebody played there (a release leaves it out)
    JASPERENGINE_API bool isPlayerData(const std::string& name);

    // <per-user folder>/... Notes that nothing but a deletion by hand makes matter:
    // saves/ was there, so a player who deletes all of it gets no old slots again
    constexpr const char* SAVES_MARKER = ".jasperengine-saves";
    // UserSettings.xml was looked for once. Every compiled build makes it, those of older engines too
    constexpr const char* SETTINGS_MARKER = ".jasperengine-migrated";
    // Slots on their way to saves/, in a folder of this name and a unique end
    constexpr const char* INCOMING = ".jasperengine-incoming-";

}
