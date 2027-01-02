// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// An edit writes only files of its terrain's own: an image assigned as a map, or the map a duplicate
// shares, is moved to a file of the terrain's in the edit's undo step (EditorTerrainStore, TerrainOwnMaps).
// Every writer of the editor is here, with the files compared byte for byte.

#include "TerrainProjectFixture.h"
#include "Engine.h"
#include "Stream.h"
#include "component/SplineComponent.h"
#include "io/StrippedAssets.h"

#include "foliage/FoliageOpRunner.h"
#include "noise/NoiseGraphRuntime.h"
#include "noise/TerrainGeneration.h"
#include "noise/TerrainPresets.h"
#include "object/TerrainOpsJson.h"
#include "command/type/SetAssetMetaCmd.h"
#include "command/type/TerrainTextureEditCmd.h"
#include "support/QueuedEditorHost.h"
#include "terrain/FoliageOps.h"
#include "terrain/TerrainIssues.h"
#include "terrain/TerrainOpsUndo.h"
#include "texture/TextureCookQueue.h"
#include "mcp/McpValues.h"
#include "texture/TextureImportSettings.h"
#include "util/PngWriter.h"
#include "util/TerrainMapFileWriter.h"
#include "util/TerrainSplineBake.h"
#include "window/TerrainEditWindow.h"
#include "asset/AssetIndex.h"

#include "imgui.h"
#include "json.hpp"

#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <utility>

namespace TerrainOwnMapsTest_cpp {

using namespace terrainprojecttest;

namespace {

    constexpr terraincore::MapId HOLE_MAP{terraincore::MapKind::Hole, 0};
    constexpr int SIDE = 65;

    using Bytes = std::vector<unsigned char>;

