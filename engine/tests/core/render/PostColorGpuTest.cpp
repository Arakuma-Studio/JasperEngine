// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The vignette's falloffs on the headless device (docs/specs/S94-rendering-anim-gaps.md F19,
// AC19): Radii darkens as smoothstep(start, end, r), r the roundness-scaled radius (1 the middle of
// the screen's edge), untouched inside start and fully darkened past end; Smoothness keeps the
// engine's original maths. Both in the shaders' tail (T0) and in the uber pass (with FXAA). A white
// sky fills the view (the sky's shader applies the post-processing colour as every scene shader).
//
// The background colour (issue #78) is a display colour that the grade, the vignette and the
// dither reach on every tier: without a sky the background takes the same vignette as the sky,
// and its grade in the shaders' tail equals the uber pass's.

#include "Engine.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "object/environment/Skybox.h"
#include "render/FrameReadback.h"
#include "render/SystemRender.h"
#include "sokol/SokolObject.h"
#include "subsystem/RenderSystem.h"
#include "texture/TexturePrepare.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace PostColorGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class PostColorGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Skybox sky{&scene};

        void SetUp() override{
            GpuEnvironment::resetView();
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 0.0f);
            camera.setTarget(0.0f, 0.0f, -1.0f);
            camera.activate();
            sky.setColor(1.0f, 1.0f, 1.0f);
            Engine::setScene(&scene);
        }

        void TearDown() override{
            Engine::removeScene(&scene);
        }

        // the centre row of a frame with these settings, and the view's size
        std::vector<uint8_t> centreRow(const PostProcessingSettings& settings, int& width, int& height){
            scene.setPostProcessing(settings);
            Scene* current = &scene;
            EXPECT_TRUE(GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            }));
            GpuEnvironment::drawFrames(3);
            Framebuffer& target = GpuEnvironment::target();
            width = (int)target.getWidth();
            height = (int)target.getHeight();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), width, height, rgba);
            std::vector<uint8_t> row;
            if (rgba.size() < (size_t)width * height * 4)
                return row;
            const size_t start = (size_t)(height / 2) * width * 4;
            row.assign(rgba.begin() + (std::ptrdiff_t)start, rgba.begin() + (std::ptrdiff_t)(start + (size_t)width * 4));
            return row;
        }

        // every pixel of the centre row within tolerance of 255 * (1 - darkening(r))
        void expectRow(const PostProcessingSettings& settings, const std::function<float(float)>& darkening, int tolerance,
                       const std::string& what){
            expectRowOf(settings, darkening, tolerance, 255.0f, what);
        }

        void expectRowOf(const PostProcessingSettings& settings, const std::function<float(float)>& darkening, int tolerance,
                         float white, const std::string& what){
            int width = 0, height = 0;
            const std::vector<uint8_t> row = centreRow(settings, width, height);
            ASSERT_EQ(row.size(), (size_t)width * 4) << what;
            // the row's pixel centres are half a pixel off the view's centre vertically
            const float halfHeight = 0.5f * (float)height;
            const float dy = 0.5f / halfHeight;
            int worst = 0;
            int worstX = 0;
            for (int x = 0; x < width; x++){
                const float dx = ((float)x + 0.5f - 0.5f * (float)width) / halfHeight;
                const float r = std::sqrt(dx * dx + dy * dy);
                const int expected = (int)std::lround(white * (1.0f - darkening(r)));
                const int diff = std::abs((int)row[(size_t)x * 4] - expected);
                if (diff > worst){
                    worst = diff;
                    worstX = x;
                }
            }
            EXPECT_LE(worst, tolerance) << what << ": the worst pixel is x " << worstX << " (" << (int)row[(size_t)worstX * 4] << ")";
        }

        static PostProcessingSettings vignette(VignetteFalloff falloff){
            PostProcessingSettings settings;
            settings.vignetteEnabled = true;
            settings.vignetteIntensity = 1.0f;
            settings.vignetteRoundness = 1.0f;
            settings.vignetteColor = Vector3(0.0f, 0.0f, 0.0f);
            settings.vignetteFalloff = falloff;
            settings.vignetteStart = 0.4f;
            settings.vignetteEnd = 0.9f;
            settings.vignetteSmoothness = 0.5f;
            return settings;
        }
    };

    float smoothstep(float a, float b, float x){
        const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

}

