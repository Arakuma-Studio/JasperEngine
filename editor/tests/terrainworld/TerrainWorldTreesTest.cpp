// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T5's tree tools on a Terrain World (T4 R27): the Paint Trees brush routes each tree to the tile under
// it, in the tile's frame, across borders, and makes a tile's tree file when it has none; the stroke is
// one undo step whose undo and redo give every tile file back byte for byte; Mass Place spreads over
// the tiles. Tiles out of memory are read and written there and then; resident ones through their
// foliage region.

#include "../terrain/TerrainProjectFixture.h"

#include "support/QueuedEditorHost.h"
#include "component/SplineComponent.h"
#include "component/TerrainWorldComponent.h"
#include "component/Transform.h"
#include "foliage/FoliageOpRunner.h"
#include "foliage/TreeDataFile.h"
#include "subsystem/FoliageSystem.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrain/FoliageOps.h"
#include "terrain/FoliageRules.h"
#include "terrain/TreeStore.h"
#include "terrainworld/TerrainWorldEditor.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "terrainworld/TerrainWorldTrees.h"
#include "util/FileUtils.h"
#include "util/TerrainSplineBake.h"
#include "window/TerrainFoliagePanel.h"

#include "zstd.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <tuple>

namespace TerrainWorldTreesTest_cpp {

using namespace terrainprojecttest;
using namespace jasperengine::terraincore;

namespace {

    constexpr float TREES_TILE = 64.0f;

    std::map<std::string, std::string> treesFolderFiles(const fs::path& folder) {
        std::map<std::string, std::string> out;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            std::ifstream file(it->path(), std::ios::binary);
            std::ostringstream bytes;
            bytes << file.rdbuf();
            out[FileUtils::pathToGenericUtf8(it->path().lexically_relative(folder))] = bytes.str();
        }
        return out;
    }

    bool treesDecompress(const void* input, size_t inputBytes, void* output, size_t outputBytes) {
        const size_t written = ZSTD_decompress(output, outputBytes, input, inputBytes);
        return !ZSTD_isError(written) && written == outputBytes;
    }