    Bytes fileBytes(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        return Bytes(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }

    struct AttachedCookQueue {
        explicit AttachedCookQueue(Project& project) {
            project.getAssetIndex().waitUntilReady();
            TextureCookQueue::get().attach(&project);
        }
        ~AttachedCookQueue() { TextureCookQueue::get().attach(nullptr); }
    };

    class TerrainOwnMapsTest : public TerrainProjectFixture {
    protected:
        std::unique_ptr<TerrainAssetsSystem> assetsSystem;
        bool wasAsync = false;
        Entity other = NULL_ENTITY;
        Entity road = NULL_ENTITY;

        void SetUp() override {
            TerrainProjectFixture::SetUp();
            assetsSystem = std::make_unique<TerrainAssetsSystem>(project->getAssetsPath().string());
            wasAsync = Engine::isAsyncLoading();
            Engine::setAsyncLoading(false);
            terraincore::registerFoliageOps();
            noise::registerNoiseKind();
        }
        void TearDown() override {
            Engine::setAsyncLoading(wasAsync);
            Engine::setAsyncLoadingOutsideGame(false);
            TerrainProjectFixture::TearDown();
            assetsSystem.reset();
        }

        // What moves unused maps away runs at a close, and knows the files alone: the scene is saved first
        void saveAndCollect() {
            ASSERT_TRUE(project->saveSceneToPath(scene->id, project->getProjectPath() / scene->filepath));
            TerrainEditWindow::collectUnusedTerrainMaps(project.get());
        }

        Texture& texture(terraincore::MapId map, Entity entity = NULL_ENTITY) {
            return *terrainMapTexture(entity == NULL_ENTITY ? terrain() : scene->scene->getComponent<TerrainComponent>(entity), map);
        }

        // A value of its own in each texel; the heights low enough to be raised
        static unsigned char valueAt(terraincore::MapId map, size_t byte) {
            if (map.kind == terraincore::MapKind::Hole) return 255;
            if (map.kind == terraincore::MapKind::Blend) return byte % 4 == 3 ? 255 : static_cast<unsigned char>(byte % 40);
            if (map.kind == terraincore::MapKind::Density) return static_cast<unsigned char>(byte % 90);
            return static_cast<unsigned char>(byte % 2 ? 0x20 + byte / 2 % 7 : byte * 37);
        }

        void assignImage(terraincore::MapId map, int heightBits = 16) {
            const int channels = map.kind == terraincore::MapKind::Blend ? 4 : 1;
            const int step = map.kind == terraincore::MapKind::Height ? heightBits / 8 : 1;
            Bytes pixels(static_cast<size_t>(SIDE) * SIDE * channels * step);
            for (size_t i = 0; i < pixels.size(); i++) pixels[i] = valueAt(map, i);
            const std::string path = "textures/land_" + std::to_string(static_cast<int>(map.kind)) + ".png";
            const fs::path file = project->resolveAssetPath(path);
            fs::create_directories(file.parent_path());
            if (step == 2) ASSERT_TRUE(writeGray16Png(file, SIDE, SIDE, pixels.data(), pixels.size()));
            else ASSERT_TRUE(writePng(file, SIDE, SIDE, channels, pixels.data(), SIDE * channels));
            TerrainMapUtils::ensureMapSlot(terrain(), TerrainMapUtils::refOfMap(map));
            texture(map) = Texture(path);
            ASSERT_TRUE(TerrainMapUtils::hasLoadedData(texture(map)));
            madeIds.push_back(texture(map).getId());
        }

        // A Max Size under the assigned image's size: it loads smaller than its file
        void shrinkOnImport(terraincore::MapId map) {
            const std::string path = texture(map).getPath(0);
            TextureImportSettings settings;
            settings.maxSize = 32;
            SetAssetMetaCmd meta(project.get(), project->resolveAssetPath(path), TextureImportSettings::metaKey, settings.serialize());
            ASSERT_TRUE(meta.execute());
            const std::string id = texture(map).getId();
            texture(map).destroy();
            TextureDataPool::remove(id);
            texture(map) = Texture(path);
            ASSERT_TRUE(TerrainMapUtils::hasLoadedData(texture(map)));
            ASSERT_LT(texture(map).getData().getWidth(), SIDE);
        }

        // What duplicating a terrain leaves: its maps are the original's files
        void shareMap(terraincore::MapId map) {
            if (other == NULL_ENTITY) {
                other = addTerrain();
                scene->scene->getComponent<TerrainComponent>(other).foliageLayers.resize(1);
            }
            const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
            const bool blend = map.kind == terraincore::MapKind::Blend, height = map.kind == terraincore::MapKind::Height;
            giveFileMap(ref, SIDE, blend ? ColorFormat::RGBA : height ? ColorFormat::RED16 : ColorFormat::RED, blend ? 4 : 1,
                        [&](size_t i) { return valueAt(map, i); }, other);
            TerrainMapUtils::ensureMapSlot(terrain(), ref);
            texture(map) = texture(map, other);
            texture(map).setReleaseDataAfterLoad(false);
        }

        struct Writer {
            const char* name;
            std::vector<terraincore::MapId> maps;
            // False with the reason; what it adds to the history is one step
            std::function<bool(std::string& error)> edit;
        };

        std::vector<terraincore::Op> opsOf(const char* json) {
            const terraincore::OpSpace space = terraincore::OpSpace::of(Matrix4(), Vector3(), Vector3(1.0f), false, false);
            terraincore::OpJsonParser parser(space, {});
            std::vector<terraincore::Op> ops;
            EXPECT_TRUE(parser.parseList(nlohmann::json::parse(json), ops)) << parser.error;
            return ops;
        }

        bool grouped(const std::function<bool()>& run) {
            const size_t mark = history()->mark();
            const bool ok = run();
            if (ok) history()->groupSince(mark);
            return ok;
        }

        // (0: at the size of the map that is there)
        bool generate(int resolution, std::string& error) {
            GenerationRequest request;
            graph::LoadReport report;
            request.graph = graph::load(TerrainPresets::json("plains"), report);
            request.displayName = "Plains";
            request.seed = 3;
            request.resolution = resolution;
            request.applyTo.layers = request.applyTo.density = false;
            editor::test::QueuedEditorHost host;
            editor::test::HostScope scope(host);
            bool done = false, ok = false;
            const auto run = TerrainGeneration::start(project.get(), scene->id, terrainEntity, std::move(request), [&](const GenerationResult& result) {
                error = result.error;
                ok = result.ok;
                done = true;
            });
            return host.runUntil(done) && ok;
        }

        std::vector<Writer> writers() {
            static const char* OPS = R"([
                {"op": "raise", "delta": 3, "shape": {"type": "circle", "center": [0, 0], "radius": 12}},
                {"op": "paint_layer", "layer": 1, "strength": 1, "shape": {"type": "circle", "center": [0, 0], "radius": 12}},
                {"op": "cut_holes", "shape": {"type": "circle", "center": [20, 0], "radius": 6}},
                {"op": "paint_density", "layer": 0, "strength": 1, "shape": {"type": "circle", "center": [0, 0], "radius": 12}}])";
            const std::vector<terraincore::MapId> all = {HEIGHT_MAP, HOLE_MAP, BLEND_MAP, DENSITY_MAP};
            if (road == NULL_ENTITY) addRoad();
            return {
                {"edit_terrain", all, [this](std::string& error) {
                    const std::vector<terraincore::Op> ops = opsOf(OPS);
                    const terraincore::TerrainOpResult preview = previewTerrainOps(project.get(), scene, terrainEntity, ops, {});
                    terraincore::TerrainOpResult reported;
                    return grouped([&]() { return applyTerrainOpsWithUndo(project.get(), scene, terrainEntity, ops, {}, preview, "Edit Terrain", reported, error); });
                }},
                {"edit_terrain's job", all, [this](std::string& error) {
                    const auto snapshot = snapshotTerrainMaps(project.get(), scene, terrainEntity);
                    const terraincore::TerrainOpResult result = terraincore::applyOps(*snapshot->overlay, opsOf(OPS), {});
                    return grouped([&]() { return commitTerrainOpsWithUndo(project.get(), scene, terrainEntity, *snapshot, result, "Edit Terrain", error); });
                }},
                {"Apply Spline to Terrain", {HEIGHT_MAP}, [this](std::string& error) {
                    TerrainBakeChanges changes;
                    return TerrainSplineBake::apply(project.get(), scene->id, road, changes, error);
                }},
                {"Live Terrain", {HEIGHT_MAP}, [this](std::string& error) {
                    TerrainSplineLiveSession session;
                    if (!session.begin(project.get(), scene->id, road, error)) return false;
                    session.end();
                    return true;
                }},
                {"a density scatter", {DENSITY_MAP}, [this](std::string& error) {
                    FoliageOpRunner::Request request;
                    request.sceneId = scene->id;
                    request.terrain = terrainEntity;
                    request.undoName = "Scatter Foliage";
                    request.ops = opsOf(R"([{"op": "scatter_by_rules", "target": {"detail_layer": 0}, "density": 0.5, "seed": 1,
                                             "shape": {"type": "circle", "center": [0, 0], "radius": 20}}])");
                    editor::test::QueuedEditorHost host;
                    editor::test::HostScope scope(host);
                    bool done = false;
                    FoliageOpRunner::start(project.get(), request, [&](const FoliageOpRunner::Outcome& outcome) {
                        error = outcome.error;
                        done = true;
                    });
                    return host.runUntil(done) && error.empty();
                }},
                {"Generate", {HEIGHT_MAP}, [this](std::string& error) { return generate(0, error); }},
            };
        }

        void addRoad() {
            Scene* s = scene->scene;
            road = s->createEntity();
            s->addComponent<Transform>(road, {});
            SplineComponent spline;
            spline::SplineKnot a;
            a.position = Vector3(-20.0f, 3.0f, 0.0f);
            a.radius = 3.0f;
            spline::SplineKnot b = a;
            b.position = Vector3(20.0f, 3.0f, 0.0f);
            spline.spline.setKnots({a, b});
            spline.terrain.terrain = terrainEntity;
            s->addComponent<SplineComponent>(road, spline);
        }

        Bytes decoded(const fs::path& file) {
            TextureData data;
            EXPECT_TRUE(data.loadTextureFromFile(file.string().c_str())) << file;
            data.setDataOwned(true);
            const unsigned char* pixels = static_cast<const unsigned char*>(data.getData());
            return Bytes(pixels, pixels + data.getSize());
        }

        bool isOwn(terraincore::MapId map) {
            return TerrainMapUtils::isOwnedEditableTexturePath(texture(map).getPath(0), scene->id, terrainEntity, TerrainMapUtils::refOfMap(map));
        }

        // The edit, a save, its undo, a save, its redo: the files the maps came from stay byte for byte
        void expectOwnFiles(const Writer& writer) {
            struct Before {
                std::string path;
                fs::path file;
                Bytes stored;
                Bytes shown;
            };
            std::vector<Before> before;
            settleFiles();
            for (const terraincore::MapId& map : writer.maps) {
                before.push_back({texture(map).getPath(0), fileOf(map), fileBytes(fileOf(map)), bytesOf(map)});
                ASSERT_FALSE(before.back().stored.empty());
            }
            const auto expectSourcesAsTheyWere = [&](const char* when) {
                settleFiles();
                for (size_t i = 0; i < writer.maps.size(); i++) {
                    EXPECT_TRUE(fileBytes(before[i].file) == before[i].stored) << when << ": " << before[i].path << " was written";
                    if (other == NULL_ENTITY) continue;
                    EXPECT_EQ(texture(writer.maps[i], other).getPath(0), before[i].path) << when << ": the original's reference";
                }
            };

            const size_t position = history()->position();
            std::string error;
            ASSERT_TRUE(writer.edit(error)) << error;
            EXPECT_EQ(history()->position(), position + 1) << "one undo step";
            expectSourcesAsTheyWere("the edit");
            std::vector<std::pair<std::string, Bytes>> edited;
            for (size_t i = 0; i < writer.maps.size(); i++) {
                EXPECT_TRUE(isOwn(writer.maps[i])) << texture(writer.maps[i]).getPath(0);
                edited.emplace_back(texture(writer.maps[i]).getPath(0), bytesOf(writer.maps[i]));
                EXPECT_TRUE(edited.back().second != before[i].shown) << "the edit changed nothing";
                EXPECT_TRUE(decoded(fileOf(writer.maps[i])) == edited.back().second) << "the own file holds the edit";
                madeIds.push_back(texture(writer.maps[i]).getId());
            }

            for (const bool collected : {false, true}) {
                SCOPED_TRACE(collected ? "the unused copy was collected" : "the copy is there");
                ASSERT_TRUE(history()->undo()) << history()->lastRefusal();
                for (size_t i = 0; i < writer.maps.size(); i++) {
                    EXPECT_EQ(texture(writer.maps[i]).getPath(0), before[i].path);
                    EXPECT_TRUE(bytesOf(writer.maps[i]) == before[i].shown) << "undo gives the picture back";
                }
                expectSourcesAsTheyWere("the undo");
                if (collected) {
                    ASSERT_NO_FATAL_FAILURE(saveAndCollect());
                    for (const auto& [path, bytes] : edited) EXPECT_FALSE(fs::exists(project->resolveAssetPath(path))) << path << " was not collected";
                }
                ASSERT_TRUE(history()->redo()) << history()->lastRefusal();
                expectSourcesAsTheyWere("the redo");
                for (size_t i = 0; i < writer.maps.size(); i++) {
                    EXPECT_EQ(texture(writer.maps[i]).getPath(0), edited[i].first);
                    EXPECT_TRUE(bytesOf(writer.maps[i]) == edited[i].second);
                    EXPECT_TRUE(decoded(fileOf(writer.maps[i])) == edited[i].second);
                }
            }
            ASSERT_TRUE(history()->undo());
            expectSourcesAsTheyWere("the last undo");
        }
    };

}

