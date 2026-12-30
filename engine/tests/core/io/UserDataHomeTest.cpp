// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Where a compiled desktop game's data:// is, and how it finds the saves of the game's prebuilt builds
// (io/UserDataHome.h, docs/saved-data.md): real files in a temporary folder.

#include "Log.h"
#include "PlatformConfig.h"
#include "io/AtomicFile.h"
#include "io/FileUtils.h"
#include "io/UserDataHome.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"

#include "LogCapture.h"
#include "TestSystem.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <ostream>
#include <string>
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
        uint32_t slot = 0, settings = 0, file = 0, fileInSaves = 0;

        bool atLeast(const Progress& other) const {
            return slot >= other.slot && settings >= other.settings && file >= other.file && fileInSaves >= other.fileInSaves;
        }
    };

    std::ostream& operator<<(std::ostream& out, const Progress& p){
        return out << p.slot << "/" << p.settings << "/" << p.file << "/" << p.fileInSaves;
    }

    constexpr unsigned SLOT = 1, SETTINGS = 2, FILE_ = 4, FILE_IN_SAVES = 8, ALL = 15;
    constexpr const char* ID = "My_20Game";

    // One player's computer, and a game whose builds are started one after the other: 'p' and 'c' are
    // prebuilt and compiled builds of this engine, 'P' and 'C' of the ones before it
    class HomeWorld {
    public:
        HomeWorld(){ fs::create_directories(game); }
        ~HomeWorld(){
            userdata::forget();
            userdata::report();
        }

        const fs::path& startFolder() const { return start.empty() ? game : start; }

        userdata::Places places() const {
            userdata::Places out;
            out.id = ID;
            out.perUser = user;
            out.start = startFolder();
            out.game = game;
            return out;
        }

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
                const auto before = disk();
                const fs::path folder = userdata::open(places());
                userdata::report();
                const auto after = disk();
                EXPECT_TRUE(std::includes(after.begin(), after.end(), before.begin(), before.end()));
                return folder;
            }
            userdata::forget();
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

        // `asked`: as the game does, by a data:// path
        Progress progressIn(const fs::path& folder, bool asked = true) const {
            const auto number = [](const fs::path& file) {
                return fs::is_regular_file(file) ? static_cast<uint32_t>(std::stoul(TestTempDir::read(file))) : 0u;
            };
            const auto own = [&](const char* name) { return asked ? userdata::requested(name, folder / name) : folder / name; };
            uint64_t generation = 0;
            return {newest(folder, generation), number(folder / "UserSettings.xml"), number(own("save.json")), number(own("saves/slot1.json"))};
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
            for (const auto& [bit, name] : {std::pair(FILE_, "save.json"), std::pair(FILE_IN_SAVES, "saves/slot1.json")})
                if (writes & bit) TestTempDir::write(userdata::requested(name, folder / name), std::to_string(last));
            return seen;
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
// one, and a compiled one at least that. Each session writes everything, or a part that differs
TEST(UserDataHome, NoOrderOfBuildsShowsLessThanBefore){
    for (const std::string& order : buildOrders("pcPC", 3)){
        for (const std::vector<unsigned>& writes : {std::vector<unsigned>{ALL, ALL, ALL}, {ALL, SLOT, FILE_}, {FILE_, SLOT | SETTINGS, FILE_IN_SAVES}}){
            HomeWorld world, before;
            for (size_t i = 0; i < order.size(); i++){
                const bool prebuilt = order[i] == 'p' || order[i] == 'P';
                const Progress sameFiles = world.progressIn(prebuilt ? world.game : world.user, false);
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
            const Progress seen = world.play(build, ALL);
            EXPECT_TRUE(seen.atLeast({last, last, last, last})) << first << ", then " << build << ": " << seen;
        }
    }
}

// Nothing is copied over saves that are there, however the dates or the progress compare
TEST(UserDataHome, ACompiledGameKeepsItsOwnSaves){
    HomeWorld world;
    world.play('C');
    world.play('P', ALL);
    EXPECT_EQ(world.play('c').slot, 1u);
    // a copy of the game that came with the developer's saves in its folder
    world.putSlot(world.game, 70, 1000);
    EXPECT_EQ(world.play('c').slot, 3u);
    // and one the player deleted them all in gets none of the others back
    fs::remove_all(world.user / "saves");
    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 0u);
}

// Slots that are there but cannot be read, or a folder that cannot be listed, are not "no saves"
TEST(UserDataHome, SavesThatCannotBeReadAreLeftAlone){
    for (const bool folder : {false, true}){
        HomeWorld world;
        world.play('P');
        if (folder) TestTempDir::write(world.user / "saves", "no folder");
        else fs::create_directories(world.user / "saves/hero-1.g80.jsave");     // (a file nobody can read)
        EXPECT_EQ(world.folderFor('c'), world.user);
        EXPECT_FALSE(fs::exists(world.user / "saves/hero-1.g1.jsave"));
        fs::remove_all(world.user / "saves");
        // the folder is listed again and has none: nothing was settled while it could not be
        EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, folder ? 1u : 0u);
    }
    // nor is a record that cannot be read "never copied"
    HomeWorld world;
    world.play('P');
    TestTempDir::write(world.user / userdata::RECORD_FILE, "{\"state\": \"cop");
    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 0u);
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