    // A tile's tree file as a store; empty with no file
    TreeStore treesOfFile(const std::map<std::string, std::string>& files, TileCoord tile) {
        TreeStore store;
        const auto found = files.find(jasperengine::terrainWorldTreeName(tile));
        if (found != files.end()) {
            std::string error;
            EXPECT_TRUE(store.decode(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(found->second.data()), found->second.size()), &error,
                                     treesDecompress)) << error;
        }
        return store;
    }

    class TerrainWorldTreesTest : public TerrainProjectFixture {
    protected:
        jasperengine::editor::test::QueuedEditorHost host;
        Entity world = NULL_ENTITY;
        fs::path folder;
        std::unique_ptr<TerrainFoliagePanel> panel;

        void SetUp() override {
            TerrainProjectFixture::SetUp();
            jasperengine::editor::test::useEditorHost(&host);
            registerFoliageOps();
            installTerrainWorldHost(project.get());
            TerrainWorldSettings settings;
            settings.name = "Grove";
            settings.tileQuads = 64;
            settings.maxHeight = 32.0f;
            settings.baseHeight = 4.0f;
            std::string error;
            // tiles (-1, -1) to (0, 0), 64 m each
            world = createTerrainWorld(project.get(), scene->id, NULL_ENTITY, settings, error);
            ASSERT_NE(world, NULL_ENTITY) << error;
            folder = project->resolveAssetPath(FileUtils::pathFromUtf8(scene->scene->getComponent<TerrainWorldComponent>(world).worldData.path));
            // the data path only: a prototype with no mesh loads nothing
            TerrainTreePrototype prototype;
            prototype.id = 7;
            scene->scene->getComponent<TerrainComponent>(world).treePrototypes.push_back(prototype);
            ASSERT_NE(runtime(), nullptr);
            panel = std::make_unique<TerrainFoliagePanel>(project.get());
        }

        void TearDown() override {
            panel.reset();
            TerrainWorldSystem::setHost(TerrainWorldSystem::Host());
            jasperengine::editor::test::useEditorHost(nullptr);
            TerrainProjectFixture::TearDown();
        }

        TerrainWorldRuntime* runtime() {
            std::string error;
            TerrainWorldRuntime* made = terrainWorldRuntimeOf(scene->scene, world, error);
            EXPECT_NE(made, nullptr) << error;
            return made;
        }

        FoliageSystem* foliage() { return scene->scene->getSystem<FoliageSystem>().get(); }

        // every tile in memory with its foliage region, as the Scene view's camera over the World keeps them
        bool makeResident() {
            TerrainWorldRuntime* live = runtime();
            live->tiles().budgets().gpu = false;
            live->addFocus(0.0f, 0.0f);
            for (int z = -1; z <= 0; z++) {
                for (int x = -1; x <= 0; x++) {
                    if (!live->loadNow(TileCoord(x, z))) return false;
                }
            }
            scene->scene->getSystem<TerrainWorldSystem>()->pump(0.0);
            foliage()->update(0.016);
            return foliage()->getRegionCount(world) == 4;
        }

        // a road along z = 30
        Entity addRoad(float fromX, float toX) { return addRoad(fromX, 30.0f, toX, 30.0f); }

        // a road 5 m wide on each side, 5 m over the ground
        Entity addRoad(float fromX, float fromZ, float toX, float toZ) {
            const Entity road = scene->scene->createEntity();
            scene->scene->addComponent<Transform>(road, {});
            SplineComponent spline;
            jasperengine::spline::SplineKnot a;
            a.position = Vector3(fromX, 9.0f, fromZ);
            a.radius = 5.0f;
            jasperengine::spline::SplineKnot b = a;
            b.position = Vector3(toX, 9.0f, toZ);
            spline.spline.setKnots({a, b});
            scene->scene->addComponent<SplineComponent>(road, spline);
            scene->entities.push_back(road);
            return road;
        }

        std::vector<Vector3> points(std::initializer_list<std::pair<float, float>> xz) {
            std::vector<Vector3> out;
            for (const auto& [x, z] : xz) out.push_back(Vector3(x, 0.0f, z));
            return out;
        }

        // every record of the tile within its own square, as its region draws it
        void expectInsideTiles(const std::map<std::string, std::string>& files, size_t& total) {
            total = 0;
            for (int z = -1; z <= 0; z++) {
                for (int x = -1; x <= 0; x++) {
                    const TreeStore store = treesOfFile(files, TileCoord(x, z));
                    for (const TreeRecord& record : store.records()) {
                        EXPECT_GE(foliageTreeLocalX(record, TREES_TILE), -32.0f);
                        EXPECT_LE(foliageTreeLocalX(record, TREES_TILE), 32.0f);
                        EXPECT_GE(foliageTreeLocalZ(record, TREES_TILE), -32.0f);
                        EXPECT_LE(foliageTreeLocalZ(record, TREES_TILE), 32.0f);
                        EXPECT_EQ(record.prototypeId, 7);
                    }
                    total += store.size();
                }
            }
        }
    };

}

TEST_F(TerrainWorldTreesTest, StrokeAcrossBorderWritesBothTilesAndUndoes) {
    // a stroke along z = 16, over the border x = 0 between tiles (-1, 0) and (0, 0); neither has trees yet
    const std::map<std::string, std::string> before = treesFolderFiles(folder);
    ASSERT_FALSE(before.count("tiles/-1_0.jetrees") || before.count("tiles/0_0.jetrees"));
    const size_t steps = history()->position();

    int changed = 0;
    std::string error;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{-12, 16}, {-8, 16}, {-4, 16}, {0, 16}, {4, 16}, {8, 16}, {12, 16}}), 8.0f, false, 0, 0.5f,
                                      changed, error)) << error;
    ASSERT_GT(changed, 0);
    EXPECT_EQ(history()->position(), steps + 1) << "one undo step for the stroke";

    const std::map<std::string, std::string> after = treesFolderFiles(folder);
    ASSERT_TRUE(after.count("tiles/-1_0.jetrees")) << "the stroke made the tile's tree file";
    ASSERT_TRUE(after.count("tiles/0_0.jetrees"));
    EXPECT_FALSE(after.count("tiles/-1_-1.jetrees") || after.count("tiles/0_-1.jetrees")) << "tiles the brush did not reach";
    size_t total = 0;
    expectInsideTiles(after, total);
    EXPECT_EQ(total, static_cast<size_t>(changed));
    // each tree where the brush put it: within 8 m of the stroke's line, on the World's side of its tile
    for (int x = -1; x <= 0; x++) {
        const TreeStore store = treesOfFile(after, TileCoord(x, 0));
        EXPECT_GT(store.size(), 0u) << "tile (" << x << ", 0)";
        for (const TreeRecord& record : store.records()) {
            const float worldX = foliageTreeLocalX(record, TREES_TILE) + (static_cast<float>(x) + 0.5f) * TREES_TILE;
            const float worldZ = foliageTreeLocalZ(record, TREES_TILE) + 32.0f;
            EXPECT_GE(worldX, -20.0f);
            EXPECT_LE(worldX, 20.0f);
            EXPECT_NEAR(worldZ, 16.0f, 8.0f);
            EXPECT_EQ(worldX < 0.0f, x == -1);
        }
    }

    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(treesFolderFiles(folder), before) << "one undo puts both tiles back, byte for byte";
    ASSERT_TRUE(history()->redo());
    EXPECT_EQ(treesFolderFiles(folder), after) << "and redo the stroke's bytes";
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(treesFolderFiles(folder), before);
}