TEST_F(TerrainOwnMapsTest, AnAssignedImageIsNeverWritten) {
    for (const Writer& writer : writers()) {
        SCOPED_TRACE(writer.name);
        for (const terraincore::MapId& map : {HEIGHT_MAP, HOLE_MAP, BLEND_MAP, DENSITY_MAP}) ASSERT_NO_FATAL_FAILURE(assignImage(map));
        ASSERT_NO_FATAL_FAILURE(expectOwnFiles(writer));
    }
}

TEST_F(TerrainOwnMapsTest, ADuplicateLeavesTheOriginalsMapsAlone) {
    for (const Writer& writer : writers()) {
        SCOPED_TRACE(writer.name);
        for (const terraincore::MapId& map : {HEIGHT_MAP, HOLE_MAP, BLEND_MAP, DENSITY_MAP}) ASSERT_NO_FATAL_FAILURE(shareMap(map));
        ASSERT_NO_FATAL_FAILURE(expectOwnFiles(writer));
    }
}

// Another size is a new map in a file of its own: the one it replaces, whoever's it is, keeps its file
TEST_F(TerrainOwnMapsTest, GenerateAtAnotherSizeReplacesTheMap) {
    constexpr int OTHER_SIDE = 33;
    const std::pair<const char*, std::function<void()>> cases[] = {
        {"its own map", [&]() {
            giveFileMap(TerrainMapRef(TerrainMapTarget::HeightMap), SIDE, ColorFormat::RED16, 1, [](size_t i) { return valueAt(HEIGHT_MAP, i); });
        }},
        {"an assigned image", [&]() { assignImage(HEIGHT_MAP); }},
        {"the map of a duplicate", [&]() { shareMap(HEIGHT_MAP); }},
    };
    for (const auto& [name, give] : cases) {
        SCOPED_TRACE(name);
        ASSERT_NO_FATAL_FAILURE(give());
        settleFiles();
        const std::string path = texture(HEIGHT_MAP).getPath(0);
        const fs::path file = fileOf(HEIGHT_MAP);
        const Bytes stored = fileBytes(file), shown = bytesOf(HEIGHT_MAP);
        const size_t position = history()->position();

        std::string error;
        ASSERT_TRUE(generate(OTHER_SIDE, error)) << error;
        EXPECT_EQ(history()->position(), position + 1) << "one undo step";
        settleFiles();
        const std::string made = texture(HEIGHT_MAP).getPath(0);
        const Bytes generated = bytesOf(HEIGHT_MAP);
        madeIds.push_back(texture(HEIGHT_MAP).getId());
        EXPECT_NE(made, path);
        EXPECT_TRUE(isOwn(HEIGHT_MAP)) << made;
        EXPECT_EQ(texture(HEIGHT_MAP).getData().getWidth(), OTHER_SIDE);
        EXPECT_TRUE(decoded(fileOf(HEIGHT_MAP)) == generated);
        EXPECT_TRUE(fileBytes(file) == stored) << "the edit wrote " << path;

        for (const bool collected : {false, true}) {
            SCOPED_TRACE(collected ? "the unused map was collected" : "the map is there");
            ASSERT_TRUE(history()->undo()) << history()->lastRefusal();
            settleFiles();
            EXPECT_EQ(texture(HEIGHT_MAP).getPath(0), path);
            EXPECT_TRUE(bytesOf(HEIGHT_MAP) == shown);
            EXPECT_TRUE(fileBytes(file) == stored) << "the undo wrote " << path;
            if (collected) {
                ASSERT_NO_FATAL_FAILURE(saveAndCollect());
                EXPECT_FALSE(fs::exists(project->resolveAssetPath(made))) << made << " was not collected";
            }
            ASSERT_TRUE(history()->redo()) << history()->lastRefusal();
            settleFiles();
            EXPECT_EQ(texture(HEIGHT_MAP).getPath(0), made);
            EXPECT_TRUE(bytesOf(HEIGHT_MAP) == generated);
            EXPECT_TRUE(decoded(fileOf(HEIGHT_MAP)) == generated);
            EXPECT_TRUE(fileBytes(file) == stored) << "the redo wrote " << path;
        }
        ASSERT_TRUE(history()->undo());
    }
}

