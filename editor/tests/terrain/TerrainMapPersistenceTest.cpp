// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// When an edited map reaches its file (T1 R29-R32; AC21, AC22)

#include "TerrainProjectFixture.h"
#include "Engine.h"
#include "System.h"
#include "component/TerrainComponent.h"

#include "asset/EditedAssetFiles.h"
#include "command/UndoTimeline.h"
#include "command/type/SetAssetMetaCmd.h"
#include "command/type/TerrainMapDeltaCmd.h"
#include "command/type/TerrainTextureEditCmd.h"
#include "io/AtomicFile.h"
#include "reload/HotReloadService.h"
#include "support/SystemTestAccess.h"
#include "texture/CookedTextures.h"
#include "texture/TextureCookQueue.h"
#include "texture/TextureImportSettings.h"
#include "util/AssetDatabase.h"
#include "util/PngWriter.h"
#include "util/TerrainMapFileWriter.h"
#include "window/TerrainEditWindow.h"
#include "asset/AssetIndex.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <memory>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <thread>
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
        void commitEdit(float delta = 3.0f) { commitOp(raiseOp(delta)); }
        void commitOp(const terraincore::Op& op) {
            EditorTerrainStore store(project.get(), scene->id, scene->scene, terrainEntity, terrain());
            terraincore::OverlayMapStore overlay(store);
            ASSERT_TRUE(runOn(overlay, op).ok);
            auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, terrainEntity, terrainEntity, overlay, false);
            overlay.discard();
            ASSERT_TRUE(history()->addCommandNoMerge(step));
        }

        // The file as the map's pixels would encode now
        std::vector<unsigned char> decodedFile() { return decoded(fileOf(HEIGHT_MAP)); }
        static std::vector<unsigned char> decoded(const fs::path& file) {
            TextureData data;
            EXPECT_TRUE(data.loadTextureFromFile(file.string().c_str()));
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
    fs::path mapFile;
    std::unique_ptr<TerrainAssetsSystem> assetsSystem;

    void SetUp() override {
        TerrainMapPersistenceTest::SetUp();
        assetsSystem = std::make_unique<TerrainAssetsSystem>(project->getAssetsPath().string());
        mapFile = fileOf(HEIGHT_MAP);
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
        TerrainMapPersistence::get().forget(mapFile.string());
        EditedAssetFiles::get().clear();
        CookedTextures::reset();
        TerrainMapPersistenceTest::TearDown();
        assetsSystem.reset();
    }

    void pull(const std::string& text) { jasperengine::test::TestTempDir::write(mapFile, text); }
    // a flat height map of their own
    static std::string flatMap(int side, unsigned char fill) {
        const std::vector<unsigned char> pixels(static_cast<size_t>(side) * side * 2, fill);
        std::vector<unsigned char> png;
        EXPECT_TRUE(encodePng16(side, side, 1, pixels.data(), pixels.size(), png));
        return std::string(png.begin(), png.end());
    }
    void watcherReports() {
        HotReloadService& service = HotReloadService::get();
        service.attach(*project);
        service.apply(ChangeSet::fromPaths({fileOf(HEIGHT_MAP)}), ApplyOptions());
        service.detach();
    }
    void reimport() {
        project->getAssetIndex().waitUntilReady();
        TextureCookQueue& queue = TextureCookQueue::get();
        queue.attach(project.get());
        queue.invalidate(terrain().heightMap.getPath(0));
        queue.attach(nullptr);
    }
    std::set<fs::path> waits() { return {mapFile.lexically_normal()}; }
    bool knownOrHeld() { return TerrainMapFileWriter::get().knowsFile(mapFile.string()) || TerrainMapFileWriter::get().holds(mapFile.string()); }
    // the map as a new session has it: loaded from its file, nothing written yet
    void loadAgain(terraincore::MapId map = HEIGHT_MAP) {
        Texture& texture = *terrainMapTexture(terrain(), map);
        const std::string path = texture.getPath(0);
        TerrainMapPersistence::get().forget(fileOf(map).string());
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
    // The cook queue gives the textures their import settings, as in the editor
    struct AttachedCookQueue {
        explicit AttachedCookQueue(Project& project) {
            project.getAssetIndex().waitUntilReady();
            TextureCookQueue::get().attach(&project);
        }
        ~AttachedCookQueue() { TextureCookQueue::get().attach(nullptr); }
    };
    // Import settings that make less of an image of side 65: smaller, one 8-bit format
    void shrinkOnImport(const std::string& assetPath) {
        TextureImportSettings settings;
        settings.type = TextureImportType::Default;
        settings.maxSize = 32;
        SetAssetMetaCmd meta(project.get(), project->resolveAssetPath(assetPath), TextureImportSettings::metaKey, settings.serialize());
        ASSERT_TRUE(meta.execute());
    }
    // the pixels a scene opened now shows of a map
    std::vector<unsigned char> shownAgain(const std::string& path) {
        Texture texture(path);
        const bool wasAsync = Engine::isAsyncLoading();
        Engine::setAsyncLoading(false);
        const bool loaded = TerrainMapUtils::hasLoadedData(texture);
        Engine::setAsyncLoading(wasAsync);
        EXPECT_TRUE(loaded);
        if (!loaded) return {};
        madeIds.push_back(texture.getId());
        TextureData& data = texture.getData();
        const unsigned char* pixels = static_cast<const unsigned char*>(data.getData());
        return std::vector<unsigned char>(pixels, pixels + data.getSize());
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

// What is known of a map's file ends with the last scene that shows it: opened again, the map is the
// file as it is then
TEST_F(TerrainMapFileChangedTest, AClosedSceneLeavesNothingBehind) {
    commitEdit();
    settleFiles();
    ASSERT_TRUE(knownOrHeld());
    pull(theirs);
    commitEdit(1.0f);
    settleFiles();
    ASSERT_EQ(EditedAssetFiles::get().waiting(), waits());
    const std::string id = terrain().heightMap.getId();
    project->closeScene(scene->id, true);
    EXPECT_FALSE(knownOrHeld());
    EXPECT_EQ(TextureDataPool::get(id), nullptr) << "the strokes that went would be drawn again";
    EditedAssetFiles::get().update(*project);
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty()) << "asked about strokes nobody sees";
    EXPECT_TRUE(TerrainMapFileWriter::get().flushAll());
    EXPECT_TRUE(fileText(mapFile) == theirs);
}

// Nobody follows the file of a closed scene: opened again, the map is read from it
TEST_F(TerrainMapFileChangedTest, AChangeWhileItsSceneIsClosedIsShown) {
    commitEdit();
    settleFiles();
    const std::string path = terrain().heightMap.getPath(0);
    const std::vector<unsigned char> mine = bytesOf(HEIGHT_MAP);
    project->closeScene(scene->id, true);
    pull(theirs);
    ASSERT_NE(decoded(mapFile), mine);
    EXPECT_EQ(shownAgain(path), decoded(mapFile));
}

// Closed while the map's write is under way: it ends first
TEST_F(TerrainMapFileChangedTest, ASceneClosedDuringItsWriteLeavesNothingBehind) {
    commitEdit();
    const std::string path = terrain().heightMap.getPath(0);
    const std::vector<unsigned char> mine = bytesOf(HEIGHT_MAP);
    io::setAtomicFileFaultInjector([&](std::string_view step, const fs::path& file) -> std::error_code {
        if (step == "rename" && file.filename() == mapFile.filename()) std::this_thread::sleep_for(std::chrono::milliseconds(200));
        return {};
    });
    TerrainMapPersistence::get().update(TerrainMapPersistence::clockSeconds() + TerrainMapPersistence::DEBOUNCE_SECONDS + 0.5);
    project->closeScene(scene->id, true);
    EXPECT_FALSE(knownOrHeld());
    EXPECT_TRUE(TerrainMapFileWriter::get().flushAll());
    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_EQ(decoded(mapFile), mine);
    pull(theirs);
    EXPECT_EQ(shownAgain(path), decoded(mapFile));
}

// The pixels of a write that failed are the only copy of the strokes
TEST_F(TerrainMapFileChangedTest, AClosedScenesFailedWriteKeepsItsPixels) {
    commitEdit();
    const std::string path = terrain().heightMap.getPath(0);
    const std::vector<unsigned char> mine = bytesOf(HEIGHT_MAP);
    io::setAtomicFileFaultInjector([&](std::string_view step, const fs::path& file) -> std::error_code {
        return step == "rename" && file.filename() == mapFile.filename() ? std::make_error_code(std::errc::io_error) : std::error_code();
    });
    project->closeScene(scene->id, true);
    io::setAtomicFileFaultInjector(nullptr);
    ASSERT_EQ(TerrainMapPersistence::get().failedPaths().size(), 1u);
    ASSERT_NE(decoded(mapFile), mine);
    EXPECT_EQ(shownAgain(path), mine);
    EXPECT_TRUE(TerrainMapFileWriter::get().flushAll());
    EXPECT_EQ(decoded(mapFile), mine);
}

TEST_F(TerrainMapFileChangedTest, AClosedProjectLeavesNothingBehind) {
    pull(theirs);
    commitEdit();
    settleFiles();
    ASSERT_EQ(EditedAssetFiles::get().waiting(), waits());
    const uint32_t sceneId = scene->id;
    project->releaseScenes();
    EXPECT_EQ(CommandHandle::find(sceneId), nullptr) << "a step of the closed project is left for the next one";
    EXPECT_FALSE(knownOrHeld());
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    EXPECT_TRUE(fileText(mapFile) == theirs);
}

// The same window opens a copy of the project, whose scene has the same id: the steps of the first
// are not the copy's, an undo changes neither project's files
TEST_F(TerrainMapFileChangedTest, ACopyOpenedNextHasNoSteps) {
    commitEdit();
    settleFiles();
    const uint32_t sceneId = scene->id;
    ASSERT_TRUE(UndoTimeline::canUndo(sceneId));
    jasperengine::test::TestTempDir copy{"terrain-project-copy"};
    fs::copy(dir.path(), copy.path(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    const fs::path mapOfCopy = copy.path() / fs::relative(mapFile, dir.path());
    const std::string mine = fileText(mapFile);
    ASSERT_TRUE(fileText(mapOfCopy) == mine);

    ASSERT_TRUE(project->loadProject(copy.path(), false));
    scene = nullptr;
    ASSERT_NE(project->getScene(sceneId), nullptr) << "the copy's scene has the id of the first";
    EXPECT_FALSE(UndoTimeline::canUndo(sceneId));
    EXPECT_TRUE(UndoTimeline::entries(sceneId, true).empty());
    EXPECT_FALSE(UndoTimeline::undo(sceneId));
    settleFiles();
    EXPECT_TRUE(fileText(mapFile) == mine);
    EXPECT_TRUE(fileText(mapOfCopy) == mine);
    project->releaseScenes();   // before its folder goes
}

// A map of another format is converted in its own file at its first stroke
TEST_F(TerrainMapFileChangedTest, AConversionAsksToo) {
    const std::vector<unsigned char> grey(64 * 64, 0x40);
    const TerrainMapRef height(TerrainMapTarget::HeightMap);
    for (const bool changed : {false, true}) {
        ASSERT_TRUE(writePng(mapFile, 64, 64, 1, grey.data(), 64));
        ASSERT_NO_FATAL_FAILURE(loadAgain());
        ASSERT_EQ(terrain().heightMap.getData().getColorFormat(), ColorFormat::RED);
        if (changed) pull(theirs);
        ASSERT_TRUE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, height, 64, false));
        settleFiles();
        EXPECT_EQ(terrain().heightMap.getData().getColorFormat(), ColorFormat::RED16);
        EXPECT_EQ(EditedAssetFiles::get().waiting(), changed ? waits() : std::set<fs::path>());
        if (changed) EXPECT_TRUE(fileText(mapFile) == theirs);
        else EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    }
}

// Its import settings shrink the map and make it 8-bit for a build: the first stroke after the scene was
// opened wrote that over the file
TEST_F(TerrainMapFileChangedTest, AMapIsWrittenBackAtItsFilesSizeAndDepth) {
    AttachedCookQueue queue(*project);
    const int side = 65;
    const TerrainMapRef height(TerrainMapTarget::HeightMap), blend(TerrainMapTarget::BlendMap, 0);
    for (const TerrainMapRef& ref : {height, blend}) {
        const bool isHeight = ref == height;
        SCOPED_TRACE(isHeight ? "height" : "blend");
        const terraincore::MapId map = isHeight ? HEIGHT_MAP : BLEND_MAP;
        // (no neighbours alike, and a low byte that 8 bits do not keep)
        giveFileMap(ref, side, isHeight ? ColorFormat::RED16 : ColorFormat::RGBA, isHeight ? 1 : 4,
                    [&](size_t i) { return isHeight && i % 2 ? 0x40 + i % 7 : i * 37 + i / 251; });
        settleFiles();
        const fs::path file = fileOf(map);
        const std::vector<unsigned char> original = decoded(file);
        ASSERT_NO_FATAL_FAILURE(shrinkOnImport(terrainMapTexture(terrain(), map)->getPath(0)));
        ASSERT_NO_FATAL_FAILURE(loadAgain(map));

        // what a stroke of the mouse and an MCP tool's op both do first
        EXPECT_FALSE(TerrainMapUtils::needsEditableCopy(*terrainMapTexture(terrain(), map), scene->id, terrainEntity, ref));
        ASSERT_TRUE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, ref, 64, false));
        terraincore::Op op = raiseOp(3.0f);
        if (!isHeight) {
            op.type = terraincore::OpType::PaintLayer;
            op.layer = 1;
        }
        op.shape.radius = 10.0f;
        commitOp(op);
        settleFiles();
        const std::vector<unsigned char> painted = decoded(file);
        ASSERT_EQ(painted.size(), original.size()) << "the file's size or depth changed";
        EXPECT_NE(painted, original);
        const size_t texel = original.size() / (static_cast<size_t>(side) * side);
        size_t others = 0;
        for (int y = 0; y < side; y++) {
            for (int x = 0; x < side; x++) {
                // 128 m over 64 cells: the brush reaches 5 texels, and a texel more
                if (std::abs(x - side / 2) <= 6 && std::abs(y - side / 2) <= 6) continue;
                const size_t at = (static_cast<size_t>(y) * side + x) * texel;
                others += !std::equal(original.begin() + at, original.begin() + at + texel, painted.begin() + at);
            }
        }
        EXPECT_EQ(others, 0u) << "texels the brush never reached";

        ASSERT_TRUE(history()->undo());
        settleFiles();
        EXPECT_TRUE(decoded(file) == original) << "undo gives the samples back bit for bit";
        EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    }
}

