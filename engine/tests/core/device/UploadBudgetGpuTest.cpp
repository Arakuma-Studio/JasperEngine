// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Upload pacing on the real queue (spec S56 R8, AC3): queued textures larger than the budget are
// created over several frames, the readiness token completes once the last one ran, the
// cleanups of their data wait for them, and Engine::areScenesLoaded waits for the queue. A
// synchronous load on the main thread keeps to the same budget (#1365). A queued command owns the
// bytes it uploads (#1439).

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "render/SystemRender.h"
#include "sokol/SokolCmdQueue.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "Readback.h"

#include "sokol_gfx.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace jasperengine {
    struct QueuedDataTestAccess {
        static const SokolRenderCommand& last(){ return SokolCmdQueue::m_commands[SokolCmdQueue::m_pending_commands_index].back(); }
    };
}

namespace UploadBudgetGpuTest_cpp {

using namespace jasperengine;

namespace {

    constexpr int kUploadGpuSide = 512;
    constexpr uint64_t kUploadGpuBytes = (uint64_t)kUploadGpuSide * kUploadGpuSide * 4;

    class UploadBudgetScope {
    public:
        explicit UploadBudgetScope(uint64_t bytes): previous(SystemRender::getUploadBudget()){ SystemRender::setUploadBudget(bytes); }
        ~UploadBudgetScope(){ SystemRender::setUploadBudget(previous); }
    private:
        uint64_t previous;
    };

    // Loads a scene of 512x512 tiles on the main thread under a budget of one and a half of them, and
    // checks that no frame's budget made more than one. The textures setScene's own load made
    size_t expectOneTextureABudget(){
        EXPECT_FALSE(Engine::isAsyncLoading());
        // a frame first: the engine's first frame applies the device tier's budget over a test's
        test::GpuEnvironment::drawFrames(1);
        UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
        constexpr size_t TILES = 4;
        std::vector<std::vector<uint8_t>> pixels(TILES, std::vector<uint8_t>(kUploadGpuBytes, 0x80));
        Scene scene;
        Camera camera(&scene);
        camera.setPosition(0.0f, 0.0f, 6.0f);
        camera.setTarget(0.0f, 0.0f, 0.0f);
        camera.activate();
        std::vector<std::unique_ptr<Primitive>> tiles;
        for (size_t i = 0; i < TILES; i++){
            tiles.push_back(std::make_unique<Primitive>(&scene));
            tiles.back()->createPlane(1.0f, 1.0f);
            tiles.back()->setPosition((float)i * 1.2f - 1.8f, 0.0f, 0.0f);
            tiles.back()->setTexture("upload-budget-" + std::to_string(i),
                                     TextureData(kUploadGpuSide, kUploadGpuSide, (unsigned int)kUploadGpuBytes, ColorFormat::RGBA, 4, pixels[i].data()));
        }
        Engine::setScene(&scene);
        auto ready = [&](){
            size_t count = 0;
            for (const auto& tile : tiles)
                count += scene.getComponent<MeshComponent>(tile->getEntity()).submeshes[0].material.baseColorTexture.isReady() ? 1 : 0;
            return count;
        };
        // setScene's load ran in the budget of the frame before it, the next frame's starts anew: what it
        // made (one when a variant was ready, else none) is a step of its own, not the first frame's
        const size_t bySetScene = ready();
        size_t made = bySetScene;
        size_t most = bySetScene;
        for (int frame = 0; frame < 300 && made < TILES; frame++){
            test::GpuEnvironment::drawFrames(1);
            const size_t now = ready();
            most = std::max(most, now - made);
            made = now;
        }
        EXPECT_EQ(SystemRender::getUploadBudget(), kUploadGpuBytes + kUploadGpuBytes / 2) << "the test's budget held";
        EXPECT_EQ(made, TILES) << "every texture made";
        EXPECT_EQ(most, 1u) << "one texture a frame past the budget";
        Scene* current = &scene;
        EXPECT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
        Engine::removeScene(&scene);
        return bySetScene;
    }

