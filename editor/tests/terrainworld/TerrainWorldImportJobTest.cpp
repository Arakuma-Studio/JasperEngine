// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Import Heightmap on a Terrain World as a job (T4 R32, R41; AC29's undo and cancel): the swap is one
// undo step that puts the files back byte for byte, both ways, and a cancel leaves the world's folder
// and the project's trash as they were.

#include "../terrain/TerrainProjectFixture.h"

#include "Out.h"
#include "asset/EditedAssetFiles.h"
#include "command/CommandGroup.h"
#include "command/type/TerrainMapDeltaCmd.h"
#include "command/type/TerrainWorldTilesCmd.h"
#include "reload/HotReloadService.h"
#include "support/QueuedEditorHost.h"
#include "component/TerrainWorldComponent.h"
#include "io/AtomicFile.h"
#include "mcp/TerrainMaterialInfo.h"
#include "noise/NoiseGraphRuntime.h"
#include "noise/TerrainGeneration.h"
#include "noise/TerrainPresets.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrain/TerrainIssues.h"
#include "terrain/TerrainOps.h"
#include "terrain/TerrainOpsUndo.h"
#include "terrainworld/TerrainWorldEditor.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "terrainworld/TerrainWorldImport.h"
#include "util/FileUtils.h"
#include "window/TerrainEditWindow.h"

#include "imgui.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace TerrainWorldImportJobTest_cpp {

using namespace terrainprojecttest;
using namespace jasperengine::terraincore;

namespace {

    std::map<std::string, std::string> importFolderFiles(const fs::path& folder) {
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

    // A create that fails once its folder is written: the history refuses the step after it, one time
    class CreateThatFails {
    public:
        explicit CreateThatFails(fs::path folder, std::function<void()> meanwhile = {}): previous(CommandHistory::beforeMutation) {
            CommandHistory::beforeMutation = [this, folder = std::move(folder), meanwhile = std::move(meanwhile)](std::string& why) {
                if (refused || !fs::exists(folder / "manifest.yaml")) return true;
                refused = true;
                if (meanwhile) meanwhile();
                why = "the test refuses this step";
                return false;
            };
        }
        ~CreateThatFails() { CommandHistory::beforeMutation = previous; }

        bool refused = false;

    private:
        std::function<bool(std::string&)> previous;
    };

    TerrainWorldSettings failingCreateSettings() {
        TerrainWorldSettings settings;
        settings.name = "Failing";
        settings.assetPath = "Worlds/Failing.terrainworld";
        settings.tileQuads = 64;
        return settings;
    }

    class TerrainWorldImportJobTest : public TerrainProjectFixture {
    protected:
        jasperengine::editor::test::QueuedEditorHost host;
        Entity world = NULL_ENTITY;
        fs::path folder;

        void SetUp() override {
            TerrainProjectFixture::SetUp();
            jasperengine::editor::test::useEditorHost(&host);
            installTerrainWorldHost(project.get());
            TerrainWorldSettings settings;
            settings.name = "Imported";
            settings.tileQuads = 64;
            settings.maxHeight = 32.0f;
            std::string error;
            world = createTerrainWorld(project.get(), scene->id, NULL_ENTITY, settings, error);
            ASSERT_NE(world, NULL_ENTITY) << error;
            folder = project->resolveAssetPath(FileUtils::pathFromUtf8(scene->scene->getComponent<TerrainWorldComponent>(world).worldData.path));
            // 129 x 129 16-bit samples, a ramp along x: tiles (0, 0) to (1, 1), three of them new
            std::ofstream raw(project->getAssetsPath() / "ramp.r16", std::ios::binary);
            for (int z = 0; z < 129; z++) {
                for (int x = 0; x < 129; x++) {
                    const uint16_t value = static_cast<uint16_t>(x * 300 + z * 7);
                    raw.put(static_cast<char>(value & 0xFF));
                    raw.put(static_cast<char>(value >> 8));
                }
            }
        }

        void TearDown() override {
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

        TerrainWorldImportPlan plan() {
            TerrainWorldImportRequest request;
            request.path = "ramp.r16";
            TerrainWorldImportPlan out;
            std::string error;
            EXPECT_TRUE(planTerrainWorldImport(project.get(), *runtime(), request, out, error)) << error;
            return out;
        }

        fs::path stashRoot() const { return project->getProjectInternalPath() / "trash" / "terrain-world-import"; }

        // A stroke past the edge that ends where it began: its step holds tile (column, 0), which it made, and no delta
        void strokeThatOnlyMakesATile(int column = 1) {
            const MapId height{MapKind::Height, 0};
            TerrainWorldRuntime* live = runtime();
            ASSERT_NE(live, nullptr);
            const int m = live->lattice().heightOrigin();
            EditorTerrainStore store(project.get(), scene->id, scene->scene, world, scene->scene->getComponent<TerrainComponent>(world));
            const TexelRect rect{m + 64 * column + 10, m + 10, 4, 4};
            std::vector<float> flat(16);
            ASSERT_TRUE(store.read(height, rect, flat));
            ASSERT_TRUE(store.write(height, rect, std::vector<float>(16, 0.75f)).ok);
            ASSERT_TRUE(store.write(height, rect, flat).ok);
            OverlayMapStore overlay(store);
            auto step = std::make_unique<TerrainMapDeltaCmd>(project.get(), scene->id, world, world, overlay, true);
            ASSERT_TRUE(step->empty()) << "the step holds a delta";
            step->addUndoHook(store.takeUndoHook());
            ASSERT_FALSE(step->empty()) << "the stroke made no tile";
            ASSERT_TRUE(CommandHandle::get(scene->id)->addCommandNoMerge(step.release()));
            ASSERT_TRUE(live->store().tiles().present(TileCoord(column, 0)));
            ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
        }
    };

}

TEST_F(TerrainWorldImportJobTest, UndoRedoByteIdentical) {
    const TerrainWorldImportPlan made = plan();
    EXPECT_EQ(made.width, 129);
    EXPECT_TRUE(made.banded) << "a 16-bit raw is read in bands";
    EXPECT_EQ(made.covered.size(), 4u);
    EXPECT_EQ(made.made, 3);
    EXPECT_EQ(made.changed.size(), 7u) << "the covered tiles and the three that were there beside them";
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();

    bool called = false;
    TerrainWorldImportResult result;
    std::shared_ptr<TerrainWorldImportTask> task = startTerrainWorldImport(project.get(), scene->id, world, made, [&](const TerrainWorldImportResult& r) {
        result = r;
        called = true;
    });
    ASSERT_TRUE(host.runUntil(called));
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_TRUE(task->finished());
    EXPECT_EQ(history()->position(), steps + 1) << "one undo step";
    const auto after = importFolderFiles(folder);
    EXPECT_NE(after, before);
    EXPECT_TRUE(after.count("tiles/1_1.jtile"));
    // the file's samples, normalized over its range: x = 64 is at 64 * 300 + 7 * z of 128 * 300 + 7 * 128
    TerrainWorldRuntime* live = runtime();
    ASSERT_TRUE(live);
    const float expected = 32.0f * (64.0f * 300.0f + 7.0f * 10.0f) / (128.0f * 300.0f + 7.0f * 128.0f);
    EXPECT_NEAR(live->query(64.0f, 10.0f, true).height, expected, 0.01f);

    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(importFolderFiles(folder), before) << "undo puts every file back, byte for byte";
    EXPECT_EQ(live->tileState(TileCoord(1, 1)), TileState::Absent);
    ASSERT_TRUE(history()->redo());
    EXPECT_EQ(importFolderFiles(folder), after) << "redo writes the import's files again";
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(importFolderFiles(folder), before);

    // neither writes over another program's tile (#1640)
    ASSERT_TRUE(history()->redo());
    jasperengine::test::TestTempDir::write(folder / "tiles/1_1.jtile", "theirs");
    EXPECT_FALSE(history()->undo());
    auto theirs = after;
    theirs["tiles/1_1.jtile"] = "theirs";
    EXPECT_EQ(importFolderFiles(folder), theirs);
}

// A stroke on the imported tiles and the import undone (and redone) at once, before the stroke's undo is saved
TEST_F(TerrainWorldImportJobTest, UndoRightAfterAStrokesUndo) {
    const MapId height{MapKind::Height, 0};
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    const int m = live->lattice().heightOrigin();
    const auto shown = [&]() {
        std::vector<float> value(1, -1.0f);
        EXPECT_TRUE(live->store().read(height, TexelRect{m + 20, m + 20, 1, 1}, value));
        return value[0];
    };
    const float flat = shown();
    const auto before = importFolderFiles(folder);
    bool called = false;
    startTerrainWorldImport(project.get(), scene->id, world, plan(), [&](const TerrainWorldImportResult& r) {
        EXPECT_TRUE(r.ok) << r.error;
        called = true;
    });
    ASSERT_TRUE(host.runUntil(called));
    const auto imported = importFolderFiles(folder);
    ASSERT_NE(imported, before);
    ASSERT_NE(shown(), flat);
    {
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, scene->scene->getComponent<TerrainComponent>(world));
        OverlayMapStore overlay(store);
        ASSERT_TRUE(overlay.write(height, TexelRect{m + 20, m + 20, 2, 2}, std::vector<float>(4, 0.9f)).ok);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, false);
        overlay.discard();
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));

    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(history()->undo());
    EXPECT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty()) << "the import's own undo passes for another program's change";
    EXPECT_EQ(importFolderFiles(folder), before);
    EXPECT_EQ(shown(), flat) << "the World shows the imported heights";

    ASSERT_TRUE(history()->redo());
    EXPECT_EQ(importFolderFiles(folder), imported);

    // another program's change between the two undos is one: nothing is written over it, and the question comes
    ASSERT_TRUE(history()->redo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    ASSERT_TRUE(history()->undo());
    const std::string tile = "tiles/0_0.jtile";
    auto theirs = importFolderFiles(folder);
    theirs[tile] = before.at(tile);
    jasperengine::test::TestTempDir::write(folder / tile, theirs[tile]);
    EXPECT_FALSE(history()->undo());
    EXPECT_NE(history()->lastRefusal().find("0_0.jtile"), std::string::npos) << history()->lastRefusal();
    EXPECT_FALSE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(EditedAssetFiles::get().waiting(), std::set<fs::path>{(folder / tile).lexically_normal()});
    EXPECT_EQ(importFolderFiles(folder), theirs);
    EditedAssetFiles::get().clear();
}

// A brush's first stroke of each map on a World, in the window: the World's own map, no image file
class TerrainWorldBrushTest : public TerrainWorldImportJobTest {
protected:
    ImGuiContext* context = nullptr;
    ImGuiContext* previous = nullptr;
    std::unique_ptr<TerrainEditWindow> window;

    void SetUp() override {
        TerrainWorldImportJobTest::SetUp();
        previous = ImGui::GetCurrentContext();
        context = ImGui::CreateContext();
        ImGui::SetCurrentContext(context);
        ImGui::GetIO().IniFilename = nullptr;
        ASSERT_NE(world, NULL_ENTITY);
        component().foliageLayers.resize(1);
        // the store the Console reads: main() starts it in the editor, and here whichever test needs it first
        if (!Out::memorySinkId()) Out::startLogging();
        ASSERT_NE(runtime(), nullptr);
        window = std::make_unique<TerrainEditWindow>(project.get());
    }

    void TearDown() override {
        window.reset();
        ImGui::DestroyContext(context);
        ImGui::SetCurrentContext(previous);
        TerrainWorldImportJobTest::TearDown();
    }

    TerrainComponent& component() { return scene->scene->getComponent<TerrainComponent>(world); }

    bool stroke(TerrainBrushMode mode, int layer, std::string& error, const std::vector<Vector3>& points = {Vector3(20.0f, 0.0f, 20.0f)}) {
        TerrainScriptedBrush brush;
        brush.mode = mode;
        brush.size = 6.0f;
        brush.strength = 1.0f;
        brush.secondsPerPoint = 1.0f;
        brush.textureLayer = layer;
        return window->scriptedStroke(scene->id, world, brush, points, error);
    }

