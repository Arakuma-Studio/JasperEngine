// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Constants once per pass (spec S55 R3, AC3): on a fixed scene, the uniform bytes a frame applies
// with GPU Instancing on (a pipeline applied once while it stays, a block applied again only when
// its bytes changed) are at least 60% fewer than with it off, the submission before S55 (the red
// count). The scene's cubes each have their own colour, so none batch: only the constant blocks
// (frame, fog, lights, shadows) are saved.
//
// A frame that needs more than the per-frame buffers of Vulkan and Metal hold draws whole: the
// buffers grow for it, where the draws past them were skipped.

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/environment/Fog.h"
#include "render/SystemRender.h"
#include "subsystem/RenderSystem.h"
#include "sokol/SokolSystem.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <memory>
#include <vector>

namespace UniformBytesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class UniformBytesGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Light sun{&scene};
        Fog fog{&scene};
        std::vector<std::unique_ptr<Primitive>> cubes;

        void SetUp() override{
            scene.setBackgroundColor(0.1f, 0.1f, 0.1f, 1.0f);
            fog.setType(FogType::EXPONENTIAL);
            fog.setDensity(0.01f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 8.0f, 14.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-0.3f, -1.0f, -0.4f);
            sun.setIntensity(1.5f);
            sun.setShadows(true);
            for (int i = 0; i < 64; i++){
                cubes.push_back(std::make_unique<Primitive>(&scene));
                Primitive& cube = *cubes.back();
                cube.createBox(0.7f, 0.7f, 0.7f);
                cube.setColor(0.2f + 0.01f * (float)i, 0.5f, 0.9f - 0.01f * (float)i);
                cube.setPosition(-7.0f + 2.0f * (float)(i % 8), 0.35f, -7.0f + 2.0f * (float)(i / 8));
            }
            Engine::setScene(&scene);
        }

        void TearDown() override{
            SokolSystem::restoreBudgets();
            cubes.clear();
            Engine::removeScene(&scene);
            Engine::setGpuInstancingEnabled(true);
        }

        // the uniform bytes of a settled frame (each block as the frame's uniform buffer takes it)
        uint64_t frameBytes(){
            Scene* current = &scene;
            EXPECT_TRUE(GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            }));
            GpuEnvironment::drawFrames(2);
            return SystemRender::getUniformBytesLastFrame();
        }

        static std::vector<uint8_t> pixels(){
            Framebuffer& target = GpuEnvironment::target();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
            return rgba;
        }

        // a third of what the frame needs, in steps every backend aligns to
        static uint64_t pageFor(uint64_t frame){ return (frame / 3 + 4096) / 4096 * 4096; }
    };

}

TEST_F(UniformBytesGpu, ConstantsAreAppliedOncePerPass){
    JASPER_REQUIRE_GPU();
    Engine::setGpuInstancingEnabled(false);
    const uint64_t before = frameBytes();
    Engine::setGpuInstancingEnabled(true);
    const uint64_t after = frameBytes();
    std::printf("[uniform bytes] GPU Instancing off %llu, on %llu (%.1f%% fewer), kept %llu\n", (unsigned long long)before,
                (unsigned long long)after, before ? 100.0 * (1.0 - (double)after / (double)before) : 0.0,
                (unsigned long long)SystemRender::getDrawBatchStats().uniformBytesKept);
    ASSERT_GT(before, 0u);
    // (none of them batches: the saving is the constant blocks')
    EXPECT_EQ(SystemRender::getDrawBatchStats().instancedDraws, 0u);
    EXPECT_LE(after * 10, before * 4) << "less than 60% fewer uniform bytes";
    EXPECT_NO_ENGINE_ERRORS();
}

