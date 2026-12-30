// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "io/UserDataHome.h"

#include "Log.h"
#include "PlatformConfig.h"
#include "io/AtomicFile.h"
#include "io/ScopedFileLock.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"

#include "json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <set>
#include <system_error>
#include <vector>

#if defined(__APPLE__)
    #include <TargetConditionals.h>
    #include <mach-o/dyld.h>
#elif defined(_WIN32)
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#endif

namespace fs = std::filesystem;

namespace jasperengine::userdata {

namespace {

    constexpr const char* SAVES = "saves";
    constexpr const char* SETTINGS = "UserSettings.xml";
    constexpr const char* LOCK_FILE = ".jasperengine-saves.lock";
    // in saves/, as that may be a link to another drive: slots that are copied and not in place yet
    constexpr const char* INCOMING = ".jasperengine-incoming";

    // Lines for the log. None is written where it arises: open() runs before the log has its file, and a
    // listener may ask for a data:// file, which waits for whatever the line was logged under
    enum class Level { Info, Warning, Error };

    struct Lines {
        std::mutex mutex;
        std::vector<std::pair<Level, std::string>> waiting;
    };

    std::atomic<bool> linesWait{false};

    Lines& lines(){
        static Lines* state = new Lines();
        return *state;
    }

    void say(Level level, std::string text){
        std::scoped_lock lock(lines().mutex);
        lines().waiting.emplace_back(level, std::move(text));
        linesWait.store(true, std::memory_order_release);
    }

    std::string homeUtf8(const fs::path& path){
        const std::u8string text = path.generic_u8string();
        return std::string(text.begin(), text.end());
    }

    fs::path homePath(const std::string& utf8){
        return fs::path(std::u8string(utf8.begin(), utf8.end()));
    }

    bool sameFolder(const fs::path& a, const fs::path& b){
        if (a.empty() || b.empty()) return false;
        std::error_code ec;
        return fs::equivalent(a, b, ec) && !ec;
    }

    bool homeRead(const fs::path& file, std::string& bytes){
        std::error_code ec;
        std::ifstream in(file, std::ios::binary);
        if (!in || !fs::is_regular_file(file, ec)) return false;
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return !in.bad();
    }

    bool missing(const fs::path& file){
        std::error_code ec;
        return fs::symlink_status(file, ec).type() == fs::file_type::not_found;
    }

    struct Slots {
        bool listed = false;    // false: the folder could not be read, so nothing is known of it
        bool readable = false;  // one of them at least is a save (a newer engine's too)
        bool skipped = false;   // some are not in `files`, as nothing says they are this game's
        std::set<std::string> files;
    };

    // The slot files in saves/ of a folder. `game`: without those that name another game; `unnamed`: with
    // those that name none, as older engines wrote them
    Slots lookAt(const fs::path& folder, const std::string* game = nullptr, bool unnamed = true){
        Slots out;
        // (a link to a drive that is not there is no missing folder)
        out.listed = missing(folder / SAVES);
        if (out.listed) return out;
        std::error_code ec;
        fs::directory_iterator it(folder / SAVES, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)){
            const std::string name = homeUtf8(it->path().filename());
            std::string slot;
            uint64_t generation = 0;
            bool corrupt = false;
            if (!savegame::parseSlotFileName(name, slot, generation, corrupt)) continue;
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
            if (game && (named.empty() ? !unnamed : named != *game)){
                out.skipped = true;
                continue;
            }
            out.readable = out.readable || (!corrupt && (parsed || error.code == savegame::SaveErrorCode::NewerFormat));
            out.files.insert(name);
        }
        out.listed = !ec;
        return out;
    }

    // Names below data:// the engine writes, and those of a build's own content, which a start folder
    // that is the game's folder holds too: never a file the game saved. In saves/ only the slots are the
    // engine's: a game may well keep data://saves/slot1.json
    bool reservedName(const std::string& relative){
        static const std::set<std::string> names = {
            SETTINGS, "UserSettings.xml.corrupt", "logs", "crash", "bundles", ".cache", "shadercache", "pipelinecache",
            ".jasper-test-runs", ".jasper-test-results", LOCK_FILE, RECORD_FILE, SETTINGS_MARKER,
            "assets", "lua", "scenes", "prefabs", "shaders", "l10n", "licenses", "game.json", "content-manifest.json",
            "content.jpak", "resources.pak", "icon.png",
        };
        const size_t slash = relative.find('/');
        const std::string first = relative.substr(0, slash);
        if (io::isTemporarySiblingName(relative.substr(relative.rfind('/') + 1))) return true;
        if (first == SAVES && slash != std::string::npos){
            std::string slot;
            uint64_t generation = 0;
            bool corrupt = false;
            return savegame::parseSlotFileName(std::string_view(relative).substr(slash + 1), slot, generation, corrupt);
        }
        return first.empty() || first == "." || first == ".." || names.count(first);
    }

