// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The stream upload budget (spec S55 R6, AC5): an upload larger than the whole per-frame stream
// budget (Vulkan's stream staging buffer) is made alone in a frame of its own, and lands within
// two frames; before S55 it was refused every frame, and the instances it held never drew. The
// budget is lowered (and enforced on every backend) for the test: an instance view over it.
//
// A frame that needs more than one staging buffer goes on in another, also after a readback in the
// middle of it (FrameReadback::readTexture submits what the frame recorded so far).

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "render/SystemRender.h"
#include "render/TextureRender.h"
#include "subsystem/RenderSystem.h"
#include "sokol/SokolSystem.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <vector>

namespace StreamBudgetTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class StreamBudgetGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 40.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
        }

        void TearDown() override{
            SokolSystem::restoreBudgets();
            Engine::removeScene(&scene);
        }

        // pixels of the target brighter than the black background
        static size_t litPixels(){
            Framebuffer& target = GpuEnvironment::target();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
            size_t lit = 0;
            for (size_t i = 0; i < rgba.size(); i += 4)
                lit += (rgba[i] > 40 || rgba[i + 1] > 40 || rgba[i + 2] > 40) ? 1 : 0;
            return lit;
        }
    };

}

TEST_F(StreamBudgetGpu, OversizedInstanceViewLandsWithinTwoFrames){
    JASPER_REQUIRE_GPU();
    // an unlit instanced box, no instances yet
    Primitive boxes(&scene);
    boxes.createBox(0.5f, 0.5f, 0.5f);
    boxes.setColor(1.0f, 1.0f, 1.0f);
    boxes.setReceiveLights(false);
    boxes.createInstancedMesh();
    boxes.setMaxInstances(4000);
    Scene* current = &scene;
    ASSERT_TRUE(GpuEnvironment::runFrames([current](){
        return current->getSystem<RenderSystem>()->isAllLoaded();
    }));
    ASSERT_EQ(litPixels(), 0u);

    // 3,600 instances (96 bytes each: about 340 KB a list) against a 64 KB budget
    SokolSystem::overrideBudget(SokolSystem::STREAM_BUDGET, 64 * 1024, true);
    for (int y = 0; y < 60; y++){
        for (int x = 0; x < 60; x++)
            boxes.addInstance((float)x * 0.6f - 18.0f, (float)y * 0.6f - 18.0f, 0.0f);
    }
    const uint64_t skippedBefore = SystemRender::getStreamSkippedUploads();
    // the batch's own buffer goes alone in the first frame, its culled list alone in the second
    GpuEnvironment::drawFrames(2);
    const size_t lit = litPixels();
    EXPECT_GT(lit, 1000u) << "the instances did not draw within 2 frames";
    // and they keep drawing, nothing waiting any more
    GpuEnvironment::drawFrames(2);
    EXPECT_GE(litPixels(), lit);
    const uint64_t skippedAfter = SystemRender::getStreamSkippedUploads();
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(SystemRender::getStreamSkippedUploads(), skippedAfter) << "uploads still refused";
    EXPECT_GE(skippedAfter, skippedBefore);
    // an upload that waits for its frame is late, not lost: the warning says so, no error
    EXPECT_NO_ENGINE_ERRORS();
}

// Each upload fills a page. The one after the readback needs a page the frame has not made yet.
TEST_F(StreamBudgetGpu, UploadsAfterAReadbackGoOnInTheNextPage){
    JASPER_REQUIRE_GPU();
    constexpr int SIDE = 32;
    constexpr size_t BYTES = SIDE * SIDE * 4;
    TextureRender textures[4];
    for (TextureRender& texture : textures)
        ASSERT_TRUE(texture.createDynamicTexture("stream-pages", SIDE, SIDE, ColorFormat::RGBA, TextureFilter::NEAREST));
    GpuEnvironment::drawFrames(2);

    SokolSystem::overrideBudgetPages(SokolSystem::STREAM_BUDGET, BYTES);
    const uint64_t skipped = SystemRender::getStreamSkippedUploads();
    const auto upload = [&textures](int index){
        std::vector<uint8_t> pixels(BYTES, (uint8_t)(50 * (index + 1)));
        EXPECT_TRUE(textures[index].updateTexture(pixels.data(), pixels.size())) << "upload " << index;
    };
    const auto expectUploaded = [&textures](int index){
        std::vector<uint8_t> pixels;
        ASSERT_TRUE(readTexturePixels(textures[index], SIDE, SIDE, 4, pixels));
        EXPECT_EQ(pixels, std::vector<uint8_t>(BYTES, (uint8_t)(50 * (index + 1)))) << "upload " << index;
    };
    upload(0);
    upload(1);
    expectUploaded(1);
    upload(2);
    upload(3);
    for (int index = 0; index < 4; index++)
        expectUploaded(index);
    EXPECT_EQ(SystemRender::getStreamSkippedUploads(), skipped);

    // the pages of both parts of the frame go when no frame needs them (Vulkan has them)
    const int alive = SokolSystem::getBudgetPagesAlive(SokolSystem::STREAM_BUDGET);
#if defined(SOKOL_VULKAN)
    EXPECT_EQ(alive, 4) << "1 before the readback, 3 after it";
#else
    EXPECT_EQ(alive, 0);
#endif
    GpuEnvironment::drawFrames(130);
    EXPECT_EQ(SokolSystem::getBudgetPagesAlive(SokolSystem::STREAM_BUDGET), 0);
    for (TextureRender& texture : textures)
        texture.destroyTexture();
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace StreamBudgetTest_cpp
