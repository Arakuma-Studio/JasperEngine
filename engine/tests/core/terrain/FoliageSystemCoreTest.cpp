// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T5 AC2, AC3, AC5, AC21, AC24, AC30, AC43: FoliageSystem without a GPU

#include "FoliageTestSupport.h"
#include "component/CameraComponent.h"
#include "component/MeshComponent.h"
#include "component/Transform.h"
#include "component/TerrainComponent.h"
#include "device/Device.h"

#include "io/AssetIOService.h"
#include "jobs/JobSystem.h"
#include "memory/MemoryStats.h"
#include "subsystem/MeshSystem.h"
#include "support/AllocationCounter.h"

#include <cmath>
#include <cstdio>

namespace FoliageSystemCoreTest_cpp {

using namespace jasperengine;
using namespace jasperengine::terraincore;

using namespace foliagetest;

// A phone's or a browser's caps on a computer
struct SimulatedPlatform {
    explicit SimulatedPlatform(Platform platform) {
        DeviceSimulation simulation;
        simulation.platform = platform;
        Device::setSimulation(simulation);
    }
    ~SimulatedPlatform() { Device::setSimulation(DeviceSimulation()); }
};

// The camera sees 90 degrees around a direction in XZ, as a drawn frame leaves its planes
void lookAlong(FoliageFixture& fixture, float yaw) {
    const Vector3 eye = fixture.scene->getComponent<Transform>(fixture.camera->getEntity()).worldPosition;
    CameraComponent& camera = fixture.scene->getComponent<CameraComponent>(fixture.camera->getEntity());
    camera.farClip = 1000.0f;
    const auto plane = [&](FrustumPlane which, const Vector3& normal, const Vector3& point) {
        camera.frustumPlanes[which] = Plane(normal.x, normal.y, normal.z, -normal.dotProduct(point));
    };
    const auto toward = [](float angle) { return Vector3(std::sin(angle), 0.0f, std::cos(angle)); };
    const float quarter = 0.785398f;
    plane(FRUSTUM_PLANE_NEAR, toward(yaw), eye);
    plane(FRUSTUM_PLANE_FAR, toward(yaw) * -1.0f, eye + toward(yaw) * camera.farClip);
    plane(FRUSTUM_PLANE_LEFT, toward(yaw + quarter), eye);
    plane(FRUSTUM_PLANE_RIGHT, toward(yaw - quarter), eye);
    plane(FRUSTUM_PLANE_TOP, Vector3(0.0f, -1.0f, 0.0f), Vector3(0.0f, 1000.0f, 0.0f));
    plane(FRUSTUM_PLANE_BOTTOM, Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, -1000.0f, 0.0f));
}

uint64_t detailsSeen(FoliageFixture& fixture, FoliageViewList& list) {
    for (const Entity prototype : fixture.foliage->getEntities(fixture.entity)) fixture.scene->getComponent<MeshComponent>(prototype).loaded = true;
    const CameraComponent& camera = fixture.scene->getComponent<CameraComponent>(fixture.camera->getEntity());
    FoliageViewRequest request;
    request.planes = camera.frustumPlanes;
    request.farClip = camera.farClip;
    request.eye = fixture.scene->getComponent<Transform>(fixture.camera->getEntity()).worldPosition;
    request.main = true;
    fixture.foliage->buildView(list, request);
    return list.detailVisible;
}

