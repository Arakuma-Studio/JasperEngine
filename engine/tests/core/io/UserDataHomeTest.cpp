// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Where a compiled desktop game's data:// is, and how it finds the saves of the game's prebuilt builds
// (io/UserDataHome.h, docs/saved-data.md): real files in a temporary folder.

#include "Log.h"
#include "PlatformConfig.h"
#include "io/AtomicFile.h"
#include "io/UserDataHome.h"
#include "io/watch/SharedFileReader.h"
#include "jobs/JobSystem.h"
#include "player/PlayerConfig.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"

#include "LogCapture.h"
#include "TestSystem.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace io_UserDataHomeTest_cpp {

using namespace jasperengine;
using jasperengine::test::LogCapture;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

namespace {

    int64_t wallMs(){
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

    // `game`: the id the slot names; none in those of older engines
    std::string slotBytes(uint64_t generation, uint32_t progress, int64_t savedAtMs, const std::string& game = ""){
        savegame::SaveFile file;
        file.generation = generation;
        file.savedAtMs = savedAtMs;
        file.dataVersion = progress;
        savegame::SaveMetadata metadata;
        if (!game.empty()) savegame::appendString(metadata.game, game);
        file.metadata = savegame::buildMetadata(metadata);
        return savegame::buildSaveFile(file);
    }

    // The progress a build of the game shows, by where it keeps it
    struct Progress {
        uint32_t slot = 0, settings = 0;

        bool atLeast(const Progress& other) const { return slot >= other.slot && settings >= other.settings; }
    };

    std::ostream& operator<<(std::ostream& out, const Progress& p){
        return out << p.slot << "/" << p.settings;
    }

    constexpr unsigned SLOT = 1, SETTINGS = 2;
    constexpr const char* ID = "My_20Game";

    struct Killed {};

    // What the engine's file steps ("open", "write", "sync", "rename") do from now on
    using Fault = std::function<bool(std::string_view step, const fs::path& path)>;

    // While it lives, a step for which `fault` is true fails, or it throws Killed
    class Faults {
    public:
        explicit Faults(Fault fault){
            io::setAtomicFileFaultInjector([fault = std::move(fault)](std::string_view step, const fs::path& path) {
                return fault(step, path) ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
            });
        }
        ~Faults(){ io::setAtomicFileFaultInjector(nullptr); }
    };

    // While it lives, the reads of a file for which `fault` is true fail
    class ReadFaults {
    public:
        explicit ReadFaults(ReadFaultInjector fault){ setReadFaultInjector(std::move(fault)); }
        ~ReadFaults(){ setReadFaultInjector(nullptr); }
    };

    bool namedLike(const fs::path& path, const char* part){ return path.filename().string().find(part) != std::string::npos; }

    // One player's computer, and a game whose builds are started one after the other: 'p' and 'c' are
    // prebuilt and compiled builds of this engine, 'P' and 'C' of the ones before it
    class HomeWorld {
    public:
        HomeWorld(){ fs::create_directories(game); }
        ~HomeWorld(){ userdata::report(); }

        const fs::path& startFolder() const { return start.empty() ? game : start; }

        // Every file on the computer but the engine's own notes and half-made copies
        std::map<std::string, std::string> disk() const {
            std::map<std::string, std::string> out;
            for (const auto& entry : fs::recursive_directory_iterator(dir.path()))
                if (entry.is_regular_file() && entry.path().generic_string().find("/.jasperengine-") == std::string::npos)
                    out[entry.path().string()] = TestTempDir::read(entry.path());
            return out;
        }

        // Starts the build; no start changes or deletes a file that is there
        fs::path folderFor(char build){
            if (build == 'c'){
                userdata::Places places;
                places.id = ID;
                places.perUser = user;
                places.start = startFolder();
                places.game = game;
                const auto before = disk();
                const fs::path folder = userdata::open(places);
                userdata::report();
                const auto after = disk();
                EXPECT_TRUE(std::includes(after.begin(), after.end(), before.begin(), before.end()));
                return folder;
            }
            if (build != 'C') return startFolder();
            // before this engine: the settings alone, once
            fs::create_directories(user);
            if (!fs::exists(user / userdata::SETTINGS_MARKER)){
                if (fs::exists(startFolder() / "UserSettings.xml") && !fs::exists(user / "UserSettings.xml"))
                    fs::copy_file(startFolder() / "UserSettings.xml", user / "UserSettings.xml");
                TestTempDir::write(user / userdata::SETTINGS_MARKER, "x");
            }
            return user;
        }

        Progress progressIn(const fs::path& folder) const {
            const fs::path settings = folder / "UserSettings.xml";
            uint64_t generation = 0;
            return {newest(folder, generation), fs::exists(settings) ? static_cast<uint32_t>(std::stoul(TestTempDir::read(settings))) : 0u};
        }

        void putSlot(const fs::path& folder, uint64_t generation, uint32_t progress, const std::string& id = "", const char* slot = "hero-1"){
            TestTempDir::write(folder / "saves" / savegame::slotFileName(slot, generation), slotBytes(generation, progress, wallMs(), id));
        }

        // Starts the build, returns the progress it shows (of the slot "hero-1"), and makes some more
        Progress play(char build, unsigned writes = SLOT){
            const fs::path folder = folderFor(build);
            const Progress seen = progressIn(folder);
            last++;
            if (writes & SLOT){
                uint64_t generation = 0;
                newest(folder, generation);
                putSlot(folder, generation + 1, last, build == 'p' || build == 'c' ? ID : "");
            }
            if (writes & SETTINGS) TestTempDir::write(folder / "UserSettings.xml", std::to_string(last));
            return seen;
        }

        // The player deletes the slot and begins again: its first generation has the number of an old one
        void beginAgain(const fs::path& folder, uint32_t progress){
            for (uint64_t generation = 1; generation <= 9; generation++) fs::remove(folder / "saves" / savegame::slotFileName("hero-1", generation));
            putSlot(folder, 1, progress, ID);
        }

        // Copies on their way that a start left behind
        std::vector<fs::path> leftOver() const {
            std::vector<fs::path> out;
            std::error_code ec;
            for (fs::directory_iterator it(user, ec), end; !ec && it != end; it.increment(ec))
                if (it->path().filename().string().rfind(userdata::INCOMING, 0) == 0) out.push_back(it->path());
            return out;
        }

        TestTempDir dir{"userdatahome"};
        fs::path user = dir / "home/My_20Game";
        fs::path game = dir / "game";
        fs::path start;                 // empty: the game's folder
        uint32_t last = 0;

    private:
        uint32_t newest(const fs::path& folder, uint64_t& best) const {
            uint32_t progress = 0;
            std::error_code ec;
            for (fs::directory_iterator it(folder / "saves", ec), end; !ec && it != end; it.increment(ec)){
                std::string slot;
                uint64_t generation = 0;
                bool corrupt = false;
                if (!savegame::parseSlotFileName(it->path().filename().string(), slot, generation, corrupt) || corrupt ||
                    slot != "hero-1" || !it->is_regular_file()) continue;
                savegame::SaveFile file;
                savegame::SaveError error;
                if (generation <= best || !savegame::parseSaveFile(TestTempDir::read(it->path()), file, error)) continue;
                best = generation;
                progress = file.dataVersion;
            }
            return progress;
        }
    };

    std::vector<std::string> buildOrders(const std::string& builds, size_t length){
        std::vector<std::string> out = {""};
        for (size_t i = 0; i < length; i++){
            std::vector<std::string> longer;
            for (const std::string& order : out)
                for (char build : builds) longer.push_back(order + build);
            out = std::move(longer);
        }
        return out;
    }

}

// Whatever ran before, a prebuilt build has exactly the progress it would have had with the engine before this
// one, and a compiled one at least that
TEST(UserDataHome, NoOrderOfBuildsShowsLessThanBefore){
    for (const std::string& order : buildOrders("pcPC", 3)){
        for (const std::vector<unsigned>& writes : {std::vector<unsigned>{SLOT | SETTINGS, SLOT | SETTINGS, SLOT}, {SETTINGS, SLOT, SETTINGS}}){
            HomeWorld world, before;
            for (size_t i = 0; i < order.size(); i++){
                const bool prebuilt = order[i] == 'p' || order[i] == 'P';
                const Progress sameFiles = world.progressIn(prebuilt ? world.game : world.user);
                const Progress seen = world.play(order[i], writes[i]);
                const Progress then = before.play(prebuilt ? 'P' : 'C', writes[i]);
                EXPECT_TRUE(seen.atLeast(sameFiles)) << order.substr(0, i + 1) << ": " << seen << ", the files say " << sameFiles;
                EXPECT_TRUE(seen.atLeast(then) && (!prebuilt || then.atLeast(seen)))
                    << order.substr(0, i + 1) << ": " << seen << ", the older engine " << then;
            }
        }
    }
}

// The change this is for: prebuilt releases, then the first compiled ones
TEST(UserDataHome, ACompiledBuildGoesOnWhereThePrebuiltOnesWere){
    for (const std::string& first : buildOrders("pP", 2)){
        HomeWorld world;
        for (const char build : first + "ccCc"){
            const uint32_t last = world.last;
            const Progress seen = world.play(build, SLOT | SETTINGS);
            EXPECT_TRUE(seen.atLeast({last, last})) << first << ", then " << build << ": " << seen;
        }
    }
}

// Once the per-user folder has a saves/, in any form, nothing is copied to it, nor after it is gone
TEST(UserDataHome, ASavesFolderThatIsThereIsNeverFilled){
    for (const char* form : {"slots", "an empty folder", "a file", "a link", "a link that leads nowhere"}){
        HomeWorld world;
        world.play('P');
        world.play('P');
        const fs::path saves = world.user / "saves", drive = world.dir / "drive";
        fs::create_directories(world.user);
        fs::create_directories(drive);
        std::error_code ec;
        if (form == std::string("slots")) world.putSlot(world.user, 1, 1, ID);
        else if (form == std::string("an empty folder")) fs::create_directories(saves);
        else if (form == std::string("a file")) TestTempDir::write(saves, "no folder");
        else fs::create_directory_symlink(form == std::string("a link") ? drive : world.dir / "unplugged", saves, ec);
        if (ec) continue;       // (Windows without the right to make a link)
        const uint32_t own = world.progressIn(world.user).slot;
        const fs::file_type type = fs::symlink_status(saves).type();
        EXPECT_EQ(world.folderFor('c'), world.user) << form;
        EXPECT_EQ(world.progressIn(world.user).slot, own) << form;
        EXPECT_EQ(fs::symlink_status(saves).type(), type) << form;
        EXPECT_TRUE(fs::is_empty(drive)) << form;
        fs::remove_all(saves);
        EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 0u) << form << ": the player deleted all of it";
        EXPECT_FALSE(fs::exists(saves)) << form;
    }
}

