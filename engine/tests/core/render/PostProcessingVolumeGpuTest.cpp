// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Post-processing Volumes on the headless device (docs/specs/scene-rendering-controls.md R7, R8,
// AC4): a Global volume's exposure darkens the frame; a camera moving through a Box's blend shell
// rebakes the colour LUT at most 15 times a second and, once it stops, the frame is the exact
// resolved look; a scene without a volume bakes nothing after its first bake. The throttle reads a
// clock the test steps 1/60 s per frame, so the counts do not depend on the machine's speed. A white sky fills
// the view (the sky's shader applies the post-processing colour as every scene shader).

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "object/environment/PostProcessingVolume.h"
#include "object/environment/Skybox.h"
#include "render/PostProcessingProfile.h"
#include "render/PostProcessingResolve.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace PostProcessingVolumeGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    constexpr const char* kCave = "PostProcessingProfiles/cave.postprofile";

    class PostProcessingVolumeGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Skybox sky{&scene};
        double clock = 0.0;

        void SetUp() override{
            GpuEnvironment::resetView();
            PostProcessingProfileLibrary::clear();
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 0.0f);
            camera.setTarget(0.0f, 0.0f, -1.0f);
            camera.activate();
            sky.setColor(1.0f, 1.0f, 1.0f);
            // the colour curve on (ACES), so the exposure is in the shaders' LUT
            PostProcessingSettings base;
            base.tonemap = TonemapMode::ACES;
            scene.setPostProcessing(base);
            PostProcessingSettings values;
            values.exposure = -2.0f;
            PostProcessingProfileLibrary::set(kCave, PostProcessingProfileData::fromSettings(values, "Cave"));
            Engine::setScene(&scene);
            render().setPostLutClock([this](){ return clock; });
        }

        void TearDown() override{
            render().setPostLutClock(nullptr);
            Engine::removeScene(&scene);
            PostProcessingProfileLibrary::clear();
        }

        RenderSystem& render(){ return *scene.getSystem<RenderSystem>(); }

        void loaded(){
            Scene* current = &scene;
            ASSERT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
            GpuEnvironment::drawFrames(2);
        }

        // one frame, 1/60 s of the throttle's clock on
        void step(){
            clock += 1.0 / 60.0;
            GpuEnvironment::drawFrames(1);
        }

        // frames until the LUT holds the values the passes read; false when it does not within
        // R8's 100 ms (6 frames of the clock)
        bool settle(){
            for (int frame = 0; frame < 6; frame++){
                step();
                if (render().isPostLutCurrent()){
                    step();
                    return true;
                }
            }
            return false;
        }

        int centreRed(){
            Framebuffer& target = GpuEnvironment::target();
            const int width = (int)target.getWidth();
            const int height = (int)target.getHeight();
            std::vector<uint8_t> rgba;
            if (!readTexture(target.getRender().getColorTexture(), width, height, rgba) || rgba.size() < (size_t)width * height * 4)
                return -1;
            return rgba[((size_t)(height / 2) * width + width / 2) * 4];
        }
    };

}

TEST_F(PostProcessingVolumeGpu, GlobalVolumeExposureDarkensTheFrame){
    JASPER_REQUIRE_GPU();
    loaded();
    const int bright = centreRed();
    ASSERT_GT(bright, 150) << "white sky through ACES";

    PostProcessingVolume volume(&scene);
    volume.setProfile(kCave);
    ASSERT_TRUE(settle());
    ASSERT_NE(render().getPostProcessingResolve(), nullptr);
    EXPECT_FLOAT_EQ(render().postSettings().exposure, -2.0f);
    const int dark = centreRed();
    EXPECT_LT(dark, bright - 40) << "two stops down: " << bright << " -> " << dark;

    // the pass set is the scene's: the volume compiled no variant
    EXPECT_EQ(render().getActivePostProcessingTiers().tailColor, true);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(PostProcessingVolumeGpu, MovingThroughABoxBakesAtMostFifteenPerSecond){
    JASPER_REQUIRE_GPU();
    PostProcessingVolume volume(&scene);
    volume.setShape(PostProcessingVolumeShape::BOX);
    volume.setSize(10.0f, 10.0f, 10.0f);
    volume.setBlendDistance(30.0f);
    volume.setProfile(kCave);
    camera.setPosition(40.0f, 0.0f, 0.0f);
    camera.setTarget(40.0f, 0.0f, -1.0f);
    loaded();
    ASSERT_TRUE(settle());

    // the camera walks in through the shell, one step a frame
    const uint32_t bakesBefore = render().getPostLutBakeCount();
    float previous = render().postSettings().exposure;
    int changes = 0;
    constexpr int frames = 60;
    for (int frame = 1; frame <= frames; frame++){
        const float x = 40.0f - 0.5f * (float)frame;
        camera.setPosition(x, 0.0f, 0.0f);
        camera.setTarget(x, 0.0f, -1.0f);
        step();
        const float exposure = render().postSettings().exposure;
        changes += exposure != previous ? 1 : 0;
        previous = exposure;
    }
    // one second of the clock, the inputs moving on 50 of its frames: a bake every 4th frame
    const uint32_t bakes = render().getPostLutBakeCount() - bakesBefore;
    EXPECT_GE(changes, 45) << "the resolved exposure moved every frame in the shell";
    EXPECT_GE(bakes, 10u) << "the LUT follows the blend";
    EXPECT_LE(bakes, 15u) << "at most 15 bakes in one second";

    // it stops: the next bake is exact, and the frame is the resolved look
    ASSERT_TRUE(settle());
    const float resolved = render().postSettings().exposure;
    EXPECT_LT(resolved, -0.5f);
    const int blended = centreRed();

    // the same exposure as the scene's own, without a volume, draws the same pixels
    volume.setProfile("");
    PostProcessingSettings direct = scene.getPostProcessing();
    direct.exposure = resolved;
    scene.setPostProcessing(direct);
    GpuEnvironment::drawFrames(3);
    EXPECT_EQ(render().getPostProcessingResolve(), nullptr);
    EXPECT_LE(std::abs(centreRed() - blended), 1) << "the last frame holds the exact resolved values";
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(PostProcessingVolumeGpu, NoVolumeNoBakeAfterTheFirst){
    JASPER_REQUIRE_GPU();
    loaded();
    const uint32_t bakes = render().getPostLutBakeCount();
    EXPECT_GE(bakes, 1u) << "the scene's own curve bakes once";
    for (int i = 0; i < 30; i++){
        camera.setPosition((float)i, 0.0f, 0.0f);
        GpuEnvironment::drawFrames(1);
    }
    EXPECT_EQ(render().getPostLutBakeCount(), bakes) << "R48: no volume, no resolve, no extra bake";
    EXPECT_EQ(render().getPostProcessingResolve(), nullptr);

    // a volume without a profile resolves nothing either
    PostProcessingVolume volume(&scene);
    GpuEnvironment::drawFrames(5);
    EXPECT_EQ(render().getPostLutBakeCount(), bakes);
    EXPECT_EQ(render().getPostProcessingResolve(), nullptr);
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace PostProcessingVolumeGpuTest_cpp
