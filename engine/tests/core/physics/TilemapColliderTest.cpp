// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The generated tilemap colliders in real Box2D (docs/specs/S50-grid-tilemap.md AC7): a box slides
// over a floor of 64 chunks without catching at their borders, one-way platforms and sensors
// behave. Only the builder and Box2D: TilemapColliderSceneTest.cpp covers the PhysicsSystem side.
// S106 AC7 (R6): source Values builds the same from a Values layer's cells by their value's
// collision: the union of the solid cells, one-way cells passing from below and blocking from
// above, sensor cells raising events.

#include <gtest/gtest.h>

#include "box2d/box2d.h"
#include "tilemap/TileColliderBuilder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace TilemapColliderTest_cpp {

using namespace jasperengine;

namespace {

    constexpr float TilemapColliderM = 64.0f;       // pixels per metre, the engine's default
    constexpr float TILEMAP_COLLIDER_DT = 1.0f / 60.0f;
    constexpr int CHUNK_CELLS = 8;
    constexpr int CHUNKS = 64;
    constexpr int TILEMAP_COLLIDER_CELL = 16;

    enum TilemapColliderTestTile : int32_t { COLLIDER_TILE_FULL = 0, COLLIDER_TILE_ONE_WAY = 1, COLLIDER_TILE_SENSOR = 2 };

    TilesetData tilemapColliderMakeTileset() {
        TilesetData data;
        data.tileWidth = TILEMAP_COLLIDER_CELL;
        data.tileHeight = TILEMAP_COLLIDER_CELL;
        TilesetSource source;
        source.id = 0;
        data.sources.push_back(source);
        auto add = [&](TileCollisionKind kind) {
            TileDef& tile = data.addTile(0, (int)data.tiles.size(), 0);
            tile.collision.mode = TileCollisionMode::Full;
            tile.collision.kind = kind;
        };
        add(TileCollisionKind::Solid);
        add(TileCollisionKind::OneWay);
        add(TileCollisionKind::Sensor);
        return data;
    }

    struct TilemapColliderWorld {
        b2WorldId id;
        b2BodyId ground;

        TilemapColliderWorld() {
            b2WorldDef def = b2DefaultWorldDef();
            def.gravity = {0.0f, -10.0f};
            id = b2CreateWorld(&def);
            b2BodyDef body = b2DefaultBodyDef();
            ground = b2CreateBody(id, &body);
        }

        ~TilemapColliderWorld() {
            b2DestroyWorld(id);
        }

        void addChain(const std::vector<TilePoint>& points, bool loop) {
            std::vector<b2Vec2> vertices(points.size());
            for (size_t i = 0; i < points.size(); i++) {
                vertices[i] = {(float)points[i].x / TilemapColliderM, (float)points[i].y / TilemapColliderM};
            }
            b2ChainDef def = b2DefaultChainDef();
            def.points = vertices.data();
            def.count = (int)vertices.size();
            def.isLoop = loop;
            def.friction = 0.0f;
            b2CreateChain(ground, &def);
        }

        void addPolygon(const std::vector<TilePoint>& points, bool sensor) {
            std::vector<b2Vec2> vertices(points.size());
            for (size_t i = 0; i < points.size(); i++) {
                vertices[i] = {(float)points[i].x / TilemapColliderM, (float)points[i].y / TilemapColliderM};
            }
            b2Hull hull = b2ComputeHull(vertices.data(), (int)vertices.size());
            ASSERT_TRUE(b2ValidateHull(&hull));
            b2ShapeDef def = b2DefaultShapeDef();
            def.friction = 0.0f;
            def.isSensor = sensor;
            def.enableSensorEvents = sensor;
            const b2Polygon polygon = b2MakePolygon(&hull, 0.0f);
            b2CreatePolygonShape(ground, &def, &polygon);
        }

        void addChunk(const TileColliderChunk& chunk) {
            for (const TileColliderChain& chain : chunk.loops) addChain(chain.points, true);
            for (const TileColliderChain& chain : chunk.chains) addChain(chain.points, false);
            for (const TileColliderChain& chain : chunk.oneWay) addChain(chain.points, false);
            for (const TileColliderPolygon& polygon : chunk.polygons) addPolygon(polygon.points, false);
            for (const TileColliderPolygon& polygon : chunk.sensors) addPolygon(polygon.points, true);
        }

