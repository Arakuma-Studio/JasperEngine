// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T1's store over a Terrain World's tiles (T4 R28-R30, R51, D11, D12; AC26, AC27's store half, AC33's)

#include "TerrainWorldTestSupport.h"
#include "terrain/OverlayMapStore.h"
#include "terrain/RawMapStore.h"
#include "terrain/TerrainOps.h"

#include <algorithm>
#include <chrono>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace TiledMapStoreTest_cpp {

using namespace terrainworldtest;
using jasperengine::Vector2;

namespace {

    constexpr MapId TILED_MAP_STORE_HEIGHT{MapKind::Height, 0};

    struct TiledMapStoreWorld {
        WorldLattice lattice;
        WorldMaps maps;
        MemoryTileAccess access;
        TiledMapStore store;

        explicit TiledMapStoreWorld(bool autoAdd = true, int tileQuads = 64): lattice(smallLattice(tileQuads, 1.0f)), store(lattice, maps, access, TiledStoreOptions{autoAdd}) {
            maps.maxHeight = 16.0f;
            store.maps().maxHeight = 16.0f;
        }

        int m() const { return lattice.heightOrigin(); }
        int n() const { return lattice.tileQuads; }
    };

    // Tiles that count how often a store asks for one, and stop an edit that walks the lattice (512 tiles a
    // side, most of them absent) instead of the tiles there are, long before it takes the machine's memory
    class CountedTileAccess final : public MemoryTileAccess {
    public:
        static constexpr int EDIT_LIMIT = 10000;    // an edit of three tiles, kernels, report, commit and gutters
        int limit = std::numeric_limits<int>::max();
        mutable int asked = 0;

        template<typename Run>
        auto limited(Run&& run) {
            asked = 0;
            limit = EDIT_LIMIT;
            auto result = run();
            limit = std::numeric_limits<int>::max();
            return result;
        }

        std::shared_ptr<const WorldTile> tile(TileCoord coord) const override {
            if (++asked > limit) throw std::runtime_error("the edit walks more than the tiles there are");
            return MemoryTileAccess::tile(coord);
        }
    };

    // Tiles (0, 0), (1, 0) and (3, 2) of a World that makes tiles where it is painted
    struct SparseWorld {
        WorldLattice lattice;
        WorldMaps maps;
        CountedTileAccess access;
        TiledMapStore store;

        explicit SparseWorld(bool autoAdd = true): lattice(smallLattice(64, 1.0f)), store(lattice, maps, access, TiledStoreOptions{autoAdd}) {
            maps.maxHeight = 16.0f;
            for (const TileCoord tile : {TileCoord(0, 0), TileCoord(1, 0), TileCoord(3, 2)}) access.add(tile, fixtureTile(lattice, tile));
            for (const TileCoord tile : access.coords()) store.syncGutters(tile);
        }
    };

    // Every texel of the present tiles once, borders two of them share included
    int64_t texelsThereAre(const TiledMapStore& store, const MemoryTileAccess& access, MapId map) {
        std::set<std::pair<int, int>> texels;
        for (const TileCoord tile : access.coords()) {
            const TexelRect own = store.tileRect(map, tile);
            for (int y = own.y; y < own.bottom(); y++) {
                for (int x = own.x; x < own.right(); x++) texels.insert({x, y});
            }
        }
        return static_cast<int64_t>(texels.size());
    }

    std::vector<uint8_t> fileOf(const WorldTile& tile) {
        std::vector<uint8_t> bytes;
        encodeTile(tile, TileCodec{}, TileEncodeOptions{}, bytes);
        return bytes;
    }

    Op tiledMapStoreCircle(OpType type, float x, float z, float radius) {
        Op op;
        op.type = type;
        op.shape.type = ShapeType::Circle;
        op.shape.center = Vector2(x, z);
        op.shape.radius = radius;
        return op;
    }

}

TEST(TiledMapStore, WritesEveryCopy) {
    TiledMapStoreWorld world;
    for (int z = -1; z <= 0; z++) {
        for (int x = -1; x <= 0; x++) ASSERT_TRUE(world.store.addTile(TileCoord(x, z)));
    }
    // a 4-tile corner: the sample at local (0, 0) is in all four tiles, its neighbours in gutters
    const TexelRect corner{world.m() - 3, world.m() - 3, 7, 7};
    std::vector<float> values(static_cast<size_t>(corner.area()));
    for (size_t i = 0; i < values.size(); i++) values[i] = 0.1f + 0.01f * static_cast<float>(i);
    ASSERT_TRUE(world.store.write(TILED_MAP_STORE_HEIGHT, corner, values).ok);

    const int n = world.n();
    for (int sz = -3; sz <= 3; sz++) {
        for (int sx = -3; sx <= 3; sx++) {
            const uint16_t expected = static_cast<uint16_t>(quantizeChannel(values[(sz + 3) * 7 + (sx + 3)], 16));
            int copies = 0;
            for (const TileCoord tile : world.access.coords()) {
                const auto data = world.access.tile(tile);
                const int ti = sx - tile.x * n + 1, tj = sz - tile.z * n + 1;
                if (ti < 0 || tj < 0 || ti > n + 2 || tj > n + 2) continue;
                EXPECT_EQ(data->sample(ti, tj), expected) << "tile (" << tile.x << ", " << tile.z << ") sample " << sx << ", " << sz;
                copies++;
            }
            EXPECT_GE(copies, 1);
            if (sx == 0 && sz == 0) {
                EXPECT_EQ(copies, 4) << "the corner sample is in every tile";
            }
        }
    }
}

