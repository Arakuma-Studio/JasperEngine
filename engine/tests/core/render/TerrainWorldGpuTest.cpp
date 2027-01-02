// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A Terrain World drawn on the headless device (T4 R7-R13; AC6, AC8): its pages and overview from a
// cooked folder, with no crack at any residency and the overview covering the frame from its first.

#include "Engine.h"
#include "Scene.h"
#include "component/TerrainComponent.h"
#include "component/TerrainWorldComponent.h"
#include "device/Device.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Terrain.h"
#include "subsystem/FoliageSystem.h"
#include "component/MeshComponent.h"
#include "render/SystemRender.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrain/world/TerrainTileFormat.h"
#include "terrain/world/TerrainWorldData.h"

#include "AsyncReceipts.h"
#include "GpuEnvironment.h"
#include "HeadlessContext.h"
#include "Readback.h"
#include "TempDir.h"

#include "stb_image_write.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <vector>

namespace TerrainWorldGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::terraincore;

namespace {

    constexpr int FRAME_WIDTH = 320;
    constexpr int FRAME_HEIGHT = 180;
    constexpr int TILE_QUADS = 64;
    constexpr float TERRAIN_WORLD_MAX_HEIGHT = 40.0f;

    // bumps that differ between LOD levels, so a missing skirt opens a visible gap
    uint16_t bumpySample(int sx, int sz) {
        const double value = 0.45 + 0.2 * std::sin(sx * 0.21) * std::cos(sz * 0.17) + 0.15 * std::sin((sx - sz) * 0.53);
        return static_cast<uint16_t>(std::lround(std::fmin(std::fmax(value, 0.0), 1.0) * 65535.0));
    }

    void terrainWorldWriteBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    using WorldColour = std::array<float, 4>;
    constexpr WorldColour WORLD_TILE_GREEN = {0.35f, 0.6f, 0.3f, 1.0f};

    // A cooked world (world.bin, overview.jtile, tiles), as an export writes it; raw sections. colour is
    // the tiles' macro colour, which the overview draws with. painted: each tile's low X half is the first
    // layer's, the other half the second's
    void writeWorld(const std::filesystem::path& folder, int low, int high, bool density = false, const WorldColour& colour = WORLD_TILE_GREEN,
                    bool painted = false) {
        WorldManifest manifest;
        manifest.guid = "7d3a1b2c4e5f60718293a4b5c6d7e8f9";
        manifest.lattice.tileQuads = TILE_QUADS;
        manifest.lattice.spacing = 1.0f;
        manifest.maps.maxHeight = TERRAIN_WORLD_MAX_HEIGHT;
        manifest.maps.densityMaps = density ? 1 : 0;
        manifest.maps.blendMaps = painted ? 1 : 0;
        WorldOverview overview;
        initOverview(overview, manifest.lattice, TileCoord(low, low), TileCoord(high, high), 0);
        for (int z = low; z <= high; z++) {
            for (int x = low; x <= high; x++) {
                WorldTile tile;
                initTile(tile, manifest.lattice, TileCoord(x, z), 0);
                for (int j = 0; j < TILE_QUADS + 3; j++) {
                    for (int i = 0; i < TILE_QUADS + 3; i++) tile.setSample(i, j, bumpySample(x * TILE_QUADS + i - 1, z * TILE_QUADS + j - 1));
                }
                if (density) {
                    // T4 R27: a detail layer full everywhere
                    tile.density.resize(1);
                    tile.density[0].allocate(manifest.lattice.densitySide(), 1, 8, 255);
                }
                if (painted) {
                    const int side = manifest.lattice.blendSide();
                    tile.blend.resize(1);
                    tile.blend[0].allocate(side, 4, 8, 0);
                    for (int j = 0; j < side; j++) {
                        for (int i = 0; i < side; i++) {
                            uint8_t* texel = tile.blend[0].texel(i, j);
                            texel[i < side / 2 ? 0 : 1] = 255;
                            texel[3] = 255;
                        }
                    }
                }
                buildDerived(tile, manifest.lattice, colour, 0);
                std::vector<uint8_t> bytes;
                ASSERT_TRUE(encodeTile(tile, TileCodec{}, TileEncodeOptions{}, bytes));
                terrainWorldWriteBytes(folder / ("tiles/" + std::to_string(x) + "_" + std::to_string(z) + ".jtile"), bytes);
                setOverviewPatch(overview, tile);
                const TileMinMax whole = tileNodeMinMax(tile, manifest.lattice, manifest.lattice.tileLevel(), 0, 0);
                manifest.tiles.push_back(WorldTileInfo{TileCoord(x, z), whole.min, whole.max});
                manifest.skirtDepth = std::fmax(manifest.skirtDepth, tile.skirtDepth);
            }
        }
        std::vector<uint8_t> bytes;
        ASSERT_TRUE(encodeOverview(overview, manifest.lattice, TileCodec{}, 0, bytes, nullptr));
        terrainWorldWriteBytes(folder / "overview.jtile", bytes);
        encodeWorldBin(manifest, bytes);
        terrainWorldWriteBytes(folder / "world.bin", bytes);
    }