        b2BodyId addBox(float xPx, float yPx, float sizePx) {
            b2BodyDef def = b2DefaultBodyDef();
            def.type = b2_dynamicBody;
            def.position = {xPx / TilemapColliderM, yPx / TilemapColliderM};
            def.enableSleep = false;
            const b2BodyId body = b2CreateBody(id, &def);
            b2ShapeDef shape = b2DefaultShapeDef();
            shape.friction = 0.0f;
            shape.enableSensorEvents = true;
            const float half = sizePx * 0.5f / TilemapColliderM;
            const b2Polygon polygon = b2MakeBox(half, half);
            b2CreatePolygonShape(body, &shape, &polygon);
            return body;
        }

        void step() {
            b2World_Step(id, TILEMAP_COLLIDER_DT, 4);
        }
    };

    // a floor two cells high across CHUNKS chunks, its top at y = 32 px
    TileCells makeFloor() {
        TileCells cells(CHUNK_CELLS);
        for (int x = 0; x < CHUNK_CELLS * CHUNKS; x++) {
            cells.setTile(CellCoord{x, 0}, COLLIDER_TILE_FULL);
            cells.setTile(CellCoord{x, 1}, COLLIDER_TILE_FULL);
        }
        return cells;
    }

    // the box slides across the floor at a speed; returns the worst speed loss, as a fraction
    double worstSpeedLoss(TilemapColliderWorld& world, double speedPxPerSecond, double* fell = nullptr) {
        const float floorEndPx = (float)(CHUNK_CELLS * CHUNKS * TILEMAP_COLLIDER_CELL);
        const float sizePx = 20.0f;
        const b2BodyId box = world.addBox(20.0f, 32.0f + sizePx * 0.5f, sizePx);
        // settle on the floor before the push
        for (int i = 0; i < 30; i++) {
            world.step();
        }
        const float speed = (float)speedPxPerSecond / TilemapColliderM;
        b2Body_SetLinearVelocity(box, {speed, 0.0f});
        double worst = 0.0;
        const int maxSteps = (int)(floorEndPx / TilemapColliderM / speed / TILEMAP_COLLIDER_DT) + 120;
        for (int i = 0; i < maxSteps; i++) {
            world.step();
            const b2Vec2 velocity = b2Body_GetLinearVelocity(box);
            worst = std::max(worst, std::fabs((double)velocity.x - speed) / speed);
            const b2Vec2 position = b2Body_GetPosition(box);
            if (fell) {
                *fell = std::min(*fell, (double)position.y * TilemapColliderM);
            }
            if (position.x * TilemapColliderM > floorEndPx - 3.0f * sizePx) {
                break;
            }
        }
        return worst;
    }

}

TEST(TilemapColliderSlide, BoxKeepsItsSpeedAcrossSixtyFourChunks) {
    const TilesetData tileset = tilemapColliderMakeTileset();
    const TileCells cells = makeFloor();
    TileColliderSettings settings;
    settings.cells = &cells;
    settings.tileset = &tileset;
    const TileColliderBuilder builder(settings);
    std::vector<TileColliderChunk> chunks;
    for (int x = -1; x <= CHUNKS; x++) {
        chunks.push_back(builder.build(ChunkCoord{x, 0}));
    }

    for (double pxPerSecond : {128.0, 640.0, 2560.0}) {
        TilemapColliderWorld world;
        for (const TileColliderChunk& chunk : chunks) {
            world.addChunk(chunk);
        }
        double lowest = 1e9;
        const double loss = worstSpeedLoss(world, pxPerSecond, &lowest);
        EXPECT_LT(loss, 0.01) << "speed " << pxPerSecond;
        EXPECT_GT(lowest, 32.0) << "speed " << pxPerSecond;
        std::printf("[slide] %.0f px/s: speed loss %.5f, lowest %.3f px\n", pxPerSecond, loss, lowest);
    }
}