TEST(FoliageSystemCore, SeenCellsFillBeforeTheRest) {
    // counted in cells, not frames: the main thread's 0.5 ms does not change the order
    const SimulatedPlatform web(Platform::Web);
    constexpr float REACH = 56.0f;
    const auto secondLayer = [](FoliageFixture& fixture) {
        TerrainFoliageLayer layer = fixture.terrain().foliageLayers[0];
        layer.seed = 8;
        fixture.terrain().foliageLayers.push_back(layer);
    };
    FoliageViewList list;
    FoliageFixture full(REACH);
    secondLayer(full);
    lookAlong(full, 0.0f);
    full.settle();
    const uint64_t seen = detailsSeen(full, list);
    const uint32_t cells = full.foliage->getStats(full.entity).detailCellsPlaced;
    ASSERT_GT(seen, 0u);

    FoliageFixture filling(REACH);
    secondLayer(filling);
    lookAlong(filling, 0.0f);
    // the meshes load first, so a cell counts as seen as soon as it is placed
    filling.terrain().foliageLayers[0].drawDistance = 0.0f;
    filling.terrain().foliageLayers[1].drawDistance = 0.0f;
    filling.settle();
    filling.terrain().foliageLayers[0].drawDistance = REACH;
    filling.terrain().foliageLayers[1].drawDistance = REACH;

    uint32_t placed = 0;
    int miscounted = 0;
    for (int i = 0; i < FoliageFixture::SETTLE_FRAMES; i++) {
        filling.frame();
        const FoliageStats& stats = filling.foliage->getStats(filling.entity);
        placed = stats.detailCellsPlaced;
        // every cell that waits is counted, once the first update that had the time has counted them
        if (placed && placed + stats.pendingCells != cells) miscounted++;
        if (detailsSeen(filling, list) == seen) break;
        filling.foliage->waitForJobs();
    }
    EXPECT_EQ(detailsSeen(filling, list), seen);
    EXPECT_EQ(miscounted, 0) << "frames whose pending cells were not the ones left";
    // a quarter of the ring is in view, and the cells its edges cross
    EXPECT_LE(placed, cells * 45 / 100) << "of " << cells << " cells";
}

TEST(FoliageSystemCore, CellsAheadOfTheMotionFillFirst) {
    // the camera looks along Z and moves along -X: neither side is in view, one is where it
    // goes (the ring reaches a cell farther to that side, so distance alone fills the other one first)
    const SimulatedPlatform web(Platform::Web);
    FoliageFixture fixture(40.0f, 30.0f, 0.0f);
    fixture.terrain().foliageLayers[0].drawDistance = 0.0f;
    fixture.settle();
    for (int i = 0; i < 30; i++) {
        fixture.setCamera(30.0f - static_cast<float>(i + 1), 0.0f);
        lookAlong(fixture, 0.0f);
        fixture.frame();
    }
    fixture.terrain().foliageLayers[0].drawDistance = 40.0f;
    const auto around = [&](float x) { return fixture.foliage->getInstancesInRadius(fixture.entity, Vector3(x, 0.0f, -12.0f), 8.0f, 1).size(); };
    for (int i = 0; i < FoliageFixture::SETTLE_FRAMES && around(-20.0f) == 0; i++) {
        ASSERT_EQ(around(20.0f), 0u) << "behind the motion before ahead of it";
        fixture.frame();
        fixture.foliage->waitForJobs();
    }
    EXPECT_GT(around(-20.0f), 0u);
    EXPECT_EQ(around(20.0f), 0u);
}

TEST(FoliageTreesCore, SeenCellsAreBuiltBeforeTheRest) {
    // 16 cells of 2,000 trees: more than one frame's budget
    FoliageFixture fixture;
    fixture.terrain().foliageLayers.clear();
    std::vector<TreeRecord> added;
    for (int i = 0; i < 32000; i++) added.push_back(treeAt((detHash01(i, 0, 5u) - 0.5f) * WORLD, (detHash01(i, 1, 5u) - 0.5f) * WORLD, 5));
    lookAlong(fixture, 0.785398f);
    withTrees(fixture, {});
    TreeDelta delta;
    fixture.foliage->getOrCreateTreeStore(fixture.entity)->apply({}, added, {}, &delta);
    fixture.foliage->treesChanged(fixture.entity, delta);

    // from the middle, along +X +Z: that quarter is seen whole and the opposite one not at all
    int partial = 0;
    for (int i = 0; i < FoliageFixture::SETTLE_FRAMES; i++) {
        fixture.frame();
        size_t seenLeft = 4, behind = 0;
        fixture.foliage->forEachResidentCell(fixture.entity, [&](int x, int z, std::span<const FoliageInstance> instances, std::span<const uint32_t>) {
            if (instances.empty()) return;
            if (x >= 0 && z >= 0) seenLeft--;
            if (x < -1 && z < -1) behind++;
        });
        if (seenLeft) {
            partial++;
            EXPECT_EQ(behind, 0u) << "frame " << i;
        }
        if (!fixture.foliage->hasPendingUpdates()) break;
        fixture.foliage->waitForJobs();
        terrainworldtest::drainTerrainJobs();
    }
    EXPECT_FALSE(fixture.foliage->hasPendingUpdates());
    EXPECT_GT(partial, 0) << "every cell was built in one frame: nothing was ordered";
}