    class TerrainWorldGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Light sun{&scene};
        std::unique_ptr<Terrain> terrain;
        jasperengine::test::TempDir files;

        void SetUp() override {
            if (!jasperengine::test::GpuEnvironment::ensure()) GTEST_SKIP() << jasperengine::test::GpuEnvironment::unavailableReason();
            // magenta shows wherever the ground leaves a gap (AC8)
            scene.setBackgroundColor(1.0f, 0.0f, 1.0f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setFarClip(2000.0f);
            camera.activate();
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-0.4f, -1.0f, -0.3f);
            sun.setShadows(false);
            Engine::setScene(&scene);
        }

        void TearDown() override {
            Engine::removeScene(&scene);
        }

        void makeWorld(int low, int high, int poolSize, bool density = false, const WorldColour& colour = WORLD_TILE_GREEN, bool painted = false) {
            writeWorld(files.path() / "Island.terrainworld", low, high, density, colour, painted);
            terrain = std::make_unique<Terrain>(&scene);
            terrain->setColor(0.35f, 0.6f, 0.3f);
            TerrainWorldComponent world;
            world.worldData.path = (files.path() / "Island.terrainworld").generic_string();
            world.useCameraFocus = true;
            world.poolSize = poolSize;
            scene.addComponent<TerrainWorldComponent>(terrain->getEntity(), world);
        }

        TerrainWorldRuntime* runtime() {
            return scene.getComponent<TerrainComponent>(terrain->getEntity()).world;
        }

        // frames until the world is ready, its wanted tiles resident (when asked) and everything loaded
        bool settle(bool allResident) {
            jasperengine::test::GpuEnvironment::setView(FRAME_WIDTH, FRAME_HEIGHT, FRAME_WIDTH, FRAME_HEIGHT, Scaling::STRETCH);
            Scene* current = &scene;
            const auto ready = [this, current, allResident]() {
                TerrainWorldRuntime* world = runtime();
                if (!world || !world->isReady() || !current->getSystem<RenderSystem>()->isAllLoaded()) return false;
                if (!allResident) return true;
                const TerrainWorldStats stats = world->stats();
                return stats.queue == 0 && stats.inFlight == 0 && stats.states[static_cast<int>(TileState::CpuReady)] == 0;
            };
            const bool done = jasperengine::test::GpuEnvironment::runFrames(ready, 900);
            jasperengine::test::GpuEnvironment::drawFrames(3);
            return done && ready();
        }

        std::vector<uint8_t> pixels() {
            std::vector<uint8_t> rgba;
            jasperengine::test::readTexture(jasperengine::test::GpuEnvironment::target().getRender().getColorTexture(), FRAME_WIDTH, FRAME_HEIGHT, rgba);
            return rgba;
        }

        int magentaPixels() {
            std::vector<uint8_t> rgba;
            if (!jasperengine::test::readTexture(jasperengine::test::GpuEnvironment::target().getRender().getColorTexture(), FRAME_WIDTH, FRAME_HEIGHT, rgba)) {
                return -1;
            }
            int count = 0;
            for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
                if (rgba[i] > 200 && rgba[i + 1] < 60 && rgba[i + 2] > 200) count++;
            }
            return count;
        }

        // looking down over the 4-tile corner at the origin, ground filling the frame
        void lookDown(float x, float z, float height) {
            camera.setPosition(x + 0.5f, height, z + 30.0f);
            camera.setTarget(x, 0.0f, z);
        }
    };

}