// A map whose file nothing can read is not one the terrain lacks: no blank map takes its place
TEST_F(TerrainOwnMapsTest, AMapThatCannotBeReadIsNotReplaced) {
    const std::pair<terraincore::MapId, std::function<bool(std::string&)>> cases[] = {
        {HEIGHT_MAP, [this](std::string& error) { return generate(33, error); }},
        {BLEND_MAP, writers().front().edit},
    };
    for (const auto& [map, edit] : cases) {
        SCOPED_TRACE(terraincore::mapIdName(map));
        const std::string path = "textures/broken_" + std::to_string(static_cast<int>(map.kind)) + ".png";
        const fs::path file = project->resolveAssetPath(path);
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << "not an image";
        const Bytes stored = fileBytes(file);
        ASSERT_NO_FATAL_FAILURE(assignImage(HEIGHT_MAP));
        TerrainMapUtils::ensureMapSlot(terrain(), TerrainMapUtils::refOfMap(map));
        texture(map) = Texture(path);
        const size_t position = history()->position();
        std::string error;
        EXPECT_FALSE(edit(error));
        EXPECT_NE(error.find(path), std::string::npos) << error;
        EXPECT_EQ(texture(map).getPath(0), path);
        EXPECT_TRUE(fileBytes(file) == stored);
        EXPECT_EQ(history()->position(), position);
        EXPECT_TRUE(texture(HOLE_MAP).empty()) << "a map made before the refusal stayed";
        EXPECT_TRUE(texture(DENSITY_MAP).empty()) << "a map made before the refusal stayed";
    }
}

// A map whose file could not be read is empty() and still the terrain's: in the Terrain window, for each kind of map
class TerrainUnreadMapTest : public TerrainOwnMapsTest {
protected:
    ImGuiContext* context = nullptr;
    ImGuiContext* previous = nullptr;
    std::unique_ptr<TerrainEditWindow> window;
    const std::vector<terraincore::MapId> all = {HEIGHT_MAP, HOLE_MAP, BLEND_MAP, DENSITY_MAP};

