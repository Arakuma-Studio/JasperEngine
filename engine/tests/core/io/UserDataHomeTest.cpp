// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Where a desktop game's data:// is, and what happens to its saves when the build method changes
// (io/UserDataHome.h, docs/saved-data.md): real files in a temporary folder.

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
#include <map>
#include <set>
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

    std::string slotBytes(uint64_t generation, uint32_t progress, int64_t savedAtMs){
        savegame::SaveFile file;
        file.generation = generation;
        file.savedAtMs = savedAtMs;
        file.dataVersion = progress;
        file.metadata = savegame::buildMetadata({});
        return savegame::buildSaveFile(file);
    }

    // What a game stores its progress in
    enum class Kind { Slot, Settings, OwnFile };

    // One player's computer, and a game whose builds are started one after the other: 'p' and 'c' are
    // prebuilt and compiled builds of this engine, 'P' and 'C' of the ones before it
    class HomeWorld {
    public:
        explicit HomeWorld(Kind kind = Kind::Slot): kind(kind) {
            fs::create_directories(game);
            now = wallMs() - 40ll * 24 * 3600 * 1000;
        }
        ~HomeWorld(){ userdata::forget(); }

        userdata::Places places(Method method) const {
            userdata::Places out;
            out.method = method;
            out.perUser = user;
            out.start = start.empty() ? game : start;
            out.game = game;
            return out;
        }

        fs::path folderFor(char build){
            if (build == 'p') return userdata::open(places(Method::Prebuilt));
            if (build == 'c') return userdata::open(places(Method::Compiled));
            userdata::forget();
            const fs::path from = start.empty() ? game : start;
            if (build == 'P') return from;
            // before this engine: the settings alone, once
            fs::create_directories(user);
            if (!fs::exists(user / userdata::SETTINGS_MARKER)){
                if (fs::exists(from / "UserSettings.xml") && !fs::exists(user / "UserSettings.xml"))
                    fs::copy_file(from / "UserSettings.xml", user / "UserSettings.xml");
                TestTempDir::write(user / userdata::SETTINGS_MARKER, "x");
            }
            return user;
        }

        uint32_t progressIn(const fs::path& folder) const {
            if (kind != Kind::Slot){
                const fs::path file = kind == Kind::Settings ? folder / "UserSettings.xml" : userdata::requested("save.json", folder / "save.json");
                return fs::exists(file) ? static_cast<uint32_t>(std::stoul(TestTempDir::read(file))) : 0;
            }
            uint64_t generation = 0;
            return newest(folder, generation);
        }

        // Starts the build, returns the progress it shows, and makes some more
        uint32_t play(char build){
            const fs::path folder = folderFor(build);
            const uint32_t seen = progressIn(folder);
            last++;
            now += 3600 * 1000;
            if (kind == Kind::Slot){
                uint64_t generation = 0;
                newest(folder, generation);
                const std::string bytes = slotBytes(generation + 1, last, clock ? clock(last, now) : now);
                TestTempDir::write(folder / "saves" / savegame::slotFileName("hero-1", generation + 1), bytes);
                written.insert(bytes);
            } else {
                const fs::path file = kind == Kind::Settings ? folder / "UserSettings.xml" : userdata::requested("save.json", folder / "save.json");
                TestTempDir::write(file, std::to_string(last));
            }
            return seen;
        }

        // Every save ever written is still somewhere on the disk
        bool nothingLost() const {
            std::set<std::string> there;
            for (const auto& entry : fs::recursive_directory_iterator(dir.path()))
                if (entry.is_regular_file() && entry.path().extension() == ".jsave") there.insert(TestTempDir::read(entry.path()));
            return std::includes(there.begin(), there.end(), written.begin(), written.end());
        }

        TestTempDir dir{"userdatahome"};
        fs::path user = dir / "home/My_20Game";
        fs::path game = dir / "game";
        fs::path start;                 // empty: the game's folder
        uint32_t last = 0;
        int64_t (*clock)(uint32_t session, int64_t now) = nullptr;

    private:
        uint32_t newest(const fs::path& folder, uint64_t& best) const {
            uint32_t progress = 0;
            std::error_code ec;
            for (fs::directory_iterator it(folder / "saves", ec), end; !ec && it != end; it.increment(ec)){
                std::string slot;
                uint64_t generation = 0;
                bool corrupt = false;
                if (!savegame::parseSlotFileName(it->path().filename().string(), slot, generation, corrupt) || corrupt) continue;
                savegame::SaveFile file;
                savegame::SaveError error;
                if (generation <= best || !savegame::parseSaveFile(TestTempDir::read(it->path()), file, error)) continue;
                best = generation;
                progress = file.dataVersion;
            }
            return progress;
        }

        Kind kind;
        int64_t now = 0;
        std::set<std::string> written;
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

    // The orders in which a build of this engine did not show the progress made last
    std::vector<std::string> wrongOrders(const std::vector<std::string>& orders, Kind kind, int64_t (*clock)(uint32_t, int64_t) = nullptr){
        std::vector<std::string> wrong;
        for (const std::string& order : orders){
            HomeWorld world(kind);
            world.clock = clock;
            for (size_t i = 0; i < order.size(); i++){
                const uint32_t before = world.last;
                const uint32_t seen = world.play(order[i]);
                if ((order[i] == 'p' || order[i] == 'c') && seen != before){
                    wrong.push_back(order.substr(0, i + 1) + ": showed " + std::to_string(seen) + ", the last was " + std::to_string(before));
                    break;
                }
            }
            EXPECT_TRUE(world.nothingLost()) << order;
        }
        return wrong;
    }

    int64_t noTime(uint32_t, int64_t){ return 0; }
    int64_t clockSetBack(uint32_t session, int64_t now){ return now - session * 5ll * 3600 * 1000; }
    int64_t clockAhead(uint32_t session, int64_t now){ return session == 1 ? now + 400ll * 24 * 3600 * 1000 : now; }

}