TEST_F(TerrainWorldGpu, OverviewFirstFrame) {
    makeWorld(-3, 2, 0);
    lookDown(0.0f, 0.0f, 120.0f);
    // A pool size of zero selects the platform default. Freeze before the first
    // pump so that resident pages cannot hide a missing overview (R10).
    TerrainWorldRuntime* world = scene.getSystem<TerrainWorldSystem>()->ensureRuntime(terrain->getEntity());
    ASSERT_NE(world, nullptr);
    world->setFrozen(true);
    ASSERT_TRUE(settle(false));
    ASSERT_EQ(runtime()->tiles().stats().residentPages, 0);
    EXPECT_EQ(magentaPixels(), 0);
    EXPECT_TRUE(runtime()->isReady());
}

TEST_F(TerrainWorldGpu, NoCracksAnyResidency) {
    makeWorld(-2, 1, 0);
    lookDown(0.0f, 0.0f, 70.0f);
    // all resident: near tiles meet near tiles
    ASSERT_TRUE(settle(true));
    EXPECT_GT(runtime()->stats().states[static_cast<int>(TileState::Resident)], 0);
    EXPECT_EQ(magentaPixels(), 0) << "all resident";
    // one page: near tiles meet the overview on every side
    scene.getComponent<TerrainWorldComponent>(terrain->getEntity()).poolSize = 1;
    jasperengine::test::GpuEnvironment::drawFrames(20);
    EXPECT_LE(runtime()->stats().states[static_cast<int>(TileState::Resident)], 1);
    EXPECT_EQ(magentaPixels(), 0) << "one resident page";
}

TEST_F(TerrainWorldGpu, DrawsAtTheWorldsLimit) {
    // R6, D13: the same world far from the origin draws the same, with no crack
    makeWorld(200, 203, 0);
    const float origin = 200.0f * TILE_QUADS + 2.0f * TILE_QUADS;
    lookDown(origin, origin, 70.0f);
    ASSERT_TRUE(settle(true));
    EXPECT_EQ(magentaPixels(), 0);
}

TEST_F(TerrainWorldGpu, CastsShadowsAsAStaticCaster) {
    // a World has no node tree: the shadow passes draw its selection, whichever cut a caster takes
    makeWorld(-2, 1, 0);
    scene.getComponent<MeshComponent>(terrain->getEntity()).staticShadowCaster = true;
    sun.setShadows(true);
    lookDown(0.0f, 0.0f, 70.0f);
    ASSERT_TRUE(settle(true));
    EXPECT_EQ(magentaPixels(), 0);
    EXPECT_GT(runtime()->stats().draws[0][1], 0) << "the shadow passes drew the world";
}

