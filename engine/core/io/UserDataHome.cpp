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
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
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
    constexpr const char* STAGING = ".saves-incoming";
    constexpr const char* LOCK_FILE = ".jasperengine-saves.lock";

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

    // What tells two versions of a file apart: its size and a hash of its ends (all of a small file). A
    // save file's end is its own checksum, so it is read as cheaply whatever its size
    std::string fileDigest(const fs::path& file){
        constexpr uint64_t END_BYTES = 1u << 20;
        std::error_code ec;
        const uint64_t size = fs::file_size(file, ec);
        std::ifstream in(file, std::ios::binary);
        if (ec || !in) return "unreadable";
        std::string bytes(static_cast<size_t>(std::min(size, END_BYTES)), '\0');
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (size > END_BYTES){
            std::string tail(static_cast<size_t>(std::min(size - END_BYTES, END_BYTES)), '\0');
            in.seekg(static_cast<std::streamoff>(size - tail.size()));
            in.read(tail.data(), static_cast<std::streamsize>(tail.size()));
            bytes += tail;
        }
        if (!in) return "unreadable";
        return std::to_string(size) + "-" + homeHex(hashContent64(bytes.data(), bytes.size(), 0));
    }

    using Items = std::map<std::string, std::string>;   // path below the data folder -> digest

    // What a folder holds of a player's data
    struct Snapshot {
        Items items;
        bool slots = false;             // a SaveGame slot whose header reads
        bool settings = false;
        // The newest time in a slot's header, and whether the times can be believed: every slot has one,
        // none is from before the engine had slots nor from tomorrow, and no generation is older than the
        // one before it (a clock that was set back)
        int64_t newestMs = 0;
        bool timesSound = false;

        bool any() const { return !items.empty(); }
    };

    int64_t nowMs(){
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

    // `files`: the names of the game's own files to look at too (nothing tells them from the game's content)
    Snapshot take(const fs::path& folder, const std::set<std::string>& files = {}){
        constexpr int64_t FIRST_SLOTS_MS = 1767225600000;   // 2026-01-01
        constexpr int64_t DAY_MS = 24ll * 3600 * 1000;
        Snapshot out;
        std::error_code ec;
        std::map<std::string, std::map<uint64_t, int64_t>> times;
        bool sound = true;
        for (fs::directory_iterator it(folder / SAVES, ec), end; !ec && it != end; it.increment(ec)){
            const std::string name = homeUtf8(it->path().filename());
            std::string slot;
            uint64_t generation = 0;
            bool corrupt = false;
            std::error_code typeError;
            if (!savegame::parseSlotFileName(name, slot, generation, corrupt) || !it->is_regular_file(typeError)) continue;
            out.items[std::string(SAVES) + "/" + name] = fileDigest(it->path());
            if (corrupt) continue;
            std::string head(savegame::MAX_HEADER_BYTES, '\0');
            std::ifstream in(it->path(), std::ios::binary);
            in.read(head.data(), static_cast<std::streamsize>(head.size()));
            head.resize(static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0)));
            savegame::SaveFile header;
            savegame::SaveError error;
            if (!savegame::parseSaveHeader(head, header, error)){
                // a newer engine's file is a save this one cannot date; a damaged one is no save
                if (error.code == savegame::SaveErrorCode::NewerFormat){
                    out.slots = true;
                    sound = false;
                }
                continue;
            }
            out.slots = true;
            times[slot][generation] = header.savedAtMs;
        }
        const int64_t now = nowMs();
        for (const auto& [slot, generations] : times){
            int64_t before = FIRST_SLOTS_MS;
            for (const auto& [generation, savedAt] : generations){
                if (savedAt < before || savedAt > now + DAY_MS) sound = false;
                before = savedAt;
                out.newestMs = std::max(out.newestMs, savedAt);
            }
        }
        out.timesSound = sound && out.slots;
        if (fs::is_regular_file(folder / SETTINGS, ec)){
            out.settings = true;
            out.items[SETTINGS] = fileDigest(folder / SETTINGS);
        }
        for (const std::string& file : files)
            if (fs::is_regular_file(folder / homePath(file), ec)) out.items[file] = fileDigest(folder / homePath(file));
        // damaged slot files alone are nothing to go by
        if (!out.slots && !out.settings && std::all_of(out.items.begin(), out.items.end(), [](const auto& item) {
                return item.first.rfind("saves/", 0) == 0;
            }))
            out.items.clear();
        return out;
    }

    // Names below data:// the engine writes, and those of a build's own content, which a start folder
    // that is the game's folder holds too: never a file the game saved
    bool reservedName(const std::string& relative){
        static const std::set<std::string> names = {
            SAVES, SETTINGS, "UserSettings.xml.corrupt", "logs", "crash", "bundles", ".cache", "shadercache", "pipelinecache",
            ".jasper-test-runs", ".jasper-test-results", STAGING, LOCK_FILE, RECORD_FILE, SETTINGS_MARKER,
            "assets", "lua", "scenes", "prefabs", "shaders", "l10n", "licenses", "game.json", "content-manifest.json",
            "content.jpak", "resources.pak", "icon.png",
        };
        const std::string first = relative.substr(0, relative.find('/'));
        return first.empty() || first == "." || first == ".." || names.count(first) || first.rfind(REPLACED_PREFIX, 0) == 0 ||
               io::isTemporarySiblingName(first);
    }

    // The files a game wrote itself into its per-user folder, which nothing else shares
    std::set<std::string> ownFiles(const fs::path& perUser){
        constexpr size_t MOST = 4096;
        std::set<std::string> out;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(perUser, ec), end; !ec && it != end && out.size() < MOST; it.increment(ec)){
            const std::string relative = homeUtf8(it->path().lexically_relative(perUser));
            std::error_code typeError;
            if (reservedName(relative)){
                if (it->is_directory(typeError)) it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file(typeError) && !io::isTemporarySiblingName(homeUtf8(it->path().filename()))) out.insert(relative);
        }
        return out;
    }

    // ---- the record

    struct SourceRecord {
        bool perUserWins = true;        // what was chosen when both were as recorded
        Items source;                   // the start folder's side then
        Items own;                      // the per-user folder's
        std::set<std::string> files;    // the game's own files that are settled: copied, or replaced by the game
    };

    struct Record {
        std::map<std::string, SourceRecord> sources;    // by homeKey
        // a replacement that began: the source, and the folder that takes what was there
        std::string replacingWith, replacedInto;
    };

    Record readRecord(const fs::path& perUser){
        Record out;
        std::string text;
        if (perUser.empty() || !homeRead(perUser / RECORD_FILE, text)) return out;
        const nlohmann::json in = nlohmann::json::parse(text, nullptr, false);
        if (!in.is_object()) return out;
        try {
            const nlohmann::json sources = in.value("sources", nlohmann::json::object());
            for (const auto& [key, value] : sources.items()){
                SourceRecord source;
                source.perUserWins = value.value("chosen", std::string("user")) != "start";
                source.source = value.value("source", Items());
                source.own = value.value("own", Items());
                source.files = value.value("files", std::set<std::string>());
                out.sources[key] = std::move(source);
            }
            out.replacingWith = in.value("replacingWith", std::string());
            out.replacedInto = in.value("replacedInto", std::string());
        } catch (const nlohmann::json::exception&) {
            return Record();
        }
        return out;
    }

    bool writeRecord(const fs::path& perUser, const Record& record){
        nlohmann::json sources = nlohmann::json::object();
        for (const auto& [key, source] : record.sources)
            sources[key] = {{"chosen", source.perUserWins ? "user" : "start"}, {"source", source.source}, {"own", source.own}, {"files", source.files}};
        nlohmann::json out = {{"version", 1}, {"sources", sources}};
        if (!record.replacingWith.empty()){
            out["replacingWith"] = record.replacingWith;
            out["replacedInto"] = record.replacedInto;
        }
        // (a path that is not UTF-8 is written with replacement characters, and then matches no folder)
        io::AtomicWriteOptions options;
        options.skipIfUnchanged = true;
        const io::WriteResult written = io::writeFileAtomic(
            perUser / RECORD_FILE, out.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n", options);
        if (!written.ok()) Log::warn("Saves: %s", written.message.c_str());
        return written.ok();
    }

    // ---- which side is later

    enum class Later { Source, PerUser, Unknown };

    // The start folder's side: of the game's own files only the settled ones count (the others were
    // never compared)
    bool sourceChangedSince(const Snapshot& now, const SourceRecord& record){
        const auto counted = [&](const Items& of) {
            Items out;
            for (const auto& item : of)
                if (record.files.count(item.first) || item.first == SETTINGS || item.first.rfind("saves/", 0) == 0) out.insert(item);
            return out;
        };
        return counted(now.items) != counted(record.source);
    }

    // Everything of `part` is in `whole` as it is: `whole` came after it
    bool holdsAll(const Snapshot& whole, const Snapshot& part){
        return part.any() && std::all_of(part.items.begin(), part.items.end(), [&](const auto& item) {
            const auto found = whole.items.find(item.first);
            return found != whole.items.end() && found->second == item.second;
        });
    }

    Later laterByContent(const Snapshot& source, const Snapshot& own){
        // slots before settings: a game that saves in slots has its progress there
        if (source.slots != own.slots) return own.slots ? Later::PerUser : Later::Source;
        if (holdsAll(own, source)) return Later::PerUser;
        if (holdsAll(source, own)) return Later::Source;
        return Later::Unknown;
    }

    Later laterByTime(const Snapshot& source, const Snapshot& own){
        if (!source.timesSound || !own.timesSound || source.newestMs == own.newestMs) return Later::Unknown;
        return source.newestMs > own.newestMs ? Later::Source : Later::PerUser;
    }

    Later laterSide(const Snapshot& source, const Snapshot& own, const SourceRecord* record){
        if (record){
            const bool sourceChanged = sourceChangedSince(source, *record);
            const bool ownChanged = own.items != record->own;
            if (!sourceChanged && (ownChanged || record->perUserWins)) return Later::PerUser;
            // the start folder was the choice, and nobody saved since: what decided then decides now
            if (!sourceChanged) return laterByTime(source, own);
            if (!ownChanged || !own.any()) return Later::Source;
        } else {
            const Later content = laterByContent(source, own);
            if (content != Later::Unknown) return content;
        }
        return laterByTime(source, own);
    }

    // ---- the choice

    struct Choice {
        bool perUser = false;
        // copy this folder's saves into the per-user folder first; `replace`: in place of what is there
        fs::path adopt;
        bool replace = false;
        // remember it for this folder
        fs::path remember;
        std::string note;       // for the log
        bool warn = false;
    };

    std::string bothKept(const fs::path& used, const fs::path& other, const char* why){
        return "Saves: using " + homeUtf8(used) + "; " + homeUtf8(other) + " has saves too (" + why + "), which stay as they are";
    }

    Choice choosePrebuilt(const Places& places, const Record& record, const Snapshot& own, const std::set<std::string>& files){
        Choice choice;
        const auto known = record.sources.find(homeKey(places.start));
        if (!own.any() && known == record.sources.end()) return choice;
        const Snapshot source = take(places.start, files);
        choice.perUser = true;
        if (!source.any()){
            choice.note = "Saves: using " + homeUtf8(places.perUser) + ", where another build of this game saved";
            return choice;
        }
        const bool gameFolder = sameFolder(places.start, places.game);
        // a folder that may be another game's: what changed in it since says nothing about this game
        if (known != record.sources.end() && !gameFolder && known->second.perUserWins) return choice;
        const Later later = laterSide(source, own, known == record.sources.end() ? nullptr : &known->second);
        choice.perUser = later == Later::PerUser;
        choice.remember = places.start;
        const bool chosenBefore = known != record.sources.end() && !known->second.perUserWins && !choice.perUser;
        if (!chosenBefore && (known == record.sources.end() || later == Later::Unknown)){
            choice.warn = later == Later::Unknown;
            choice.note = bothKept(choice.perUser ? places.perUser : places.start, choice.perUser ? places.start : places.perUser,
                                   later == Later::Unknown ? "nothing tells which are the later ones" : "older ones");
        }
        return choice;
    }

    Choice chooseCompiled(const Places& places, const Record& record, const Snapshot& own, const std::set<std::string>& files){
        Choice choice;
        choice.perUser = true;
        const bool startIsGame = sameFolder(places.start, places.game);
        const Snapshot start = take(places.start, files);
        const Snapshot game = startIsGame || places.game.empty() ? Snapshot() : take(places.game, files);
        const bool settingsLookedFor = fs::exists(places.perUser / SETTINGS_MARKER);
        const auto worthTaking = [&](const Snapshot& from) { return from.slots || (from.settings && !own.settings && !settingsLookedFor); };

        // nothing of the player's here yet, and no folder was taken from before (a player who deleted
        // everything keeps nothing): what a prebuilt build saw
        if (!own.slots && record.sources.empty()){
            const bool fromStart = worthTaking(start), fromGame = worthTaking(game);
            if (!fromStart && !fromGame) return choice;
            const bool takeGame = fromGame && (!fromStart || laterSide(start, game, nullptr) == Later::PerUser);
            choice.adopt = takeGame ? places.game : places.start;
            choice.remember = choice.adopt;
            if (fromStart && fromGame && start.items != game.items){
                const fs::path& other = takeGame ? places.start : places.game;
                choice.warn = laterByContent(start, game) == Later::Unknown && laterByTime(start, game) == Later::Unknown;
                choice.note = "Saves: " + homeUtf8(other) + " has saves too, which stay as they are";
            }
            return choice;
        }

        const bool ownFolder = startIsGame || game.any();
        const fs::path& from = startIsGame || !game.any() ? places.start : places.game;
        const Snapshot& source = startIsGame || !game.any() ? start : game;
        if (!source.any()) return choice;
        const auto known = record.sources.find(homeKey(from));
        const SourceRecord* knownRecord = known == record.sources.end() ? nullptr : &known->second;
        if (!ownFolder && knownRecord) return choice;
        choice.remember = from;
        const Later later = laterSide(source, own, knownRecord);
        if (ownFolder && later == Later::Source && (source.slots || !own.slots) && (source.slots || knownRecord)){
            choice.adopt = from;
            choice.replace = own.any();
            return choice;
        }
        if (source.items == own.items || later == Later::PerUser) return choice;
        choice.warn = true;
        choice.note = bothKept(places.perUser, from, ownFolder ? "nothing tells which are the later ones" : "perhaps of another game");
        return choice;
    }

    // ---- copying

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

    bool renameInto(const fs::path& from, const fs::path& to, std::string& error){
        std::error_code ec;
        if (io::renameWithRetry(from, to, ec)) return true;
        error = "cannot rename " + homeUtf8(from) + ": " + ec.message();
        return false;
    }

    std::string freeReplacedName(const fs::path& perUser){
        std::error_code ec;
        for (int number = 1;; number++){
            const std::string name = REPLACED_PREFIX + std::to_string(number);
            if (!fs::exists(perUser / name, ec)) return name;
        }
    }

    // The source's slot files as the per-user folder's saves/, in one rename: a stop before it leaves
    // what was there. What was there goes into `replaced` (a folder of the per-user one), when there is any
    bool takeSlots(const fs::path& source, const Snapshot& from, const fs::path& perUser, const fs::path& replaced, std::string& error){
        std::error_code ec;
        const fs::path staging = perUser / STAGING, target = perUser / SAVES;
        fs::remove_all(staging, ec);
        for (const auto& [name, digest] : from.items){
            if (name.rfind("saves/", 0) != 0) continue;
            if (!copyInto(source / homePath(name), staging / homePath(name).filename(), error)){
                fs::remove_all(staging, ec);
                return false;
            }
        }
        if (fs::exists(target, ec) && !fs::remove(target, ec)){     // (removes an empty folder only)
            // (without `replaced`: files that are no readable slot)
            const fs::path to = (replaced.empty() ? perUser / freeReplacedName(perUser) : replaced) / SAVES;
            fs::create_directories(to.parent_path(), ec);
            if (!renameInto(target, to, error)){
                fs::remove_all(staging, ec);
                return false;
            }
            if (renameInto(staging, target, error)) return true;
            std::string back;
            renameInto(to, target, back);
            return false;
        }
        return renameInto(staging, target, error);
    }

    void rememberSource(Record& record, const Places& places, const fs::path& from, bool perUserWins){
        SourceRecord& entry = record.sources[homeKey(from)];
        entry.perUserWins = perUserWins;
        const std::set<std::string> own = ownFiles(places.perUser);
        std::error_code ec;
        for (const std::string& file : own)
            if (fs::is_regular_file(from / homePath(file), ec)) entry.files.insert(file);
        entry.source = take(from, entry.files).items;
        entry.own = take(places.perUser, own).items;
    }

    // Nothing was in the per-user folder
    bool adoptFirst(const Places& places, const fs::path& from, bool settingsToo, std::string& error){
        const Snapshot source = take(from);
        if (source.slots && !takeSlots(from, source, places.perUser, {}, error)) return false;
        std::error_code ec;
        return !settingsToo || !source.settings || fs::exists(places.perUser / SETTINGS, ec) ||
               copyInto(from / SETTINGS, places.perUser / SETTINGS, error);
    }

    // The source's data in place of what the per-user folder has, which moves to replaced-saves-N. The
    // record says it began, so a stop anywhere goes on at the next start (every step can be repeated)
    bool replaceWith(const Places& places, const fs::path& from, Record& record, std::string& error){
        std::set<std::string> files;
        if (const auto known = record.sources.find(homeKey(from)); known != record.sources.end()) files = known->second.files;
        const Snapshot source = take(from, files);
        if (record.replacingWith.empty()){
            record.replacingWith = homeKey(from);
            record.replacedInto = freeReplacedName(places.perUser);
            if (!writeRecord(places.perUser, record)){
                record.replacingWith.clear();
                error = "cannot write " + homeUtf8(places.perUser / RECORD_FILE);
                return false;
            }
        }
        const fs::path replaced = places.perUser / record.replacedInto;
        const Snapshot own = take(places.perUser, files);
        std::error_code ec;
        for (const auto& [name, digest] : source.items){
            if (name.rfind("saves/", 0) == 0) continue;
            const auto here = own.items.find(name);
            if (here != own.items.end() && here->second == digest) continue;
            const fs::path relative = homePath(name);
            if (here != own.items.end() && !fs::exists(replaced / relative, ec) &&
                !copyInto(places.perUser / relative, replaced / relative, error))
                return false;
            if (!copyInto(from / relative, places.perUser / relative, error)) return false;
        }
        const auto slotsOf = [](const Snapshot& of) {
            Items out;
            for (const auto& item : of.items) if (item.first.rfind("saves/", 0) == 0) out.insert(item);
            return out;
        };
        return !source.slots || slotsOf(source) == slotsOf(own) || takeSlots(from, source, places.perUser, replaced, error);
    }

    // A replacement the last start did not finish
    void finishReplacement(const Places& places, Record& record){
        if (record.replacingWith.empty()) return;
        const fs::path from = homePath(record.replacingWith);
        std::string error;
        std::error_code ec;
        if (take(from).any() && replaceWith(places, from, record, error)){
            rememberSource(record, places, from, true);
        } else {
            // the source is gone, or the copy fails again: what was here comes back, and the choice is made anew
            const fs::path aside = places.perUser / record.replacedInto / SAVES;
            if (!fs::exists(places.perUser / SAVES, ec) && fs::exists(aside, ec)) renameInto(aside, places.perUser / SAVES, error);
        }
        record.replacingWith.clear();
        record.replacedInto.clear();
        writeRecord(places.perUser, record);
    }

    // ---- the running game's folder

    struct Running {
        std::mutex mutex;
        fs::path perUser;
        std::string prefix;             // of an absolute path inside it
        std::vector<fs::path> sources;
        std::set<std::string> asked;
        Places places;
        Record record;
    };

    std::atomic<bool> lookElsewhere{false};

    Running& running(){
        // never destroyed: a file can be asked for during exit
        static Running* state = new Running();
        return *state;
    }

    void armRequests(const Places& places, const Record& record){
        Running& state = running();
        std::scoped_lock lock(state.mutex);
        state.places = places;
        state.record = record;
        state.perUser = places.perUser;
        state.prefix = homeUtf8(places.perUser) + "/";
        state.asked.clear();
        state.sources.clear();
        for (const fs::path& folder : {places.start, places.game}){
            if (folder.empty() || sameFolder(folder, places.perUser)) continue;
            // by its absolute path: the game may change its working directory
            const fs::path absolute = homePath(homeKey(folder));
            // a volume's root (what macOS starts an app in) is no folder a game wrote files into
            if (absolute == absolute.root_path()) continue;
            if (std::find(state.sources.begin(), state.sources.end(), absolute) == state.sources.end()) state.sources.push_back(absolute);
        }
        lookElsewhere.store(!state.sources.empty(), std::memory_order_release);
    }

    Choice choose(const Places& places, const Record& record){
        std::set<std::string> files = ownFiles(places.perUser);
        for (const auto& [key, source] : record.sources) files.insert(source.files.begin(), source.files.end());
        const Snapshot own = take(places.perUser, files);
        return places.method == Method::Compiled ? chooseCompiled(places, record, own, files) : choosePrebuilt(places, record, own, files);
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

std::filesystem::path inspect(const Places& places){
    if (!usable(places)) return places.start;
    std::error_code ec;
    if (places.method == Method::Compiled || !fs::is_directory(places.perUser, ec))
        return places.method == Method::Compiled ? places.perUser : places.start;
    return choose(places, readRecord(places.perUser)).perUser ? places.perUser : places.start;
}

std::filesystem::path open(const Places& places){
    lookElsewhere.store(false, std::memory_order_release);
    if (!usable(places)) return places.start;
    const bool compiled = places.method == Method::Compiled;
    std::error_code ec;
    if (compiled){
        fs::create_directories(places.perUser, ec);
        if (!fs::is_directory(places.perUser, ec)){
            Log::error("Cannot create the user data folder %s; saving next to the game instead", homeUtf8(places.perUser).c_str());
            return places.start;
        }
    } else if (!fs::is_directory(places.perUser, ec)){
        return places.start;
    }

    // two copies of the game starting at once; a volume without locks goes on
    io::ScopedFileLock lock(places.perUser / LOCK_FILE);
    Record record = readRecord(places.perUser);
    finishReplacement(places, record);
    const Choice choice = choose(places, record);
    if (!choice.note.empty()){
        if (choice.warn) Log::warn("%s", choice.note.c_str());
        else Log::print("%s", choice.note.c_str());
    }

    if (!choice.adopt.empty()){
        std::string error;
        const bool settingsToo = !fs::exists(places.perUser / SETTINGS_MARKER, ec);
        const bool taken = choice.replace ? replaceWith(places, choice.adopt, record, error)
                                          : adoptFirst(places, choice.adopt, settingsToo, error);
        if (!taken){
            // never a start without the progress there is: the old folder until a copy works
            Log::error("Saves: cannot copy the saves of %s to %s (%s); using them where they are, and trying again at the next start",
                       homeUtf8(choice.adopt).c_str(), homeUtf8(places.perUser).c_str(), error.c_str());
            return choice.adopt;
        }
        if (choice.replace)
            Log::print("Saves: %s has the later saves, copied to %s; the ones that were there are in %s", homeUtf8(choice.adopt).c_str(),
                       homeUtf8(places.perUser).c_str(), record.replacedInto.c_str());
        else
            Log::print("Saves: copied the saves of %s to %s", homeUtf8(choice.adopt).c_str(), homeUtf8(places.perUser).c_str());
        record.replacingWith.clear();
        record.replacedInto.clear();
    }
    if (!choice.remember.empty()){
        rememberSource(record, places, choice.remember, choice.perUser);
        writeRecord(places.perUser, record);
    }
    if (compiled && !fs::exists(places.perUser / SETTINGS_MARKER, ec))
        io::writeFileAtomic(places.perUser / SETTINGS_MARKER, "./UserSettings.xml of older builds was looked for once\n");
    if (!choice.perUser) return places.start;
    armRequests(places, record);
    return places.perUser;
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
    Places places;
    places.method = compiledId.empty() ? Method::Prebuilt : Method::Compiled;
    const std::string& id = compiledId.empty() ? platformConfig().userDataId : compiledId;
    // "." and ".." name no folder of the game's own
    if (id.find_first_not_of('.') == std::string::npos) return ".";
    const std::string folder = folderOf(id);
    if (folder.empty()) return ".";
    places.perUser = homePath(folder);
    places.game = homeGameFolder();
    const fs::path chosen = open(places);
    return chosen == places.perUser ? folder : homeUtf8(chosen);
}

std::filesystem::path requested(const std::string& relative, const std::filesystem::path& inDataFolder){
    if (!lookElsewhere.load(std::memory_order_acquire) || reservedName(relative)) return inDataFolder;
    Running& state = running();
    std::scoped_lock lock(state.mutex);
    if (state.asked.count(relative)) return inDataFolder;
    const fs::path name = homePath(relative);
    std::error_code ec;
    for (const fs::path& source : state.sources){
        const std::string key = homeUtf8(source);
        const auto known = state.record.sources.find(key);
        const auto settled = [&](const std::string& file) { return known != state.record.sources.end() && known->second.files.count(file) != 0; };
        std::vector<std::string> files;
        if (fs::is_regular_file(source / name, ec)) files.push_back(relative);
        else if (fs::is_directory(source / name, ec))
            // a folder the game lists: the files in it
            for (fs::directory_iterator it(source / name, ec), end; !ec && it != end; it.increment(ec)){
                std::error_code typeError;
                if (it->is_regular_file(typeError)) files.push_back(relative + "/" + homeUtf8(it->path().filename()));
            }
        std::set<std::string> copied;
        for (const std::string& file : files){
            const fs::path target = state.perUser / homePath(file);
            // settled: copied once (one the game deleted since stays deleted)
            if (settled(file) || state.asked.count(file)) continue;
            if (!fs::exists(target, ec)){
                std::string error;
                if (!copyInto(source / homePath(file), target, error)){
                    Log::error("Saves: cannot copy %s of %s to %s (%s); using it where it is", file.c_str(), key.c_str(),
                               homeUtf8(state.perUser).c_str(), error.c_str());
                    if (file == relative) return source / name;
                    continue;
                }
                Log::print("Saves: copied %s of %s to %s", file.c_str(), key.c_str(), homeUtf8(state.perUser).c_str());
            }
            copied.insert(file);
        }
        if (!copied.empty()){
            // only these files are settled: what the record says of the slots stays as it was
            const bool first = known == state.record.sources.end();
            SourceRecord& entry = state.record.sources[key];
            if (first){
                entry.source = take(source).items;
                // what this session changed already is not known: a digest no file has, so the per-user
                // side counts as changed
                entry.own["?"] = "?";
            }
            for (const std::string& file : copied){
                entry.files.insert(file);
                entry.source[file] = fileDigest(source / homePath(file));
                entry.own[file] = fileDigest(state.perUser / homePath(file));
            }
            state.asked.insert(copied.begin(), copied.end());
            writeRecord(state.perUser, state.record);
        }
        if (!files.empty()) break;
    }
    state.asked.insert(relative);
    return inDataFolder;
}

std::string requestedAbsolute(const std::string& systemPath){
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
    Running& state = running();
    std::scoped_lock lock(state.mutex);
    state.sources.clear();
    state.asked.clear();
    state.record = Record();
}

}