    // The ops by the direct route of edit_terrain
    bool applyOpsToWorld(const std::vector<Op>& ops, std::string& error) {
        const TerrainOpResult preview = previewTerrainOps(project.get(), scene, world, ops, OpOptions());
        error = preview.error;
        TerrainOpResult reported;
        return preview.ok && applyTerrainOpsWithUndo(project.get(), scene, world, ops, OpOptions(), preview, "Edit Terrain", reported, error);
    }

    void stopWorld() {
        scene->scene->getComponent<TerrainWorldComponent>(world).enabled = false;
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        scene->scene->getSystem<TerrainWorldSystem>()->ensureRuntime(world);
        ASSERT_EQ(component().world, nullptr);
    }

    static Ray down(float x, float z) { return Ray(Vector3(x, 100.0f, z), Vector3(0.0f, -200.0f, 0.0f)); }

    // the stored texel under (20, 20), in tile (0, 0); empty while the World has no such map
    std::vector<uint8_t> texel(MapId map) {
        const TiledMapStore& store = runtime()->store();
        const MapFormat format = store.format(map);
        if (!format.exists) return {};
        const Vector2 at = store.texelOfWorld(map, 20.0f, 20.0f);
        std::vector<uint8_t> out(static_cast<size_t>(bytesPerTexel(format)));
        EXPECT_TRUE(store.readBytes(map, TexelRect{static_cast<int>(at.x), static_cast<int>(at.y), 1, 1}, out));
        return out;
    }

    void restart() {
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        ASSERT_NE(runtime(), nullptr);
    }

    std::vector<std::string> plainMaps() {
        std::vector<std::string> out;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(dir.path(), ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = FileUtils::pathToGenericUtf8(it->path().filename());
            if (name.starts_with("terrain_edit_")) out.push_back(name);
        }
        return out;
    }
};

TEST_F(TerrainWorldBrushTest, TheFirstStrokeMakesTheWorldsMap) {
    struct Case {
        const char* name;
        TerrainBrushMode mode;
        int layer;
        MapId map;
        std::vector<uint8_t> blank;
    };
    const std::vector<Case> cases = {
        {"blend", TerrainBrushMode::PaintLayer, 1, MapId{MapKind::Blend, 0}, {0, 0, 0, 255}},
        {"second blend", TerrainBrushMode::PaintLayer, 4, MapId{MapKind::Blend, 1}, {0, 0, 0, 255}},
        {"density", TerrainBrushMode::PaintDensity, 0, MapId{MapKind::Density, 0}, {0}},
        {"hole", TerrainBrushMode::CutHole, 0, MapId{MapKind::Hole, 0}, {255}},
    };
    for (const Case& made : cases) {
        SCOPED_TRACE(made.name);
        ASSERT_TRUE(texel(made.map).empty()) << "the World has the map already";
        const size_t steps = history()->position();
        std::string error;
        ASSERT_TRUE(stroke(made.mode, made.layer, error)) << error;
        EXPECT_EQ(history()->position(), steps + 1) << "the map and the stroke are one undo step";
        const std::vector<uint8_t> painted = texel(made.map);
        EXPECT_NE(painted, made.blank) << "the stroke painted nothing";
        ASSERT_FALSE(painted.empty()) << "the World has no map";

        ASSERT_TRUE(history()->undo());
        EXPECT_EQ(texel(made.map), made.blank);
        // the World starts again from its files, as Play and reopening the scene make it
        ASSERT_NO_FATAL_FAILURE(restart());
        ASSERT_TRUE(history()->redo());
        EXPECT_EQ(texel(made.map), painted);
        ASSERT_NO_FATAL_FAILURE(restart());
        EXPECT_EQ(texel(made.map), painted) << "the tile's file does not hold the stroke";
    }
    EXPECT_EQ(plainMaps(), std::vector<std::string>()) << "an image file no World reads";
}

TEST_F(TerrainWorldBrushTest, TheMousePaintsAWorldWithNoMaps) {
    window->openForEntity(world, scene->id);
    for (const auto& [mode, map] : {std::pair{TerrainBrushMode::PaintLayer, MapId{MapKind::Blend, 0}}, {TerrainBrushMode::PaintDensity, MapId{MapKind::Density, 0}},
                                    {TerrainBrushMode::CutHole, MapId{MapKind::Hole, 0}}, {TerrainBrushMode::Raise, MapId{MapKind::Height, 0}}}) {
        SCOPED_TRACE(static_cast<int>(mode));
        const std::vector<uint8_t> before = texel(map);
        const size_t steps = history()->position();
        window->armBrush(mode);
        ASSERT_TRUE(window->isEditingScene(scene->scene)) << "the brush waits for a map the World does not need";
        window->beginStroke(scene->scene, down(20.0f, 20.0f));
        window->paintStroke(scene->scene, down(21.0f, 20.0f));
        window->endStroke();
        EXPECT_EQ(history()->position(), steps + 1);
        EXPECT_NE(texel(map), before);
        ASSERT_FALSE(texel(map).empty());
    }
    EXPECT_EQ(plainMaps(), std::vector<std::string>());
}

TEST_F(TerrainWorldBrushTest, AStrokeOnAWorldThatIsNotRunningSaysSo) {
    ASSERT_NO_FATAL_FAILURE(stopWorld());
    const size_t steps = history()->position();
    std::string error;
    EXPECT_FALSE(stroke(TerrainBrushMode::PaintLayer, 1, error)) << "a stroke that painted nothing passes for one that did";
    EXPECT_NE(error.find("did not start"), std::string::npos) << error;

    window->openForEntity(world, scene->id);
    window->armBrush(TerrainBrushMode::PaintLayer);
    for (int press = 0; press < 2; press++) {
        const uint64_t cursor = Out::lastLogId();
        EXPECT_FALSE(window->beginStroke(scene->scene, down(20.0f, 20.0f)));
        EXPECT_FALSE(history()->hasOpenInteractive()) << "the press that failed holds an undo step open";
        EXPECT_FALSE(window->paintStroke(scene->scene, down(21.0f, 20.0f)));
        EXPECT_FALSE(window->paintStroke(scene->scene, down(22.0f, 20.0f)));
        window->endStroke();
        const std::vector<jasperengine::editor::LogEntry> said = Out::getLogsSince(cursor);
        EXPECT_EQ(std::count_if(said.begin(), said.end(), [](const auto& entry) { return entry.message.find("did not start") != std::string::npos; }), 1)
            << "once a press, with the reason";
    }
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(plainMaps(), std::vector<std::string>());
}

// The image an older editor's stroke left in the World's component: the World's holes are not in it
TEST_F(TerrainWorldBrushTest, AnImageLeftInTheComponentChangesNothing) {
    giveFileMap(TerrainMapRef(TerrainMapTarget::HoleMap), 16, ColorFormat::RED, 1, [](size_t) { return 255; }, world);
    settleFiles();
    const std::vector<std::string> left = plainMaps();
    ASSERT_EQ(left.size(), 1u);
    std::string error;
    ASSERT_TRUE(stroke(TerrainBrushMode::CutHole, 0, error)) << error;
    EXPECT_EQ(texel(MapId{MapKind::Hole, 0}), std::vector<uint8_t>{0});
    EXPECT_EQ(plainMaps(), left) << "the file stays as it was found";
}

// Terrain Height is not the range a World's tiles are stored in, so Keep World Heights has nothing to rescale
TEST_F(TerrainWorldBrushTest, TerrainHeightLeavesTheTilesAsTheyAre) {
    giveFileMap(TerrainMapRef(TerrainMapTarget::HeightMap), 16, ColorFormat::RED16, 1, [](size_t) { return 0x40; }, world);
    settleFiles();
    std::string error;
    ASSERT_TRUE(stroke(TerrainBrushMode::Raise, 0, error)) << error;
    const std::vector<uint8_t> raised = texel(MapId{MapKind::Height, 0});
    ASSERT_NE(raised, (std::vector<uint8_t>{0, 0}));
    window->openForEntity(world, scene->id);
    const float height = component().maxHeight * 2.0f;
    EXPECT_TRUE(window->setTerrainHeight(scene, height, error)) << error;
    EXPECT_EQ(component().maxHeight, height);
    EXPECT_EQ(texel(MapId{MapKind::Height, 0}), raised) << "the surface moved";
}

TEST_F(TerrainWorldBrushTest, AnImageLeftInTheComponentStopsNoOp) {
    giveFileMap(TerrainMapRef(TerrainMapTarget::BlendMap, 0), 16, ColorFormat::RGBA, 4, [](size_t i) { return i % 4 == 3 ? 255 : 0; }, world);
    settleFiles();
    const std::vector<std::string> left = plainMaps();
    ASSERT_EQ(left.size(), 1u);
    Op paint;
    paint.type = OpType::PaintLayer;
    paint.layer = 1;
    paint.strength = 1.0f;
    paint.shape.type = ShapeType::Circle;
    paint.shape.center = Vector2(20.0f, 20.0f);
    paint.shape.radius = 6.0f;
    const TerrainOpResult preview = previewTerrainOps(project.get(), scene, world, {paint}, OpOptions());
    ASSERT_TRUE(preview.ok) << preview.error;
    TerrainOpResult reported;
    std::string error;
    EXPECT_TRUE(applyTerrainOpsWithUndo(project.get(), scene, world, {paint}, OpOptions(), preview, "Edit Terrain", reported, error)) << error;
    const std::vector<uint8_t> painted = texel(MapId{MapKind::Blend, 0});
    ASSERT_EQ(painted.size(), 4u) << "the World has no map";
    EXPECT_GT(painted[1], 0);
    EXPECT_EQ(plainMaps(), left);
}

// Images as large as a terrain edited in a job has, left in the component: edit_terrain's large op, by the
// route the tool takes, paints the World's tiles
TEST_F(TerrainWorldBrushTest, ALargeOpPaintsTheTilesWhateverImagesAreLeft) {
    const TerrainMapRef height(TerrainMapTarget::HeightMap);
    giveFileMap(height, 2100, ColorFormat::RED16, 1, [](size_t) { return 0x40; }, world);
    giveFileMap(TerrainMapRef(TerrainMapTarget::BlendMap, 0), 16, ColorFormat::RGBA, 4, [](size_t i) { return i % 4 == 3 ? 255 : 0; }, world);
    giveFileMap(TerrainMapRef(TerrainMapTarget::DensityMap, 0), 16, ColorFormat::RED, 1, [](size_t) { return 0; }, world);
    giveFileMap(height, 2100, ColorFormat::RED16, 1, [](size_t) { return 0x40; });
    settleFiles();
    const std::vector<std::string> left = plainMaps();
    for (const auto& [type, layer, map] : {std::tuple{OpType::PaintLayer, 1, MapId{MapKind::Blend, 0}}, std::tuple{OpType::PaintDensity, 0, MapId{MapKind::Density, 0}}}) {
        SCOPED_TRACE(static_cast<int>(type));
        Op paint;
        paint.type = type;
        paint.layer = layer;
        paint.strength = 1.0f;
        const std::vector<Op> ops = {paint};
        ASSERT_TRUE(terrainOpsNeedJob(scene, terrainEntity, ops)) << "a plain terrain of that size is a job's";
        const size_t steps = history()->position();
        std::string error;
        if (terrainOpsNeedJob(scene, world, ops)) {
            const std::shared_ptr<TerrainOpsSnapshot> snapshot = snapshotTerrainMaps(project.get(), scene, world);
            ASSERT_NE(snapshot, nullptr);
            const TerrainOpResult result = applyOps(*snapshot->overlay, ops, OpOptions());
            ASSERT_TRUE(result.ok) << result.error;
            ASSERT_TRUE(commitTerrainOpsWithUndo(project.get(), scene, world, *snapshot, result, "Edit Terrain", error)) << error;
        } else {
            const TerrainOpResult preview = previewTerrainOps(project.get(), scene, world, ops, OpOptions());
            ASSERT_TRUE(preview.ok) << preview.error;
            TerrainOpResult reported;
            ASSERT_TRUE(applyTerrainOpsWithUndo(project.get(), scene, world, ops, OpOptions(), preview, "Edit Terrain", reported, error)) << error;
        }
        EXPECT_EQ(history()->position(), steps + 1);
        const std::vector<uint8_t> painted = texel(map);
        ASSERT_FALSE(painted.empty()) << "the edit answered well and the World has no map";
        const std::vector<uint8_t> blank = map.kind == MapKind::Blend ? std::vector<uint8_t>{0, 0, 0, 255} : std::vector<uint8_t>{0};
        EXPECT_NE(painted, blank);
        ASSERT_TRUE(history()->undo());
        EXPECT_EQ(texel(map), blank);
        ASSERT_TRUE(history()->redo());
        ASSERT_NO_FATAL_FAILURE(restart());
        EXPECT_EQ(texel(map), painted) << "the tile's file does not hold the edit";
    }
    EXPECT_EQ(plainMaps(), left);
    EXPECT_EQ(snapshotTerrainMaps(project.get(), scene, world), nullptr) << "a copy of every place the World could have a tile";
}