TEST_F(TerrainWorldGpu, PaintedTilesShowEachLayerWhereItIsPainted) {
    // plain colour layers and no base texture, so the mesh has no UV set: the fragment stage's terrain
    // coordinates were then never written (#1620), and every pixel read one texel of its tile's blend map
    makeWorld(-1, 1, 0, false, WORLD_TILE_GREEN, true);
    const uint8_t colours[2][3] = {{220, 30, 30}, {30, 30, 220}};
    for (int l = 0; l < 2; l++) {
        std::vector<uint8_t> texels(static_cast<size_t>(8) * 8 * 4, 255);
        for (size_t i = 0; i < texels.size(); i += 4) std::copy_n(colours[l], 3, &texels[i]);
        const std::string path = (files.path() / ("layer" + std::to_string(l) + ".png")).generic_string();
        ASSERT_TRUE(stbi_write_png(path.c_str(), 8, 8, 4, texels.data(), 8 * 4));
        terrain->setTextureLayer(l, path);
    }
    // over the middle of tile (0, 0), its paint's border down the middle of the frame, and only that tile in it
    lookDown(TILE_QUADS * 0.5f, TILE_QUADS * 0.5f, 40.0f);
    ASSERT_TRUE(settle(true));
    const std::vector<uint8_t> frame = pixels();
    ASSERT_EQ(frame.size(), static_cast<size_t>(FRAME_WIDTH) * FRAME_HEIGHT * 4);
    // the share of a band of columns round the frame's middle row where the layer's channel leads
    const auto share = [&frame](int columnFrom, int columnTo, int channel) {
        int leads = 0, count = 0;
        for (int y = FRAME_HEIGHT / 2 - 20; y < FRAME_HEIGHT / 2 + 20; y++) {
            for (int x = columnFrom; x < columnTo; x++) {
                const uint8_t* at = &frame[(static_cast<size_t>(y) * FRAME_WIDTH + x) * 4];
                leads += at[channel] > at[2 - channel] + 20 ? 1 : 0;
                count++;
            }
        }
        return static_cast<double>(leads) / count;
    };
    const int middle = FRAME_WIDTH / 2;
    EXPECT_GT(share(middle - 60, middle - 20, 0), 0.99) << "the red layer, left of the border";
    EXPECT_GT(share(middle + 20, middle + 60, 2), 0.99) << "the blue layer, right of it";
    EXPECT_EQ(magentaPixels(), 0);
}

TEST_F(TerrainWorldGpu, TilesStreamInWithTheLayersThatAreThere) {
    // #1365: the layers load on a job, and the ground is not drawn before them. They are the Terrain's, one
    // array for every tile: a tile that comes in, or takes the overview's place, waits for no layer
    makeWorld(-3, 2, 4, false, WORLD_TILE_GREEN, true);
    const uint8_t colours[2][3] = {{220, 30, 30}, {30, 30, 220}};
    for (int l = 0; l < 2; l++) {
        std::vector<uint8_t> texels(static_cast<size_t>(8) * 8 * 4, 255);
        for (size_t i = 0; i < texels.size(); i += 4) std::copy_n(colours[l], 3, &texels[i]);
        const std::string path = (files.path() / ("streamed" + std::to_string(l) + ".png")).generic_string();
        ASSERT_TRUE(stbi_write_png(path.c_str(), 8, 8, 4, texels.data(), 8 * 4));
        terrain->setTextureLayer(l, path);
    }
    struct LayerReads {
        std::shared_ptr<std::atomic<int>> count = std::make_shared<std::atomic<int>>(0);
        LayerReads() {
            jasperengine::test::setTextureDecodeHook([count = count](const std::string& path) {
                if (path.find("streamed") != std::string::npos) ++*count;
            });
        }
        ~LayerReads() { jasperengine::test::setTextureDecodeHook(nullptr); }
    } reads;
    // four pages are all there is room for: the tiles round them draw from the overview
    const auto pagesFull = [this]() {
        TerrainWorldRuntime* world = runtime();
        if (!world || !world->isReady() || !scene.getSystem<RenderSystem>()->isAllLoaded()) return false;
        const TerrainWorldStats stats = world->stats();
        return stats.inFlight == 0 && stats.states[static_cast<int>(TileState::Resident)] == 4;
    };
    jasperengine::test::GpuEnvironment::setView(FRAME_WIDTH, FRAME_HEIGHT, FRAME_WIDTH, FRAME_HEIGHT, Scaling::STRETCH);
    lookDown(-2.0f * TILE_QUADS, -2.0f * TILE_QUADS, 60.0f);
    ASSERT_TRUE(jasperengine::test::GpuEnvironment::runFrames(pagesFull, 900));
    jasperengine::test::GpuEnvironment::drawFrames(3);
    const int readAtStart = *reads.count;
    ASSERT_GT(readAtStart, 0) << "the hook saw no layer, so the rest proves nothing";
    const int tilesAtStart = runtime()->tiles().stats().loaded;

    int frames = 0, holes = 0, worst = 0, unloaded = 0;
    // true when the middle of the frame is a page: painted, where the overview has the tiles' macro colour, green
    const auto drawOne = [&]() {
        jasperengine::test::GpuEnvironment::drawFrames(1);
        const int gap = magentaPixels();
        frames++;
        // (one pixel is the software renderer's: llvmpipe leaves one open now and then, about one frame in a
        // thousand here, on an edge two triangles of one grid share, with no LOD change or border near it)
        holes += gap > 1;
        worst = std::max(worst, gap);
        unloaded += !scene.getComponent<MeshComponent>(terrain->getEntity()).loaded;
        const std::vector<uint8_t> frame = pixels();
        int green = 0;
        for (int y = FRAME_HEIGHT / 2 - 10; y < FRAME_HEIGHT / 2 + 10; y++) {
            for (int x = FRAME_WIDTH / 2 - 10; x < FRAME_WIDTH / 2 + 10; x++) {
                const uint8_t* at = &frame[(static_cast<size_t>(y) * FRAME_WIDTH + x) * 4];
                green += at[1] > at[0] && at[1] > at[2];
            }
        }
        return green == 0;
    };
    EXPECT_TRUE(drawOne());
    // to tiles that are not in memory: the overview stands in, then the pages take its place
    lookDown(1.25f * TILE_QUADS, 1.25f * TILE_QUADS, 60.0f);
    EXPECT_FALSE(drawOne()) << "no stand-in was there to be replaced";
    bool page = false;
    for (int i = 0; i < 2000 && !page; i++) page = drawOne();
    EXPECT_TRUE(page) << "no page came";
    // and back over the tiles between, frame by frame
    for (int step = 1; step <= 40; step++) {
        const float at = (1.25f - step * 3.0f / 40.0f) * TILE_QUADS;
        lookDown(at, at, 60.0f);
        drawOne();
    }
    EXPECT_EQ(holes, 0) << "of " << frames << " frames; the largest gap has " << worst << " pixels";
    EXPECT_EQ(unloaded, 0) << "the ground left the frame";
    EXPECT_GT(runtime()->tiles().stats().loaded, tilesAtStart) << "no tile streamed in";
    EXPECT_EQ(*reads.count, readAtStart) << "a tile read the layers again";
}

