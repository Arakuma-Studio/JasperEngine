// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "io/UserDataHome.h"

#include "Log.h"
#include "PlatformConfig.h"
#include "io/AtomicFile.h"
#include "io/ScopedFileLock.h"
#include "io/watch/SharedFileReader.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <system_error>
#include <thread>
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

    // (on Windows a name need not be valid UTF-16, and the conversion throws then: such a name is none of ours)
    std::string homeUtf8(const fs::path& path){
        try {
            const std::u8string text = path.generic_u8string();
            return std::string(text.begin(), text.end());
        } catch (const std::system_error&) {
            return "?";
        }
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

    using Clock = std::chrono::steady_clock;

    // How much longer one start may wait for files that cannot be read, all of them together
    constexpr Clock::duration RETRY_TIME = std::chrono::milliseconds(600);

    // `read`, and again a few times when it fails: a disk that wakes up, or another program that has the file open
    template <typename Read>
    bool readWithRetries(Clock::duration& left, Read read){
        constexpr auto PAUSE = std::chrono::milliseconds(50);
        bool good = read();
        if (good) return true;
        const Clock::time_point start = Clock::now();
        for (int n = 0; n < 3 && !good && Clock::now() - start + PAUSE < left; n++){
            std::this_thread::sleep_for(PAUSE);
            good = read();
        }
        left -= std::min(left, Clock::now() - start);
        return good;
    }

    struct Slots {
        std::vector<fs::path> files;        // this game's: saves, and damaged ones beside them
        std::vector<fs::path> saves;        // those of `files` that are a save (a newer engine's is one)
        std::vector<fs::path> unread;       // whose and what they are is not known
    };

    // The slot files in saves/ of a folder. `own`: the folder is the game's, so slots that name no game (those of
    // older engines) are its own. False, with a line for the log, when nothing is to be copied for now: the folder
    // cannot be listed, or there are files and none could be read as a save
    bool slotsOf(const fs::path& folder, const std::string& id, bool own, Clock::duration& retryTime, Slots& out){
        out = {};
        if (missing(folder / SAVES)) return true;
        bool others = false;
        std::error_code ec;
        fs::directory_iterator it(folder / SAVES, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)){
            std::error_code typeError;
            const fs::file_type type = it->status(typeError).type();
            // (a link that leads nowhere may be a slot on a drive that is not there)
            const bool unknown = type == fs::file_type::none || type == fs::file_type::unknown || type == fs::file_type::not_found;
            bool corrupt = false;
            if (!isSlotName(it->path(), corrupt) || (type != fs::file_type::regular && !unknown)) continue;
            std::string head(savegame::MAX_HEADER_BYTES, '\0');
            int64_t got = -1;
            const bool read = readWithRetries(retryTime, [&]() {
                SharedFileReader in(it->path());
                got = in.read(head.data(), head.size());
                return got >= 0;
            });
            if (!read){
                out.unread.push_back(it->path());
                continue;
            }
            head.resize(static_cast<size_t>(got));
            const SlotFile file = slotFile(homeUtf8(it->path().filename()), head);
            const bool ours = file.game.empty() ? own : file.game == id;
            others = others || !ours;
            if (ours) out.files.push_back(it->path());
            if (ours && file.readable) out.saves.push_back(it->path());
        }
        std::string why;
        if (ec) why = "cannot list it: " + ec.message();
        else if (out.saves.empty() && !out.unread.empty()) why = "cannot read " + homeUtf8(out.unread.front());
        else if (out.saves.empty() && !out.files.empty()) why = "every slot file is damaged";
        if (!why.empty()) say(true, "Saves: cannot copy the saves of " + homeUtf8(folder / SAVES) + " (" + why + "); trying again at the next start");
        else if (others) say(false, "Saves: " + homeUtf8(folder) + " has saves nothing says are this game's: left alone");
        return why.empty();
    }

    enum class Copied { Yes, Unreadable, NotWritten };

    // To a file that is not there; it is on the disk after this. A file that cannot be read whole leaves nothing there
    Copied copyFile(const fs::path& from, const fs::path& to, Clock::duration& retryTime, std::string& error){
        bool written = true;
        const bool read = readWithRetries(retryTime, [&]() {
            SharedFileReader in(from);
            if (!in.isOpen()) return false;
            io::AtomicWriteOptions options;
            options.createOnly = true;
            io::AtomicFileWriter out;
            written = out.open(to, options);
            std::vector<char> buffer(256u << 10);
            int64_t got = 0;
            while (written && (got = in.read(buffer.data(), buffer.size())) > 0) written = out.write(buffer.data(), static_cast<size_t>(got));
            if (written && got < 0) return false;
            written = written && out.commit().ok();
            if (!written) error = out.result().message;
            return true;
        });
        if (!read) error = "cannot read " + homeUtf8(from);
        return !read ? Copied::Unreadable : written ? Copied::Yes : Copied::NotWritten;
    }

    // Deletes a folder of INCOMING's name, with the slots in it and their temporary files. It stays when it
    // holds anything else; a link is no such folder
    void removeIncoming(const fs::path& folder){
        std::error_code ec;
        bool corrupt = false;
        if (fs::symlink_status(folder, ec).type() != fs::file_type::directory) return;
        std::vector<fs::path> files;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            if (isSlotName(it->path(), corrupt) || isSlotName(io::temporarySiblingTarget(homePath(homeUtf8(it->path().filename()))), corrupt))
                files.push_back(it->path());
        for (const fs::path& file : files)
            if (fs::symlink_status(file, ec).type() == fs::file_type::regular) fs::remove(file, ec);
        fs::remove(folder, ec);
    }

    // `slots` as saves/ of the per-user folder, all of them in one rename, or none and no trace. Files that cannot
    // be read go to `slots.unread`; without a save among the others there is no saves/
    bool copySlots(Slots& slots, const fs::path& perUser, Clock::duration& retryTime, std::string& error){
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
        for (const fs::path& slot : slots.files){
            const Copied copied = copyFile(slot, incoming / slot.filename(), retryTime, error);
            if (copied == Copied::Unreadable){
                slots.unread.push_back(slot);
                std::erase(slots.saves, slot);
            }
            good = good && copied != Copied::NotWritten;
            if (!good) break;
        }
        good = good && !slots.saves.empty();
        if (good){
            io::AtomicWriteOptions options;
            options.createOnly = true;
            good = io::renameWithRetry(incoming, perUser / SAVES, options, ec);
            if (!good) error = "cannot create " + homeUtf8(perUser / SAVES) + ": " + ec.message();
        }
        if (!good) removeIncoming(incoming);
        return good;
    }

    // For the log: which files were left out, and what the game shows of their slots instead
    void sayUnread(const Slots& slots){
        std::map<std::string, uint64_t> newest;
        std::string slot;
        uint64_t generation = 0;
        bool corrupt = false;
        for (const fs::path& file : slots.saves)
            if (savegame::parseSlotFileName(homeUtf8(file.filename()), slot, generation, corrupt)) newest[slot] = std::max(newest[slot], generation);
        for (const fs::path& file : slots.unread){
            if (!savegame::parseSlotFileName(homeUtf8(file.filename()), slot, generation, corrupt)) continue;
            const auto shown = newest.find(slot);
            std::string text = "Saves: cannot read " + homeUtf8(file) + ": it was not copied and is still there. ";
            if (corrupt) text += "It was put aside as damaged before";
            else if (shown == newest.end()) text += "The game has no save \"" + slot + "\"";
            else if (shown->second < generation) text += "The game loads an older one of \"" + slot + "\", " + savegame::slotFileName(slot, shown->second);
            else text += "A newer one of \"" + slot + "\" was copied";
            say(true, std::move(text));
        }
    }

    void mark(const fs::path& marker, const char* text){
        if (missing(marker)) io::writeFileAtomic(marker, text);
    }

    // The slots, unless the per-user folder has saves/ or had it
    void bringSlots(const Places& places, Clock::duration& retryTime){
        const fs::path saves = places.perUser / SAVES, marker = places.perUser / SAVES_MARKER;
        std::vector<fs::path> sources = {places.start};
        if (!missing(saves) || !missing(marker)) sources.clear();
        else if (!places.game.empty() && !sameFolder(places.start, places.game)) sources.push_back(places.game);
        for (const fs::path& source : sources){
            Slots slots;
            if (!slotsOf(source, places.id, sameFolder(source, places.game), retryTime, slots)) break;
            if (slots.files.empty()) continue;
            std::string error;
            if (copySlots(slots, places.perUser, retryTime, error)){
                say(false, "Saves: copied the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser));
                sayUnread(slots);
            } else if (missing(saves))        // (else another copy of the game was first)
                say(true, "Saves: cannot copy the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser) + " (" + error +
                          "); trying again at the next start");
            break;
        }
        if (!missing(saves)) mark(marker, "saves/ was here: older saves are not copied to this folder again\n");
    }

    // The start folder's settings, once, as older engines did. Only those that cannot be read are tried again, and
    // not when the game has written its own meanwhile
    void bringSettings(const Places& places, Clock::duration& retryTime){
        const fs::path marker = places.perUser / SETTINGS_MARKER, old = places.start / SETTINGS;
        std::error_code ec;
        std::string error;
        if (!missing(marker)) return;
        const fs::file_type type = fs::status(old, ec).type();
        // (one that cannot be asked for, or a link to a drive that is not there, cannot be read)
        const bool there = type == fs::file_type::regular || type == fs::file_type::none || (type == fs::file_type::not_found && !missing(old));
        if (missing(places.perUser / SETTINGS) && there){
            const Copied copied = copyFile(old, places.perUser / SETTINGS, retryTime, error);
            if (copied == Copied::Yes) say(false, "UserSettings: copied " + homeUtf8(old) + " to " + homeUtf8(places.perUser));
            else say(true, "UserSettings: cannot copy " + homeUtf8(old) + " to " + homeUtf8(places.perUser) + " (" + error + ")" +
                           (copied == Copied::Unreadable ? "; trying again at the next start" : ""));
            if (copied == Copied::Unreadable) return;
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
    Clock::duration retryTime = RETRY_TIME;
    bringSlots(places, retryTime);
    bringSettings(places, retryTime);
    return places.perUser;
}

SlotFile slotFile(std::string_view name, std::string_view head){
    SlotFile out;
    uint64_t generation = 0;
    bool corrupt = false;
    if (!savegame::parseSlotFileName(name, out.slot, generation, corrupt)) return {};
    savegame::SaveFile header;
    savegame::SaveError error;
    savegame::SaveMetadata metadata;
    const bool parsed = savegame::parseSaveHeader(head, header, error);
    if (parsed && savegame::splitMetadata(header.metadata, metadata)) savegame::readString(metadata.game, out.game);
    if (parsed) out.savedAtMs = std::max<int64_t>(header.savedAtMs, 0);
    out.readable = !corrupt && (parsed || error.code == savegame::SaveErrorCode::NewerFormat);
    return out;
}

int64_t olderWebSlot(std::string_view name, std::string_view head, const std::string& names){
    const SlotFile file = slotFile(name, head);
    if (file.slot.empty()) return NO_SLOT;
    if (!file.game.empty() && ("," + names + ",").find("," + file.game + ",") == std::string::npos) return ANOTHER_GAMES_SLOT;
    return file.readable ? file.savedAtMs : DAMAGED_SLOT;
}

bool isPlayerData(const std::string& name){
    return name == SAVES || name == SETTINGS || name.rfind(".jasperengine-", 0) == 0;
}

std::string perUserId(const std::string& compiledId){
    if (!compiledId.empty()) return compiledId;
    return platformConfig().saveLocation == "user" ? platformConfig().userDataId : std::string();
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
    return open(places) == places.perUser ? folder : ".";
}

}
