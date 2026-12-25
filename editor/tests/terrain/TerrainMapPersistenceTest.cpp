// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// When an edited map reaches its file (T1 R29-R32; AC21, AC22)

#include "TerrainProjectFixture.h"
#include "Engine.h"
#include "System.h"
#include "component/TerrainComponent.h"

#include "asset/EditedAssetFiles.h"
#include "command/type/TerrainMapDeltaCmd.h"
#include "io/AtomicFile.h"
#include "reload/HotReloadService.h"
#include "support/SystemTestAccess.h"
#include "util/PngWriter.h"
#include "util/TerrainMapFileWriter.h"
#include "window/TerrainEditWindow.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <memory>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace TerrainMapPersistenceTest_cpp {

using namespace terrainprojecttest;

namespace {

    std::string fileText(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    class TerrainMapPersistenceTest : public TerrainProjectFixture {
    protected:
        void SetUp() override {
            TerrainProjectFixture::SetUp();
            giveHeight16(64);
            settleFiles();
            onDisk = fileText(fileOf(HEIGHT_MAP));
            ASSERT_FALSE(onDisk.empty());
        }

        std::string onDisk;

        // A step that changed the map in memory
        void commitEdit(float delta = 3.0f) {
            EditorTerrainStore store(project.get(), scene->id, scene->scene, terrainEntity, terrain());
            terraincore::OverlayMapStore overlay(store);
            ASSERT_TRUE(runOn(overlay, raiseOp(delta)).ok);
            auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, terrainEntity, terrainEntity, overlay, false);
            overlay.discard();
            ASSERT_TRUE(history()->addCommandNoMerge(step));
        }

        // The file as the map's pixels would encode now
        std::vector<unsigned char> decodedFile() {
            TextureData data;
            EXPECT_TRUE(data.loadTextureFromFile(fileOf(HEIGHT_MAP).string().c_str()));
            data.setDataOwned(true);
            const unsigned char* pixels = static_cast<const unsigned char*>(data.getData());
            return std::vector<unsigned char>(pixels, pixels + data.getSize());
        }
    };

}