    void SetUp() override {
        TerrainOwnMapsTest::SetUp();
        previous = ImGui::GetCurrentContext();
        context = ImGui::CreateContext();
        ImGui::SetCurrentContext(context);
        ImGui::GetIO().IniFilename = nullptr;
        terrain().surfaceLayers.resize(3);
        window = std::make_unique<TerrainEditWindow>(project.get());
        window->openForEntity(terrainEntity, scene->id);
    }
    void TearDown() override {
        window.reset();
        ImGui::DestroyContext(context);
        ImGui::SetCurrentContext(previous);
        TerrainOwnMapsTest::TearDown();
    }

    // The terrain's own map file is gone, or holds no image, and its load has failed
    void loseMap(terraincore::MapId map, bool fileThere, std::string path = {}) {
        const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
        if (path.empty()) path = TerrainMapUtils::makeEditableTexturePath(project.get(), scene->id, terrainEntity, ref);
        const fs::path file = project->resolveAssetPath(path);
        fs::create_directories(file.parent_path());
        if (fileThere) std::ofstream(file, std::ios::binary) << "not an image";
        TerrainMapUtils::ensureMapSlot(terrain(), ref);
        texture(map) = Texture(path);
        ASSERT_FALSE(TerrainMapUtils::hasLoadedData(texture(map)));
        ASSERT_TRUE(texture(map).empty());
    }

    bool stroke(terraincore::MapId map, std::string& error, const Vector3& at = Vector3(0.0f, 0.0f, 0.0f)) {
        TerrainScriptedBrush brush;
        brush.mode = map.kind == terraincore::MapKind::Height ? TerrainBrushMode::Raise : map.kind == terraincore::MapKind::Hole ? TerrainBrushMode::CutHole
                     : map.kind == terraincore::MapKind::Blend ? TerrainBrushMode::PaintLayer : TerrainBrushMode::PaintDensity;
        brush.mapResolution = 33;
        brush.textureLayer = 1;
        return window->scriptedStroke(scene->id, terrainEntity, brush, {at}, error);
    }
};

TEST_F(TerrainUnreadMapTest, RemovingItIsOneStepUndoTakesBack) {
    for (const terraincore::MapId& map : all) {
        for (const bool fileThere : {false, true}) {
            SCOPED_TRACE(terraincore::mapIdName(map) + (fileThere ? ", no image" : ", missing"));
            ASSERT_NO_FATAL_FAILURE(loseMap(map, fileThere));
            const std::string path = texture(map).getPath(0);
            const size_t position = history()->position();
            EXPECT_TRUE(window->deleteMapForTarget(TerrainMapUtils::refOfMap(map)));
            EXPECT_EQ(history()->position(), position + 1);
            EXPECT_EQ(texture(map).getPath(0), "");
            ASSERT_TRUE(history()->undo());
            EXPECT_EQ(texture(map).getPath(0), path) << "undo lost the terrain's map";
            texture(map) = Texture();
        }
    }
}

TEST_F(TerrainUnreadMapTest, NoBlankMapTakesThePlaceOfAFileThatIsThere) {
    for (const terraincore::MapId& map : all) {
        SCOPED_TRACE(terraincore::mapIdName(map));
        const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
        ASSERT_NO_FATAL_FAILURE(loseMap(map, true));
        const std::string path = texture(map).getPath(0);
        const Bytes stored = fileBytes(fileOf(map));
        const size_t position = history()->position();
        const auto expectRefused = [&](const char* what, bool done, const std::string& error) {
            EXPECT_FALSE(done) << what;
            EXPECT_NE(error.find(path + " could not be read"), std::string::npos) << what << ": " << error;
            EXPECT_EQ(texture(map).getPath(0), path) << what;
            EXPECT_EQ(history()->position(), position) << what;
        };
        std::string error;
        bool done = window->createMapForTarget(ref, 33, 33, error);
        expectRefused("Create map", done, error);
        error.clear();
        done = stroke(map, error);
        expectRefused("a brush", done, error);
        if (map.kind == terraincore::MapKind::Density) {
            error.clear();
            done = window->ensureDensityMap(project.get(), scene, terrainEntity, map.index, error);
            expectRefused("scatter_by_rules", done, error);
        }
        EXPECT_FALSE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, ref, 33, false));
        EXPECT_EQ(texture(map).getPath(0), path) << "the brush's map file";
        error.clear();
        done = TerrainEditWindow::resizeTerrainMap(project.get(), scene, terrainEntity, ref, 65, 65, error);
        EXPECT_FALSE(done);
        EXPECT_NE(error.find("could not be read"), std::string::npos) << error;
        settleFiles();
        EXPECT_TRUE(fileBytes(project->resolveAssetPath(path)) == stored);
        texture(map) = Texture();
    }
}

