// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T4 R25, AC37: navigation on Terrain Worlds. A surface collects a World's tiles, one lattice each,
// from the tiles' own samples (demanded from the streamer, which loads them on its jobs, while the
// collection waits), cuts each tile's holes (T3 R23) and welds the seams; a World of more than 64
// tiles needs a Volume or Follow; Follow Terrain World Focus rebakes round the focus through
// updateTiles while agents keep walking, with only the navmesh tiles within its Radius where one navmesh
// cannot hold whole World tiles.

#if JASPERENGINE_TERRAIN_WORLD

#include "NavTestUtil.h"
#include "../terrain/TerrainTestJobs.h"
#include "../terrain/TerrainWorldTestSupport.h"

#include "component/MeshComponent.h"
#include "component/NavMeshSurfaceComponent.h"
#include "component/TerrainComponent.h"
#include "component/TerrainWorldComponent.h"
#include "component/Transform.h"
#include "io/AssetIOService.h"
#include "jobs/JobSystem.h"
#include "navigation/NavBakeCollector.h"
#include "navigation/NavHash.h"
#include "navigation/NavTerrainWorld.h"
#include "object/navigation/NavMeshAgent.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrain/TerrainHoles.h"
#include "terrain/world/TerrainWorldData.h"

#include "TempDir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace terrain_world_nav_test {

using namespace jasperengine;