// A compiled build started from another folder still finds what is in the game's
TEST(UserDataHome, TheGameFolderIsLookedInToo){
    HomeWorld world;
    world.play('P');
    world.start = world.dir / "elsewhere";
    fs::create_directories(world.start);
    EXPECT_EQ(world.play('c').slot, 1u);
}

TEST(UserDataHome, SavesThePlayerDeletedStayDeleted){
    HomeWorld world;
    world.play('P');
    world.play('c');
    fs::remove_all(world.user / "saves");
    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 0u);
    // not even after more was saved in the old folder
    world.play('P');
    EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 0u);
}

// The old folder is only read: a read-only one works, and a damaged generation is the game's to recover from
TEST(UserDataHome, TheOldFolderIsOnlyRead){
    HomeWorld world;
    world.play('P', ALL);
    TestTempDir::write(world.game / "saves/hero-1.g7.jsave", "cut short");
    fs::permissions(world.game / "saves", fs::perms::owner_write, fs::perm_options::remove);
    fs::permissions(world.game, fs::perms::owner_write, fs::perm_options::remove);
    const fs::path folder = world.folderFor('c');
    fs::permissions(world.game, fs::perms::owner_write, fs::perm_options::add);
    fs::permissions(world.game / "saves", fs::perms::owner_write, fs::perm_options::add);
    EXPECT_EQ(world.progressIn(folder).slot, 1u);
    EXPECT_TRUE(fs::exists(world.user / "saves/hero-1.g7.jsave"));
    EXPECT_FALSE(fs::exists(world.user / "saves/slot2.json"));
}

// The per-user saves/ leads elsewhere (a synced drive): the slots are written there, and the link stays
TEST(UserDataHome, ALinkedSavesFolderStays){
    HomeWorld world;
    world.play('P');
    const fs::path drive = world.dir / "drive";
    TestTempDir::write(drive / "slot1.json", "7");
    fs::create_directories(world.user);
    std::error_code ec;
    fs::create_directory_symlink(drive, world.user / "saves", ec);
    if (ec) return;     // (Windows without the right to make one)
    EXPECT_EQ(world.play('c').slot, 1u);
    EXPECT_TRUE(fs::is_symlink(world.user / "saves"));
    EXPECT_EQ(TestTempDir::read(drive / "slot1.json"), "7");
    EXPECT_TRUE(fs::exists(drive / "hero-1.g1.jsave"));

    // the drive is not there: saves nobody can see, not none
    HomeWorld away;
    away.play('P');
    fs::create_directories(away.user);
    fs::create_directory_symlink(away.dir / "unplugged", away.user / "saves");
    EXPECT_EQ(away.folderFor('c'), away.user);
    away.putSlot(away.dir / "back", 80, 80);
    fs::rename(away.dir / "back/saves", away.dir / "unplugged");
    EXPECT_EQ(away.progressIn(away.folderFor('c')).slot, 80u);
    EXPECT_FALSE(fs::exists(away.dir / "unplugged/hero-1.g1.jsave"));
}