// Of the slots of a start folder that is not the game's own (a home folder, which other games save in too)
// only those that name this game are copied, and of the game's own none that name another
TEST(UserDataHome, OnlyThisGamesSlotsAreCopied){
    HomeWorld world;
    world.start = world.dir / "elsewhere";
    world.play('p');
    world.putSlot(world.start, 9, 500, "Another_20Game", "other-1");
    world.putSlot(world.start, 9, 600, "", "other-2");
    const LogCapture log;
    EXPECT_EQ(world.play('c').slot, 1u);
    EXPECT_TRUE(log.contains("nothing says are this game's"));
    EXPECT_FALSE(fs::exists(world.user / "saves/other-1.g9.jsave"));
    EXPECT_FALSE(fs::exists(world.user / "saves/other-2.g9.jsave"));

    HomeWorld old;
    old.start = old.dir / "elsewhere";
    old.play('P');
    EXPECT_EQ(old.play('c').slot, 0u);
    EXPECT_EQ(old.play('p').slot, 1u);

    HomeWorld shared;
    shared.putSlot(shared.game, 9, 900, "Another_20Game", "other");
    EXPECT_EQ(shared.progressIn(shared.folderFor('c')).slot, 0u);
    shared.play('P');
    EXPECT_FALSE(fs::exists(shared.user / "saves"));
    EXPECT_EQ(shared.play('c').slot, 1u);
    EXPECT_FALSE(fs::exists(shared.user / "saves/other.g9.jsave"));
}