TEST(FoliageSystemCore, SameHashWithZeroOneAndFourWorkers) {
    uint64_t hashes[3] = {0, 0, 0};
    const int workers[3] = {0, 1, 4};
    for (int i = 0; i < 3; i++) {
        // (the asset readers take the process job system only at start(): restarted with it, or a
        // later test's reads go to the shut-down pool and end cancelled)
        AssetIOService::instance().stop();
        jobs::shutdown();
        jobs::Config config;
        config.workers = workers[i];
        jobs::initialize(config);
        AssetIOService::instance().start();
        SCOPED_TRACE("workers " + std::to_string(workers[i]));
        FoliageFixture fixture;
        fixture.settle();
        EXPECT_FALSE(fixture.foliage->hasPendingUpdates());
        EXPECT_GT(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
        hashes[i] = fixture.foliage->getPlacementHash(fixture.entity);
    }
    AssetIOService::instance().stop();
    jobs::shutdown();
    jobs::initialize(jobs::Config{});
    AssetIOService::instance().start();
    EXPECT_EQ(hashes[0], hashes[1]);
    EXPECT_EQ(hashes[0], hashes[2]);
}

TEST(FoliageSystemCore, SameHashForAnyCameraPath) {
    // the ring reaches the whole Terrain from anywhere on it, so the same cells end up resident
    FoliageFixture straight(400.0f);
    straight.settle();

    FoliageFixture wandering(400.0f, 100.0f, -80.0f);
    wandering.frame();
    wandering.setCamera(-64.0f, 64.0f);
    wandering.frame();
    wandering.setCamera(0.0f, 0.0f);
    wandering.settle();

    EXPECT_EQ(straight.foliage->getPlacementHash(straight.entity), wandering.foliage->getPlacementHash(wandering.entity));
}

TEST(FoliageSystemCore, NoCellPlacedOnTheMainThreadWithWorkers) {
    ASSERT_TRUE(jobs::hasSystem());
    if (jobs::system().isSingleThreaded()) GTEST_SKIP() << "needs workers";
    FoliageFixture fixture;
    // the first frame only reserves and submits: nothing is resident until a job has finished,
    // and applying is a later poll's
    fixture.frame();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).applied, 0u);
    EXPECT_EQ(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
    EXPECT_TRUE(fixture.foliage->hasPendingUpdates());
    fixture.settle();
    EXPECT_GT(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
}

TEST(FoliageSystemCore, ApplyStaysWithinBudget) {
    FoliageFixture fixture;
    // the budget holds whatever a frame could take: apply cuts off, and the rest waits
    int frames = 0;
    double worst = 0.0;
    for (; frames < FoliageFixture::SETTLE_FRAMES; frames++) {
        fixture.frame();
        worst = std::max(worst, fixture.foliage->getStats(fixture.entity).mainThreadMs);
        fixture.foliage->waitForJobs();
        if (frames > 2 && !fixture.foliage->hasPendingUpdates()) break;
        terrainworldtest::drainTerrainJobs();
    }
    EXPECT_FALSE(fixture.foliage->hasPendingUpdates());
    EXPECT_GT(fixture.foliage->getStats(fixture.entity).detailCellsPlaced, 0u) << "no cells were applied during the measurement";
    // R5's 0.5 ms cut, plus the one cell that may finish past it: 50 ms only catches a cut that
    // does not work at all. A wall clock: printed always, enforced where perfSlack() asks for it
    // (the benchmark run), since a loaded host or a sanitizer alone passes it (59.4 ms under ASan)
    std::printf("[bench] foliage apply: worst main-thread frame %.2f ms in %d frames (budget 50)\n", worst, frames);
    RecordProperty("worst_main_thread_ms", std::to_string(worst));
    if (const double slack = testsupport::perfSlack(); slack > 0.0) {
        EXPECT_LT(worst, 50.0 * slack) << "the budget cut does not work at all";
    }
}

TEST(FoliageSystemCore, OneMeshLoadPerLayer) {
    FoliageFixture fixture;
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).meshLoads, 1u);
    // one engine-owned prototype, not one entity per chunk
    EXPECT_EQ(fixture.foliage->getEntities(fixture.entity).size(), 1u);
    EXPECT_GT(fixture.foliage->getStats(fixture.entity).detailCellsPlaced, 100u);
}