// Each step of the copy fails in turn, the disk fills up from there on, or the game is killed there: the game
// runs with its saves all the same, and so do the next builds
TEST(UserDataHome, ACopyThatStopsAnywhereGoesOn){
    struct Killed {};
    for (const char* how : {"one step", "disk full", "killed"}){
        int steps = 0;
        for (int stop = 1; stop == 1 || steps >= stop - 1; stop++){
            const std::string what = std::string(how) + ", step " + std::to_string(stop);
            HomeWorld world;
            world.putSlot(world.game, 9, 9, "", "slot-2");
            world.play('P', SLOT | SETTINGS);
            steps = 0;
            io::setAtomicFileFaultInjector([&](std::string_view step, const fs::path&) {
                steps++;
                if (how == std::string("killed") && steps == stop) throw Killed();
                // (a full disk still renames)
                const bool fails = how == std::string("disk full") ? steps >= stop && step != "rename" : steps == stop;
                return fails ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
            });
            const LogCapture log;
            fs::path folder;
            try {
                folder = world.folderFor('c');
            } catch (const Killed&) {
            }
            io::setAtomicFileFaultInjector(nullptr);
            userdata::report();
            if (!folder.empty()){
                EXPECT_TRUE(world.progressIn(folder, false).atLeast({1, folder == world.game ? 1u : 0u, 0, 0})) << what;
                EXPECT_TRUE(folder == world.user || log.count(D_LOG_ERROR, "trying again at the next start") == 1) << what;
                // it went on there
                world.putSlot(folder, 2, ++world.last, ID);
                TestTempDir::write(folder / "UserSettings.xml", std::to_string(world.last));
            }
            for (int i = 0; i < 2; i++){
                const uint32_t last = world.last;
                const Progress seen = world.play('c', SLOT | SETTINGS);
                EXPECT_TRUE(seen.atLeast({last, last, 0, 0})) << what << ": " << seen;
            }
            EXPECT_TRUE(fs::exists(world.user / "saves/slot-2.g9.jsave")) << what;
        }
        EXPECT_GT(steps, 10);
    }
}

// A slot that the player deleted and began again gets none of its older files back, whose generations are
// higher, when a copy that stopped goes on
TEST(UserDataHome, AStoppedCopyBringsBackNoSlotBegunAgain){
    struct Killed {};
    for (const bool killed : {false, true}){
        HomeWorld world;
        for (const uint64_t generation : {4, 5}) world.putSlot(world.game, generation, static_cast<uint32_t>(generation));
        world.putSlot(world.game, 9, 9, "", "slot-2");
        int slots = 0;
        io::setAtomicFileFaultInjector([&](std::string_view step, const fs::path& path) {
            const bool slot = path.filename().string().find("hero-1") != std::string::npos || path.filename().string().find("slot-2") != std::string::npos;
            // the third slot file cannot be written, or the game is killed as it puts the second in place
            if (!slot || step != (killed ? "rename" : "open") || ++slots != (killed ? 5 : 3)) return std::error_code();
            if (killed) throw Killed();
            return std::make_error_code(std::errc::no_space_on_device);
        });
        fs::path folder;
        try {
            folder = world.folderFor('c');
        } catch (const Killed&) {
            // an older compiled build plays on the part that is there
            folder = world.folderFor('C');
        }
        io::setAtomicFileFaultInjector(nullptr);
        userdata::report();
        EXPECT_EQ(folder, killed ? world.user : world.game);
        for (const uint64_t generation : {4, 5}) fs::remove(folder / "saves" / savegame::slotFileName("hero-1", generation));
        world.putSlot(folder, 1, 6, ID);
        EXPECT_EQ(world.progressIn(world.folderFor('c')).slot, 6u) << killed;
        EXPECT_FALSE(fs::exists(world.user / "saves/hero-1.g5.jsave")) << killed;
        EXPECT_TRUE(fs::exists(world.user / "saves/slot-2.g9.jsave")) << killed;
    }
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

    HomeWorld blocked;
    TestTempDir::write(blocked.dir / "home", "a file is in the way");
    EXPECT_EQ(blocked.folderFor('c'), blocked.game);
}