// A compiled build started from another folder still finds what is in the game's; the start folder comes first
TEST(UserDataHome, TheGameFolderIsLookedInToo){
    for (const bool both : {false, true}){
        HomeWorld world;
        world.play('P');
        world.start = world.dir / "elsewhere";
        fs::create_directories(world.start);
        if (both) world.play('p');
        EXPECT_EQ(world.play('c').slot, both ? 2u : 1u);
    }
}

// What is no save is none: a folder with a slot's name, a damaged file, one the engine put aside. Beside a save,
// a damaged file is copied too, as the game recovers from it
TEST(UserDataHome, OnlyFilesOfSlotsAreSaves){
    HomeWorld world;
    TestTempDir::write(world.game / "saves/hero-1.g3.jsave/note.txt", "x");
    TestTempDir::write(world.game / "saves/hero-1.g7.jsave", "cut short");
    TestTempDir::write(world.game / "saves/hero-1.g8.jsave.corrupt", slotBytes(8, 8, wallMs()));
    TestTempDir::write(world.game / "saves/slot1.json", "the game's own");
    {
        const LogCapture log;
        EXPECT_EQ(world.folderFor('c'), world.user);
        EXPECT_EQ(log.count(D_LOG_ERROR, "every slot file is damaged"), 1u);
    }
    EXPECT_FALSE(fs::exists(world.user / "saves") || fs::exists(world.user / userdata::SAVES_MARKER)) << "nothing was settled";
    world.putSlot(world.game, 6, 60);
    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 60u);
    EXPECT_TRUE(fs::exists(world.user / "saves/hero-1.g7.jsave"));
    EXPECT_FALSE(fs::exists(world.user / "saves/hero-1.g3.jsave"));
    EXPECT_FALSE(fs::exists(world.user / "saves/slot1.json"));

    // a saves/ that cannot be listed
    HomeWorld closed;
    TestTempDir::write(closed.game / "saves", "no folder");
    const LogCapture log;
    EXPECT_EQ(closed.folderFor('c'), closed.user);
    EXPECT_EQ(log.count(D_LOG_ERROR, "cannot list it"), 1u);
}