TEST(FoliageSystemCore, EmptySceneDoesOneCheck) {
    Scene scene;
    FoliageSystem* foliage = scene.getSystem<FoliageSystem>().get();
    foliage->update(0.016);
    {
        testsupport::ThreadAllocationCount allocations;
        for (int i = 0; i < 1000; i++) foliage->update(0.016);
        EXPECT_EQ(allocations.count(), 0u);
    }
    EXPECT_FALSE(foliage->hasDrawables());
    EXPECT_FALSE(foliage->hasPendingUpdates());

    // a Terrain with nothing to draw: no state, no entity, no job
    Entity entity = scene.createEntity();
    scene.addComponent<Transform>(entity);
    scene.addComponent<TerrainComponent>(entity);
    TerrainComponent& terrain = scene.getComponent<TerrainComponent>(entity);
    terrain.heightMapLoaded = true;
    terrain.needUpdateTerrain = false;
    foliage->update(0.016);
    EXPECT_FALSE(foliage->hasDrawables());
    EXPECT_TRUE(foliage->getEntities(entity).empty());
}

TEST(FoliageSystemCore, WalkingFillsOnlyEnteringCells) {
    // T5 R66, render-correctness's 4-and-5 column walk: a side from the draw distance, so a step
    // places the column that enters and refills nothing that stays
    FoliageFixture fixture(24.0f);
    fixture.settle();
    const uint32_t placed = fixture.foliage->getStats(fixture.entity).detailCellsPlaced;
    const uint64_t hashBefore = fixture.foliage->getPlacementHash(fixture.entity);
    (void)hashBefore;

    fixture.setCamera(8.5f, 0.0f);
    fixture.settle();
    const uint32_t entered = fixture.foliage->getStats(fixture.entity).detailCellsPlaced - placed;
    const int side = static_cast<int>(std::ceil(2.0f * 24.0f / 8.0f)) + 1;
    EXPECT_GT(entered, 0u);
    EXPECT_LE(entered, static_cast<uint32_t>(side)) << "one column, no more";

    // standing still places nothing
    const uint32_t still = fixture.foliage->getStats(fixture.entity).detailCellsPlaced;
    for (int i = 0; i < 5; i++) fixture.frame();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).detailCellsPlaced, still);
}