    // The files the game wrote itself below `folder` of `root`, by their path below `root`
    template<typename Visit>
    void eachOwnFile(const fs::path& root, const fs::path& folder, Visit&& visit){
        std::error_code ec;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)){
            const std::string relative = homeUtf8(it->path().lexically_relative(root));
            std::error_code typeError;
            if (reservedName(relative)){
                if (it->is_directory(typeError)) it.disable_recursion_pending();
            } else if (it->is_regular_file(typeError)) visit(relative);
        }
    }

    // ---- the record

    // What the per-user folder says about where its saves came from
    struct Record {
        // Copying: `slots` are in INCOMING, and some may be in place. Copied: done, never again. Own: the folder
        // had saves of its own, so none are ever copied
        enum class State { None, Copying, Copied, Own, Unreadable } state = State::None;
        std::string source;             // the folder that was copied
        std::set<std::string> slots;    // while Copying
        std::set<std::string> files;    // the game's own files that were looked for in its folder: never again
    };

    constexpr const char* STATES[] = {"none", "copying", "copied", "own"};

    Record readRecord(const fs::path& perUser){
        Record out;
        const fs::path file = perUser / RECORD_FILE;
        if (missing(file)) return out;
        out.state = Record::State::Unreadable;
        std::string text;
        if (!homeRead(file, text)) return out;
        const nlohmann::json in = nlohmann::json::parse(text, nullptr, false);
        try {
            const std::string state = in.at("state").get<std::string>();
            Record read;
            read.source = in.value("source", std::string());
            read.slots = in.value("slots", std::set<std::string>());
            read.files = in.value("files", std::set<std::string>());
            for (size_t i = 0; i < std::size(STATES); i++)
                if (state == STATES[i]){
                    read.state = static_cast<Record::State>(i);
                    return read;
                }
        } catch (const nlohmann::json::exception&) {
        }
        return out;
    }

    bool writeRecord(const fs::path& perUser, const Record& record, std::string& error){
        const nlohmann::json out = {{"state", STATES[static_cast<size_t>(record.state)]}, {"source", record.source},
                                    {"slots", record.slots}, {"files", record.files}};
        const io::WriteResult written =
            io::writeFileAtomic(perUser / RECORD_FILE, out.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n");
        if (!written.ok()) error = written.message;
        return written.ok();
    }

    // ---- the copy

    // All of `from` is on the disk after this, but in place only with out.commit()
    bool prepareCopy(io::AtomicFileWriter& out, const fs::path& from, const fs::path& to, std::string& error){
        std::ifstream in(from, std::ios::binary);
        if (!in){
            error = "cannot read " + homeUtf8(from);
            return false;
        }
        bool good = out.open(to);
        std::vector<char> buffer(256u << 10);
        while (good && in){
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (in.gcount() > 0) good = out.write(buffer.data(), static_cast<size_t>(in.gcount()));
        }
        if (good && !in.bad()) return true;
        error = in.bad() ? "cannot read " + homeUtf8(from) : out.result().message;
        out.discard();
        return false;
    }

    bool finishCopy(io::AtomicFileWriter& out, std::string& error){
        const io::WriteResult written = out.commit();
        if (!written.ok()) error = written.message;
        return written.ok();
    }

    bool copyFile(const fs::path& from, const fs::path& to, std::string& error){
        io::AtomicFileWriter out;
        return prepareCopy(out, from, to, error) && finishCopy(out, error);
    }

    // The recorded slots that nobody touched since they were copied to INCOMING: each file is there or in
    // place, not both nor neither, and the slot has no other. A slot the player went on with, deleted or began
    // again gets no old file beside the new ones
    std::vector<std::string> untouchedSlots(const fs::path& perUser, const Record& record, const std::set<std::string>& inPlace){
        const auto slotOf = [](const std::string& file) { return file.substr(0, file.rfind(".g")); };
        std::set<std::string> touched;
        for (const std::string& file : inPlace)
            if (!record.slots.count(file)) touched.insert(slotOf(file));
        for (const std::string& file : record.slots)
            if (missing(perUser / SAVES / INCOMING / homePath(file)) != (inPlace.count(file) > 0)) touched.insert(slotOf(file));
        std::vector<std::string> out;
        for (const std::string& file : record.slots)
            if (!touched.count(slotOf(file))) out.push_back(file);
        return out;
    }

    // Puts the recorded slots in place, and then the settings when the folder has none. All or, when one
    // cannot be, none: the game never runs on a part of them
    bool finishSlots(const fs::path& perUser, Record& record, io::AtomicFileWriter* settings, std::string& error){
        const fs::path saves = perUser / SAVES;
        const std::vector<std::string> files = untouchedSlots(perUser, record, lookAt(perUser).files);
        std::error_code ec;
        bool good = true;
        for (const std::string& file : files){
            const fs::path from = saves / INCOMING / homePath(file);
            if (!good || missing(from)) continue;
            good = io::renameWithRetry(from, saves / homePath(file), ec);
            if (!good) error = "cannot rename " + homeUtf8(from) + ": " + ec.message();
        }
        good = good && (!settings || finishCopy(*settings, error));
        if (!good){
            for (const std::string& file : files)
                if (missing(saves / INCOMING / homePath(file))) io::renameWithRetry(saves / homePath(file), saves / INCOMING / homePath(file), ec);
            return false;
        }
        fs::remove(saves / INCOMING, ec);       // (when it is empty)
        record.state = Record::State::Copied;
        record.slots.clear();
        // (all of it is there, whatever becomes of this line)
        std::string ignored;
        if (!writeRecord(perUser, record, ignored)) say(Level::Warning, "Saves: " + ignored);
        return true;
    }

    // `slots` of another folder, and its settings; null: goes on with a copy that was cut off
    bool copySaves(const fs::path& from, const Slots* slots, const fs::path& perUser, Record& record, std::string& error){
        std::error_code ec;
        io::AtomicFileWriter settings;
        const bool withSettings = missing(perUser / SETTINGS) && fs::is_regular_file(from / SETTINGS, ec);
        if (withSettings && !prepareCopy(settings, from / SETTINGS, perUser / SETTINGS, error)) return false;
        if (slots){
            for (const std::string& file : slots->files)
                if (!copyFile(from / SAVES / homePath(file), perUser / SAVES / INCOMING / homePath(file), error)) return false;
            record.state = Record::State::Copying;
            record.source = homeUtf8(from);
            record.slots = slots->files;
            if (!writeRecord(perUser, record, error)) return false;
        }
        return finishSlots(perUser, record, withSettings ? &settings : nullptr, error);
    }

    // Returns the folder to use: the per-user one, or the one its saves could not be copied from
    fs::path fillPerUser(const Places& places, Record& record){
        using State = Record::State;
        if (record.state == State::Copied || record.state == State::Own) return places.perUser;
        const Slots own = lookAt(places.perUser);
        if (!own.listed || record.state == State::Unreadable){
            say(Level::Warning, "Saves: " + homeUtf8(places.perUser) + " cannot be read, and nothing in it is changed");
            return places.perUser;
        }
        std::string error;
        if (record.state == State::None && !own.files.empty()){
            // (from now on: a player who deletes them all keeps none)
            record.state = State::Own;
            if (!writeRecord(places.perUser, record, error)) say(Level::Warning, "Saves: " + error);
            return places.perUser;
        }
        // a copy that was cut off: with nothing in place yet it begins again, as the game went on where it was
        const bool cutOff = record.state == State::Copying &&
            (!own.files.empty() || std::any_of(record.slots.begin(), record.slots.end(), [&](const std::string& file) {
                return missing(places.perUser / SAVES / INCOMING / homePath(file));
            }));
        std::vector<fs::path> sources = {places.start};
        if (cutOff) sources = {homePath(record.source)};
        else if (!sameFolder(places.start, places.game)) sources.push_back(places.game);
        for (const fs::path& source : sources){
            if (source.empty() || sameFolder(source, places.perUser)) continue;
            // in a folder that is not the game's (a home folder) only the slots that name this game are its own
            const Slots slots = cutOff ? Slots() : lookAt(source, &places.id, sameFolder(source, places.game));
            if (!cutOff){
                if (!slots.listed) say(Level::Warning, "Saves: cannot read " + homeUtf8(source / SAVES));
                else if (slots.skipped)
                    say(Level::Info, "Saves: " + homeUtf8(source) + " has saves nothing says are this game's: left alone");
                // (damaged files alone are nothing to go by)
                if (!slots.listed || !slots.readable) continue;
            }
            if (copySaves(source, cutOff ? nullptr : &slots, places.perUser, record, error)){
                say(Level::Info, "Saves: copied the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser));
                return places.perUser;
            }
            // never a start without the progress there is: the old folder until a copy works. (Not when the
            // per-user folder has some that could not be taken back)
            const bool there = lookAt(places.perUser).files.empty();
            say(Level::Error, "Saves: cannot copy the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser) + " (" + error + ")" +
                              (there ? "; using them where they are, and" : ";") + " trying again at the next start");
            return there ? source : places.perUser;
        }
        return places.perUser;
    }

    // As older engines did: the start folder's settings, once
    void copySettingsOnce(const Places& places){
        std::error_code ec;
        const fs::path marker = places.perUser / SETTINGS_MARKER;
        if (fs::exists(marker, ec)) return;
        std::string error;
        if (fs::is_regular_file(places.start / SETTINGS, ec) && missing(places.perUser / SETTINGS) &&
            !copyFile(places.start / SETTINGS, places.perUser / SETTINGS, error)){
            say(Level::Error, "UserSettings: " + error + "; trying again at the next start");
            return;
        }
        io::writeFileAtomic(marker, "./UserSettings.xml of older builds was looked for once\n");
    }

    // ---- the running game's folder

    struct Running {
        std::mutex mutex;
        fs::path perUser;
        std::string prefix;             // of an absolute path inside it
        fs::path source;                // the game's own folder, by its absolute path: the game may change its working directory
        std::set<std::string> asked;    // settled in this run
        std::set<std::string> failed;   // could not be copied: this run uses them where they are
    };

    std::atomic<bool> lookElsewhere{false};

    Running& running(){
        // never destroyed: a file can be asked for during exit
        static Running* state = new Running();
        return *state;
    }

    // The game's own files are followed from its own folder only: nothing in a file says which game wrote it
    void armRequests(const Places& places){
        if (places.game.empty() || sameFolder(places.game, places.perUser)) return;
        Running& state = running();
        std::scoped_lock lock(state.mutex);
        state.perUser = places.perUser;
        state.prefix = homeUtf8(places.perUser) + "/";
        std::error_code ec;
        state.source = fs::absolute(places.game, ec);
        state.asked.clear();
        state.failed.clear();
        lookElsewhere.store(true, std::memory_order_release);
    }

    fs::path requestedLocked(Running& state, const std::string& relative, const fs::path& inDataFolder){
        const fs::path named = state.source / homePath(relative);
        if (state.failed.count(relative)) return named;
        if (state.asked.count(relative)) return inDataFolder;
        std::error_code ec;
        std::vector<std::string> files;
        if (fs::is_regular_file(named, ec)) files.push_back(relative);
        // a folder the game lists: everything of its own in it
        else if (fs::is_directory(named, ec)) eachOwnFile(state.source, named, [&](const std::string& file) { files.push_back(file); });
        if (!files.empty()){
            // (another running copy of the game writes the record too)
            io::ScopedFileLock lock(state.perUser / LOCK_FILE);
            Record record = readRecord(state.perUser);
            // (it may say that the game deleted them)
            if (record.state == Record::State::Unreadable) return inDataFolder;
            const size_t settled = record.files.size();
            std::string error;
            for (const std::string& file : files){
                // looked for once: one the game deleted since stays deleted
                if (record.files.count(file) || state.failed.count(file)) continue;
                const fs::path from = state.source / homePath(file), to = state.perUser / homePath(file);
                const bool copy = missing(to);
                if (copy && !copyFile(from, to, error)){
                    say(Level::Error, "Saves: cannot copy " + homeUtf8(from) + " to " + homeUtf8(state.perUser) + " (" + error +
                                      "); using it where it is, and trying again at the next start");
                    state.failed.insert(file);
                    continue;
                }
                if (copy) say(Level::Info, "Saves: copied " + homeUtf8(from) + " to " + homeUtf8(state.perUser));
                record.files.insert(file);
            }
            if (record.files.size() != settled && !writeRecord(state.perUser, record, error))
                say(Level::Warning, "Saves: " + error);
        }
        if (state.failed.count(relative)) return named;
        state.asked.insert(relative);
        return inDataFolder;
    }

    // The folder of the running executable; a macOS .app's is the one that holds the .app
    fs::path homeGameFolder(){
        fs::path executable;
#if defined(__APPLE__) && !TARGET_OS_IPHONE
        std::array<char, 4096> path{};
        uint32_t size = static_cast<uint32_t>(path.size());
        if (_NSGetExecutablePath(path.data(), &size) == 0) executable = path.data();
#elif defined(_WIN32)
        std::vector<wchar_t> path(32768);
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length > 0 && length < path.size()) executable = std::wstring(path.data(), length);
#elif defined(__linux__) && !defined(__ANDROID__)
        std::error_code linkError;
        executable = fs::read_symlink("/proc/self/exe", linkError);
#endif
        std::error_code ec;
        const fs::path real = fs::weakly_canonical(executable, ec);
        if (executable.empty() || ec) return {};
        const fs::path folder = real.parent_path();
        const fs::path app = folder.parent_path().parent_path();
        return folder.filename() == "MacOS" && app.extension() == ".app" ? app.parent_path() : folder;
    }

}

