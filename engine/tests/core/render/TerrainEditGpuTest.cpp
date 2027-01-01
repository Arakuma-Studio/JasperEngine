// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T1 DC9, R43, R45 (AC35, AC36): an edited terrain map takes the squares that changed, and what is
// drawn after an edit is what a fresh load of the edited map draws. glcore and Vulkan.

#include "Engine.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Terrain.h"
#include "object/TerrainEdit.h"
#include "pool/TexturePool.h"
#include "render/SystemRender.h"
#include "render/TextureRender.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"
#include "terrain/TerrainOps.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"
#include "texture/TexturePrepare.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TempDir.h"
#include "sokol/SokolSystem.h"

#include "stb_image_write.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace TerrainEditGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // its centre is the corner of four of the squares an upload takes (TerrainDirtyBlocks)
    constexpr int EDIT_GPU_MAP = 129;

    // a 16 x 16 PNG of one colour (the terrain's layers and blend map: it draws only with them)
    std::string editGpuPng(TempDir& dir, const std::string& name, uint8_t r, uint8_t g, uint8_t b){
        std::vector<uint8_t> pixels(16 * 16 * 4);
        for (size_t i = 0; i < pixels.size(); i += 4){
            pixels[i] = r;
            pixels[i + 1] = g;
            pixels[i + 2] = b;
            pixels[i + 3] = 255;
        }
        const std::string path = dir.file(name + ".png").generic_string();
        stbi_write_png(path.c_str(), 16, 16, 4, pixels.data(), 16 * 4);
        return path;
    }

    std::vector<uint8_t> editGpuTarget(){
        Framebuffer& target = GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
        return rgba;
    }

    double editGpuDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
        if (a.size() != b.size() || a.empty())
            return 255.0;
        double sum = 0.0;
        for (size_t i = 0; i < a.size(); i += 4){
            int largest = 0;
            for (int c = 0; c < 3; c++)
                largest = std::max(largest, std::abs((int)a[i + c] - (int)b[i + c]));
            sum += largest;
        }
        return sum / (double)(a.size() / 4);
    }

    // a terrain under a camera looking down at it, its height map from these 16-bit texels
    struct EditGpuStage {
        Scene scene;
        Camera camera{&scene};
        // a low sun: a raised patch shades unlike the flat ground (seen from above, its outline
        // alone would not change the image)
        Light sun{&scene};
        std::shared_ptr<Terrain> terrain;

        EditGpuStage(TempDir& dir, const std::string& id, const std::vector<uint16_t>& heights){
            scene.setBackgroundColor(0.1f, 0.1f, 0.12f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 5.0f, 4.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-1.0f, -0.4f, -0.2f);
            Engine::setScene(&scene);
            terrain = std::make_shared<Terrain>(&scene);
            terrain->setSize(8.0f);
            terrain->setMaxHeight(3.0f);
            // lit layers, so a raised surface shades differently from a flat one
            terrain->setBlendMap(editGpuPng(dir, "blend", 255, 0, 0));
            terrain->setTextureLayer(0, editGpuPng(dir, "red", 230, 40, 30));
            terrain->setTextureLayer(1, editGpuPng(dir, "blue", 30, 60, 230));
            TerrainComponent& component = terrain->getComponent<TerrainComponent>();
            const size_t bytes = heights.size() * 2;
            void* raw = std::malloc(bytes);
            std::memcpy(raw, heights.data(), bytes);
            const int side = (int)std::lround(std::sqrt((double)heights.size()));
            TextureData data(side, side, (unsigned int)bytes, ColorFormat::RED16, 1, raw);
            data.setDataOwned(false);
            component.heightMap.setData(id, data);
            component.heightMap.getData().setDataOwned(true);
            component.heightMap.setReleaseDataAfterLoad(false);
        }

        ~EditGpuStage(){
            Engine::removeScene(&scene);
        }

        bool settle(){
            Scene* current = &scene;
            const bool loaded = GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }, 600);
            GpuEnvironment::drawFrames(4);
            return loaded;
        }

        TerrainComponent& component(){
            return terrain->getComponent<TerrainComponent>();
        }

        // a circle in terrain metres; raises by delta
        bool raise(float x, float z, float radius, float delta){
            TerrainComponentStore store(&scene, terrain->getEntity(), component());
            terraincore::Op op;
            op.type = terraincore::OpType::Raise;
            op.delta = delta;
            op.shape.type = terraincore::ShapeType::Circle;
            op.shape.center = Vector2(x, z);
            op.shape.radius = radius;
            return terraincore::applyOps(store, std::vector<terraincore::Op>{op}).ok;
        }

        // the height map as the GPU has it is the CPU's
        void expectUploaded(const std::string& when){
            TextureData& data = component().heightMap.getData();
            TextureRender* render = component().heightMap.getRender();
            ASSERT_NE(render, nullptr) << when;
            std::vector<uint8_t> expected, back;
            std::vector<TextureRegion> whole;
            const std::vector<terraincore::TexelRect> all = {{0, 0, data.getWidth(), data.getHeight()}};
            packTerrainMapRects(data.getData(), data.getWidth(), ColorFormat::RED16, render->getUploadFormat(), all, expected, whole);
            ASSERT_TRUE(readTextureRaw(*render, data.getWidth(), data.getHeight(), render->getUploadFormat(), back)) << when;
            ASSERT_LE(back.size(), expected.size()) << when;
            EXPECT_EQ(std::memcmp(back.data(), expected.data(), back.size()), 0) << when << ": the GPU's map is the CPU's";
        }

        // the texture a device that takes `limit` at most draws the map from is the CPU's map shrunk, its
        // borders their own heights
        void expectShrunk(int limit, const std::string& when){
            TextureData& data = component().heightMap.getData();
            TextureRender* render = component().heightMap.getRender();
            ASSERT_NE(render, nullptr) << when;
            ASSERT_EQ(render->getWidth(), limit) << when;
            ASSERT_EQ(render->getHeight(), limit) << when;
            TextureProcessing processing = TextureProcessing::defaultFor(data, false, false);
            processing.clampEdges = true;
            std::vector<uint8_t> shrunk, back;
            ASSERT_TRUE(TexturePrepare::shrinkRect(data, processing, limit, limit, 0, 0, limit, limit, shrunk)) << when;
            // (getUploadFormat is that of a map that takes edits only)
            const sg_pixel_format pixels = sg_query_image_pixelformat(render->backend.get());
            const ColorFormat format = pixels == SG_PIXELFORMAT_R32F ? ColorFormat::R32F : pixels == SG_PIXELFORMAT_R16F ? ColorFormat::R16F : ColorFormat::RED16;
            ASSERT_TRUE(readTextureRaw(*render, limit, limit, format, back)) << when;
            const size_t texel = format == ColorFormat::R32F ? 4 : 2;
            ASSERT_EQ(back.size(), (size_t)limit * limit * texel) << when;
            float off = 0.0f;
            for (size_t i = 0; i < (size_t)limit * limit; i++){
                uint16_t expected, half;
                std::memcpy(&expected, &shrunk[i * 2], 2);
                float drawn = 0.0f;
                if (format == ColorFormat::R32F){
                    std::memcpy(&drawn, &back[i * 4], 4);
                }else{
                    std::memcpy(&half, &back[i * 2], 2);
                    drawn = format == ColorFormat::R16F ? halfToFloat(half) : (float)half / 65535.0f;
                }
                off = std::max(off, std::abs(drawn - (float)expected / 65535.0f));
            }
            // (a part resized alone rounds one step apart; a half float's step in the upper half)
            EXPECT_LE(off, format == ColorFormat::R16F ? 1.0f / 2048.0f : 1.5f / 65535.0f) << when;
        }

        // what a frame with an edit streams besides the map: the main camera's nodes, selected again
        // (each write takes whole 16-byte steps: SokolSystem::reserveStreamBytes)
        uint64_t nodeBytes(){
            uint64_t bytes = 0;
            for (InterleavedBuffer& buffer : component().views[0].nodesbuffer)
                bytes += ((uint64_t)buffer.getSize() + 15) / 16 * 16;
            return bytes;
        }

        uint64_t streamBytesOfAStillFrame(){
            uint64_t bytes = 0;
            for (int frame = 0; frame < 4; frame++){
                GpuEnvironment::drawFrames(1);
                bytes = std::max(bytes, SystemRender::getStreamBytesLastFrame());
            }
            return bytes;
        }
    };

    // (the simulated device ends with the test, whatever ends it)
    struct TextureSizeLimit {
        explicit TextureSizeLimit(int size){ SokolSystem::simulateMaxTextureSize(size); }
        ~TextureSizeLimit(){ SokolSystem::simulateMaxTextureSize(0); }
    };

}