// A missing file is one the user may make a map for; it may come back (a synchronized folder), so the
// new map has a name of its own and undo names the old one again
TEST_F(TerrainUnreadMapTest, AMapMadeForAMissingFileIsAnotherFile) {
    for (const terraincore::MapId& map : all) {
        SCOPED_TRACE(terraincore::mapIdName(map));
        const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
        // the name the next new map would take: a session that starts counts from 1 again
        const std::string last = TerrainMapUtils::makeEditableTexturePath(project.get(), scene->id, terrainEntity, ref);
        const size_t digits = last.rfind('_') + 1;
        const std::string path = last.substr(0, digits) + std::to_string(std::stoull(last.substr(digits)) + 1) + ".png";
        ASSERT_NO_FATAL_FAILURE(loseMap(map, false, path));
        std::string error;
        ASSERT_TRUE(window->createMapForTarget(ref, 33, 33, error)) << error;
        const std::string made = texture(map).getPath(0);
        EXPECT_NE(made, path);
        settleFiles();
        EXPECT_FALSE(fs::exists(project->resolveAssetPath(path))) << "a blank map was written under the missing file's name";
        ASSERT_TRUE(history()->undo());
        EXPECT_EQ(texture(map).getPath(0), path) << "undo lost the terrain's map";
        ASSERT_TRUE(history()->redo());
        EXPECT_EQ(texture(map).getPath(0), made);
        madeIds.push_back(texture(map).getId());
        ASSERT_TRUE(history()->undo());
        texture(map) = Texture();
    }
}

// A stroke makes the map it paints when the terrain has none: one that paints nothing leaves none behind
TEST_F(TerrainUnreadMapTest, ARefusedStrokeLeavesNoBlankMap) {
    for (const terraincore::MapId& map : all) {
        SCOPED_TRACE(terraincore::mapIdName(map));
        TerrainMapUtils::ensureMapSlot(terrain(), TerrainMapUtils::refOfMap(map));
        ASSERT_EQ(texture(map).getPath(0), "");
        scene->isModified = false;
        const size_t position = history()->position();
        std::string error;
        EXPECT_FALSE(stroke(map, error, Vector3(100000.0f, 0.0f, 100000.0f)));
        EXPECT_NE(error.find("Nothing was painted"), std::string::npos) << error;
        EXPECT_EQ(texture(map).getPath(0), "") << "a blank map stayed";
        EXPECT_EQ(history()->position(), position) << "its undo step stayed";
        EXPECT_FALSE(history()->canRedo());
        EXPECT_FALSE(scene->isModified);
        // and one that paints still makes it
        error.clear();
        EXPECT_TRUE(stroke(map, error)) << error;
        EXPECT_FALSE(texture(map).empty());
        madeIds.push_back(texture(map).getId());
        while (history()->position() > position && history()->undo()) {}
    }
}

// scatter_by_rules makes no undo step for the layer's map, so it keeps the missing one too
TEST_F(TerrainUnreadMapTest, AScatterKeepsALayersMissingMap) {
    ASSERT_NO_FATAL_FAILURE(loseMap(DENSITY_MAP, false));
    const std::string path = texture(DENSITY_MAP).getPath(0);
    std::string error;
    EXPECT_FALSE(window->ensureDensityMap(project.get(), scene, terrainEntity, 0, error));
    EXPECT_NE(error.find(path), std::string::npos) << error;
    EXPECT_EQ(texture(DENSITY_MAP).getPath(0), path);
}

// The step that removed a map has its path alone to give back: no new map takes the name meanwhile
TEST_F(TerrainUnreadMapTest, AnUndoStepHoldsTheNameOfItsFile) {
    const std::string name = "terrain_edit_1_1_height_held.png";
    {
        TerrainMapSnapshot before;
        before.empty = false;
        before.path = "terrain_maps/" + name;
        const TerrainTextureEditCmd step(project.get(), scene->id, terrainEntity, TerrainMapRef(TerrainMapTarget::HeightMap), before, TerrainMapSnapshot());
        EXPECT_TRUE(TerrainMapFileHold::holds(name));
    }
    EXPECT_FALSE(TerrainMapFileHold::holds(name)) << "the step is gone and its file's name is still taken";
}

TEST_F(TerrainUnreadMapTest, ASavedTerrainStillNamesItsMaps) {
    for (const terraincore::MapId& map : all) ASSERT_NO_FATAL_FAILURE(loseMap(map, false));
    const YAML::Node saved = Stream::encodeTerrainComponent(terrain());
    const TerrainComponent read = Stream::decodeTerrainComponent(saved);
    EXPECT_EQ(read.heightMap.getPath(0), texture(HEIGHT_MAP).getPath(0));
    EXPECT_EQ(read.holeMap.getPath(0), texture(HOLE_MAP).getPath(0)) << "the save dropped the hole map";
    ASSERT_EQ(read.blendMaps.size(), 1u);
    EXPECT_EQ(read.blendMaps[0].getPath(0), texture(BLEND_MAP).getPath(0));
    ASSERT_EQ(read.foliageLayers.size(), 1u);
    EXPECT_EQ(read.foliageLayers[0].densityMap.getPath(0), texture(DENSITY_MAP).getPath(0));
    // and get_entity: null there reads as none assigned, and written back it clears the map
    for (const terraincore::MapId& map : all) {
        const std::string shown = mcp::McpValues::textureToJson(project.get(), scene, texture(map)).dump();
        EXPECT_NE(shown.find(fs::path(texture(map).getPath(0)).filename().string()), std::string::npos) << terraincore::mapIdName(map) << ": " << shown;
    }
}