// (a named namespace, tests included: a unity build merges the test sources)

    namespace tw = jasperengine::terraincore;

    // 64 m tiles of 64 quads at 1 m
    constexpr int QUADS = 64;
    constexpr float SPACING = 1.0f;
    constexpr float SIZE = QUADS * SPACING;
    constexpr float MAX_HEIGHT = 20.0f;

    void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    // tiles [0, side) a side, cooked as an export writes them, with the fixture's heights; edit
    // changes a tile before it is written
    void writeWorld(const std::filesystem::path& folder, int side, const std::function<void(tw::WorldTile&)>& edit, int quads, float spacing) {
        tw::WorldManifest manifest;
        manifest.guid = "25252525252525252525252525252525";
        manifest.lattice = terrainworldtest::smallLattice(quads, spacing);
        manifest.maps.maxHeight = MAX_HEIGHT;
        tw::WorldOverview overview;
        tw::initOverview(overview, manifest.lattice, tw::TileCoord(0, 0), tw::TileCoord(side - 1, side - 1), 0);
        for (int z = 0; z < side; z++) {
            for (int x = 0; x < side; x++) {
                std::shared_ptr<tw::WorldTile> tile = terrainworldtest::fixtureTile(manifest.lattice, tw::TileCoord(x, z));
                if (edit) edit(*tile);
                const float colours[] = {0.5f, 0.5f, 0.5f, 1.0f};
                tw::buildOverviewColour(*tile, manifest.lattice, colours, 0);
                std::vector<uint8_t> bytes;
                ASSERT_TRUE(tw::encodeTile(*tile, terrainworldtest::zstdCodec(), tw::TileEncodeOptions{}, bytes));
                writeBytes(folder / ("tiles/" + std::to_string(x) + "_" + std::to_string(z) + ".jtile"), bytes);
                tw::setOverviewPatch(overview, *tile);
                const tw::TileMinMax whole = tw::tileNodeMinMax(*tile, manifest.lattice, manifest.lattice.tileLevel(), 0, 0);
                manifest.tiles.push_back(tw::WorldTileInfo{tw::TileCoord(x, z), whole.min, whole.max});
            }
        }
        std::vector<uint8_t> bytes;
        ASSERT_TRUE(tw::encodeOverview(overview, manifest.lattice, terrainworldtest::zstdCodec(), 3, bytes, nullptr));
        writeBytes(folder / "overview.jtile", bytes);
        tw::encodeWorldBin(manifest, bytes);
        writeBytes(folder / "world.bin", bytes);
    }

    class TerrainWorldNav : public navtest::NavSceneTest {
    protected:
        test::TempDir files;
        Entity world = NULL_ENTITY;
        double now = 0.0;
        // without workers: a bake ends in the frame that began it, as it does with them, whatever slices
        // a slow machine would cut it into
        bool wholeBakes = false;

        void addWorld(int side, const std::function<void(tw::WorldTile&)>& edit = nullptr, int quads = QUADS, float spacing = SPACING) {
            // Use the nav system's Heavy lane so each step can wait for its tile jobs.
            nav->setBakeInBackground(true);
            writeWorld(files.path() / "World.terrainworld", side, edit, quads, spacing);
            world = scene->createEntity();
            scene->addComponent<Transform>(world, {});
            scene->addComponent<MeshComponent>(world, {});
            scene->addComponent<TerrainComponent>(world, {});
            TerrainWorldComponent component;
            component.worldData.path = (files.path() / "World.terrainworld").generic_string();
            component.useCameraFocus = false;
            scene->addComponent<TerrainWorldComponent>(world, component);
        }

        TerrainWorldRuntime* runtime() {
            std::string error;
            TerrainWorldRuntime* made = scene->getSystem<TerrainWorldSystem>()->ensureRuntime(world, &error);
            EXPECT_NE(made, nullptr) << error;
            return made;
        }

        void pumpWorld() {
            if (jobs::system().isSingleThreaded()) {
                // a frame of a build without threads: jobs run from the pump, bakes in update's slices
                jobs::system().pump(1000.0);
                nav->update(navtest::DT);
                if (wholeBakes) nav->processBakes(1e6);
            } else {
                terrainworldtest::drainTerrainJobs();
                if (nav->isAnyBaking()) testsupport::SingleBackgroundSlot().drain(jobs::GateClass::Heavy);
            }
            now += navtest::DT;
            scene->getSystem<TerrainWorldSystem>()->pump(now);
        }

        template<typename F>
        bool pumpUntil(F&& condition) {
            for (int tick = 0; tick < 30 * 60; tick++) {
                pumpWorld();
                if (condition()) return true;
            }
            return false;
        }

        // the World's ground at a world point (the World sits at the origin)
        Vector3 ground(float x, float z) {
            return Vector3(x, runtime()->query(x, z, true).height, z);
        }

        bool walkable(const Vector3& point, float reach = 1.0f) {
            nav::NavHit hit;
            return nav->samplePosition(point, reach, hit) && hit.position.distance(point) <= reach;
        }

        Entity surfaceEntity() {
            const Entity surface = navtest::transformEntity(*scene, Vector3(), NULL_ENTITY, "Surface");
            navtest::addSurface(*scene, surface, 0.5f, 32);
            return surface;
        }

        // a block on the ground, too low to stand under and its top out of reach: there is no navmesh
        // at its middle once its tile is rebuilt
        Vector3 block(float x, float z) {
            const Vector3 at = ground(x, z);
            navtest::box(*scene, at, Vector3(6.0f, 3.0f, 6.0f));
            navtest::resolveTransforms(*scene);
            return at;
        }

        // drops the World tiles nothing wants now
        void evictTiles() {
            tw::TileStreamer& tiles = runtime()->tiles();
            const uint64_t cap = tiles.budgets().cpuCapBytes;
            tiles.budgets().cpuCapBytes = 1;
            tiles.update(now += 10.0);
            tiles.budgets().cpuCapBytes = cap;
        }

        // a Follow step still waits for the World tile it walks into when something else updates the
        // tiles round a block that went up at `kept`, on a tile the step does not rebuild
        void updateWhileAStepWaits(Entity surface, const Vector3& from, const Vector3& to, tw::TileCoord coming, const Vector3& kept, const Vector3& fresh) {
            // the streamer takes a tile in 0.2 tiles before the focus reaches it
            TerrainWorldComponent& streamed = scene->getComponent<TerrainWorldComponent>(world);
            streamed.lodDistance = 0.1f;
            const Entity focus = streamed.focus = navtest::transformEntity(*scene, from);
            NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
            component.followTerrainWorldFocus = true;
            component.followRadius = 20.0f;
            navtest::resolveTransforms(*scene);
            ASSERT_TRUE(pumpUntil([&] { return runtime()->isReady(); }));
            const nav::NavWorldContext* context = nullptr;
            ASSERT_TRUE(pumpUntil([&] {
                step();
                context = nav->getTerrainWorldContext(surface);
                return context && context->followed && !nav->isBaking(surface);
            }));
            ASSERT_TRUE(walkable(ground(kept.x, kept.z)));
            ASSERT_FALSE(walkable(ground(fresh.x, fresh.z)));
            const Vector3 at = block(kept.x, kept.z);
            evictTiles();
            ASSERT_EQ(runtime()->resident(coming), nullptr);

            scene->getComponent<Transform>(focus).position = to;
            navtest::resolveTransforms(*scene);
            scene->getSystem<TerrainWorldSystem>()->pump(now += navtest::DT);
            step();
            ASSERT_EQ(context->steps, 1);
            ASSERT_TRUE(context->hasTarget) << "the step waits";
            std::string error;
            ASSERT_TRUE(nav->updateTiles(surface, AABB(at - Vector3(3.0f, 6.0f, 3.0f), at + Vector3(3.0f, 6.0f, 3.0f)), error)) << error;
            ASSERT_TRUE(pumpUntil([&] {
                step();
                return !nav->isBaking(surface);
            }));
            ASSERT_TRUE(nav->getLastBakeResult(surface)->ok) << nav->getLastBakeResult(surface)->error;
            EXPECT_TRUE(walkable(ground(fresh.x, fresh.z))) << "the step's own tiles";
            EXPECT_FALSE(walkable(at)) << "the other update's tiles";
            EXPECT_EQ(context->steps, 1);
        }

        void followRebakes();
        void followWalks();

        // the lattice of a tile, by its centre
        const nav::NavTerrainInput* latticeOf(const nav::NavBakeInput& input, int x, int z) {
            for (const nav::NavTerrainInput& lattice : input.terrains) {
                if (lattice.centerX == ((float)x + 0.5f) * SIZE && lattice.centerZ == ((float)z + 0.5f) * SIZE) return &lattice;
            }
            return nullptr;
        }
    };

    // as the default web build runs: no worker, no reader thread
    class TerrainWorldNavOneThread : public TerrainWorldNav {
    protected:
        void SetUp() override {
            jobs::Config config;
            config.workers = 0;
            restart(config, 0);
            TerrainWorldNav::SetUp();
        }
        void TearDown() override {
            TerrainWorldNav::TearDown();
            restart(jobs::Config{}, -1);
        }

    private:
        static void restart(const jobs::Config& config, int readers) {
            AssetIOService::instance().stop();
            jobs::shutdown();
            jobs::initialize(config);
            AssetIOService::instance().start(readers);
        }
    };

}