// The whole table: each session saves, and the next build shows it, whatever the order (an older build of
// either method in between too). A build started twice in a row is in the next test
TEST(UserDataHome, EveryOrderOfBuildsShowsTheProgressMadeLast){
    std::vector<std::string> orders;
    for (const std::string& before : buildOrders("pcPC", 3))
        for (const char last : {'p', 'c'}) orders.push_back(before + last);
    std::erase_if(orders, [](const std::string& order) { return std::adjacent_find(order.begin(), order.end()) != order.end(); });
    EXPECT_EQ(wrongOrders(orders, Kind::Slot), std::vector<std::string>());
}

// The orders of this engine's builds, and one older method before them, never need the time
TEST(UserDataHome, TheOrderIsKnownWithoutAClock){
    std::vector<std::string> orders;
    for (const std::string& rest : buildOrders("pc", 3))
        for (const char first : {'p', 'c', 'P', 'C'}) orders.push_back(first + rest);
    for (const auto clock : {&noTime, &clockSetBack, &clockAhead}) EXPECT_EQ(wrongOrders(orders, Kind::Slot, clock), std::vector<std::string>());
    EXPECT_EQ(wrongOrders(orders, Kind::Settings), std::vector<std::string>());
    EXPECT_EQ(wrongOrders(orders, Kind::OwnFile), std::vector<std::string>());
}

// Two older builds saved in both places and the times cannot be believed: each method stays where it
// was, both saves stay, and the log says so
TEST(UserDataHome, WithoutABelievableTimeEachMethodKeepsItsOwnFolder){
    for (const auto clock : {&noTime, &clockSetBack, &clockAhead}){
        for (const char build : {'p', 'c'}){
            HomeWorld world;
            world.clock = clock;
            world.play('P');        // 1, in the game's folder
            world.play('P');        // 2
            world.play('C');        // 3, in the per-user folder
            world.play('C');        // 4
            const LogCapture log;
            EXPECT_EQ(world.play(build), build == 'p' ? 2u : 4u);
            EXPECT_EQ(log.count(D_LOG_WARN, "nothing tells which are the later ones"), 1u);
            // and goes on there
            EXPECT_EQ(world.play(build), 5u);
            EXPECT_TRUE(world.nothingLost());
        }
    }
}

// The per-user saves that later ones replaced are set aside, not deleted
TEST(UserDataHome, ReplacedSavesAreSetAside){
    HomeWorld world;
    world.play('C');
    world.play('P');
    const std::string first = TestTempDir::read(world.user / "saves/hero-1.g1.jsave");
    EXPECT_EQ(world.play('c'), 2u);
    EXPECT_EQ(TestTempDir::read(world.user / "replaced-saves-1/saves/hero-1.g1.jsave"), first);
    // once: the next start has nothing to replace
    EXPECT_EQ(world.play('c'), 3u);
    EXPECT_FALSE(fs::exists(world.user / "replaced-saves-2"));
}