// AC21: a commit changes memory only; the writer sees nothing until the debounce
TEST_F(TerrainMapPersistenceTest, CommitDoesNotEncode) {
    TerrainMapPersistence& persistence = TerrainMapPersistence::get();
    const std::vector<unsigned char> before = bytesOf(HEIGHT_MAP);
    commitEdit();
    EXPECT_NE(bytesOf(HEIGHT_MAP), before);
    EXPECT_EQ(persistence.pendingCount(), 1u);

    // draining the writer alone finds no job: the file has not moved
    EXPECT_TRUE(TerrainMapFileWriter::get().flushAll());
    EXPECT_EQ(fileText(fileOf(HEIGHT_MAP)), onDisk);

    const double now = TerrainMapPersistence::clockSeconds();
    persistence.update(now);
    EXPECT_EQ(persistence.pendingCount(), 1u) << "a new edit restarted the second";
    EXPECT_FALSE(persistence.isDue(now));

    EXPECT_TRUE(persistence.isDue(now + TerrainMapPersistence::DEBOUNCE_SECONDS + 0.5));
    persistence.update(now + TerrainMapPersistence::DEBOUNCE_SECONDS + 0.5);
    EXPECT_EQ(persistence.pendingCount(), 0u);
    EXPECT_TRUE(TerrainMapFileWriter::get().flushAll());
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

TEST_F(TerrainMapPersistenceTest, UndoDoesNotEncode) {
    commitEdit();
    settleFiles();
    const std::string edited = fileText(fileOf(HEIGHT_MAP));
    ASSERT_NE(edited, onDisk);

    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(TerrainMapPersistence::get().pendingCount(), 1u);
    EXPECT_TRUE(TerrainMapFileWriter::get().flushAll());
    EXPECT_EQ(fileText(fileOf(HEIGHT_MAP)), edited) << "undo changed memory only";

    settleFiles();
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

// relative asset paths are below the project's assets, as the editor's Platform says: a map is read again from its file
class TerrainAssetsSystem : public System {
public:
    explicit TerrainAssetsSystem(std::string assets) : assets(std::move(assets)), previous(SystemTestAccess::swap(this)) {}
    ~TerrainAssetsSystem() override { SystemTestAccess::swap(previous); }
    std::string getAssetPath() override { return assets; }
    int getScreenWidth() override { return 1280; }
    int getScreenHeight() override { return 720; }
private:
    std::string assets;
    System* previous;
};

// #1637: another program changed the map's file (a pull)
class TerrainMapFileChangedTest : public TerrainMapPersistenceTest {
protected:
    std::string theirs;
    std::unique_ptr<TerrainAssetsSystem> assetsSystem;

    void SetUp() override {
        TerrainMapPersistenceTest::SetUp();
        assetsSystem = std::make_unique<TerrainAssetsSystem>(project->getAssetsPath().string());
        commitEdit(2.0f);
        settleFiles();
        theirs = fileText(fileOf(HEIGHT_MAP));
        ASSERT_NE(theirs, onDisk);
        ASSERT_TRUE(history()->undo());
        settleFiles();
        ASSERT_EQ(fileText(fileOf(HEIGHT_MAP)), onDisk);
        EditedAssetFiles::get().clear();
    }
    void TearDown() override {
        TerrainMapPersistence::get().forget(fileOf(HEIGHT_MAP).string());
        EditedAssetFiles::get().clear();
        TerrainMapPersistenceTest::TearDown();
        assetsSystem.reset();
    }

    void pull(const std::string& text) { jasperengine::test::TestTempDir::write(fileOf(HEIGHT_MAP), text); }
    void watcherReports() {
        HotReloadService& service = HotReloadService::get();
        service.attach(*project);
        service.apply(ChangeSet::fromPaths({fileOf(HEIGHT_MAP)}), ApplyOptions());
        service.detach();
    }
    std::set<fs::path> waits() { return {fileOf(HEIGHT_MAP).lexically_normal()}; }
    // the map as a new session has it: loaded from its file, nothing written yet
    void loadAgain() {
        Texture& texture = terrain().heightMap;
        const std::string path = texture.getPath(0);
        TerrainMapPersistence::get().forget(fileOf(HEIGHT_MAP).string());
        const std::string id = texture.getId();
        texture.destroy();
        TextureDataPool::remove(id);
        texture = Texture(path);
        const bool wasAsync = Engine::isAsyncLoading();
        Engine::setAsyncLoading(false);
        const bool loaded = TerrainMapUtils::hasLoadedData(texture);
        Engine::setAsyncLoading(wasAsync);
        ASSERT_TRUE(loaded);
        madeIds.push_back(texture.getId());
    }
};

TEST_F(TerrainMapFileChangedTest, AMapWithoutUnsavedStrokesFollowsIt) {
    commitEdit();
    settleFiles();
    pull(theirs);
    watcherReports();
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    EXPECT_FALSE(history()->canUndo()) << "the steps of the map that went";

    // the next stroke is made on it, and its write is nobody else's change
    commitEdit(1.0f);
    settleFiles();
    EXPECT_NE(fileText(fileOf(HEIGHT_MAP)), theirs);
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    watcherReports();
    EXPECT_TRUE(history()->canUndo());
}

TEST_F(TerrainMapFileChangedTest, AStrokeLeavesItAndAsks) {
    pull(theirs);
    commitEdit();
    const std::vector<unsigned char> mine = bytesOf(HEIGHT_MAP);
    settleFiles();
    EXPECT_TRUE(fileText(fileOf(HEIGHT_MAP)) == theirs) << "the stroke's write";
    EditedAssetFiles& files = EditedAssetFiles::get();
    EXPECT_EQ(files.waiting(), waits());
    watcherReports();
    EXPECT_EQ(bytesOf(HEIGHT_MAP), mine) << "the edits stay";
    scene->isModified = true;
    EXPECT_FALSE(project->saveSceneToPath(scene->id, project->getProjectPath() / scene->filepath)) << "the scene's save waits for the answer";
    EXPECT_TRUE(fileText(fileOf(HEIGHT_MAP)) == theirs) << "the scene's save";
    EXPECT_EQ(files.waiting(*project, *scene), waits());

    // Keep Mine
    files.keepMine(*project, fileOf(HEIGHT_MAP));
    settleFiles();
    EXPECT_EQ(decodedFile(), mine);
    EXPECT_TRUE(files.waiting().empty());

    // Reload
    pull(theirs);
    commitEdit(1.0f);
    settleFiles();
    ASSERT_EQ(files.waiting(), waits());
    files.reload(*project, fileOf(HEIGHT_MAP));
    settleFiles();
    EXPECT_TRUE(files.waiting().empty());
    EXPECT_TRUE(fileText(fileOf(HEIGHT_MAP)) == theirs);
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

// Asked while the map's own write has just reached the file (a scene saved at that moment)
TEST_F(TerrainMapFileChangedTest, TheEditorsOwnWriteIsNoChange) {
    commitEdit();
    const fs::path file = fileOf(HEIGHT_MAP);
    fs::path temp;
    int asked = 0;
    bool changed = false;
    io::setAtomicFileFaultInjector([&](std::string_view step, const fs::path& path) -> std::error_code {
        if (step == "write") temp = path;
        if (step != "rename" || path.filename() != file.filename()) return {};
        // the new file is in place, and the write has not returned yet
        fs::copy_file(temp, file, fs::copy_options::overwrite_existing);
        asked++;
        changed = EditedAssetFiles::get().askIfChanged(file, TerrainMapFileWriter::get().asRead(file.string()));
        return {};
    });
    settleFiles();
    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_EQ(asked, 1);
    EXPECT_FALSE(changed);
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

// Nothing was written in this session yet: the file is compared with what was loaded
TEST_F(TerrainMapFileChangedTest, TheFirstStrokeOfASessionAsksToo) {
    ASSERT_NO_FATAL_FAILURE(loadAgain());
    commitEdit();
    settleFiles();
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP)) << "the file is as it was loaded: written";
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());

    ASSERT_NO_FATAL_FAILURE(loadAgain());
    pull(theirs);
    commitEdit();
    settleFiles();
    EXPECT_TRUE(fileText(fileOf(HEIGHT_MAP)) == theirs);
    EXPECT_EQ(EditedAssetFiles::get().waiting(), waits());
}

// R29: no write during a stroke, however long it holds
TEST_F(TerrainMapPersistenceTest, AStrokeHoldsTheFile) {
    TerrainMapPersistence& persistence = TerrainMapPersistence::get();
    {
        EditorTerrainStore store(project.get(), scene->id, scene->scene, terrainEntity, terrain());
        store.beginStroke();
        terraincore::OverlayMapStore overlay(store);
        ASSERT_TRUE(runOn(overlay, raiseOp(2.0f)).ok);
        ASSERT_TRUE(overlay.flushToBase().ok);
        ASSERT_EQ(persistence.pendingCount(), 1u);
        const double later = TerrainMapPersistence::clockSeconds() + 60.0;
        EXPECT_FALSE(persistence.isDue(later));
        persistence.update(later);
        EXPECT_EQ(persistence.pendingCount(), 1u);
        overlay.discard();
    }
    const double later = TerrainMapPersistence::clockSeconds() + 60.0;
    EXPECT_TRUE(persistence.isDue(later)) << "the store's end of the stroke let it go";
}

// R30: the forced points write the current pixels
TEST_F(TerrainMapPersistenceTest, FlushPoints) {
    // scene save
    commitEdit();
    EXPECT_TRUE(project->saveSceneToPath(scene->id, project->getProjectPath() / "t1_flush.scene"));
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    EXPECT_EQ(TerrainMapPersistence::get().pendingCount(), 0u);

    // a reader that goes to disk
    commitEdit(1.0f);
    TextureData read;
    ASSERT_TRUE(TerrainMapUtils::loadTextureDataFromPath(project.get(), terrain().heightMap.getPath(0), read));
    const unsigned char* pixels = static_cast<const unsigned char*>(read.getData());
    EXPECT_EQ(std::vector<unsigned char>(pixels, pixels + read.getSize()), bytesOf(HEIGHT_MAP));

    // closing the project's writers
    commitEdit(1.0f);
    EXPECT_TRUE(TerrainMapPersistence::get().flushAll());
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

// R30: the end of the session (quit, project switch) writes the maps waiting for their debounce. The
// editor's Project is a static App's: left to ~Project, a quit wrote them during the process exit,
// through statics of the write path destroyed before it (SIGSEGV at exit)
TEST_F(TerrainMapPersistenceTest, EndingTheSessionWritesTheMaps) {
    commitEdit();
    ASSERT_EQ(TerrainMapPersistence::get().pendingCount(), 1u);
    project->endProjectSession();
    EXPECT_EQ(TerrainMapPersistence::get().pendingCount(), 0u);
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

// What is still waiting once the engine has shut down (a quit that did not end the session) is
// named on stderr and not written: ~Project and the writer's static teardown would reach the write
// path's statics and thread_locals after their destruction. In a child process: the job system
// stops there, and the writer's destructor runs at its exit
TEST_F(TerrainMapPersistenceTest, NothingIsWrittenAfterTheEngineShutDown) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    // (the child numbers its map file on its own: the reports are matched by folder and name)
    EXPECT_EXIT({
        commitEdit();
        const fs::path heightFile = fileOf(HEIGHT_MAP);
        const fs::path late = dir.path() / "late-write.png";
        jobs::shutdown();
        // queued on a stopped job system: no drain runs it, it waits for the writer's teardown
        TerrainMapFileWriter::get().enqueue(late, 4, 4, 4, 1, std::vector<unsigned char>(4 * 4 * 4, 120));
        project.reset();
        const bool untouched = fileText(heightFile) == onDisk && TerrainMapPersistence::get().pendingCount() == 0;
        // (no TearDown in the child)
        std::error_code ec;
        fs::remove_all(dir.path(), ec);
        std::exit(untouched ? 0 : 1);
    }, ::testing::ExitedWithCode(0),
        "not written at exit: .*terrain_maps.terrain_edit_.*_height_.*\\.png.*\n.*not written at exit: .*late-write\\.png");
}

// AC22 (R31): a failed write stays with the writer, keeps the scene modified, and says which file
TEST_F(TerrainMapPersistenceTest, FailedWriteKeepsSceneModifiedAndRaisesIssue) {
    commitEdit();
    const fs::path target = fileOf(HEIGHT_MAP);
    // a directory where the file goes: no atomic replace can land (permissions would not stop root)
    fs::remove(target);
    fs::create_directories(target / "in-the-way");

    EXPECT_FALSE(TerrainMapPersistence::get().flushAll());
    const std::vector<std::string> failed = TerrainMapPersistence::get().failedPaths();
    ASSERT_EQ(failed.size(), 1u);
    EXPECT_EQ(fs::path(failed[0]).filename(), target.filename());

    EXPECT_FALSE(project->saveSceneToPath(scene->id, project->getProjectPath() / "t1_failed.scene")) << "the save says the data is not durable";
    EXPECT_TRUE(scene->isModified);

    // made writable again: the next flush retries, and the issue clears
    fs::remove_all(target);
    EXPECT_TRUE(TerrainMapPersistence::get().flushAll());
    EXPECT_TRUE(TerrainMapPersistence::get().failedPaths().empty());
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
}

// A flush inside a job of the io-write channel (an async scene save cleans up terrain maps) writes
// the queue itself: the drain job is queued behind it on that one-at-a-time channel, so waiting
// for it never ended
TEST(TerrainMapFileWriter, AFlushInAnIoWriteJobWritesTheQueueItself) {
    jasperengine::test::TestTempDir dir("terrain-flush");
    const fs::path file = dir / "maps/height.png";
    fs::create_directories(file.parent_path());
    std::promise<bool> receipt;
    auto flushed = receipt.get_future();
    jobs::SubmitOptions options;
    options.name = "terrain-flush-test";
    jobs::Task<void> task = jobs::system().ioWriteChannel().submit([file, receipt = std::move(receipt)]() mutable {
        std::vector<unsigned char> pixels(4 * 4 * 4, 120);
        TerrainMapFileWriter::get().enqueue(file, 4, 4, 4, 1, pixels);
        receipt.set_value(TerrainMapFileWriter::get().flushAll());
    }, options);
    if (jobs::system().isSingleThreaded()) task.wait();
    ASSERT_EQ(flushed.wait_for(std::chrono::seconds(30)), std::future_status::ready) << "the flush waited on its own channel";
    task.get();
    EXPECT_TRUE(flushed.get());
    EXPECT_TRUE(fs::is_regular_file(file));
}

}  // namespace TerrainMapPersistenceTest_cpp