// The images an older editor left in the component are no maps of a World, running or not
TEST_F(TerrainWorldBrushTest, AnOpOnAWorldThatIsNotRunningSaysSo) {
    giveFileMap(TerrainMapRef(TerrainMapTarget::HeightMap), 33, ColorFormat::RED16, 1, [](size_t) { return 0x40; }, world);
    giveFileMap(TerrainMapRef(TerrainMapTarget::BlendMap, 0), 16, ColorFormat::RGBA, 4, [](size_t i) { return i % 4 == 3 ? 255 : 0; }, world);
    settleFiles();
    const std::vector<std::string> left = plainMaps();
    ASSERT_NO_FATAL_FAILURE(stopWorld());
    const size_t steps = history()->position();
    for (const OpType type : {OpType::PaintLayer, OpType::Raise}) {
        SCOPED_TRACE(static_cast<int>(type));
        Op op;
        op.type = type;
        op.layer = 1;
        op.delta = 2.0f;
        std::string error;
        EXPECT_FALSE(applyOpsToWorld({op}, error)) << "an edit of an image no World reads passes for one of the World";
        EXPECT_NE(error.find("Turn it on"), std::string::npos) << "the way out: " << error;
    }
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(plainMaps(), left);
}

TEST_F(TerrainWorldBrushTest, AWorldIsNotMissingAHeightMap) {
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(world);
    ASSERT_TRUE(terrain.heightMap.empty());
    for (const TerrainIssue& issue : TerrainIssues::check(terrain, 0, true)) {
        EXPECT_NE(issue.fix, TerrainIssueFix::CreateTerrain) << "its button makes an image no World reads: " << issue.message;
    }
}

TEST_F(TerrainWorldBrushTest, AStrokeTheWorldRefusesSaysSo) {
    const MapId height{MapKind::Height, 0};
    TiledMapStore& store = runtime()->store();
    const std::vector<uint8_t> before = texel(height);
    const auto files = importFolderFiles(folder);
    const size_t steps = history()->position();
    std::string error;
    EXPECT_FALSE(stroke(TerrainBrushMode::Raise, 0, error, {Vector3(20.0f, 0.0f, 20.0f), Vector3(20000.0f, 0.0f, 20.0f)}));
    EXPECT_NE(error.find(std::to_string(store.options().maxBoxTiles) + " tiles a side"), std::string::npos) << error;
    // each end of it fits, both do not: only the write sees it
    store.options().maxBoxTiles = 3;
    error.clear();
    EXPECT_FALSE(stroke(TerrainBrushMode::Raise, 0, error, {Vector3(100.0f, 0.0f, 20.0f), Vector3(-100.0f, 0.0f, 20.0f)}));
    EXPECT_NE(error.find("3 tiles a side"), std::string::npos) << error;
    EXPECT_EQ(history()->position(), steps) << "a stroke that failed is an undo step";
    EXPECT_EQ(texel(height), before) << "a part of it stays";
    EXPECT_FALSE(store.tiles().present(TileCoord(1, 0)));
    EXPECT_FALSE(store.tiles().present(TileCoord(-2, 0)));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_EQ(importFolderFiles(folder), files);

    // the mouse keeps what it could paint and says the rest once: near the edge a stamp reaches a tile too many
    store.options().maxBoxTiles = 2;
    window->openForEntity(world, scene->id);
    window->armBrush(TerrainBrushMode::Raise);
    for (const float from : {62.0f, 20.0f}) {
        SCOPED_TRACE(from);
        const size_t start = history()->position();
        const uint64_t cursor = Out::lastLogId();
        window->beginStroke(scene->scene, down(from, 20.0f));
        window->paintStroke(scene->scene, down(62.5f, 20.0f));
        window->paintStroke(scene->scene, down(63.0f, 20.0f));
        window->endStroke();
        EXPECT_EQ(history()->position(), start + (from < 60.0f ? 1 : 0));
        EXPECT_FALSE(history()->hasOpenInteractive());
        const std::vector<jasperengine::editor::LogEntry> said = Out::getLogsSince(cursor);
        EXPECT_EQ(std::count_if(said.begin(), said.end(), [](const auto& entry) { return entry.message.find("2 tiles a side") != std::string::npos; }), 1);
    }
    EXPECT_NE(texel(height), before);
}

// No frame runs here: an edit takes Auto Add Tiles from the component, not from the last frame
TEST_F(TerrainWorldBrushTest, AnEditTakesAutoAddTilesFromTheComponent) {
    scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
    std::string error;
    ASSERT_TRUE(stroke(TerrainBrushMode::Raise, 0, error, {Vector3(100.0f, 0.0f, 20.0f)})) << error;
    EXPECT_TRUE(runtime()->present(TileCoord(1, 0))) << "the edit that started the World made no tile";

    scene->scene->getComponent<TerrainWorldComponent>(world).autoAddTiles = false;
    stroke(TerrainBrushMode::Raise, 0, error, {Vector3(-100.0f, 0.0f, 20.0f)});
    EXPECT_FALSE(runtime()->present(TileCoord(-2, 0))) << "it was turned off before the edit";
}

// With Auto Add Tiles off a World's absent tiles stay absent, and the edit says so
TEST_F(TerrainWorldBrushTest, AnEditSaysWhichTilesItLeftOut) {
    scene->scene->getComponent<TerrainWorldComponent>(world).autoAddTiles = false;
    const MapId height{MapKind::Height, 0};
    const std::vector<uint8_t> before = texel(height);
    TerrainScriptedBrush brush;
    brush.mode = TerrainBrushMode::Raise;
    brush.size = 6.0f;
    brush.strength = 1.0f;
    size_t leftOut = 0;
    std::string error;
    ASSERT_TRUE(window->scriptedStroke(scene->id, world, brush, {Vector3(20.0f, 0.0f, 20.0f), Vector3(61.0f, 0.0f, 20.0f), Vector3(100.0f, 0.0f, 20.0f)},
                                       error, nullptr, &leftOut)) << error;
    EXPECT_EQ(leftOut, 1u);
    EXPECT_NE(texel(height), before);

    const size_t steps = history()->position();
    EXPECT_FALSE(stroke(TerrainBrushMode::Raise, 0, error, {Vector3(100.0f, 0.0f, 20.0f)}));
    EXPECT_NE(error.find("Auto Add Tiles is off"), std::string::npos) << error;
    Op raise;
    raise.type = OpType::Raise;
    raise.delta = 2.0f;
    raise.shape.type = ShapeType::Circle;
    raise.shape.center = Vector2(100.0f, 20.0f);
    raise.shape.radius = 6.0f;
    EXPECT_FALSE(applyOpsToWorld({raise}, error));
    EXPECT_NE(error.find("Auto Add Tiles is off"), std::string::npos) << error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_FALSE(runtime()->present(TileCoord(1, 0)));

    raise.shape.center = Vector2(61.0f, 20.0f);
    const TerrainOpResult partly = previewTerrainOps(project.get(), scene, world, {raise}, OpOptions());
    EXPECT_TRUE(partly.ok) << partly.error;
    EXPECT_TRUE(partly.hasWarning("tiles_left_out"));
}

// The same with the button still down: stamps that waited for a later event reach a tile on each side of the
// World, each fits and both do not, so the write refuses the stroke and the rest of the drag finds none
TEST_F(TerrainWorldBrushTest, ADragTheWriteRefusesIsTakenBackOnce) {
    const MapId height{MapKind::Height, 0};
    TiledMapStore& store = runtime()->store();
    store.options().maxBoxTiles = 3;
    window->openForEntity(world, scene->id);
    window->armBrush(TerrainBrushMode::Raise);
    for (const bool onRelease : {false, true}) {
        SCOPED_TRACE(onRelease ? "refused as the button comes up" : "refused in the drag");
        const std::vector<uint8_t> before = texel(height);
        const auto files = importFolderFiles(folder);
        const size_t steps = history()->position();
        scene->isModified = false;
        const uint64_t cursor = Out::lastLogId();
        // one stamp an event
        window->setStrokeFrameBudget(1e-12);
        ASSERT_TRUE(window->beginStroke(scene->scene, down(20.0f, 20.0f)));
        EXPECT_NE(texel(height), before);
        ASSERT_TRUE(window->paintStroke(scene->scene, down(100.0f, 20.0f)));
        ASSERT_TRUE(window->paintStroke(scene->scene, down(-100.0f, 20.0f)));
        if (!onRelease) {
            window->setStrokeFrameBudget(1e9);
            EXPECT_FALSE(window->paintStroke(scene->scene, down(-100.0f, 20.5f))) << "the write took a World of four tiles a side";
            EXPECT_FALSE(history()->hasOpenInteractive());
            EXPECT_FALSE(window->paintStroke(scene->scene, down(20.0f, 20.0f)));
            EXPECT_FALSE(window->paintStroke(scene->scene, down(21.0f, 20.0f)));
        }
        window->endStroke();
        window->endStroke();
        EXPECT_FALSE(history()->hasOpenInteractive());
        EXPECT_EQ(history()->position(), steps);
        EXPECT_FALSE(scene->isModified);
        EXPECT_EQ(texel(height), before);
        EXPECT_FALSE(store.tiles().present(TileCoord(1, 0)));
        EXPECT_FALSE(store.tiles().present(TileCoord(-2, 0)));
        const std::vector<jasperengine::editor::LogEntry> said = Out::getLogsSince(cursor);
        EXPECT_EQ(std::count_if(said.begin(), said.end(), [](const auto& entry) { return entry.message.find("The Terrain brush") != std::string::npos; }), 1);
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
        EXPECT_EQ(importFolderFiles(folder), files);
    }
}

// Two ops the World takes one by one, and not together: the list is refused whole
TEST_F(TerrainWorldBrushTest, OpsThatOnlyFitOneByOneAreRefusedWhole) {
    TiledMapStore& store = runtime()->store();
    store.options().maxBoxTiles = 3;
    const auto files = importFolderFiles(folder);
    std::vector<Op> ops;
    for (const float x : {20.0f, 100.0f, -100.0f}) {
        Op raise;
        raise.type = OpType::Raise;
        raise.delta = 2.0f;
        raise.shape.type = ShapeType::Circle;
        raise.shape.center = Vector2(x, 20.0f);
        raise.shape.radius = 6.0f;
        ops.push_back(raise);
    }
    const size_t steps = history()->position();
    std::string error;
    EXPECT_FALSE(applyOpsToWorld(ops, error)) << "one of the three is lost";
    EXPECT_NE(error.find("3 tiles a side"), std::string::npos) << error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_FALSE(store.tiles().present(TileCoord(1, 0)));
    EXPECT_FALSE(store.tiles().present(TileCoord(-2, 0)));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_EQ(importFolderFiles(folder), files);

    // without the third it fits, and its undo and redo take the tile it made away and back
    ops.pop_back();
    ASSERT_TRUE(applyOpsToWorld(ops, error)) << error;
    const std::vector<uint8_t> raised = texel(MapId{MapKind::Height, 0});
    ASSERT_TRUE(history()->undo());
    EXPECT_FALSE(store.tiles().present(TileCoord(1, 0)));
    EXPECT_NE(texel(MapId{MapKind::Height, 0}), raised);
    ASSERT_TRUE(history()->redo());
    EXPECT_TRUE(store.tiles().present(TileCoord(1, 0)));
    EXPECT_EQ(texel(MapId{MapKind::Height, 0}), raised);
}