// The control for the test above (AC7's red control): each chunk closes its own outline at its
// border instead of sharing three points with its neighbour, so the walls of the neighbouring
// loops meet under the surface and a slow box catches on their corners. Keeps the harness honest:
// the same measure has to see that catch.
TEST(TilemapColliderSlide, ChunksClosingTheirOwnOutlineCatchTheBox) {
    double worst = 0.0;
    for (double pxPerSecond : {128.0, 640.0, 2560.0}) {
        TilemapColliderWorld world;
        const double topPx = 32.0;
        for (int chunk = 0; chunk < CHUNKS; chunk++) {
            const double right = (double)((chunk + 1) * CHUNK_CELLS * TILEMAP_COLLIDER_CELL);
            const double left = (double)(chunk * CHUNK_CELLS * TILEMAP_COLLIDER_CELL);
            world.addChain({{right, 0.0}, {right, topPx}, {left, topPx}, {left, 0.0}}, true);
        }
        const double loss = worstSpeedLoss(world, pxPerSecond);
        std::printf("[slide-red] %.0f px/s, chunks closed at their borders: speed loss %.5f\n", pxPerSecond, loss);
        worst = std::max(worst, loss);
    }
    EXPECT_GT(worst, 0.5);
}

// #445: a capsule landing fast on an outline stops at its surface when the world sweeps chain landings
// (Box2D's chain test skipped the time of impact whenever the capsule's centre ended above the floor's
// line, so its bottom sank up to half its height in for a step: the "chain continuous" patch,
// README.jasper.md), with and without being a bullet, and on a floor of polygons either way. Without
// the sweep (Box2D's default and the scene setting's, as scenes stepped before it) it still sinks into
// the outline for a step.
TEST(TilemapColliderLanding, FastCapsuleStopsAtTheSurface) {
    const TilesetData tileset = tilemapColliderMakeTileset();
    const TileCells cells = makeFloor();
    for (TileColliderGeometry geometry : {TileColliderGeometry::Outlines, TileColliderGeometry::Polygons}) {
        TileColliderSettings settings;
        settings.cells = &cells;
        settings.tileset = &tileset;
        settings.geometry = geometry;
        const TileColliderBuilder builder(settings);
        for (bool sweep : {true, false}) {
            for (bool bullet : {false, true}) {
                TilemapColliderWorld world;
                b2World_EnableChainSweep(world.id, sweep);
                for (int x = 0; x < 3; x++) {
                    world.addChunk(builder.build(ChunkCoord{x, 0}));
                }
                // 0.3 m radius, 1.1 m tall, its bottom 1.05 m over the floor (y = 0.5 m) at 10 m/s: the
                // step before it lands leaves 0.05 m, past the speculative reach
                b2BodyDef def = b2DefaultBodyDef();
                def.type = b2_dynamicBody;
                def.gravityScale = 0.0f;
                def.isBullet = bullet;
                def.fixedRotation = true;
                def.position = {3.0f, 0.5f + 1.05f + 0.55f};
                const b2BodyId body = b2CreateBody(world.id, &def);
                b2ShapeDef shape = b2DefaultShapeDef();
                shape.friction = 0.0f;
                const b2Capsule capsule = {{0.0f, -0.25f}, {0.0f, 0.25f}, 0.3f};
                b2CreateCapsuleShape(body, &shape, &capsule);
                b2Body_SetLinearVelocity(body, {0.0f, -10.0f});
                float lowest = 1e9f;
                for (int i = 0; i < 30; i++) {
                    world.step();
                    lowest = std::min(lowest, b2Body_GetPosition(body).y - 0.55f - 0.5f);
                }
                const bool outlines = geometry == TileColliderGeometry::Outlines;
                if (sweep || !outlines) {
                    EXPECT_GT(lowest, -0.02f) << (outlines ? "outlines" : "polygons") << (bullet ? ", bullet" : "") << (sweep ? ", swept" : "")
                                              << ": the capsule's bottom went this far (m) into the floor";
                } else {
                    EXPECT_LT(lowest, -0.02f) << "outlines" << (bullet ? ", bullet" : "")
                                              << ", not swept: Box2D 3.1's step, as scenes stepped before the setting";
                }
            }
        }
    }
}

