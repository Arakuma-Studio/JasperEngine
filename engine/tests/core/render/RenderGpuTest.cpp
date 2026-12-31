// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The first goldens of the 3D renderer: a scene drawn into GpuEnvironment::target() on the
// headless device (Linux, Xvfb; glcore, and Vulkan on lavapipe) and compared with
// engine/tests/core/golden/. JASPER_TEST_UPDATE_GOLDEN=1 rewrites them (on glcore); Vulkan must
// match the same images. Rendering specs (S10-S13) add their goldens next to these.

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "pool/TexturePool.h"
#include "render/SystemRender.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TestSystem.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace RenderGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // a scene with a perspective camera looking at the origin from above and in front, set as
    // the engine's scene while it lives
    class RenderGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            scene.setBackgroundColor(0.12f, 0.12f, 0.16f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 3.0f, 5.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
        }

        void TearDown() override{
            Engine::removeScene(&scene);
        }

        bool render(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            });
        }
    };

}

TEST_F(RenderGpu, UnlitColouredPlane){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    plane.createPlane(4.0f, 4.0f);
    plane.setColor(0.9f, 0.35f, 0.1f);
    plane.setReceiveLights(false);

    ASSERT_TRUE(render()) << "the scene never finished loading";
    EXPECT_GOLDEN("render_unlit_plane");
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {
    void renderLitCube(Primitive& cube, Light& sun){
        cube.createBox(1.5f, 1.5f, 1.5f);
        cube.setColor(0.2f, 0.6f, 0.9f);
        cube.setRotation(0.0f, 30.0f, 0.0f);
        sun.setType(LightType::DIRECTIONAL);
        sun.setDirection(-0.4f, -1.0f, -0.6f);
        sun.setIntensity(1.5f);
        sun.setShadows(false);
    }
}

// Lit Quality Standard is the shader of before S11: the golden written before it still matches
// (a Scene() is High since S11, docs/specs/S11-materials-lighting.md R3)
TEST_F(RenderGpu, LitCube){
    JASPER_REQUIRE_GPU();
    scene.setLitQuality(LitQuality::STANDARD);
    Primitive cube(&scene);
    Light sun(&scene);
    renderLitCube(cube, sun);
    ASSERT_TRUE(render()) << "the scene never finished loading";
    EXPECT_GOLDEN("render_lit_cube");
    EXPECT_NO_ENGINE_ERRORS();
}

// High: specular anti-aliasing and the direct light's multiscatter compensation
TEST_F(RenderGpu, LitCubeHigh){
    JASPER_REQUIRE_GPU();
    ASSERT_EQ(scene.getLitQuality(), LitQuality::HIGH);
    Primitive cube(&scene);
    Light sun(&scene);
    renderLitCube(cube, sun);
    ASSERT_TRUE(render()) << "the scene never finished loading";
    EXPECT_GOLDEN("render_lit_cube_high");
    EXPECT_NO_ENGINE_ERRORS();
}

// A window with nothing to draw into (minimized; a Vulkan image not acquired) reports its swapchain
// invalid with its size and formats still set (VulkanContext, D3D11Context): a frame drawn there
// skips its swapchain passes without an error. A debug sokol failed their begin (the other fields
// must be unset) and its sg_end_pass then ended a pass that never began, which aborted on Vulkan
// (SSRCompositeGpu.ScaledSwapchainBuildsKeepTheirSSRTargets there, where the headless swapchain is
// never valid)
TEST_F(RenderGpu, AnInvalidSwapchainSkipsItsPasses){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    plane.createPlane(4.0f, 4.0f);
    ASSERT_TRUE(render()) << "the scene never finished loading";
    Framebuffer* target = Engine::getFramebuffer();
    struct RestoreSwapchain {
        Framebuffer* target;
        ~RestoreSwapchain() {
            TestSystem::get().swapchainInvalid = false;
            Engine::setFramebuffer(target);
        }
    } restore{target};
    TestSystem::get().swapchainInvalid = true;
    Engine::setFramebuffer(nullptr);
    GpuEnvironment::drawFrames(3);
    EXPECT_NO_ENGINE_ERRORS();
}

// A texture larger than the device takes (a phone's 4096) is drawn at its first mip that fits. Without
// the fix the whole chain went to the graphics API, which refuses it
TEST_F(RenderGpu, ATextureOverTheDevicesLimitStartsAtAMipThatFits){
    JASPER_REQUIRE_GPU();
    EXPECT_EQ(TextureRender::levelsOverLimit(8192, 16, 4096), 1u);
    EXPECT_EQ(TextureRender::levelsOverLimit(100, 16384, 4096), 2u);
    EXPECT_EQ(TextureRender::levelsOverLimit(4096, 4096, 4096), 0u);
    EXPECT_EQ(TextureRender::levelsOverLimit(8192, 8192, 0), 0u) << "no limit known";

    const int limit = SystemRender::getFeatures().maxTextureSize2D;
    ASSERT_GT(limit, 0);
    // (a name of its own in a repeated run: each line comes once for a name and size)
    static int run = 0;
    const std::string name = "over-the-limit-" + std::to_string(run++), pixelsName = name + "-pixels";
    std::vector<std::vector<uint8_t>> pixels;
    std::vector<TextureLevel> levels;
    for (int level = 0; level < 3; level++){
        TextureLevel l;
        l.width = mipDimension(limit * 2, level);
        l.height = mipDimension(8, level);
        pixels.emplace_back(static_cast<size_t>(l.width) * l.height * 4, static_cast<uint8_t>(50 * (level + 1)));
        l.data = pixels.back().data();
        l.size = pixels.back().size();
        levels.push_back(l);
    }
    auto create = [&](TextureRender& texture, size_t count){
        return texture.createTextureLevels(name, TextureType::TEXTURE_2D, GpuTextureFormat::RGBA8, limit * 2, 8, 1,
                                           std::span<const TextureLevel>(levels).first(count), TextureFilter::NEAREST, TextureFilter::NEAREST,
                                           TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE);
    };
    TextureRender texture;
    ASSERT_TRUE(create(texture, 3));
    EXPECT_EQ(texture.getLevelCount(), 2);
    std::vector<uint8_t> read;
    ASSERT_TRUE(readTexture(texture, limit, 4, read));
    EXPECT_EQ(read.front(), 100) << "the second level's pixels";
    EXPECT_EQ(read.back(), 100);
    texture.destroyTexture();

    // no smaller level: refused, with what to do
    LogCapture log;
    TextureRender single;
    EXPECT_FALSE(create(single, 1));
    EXPECT_FALSE(create(single, 1));
    EXPECT_EQ(log.count(D_LOG_ERROR, name), 1u) << "the error names the texture, once";

    // pixels a game makes (an image it downloaded) have no levels yet: shrunk to the limit
    auto data = std::make_shared<std::array<TextureData, 6>>();
    data->at(0) = TextureData(limit * 2, 2, static_cast<unsigned int>(limit * 2 * 2 * 4), ColorFormat::RGBA, 4, pixels[0].data());
    // (twice: a terrain map a game edits is made again at each edit)
    for (int made = 0; made < 2; made++){
        const std::shared_ptr<TextureRender> pooled = TexturePool::get(pixelsName, TextureType::TEXTURE_2D, data, TextureFilter::NEAREST,
                                                                       TextureFilter::NEAREST, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE);
        ASSERT_NE(pooled, nullptr);
        ASSERT_TRUE(readTexture(*pooled, limit, 1, read));
        EXPECT_EQ(read.front(), 50);
        pooled->destroyTexture();
        TexturePool::remove(pixelsName);
    }
    EXPECT_EQ(log.count(D_LOG_WARN, pixelsName), 1u) << "said once";
}

// A window with a 16-bit depth buffer (an EGL config without 24, a WebGL canvas): the 3D camera draws
// into an offscreen target, whose depth has 24 bits, and that is copied to the window. With 24 bits it
// draws into the window as ever, and a UI camera (a 2D scene has no far surfaces) does with any
TEST_F(RenderGpu, AShallowWindowDepthDrawsThe3DCameraOffscreen){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    plane.createPlane(4.0f, 4.0f);
    ASSERT_TRUE(render()) << "the scene never finished loading";
    struct RestoreWindow {
        Framebuffer* target;
        ~RestoreWindow() {
            SystemRender::setSwapchainDepthBits(24);
            Engine::setFramebuffer(target);
        }
    } restore{Engine::getFramebuffer()};
    Engine::setFramebuffer(nullptr);
    // the passes of the camera's own draws: into the window, or not
    const auto cameraPasses = [this](bool window){
        EXPECT_TRUE(render());
        GpuEnvironment::drawFrames(40);     // past the frames a redirect is kept
        int passes = 0;
        for (const PassRecord& pass : SystemRender::getPassList(SystemRender::FRAME_STATS_FRAME, false).passes)
            passes += std::string(pass.label) == "camera" && pass.swapchain == window ? 1 : 0;
        return passes;
    };
    EXPECT_EQ(cameraPasses(true), 1);
    EXPECT_EQ(cameraPasses(false), 0) << "a target a normal window does not need";

    SystemRender::setSwapchainDepthBits(16);
    EXPECT_EQ(cameraPasses(false), 1) << "drawn with 16 bits of depth";
    EXPECT_EQ(cameraPasses(true), 0);
    SystemRender::setSwapchainDepthBits(16);
    EXPECT_EQ(LogCapture::sinceTestStart().count(D_LOG_WARN, "The window has a 16-bit depth buffer"), 1u);

    camera.setType(CameraType::CAMERA_UI);
    EXPECT_EQ(cameraPasses(true), 1) << "a UI camera pays for a target it does not need";
    EXPECT_EQ(cameraPasses(false), 0);
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace RenderGpuTest_cpp