TEST_F(TerrainWorldTreesTest, StrokeOnResidentTileMakesItsFile) {
    // tile (0, -1) in memory with its foliage region and no tree file: the stroke's trees are drawn at
    // once and saved in a file the stroke makes; an erase over the border takes them back out
    ASSERT_TRUE(makeResident());
    const std::map<std::string, std::string> before = treesFolderFiles(folder);
    ASSERT_FALSE(before.count("tiles/0_-1.jetrees"));
    int changed = 0;
    std::string error;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{30, -30}, {34, -30}, {38, -30}}), 6.0f, false, 0, 0.5f, changed, error)) << error;
    ASSERT_GT(changed, 0);
    const std::map<std::string, std::string> painted = treesFolderFiles(folder);
    ASSERT_TRUE(painted.count("tiles/0_-1.jetrees"));
    const std::shared_ptr<TreeStore> drawn = foliage()->getTreeStore(world, Vector3(34.0f, 0.0f, -30.0f));
    ASSERT_NE(drawn, nullptr) << "the tile's region has the stroke's store";
    EXPECT_EQ(drawn->size(), treesOfFile(painted, TileCoord(0, -1)).size());
    EXPECT_EQ(drawn->size(), static_cast<size_t>(changed));

    // a stroke over no tile at all says so and changes nothing
    int none = 0;
    EXPECT_FALSE(panel->scriptedStroke(scene, world, points({{300, 300}}), 6.0f, false, 0, 0.5f, none, error));
    EXPECT_NE(error.find("Trees need ground"), std::string::npos) << error;
    EXPECT_EQ(treesFolderFiles(folder), painted);

    int erased = 0;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{34, -30}}), 20.0f, true, 0, 0.0f, erased, error)) << error;
    EXPECT_EQ(erased, changed);
    EXPECT_EQ(treesOfFile(treesFolderFiles(folder), TileCoord(0, -1)).size(), 0u);
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(treesFolderFiles(folder), painted) << "the erase undone";
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(treesFolderFiles(folder), before) << "the stroke undone: the file it made is gone";
    const std::shared_ptr<TreeStore> afterUndo = foliage()->getTreeStore(world, Vector3(34.0f, 0.0f, -30.0f));
    EXPECT_TRUE(!afterUndo || afterUndo->empty()) << "and the region draws none";
}