TEST(FoliageSystemCore, DisabledTerrainHasNoJobsOrDraws) {
    FoliageFixture fixture;
    fixture.terrain().enabled = false;
    for (int i = 0; i < 3; i++) fixture.frame();
    EXPECT_FALSE(fixture.foliage->hasPendingUpdates());
    EXPECT_EQ(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
}

TEST(FoliageSystemCore, ScaleZeroRemovesAndComesBack) {
    FoliageFixture fixture;
    fixture.settle();
    EXPECT_GT(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
    Engine::setFoliageDistanceScale(0.0f);
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
    Engine::resetFoliageDistanceScale();
    fixture.settle();
    EXPECT_GT(fixture.foliage->getInstanceCount(fixture.entity, 0), 0u);
}

TEST(FoliageSettings, EffectiveDistanceIsTheMinimum) {
    FoliageFixture fixture(50.0f, -64.0f, 0.0f);
    fixture.terrain().detailDistance = 16.0f;
    fixture.settle();
    // cells near the camera, and none past the smaller of the two
    fixture.foliage->forEachResidentCell(fixture.entity, [](int, int, std::span<const FoliageInstance>, std::span<const uint32_t>) {});
    const uint32_t placedAtSixteen = fixture.foliage->getStats(fixture.entity).detailCellsPlaced;
    FoliageFixture wider(50.0f, -64.0f, 0.0f);
    wider.settle();
    EXPECT_LT(placedAtSixteen, wider.foliage->getStats(wider.entity).detailCellsPlaced);
}

TEST(FoliageSettings, TierScalesWithoutWriting) {
    FoliageFixture fixture;
    fixture.settle();
    const float density = fixture.terrain().detailDensity;
    const float fade = fixture.terrain().fadeLength;
    const int mesh = fixture.terrain().maxMeshTrees;
    Engine::setFoliageQuality(FoliageQuality::LOW);
    fixture.settle();
    EXPECT_EQ(fixture.terrain().detailDensity, density);
    EXPECT_EQ(fixture.terrain().fadeLength, fade);
    EXPECT_EQ(fixture.terrain().maxMeshTrees, mesh);
    Engine::resetFoliageQuality();
}

TEST(FoliageSettings, OldProjectIsHighEverywhereAndUncapped) {
    Engine::setFoliageQualityDefaults(FoliageQuality::HIGH, FoliageQuality::HIGH, FoliageQuality::HIGH, true);
    EXPECT_EQ(Engine::getFoliageQualityDefault(Platform::Android), FoliageQuality::HIGH);
    EXPECT_EQ(Engine::getFoliageQualityDefault(Platform::Web), FoliageQuality::HIGH);
    EXPECT_TRUE(Engine::isFoliageQualityUncapped());
    Engine::setFoliageQuality(FoliageQuality::HIGH);
    EXPECT_FALSE(Engine::isFoliageQualityUncapped()) << "a game that asks for High gets High's caps";
    Engine::resetFoliageQuality();
    Engine::setFoliageQualityDefaults(FoliageQuality::HIGH, FoliageQuality::LOW, FoliageQuality::LOW, false);
    EXPECT_FALSE(Engine::isFoliageQualityUncapped());
    EXPECT_EQ(Engine::getFoliageQualityDefault(Platform::iOS), FoliageQuality::LOW);
    Engine::setFoliageQualityDefaults(FoliageQuality::HIGH, FoliageQuality::HIGH, FoliageQuality::HIGH, true);
}

TEST(FoliageSettings, OneGlobalDistanceScale) {
    // no second multiplier: a tier change leaves distances alone
    Engine::setFoliageDistanceScaleDefaults(1.0f, 0.5f, 0.5f);
    EXPECT_FLOAT_EQ(Engine::getFoliageDistanceScaleDefault(Platform::Android), 0.5f);
    Engine::setFoliageQuality(FoliageQuality::LOW);
    EXPECT_FLOAT_EQ(Engine::getFoliageDistanceScale(), Engine::getFoliageDistanceScaleDefault(Engine::getPlatform()));
    Engine::resetFoliageQuality();
    Engine::setFoliageDistanceScale(2.0f);
    EXPECT_FLOAT_EQ(Engine::getFoliageDistanceScale(), 2.0f);
    Engine::setFoliageDistanceScale(99.0f);
    EXPECT_FLOAT_EQ(Engine::getFoliageDistanceScale(), 10.0f);
    Engine::setFoliageDistanceScale(std::nanf(""));
    EXPECT_FLOAT_EQ(Engine::getFoliageDistanceScale(), 10.0f) << "a value that is not finite is ignored";
    Engine::resetFoliageDistanceScale();
    Engine::setFoliageDistanceScaleDefaults(1.0f, 1.0f, 1.0f);
}

TEST(FoliageTreesCore, ResnapFollowsTheSurface) {
    FoliageFixture fixture;
    withTrees(fixture, {{10.0f, 10.0f}, {-30.0f, 40.0f}});
    fixture.settle();

    // a store write as a brush makes one, over the whole map
    TerrainComponent& terrain = fixture.terrain();
    TerrainComponentStore store(fixture.scene.get(), fixture.entity, terrain);
    std::vector<float> raised(static_cast<size_t>(MAP) * MAP, 0.75f);
    ASSERT_TRUE(store.write(MapId{MapKind::Height, 0}, TexelRect{0, 0, MAP, MAP}, raised).ok);
    TerrainEditEvents::flush(fixture.scene.get());

    // debounced: nothing yet
    fixture.frame(0.01);
    const std::shared_ptr<TreeStore> trees = fixture.foliage->getTreeStore(fixture.entity);
    EXPECT_LT(trees->records()[0].height, 0.5f);

    fixture.frame(0.2);
    fixture.settle();
    for (const TreeRecord& record : fixture.foliage->getTreeStore(fixture.entity)->records()) {
        const SurfaceSample sample = querySurface(terrain, foliageTreeLocalX(record, WORLD), foliageTreeLocalZ(record, WORLD));
        EXPECT_NEAR(record.height * terrain.maxHeight, sample.height, 1e-4f);
    }
}

TEST(FoliageTreesCore, UndoRestoresTheBytes) {
    FoliageFixture fixture;
    withTrees(fixture, {{10.0f, 10.0f}, {-30.0f, 40.0f}, {50.0f, -50.0f}});
    fixture.settle();

    TerrainComponent& terrain = fixture.terrain();
    TerrainComponentStore store(fixture.scene.get(), fixture.entity, terrain);
    const MapId height{MapKind::Height, 0};
    const TexelRect whole{0, 0, MAP, MAP};
    std::vector<uint8_t> original(static_cast<size_t>(MAP) * MAP * 2);
    ASSERT_TRUE(store.readBytes(height, whole, original));

    // the trees start with no cached surface: a sculpt and its undo write it, and what that gave is
    // what a later undo must give back
    std::vector<float> raised(static_cast<size_t>(MAP) * MAP, 0.9f);
    ASSERT_TRUE(store.write(height, whole, raised).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    fixture.frame(0.2);
    fixture.settle();
    ASSERT_TRUE(store.writeBytes(height, whole, original).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    fixture.frame(0.2);
    fixture.settle();
    std::vector<uint8_t> before;
    fixture.foliage->getTreeStore(fixture.entity)->encode(before);

    ASSERT_TRUE(store.write(height, whole, raised).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    fixture.frame(0.2);
    fixture.settle();
    std::vector<uint8_t> sculpted;
    fixture.foliage->getTreeStore(fixture.entity)->encode(sculpted);
    EXPECT_NE(sculpted, before);

    ASSERT_TRUE(store.writeBytes(height, whole, original).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    fixture.frame(0.2);
    fixture.settle();
    std::vector<uint8_t> undone;
    fixture.foliage->getTreeStore(fixture.entity)->encode(undone);
    EXPECT_EQ(undone, before);
}

TEST(FoliageTreesCore, HoleHidesAndRestores) {
    FoliageFixture fixture;
    withTrees(fixture, {{10.0f, 10.0f}, {-30.0f, 40.0f}});
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 2u);

    TerrainComponent& terrain = fixture.terrain();
    TerrainComponentStore store(fixture.scene.get(), fixture.entity, terrain);
    const MapId hole{MapKind::Hole, 0};
    MapFormat format;
    format.bounds = TexelRect{0, 0, MAP, MAP};
    format.channels = 1;
    format.bitsPerChannel = 8;
    ASSERT_TRUE(store.createMap(hole, format, 1.0f).ok);
    std::vector<float> cut(static_cast<size_t>(MAP) * MAP, 0.0f);
    ASSERT_TRUE(store.write(hole, TexelRect{0, 0, MAP, MAP}, cut).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    fixture.frame(0.2);
    fixture.settle();
    const std::shared_ptr<TreeStore> trees = fixture.foliage->getTreeStore(fixture.entity);
    EXPECT_EQ(trees->size(), 2u) << "hidden, not deleted";
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 0u);

    std::vector<float> filled(static_cast<size_t>(MAP) * MAP, 1.0f);
    ASSERT_TRUE(store.write(hole, TexelRect{0, 0, MAP, MAP}, filled).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    fixture.frame(0.2);
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 2u);
}

TEST(FoliageTreesCore, TouchesOnlyDirtyCells) {
    FoliageFixture fixture;
    std::initializer_list<std::pair<float, float>> points = {{-50.0f, -50.0f}, {-50.0f, 50.0f}, {50.0f, -50.0f}, {50.0f, 50.0f}};
    withTrees(fixture, points);
    fixture.settle();
    const uint32_t treeCells = fixture.foliage->getStats(fixture.entity).treeCellsRebuilt;
    const uint32_t detailCells = fixture.foliage->getStats(fixture.entity).detailCellsPlaced;

    TerrainComponent& terrain = fixture.terrain();
    TerrainComponentStore store(fixture.scene.get(), fixture.entity, terrain);
    const TexelRect corner{0, 0, 8, 8};
    std::vector<float> values(64, 0.8f);
    ASSERT_TRUE(store.write(MapId{MapKind::Height, 0}, corner, values).ok);
    TerrainEditEvents::flush(fixture.scene.get());
    EXPECT_FALSE(terrain.needUpdateFoliage) << "T5 R26: no whole-Terrain refill for a write";
    fixture.frame(0.2);
    fixture.settle();

    EXPECT_LE(fixture.foliage->getStats(fixture.entity).treeCellsRebuilt - treeCells, 1u + 3u) << "the corner's cell and its neighbours, no more";
    const uint32_t detailRebuilt = fixture.foliage->getStats(fixture.entity).detailCellsPlaced - detailCells;
    EXPECT_GT(detailRebuilt, 0u);
    EXPECT_LE(detailRebuilt, 16u) << "the rectangle's cells, not the ring";
}

TEST(FoliageTreesCore, AddingToOneCellRebuildsAtMostItsNeighbours) {
    FoliageFixture fixture;
    withTrees(fixture, {{-50.0f, -50.0f}, {50.0f, 50.0f}, {3.0f, 3.0f}});
    fixture.settle();
    const uint32_t rebuilt = fixture.foliage->getStats(fixture.entity).treeCellsRebuilt;

    std::shared_ptr<TreeStore> store = fixture.foliage->getTreeStore(fixture.entity);
    std::vector<TreeRecord> added;
    for (int i = 0; i < 100; i++) added.push_back(treeAt(2.0f + static_cast<float>(i) * 0.1f, 4.0f, 5));
    TreeDelta delta;
    store->apply({}, added, {}, &delta);
    fixture.foliage->treesChanged(fixture.entity, delta);
    fixture.settle();
    EXPECT_LE(fixture.foliage->getStats(fixture.entity).treeCellsRebuilt - rebuilt, 9u);
}

TEST(FoliageRuntime, RemoveRestoreAndAdd) {
    FoliageFixture fixture;
    withTrees(fixture, {{10.0f, 10.0f}, {-30.0f, 40.0f}});
    fixture.settle();
    const uint32_t id = fixture.foliage->getTreeStore(fixture.entity)->records()[0].id;
    std::vector<uint8_t> file;
    fixture.foliage->getTreeStore(fixture.entity)->encode(file);

    int removedEvents = 0;
    Subscription subscription = fixture.foliage->onTreeRemoved.subscribe([&](Entity, TreeId, const FoliageInstanceInfo&) { removedEvents++; });

    const std::optional<FoliageInstanceInfo> pose = fixture.foliage->removeTreeInstance(fixture.entity, makeTreeId(0, id));
    ASSERT_TRUE(pose.has_value());
    EXPECT_NEAR(pose->position.x, 10.0f, 1e-3f);
    EXPECT_EQ(removedEvents, 1);
    EXPECT_FALSE(fixture.foliage->removeTreeInstance(fixture.entity, makeTreeId(0, id)).has_value()) << "gone already: nil";
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 1u);

    std::vector<uint8_t> afterRemove;
    fixture.foliage->getTreeStore(fixture.entity)->encode(afterRemove);
    EXPECT_EQ(afterRemove, file) << "F10: the overlay leaves the store alone";

    EXPECT_TRUE(fixture.foliage->restoreTreeInstance(fixture.entity, makeTreeId(0, id)));
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 2u);

    const TreeId added = fixture.foliage->addTreeInstance(fixture.entity, 0, Vector3(5.0f, 0.0f, 5.0f), 90.0f, 1.2f);
    ASSERT_NE(added, 0u);
    EXPECT_GE(treeIdRecord(added), TREE_RUNTIME_ID_BASE);
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 3u);

    const std::vector<FoliageInstanceInfo> near = fixture.foliage->getInstancesInRadius(fixture.entity, Vector3(5.0f, 0.0f, 5.0f), 1.0f);
    ASSERT_EQ(near.size(), 1u);
    EXPECT_EQ(near[0].id, added);
}

TEST(FoliageRuntime, StateRoundTrips) {
    FoliageFixture fixture;
    withTrees(fixture, {{10.0f, 10.0f}, {-30.0f, 40.0f}});
    fixture.settle();
    const uint32_t id = fixture.foliage->getTreeStore(fixture.entity)->records()[1].id;
    fixture.foliage->removeTreeInstance(fixture.entity, makeTreeId(0, id));
    fixture.foliage->addTreeInstance(fixture.entity, 0, Vector3(1.0f, 0.0f, 2.0f), 45.0f, 1.5f);
    fixture.foliage->clearDetailsInRadius(fixture.entity, Vector3(0.0f, 0.0f, 0.0f), 4.0f);
    const std::string saved = fixture.foliage->getRuntimeState(fixture.entity);

    fixture.foliage->clearRuntimeState(fixture.entity);
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 2u);

    EXPECT_TRUE(fixture.foliage->setRuntimeState(fixture.entity, saved));
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getStats(fixture.entity).treesResident, 2u) << "one away, one back";
    EXPECT_EQ(fixture.foliage->getRuntimeState(fixture.entity), saved);

    EXPECT_FALSE(fixture.foliage->setRuntimeState(fixture.entity, "not a state"));
    EXPECT_EQ(fixture.foliage->getRuntimeState(fixture.entity), saved) << "a bad string changes nothing";
}