TEST_F(PostColorGpu, VignetteRadii){
    JASPER_REQUIRE_GPU();
    const PostProcessingSettings radii = vignette(VignetteFalloff::RADII);
    auto darkening = [](float r){ return smoothstep(0.4f, 0.9f, r); };
    expectRow(radii, darkening, 1, "radii in the shaders");
    // the same in the uber pass, which takes the vignette when it runs
    PostProcessingSettings uber = radii;
    uber.fxaaEnabled = true;
    expectRow(uber, darkening, 2, "radii in the uber pass");
    EXPECT_NO_ENGINE_ERRORS();
}

// Smoothness: the falloff over r squared from 0.6 (1 - smoothness), 0.2 + 1.6 smoothness wide
TEST_F(PostColorGpu, VignetteSmoothnessKeepsItsMaths){
    JASPER_REQUIRE_GPU();
    auto darkening = [](float r){
        const float start = 0.6f * (1.0f - 0.5f);
        const float width = 0.2f + 1.6f * 0.5f;
        const float w = std::clamp(r * r / width - start / width, 0.0f, 1.0f);
        return w * w * (3.0f - 2.0f * w);
    };
    expectRow(vignette(VignetteFalloff::SMOOTHNESS), darkening, 1, "smoothness");
    EXPECT_NO_ENGINE_ERRORS();
}

// #78: with no sky the cleared background takes the vignette as the sky does, in the shaders'
// tail (one draw at the far plane, or first in a pass without depth) and in the uber pass
TEST_F(PostColorGpu, BackgroundTakesTheVignette){
    JASPER_REQUIRE_GPU();
    sky.setVisible(false);
    scene.setBackgroundColor(1.0f, 1.0f, 1.0f, 1.0f);
    const PostProcessingSettings radii = vignette(VignetteFalloff::RADII);
    auto darkening = [](float r){ return smoothstep(0.4f, 0.9f, r); };
    expectRow(radii, darkening, 1, "the background in the shaders' tier");
    PostProcessingSettings uber = radii;
    uber.fxaaEnabled = true;
    expectRow(uber, darkening, 2, "the background in the uber pass");
    // a camera without distance sorting draws it first
    camera.setTransparentSort(false);
    expectRow(radii, darkening, 1, "the background drawn first");
    EXPECT_NO_ENGINE_ERRORS();
}