TEST(TiledMapStore, ReadStitches) {
    TiledMapStoreWorld world;
    for (int z = -1; z <= 0; z++) {
        for (int x = -1; x <= 0; x++) world.access.add(TileCoord(x, z), fixtureTile(world.lattice, TileCoord(x, z)));
    }
    const TexelRect rect{world.m() - 40, world.m() - 10, 80, 30};
    const std::vector<uint16_t> samples = readSamples(world.store, rect);
    ASSERT_EQ(samples.size(), static_cast<size_t>(rect.area()));
    for (int y = 0; y < rect.h; y++) {
        for (int x = 0; x < rect.w; x++) {
            ASSERT_EQ(samples[y * rect.w + x], fixtureSample(rect.x + x - world.m(), rect.y + y - world.m()));
        }
    }
    // over an absent tile: the base height
    world.store.maps().baseHeight = 4321;
    const std::vector<uint16_t> beyond = readSamples(world.store, TexelRect{world.m() + 70, world.m() + 5, 3, 3});
    for (uint16_t value : beyond) EXPECT_EQ(value, 4321);
}

TEST(TiledMapStore, WorldOfTexelOnLattice) {
    TiledMapStoreWorld world(false, 256);
    world.lattice.spacing = 0.5f;
    TiledMapStore store(world.lattice, world.maps, world.access);
    const int m = world.lattice.heightOrigin();
    for (int sample : {-65536, -257, -1, 0, 1, 255, 256, 65535}) {
        const Vector2 at = store.worldOfTexel(TILED_MAP_STORE_HEIGHT, sample + m, -sample + m);
        EXPECT_EQ(at.x, static_cast<float>(sample) * 0.5f);
        EXPECT_EQ(at.y, static_cast<float>(-sample) * 0.5f);
        const Vector2 back = store.texelOfWorld(TILED_MAP_STORE_HEIGHT, at.x, at.y);
        EXPECT_EQ(back.x, static_cast<float>(sample + m));
        EXPECT_EQ(back.y, static_cast<float>(-sample + m));
    }
    // blend samples are shared corners too, at the blend's own spacing
    const MapId blend{MapKind::Blend, 0};
    const int mb = world.lattice.blendOrigin();
    EXPECT_EQ(store.worldOfTexel(blend, mb + 1, mb).x, world.lattice.tileSize() / static_cast<float>(world.lattice.blendQuadCount()));
    EXPECT_EQ(store.worldOfTexel(blend, mb + world.lattice.blendQuadCount(), mb).x, world.lattice.tileSize());
    // area maps: texel centres at half steps, tile 0's first texel right of its corner
    const MapId hole{MapKind::Hole, 0};
    const int mh = world.lattice.holeOrigin();
    const float holeTexel = world.lattice.tileSize() / static_cast<float>(world.lattice.holeSide());
    EXPECT_EQ(store.worldOfTexel(hole, mh, mh).x, holeTexel * 0.5f);
    EXPECT_EQ(store.worldOfTexel(hole, mh - 1, mh).x, -holeTexel * 0.5f);
    EXPECT_EQ(store.texelOfWorld(hole, holeTexel * 0.5f, 0.0f).x, static_cast<float>(mh));
    // the format is the addressable lattice, with no negative texel
    EXPECT_EQ(store.format(TILED_MAP_STORE_HEIGHT).bounds, (TexelRect{0, 0, 2 * m + 1, 2 * m + 1}));
    EXPECT_EQ(store.preferredBlock(TILED_MAP_STORE_HEIGHT), (TexelRect{m, m, 256, 256}));
}

TEST(TiledMapStore, DirtyRectsAndTilesReported) {
    TiledMapStoreWorld world;
    ASSERT_TRUE(world.store.addTile(TileCoord(0, 0)));
    std::vector<std::pair<MapId, TexelRect>> dirty;
    world.store.takeDirty(dirty);
    world.access.takeChanged();
    dirty.clear();

    // a write across the high-x border: one tile made, both reported
    const TexelRect rect{world.m() + 60, world.m() + 10, 8, 4};
    std::vector<float> values(static_cast<size_t>(rect.area()), 0.5f);
    const WriteResult wrote = world.store.write(TILED_MAP_STORE_HEIGHT, rect, values);
    ASSERT_TRUE(wrote.ok);
    EXPECT_EQ(wrote.tilesCreated, 1);
    EXPECT_TRUE(world.access.present(TileCoord(1, 0)));
    world.store.takeDirty(dirty);
    ASSERT_EQ(dirty.size(), 1u);
    EXPECT_EQ(dirty[0].second, rect);
    const std::vector<TileCoord> changed = world.access.takeChanged();
    EXPECT_EQ(changed.size(), 2u);
    // the same write again changes nothing and reports nothing
    ASSERT_TRUE(world.store.write(TILED_MAP_STORE_HEIGHT, rect, values).ok);
    dirty.clear();
    world.store.takeDirty(dirty);
    EXPECT_TRUE(dirty.empty());
    EXPECT_TRUE(world.access.takeChanged().empty());
}

