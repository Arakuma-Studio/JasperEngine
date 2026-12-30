// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Where a desktop game's data:// is, and what happens to its saves when the build method changes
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
using userdata::Method;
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

        userdata::Places places(Method method) const {
            userdata::Places out;
            out.method = method;
            out.id = ID;
            out.perUser = user;
            out.start = startFolder();
            out.game = game;
            return out;
        }

        // Every file on the computer but the engine's own notes
        std::map<std::string, std::string> disk() const {
            std::map<std::string, std::string> out;
            for (const auto& entry : fs::recursive_directory_iterator(dir.path()))
                if (entry.is_regular_file() && entry.path().filename().string().rfind(".jasperengine-", 0) != 0)
                    out[entry.path().string()] = TestTempDir::read(entry.path());
            return out;
        }

        // Starts the build; no start changes or deletes a file that is there
        fs::path folderFor(char build){
            if (build == 'p' || build == 'c'){
                const auto before = disk();
                const fs::path folder = userdata::open(places(build == 'p' ? Method::Prebuilt : Method::Compiled));
                userdata::report();
                const auto after = disk();
                EXPECT_TRUE(std::includes(after.begin(), after.end(), before.begin(), before.end()));
                EXPECT_TRUE(build == 'c' || after.size() == before.size()) << "a prebuilt player copies nothing";
                return folder;
            }
            userdata::forget();
            if (build == 'P') return startFolder();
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

// Whatever ran before, a build shows at least what the engine before this one would: of the same files,
// and on a computer where only that engine's builds ran. Each session writes everything, or a part that differs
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
                EXPECT_TRUE(seen.atLeast(then)) << order.substr(0, i + 1) << ": " << seen << ", the older engine " << then;
            }
        }
    }
}