TEST_F(TerrainWorldGpu, FoliageDrawsOnResidentTiles) {
    // T4 R27: a detail layer on the World's Terrain grows on its resident tiles, drawn from each tile's
    // region, in front of the ground it stands on
    makeWorld(-2, 1, 0, true);
    const std::filesystem::path mesh = files.path() / "blade.obj";
    {
        std::ofstream out(mesh);
        out << "v -0.6 0 0\nv 0.6 0 0\nv 0.6 3 0\nv -0.6 3 0\nv 0 0 -0.6\nv 0 0 0.6\nv 0 3 0.6\nv 0 3 -0.6\nvn 0 0 1\nvn 1 0 0\n"
               "f 1//1 2//1 3//1\nf 1//1 3//1 4//1\nf 5//2 6//2 7//2\nf 5//2 7//2 8//2\n";
    }
    TerrainFoliageLayer layer;
    layer.meshPath = AssetRef(mesh.generic_string());
    layer.density = 0.4f;
    layer.maxSlope = 90.0f;
    layer.drawDistance = 120.0f;
    layer.seed = 3;
    scene.getComponent<TerrainComponent>(terrain->getEntity()).foliageLayers.push_back(layer);
    lookDown(0.0f, 0.0f, 40.0f);
    ASSERT_TRUE(settle(true));
    FoliageSystem* foliage = scene.getSystem<FoliageSystem>().get();
    const auto grown = [foliage]() { return !foliage->hasPendingUpdates(); };
    ASSERT_TRUE(jasperengine::test::GpuEnvironment::runFrames(grown, 900));
    jasperengine::test::GpuEnvironment::drawFrames(3);
    const Entity world = terrain->getEntity();
    EXPECT_GT(foliage->getRegionCount(world), 0u);
    EXPECT_GT(foliage->getStats(world).detailVisible, 0u) << "the main view drew the tiles' details";
    EXPECT_GT(foliage->getStats(world).draws, 0u);
    const std::vector<uint8_t> with = pixels();

    // the same frame with the layer's density at nothing: the ground alone
    scene.getComponent<TerrainComponent>(terrain->getEntity()).foliageLayers[0].density = 0.0f;
    const auto cleared = [foliage, world]() { return !foliage->hasPendingUpdates() && foliage->getInstanceCount(world, 0) == 0; };
    ASSERT_TRUE(jasperengine::test::GpuEnvironment::runFrames(cleared, 900));
    jasperengine::test::GpuEnvironment::drawFrames(3);
    const std::vector<uint8_t> without = pixels();
    ASSERT_EQ(with.size(), without.size());
    ASSERT_FALSE(with.empty());
    int changed = 0;
    for (size_t i = 0; i + 3 < with.size(); i += 4) {
        if (std::abs(static_cast<int>(with[i]) - static_cast<int>(without[i])) + std::abs(static_cast<int>(with[i + 1]) - static_cast<int>(without[i + 1])) +
                std::abs(static_cast<int>(with[i + 2]) - static_cast<int>(without[i + 2])) > 24) {
            changed++;
        }
    }
    EXPECT_GT(changed, 200) << "the details show over the ground";
    EXPECT_EQ(magentaPixels(), 0);
}