TEST(TiledMapStore, RefusedWholeByValidateOps) {
    TiledMapStoreWorld world;
    ASSERT_TRUE(world.store.addTile(TileCoord(0, 0)));
    world.store.options().maxBoxTiles = 3;
    // a stroke that would make the world four tiles wide is refused before anything runs
    Op far = tiledMapStoreCircle(OpType::Raise, 64.0f * 3.5f, 32.0f, 10.0f);
    far.delta = 1.0f;
    const TerrainOpResult refused = applyOps(world.store, std::span<const Op>(&far, 1));
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("3 tiles"), std::string::npos) << refused.error;
    EXPECT_EQ(world.access.count(), 1u) << "all or nothing";
    // inside the box it goes through and makes its tile
    Op near = tiledMapStoreCircle(OpType::Raise, 64.0f * 1.5f, 32.0f, 10.0f);
    near.delta = 1.0f;
    const TerrainOpResult made = applyOps(world.store, std::span<const Op>(&near, 1));
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_EQ(made.tilesCreated, 1);
    EXPECT_TRUE(made.hasWarning("tile_created"));
    // past the world's limit of 16,384 m
    world.store.options().maxBoxTiles = 256;
    Op edge = tiledMapStoreCircle(OpType::Raise, 16384.0f + 10.0f, 0.0f, 4.0f);
    edge.delta = 1.0f;
    EXPECT_FALSE(applyOps(world.store, std::span<const Op>(&edge, 1)).ok);
}

TEST(TiledMapStore, OpsMatchOneMap) {
    // the ops engine over a 2 x 2 world and over one map on the same samples: same bytes (AC26's
    // stand-in for T1's golden hashes, spec Deviations)
    TiledMapStoreWorld world;
    for (int z = -1; z <= 0; z++) {
        for (int x = -1; x <= 0; x++) world.access.add(TileCoord(x, z), fixtureTile(world.lattice, TileCoord(x, z)));
    }
    constexpr int SIDE = 129;
    RawMapStore plain(static_cast<float>(SIDE), 16.0f);
    plain.addMap(TILED_MAP_STORE_HEIGHT, SIDE, SIDE, 1, 16);
    std::vector<uint8_t> seed(static_cast<size_t>(SIDE) * SIDE * 2);
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
            const uint16_t value = fixtureSample(x - 64, y - 64);
            seed[(static_cast<size_t>(y) * SIDE + x) * 2] = static_cast<uint8_t>(value & 0xFF);
            seed[(static_cast<size_t>(y) * SIDE + x) * 2 + 1] = static_cast<uint8_t>(value >> 8);
        }
    }
    ASSERT_TRUE(plain.writeBytes(TILED_MAP_STORE_HEIGHT, TexelRect{0, 0, SIDE, SIDE}, seed).ok);

    std::vector<Op> ops;
    Op raise = tiledMapStoreCircle(OpType::Raise, 3.0f, -2.0f, 20.0f);
    raise.delta = 2.0f;
    ops.push_back(raise);
    Op smooth = tiledMapStoreCircle(OpType::Smooth, -6.0f, 5.0f, 18.0f);
    smooth.iterations = 3;
    ops.push_back(smooth);
    // (add_noise anchors its field at the map's first texel, which a world puts at its addressable
    // corner: the same op, another field, so it is left out of this comparison)
    Op terrace = tiledMapStoreCircle(OpType::Terrace, 10.0f, 10.0f, 15.0f);
    terrace.steps = 5;
    ops.push_back(terrace);
    Op set = tiledMapStoreCircle(OpType::SetHeight, -20.0f, -20.0f, 9.0f);
    set.height = 8.0f;
    ops.push_back(set);
    const TerrainOpResult plainResult = applyOps(plain, ops);
    const TerrainOpResult worldResult = applyOps(world.store, ops);
    ASSERT_TRUE(plainResult.ok) << plainResult.error;
    ASSERT_TRUE(worldResult.ok) << worldResult.error;

    std::vector<uint8_t> plainBytes(seed.size());
    ASSERT_TRUE(plain.readBytes(TILED_MAP_STORE_HEIGHT, TexelRect{0, 0, SIDE, SIDE}, plainBytes));
    std::vector<uint8_t> worldBytes(seed.size());
    ASSERT_TRUE(world.store.readBytes(TILED_MAP_STORE_HEIGHT, TexelRect{world.m() - 64, world.m() - 64, SIDE, SIDE}, worldBytes));
    EXPECT_EQ(worldBytes, plainBytes);
    for (size_t i = 0; i < ops.size(); i++) EXPECT_EQ(worldResult.ops[i].changedTexels, plainResult.ops[i].changedTexels) << i;
}