void report(){
    if (!linesWait.load(std::memory_order_acquire)) return;
    std::vector<std::pair<Level, std::string>> now;
    {
        std::scoped_lock lock(lines().mutex);
        now.swap(lines().waiting);
        linesWait.store(false, std::memory_order_release);
    }
    for (const auto& [level, text] : now){
        if (level == Level::Error) Log::error("%s", text.c_str());
        else if (level == Level::Warning) Log::warn("%s", text.c_str());
        else Log::print("%s", text.c_str());
    }
}

std::filesystem::path open(const Places& places){
    lookElsewhere.store(false, std::memory_order_release);
    if (sameFolder(places.start, places.perUser)) return places.start;
    std::error_code ec;
    fs::create_directories(places.perUser, ec);
    if (!fs::is_directory(places.perUser, ec)){
        say(Level::Error, "Cannot create the user data folder " + homeUtf8(places.perUser) + "; saving next to the game instead");
        return places.start;
    }
    // two copies of the game starting at once; a volume without locks goes on
    io::ScopedFileLock lock(places.perUser / LOCK_FILE);
    Record record = readRecord(places.perUser);
    const fs::path used = fillPerUser(places, record);
    if (used == places.perUser){
        copySettingsOnce(places);
        armRequests(places);
    }
    return used;
}