namespace {

    // The pinned level: tile-outline chains (a floor with two stairs, as a Tilemap Collider 2D's Outlines
    // make them), two Continuous capsules running and jumping on them, a third Discrete one slammed onto
    // them, and a Continuous ball dropped fast onto a Continuous capsule. Returns FNV-1a 64 of every
    // body's position and velocity bits after each of 240 steps at 1/60 s, 4 sub-steps.
    uint64_t pinnedLevelTrace(void (*configure)(b2WorldId)) {
        b2WorldDef worldDef = b2DefaultWorldDef();
        worldDef.gravity = {0.0f, -10.0f};
        const b2WorldId world = b2CreateWorld(&worldDef);
        if (configure) configure(world);
        b2BodyDef groundDef = b2DefaultBodyDef();
        const b2BodyId ground = b2CreateBody(world, &groundDef);
        // counter-clockwise outline (px, 64 a metre): solid below y = 32, 64 and 96 px
        const float outline[][2] = {{0, 0}, {960, 0}, {960, 96}, {640, 96}, {640, 64}, {320, 64}, {320, 32}, {0, 32}};
        b2Vec2 points[8];
        for (int i = 0; i < 8; i++) points[i] = {outline[i][0] / 64.0f, outline[i][1] / 64.0f};
        b2ChainDef chain = b2DefaultChainDef();
        chain.points = points;
        chain.count = 8;
        chain.isLoop = true;
        chain.friction = 0.4f;
        b2CreateChain(ground, &chain);

        const b2Capsule capsule = {{0.0f, -0.25f}, {0.0f, 0.25f}, 0.3f};
        auto addCapsule = [&](float x, float y, bool bullet) {
            b2BodyDef def = b2DefaultBodyDef();
            def.type = b2_dynamicBody;
            def.isBullet = bullet;
            def.fixedRotation = true;
            def.enableSleep = false;
            def.position = {x, y};
            const b2BodyId body = b2CreateBody(world, &def);
            b2ShapeDef shape = b2DefaultShapeDef();
            shape.friction = 0.0f;
            b2CreateCapsuleShape(body, &shape, &capsule);
            return body;
        };
        const b2BodyId runner = addCapsule(1.0f, 2.0f, true);
        const b2BodyId follower = addCapsule(2.5f, 1.2f, true);
        const b2BodyId slammer = addCapsule(7.0f, 4.0f, false);
        const b2BodyId resting = addCapsule(13.0f, 2.06f, true);
        b2BodyDef ballDef = b2DefaultBodyDef();
        ballDef.type = b2_dynamicBody;
        ballDef.isBullet = true;
        ballDef.gravityScale = 0.0f;
        ballDef.position = {13.0f, 1.5f + 0.55f + 0.55f + 1.05f + 0.3f};
        const b2BodyId ball = b2CreateBody(world, &ballDef);
        b2ShapeDef ballShape = b2DefaultShapeDef();
        const b2Circle circle = {{0.0f, 0.0f}, 0.3f};
        b2CreateCircleShape(ball, &ballShape, &circle);

        const b2BodyId bodies[] = {runner, follower, slammer, resting, ball};
        uint64_t hash = 14695981039346656037ull;
        auto fold = [&](const void* data, size_t size) {
            const unsigned char* bytes = static_cast<const unsigned char*>(data);
            for (size_t i = 0; i < size; i++) {
                hash = (hash ^ bytes[i]) * 1099511628211ull;
            }
        };
        for (int step = 0; step < 240; step++) {
            auto run = [&](b2BodyId body, float speed, bool jump) {
                b2Vec2 velocity = b2Body_GetLinearVelocity(body);
                velocity.x = speed;
                if (jump) velocity.y = 7.0f;
                b2Body_SetLinearVelocity(body, velocity);
            };
            run(runner, 3.0f, step % 45 == 20);
            run(follower, 2.0f, step % 60 == 50);
            if (step == 10 || step == 120) {
                b2Body_SetLinearVelocity(slammer, {1.0f, -14.0f});
            }
            if (step == 30) {
                b2Body_SetLinearVelocity(ball, {0.0f, -10.0f});
            }
            b2World_Step(world, 1.0f / 60.0f, 4);
            for (b2BodyId body : bodies) {
                const b2Vec2 position = b2Body_GetPosition(body);
                const b2Vec2 velocity = b2Body_GetLinearVelocity(body);
                fold(&position, sizeof(position));
                fold(&velocity, sizeof(velocity));
            }
        }
        b2DestroyWorld(world);
        return hash;
    }

