// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "io/UserDataHome.h"

#include "Log.h"
#include "PlatformConfig.h"
#include "io/AtomicFile.h"
#include "io/ScopedFileLock.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <set>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace jasperengine::userdata {

namespace {

    constexpr const char* SAVES = "saves";
    constexpr const char* SETTINGS = "UserSettings.xml";
    constexpr const char* LOCK_FILE = ".jasperengine-saves.lock";

    // Lines for the log (an error or not), which has no file yet while open() runs. The platform's one call of
    // openForGame() ends before anybody has its path, and report() comes after that: no two threads meet here
    std::vector<std::pair<bool, std::string>> lines;

    void say(bool error, std::string text){
        lines.emplace_back(error, std::move(text));
    }

    std::string homeUtf8(const fs::path& path){
        const std::u8string text = path.generic_u8string();
        return std::string(text.begin(), text.end());
    }

    fs::path homePath(const std::string& utf8){
        return fs::path(std::u8string(utf8.begin(), utf8.end()));
    }

    bool sameFolder(const fs::path& a, const fs::path& b){
        std::error_code ec;
        return fs::equivalent(a, b, ec) && !ec;
    }

    // Nothing has that name: not a link that leads nowhere, nor what cannot be asked for
    bool missing(const fs::path& file){
        std::error_code ec;
        return fs::symlink_status(file, ec).type() == fs::file_type::not_found;
    }

    // `corrupt`: one the engine put aside as damaged
    bool isSlotName(const fs::path& file, bool& corrupt){
        std::string slot;
        uint64_t generation = 0;
        return savegame::parseSlotFileName(homeUtf8(file.filename()), slot, generation, corrupt);
    }

    // The files of this game's slots in saves/ of a folder; none when no one is a save (a newer engine's is
    // one). `own`: the folder is the game's, so slots that name no game (those of older engines) are its own.
    // False when the folder cannot be listed
    bool slotsOf(const fs::path& folder, const std::string& id, bool own, std::vector<fs::path>& out){
        out.clear();
        if (missing(folder / SAVES)) return true;
        bool readable = false, others = false;
        std::error_code ec;
        fs::directory_iterator it(folder / SAVES, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)){
            std::error_code typeError;
            bool corrupt = false;
            if (!isSlotName(it->path(), corrupt) || !it->is_regular_file(typeError)) continue;
            std::string head(savegame::MAX_HEADER_BYTES, '\0');
            std::ifstream in(it->path(), std::ios::binary);
            in.read(head.data(), static_cast<std::streamsize>(head.size()));
            head.resize(static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0)));
            savegame::SaveFile header;
            savegame::SaveError error;
            savegame::SaveMetadata metadata;
            std::string named;
            const bool parsed = savegame::parseSaveHeader(head, header, error);
            if (parsed && savegame::splitMetadata(header.metadata, metadata)) savegame::readString(metadata.game, named);
            const bool ours = named.empty() ? own : named == id;
            others = others || !ours;
            readable = readable || (ours && !corrupt && (parsed || error.code == savegame::SaveErrorCode::NewerFormat));
            if (ours) out.push_back(it->path());
        }
        if (ec) say(true, "Saves: cannot read " + homeUtf8(folder / SAVES) + ": " + ec.message());
        else if (others) say(false, "Saves: " + homeUtf8(folder) + " has saves nothing says are this game's: left alone");
        if (!readable) out.clear();
        return !ec;
    }

    // To a file that is not there; it is on the disk after this
    bool copyFile(const fs::path& from, const fs::path& to, std::string& error){
        std::ifstream in(from, std::ios::binary);
        io::AtomicWriteOptions options;
        options.createOnly = true;
        io::AtomicFileWriter out;
        bool good = in && out.open(to, options);
        std::vector<char> buffer(256u << 10);
        while (good && in){
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (in.gcount() > 0) good = out.write(buffer.data(), static_cast<size_t>(in.gcount()));
        }
        if (good && in.eof() && out.commit().ok()) return true;
        error = out.result().ok() ? "cannot read " + homeUtf8(from) : out.result().message;
        return false;
    }

    // Deletes a folder of INCOMING's name, with the slots in it and their temporary files. It stays when it
    // holds anything else; a link is no such folder
    void removeIncoming(const fs::path& folder){
        std::error_code ec;
        bool corrupt = false;
        if (fs::symlink_status(folder, ec).type() != fs::file_type::directory) return;
        std::vector<fs::path> files;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            if (isSlotName(it->path(), corrupt) || isSlotName(io::temporarySiblingTarget(it->path()), corrupt)) files.push_back(it->path());
        for (const fs::path& file : files)
            if (fs::symlink_status(file, ec).type() == fs::file_type::regular) fs::remove(file, ec);
        fs::remove(folder, ec);
    }

    // `slots` as saves/ of the per-user folder: all of them, or none and no trace
    bool copySlots(const std::vector<fs::path>& slots, const fs::path& perUser, std::string& error){
        fs::path incoming;
        std::error_code ec;
        for (int n = 0; !ec; n++){
            incoming = perUser / (INCOMING + std::to_string(io::currentProcessId()) + "-" + std::to_string(n));
            if (fs::create_directory(incoming, ec)) break;
        }
        if (ec){
            error = "cannot create " + homeUtf8(incoming) + ": " + ec.message();
            return false;
        }
        bool good = true;
        for (const fs::path& slot : slots) good = good && copyFile(slot, incoming / slot.filename(), error);
        if (good){
            io::AtomicWriteOptions options;
            options.createOnly = true;
            good = io::renameWithRetry(incoming, perUser / SAVES, options, ec);
            if (!good) error = "cannot create " + homeUtf8(perUser / SAVES) + ": " + ec.message();
        }
        if (!good) removeIncoming(incoming);
        return good;
    }

    void mark(const fs::path& marker, const char* text){
        if (missing(marker)) io::writeFileAtomic(marker, text);
    }

    // A game can save there: files can be made beside the settings and the slots
    bool writable(const fs::path& folder){
        io::AtomicFileWriter settings, slot;
        return settings.open(folder / SETTINGS) && slot.open(folder / SAVES / LOCK_FILE);
    }

    // The per-user folder has a file the player or the game made, or cannot be asked
    bool playedIn(const fs::path& perUser){
        // what the engine writes there in any run
        static const std::set<std::string> engine = {"logs", "crash", "bundles", ".cache", "shadercache", "pipelinecache"};
        std::error_code ec;
        for (fs::directory_iterator it(perUser, ec), end; !ec && it != end; it.increment(ec)){
            const std::string name = homeUtf8(it->path().filename());
            if (name.rfind(".jasperengine-", 0) != 0 && !engine.count(name)) return true;
        }
        return static_cast<bool>(ec);
    }

    // The slots, unless the per-user folder has saves/ or had it. Returns the folder this run uses
    fs::path bringSlots(const Places& places){
        const fs::path saves = places.perUser / SAVES, marker = places.perUser / SAVES_MARKER;
        std::vector<fs::path> sources = {places.start}, slots;
        if (!missing(saves) || !missing(marker)) sources.clear();
        else if (!places.game.empty() && !sameFolder(places.start, places.game)) sources.push_back(places.game);
        for (const fs::path& source : sources){
            if (!slotsOf(source, places.id, sameFolder(source, places.game), slots)) break;
            if (slots.empty()) continue;
            std::string error;
            if (copySlots(slots, places.perUser, error))
                say(false, "Saves: copied the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser));
            else if (missing(saves)){       // (else another copy of the game was first)
                const bool stay = !playedIn(places.perUser) && writable(source);
                say(true, "Saves: cannot copy the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser) + " (" + error + "); " +
                          (stay ? "using them where they are, and trying again at the next start" : "they stay where they are"));
                return stay ? source : places.perUser;
            }
            break;
        }
        if (!missing(saves)) mark(marker, "saves/ was here: older saves are not copied to this folder again\n");
        return places.perUser;
    }

    // The start folder's settings, once, as older engines did
    void bringSettings(const Places& places){
        const fs::path marker = places.perUser / SETTINGS_MARKER, old = places.start / SETTINGS;
        std::error_code ec;
        std::string error;
        if (!missing(marker)) return;
        if (missing(places.perUser / SETTINGS) && fs::is_regular_file(old, ec)){
            if (copyFile(old, places.perUser / SETTINGS, error))
                say(false, "UserSettings: copied " + homeUtf8(old) + " to " + homeUtf8(places.perUser));
            else say(true, "UserSettings: cannot copy " + homeUtf8(old) + " to " + homeUtf8(places.perUser) + " (" + error + ")");
        }
        mark(marker, "./UserSettings.xml of older builds was looked for once\n");
    }

}