namespace terrain_world_nav_test {

using namespace terrain_world_nav_test;

TEST_F(TerrainWorldNav, CollectsTiles) {
    // a 2 x 2 world; tile (1, 1) has a 10 m square of holes at world x, z in [84, 94)
    addWorld(2, [](tw::WorldTile& tile) {
        if (tile.coord.x != 1 || tile.coord.z != 1) return;
        tile.holes.allocate(QUADS, 1, 8, tw::SOLID_VALUE);
        for (int y = 20; y < 30; y++) {
            for (int x = 20; x < 30; x++) tile.holes.texel(x, y)[0] = tw::HOLE_VALUE;
        }
    });
    const Entity surface = surfaceEntity();
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));
    navtest::resolveTransforms(*scene);

    // no tile is in memory (no focus): the collection demands all four and waits, reading nothing itself
    std::string error;
    nav::NavCollectStats stats;
    nav::NavWorldContext context;
    EXPECT_FALSE(nav::NavBakeCollector::collect(scene.get(), surface, error, &stats, {}, nullptr, &context));
    EXPECT_EQ(stats.pendingTiles, 4) << error;
    EXPECT_EQ(worldRuntime->resident(tw::TileCoord(0, 0)), nullptr);
    std::shared_ptr<nav::NavBakeInput> input;
    // with the editor probe's sources recorded (S75): each tile's lattice is the World's
    nav::NavCollectOptions options;
    options.recordSources = true;
    ASSERT_TRUE(pumpUntil([&] {
        input = nav::NavBakeCollector::collect(scene.get(), surface, error, &stats, options, nullptr, &context);
        return input != nullptr || stats.pendingTiles == 0;
    })) << error;
    ASSERT_TRUE(input) << error;
    EXPECT_TRUE(context.held.empty());
    ASSERT_EQ(input->terrains.size(), 4u);
    EXPECT_EQ(stats.terrains, 4);
    EXPECT_EQ(input->terrainSources, std::vector<Entity>(4, world));

    // one lattice a tile at its sample spacing, its heights the world query's
    for (const nav::NavTerrainInput& lattice : input->terrains) {
        EXPECT_EQ(lattice.samples, QUADS + 1);
        EXPECT_FLOAT_EQ(lattice.spacing, SPACING);
        EXPECT_TRUE(lattice.tileData);
        for (int j = 0; j < lattice.samples; j += 7) {
            for (int i = 0; i < lattice.samples; i += 5) {
                const Vector3 local = lattice.localAt(i, j);
                EXPECT_NEAR(local.y, worldRuntime->query(local.x, local.z, true).height, 1e-4f) << local.x << ", " << local.z;
            }
        }
    }
    // the triangles cover the tiles
    EXPECT_FLOAT_EQ(input->bmin[0], 0.0f);
    EXPECT_FLOAT_EQ(input->bmin[2], 0.0f);
    EXPECT_FLOAT_EQ(input->bmax[0], 2.0f * SIZE);
    EXPECT_FLOAT_EQ(input->bmax[2], 2.0f * SIZE);

    // the seams weld: a tile's border samples are its neighbour's, bit for bit, in nav space
    const nav::NavTerrainInput* a = latticeOf(*input, 0, 0);
    const nav::NavTerrainInput* east = latticeOf(*input, 1, 0);
    const nav::NavTerrainInput* north = latticeOf(*input, 0, 1);
    const nav::NavTerrainInput* holed = latticeOf(*input, 1, 1);
    ASSERT_TRUE(a && east && north && holed);
    for (int k = 0; k <= QUADS; k++) {
        const Vector3 p = a->toNav * a->localAt(QUADS, k), q = east->toNav * east->localAt(0, k);
        EXPECT_TRUE(p.x == q.x && p.y == q.y && p.z == q.z) << "east seam, sample " << k;
        const Vector3 r = a->toNav * a->localAt(k, QUADS), t = north->toNav * north->localAt(k, 0);
        EXPECT_TRUE(r.x == t.x && r.y == t.y && r.z == t.z) << "north seam, sample " << k;
    }

    // T3 R23 per tile: the holed tile leaves its hole's cells out, the others have none
    EXPECT_TRUE(holed->isHoleCell(25, 25));
    EXPECT_FALSE(holed->isHoleCell(5, 5));
    EXPECT_TRUE(a->holeCells.empty());

    // baked: walkable on both sides of a seam and across it, never in the hole
    std::string bakeError;
    ASSERT_TRUE(nav->bake(surface, NavBakeMode::FULL, bakeError)) << bakeError;
    ASSERT_TRUE(pumpUntil([&] {
        nav->processBakes(0.0);
        return !nav->isBaking(surface);
    }));
    ASSERT_NE(nav->getLastBakeResult(surface), nullptr);
    ASSERT_TRUE(nav->getLastBakeResult(surface)->ok) << nav->getLastBakeResult(surface)->error;
    EXPECT_TRUE(walkable(ground(30.0f, 30.0f)));
    EXPECT_TRUE(walkable(ground(100.0f, 30.0f)));
    EXPECT_TRUE(walkable(ground(100.0f, 100.0f)));
    EXPECT_FALSE(walkable(ground(89.0f, 89.0f)));
    EXPECT_EQ(nav->calculatePath(ground(30.0f, 30.0f), ground(100.0f, 30.0f)).status, nav::PathStatus::Complete);
    EXPECT_EQ(nav->calculatePath(ground(30.0f, 30.0f), ground(30.0f, 100.0f)).status, nav::PathStatus::Complete);
}