    void enableChainSweep(b2WorldId world) { b2World_EnableChainSweep(world, true); }
    void enableBulletSweep(b2WorldId world) { b2World_EnableBulletSweep(world, true); }

}

// A level made before the chain and bullet sweeps steps bit for bit as it did: with both off (Box2D's
// defaults and the scene settings') its trace is the one the engine before those patches gave
// (3f86234104, the same level built against that commit's Box2D: 29febd90a128b35f; Box2D is
// deterministic across platforms by design and pins its own trace hash the same way). Each sweep
// alone changes it, so the level exercises both. Red: the sweeps always on (main before the settings).
TEST(TilemapColliderLanding, ALevelStepsAsBeforeTheSweeps) {
    const uint64_t before = pinnedLevelTrace(nullptr);
    std::printf("[pinned level] default %016llx\n", (unsigned long long)before);
    EXPECT_EQ(before, 0x29febd90a128b35full) << "an old level's 2D physics trace changed";
    EXPECT_EQ(pinnedLevelTrace(nullptr), before) << "the same level twice";
    EXPECT_NE(pinnedLevelTrace(enableChainSweep), before) << "the level lands on its outline fast enough for the chain sweep";
    EXPECT_NE(pinnedLevelTrace(enableBulletSweep), before) << "the level drops a Continuous body on another";
}

TEST(TilemapColliderOneWay, PassesFromBelowAndBlocksFromAbove) {
    const TilesetData tileset = tilemapColliderMakeTileset();
    TileCells cells(CHUNK_CELLS);
    for (int x = 0; x < 32; x++) {
        cells.setTile(CellCoord{x, 8}, COLLIDER_TILE_ONE_WAY);   // a platform at y = 144 px across the chunk border
    }
    TileColliderSettings settings;
    settings.cells = &cells;
    settings.tileset = &tileset;
    const TileColliderBuilder builder(settings);

    // from below: thrown up through the platform
    {
        TilemapColliderWorld world;
        for (int c = 0; c < 4; c++) {
            world.addChunk(builder.build(ChunkCoord{c, 1}));
        }
        const b2BodyId box = world.addBox(100.0f, 100.0f, 20.0f);
        b2Body_SetLinearVelocity(box, {0.0f, 10.0f});
        bool above = false;
        for (int i = 0; i < 60 && !above; i++) {
            world.step();
            above = b2Body_GetPosition(box).y * TilemapColliderM > 160.0f;
        }
        EXPECT_TRUE(above) << "the one-way platform stopped a box coming from below";
    }

    // from above: it lands on the platform, on either side of the chunk border
    for (float xPx : {100.0f, 120.0f, 136.0f}) {
        TilemapColliderWorld world;
        for (int c = 0; c < 4; c++) {
            world.addChunk(builder.build(ChunkCoord{c, 1}));
        }
        const b2BodyId box = world.addBox(xPx, 200.0f, 20.0f);
        for (int i = 0; i < 120; i++) {
            world.step();
        }
        EXPECT_NEAR(b2Body_GetPosition(box).y * TilemapColliderM, 144.0f + 10.0f, 1.0f) << "x " << xPx;
    }
}