// The start folder is not the game's own (a home folder, which other games' saves may be in)
TEST(UserDataHome, AnotherStartFolderFillsAnEmptyPlaceAndReplacesNothing){
    HomeWorld world;
    world.start = world.dir / "elsewhere";
    world.play('P');
    EXPECT_EQ(world.play('c'), 1u) << "copied: nothing was there";
    // saved in later, by this game or another
    world.play('P');
    EXPECT_EQ(world.play('c'), 2u);
    EXPECT_EQ(world.play('p'), 4u) << "the prebuilt build stays with the compiled one's saves";
    EXPECT_TRUE(world.nothingLost());

    HomeWorld own;
    own.start = own.dir / "elsewhere";
    own.play('C');
    own.play('P');
    const LogCapture log;
    EXPECT_EQ(own.play('c'), 1u) << "its own saves are never replaced from there";
    EXPECT_EQ(log.count(D_LOG_WARN, "perhaps of another game"), 1u);
}

// A compiled build started from another folder still finds what is in the game's; of two folders with
// saves the later ones, and without a believable time the start folder, which the prebuilt build read
TEST(UserDataHome, TheGameFolderIsLookedInToo){
    HomeWorld world;
    world.play('P');
    world.start = world.dir / "elsewhere";
    fs::create_directories(world.start);
    EXPECT_EQ(world.play('c'), 1u);

    for (const bool timed : {true, false}){
        HomeWorld both;
        if (!timed) both.clock = &noTime;
        both.start = both.dir / "elsewhere";
        both.play('P');
        both.start.clear();
        both.play('P');
        both.start = both.dir / "elsewhere";
        EXPECT_EQ(both.play('c'), timed ? 2u : 1u);
        EXPECT_TRUE(both.nothingLost());
    }
}

TEST(UserDataHome, SavesThePlayerDeletedStayDeleted){
    HomeWorld world;
    world.play('P');
    world.play('c');
    fs::remove_all(world.user / "saves");
    EXPECT_EQ(world.progressIn(world.folderFor('c')), 0u);
    EXPECT_EQ(world.progressIn(world.folderFor('p')), 0u);
    // unless the old folder was saved in since
    world.play('P');
    EXPECT_EQ(world.progressIn(world.folderFor('c')), 3u);
}

// The old folder is only read: a read-only one works, and nothing of it changes
TEST(UserDataHome, TheOldFolderIsOnlyRead){
    HomeWorld world;
    world.play('P');
    TestTempDir::write(world.game / "UserSettings.xml", "<userSettings/>");
    TestTempDir::write(world.game / "saves/hero-1.g7.jsave", "cut short");
    TestTempDir::write(world.game / "saves/notes.txt", "not a save");
    std::map<std::string, std::string> before;
    for (const auto& entry : fs::recursive_directory_iterator(world.game))
        if (entry.is_regular_file()) before[entry.path().string()] = TestTempDir::read(entry.path());
    fs::permissions(world.game / "saves", fs::perms::owner_write, fs::perm_options::remove);
    fs::permissions(world.game, fs::perms::owner_write, fs::perm_options::remove);
    EXPECT_EQ(world.progressIn(world.folderFor('c')), 1u);
    fs::permissions(world.game, fs::perms::owner_write, fs::perm_options::add);
    fs::permissions(world.game / "saves", fs::perms::owner_write, fs::perm_options::add);
    EXPECT_TRUE(fs::exists(world.user / "UserSettings.xml"));
    EXPECT_TRUE(fs::exists(world.user / "saves/hero-1.g7.jsave")) << "a damaged generation is the game's to recover from";
    EXPECT_FALSE(fs::exists(world.user / "saves/notes.txt"));
    std::map<std::string, std::string> after;
    for (const auto& entry : fs::recursive_directory_iterator(world.game))
        if (entry.is_regular_file()) after[entry.path().string()] = TestTempDir::read(entry.path());
    EXPECT_EQ(after, before);
}