// #78: the background's grade without the uber pass (the clear graded on the CPU) is the uber
// pass's grade of it
TEST_F(PostColorGpu, BackgroundTakesTheGrade){
    JASPER_REQUIRE_GPU();
    sky.setVisible(false);
    scene.setBackgroundColor(0.5f, 0.5f, 0.5f, 1.0f);
    PostProcessingSettings graded;
    graded.colorGradingEnabled = true;
    graded.contrast = 1.6f;
    graded.gain = Vector3(1.2f, 0.9f, 0.7f);
    int width = 0, height = 0;
    const std::vector<uint8_t> tail = centreRow(graded, width, height);
    ASSERT_EQ(tail.size(), (size_t)width * 4);
    PostProcessingSettings uber = graded;
    uber.fxaaEnabled = true;
    const std::vector<uint8_t> pass = centreRow(uber, width, height);
    ASSERT_EQ(pass.size(), (size_t)width * 4);
    const size_t centre = (size_t)(width / 2) * 4;
    for (int c = 0; c < 3; c++){
        EXPECT_NEAR((int)tail[centre + c], (int)pass[centre + c], 2) << "channel " << c;
        EXPECT_GT(std::abs((int)tail[centre + c] - 128), 8) << "channel " << c << " is the ungraded background";
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// The Recorder's linear capture (RenderSystem::setFloatSceneCapture, docs/specs/S27-editor-tools.md):
// the scene as its shaders light it, in half float, whatever the post-processing does with it.

namespace {

    struct FloatCapture {
        FloatCapture(){ RenderSystem::setFloatSceneCapture(true); }
        ~FloatCapture(){ RenderSystem::setFloatSceneCapture(false); }
    };

    // the linear colour of the captured scene at a pixel (rows top first); (-1, -1, -1) without one
    Vector3 floatScenePixel(Scene& scene, float u, float v){
        TextureRender* captured = scene.getSystem<RenderSystem>()->getFloatScene();
        if (!captured)
            return Vector3(-1.0f, -1.0f, -1.0f);
        const int width = captured->getWidth(), height = captured->getHeight();
        std::vector<uint8_t> bytes;
        std::string error;
        EXPECT_TRUE(FrameReadback::readTexture(*captured, width, height, 8, bytes, &error)) << error;
        if (bytes.size() != (size_t)width * height * 8)
            return Vector3(-1.0f, -1.0f, -1.0f);
        uint16_t half[4];
        std::memcpy(half, &bytes[((size_t)(v * height) * width + (size_t)(u * width)) * 8], sizeof(half));
        return Vector3(std::pow(halfToFloat(half[0]), 2.2f), std::pow(halfToFloat(half[1]), 2.2f), std::pow(halfToFloat(half[2]), 2.2f));
    }

    // the sky's colour is given in sRGB
    void setLinearColor(Skybox& sky, float red, float green, float blue){
        sky.setColor(std::pow(red, 1.0f / 2.2f), std::pow(green, 1.0f / 2.2f), std::pow(blue, 1.0f / 2.2f));
    }

    std::vector<uint8_t> viewPixels(){
        Framebuffer& target = GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
        return rgba;
    }

}

TEST_F(PostColorGpu, FloatCaptureKeepsWhatIsBrighterThanWhite){
    JASPER_REQUIRE_GPU();
    setLinearColor(sky, 6.0f, 0.5f, 0.02f);
    // in the upper right quarter alone, so an image turned over or mirrored is another one
    Primitive corner(&scene);
    corner.createWall(10.0f, 10.0f);
    corner.setPosition(5.4f, 5.4f, -4.0f);
    Material material = corner.getMaterial();
    material.baseColorFactor = Vector4(0.25f, 3.0f, 0.25f, 1.0f);
    material.lighting = MaterialLighting::NONE;
    corner.setMaterial(material);
    // everything the capture leaves out: a curve, exposure, a vignette, and FXAA's uber pass
    PostProcessingSettings settings = vignette(VignetteFalloff::RADII);
    settings.tonemap = TonemapMode::ACES;
    settings.exposure = 1.0f;
    for (const bool uber : {false, true}){
        SCOPED_TRACE(uber ? "uber pass" : "in the shaders");
        settings.fxaaEnabled = uber;
        scene.setPostProcessing(settings);
        Scene* current = &scene;
        const auto loaded = [current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); };
        ASSERT_TRUE(GpuEnvironment::runFrames(loaded));
        GpuEnvironment::drawFrames(3);
        RenderSystem& render = *scene.getSystem<RenderSystem>();
        const std::vector<uint8_t> graded = viewPixels();
        const uint32_t targets = render.getSceneInputDetails().viewTargets;
        ASSERT_EQ(render.getFloatScene(), nullptr);
        EXPECT_EQ(SokolObject::getFloatVariantCount(), 0u) << "nothing of it is made while it is off";
        {
            FloatCapture capture;
            ASSERT_TRUE(GpuEnvironment::runFrames(loaded));
            GpuEnvironment::drawFrames(3);
            EXPECT_EQ(render.getFloatSceneRefusal(), "");
            for (const float u : {0.5f, 0.02f}){
                const Vector3 linear = floatScenePixel(scene, u, 0.5f);
                EXPECT_NEAR(linear.x, 6.0f, 0.03f) << "at " << u;
                EXPECT_NEAR(linear.y, 0.5f, 0.003f) << "at " << u;
                EXPECT_NEAR(linear.z, 0.02f, 0.0002f) << "at " << u;
            }
            EXPECT_NEAR(floatScenePixel(scene, 0.9f, 0.1f).y, 3.0f, 0.02f) << "top right";
            EXPECT_NEAR(floatScenePixel(scene, 0.9f, 0.9f).y, 0.5f, 0.003f) << "bottom right";
            EXPECT_NEAR(floatScenePixel(scene, 0.1f, 0.1f).y, 0.5f, 0.003f) << "top left";
            // the view shows the same picture, clipped
            const std::vector<uint8_t> view = viewPixels();
            ASSERT_EQ(view.size(), graded.size());
            const size_t middle = (view.size() / 8) * 4 + (size_t)GpuEnvironment::target().getWidth() * 2;
            EXPECT_EQ((int)view[middle], 255);
            EXPECT_NEAR((int)view[middle + 1], (int)std::lround(255.0f * std::pow(0.5f, 1.0f / 2.2f)), 1);
            EXPECT_GT(SokolObject::getFloatVariantCount(), 0u);
            EXPECT_FALSE(SokolObject::hasFloatVariantFailed());
            const std::vector<std::string> leftOut = render.getFloatSceneLeftOut();
            ASSERT_EQ(leftOut.size(), 1u);
            EXPECT_NE(leftOut[0].find("post-processing"), std::string::npos) << leftOut[0];
        }
        // off again: the graded picture, and none of the capture's targets and pipelines
        ASSERT_TRUE(GpuEnvironment::runFrames(loaded));
        GpuEnvironment::drawFrames(3);
        EXPECT_EQ(render.getFloatScene(), nullptr);
        EXPECT_EQ(SokolObject::getFloatVariantCount(), 0u);
        EXPECT_EQ(render.getSceneInputDetails().viewTargets, targets);
        EXPECT_EQ(viewPixels(), graded);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(PostColorGpu, FloatCaptureDrawsMultisampled){
    JASPER_REQUIRE_GPU();
    if (!SystemRender::getFeatures().msaaRGBA16F || FramebufferRender::getMaxMsaaSamples(4) < 4)
        GTEST_SKIP() << "no multisampled half-float targets on this device";
    setLinearColor(sky, 0.25f, 0.25f, 0.25f);
    Primitive wall(&scene);
    wall.createWall(2.0f, 2.0f);
    wall.setPosition(0.0f, 0.0f, -4.0f);
    wall.setRotation(0.0f, 0.0f, 20.0f);
    Material material = wall.getMaterial();
    material.baseColorFactor = Vector4(5.0f, 5.0f, 5.0f, 1.0f);
    material.lighting = MaterialLighting::NONE;
    wall.setMaterial(material);
    PostProcessingSettings settings;
    settings.msaaSamples = 4;
    scene.setPostProcessing(settings);
    FloatCapture capture;
    Scene* current = &scene;
    ASSERT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    GpuEnvironment::drawFrames(3);
    EXPECT_NEAR(floatScenePixel(scene, 0.5f, 0.5f).x, 5.0f, 0.03f);
    EXPECT_NEAR(floatScenePixel(scene, 0.02f, 0.5f).x, 0.25f, 0.002f);
    // the samples of an edge resolve to values between the two
    int between = 0;
    for (int i = 0; i < 400; i++){
        const float value = floatScenePixel(scene, 0.25f + 0.25f * (float)i / 400.0f, 0.4f).x;
        between += value > 0.3f && value < 4.8f;
    }
    EXPECT_GT(between, 0);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(PostColorGpu, FloatCaptureRefusesAFixedResolution){
    JASPER_REQUIRE_GPU();
    scene.setFixedResolutionSize(320, 180);
    scene.setFixedResolutionEnabled(true);
    FloatCapture capture;
    Scene* current = &scene;
    ASSERT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    GpuEnvironment::drawFrames(2);
    RenderSystem& render = *scene.getSystem<RenderSystem>();
    EXPECT_NE(render.getFloatSceneRefusal().find("Fixed Resolution"), std::string::npos) << render.getFloatSceneRefusal();
    EXPECT_EQ(render.getFloatScene(), nullptr);
    const std::vector<uint8_t> view = viewPixels();
    ASSERT_FALSE(view.empty());
    EXPECT_EQ((int)view[(view.size() / 8) * 4], 255) << "the view is drawn as without the capture";
}

// the Recorder's sub-pixel offset: here of whole pixels, so the image is the same one, moved
TEST_F(PostColorGpu, ProjectionJitterMovesTheImage){
    JASPER_REQUIRE_GPU();
    struct Jitter {
        ~Jitter(){ RenderSystem::setProjectionJitter(Vector2(0.0f, 0.0f)); }
    } reset;
    sky.setColor(0.2f, 0.2f, 0.2f);
    Primitive wall(&scene);
    wall.createWall(2.0f, 2.0f);
    wall.setPosition(0.0f, 0.0f, -4.0f);
    Material material = wall.getMaterial();
    material.baseColorFactor = Vector4(1.0f, 0.5f, 0.0f, 1.0f);
    material.lighting = MaterialLighting::NONE;
    wall.setMaterial(material);
    Scene* current = &scene;
    ASSERT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    GpuEnvironment::drawFrames(3);
    const std::vector<uint8_t> still = viewPixels();
    const int width = (int)GpuEnvironment::target().getWidth(), height = (int)GpuEnvironment::target().getHeight();
    ASSERT_EQ(still.size(), (size_t)width * height * 4);

    constexpr int kPixels = 8;
    RenderSystem::setProjectionJitter(Vector2(2.0f * kPixels / (float)width, 0.0f));
    GpuEnvironment::drawFrames(2);
    const std::vector<uint8_t> moved = viewPixels();
    ASSERT_EQ(moved.size(), still.size());
    int changed = 0, wrong = 0;
    for (int y = 0; y < height; y++){
        for (int x = kPixels; x < width; x++){
            const uint8_t* now = &moved[((size_t)y * width + x) * 4];
            changed += std::memcmp(now, &still[((size_t)y * width + x) * 4], 3) != 0 ? 1 : 0;
            wrong += std::memcmp(now, &still[((size_t)y * width + x - kPixels) * 4], 3) != 0 ? 1 : 0;
        }
    }
    EXPECT_GT(changed, height) << "both sides of the wall moved";
    EXPECT_LE(wrong, height / 8) << "(a sample on an edge may fall to either side)";

    RenderSystem::setProjectionJitter(Vector2(0.0f, 0.0f));
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(viewPixels(), still) << "back where it was, with no camera moved";

    // the main camera changes during a take: the last one keeps no offset, whichever of the two is
    // updated first
    Camera second(&scene);
    second.setType(CameraType::CAMERA_PERSPECTIVE);
    const auto projectionOf = [this](Camera& of){ return scene.getComponent<CameraComponent>(of.getEntity()).projectionMatrix; };
    for (const auto& [from, to] : {std::pair<Camera*, Camera*>(&camera, &second), std::pair<Camera*, Camera*>(&second, &camera)}){
        SCOPED_TRACE(from == &camera ? "to the later camera" : "to the earlier camera");
        from->activate();
        GpuEnvironment::drawFrames(2);
        const Matrix4 before = projectionOf(*from);
        RenderSystem::setProjectionJitter(Vector2(2.0f * kPixels / (float)width, 0.0f));
        GpuEnvironment::drawFrames(2);
        ASSERT_FALSE(projectionOf(*from) == before);
        to->activate();
        GpuEnvironment::drawFrames(2);
        RenderSystem::setProjectionJitter(Vector2(0.0f, 0.0f));
        GpuEnvironment::drawFrames(2);
        EXPECT_TRUE(projectionOf(*from) == before);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace PostColorGpuTest_cpp