TEST_F(TerrainWorldBrushTest, PaintByRulesPaintsAWorld) {
    ASSERT_TRUE(component().heightMap.empty());
    EXPECT_TRUE(TerrainEditWindow::canPaintByRules(scene->scene, world)) << "Apply is greyed out";
    Op op;
    op.type = OpType::PaintByRules;
    PaintRule everywhere;
    everywhere.layer = 1;
    op.rules.push_back(everywhere);
    const MapId blend{MapKind::Blend, 0};
    const size_t steps = history()->position();
    std::string message;
    ASSERT_TRUE(TerrainEditWindow::applyPaintByRules(project.get(), scene, world, op, 32, message)) << message;
    EXPECT_EQ(history()->position(), steps + 1);
    const std::vector<uint8_t> painted = texel(blend);
    ASSERT_EQ(painted.size(), 4u);
    EXPECT_GT(painted[1], 0);
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(texel(blend), (std::vector<uint8_t>{0, 0, 0, 255}));
    EXPECT_EQ(plainMaps(), std::vector<std::string>());

    ASSERT_NO_FATAL_FAILURE(stopWorld());
    EXPECT_FALSE(TerrainEditWindow::applyPaintByRules(project.get(), scene, world, op, 32, message));
    EXPECT_NE(message.find("Turn it on"), std::string::npos) << message;
}

// #1660: edit_terrain's first hole on a World makes the map as its tiles' sections, not a blank image of
// the whole lattice, in one undo step; and an op without a shape is about the tiles there are
TEST_F(TerrainWorldImportJobTest, EditTerrainMakesAMapOfTheWorlds) {
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    const auto before = importFolderFiles(folder);
    Op cut;
    cut.type = OpType::CutHoles;
    cut.shape.type = ShapeType::Circle;
    cut.shape.center = Vector2(0.0f, 0.0f);
    cut.shape.radius = 5.0f;
    Op raise;
    raise.type = OpType::Raise;
    raise.delta = 2.0f;
    const std::vector<Op> ops = {cut, raise};
    const size_t start = history()->position();
    const TerrainOpResult preview = previewTerrainOps(project.get(), scene, world, ops, OpOptions());
    ASSERT_TRUE(preview.ok) << preview.error;
    EXPECT_EQ(preview.createdMaps, (std::vector<MapId>{MapId{MapKind::Hole, 0}}));
    TerrainOpResult reported;
    std::string error;
    ASSERT_TRUE(applyTerrainOpsWithUndo(project.get(), scene, world, ops, OpOptions(), preview, "Edit Terrain", reported, error)) << error;
    EXPECT_EQ(history()->position(), start + 1);
    EXPECT_EQ(reported.ops[1].changedTexels, 129 * 129) << "the four tiles, their shared borders once";
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto edited = importFolderFiles(folder);
    EXPECT_FALSE(live->store().tiles().tile(TileCoord(0, 0))->holes.empty());
    EXPECT_NE(edited.at("tiles/0_0.jtile"), before.at("tiles/0_0.jtile"));

    ASSERT_TRUE(history()->undo());
    std::vector<uint8_t> texels(100);
    const TexelRect own = live->store().tileRect(MapId{MapKind::Hole, 0}, TileCoord(0, 0));
    ASSERT_TRUE(live->store().readBytes(MapId{MapKind::Hole, 0}, TexelRect{own.x - 5, own.y - 5, 10, 10}, texels));
    EXPECT_EQ(std::count(texels.begin(), texels.end(), 255), 100) << "the undo closes the hole";
    ASSERT_TRUE(history()->redo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder), edited);
}

TEST_F(TerrainWorldImportJobTest, CancelLeavesFolderUntouched) {
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();
    bool called = false;
    TerrainWorldImportResult result;
    std::shared_ptr<TerrainWorldImportTask> task = startTerrainWorldImport(project.get(), scene->id, world, plan(), [&](const TerrainWorldImportResult& r) {
        result = r;
        called = true;
    });
    // before the swap runs on the main thread, wherever the job has got to
    task->cancel();
    ASSERT_TRUE(host.runUntil(called));
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(result.cancelled);
    EXPECT_EQ(history()->position(), steps) << "no undo step";
    EXPECT_EQ(importFolderFiles(folder), before) << "the world's folder is untouched";
    std::error_code ec;
    EXPECT_TRUE(!fs::exists(stashRoot(), ec) || fs::is_empty(stashRoot(), ec)) << "the job's own tiles are gone";
}

// What a failed import leaves of the tiles that were there: in the World's folder again, or in the step's
// own folder with the error that says so
class TerrainWorldImportFailsTest : public TerrainWorldImportJobTest {
protected:
    std::function<fs::space_info(const fs::path&)> space = terrainWorldDiskSpace();
    static fs::space_info disk(uintmax_t capacity, uintmax_t available) { return fs::space_info{capacity, available, available}; }

    void TearDown() override {
        io::setAtomicFileFaultInjector({});
        terrainWorldDiskSpace() = space;
        TerrainWorldImportJobTest::TearDown();
    }

    TerrainWorldImportResult import() {
        TerrainWorldImportResult result;
        bool called = false;
        startTerrainWorldImport(project.get(), scene->id, world, plan(), [&](const TerrainWorldImportResult& r) {
            result = r;
            called = true;
        });
        EXPECT_TRUE(host.runUntil(called));
        return result;
    }

    static bool inFolder(const fs::path& root, const fs::path& path) {
        return FileUtils::pathToGenericUtf8(path).rfind(FileUtils::pathToGenericUtf8(root) + "/", 0) == 0;
    }

    // Each `step` of a write into the World's folder fails once `good` of them went well
    void failWrites(const char* step, int good, std::errc code) {
        io::setAtomicFileFaultInjector([step = std::string(step), good, code, root = folder, done = std::make_shared<int>(0)](std::string_view at, const fs::path& path) {
            if (!inFolder(root, path) || at != step || (*done)++ < good) return std::error_code();
            return std::make_error_code(code);
        });
    }

    // The folder of a stash that holds every tile there was, byte for byte; empty when none does
    fs::path keptTiles(const std::map<std::string, std::string>& before) const {
        std::error_code ec;
        for (fs::directory_iterator it(stashRoot(), ec), end; !ec && it != end; it.increment(ec)) {
            std::map<std::string, std::string> kept = importFolderFiles(it->path() / "before");
            bool all = true;
            for (const auto& [name, bytes] : before) all = all && (name.rfind("tiles/", 0) != 0 || (kept.count(name) && kept.at(name) == bytes));
            if (all) return it->path() / "before" / "tiles";
        }
        return fs::path();
    }

    bool nothingStaged() const {
        std::error_code ec;
        return !fs::exists(stashRoot(), ec) || fs::is_empty(stashRoot(), ec);
    }
};

TEST_F(TerrainWorldImportFailsTest, TilesThatCannotBePutBackAreKept) {
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();
    // (two tiles are replaced, the third write fails, and so does every one that would put the two back)
    failWrites("rename", 2, std::errc::permission_denied);
    const TerrainWorldImportResult result = import();
    io::setAtomicFileFaultInjector({});
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(history()->position(), steps);
    ASSERT_NE(importFolderFiles(folder), before) << "the test made no tile fail to go back";
    const fs::path kept = keptTiles(before);
    ASSERT_FALSE(kept.empty()) << "the old tiles are gone: " << result.error;
    EXPECT_NE(result.error.find(FileUtils::pathToShownUtf8(kept)), std::string::npos) << result.error;
    EXPECT_EQ(result.error.find("Nothing was changed"), std::string::npos) << result.error;
    EXPECT_FALSE(fs::exists(kept.parent_path().parent_path() / "after")) << "the import's own tiles stay for nothing";

    // done as the error says, the World is as it was
    for (const auto& [name, bytes] : importFolderFiles(folder)) {
        if (before.count(name) && bytes == before.at(name)) continue;
        EXPECT_NE(result.error.find(name.substr(name.rfind('/') + 1)), std::string::npos) << name << " is not named: " << result.error;
        if (before.count(name)) fs::copy_file(kept.parent_path() / name, folder / name, fs::copy_options::overwrite_existing);
        else fs::remove(folder / name);
    }
    EXPECT_EQ(importFolderFiles(folder), before);
}

// The disk fills up after two tiles and the third cannot take its name either. The two go back though nothing
// can be written any more: the kept files take their names.
TEST_F(TerrainWorldImportFailsTest, AFullDiskPutsTheTilesBack) {
    const auto before = importFolderFiles(folder);
    const auto full = std::make_shared<int>(0), refused = std::make_shared<int>(0);
    io::setAtomicFileFaultInjector([full, refused, root = folder, written = 0, names = std::vector<fs::path>()](std::string_view step, const fs::path& path) mutable {
        if (!inFolder(root, path)) return std::error_code();
        if (step == "write" && ++written > 2) {
            ++*full;
            return std::make_error_code(std::errc::no_space_on_device);
        }
        if (step == "rename") {
            if (std::find(names.begin(), names.end(), path) == names.end()) names.push_back(path);
            if (names.size() >= 3 && path == names[2]) {
                ++*refused;
                return std::make_error_code(std::errc::permission_denied);
            }
        }
        return std::error_code();
    });
    const TerrainWorldImportResult result = import();
    io::setAtomicFileFaultInjector({});
    EXPECT_GE(*full, 2) << "no write failed while the tiles went back";
    EXPECT_GE(*refused, 1) << "the third tile was replaced";
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(importFolderFiles(folder), before) << result.error;
    EXPECT_NE(result.error.find("Nothing was changed."), std::string::npos) << result.error;
    EXPECT_EQ(result.error.find("Nothing was changed."), result.error.rfind("Nothing was changed.")) << "said twice: " << result.error;
    EXPECT_TRUE(nothingStaged());
}

// A disk that fills up while the tiles are replaced does not stop an import whose tiles are all on it already,
// nor its undo
TEST_F(TerrainWorldImportFailsTest, AFullDiskDoesNotStopTheSwap) {
    const auto before = importFolderFiles(folder);
    ASSERT_TRUE(import().ok);
    const auto imported = importFolderFiles(folder);
    ASSERT_TRUE(history()->undo());
    ASSERT_EQ(importFolderFiles(folder), before);

    const auto full = std::make_shared<int>(0);
    io::setAtomicFileFaultInjector([full, root = folder](std::string_view step, const fs::path& path) {
        if (step != "write" || !inFolder(root, path)) return std::error_code();
        ++*full;
        return std::make_error_code(std::errc::no_space_on_device);
    });
    const TerrainWorldImportResult result = import();
    EXPECT_TRUE(result.ok) << result.error;
    EXPECT_GE(*full, 7) << "the tiles were written";
    EXPECT_EQ(importFolderFiles(folder), imported);
    const int after = *full;
    EXPECT_TRUE(history()->undo());
    EXPECT_EQ(history()->lastUndoProblem(), "");
    EXPECT_GT(*full, after) << "the old tiles were written";
    EXPECT_EQ(importFolderFiles(folder), before);
}

TEST_F(TerrainWorldImportFailsTest, AFailedUndoKeepsTheOldTiles) {
    const auto before = importFolderFiles(folder);
    ASSERT_TRUE(import().ok);
    const auto imported = importFolderFiles(folder);
    failWrites("rename", 1, std::errc::permission_denied);
    history()->undo();
    const std::string problem = history()->lastUndoProblem();
    io::setAtomicFileFaultInjector({});
    ASSERT_NE(importFolderFiles(folder), before) << "the undo worked";

    // what it says works
    ASSERT_TRUE(history()->redo()) << history()->lastRefusal();
    EXPECT_EQ(importFolderFiles(folder), imported);
    ASSERT_TRUE(history()->undo()) << history()->lastRefusal();
    EXPECT_EQ(importFolderFiles(folder), before);

    // and the next step drops the undone one, not the only old tiles there are
    ASSERT_TRUE(history()->redo());
    failWrites("rename", 1, std::errc::permission_denied);
    history()->undo();
    io::setAtomicFileFaultInjector({});
    ASSERT_NE(importFolderFiles(folder), before);
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(2));
    ASSERT_FALSE(history()->canRedo());
    const fs::path kept = keptTiles(before);
    ASSERT_FALSE(kept.empty()) << "the old tiles are gone: " << problem;
    EXPECT_NE(problem.find(FileUtils::pathToShownUtf8(stashRoot())), std::string::npos) << problem;
    EXPECT_NE(problem.find("Redo"), std::string::npos) << problem;
}