TEST(TiledMapStore, UndoRemovesCreatedTilesBytesIdentical) {
    TiledMapStoreWorld world;
    ASSERT_TRUE(world.store.addTile(TileCoord(0, 0)));
    world.access.add(TileCoord(0, 0), fixtureTile(world.lattice, TileCoord(0, 0)));
    world.store.syncGutters(TileCoord(0, 0));
    const std::vector<uint8_t> before = fileOf(*world.access.tile(TileCoord(0, 0)));

    // a stroke over the border, as T1's commands run it: an overlay, its delta, the store's hook
    OverlayMapStore overlay(world.store);
    Op raise = tiledMapStoreCircle(OpType::Raise, 64.0f, 30.0f, 12.0f);
    raise.delta = 3.0f;
    OpOptions inPlace;
    inPlace.inPlace = true;
    ASSERT_TRUE(applyOps(overlay, std::span<const Op>(&raise, 1), inPlace).ok);
    struct Delta {
        MapId map;
        TexelRect rect;
        std::vector<uint8_t> before, after;
    };
    std::vector<Delta> deltas;
    overlay.visitTiles([&](MapId map, TexelRect rect, std::span<const uint8_t> b, std::span<const uint8_t> a) {
        deltas.push_back(Delta{map, rect, std::vector<uint8_t>(b.begin(), b.end()), std::vector<uint8_t>(a.begin(), a.end())});
    });
    ASSERT_TRUE(overlay.commit().ok);
    std::unique_ptr<TerrainStoreUndoHook> hook = world.store.takeUndoHook();
    ASSERT_TRUE(hook);
    ASSERT_TRUE(world.access.present(TileCoord(1, 0)));
    const std::vector<uint8_t> afterOwn = fileOf(*world.access.tile(TileCoord(0, 0)));
    const std::vector<uint8_t> afterMade = fileOf(*world.access.tile(TileCoord(1, 0)));
    EXPECT_NE(afterOwn, before);

    // undo as TerrainMapDeltaCmd does with a world's store: hooks first, then the bytes, never making a tile
    world.store.options().autoAddTiles = false;
    hook->undo(world.store);
    for (const Delta& delta : deltas) {
        std::vector<uint8_t> current(delta.before.size());
        ASSERT_TRUE(world.store.readBytes(delta.map, delta.rect, current));
        for (size_t i = 0; i < current.size(); i++) current[i] ^= delta.before[i] ^ delta.after[i];
        ASSERT_TRUE(world.store.writeBytes(delta.map, delta.rect, current).ok);
    }
    EXPECT_FALSE(world.access.present(TileCoord(1, 0)));
    EXPECT_EQ(fileOf(*world.access.tile(TileCoord(0, 0))), before) << "one undo restores the file bytes";

    // redo: the bytes, then the hook puts the tile back as it was
    for (const Delta& delta : deltas) {
        std::vector<uint8_t> current(delta.before.size());
        ASSERT_TRUE(world.store.readBytes(delta.map, delta.rect, current));
        for (size_t i = 0; i < current.size(); i++) current[i] ^= delta.before[i] ^ delta.after[i];
        ASSERT_TRUE(world.store.writeBytes(delta.map, delta.rect, current).ok);
    }
    hook->redo(world.store);
    EXPECT_EQ(fileOf(*world.access.tile(TileCoord(0, 0))), afterOwn);
    EXPECT_EQ(fileOf(*world.access.tile(TileCoord(1, 0))), afterMade);
}

// Every sample of the ring, corners included, is a present neighbour's, else the tile's own border repeated;
// and nothing inside the ring changes
TEST(TiledMapStore, SyncGuttersFillsTheWholeRing) {
    // the neighbours each case leaves out: none, one side, a corner, a side with both its corners, all but one
    const std::vector<std::vector<TileCoord>> cases = {
        {}, {{1, 0}}, {{-1, -1}}, {{-1, 1}, {0, 1}, {1, 1}}, {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}}};
    for (size_t which = 0; which < cases.size(); which++) {
        SCOPED_TRACE(which);
        TiledMapStoreWorld world;
        const int n = world.n();
        const auto absent = [&](int x, int z) { return std::find(cases[which].begin(), cases[which].end(), TileCoord(x, z)) != cases[which].end(); };
        for (int z = -1; z <= 1; z++) {
            for (int x = -1; x <= 1; x++) {
                if (!absent(x, z)) world.access.add(TileCoord(x, z), fixtureTile(world.lattice, TileCoord(x, z)));
            }
        }
        const std::shared_ptr<WorldTile> tile = world.access.writable(TileCoord(0, 0));
        for (int j = 0; j <= n + 2; j++) {
            for (int i = 0; i <= n + 2; i++) {
                if (i == 0 || j == 0 || i == n + 2 || j == n + 2) tile->setSample(i, j, static_cast<uint16_t>(~tile->sample(i, j)));
            }
        }
        world.store.syncGutters(TileCoord(0, 0));
        const std::shared_ptr<const WorldTile> now = world.access.tile(TileCoord(0, 0));
        int wrong = 0;
        for (int j = 0; j <= n + 2; j++) {
            for (int i = 0; i <= n + 2; i++) {
                const int x = i - 1, z = j - 1;
                bool held = x >= 0 && z >= 0 && x <= n && z <= n;
                for (int tz = -1; tz <= 1 && !held; tz++) {
                    for (int tx = -1; tx <= 1 && !held; tx++) {
                        held = !absent(tx, tz) && x >= tx * n && x <= (tx + 1) * n && z >= tz * n && z <= (tz + 1) * n;
                    }
                }
                const uint16_t expected = held ? fixtureSample(x, z) : fixtureSample(std::clamp(x, 0, n), std::clamp(z, 0, n));
                if (now->sample(i, j) != expected && wrong++ < 5) ADD_FAILURE() << "sample " << x << ", " << z;
            }
        }
        EXPECT_EQ(wrong, 0);
    }
}

// A seam is looked for at every sample of the border: its four corners and along each side
TEST(TiledMapStore, SeamErrorsLookAtTheWholeBorder) {
    TiledMapStoreWorld world;
    const int n = world.n();
    for (int z = -1; z <= 1; z++) {
        for (int x = -1; x <= 1; x++) world.access.add(TileCoord(x, z), fixtureTile(world.lattice, TileCoord(x, z)));
    }
    ASSERT_EQ(world.store.seamErrors(TileCoord(0, 0), false), 0);
    int errors = 0;
    for (const auto& [x, z] : std::vector<std::pair<int, int>>{{0, 0}, {n, 0}, {0, n}, {n, n}, {1, 0}, {n - 1, n}, {0, n / 2}, {n, n - 1}}) {
        const std::shared_ptr<WorldTile> tile = world.access.writable(TileCoord(0, 0));
        tile->setSample(x + 1, z + 1, static_cast<uint16_t>(~tile->sample(x + 1, z + 1)));
        EXPECT_EQ(world.store.seamErrors(TileCoord(0, 0), false), ++errors) << x << ", " << z;
        int found = 0;
        EXPECT_EQ(world.store.seamTiles({TileCoord(0, 0)}, found).size(), 1u);
        EXPECT_EQ(found, errors) << x << ", " << z;
    }
}