TEST_F(TerrainWorldTreesTest, MassPlaceDistributesPerTile) {
    const std::map<std::string, std::string> before = treesFolderFiles(folder);
    FoliageOpRunner::Request request;
    request.sceneId = scene->id;
    request.terrain = world;
    request.undoName = "Mass Place Trees (Grove)";
    Op op;
    op.type = OpType::Registered;
    op.registeredName = "scatter_by_rules";
    op.seed = 11;
    const auto number = [](double value) { OpParam param; param.kind = OpParam::Kind::Number; param.number = value; return param; };
    OpParam entry;
    entry.kind = OpParam::Kind::Object;
    entry.fields.emplace_back("prototype", number(0));
    OpParam targets;
    targets.kind = OpParam::Kind::List;
    targets.items.push_back(entry);
    OpParam target;
    target.kind = OpParam::Kind::Object;
    target.fields.emplace_back("trees", targets);
    OpParam mode;
    mode.kind = OpParam::Kind::String;
    mode.text = "add";
    op.params.kind = OpParam::Kind::Object;
    op.params.fields.emplace_back("target", target);
    op.params.fields.emplace_back("count", number(400));
    op.params.fields.emplace_back("mode", mode);
    request.ops.push_back(op);

    bool finished = false;
    FoliageOpRunner::Outcome outcome;
    FoliageOpRunner::start(project.get(), request, [&](const FoliageOpRunner::Outcome& done) {
        outcome = done;
        finished = true;
    });
    ASSERT_TRUE(host.runUntil(finished));
    ASSERT_TRUE(outcome.error.empty()) << outcome.error;

    const std::map<std::string, std::string> after = treesFolderFiles(folder);
    std::map<uint32_t, size_t> perTile;
    for (int z = -1; z <= 0; z++) {
        for (int x = -1; x <= 0; x++) {
            perTile[TileCoord(x, z).key()] = treesOfFile(after, TileCoord(x, z)).size();
            EXPECT_GT(perTile[TileCoord(x, z).key()], 20u) << "tile (" << x << ", " << z << ") got its share";
            EXPECT_LT(perTile[TileCoord(x, z).key()], 200u) << "tile (" << x << ", " << z << ") got no more than about its share";
        }
    }
    size_t total = 0;
    expectInsideTiles(after, total);
    EXPECT_EQ(static_cast<int64_t>(total), outcome.treesAfter);
    EXPECT_NEAR(static_cast<double>(total), 400.0, 40.0) << "about the count asked for, over the whole World";
    // every tile its own pattern: no two tiles hold the same positions
    EXPECT_NE(treesOfFile(after, TileCoord(-1, -1)).records()[0].u, treesOfFile(after, TileCoord(0, 0)).records()[0].u);

    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(treesFolderFiles(folder), before) << "one undo takes the four files back out";
}

// A detail layer's first scatter on a World makes its density map: the tiles hold it, no image file does
TEST_F(TerrainWorldTreesTest, TheFirstDetailScatterMakesTheWorldsMap) {
    scene->scene->getComponent<TerrainComponent>(world).foliageLayers.resize(1);
    const MapId density{MapKind::Density, 0};
    ASSERT_FALSE(runtime()->store().format(density).exists);
    FoliageOpRunner::Request request;
    request.sceneId = scene->id;
    request.terrain = world;
    request.undoName = "Scatter Foliage (Grove)";
    Op op;
    op.type = OpType::Registered;
    op.registeredName = "scatter_by_rules";
    op.seed = 11;
    op.shape.type = ShapeType::Circle;
    op.shape.center = Vector2(20.0f, 20.0f);
    op.shape.radius = 8.0f;
    OpParam layer;
    layer.kind = OpParam::Kind::Number;
    layer.number = 0;
    OpParam target;
    target.kind = OpParam::Kind::Object;
    target.fields.emplace_back("detail_layer", layer);
    op.params.kind = OpParam::Kind::Object;
    op.params.fields.emplace_back("target", target);
    OpParam amount;
    amount.kind = OpParam::Kind::Number;
    amount.number = 1;
    op.params.fields.emplace_back("density", amount);
    request.ops.push_back(op);

    bool finished = false;
    FoliageOpRunner::Outcome outcome;
    const size_t steps = history()->position();
    FoliageOpRunner::start(project.get(), request, [&](const FoliageOpRunner::Outcome& done) {
        outcome = done;
        finished = true;
    });
    ASSERT_TRUE(host.runUntil(finished));
    ASSERT_TRUE(outcome.error.empty()) << outcome.error;
    EXPECT_EQ(history()->position(), steps + 1);
    const TiledMapStore& store = runtime()->store();
    ASSERT_TRUE(store.format(density).exists) << "the scatter was dropped: the World has no density map";
    const auto painted = [&]() {
        const TexelRect tile = store.tileRect(density, TileCoord(0, 0));
        std::vector<uint8_t> texels(static_cast<size_t>(tile.area()));
        EXPECT_TRUE(store.readBytes(density, tile, texels));
        return std::count_if(texels.begin(), texels.end(), [](uint8_t value) { return value != 0; });
    };
    EXPECT_GT(painted(), 0);
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(painted(), 0);
}