TEST_F(TerrainWorldImportFailsTest, TheUndoWaitsWhileTheWorldIsOff) {
    const auto before = importFolderFiles(folder);
    ASSERT_TRUE(import().ok);
    const auto turn = [&](bool on) {
        scene->scene->getComponent<TerrainWorldComponent>(world).enabled = on;
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        scene->scene->getSystem<TerrainWorldSystem>()->ensureRuntime(world);
    };
    turn(false);
    EXPECT_FALSE(history()->undo()) << "the step left the history without being undone";
    turn(true);
    ASSERT_NE(runtime(), nullptr);
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(importFolderFiles(folder), before);
}

TEST_F(TerrainWorldImportFailsTest, NoRoomIsSaidBeforeAnythingIsWritten) {
    const auto before = importFolderFiles(folder);
    constexpr uintmax_t SIZE = uintmax_t(1) << 40;
    terrainWorldDiskSpace() = [](const fs::path&) { return disk(SIZE, 300 * 1024); };
    TerrainWorldImportResult result = import();
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("0.3 MB are free"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("need up to "), std::string::npos) << result.error;
    EXPECT_EQ(importFolderFiles(folder), before);
    EXPECT_TRUE(nothingStaged());

    // room when it starts and none when its tiles are ready
    terrainWorldDiskSpace() = [asked = std::make_shared<int>(0)](const fs::path&) { return disk(SIZE, (*asked)++ ? 1024 : SIZE); };
    result = import();
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("0.0 MB are free"), std::string::npos) << result.error;
    EXPECT_EQ(importFolderFiles(folder), before);
    EXPECT_TRUE(nothingStaged());

    // a mount that does not say how large it is refuses nothing
    terrainWorldDiskSpace() = [](const fs::path&) { return disk(0, 0); };
    result = import();
    EXPECT_TRUE(result.ok) << result.error;
}

// Generate Terrain makes or replaces a Terrain's one height map, which a World has not: it is refused before
// anything is made (generate_terrain, the Generate section and the Noise Graph window all start here)
TEST_F(TerrainWorldImportJobTest, GenerateIsRefusedOnAWorld) {
    noise::registerNoiseKind();
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();
    for (const auto& [running, dryRun] : {std::pair{true, true}, {true, false}, {false, true}, {false, false}}) {
        SCOPED_TRACE(std::string(running ? "" : "World off, ") + (dryRun ? "dry run" : "write"));
        if (!running && dryRun) {
            EXPECT_TRUE(TerrainWorldFiles::flushWorld(*live));
            scene->scene->getComponent<TerrainWorldComponent>(world).enabled = false;
            scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        }
        GenerationRequest request;
        graph::LoadReport report;
        request.graph = graph::load(TerrainPresets::json(TerrainPresets::list().front().id), report);
        ASSERT_TRUE(report.ok) << report.error;
        request.dryRun = dryRun;
        bool called = false;
        GenerationResult got;
        const std::shared_ptr<TerrainGeneration::Run> run = TerrainGeneration::start(project.get(), scene->id, world, std::move(request), [&](const GenerationResult& result) {
            got = result;
            called = true;
        });
        EXPECT_EQ(run, nullptr);
        ASSERT_TRUE(host.runUntil(called, 60));
        EXPECT_FALSE(got.ok) << got.changed.size() << " map(s) changed";
        EXPECT_EQ(got.errorCode, "terrain-world") << got.error;
    }
    EXPECT_TRUE(scene->scene->getComponent<TerrainComponent>(world).heightMap.empty()) << "a height map no World reads";
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(importFolderFiles(folder), before);
}

TEST_F(TerrainWorldImportJobTest, EditDuringTheJobRefusesTheSwap) {
    const TerrainWorldImportPlan made = plan();
    const size_t steps = history()->position();
    bool called = false;
    TerrainWorldImportResult result;
    startTerrainWorldImport(project.get(), scene->id, world, made, [&](const TerrainWorldImportResult& r) {
        result = r;
        called = true;
    });
    // a tile the import changes is edited and saved before the swap: the import would lose it
    TerrainWorldRuntime* live = runtime();
    ASSERT_TRUE(live);
    const int m = live->lattice().heightOrigin();
    std::vector<float> values(4, 0.9f);
    ASSERT_TRUE(live->store().write(MapId{MapKind::Height, 0}, TexelRect{m + 10, m + 10, 2, 2}, values).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto edited = importFolderFiles(folder);
    ASSERT_TRUE(host.runUntil(called));
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("changed while"), std::string::npos) << result.error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(importFolderFiles(folder), edited);
}

// What sample_terrain says of a World's point comes from its tiles, and is null where none is in memory
TEST_F(TerrainWorldBrushTest, APointsMaterialIsItsTiles) {
    using jasperengine::editor::mcp::Json;
    component().surfaceLayers.resize(2);
    std::string error;
    ASSERT_TRUE(stroke(TerrainBrushMode::PaintLayer, 1, error)) << error;
    Op cut;
    cut.type = OpType::CutHoles;
    cut.shape.type = ShapeType::Circle;
    cut.shape.center = Vector2(-1.0f, 40.0f);   // across a border of two tiles
    cut.shape.radius = 5.0f;
    const std::vector<Op> ops{cut};
    const TerrainOpResult preview = previewTerrainOps(project.get(), scene, world, ops, OpOptions());
    TerrainOpResult reported;
    ASSERT_TRUE(applyTerrainOpsWithUndo(project.get(), scene, world, ops, OpOptions(), preview, "Edit Terrain", reported, error)) << error;
    const auto at = [&](float x, float z, bool known = true) {
        Json sample;
        EXPECT_EQ(jasperengine::editor::mcp::addTerrainPointMaterial(scene->scene, world, x, z, true, sample), known) << x << ", " << z;
        return sample;
    };
    const auto weightOf = [](const Json& sample, int layer) {
        for (const Json& entry : sample["layers_painted"]) {
            if (entry["layer"] == layer) return entry["weight"].get<float>();
        }
        return 0.0f;
    };

    const Json painted = at(20.0f, 20.0f);
    EXPECT_GT(weightOf(painted, 1), 0.9f) << painted.dump();
    EXPECT_FALSE(painted["layers_drawn"].empty());
    EXPECT_EQ(painted["hole"], false);
    EXPECT_EQ(painted["collision_gap"], false);
    EXPECT_EQ(painted["nav_excluded"], false);
    EXPECT_EQ(weightOf(at(-20.0f, -20.0f), 1), 0.0f);
    for (const float x : {-1.5f, 0.5f}) {
        SCOPED_TRACE(x);
        const Json hole = at(x, 40.5f);
        EXPECT_EQ(hole["hole"], true);
        EXPECT_EQ(hole["collision_gap"], true);
        EXPECT_EQ(hole["nav_excluded"], true);
    }
    const Json coverage = jasperengine::editor::mcp::terrainCoverageJson(component(), -4.0f, 37.0f, 2.0f, 43.0f);
    EXPECT_GT(coverage["hole_fraction"].get<double>(), 0.9) << coverage.dump();
    EXPECT_EQ(coverage["unknown_fraction"], 0.0);
    EXPECT_FALSE(jasperengine::editor::mcp::terrainHolesJson(component()).is_null());

    const auto expectUnknown = [&](const Json& sample) {
        for (const char* field : {"collision_gap", "nav_excluded", "layers_painted", "layers_drawn", "fetches"}) EXPECT_TRUE(sample[field].is_null()) << field;
    };
    expectUnknown(at(1000.0f, 1000.0f, false));
    // started again, and nothing has asked for its tiles yet
    ASSERT_NO_FATAL_FAILURE(restart());
    ASSERT_EQ(runtime()->resident(TileCoord(0, 0)), nullptr);
    EXPECT_EQ(jasperengine::editor::mcp::terrainCoverageJson(component(), 10.0f, 10.0f, 30.0f, 30.0f)["unknown_fraction"], 1.0);
    // outside Play a point's height reads its tile, so the paint is there again
    EXPECT_GT(weightOf(at(20.0f, 20.0f), 1), 0.9f);
    // Play waits for no file
    scene->playState = ScenePlayState::PLAYING;
    ASSERT_NO_FATAL_FAILURE(restart());
    ASSERT_TRUE(runtime()->playing());
    expectUnknown(at(20.0f, 20.0f, false));
    EXPECT_EQ(runtime()->resident(TileCoord(0, 0)), nullptr);
    scene->playState = ScenePlayState::STOPPED;
}

// #1637: another program changed files of the world's folder (a pull) since the editor read them
class TerrainWorldFilesChangedTest : public TerrainWorldImportJobTest {
protected:
    void TearDown() override {
        EditedAssetFiles::get().clear();
        TerrainWorldImportJobTest::TearDown();
    }
    // 2 x 2 samples of tile (0, 0), `at` samples from its corner
    void sculpt(int at, float height) {
        TerrainWorldRuntime* live = runtime();
        const int m = live->lattice().heightOrigin();
        ASSERT_TRUE(live->store().write(MapId{MapKind::Height, 0}, TexelRect{m + at, m + at, 2, 2}, std::vector<float>(4, height)).ok);
    }
    void put(const fs::path& file, const std::string& bytes) { jasperengine::test::TestTempDir::write(file, bytes); }
    float heightAt(int at) { return heightAt(at, at); }
    float heightAt(int x, int z) {
        TerrainWorldRuntime* live = runtime();
        const int m = live->lattice().heightOrigin();
        std::vector<float> value(1, -1.0f);
        EXPECT_TRUE(live->store().read(MapId{MapKind::Height, 0}, TexelRect{m + x, m + z, 1, 1}, value));
        return value[0];
    }
    // The world has ours, theirs (0.7 at sample 20) is pulled, and a stroke is made at sample 30
    void pullUnderAStroke() {
        ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
        const std::string ours = importFolderFiles(folder)[tileName];
        ASSERT_NO_FATAL_FAILURE(sculpt(20, 0.7f));
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
        theirs = importFolderFiles(folder)[tileName];
        ASSERT_NE(theirs, ours);
        put(folder / tileName, ours);
        runtime()->fileChanged(TileCoord(0, 0), true);
        put(folder / tileName, theirs);
        ASSERT_NO_FATAL_FAILURE(sculpt(30, 0.9f));
        TerrainWorldFiles::flushWorld(*runtime());
        ASSERT_TRUE(importFolderFiles(folder)[tileName] == theirs) << "their tile was written over";
    }
    void watcherReports(const fs::path& file) {
        HotReloadService& service = HotReloadService::get();
        service.attach(*project);
        service.apply(ChangeSet::fromPaths({file}), ApplyOptions());
        service.detach();
    }
    // One undo step: 2 x 2 samples at each corner, counted from tile (0, 0)'s
    void stroke(const std::vector<std::pair<int, int>>& corners, float value, MapId map = MapId{MapKind::Height, 0}) {
        std::unique_ptr<Command> step;
        ASSERT_NO_FATAL_FAILURE(makeStroke(corners, value, map, step));
        ASSERT_TRUE(history()->addCommandNoMerge(step.release()));
    }
    void makeStroke(const std::vector<std::pair<int, int>>& corners, float value, MapId map, std::unique_ptr<Command>& step) {
        const TexelRect first = runtime()->store().tileRect(map, TileCoord(0, 0));
        const size_t values = map.kind == MapKind::Blend ? 16 : 4;
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, scene->scene->getComponent<TerrainComponent>(world));
        OverlayMapStore overlay(store);
        for (const auto& [x, z] : corners)
            ASSERT_TRUE(overlay.write(map, TexelRect{first.x + x, first.y + z, 2, 2}, std::vector<float>(values, value)).ok);
        step = std::make_unique<TerrainMapDeltaCmd>(project.get(), scene->id, world, world, overlay, false);
        overlay.discard();
    }
    // One undo step over the tiles (-1, 0) to (1, 1)
    void importRamp() {
        const TerrainWorldImportResult result = importWhile([] {});
        ASSERT_TRUE(result.ok) << result.error;
    }
    // `during` runs once the import read what the files are, before it writes them
    TerrainWorldImportResult importWhile(const std::function<void()>& during) {
        bool called = false;
        TerrainWorldImportResult result;
        startTerrainWorldImport(project.get(), scene->id, world, plan(), [&](const TerrainWorldImportResult& r) {
            result = r;
            called = true;
        });
        during();
        EXPECT_TRUE(host.runUntil(called));
        return result;
    }
    // The manifest as another program would leave it: its highest height is another one
    std::string otherManifest() {
        std::string manifest = importFolderFiles(folder)["manifest.yaml"];
        const size_t at = manifest.find("maxHeight: 32");
        EXPECT_NE(at, std::string::npos) << manifest;
        if (at != std::string::npos) manifest.replace(at, 13, "maxHeight: 48");
        return manifest;
    }
    // Theirs is pulled, and the editor adds a map, which the manifest names
    void pullUnderANewMap() {
        ASSERT_NE(runtime(), nullptr);
        theirs = otherManifest();
        put(folder / "manifest.yaml", theirs);
        ASSERT_TRUE(runtime()->store().createMap(MapId{MapKind::Hole, 0}, MapFormat(), 1.0f).ok);
        EXPECT_FALSE(TerrainWorldFiles::flushWorld(*runtime()));
        ASSERT_EQ(importFolderFiles(folder)["manifest.yaml"], theirs) << "their manifest was written over";
        ASSERT_EQ(EditedAssetFiles::get().waiting(), std::set<fs::path>{(folder / "manifest.yaml").lexically_normal()});
    }
    const std::string tileName = "tiles/0_0.jtile";
    std::string theirs;
};