// A full disk: the game goes on with the saves where they are, never without them, and the next start copies
TEST(UserDataHome, ACopyThatFailsLeavesTheGameWithItsSaves){
    for (const char* step : {"open", "write", "rename"}){
        HomeWorld world;
        world.play('P');
        world.play('P');
        io::setAtomicFileFaultInjector([&](std::string_view at, const fs::path& path) -> std::error_code {
            return at == step && path.string().find("incoming") != std::string::npos ? std::make_error_code(std::errc::no_space_on_device)
                                                                                      : std::error_code();
        });
        const LogCapture log;
        const uint32_t seen = world.play('c');
        io::setAtomicFileFaultInjector(nullptr);
        EXPECT_EQ(seen, 2u) << step;
        EXPECT_EQ(log.count(D_LOG_ERROR, "trying again at the next start"), 1u) << step;
        EXPECT_FALSE(fs::exists(world.user / "saves")) << step;
        EXPECT_EQ(world.play('c'), 3u) << step;
        EXPECT_TRUE(fs::exists(world.user / "saves")) << step;
    }
}

// The game was killed between setting the old saves aside and putting the later ones in their place
TEST(UserDataHome, AReplacementThatStoppedHalfwayIsFinished){
    for (const bool sourceGone : {false, true}){
        HomeWorld world;
        world.play('C');
        world.play('P');
        fs::create_directories(world.user / "replaced-saves-1");
        fs::rename(world.user / "saves", world.user / "replaced-saves-1/saves");
        const std::string source = fs::weakly_canonical(world.game).generic_string();
        TestTempDir::write(world.user / userdata::RECORD_FILE,
                           R"({"version":1,"sources":{},"replacingWith":")" + source + R"(","replacedInto":"replaced-saves-1"})");
        if (sourceGone) fs::remove_all(world.game / "saves");
        EXPECT_EQ(world.play('c'), sourceGone ? 1u : 2u);
        EXPECT_EQ(world.play('c'), 3u);
    }
}

// Older builds copied the settings once; a reset never brings them back, a missing per-user folder is made
TEST(UserDataHome, TheOldSettingsAreCopiedOnce){
    HomeWorld world(Kind::Settings);
    world.play('P');
    EXPECT_EQ(world.play('c'), 1u);
    EXPECT_TRUE(fs::exists(world.user / userdata::SETTINGS_MARKER)) << "an older build of the game looks for it";
    EXPECT_EQ(world.play('c'), 2u) << "the copy is not redone";
    fs::remove(world.user / "UserSettings.xml");
    EXPECT_EQ(world.progressIn(world.folderFor('c')), 0u) << "stale values never come back";

    HomeWorld older(Kind::Settings);
    older.play('P');
    older.play('C');
    fs::remove(older.user / "UserSettings.xml");
    EXPECT_EQ(older.progressIn(older.folderFor('c')), 0u) << "nor those an older build looked for";

    HomeWorld blocked;
    TestTempDir::write(blocked.dir / "home", "a file is in the way");
    EXPECT_EQ(blocked.folderFor('c'), blocked.game);
}

// A prebuilt game no compiled build of which ran here makes nothing outside its folder
TEST(UserDataHome, APrebuiltGameStaysInItsStartFolder){
    HomeWorld world;
    EXPECT_EQ(world.folderFor('p'), world.game);
    world.play('p');
    EXPECT_EQ(world.play('p'), 1u);
    EXPECT_FALSE(fs::exists(world.dir / "home"));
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
            EXPECT_EQ(answer, userdata::open(world.places(method))) << order;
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
    TestTempDir::write(world.dir / "users/Arcade/saves/hero-1.g1.jsave", slotBytes(1, 1, wallMs()));
    platformConfig().userDataId = "Arcade";
    EXPECT_EQ(userdata::openForGame("", testFolderOf), testUserFolder + "/Arcade") << "the compiled build's saves";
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

// SaveGame itself: a named slot of the prebuilt build in the game's folder, read by the compiled one
TEST_F(UserDataHomeFiles, SaveGameFindsANamedSlot){
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    std::string payload;
    savegame::SaveError saveError;
    ASSERT_TRUE(savegame::fromJson(nlohmann::json{{"gold", 40}}, payload, saveError));
    start(Method::Prebuilt);
    ASSERT_TRUE(store.write("campaign-1", "main", payload, {}, nullptr).ok());
    ASSERT_TRUE(store.flush().ok());
    ASSERT_TRUE(fs::exists(world.game / "saves/campaign-1.g1.jsave"));
    start(Method::Compiled);
    std::string loaded;
    savegame::ReadInfo info;
    EXPECT_TRUE(store.read("campaign-1", "main", loaded, info).ok());
    EXPECT_EQ(loaded, payload);
    EXPECT_TRUE(fs::exists(world.user / "saves/campaign-1.g1.jsave"));
}

}  // namespace io_UserDataHomeTest_cpp