// #1657: every write puts nine tiles' gutters right, so that must cost what a border does. The tile here has
// 256 times the samples of the small one and 16 times the border
TEST(TiledMapStore, GuttersCostTheirLength) {
    const auto fastest = [](int quads) {
        TiledMapStoreWorld world(false, quads);
        world.access.add(TileCoord(0, 0), fixtureTile(world.lattice, TileCoord(0, 0)));
        world.store.syncGutters(TileCoord(0, 0));
        auto best = std::chrono::steady_clock::duration::max();
        for (int round = 0; round < 10; round++) {
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 50; i++) {
                world.store.syncGutters(TileCoord(0, 0));
                world.store.seamErrors(TileCoord(0, 0), false);
            }
            best = std::min(best, std::chrono::steady_clock::now() - start);
        }
        return std::chrono::duration<double>(best).count();
    };
    EXPECT_LT(fastest(1024), 64.0 * fastest(64));
}

TEST(TiledMapStore, LargeEditSnapshots) {
    TiledMapStoreWorld world;
    for (int z = 0; z < 2; z++) {
        for (int x = 0; x < 2; x++) world.access.add(TileCoord(x, z), fixtureTile(world.lattice, TileCoord(x, z)));
    }
    // the outer gutters repeat their borders, as a store keeps them
    for (const TileCoord tile : world.access.coords()) world.store.syncGutters(tile);
    world.store.options().largeEditTexels = 32 * 32;
    const std::vector<uint8_t> before = fileOf(*world.access.tile(TileCoord(1, 1)));
    Op raise = tiledMapStoreCircle(OpType::Raise, 64.0f, 64.0f, 50.0f);
    raise.delta = 1.0f;
    const TerrainOpResult result = applyOps(world.store, std::span<const Op>(&raise, 1));
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(result.largeEdits.size(), 1u) << "past largeEditTexels the op runs straight on the tiles";
    EXPECT_NE(fileOf(*world.access.tile(TileCoord(1, 1))), before);
    const std::vector<uint8_t> after = fileOf(*world.access.tile(TileCoord(1, 1)));
    result.largeEdits[0]->undo(world.store);
    EXPECT_EQ(fileOf(*world.access.tile(TileCoord(1, 1))), before);
    result.largeEdits[0]->redo(world.store);
    EXPECT_EQ(fileOf(*world.access.tile(TileCoord(1, 1))), after);
}

TEST(TiledMapStore, DryRunPredictsNoUndo) {
    TiledMapStoreWorld world;
    for (int x = 0; x < 3; x++) world.access.add(TileCoord(x, 0), fixtureTile(world.lattice, TileCoord(x, 0)));
    world.store.options().largeEditTexels = 16 * 16;
    const TexelRect rect = world.store.tileRect(TILED_MAP_STORE_HEIGHT, TileCoord(1, 0));
    LargeEditPrediction prediction = world.store.predictLarge(TILED_MAP_STORE_HEIGHT, rect);
    EXPECT_TRUE(prediction.large);
    EXPECT_TRUE(prediction.undoable);
    EXPECT_EQ(prediction.tiles, 3) << "the tile and the neighbours holding its borders";
    EXPECT_EQ(prediction.snapshotBytes, 3 * world.access.tile(TileCoord(0, 0))->cpuBytes());
    world.store.options().snapshotCapBytes = prediction.snapshotBytes - 1;
    prediction = world.store.predictLarge(TILED_MAP_STORE_HEIGHT, rect);
    EXPECT_FALSE(prediction.undoable) << "past the cap the call needs allow_no_undo";
    EXPECT_FALSE(world.store.predictLarge(TILED_MAP_STORE_HEIGHT, TexelRect{rect.x, rect.y, 8, 8}).large);
}

TEST(TiledMapStore, SeamCheckAndRepair) {
    TiledMapStoreWorld world;
    world.access.add(TileCoord(0, 0), fixtureTile(world.lattice, TileCoord(0, 0)));
    world.access.add(TileCoord(1, 0), fixtureTile(world.lattice, TileCoord(1, 0)));
    EXPECT_EQ(world.store.seamErrors(TileCoord(0, 0), false), 0);
    // corrupt one border sample of the higher tile
    auto bad = world.access.writable(TileCoord(1, 0));
    const uint16_t good = bad->sample(1, 20);
    bad->setSample(1, 20, static_cast<uint16_t>(good + 77));
    EXPECT_EQ(world.store.seamErrors(TileCoord(1, 0), false), 1);
    EXPECT_EQ(world.store.seamErrors(TileCoord(0, 0), false), 1);
    // the lower (x, z) wins
    EXPECT_EQ(world.store.seamErrors(TileCoord(1, 0), true), 1);
    EXPECT_EQ(world.store.seamErrors(TileCoord(1, 0), false), 0);
    EXPECT_EQ(world.access.tile(TileCoord(1, 0))->sample(1, 20), good);
    EXPECT_EQ(world.access.tile(TileCoord(0, 0))->sample(65, 20), good);
}