// The change this is for: a prebuilt release, then this engine's builds in any order
TEST(UserDataHome, TheSavesFollowTheBuildMethod){
    for (const std::string& rest : buildOrders("pc", 3)){
        for (const char* first : {"p", "P"}){
            const std::string order = first + rest;
            HomeWorld world;
            for (size_t i = 0; i < order.size(); i++){
                const uint32_t last = world.last;
                const Progress seen = world.play(order[i], ALL);
                EXPECT_TRUE(seen.atLeast({last, last, last, last})) << order.substr(0, i + 1) << ": " << seen;
            }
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
    EXPECT_EQ(world.folderFor('p'), world.game);
}

// The prebuilt player goes to the per-user folder on proof alone, asked again at each start
TEST(UserDataHome, APrebuiltPlayerLeavesItsFolderOnProofOnly){
    bool noted = false;
    const auto moved = [&noted](const char* what, const std::function<void(HomeWorld&)>& change) {
        HomeWorld world;
        world.putSlot(world.game, 3, 3, "", "slot-2");
        world.play('P', ALL);
        world.play('c', ALL);
        EXPECT_EQ(world.folderFor('p'), world.user);
        change(world);
        const LogCapture log;
        const fs::path folder = world.folderFor('p');
        EXPECT_EQ(folder == world.game, log.contains("which is not used") || !fs::exists(world.user / "saves/hero-1.g2.jsave")) << what;
        noted = log.contains("changed since, and are not used");
        return folder == world.user;
    };
    EXPECT_TRUE(moved("nothing", [](HomeWorld&) {}));
    EXPECT_FALSE(moved("saves synced or restored into the game's folder", [](HomeWorld& w) { w.putSlot(w.game, 50, 50); }));
    EXPECT_FALSE(moved("a slot deleted there", [](HomeWorld& w) { fs::remove(w.game / "saves/hero-1.g1.jsave"); }));
    EXPECT_FALSE(noted);
    // settings and files say nothing about the slots
    EXPECT_TRUE(moved("other settings there", [](HomeWorld& w) { TestTempDir::write(w.game / "UserSettings.xml", "50"); }));
    EXPECT_TRUE(noted);
    EXPECT_TRUE(moved("another file of the game's there", [](HomeWorld& w) { TestTempDir::write(w.game / "save.json", "50"); }));
    EXPECT_TRUE(noted);
    EXPECT_TRUE(moved("every slot deleted there", [](HomeWorld& w) { fs::remove_all(w.game / "saves"); }));
    EXPECT_FALSE(moved("no saves left in the per-user folder", [](HomeWorld& w) { fs::remove_all(w.user / "saves"); }));
    EXPECT_TRUE(moved("another game's slot there", [](HomeWorld& w) { w.putSlot(w.game, 50, 50, "Another_20Game", "other"); }));

    // a short try of a compiled build, beside long progress: nothing was copied from here
    HomeWorld world;
    world.putSlot(world.game, 500, 100);
    world.last = 100;
    world.play('C');
    EXPECT_EQ(world.play('p').slot, 100u);
    EXPECT_EQ(world.play('c').slot, 101u);
    EXPECT_EQ(world.play('p').slot, 102u);
    // an older release run once more: it writes its settings, or a file it did not have, at nearly every run
    for (const unsigned wrote : {SETTINGS, FILE_, SETTINGS | FILE_ | FILE_IN_SAVES, SLOT, ALL}){
        HomeWorld older;
        older.play('P', SLOT | SETTINGS);
        older.play('c', SLOT | SETTINGS);
        older.play('p', ALL);
        older.play('P', wrote);
        const LogCapture log;
        const Progress seen = older.play('p');
        EXPECT_EQ(seen.slot, wrote & SLOT ? 4u : 3u) << wrote;
        // (a file it did not have when the slots were copied is not known)
        EXPECT_TRUE(wrote == FILE_ || log.contains(wrote & SLOT ? "which is not used" : "changed since, and are not used")) << wrote;
        EXPECT_TRUE(fs::exists(older.user / "saves/hero-1.g3.jsave")) << "still there: " << wrote;
        EXPECT_EQ(older.play('p').slot, 5u) << wrote;
    }
    // changed back: the same files prove the same
    HomeWorld back;
    back.play('P');
    back.play('c');
    back.putSlot(back.game, 50, 50);
    EXPECT_EQ(back.folderFor('p'), back.game);
    fs::remove(back.game / "saves/hero-1.g50.jsave");
    EXPECT_EQ(back.folderFor('p'), back.user);
}

// The settings and files a compiled build had before the slots were copied are not the prebuilt one's
TEST(UserDataHome, SettingsAndFilesThatWereNotCopiedAreNoProof){
    for (const unsigned had : {SETTINGS, FILE_, FILE_IN_SAVES}){
        HomeWorld world;
        world.play('C', had);
        world.play('P', ALL);
        EXPECT_EQ(world.play('c', SLOT).slot, 2u) << "the slots are copied";
        const Progress seen = world.play('p');
        EXPECT_TRUE(seen.atLeast({2, 2, 2, 2})) << had << ": " << seen;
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
    // no file there says whose it is, so what else the game keeps there cannot be followed: it stays
    EXPECT_EQ(world.folderFor('p'), world.start);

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

// The per-user folder is named after the game: another program's can have that name. A prebuilt player
// leaves nothing in it, nor makes one
TEST(UserDataHome, APrebuiltGameStaysInItsStartFolder){
    HomeWorld world;
    world.play('p');
    EXPECT_EQ(world.play('p').slot, 1u);
    EXPECT_FALSE(fs::exists(world.dir / "home"));
    world.putSlot(world.user, 40, 40);
    EXPECT_EQ(world.play('p').slot, 2u);
    EXPECT_EQ(std::distance(fs::directory_iterator(world.user), fs::directory_iterator()), 1);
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
}

// The disk fills up, or the game is killed, at each step of the copy: the game runs with its saves all the
// same, the next build shows them, and nothing is half there
TEST(UserDataHome, ACopyThatStopsAnywhereGoesOn){
    for (const char next : {'c', 'p'}){
        int steps = 0;
        for (int stop = 1; stop == 1 || steps >= stop - 1; stop++){
            HomeWorld world;
            world.putSlot(world.game, 9, 9, "", "slot-2");
            world.play('P', SLOT | SETTINGS);
            steps = 0;
            io::setAtomicFileFaultInjector([&](std::string_view, const fs::path&) {
                return ++steps >= stop ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
            });
            const LogCapture log;
            const fs::path folder = world.folderFor('c');
            io::setAtomicFileFaultInjector(nullptr);
            EXPECT_EQ(world.progressIn(folder, false).slot, 1u) << stop << ": never a start without the progress there is";
            if (folder == world.game){
                EXPECT_EQ(log.count(D_LOG_ERROR, "trying again at the next start"), 1u) << stop;
                // it went on in the old folder
                world.putSlot(world.game, 2, ++world.last, ID);
                TestTempDir::write(world.game / "UserSettings.xml", std::to_string(world.last));
            }
            const uint32_t last = world.last;
            const Progress seen = world.play(next, SLOT | SETTINGS);
            EXPECT_TRUE(seen.atLeast({last, last, 0, 0})) << next << stop << ": " << seen;
            // (when only the note that all is copied failed, the settings copied then are not replaced)
            EXPECT_TRUE(world.play('c').atLeast({last + 1, folder == world.game ? last + 1 : 1, 0, 0})) << next << stop;
            EXPECT_TRUE(fs::exists(world.user / "saves/slot-2.g9.jsave")) << next << stop;
        }
        EXPECT_GT(steps, 10);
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

// run_build asks where data:// will be: the same answer, and nothing is written
TEST(UserDataHome, InspectAnswersAsOpenAndWritesNothing){
    for (const std::string& order : buildOrders("PCpc", 2)){
        HomeWorld world;
        for (char build : order) world.play(build);
        for (const Method method : {Method::Prebuilt, Method::Compiled}){
            const bool record = fs::exists(world.user / userdata::RECORD_FILE);
            const fs::path answer = userdata::inspect(world.places(method));
            EXPECT_EQ(fs::exists(world.user / userdata::RECORD_FILE), record);
            EXPECT_EQ(answer, world.folderFor(method == Method::Prebuilt ? 'p' : 'c')) << order;
        }
    }
}

namespace {

    std::string testUserFolder;
    std::string testFolderOf(const std::string& id){ return testUserFolder + "/" + id; }

}

// The platform layers' call: a compiled game's id is built in, a prebuilt player's is game.json's
TEST(UserDataHome, OpensTheFolderOfTheGamesId){
    HomeWorld world;
    testUserFolder = (world.dir / "users").generic_string();
    const std::string idBefore = platformConfig().userDataId;
    platformConfig().userDataId.clear();
    EXPECT_EQ(userdata::openForGame("", testFolderOf), ".") << "no id: the working directory, as ever";
    EXPECT_EQ(userdata::openForGame("Arcade", testFolderOf), testUserFolder + "/Arcade");
    EXPECT_EQ(platformConfig().userDataId, "Arcade") << "the saves of a compiled game name it";
    platformConfig().userDataId = "Arcade";
    EXPECT_EQ(userdata::openForGame("", testFolderOf), ".") << "a prebuilt player: nothing was copied from its folder";
    for (const char* none : {".", ".."}){
        platformConfig().userDataId = none;
        EXPECT_EQ(userdata::openForGame("", testFolderOf), ".") << none;
    }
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
        void start(Method method){
            savegame::SaveGameStore::instance().reset();
            test::TestSystem::get().setUserDataPath(userdata::open(world.places(method)).generic_string());
            userdata::report();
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
    start(Method::Compiled);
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
    start(Method::Compiled);
    EXPECT_FALSE(FileUtils::exists("data://gone.json"));
    EXPECT_FALSE(FileUtils::exists("data://save.json"));
    EXPECT_EQ(TestTempDir::read(world.game / "save.json"), "old");
    EXPECT_EQ(TestTempDir::read(world.game / "log.txt"), "one\n");
}

// A path System.getUserDataPath() begins is followed too, before anything else asked for the file
TEST_F(UserDataHomeFiles, AnAbsolutePathInTheDataFolderFollows){
    TestTempDir::write(world.game / "clip.bin", std::string(3u << 20, 'v'));
    start(Method::Compiled);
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
    start(Method::Compiled);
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
    start(Method::Compiled);
    EXPECT_EQ(text("data://save.json"), "old");
    Log::removeListener(listener);
    EXPECT_EQ(heard, std::vector<std::string>{"names"}) << "(a line logged inside a listener is not heard again)";
}

// A copy that failed is not done: this run uses the old file throughout, and the next one copies it
TEST_F(UserDataHomeFiles, AFileThatCouldNotBeCopiedIsUsedWhereItIs){
    TestTempDir::write(world.game / "save.json", "old");
    start(Method::Compiled);
    io::setAtomicFileFaultInjector([](std::string_view at, const fs::path&) {
        return at == "write" ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
    });
    EXPECT_TRUE(FileUtils::exists("data://save.json"));
    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_EQ(text("data://save.json"), "old");
    EXPECT_FALSE(fs::exists(world.user / "save.json"));
    start(Method::Compiled);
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
    start(Method::Prebuilt);
    ASSERT_TRUE(store.write("campaign-1", "main", payload, {}, nullptr).ok());
    ASSERT_TRUE(store.flush().ok());
    platformConfig().userDataId = idBefore;
    ASSERT_TRUE(fs::exists(world.start / "saves/campaign-1.g1.jsave"));
    start(Method::Compiled);
    std::string loaded;
    savegame::ReadInfo info;
    EXPECT_TRUE(store.read("campaign-1", "main", loaded, info).ok());
    EXPECT_EQ(loaded, payload);
    EXPECT_TRUE(fs::exists(world.user / "saves/campaign-1.g1.jsave"));
}

}  // namespace io_UserDataHomeTest_cpp