// #1637: another program changed a tile's tree file (a pull) while the tile is in memory
TEST_F(TerrainWorldTreesTest, AStrokeKeepsTheTreesOfAFileThatChanged) {
    ASSERT_TRUE(makeResident());
    const TileCoord tile(0, 0);
    const std::string name = jasperengine::terrainWorldTreeName(tile);
    CommandHistory* history = CommandHandle::get(scene->id);
    const size_t position = history->position();
    int changed = 0;
    std::string error;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{16, 16}, {20, 16}}), 4.0f, false, 0, 0.5f, changed, error)) << error;
    ASSERT_GT(changed, 0);
    TreeStore pulled = treesOfFile(treesFolderFiles(folder), tile);
    TreeRecord theirs{};
    theirs.u = 0.9f;
    theirs.v = 0.9f;
    theirs.scale = 1.0f;
    theirs.prototypeId = 7;
    theirs.rotation[3] = 32767;
    pulled.add(theirs);
    std::vector<uint8_t> bytes;
    TreeDataFile::encode(pulled, bytes);
    jasperengine::test::TestTempDir::write(folder / name, std::string(bytes.begin(), bytes.end()));

    int more = 0;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{40, 40}, {44, 40}}), 4.0f, false, 0, 0.5f, more, error)) << error;
    ASSERT_GT(more, 0);
    EXPECT_EQ(treesOfFile(treesFolderFiles(folder), tile).size(), pulled.size() + static_cast<size_t>(more)) << "the pulled tree went";

    // the watcher's report comes after the stroke: the first stroke's step holds the trees from before the pull
    worldFileChanged(*project, folder / name);
    ASSERT_TRUE(history->undo());
    EXPECT_EQ(treesOfFile(treesFolderFiles(folder), tile).size(), pulled.size());
    EXPECT_EQ(history->position(), position) << "a step from before the pull is still there";
}

// Every writer beside edit_terrain's ops and the map brushes, on a World whose component is off and still names
// the images and trees of older strokes: refused with the way out, and those stay as they were
TEST_F(TerrainWorldTreesTest, NothingWritesToAWorldThatIsOff) {
    TerrainComponent& component = scene->scene->getComponent<TerrainComponent>(world);
    component.foliageLayers.resize(1);
    component.blendMaps.resize(1);
    for (const auto& [target, format, channels] : {std::tuple{TerrainMapTarget::HeightMap, ColorFormat::RED16, 1}, std::tuple{TerrainMapTarget::BlendMap, ColorFormat::RGBA, 4},
                                                   std::tuple{TerrainMapTarget::DensityMap, ColorFormat::RED, 1}}) {
        giveFileMap(TerrainMapRef(target, 0), 65, format, channels, [](size_t) { return 0x40; }, world);
    }
    const Entity road = addRoad(-20.0f, 20.0f);
    SplineComponent& spline = scene->scene->getComponent<SplineComponent>(road);
    spline.terrain.terrain = world;
    spline.terrain.paint = true;
    spline.terrain.paintLayer = 1;
    scene->scene->getComponent<TerrainWorldComponent>(world).enabled = false;
    scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
    ASSERT_EQ(component.world, nullptr);

    const auto number = [](double value) { OpParam param; param.kind = OpParam::Kind::Number; param.number = value; return param; };
    const auto scatter = [&](const char* kind, OpParam value, std::string& error) {
        OpParam target;
        target.kind = OpParam::Kind::Object;
        target.fields.emplace_back(kind, std::move(value));
        Op op;
        op.type = OpType::Registered;
        op.registeredName = "scatter_by_rules";
        op.shape.type = ShapeType::Circle;
        op.shape.radius = 20.0f;
        op.params.kind = OpParam::Kind::Object;
        op.params.fields.emplace_back("target", std::move(target));
        op.params.fields.emplace_back("density", number(1));
        FoliageOpRunner::Request request;
        request.sceneId = scene->id;
        request.terrain = world;
        request.undoName = "Scatter Foliage (Grove)";
        request.ops.push_back(std::move(op));
        bool finished = false;
        FoliageOpRunner::start(project.get(), request, [&](const FoliageOpRunner::Outcome& done) {
            error = done.error;
            finished = true;
        });
        return host.runUntil(finished) && error.empty();
    };
    struct Writer {
        const char* name;
        std::function<bool(std::string&)> run;
    };
    const std::vector<Writer> writers = {
        {"details by rules", [&](std::string& error) { return scatter("detail_layer", number(0), error); }},
        {"trees by rules", [&](std::string& error) {
            OpParam entry, list;
            entry.kind = OpParam::Kind::Object;
            entry.fields.emplace_back("prototype", number(0));
            list.kind = OpParam::Kind::List;
            list.items.push_back(entry);
            return scatter("trees", list, error);
        }},
        {"Paint Trees", [&](std::string& error) {
            int changed = 0;
            return panel->scriptedStroke(scene, world, points({{10, 10}, {14, 10}}), 8.0f, false, 0, 0.5f, changed, error);
        }},
        {"Apply Spline", [&](std::string& error) {
            TerrainBakeChanges changes;
            return TerrainSplineBake::apply(project.get(), scene->id, road, changes, error);
        }},
        {"Live Terrain", [&](std::string& error) {
            TerrainSplineLiveSession live;
            const bool began = live.begin(project.get(), scene->id, road, error);
            live.end();
            return began;
        }},
        {"Remove Tree Prototype", [&](std::string& error) { return panel->removePrototype(scene, world, 0, error); }},
    };
    const auto state = [&]() {
        std::vector<uint64_t> out;
        const TerrainComponentStore images(scene->scene, world, component);
        for (const MapId& map : {HEIGHT_MAP, BLEND_MAP, DENSITY_MAP}) out.push_back(mapHash(images, map));
        const std::shared_ptr<TreeStore> trees = foliage()->getTreeStore(world);
        out.push_back(trees ? trees->size() : 0);
        out.push_back(component.treePrototypes.size());
        out.push_back(history()->position());
        return out;
    };
    const std::vector<uint64_t> before = state();
    const std::map<std::string, std::string> tiles = treesFolderFiles(folder);
    for (const Writer& writer : writers) {
        SCOPED_TRACE(writer.name);
        std::string error;
        EXPECT_FALSE(writer.run(error)) << "passes for an edit of the World";
        EXPECT_NE(error.find("Turn it on"), std::string::npos) << error;
        EXPECT_EQ(state(), before);
        EXPECT_EQ(treesFolderFiles(folder), tiles);
    }
}