TEST(TiledMapStore, PaintAcrossBorderSharesBlendSamples) {
    TiledMapStoreWorld world;
    world.access.add(TileCoord(0, 0), fixtureTile(world.lattice, TileCoord(0, 0)));
    world.access.add(TileCoord(1, 0), fixtureTile(world.lattice, TileCoord(1, 0)));
    const MapId blend{MapKind::Blend, 0};
    ASSERT_TRUE(world.store.createMap(blend, MapFormat{}, 0.0f).ok);
    const int mb = world.lattice.blendOrigin();
    const int nb = world.lattice.blendQuadCount();
    const TexelRect rect{mb + nb - 2, mb + 3, 5, 2};
    std::vector<uint8_t> bytes(static_cast<size_t>(rect.area()) * 4, 0);
    for (size_t i = 0; i < bytes.size(); i += 4) bytes[i] = 200;
    ASSERT_TRUE(world.store.writeBytes(blend, rect, bytes).ok);
    const auto left = world.access.tile(TileCoord(0, 0)), right = world.access.tile(TileCoord(1, 0));
    ASSERT_EQ(left->blend.size(), 1u);
    ASSERT_EQ(right->blend.size(), 1u);
    for (int z = 3; z < 5; z++) {
        EXPECT_EQ(left->blend[0].texel(nb, z)[0], 200);
        EXPECT_EQ(right->blend[0].texel(0, z)[0], 200) << "the shared column is in both tiles";
    }
    // a tile with no blend map reads the world's fill
    std::vector<uint8_t> back(4);
    ASSERT_TRUE(world.store.readBytes(blend, TexelRect{mb + 4 * nb, mb, 1, 1}, back));
    EXPECT_EQ(back[0], 0);
    EXPECT_EQ(back[3], 255);
}

// #1660: the blocks an edit walks are every texel it can change, each once, and nothing else
TEST(TiledMapStore, BlocksAreWhatAnEditCanChange) {
    SparseWorld world;
    world.store.options().maxBoxTiles = 5;      // tiles -1..4 by -2..4 fit beside (0, 0) to (3, 2)
    world.maps.hasHoles = true;
    world.maps.blendMaps = 1;
    for (const MapId map : {MapId{MapKind::Height, 0}, MapId{MapKind::Blend, 0}, MapId{MapKind::Hole, 0}}) {
        const TexelRect tile = world.store.tileRect(map, TileCoord(0, 0));
        const int period = world.store.tileTexelOrigin(map, 1) - world.store.tileTexelOrigin(map, 0);
        const TexelRect everywhere = grow(TexelRect{tile.x, tile.y, period, period}, 4 * period);
        const TexelRect inside{tile.x + period / 2, tile.y + period - 3, 2 * period, period};
        for (const TexelRect& rect : {everywhere, inside}) {
            for (const bool makes : {false, true}) {
                std::vector<int> walked(static_cast<size_t>(rect.area()), 0);
                int top = rect.y;
                for (const TexelRect& block : world.store.blocksOf(map, rect, makes)) {
                    ASSERT_TRUE(rect.contains(block));
                    EXPECT_LE(block.w, period);
                    EXPECT_LE(block.h, period);
                    EXPECT_GE(block.y, top) << "a kernel's borders need the blocks from the top row down";
                    top = block.y;
                    for (int y = block.y; y < block.bottom(); y++) {
                        for (int x = block.x; x < block.right(); x++) walked[static_cast<size_t>(y - rect.y) * rect.w + (x - rect.x)]++;
                    }
                }
                int wrong = 0;
                for (int y = rect.y; y < rect.bottom(); y++) {
                    for (int x = rect.x; x < rect.right(); x++) {
                        bool reachable = false;
                        for (const TileCoord tileHere : world.store.tilesOf(map, TexelRect{x, y, 1, 1})) {
                            reachable = reachable || world.access.present(tileHere);
                            if (reachable || !makes || map.kind == MapKind::Hole) continue;
                            // an absent tile is made by a change inside it, or on the first row and column its cell holds
                            const TexelRect own = world.store.tileRect(map, tileHere);
                            reachable = TexelRect{own.x, own.y, period, period}.contains(TexelRect{x, y, 1, 1}) && world.store.canCreate(tileHere, nullptr);
                        }
                        if (walked[static_cast<size_t>(y - rect.y) * rect.w + (x - rect.x)] != (reachable ? 1 : 0)) wrong++;
                    }
                }
                EXPECT_EQ(wrong, 0) << "map kind " << static_cast<int>(map.kind) << ", makes " << makes << ", rect " << rect.w << " x " << rect.h;
            }
        }
    }
}

// #1660: an op without a shape is about the World's tiles, not the 131,073 samples a side they can be in
TEST(TiledMapStore, AnOpWithoutAShapeEditsTheTilesThereAre) {
    Op raise;
    raise.type = OpType::Raise;
    raise.delta = 2.0f;
    Op smooth;
    smooth.type = OpType::Smooth;
    Op erode;
    erode.type = OpType::Erode;
    erode.droplets = 50;
    Op flat;
    flat.type = OpType::SetHeight;
    flat.height = 3.0f;
    for (const Op& op : {raise, smooth, erode, flat}) {
        SparseWorld world;
        const int64_t texels = texelsThereAre(world.store, world.access, TILED_MAP_STORE_HEIGHT);
        OpOptions dry;
        dry.dryRun = true;
        const TerrainOpResult preview = world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&op, 1), dry); });
        ASSERT_TRUE(preview.ok) << preview.error;
        const TerrainOpResult result = world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&op, 1)); });
        ASSERT_TRUE(result.ok) << result.error;
        EXPECT_GT(result.ops[0].changedTexels, 0);
        EXPECT_LE(result.ops[0].changedTexels, texels);
        EXPECT_EQ(preview.ops[0].changedTexels, result.ops[0].changedTexels);
        EXPECT_EQ(result.tilesCreated, 0);
        EXPECT_EQ(world.access.count(), 3u) << "no shape names no place to make a tile at";
        for (const TileCoord tile : world.access.coords()) EXPECT_EQ(world.store.seamErrors(tile, false), 0);
    }
    // every sample of every tile, the border an absent neighbour would share included
    SparseWorld world;
    ASSERT_TRUE(world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&flat, 1)); }).ok);
    const uint16_t wanted = static_cast<uint16_t>(quantizeChannel(3.0f / 16.0f, 16));
    for (const TileCoord tile : world.access.coords()) {
        for (const uint16_t sample : readSamples(world.store, world.store.tileRect(TILED_MAP_STORE_HEIGHT, tile))) ASSERT_EQ(sample, wanted);
    }
    // and a World with no tile has nothing to edit
    TiledMapStoreWorld empty;
    const TerrainOpResult nothing = applyOps(empty.store, std::span<const Op>(&flat, 1));
    EXPECT_TRUE(nothing.ok) << nothing.error;
    EXPECT_EQ(empty.access.count(), 0u);
}