void report(){
    for (const auto& [error, text] : std::exchange(lines, {})){
        if (error) Log::error("%s", text.c_str());
        else Log::print("%s", text.c_str());
    }
}

std::filesystem::path open(const Places& places){
    std::error_code ec;
    fs::create_directories(places.perUser, ec);
    if (!fs::is_directory(places.perUser, ec)){
        say(true, "Cannot create the user data folder " + homeUtf8(places.perUser) + "; saving next to the game instead");
        return places.start;
    }
    // Two copies of the game starting at once: the second waits. A volume without locks goes on, the rename
    // decides there; but what looks left over may be the other's
    io::ScopedFileLock lock(places.perUser / LOCK_FILE);
    for (fs::directory_iterator it(places.perUser, ec), end; lock.isLocked() && !ec && it != end; it.increment(ec))
        if (homeUtf8(it->path().filename()).rfind(INCOMING, 0) == 0) removeIncoming(it->path());
    const fs::path used = bringSlots(places);
    if (used == places.perUser) bringSettings(places);
    return used;
}

bool isPlayerData(const std::string& name){
    return name == SAVES || name == SETTINGS || name.rfind(".jasperengine-", 0) == 0;
}

std::string openForGame(const std::string& id, const std::string& folder, const std::string& gameFolder){
    // saves name the game that wrote them (SaveGameStore)
    platformConfig().userDataId = id;
    // "." and ".." name no folder of the game's own
    if (folder.empty() || id.find_first_not_of('.') == std::string::npos) return ".";
    Places places;
    places.id = id;
    places.perUser = homePath(folder);
    places.game = homePath(gameFolder);
    const fs::path chosen = open(places);
    return chosen == places.perUser ? folder : homeUtf8(chosen);
}

}