TEST_F(TerrainWorldGpu, DrawsPagesUploadedWithNoPumpBetweenFrames) {
    // D9: frames closer than the pump's 1 ms dedupe run no pump. Pages uploaded in one of them draw from
    // the next frame all the same. The pump is held, and each frame here pumps or not as told
    struct Release {
        ~Release() { TerrainWorldSystem::setPumpHeldForTesting(false); }
    } release;
    // one page, and a red overview so that the tiles it draws show apart from the pages
    makeWorld(-1, 0, 1, false, WorldColour{0.9f, 0.1f, 0.1f, 1.0f});
    lookDown(0.0f, 0.0f, 70.0f);
    jasperengine::test::GpuEnvironment::setView(FRAME_WIDTH, FRAME_HEIGHT, FRAME_WIDTH, FRAME_HEIGHT, Scaling::STRETCH);
    TerrainWorldSystem* worlds = scene.getSystem<TerrainWorldSystem>().get();
    const auto frame = [worlds](bool pumped) {
        if (pumped) worlds->pump(Engine::getRealtimeSinceStartup());
        Engine::systemDraw();
    };
    const auto onePage = [this]() {
        TerrainWorldRuntime* world = runtime();
        if (!world || !world->isReady() || !scene.getSystem<RenderSystem>()->isAllLoaded() || !SystemRender::isGpuCreationIdle()) return false;
        const MeshComponent& mesh = scene.getComponent<MeshComponent>(terrain->getEntity());
        if (mesh.needReload || mesh.needVariantReload) return false;
        const TerrainWorldStats stats = world->stats();
        return stats.queue == 0 && stats.inFlight == 0 && stats.states[static_cast<int>(TileState::Resident)] == 1 &&
               stats.states[static_cast<int>(TileState::CpuReady)] > 0;
    };
    // Let the world stream until one page is resident and the rest wait in memory.
    ASSERT_TRUE(jasperengine::test::GpuEnvironment::runFrames(onePage, 900)) << "one page never came up with the rest in memory";
    TerrainWorldSystem::setPumpHeldForTesting(true);
    for (int i = 0; i < 3; i++) frame(true);
    const std::vector<uint8_t> before = pixels();

    // room for every page, set as the pump would, then frames with no pump: they upload the pages
    TerrainWorldComponent& component = scene.getComponent<TerrainWorldComponent>(terrain->getEntity());
    component.poolSize = 4;
    runtime()->applySettings(component.poolSize, component.lodDistance, component.uploadBudget, terrainWorldPlatformBudget().nearTiles);
    for (int i = 0; i < 4; i++) frame(false);
    // (the streamer's own count: the runtime's stats are a snapshot the pump takes)
    EXPECT_GT(runtime()->tiles().stats().residentPages, 1) << "the frames with no pump uploaded pages";
    const std::vector<uint8_t> held = pixels();

    // the same view once pumps run again
    for (int i = 0; i < 4; i++) frame(true);
    const std::vector<uint8_t> pumped = pixels();
    ASSERT_EQ(before.size(), pumped.size());
    ASSERT_EQ(held.size(), pumped.size());
    ASSERT_FALSE(pumped.empty());
    const auto differing = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        int count = 0;
        for (size_t i = 0; i + 3 < a.size(); i += 4) {
            const int diff = std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]);
            if (diff > 24) count++;
        }
        return count;
    };
    EXPECT_GT(differing(before, pumped), 200) << "the pages draw apart from the overview";
    EXPECT_EQ(differing(held, pumped), 0) << "the frames after the uploads drew the pages with no pump";
    EXPECT_EQ(magentaPixels(), 0);
}