// With Auto Add Tiles off an editor's op says which absent tiles its shape reached; a game's op does not
TEST(TiledMapStore, AnOpSaysWhichTilesItLeftOut) {
    SparseWorld world(false);
    world.store.options().tellLeftOut = true;
    world.access.add(TileCoord(0, 1), fixtureTile(world.lattice, TileCoord(0, 1)));
    world.store.syncGutters(TileCoord(0, 1));
    Op op;
    op.type = OpType::Raise;
    op.delta = 2.0f;
    op.shape.type = ShapeType::Circle;
    const auto run = [&](float x, float z, float radius) {
        op.shape.center = Vector2(x, z);
        op.shape.radius = radius;
        return applyOps(world.store, std::span<const Op>(&op, 1), OpOptions());
    };
    const auto leftOut = [](const TerrainOpResult& result) { return result.ops.empty() ? size_t(0) : result.ops.front().leftOut.size(); };

    const TerrainOpResult across = run(96.0f, 64.0f, 6.0f);
    EXPECT_TRUE(across.ok) << across.error;
    EXPECT_EQ(leftOut(across), 1u);
    EXPECT_TRUE(across.hasWarning("tiles_left_out"));
    // its box reaches (1, 1), the circle does not
    const TerrainOpResult beside = run(58.0f, 58.0f, 7.0f);
    EXPECT_TRUE(beside.ok) << beside.error;
    EXPECT_EQ(leftOut(beside), 0u);
    EXPECT_FALSE(beside.hasWarning("tiles_left_out"));
    // a brush under a texel
    for (const float radius : {6.0f, 0.01f}) {
        SCOPED_TRACE(radius);
        const TerrainOpResult wholly = run(96.3f, 96.3f, radius);
        EXPECT_FALSE(wholly.ok);
        ASSERT_EQ(wholly.errors.size(), 1u);
        EXPECT_TRUE(wholly.errors.front().outside);
        EXPECT_EQ(wholly.errors.front().leftOut.size(), 1u);
        EXPECT_NE(wholly.error.find("Auto Add Tiles is off"), std::string::npos) << wholly.error;
    }
    EXPECT_FALSE(world.access.present(TileCoord(1, 1)));

    op.type = OpType::CutHoles;
    EXPECT_FALSE(run(96.0f, 64.0f, 6.0f).hasWarning("tiles_left_out")) << "there is no ground to open there";
    op.type = OpType::Raise;
    world.store.options().tellLeftOut = false;
    const TerrainOpResult played = run(96.0f, 96.0f, 6.0f);
    EXPECT_TRUE(played.ok) << played.error;
    EXPECT_FALSE(played.hasWarning("tiles_left_out"));
}

// #1660: a shape far larger than the World costs the tiles there are, where the edit makes none
TEST(TiledMapStore, AShapeLargerThanTheWorldCostsItsTiles) {
    SparseWorld world(false);
    Op raise = tiledMapStoreCircle(OpType::Raise, 0.0f, 0.0f, 20000.0f);
    raise.shape.falloff = Falloff::Constant;
    raise.delta = 1.0f;
    OpOptions dry;
    dry.dryRun = true;
    const TerrainOpResult result = world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&raise, 1), dry); });
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.ops[0].changedTexels, texelsThereAre(world.store, world.access, TILED_MAP_STORE_HEIGHT));
}

// #1660: what would still hold too much is refused with nothing read, and the text says what to do
TEST(TiledMapStore, AnEditThatHoldsTooMuchIsRefusedFirst) {
    SparseWorld world;
    OpOptions options;
    Op raise;
    raise.type = OpType::Raise;
    raise.delta = 1.0f;
    // the two tiles side by side share a border, which counts once: 3 tiles of 65 x 65 less those 65
    options.worldEditBytes = (3 * 65 * 65 - 65) * 8;
    options.dryRun = true;
    EXPECT_TRUE(world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&raise, 1), options); }).ok);
    world.access.asked = 0;
    options.worldEditBytes--;
    for (const bool dry : {true, false}) {
        options.dryRun = dry;
        const TerrainOpResult refused = applyOps(world.store, std::span<const Op>(&raise, 1), options);
        EXPECT_FALSE(refused.ok);
        EXPECT_NE(refused.error.find(" MB"), std::string::npos) << refused.error;
        EXPECT_NE(refused.error.find("smaller shape"), std::string::npos) << refused.error;
    }
    EXPECT_EQ(world.access.asked, 0) << "refused before a tile is read";
    // ops over the same tiles hold them once
    options.dryRun = true;
    options.worldEditBytes++;
    const std::vector<Op> twice = {raise, raise};
    EXPECT_TRUE(applyOps(world.store, twice, options).ok);
    // a long stroke is what it passes over, not its box: 8 tiles along a diagonal, not 64
    Op stroke;
    stroke.type = OpType::Raise;
    stroke.strength = 1.0f;
    stroke.shape.type = ShapeType::Stroke;
    stroke.shape.radius = 4.0f;
    stroke.shape.spacing = 32.0f;
    stroke.shape.points = {Vector2(8.0f, 8.0f), Vector2(500.0f, 500.0f)};
    options.worldEditBytes = 40ull * 65 * 65 * 8;
    const TerrainOpResult drawn = applyOps(world.store, std::span<const Op>(&stroke, 1), options);
    EXPECT_TRUE(drawn.ok) << drawn.error;
}