// A web game that looks under an older name of its own: a slot names nothing (older engines), this game or one of its
// older names; another game's never comes
TEST(UserDataHome, OfAnOlderNamesSlotsAWebGameTakesItsOwn){
    const std::string names = "com.studio.box,Box_Quest,Crates";
    const auto slot = [&](const std::string& file, const std::string& bytes) { return userdata::olderWebSlot(file, bytes, names); };
    for (const char* own : {"", "com.studio.box", "Box_Quest", "Crates"}) EXPECT_EQ(slot("hero-1.g3.jsave", slotBytes(3, 1, 1234, own)), 1234) << own;
    for (const char* other : {"Box", "Quest", "Box_Quest2", "com.studio.other", ","})
        EXPECT_EQ(slot("hero-1.g3.jsave", slotBytes(3, 1, 1234, other)), userdata::ANOTHER_GAMES_SLOT) << other;
    EXPECT_EQ(slot("hero-1.g3.jsave", slotBytes(3, 1, 0)), 0) << "no time: the oldest";
    EXPECT_EQ(slot("hero-1.g3.jsave", "cut short"), userdata::DAMAGED_SLOT);
    EXPECT_EQ(slot("hero-1.g3.jsave.corrupt", slotBytes(3, 1, 1234)), userdata::DAMAGED_SLOT);
    EXPECT_EQ(slot("notes.txt", slotBytes(3, 1, 1234)), userdata::NO_SLOT);
    EXPECT_EQ(userdata::olderWebSlot("hero-1.g3.jsave", slotBytes(3, 1, 1234, "Crates"), "com.studio.box,"), userdata::ANOTHER_GAMES_SLOT);
}

// A slot file that cannot be read, at its start or further in, stays behind alone, also in a folder where nothing then
// says whose it is: the log names it, no short copy of it is made, and no later start brings it beside newer saves
TEST(UserDataHome, ASlotFileThatCannotBeReadStaysBehindAlone){
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    for (const bool elsewhere : {false, true}){
        for (const uint64_t from : {uint64_t{0}, static_cast<uint64_t>(savegame::MAX_HEADER_BYTES)}){
            const std::string what = (elsewhere ? "elsewhere, from " : "from ") + std::to_string(from);
            HomeWorld world;
            if (elsewhere) world.start = world.dir / "elsewhere";
            const fs::path old = world.startFolder() / "saves", saves = world.user / "saves";
            world.putSlot(world.startFolder(), 1, 1, ID);
            TestTempDir::write(old / "hero-1.g2.jsave", slotBytes(2, 2, wallMs(), ID) + std::string(savegame::MAX_HEADER_BYTES + 100000, 'x'));
            world.putSlot(world.startFolder(), 9, 9, ID, "slot-2");
            const LogCapture log;
            {
                const ReadFaults faults([from](const fs::path& path, uint64_t offset) { return namedLike(path, "hero-1.g2") && offset >= from; });
                EXPECT_EQ(world.folderFor('c'), world.user) << what;
            }
            for (const char* name : {"hero-1.g1.jsave", "slot-2.g9.jsave"}) EXPECT_EQ(TestTempDir::read(saves / name), TestTempDir::read(old / name)) << what;
            EXPECT_FALSE(fs::exists(saves / "hero-1.g2.jsave")) << what;
            EXPECT_TRUE(world.leftOver().empty()) << what;
            ASSERT_EQ(log.entries(D_LOG_ERROR).size(), 1u) << what << log.describeErrors();
            EXPECT_EQ(log.count(D_LOG_ERROR, "saves/hero-1.g2.jsave: it was not copied and is still there. The game loads an older one of \"hero-1\", hero-1.g1.jsave"), 1u)
                << what << log.describeErrors();
            // the older one is a good save to the game, not a damaged or a recovered one
            store.reset();
            test::TestSystem::get().setUserDataPath(world.user.generic_string());
            savegame::SlotData data;
            EXPECT_TRUE(store.readSlot("hero-1", data).ok()) << what;
            EXPECT_EQ(data.info.generation, 1u) << what;
            EXPECT_EQ(data.info.recoveredFrom, 0u) << what;
            EXPECT_TRUE(data.info.problems.empty()) << what;
            for (const savegame::SlotInfo& slot : store.list()) EXPECT_EQ(slot.status, "ok") << what << ": " << slot.slot;
            store.reset();
            test::TestSystem::get().setUserDataPath("");
            EXPECT_EQ(world.play('c').slot, 1u) << what << ": readable again, it stays where it is";
            EXPECT_EQ(log.entries(D_LOG_ERROR).size(), 1u) << what;
        }
    }
}

// A read that fails once is tried again in the same start, whichever it is: everything is copied
TEST(UserDataHome, AReadThatFailsOnceIsTriedAgain){
    for (int fails = 0; fails < 5; fails++){
        HomeWorld world;
        world.putSlot(world.game, 9, 9, "", "slot-2");
        world.play('P', SLOT | SETTINGS);
        std::map<fs::path, int> reads;
        const LogCapture log;
        {
            const ReadFaults faults([&](const fs::path& path, uint64_t) { return reads[path]++ == fails; });
            EXPECT_EQ(world.folderFor('c'), world.user);
        }
        EXPECT_EQ(reads.size(), 3u);
        EXPECT_TRUE(world.progressIn(world.user).atLeast({1, 1})) << "read " << fails;
        EXPECT_TRUE(fs::exists(world.user / "saves/slot-2.g9.jsave")) << "read " << fails;
        EXPECT_TRUE(log.errors().empty()) << "read " << fails << log.describeErrors();
    }
}