TEST(TilemapColliderSensors, FireEventsOnABodyPassingThrough) {
    const TilesetData tileset = tilemapColliderMakeTileset();
    TileCells cells(CHUNK_CELLS);
    for (int x = 2; x < 6; x++) {
        cells.setTile(CellCoord{x, 1}, COLLIDER_TILE_SENSOR);
    }
    TileColliderSettings settings;
    settings.cells = &cells;
    settings.tileset = &tileset;
    const TileColliderChunk chunk = TileColliderBuilder(settings).build(ChunkCoord{0, 0});
    ASSERT_EQ(chunk.sensors.size(), 4u);
    EXPECT_TRUE(chunk.loops.empty());
    EXPECT_TRUE(chunk.chains.empty());

    TilemapColliderWorld world;
    world.addChunk(chunk);
    const b2BodyId box = world.addBox(32.0f, 100.0f, 10.0f);
    int begun = 0;
    for (int i = 0; i < 120; i++) {
        world.step();
        const b2SensorEvents events = b2World_GetSensorEvents(world.id);
        begun += events.beginCount;
    }
    EXPECT_GT(begun, 0);
    (void)box;
}

namespace {

    // S106: values 1 solid, 2 one way (up), 3 sensor, 4 no collision
    std::vector<TileValueDef> colliderValues() {
        std::vector<TileValueDef> values(4);
        const TileValueCollision kinds[] = {TileValueCollision::Solid, TileValueCollision::OneWay, TileValueCollision::Sensor, TileValueCollision::None};
        for (int i = 0; i < 4; i++) {
            values[(size_t)i].value = i + 1;
            values[(size_t)i].name = "V" + std::to_string(i + 1);
            values[(size_t)i].collision = kinds[i];
        }
        return values;
    }

    TileColliderSettings valuesSettings(const TileCells& cells, const std::vector<TileValueDef>& values) {
        TileColliderSettings settings;
        settings.cells = &cells;
        settings.source = TileColliderSource::Values;
        settings.values = &values;
        settings.grid.cellWidth = TILEMAP_COLLIDER_CELL;
        settings.grid.cellHeight = TILEMAP_COLLIDER_CELL;
        return settings;
    }

    // the area a set of closed loops encloses (shoelace, holes negative)
    double loopsArea(const std::vector<TileColliderChain>& loops) {
        double area = 0.0;
        for (const TileColliderChain& loop : loops) {
            for (size_t i = 0; i < loop.points.size(); i++) {
                const TilePoint& a = loop.points[i];
                const TilePoint& b = loop.points[(i + 1) % loop.points.size()];
                area += a.x * b.y - b.x * a.y;
            }
        }
        return area * 0.5;
    }

}

// R6: the solid cells' union, one closed outline per island inside a chunk; values without a
// collision kind and empty cells add nothing; a value the table lacks collides with nothing
TEST(TilemapColliderValues, SolidValuesGiveTheUnionOfTheirCells) {
    const std::vector<TileValueDef> values = colliderValues();
    TileCells cells(CHUNK_CELLS);
    // an L of solid cells, a no-collision value beside it, and a number the table lacks
    for (int x = 1; x <= 4; x++) cells.setTerrainValue(CellCoord{x, 1}, 1);
    cells.setTerrainValue(CellCoord{1, 2}, 1);
    cells.setTerrainValue(CellCoord{1, 3}, 1);
    cells.setTerrainValue(CellCoord{6, 1}, 4);
    cells.setTerrainValue(CellCoord{6, 3}, 9);
    const TileColliderChunk chunk = TileColliderBuilder(valuesSettings(cells, values)).build(ChunkCoord{0, 0});
    ASSERT_EQ(chunk.loops.size(), 1u) << "one outline for the L";
    EXPECT_TRUE(chunk.chains.empty());
    EXPECT_TRUE(chunk.oneWay.empty());
    EXPECT_TRUE(chunk.sensors.empty());
    EXPECT_NEAR(loopsArea(chunk.loops), 6.0 * TILEMAP_COLLIDER_CELL * TILEMAP_COLLIDER_CELL, 1e-6) << "six cells, merged";

    // polygons: convex pieces covering the same cells
    TileColliderSettings polygons = valuesSettings(cells, values);
    polygons.geometry = TileColliderGeometry::Polygons;
    const TileColliderChunk pieces = TileColliderBuilder(polygons).build(ChunkCoord{0, 0});
    EXPECT_FALSE(pieces.polygons.empty());

    // the same cells as terrain-plane values read by the Tiles source make nothing (R41: cells only)
    TileColliderSettings tiles = valuesSettings(cells, values);
    tiles.source = TileColliderSource::Tiles;
    EXPECT_TRUE(TileColliderBuilder(tiles).build(ChunkCoord{0, 0}).empty());

    // no table (a missing .tilerules, R136): no shapes
    TileColliderSettings unknown = valuesSettings(cells, values);
    unknown.values = nullptr;
    EXPECT_TRUE(TileColliderBuilder(unknown).build(ChunkCoord{0, 0}).empty());
}

