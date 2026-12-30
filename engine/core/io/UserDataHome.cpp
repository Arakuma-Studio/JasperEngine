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
    // the copy of the other folder's slots: being made, and complete (open() goes on from it)
    constexpr const char* INCOMING = ".saves-incoming";
    constexpr const char* READY = ".saves-ready";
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

    // What tells two versions of a slot file apart: its size and its end, which holds its checksum
    std::string slotDigest(const fs::path& file){
        constexpr uint64_t END_BYTES = 256;
        std::error_code ec;
        const uint64_t size = fs::file_size(file, ec);
        std::ifstream in(file, std::ios::binary);
        if (ec || !in) return "unreadable";
        std::string bytes(static_cast<size_t>(std::min(size, END_BYTES)), '\0');
        in.seekg(static_cast<std::streamoff>(size - bytes.size()));
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!in) return "unreadable";
        return std::to_string(size) + "-" + homeHex(hashContent64(bytes.data(), bytes.size(), 0));
    }

    using Slots = std::map<std::string, std::string>;   // file name in saves/ -> digest

    // The player's data in a folder
    struct Side {
        Slots slots;                    // empty when no slot's header reads
        bool settings = false;
        bool unproven = false;          // slots left out: nothing in them says they are this game's
        // The newest time in a slot's header, and whether the times can be believed: every slot has one,
        // none is from before the engine had slots nor from tomorrow, and no generation is older than the
        // one before it (a clock that was set back)
        int64_t newestMs = 0;
        bool timesSound = false;
    };

    int64_t nowMs(){
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

    // With `provenId`, only the slots that name that game (a folder other games may save in too)
    Side look(const fs::path& folder, const std::string* provenId = nullptr){
        constexpr int64_t FIRST_SLOTS_MS = 1767225600000;   // 2026-01-01
        constexpr int64_t DAY_MS = 24ll * 3600 * 1000;
        Side out;
        std::error_code ec;
        std::map<std::string, std::map<uint64_t, int64_t>> times;
        bool sound = true, readable = false;
        for (fs::directory_iterator it(folder / SAVES, ec), end; !ec && it != end; it.increment(ec)){
            const std::string name = homeUtf8(it->path().filename());
            std::string slot;
            uint64_t generation = 0;
            bool corrupt = false;
            std::error_code typeError;
            if (!savegame::parseSlotFileName(name, slot, generation, corrupt) || !it->is_regular_file(typeError)) continue;
            std::string head(savegame::MAX_HEADER_BYTES, '\0');
            std::ifstream in(it->path(), std::ios::binary);
            in.read(head.data(), static_cast<std::streamsize>(head.size()));
            head.resize(static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0)));
            savegame::SaveFile header;
            savegame::SaveError error;
            const bool parsed = !corrupt && savegame::parseSaveHeader(head, header, error);
            // a newer engine's file is a save this one cannot date; a damaged one is no save
            const bool newer = !corrupt && !parsed && error.code == savegame::SaveErrorCode::NewerFormat;
            if (provenId){
                savegame::SaveMetadata metadata;
                std::string game;
                if (parsed && savegame::splitMetadata(header.metadata, metadata)) savegame::readString(metadata.game, game);
                if (game.empty() || game != *provenId){
                    out.unproven = out.unproven || parsed || newer;
                    continue;
                }
            }
            out.slots[name] = slotDigest(it->path());
            readable = readable || parsed || newer;
            if (newer) sound = false;
            if (parsed) times[slot][generation] = header.savedAtMs;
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
        out.timesSound = sound && readable;
        // damaged files alone are nothing to go by
        if (!readable) out.slots.clear();
        out.settings = fs::is_regular_file(folder / SETTINGS, ec);
        return out;
    }

    // Names below data:// the engine writes, and those of a build's own content, which a start folder
    // that is the game's folder holds too: never a file the game saved. In saves/ only the slots are the
    // engine's: a game may well keep data://saves/slot1.json
    bool reservedName(const std::string& relative){
        static const std::set<std::string> names = {
            SETTINGS, "UserSettings.xml.corrupt", "logs", "crash", "bundles", ".cache", "shadercache", "pipelinecache",
            ".jasper-test-runs", ".jasper-test-results", INCOMING, READY, LOCK_FILE, RECORD_FILE, SETTINGS_MARKER,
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
        return first.empty() || first == "." || first == ".." || names.count(first) || first.rfind(REPLACED_PREFIX, 0) == 0;
    }

    // The files the game wrote itself below `folder` of `root`, by their path below `root`, until `visit`
    // returns false
    template<typename Visit>
    void eachOwnFile(const fs::path& root, const fs::path& folder, Visit&& visit){
        std::error_code ec;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)){
            const std::string relative = homeUtf8(it->path().lexically_relative(root));
            std::error_code typeError;
            if (reservedName(relative)){
                if (it->is_directory(typeError)) it.disable_recursion_pending();
            } else if (it->is_regular_file(typeError) && !visit(relative)) return;
        }
    }

    // ---- the record

    enum class Chosen { No, Start, PerUser };

    // One start folder: which side data:// was when both could have been it, and what each held then
    struct SourceRecord {
        Chosen chosen = Chosen::No;
        Slots source, own;
        std::set<std::string> files;    // the game's own files that were looked for there: never copied again
    };

    using Record = std::map<std::string, SourceRecord>;     // by homeKey

    Record readRecord(const fs::path& perUser){
        Record out;
        std::string text;
        if (!homeRead(perUser / RECORD_FILE, text)) return out;
        const nlohmann::json in = nlohmann::json::parse(text, nullptr, false);
        if (!in.is_object()) return out;
        try {
            const nlohmann::json sources = in.value("sources", nlohmann::json::object());
            for (const auto& [key, value] : sources.items()){
                SourceRecord source;
                const std::string chosen = value.value("chosen", std::string());
                source.chosen = chosen == "user" ? Chosen::PerUser : chosen == "start" ? Chosen::Start : Chosen::No;
                source.source = value.value("source", Slots());
                source.own = value.value("own", Slots());
                source.files = value.value("files", std::set<std::string>());
                out[key] = std::move(source);
            }
        } catch (const nlohmann::json::exception&) {
            return Record();
        }
        return out;
    }

    void writeRecord(const fs::path& perUser, const Record& record){
        nlohmann::json sources = nlohmann::json::object();
        for (const auto& [key, source] : record){
            sources[key] = {{"source", source.source}, {"own", source.own}, {"files", source.files}};
            if (source.chosen != Chosen::No) sources[key]["chosen"] = source.chosen == Chosen::PerUser ? "user" : "start";
        }
        const nlohmann::json out = {{"version", 1}, {"sources", sources}};
        // (a path that is not UTF-8 is written with replacement characters, and then matches no folder)
        io::AtomicWriteOptions options;
        options.skipIfUnchanged = true;
        const io::WriteResult written = io::writeFileAtomic(
            perUser / RECORD_FILE, out.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n", options);
        if (!written.ok()) say(Level::Warning, "Saves: " + written.message);
    }

    // ---- the choice

    // Every slot file of `part` is in `whole` as it is: `whole` came after it
    bool holdsAll(const Side& whole, const Side& part){
        return std::all_of(part.slots.begin(), part.slots.end(), [&](const auto& slot) {
            const auto found = whole.slots.find(slot.first);
            return found != whole.slots.end() && found->second == slot.second;
        });
    }

    enum class Later { First, Second, Unknown };

    Later laterByTime(const Side& first, const Side& second){
        if (!first.timesSound || !second.timesSound || first.newestMs == second.newestMs) return Later::Unknown;
        return first.newestMs > second.newestMs ? Later::First : Later::Second;
    }

    struct Choice {
        bool perUser = false;
        // copy these slots of this folder into the per-user folder first
        fs::path adopt;
        Slots adopted;
        // the start folders whose choice is settled, and how
        std::vector<std::pair<fs::path, Chosen>> remember;
        std::vector<std::pair<Level, std::string>> notes;
    };

    std::string otherStays(const fs::path& used, const fs::path& other, const char* why){
        return "Saves: using " + homeUtf8(used) + "; " + homeUtf8(other) + " has saves too (" + why + "), which stay as they are";
    }

    const SourceRecord& recordOf(const Record& record, const fs::path& folder){
        static const SourceRecord none;
        const auto found = record.find(homeKey(folder));
        return found == record.end() ? none : found->second;
    }

    // Reading only: a wrong answer here hides saves, and never replaces any
    Choice choosePrebuilt(const Places& places, const Record& record){
        Choice choice;
        const SourceRecord& known = recordOf(record, places.start);
        const bool gameFolder = sameFolder(places.start, places.game);
        const Side source = look(places.start, gameFolder ? nullptr : &places.id);
        if (known.chosen == Chosen::PerUser){
            choice.perUser = true;
            if (gameFolder && source.slots != known.source && !source.slots.empty())
                choice.notes.emplace_back(Level::Info, otherStays(places.perUser, places.start, "changed since the game moved here"));
            return choice;
        }
        const Side own = look(places.perUser);
        const auto settle = [&](Chosen side) {
            choice.perUser = side == Chosen::PerUser;
            choice.remember.emplace_back(places.start, side);
        };
        if (known.chosen == Chosen::Start){
            // a compiled build took them over, or saved since and nobody here
            if ((!source.slots.empty() && holdsAll(own, source)) || (own.slots != known.own && source.slots == known.source)) settle(Chosen::PerUser);
            return choice;
        }
        if (own.slots.empty()){
            // a game without slots: its settings and files. Two versions of one have no time inside
            if (!source.slots.empty() || source.unproven) return choice;
            bool something = own.settings, both = own.settings && source.settings;
            std::error_code ec;
            eachOwnFile(places.perUser, places.perUser, [&](const std::string& file) {
                something = true;
                both = both || fs::exists(places.start / homePath(file), ec);
                return !both;
            });
            if (both) choice.notes.emplace_back(Level::Warning, otherStays(places.start, places.perUser, "nothing tells which are the later ones"));
            else if (something) settle(Chosen::PerUser);
            return choice;
        }
        if (source.unproven){
            choice.notes.emplace_back(Level::Info, otherStays(places.start, places.perUser, "those of the start folder may be another game's"));
            return choice;
        }
        if (holdsAll(own, source)){
            settle(Chosen::PerUser);
            return choice;
        }
        const Later later = holdsAll(source, own) ? Later::First : laterByTime(source, own);
        if (later == Later::Unknown){
            // not remembered: this is no choice a compiled build may act on
            choice.notes.emplace_back(Level::Warning, otherStays(places.start, places.perUser, "nothing tells which are the later ones"));
            return choice;
        }
        settle(later == Later::First ? Chosen::Start : Chosen::PerUser);
        choice.notes.emplace_back(Level::Info, otherStays(later == Later::First ? places.start : places.perUser,
                                                          later == Later::First ? places.perUser : places.start, "older ones"));
        return choice;
    }

    Choice chooseCompiled(const Places& places, const Record& record){
        Choice choice;
        choice.perUser = true;
        const bool startIsGame = sameFolder(places.start, places.game);
        const Side start = look(places.start, startIsGame ? nullptr : &places.id);
        const Side game = startIsGame ? start : places.game.empty() ? Side() : look(places.game);
        if (!startIsGame && start.unproven)
            choice.notes.emplace_back(Level::Info, "Saves: " + homeUtf8(places.start) + " has saves nothing says are this game's: left alone");
        const SourceRecord& knownGame = recordOf(record, places.game);
        if (start.slots.empty() && game.slots.empty() && (knownGame.chosen != Chosen::No || places.game.empty())) return choice;

        const Side own = look(places.perUser);
        const auto adopt = [&](const fs::path& folder, const Side& side) {
            choice.adopt = folder;
            choice.adopted = side.slots;
            choice.remember.emplace_back(folder, Chosen::PerUser);
        };
        if (own.slots.empty()){
            // (a folder that is settled is not taken again: a player who deleted everything keeps nothing)
            const bool fromStart = !start.slots.empty() && recordOf(record, places.start).chosen != Chosen::PerUser;
            const bool fromGame = !startIsGame && !game.slots.empty() && knownGame.chosen != Chosen::PerUser;
            if (fromStart && fromGame){
                const bool takeGame = laterByTime(start, game) == Later::Second;
                adopt(takeGame ? places.game : places.start, takeGame ? game : start);
                const fs::path& other = takeGame ? places.start : places.game;
                choice.remember.emplace_back(other, Chosen::PerUser);
                if (start.slots != game.slots) choice.notes.emplace_back(Level::Warning, otherStays(places.perUser, other, "from another start folder"));
            } else if (fromStart) adopt(places.start, start);
            else if (fromGame) adopt(places.game, game);
            return choice;
        }
        if (places.game.empty()) return choice;
        // (nothing there counts too: saves that appear in the game's folder later came with a copy of it)
        if (holdsAll(own, game)){
            if (knownGame.chosen != Chosen::PerUser) choice.remember.emplace_back(places.game, Chosen::PerUser);
            return choice;
        }
        // The one case that replaces saves: a prebuilt build of this engine chose the game's folder, it
        // was saved in since, and here nobody saved. Never by a time: a copy of the game can bring
        // somebody else's saves in its folder
        if (knownGame.chosen == Chosen::Start && game.slots != knownGame.source && own.slots == knownGame.own){
            adopt(places.game, game);
            return choice;
        }
        if (knownGame.chosen == Chosen::No || game.slots != knownGame.source)
            choice.notes.emplace_back(Level::Warning, otherStays(places.perUser, places.game, "nothing proves they are later ones"));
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

    fs::path freeReplacedFolder(const fs::path& perUser){
        std::error_code ec;
        for (int number = 1;; number++){
            const fs::path folder = perUser / (REPLACED_PREFIX + std::to_string(number));
            if (!fs::exists(folder, ec)) return folder;
        }
    }

    // A start that was cut off between the two renames of takeSaves: the new saves/ is complete
    void finishTaking(const fs::path& perUser){
        std::error_code ec;
        const fs::path ready = perUser / READY;
        if (!fs::exists(ready, ec)) return;
        std::string error;
        // before the first of them, nothing happened yet, and the choice is made anew
        if (fs::exists(perUser / SAVES, ec)) fs::remove_all(ready, ec);
        else if (!renameInto(ready, perUser / SAVES, error)) say(Level::Error, "Saves: " + error);
    }

    // The other folder's slots, and the settings when they are wanted, become the per-user folder's. What
    // was there goes to `replaced`; the files the game keeps in saves/ itself stay in it
    bool takeSaves(const Choice& choice, const fs::path& perUser, const fs::path& replaced, bool settings, std::string& error){
        std::error_code ec;
        if (settings){
            if (fs::exists(perUser / SETTINGS, ec) && !copyInto(perUser / SETTINGS, replaced / SETTINGS, error)) return false;
            if (!copyInto(choice.adopt / SETTINGS, perUser / SETTINGS, error)) return false;
        }
        const fs::path incoming = perUser / INCOMING, ready = perUser / READY, target = perUser / SAVES;
        fs::remove_all(incoming, ec);
        bool good = true;
        for (const auto& [name, digest] : choice.adopted)
            good = good && copyInto(choice.adopt / SAVES / homePath(name), incoming / homePath(name), error);
        eachOwnFile(perUser, target, [&](const std::string& file) {
            const fs::path below = homePath(file).lexically_relative(SAVES);
            return good = good && copyInto(target / below, incoming / below, error);
        });
        if (!good || !renameInto(incoming, ready, error)){
            fs::remove_all(incoming, ec);
            return false;
        }
        // (remove takes an empty folder only)
        if (fs::exists(target, ec) && !fs::remove(target, ec)){
            fs::create_directories(replaced, ec);
            if (!renameInto(target, replaced / SAVES, error)){
                fs::remove_all(ready, ec);
                return false;
            }
        }
        if (renameInto(ready, target, error)) return true;
        std::string back;
        if (fs::exists(replaced / SAVES, ec) && renameInto(replaced / SAVES, target, back)) fs::remove_all(ready, ec);
        return false;
    }

    // A compiled game's first start: the settings alone, once, whatever became of the slots. Returns the
    // folder they came from
    fs::path takeSettingsOnce(const Places& places, const fs::path& adopted){
        std::error_code ec;
        fs::path taken;
        if (fs::exists(places.perUser / SETTINGS_MARKER, ec)) return taken;
        for (const fs::path& from : {adopted, places.start, places.game}){
            if (from.empty() || fs::exists(places.perUser / SETTINGS, ec) || !fs::is_regular_file(from / SETTINGS, ec)) continue;
            std::string error;
            if (!copyInto(from / SETTINGS, places.perUser / SETTINGS, error)){
                say(Level::Error, "UserSettings: " + error + "; trying again at the next start");
                return taken;
            }
            say(Level::Info, "UserSettings: copied those of " + homeUtf8(from) + " to " + homeUtf8(places.perUser));
            taken = from;
        }
        io::writeFileAtomic(places.perUser / SETTINGS_MARKER, "./UserSettings.xml of older builds was looked for once\n");
        return taken;
    }

    // ---- the running game's folder

    struct Running {
        std::mutex mutex;
        fs::path perUser;
        std::string prefix;             // of an absolute path inside it
        fs::path source;                // the game's own folder, when it is another
        std::string sourceKey;
        std::set<std::string> asked;
        Record record;
    };

    std::atomic<bool> lookElsewhere{false};

    Running& running(){
        // never destroyed: a file can be asked for during exit
        static Running* state = new Running();
        return *state;
    }

    // The game's own files are followed from its own folder only: nothing in a file of another start
    // folder says which game wrote it
    void armRequests(const Places& places, const Record& record){
        if (places.game.empty() || sameFolder(places.game, places.perUser)) return;
        Running& state = running();
        std::scoped_lock lock(state.mutex);
        state.record = record;
        state.perUser = places.perUser;
        state.prefix = homeUtf8(places.perUser) + "/";
        state.asked.clear();
        // by its absolute path: the game may change its working directory
        state.sourceKey = homeKey(places.game);
        state.source = homePath(state.sourceKey);
        lookElsewhere.store(true, std::memory_order_release);
    }

    bool usable(const Places& places){
        return !places.perUser.empty() && !sameFolder(places.start, places.perUser);
    }

    // Whether a game of this engine saved there: a name alone can be another program's folder
    bool engineFolder(const fs::path& perUser){
        std::error_code ec;
        return fs::exists(perUser / SETTINGS_MARKER, ec) || fs::exists(perUser / RECORD_FILE, ec);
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
    if (!usable(places)) return places.start;
    if (places.method == Method::Compiled) return places.perUser;
    return engineFolder(places.perUser) && choosePrebuilt(places, readRecord(places.perUser)).perUser ? places.perUser : places.start;
}

std::filesystem::path open(const Places& places){
    lookElsewhere.store(false, std::memory_order_release);
    if (!usable(places)) return places.start;
    const bool compiled = places.method == Method::Compiled;
    std::error_code ec;
    if (compiled){
        fs::create_directories(places.perUser, ec);
        if (!fs::is_directory(places.perUser, ec)){
            say(Level::Error, "Cannot create the user data folder " + homeUtf8(places.perUser) + "; saving next to the game instead");
            return places.start;
        }
    } else if (!engineFolder(places.perUser)){
        return places.start;
    }

    // two copies of the game starting at once; a volume without locks goes on
    io::ScopedFileLock lock(places.perUser / LOCK_FILE);
    finishTaking(places.perUser);
    Record record = readRecord(places.perUser);
    Choice choice = compiled ? chooseCompiled(places, record) : choosePrebuilt(places, record);
    for (const auto& [level, text] : choice.notes) say(level, text);

    if (!choice.adopt.empty()){
        const fs::path replaced = freeReplacedFolder(places.perUser);
        // replacing: the settings go with the slots
        const bool settings = recordOf(record, choice.adopt).chosen == Chosen::Start && fs::is_regular_file(choice.adopt / SETTINGS, ec);
        std::string error;
        if (!takeSaves(choice, places.perUser, replaced, settings, error)){
            // never a start without the progress there is: the old folder until a copy works
            say(Level::Error, "Saves: cannot copy the saves of " + homeUtf8(choice.adopt) + " to " + homeUtf8(places.perUser) + " (" + error +
                              "); using them where they are, and trying again at the next start");
            return choice.adopt;
        }
        say(Level::Info, "Saves: copied the saves of " + homeUtf8(choice.adopt) + " to " + homeUtf8(places.perUser) +
                         (fs::exists(replaced, ec) ? "; what was there is in " + homeUtf8(replaced.filename()) : std::string()));
    }
    const auto lookAt = [&](const fs::path& folder) { return look(folder, sameFolder(folder, places.game) ? nullptr : &places.id); };
    if (const fs::path from = compiled ? takeSettingsOnce(places, choice.adopt) : fs::path(); !from.empty())
        // (a game without slots moved with them)
        if (const Side side = lookAt(from); side.slots.empty() && !side.unproven) choice.remember.emplace_back(from, Chosen::PerUser);
    for (const auto& [folder, chosen] : choice.remember){
        SourceRecord& entry = record[homeKey(folder)];
        entry.chosen = chosen;
        entry.source = lookAt(folder).slots;
        entry.own = look(places.perUser).slots;
    }
    if (!choice.remember.empty()) writeRecord(places.perUser, record);
    if (!choice.perUser) return places.start;
    armRequests(places, record);
    return places.perUser;
}

bool isPlayerData(const std::string& name){
    return name == SAVES || name == SETTINGS || name == INCOMING || name == READY || name.rfind(".jasperengine-", 0) == 0 ||
           name.rfind(REPLACED_PREFIX, 0) == 0;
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

namespace {

    fs::path requestedLocked(Running& state, const std::string& relative, const fs::path& inDataFolder){
        if (!state.asked.insert(relative).second) return inDataFolder;
        std::error_code ec;
        const fs::path named = state.source / homePath(relative);
        std::vector<std::string> files;
        if (fs::is_regular_file(named, ec)) files.push_back(relative);
        // a folder the game lists: everything of its own in it
        else if (fs::is_directory(named, ec)) eachOwnFile(state.source, named, [&](const std::string& file) {
            files.push_back(file);
            return true;
        });
        SourceRecord entry;
        if (const auto known = state.record.find(state.sourceKey); known != state.record.end()) entry = known->second;
        const size_t settled = entry.files.size();
        fs::path used = inDataFolder;
        for (const std::string& file : files){
            // looked for once: one the game deleted since stays deleted
            if (entry.files.count(file)) continue;
            const fs::path target = state.perUser / homePath(file);
            if (!fs::exists(target, ec)){
                std::string error;
                if (!copyInto(state.source / homePath(file), target, error)){
                    say(Level::Error, "Saves: cannot copy " + file + " of " + state.sourceKey + " to " + homeUtf8(state.perUser) + " (" + error +
                                      "); trying again at the next start");
                    if (file == relative) used = named;
                    continue;
                }
                say(Level::Info, "Saves: copied " + file + " of " + state.sourceKey + " to " + homeUtf8(state.perUser));
            }
            entry.files.insert(file);
        }
        if (entry.files.size() == settled) return used;
        // the game's files are here now: so is the game, unless there are slots nothing decided about
        if (entry.chosen == Chosen::No && look(state.source).slots.empty()) entry.chosen = Chosen::PerUser;
        state.record[state.sourceKey] = std::move(entry);
        writeRecord(state.perUser, state.record);
        return used;
    }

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
    Running& state = running();
    std::scoped_lock lock(state.mutex);
    state.asked.clear();
    state.record = Record();
}

}