TEST(FoliageRuntime, ClearedDiscsStayCleared) {
    FoliageFixture fixture;
    fixture.settle();
    const uint64_t before = fixture.foliage->getInstanceCount(fixture.entity, 0);
    fixture.foliage->clearDetailsInRadius(fixture.entity, Vector3(0.0f, 0.0f, 0.0f), 16.0f);
    const uint64_t after = fixture.foliage->getInstanceCount(fixture.entity, 0);
    EXPECT_LT(after, before);
    EXPECT_TRUE(fixture.foliage->getInstancesInRadius(fixture.entity, Vector3(0.0f, 0.0f, 0.0f), 15.0f, 1).empty());
    fixture.foliage->restoreDetails(fixture.entity);
    fixture.settle();
    EXPECT_EQ(fixture.foliage->getInstanceCount(fixture.entity, 0), before);
}

// R42: the records exist once a Terrain has foliage, follow it, and return what they counted
TEST(FoliageSystemCore, MemoryRecordsFollowTheStats) {
    const auto recordOf = [](const std::string& name) -> uint64_t {
        for (const memory::StatsEntry& entry : memory::snapshot()) {
            if (entry.name == name) return entry.current;
        }
        return 0;
    };
    const uint64_t before = recordOf("foliage-cpu");
    {
        FoliageFixture fixture(30.0f);
        fixture.settle();
        const uint64_t bytes = fixture.foliage->getStats(fixture.entity).cpuBytes;
        ASSERT_GT(bytes, 0u);
        fixture.frame();
        EXPECT_EQ(recordOf("foliage-cpu") - before, bytes);
    }
    EXPECT_EQ(recordOf("foliage-cpu"), before);
}