// Whatever made the pixels in memory less than the file: they do not take its place
TEST_F(TerrainMapFileChangedTest, AnEditNeverMakesTheFileLess) {
    TerrainMapFileWriter& writer = TerrainMapFileWriter::get();
    const std::string before = fileText(mapFile);
    const auto edit = [&](int side, int bytesPerChannel) {
        writer.enqueue(mapFile, side, side, 1, bytesPerChannel, std::vector<unsigned char>(static_cast<size_t>(side) * side * bytesPerChannel, 0x22));
        return writer.flushAll();
    };
    ASSERT_TRUE(writer.isKnownFile(mapFile.string(), {reinterpret_cast<const uint8_t*>(before.data()), before.size()}));
    EXPECT_FALSE(edit(32, 2)) << "a smaller map";
    EXPECT_TRUE(fileText(mapFile) == before);
    EXPECT_FALSE(edit(128, 2)) << "a larger one";
    EXPECT_FALSE(edit(64, 1)) << "fewer bits";
    EXPECT_TRUE(fileText(mapFile) == before);
    EXPECT_TRUE(writer.holds(mapFile.string())) << "the edit is kept";
    EXPECT_EQ(writer.failedPaths(), std::vector<std::string>{mapFile.string()});
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty()) << "no other program changed it";
    EXPECT_TRUE(edit(64, 2));
    EXPECT_NE(fileText(mapFile), before);

    // a step that sets the map does, and its undo gives the other one back
    const TerrainMapRef height(TerrainMapTarget::HeightMap);
    TerrainMapSnapshot large = TerrainMapUtils::captureSnapshot(project.get(), terrain().heightMap, true);
    TerrainMapSnapshot small = large;
    small.width = small.height = 32;
    small.pixels.assign(32 * 32 * 2, 0x35);
    ASSERT_TRUE(history()->addCommandNoMerge(new TerrainTextureEditCmd(project.get(), scene->id, terrainEntity, height, large, small)));
    settleFiles();
    EXPECT_EQ(decodedFile(), small.pixels);
    ASSERT_TRUE(history()->undo());
    settleFiles();
    EXPECT_EQ(decodedFile(), large.pixels);
}