// The platform layers' call in a compiled game
TEST(UserDataHome, OpensTheFolderOfTheGamesId){
    HomeWorld world;
    const std::string folder = (world.dir / "users/Arcade").generic_string();
    const std::string idBefore = platformConfig().userDataId;
    EXPECT_EQ(userdata::openForGame("Arcade", folder), folder);
    EXPECT_EQ(platformConfig().userDataId, "Arcade") << "its saves name it";
    EXPECT_EQ(userdata::openForGame("Arcade", ""), ".") << "a user without a home folder";
    for (const char* none : {"", ".", ".."}) EXPECT_EQ(userdata::openForGame(none, folder), ".") << none;
    platformConfig().userDataId = idBefore;
}

namespace {

    // The engine's data:// in the folder open() chose
    class UserDataHomeFiles: public ::testing::Test {
    protected:
        void TearDown() override {
            savegame::SaveGameStore::instance().reset();
            userdata::forget();
            test::TestSystem::get().setUserDataPath("");
        }
        void start(char build = 'c'){
            savegame::SaveGameStore::instance().reset();
            test::TestSystem::get().setUserDataPath(world.folderFor(build).generic_string());
        }
        std::string text(const std::string& path){
            std::string out, error;
            return FileUtils::readText(path, out, error) ? out : error;
        }
        HomeWorld world;
        std::string error;
    };

}

// Files the game writes itself (File, Json, Lua's File.*) are found by the name it asks for
TEST_F(UserDataHomeFiles, TheGamesOwnFilesFollowWhenAskedFor){
    TestTempDir::write(world.game / "save.json", "old");
    TestTempDir::write(world.game / "profiles/a.json", "a");
    TestTempDir::write(world.game / "profiles/b.json", "b");
    TestTempDir::write(world.game / "log.txt", "one\n");
    TestTempDir::write(world.game / "gone.json", "x");
    TestTempDir::write(world.game / "game.json", "the build's own");
    start();
    EXPECT_EQ(text("data://save.json"), "old");
    EXPECT_TRUE(FileUtils::exists("data://profiles/a.json"));
    std::vector<std::string> names;
    ASSERT_TRUE(FileUtils::list("data://profiles", names, error)) << error;
    EXPECT_EQ(names, (std::vector<std::string>{"a.json", "b.json"}));
    ASSERT_TRUE(FileUtils::appendText("data://log.txt", "two\n", error)) << error;
    EXPECT_EQ(text("data://log.txt"), "one\ntwo\n");
    EXPECT_FALSE(FileUtils::exists("data://game.json"));
    EXPECT_EQ(text((world.user / "save.json").generic_string()), "old") << "System.getUserDataPath() .. \"/save.json\"";
    // a deleted file stays deleted, at the next start too
    ASSERT_TRUE(FileUtils::remove("data://gone.json", error)) << error;
    EXPECT_FALSE(FileUtils::exists("data://gone.json"));
    ASSERT_TRUE(FileUtils::remove("data://save.json", error)) << error;
    start();
    EXPECT_FALSE(FileUtils::exists("data://gone.json"));
    EXPECT_FALSE(FileUtils::exists("data://save.json"));
    EXPECT_EQ(TestTempDir::read(world.game / "save.json"), "old");
    EXPECT_EQ(TestTempDir::read(world.game / "log.txt"), "one\n");
}

// A path System.getUserDataPath() begins is followed too, before anything else asked for the file
TEST_F(UserDataHomeFiles, AnAbsolutePathInTheDataFolderFollows){
    TestTempDir::write(world.game / "clip.bin", std::string(3u << 20, 'v'));
    start();
    EXPECT_EQ(text((world.user / "clip.bin").generic_string()).size(), 3u << 20);
    EXPECT_EQ(text("data://none.json"), "not found: data://none.json");
}