// A prototype goes with all its trees or not at all: one left in a tile would show as the next that takes the id
TEST_F(TerrainWorldTreesTest, APrototypeStaysWhileATileCannotBeRead) {
    int changed = 0;
    std::string error;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{-12, 16}, {-4, 16}, {4, 16}, {12, 16}}), 8.0f, false, 0, 0.5f, changed, error)) << error;
    const std::map<std::string, std::string> painted = treesFolderFiles(folder);
    ASSERT_TRUE(painted.count("tiles/-1_0.jetrees") && painted.count("tiles/0_0.jetrees"));
    const size_t steps = history()->position();
    jasperengine::test::TestTempDir::write(folder / "tiles/0_0.jetrees", "not trees");
    const std::map<std::string, std::string> broken = treesFolderFiles(folder);
    EXPECT_FALSE(panel->removePrototype(scene, world, 0, error));
    EXPECT_NE(error.find("0_0.jetrees"), std::string::npos) << error;
    EXPECT_EQ(scene->scene->getComponent<TerrainComponent>(world).treePrototypes.size(), 1u);
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(treesFolderFiles(folder), broken);

    jasperengine::test::TestTempDir::write(folder / "tiles/0_0.jetrees", painted.at("tiles/0_0.jetrees"));
    ASSERT_TRUE(panel->removePrototype(scene, world, 0, error)) << error;
    EXPECT_TRUE(scene->scene->getComponent<TerrainComponent>(world).treePrototypes.empty());
    EXPECT_EQ(history()->position(), steps + 1);
    for (int x = -1; x <= 0; x++) EXPECT_EQ(treesOfFile(treesFolderFiles(folder), TileCoord(x, 0)).size(), 0u);
}