// Maps an earlier version wrote as 8-bit RGBA: what went is gone, and they are painted on as 16-bit ones
TEST_F(TerrainMapFileChangedTest, AMapThatLostItsDepthIsStillEdited) {
    std::vector<unsigned char> rgba(64 * 64 * 4);
    for (size_t i = 0; i < rgba.size(); i++) rgba[i] = i % 4 == 3 ? 255 : static_cast<unsigned char>(i / 4 * 11);
    ASSERT_TRUE(writePng(mapFile, 64, 64, 4, rgba.data(), 64 * 4));
    ASSERT_NO_FATAL_FAILURE(loadAgain());
    const TerrainMapRef height(TerrainMapTarget::HeightMap);
    const TerrainMapSnapshot before = TerrainMapUtils::captureSnapshot(project.get(), terrain().heightMap, true);
    ASSERT_TRUE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, height, 64, false));
    commitEdit();
    settleFiles();
    const std::vector<unsigned char> painted = decodedFile();
    ASSERT_EQ(painted.size(), 64u * 64u * 2u);
    EXPECT_EQ(painted, bytesOf(HEIGHT_MAP));
    EXPECT_EQ(painted[2], rgba[4]) << "each level at its 16-bit equal";
    EXPECT_EQ(painted[3], rgba[4]);
    ASSERT_TRUE(history()->undo());
    TerrainMapUtils::applySnapshotToTexture(project.get(), terrain().heightMap, before);
    settleFiles();
    EXPECT_EQ(decodedFile(), rgba);
}