// Not one save can be read, at its start or further in: nothing is copied or settled, the start does not wait for each of
// the files, and the next one copies them all
TEST(UserDataHome, WhenNoSaveCanBeReadTheNextStartTriesAgain){
    for (const uint64_t from : {uint64_t{0}, uint64_t{1}}){
        HomeWorld world;
        constexpr int SLOTS = 30;
        for (int i = 1; i <= SLOTS; i++) world.putSlot(world.game, 1, 1, "", ("hero-" + std::to_string(i)).c_str());
        int failed = 0;
        const LogCapture log;
        {
            // (from 1: the header reads, a copy does not get to the end)
            std::map<fs::path, int> ends;
            const ReadFaults faults([&](const fs::path& path, uint64_t offset) {
                const bool fail = offset >= from && (from == 0 || ends[path]++ > 0);
                failed += fail;
                return fail;
            });
            EXPECT_EQ(world.folderFor('c'), world.user);
        }
        EXPECT_GE(failed, SLOTS);
        EXPECT_LE(failed, SLOTS + 12) << "50 ms before each new try, 600 ms in all";
        EXPECT_EQ(log.count(D_LOG_ERROR, "cannot copy the saves"), 1u) << log.describeErrors();
        EXPECT_FALSE(fs::exists(world.user / "saves") || fs::exists(world.user / userdata::SAVES_MARKER));
        EXPECT_TRUE(world.leftOver().empty());
        EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 1u);
        EXPECT_TRUE(fs::exists(world.user / ("saves/hero-" + std::to_string(SLOTS) + ".g1.jsave")));
    }
}

// Links to a drive that is not there are not "no saves" either, whether all slots are or one is
TEST(UserDataHome, SlotsThatCannotBeReadAreNotNone){
    for (const bool elsewhere : {false, true}){
        for (const bool alone : {false, true}){
            HomeWorld world;
            if (elsewhere) world.start = world.dir / "elsewhere";
            world.play('p');
            if (!alone) world.putSlot(world.startFolder(), 5, 5, ID, "slot-2");
            const fs::path file = world.startFolder() / "saves/hero-1.g1.jsave", away = world.dir / "away";
            // a link to a drive that is not there
            fs::rename(file, away);
            std::error_code ec;
            fs::create_symlink(world.dir / "unplugged", file, ec);
            if (ec) return;     // (Windows without the right to make a link)
            const LogCapture log;
            EXPECT_EQ(world.folderFor('c'), world.user);
            EXPECT_EQ(log.count(D_LOG_ERROR, "cannot read"), 1u);
            EXPECT_EQ(fs::exists(world.user / "saves/slot-2.g5.jsave"), !alone);
            EXPECT_EQ(fs::exists(world.user / "saves"), !alone);
            EXPECT_EQ(fs::exists(world.user / userdata::SAVES_MARKER), !alone);
            fs::rename(away, world.dir / "unplugged");
            EXPECT_EQ(world.play('c').slot, alone ? 1u : 0u);
        }
    }
}

// Names that are no text (Windows: not valid UTF-16, elsewhere not UTF-8) beside the saves do not stop the game
TEST(UserDataHome, NamesThatAreNoTextAreLeftAlone){
    HomeWorld world;
#if defined(_WIN32)
    const fs::path name = std::wstring(L"x\xD800");
#else
    const fs::path name = "x\xFF";
#endif
    world.play('P');
    const std::vector<fs::path> folders = {world.user, world.user / (userdata::INCOMING + std::string("1-0")), world.game / "saves"};
    for (const fs::path& folder : folders){
        fs::create_directories(folder);
        std::ofstream(folder / name) << "x";        // (macOS makes no such file)
    }
    EXPECT_EQ(userdata::open({ID, world.user, world.game, world.game}), world.user);
    EXPECT_EQ(world.progressIn(world.user).slot, 1u);
    // (the world reads names as text)
    for (const fs::path& folder : folders) fs::remove(folder / name);
}

// The old folder is only read: a read-only one works
TEST(UserDataHome, AReadOnlyStartFolderIsCopied){
    HomeWorld world;
    world.play('P', SLOT | SETTINGS);
    for (const fs::path& folder : {world.game / "saves", world.game}) fs::permissions(folder, fs::perms::owner_write, fs::perm_options::remove);
    const fs::path folder = world.folderFor('c');
    for (const fs::path& old : {world.game, world.game / "saves"}) fs::permissions(old, fs::perms::owner_write, fs::perm_options::add);
    EXPECT_EQ(folder, world.user);
    EXPECT_TRUE(world.progressIn(folder).atLeast({1, 1}));
}