// What the window says of the height map, its Retry, and Terrain Height with Keep World Heights
TEST_F(TerrainUnreadMapTest, TheHeightMapIsReadAgainOnceItsFileIsBack) {
    const auto codes = [&]() {
        std::set<std::string> out;
        for (const TerrainIssue& issue : TerrainIssues::check(terrain(), 0, false)) out.insert(issue.code);
        return out;
    };
    ASSERT_NO_FATAL_FAILURE(loseMap(HEIGHT_MAP, true));
    EXPECT_EQ(codes().count("map_load_failed"), 1u);
    EXPECT_EQ(codes().count("no_height_map"), 0u) << "the window offers to make the terrain anew";

    const float height = terrain().maxHeight;
    std::string error;
    EXPECT_FALSE(window->setTerrainHeight(scene, height * 2.0f, error));
    EXPECT_NE(error.find("could not be read"), std::string::npos) << error;
    EXPECT_EQ(terrain().maxHeight, height);

    Bytes pixels(static_cast<size_t>(SIDE) * SIDE * 2);
    for (size_t i = 0; i < pixels.size(); i++) pixels[i] = valueAt(HEIGHT_MAP, i);
    ASSERT_TRUE(writeGray16Png(fileOf(HEIGHT_MAP), SIDE, SIDE, pixels.data(), pixels.size()));
    TerrainMapUtils::readAgain(scene, terrainEntity, TerrainMapRef(TerrainMapTarget::HeightMap));
    EXPECT_TRUE(bytesOf(HEIGHT_MAP) == pixels);
    EXPECT_EQ(codes().count("map_load_failed"), 0u);
    madeIds.push_back(texture(HEIGHT_MAP).getId());
}

// The button and the spline's fix
TEST_F(TerrainOwnMapsTest, ConvertTo16BitMakesACopyOfAnImage) {
    ASSERT_NO_FATAL_FAILURE(assignImage(HEIGHT_MAP, 8));
    TerrainEditWindow window(project.get());
    ASSERT_NO_FATAL_FAILURE(expectOwnFiles({"Convert to 16-bit", {HEIGHT_MAP}, [&](std::string& error) {
        return window.convertHeightMapTo16Bit(scene->id, terrainEntity, error);
    }}));
}

// A map that is the terrain's own already is written in place, with no copy of it made
TEST_F(TerrainOwnMapsTest, AnOwnMapStaysWhereItIs) {
    for (const Writer& writer : writers()) {
        SCOPED_TRACE(writer.name);
        for (const terraincore::MapId& map : writer.maps) {
            const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
            const bool blend = map == BLEND_MAP;
            giveFileMap(ref, SIDE, blend ? ColorFormat::RGBA : map == HEIGHT_MAP ? ColorFormat::RED16 : ColorFormat::RED, blend ? 4 : 1,
                        [&](size_t i) { return valueAt(map, i); });
        }
        settleFiles();
        const auto files = [&]() {
            std::set<fs::path> found;
            for (const auto& entry : fs::directory_iterator(fileOf(writer.maps[0]).parent_path())) found.insert(entry.path());
            return found;
        };
        const std::set<fs::path> before = files();
        std::vector<std::string> paths;
        for (const terraincore::MapId& map : writer.maps) paths.push_back(texture(map).getPath(0));
        std::string error;
        ASSERT_TRUE(writer.edit(error)) << error;
        settleFiles();
        for (size_t i = 0; i < writer.maps.size(); i++) {
            EXPECT_EQ(texture(writer.maps[i]).getPath(0), paths[i]);
            EXPECT_TRUE(decoded(fileOf(writer.maps[i])) == bytesOf(writer.maps[i]));
        }
        EXPECT_EQ(files(), before);
    }
}

// Its folder takes no file (a full disk, no permission): the edit is refused with the reason, whole
TEST_F(TerrainOwnMapsTest, AnEditThatCannotMakeItsFileChangesNothing) {
    const fs::path folder = project->resolveAssetPath("terrain_maps");
    fs::remove_all(folder);
    jasperengine::test::TestTempDir::write(folder, "a file where the folder should be");
    for (const Writer& writer : writers()) {
        SCOPED_TRACE(writer.name);
        std::vector<Bytes> shown, stored;
        for (const terraincore::MapId& map : {HEIGHT_MAP, HOLE_MAP, BLEND_MAP, DENSITY_MAP}) ASSERT_NO_FATAL_FAILURE(assignImage(map));
        for (const terraincore::MapId& map : writer.maps) {
            shown.push_back(bytesOf(map));
            stored.push_back(fileBytes(fileOf(map)));
        }
        scene->isModified = false;
        const size_t position = history()->position();
        std::string error;
        EXPECT_FALSE(writer.edit(error));
        EXPECT_NE(error.find("could not be written"), std::string::npos) << error;
        EXPECT_EQ(history()->position(), position);
        EXPECT_FALSE(scene->isModified);
        EXPECT_TRUE(TerrainMapPersistence::get().flushAll());
        EXPECT_TRUE(TerrainMapFileWriter::get().failedPaths().empty()) << "no write of the refused copy is left to try again";
        for (size_t i = 0; i < writer.maps.size(); i++) {
            EXPECT_EQ(texture(writer.maps[i]).getPath(0).rfind("textures/", 0), 0u) << texture(writer.maps[i]).getPath(0);
            EXPECT_TRUE(bytesOf(writer.maps[i]) == shown[i]);
            EXPECT_TRUE(fileBytes(fileOf(writer.maps[i])) == stored[i]);
        }
    }
}