TEST_F(TerrainWorldFilesChangedTest, ATileIsNotWrittenOver) {
    ASSERT_NO_FATAL_FAILURE(pullUnderAStroke());
}

TEST_F(TerrainWorldFilesChangedTest, KeepMineWritesTheTile) {
    ASSERT_NO_FATAL_FAILURE(pullUnderAStroke());
    EditedAssetFiles& files = EditedAssetFiles::get();
    ASSERT_EQ(files.waiting().size(), 1u);
    files.keepMine(*project, *files.waiting().begin());
    EXPECT_TRUE(files.waiting().empty());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    runtime()->fileChanged(TileCoord(0, 0), true);
    EXPECT_NEAR(heightAt(30), 0.9f, 0.001f);
    EXPECT_LT(heightAt(20), 0.6f);
}

TEST_F(TerrainWorldFilesChangedTest, ReloadTakesTheirTile) {
    ASSERT_NO_FATAL_FAILURE(pullUnderAStroke());
    EditedAssetFiles& files = EditedAssetFiles::get();
    ASSERT_EQ(files.waiting().size(), 1u);
    files.reload(*project, *files.waiting().begin());
    EXPECT_TRUE(files.waiting().empty());
    EXPECT_NEAR(heightAt(20), 0.7f, 0.001f);
    EXPECT_LT(heightAt(30), 0.6f);
    EXPECT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_TRUE(importFolderFiles(folder)[tileName] == theirs);
}

// The file watcher's word of a change: files nobody edits are read again, with no question
TEST_F(TerrainWorldFilesChangedTest, AFileNobodyEditsIsReadAgain) {
    ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string ours = importFolderFiles(folder)[tileName];
    ASSERT_NO_FATAL_FAILURE(sculpt(20, 0.7f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    put(folder / tileName, ours);
    watcherReports(folder / tileName);
    EXPECT_NEAR(heightAt(10), 0.5f, 0.001f);
    EXPECT_LT(heightAt(20), 0.6f);

    const std::string manifest = otherManifest();
    put(folder / "manifest.yaml", manifest);
    watcherReports(folder / "manifest.yaml");
    TerrainWorldFiles::update(*project, 0.0);
    EXPECT_EQ(runtime()->manifest().maps.maxHeight, 48.0f);
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_EQ(importFolderFiles(folder)["manifest.yaml"], manifest);
}

// A step that holds the tile it made and no delta goes too: its undo would take their tile away
TEST_F(TerrainWorldFilesChangedTest, AStepThatOnlyMadeTheTileGoes) {
    ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile());
    const size_t position = history()->position();
    const std::string made = "tiles/1_0.jtile";
    const int m = runtime()->lattice().heightOrigin();
    const std::string flat = importFolderFiles(folder)[made];
    ASSERT_TRUE(runtime()->store().write(MapId{MapKind::Height, 0}, TexelRect{m + 64 + 20, m + 20, 2, 2}, std::vector<float>(4, 0.7f)).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string pulled = importFolderFiles(folder)[made];
    ASSERT_NE(pulled, flat);
    put(folder / made, flat);
    runtime()->fileChanged(TileCoord(1, 0), true);

    watcherReports(folder / tileName);
    EXPECT_EQ(history()->position(), position) << "a report about another tile";
    put(folder / made, pulled);
    watcherReports(folder / made);
    EXPECT_EQ(history()->position(), position - 1);
    EXPECT_TRUE(runtime()->store().tiles().present(TileCoord(1, 0)));
}

// #1640: another program's tile is read, and a stroke on the old one is undone before the watcher's word
TEST_F(TerrainWorldFilesChangedTest, AnUndoneStrokeLeavesTheirTile) {
    const MapId height{MapKind::Height, 0};
    ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string ours = importFolderFiles(folder)[tileName];
    ASSERT_NO_FATAL_FAILURE(sculpt(20, 0.7f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    theirs = importFolderFiles(folder)[tileName];
    put(folder / tileName, ours);
    watcherReports(folder / tileName);
    TerrainWorldRuntime* live = runtime();
    const int m = live->lattice().heightOrigin();
    EditorTerrainStore store(project.get(), scene->id, scene->scene, world, scene->scene->getComponent<TerrainComponent>(world));
    OverlayMapStore overlay(store);
    ASSERT_TRUE(overlay.write(height, TexelRect{m + 30, m + 30, 2, 2}, std::vector<float>(4, 0.9f)).ok);
    auto stroke = std::make_unique<TerrainMapDeltaCmd>(project.get(), scene->id, world, world, overlay, false);
    overlay.discard();
    ASSERT_TRUE(history()->addCommandNoMerge(stroke.release()));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(history()->redo()) << "the editor's own writes are nobody else's";
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));

    put(folder / tileName, theirs);
    live->fileChanged(TileCoord(0, 0), true);
    EXPECT_FALSE(history()->undo());
    EXPECT_NE(history()->lastRefusal().find("0_0.jtile"), std::string::npos) << history()->lastRefusal();
    EXPECT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_TRUE(importFolderFiles(folder)[tileName] == theirs) << "their tile was written over";
}

// A stroke over two tiles leaves the history when one of them is pulled. What it left on the other tile
// stays, so the strokes made on the same samples before it, or undone after it, no longer apply. (The
// pulled tile is not the next one: a stroke's delta is kept in 64 x 64 blocks, and one that reaches the
// pulled tile goes by itself)
TEST_F(TerrainWorldFilesChangedTest, AStrokeUnderADroppedOneGoesToo) {
    const size_t steps = history()->position();
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(2));
    const std::string tile = "tiles/2_0.jtile";
    const std::string pulled = importFolderFiles(folder)[tile];
    const float flat = heightAt(10);
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}}, 0.5f));
    ASSERT_NO_FATAL_FAILURE(stroke({{30, 30}}, 0.6f));
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}, {128 + 20, 20}}, 0.8f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    put(folder / tile, pulled);
    watcherReports(folder / tile);
    ASSERT_NEAR(heightAt(10), 0.8f, 0.001f);

    ASSERT_TRUE(history()->undo());
    EXPECT_NEAR(heightAt(30), flat, 0.001f) << "a stroke on other samples is undone as before";
    EXPECT_EQ(history()->position(), steps) << "a step is left that would be undone on heights it was not made on";
    EXPECT_NEAR(heightAt(10), 0.8f, 0.001f);
}

TEST_F(TerrainWorldFilesChangedTest, AnUndoneStrokeOverADroppedOneGoesToo) {
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(2));
    const std::string tile = "tiles/2_0.jtile";
    const std::string ours = importFolderFiles(folder)[tile];
    const float flat = heightAt(10);
    const int m = runtime()->lattice().heightOrigin();
    ASSERT_TRUE(runtime()->store().write(MapId{MapKind::Height, 0}, TexelRect{m + 128 + 40, m + 40, 2, 2}, std::vector<float>(4, 0.7f)).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string pulled = importFolderFiles(folder)[tile];
    ASSERT_NE(pulled, ours);
    put(folder / tile, ours);
    runtime()->fileChanged(TileCoord(2, 0), true);
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}, {128 + 20, 20}}, 0.8f));
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}}, 0.5f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const size_t steps = history()->entries().size();
    put(folder / tile, pulled);
    watcherReports(folder / tile);
    ASSERT_LT(history()->entries().size(), steps) << "their tile left the stroke on it in the history";

    history()->redo();
    history()->redo();
    EXPECT_NEAR(heightAt(10), flat, 0.001f) << "a step redone on heights it was not made on";
}