// Each step fails in turn, every write from there on, or the game is killed there. saves/ is there with every
// slot or not at all, and the next start has them all
TEST(UserDataHome, ACopyThatStopsAnywhereLeavesNoPart){
    for (const char* how : {"one step", "disk full", "killed"}){
        int steps = 0;
        bool before = false, after = false;
        for (int stop = 1; stop == 1 || steps >= stop - 1; stop++){
            const std::string what = std::string(how) + ", step " + std::to_string(stop);
            HomeWorld world;
            world.putSlot(world.game, 9, 9, "", "slot-2");
            world.play('P', SLOT | SETTINGS);
            steps = 0;
            const LogCapture log;
            fs::path folder;
            try {
                const Faults faults([&](std::string_view step, const fs::path&) {
                    steps++;
                    if (how == std::string("killed") && steps == stop) throw Killed();
                    return how == std::string("disk full") ? steps >= stop && (step == "write" || step == "sync") : steps == stop;
                });
                folder = world.folderFor('c');
            } catch (const Killed&) {
            }
            userdata::report();
            const bool copied = fs::exists(world.user / "saves");
            EXPECT_EQ(copied, fs::exists(world.user / "saves/hero-1.g1.jsave") && fs::exists(world.user / "saves/slot-2.g9.jsave")) << what;
            if (!folder.empty()){
                EXPECT_EQ(folder, world.user) << what;
                EXPECT_TRUE(world.leftOver().empty()) << what;
                EXPECT_EQ(log.count(D_LOG_ERROR, "cannot copy the saves"), copied ? 0u : 1u) << what;
                (copied ? after : before) = true;
            }
            const Progress seen = world.progressIn(world.folderFor('c'));
            // (settings that could not be copied are not tried again, as before)
            EXPECT_TRUE(seen.atLeast({1, folder.empty() ? 1u : 0u})) << what << ": " << seen;
            EXPECT_TRUE(world.leftOver().empty()) << what;
            EXPECT_TRUE(fs::exists(world.user / "saves/slot-2.g9.jsave")) << what;
        }
        EXPECT_GT(steps, 10);
        EXPECT_TRUE(how == std::string("killed") || (before && after)) << how << " stopped both before and after the rename";
    }
}

// What the game writes in a run whose copy failed is what the next start shows, and nothing older over it
TEST(UserDataHome, ARunAfterAFailedCopyLosesNothing){
    for (const bool slot : {true, false}){
        HomeWorld world;
        world.play('P', SLOT | SETTINGS);
        fs::path folder;
        {
            const Faults faults([&](std::string_view step, const fs::path&) { return step == "write"; });
            folder = world.folderFor('c');
        }
        TestTempDir::write(folder / "save.json", "new");
        TestTempDir::write(folder / "UserSettings.xml", "7");
        if (slot) world.putSlot(folder, 1, 7, ID);
        const fs::path next = world.folderFor('c');
        EXPECT_EQ(next, folder);
        EXPECT_TRUE(fs::exists(next / "save.json"));
        EXPECT_EQ(world.progressIn(next).settings, 7u);
        EXPECT_EQ(world.progressIn(next).slot, slot ? 7u : 1u);
        EXPECT_EQ(world.progressIn(world.game).slot, 1u) << "the old ones stay where they are";
    }
}

// A slot that the player deleted and began again has the file name of an old one: whatever stops the start
// before it, with an older compiled build in between or not, and the start after it, the new one is kept
TEST(UserDataHome, ASlotBegunAgainIsNeverReplaced){
    constexpr uint32_t AGAIN = 777;
    for (const bool killed : {false, true}){
        int firstSteps = 0;
        for (int first = 1; first == 1 || firstSteps >= first - 1; first++){
            for (const char* second : {"write", "rename"}){
                const std::string what = std::string(killed ? "killed" : "failed") + " at " + std::to_string(first) + ", then a failed " + second;
                HomeWorld world;
                for (const uint64_t generation : {1, 2}) world.putSlot(world.game, generation, static_cast<uint32_t>(generation));
                world.putSlot(world.game, 5, 5, "", "slot-2");
                fs::path folder;
                firstSteps = 0;
                try {
                    const Faults faults([&](std::string_view, const fs::path&) {
                        if (++firstSteps == first && killed) throw Killed();
                        return firstSteps == first;
                    });
                    folder = world.folderFor('c');
                } catch (const Killed&) {
                    folder = world.folderFor('C');
                }
                world.beginAgain(folder, AGAIN);
                {
                    const Faults faults([&](std::string_view step, const fs::path& path) {
                        return step == second && (step == "write" || path == world.user / "saves");
                    });
                    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, AGAIN) << what;
                }
                EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, AGAIN) << what;
                EXPECT_FALSE(fs::exists(world.user / "saves/hero-1.g2.jsave")) << what;
            }
        }
        EXPECT_GT(firstSteps, 10);
    }
}