// With pages of a third of what the frame needs, it is the frame of one buffer that holds it all, with
// the batcher (blocks kept from an earlier page) and without. The descriptor sets are Vulkan's alone.
TEST_F(UniformBytesGpu, AFrameLargerThanTheBuffersDrawsWhole){
    JASPER_REQUIRE_GPU();
    for (const bool batching : {false, true}){
        SCOPED_TRACE(batching ? "GPU Instancing on" : "GPU Instancing off");
        Engine::setGpuInstancingEnabled(batching);
        const uint64_t uniforms = frameBytes();
        const uint64_t descriptors = SystemRender::getDescriptorBytesLastFrame();
        const std::vector<uint8_t> whole = pixels();
        ASSERT_GT(uniforms, 0u);
        ASSERT_FALSE(whole.empty());

        const uint64_t uniformSkipped = SystemRender::getUniformSkippedDraws();
        const uint64_t descriptorSkipped = SystemRender::getDescriptorSkippedDraws();
        SokolSystem::overrideBudgetPages(SokolSystem::UNIFORM_BUDGET, pageFor(uniforms));
        if (SystemRender::hasDescriptorBufferLimit())
            SokolSystem::overrideBudgetPages(SokolSystem::DESCRIPTOR_BUDGET, pageFor(descriptors));
        GpuEnvironment::drawFrames(5);
        EXPECT_EQ(SystemRender::getUniformSkippedDraws(), uniformSkipped);
        EXPECT_EQ(SystemRender::getDescriptorSkippedDraws(), descriptorSkipped);
        EXPECT_GT(SystemRender::getUniformBytesLastFrame(), SystemRender::getUniformBytesLimit());
        EXPECT_EQ(pixels(), whole) << "the frame that grew its buffers differs";
        SokolSystem::restoreBudgets();
    }
    const LogCapture captured = LogCapture::sinceTestStart();
    EXPECT_EQ(captured.count(D_LOG_WARN, "it grew for it"), SystemRender::hasDescriptorBufferLimit() ? 4u : 2u)
        << "one line for each buffer that grew";
    EXPECT_NO_ENGINE_ERRORS();
}

// Past 4 pages the draws are skipped, and one error says so; the pages made go when no frame needs them.
TEST_F(UniformBytesGpu, TheBuffersGrowToACeilingAndShrinkAgain){
    JASPER_REQUIRE_GPU();
    Engine::setGpuInstancingEnabled(false);
    const uint64_t uniforms = frameBytes();
    const uint64_t before = SystemRender::getUniformSkippedDraws();
    SokolSystem::overrideBudgetPages(SokolSystem::UNIFORM_BUDGET, uniforms / 8 / 256 * 256);
    GpuEnvironment::drawFrames(4);
    EXPECT_GT(SystemRender::getUniformSkippedDraws(), before);
    // 3 more for each of the 2 frames in flight, where the backend has the buffer
    const bool paged = SokolSystem::getBudgetPagesAlive(SokolSystem::UNIFORM_BUDGET) > 0;
#if defined(SOKOL_METAL) || defined(SOKOL_VULKAN)
    EXPECT_TRUE(paged);
#endif
    if (paged){
        EXPECT_EQ(SokolSystem::getBudgetPagesAlive(SokolSystem::UNIFORM_BUDGET), 6);
    }
    for (auto& cube : cubes)
        cube->setVisible(false);
    GpuEnvironment::drawFrames(20);
    EXPECT_EQ(SokolSystem::getBudgetPagesAlive(SokolSystem::UNIFORM_BUDGET), paged ? 6 : 0) << "kept for the next heavy frames";
    GpuEnvironment::drawFrames(130);
    EXPECT_EQ(SokolSystem::getBudgetPagesAlive(SokolSystem::UNIFORM_BUDGET), 0);
    const LogCapture captured = LogCapture::sinceTestStart();
    EXPECT_EQ(captured.count(D_LOG_ERROR, "GPU uniform buffer full"), 1u) << captured.describeErrors();
    EXPECT_EQ(captured.errors().size(), 1u) << captured.describeErrors();
}

}  // namespace UniformBytesTest_cpp