bool isPlayerData(const std::string& name){
    return name == SAVES || name == SETTINGS || name.rfind(".jasperengine-", 0) == 0;
}

std::string openForGame(const std::string& id, const std::string& folder){
    // saves name the game that wrote them (SaveGameStore)
    platformConfig().userDataId = id;
    // "." and ".." name no folder of the game's own
    if (folder.empty() || id.find_first_not_of('.') == std::string::npos) return ".";
    Places places;
    places.id = id;
    places.perUser = homePath(folder);
    places.game = homeGameFolder();
    const fs::path chosen = open(places);
    return chosen == places.perUser ? folder : homeUtf8(chosen);
}

std::filesystem::path requested(const std::string& relative, const std::filesystem::path& inDataFolder){
    if (!lookElsewhere.load(std::memory_order_acquire) || reservedName(relative)) return inDataFolder;
    fs::path used;
    {
        Running& state = running();
        std::scoped_lock lock(state.mutex);
        used = requestedLocked(state, relative, inDataFolder);
    }
    report();
    return used;
}

std::string requestedAbsolute(const std::string& systemPath){
    report();
    if (!lookElsewhere.load(std::memory_order_acquire)) return systemPath;
    std::string relative;
    {
        Running& state = running();
        std::scoped_lock lock(state.mutex);
        std::string generic = systemPath;
#if defined(_WIN32)
        std::replace(generic.begin(), generic.end(), '\\', '/');
#endif
        if (generic.compare(0, state.prefix.size(), state.prefix) != 0) return systemPath;
        relative = homeUtf8(homePath(generic.substr(state.prefix.size())).lexically_normal());
        while (!relative.empty() && relative.back() == '/') relative.pop_back();
    }
    const fs::path path = homePath(systemPath);
    const fs::path used = requested(relative, path);
    return used == path ? systemPath : homeUtf8(used);
}

void forget(){
    lookElsewhere.store(false, std::memory_order_release);
}

}