TEST_F(TerrainWorldNav, RefusesUnboundedSurface) {
    // 81 tiles: a surface collecting All is refused before anything is collected or loaded
    addWorld(9);
    const Entity surface = surfaceEntity();
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));
    navtest::resolveTransforms(*scene);
    const std::string refusal = "Surface too large: 81 Terrain World tiles without a Volume (64 at most); set Collect Objects to Volume or turn on "
                                "Follow Terrain World Focus";
    std::string error;
    nav::NavCollectStats stats;
    nav::NavBakeError code = nav::NavBakeError::None;
    EXPECT_FALSE(nav::NavBakeCollector::collect(scene.get(), surface, error, &stats, {}, &code));
    EXPECT_EQ(error, refusal);
    // the bake report's too_large code and hint (S75 R16) go with the refusal
    EXPECT_EQ(code, nav::NavBakeError::TooLarge);
    EXPECT_EQ(stats.pendingTiles, 0);
    EXPECT_EQ(stats.terrains, 0);
    error.clear();
    EXPECT_FALSE(nav->bake(surface, NavBakeMode::FULL, error));
    EXPECT_EQ(error, refusal);
    EXPECT_FALSE(nav->isBaking(surface));

    // a Volume bounds it: the tiles it meets (x, z in [34, 94]: tiles 0 and 1 a side)
    NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
    component.collectObjects = NavCollectObjects::VOLUME;
    component.volumeCenter = Vector3(64.0f, 10.0f, 64.0f);
    component.volumeSize = Vector3(60.0f, 40.0f, 60.0f);
    nav::NavWorldContext context;
    std::shared_ptr<nav::NavBakeInput> input;
    ASSERT_TRUE(pumpUntil([&] {
        input = nav::NavBakeCollector::collect(scene.get(), surface, error, &stats, {}, nullptr, &context);
        return input != nullptr || stats.pendingTiles == 0;
    })) << error;
    ASSERT_TRUE(input) << error;
    EXPECT_EQ(input->terrains.size(), 4u);

    // so does Follow: the tiles within its radius of the focus (tile (1, 1) holds (100, 100))
    component.collectObjects = NavCollectObjects::ALL;
    component.followTerrainWorldFocus = true;
    component.followRadius = 20.0f;
    worldRuntime->addFocus(100.0f, 100.0f);
    nav::NavWorldContext followContext;
    ASSERT_TRUE(pumpUntil([&] {
        input = nav::NavBakeCollector::collect(scene.get(), surface, error, &stats, {}, nullptr, &followContext);
        return input != nullptr || stats.pendingTiles == 0;
    })) << error;
    ASSERT_TRUE(input) << error;
    ASSERT_EQ(input->terrains.size(), 1u);
    EXPECT_EQ(followContext.region, std::set<uint32_t>{tw::TileCoord(1, 1).key()});
}

void TerrainWorldNav::followRebakes() {
    // a 2 x 2 world followed within 20 m of a focus GameObject: tile (0, 0) at first
    addWorld(2);
    const Entity focus = navtest::transformEntity(*scene, Vector3(16.0f, 0.0f, 16.0f));
    scene->getComponent<TerrainWorldComponent>(world).focus = focus;
    const Entity surface = surfaceEntity();
    NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
    component.followTerrainWorldFocus = true;
    component.followRadius = 20.0f;
    navtest::resolveTransforms(*scene);
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));

    // the fixed tick's first Follow step bakes round the focus
    const nav::NavWorldContext* context = nullptr;
    ASSERT_TRUE(pumpUntil([&] {
        step();
        context = nav->getTerrainWorldContext(surface);
        return context && context->followed && !nav->isBaking(surface) && nav->getNavMesh(surface);
    }));
    ASSERT_TRUE(nav->getLastBakeResult(surface) && nav->getLastBakeResult(surface)->ok);
    EXPECT_EQ(context->region, std::set<uint32_t>{tw::TileCoord(0, 0).key()});
    EXPECT_EQ(context->steps, 0);
    EXPECT_TRUE(walkable(ground(30.0f, 30.0f)));
    EXPECT_FALSE(walkable(ground(90.0f, 30.0f)));

    // an agent with a path across tile (0, 0)
    const Entity walker = navtest::agent(*scene, ground(8.0f, 30.0f));
    step();
    NavMeshAgent handle(scene.get(), walker);
    ASSERT_TRUE(handle.setDestination(ground(60.0f, 30.0f)));
    for (int i = 0; i < 10; i++) {
        pumpWorld();
        step();
    }
    ASSERT_TRUE(handle.isOnNavMesh());

    // the focus moves past S/4 (16 m): tile (1, 0) comes within the radius, and updateTiles runs
    // over its box while the agent keeps walking on the navmesh it has
    scene->getComponent<Transform>(focus).position = Vector3(60.0f, 0.0f, 16.0f);
    int ticks = 0;
    bool stepped = false;
    Vector3 previous = position(walker);
    while (ticks < 1200) {
        pumpWorld();
        step();
        ticks++;
        if (context->steps == 1) stepped = true;
        if (!stepped) continue;
        EXPECT_TRUE(handle.isOnNavMesh()) << "tick " << ticks;
        EXPECT_FALSE(handle.getPathStatus() == nav::PathStatus::Invalid) << "tick " << ticks;
        EXPECT_GT(position(walker).distance(previous), 0.0f) << "tick " << ticks;
        previous = position(walker);
        if (!nav->isBaking(surface)) break;
    }
    ASSERT_TRUE(stepped);
    ASSERT_FALSE(nav->isBaking(surface));
    ASSERT_TRUE(nav->getLastBakeResult(surface) && nav->getLastBakeResult(surface)->ok) << nav->getLastBakeResult(surface)->error;
    EXPECT_EQ(context->steps, 1);
    EXPECT_FLOAT_EQ(context->lastBounds.getMinimum().x, SIZE);
    EXPECT_FLOAT_EQ(context->lastBounds.getMaximum().x, 2.0f * SIZE);
    EXPECT_FLOAT_EQ(context->lastBounds.getMinimum().z, 0.0f);
    EXPECT_FLOAT_EQ(context->lastBounds.getMaximum().z, SIZE);
    EXPECT_EQ(context->region, (std::set<uint32_t>{tw::TileCoord(0, 0).key(), tw::TileCoord(1, 0).key()}));
    EXPECT_TRUE(walkable(ground(90.0f, 30.0f)));
    EXPECT_EQ(nav->calculatePath(ground(30.0f, 30.0f), ground(100.0f, 30.0f)).status, nav::PathStatus::Complete);
    EXPECT_TRUE(handle.setDestination(ground(100.0f, 30.0f)));
    for (int i = 0; i < 10; i++) step();
    EXPECT_TRUE(handle.isOnNavMesh());
    EXPECT_NE(handle.getPathStatus(), nav::PathStatus::Invalid);

    // the focus leaves tile (0, 0) by more than radius + S/2 (52 m): its navmesh tiles go
    scene->getComponent<Transform>(focus).position = Vector3(120.0f, 0.0f, 16.0f);
    ASSERT_TRUE(pumpUntil([&] {
        step();
        return context->steps == 2 && !nav->isBaking(surface);
    }));
    ASSERT_TRUE(nav->getLastBakeResult(surface) && nav->getLastBakeResult(surface)->ok);
    EXPECT_FLOAT_EQ(context->lastBounds.getMinimum().x, 0.0f);
    EXPECT_FLOAT_EQ(context->lastBounds.getMaximum().x, SIZE);
    EXPECT_EQ(context->region, std::set<uint32_t>{tw::TileCoord(1, 0).key()});
    EXPECT_FALSE(walkable(ground(30.0f, 30.0f)));
    EXPECT_TRUE(walkable(ground(90.0f, 30.0f)));
}