// R6: a floor of solid values across many chunks is as smooth as one of solid tiles
TEST(TilemapColliderValues, BoxSlidesOverASolidValueFloor) {
    const std::vector<TileValueDef> values = colliderValues();
    TileCells cells(CHUNK_CELLS);
    for (int x = 0; x < CHUNK_CELLS * CHUNKS; x++) {
        cells.setTerrainValue(CellCoord{x, 0}, 1);
        cells.setTerrainValue(CellCoord{x, 1}, 1);
    }
    const TileColliderBuilder builder(valuesSettings(cells, values));
    TilemapColliderWorld world;
    for (int x = -1; x <= CHUNKS; x++) world.addChunk(builder.build(ChunkCoord{x, 0}));
    double lowest = 1e9;
    EXPECT_LT(worstSpeedLoss(world, 640.0, &lowest), 0.01);
    EXPECT_GT(lowest, 32.0);
}

// R6: one-way values pass a body from below and hold it from above, across a chunk border
TEST(TilemapColliderValues, OneWayValuesPassFromBelowAndBlockFromAbove) {
    const std::vector<TileValueDef> values = colliderValues();
    TileCells cells(CHUNK_CELLS);
    for (int x = 0; x < 32; x++) cells.setTerrainValue(CellCoord{x, 8}, 2);
    const TileColliderBuilder builder(valuesSettings(cells, values));
    {
        TilemapColliderWorld world;
        for (int c = 0; c < 4; c++) world.addChunk(builder.build(ChunkCoord{c, 1}));
        const b2BodyId box = world.addBox(100.0f, 100.0f, 20.0f);
        b2Body_SetLinearVelocity(box, {0.0f, 10.0f});
        bool above = false;
        for (int i = 0; i < 60 && !above; i++) {
            world.step();
            above = b2Body_GetPosition(box).y * TilemapColliderM > 160.0f;
        }
        EXPECT_TRUE(above) << "a one-way value stopped a box coming from below";
    }
    for (float xPx : {100.0f, 136.0f}) {
        TilemapColliderWorld world;
        for (int c = 0; c < 4; c++) world.addChunk(builder.build(ChunkCoord{c, 1}));
        const b2BodyId box = world.addBox(xPx, 200.0f, 20.0f);
        for (int i = 0; i < 120; i++) world.step();
        EXPECT_NEAR(b2Body_GetPosition(box).y * TilemapColliderM, 144.0f + 10.0f, 1.0f) << "x " << xPx;
    }
}

// R6: sensor values become sensor polygons that raise events
TEST(TilemapColliderValues, SensorValuesRaiseEvents) {
    const std::vector<TileValueDef> values = colliderValues();
    TileCells cells(CHUNK_CELLS);
    for (int x = 2; x < 6; x++) cells.setTerrainValue(CellCoord{x, 1}, 3);
    const TileColliderChunk chunk = TileColliderBuilder(valuesSettings(cells, values)).build(ChunkCoord{0, 0});
    ASSERT_EQ(chunk.sensors.size(), 4u);
    EXPECT_TRUE(chunk.loops.empty());
    EXPECT_TRUE(chunk.chains.empty());
    TilemapColliderWorld world;
    world.addChunk(chunk);
    world.addBox(56.0f, 100.0f, 10.0f);
    int begun = 0;
    for (int i = 0; i < 120; i++) {
        world.step();
        begun += b2World_GetSensorEvents(world.id).beginCount;
    }
    EXPECT_GT(begun, 0);
}

}  // namespace TilemapColliderTest_cpp