// A low-memory warning frees tiles kept for a way back and changes no pixel, not even where the camera is no
// focus. Red before: a Terrain World kept them all
TEST_F(TerrainWorldGpu, ALowMemoryWarningChangesNoPixel) {
    // at the start too: the count below is this test's own
    struct Reset {
        Reset() { Device::resetSession(); }
        ~Reset() { Device::resetSession(); }
    } reset;
    // a red overview shows any tile that lost its page
    makeWorld(-6, 5, 0, false, WorldColour{0.9f, 0.1f, 0.1f, 1.0f});
    // few tiles a place, so the pool holds all three places; the focus moves apart from the camera, and with
    // no speed: what a speed asks for ahead can stay in memory with no page, and settle waits for none
    TerrainWorldComponent& world = scene.getComponent<TerrainWorldComponent>(terrain->getEntity());
    world.lodDistance = 0.5f;
    world.useCameraFocus = false;
    lookDown(224.0f, 224.0f, 50.0f);
    TerrainWorldRuntime* streaming = scene.getSystem<TerrainWorldSystem>()->ensureRuntime(terrain->getEntity());
    ASSERT_NE(streaming, nullptr);
    const int focus = streaming->addFocus(0.0f, 0.0f);
    ASSERT_GT(focus, 0);
    ASSERT_TRUE(settle(true));
    // the world hears of a moved focus at its next pump: until then settle finds the last place settled
    const auto moveFocus = [&](float x, float z) {
        const TileCoord own(tileOfLocal(x, TILE_QUADS), tileOfLocal(z, TILE_QUADS));
        return streaming->setFocus(focus, x, z) &&
               jasperengine::test::GpuEnvironment::runFrames([&]() { return streaming->tiles().state(own) == TileState::Resident; }, 900) && settle(true);
    };
    ASSERT_TRUE(moveFocus(224.0f, 224.0f));
    // the camera draws on where it is, and only another corner is wanted
    ASSERT_TRUE(moveFocus(224.0f, -224.0f));
    ASSERT_EQ(runtime()->tiles().state(TileCoord(3, 3)), TileState::Resident);
    ASSERT_FALSE(runtime()->tiles().wanted(TileCoord(3, 3)));
    ASSERT_EQ(runtime()->tiles().state(TileCoord(0, 0)), TileState::Resident);
    const int pages = runtime()->tiles().stats().residentPages;
    const uint64_t cap = runtime()->tiles().budgets().gpuCapBytes;
    const std::vector<uint8_t> before = pixels();
    ASSERT_FALSE(before.empty());

    Device::reportLowMemory();
    jasperengine::test::GpuEnvironment::drawFrames(1);
    ASSERT_EQ(Device::getLowMemoryCount(), 1);
    // the engine's own pump skips frames less than 1 ms apart, and these can be
    scene.getSystem<TerrainWorldSystem>()->pump(Engine::getRealtimeSinceStartup());
    jasperengine::test::GpuEnvironment::drawFrames(3);
    EXPECT_LT(runtime()->tiles().stats().residentPages, pages);
    EXPECT_EQ(runtime()->tiles().state(TileCoord(0, 0)), TileState::Cold) << "kept for a way back";
    EXPECT_EQ(runtime()->tiles().state(TileCoord(3, 3)), TileState::Resident) << "drawn, though no focus wants it";
    EXPECT_EQ(pixels(), before);
    EXPECT_EQ(runtime()->tiles().budgets().gpuCapBytes, cap);
}

}  // namespace TerrainWorldGpuTest_cpp