// An image of the project bound as the height map is copied at its own size, and never written
TEST_F(TerrainMapFileChangedTest, AnImageIsCopiedAtItsOwnSizeAndDepth) {
    AttachedCookQueue queue(*project);
    const int side = 65;
    std::vector<unsigned char> heights(static_cast<size_t>(side) * side * 2);
    for (size_t i = 0; i < heights.size(); i++) heights[i] = static_cast<unsigned char>(i * 37 + i / 251);
    const fs::path image = project->resolveAssetPath("textures/heights.png");
    fs::create_directories(image.parent_path());
    ASSERT_TRUE(writeGray16Png(image, side, side, heights.data(), heights.size()));
    const std::string imageText = fileText(image);
    ASSERT_NO_FATAL_FAILURE(shrinkOnImport("textures/heights.png"));
    terrain().heightMap = Texture("textures/heights.png");
    madeIds.push_back(terrain().heightMap.getId());
    ASSERT_NO_FATAL_FAILURE(loadAgain());
    const TerrainMapSnapshot before = TerrainMapUtils::captureSnapshot(project.get(), terrain().heightMap, true);
    EXPECT_EQ(before.width, side);

    ASSERT_TRUE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, TerrainMapRef(TerrainMapTarget::HeightMap), 64, false));
    settleFiles();
    EXPECT_NE(fileOf(HEIGHT_MAP), image);
    EXPECT_TRUE(decodedFile() == heights);

    TerrainMapUtils::applySnapshotToTexture(project.get(), terrain().heightMap, before);
    settleFiles();
    EXPECT_EQ(terrain().heightMap.getPath(0), "textures/heights.png");
    EXPECT_TRUE(fileText(image) == imageText);
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
}