// T4 R26: a spline's bake reads the World's own lattice, height and tiles. The bed, the painted band and
// the cleared trees cross a border as one step
TEST_F(TerrainWorldTreesTest, ASplineBakeCrossesTheBorder) {
    ASSERT_TRUE(makeResident());
    std::string error;
    int planted = 0;
    ASSERT_TRUE(panel->scriptedStroke(scene, world, points({{-12, 30}, {-8, 30}, {-4, 30}, {0, 30}, {4, 30}, {8, 30}, {12, 30}}), 8.0f, false, 0, 0.5f, planted, error)) << error;
    ASSERT_GT(planted, 0);

    const Entity road = addRoad(-20.0f, 20.0f);
    SplineComponent& spline = scene->scene->getComponent<SplineComponent>(road);
    spline.terrain.clearTrees = true;
    spline.terrain.paint = true;
    spline.terrain.paintLayer = 1;
    // no Terrain set, and no other terrain has a knot over it
    scene->scene->getComponent<Transform>(terrainEntity).modelMatrix = Matrix4::translateMatrix(5000.0f, 0.0f, 0.0f);
    EXPECT_EQ(TerrainSplineBake::findTerrain(scene->scene, road), world);
    spline.terrain.terrain = world;

    const MapId heights{MapKind::Height, 0}, blend{MapKind::Blend, 0};
    const auto texel = [&](MapId map, float x, float z) {
        TiledMapStore& store = runtime()->store();
        const jasperengine::Vector2 at = store.texelOfWorld(map, x, z);
        std::vector<float> value(static_cast<size_t>(floatChannels(map, store.format(map))));
        EXPECT_TRUE(store.read(map, TexelRect{static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y)), 1, 1}, value));
        return value;
    };
    MapFormat format = runtime()->store().format(blend);
    format.channels = 4;
    format.bitsPerChannel = 8;
    ASSERT_TRUE(runtime()->store().createMap(blend, format, 0.0f).ok);
    const std::map<std::string, std::string> before = treesFolderFiles(folder);
    const size_t steps = history()->position();
    TerrainBakeChanges changes;
    ASSERT_TRUE(TerrainSplineBake::apply(project.get(), scene->id, road, changes, error)) << error;
    EXPECT_TRUE(changes.warnings.empty()) << changes.warnings.front();
    EXPECT_EQ(history()->position(), steps + 1) << "one step";
    for (const float x : {-16.0f, 0.0f, 16.0f}) {
        EXPECT_NEAR(texel(heights, x, 30.0f)[0] * 32.0f, 9.0f, 0.01f) << "the bed at x = " << x;
        EXPECT_NEAR(texel(heights, x, 50.0f)[0] * 32.0f, 4.0f, 0.01f) << "past the falloff at x = " << x;
        EXPECT_NEAR(texel(blend, x, 30.0f)[1], 1.0f, 0.01f) << "the painted layer at x = " << x;
        EXPECT_NEAR(texel(blend, x, 50.0f)[1], 0.0f, 0.01f);
    }
    for (int x = -1; x <= 0; x++) {
        ASSERT_GT(treesOfFile(before, TileCoord(x, 0)).size(), 0u);
        EXPECT_LT(treesOfFile(treesFolderFiles(folder), TileCoord(x, 0)).size(), treesOfFile(before, TileCoord(x, 0)).size());
    }

    ASSERT_TRUE(history()->undo());
    for (int x = -1; x <= 0; x++) {
        EXPECT_EQ(treesOfFile(treesFolderFiles(folder), TileCoord(x, 0)).size(), treesOfFile(before, TileCoord(x, 0)).size());
    }
    for (const float x : {-16.0f, 0.0f, 16.0f}) {
        EXPECT_NEAR(texel(heights, x, 30.0f)[0] * 32.0f, 4.0f, 0.01f);
        EXPECT_NEAR(texel(blend, x, 30.0f)[1], 0.0f, 0.01f);
    }
}

// Live Terrain past the World's edge makes the tile it reaches: a cancel takes it back, and so does the
// undo of the finished session
TEST_F(TerrainWorldTreesTest, ALiveSplineTakesBackTheTilesItMade) {
    ASSERT_TRUE(makeResident());
    const Entity road = addRoad(50.0f, 80.0f);
    scene->scene->getComponent<SplineComponent>(road).terrain.terrain = world;
    const TileCoord past(1, 0);
    ASSERT_FALSE(runtime()->present(past));
    const size_t steps = history()->position();
    std::string error;
    TerrainSplineLiveSession live;
    ASSERT_TRUE(live.begin(project.get(), scene->id, road, error)) << error;
    EXPECT_TRUE(runtime()->present(past));
    live.cancel();
    EXPECT_FALSE(runtime()->present(past)) << "cancelled";
    EXPECT_EQ(history()->position(), steps);

    ASSERT_TRUE(live.begin(project.get(), scene->id, road, error)) << error;
    live.end();
    ASSERT_TRUE(runtime()->present(past));
    EXPECT_EQ(history()->position(), steps + 1);
    ASSERT_TRUE(history()->undo());
    EXPECT_FALSE(runtime()->present(past)) << "undone";
    ASSERT_TRUE(history()->redo());
    EXPECT_TRUE(runtime()->present(past)) << "redone";
}