// An edit in the first moments of a scene, its maps still loading: they are there, and no blank ones are made
TEST_F(TerrainOwnMapsTest, AMapStillLoadingIsNotTakenForNone) {
    // while editing, and with another scene in Play whose project has Async Loading off
    for (const bool play : {false, true})
    for (const Writer& writer : writers()) {
        SCOPED_TRACE(std::string(writer.name) + (play ? " in Play" : ""));
        for (const terraincore::MapId& map : writer.maps) ASSERT_NO_FATAL_FAILURE(shareMap(map));
        std::vector<Bytes> before;
        for (const terraincore::MapId& map : writer.maps) {
            Texture& own = texture(map);
            const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
            ASSERT_TRUE(TerrainMapUtils::ensureEditableMap(project.get(), scene, terrainEntity, ref, SIDE, false));
            settleFiles();
            before.push_back(bytesOf(map));
            const std::string path = own.getPath(0), id = own.getId();
            TerrainMapPersistence::get().forget(fileOf(map).string());
            own.destroy();
            TextureDataPool::remove(id);
            own = Texture(path);
            madeIds.push_back(own.getId());
        }
        std::vector<std::string> paths;
        for (const terraincore::MapId& map : writer.maps) paths.push_back(texture(map).getPath(0));
        Engine::setAsyncLoading(!play);
        Engine::setAsyncLoadingOutsideGame(play);
        std::string error;
        const bool edited = writer.edit(error);
        {
            const StrippedAssets::GameScope game;
            EXPECT_EQ(Engine::isAsyncLoading(), !play) << "the game's setting is as it was";
        }
        Engine::setAsyncLoadingOutsideGame(false);
        Engine::setAsyncLoading(false);
        ASSERT_TRUE(edited) << error;
        for (size_t i = 0; i < writer.maps.size(); i++) {
            EXPECT_EQ(texture(writer.maps[i]).getPath(0), paths[i]);
            const Bytes after = bytesOf(writer.maps[i]);
            ASSERT_EQ(after.size(), before[i].size());
            EXPECT_TRUE(after != before[i]);
            // (the first row, which no writer but Generate reaches)
            if (std::string(writer.name) != "Generate") {
                EXPECT_TRUE(std::equal(after.begin(), after.begin() + SIDE, before[i].begin())) << "what was painted is kept";
            }
        }
    }
}

// An image that loads smaller than its file (Max Size) is copied as its file has it, and edited there
TEST_F(TerrainOwnMapsTest, AnImageShrunkOnImportIsCopiedWhole) {
    const AttachedCookQueue queue(*project);
    for (const Writer& writer : writers()) {
        if (writer.maps.front() != HEIGHT_MAP) continue;
        SCOPED_TRACE(writer.name);
        ASSERT_NO_FATAL_FAILURE(assignImage(HEIGHT_MAP));
        const std::string path = texture(HEIGHT_MAP).getPath(0);
        const Bytes whole = decoded(fileOf(HEIGHT_MAP));
        ASSERT_NO_FATAL_FAILURE(shrinkOnImport(HEIGHT_MAP));

        std::string error;
        ASSERT_TRUE(writer.edit(error)) << error;
        settleFiles();
        madeIds.push_back(texture(HEIGHT_MAP).getId());
        ASSERT_TRUE(isOwn(HEIGHT_MAP));
        const Bytes edited = decoded(fileOf(HEIGHT_MAP));
        ASSERT_EQ(edited.size(), whole.size()) << "the copy has the file's size and depth";
        EXPECT_TRUE(edited != whole);
        // (a corner no writer but Generate reaches)
        if (std::string(writer.name) != "Generate") {
            EXPECT_TRUE(std::equal(whole.begin(), whole.begin() + SIDE * 2, edited.begin()));
        }
        EXPECT_TRUE(decoded(project->resolveAssetPath(path)) == whole);
        ASSERT_TRUE(history()->undo()) << history()->lastRefusal();
        EXPECT_EQ(texture(HEIGHT_MAP).getPath(0), path);
    }
}

// The window's eyedropper takes the layer the image's file has under the cursor, not that of its shrunk copy
TEST_F(TerrainOwnMapsTest, TheEyedropperReadsAnAssignedImageAsItsFileHasIt) {
    const AttachedCookQueue queue(*project);
    terrain().surfaceLayers.resize(3);
    // layer 1 in the one texel under the terrain's middle, layer 0 everywhere else
    Bytes pixels(static_cast<size_t>(SIDE) * SIDE * 4);
    for (size_t texel = 0; texel < pixels.size() / 4; texel++) {
        const bool middle = texel == static_cast<size_t>(SIDE / 2) * SIDE + SIDE / 2;
        pixels[texel * 4 + (middle ? 1 : 0)] = 255;
        pixels[texel * 4 + 3] = 255;
    }
    const std::string path = "textures/picked.png";
    const fs::path file = project->resolveAssetPath(path);
    fs::create_directories(file.parent_path());
    ASSERT_TRUE(writePng(file, SIDE, SIDE, 4, pixels.data(), SIDE * 4));
    TerrainMapUtils::ensureMapSlot(terrain(), TerrainMapUtils::refOfMap(BLEND_MAP));
    texture(BLEND_MAP) = Texture(path);
    ASSERT_TRUE(TerrainMapUtils::hasLoadedData(texture(BLEND_MAP)));
    ASSERT_NO_FATAL_FAILURE(shrinkOnImport(BLEND_MAP));
    madeIds.push_back(texture(BLEND_MAP).getId());
    EXPECT_EQ(TerrainEditWindow::pickValues(project.get(), scene->id, scene->scene, terrainEntity, 0.0f, 0.0f).layer, 1);
}

}  // namespace TerrainOwnMapsTest_cpp