// Nothing was read or written of a file that is there
TEST_F(TerrainMapFileChangedTest, AFileNobodyReadIsNotWrittenOver) {
    TerrainMapPersistence::get().forget(mapFile.string());
    pull(theirs);
    TerrainMapFileWriter::get().enqueue(mapFile, 2, 2, 1, 2, std::vector<unsigned char>(8, 0x10));
    TerrainMapFileWriter::get().flushAll();
    EXPECT_TRUE(fileText(mapFile) == theirs);
    EXPECT_EQ(EditedAssetFiles::get().waiting(), waits());
}

TEST_F(TerrainMapFileChangedTest, AMapOfAnotherSizeIsTaken) {
    pull(flatMap(129, 0x30));
    watcherReports();
    ASSERT_EQ(bytesOf(HEIGHT_MAP).size(), 129u * 129u * 2u);
    commitEdit();
    settleFiles();
    EXPECT_NE(fileText(mapFile), flatMap(129, 0x30));
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
}

// The file is read, never a cook of it that may be older
TEST_F(TerrainMapFileChangedTest, ACookOfItIsNotRead) {
    int asked = 0;
    // (CookedTextures::reset, in TearDown, keeps the provider)
    struct GiveBackProvider {
        ~GiveBackProvider() { CookedTextures::setProvider(nullptr, ""); }
    } giveBack;
    CookedTextures::setProvider([&asked](const std::string&, CookedTextureEntry& out) {
        asked++;
        out.file = "no-such-cook.ktx2";
        return true;
    }, "desktop");
    pull(theirs);
    watcherReports();
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    EXPECT_EQ(asked, 0);
}