// Import Heightmap writes whole tiles: when it goes, the tiles nobody else changed stay as it left them, and
// no stroke under it applies to them. (The pulled tile is again one the stroke does not reach)
TEST_F(TerrainWorldFilesChangedTest, AStrokeUnderADroppedImportGoesToo) {
    const size_t steps = history()->position();
    const std::string tile = "tiles/-1_0.jtile";
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(1));
    ASSERT_NO_FATAL_FAILURE(stroke({{64 + 20, 20}}, 0.9f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string pulled = importFolderFiles(folder)[tile];
    ASSERT_NO_FATAL_FAILURE(importRamp());
    const float imported = heightAt(64 + 20, 20);
    ASSERT_LT(imported, 0.8f);
    ASSERT_NE(importFolderFiles(folder)[tile], pulled);
    put(folder / tile, pulled);
    watcherReports(folder / tile);

    EXPECT_EQ(history()->position(), steps) << "a step is left that would be undone on heights it was not made on";
    if (history()->position() > steps) history()->undo();
    EXPECT_NEAR(heightAt(64 + 20, 20), imported, 0.0001f);
}

TEST_F(TerrainWorldFilesChangedTest, AnUndoneStrokeOverADroppedImportGoesToo) {
    const std::string tile = "tiles/-1_0.jtile";
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(1));
    const size_t steps = history()->entries().size();
    const float flat = heightAt(64 + 20, 20);
    const std::string ours = importFolderFiles(folder)[tile];
    ASSERT_NO_FATAL_FAILURE(importRamp());
    const std::string pulled = importFolderFiles(folder)[tile];
    ASSERT_NE(pulled, ours);
    ASSERT_NO_FATAL_FAILURE(stroke({{64 + 20, 20}}, 0.9f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    put(folder / tile, pulled);
    watcherReports(folder / tile);

    EXPECT_EQ(history()->entries().size(), steps) << "a step is left that would be redone on heights it was not made on";
    history()->redo();
    EXPECT_NEAR(heightAt(64 + 20, 20), flat, 0.0001f);
}

// R51: Repair Seams is the whole world's, whatever is in memory, and one undo step
TEST_F(TerrainWorldFilesChangedTest, RepairSeamsReachesTilesNotInMemory) {
    std::string bytes = importFolderFiles(folder)[tileName];
    WorldTile bad;
    ASSERT_EQ(decodeTile(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()), terrainWorldEditorCodec(), bad), TileError::None);
    const uint16_t good = bad.sample(1, 21);
    bad.setSample(1, 21, static_cast<uint16_t>(good + 77));
    std::vector<uint8_t> changed;
    ASSERT_TRUE(encodeTile(bad, terrainWorldEditorCodec(), TileEncodeOptions{}, changed));
    put(folder / tileName, std::string(changed.begin(), changed.end()));
    scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
    ASSERT_NE(runtime(), nullptr);
    ASSERT_EQ(runtime()->resident(TileCoord(0, 0)), nullptr);
    ASSERT_EQ(runtime()->resident(TileCoord(-1, 0)), nullptr);
    const auto before = importFolderFiles(folder);
    const size_t steps = history()->position();

    std::vector<TileCoord> repaired;
    int samples = 0;
    std::string error;
    ASSERT_TRUE(repairTerrainWorldSeams(project.get(), scene->id, world, {}, repaired, samples, error)) << error;
    EXPECT_EQ(repaired, (std::vector<TileCoord>{TileCoord(-1, 0), TileCoord(0, 0)}));
    EXPECT_EQ(samples, 1);
    ASSERT_EQ(history()->position(), steps + 1) << "one undo step";
    EXPECT_EQ(runtime()->tile(TileCoord(0, 0))->sample(1, 21), good) << "the tile with the lower x decides";
    EXPECT_NE(importFolderFiles(folder), before);
    ASSERT_TRUE(repairTerrainWorldSeams(project.get(), scene->id, world, {}, repaired, samples, error)) << error;
    EXPECT_TRUE(repaired.empty());
    EXPECT_EQ(history()->position(), steps + 1) << "nothing to repair is no step";

    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_EQ(importFolderFiles(folder), before);
}

TEST_F(TerrainWorldFilesChangedTest, AStrokeUnderDroppedRemovedTilesGoesToo) {
    const size_t steps = history()->position();
    const std::string tile = "tiles/2_0.jtile";
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(2));
    const std::string pulled = importFolderFiles(folder)[tile];
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}}, 0.9f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    std::string error;
    ASSERT_TRUE(editTerrainWorldTiles(project.get(), scene->id, world, {TileCoord(0, 0), TileCoord(2, 0)}, true, error)) << error;
    ASSERT_FALSE(fs::exists(folder / tile));
    put(folder / tile, pulled);
    watcherReports(folder / tile);

    EXPECT_EQ(history()->position(), steps) << "a stroke is left on a tile that is not there";
    if (history()->position() > steps) history()->undo();
    EXPECT_FALSE(runtime()->store().tiles().present(TileCoord(0, 0)));
}

// An import replaces whole tiles, so it does not start over edits that are not saved: they are in no file
TEST_F(TerrainWorldFilesChangedTest, AnImportWaitsForTheAnswerAboutTheirTile) {
    ASSERT_NO_FATAL_FAILURE(pullUnderAStroke());
    const size_t steps = history()->position();
    const auto files = importFolderFiles(folder);
    const std::set<fs::path> asked{(folder / tileName).lexically_normal()};
    const TerrainWorldImportResult result = importWhile([] {});
    EXPECT_FALSE(result.ok) << "written over their tile and the stroke";
    EXPECT_NE(result.error.find("tile (0, 0)"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("Keep Mine"), std::string::npos) << result.error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(importFolderFiles(folder), files);
    EXPECT_NEAR(heightAt(30), 0.9f, 0.001f) << "the stroke is gone";
    EXPECT_EQ(EditedAssetFiles::get().waiting(), asked);

    EditedAssetFiles::get().keepMine(*project, folder / tileName);
    ASSERT_NO_FATAL_FAILURE(importRamp());
    EXPECT_NE(importFolderFiles(folder), files);
}

// The stroke is made while the import reads: their file is still the one it read
TEST_F(TerrainWorldFilesChangedTest, AnImportDoesNotTakeAStrokeMadeMeanwhile) {
    ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string ours = importFolderFiles(folder)[tileName];
    ASSERT_NO_FATAL_FAILURE(sculpt(20, 0.7f));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    theirs = importFolderFiles(folder)[tileName];
    put(folder / tileName, ours);
    runtime()->fileChanged(TileCoord(0, 0), true);
    put(folder / tileName, theirs);
    const size_t steps = history()->position();
    const auto files = importFolderFiles(folder);
    const TerrainWorldImportResult result = importWhile([&] { sculpt(30, 0.9f); });
    EXPECT_FALSE(result.ok) << "written over their tile and the stroke";
    EXPECT_NE(result.error.find("tile (0, 0)"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("Keep Mine"), std::string::npos) << result.error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(importFolderFiles(folder), files);
    EXPECT_NEAR(heightAt(30), 0.9f, 0.001f) << "the stroke is gone";
    EXPECT_EQ(EditedAssetFiles::get().waiting(), std::set<fs::path>{(folder / tileName).lexically_normal()});
}

TEST_F(TerrainWorldFilesChangedTest, AnImportDoesNotTakeAnEditThatCannotBeSaved) {
    ASSERT_NO_FATAL_FAILURE(sculpt(30, 0.9f));
    fs::remove(folder / tileName);
    fs::create_directories(folder / tileName);   // no file can take its place
    const size_t steps = history()->position();
    const auto files = importFolderFiles(folder);
    const TerrainWorldImportResult result = importWhile([] {});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("tile (0, 0)"), std::string::npos) << result.error;
    EXPECT_NE(result.error.find("not saved"), std::string::npos) << result.error;
    EXPECT_EQ(history()->position(), steps);
    EXPECT_EQ(importFolderFiles(folder), files);
    EXPECT_NEAR(heightAt(30), 0.9f, 0.001f) << "the stroke is gone";
    fs::remove(folder / tileName);
    EXPECT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_TRUE(fs::is_regular_file(folder / tileName));
}

// A blend map has four bytes a sample, and an origin and a resolution of its own: its 64 x 64 blocks span more
// tiles than a height's, so the pulled tile is further away
TEST_F(TerrainWorldFilesChangedTest, APaintedStrokeUnderADroppedOneGoesToo) {
    const MapId blend{MapKind::Blend, 0};
    const size_t steps = history()->position();
    const std::string tile = "tiles/4_0.jtile";
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile(4));
    TiledMapStore& maps = runtime()->store();
    ASSERT_TRUE(maps.createMap(blend, MapFormat(), 0.0f).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string pulled = importFolderFiles(folder)[tile];
    const TexelRect first = maps.tileRect(blend, TileCoord(0, 0));
    const int second = maps.tileRect(blend, TileCoord(4, 0)).x - first.x;
    const auto painted = [&](int at) {
        std::vector<float> value(4, -1.0f);
        EXPECT_TRUE(maps.read(blend, TexelRect{first.x + at, first.y + at, 1, 1}, value));
        return value[0];
    };
    const float bare = painted(30);
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}}, 0.4f, blend));
    ASSERT_NO_FATAL_FAILURE(stroke({{30, 30}}, 0.6f, blend));
    ASSERT_NO_FATAL_FAILURE(stroke({{10, 10}, {second + 20, 20}}, 0.8f, blend));
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    ASSERT_NE(importFolderFiles(folder)[tile], pulled);
    put(folder / tile, pulled);
    watcherReports(folder / tile);

    ASSERT_EQ(history()->stepsSince(steps), 1u);
    ASSERT_NEAR(painted(30), 0.6f, 0.01f);
    ASSERT_TRUE(history()->undo());
    EXPECT_NEAR(painted(30), bare, 0.01f) << "a stroke on other samples is undone as before";
    EXPECT_NEAR(painted(10), 0.8f, 0.01f);
}

// A stroke in a group (an MCP batch) goes as one by itself does: with a tile, and when the world starts again
TEST_F(TerrainWorldFilesChangedTest, AGroupedStrokeGoesToo) {
    const auto group = [&](float height) {
        std::vector<std::unique_ptr<Command>> parts(2);
        ASSERT_NO_FATAL_FAILURE(makeStroke({{10, 10}}, height, MapId{MapKind::Height, 0}, parts[0]));
        ASSERT_NO_FATAL_FAILURE(makeStroke({{30, 30}}, height, MapId{MapKind::Height, 0}, parts[1]));
        ASSERT_TRUE(history()->addCommandNoMerge(new CommandGroup(std::move(parts), "Batch", false)));
        ASSERT_NEAR(heightAt(30), height, 0.001f);
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    };
    const size_t steps = history()->position();
    const std::string pulled = importFolderFiles(folder)[tileName];
    ASSERT_NO_FATAL_FAILURE(group(0.5f));
    ASSERT_EQ(history()->position(), steps + 1);
    put(folder / tileName, pulled);
    watcherReports(folder / tileName);
    EXPECT_EQ(history()->position(), steps) << "their tile left the group in the history";

    ASSERT_NO_FATAL_FAILURE(group(0.6f));
    ASSERT_EQ(history()->stepsSince(steps), 1u);
    put(folder / "manifest.yaml", otherManifest());
    watcherReports(folder / "manifest.yaml");
    TerrainWorldFiles::update(*project, 0.0);
    ASSERT_EQ(runtime()->manifest().maps.maxHeight, 48.0f) << "the world did not start again";
    EXPECT_EQ(history()->stepsSince(steps), 0u) << "the group outlived the world it was cut from";
}

TEST_F(TerrainWorldFilesChangedTest, AStrokeLeavesTheirManifest) {
    ASSERT_NE(runtime(), nullptr);
    theirs = otherManifest();
    put(folder / "manifest.yaml", theirs);
    ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
    TerrainWorldFiles::flushWorld(*runtime());
    EXPECT_EQ(importFolderFiles(folder)["manifest.yaml"], theirs) << "a stroke changes nothing of the manifest";
}

TEST_F(TerrainWorldFilesChangedTest, KeepMineWritesTheManifest) {
    ASSERT_NO_FATAL_FAILURE(pullUnderANewMap());
    EditedAssetFiles::get().keepMine(*project, folder / "manifest.yaml");
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    const std::string mine = importFolderFiles(folder)["manifest.yaml"];
    EXPECT_NE(mine.find("maxHeight: 32"), std::string::npos) << mine;
    EXPECT_NE(mine.find("hasHoles: true"), std::string::npos) << mine;
}

TEST_F(TerrainWorldFilesChangedTest, ReloadTakesTheirManifest) {
    ASSERT_NO_FATAL_FAILURE(pullUnderANewMap());
    EditedAssetFiles::get().reload(*project, folder / "manifest.yaml");
    TerrainWorldFiles::update(*project, 0.0);
    ASSERT_NE(runtime(), nullptr);
    EXPECT_EQ(runtime()->manifest().maps.maxHeight, 48.0f);
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*runtime()));
    EXPECT_EQ(importFolderFiles(folder)["manifest.yaml"], theirs);
}

// A world saved before #1647: what its tiles add to the manifest is no edit, and no other program's change
TEST_F(TerrainWorldFilesChangedTest, AMapOnlyTheTilesNameIsNoChange) {
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    const MapId hole{MapKind::Hole, 0};
    ASSERT_TRUE(live->store().createMap(hole, MapFormat(), 1.0f).ok);
    const TexelRect cut = live->store().tileRect(hole, TileCoord(0, 0));
    ASSERT_TRUE(live->store().writeBytes(hole, TexelRect{cut.x + 4, cut.y + 4, 2, 2}, std::vector<uint8_t>(4, 0)).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    std::string old = importFolderFiles(folder)["manifest.yaml"];
    const size_t at = old.find("hasHoles: true");
    ASSERT_NE(at, std::string::npos) << old;
    old.replace(at, 14, "hasHoles: false");
    put(folder / "manifest.yaml", old);
    scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
    ASSERT_NE(live = runtime(), nullptr);
    ASSERT_TRUE(live->manifest().maps.hasHoles);

    ASSERT_NO_FATAL_FAILURE(sculpt(10, 0.5f));
    EXPECT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder)["manifest.yaml"], old) << "a stroke changes nothing of the manifest";
    // an edit of the manifest is written over the file it was read from, with no question
    ASSERT_TRUE(live->store().createMap(MapId{MapKind::Blend, 0}, MapFormat(), 0.0f).ok);
    EXPECT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_TRUE(EditedAssetFiles::get().waiting().empty());
    const std::string now = importFolderFiles(folder)["manifest.yaml"];
    EXPECT_NE(now.find("hasHoles: true"), std::string::npos) << now;
    EXPECT_NE(now.find("blendMaps: 1"), std::string::npos) << now;
}