TEST_F(TerrainWorldNav, FollowRebakes) {
    followRebakes();
}

// The checkbox alone is enough there too: no script sets it
TEST_F(TerrainWorldNavOneThread, FollowRebakes) {
    ASSERT_TRUE(jobs::system().isSingleThreaded());
    followRebakes();
}

// ---- Radius: what one navmesh holds decides what a Follow surface bakes

TEST(TerrainWorldNavPlan, SettingsDecideAndEveryPlatformAgrees) {
    const auto pool = [](const nav::NavFollowPlan& plan, int cells) {
        return nav::checkPolyRefBits(plan.reserveTiles, nav::NavBuildConfig::maxPolysOf(cells)).empty();
    };
    // a web player bakes smaller tiles of the same voxels: the same choice, and its pool fits as well
    for (const float radius : {0.0f, 20.0f, 60.0f, 128.0f, 187.0f, 250.0f, 400.0f}) {
        for (const float worldTile : {64.0f, 256.0f, 512.0f, 1024.0f}) {
            for (const float cell : {0.1f, 0.5f / 3.0f, 0.3f, 0.5f, 1.0f}) {
                for (const int cells : {32, 48, 64, 128, 256}) {
                    SCOPED_TRACE(testing::Message() << radius << " m, World tiles " << worldTile << " m, voxels " << cell << " m, tiles " << cells);
                    const nav::NavFollowPlan desktop = nav::planFollow(radius, worldTile, cell, cells, cells);
                    const nav::NavFollowPlan web = nav::planFollow(radius, worldTile, cell, cells, nav::WEB_MAX_TILE_CELLS);
                    EXPECT_EQ(desktop.nearOnly, web.nearOnly);
                    EXPECT_EQ(desktop.reach, web.reach);
                    EXPECT_EQ(desktop.step, web.step);
                    EXPECT_EQ(desktop.error, web.error);
                    if (!desktop.error.empty()) continue;
                    EXPECT_TRUE(pool(desktop, cells));
                    EXPECT_TRUE(pool(web, nav::WEB_MAX_TILE_CELLS));
                    if (desktop.nearOnly) {
                        EXPECT_GE(desktop.reach, radius + desktop.step) << "all of the Radius is baked when a step starts";
                    }
                }
            }
        }
    }
    // whole World tiles where they fit, as ever
    const nav::NavFollowPlan whole = nav::planFollow(20.0f, 64.0f, 0.5f, 32, 32);
    EXPECT_FALSE(whole.nearOnly);
    EXPECT_EQ(whole.reserveTiles, 13 * 13);
    // an untouched surface on an untouched World
    const nav::NavFollowPlan defaults = nav::planFollow(128.0f, 512.0f, 0.5f / 3.0f, 64, 64);
    EXPECT_TRUE(defaults.nearOnly);
    EXPECT_EQ(defaults.error, "");

    // neither fits: the values it names are the first that do
    const nav::NavFollowPlan large = nav::planFollow(400.0f, 512.0f, 0.5f / 3.0f, 64, 64);
    EXPECT_EQ(large.error, "Surface too large: a Radius of 400 m has too many voxels of 0.167 m for one navmesh; set Radius to 187 m or less, or "
                           "Voxel Size to 0.36 m or more");
    EXPECT_EQ(nav::planFollow(187.0f, 512.0f, 0.5f / 3.0f, 64, 64).error, "");
    EXPECT_NE(nav::planFollow(188.0f, 512.0f, 0.5f / 3.0f, 64, 64).error, "");
    EXPECT_EQ(nav::planFollow(400.0f, 512.0f, 0.36f, 64, 64).error, "");
    EXPECT_NE(nav::planFollow(400.0f, 512.0f, 0.35f, 64, 64).error, "");
}

// A surface whose whole World tiles fit one navmesh bakes what it did before Radius could cut them:
// the inputs of its tiles, hashed when that came in
TEST_F(TerrainWorldNav, WholeTilesBakeAsBefore) {
    addWorld(3);
    const Entity surface = surfaceEntity();
    NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
    navtest::resolveTransforms(*scene);
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));
    const auto inputs = [&]() {
        std::string error;
        nav::NavCollectStats stats;
        nav::NavWorldContext context;
        std::shared_ptr<nav::NavBakeInput> input;
        EXPECT_TRUE(pumpUntil([&] {
            input = nav::NavBakeCollector::collect(scene.get(), surface, error, &stats, {}, nullptr, &context);
            return input != nullptr || stats.pendingTiles == 0;
        }));
        EXPECT_TRUE(input) << error;
        nav::NavHasher hasher;
        if (!input) return hasher.value();
        for (const int value : {input->minTileX, input->minTileY, input->maxTileX, input->maxTileY, input->reserveTiles}) hasher.i32(value);
        for (const uint64_t hash : input->tileHashes) hasher.u64(hash);
        return hasher.value();
    };
    EXPECT_EQ(inputs(), 0x1c26b23fe6658096ull) << "every tile";
    component.collectObjects = NavCollectObjects::VOLUME;
    component.volumeCenter = Vector3(64.0f, 10.0f, 64.0f);
    component.volumeSize = Vector3(60.0f, 40.0f, 60.0f);
    EXPECT_EQ(inputs(), 0x282720492973a42eull) << "the tiles of a Volume";
    component.collectObjects = NavCollectObjects::ALL;
    component.followTerrainWorldFocus = true;
    component.followRadius = 20.0f;
    worldRuntime->addFocus(120.0f, 40.0f);
    EXPECT_EQ(inputs(), 0x46630b12f808eaffull) << "the tiles within a Radius";
}