    // `load` on a loading thread, its batch run by this one
    template<class Load> void onALoadingThread(Load load){
        std::atomic<bool> done{false};
        std::thread loading([&](){
            {
                Engine::AsyncThreadScope scope;
                load();
            }
            done.store(true);
        });
        while (!done.load())
            SystemRender::executeQueue();
        loading.join();
        for (int frame = 0; frame < 4 || SystemRender::getDeferredUploadCount() > 0; frame++)
            SystemRender::executeQueue();
    }

}

TEST(UploadBudgetGpu, QueuedTexturesSpreadAndTheTokenCompletes){
    JASPER_REQUIRE_GPU();
    // what an earlier test left queued runs first
    SystemRender::commitQueue();
    SystemRender::executeQueue();
    while (SystemRender::getDeferredUploadCount() > 0)
        SystemRender::executeQueue();

    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    std::vector<std::vector<uint8_t>> pixels(4, std::vector<uint8_t>(kUploadGpuBytes, 0x80));
    std::vector<sg_image> images;
    int cleanups = 0;
    for (auto& data : pixels){
        sg_image_desc desc = {};
        desc.width = kUploadGpuSide;
        desc.height = kUploadGpuSide;
        desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        desc.data.mip_levels[0] = {data.data(), data.size()};
        images.push_back(SokolCmdQueue::add_command_make_image(desc));
    }
    // a cleanup queued after them (TexturePool frees the pixels so): runs once they all exist
    SokolCmdQueue::schedule_cleanup([](void* counter){ (*static_cast<int*>(counter))++; }, &cleanups);
    const uint64_t token = SystemRender::getUploadToken();
    EXPECT_FALSE(SystemRender::isUploadTokenComplete(token));

    SystemRender::commitQueue();
    SystemRender::executeQueue();
    EXPECT_EQ(sg_query_image_state(images[0]), SG_RESOURCESTATE_VALID);
    EXPECT_EQ(sg_query_image_state(images[1]), SG_RESOURCESTATE_ALLOC) << "over the budget: the next frame";
    EXPECT_EQ(SystemRender::getUploadBytesLastFrame(), kUploadGpuBytes);
    EXPECT_EQ(SystemRender::getDeferredUploadCount(), 3u);
    EXPECT_FALSE(SystemRender::isUploadTokenComplete(token));

    int frames = 1;
    while (SystemRender::getDeferredUploadCount() > 0 && frames < 10){
        EXPECT_EQ(cleanups, 0) << "the cleanup waits for the creations before it";
        SystemRender::executeQueue();
        EXPECT_LE(SystemRender::getUploadBytesLastFrame(), kUploadGpuBytes + kUploadGpuBytes / 2);
        frames++;
    }
    EXPECT_EQ(frames, 4) << "one texture a frame";
    for (sg_image image : images)
        EXPECT_EQ(sg_query_image_state(image), SG_RESOURCESTATE_VALID);
    EXPECT_TRUE(SystemRender::isUploadTokenComplete(token));
    EXPECT_EQ(cleanups, 1) << "the frame of the last creation ran it";

    for (sg_image image : images)
        sg_destroy_image(image);
}

// A scene's first frame, loaded on the main thread (Async Loading off, the players' default), made
// every mesh's textures in that one frame: hundreds of megabytes in one long frame on a phone
// or the emulator, which a surface teardown then waited for (#1365). Past the frame's budget a
// mesh's load waits for the next frame, as for a texture still loading
TEST(UploadBudgetGpu, AMainThreadLoadSpreadsItsTexturesPastTheBudget){
    JASPER_REQUIRE_GPU();
    expectOneTextureABudget();
}

// ...and with a mesh variant ready to draw for the tiles' own (another scene's plane, without a
// texture): setScene's load then makes a texture already, before the first frame (#1455)
TEST(UploadBudgetGpu, AMainThreadLoadSpreadsItsTexturesWithAVariantReady){
    JASPER_REQUIRE_GPU();
    Scene other;
    Camera camera(&other);
    camera.setPosition(0.0f, 0.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    Primitive plain(&other);
    plain.createPlane(1.0f, 1.0f);
    Engine::setScene(&other);
    Scene* current = &other;
    ASSERT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    EXPECT_EQ(expectOneTextureABudget(), 1u) << "the scene's own load made the first texture";
    Engine::removeScene(&other);
}

// A loading thread frees or changes what it queued before the main thread uploads it (a scene removed, a
// mesh rebuilt): the four commands with data hold their own copy, with every level of an image
TEST(UploadBudgetGpu, AQueuedCommandKeepsTheBytesItWasGiven){
    JASPER_REQUIRE_GPU();
    onALoadingThread([](){
        const std::vector<uint8_t> want(64 + 16, 0x5A);
        std::vector<uint8_t> bytes = want;
        const auto kept = [&](const std::vector<sg_range>& ranges){
            std::fill(bytes.begin(), bytes.end(), uint8_t(0));
            size_t at = 0;
            for (const sg_range& range : ranges){
                EXPECT_EQ(std::memcmp(range.ptr, want.data() + at, range.size), 0) << "level of " << range.size << " bytes";
                at += range.size;
            }
            bytes = want;
        };
        sg_buffer_desc bufferDesc = {};
        bufferDesc.size = 64;
        bufferDesc.usage.vertex_buffer = true;
        bufferDesc.usage.immutable = true;
        bufferDesc.data = {bytes.data(), 64};
        const sg_buffer still = SokolCmdQueue::add_command_make_buffer(bufferDesc);
        kept({QueuedDataTestAccess::last().make_buffer.desc.data});

        bufferDesc.usage.immutable = false;
        bufferDesc.usage.dynamic_update = true;
        bufferDesc.data = {};
        const sg_buffer dynamic = SokolCmdQueue::add_command_make_buffer(bufferDesc);
        EXPECT_EQ(QueuedDataTestAccess::last().data, nullptr) << "nothing to copy";
        SokolCmdQueue::add_command_update_buffer(dynamic, {bytes.data(), 64});
        kept({QueuedDataTestAccess::last().update_buffer.data});

        sg_image_desc imageDesc = {};
        imageDesc.width = 4;
        imageDesc.height = 4;
        imageDesc.num_mipmaps = 2;
        imageDesc.pixel_format = SG_PIXELFORMAT_RGBA8;
        imageDesc.data.mip_levels[0] = {bytes.data(), 64};
        imageDesc.data.mip_levels[1] = {bytes.data() + 64, 16};
        const sg_image levels = SokolCmdQueue::add_command_make_image(imageDesc);
        {
            const sg_range* queued = QueuedDataTestAccess::last().make_image.desc.data.mip_levels;
            kept({queued[0], queued[1]});
        }
        imageDesc.num_mipmaps = 1;
        imageDesc.usage.dynamic_update = true;
        imageDesc.data = {};
        const sg_image changing = SokolCmdQueue::add_command_make_image(imageDesc);
        sg_image_data data = {};
        data.mip_levels[0] = {bytes.data(), 64};
        SokolCmdQueue::add_command_update_image(changing, data);
        kept({QueuedDataTestAccess::last().update_image.data.mip_levels[0]});

        SokolCmdQueue::add_command_destroy_buffer(still);
        SokolCmdQueue::add_command_destroy_buffer(dynamic);
        SokolCmdQueue::add_command_destroy_image(levels);
        SokolCmdQueue::add_command_destroy_image(changing);
    });
}

// ...and the GPU has them: the pixels of a texture whose bytes the loading thread changed before its batch
// was committed
TEST(UploadBudgetGpu, ATexturesBytesChangedBeforeItsUploadArriveAsTheyWere){
    JASPER_REQUIRE_GPU();
    constexpr int side = 8;
    TextureRender texture;
    onALoadingThread([&texture](){
        std::vector<uint8_t> pixels(side * side * 4, 0xC0);
        void* data[1] = {pixels.data()};
        size_t size[1] = {pixels.size()};
        EXPECT_TRUE(texture.createTexture("upload-owned", side, side, ColorFormat::RGBA, TextureType::TEXTURE_2D, 1, data, size,
                                          TextureFilter::NEAREST, TextureFilter::NEAREST, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE));
        std::fill(pixels.begin(), pixels.end(), uint8_t(0x11));
    });
    ASSERT_TRUE(texture.isCreated());
    std::vector<uint8_t> read;
    ASSERT_TRUE(test::readTexture(texture, side, side, read));
    EXPECT_EQ(read, std::vector<uint8_t>(side * side * 4, 0xC0));
    texture.destroyTexture();
}

}  // namespace UploadBudgetGpuTest_cpp