// #1660: the hash of a World's map is its tiles', and another tile or another sample is another hash
TEST(TiledMapStore, HashReadsTheTilesThereAre) {
    SparseWorld world, same;
    const uint64_t before = world.access.limited([&]() { return mapHash(world.store, TILED_MAP_STORE_HEIGHT); });
    EXPECT_EQ(mapHash(same.store, TILED_MAP_STORE_HEIGHT), before);
    const TexelRect far = world.store.tileRect(TILED_MAP_STORE_HEIGHT, TileCoord(3, 2));
    const std::vector<float> one(1, 0.9f);
    ASSERT_TRUE(world.store.write(TILED_MAP_STORE_HEIGHT, TexelRect{far.right() - 1, far.bottom() - 1, 1, 1}, one).ok);
    EXPECT_NE(mapHash(world.store, TILED_MAP_STORE_HEIGHT), before) << "the last sample of the last tile counts";
    ASSERT_TRUE(same.store.addTile(TileCoord(2, 2)));
    EXPECT_NE(mapHash(same.store, TILED_MAP_STORE_HEIGHT), before);
}

// #1660: a World's first hole and its first painted layer make a map, which is its tiles' too: on its own
// lattice, and never as large as the World's
TEST(TiledMapStore, TheFirstHoleAndLayerOfAWorld) {
    const MapId hole{MapKind::Hole, 0}, blend{MapKind::Blend, 0};
    const auto cutAt = [&](SparseWorld& world, float x, float z) {
        const Op cut = tiledMapStoreCircle(OpType::CutHoles, x, z, 5.0f);
        OpOptions dry;
        dry.dryRun = true;
        const TerrainOpResult preview = world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&cut, 1), dry); });
        EXPECT_TRUE(preview.ok) << preview.error;
        EXPECT_EQ(preview.createdMaps, std::vector<MapId>{hole});
        EXPECT_FALSE(world.maps.hasHoles) << "a dry run makes nothing";
        const TerrainOpResult result = world.access.limited([&]() { return applyOps(world.store, std::span<const Op>(&cut, 1)); });
        EXPECT_TRUE(result.ok) << result.error;
        EXPECT_TRUE(world.maps.hasHoles);
        EXPECT_EQ(preview.ops[0].collisionSamplesOpen, result.ops[0].collisionSamplesOpen);
        return result.ops.empty() ? OpEntry() : result.ops[0];
    };
    SparseWorld middle, border, edge;
    const OpEntry inOneTile = cutAt(middle, 32.0f, 32.0f);
    const OpEntry acrossTwo = cutAt(border, 64.0f, 32.0f);
    const OpEntry overTheEdge = cutAt(edge, 32.0f, 0.0f);
    EXPECT_GT(inOneTile.holeTexels, 60);
    EXPECT_GT(inOneTile.collisionSamplesOpen, 20);
    EXPECT_EQ(acrossTwo.holeTexels, inOneTile.holeTexels) << "the same circle over the border of two tiles";
    EXPECT_EQ(acrossTwo.collisionSamplesOpen, inOneTile.collisionSamplesOpen);
    EXPECT_LT(overTheEdge.collisionSamplesOpen, inOneTile.collisionSamplesOpen) << "where the land ends there is none to open";
    EXPECT_EQ(edge.access.count(), 3u) << "a hole makes no tile";
    // the texels whose centres are in the circle, where the hole map has them
    const std::shared_ptr<const WorldTile> cut = middle.access.tile(TileCoord(0, 0));
    ASSERT_FALSE(cut->holes.empty());
    const int side = middle.lattice.holeSide();
    for (int z = 0; z < side; z++) {
        for (int x = 0; x < side; x++) {
            const float dx = (static_cast<float>(x) + 0.5f) * 64.0f / static_cast<float>(side) - 32.0f;
            const float dz = (static_cast<float>(z) + 0.5f) * 64.0f / static_cast<float>(side) - 32.0f;
            ASSERT_EQ(cut->holes.texel(x, z)[0] < 128, dx * dx + dz * dz <= 25.0f) << x << ", " << z;
        }
    }

    // the blend lattice is half the heights': the paint lands where the op says
    SparseWorld painted;
    Op paint = tiledMapStoreCircle(OpType::PaintLayer, 80.0f, 20.0f, 6.0f);
    paint.shape.falloff = Falloff::Constant;
    paint.layer = 1;
    const TerrainOpResult result = applyOps(painted.store, std::span<const Op>(&paint, 1));
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.createdMaps, std::vector<MapId>{blend});
    ASSERT_EQ(painted.maps.blendMaps, 1);
    EXPECT_EQ(painted.access.count(), 3u);
    std::vector<uint8_t> texel(4);
    const auto weightAt = [&](float x, float z) {
        const Vector2 at = painted.store.texelOfWorld(blend, x, z);
        EXPECT_TRUE(painted.store.readBytes(blend, TexelRect{static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y)), 1, 1}, texel));
        return static_cast<int>(*std::max_element(texel.begin(), texel.begin() + 3));
    };
    EXPECT_EQ(weightAt(80.0f, 20.0f), 255);
    EXPECT_EQ(weightAt(80.0f, 24.0f), 255);
    EXPECT_EQ(weightAt(80.0f, 28.0f), 0);
    EXPECT_EQ(weightAt(40.0f, 20.0f), 0);
}

}  // namespace TiledMapStoreTest_cpp