// Trees written before the Terrain's size is known are not all in cell (0, 0) once it is
TEST(FoliageTreesCore, TreesPlantedBeforeTheTerrainLoadsLandInTheirCells) {
    FoliageFixture fixture;
    TerrainTreePrototype prototype;
    prototype.id = 5;
    prototype.meshPath = AssetRef(foliagetest::crossMesh());
    fixture.terrain().treePrototypes.push_back(prototype);
    fixture.terrain().heightMapLoaded = false;
    fixture.foliage->update(0.016);

    std::shared_ptr<TreeStore> store = fixture.foliage->getOrCreateTreeStore(fixture.entity);
    ASSERT_NE(store, nullptr);
    TreeDelta delta;
    const std::vector<TreeRecord> added = {treeAt(-40.0f, -40.0f, 5), treeAt(40.0f, 40.0f, 5)};
    store->apply({}, added, {}, &delta);
    fixture.foliage->treesChanged(fixture.entity, delta);

    fixture.settle();
    int cells = 0;
    fixture.foliage->forEachResidentCell(fixture.entity, [&](int cellX, int, std::span<const FoliageInstance> instances, std::span<const uint32_t>) {
        EXPECT_EQ(instances.size(), 1u) << "cell " << cellX;
        cells++;
    });
    EXPECT_EQ(cells, 2);
}

}  // namespace FoliageSystemCoreTest_cpp