// R43, DC9: rectangles written into a 16-bit map read back (R16, or floats where 16-bit texels do not
// filter), and the texels around them keep what they had
TEST(TerrainEditGpu, RectanglesOfAMapReadBack){
    JASPER_REQUIRE_GPU();
    constexpr int width = 130, height = 70;
    std::vector<uint16_t> heights((size_t)width * height);
    for (size_t i = 0; i < heights.size(); i++) heights[i] = (uint16_t)(i * 7);
    TextureLevel level{width, height, (const uint8_t*)heights.data(), heights.size() * 2};
    TextureRender render;
    ASSERT_TRUE(render.createTextureLevels("t1-region-map", TextureType::TEXTURE_2D, GpuTextureFormat::R16, width, height, 1, std::span(&level, 1),
                                           TextureFilter::LINEAR, TextureFilter::LINEAR, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE, true));
    ASSERT_TRUE(render.takesRegions());

    const std::vector<terraincore::TexelRect> rects = {{0, 0, 64, 64}, {128, 64, 2, 6}, {65, 3, 5, 1}};
    for (const terraincore::TexelRect& rect : rects)
        for (int y = rect.y; y < rect.bottom(); y++)
            for (int x = rect.x; x < rect.right(); x++) heights[(size_t)y * width + x] = (uint16_t)(60000 - x * 11 - y);
    std::vector<uint8_t> packed;
    std::vector<TextureRegion> regions;
    packTerrainMapRects(heights.data(), width, ColorFormat::RED16, render.getUploadFormat(), rects, packed, regions);
    ASSERT_TRUE(render.updateRegions(regions, packed.data(), packed.size()));
    EXPECT_FALSE(render.updateRegions(regions, packed.data(), packed.size())) << "a second update in one frame waits for the next";
    GpuEnvironment::drawFrames(1);
    regions[0].x = width - 63;
    EXPECT_FALSE(render.updateRegions(regions, packed.data(), packed.size())) << "a rectangle past the edge";
    GpuEnvironment::drawFrames(1);

    std::vector<uint8_t> expected, back;
    std::vector<TextureRegion> whole;
    packTerrainMapRects(heights.data(), width, ColorFormat::RED16, render.getUploadFormat(), std::vector<terraincore::TexelRect>{{0, 0, width, height}}, expected, whole);
    ASSERT_TRUE(readTextureRaw(render, width, height, render.getUploadFormat(), back));
    expected.resize(back.size());
    EXPECT_EQ(back, expected);
    render.destroyTexture();
    EXPECT_NO_ENGINE_ERRORS();
}