// A script's updateTiles rebuilds its box and leaves the region to the next step, which bakes the World
// tile that came within the Radius meanwhile
TEST_F(TerrainWorldNav, AScriptsUpdateKeepsTheFollowRegion) {
    addWorld(2);
    const Entity focus = navtest::transformEntity(*scene, Vector3(38.0f, 0.0f, 16.0f));
    scene->getComponent<TerrainWorldComponent>(world).focus = focus;
    const Entity surface = surfaceEntity();
    NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
    component.followTerrainWorldFocus = true;
    component.followRadius = 20.0f;
    navtest::resolveTransforms(*scene);
    ASSERT_TRUE(pumpUntil([&] { return runtime()->isReady(); }));
    const nav::NavWorldContext* context = nullptr;
    const auto settle = [&]() {
        for (int i = 0; i < 5; i++) {
            pumpWorld();
            step();
        }
        return pumpUntil([&] {
            step();
            context = nav->getTerrainWorldContext(surface);
            return context && context->followed && !nav->isBaking(surface);
        });
    };
    ASSERT_TRUE(settle());
    ASSERT_EQ(context->region, std::set<uint32_t>{tw::TileCoord(0, 0).key()});

    // 12 m on, less than a step: tile (1, 0) is within the Radius now
    scene->getComponent<Transform>(focus).position = Vector3(50.0f, 0.0f, 16.0f);
    ASSERT_TRUE(settle());
    std::string error;
    ASSERT_TRUE(nav->updateTiles(surface, AABB(48.0f, -1.0f, 14.0f, 52.0f, 40.0f, 18.0f), error)) << error;
    ASSERT_TRUE(settle());
    EXPECT_EQ(context->region, std::set<uint32_t>{tw::TileCoord(0, 0).key()});
    scene->getComponent<Transform>(focus).position = Vector3(70.0f, 0.0f, 16.0f);
    ASSERT_TRUE(settle());
    EXPECT_TRUE(walkable(ground(90.0f, 16.0f)));

    // nor do updates every tick hold its steps back
    const int steps = context->steps;
    for (int i = 0; i < 60 && context->steps == steps; i++) {
        if (i == 10) scene->getComponent<Transform>(focus).position = Vector3(120.0f, 0.0f, 16.0f);
        // the second waits for the first's bake
        for (int k = 0; k < 2; k++) {
            ASSERT_TRUE(nav->updateTiles(surface, AABB(88.0f, -1.0f, 14.0f, 92.0f, 40.0f, 18.0f), error)) << error;
        }
        pumpWorld();
        step();
    }
    EXPECT_EQ(context->steps, steps + 1);
    ASSERT_TRUE(settle());
    EXPECT_EQ(context->region, std::set<uint32_t>{tw::TileCoord(1, 0).key()});
}

TEST_F(TerrainWorldNav, AnUpdateWhileAStepWaitsKeepsTheStep) {
    addWorld(2);
    updateWhileAStepWaits(surfaceEntity(), Vector3(38.0f, 0.0f, 16.0f), Vector3(70.0f, 0.0f, 16.0f), tw::TileCoord(1, 0), Vector3(20.0f, 0.0f, 40.0f),
                          Vector3(100.0f, 0.0f, 40.0f));
}

// the same where the step keeps the navmesh tiles that stay within the Radius
TEST_F(TerrainWorldNav, AnUpdateWhileAStepWithinRadiusWaitsKeepsBoth) {
    addWorld(2, nullptr, QUADS, 4.0f);
    const Entity surface = navtest::transformEntity(*scene, Vector3(), NULL_ENTITY, "Surface");
    navtest::addSurface(*scene, surface, 0.2f, 64);
    updateWhileAStepWaits(surface, Vector3(200.0f, 0.0f, 210.0f), Vector3(226.0f, 0.0f, 210.0f), tw::TileCoord(1, 0), Vector3(214.0f, 0.0f, 210.0f),
                          Vector3(245.0f, 0.0f, 210.0f));
}

