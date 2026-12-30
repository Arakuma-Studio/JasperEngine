// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "io/UserDataHome.h"

#include "Log.h"
#include "PlatformConfig.h"
#include "io/AtomicFile.h"
#include "io/FileUtils.h"
#include "io/ScopedFileLock.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"
#include "util/ContentHash.h"

#include "json.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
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

    // How a source is named in the record, whatever way it was reached
    std::string homeKey(const fs::path& folder){
        std::error_code ec;
        const fs::path real = fs::weakly_canonical(folder, ec);
        return homeUtf8(ec ? fs::absolute(folder, ec) : real);
    }

    bool sameFolder(const fs::path& a, const fs::path& b){
        if (a.empty() || b.empty()) return false;
        std::error_code ec;
        return fs::equivalent(a, b, ec) && !ec;
    }

    bool homeRead(const fs::path& file, std::string& bytes){
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return !in.bad();
    }

    std::string homeHex(uint64_t value){
        static const char digits[] = "0123456789abcdef";
        std::string out(16, '0');
        for (size_t i = 0; i < 16; i++) out[15 - i] = digits[(value >> (4 * i)) & 0xF];
        return out;
    }

    constexpr const char* UNREADABLE = "unreadable";

    // The size of a file and a hash of its last `tail` bytes, "" when there is none
    std::string fileDigest(const fs::path& file, uint64_t tail = UINT64_MAX){
        std::error_code ec;
        if (!fs::exists(file, ec) && !ec) return "";
        const uint64_t size = fs::file_size(file, ec);
        std::ifstream in(file, std::ios::binary);
        if (ec || !in) return UNREADABLE;
        in.seekg(static_cast<std::streamoff>(size - std::min(size, tail)));
        uint64_t hash = 0;
        std::vector<char> buffer(static_cast<size_t>(std::min({size, tail, uint64_t(256u << 10)})) + 1);
        while (in){
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (in.gcount() > 0) hash = hashContent64(buffer.data(), static_cast<size_t>(in.gcount()), hash);
        }
        return in.bad() ? UNREADABLE : std::to_string(size) + "-" + homeHex(hash);
    }

    using Digests = std::map<std::string, std::string>;     // file name -> fileDigest

    struct Slots {
        bool listed = false;    // false: the folder could not be read, so nothing is known of it
        bool readable = false;  // one of them at least is a save (a newer engine's too)
        bool skipped = false;   // some are not in `files`, as nothing says they are this game's
        Digests files;
    };

    // The slot files in saves/ of a folder. `game`: without those that name another game; `unnamed`: with
    // those that name none, as older engines wrote them
    Slots lookAt(const fs::path& folder, const std::string* game = nullptr, bool unnamed = true){
        Slots out;
        std::error_code ec;
        if (fs::status(folder / SAVES, ec).type() == fs::file_type::not_found){
            out.listed = true;
            return out;
        }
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
            // a slot file ends with its own checksum
            out.files[name] = fileDigest(it->path(), 256);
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
        // Copying: begun, a start that was cut off goes on with it. Copied: done, never again. Own: the folder
        // had saves of its own, so none are ever copied
        enum class State { None, Copying, Copied, Own, Unreadable } state = State::None;
        std::string source;             // the folder that was copied, by homeKey
        // what it held then; settings: KEPT when this folder had other ones already
        Digests slots;
        std::string settings;
        // the game's own files that were looked for in the game's folder, likewise: never copied again
        Digests files;
    };

    constexpr const char* KEPT = "kept";
    constexpr const char* STATES[] = {"none", "copying", "copied", "own"};

    Record readRecord(const fs::path& perUser){
        Record out;
        std::error_code ec;
        const fs::path file = perUser / RECORD_FILE;
        if (!fs::exists(file, ec) && !ec) return out;
        out.state = Record::State::Unreadable;
        std::string text;
        if (!homeRead(file, text)) return out;
        const nlohmann::json in = nlohmann::json::parse(text, nullptr, false);
        try {
            const std::string state = in.at("state").get<std::string>();
            Record read;
            read.source = in.value("source", std::string());
            read.slots = in.value("slots", Digests());
            read.settings = in.value("settings", std::string());
            read.files = in.value("files", Digests());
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
        const nlohmann::json out = {{"version", 1}, {"state", STATES[static_cast<size_t>(record.state)]}, {"source", record.source},
                                    {"slots", record.slots}, {"settings", record.settings}, {"files", record.files}};
        // (a path that is not UTF-8 is written with replacement characters, and then matches no folder)
        const io::WriteResult written =
            io::writeFileAtomic(perUser / RECORD_FILE, out.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n");
        if (!written.ok()) error = written.message;
        return written.ok();
    }

    // ---- a prebuilt player: the start folder, unless its saves are known to live on in the per-user folder

    // This engine copied this very folder, its slots did not change since (or are all gone), and the per-user
    // folder has some. An older build writes its settings at nearly every run: a later change of those, or of
    // the game's own files, is no later slot. Not when the copy found other ones here, and left them out
    bool movedToPerUser(const Places& places, const Record& record, bool& othersChanged){
        if (record.state != Record::State::Copied || !sameFolder(places.start, places.game) || record.source != homeKey(places.start)) return false;
        if (record.settings == KEPT || !lookAt(places.perUser).readable) return false;
        const Slots now = lookAt(places.start, &places.id);
        if (!now.listed || (!now.files.empty() && now.files != record.slots)) return false;
        othersChanged = fileDigest(places.start / SETTINGS) != record.settings;
        for (const auto& [file, digest] : record.files){
            if (digest == KEPT) return false;
            othersChanged = othersChanged || fileDigest(places.start / homePath(file)) != digest;
        }
        return true;
    }

    // ---- a compiled game: the per-user folder

    bool copyInto(const fs::path& from, const fs::path& to, std::string& error){
        std::ifstream in(from, std::ios::binary);
        if (!in){
            error = "cannot read " + homeUtf8(from);
            return false;
        }
        io::AtomicFileWriter out;
        bool good = out.open(to);
        std::vector<char> buffer(256u << 10);
        while (good && in){
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            if (in.gcount() > 0) good = out.write(buffer.data(), static_cast<size_t>(in.gcount()));
        }
        if (in.bad()){
            out.discard();
            error = "cannot read " + homeUtf8(from);
            return false;
        }
        const io::WriteResult written = good ? out.commit() : out.result();
        if (!written.ok()) error = written.message;
        return written.ok();
    }

    // Only what is missing: nothing is replaced
    bool copyMissing(const fs::path& from, const fs::path& to, std::string& error){
        std::error_code ec;
        const fs::file_status there = fs::symlink_status(to, ec);
        if (there.type() != fs::file_type::none) return fs::exists(there) || copyInto(from, to, error);
        error = "cannot look at " + homeUtf8(to) + ": " + ec.message();
        return false;
    }

    // What the record says of a file that is copied when `to` is missing
    std::string whatIsCopied(const fs::path& from, const fs::path& to){
        const std::string there = fileDigest(from), here = fileDigest(to);
        return there.empty() || here.empty() || here == there ? there : KEPT;
    }

    // The slots of another folder, and its settings. The record says that it began, and what it copies: a
    // start that was cut off, or a copy that failed, goes on from there
    bool copySaves(const fs::path& from, const Slots& slots, const fs::path& perUser, Record& record, std::string& error){
        record.state = Record::State::Copying;
        record.source = homeKey(from);
        record.slots = slots.files;
        record.settings = whatIsCopied(from / SETTINGS, perUser / SETTINGS);
        // the game's own files that both have, and that were not copied from there as they are now
        eachOwnFile(perUser, perUser, [&](const std::string& file) {
            const auto known = record.files.find(file);
            const std::string there = whatIsCopied(from / homePath(file), perUser / homePath(file));
            if (there == KEPT && (known == record.files.end() || known->second != fileDigest(from / homePath(file)))) record.files[file] = KEPT;
        });
        if (!writeRecord(perUser, record, error)) return false;
        for (const auto& [name, digest] : slots.files)
            if (!copyMissing(from / SAVES / homePath(name), perUser / SAVES / homePath(name), error)) return false;
        // last: after a copy that fails the game runs on the other folder, and changes them there
        if (!record.settings.empty() && !copyMissing(from / SETTINGS, perUser / SETTINGS, error)) return false;
        record.state = Record::State::Copied;
        // (all of it is there, whatever becomes of this line)
        if (!writeRecord(perUser, record, error)) say(Level::Warning, "Saves: " + error);
        return true;
    }

    // Returns the folder to use: the per-user one, or the one its saves could not be copied from
    fs::path fillPerUser(const Places& places, Record& record){
        using State = Record::State;
        if (record.state == State::Copied || record.state == State::Own) return places.perUser;
        const Slots own = lookAt(places.perUser);
        const bool unknown = std::any_of(own.files.begin(), own.files.end(), [](const auto& file) { return file.second == UNREADABLE; });
        if (!own.listed || record.state == State::Unreadable || (record.state == State::Copying && unknown)){
            say(Level::Warning, "Saves: " + homeUtf8(places.perUser) + " cannot be read, and nothing in it is changed");
            return places.perUser;
        }
        // the part of a copy that a stop left is no save of this folder's own
        const bool copying = record.state == State::Copying;
        const bool part = copying && std::all_of(own.files.begin(), own.files.end(), [&](const auto& file) {
            const auto copied = record.slots.find(file.first);
            return copied != record.slots.end() && copied->second == file.second;
        });
        std::string error;
        if (!own.files.empty() && !part){
            // (from now on: a player who deletes them all keeps none)
            record.state = State::Own;
            if (!writeRecord(places.perUser, record, error)) say(Level::Warning, "Saves: " + error);
            return places.perUser;
        }
        std::vector<fs::path> sources = {places.start};
        if (!own.files.empty()) sources = {homePath(record.source)};
        else if (!sameFolder(places.start, places.game)) sources.push_back(places.game);
        for (const fs::path& source : sources){
            if (source.empty() || sameFolder(source, places.perUser)) continue;
            // in a folder that is not the game's (a home folder) only the slots that name this game are its own
            const bool gameFolder = sameFolder(source, places.game);
            const Slots slots = lookAt(source, &places.id, gameFolder);
            if (!slots.listed) say(Level::Warning, "Saves: cannot read " + homeUtf8(source / SAVES));
            else if (slots.skipped)
                say(Level::Info, "Saves: " + homeUtf8(source) + " has saves nothing says are this game's: left alone");
            // (damaged files alone are nothing to go by)
            if (!slots.listed || !slots.readable) continue;
            if (copySaves(source, slots, places.perUser, record, error)){
                say(Level::Info, "Saves: copied the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser));
                return places.perUser;
            }
            // never a start without the progress there is: the old folder until a copy works
            say(Level::Error, "Saves: cannot copy the saves of " + homeUtf8(source) + " to " + homeUtf8(places.perUser) + " (" + error +
                              "); using them where they are, and trying again at the next start");
            return source;
        }
        return places.perUser;
    }

    // As older engines did: the start folder's settings, once
    void copySettingsOnce(const Places& places){
        std::error_code ec;
        const fs::path marker = places.perUser / SETTINGS_MARKER;
        if (fs::exists(marker, ec)) return;
        std::string error;
        const bool there = fs::is_regular_file(places.start / SETTINGS, ec);
        if (there && !copyMissing(places.start / SETTINGS, places.perUser / SETTINGS, error)){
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
        state.source = homePath(homeKey(places.game));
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
                // (a file made here since the slots were copied is no other than theirs)
                const std::string digest = record.state == Record::State::Copied ? fileDigest(from) : whatIsCopied(from, to);
                const bool missing = !fs::exists(to, ec);
                if (!copyMissing(from, to, error)){
                    say(Level::Error, "Saves: cannot copy " + homeUtf8(from) + " to " + homeUtf8(state.perUser) + " (" + error +
                                      "); using it where it is, and trying again at the next start");
                    state.failed.insert(file);
                    continue;
                }
                if (missing) say(Level::Info, "Saves: copied " + homeUtf8(from) + " to " + homeUtf8(state.perUser));
                record.files[file] = digest;
            }
            if (record.files.size() != settled && !writeRecord(state.perUser, record, error))
                say(Level::Warning, "Saves: " + error);
        }
        if (state.failed.count(relative)) return named;
        state.asked.insert(relative);
        return inDataFolder;
    }

    bool usable(const Places& places){
        return !places.perUser.empty() && !sameFolder(places.start, places.perUser);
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

std::filesystem::path inspect(const Places& places){
    bool othersChanged = false;
    if (!usable(places)) return places.start;
    return places.method == Method::Compiled || movedToPerUser(places, readRecord(places.perUser), othersChanged) ? places.perUser : places.start;
}

std::filesystem::path open(const Places& places){
    lookElsewhere.store(false, std::memory_order_release);
    if (!usable(places)) return places.start;
    fs::path used = places.start;
    if (places.method == Method::Compiled){
        std::error_code ec;
        fs::create_directories(places.perUser, ec);
        if (!fs::is_directory(places.perUser, ec)){
            say(Level::Error, "Cannot create the user data folder " + homeUtf8(places.perUser) + "; saving next to the game instead");
            return places.start;
        }
        // two copies of the game starting at once; a volume without locks goes on
        io::ScopedFileLock lock(places.perUser / LOCK_FILE);
        Record record = readRecord(places.perUser);
        used = fillPerUser(places, record);
        if (used == places.perUser) copySettingsOnce(places);
    } else {
        const Record record = readRecord(places.perUser);
        bool othersChanged = false;
        if (movedToPerUser(places, record, othersChanged)){
            used = places.perUser;
            if (othersChanged)
                say(Level::Info, "Saves: using " + homeUtf8(used) + ", where the saves of " + homeUtf8(places.start) +
                                 " were copied; settings or files there changed since, and are not used");
        } else if (record.state != Record::State::None && lookAt(places.perUser).readable){
            say(Level::Info, "Saves: using " + homeUtf8(places.start) + "; a compiled build of this game saved in " + homeUtf8(places.perUser) +
                             ", which is not used, as the saves here changed since or are others");
        }
    }
    if (used == places.perUser) armRequests(places);
    return used;
}

bool isPlayerData(const std::string& name){
    return name == SAVES || name == SETTINGS || name.rfind(".jasperengine-", 0) == 0;
}

std::string perUserFolder(const std::string& id){
    if (id.empty()) return "";
#if defined(_WIN32)
    std::array<wchar_t, 32768> base{};
    const DWORD length = GetEnvironmentVariableW(L"APPDATA", base.data(), static_cast<DWORD>(base.size()));
    if (length == 0 || length >= base.size()) return "";
    const std::u8string text = fs::path(std::wstring(base.data(), length)).u8string();
    return std::string(text.begin(), text.end()) + "\\" + id;
#elif defined(__APPLE__) && !TARGET_OS_IPHONE
    const char* home = std::getenv("HOME");
    return home && home[0] == '/' ? std::string(home) + "/Library/Application Support/" + id : std::string();
#else
    return FileUtils::xdgDataFolder(id);
#endif
}

std::string openForGame(const std::string& compiledId, std::string (*folderOf)(const std::string& id)){
    // saves name the game that wrote them (SaveGameStore)
    if (!compiledId.empty()) platformConfig().userDataId = compiledId;
    Places places;
    places.method = compiledId.empty() ? Method::Prebuilt : Method::Compiled;
    const std::string& id = compiledId.empty() ? platformConfig().userDataId : compiledId;
    // "." and ".." name no folder of the game's own
    if (id.find_first_not_of('.') == std::string::npos) return ".";
    places.id = id;
    const std::string folder = folderOf(id);
    if (folder.empty()) return ".";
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