// AC35 (R43, DC9): drawn after an edit equals the same map loaded fresh; the first edit makes the
// texture again, the second, across the corner of four squares, writes into it. With the terrain-wide
// normal map (T3 R14) too, which each edit bakes again
TEST(TerrainEditGpu, UploadMatchesFreshLoad){
    JASPER_REQUIRE_GPU();
    GpuEnvironment::setView(160, 90, 160, 90, Scaling::STRETCH);
    TempDir dir;
    for (const bool macroNormal : {false, true}){
        SCOPED_TRACE(macroNormal ? "Macro Normal" : "vertex normals");
        const std::string id = std::string("t1-gpu-") + (macroNormal ? "macro-" : "");
        const std::vector<uint16_t> flat((size_t)EDIT_GPU_MAP * EDIT_GPU_MAP, 16000);
        std::vector<uint16_t> edited;
        std::vector<uint8_t> afterEdit, before;
        const auto settled = [macroNormal](EditGpuStage& stage){
            Scene* scene = &stage.scene;
            const Entity entity = stage.terrain->getEntity();
            return stage.settle() && (!macroNormal || GpuEnvironment::runFrames([scene, entity](){
                return scene->getSystem<RenderSystem>()->isTerrainMacroNormalReady(entity);
            }, 20000)) && stage.settle();
        };
        {
            EditGpuStage stage(dir, id + "edited", flat);
            stage.component().macroNormal = macroNormal;
            ASSERT_TRUE(settled(stage));
            ASSERT_TRUE(stage.raise(-2.0f, 1.0f, 0.5f, 0.5f));
            ASSERT_TRUE(settled(stage));
            before = editGpuTarget();
            ASSERT_TRUE(stage.raise(0.0f, 0.0f, 1.5f, 1.5f));
            ASSERT_TRUE(settled(stage));
            stage.expectUploaded("after the second edit");
            afterEdit = editGpuTarget();
            const uint16_t* pixels = (const uint16_t*)stage.component().heightMap.getData().getData();
            edited.assign(pixels, pixels + flat.size());
        }
        ASSERT_GT(editGpuDifference(afterEdit, before), 1.0) << "the edit shows";
        EditGpuStage fresh(dir, id + "fresh", edited);
        fresh.component().macroNormal = macroNormal;
        ASSERT_TRUE(settled(fresh));
        EXPECT_LT(editGpuDifference(editGpuTarget(), afterEdit), 0.1) << "what the edit drew is what a fresh load of the map draws";
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// Ground outside the view raised into it: the nodes are selected again though the camera is still, so what
// is drawn is what the camera draws once it moves
TEST(TerrainEditGpu, GroundRaisedIntoAStillViewIsDrawn){
    JASPER_REQUIRE_GPU();
    GpuEnvironment::setView(160, 90, 160, 90, Scaling::STRETCH);
    TempDir dir;
    EditGpuStage stage(dir, "terrain-raise-into-view", std::vector<uint16_t>((size_t)EDIT_GPU_MAP * EDIT_GPU_MAP, 2000));
    // level, over the ground: what lies near the camera is below its view
    stage.camera.setPosition(0.0f, 1.5f, 3.9f);
    stage.camera.setTarget(0.0f, 1.5f, 0.0f);
    ASSERT_TRUE(stage.settle());
    const std::vector<uint8_t> flat = editGpuTarget();
    ASSERT_TRUE(stage.raise(0.0f, 0.0f, 3.5f, 2.5f));
    ASSERT_TRUE(stage.settle());
    const std::vector<uint8_t> still = editGpuTarget();
    ASSERT_GT(editGpuDifference(still, flat), 1.0) << "the hill shows";
    stage.camera.getComponent<CameraComponent>().needUpdate = true;
    GpuEnvironment::drawFrames(4);
    EXPECT_LT(editGpuDifference(editGpuTarget(), still), 0.1) << "nothing of the hill was missing before the camera moved";
    EXPECT_NO_ENGINE_ERRORS();
}

// A dig costs what it touches, not the map: a game's 4097 x 4097 map edited while it is drawn uploads a
// few squares, into the texture it was drawn with
TEST(TerrainEditGpu, ADigUploadsOnlyWhatItTouched){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    constexpr int side = 4097;
    EditGpuStage stage(dir, "terrain-dig-large", std::vector<uint16_t>((size_t)side * side, 16000));
    ASSERT_TRUE(detachTerrainMapsForRuntime(stage.component(), stage.terrain->getEntity()));
    ASSERT_TRUE(stage.settle());
    const uint64_t still = stage.streamBytesOfAStillFrame();
    TextureRender* render = stage.component().heightMap.getRender();
    ASSERT_NE(render, nullptr);
    const uint32_t revision = render->getRevision();
    for (float x : {-3.0f, 3.0f}) ASSERT_TRUE(stage.raise(x, x, 0.02f, -0.5f)) << "ten texels";
    uint64_t largest = 0;
    for (int frame = 0; frame < 12; frame++){
        GpuEnvironment::drawFrames(1);
        largest = std::max(largest, SystemRender::getStreamBytesLastFrame());
    }
    EXPECT_GT(largest, still) << "the digs went up as a write into the map";
    // two digs, each in at most four squares of 64 x 64 texels, 4 bytes a texel at the most
    EXPECT_LE(largest, still + stage.nodeBytes() + 2 * 4 * 64 * 64 * 4) << "bytes in one frame; the frames before the dig took " << still;
    EXPECT_EQ(stage.component().heightMap.getRender()->getRevision(), revision) << "the map was not made again";
    stage.expectUploaded("after the digs");
    EXPECT_NO_ENGINE_ERRORS();
}

// A height map larger than the device takes (8193 on a phone that takes 4096) is drawn shrunk, whatever it came
// as, and the log says so. Refused, the ground would be flat; at its own smaller mip, filtered as if it tiled,
// its low border would rise to the high one across it
TEST(TerrainEditGpu, AMapOverTheDevicesLimitIsDrawnShrunk){
    JASPER_REQUIRE_GPU();
    GpuEnvironment::setView(160, 90, 160, 90, Scaling::STRETCH);
    TempDir dir;
    // (no smaller limit: the engine's own default textures are 128 x 128)
    constexpr int side = 257, limit = 128;
    // low on the left, high on the right, with waves
    std::vector<uint16_t> heights((size_t)side * side);
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++)
            heights[(size_t)y * side + x] = (uint16_t)(2000 + x * 100 + 1500.0 * std::sin(x * 0.06) * std::cos(y * 0.05));
    std::vector<uint8_t> whole, flat;
    {
        EditGpuStage stage(dir, "terrain-limit-none", heights);
        ASSERT_TRUE(stage.settle());
        whole = editGpuTarget();
    }
    {
        EditGpuStage stage(dir, "terrain-limit-flat", std::vector<uint16_t>(heights.size(), 65535));
        ASSERT_TRUE(stage.settle());
        flat = editGpuTarget();
    }
    ASSERT_GT(editGpuDifference(whole, flat), 5.0) << "the ground is not flat";

    for (const char* source : {"pixels", "mip maps", "no mip maps"}){
        SCOPED_TRACE(source);
        const TextureSizeLimit device(limit);
        LogCapture log;
        const std::string id = std::string("terrain-limit-") + source;
        EditGpuStage stage(dir, id, heights);
        TextureData& data = stage.component().heightMap.getData();
        if (std::string(source) != "pixels"){
            // as a cooked height map comes: levels, its pixels kept for the CPU
            TextureProcessing processing = TextureProcessing::defaultFor(data, false, false);
            processing.mipmaps = std::string(source) == "mip maps";
            PreparedTexture prepared;
            std::vector<std::vector<uint8_t>> levels;
            std::string error;
            ASSERT_TRUE(TexturePrepare::prepare({&data}, processing, prepared, error)) << error;
            ASSERT_TRUE(TexturePrepare::toUncompressed(prepared, GpuTextureFormat::R16, levels, error)) << error;
            data.setLevels(GpuTextureFormat::R16, false, 1, side, side, std::move(levels));
            data.setFlags(TEXTURE_FLAG_CPU_READABLE);
        }
        ASSERT_TRUE(stage.settle());
        stage.expectShrunk(limit, "loaded");
        EXPECT_LT(editGpuDifference(editGpuTarget(), whole), 3.0) << "the ground the map holds";
        EXPECT_TRUE(log.contains(id)) << "the log names the map";
        EXPECT_TRUE(log.contains("257 x 257 is larger than this device's limit of 128"));
        EXPECT_EQ(data.getWidth(), side) << "collision and height queries read the whole map";
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// An edit of such a map writes the squares of the shrunk texture it reaches: it is not made again from the
// whole map in every frame of a dig, and it holds what shrinking the edited map gives
TEST(TerrainEditGpu, EditsOfAMapOverTheDevicesLimitWriteIntoItsShrunkTexture){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    constexpr int side = 1025, limit = 512;
    constexpr uint64_t square = 64 * 64 * 4;   // bytes, 4 a texel at the most
    const TextureSizeLimit device(limit);
    EditGpuStage stage(dir, "terrain-limit-dig", std::vector<uint16_t>((size_t)side * side, 16000));
    ASSERT_TRUE(detachTerrainMapsForRuntime(stage.component(), stage.terrain->getEntity()));
    ASSERT_TRUE(stage.settle());
    const uint64_t still = stage.streamBytesOfAStillFrame();
    const uint32_t revision = stage.component().heightMap.getRender()->getRevision();
    // two digs, one across the corner of four squares, and one at the map's edge
    ASSERT_TRUE(stage.raise(0.0f, 0.0f, 0.02f, -0.5f));
    ASSERT_TRUE(stage.raise(3.99f, 3.99f, 0.02f, 0.5f));
    uint64_t largest = 0;
    for (int frame = 0; frame < 12; frame++){
        GpuEnvironment::drawFrames(1);
        largest = std::max(largest, SystemRender::getStreamBytesLastFrame());
    }
    EXPECT_GT(largest, still) << "the digs went up as a write into the texture";
    EXPECT_LE(largest, still + stage.nodeBytes() + 2 * 9 * square) << "bytes in one frame; the frames before the dig took " << still;
    EXPECT_EQ(stage.component().heightMap.getRender()->getRevision(), revision) << "the texture was not made again";
    stage.expectShrunk(limit, "after the digs");

    // the whole map: over several frames, none over the budget
    constexpr uint64_t budget = 16 * square;
    stage.component().editState->uploadBudget = budget;
    ASSERT_TRUE(stage.raise(0.5f, -0.5f, 20.0f, 1.0f));
    const auto waits = [&stage](){
        for (const TerrainEditState::Upload& upload : stage.component().editState->uploads)
            if (!upload.dirty.empty()) return true;
        return false;
    };
    int frames = 0;
    for (; frames < 200 && waits(); frames++){
        GpuEnvironment::drawFrames(1);
        EXPECT_LE(SystemRender::getStreamBytesLastFrame(), still + stage.nodeBytes() + budget) << "frame " << frames;
    }
    EXPECT_FALSE(waits());
    EXPECT_GT(frames, 1);
    EXPECT_EQ(stage.component().heightMap.getRender()->getRevision(), revision);
    stage.expectShrunk(limit, "after the whole map's edit");
    EXPECT_NO_ENGINE_ERRORS();
}

// AC36 (R64): an edit larger than a frame's budget arrives over several, none over the budget, with
// another edit in every frame; until it is whole the nodes are culled by the old heights and the new ones
TEST(TerrainEditGpu, AnEditOverTheBudgetArrivesWhole){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    constexpr int side = 1025;
    constexpr uint64_t budget = 16 * 64 * 64 * 2;   // 16 of its 289 squares
    EditGpuStage stage(dir, "terrain-dig-paced", std::vector<uint16_t>((size_t)side * side, 16000));
    ASSERT_TRUE(detachTerrainMapsForRuntime(stage.component(), stage.terrain->getEntity()));
    ASSERT_TRUE(stage.settle());
    const uint64_t still = stage.streamBytesOfAStillFrame();
    stage.component().editState->uploadBudget = budget;
    const auto lowest = [&stage](){
        float height = 1e9f;
        for (size_t i = 0; i < stage.component().numNodes; i++) height = std::min(height, stage.component().nodes[i].minHeight);
        return height;
    };
    const float flat = lowest();

    ASSERT_TRUE(stage.raise(0.0f, 0.0f, 20.0f, 1.0f)) << "the whole map";
    const auto waits = [&stage](){
        for (const TerrainEditState::Upload& upload : stage.component().editState->uploads)
            if (!upload.dirty.empty()) return true;
        return false;
    };
    int frames = 0;
    for (; frames < 40 && waits(); frames++){
        const bool edits = frames < 10;
        if (edits){
            ASSERT_TRUE(stage.raise(-3.9f, -3.9f, 0.02f, 0.01f)) << "the first square, again";
        }
        GpuEnvironment::drawFrames(1);
        const uint64_t map = SystemRender::getStreamBytesLastFrame() - still - (edits ? stage.nodeBytes() : 0);
        EXPECT_LE(map, budget) << "frame " << frames << ": bytes of the map";
        if (waits()){
            EXPECT_FLOAT_EQ(lowest(), flat) << "frame " << frames << ": the squares not there yet are drawn at the old height";
        }
    }
    EXPECT_GE(frames, 19) << "289 squares, 16 a frame";
    EXPECT_FALSE(waits());
    EXPECT_GT(lowest(), flat + 0.5f) << "whole: the ranges are the new heights' alone";
    stage.expectUploaded("after the last frame");
    EXPECT_NO_ENGINE_ERRORS();
}

// A write the backend refuses is not lost: its squares stay marked and a later frame writes them. Refused
// here by an earlier write of the same frame, and to a loading thread that updates the scene
TEST(TerrainEditGpu, ARefusedWriteStaysMarked){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    EditGpuStage stage(dir, "terrain-dig-refused", std::vector<uint16_t>((size_t)EDIT_GPU_MAP * EDIT_GPU_MAP, 16000));
    ASSERT_TRUE(detachTerrainMapsForRuntime(stage.component(), stage.terrain->getEntity()));
    ASSERT_TRUE(stage.settle());
    const auto waits = [&stage](){
        for (const TerrainEditState::Upload& upload : stage.component().editState->uploads)
            if (!upload.dirty.empty()) return true;
        return false;
    };
    const auto flush = [&stage](){ stage.scene.getSystem<MeshSystem>()->flushTerrainEdit(stage.component(), 0.0); };

    TextureData& data = stage.component().heightMap.getData();
    TextureRender* render = stage.component().heightMap.getRender();
    ASSERT_NE(render, nullptr);
    std::vector<uint8_t> packed;
    std::vector<TextureRegion> regions;
    packTerrainMapRects(data.getData(), data.getWidth(), ColorFormat::RED16, render->getUploadFormat(),
                        std::vector<terraincore::TexelRect>{{0, 0, 1, 1}}, packed, regions);
    ASSERT_TRUE(render->updateRegions(regions, packed.data(), packed.size())) << "the frame's one write";
    ASSERT_TRUE(stage.raise(0.0f, 0.0f, 1.5f, 1.0f));
    flush();
    EXPECT_TRUE(waits()) << "refused: the squares stay marked";
    GpuEnvironment::drawFrames(3);
    EXPECT_FALSE(waits());
    stage.expectUploaded("after the frame that could write");

    ASSERT_TRUE(stage.raise(2.0f, 1.0f, 0.5f, 0.5f));
    std::thread loading([&flush](){
        Engine::AsyncThreadScope scope;
        flush();
    });
    loading.join();
    EXPECT_TRUE(waits()) << "a loading thread writes nothing, and says so";
    GpuEnvironment::drawFrames(3);
    EXPECT_FALSE(waits());
    stage.expectUploaded("after the loading thread's frame");
    EXPECT_NO_ENGINE_ERRORS();
}

// A lost view (a phone's app sent away, a lost WebGL context or D3D11 device) takes the texture: it is made
// again from the edited pixels, and the edits after it reach the new one
TEST(TerrainEditGpu, AnEditedMapIsWholeAfterAViewLoss){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    EditGpuStage stage(dir, "terrain-dig-view", std::vector<uint16_t>((size_t)EDIT_GPU_MAP * EDIT_GPU_MAP, 16000));
    ASSERT_TRUE(detachTerrainMapsForRuntime(stage.component(), stage.terrain->getEntity()));
    ASSERT_TRUE(stage.settle());
    ASSERT_TRUE(stage.raise(0.0f, 0.0f, 1.5f, 1.0f));
    ASSERT_TRUE(stage.settle());
    // one edit the GPU never saw before the view went
    ASSERT_TRUE(stage.raise(2.0f, 1.0f, 0.5f, 0.5f));
    Engine::systemViewDestroyed();
    Engine::systemViewLoaded();
    Engine::systemViewChanged();
    ASSERT_TRUE(stage.settle());
    stage.expectUploaded("after the view loss");
    ASSERT_TRUE(stage.raise(-1.0f, -1.0f, 0.5f, 0.5f));
    ASSERT_TRUE(stage.settle());
    stage.expectUploaded("after an edit of the new view's texture");
    EXPECT_NO_ENGINE_ERRORS();
}

// The cost of a dig against that of the whole map (docs/perf/terrain.md). Opt-in: it only prints
TEST(TerrainEditGpu, DISABLED_EditTimes){
    JASPER_REQUIRE_GPU();
    const auto millisecondsOf = [](const auto& work){
        std::vector<double> times;
        for (int i = 0; i < 9; i++){
            GpuEnvironment::drawFrames(1);
            const auto start = std::chrono::steady_clock::now();
            work();
            times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        std::sort(times.begin(), times.end());
        return times[times.size() / 2];
    };
    for (const int side : {2049, 4097, 8193}){
        std::vector<uint16_t> heights((size_t)side * side, 16000);
        TextureLevel level{side, side, (const uint8_t*)heights.data(), heights.size() * 2};
        TextureRender render;
        const auto make = [&](){
            render.destroyTexture();
            ASSERT_TRUE(render.createTextureLevels("t1-timed-map", TextureType::TEXTURE_2D, GpuTextureFormat::R16, side, side, 1, std::span(&level, 1),
                                                   TextureFilter::LINEAR, TextureFilter::LINEAR, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE, true));
        };
        std::printf("[timing] %d: whole map %.3f ms, %.1f MB\n", side, millisecondsOf(make), heights.size() * 2 / 1e6);
        for (const int radius : {8, 32, 128}){
            size_t bytes = 0;
            const double time = millisecondsOf([&](){
                TerrainDirtyBlocks dirty;
                dirty.mark({side / 2 - radius, side / 2 - radius, radius * 2 + 1, radius * 2 + 1}, side, side);
                std::vector<uint8_t> packed;
                std::vector<TextureRegion> regions;
                packTerrainMapRects(heights.data(), side, ColorFormat::RED16, render.getUploadFormat(), dirty.take(2, 8 << 20), packed, regions);
                ASSERT_TRUE(render.updateRegions(regions, packed.data(), packed.size()));
                bytes = packed.size();
            });
            std::printf("[timing] %d: radius %d %.3f ms, %.1f KB\n", side, radius, time, bytes / 1e3);
        }
        render.destroyTexture();
    }
}

}  // namespace TerrainEditGpuTest_cpp