// A map made in the editor (a World's first hole, its first painted layer) is one of the world's: the
// renderer asks the world for holes, and so does whoever opens it again
TEST_F(TerrainWorldImportJobTest, AMadeMapIsOneOfTheWorlds) {
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    ASSERT_FALSE(live->manifest().maps.hasHoles);
    const MapId hole{MapKind::Hole, 0}, blend{MapKind::Blend, 0};
    ASSERT_TRUE(live->store().createMap(hole, MapFormat(), 1.0f).ok);
    ASSERT_TRUE(live->store().createMap(blend, MapFormat(), 0.0f).ok);
    EXPECT_TRUE(live->manifest().maps.hasHoles) << "the hole is not drawn";
    const TexelRect cut = live->store().tileRect(hole, TileCoord(0, 0)), painted = live->store().tileRect(blend, TileCoord(0, 0));
    ASSERT_TRUE(live->store().writeBytes(hole, TexelRect{cut.x + 4, cut.y + 4, 2, 2}, std::vector<uint8_t>(4, 0)).ok);
    ASSERT_TRUE(live->store().writeBytes(blend, TexelRect{painted.x + 4, painted.y + 4, 2, 2}, std::vector<uint8_t>(16, 200)).ok);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));

    std::string text = importFolderFiles(folder)["manifest.yaml"];
    EXPECT_NE(text.find("hasHoles: true"), std::string::npos) << text;
    EXPECT_NE(text.find("blendMaps: 1"), std::string::npos) << text;

    // a world saved without them has the maps its tiles hold
    for (const auto& [saved, lost] : {std::pair<std::string, std::string>{"hasHoles: true", "hasHoles: false"}, {"blendMaps: 1", "blendMaps: 0"}}) {
        const size_t at = text.find(saved);
        if (at != std::string::npos) text.replace(at, saved.size(), lost);
    }
    std::ofstream(folder / "manifest.yaml", std::ios::binary | std::ios::trunc) << text;
    WorldManifest back;
    std::string error;
    ASSERT_TRUE(readWorldManifest(folder, back, error)) << error;
    EXPECT_TRUE(back.maps.hasHoles);
    EXPECT_EQ(back.maps.blendMaps, 1);
    EXPECT_EQ(back.maps.densityMaps, 0);
    EXPECT_EQ(back.maps.blendFill[0][3], 1.0f);
}

// Play makes a World's runtime again when it starts and when it stops, and the steps taken before it
// stay in the history: they undo on the store the World has now
TEST_F(TerrainWorldImportJobTest, StepsUndoAfterTheWorldRestarts) {
    const MapId height{MapKind::Height, 0};
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    live->store().options().largeEditTexels = 16;
    const auto before = importFolderFiles(folder);
    const int m = live->lattice().heightOrigin();
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(world);

    // a stroke past the edge, which makes tile (1, 0)
    {
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, terrain);
        OverlayMapStore overlay(store);
        ASSERT_TRUE(overlay.write(height, TexelRect{m + 64 + 10, m + 10, 4, 4}, std::vector<float>(16, 0.75f)).ok);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, false);
        overlay.discard();
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(live->store().tiles().present(TileCoord(1, 0))) << "the stroke made no tile";
    // an edit past the size kept as a delta, on tile (0, 0)
    {
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, terrain);
        const TexelRect rect{m + 20, m + 20, 8, 8};
        std::shared_ptr<TerrainLargeEdit> edit = store.beginLarge(height, rect);
        ASSERT_NE(edit, nullptr);
        ASSERT_TRUE(store.write(height, rect, std::vector<float>(64, 0.5f)).ok);
        OverlayMapStore overlay(store);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, true);
        step->addLargeEdit(edit);
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto after = importFolderFiles(folder);
    ASSERT_NE(after, before);

    for (int round = 0; round < 2; round++) {
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        ASSERT_NE(live = runtime(), nullptr);
        ASSERT_TRUE(history()->undo());
        ASSERT_TRUE(history()->undo());
        EXPECT_FALSE(live->store().tiles().present(TileCoord(1, 0))) << "the tile the stroke made is still there";
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
        EXPECT_EQ(importFolderFiles(folder), before) << "round " << round;

        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        ASSERT_NE(live = runtime(), nullptr);
        ASSERT_TRUE(history()->redo());
        ASSERT_TRUE(history()->redo());
        EXPECT_TRUE(live->store().tiles().present(TileCoord(1, 0)));
        ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
        EXPECT_EQ(importFolderFiles(folder), after) << "round " << round;
    }
}

// With its component off a World has no store: a step on it stays in the history until there is one
TEST_F(TerrainWorldImportJobTest, StepsWaitWhileTheWorldIsOff) {
    const MapId height{MapKind::Height, 0};
    TerrainWorldRuntime* live = runtime();
    ASSERT_NE(live, nullptr);
    live->store().options().largeEditTexels = 16;
    const auto before = importFolderFiles(folder);
    const int m = live->lattice().heightOrigin();
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(world);
    {
        // past the size kept as a delta: the step holds no delta that would refuse it
        EditorTerrainStore store(project.get(), scene->id, scene->scene, world, terrain);
        const TexelRect rect{m + 20, m + 20, 8, 8};
        std::shared_ptr<TerrainLargeEdit> edit = store.beginLarge(height, rect);
        ASSERT_NE(edit, nullptr);
        ASSERT_TRUE(store.write(height, rect, std::vector<float>(64, 0.5f)).ok);
        OverlayMapStore overlay(store);
        auto* step = new TerrainMapDeltaCmd(project.get(), scene->id, world, world, overlay, true);
        step->addLargeEdit(edit);
        ASSERT_TRUE(history()->addCommandNoMerge(step));
    }
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    const auto after = importFolderFiles(folder);
    ASSERT_NE(after, before);

    const auto turn = [&](bool on) {
        scene->scene->getComponent<TerrainWorldComponent>(world).enabled = on;
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        scene->scene->getSystem<TerrainWorldSystem>()->ensureRuntime(world);
        EXPECT_EQ(terrain.world != nullptr, on);
    };
    turn(false);
    EXPECT_FALSE(history()->undo()) << "the step left the history without being undone";
    turn(true);
    ASSERT_TRUE(history()->undo());
    ASSERT_NE(live = runtime(), nullptr);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder), before);

    turn(false);
    EXPECT_FALSE(history()->redo());
    turn(true);
    ASSERT_TRUE(history()->redo());
    ASSERT_NE(live = runtime(), nullptr);
    ASSERT_TRUE(TerrainWorldFiles::flushWorld(*live));
    EXPECT_EQ(importFolderFiles(folder), after);
}

TEST_F(TerrainWorldImportJobTest, AStepThatOnlyMadeATileWaitsWhileTheWorldIsOff) {
    ASSERT_NO_FATAL_FAILURE(strokeThatOnlyMakesATile());
    TerrainWorldRuntime* live = runtime();
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(world);
    const auto turn = [&](bool on) {
        scene->scene->getComponent<TerrainWorldComponent>(world).enabled = on;
        scene->scene->getSystem<TerrainWorldSystem>()->restart(world);
        scene->scene->getSystem<TerrainWorldSystem>()->ensureRuntime(world);
        EXPECT_EQ(terrain.world != nullptr, on);
    };
    turn(false);
    EXPECT_FALSE(history()->undo()) << "the step left the history and its tile is still there";
    turn(true);
    ASSERT_TRUE(history()->undo());
    ASSERT_NE(live = runtime(), nullptr);
    EXPECT_FALSE(live->store().tiles().present(TileCoord(1, 0)));
}

TEST_F(TerrainWorldImportJobTest, AFailedCreateLeavesNothingAndTheSameOneWorksAfterIt) {
    const fs::path assets = project->getAssetsPath(), made = assets / "Worlds" / "Failing.terrainworld";
    const std::map<std::string, std::string> before = importFolderFiles(assets);
    const size_t steps = history()->position();
    std::string error;
    {
        CreateThatFails failing(made);
        EXPECT_EQ(createTerrainWorld(project.get(), scene->id, NULL_ENTITY, failingCreateSettings(), error), NULL_ENTITY);
        ASSERT_TRUE(failing.refused) << "the create did not reach the step after its folder";
    }
    EXPECT_NE(error.find("could not be added"), std::string::npos) << error;
    EXPECT_EQ(error.find("before you try again"), std::string::npos) << "nothing is left to do by hand: " << error;
    EXPECT_FALSE(fs::exists(made));
    EXPECT_FALSE(fs::exists(made.parent_path())) << "the folder above it was the create's too";
    EXPECT_EQ(importFolderFiles(assets), before);
    EXPECT_EQ(history()->position(), steps);
    EXPECT_FALSE(history()->canRedo()) << "a redo would bring back a world without its files";

    const Entity entity = createTerrainWorld(project.get(), scene->id, NULL_ENTITY, failingCreateSettings(), error);
    ASSERT_NE(entity, NULL_ENTITY) << error;
    EXPECT_NE(terrainWorldRuntimeOf(scene->scene, entity, error), nullptr) << error;
}

TEST_F(TerrainWorldImportJobTest, AFailedCreateLeavesWhatItDidNotMake) {
    const fs::path assets = project->getAssetsPath(), made = assets / "Worlds" / "Failing.terrainworld";
    using Files = std::map<std::string, std::string>;
    const auto write = [](const fs::path& path, const char* text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    };
    std::string error;
    // a folder that was there: not touched at all
    write(made / "notes.txt", "mine");
    EXPECT_EQ(createTerrainWorld(project.get(), scene->id, NULL_ENTITY, failingCreateSettings(), error), NULL_ENTITY);
    EXPECT_NE(error.find("already at " + made.string()), std::string::npos) << error;
    EXPECT_EQ(importFolderFiles(made), (Files{{"notes.txt", "mine"}}));
    fs::remove_all(made);

    // another program's file that came while it ran: the create's own files go, that one and its folder stay
    {
        CreateThatFails failing(made, [&]() { write(made / "tiles" / "notes.txt", "theirs"); });
        EXPECT_EQ(createTerrainWorld(project.get(), scene->id, NULL_ENTITY, failingCreateSettings(), error), NULL_ENTITY);
        ASSERT_TRUE(failing.refused);
    }
    EXPECT_NE(error.find(made.string() + " holds files this did not make"), std::string::npos) << error;
    EXPECT_NE(error.find("delete it before you try again"), std::string::npos) << error;
    EXPECT_EQ(importFolderFiles(made), (Files{{"tiles/notes.txt", "theirs"}}));
    fs::remove_all(made);

    // one of its files that cannot be removed (a folder is in its place): the error names what to delete
    const fs::path tile = made / "tiles" / "0_0.jtile";
    {
        CreateThatFails failing(made, [&]() {
            fs::remove(tile);
            write(tile / "stuck.txt", "stuck");
        });
        EXPECT_EQ(createTerrainWorld(project.get(), scene->id, NULL_ENTITY, failingCreateSettings(), error), NULL_ENTITY);
        ASSERT_TRUE(failing.refused);
    }
    EXPECT_NE(error.find(made.string() + " could not be removed"), std::string::npos) << error;
    EXPECT_EQ(importFolderFiles(made), (Files{{"tiles/0_0.jtile/stuck.txt", "stuck"}}));
    EXPECT_TRUE(fs::exists(made.parent_path())) << "the folder above it was there before";

    // done as the error says, the same create works
    fs::remove_all(made);
    EXPECT_NE(createTerrainWorld(project.get(), scene->id, NULL_ENTITY, failingCreateSettings(), error), NULL_ENTITY) << error;
}

}  // namespace TerrainWorldImportJobTest_cpp