TEST_F(TerrainWorldNav, UpdatesWhileTilesLoadAllLand) {
    addWorld(2);
    const Entity surface = surfaceEntity();
    navtest::resolveTransforms(*scene);
    ASSERT_TRUE(pumpUntil([&] { return runtime()->isReady(); }));
    std::string error;
    const auto land = [&]() {
        ASSERT_TRUE(pumpUntil([&] {
            step();
            return !nav->isBaking(surface);
        }));
        ASSERT_TRUE(nav->getLastBakeResult(surface) && nav->getLastBakeResult(surface)->ok);
    };
    const auto update = [&](const Vector3& at) {
        ASSERT_TRUE(nav->updateTiles(surface, AABB(at - Vector3(3.0f, 6.0f, 3.0f), at + Vector3(3.0f, 6.0f, 3.0f)), error)) << error;
        ASSERT_TRUE(nav->isBaking(surface));
    };
    ASSERT_TRUE(nav->bake(surface, NavBakeMode::FULL, error)) << error;
    land();
    ASSERT_FALSE(testing::Test::HasFatalFailure());

    // two updates
    const Vector3 first = block(20.0f, 20.0f), second = block(100.0f, 100.0f);
    evictTiles();
    ASSERT_EQ(runtime()->resident(tw::TileCoord(0, 0)), nullptr);
    update(first);
    update(second);
    land();
    EXPECT_FALSE(walkable(first));
    EXPECT_FALSE(walkable(second));
    EXPECT_LE(nav->getLastBakeResult(surface)->tilesBuilt, 8) << "only the tiles round the two";

    // a bake, which finds every change, then an update
    const Vector3 third = block(20.0f, 100.0f), fourth = block(100.0f, 20.0f);
    evictTiles();
    ASSERT_EQ(runtime()->resident(tw::TileCoord(0, 0)), nullptr);
    ASSERT_TRUE(nav->bake(surface, NavBakeMode::DIRTY, error)) << error;
    update(fourth);
    land();
    EXPECT_FALSE(walkable(third));
    EXPECT_FALSE(walkable(fourth));
}

// World tiles of 256 m are too large for one navmesh at 0.2 m voxels: only the navmesh tiles within
// the Radius are baked, and they come and go under a walk over World tile borders
void TerrainWorldNav::followWalks() {
    constexpr float RADIUS = 20.0f;
    addWorld(2, nullptr, QUADS, 4.0f);
    const Entity focus = navtest::transformEntity(*scene, Vector3(200.0f, 0.0f, 210.0f));
    scene->getComponent<TerrainWorldComponent>(world).focus = focus;
    const Entity surface = navtest::transformEntity(*scene, Vector3(), NULL_ENTITY, "Surface");
    navtest::addSurface(*scene, surface, 0.2f, 64);
    NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
    component.followTerrainWorldFocus = true;
    component.followRadius = RADIUS;
    navtest::resolveTransforms(*scene);
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));
    const nav::NavFollowPlan plan = nav::NavBakeCollector::followPlanOf(scene.get(), component, worldRuntime->lattice().tileSize());
    ASSERT_TRUE(plan.nearOnly);

    const nav::NavWorldContext* context = nullptr;
    ASSERT_TRUE(pumpUntil([&] {
        step();
        context = nav->getTerrainWorldContext(surface);
        return context && context->followed && !nav->isBaking(surface) && nav->getNavMesh(surface);
    }));
    ASSERT_TRUE(nav->getLastBakeResult(surface) && nav->getLastBakeResult(surface)->ok);
    const int side = (int)std::ceil(2.0f * plan.reach / (0.2f * 64.0f)) + 1;
    EXPECT_LE(nav->getLastBakeResult(surface)->tilesBuilt, side * side);
    const uint64_t generation = nav->getNavMesh(surface)->getGeneration();

    Vector3 at = Vector3(200.0f, 0.0f, 210.0f);
    const auto tick = [&](const Vector3& position) {
        at = position;
        scene->getComponent<Transform>(focus).position = position;
        pumpWorld();
        step();
    };
    // everywhere within the Radius, under the focus and just ahead of it
    const auto expectNoGap = [&](const char* when) {
        for (int k = 0; k < 8; k++) {
            const float angle = (float)k * 0.785398f, reach = k % 2 ? RADIUS - 1.0f : RADIUS * 0.5f;
            const Vector3 point = ground(at.x + std::cos(angle) * reach, at.z + std::sin(angle) * reach);
            EXPECT_TRUE(walkable(point)) << when << ": no navmesh at " << point.x << ", " << point.z << " round " << at.x << ", " << at.z;
        }
    };
    const auto settle = [&]() {
        return pumpUntil([&] {
            step();
            return !nav->isBaking(surface);
        });
    };

    // an agent walking the same way, while the tiles under it stay
    const Entity walker = navtest::agent(*scene, ground(206.0f, 215.0f));
    step();
    NavMeshAgent handle(scene.get(), walker);
    ASSERT_TRUE(handle.setDestination(ground(224.0f, 226.0f)));
    for (int i = 0; i < 10; i++) tick(at);
    ASSERT_TRUE(handle.isOnNavMesh());

    // 0.2 m a tick over the border at x = 256, then the one at z = 256
    int seen = 0, rebuilt = 0;
    Vector3 previous = position(walker);
    for (int i = 0; i < 600 && !testing::Test::HasFailure(); i++) {
        const Vector3 direction = i < 350 ? Vector3(0.18f, 0.0f, 0.08f) : Vector3(0.06f, 0.0f, 0.19f);
        tick(at + direction);
        expectNoGap("walking");
        if (i < 140) {
            EXPECT_TRUE(handle.isOnNavMesh()) << "tick " << i;
            EXPECT_NE(handle.getPathStatus(), nav::PathStatus::Invalid) << "tick " << i;
            EXPECT_GT(position(walker).distance(previous), 0.0f) << "tick " << i;
            previous = position(walker);
        }
        if (context->steps == seen || nav->isBaking(surface)) continue;
        ASSERT_EQ(context->steps, seen + 1);
        seen++;
        // the row and the column that came in, never the whole square again
        ASSERT_TRUE(nav->getLastBakeResult(surface)->ok) << nav->getLastBakeResult(surface)->error;
        EXPECT_LE(nav->getLastBakeResult(surface)->tilesBuilt, 2 * side) << "step " << seen;
        rebuilt += nav->getLastBakeResult(surface)->tilesBuilt;
    }
    ASSERT_GT(at.x, 256.0f + RADIUS);
    ASSERT_GT(at.z, 256.0f + RADIUS);
    EXPECT_GE(seen, 6);
    EXPECT_GT(rebuilt, 0);
    EXPECT_FALSE(walkable(ground(200.0f, 210.0f))) << "what was left behind is gone";
    ASSERT_TRUE(settle());
    EXPECT_EQ(nav->getNavMesh(surface)->getGeneration(), generation) << "one navmesh all along: agents kept their crowd";
    // the tiles of different steps are one ground, over the World's borders too
    EXPECT_EQ(nav->calculatePath(ground(at.x - 14.0f, at.z - 14.0f), ground(at.x + 14.0f, at.z + 14.0f)).status, nav::PathStatus::Complete);

    // back and forth less than a step: nothing is baked again
    const int steps = context->steps;
    const Vector3 home(context->focusX, 0.0f, context->focusZ);
    for (int i = 0; i < 40; i++) tick(home + Vector3(i % 20 < 10 ? 9.0f : -9.0f, 0.0f, 0.0f));
    EXPECT_EQ(context->steps, steps);

    // a script's own update moves nothing and leaves no gap
    tick(home + Vector3(9.0f, 0.0f, 0.0f));
    std::string error;
    const nav::NavTileWindow window = context->window;
    ASSERT_TRUE(nav->updateTiles(surface, AABB(at.x - 1.0f, -1.0f, at.z - 1.0f, at.x + 1.0f, 40.0f, at.z + 1.0f), error)) << error;
    ASSERT_TRUE(settle());
    EXPECT_LE(nav->getLastBakeResult(surface)->tilesBuilt, 4);
    EXPECT_EQ(context->window.minX, window.minX);
    EXPECT_EQ(context->window.maxX, window.maxX);
    expectNoGap("after a script's update");
    // and a step that was cancelled is made up for by the next one
    scene->getComponent<Transform>(focus).position = home + Vector3(0.0f, 0.0f, 14.0f);
    navtest::resolveTransforms(*scene);
    scene->getSystem<TerrainWorldSystem>()->pump(now += navtest::DT);
    for (int i = 0; i < 600 && context->steps == steps; i++) {
        step();
        if (context->steps > steps) nav->cancelBake(surface);
        else pumpWorld();
    }
    ASSERT_EQ(context->steps, steps + 1);
    ASSERT_TRUE(settle());
    EXPECT_TRUE(nav->getLastBakeResult(surface)->cancelled);
    tick(home + Vector3(0.0f, 0.0f, 28.0f));
    ASSERT_TRUE(settle());
    EXPECT_EQ(context->steps, steps + 2);
    expectNoGap("after a cancelled step");
}