// Another copy of the game was first, just before the rename: its saves/ stays, even an empty one, and this
// one's copy goes
TEST(UserDataHome, OfTwoStartsAtOnceOneCopies){
    for (const bool empty : {false, true}){
        HomeWorld world;
        world.play('P', SLOT | SETTINGS);
        fs::path folder;
        {
            const Faults faults([&](std::string_view step, const fs::path& path) {
                if (step != "rename" || path != world.user / "saves") return false;
                if (empty) fs::create_directories(path);
                else world.putSlot(world.user, 2, 20, ID);
                return false;
            });
            folder = userdata::open({ID, world.user, world.game, world.game});
        }
        EXPECT_EQ(folder, world.user);
        EXPECT_EQ(world.progressIn(folder).slot, empty ? 0u : 20u);
        EXPECT_FALSE(fs::exists(world.user / "saves/hero-1.g1.jsave"));
        EXPECT_TRUE(world.leftOver().empty());
        EXPECT_EQ(world.progressIn(folder).settings, 1u);
    }
}

// What a killed start left goes, but nothing else: another file keeps its folder, and a link is not followed.
// Without the lock it may be the copy of another start
TEST(UserDataHome, OnlyHalfMadeCopiesAreRemoved){
    HomeWorld world;
    const std::string incoming = (world.user / userdata::INCOMING).string();
    TestTempDir::write(incoming + "1-0/hero-1.g1.jsave", "x");
    TestTempDir::write(incoming + "1-0/.hero-1.g2.jsave.12-3.je-tmp", "x");
    TestTempDir::write(incoming + "2-0/hero-1.g1.jsave", "x");
    TestTempDir::write(incoming + "2-0/note.txt", "x");
    TestTempDir::write(incoming + "3-0/hero-1.g1.jsave/note.txt", "x");
    TestTempDir::write(world.dir / "elsewhere/hero-1.g1.jsave", "x");
    std::error_code ec;
    fs::create_directory_symlink(world.dir / "elsewhere", incoming + "4-0", ec);
    fs::create_directories(world.user / ".jasperengine-saves.lock");    // (no file, so no lock)
    world.folderFor('c');
    EXPECT_TRUE(fs::exists(incoming + "1-0/hero-1.g1.jsave"));
    fs::remove(world.user / ".jasperengine-saves.lock");
    world.folderFor('c');
    EXPECT_FALSE(fs::exists(incoming + "1-0"));
    EXPECT_TRUE(fs::exists(incoming + "2-0/note.txt"));
    EXPECT_TRUE(fs::exists(incoming + "3-0/hero-1.g1.jsave/note.txt"));
    EXPECT_TRUE(fs::exists(world.dir / "elsewhere/hero-1.g1.jsave"));
}

// Older builds copied the settings once; a reset never brings them back, a missing per-user folder is made
TEST(UserDataHome, TheOldSettingsAreCopiedOnce){
    HomeWorld world;
    world.play('P', SETTINGS);
    EXPECT_EQ(world.play('c', SETTINGS).settings, 1u);
    EXPECT_TRUE(fs::exists(world.user / userdata::SETTINGS_MARKER)) << "an older build of the game looks for it";
    EXPECT_EQ(world.play('c', SETTINGS).settings, 2u) << "the copy is not redone";
    fs::remove(world.user / "UserSettings.xml");
    EXPECT_EQ(world.progressIn(world.folderFor('c')).settings, 0u) << "stale values never come back";

    HomeWorld older;
    older.play('P', SETTINGS);
    older.play('C', SETTINGS);
    fs::remove(older.user / "UserSettings.xml");
    EXPECT_EQ(older.progressIn(older.folderFor('c')).settings, 0u) << "nor those an older build looked for";

    // settings that cannot be copied change nothing for the slots
    HomeWorld failed;
    failed.play('P', SLOT | SETTINGS);
    {
        const Faults faults([](std::string_view, const fs::path& path) { return path.string().find("UserSettings.xml") != std::string::npos; });
        EXPECT_EQ(failed.folderFor('c'), failed.user);
    }
    EXPECT_EQ(failed.progressIn(failed.user).slot, 1u);

    // those that cannot be read are tried again at the next start, but never over the ones the game wrote meanwhile
    for (const bool own : {false, true}){
        HomeWorld unread;
        unread.play('P', SETTINGS);
        {
            const LogCapture log;
            const ReadFaults faults([](const fs::path& path, uint64_t offset) { return namedLike(path, "UserSettings") && offset > 0; });
            EXPECT_EQ(unread.folderFor('c'), unread.user);
            EXPECT_EQ(log.count(D_LOG_ERROR, "UserSettings: cannot copy"), 1u);
        }
        EXPECT_FALSE(fs::exists(unread.user / "UserSettings.xml") || fs::exists(unread.user / userdata::SETTINGS_MARKER));
        if (own) TestTempDir::write(unread.user / "UserSettings.xml", "50");
        EXPECT_EQ(unread.progressIn(unread.folderFor('c')).settings, own ? 50u : 1u);
        EXPECT_TRUE(fs::exists(unread.user / userdata::SETTINGS_MARKER));
    }

    HomeWorld blocked;
    TestTempDir::write(blocked.dir / "home", "a file is in the way");
    EXPECT_EQ(blocked.folderFor('c'), blocked.game);
}