// Reimport, with the watcher off or before its report
TEST_F(TerrainMapFileChangedTest, AReimportTakesItToo) {
    commitEdit();
    settleFiles();
    pull(theirs);
    reimport();
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    EXPECT_FALSE(history()->canUndo()) << "the steps of the map that went";

    commitEdit(1.0f);
    settleFiles();
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty()) << "the version that was taken is asked about";
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
    // the same file again: the strokes' steps stay
    reimport();
    EXPECT_TRUE(history()->canUndo());
}

TEST_F(TerrainMapFileChangedTest, AReimportLeavesStrokesThatWaitForTheAnswer) {
    pull(theirs);
    commitEdit();
    const std::vector<unsigned char> mine = bytesOf(HEIGHT_MAP);
    settleFiles();
    EditedAssetFiles& files = EditedAssetFiles::get();
    ASSERT_EQ(files.waiting(), waits());
    reimport();
    EXPECT_EQ(bytesOf(HEIGHT_MAP), mine);
    EXPECT_EQ(files.waiting(), waits());
    files.keepMine(*project, mapFile);
    settleFiles();
    EXPECT_EQ(decodedFile(), mine);
}

// Reload of a file that does not decode: the strokes stay, and so does the question
TEST_F(TerrainMapFileChangedTest, AReloadThatFailsStillAsks) {
    pull("no image");
    commitEdit();
    const std::vector<unsigned char> mine = bytesOf(HEIGHT_MAP);
    settleFiles();
    EditedAssetFiles& files = EditedAssetFiles::get();
    ASSERT_EQ(files.waiting(), waits());
    files.reload(*project, mapFile);
    EXPECT_EQ(files.waiting(), waits());
    EXPECT_EQ(bytesOf(HEIGHT_MAP), mine);
    pull(theirs);
    files.reload(*project, mapFile);
    EXPECT_TRUE(files.waiting().empty());
    EXPECT_EQ(decodedFile(), bytesOf(HEIGHT_MAP));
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