TEST_F(TerrainWorldNav, FollowWalksOnTheTilesWithinRadius) {
    followWalks();
}

TEST_F(TerrainWorldNavOneThread, FollowWalksOnTheTilesWithinRadius) {
    wholeBakes = true;
    followWalks();
}

// Every setting as a new Terrain World (2 x 2 tiles of 512 m) and a new surface have it
TEST_F(TerrainWorldNav, FollowBakesWithDefaults) {
    addWorld(2, nullptr, 512);
    const Entity focus = navtest::transformEntity(*scene, Vector3(512.0f, 0.0f, 512.0f));
    scene->getComponent<TerrainWorldComponent>(world).focus = focus;
    const Entity surface = navtest::transformEntity(*scene, Vector3(), NULL_ENTITY, "Surface");
    scene->addComponent<NavMeshSurfaceComponent>(surface, NavMeshSurfaceComponent());
    scene->getComponent<NavMeshSurfaceComponent>(surface).followTerrainWorldFocus = true;
    navtest::resolveTransforms(*scene);
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));
    const nav::NavWorldContext* context = nullptr;
    ASSERT_TRUE(pumpUntil([&] {
        step();
        context = nav->getTerrainWorldContext(surface);
        return nav->getLastBakeResult(surface) && !nav->isBaking(surface);
    }));
    ASSERT_TRUE(nav->getLastBakeResult(surface)->ok) << nav->getLastBakeResult(surface)->error;
    EXPECT_EQ(context->region.size(), 4u) << "the four tiles that meet there";
    const float radius = scene->getComponent<NavMeshSurfaceComponent>(surface).followRadius;
    for (const Vector3& side : {Vector3(1, 0, 0), Vector3(-1, 0, 0), Vector3(0, 0, 1), Vector3(0, 0, -1)}) {
        const Vector3 point = Vector3(512.0f, 0.0f, 512.0f) + side * (radius - 1.0f);
        EXPECT_TRUE(walkable(ground(point.x, point.z))) << point.x << ", " << point.z;
    }
}

// A Radius no navmesh holds is refused before a tile loads, with the values that would do
TEST_F(TerrainWorldNav, FollowRefusesARadiusTooLarge) {
    addWorld(2);
    const Entity surface = surfaceEntity();
    NavMeshSurfaceComponent& component = scene->getComponent<NavMeshSurfaceComponent>(surface);
    component.followTerrainWorldFocus = true;
    component.followRadius = 5000.0f;
    navtest::resolveTransforms(*scene);
    TerrainWorldRuntime* worldRuntime = runtime();
    ASSERT_TRUE(worldRuntime);
    ASSERT_TRUE(pumpUntil([&] { return worldRuntime->isReady(); }));
    worldRuntime->addFocus(60.0f, 60.0f);
    std::string error;
    nav::NavBakeError code = nav::NavBakeError::None;
    EXPECT_FALSE(nav->bake(surface, NavBakeMode::FULL, error, &code));
    EXPECT_EQ(code, nav::NavBakeError::TooLarge);
    EXPECT_NE(error.find("a Radius of 5000 m has too many voxels"), std::string::npos) << error;
    EXPECT_NE(error.find("set Radius to "), std::string::npos) << error;
    EXPECT_EQ(worldRuntime->resident(tw::TileCoord(0, 0)), nullptr);
}

}  // namespace terrain_world_nav_test

#endif // JASPERENGINE_TERRAIN_WORLD