// The platform layers' call in a compiled game
TEST(UserDataHome, OpensTheFolderOfTheGamesId){
    HomeWorld world;
    const std::string folder = (world.dir / "users/Arcade").generic_string();
    const std::string idBefore = platformConfig().userDataId;
    world.putSlot(world.game, 1, 1, "Arcade");
    EXPECT_EQ(userdata::openForGame("Arcade", folder, world.game.generic_string()), folder);
    EXPECT_EQ(world.progressIn(folder).slot, 1u) << "from the game's folder";
    EXPECT_EQ(platformConfig().userDataId, "Arcade") << "its saves name it";
    EXPECT_EQ(userdata::openForGame("Arcade", "", ""), ".") << "a user without a home folder";
    for (const char* none : {"", ".", ".."}) EXPECT_EQ(userdata::openForGame(none, folder, ""), ".") << none;
    platformConfig().userDataId = idBefore;
}

// Which games ask for the per-user folder at all: every compiled one, and of the prebuilt ones only those whose
// project chose User Folder. A game whose project has not chosen (or is of an older editor) stays where it is
TEST(UserDataHome, OnlyAChosenUserFolderMovesAPrebuiltGame){
    PlatformConfig& platform = platformConfig();
    const std::string idBefore = platform.userDataId, locationBefore = platform.saveLocation;
    struct Case { const char *userData, *prebuilt; };
    for (const Case& c : {Case{"", ""}, Case{R"(,"userData":{"id":"Arcade"})", ""}, Case{R"(,"userData":{"id":"Arcade","location":""})", ""},
                          Case{R"(,"userData":{"id":"Arcade","location":"later"})", ""}, Case{R"(,"userData":{"location":"user"})", ""},
                          Case{R"(,"userData":{"id":"Arcade","location":"user"})", "Arcade"}}) {
        player::PlayerConfig game;
        std::string error;
        ASSERT_TRUE(player::PlayerConfig::parse(std::string(R"({"schemaVersion":2,"name":"Arcade")") + c.userData + "}", game, error)) << error;
        platform.userDataId = game.userDataId;
        platform.saveLocation = game.saveLocation;
        EXPECT_EQ(userdata::perUserId(""), c.prebuilt) << c.userData;
        EXPECT_EQ(userdata::perUserId("Arcade"), "Arcade") << c.userData << ": a compiled one, as ever";
    }
    platform.userDataId = idBefore;
    platform.saveLocation = locationBefore;
}

// SaveGame itself: a named slot of the prebuilt build, started in a folder that is not the game's, read by the
// compiled one (the slot names the game). Deleted there, it stays deleted
TEST(UserDataHome, SaveGameFindsANamedSlot){
    HomeWorld world;
    world.start = world.dir / "elsewhere";
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    const auto start = [&](char build) {
        store.reset();
        test::TestSystem::get().setUserDataPath(world.folderFor(build).generic_string());
    };
    const std::string idBefore = platformConfig().userDataId;
    platformConfig().userDataId = ID;
    std::string payload, loaded;
    savegame::SaveError saveError;
    savegame::ReadInfo info;
    ASSERT_TRUE(savegame::fromJson(nlohmann::json{{"gold", 40}}, payload, saveError));
    start('p');
    EXPECT_TRUE(store.write("campaign-1", "main", payload, {}, nullptr).ok());
    EXPECT_TRUE(store.flush().ok());
    platformConfig().userDataId = idBefore;
    EXPECT_TRUE(fs::exists(world.start / "saves/campaign-1.g1.jsave"));
    start('c');
    EXPECT_TRUE(store.read("campaign-1", "main", loaded, info).ok());
    EXPECT_EQ(loaded, payload);
    EXPECT_TRUE(store.remove("campaign-1").ok());
    EXPECT_TRUE(store.flush().ok());
    EXPECT_FALSE(fs::exists(world.user / "saves/campaign-1.g1.jsave"));
    start('c');
    EXPECT_FALSE(store.read("campaign-1", "main", loaded, info).ok());
    EXPECT_TRUE(fs::exists(world.start / "saves/campaign-1.g1.jsave"));
    store.reset();
    jobs::drainMainQueue(); // a worker that made the write left its completion there
    test::TestSystem::get().setUserDataPath("");
}

// A full disk refuses the copy, and then the game's own save as well: the next start, with room, copies
TEST(UserDataHome, ASaveThatFailsAfterAFailedCopyDoesNotEndTheTries){
    HomeWorld world;
    world.play('P', SLOT);
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    std::string payload;
    savegame::SaveError error;
    ASSERT_TRUE(savegame::fromJson(nlohmann::json{{"gold", 1}}, payload, error));
    {
        const Faults faults([](std::string_view step, const fs::path&) { return step == "write"; });
        store.setFolder(world.folderFor('c') / "saves");
        EXPECT_TRUE(store.write("hero-1", "main", payload, {}, nullptr).ok());
        EXPECT_FALSE(store.flush().ok());
    }
    jobs::drainMainQueue(); // a worker that made the write left its completion there
    store.setFolder({});
    EXPECT_EQ(world.progressIn(world.user).slot, 0u);
    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 1u);
}

}  // namespace io_UserDataHomeTest_cpp