// A folder the game lists brings what is below it; the root of data:// is the game's own folder, so its
// files are found by name only
TEST_F(UserDataHomeFiles, AListedFolderBringsItsFolders){
    TestTempDir::write(world.game / "saves/slot1.json", "one");
    TestTempDir::write(world.game / "saves/old/slot0.json", "zero");
    TestTempDir::write(world.game / "saves/hero-1.g1.jsave", "cut short");
    TestTempDir::write(world.game / "notes.txt", "n");
    start();
    std::vector<std::string> names;
    ASSERT_TRUE(FileUtils::list("data://saves", names, error)) << error;
    EXPECT_NE(std::find(names.begin(), names.end(), "slot1.json"), names.end());
    EXPECT_EQ(std::find(names.begin(), names.end(), "hero-1.g1.jsave"), names.end()) << "slots are SaveGame's";
    EXPECT_EQ(text("data://saves/old/slot0.json"), "zero");
    ASSERT_TRUE(FileUtils::list("data://", names, error)) << error;
    EXPECT_EQ(std::find(names.begin(), names.end(), "notes.txt"), names.end());
    EXPECT_EQ(text("data://notes.txt"), "n");
}

// A listener on the logging thread that asks for a data:// file itself: nothing is locked while it runs
TEST_F(UserDataHomeFiles, ALogListenerMayAskForFiles){
    TestTempDir::write(world.game / "save.json", "old");
    TestTempDir::write(world.game / "names.json", "names");
    std::vector<std::string> heard;
    const LogListenerId listener = Log::addListener([&](const LogEntry& entry) {
        if (std::string(entry.message).find("Saves: copied") != std::string::npos) heard.push_back(text("data://names.json"));
    }, LogDelivery::AnyThread);
    start();
    EXPECT_EQ(text("data://save.json"), "old");
    Log::removeListener(listener);
    EXPECT_EQ(heard, std::vector<std::string>{"names"}) << "(a line logged inside a listener is not heard again)";
}

// A copy that failed is not done: this run uses the old file throughout, and the next one copies it
TEST_F(UserDataHomeFiles, AFileThatCouldNotBeCopiedIsUsedWhereItIs){
    TestTempDir::write(world.game / "save.json", "old");
    start();
    io::setAtomicFileFaultInjector([](std::string_view at, const fs::path&) {
        return at == "write" ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
    });
    EXPECT_TRUE(FileUtils::exists("data://save.json"));
    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_EQ(text("data://save.json"), "old");
    EXPECT_FALSE(fs::exists(world.user / "save.json"));
    start();
    EXPECT_EQ(text("data://save.json"), "old");
    EXPECT_TRUE(fs::exists(world.user / "save.json"));
}

// SaveGame itself: a named slot of the prebuilt build, started in a folder that is not the game's, read by
// the compiled one (the slot names the game)
TEST_F(UserDataHomeFiles, SaveGameFindsANamedSlot){
    world.start = world.dir / "elsewhere";
    const std::string idBefore = platformConfig().userDataId;
    platformConfig().userDataId = "My_20Game";
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    std::string payload;
    savegame::SaveError saveError;
    ASSERT_TRUE(savegame::fromJson(nlohmann::json{{"gold", 40}}, payload, saveError));
    start('p');
    ASSERT_TRUE(store.write("campaign-1", "main", payload, {}, nullptr).ok());
    ASSERT_TRUE(store.flush().ok());
    platformConfig().userDataId = idBefore;
    ASSERT_TRUE(fs::exists(world.start / "saves/campaign-1.g1.jsave"));
    start();
    std::string loaded;
    savegame::ReadInfo info;
    EXPECT_TRUE(store.read("campaign-1", "main", loaded, info).ok());
    EXPECT_EQ(loaded, payload);
    EXPECT_TRUE(fs::exists(world.user / "saves/campaign-1.g1.jsave"));
}

}  // namespace io_UserDataHomeTest_cpp