// Clear Details empties the density of every layer in the mask along the road, on both sides of a border
TEST_F(TerrainWorldTreesTest, ASplineBakeClearsDetailsAcrossTheBorder) {
    ASSERT_TRUE(makeResident());
    const Entity road = addRoad(-20.0f, 20.0f);
    SplineComponent& spline = scene->scene->getComponent<SplineComponent>(road);
    spline.terrain.terrain = world;
    spline.terrain.flatten = false;
    spline.terrain.clearFoliage = true;
    spline.terrain.foliageMask = 2;   // the second layer
    const auto density = [](int layer) { return MapId{MapKind::Density, layer}; };
    const auto texelAt = [&](int layer, float x, float z) {
        const jasperengine::Vector2 at = runtime()->store().texelOfWorld(density(layer), x, z);
        return TexelRect{static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y)), 1, 1};
    };
    const auto value = [&](int layer, float x, float z) {
        std::vector<float> out(1, -1.0f);
        EXPECT_TRUE(runtime()->store().read(density(layer), texelAt(layer, x, z), out));
        return out[0];
    };
    for (int layer = 0; layer < 2; layer++) {
        scene->scene->getComponent<TerrainComponent>(world).foliageLayers.emplace_back();
        ASSERT_TRUE(runtime()->store().createMap(density(layer), runtime()->store().format(density(layer)), 0.0f).ok);
        const TexelRect low = texelAt(layer, -60.0f, -60.0f), high = texelAt(layer, 60.0f, 60.0f);
        const TexelRect all{low.x, low.y, high.x - low.x + 1, high.y - low.y + 1};
        ASSERT_TRUE(runtime()->store().write(density(layer), all, std::vector<float>(static_cast<size_t>(all.area()), 1.0f)).ok);
    }
    const size_t steps = history()->position();
    std::string error;
    TerrainBakeChanges changes;
    ASSERT_TRUE(TerrainSplineBake::apply(project.get(), scene->id, road, changes, error)) << error;
    EXPECT_TRUE(changes.warnings.empty()) << changes.warnings.front();
    ASSERT_EQ(history()->position(), steps + 1);
    for (const float x : {-16.0f, 0.0f, 16.0f}) {
        EXPECT_EQ(value(1, x, 30.0f), 0.0f) << "on the road at x = " << x;
        EXPECT_EQ(value(1, x, 50.0f), 1.0f) << "past the falloff at x = " << x;
        EXPECT_EQ(value(0, x, 30.0f), 1.0f) << "a layer out of the mask at x = " << x;
    }
    ASSERT_TRUE(history()->undo());
    for (const float x : {-16.0f, 0.0f, 16.0f}) EXPECT_EQ(value(1, x, 30.0f), 1.0f) << "undone at x = " << x;
}

// A diagonal road past the World's edge makes the tiles it runs over, not the others of its bounding box
TEST_F(TerrainWorldTreesTest, ADiagonalSplineMakesOnlyTheTilesItReaches) {
    ASSERT_TRUE(makeResident());
    // along z = x - 20, at least 14 m from every tile corner; it reaches 7.5 m to each side
    const Entity road = addRoad(40.0f, 20.0f, 220.0f, 200.0f);
    scene->scene->getComponent<SplineComponent>(road).terrain.terrain = world;
    const auto tiles = [&] {
        std::vector<std::pair<int, int>> out;
        for (int z = -3; z <= 6; z++) {
            for (int x = -3; x <= 6; x++) {
                if (runtime()->present(TileCoord(x, z))) out.emplace_back(x, z);
            }
        }
        return out;
    };
    const std::vector<std::pair<int, int>> before = {{-1, -1}, {0, -1}, {-1, 0}, {0, 0}};
    const std::vector<std::pair<int, int>> after = {{-1, -1}, {0, -1}, {-1, 0}, {0, 0}, {1, 0}, {1, 1}, {2, 1}, {2, 2}, {3, 2}, {3, 3}};
    ASSERT_EQ(tiles(), before);

    std::string error;
    TerrainBakeChanges changes;
    ASSERT_TRUE(TerrainSplineBake::apply(project.get(), scene->id, road, changes, error)) << error;
    ASSERT_EQ(tiles(), after) << "Apply";
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(tiles(), before);

    TerrainSplineLiveSession live;
    ASSERT_TRUE(live.begin(project.get(), scene->id, road, error)) << error;
    ASSERT_EQ(tiles(), after) << "Live Terrain";
    live.end();
    EXPECT_EQ(tiles(), after);
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(tiles(), before);
}

}  // namespace TerrainWorldTreesTest_cpp
