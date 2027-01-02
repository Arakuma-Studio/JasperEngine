// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The atmosphere on the headless device (docs/specs/S12-atmosphere.md): height fog goldens in
// perspective, orthographic and Sky colour mode (AC4), the volumetric fog's handoff to the
// analytic fog (AC5), light shafts (AC6), Local Volumetric Fog volumes (AC7), the clouds in both
// modes with converged frames bit-identical (AC8), the zero-cost rule (AC2), transparents (AC16) and
// the volumetric fog at their depth (the fog slices), and the RGBA8 targets (R14); the Lit colour mode under day and night (docs/specs/S101-vapor.md AC5)
// and with volumes (AC17). Goldens in engine/tests/core/golden/atmosphere_*.png, made on
// glcore (JASPER_TEST_UPDATE_GOLDEN=1) and matched on Vulkan.

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Outline.h"
#include "object/ParticleSystem.h"
#include "object/Primitive.h"
#include "object/Sprite.h"
#include "object/TextMesh.h"
#include "object/environment/Fog.h"
#include "object/environment/LocalVolumetricFog.h"
#include "object/environment/VolumetricClouds.h"
#include "object/environment/Skybox.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/AtmosphereRenderer.h"
#include "render/AtmospherePresets.h"
#include "render/FogProfile.h"
#include "render/FogResolve.h"
#include "object/environment/FogZone.h"
#include "pool/ShaderPool.h"
#include "profiler/GpuMemory.h"
#include "render/RenderStats.h"
#include "render/SystemRender.h"
#include "shader/ShaderManifest.h"
#include "sokol_gfx.h"
#include "texture/Material.h"
#include "texture/MaterialPbr.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "HeadlessContext.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "render/FrameReadback.h"
#include "texture/TexturePrepare.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace AtmosphereGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // the spec's golden tolerance: mean difference 1/255, 99% of the pixels within 8/255. The
    // goldens are glcore's; another backend is held to AC11's cross-backend bound (mean 3/255),
    // with up to 5% of the pixels over 8/255 (the thin cloud edges near the horizon move)
    CompareOptions atmosphereGoldenTolerance(){
        CompareOptions options;
        const bool goldenBackend = std::strcmp(HeadlessContext::getBackendName(), "glcore") == 0;
        options.pixelThreshold = 8;
        options.maxBadFraction = goldenBackend ? 0.01 : 0.05;
        options.maxMeanDiff = goldenBackend ? 1.0 : 3.0;
        return options;
    }

    std::vector<uint8_t> readAtmosphereTarget(){
        Framebuffer& target = GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
        return rgba;
    }

    // mean over the pixels of the largest channel difference (0..255)
    double atmosphereMeanDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
        if (a.size() != b.size() || a.empty())
            return 255.0;
        double sum = 0.0;
        const size_t pixels = a.size() / 4;
        for (size_t i = 0; i < pixels; i++){
            int largest = 0;
            for (int c = 0; c < 3; c++)
                largest = std::max(largest, std::abs((int)a[i * 4 + c] - (int)b[i * 4 + c]));
            sum += largest;
        }
        return sum / (double)pixels;
    }

    // Rec. 709 luminance of the mean colour of a w x h block at (x, y), rows top first
    double atmosphereLuminance(const std::vector<uint8_t>& rgba, int x, int y, int w, int h){
        const int width = (int)GpuEnvironment::target().getWidth();
        double r = 0.0, g = 0.0, b = 0.0;
        for (int j = y; j < y + h; j++){
            for (int i = x; i < x + w; i++){
                const size_t p = ((size_t)j * width + i) * 4;
                r += rgba[p];
                g += rgba[p + 1];
                b += rgba[p + 2];
            }
        }
        const double n = (double)(w * h);
        return 0.2126 * r / n + 0.7152 * g / n + 0.0722 * b / n;
    }

    // the largest difference (0..255) of the mean colours of an 8 x 8 block of two pictures
    double atmosphereLargestBlockDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
        const int width = (int)GpuEnvironment::target().getWidth();
        const int height = (int)GpuEnvironment::target().getHeight();
        double largest = 0.0;
        for (int y = 0; y + 8 <= height; y += 8){
            for (int x = 0; x + 8 <= width; x += 8)
                largest = std::max(largest, std::abs(atmosphereLuminance(a, x, y, 8, 8) - atmosphereLuminance(b, x, y, 8, 8)));
        }
        return largest;
    }

    // the target pixel a world point is drawn at (rows top first)
    bool project(const Camera& camera, const Vector3& world, int& x, int& y){
        const Vector4 clip = camera.getViewProjectionMatrix() * Vector4(world.x, world.y, world.z, 1.0f);
        if (clip.w <= 0.0f)
            return false;
        const float width = (float)GpuEnvironment::target().getWidth();
        const float height = (float)GpuEnvironment::target().getHeight();
        x = (int)std::lround((clip.x / clip.w * 0.5f + 0.5f) * width);
        y = (int)std::lround((1.0f - (clip.y / clip.w * 0.5f + 0.5f)) * height);
        return x >= 0 && y >= 0 && x < (int)width && y < (int)height;
    }

    // a dark box turned against the pixel grid, with an outline of its colour: its silhouette lies
    // between two alike surfaces
    struct OutlinedBox{
        Primitive box;
        Outline outline;
        OutlinedBox(Scene* scene, const Vector3& position, float size): box(scene), outline(scene, box.getEntity()){
            box.createBox(size, size, size * 0.2f);
            box.setPosition(position.x, position.y, position.z);
            box.setRotation(0.0f, 0.0f, 13.0f);
            box.setColor(0.02f, 0.02f, 0.02f);
            outline.setColor(Vector4(0.02f, 0.02f, 0.02f, 1.0f));
            outline.setWidth(6.0f);
        }
    };

    class AtmosphereGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        std::vector<std::unique_ptr<Primitive>> primitives;

        void SetUp() override{
            scene.setBackgroundColor(0.42f, 0.58f, 0.82f, 1.0f);
            // the goldens were drawn before S11's Lit Quality: Standard is that shader exactly
            scene.setLitQuality(LitQuality::STANDARD);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.activate();
            Engine::setScene(&scene);
            Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
        }

        void TearDown() override{
            Engine::resetAtmosphereQuality();
            AtmosphereRenderer::setForceLowPrecisionTargets(false);
            Engine::removeScene(&scene);
        }

        RenderSystem& renderSystem(){
            return *scene.getSystem<RenderSystem>();
        }

        bool render(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            });
        }

        // How far (0..255) the picture at MSAA 4x leaves the colours the same pixel and its neighbours
        // have without it, at most: 0 where 4x only smooths edges. With outlined, the pixels its outline
        // touches at 4x are left out and counted in atOutline
        int multisampledDeviation(const char* name, OutlinedBox* outlined = nullptr, int* atOutline = nullptr){
            scene.setPostProcessing(PostProcessingSettings());
            EXPECT_TRUE(render());
            const std::vector<uint8_t> single = readAtmosphereTarget();
            PostProcessingSettings multisampled;
            multisampled.msaaSamples = 4;
            scene.setPostProcessing(multisampled);
            EXPECT_TRUE(render());
            const std::vector<uint8_t> samples = readAtmosphereTarget();
            EXPECT_GT(atmosphereMeanDifference(single, samples), 0.0) << name << ": MSAA is on";
            std::vector<uint8_t> bare;
            if (outlined){
                outlined->outline.setEnabled(false);
                EXPECT_TRUE(render());
                bare = readAtmosphereTarget();
                outlined->outline.setEnabled(true);
            }
            const int width = (int)GpuEnvironment::target().getWidth();
            const int height = (int)GpuEnvironment::target().getHeight();
            int largest = 0, largestAtOutline = 0, outlinePixels = 0;
            for (int y = 1; y < height - 1; y++){
                for (int x = 1; x < width - 1; x++){
                    const size_t pixel = ((size_t)y * width + x) * 4;
                    const bool touched = outlined && !std::equal(&samples[pixel], &samples[pixel] + 3, &bare[pixel]);
                    outlinePixels += touched;
                    int& worst = touched ? largestAtOutline : largest;
                    for (int c = 0; c < 3; c++){
                        int low = 255, high = 0;
                        for (int n = 0; n < 9; n++){
                            const int value = single[((size_t)(y + n / 3 - 1) * width + x + n % 3 - 1) * 4 + c];
                            low = std::min(low, value);
                            high = std::max(high, value);
                        }
                        const int value = samples[pixel + c];
                        worst = std::max({worst, low - value, value - high});
                    }
                }
            }
            std::printf("[atmosphere] %s: MSAA 4x leaves the colours of 1x by at most %d\n", name, largest);
            if (outlined){
                std::printf("[atmosphere] %s: and by at most %d in the %d pixels of the outline\n", name, largestAtOutline, outlinePixels);
                EXPECT_GT(outlinePixels, 100) << name;
                EXPECT_LT(outlinePixels, width * height / 20) << name << ": the outline alone is left out";
                *atOutline = largestAtOutline;
            }
            return largest;
        }

        Primitive& box(const Vector3& position, const Vector3& size, const Vector3& color){
            primitives.push_back(std::make_unique<Primitive>(&scene));
            Primitive& primitive = *primitives.back();
            primitive.createBox(size.x, size.y, size.z);
            primitive.setPosition(position.x, position.y + size.y * 0.5f, position.z);
            primitive.setColor(color.x, color.y, color.z);
            return primitive;
        }

        Primitive& ground(float size, const Vector3& color){
            primitives.push_back(std::make_unique<Primitive>(&scene));
            Primitive& primitive = *primitives.back();
            primitive.createPlane(size, size);
            primitive.setColor(color.x, color.y, color.z);
            return primitive;
        }

        // a ground with buildings at rising distances and a low sun
        void buildValley(Light& sun){
            ground(1200.0f, Vector3(0.35f, 0.42f, 0.30f));
            for (int i = 0; i < 8; i++){
                const float z = -15.0f - 30.0f * (float)i;
                const float x = (i % 2 ? -1.0f : 1.0f) * (6.0f + 3.0f * (float)i);
                box(Vector3(x, 0.0f, z), Vector3(5.0f, 8.0f + 4.0f * (float)i, 5.0f), Vector3(0.7f, 0.66f, 0.6f));
            }
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-0.35f, -0.25f, -1.0f);
            sun.setColor(1.0f, 0.86f, 0.7f);
            sun.setIntensity(2.0f);
            sun.setShadows(false);
        }

        void valleyFog(Fog& fog){
            fog.setType(FogType::HEIGHT);
            fog.setColor(0.62f, 0.68f, 0.78f);
            fog.setAttenuationDistance(90.0f);
            fog.setBaseHeight(0.0f);
            fog.setMaximumHeight(30.0f);
            fog.setDirectionalInscattering(0.5f);
            fog.setAnisotropy(0.6f);
            fog.setMaxFogDistance(3000.0f);
        }

        // a Lit fog of the valley: its look comes from the scene's light (docs/specs/S101-vapor.md R12)
        void litFog(Fog& fog){
            valleyFog(fog);
            fog.setColorMode(FogColorMode::LIT);
            fog.setAlbedo(Vector3(0.88f, 0.92f, 1.0f));
            fog.setAmbientMultiplier(1.5f);
            fog.setEmissive(Vector3(0.03f, 0.03f, 0.04f));
        }

        // a sealed room the sun does not reach, seen from inside, in a height fog as volumetric as asked
        void sealedRoom(Light& sun, Fog& fog){
            const Vector3 grey(0.25f, 0.22f, 0.2f);
            box(Vector3(0.0f, -1.0f, 0.0f), Vector3(14.0f, 1.0f, 14.0f), grey);
            box(Vector3(0.0f, 6.0f, 0.0f), Vector3(14.0f, 1.0f, 14.0f), grey);
            box(Vector3(-6.5f, 0.0f, 0.0f), Vector3(1.0f, 6.0f, 14.0f), grey);
            box(Vector3(6.5f, 0.0f, 0.0f), Vector3(1.0f, 6.0f, 14.0f), grey);
            box(Vector3(0.0f, 0.0f, -6.5f), Vector3(14.0f, 6.0f, 1.0f), grey);
            box(Vector3(0.0f, 0.0f, 6.5f), Vector3(14.0f, 6.0f, 1.0f), grey);
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(0.3f, -1.0f, -0.4f);
            sun.setIntensity(2.0f);
            sun.setShadows(true);
            scene.setGlobalIllumination(0.3f, Vector3(1.0f, 1.0f, 1.0f));
            fog.setType(FogType::HEIGHT);
            fog.setColor(0.1f, 0.1f, 0.15f);
            fog.setAttenuationDistance(25.0f);
            fog.setBaseHeight(20.0f);
            fog.setMaximumHeight(60.0f);
            fog.setAnisotropy(0.0f);
            fog.setVolumetricDistance(40.0f);
            camera.setPosition(0.0f, 3.0f, 5.0f);
            camera.setTarget(0.0f, 2.5f, -6.0f);
            camera.setFarClip(100.0f);
        }

        const AtmosphereInfo& info(){
            return renderSystem().getAtmosphereInfo(0);
        }

        // for a test of many volumetric pictures that compares them with each other, not with a golden: a
        // quarter of the pixels to march (the slices are as many whatever the view). Each test starts at the whole view
        static void smallView(){
            GpuEnvironment::setView(320, 180, 320, 180, Scaling::FITWIDTH);
        }
    };

}

TEST_F(AtmosphereGpu, NothingRunsWithoutAtmosphere){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    ASSERT_TRUE(render());
    EXPECT_TRUE(info().passes.empty());
    EXPECT_EQ(info().vramBytes, 0u);

    // a distance fog runs none either
    Fog fog(&scene);
    fog.setType(FogType::EXPONENTIAL);
    fog.setDensity(0.01f);
    ASSERT_TRUE(render());
    EXPECT_TRUE(info().passes.empty());

    // a height fog without sky fill: still none
    valleyFog(fog);
    fog.setSkyFill(false);
    ASSERT_TRUE(render());
    EXPECT_TRUE(info().passes.empty());
    EXPECT_EQ(info().vramBytes, 0u);

    // with sky fill: the sky composite alone
    fog.setSkyFill(true);
    ASSERT_TRUE(render());
    ASSERT_EQ(info().passes.size(), 1u);
    EXPECT_EQ(info().passes[0], "Atmosphere/SkyComposite");
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, HeightFogValley){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    valleyFog(fog);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    EXPECT_GOLDEN_OPTIONS("atmosphere_valley", atmosphereGoldenTolerance());
    EXPECT_TRUE(info().heightFog);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, HeightFogOrthographic){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.5f, -1.0f, -0.3f);
    sun.setShadows(false);
    ground(200.0f, Vector3(0.4f, 0.4f, 0.42f));
    // a tall tower: its top is above the fog, its foot in it
    box(Vector3(0.0f, 0.0f, 0.0f), Vector3(4.0f, 40.0f, 4.0f), Vector3(0.85f, 0.3f, 0.25f));
    box(Vector3(14.0f, 0.0f, -10.0f), Vector3(4.0f, 6.0f, 4.0f), Vector3(0.25f, 0.5f, 0.85f));
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.9f, 0.9f, 0.92f);
    fog.setAttenuationDistance(25.0f);
    fog.setBaseHeight(2.0f);
    fog.setMaximumHeight(24.0f);
    fog.setDirectionalInscattering(0.0f);
    camera.setType(CameraType::CAMERA_ORTHO);
    camera.setOrtho(-40.0f, 40.0f, -22.5f, 22.5f, 1.0f, 400.0f);
    camera.setPosition(60.0f, 60.0f, 60.0f);
    camera.setTarget(0.0f, 10.0f, 0.0f);
    ASSERT_TRUE(render());
    EXPECT_GOLDEN_OPTIONS("atmosphere_ortho_iso", atmosphereGoldenTolerance());

    // the fog varies with world height (not with the ortho depth): the tower's top keeps its
    // red, its foot takes the fog's white
    const std::vector<uint8_t> image = readAtmosphereTarget();
    int topX = 0, topY = 0, footX = 0, footY = 0;
    ASSERT_TRUE(project(camera, Vector3(1.9f, 22.0f, 1.9f), topX, topY));
    ASSERT_TRUE(project(camera, Vector3(1.9f, 1.0f, 1.9f), footX, footY));
    const int width = (int)GpuEnvironment::target().getWidth();
    const uint8_t* top = &image[((size_t)topY * width + topX) * 4];
    const uint8_t* foot = &image[((size_t)footY * width + footX) * 4];
    // red over blue: the colour of the tower shows at the top, washed towards white at the foot
    EXPECT_GT((int)top[0] - (int)top[2], 60);
    EXPECT_LT((int)foot[0] - (int)foot[2], (int)top[0] - (int)top[2] - 40);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, HeightFogSkyColorModeFromACubemap){
    JASPER_REQUIRE_GPU();
    // a cube map sky: blue above, a warm horizon (reddish towards +X, greenish towards -X)
    const int size = 32;
    static std::vector<uint8_t> faces[6];
    for (int f = 0; f < 6; f++){
        faces[f].assign((size_t)size * size * 4, 255);
        for (int y = 0; y < size; y++){
            for (int x = 0; x < size; x++){
                uint8_t* p = &faces[f][((size_t)y * size + x) * 4];
                float r = 0.25f, g = 0.45f, b = 0.85f;           // the zenith's blue (and the nadir's)
                if (f != 2 && f != 3){
                    // the side faces: a band of colour at the horizon (the middle rows, so the
                    // faces' row order does not matter)
                    const float t = std::clamp(((float)y + 0.5f - size * 0.5f) / (size * 0.5f), -1.0f, 1.0f);
                    const float warm = 1.0f - std::min(std::fabs(t) * 3.0f, 1.0f);
                    const Vector3 horizon = f == 0 ? Vector3(0.95f, 0.55f, 0.35f) : (f == 1 ? Vector3(0.55f, 0.85f, 0.45f) : Vector3(0.9f, 0.75f, 0.5f));
                    r = r + (horizon.x - r) * warm;
                    g = g + (horizon.y - g) * warm;
                    b = b + (horizon.z - b) * warm;
                }
                p[0] = (uint8_t)std::lround(r * 255.0f);
                p[1] = (uint8_t)std::lround(g * 255.0f);
                p[2] = (uint8_t)std::lround(b * 255.0f);
            }
        }
    }
    auto face = [&](int f){
        return TextureData(size, size, (unsigned int)faces[f].size(), ColorFormat::RGBA, 4, faces[f].data());
    };
    Skybox sky(&scene);
    sky.setTextures("atmosphere-test-sky", face(0), face(1), face(2), face(3), face(4), face(5));

    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    valleyFog(fog);
    fog.setColorMode(FogColorMode::SKY);
    fog.setSkyFillAngle(8.0f);
    camera.setPosition(0.0f, 6.0f, 30.0f);
    camera.setTarget(40.0f, 6.0f, -60.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    EXPECT_EQ(info().horizonSource, "cubemap");
    EXPECT_GOLDEN_OPTIONS("atmosphere_sky_mode_cubemap", atmosphereGoldenTolerance());
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, VolumetricFogHandsOffToTheAnalyticFog){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    valleyFog(fog);
    fog.setVolumetricDistance(70.0f);
    // looking down the valley floor: every pixel is geometry
    camera.setPosition(0.0f, 14.0f, 30.0f);
    camera.setTarget(0.0f, 0.0f, -60.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> analytic = readAtmosphereTarget();
    const int width = (int)GpuEnvironment::target().getWidth();
    const int height = (int)GpuEnvironment::target().getHeight();
    writePng(getOutputDirectory() + "/atmosphere_handoff_analytic.png", analytic, width, height);

    fog.setVolumetric(true);
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);
        ASSERT_TRUE(render());
        EXPECT_TRUE(info().volumetricActive) << AtmosphereTiers::getName(quality);
        const std::vector<uint8_t> volumetric = readAtmosphereTarget();
        writePng(getOutputDirectory() + "/atmosphere_handoff_" + AtmosphereTiers::getName(quality) + ".png", volumetric, width, height);
        const double difference = atmosphereMeanDifference(analytic, volumetric);
        std::printf("[atmosphere] handoff %s: mean difference %.3f\n", AtmosphereTiers::getName(quality), difference);
        EXPECT_LE(difference, 2.0) << AtmosphereTiers::getName(quality);
    }

    // multisampled: the composite reads the resolved colour and writes every sample
    PostProcessingSettings multisampled;
    multisampled.msaaSamples = 4;
    scene.setPostProcessing(multisampled);
    fog.setVolumetric(false);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> analyticSamples = readAtmosphereTarget();
    EXPECT_GT(atmosphereMeanDifference(analytic, analyticSamples), 0.0) << "MSAA smooths the buildings' edges";
    fog.setVolumetric(true);
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);
        ASSERT_TRUE(render());
        EXPECT_TRUE(info().volumetricActive) << AtmosphereTiers::getName(quality);
        const double difference = atmosphereMeanDifference(analyticSamples, readAtmosphereTarget());
        std::printf("[atmosphere] handoff MSAA 4x %s: mean difference %.3f\n", AtmosphereTiers::getName(quality), difference);
        EXPECT_LE(difference, 2.0) << AtmosphereTiers::getName(quality) << " MSAA 4x";
    }
    scene.setPostProcessing(PostProcessingSettings());

    // the Lit colour mode hands off the same (docs/specs/S101-vapor.md R12, AC17): the march scatters
    // the untinted light by the albedo and adds the emissive, as the analytic fog has them folded
    Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
    fog.setVolumetric(false);
    fog.setColorMode(FogColorMode::LIT);
    fog.setAlbedo(Vector3(0.2f, 0.6f, 1.0f));
    fog.setAmbientMultiplier(2.0f);
    fog.setEmissive(Vector3(0.15f, 0.08f, 0.0f));
    scene.setGlobalIllumination(0.4f, Vector3(0.7f, 0.8f, 1.0f));
    ASSERT_TRUE(render());
    const std::vector<uint8_t> litAnalytic = readAtmosphereTarget();
    writePng(getOutputDirectory() + "/atmosphere_handoff_lit_analytic.png", litAnalytic, width, height);
    // Lit is not the Color mode's look
    EXPECT_GE(atmosphereMeanDifference(analytic, litAnalytic), 10.0);
    fog.setVolumetric(true);
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);
        ASSERT_TRUE(render());
        EXPECT_TRUE(info().volumetricActive) << AtmosphereTiers::getName(quality);
        const std::vector<uint8_t> volumetric = readAtmosphereTarget();
        writePng(getOutputDirectory() + "/atmosphere_handoff_lit_" + AtmosphereTiers::getName(quality) + ".png", volumetric, width, height);
        const double difference = atmosphereMeanDifference(litAnalytic, volumetric);
        std::printf("[atmosphere] handoff lit %s: mean difference %.3f\n", AtmosphereTiers::getName(quality), difference);
        EXPECT_LE(difference, 2.0) << AtmosphereTiers::getName(quality);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// docs/specs/S101-vapor.md AC5: one Lit fog under a noon sun and on a moonlit night takes each
// scene's light; its Color is not used
TEST_F(AtmosphereGpu, LitFogDay){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    sun.setDirection(-0.2f, -1.0f, -0.35f);
    sun.setColor(1.0f, 0.97f, 0.92f);
    sun.setIntensity(3.0f);
    scene.setGlobalIllumination(0.6f, Vector3(0.55f, 0.7f, 1.0f));
    Fog fog(&scene);
    litFog(fog);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    EXPECT_GOLDEN_OPTIONS("atmosphere_lit_day", atmosphereGoldenTolerance());
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, LitFogNight){
    JASPER_REQUIRE_GPU();
    scene.setBackgroundColor(0.02f, 0.03f, 0.06f, 1.0f);
    Light moon(&scene);
    buildValley(moon);
    moon.setDirection(-0.3f, -0.6f, -1.0f);
    moon.setColor(0.55f, 0.65f, 1.0f);
    moon.setIntensity(0.15f);
    scene.setGlobalIllumination(0.08f, Vector3(0.3f, 0.35f, 0.6f));
    Fog fog(&scene);
    litFog(fog);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    EXPECT_GOLDEN_OPTIONS("atmosphere_lit_night", atmosphereGoldenTolerance());
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, LowPrecisionTargetsMatchFloatOnes){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    valleyFog(fog);
    fog.setVolumetric(true);
    fog.setNoiseIntensity(0.6f);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> floatTargets = readAtmosphereTarget();
    AtmosphereRenderer::setForceLowPrecisionTargets(true);
    ASSERT_TRUE(render());
    EXPECT_FALSE(info().floatTargets);
    EXPECT_LE(atmosphereMeanDifference(floatTargets, readAtmosphereTarget()), 3.0);

    // a bright sun behind a short volumetric distance: the target holds far more light than its near part
    // has opacity
    PostProcessingSettings dark;
    dark.exposure = 0.1f;
    scene.setPostProcessing(dark);
    sun.setIntensity(20.0f);
    fog.setNoiseIntensity(0.0f);
    fog.setVolumetricDistance(5.0f);
    fog.setVolumetric(false);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> analytic = readAtmosphereTarget();
    fog.setVolumetric(true);
    for (bool low : {false, true}){
        AtmosphereRenderer::setForceLowPrecisionTargets(low);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> image = readAtmosphereTarget();
        writePng(getOutputDirectory() + (low ? "/atmosphere_bright_rgba8.png" : "/atmosphere_bright_float.png"), image,
                 (int)GpuEnvironment::target().getWidth(), (int)GpuEnvironment::target().getHeight());
        const double difference = atmosphereMeanDifference(analytic, image);
        std::printf("[atmosphere] bright sun, %s targets: mean difference %.3f, largest block %.1f\n", low ? "RGBA8" : "float", difference,
                    atmosphereLargestBlockDifference(analytic, image));
        EXPECT_LE(difference, 2.0) << low;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// Dark fog in the 8-bit targets: what is left of the float picture's colours after averaging blocks of
// pixels is a band (the dither averages out). Without the square root and the dither its steps were
// several of the 255 levels wide
TEST_F(AtmosphereGpu, LowPrecisionDarkFogHasNoBands){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    sun.setIntensity(0.05f);
    Fog fog(&scene);
    valleyFog(fog);
    fog.setColor(0.02f, 0.025f, 0.04f);
    fog.setVolumetric(true);
    fog.setNoiseIntensity(0.0f);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> floatTargets = readAtmosphereTarget();
    AtmosphereRenderer::setForceLowPrecisionTargets(true);
    ASSERT_TRUE(render());
    ASSERT_FALSE(info().floatTargets);
    const std::vector<uint8_t> low = readAtmosphereTarget();
    const int width = (int)GpuEnvironment::target().getWidth(), height = (int)GpuEnvironment::target().getHeight();
    writePng(getOutputDirectory() + "/atmosphere_dark_float.png", floatTargets, width, height);
    writePng(getOutputDirectory() + "/atmosphere_dark_rgba8.png", low, width, height);
    const double block = atmosphereLargestBlockDifference(floatTargets, low);
    std::printf("[atmosphere] dark fog, RGBA8 targets: mean difference %.3f, largest block %.2f\n", atmosphereMeanDifference(floatTargets, low), block);
    EXPECT_LE(block, 1.0);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    // a roof over the scene with one gap the sun shines through: a lit slab of fog among the
    // shadowed one, along the view (light shafts)
    struct ShaftsScene{
        Light sun;
        Fog fog;
        explicit ShaftsScene(Scene* scene): sun(scene), fog(scene){}
    };

}

TEST_F(AtmosphereGpu, LightShafts){
    JASPER_REQUIRE_GPU();
    ShaftsScene shafts(&scene);
    ground(400.0f, Vector3(0.2f, 0.2f, 0.2f));
    box(Vector3(0.0f, 0.0f, -60.0f), Vector3(160.0f, 30.0f, 2.0f), Vector3(0.08f, 0.08f, 0.1f));
    // a roof at 12 m over the camera and the view, in two parts with a gap at x 9..17
    box(Vector3(-35.5f, 12.0f, -24.0f), Vector3(89.0f, 1.0f, 72.0f), Vector3(0.1f, 0.1f, 0.1f));
    box(Vector3(49.0f, 12.0f, -24.0f), Vector3(64.0f, 1.0f, 72.0f), Vector3(0.1f, 0.1f, 0.1f));
    shafts.sun.setType(LightType::DIRECTIONAL);
    // falling to +X: the beam through the gap reaches x 6..14 at the camera's height
    shafts.sun.setDirection(0.35f, -1.0f, 0.0f);
    shafts.sun.setIntensity(1.0f);
    shafts.sun.setShadows(true);
    shafts.fog.setType(FogType::HEIGHT);
    shafts.fog.setColor(0.02f, 0.02f, 0.03f);
    shafts.fog.setAttenuationDistance(40.0f);
    shafts.fog.setBaseHeight(20.0f);
    shafts.fog.setMaximumHeight(60.0f);
    shafts.fog.setDirectionalInscattering(0.5f);
    // isotropic: without shadows two columns mirrored about the view see the same fog
    shafts.fog.setAnisotropy(0.0f);
    shafts.fog.setVolumetric(true);
    shafts.fog.setVolumetricDistance(80.0f);
    shafts.fog.setSkyFill(false);
    camera.setPosition(0.0f, 3.0f, 10.0f);
    camera.setTarget(0.0f, 3.0f, -60.0f);
    camera.setFarClip(150.0f);

    // two columns mirrored about the view, at the horizon: the right one crosses the beam
    const int height = (int)GpuEnvironment::target().getHeight();
    int litX = 0, litY = 0, shadowX = 0, shadowY = 0;
    ASSERT_TRUE(project(camera, Vector3(25.0f, 3.0f, -59.0f), litX, litY));
    ASSERT_TRUE(project(camera, Vector3(-25.0f, 3.0f, -59.0f), shadowX, shadowY));
    const int band = height / 8;

    const char* goldens[] = {"atmosphere_shafts_low", "atmosphere_shafts_medium", "atmosphere_shafts_high"};
    int index = 0;
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);
        shafts.fog.setLightShafts(true);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> image = readAtmosphereTarget();
        const double lit = atmosphereLuminance(image, litX - 4, litY - band / 2, 8, band);
        const double shadowed = atmosphereLuminance(image, shadowX - 4, shadowY - band / 2, 8, band);
        std::printf("[atmosphere] shafts %s: lit %.1f shadowed %.1f\n", AtmosphereTiers::getName(quality), lit, shadowed);
        EXPECT_LE(shadowed, lit * 0.85) << AtmosphereTiers::getName(quality);
        EXPECT_GOLDEN_OPTIONS(goldens[index++], atmosphereGoldenTolerance());
        // the two rotated sun taps and the 5x5 denoise are static per pixel: a frame is the one
        // before it (S12 R12, docs/specs/S101-vapor.md AC7)
        GpuEnvironment::drawFrames(1);
        EXPECT_TRUE(readAtmosphereTarget() == image) << AtmosphereTiers::getName(quality);

        // without light shafts the fog is lit everywhere
        shafts.fog.setLightShafts(false);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> flat = readAtmosphereTarget();
        const double litFlat = atmosphereLuminance(flat, litX - 4, litY - band / 2, 8, band);
        const double shadowedFlat = atmosphereLuminance(flat, shadowX - 4, shadowY - band / 2, 8, band);
        std::printf("[atmosphere] shafts off %s: lit %.1f shadowed %.1f\n", AtmosphereTiers::getName(quality), litFlat, shadowedFlat);
        EXPECT_NEAR(shadowedFlat, litFlat, std::max(litFlat, shadowedFlat) * 0.02) << AtmosphereTiers::getName(quality);
    }
    EXPECT_NO_ENGINE_ERRORS();
    // A silhouette in the shade with the beam behind it. The beam's light is one value for all samples of
    // a pixel (S12 Deviations, the known limit at MSAA 4x), so the box's samples at its edge keep some of
    // it: up to 19 of 255 in the pixels it shares with a dark outline. The outline used to take the sunlit
    // fog in the shade as well, and hid that (an outline without any fog shows the same 19). Everywhere
    // else the picture is held to 8.
    Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
    shafts.fog.setLightShafts(true);
    OutlinedBox dark(&scene, Vector3(2.5f, 3.0f, 0.0f), 1.5f);
    int atOutline = 0;
    EXPECT_LE(multisampledDeviation("outlined box before the shaft", &dark, &atOutline), 8);
    EXPECT_LE(atOutline, 24);
    EXPECT_NO_ENGINE_ERRORS();
}

// A sealed room the sun does not reach: its volumetric fog takes nothing of the sun, so the picture is
// the one of an analytic fog without inscattering. The surfaces took the sunlit analytic fog when they
// were drawn, and the composite has to take all of it off again (#1464), in the plain encoding, under a
// tone curve and multisampled.
TEST_F(AtmosphereGpu, ShadowedFogKeepsNoSunlight){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    Fog fog(&scene);
    sealedRoom(sun, fog);

    PostProcessingSettings curve;
    curve.tonemap = TonemapMode::ACES;
    curve.exposure = 0.5f;
    PostProcessingSettings multisampled;
    multisampled.msaaSamples = 4;
    const std::pair<const char*, PostProcessingSettings> cases[] = {{"", PostProcessingSettings()}, {" graded", curve}, {" MSAA 4x", multisampled}};
    for (const auto& [name, settings] : cases){
        scene.setPostProcessing(settings);
        fog.setVolumetric(false);
        fog.setDirectionalInscattering(0.0f);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> unlit = readAtmosphereTarget();
        fog.setDirectionalInscattering(0.5f);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> sunlit = readAtmosphereTarget();
        // the analytic fog has no shadows: the sun lights it in the room
        ASSERT_GE(atmosphereMeanDifference(unlit, sunlit), 30.0);
        fog.setVolumetric(true);
        // marched past the walls, and only to the middle of the room (#1529)
        for (float distance : {40.0f, 5.0f}){
            fog.setVolumetricDistance(distance);
            for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
                Engine::setAtmosphereQuality(quality);
                ASSERT_TRUE(render());
                ASSERT_TRUE(info().volumetricActive) << AtmosphereTiers::getName(quality);
                const std::vector<uint8_t> shadowed = readAtmosphereTarget();
                const double difference = atmosphereMeanDifference(unlit, shadowed);
                std::printf("[atmosphere] sealed room %s%s, %.0f m marched: mean difference to the unlit fog %.3f\n",
                            AtmosphereTiers::getName(quality), name, distance, difference);
                EXPECT_LE(difference, 3.0) << AtmosphereTiers::getName(quality) << name << ", " << distance << " m marched";
            }
        }
    }
    OutlinedBox dark(&scene, Vector3(0.0f, 2.8f, -1.0f), 2.0f);
    EXPECT_LE(multisampledDeviation("outlined box in the sealed room"), 8);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    struct SurfaceDifference{
        int surfaces = 0;   // pixels that are not the sky (the colour of the first pixel of `unfogged`)
        int off = 0;        // of them, those more than `tolerance` apart
        int largest = 0;
        double mean = 0.0;
    };

    // how two pictures differ where the picture without fog shows a surface
    SurfaceDifference surfaceDifference(const std::vector<uint8_t>& unfogged, const uint8_t* sky, const std::vector<uint8_t>& a,
                                        const std::vector<uint8_t>& b, int tolerance){
        SurfaceDifference result;
        for (size_t i = 0; i < a.size(); i += 4){
            if (std::memcmp(&unfogged[i], sky, 3) == 0)
                continue;
            int difference = 0;
            for (int c = 0; c < 3; c++)
                difference = std::max(difference, std::abs((int)a[i + c] - (int)b[i + c]));
            result.surfaces++;
            result.off += difference > tolerance ? 1 : 0;
            result.largest = std::max(result.largest, difference);
            result.mean += difference;
        }
        result.mean /= std::max(result.surfaces, 1);
        return result;
    }

}

// The dark room of #1529, 6 x 3 x 10 m, its fog marched to its middle: black to the back wall. With a
// window in that wall the fog outside is lit, as a march that reaches past everything shows it.
TEST_F(AtmosphereGpu, FogPastTheVolumetricDistanceIsShadowed){
    JASPER_REQUIRE_GPU();
    const Vector3 grey(0.5f, 0.5f, 0.5f);
    box(Vector3(0.0f, -1.0f, 0.0f), Vector3(8.0f, 1.0f, 12.0f), grey);
    box(Vector3(0.0f, 3.0f, 0.0f), Vector3(8.0f, 1.0f, 12.0f), grey);
    box(Vector3(-3.5f, 0.0f, 0.0f), Vector3(1.0f, 3.0f, 12.0f), grey);
    box(Vector3(3.5f, 0.0f, 0.0f), Vector3(1.0f, 3.0f, 12.0f), grey);
    box(Vector3(0.0f, 0.0f, 5.5f), Vector3(8.0f, 3.0f, 1.0f), grey);
    // the back wall around a window of 2 x 1 m, and its shutter
    box(Vector3(-2.5f, 0.0f, -5.5f), Vector3(3.0f, 3.0f, 1.0f), grey);
    box(Vector3(2.5f, 0.0f, -5.5f), Vector3(3.0f, 3.0f, 1.0f), grey);
    box(Vector3(0.0f, 0.0f, -5.5f), Vector3(2.0f, 1.0f, 1.0f), grey);
    box(Vector3(0.0f, 2.0f, -5.5f), Vector3(2.0f, 1.0f, 1.0f), grey);
    Primitive& shutter = box(Vector3(0.0f, 1.0f, -5.5f), Vector3(2.0f, 1.0f, 1.0f), grey);
    // outside: a yard and a wall across it
    box(Vector3(0.0f, -1.0f, -31.0f), Vector3(80.0f, 1.0f, 50.0f), Vector3(0.1f, 0.1f, 0.1f));
    box(Vector3(0.0f, 0.0f, -40.0f), Vector3(80.0f, 30.0f, 1.0f), Vector3(0.1f, 0.1f, 0.1f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.2f, -1.0f, -0.4f);
    sun.setIntensity(2.0f);
    sun.setShadows(true);
    scene.setGlobalIllumination(0.0f, Vector3(0.0f, 0.0f, 0.0f));
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.0f, 0.0f, 0.0f);
    fog.setAttenuationDistance(45.0f);
    fog.setBaseHeight(50.0f);
    fog.setMaximumHeight(100.0f);
    fog.setDirectionalInscattering(0.6f);
    fog.setAnisotropy(0.0f);
    fog.setSkyFill(false);
    fog.setVolumetric(true);
    camera.setPosition(0.0f, 1.6f, 4.5f);
    camera.setTarget(0.0f, 1.5f, -5.0f);
    camera.setFarClip(200.0f);
    const int width = (int)GpuEnvironment::target().getWidth();
    const int height = (int)GpuEnvironment::target().getHeight();
    int wallX = 0, wallY = 0, windowX = 0, windowY = 0;
    ASSERT_TRUE(render());
    ASSERT_TRUE(project(camera, Vector3(-2.0f, 1.5f, -5.0f), wallX, wallY));
    ASSERT_TRUE(project(camera, Vector3(0.0f, 1.5f, -5.0f), windowX, windowY));

    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        const std::string name = AtmosphereTiers::getName(quality);
        Engine::setAtmosphereQuality(quality);
        shutter.setVisible(true);
        fog.setVolumetricDistance(5.0f);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> closed = readAtmosphereTarget();
        writePng(getOutputDirectory() + "/atmosphere_dark_room_" + name + ".png", closed, width, height);
        const std::vector<uint8_t> black(closed.size(), 0);
        const double closedWall = atmosphereLuminance(closed, wallX - 8, wallY - 8, 16, 16);
        const double closedLargest = atmosphereLargestBlockDifference(closed, black);

        shutter.setVisible(false);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> open = readAtmosphereTarget();
        writePng(getOutputDirectory() + "/atmosphere_dark_room_window_" + name + ".png", open, width, height);
        const double wall = atmosphereLuminance(open, wallX - 8, wallY - 8, 16, 16);
        const double window = atmosphereLuminance(open, windowX - 4, windowY - 4, 8, 8);
        // marched past the wall across the yard, at the most steps
        Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
        fog.setVolumetricDistance(80.0f);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> reference = readAtmosphereTarget();
        writePng(getOutputDirectory() + "/atmosphere_dark_room_window_reference.png", reference, width, height);
        const double windowReference = atmosphereLuminance(reference, windowX - 4, windowY - 4, 8, 8);
        std::printf("[atmosphere] dark room %s: back wall %.1f, brightest block %.1f; with a window: back wall %.1f, window %.1f (%.1f marched through), "
                    "mean difference to that %.3f, largest block %.1f\n", name.c_str(), closedWall, closedLargest, wall, window, windowReference,
                    atmosphereMeanDifference(open, reference), atmosphereLargestBlockDifference(open, reference));
        EXPECT_LE(closedLargest, 2.0) << name;
        EXPECT_LE(wall, 2.0) << name;
        EXPECT_GE(windowReference, 60.0);
        EXPECT_NEAR(window, windowReference, 6.0) << name;
        EXPECT_LE(atmosphereMeanDifference(open, reference), 2.0) << name;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// Under a long roof the fog is dark up to the shadow distance and lit from there on, whatever part of it
// is marched: neither the volumetric distance nor the end of the shadows shows as a seam, nor the roof's
// edge in front of the sky (whose texels have none of the light behind the marched distance).
TEST_F(AtmosphereGpu, FarFogMeetsTheEndOfTheShadows){
    JASPER_REQUIRE_GPU();
    ground(600.0f, Vector3(0.2f, 0.2f, 0.2f));
    box(Vector3(0.0f, 12.0f, -100.0f), Vector3(400.0f, 1.0f, 300.0f), Vector3(0.1f, 0.1f, 0.1f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.0f, -1.0f, 0.0f);
    sun.setIntensity(1.0f);
    sun.setShadows(true);
    sun.setShadowDistance(60.0f);
    scene.setGlobalIllumination(0.0f, Vector3(0.0f, 0.0f, 0.0f));
    camera.setPosition(0.0f, 8.0f, 0.0f);
    camera.setTarget(0.0f, 4.0f, -40.0f);
    camera.setFarClip(400.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> unfogged = readAtmosphereTarget();
    int skyX = 0, skyY = 0;
    ASSERT_TRUE(project(camera, Vector3(0.0f, 9.0f, -300.0f), skyX, skyY));
    const uint8_t* sky = &unfogged[((size_t)skyY * GpuEnvironment::target().getWidth() + skyX) * 4];

    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.0f, 0.0f, 0.0f);
    fog.setAttenuationDistance(80.0f);
    fog.setBaseHeight(50.0f);
    fog.setMaximumHeight(100.0f);
    fog.setDirectionalInscattering(0.5f);
    fog.setAnisotropy(0.0f);
    fog.setSkyFill(false);
    fog.setVolumetric(true);
    const int width = (int)GpuEnvironment::target().getWidth();
    const int height = (int)GpuEnvironment::target().getHeight();
    fog.setVolumetricDistance(250.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> reference = readAtmosphereTarget();
    writePng(getOutputDirectory() + "/atmosphere_roof_reference.png", reference, width, height);
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);
        for (float distance : {15.0f, 60.0f, 100.0f}){
            fog.setVolumetricDistance(distance);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> image = readAtmosphereTarget();
            writePng(getOutputDirectory() + "/atmosphere_roof_" + AtmosphereTiers::getName(quality) + "_" + std::to_string((int)distance) + ".png",
                     image, width, height);
            const SurfaceDifference difference = surfaceDifference(unfogged, sky, reference, image, 24);
            std::printf("[atmosphere] roof %s, %.0f m marched: mean difference %.3f, %d of %d surface pixels by more than 24, at most %d\n",
                        AtmosphereTiers::getName(quality), distance, difference.mean, difference.off, difference.surfaces, difference.largest);
            EXPECT_GT(difference.surfaces, width * height / 2);
            EXPECT_LE(difference.mean, 2.0) << AtmosphereTiers::getName(quality) << ", " << distance << " m marched";
            EXPECT_EQ(difference.off, 0) << AtmosphereTiers::getName(quality) << ", " << distance << " m marched";
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// Without a shadow the surfaces keep the analytic fog's look to the pixel, also where the reduced targets
// have no texel of theirs: posts thinner than a texel in front of the sky, and a ground up to the far
// plane. So also while the camera moves a little and the volumetric distance passes over the posts.
TEST_F(AtmosphereGpu, UnshadowedFarFogKeepsThinSurfaces){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    ground(1200.0f, Vector3(0.35f, 0.42f, 0.30f));
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.35f, -0.25f, -1.0f);
    sun.setColor(1.0f, 0.86f, 0.7f);
    sun.setIntensity(2.0f);
    sun.setShadows(false);
    for (int i = 0; i < 40; i++)
        box(Vector3(-39.0f + 2.0f * (float)i, 0.0f, -60.0f), Vector3(0.25f, 40.0f, 0.25f), Vector3(0.1f, 0.1f, 0.1f));
    camera.setFarClip(650.0f);
    Fog fog(&scene);
    valleyFog(fog);
    fog.setSkyFill(false);
    const int width = (int)GpuEnvironment::target().getWidth();
    const int height = (int)GpuEnvironment::target().getHeight();
    for (float distance : {20.0f, 90.0f}){
        fog.setVolumetricDistance(distance);
        std::map<AtmosphereQuality, SurfaceDifference> worst;
        for (int move = 0; move < 5; move++){
            // the posts are 90 m from the middle position
            const Vector3 position(0.13f * (float)move, 14.0f, 29.6f + 0.2f * (float)move);
            camera.setPosition(position);
            camera.setTarget(position.x, 12.0f, -60.0f);
            fog.setVolumetric(false);
            fog.setMaxOpacity(0.0f);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> unfogged = readAtmosphereTarget();
            // the middle of the top row is the sky
            const uint8_t* sky = &unfogged[(size_t)(width / 2) * 4];
            fog.setMaxOpacity(1.0f);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> analytic = readAtmosphereTarget();
            writePng(getOutputDirectory() + "/atmosphere_posts_analytic.png", analytic, width, height);
            fog.setVolumetric(true);
            for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
                Engine::setAtmosphereQuality(quality);
                ASSERT_TRUE(render());
                const std::vector<uint8_t> image = readAtmosphereTarget();
                writePng(getOutputDirectory() + "/atmosphere_posts_" + AtmosphereTiers::getName(quality) + std::to_string((int)distance) + ".png",
                         image, width, height);
                const SurfaceDifference difference = surfaceDifference(unfogged, sky, analytic, image, 2);
                EXPECT_GT(difference.surfaces, width * height / 4);
                SurfaceDifference& most = worst[quality];
                most.surfaces = difference.surfaces;
                most.off = std::max(most.off, difference.off);
                most.largest = std::max(most.largest, difference.largest);
                most.mean = std::max(most.mean, difference.mean);
            }
        }
        for (const auto& [quality, difference] : worst){
            std::printf("[atmosphere] posts %s, %.0f m marched: mean difference %.3f, %d of %d surface pixels by more than 2, at most %d\n",
                        AtmosphereTiers::getName(quality), distance, difference.mean, difference.off, difference.surfaces, difference.largest);
            EXPECT_LE(difference.mean, 1.0) << AtmosphereTiers::getName(quality) << ", " << distance << " m marched";
            EXPECT_LE(difference.largest, 2) << AtmosphereTiers::getName(quality) << ", " << distance << " m marched";
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// The Recorder's linear capture (S27) behind a volumetric fog: the composite takes the surface back
// to linear light and must not cap what is brighter than its post-processing search does
TEST_F(AtmosphereGpu, VolumetricFogKeepsHighlightsInTheFloatCapture){
    JASPER_REQUIRE_GPU();
    smallView();
    PostProcessingSettings post;
    post.tonemap = TonemapMode::ACES;
    scene.setPostProcessing(post);
    Primitive wall(&scene);
    wall.createWall(6.0f, 6.0f);
    wall.setPosition(0.0f, 2.0f, -10.0f);
    Material material = wall.getMaterial();
    material.baseColorFactor = Vector4(400.0f, 400.0f, 400.0f, 1.0f);
    material.lighting = MaterialLighting::NONE;
    wall.setMaterial(material);
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.0f, 0.0f, 0.0f);
    fog.setAttenuationDistance(100.0f);
    fog.setBaseHeight(50.0f);
    fog.setMaximumHeight(100.0f);
    fog.setVolumetric(true);
    fog.setVolumetricDistance(40.0f);
    camera.setPosition(0.0f, 2.0f, 0.0f);
    camera.setTarget(0.0f, 2.0f, -10.0f);
    RenderSystem::setFloatSceneCapture(true);
    struct Off{ ~Off(){ RenderSystem::setFloatSceneCapture(false); } } off;
    const auto captured = [&](float light, float& linear){
        material.baseColorFactor = Vector4(light, light, light, 1.0f);
        wall.setMaterial(material);
        ASSERT_TRUE(render());
        ASSERT_TRUE(info().volumetricActive);
        TextureRender* texture = renderSystem().getFloatScene();
        ASSERT_NE(texture, nullptr);
        const int width = texture->getWidth(), height = texture->getHeight();
        std::vector<uint8_t> bytes;
        ASSERT_TRUE(FrameReadback::readTexture(*texture, width, height, 8, bytes));
        uint16_t red = 0;
        std::memcpy(&red, &bytes[((size_t)(height / 2) * width + width / 2) * 8], sizeof(red));
        linear = std::pow(halfToFloat(red), 2.2f);
    };
    // ten of its hundred metres of attenuation in front: exp(-0.1)
    float open = 0.0f;
    ASSERT_NO_FATAL_FAILURE(captured(400.0f, open));
    EXPECT_NEAR(open, 400.0f * std::exp(-0.1f), 12.0f);

    // a black volume the surfaces' own fog knows nothing of: it takes the same share of any light
    LocalVolumetricFog volume(&scene);
    volume.setPosition(0.0f, 2.0f, -5.0f);
    volume.setSize(8.0f, 8.0f, 4.0f);
    volume.setAttenuationDistance(10.0f);
    volume.setAlbedo(0.0f, 0.0f, 0.0f);
    float bright = 0.0f, dim = 0.0f;
    ASSERT_NO_FATAL_FAILURE(captured(400.0f, bright));
    ASSERT_EQ(info().volumesUsed, 1);
    ASSERT_NO_FATAL_FAILURE(captured(4.0f, dim));
    EXPECT_LT(dim, 3.0f) << "the volume is in front of the wall";
    EXPECT_NEAR(bright / 100.0f, dim, 0.04f * dim);
    EXPECT_NO_ENGINE_ERRORS();
}

// Posts in the light, seen through the door of a dark room against the sky: each keeps the light of the
// fog in front of it whichever texels it falls on, so none flickers while the camera moves.
TEST_F(AtmosphereGpu, ThinPostsOutsideADarkRoomKeepTheirFog){
    JASPER_REQUIRE_GPU();
    const Vector3 grey(0.5f, 0.5f, 0.5f);
    box(Vector3(0.0f, -1.0f, 0.0f), Vector3(8.0f, 1.0f, 12.0f), grey);
    box(Vector3(0.0f, 3.0f, 0.0f), Vector3(8.0f, 1.0f, 12.0f), grey);
    box(Vector3(-3.5f, 0.0f, 0.0f), Vector3(1.0f, 3.0f, 12.0f), grey);
    box(Vector3(3.5f, 0.0f, 0.0f), Vector3(1.0f, 3.0f, 12.0f), grey);
    box(Vector3(0.0f, 0.0f, 5.5f), Vector3(8.0f, 3.0f, 1.0f), grey);
    box(Vector3(0.0f, -1.0f, -131.0f), Vector3(300.0f, 1.0f, 250.0f), Vector3(0.1f, 0.1f, 0.1f));
    for (int i = 0; i < 9; i++)
        box(Vector3(-8.0f + 2.0f * (float)i, 0.0f, -30.0f), Vector3(0.25f, 5.0f, 0.25f), Vector3(0.1f, 0.1f, 0.1f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.2f, -1.0f, -0.4f);
    sun.setIntensity(2.0f);
    sun.setShadows(true);
    scene.setGlobalIllumination(0.0f, Vector3(0.0f, 0.0f, 0.0f));
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.0f, 0.0f, 0.0f);
    fog.setAttenuationDistance(45.0f);
    fog.setBaseHeight(50.0f);
    fog.setMaximumHeight(100.0f);
    fog.setDirectionalInscattering(0.6f);
    fog.setAnisotropy(0.0f);
    fog.setSkyFill(false);
    fog.setVolumetricDistance(5.0f);
    camera.setFarClip(300.0f);
    const int width = (int)GpuEnvironment::target().getWidth();
    const int height = (int)GpuEnvironment::target().getHeight();
    std::map<AtmosphereQuality, std::pair<double, double>> posts, skies;
    for (int move = 0; move < 6; move++){
        camera.setPosition(0.021f * (float)move, 1.6f, 4.5f);
        camera.setTarget(0.021f * (float)move, 1.6f, -5.0f);
        fog.setVolumetric(false);
        fog.setMaxOpacity(0.0f);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> unfogged = readAtmosphereTarget();
        int left = 0, right = 0, row = 0;
        ASSERT_TRUE(project(camera, Vector3(-8.5f, 4.0f, -30.0f), left, row));
        ASSERT_TRUE(project(camera, Vector3(8.5f, 4.0f, -30.0f), right, row));
        fog.setMaxOpacity(1.0f);
        fog.setVolumetric(true);
        for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
            Engine::setAtmosphereQuality(quality);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> image = readAtmosphereTarget();
            writePng(getOutputDirectory() + "/atmosphere_door_" + AtmosphereTiers::getName(quality) + ".png", image, width, height);
            for (int x = left; x < right; x++){
                // the row crosses only the posts and the sky
                const bool post = unfogged[((size_t)row * width + x) * 4 + 2] < 60;
                auto& range = (post ? posts : skies).try_emplace(quality, 255.0, 0.0).first->second;
                const double value = atmosphereLuminance(image, x, row, 1, 1);
                range.first = std::min(range.first, value);
                range.second = std::max(range.second, value);
            }
        }
    }
    ASSERT_EQ(posts.size(), 3u);
    for (const auto& [quality, range] : posts){
        std::printf("[atmosphere] posts outside a dark room %s: %.1f to %.1f, the sky beside them %.1f to %.1f\n", AtmosphereTiers::getName(quality),
                    range.first, range.second, skies[quality].first, skies[quality].second);
        EXPECT_GE(range.first, 100.0) << AtmosphereTiers::getName(quality);
        // (the shadow taps' jitter leaves Low a little noise)
        EXPECT_LE(range.second - range.first, 20.0) << AtmosphereTiers::getName(quality);
        EXPECT_LE(skies[quality].second - skies[quality].first, 12.0) << AtmosphereTiers::getName(quality);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// The volumetric fog's composite reads the surfaces from a copy of the scene colour (#1464): one copy of
// the view's size, taken only while the fog is marched, whose target a refracting surface's copy uses too
// when the scene keeps that one at full size.
TEST_F(AtmosphereGpu, TheSceneColourIsCopiedOnlyForAMarchedFog){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    camera.setPosition(0.0f, 14.0f, 30.0f);
    camera.setTarget(0.0f, 0.0f, -60.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getSceneInputDetails().colorCopies, 0u) << "no fog";
    EXPECT_EQ(renderSystem().getSceneInputDetails().targets, 0u) << "no fog";

    Fog fog(&scene);
    valleyFog(fog);
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getSceneInputDetails().colorCopies, 0u) << "Volumetric off";
    EXPECT_EQ(renderSystem().getSceneInputDetails().targets, 0u) << "Volumetric off";

    fog.setVolumetric(true);
    Engine::setAtmosphereQuality(AtmosphereQuality::OFF);
    ASSERT_TRUE(render());
    EXPECT_FALSE(info().volumetricActive);
    EXPECT_EQ(renderSystem().getSceneInputDetails().colorCopies, 0u) << "Atmosphere Quality Off";
    EXPECT_EQ(renderSystem().getSceneInputDetails().targets, 0u) << "Atmosphere Quality Off";

    Engine::setAtmosphereQuality(AtmosphereQuality::LOW);
    ASSERT_TRUE(render());
    EXPECT_TRUE(info().volumetricActive);
    EXPECT_EQ(renderSystem().getSceneInputDetails().colorCopies, 1u);
    EXPECT_EQ(renderSystem().getSceneInputDetails().targets, 2u) << "the packed depth and the copy";
#if JASPERENGINE_PROFILER
    int depthPlanes = 0;
    for (const gpumem::Allocation& allocation : gpumem::report(true, false).allocations)
        depthPlanes += (allocation.owner == "Scene inputs" && allocation.kind == gpumem::Kind::DepthTarget) ? 1 : 0;
    EXPECT_EQ(depthPlanes, 1) << "the depth pre-pass tests one; the copy has none";
#endif

    // a refracting pane reads the scene with its fog: a second copy, after the composite
    scene.setSceneColorScale(SceneColorScale::FULL);
    Primitive& pane = box(Vector3(0.0f, 4.0f, 0.0f), Vector3(6.0f, 6.0f, 0.2f), Vector3(1.0f, 1.0f, 1.0f));
    Material glass;
    MaterialPbrExtensions& pbr = glass.pbr.edit();
    pbr.transmission.enabled = true;
    pbr.transmission.factor = 1.0f;
    pane.setMaterial(glass);
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(renderSystem().getSceneInputDetails().colorCopies, 2u);
    EXPECT_EQ(renderSystem().getSceneInputDetails().targets, 2u) << "both copies in one target";
    EXPECT_NO_ENGINE_ERRORS();
}

// The composite's copy is the mean of a pixel's samples. Written to all of them, the wall behind a box
// shows as a line between the box and its outline, which covers only the samples beside the box: in a fog
// like the analytic one, and behind a black volume, where the composite darkens.
TEST_F(AtmosphereGpu, AMultisampledFogKeepsTheSamplesOfASilhouette){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    valleyFog(fog);
    fog.setVolumetric(true);
    box(Vector3(0.0f, 0.0f, -30.0f), Vector3(60.0f, 40.0f, 1.0f), Vector3(1.0f, 1.0f, 1.0f));
    OutlinedBox dark(&scene, Vector3(0.0f, 5.0f, 5.0f), 5.0f);
    camera.setPosition(0.0f, 5.0f, 25.0f);
    camera.setTarget(0.0f, 5.0f, 0.0f);
    camera.setFarClip(3000.0f);
    EXPECT_LE(multisampledDeviation("outlined box"), 8);
    EXPECT_TRUE(info().volumetricActive);
    const std::vector<uint8_t> lit = readAtmosphereTarget();

    LocalVolumetricFog volume(&scene);
    volume.setPosition(0.0f, 5.0f, 12.0f);
    volume.setSize(30.0f, 30.0f, 4.0f);
    volume.setAttenuationDistance(8.0f);
    volume.setAlbedo(0.0f, 0.0f, 0.0f);
    EXPECT_LE(multisampledDeviation("outlined box behind a black volume"), 8);
    EXPECT_EQ(info().volumesUsed, 1);
    EXPECT_GT(atmosphereMeanDifference(lit, readAtmosphereTarget()), 10.0) << "the volume darkens the picture";
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    // every free image of the device's pool (a TextureRender is a handle: it frees nothing by itself)
    struct PoolFiller{
        std::vector<TextureRender> images;
        PoolFiller(){
            uint8_t texel[4] = {255, 255, 255, 255};
            void* data[1] = {texel};
            size_t size[1] = {sizeof(texel)};
            for (int i = 0; i < Engine::getGpuResourceLimits().images; i++){
                TextureRender image;
                if (!image.createTexture("fill", 1, 1, ColorFormat::RGBA, TextureType::TEXTURE_2D, 1, data, size, TextureFilter::NEAREST,
                                         TextureFilter::NEAREST, TextureWrap::REPEAT, TextureWrap::REPEAT) || !image.isCreated())
                    break;
                images.push_back(image);
            }
        }
        ~PoolFiller(){
            while (!images.empty())
                freeOne();
        }
        void freeOne(){
            images.back().destroyTexture();
            images.pop_back();
        }
    };

}

// The copy's target can fail to be made (no video memory left, a full pool). The surfaces must then keep
// the sun's light in their fog, which the blended composite takes off: with one more free image at a time,
// whatever could not be made, the unshadowed volumetric fog looks like the analytic one.
TEST_F(AtmosphereGpu, AFogWithoutItsColourCopyIsNotDarker){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    valleyFog(fog);
    camera.setPosition(0.0f, 14.0f, 30.0f);
    camera.setTarget(0.0f, 0.0f, -60.0f);
    camera.setFarClip(3000.0f);
    // the programs are loaded once, then the targets go again
    Engine::setAtmosphereQuality(AtmosphereQuality::LOW);
    fog.setVolumetric(true);
    ASSERT_TRUE(render());
    fog.setVolumetric(false);
    GpuEnvironment::drawFrames((int)RenderSystem::UNDRAWN_RELEASE_FRAMES + 5);
    ASSERT_EQ(renderSystem().getSceneInputDetails().targets, 0u);
    const std::vector<uint8_t> analytic = readAtmosphereTarget();

    PoolFiller filler;
    ASSERT_GT(filler.images.size(), 20u);

    fog.setVolumetric(true);
    bool withoutCopy = false, withCopy = false;
    for (int freed = 0; freed < 20 && !withCopy; freed++){
        GpuEnvironment::drawFrames(3);
        const bool marched = info().volumetricActive;
        withCopy = marched && renderSystem().getSceneInputDetails().colorCopies > 0;
        withoutCopy = withoutCopy || (marched && !withCopy);
        const double difference = atmosphereMeanDifference(analytic, readAtmosphereTarget());
        std::printf("[atmosphere] %d free images: marched %d, copied %d, mean difference %.3f\n", freed, marched, withCopy, difference);
        EXPECT_LE(difference, 2.0) << freed << " free images, marched " << marched << ", copied " << withCopy;
        filler.freeOne();
    }
    EXPECT_TRUE(withoutCopy) << "the fog was marched while its copy could not be made";
    EXPECT_TRUE(withCopy);
}

TEST_F(AtmosphereGpu, LocalVolumetricFog){
    JASPER_REQUIRE_GPU();
    ground(200.0f, Vector3(0.15f, 0.15f, 0.15f));
    box(Vector3(0.0f, 0.0f, -40.0f), Vector3(80.0f, 30.0f, 2.0f), Vector3(0.05f, 0.05f, 0.06f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.2f, -1.0f, -0.3f);
    sun.setShadows(false);
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.5f, 0.5f, 0.5f);
    fog.setAttenuationDistance(20000.0f);
    fog.setDirectionalInscattering(0.0f);
    fog.setVolumetric(true);
    fog.setVolumetricDistance(60.0f);
    fog.setSkyFill(false);
    camera.setPosition(0.0f, 3.0f, 10.0f);
    camera.setTarget(0.0f, 3.0f, -40.0f);
    camera.setFarClip(200.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> clear = readAtmosphereTarget();

    LocalVolumetricFog volume(&scene);
    volume.setPosition(0.0f, 3.0f, -10.0f);
    volume.setSize(6.0f, 6.0f, 6.0f);
    volume.setAttenuationDistance(2.0f);
    volume.setAlbedo(0.9f, 0.9f, 0.9f);
    volume.setBlendDistance(0.5f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> boxed = readAtmosphereTarget();
    EXPECT_EQ(info().volumesUsed, 1);

    int insideX = 0, insideY = 0, outsideX = 0, outsideY = 0, cornerX = 0, cornerY = 0;
    ASSERT_TRUE(project(camera, Vector3(0.0f, 3.0f, -10.0f), insideX, insideY));
    // 1 m outside the size plus the blend distance
    ASSERT_TRUE(project(camera, Vector3(4.5f, 3.0f, -10.0f), outsideX, outsideY));
    ASSERT_TRUE(project(camera, Vector3(3.9f, 3.0f, -10.0f), cornerX, cornerY));
    EXPECT_GT(atmosphereLuminance(boxed, insideX - 2, insideY - 2, 4, 4), atmosphereLuminance(clear, insideX - 2, insideY - 2, 4, 4) + 20.0);
    EXPECT_NEAR(atmosphereLuminance(boxed, outsideX - 2, outsideY - 2, 4, 4), atmosphereLuminance(clear, outsideX - 2, outsideY - 2, 4, 4), 1.5);
    // the box's corner is beyond 3.9 m only when it turns
    EXPECT_NEAR(atmosphereLuminance(boxed, cornerX - 1, cornerY - 2, 2, 4), atmosphereLuminance(clear, cornerX - 1, cornerY - 2, 2, 4), 1.5);
    volume.setRotation(0.0f, 45.0f, 0.0f);
    ASSERT_TRUE(render());
    EXPECT_GT(atmosphereLuminance(readAtmosphereTarget(), cornerX - 1, cornerY - 2, 2, 4), atmosphereLuminance(clear, cornerX - 1, cornerY - 2, 2, 4) + 3.0);

    // ten volumes: the tier's cap, the nearest first
    std::vector<std::unique_ptr<LocalVolumetricFog>> more;
    for (int i = 0; i < 9; i++){
        more.push_back(std::make_unique<LocalVolumetricFog>(&scene));
        more.back()->setPosition(-8.0f + 2.0f * (float)i, 1.0f, -14.0f - 2.0f * (float)i);
        more.back()->setSize(1.0f, 1.0f, 1.0f);
    }
    const int caps[3] = {2, 4, 8};
    int index = 0;
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);
        ASSERT_TRUE(render());
        EXPECT_EQ(info().volumesUsed, caps[index]) << AtmosphereTiers::getName(quality);
        EXPECT_EQ(info().volumesCulled, 10 - caps[index]) << AtmosphereTiers::getName(quality);
        index++;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// docs/specs/S101-vapor.md AC17: a white Local Volumetric Fog inside green Lit fog scatters the
// light white: the fog's albedo tints the fog, not the volume
TEST_F(AtmosphereGpu, LitVolumeNotDoubleTinted){
    JASPER_REQUIRE_GPU();
    scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    ground(200.0f, Vector3(0.02f, 0.02f, 0.02f));
    box(Vector3(0.0f, 0.0f, -40.0f), Vector3(80.0f, 30.0f, 2.0f), Vector3(0.02f, 0.02f, 0.02f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.2f, -1.0f, -0.3f);
    sun.setColor(1.0f, 1.0f, 1.0f);
    // dim enough that nothing saturates: a tint shows in the channels' ratios
    sun.setIntensity(0.4f);
    sun.setShadows(false);
    scene.setGlobalIllumination(0.2f, Vector3(1.0f, 1.0f, 1.0f));
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColorMode(FogColorMode::LIT);
    fog.setAlbedo(Vector3(0.1f, 1.0f, 0.1f));
    fog.setAttenuationDistance(60.0f);
    fog.setMaximumHeight(60.0f);
    fog.setDirectionalInscattering(0.5f);
    fog.setAnisotropy(0.0f);
    fog.setVolumetric(true);
    fog.setVolumetricDistance(60.0f);
    fog.setSkyFill(false);
    LocalVolumetricFog volume(&scene);
    volume.setPosition(0.0f, 3.0f, -10.0f);
    volume.setSize(6.0f, 6.0f, 6.0f);
    volume.setAttenuationDistance(1.0f);
    volume.setAlbedo(1.0f, 1.0f, 1.0f);
    volume.setBlendDistance(0.5f);
    camera.setPosition(0.0f, 3.0f, 0.0f);
    camera.setTarget(0.0f, 3.0f, -40.0f);
    camera.setFarClip(200.0f);
    ASSERT_TRUE(render());
    EXPECT_TRUE(info().volumetricActive);
    EXPECT_EQ(info().volumesUsed, 1);

    const std::vector<uint8_t> image = readAtmosphereTarget();
    const int width = (int)GpuEnvironment::target().getWidth();
    writePng(getOutputDirectory() + "/atmosphere_lit_volume.png", image, width, (int)GpuEnvironment::target().getHeight());
    int insideX = 0, insideY = 0, outsideX = 0, outsideY = 0;
    ASSERT_TRUE(project(camera, Vector3(0.0f, 3.0f, -10.0f), insideX, insideY));
    // beside the volume on screen: the fog alone, up to the wall
    ASSERT_TRUE(project(camera, Vector3(22.0f, 3.0f, -39.0f), outsideX, outsideY));
    auto mean = [&](int x, int y, int c){
        double sum = 0.0;
        for (int j = y - 2; j < y + 2; j++)
            for (int i = x - 2; i < x + 2; i++)
                sum += image[((size_t)j * width + i) * 4 + c];
        return sum / 16.0;
    };
    const double insideR = mean(insideX, insideY, 0), insideG = mean(insideX, insideY, 1), insideB = mean(insideX, insideY, 2);
    const double outsideR = mean(outsideX, outsideY, 0), outsideG = mean(outsideX, outsideY, 1);
    std::printf("[atmosphere] lit volume: inside %.1f %.1f %.1f, fog %.1f %.1f\n", insideR, insideG, insideB, outsideR, outsideG);
    // the fog is green: its albedo scatters green
    EXPECT_GT(outsideG, 20.0);
    EXPECT_LT(outsideR, outsideG * 0.5);
    // the volume is bright and white: only the thin green fog in front of it tints it
    EXPECT_GT(insideR, 60.0);
    EXPECT_LT(insideG, 250.0);
    EXPECT_GT(insideR, insideG * 0.8);
    EXPECT_NEAR(insideB, insideR, insideR * 0.05);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    bool waitForNoise(Scene& scene){
        RenderSystem* system = scene.getSystem<RenderSystem>().get();
        return GpuEnvironment::runFrames([system](){ return system->isAllLoaded() && system->getAtmosphereInfo(0).noiseReady; }, 3000);
    }

    bool settleClouds(Scene& scene){
        if (!waitForNoise(scene))
            return false;
        // A second of game time covers the half-second fade and a Sky Map refresh with its crossfade.
        const double previous = Engine::getFixedDeltatime();
        Engine::setFixedDeltatime(1.0 / 20.0);
        GpuEnvironment::drawFrames(20);
        // the first frames ask for the clouds' own pipelines; made off the render thread (Vulkan), they
        // can come after those twenty, and the fade and the refresh start with them
        const bool made = GpuEnvironment::runFrames([](){ return true; });
        GpuEnvironment::drawFrames(20);
        Engine::setFixedDeltatime(previous);
        return made;
    }

}

TEST_F(AtmosphereGpu, VolumetricClouds){
    JASPER_REQUIRE_GPU();
    ground(20000.0f, Vector3(0.3f, 0.35f, 0.28f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -0.5f, -1.0f);
    sun.setIntensity(2.5f);
    sun.setShadows(false);
    camera.setPosition(0.0f, 20.0f, 0.0f);
    camera.setTarget(0.0f, 400.0f, -1500.0f);
    camera.setFarClip(50000.0f);

    VolumetricClouds clouds(&scene);
    const char* presets[3] = {"sparse", "cloudy", "overcast"};
    const AtmosphereQuality qualities[3] = {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH};
    const char* qualityNames[3] = {"low", "medium", "high"};
    for (int p = 0; p < 3; p++){
        CloudsPreset preset;
        ASSERT_TRUE(AtmospherePresets::findCloudsPreset(presets[p], preset));
        clouds.setPreset(preset);
        clouds.setWindSpeed(0.0f);
        for (int q = 0; q < 3; q++){
            Engine::setAtmosphereQuality(qualities[q]);
            ASSERT_TRUE(settleClouds(scene)) << presets[p];
            EXPECT_TRUE(info().cloudsActive);
            EXPECT_EQ(info().cloudsMode, q == 2 ? CloudsRendering::SCREEN : CloudsRendering::SKY_MAP);
            const std::vector<uint8_t> first = readAtmosphereTarget();
            GpuEnvironment::drawFrames(1);
            const std::vector<uint8_t> second = readAtmosphereTarget();
            // static per-pixel jitter, no history: a converged frame is the one before it
            EXPECT_TRUE(first == second) << presets[p] << " " << qualityNames[q];
            EXPECT_GOLDEN_OPTIONS(std::string("atmosphere_clouds_") + presets[p] + "_" + qualityNames[q], atmosphereGoldenTolerance());
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// R17: the cloud noise is shared by every scene and goes with the last one using it, so a scene
// without clouds after one with them holds none (it stayed for the process; the order of the
// tests decided NothingRunsWithoutAtmosphere)
TEST_F(AtmosphereGpu, TheCloudNoiseGoesWithTheLastSceneUsingIt){
    JASPER_REQUIRE_GPU();
    {
        Scene cloudy;
        Camera cloudyCamera(&cloudy);
        cloudyCamera.setType(CameraType::CAMERA_PERSPECTIVE);
        cloudyCamera.setPosition(0.0f, 20.0f, 0.0f);
        cloudyCamera.setTarget(0.0f, 400.0f, -1500.0f);
        cloudyCamera.setFarClip(50000.0f);
        cloudyCamera.activate();
        VolumetricClouds clouds(&cloudy);
        Engine::setScene(&cloudy);
        ASSERT_TRUE(waitForNoise(cloudy));
        EXPECT_GT(cloudy.getSystem<RenderSystem>()->getAtmosphereInfo(0).vramBytes, 0u);
        Engine::removeScene(&cloudy);
    }
    Engine::setScene(&scene);
    Light sun(&scene);
    buildValley(sun);
    ASSERT_TRUE(render());
    EXPECT_TRUE(info().passes.empty());
    EXPECT_FALSE(info().noiseReady);
    EXPECT_EQ(info().vramBytes, 0u);
    EXPECT_NO_ENGINE_ERRORS();
}

// The wrap of a component's weather map is its authored setting, saved with the scene: a draw does
// not write it (spec S63), and the clouds tile whatever it says
TEST_F(AtmosphereGpu, AWeatherMapTilesWhateverItsWrap){
    JASPER_REQUIRE_GPU();
    ground(20000.0f, Vector3(0.3f, 0.35f, 0.28f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -0.5f, -1.0f);
    sun.setIntensity(2.5f);
    sun.setShadows(false);
    camera.setPosition(0.0f, 20.0f, 0.0f);
    camera.setTarget(0.0f, 400.0f, -1500.0f);
    camera.setFarClip(50000.0f);

    // full cover on one half of the map, none on the other: clamped, it would stay one colour past
    // its edge; tiled, bands of cloud repeat every kilometre of the scale
    const int size = 16;
    std::vector<uint8_t> pixels((size_t)size * size * 4, 255);
    for (int y = 0; y < size; y++){
        for (int x = 0; x < size; x++){
            uint8_t* p = &pixels[((size_t)y * size + x) * 4];
            p[0] = p[1] = p[2] = x < size / 2 ? 255 : 0;
        }
    }
    const auto weatherData = [&](){
        return TextureData(size, size, (unsigned int)pixels.size(), ColorFormat::RGBA, 4, pixels.data());
    };

    VolumetricClouds clouds(&scene);
    clouds.setPreset(CloudsPreset::OVERCAST);
    clouds.setWindSpeed(0.0f);
    clouds.setWeatherMapScale(2.0f);
    Texture& map = scene.getComponent<VolumetricCloudsComponent>(clouds.getEntity()).weatherMap;

    for (AtmosphereQuality quality : {AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        Engine::setAtmosphereQuality(quality);

        map.setData("weather-repeat", weatherData());
        ASSERT_TRUE(settleClouds(scene));
        EXPECT_TRUE(info().cloudsActive);
        const std::vector<uint8_t> tiled = readAtmosphereTarget();

        map.setData("weather-clamp", weatherData());
        map.setWrapU(TextureWrap::CLAMP_TO_EDGE);
        map.setWrapV(TextureWrap::CLAMP_TO_EDGE);
        ASSERT_TRUE(settleClouds(scene));
        EXPECT_TRUE(info().cloudsActive);
        EXPECT_EQ(map.getWrapU(), TextureWrap::CLAMP_TO_EDGE) << "a draw wrote the component's wrap";
        EXPECT_EQ(map.getWrapV(), TextureWrap::CLAMP_TO_EDGE) << "a draw wrote the component's wrap";
        EXPECT_LE(atmosphereMeanDifference(tiled, readAtmosphereTarget()), 0.05) << "the clouds tile whatever the wrap";

        map.setWrapU(TextureWrap::REPEAT);
        map.setWrapV(TextureWrap::REPEAT);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, ScreenCloudsHideFarTerrain){
    JASPER_REQUIRE_GPU();
    ground(40000.0f, Vector3(0.3f, 0.35f, 0.28f));
    // a far mountain rising through the cloud layer
    box(Vector3(0.0f, 0.0f, -7000.0f), Vector3(9000.0f, 4500.0f, 1000.0f), Vector3(0.45f, 0.4f, 0.38f));
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -0.5f, -1.0f);
    sun.setShadows(false);
    camera.setPosition(0.0f, 30.0f, 0.0f);
    camera.setTarget(0.0f, 1500.0f, -7000.0f);
    camera.setFarClip(60000.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> bare = readAtmosphereTarget();

    int mountainX = 0, mountainY = 0;
    ASSERT_TRUE(project(camera, Vector3(0.0f, 2200.0f, -6500.0f), mountainX, mountainY));

    VolumetricClouds clouds(&scene);
    clouds.setPreset(CloudsPreset::OVERCAST);
    clouds.setWindSpeed(0.0f);
    Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
    ASSERT_TRUE(settleClouds(scene));
    EXPECT_EQ(info().cloudsMode, CloudsRendering::SCREEN);
    EXPECT_GT(std::fabs(atmosphereLuminance(readAtmosphereTarget(), mountainX - 8, mountainY - 8, 16, 16) - atmosphereLuminance(bare, mountainX - 8, mountainY - 8, 16, 16)), 4.0);

    // the Sky Map clouds are behind every surface
    clouds.setRendering(CloudsRendering::SKY_MAP);
    ASSERT_TRUE(settleClouds(scene));
    EXPECT_EQ(info().cloudsMode, CloudsRendering::SKY_MAP);
    EXPECT_NEAR(atmosphereLuminance(readAtmosphereTarget(), mountainX - 8, mountainY - 8, 16, 16), atmosphereLuminance(bare, mountainX - 8, mountainY - 8, 16, 16), 1.0);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, TransparentsTakeTheAnalyticFog){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    buildValley(sun);
    camera.setPosition(0.0f, 4.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -10.0f);
    camera.setFarClip(3000.0f);
    primitives.push_back(std::make_unique<Primitive>(&scene));
    Primitive& glass = *primitives.back();
    glass.createSphere(3.0f);
    glass.setPosition(0.0f, 4.0f, -20.0f);
    glass.setColor(0.2f, 0.8f, 0.3f, 0.5f);
    glass.setTransparent(true);
    ASSERT_TRUE(render());
    int x = 0, y = 0;
    ASSERT_TRUE(project(camera, Vector3(0.0f, 4.0f, -20.0f), x, y));
    const std::vector<uint8_t> clear = readAtmosphereTarget();

    Fog fog(&scene);
    valleyFog(fog);
    fog.setAttenuationDistance(30.0f);
    fog.setVolumetric(true);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> fogged = readAtmosphereTarget();
    // the glass's green is washed towards the fog's grey-blue
    const int width = (int)GpuEnvironment::target().getWidth();
    const uint8_t* before = &clear[((size_t)y * width + x) * 4];
    const uint8_t* after = &fogged[((size_t)y * width + x) * 4];
    EXPECT_LT((int)after[1] - (int)after[0], (int)before[1] - (int)before[0] - 20);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    bool ranFogSlices(const AtmosphereInfo& info){
        return std::find(info.passes.begin(), info.passes.end(), "Atmosphere/FogSlices") != info.passes.end();
    }

}

// What draws after the volumetric fog's composite took the analytic fog, which the sun lights whatever
// stands in its way (#1557): in the sealed room a blended pane, lit or not, an outline, particles and a Text Mesh
// have to look as in a fog without the sun's light.
TEST_F(AtmosphereGpu, WhatDrawsAfterTheFogTakesItsShadow){
    JASPER_REQUIRE_GPU();
    smallView();
    Light sun(&scene);
    Fog fog(&scene);
    sealedRoom(sun, fog);
    ASSERT_TRUE(render());

    // side by side in the room, so one marched picture shows them all
    auto pane = [&](float x, bool lit) -> Primitive& {
        Primitive& made = box(Vector3(x, 0.5f, -3.0f), Vector3(1.8f, 2.4f, 0.05f), Vector3(1.0f, 1.0f, 1.0f));
        made.setColor(0.3f, 0.3f, 0.35f, 0.8f);
        made.setTransparent(true);
        made.setReceiveLights(lit);
        return made;
    };
    Primitive& unlitPane = pane(-4.2f, false);
    Primitive& litPane = pane(-2.0f, true);
    // (its own box is in the shade already: the outline alone draws after the fog)
    OutlinedBox crate(&scene, Vector3(0.6f, 1.8f, -3.0f), 2.0f);
    ParticleSystem smoke(&scene);
    smoke.setPosition(3.6f, 0.5f, -3.0f);
    smoke.setPlayOnAwake(false);
    ASSERT_TRUE(smoke.setInlineEffect(R"({"version": 1, "duration": 5, "looping": true, "seed": 7, "maxParticles": 60, "modules": [
        {"type": "main", "startLifetime": 5, "startSpeed": 0.4, "startSize": 1.0, "startColor": [0.4, 0.4, 0.4, 1]},
        {"type": "emission", "rateOverTime": 12}, {"type": "shape", "shape": "cone", "angle": 12, "radius": 0.5},
        {"type": "renderer", "blend": "alpha", "lighting": "unlit"}]})"));
    TextMesh text(&scene);
    text.setText("FOG");
    text.setFontSize(200);
    text.setPosition(-4.0f, 3.9f, -3.0f);
    ASSERT_TRUE(render());
    smoke.seek(4.0f);
    smoke.pause();

    struct Drawable { const char* name; std::function<void(bool)> show; };
    const Drawable drawables[] = {
        {"unlit pane", [&](bool shown){ unlitPane.setVisible(shown); }},
        {"lit pane", [&](bool shown){ litPane.setVisible(shown); }},
        {"outline", [&](bool shown){ crate.box.setVisible(shown); crate.outline.setEnabled(shown); }},
        {"particles", [&](bool shown){ smoke.setVisible(shown); }},
        {"text", [&](bool shown){ text.setVisible(shown); }},
    };
    for (const Drawable& drawable : drawables)
        drawable.show(false);
    auto picture = [&](bool volumetric){
        // without the sun's light in the fog: what a room it does not reach has to look like
        fog.setVolumetric(volumetric);
        fog.setDirectionalInscattering(volumetric ? 0.5f : 0.0f);
        EXPECT_TRUE(render());
        return readAtmosphereTarget();
    };
    // every picture without the volumetric fog first: turning it on or off loads each mesh again
    const std::vector<uint8_t> empty = picture(false);
    std::vector<std::vector<uint8_t>> unlitPictures;
    // how many of them each pixel shows
    std::vector<int> shownAt(empty.size() / 4, 0);
    auto draws = [&](const std::vector<uint8_t>& unlit, size_t pixel){
        int drawn = 0;
        for (int c = 0; c < 3; c++)
            drawn = std::max(drawn, std::abs((int)unlit[pixel * 4 + c] - (int)empty[pixel * 4 + c]));
        return drawn > 5;
    };
    for (const Drawable& drawable : drawables){
        drawable.show(true);
        unlitPictures.push_back(picture(false));
        drawable.show(false);
        for (size_t pixel = 0; pixel < shownAt.size(); pixel++)
            shownAt[pixel] += draws(unlitPictures.back(), pixel);
    }
    for (const Drawable& drawable : drawables)
        drawable.show(true);
    // marched past them, and only to the middle of the way (#1529)
    for (const auto& [quality, distance] : {std::pair(AtmosphereQuality::MEDIUM, 40.0f), std::pair(AtmosphereQuality::HIGH, 40.0f),
                                            std::pair(AtmosphereQuality::HIGH, 4.0f), std::pair(AtmosphereQuality::MEDIUM, 4.0f)}){
        Engine::setAtmosphereQuality(quality);
        fog.setVolumetricDistance(distance);
        const std::vector<uint8_t> shadowed = picture(true);
        EXPECT_TRUE(ranFogSlices(info()));
        for (size_t d = 0; d < unlitPictures.size(); d++){
            const Drawable& drawable = drawables[d];
            const std::vector<uint8_t>& unlit = unlitPictures[d];
            size_t covered = 0;
            double sum = 0.0;
            for (size_t pixel = 0; pixel < shownAt.size(); pixel++){
                if (shownAt[pixel] != 1 || !draws(unlit, pixel))
                    continue;
                int difference = 0;
                for (int c = 0; c < 3; c++)
                    difference = std::max(difference, std::abs((int)unlit[pixel * 4 + c] - (int)shadowed[pixel * 4 + c]));
                covered++;
                sum += difference;
            }
            const double mean = covered ? sum / (double)covered : 255.0;
            std::printf("[atmosphere] sealed room %s, %.0f m marched, %s: %zu pixels, mean difference to the unlit fog %.2f\n",
                        AtmosphereTiers::getName(quality), distance, drawable.name, covered, mean);
            EXPECT_GE(covered, 50u) << drawable.name;
            EXPECT_LE(mean, 3.0) << drawable.name << " " << AtmosphereTiers::getName(quality) << ", " << distance << " m marched";
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// A mesh that splits (a blended submesh and an opaque one of other sort priorities) loads every submesh with
// the slices' variant, and draws the opaque one before the composite, which adds the sun's share of the fog: that
// submesh has to leave it out as an opaque mesh of its own does, or the sun is in the fog of a dark room.
TEST_F(AtmosphereGpu, AnOpaqueSubmeshOfASplitMeshLeavesTheSunToTheComposite){
    JASPER_REQUIRE_GPU();
    smallView();
    Light sun(&scene);
    Fog fog(&scene);
    sealedRoom(sun, fog);
    fog.setVolumetric(true);
    fog.setDirectionalInscattering(0.5f);

    // squares facing the camera, a submesh each
    auto squares = [&](Mesh& object, const std::vector<float>& centers){
        MeshComponent& mesh = object.getComponent<MeshComponent>();
        mesh.buffer.clear();
        mesh.buffer.addAttribute(AttributeType::POSITION, 3);
        mesh.buffer.addAttribute(AttributeType::TEXCOORD1, 2);
        mesh.buffer.addAttribute(AttributeType::NORMAL, 3);
        std::vector<uint16_t> indices;
        for (float center : centers){
            const uint16_t base = (uint16_t)(indices.size() / 6 * 4);
            for (const Vector2& corner : {Vector2(-1.0f, -1.0f), Vector2(1.0f, -1.0f), Vector2(1.0f, 1.0f), Vector2(-1.0f, 1.0f)}){
                mesh.buffer.addVector3(AttributeType::POSITION, Vector3(center + corner.x, 2.5f + corner.y, -3.0f));
                mesh.buffer.addVector2(AttributeType::TEXCOORD1, Vector2(0.0f, 0.0f));
                mesh.buffer.addVector3(AttributeType::NORMAL, Vector3(0.0f, 0.0f, 1.0f));
            }
            for (int index : {0, 1, 2, 0, 2, 3})
                indices.push_back((uint16_t)(base + index));
        }
        mesh.indices.clear();
        mesh.indices.setValues(0, mesh.indices.getAttribute(AttributeType::INDEX), indices.size(), (char*)indices.data(), sizeof(uint16_t));
        mesh.indices.setRenderAttributes(false);
        mesh.numSubmeshes = (unsigned int)centers.size();
        for (unsigned int i = 0; i < mesh.numSubmeshes; i++){
            Attribute part = *mesh.indices.getAttribute(AttributeType::INDEX);
            part.setBufferName("indices");
            part.setCount(6);
            part.setOffset(i * 6 * sizeof(uint16_t));
            mesh.submeshes[i].primitiveType = PrimitiveType::TRIANGLES;
            mesh.submeshes[i].attributes[AttributeType::INDEX] = part;
        }
        scene.getSystem<MeshSystem>()->calculateMeshAABB(mesh);
    };
    Material opaque;
    opaque.baseColorFactor = Vector4(0.25f, 0.22f, 0.2f, 1.0f);
    Material blended = opaque;
    blended.alphaMode = MaterialAlphaMode::BLEND;
    blended.baseColorFactor.w = 0.5f;
    Mesh own(&scene);
    squares(own, {1.5f});
    own.setMaterial(0, opaque);
    Mesh split(&scene);
    squares(split, {-1.5f, 1.5f});
    split.setMaterial(0, blended);
    opaque.sortPriority = 1;
    split.setMaterial(1, opaque);
    ASSERT_TRUE(render());

    int left = 0, top = 0, right = 0, bottom = 0;
    ASSERT_TRUE(project(camera, Vector3(0.6f, 3.4f, -3.0f), left, top));
    ASSERT_TRUE(project(camera, Vector3(2.4f, 1.6f, -3.0f), right, bottom));
    ASSERT_GT(right - left, 10);
    ASSERT_GT(bottom - top, 10);
    const int width = (int)GpuEnvironment::target().getWidth();
    const MeshComponent& ownMesh = own.getComponent<MeshComponent>();
    const MeshComponent& splitMesh = split.getComponent<MeshComponent>();
    // marched past the square, and only to the middle of the way
    for (float distance : {40.0f, 5.0f}){
        fog.setVolumetricDistance(distance);
        for (AtmosphereQuality quality : {AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
            Engine::setAtmosphereQuality(quality);
            auto picture = [&](bool splits){
                own.setVisible(!splits);
                split.setVisible(splits);
                EXPECT_TRUE(render());
                GpuEnvironment::drawFrames(2);
                return readAtmosphereTarget();
            };
            const std::vector<uint8_t> alone = picture(false);
            EXPECT_EQ(ownMesh.submeshes[0].libraryBindings.slotFogSlices.first, -1);
            const std::vector<uint8_t> asPart = picture(true);
            EXPECT_TRUE(splitMesh.splitQueues);
            EXPECT_NE(splitMesh.submeshes[1].libraryBindings.slotFogSlices.first, -1);
            EXPECT_TRUE(ranFogSlices(info()));
            int largest = 0;
            for (int y = top; y < bottom; y++){
                for (int x = left; x < right; x++){
                    for (int c = 0; c < 3; c++){
                        const size_t p = ((size_t)y * width + x) * 4 + c;
                        largest = std::max(largest, std::abs((int)alone[p] - (int)asPart[p]));
                    }
                }
            }
            std::printf("[atmosphere] opaque submesh of a split mesh %s, %.0f m marched: largest difference to a mesh of its own %d\n",
                        AtmosphereTiers::getName(quality), distance, largest);
            EXPECT_LE(largest, 1) << AtmosphereTiers::getName(quality) << ", " << distance << " m marched";
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// The fog slices hold the fog of every depth: behind a curtain of light across the view a blended pane
// takes the fog an opaque one has at its distance, before the curtain none of its light.
TEST_F(AtmosphereGpu, TheFogSlicesFollowTheDepth){
    JASPER_REQUIRE_GPU();
    smallView();
    const Vector3 grey(0.25f, 0.22f, 0.2f);
    // a hall whose roof has a slit 1 m wide, 4.9 to 5.9 m before the camera
    box(Vector3(0.0f, -1.0f, -5.0f), Vector3(24.0f, 1.0f, 34.0f), grey);
    box(Vector3(0.0f, 6.0f, 6.0f), Vector3(24.0f, 1.0f, 11.0f), grey);
    box(Vector3(0.0f, 6.0f, -11.5f), Vector3(24.0f, 1.0f, 22.0f), grey);
    box(Vector3(-11.5f, 0.0f, -5.0f), Vector3(1.0f, 6.0f, 34.0f), grey);
    box(Vector3(11.5f, 0.0f, -5.0f), Vector3(1.0f, 6.0f, 34.0f), grey);
    box(Vector3(0.0f, 0.0f, -22.0f), Vector3(24.0f, 6.0f, 1.0f), grey);
    box(Vector3(0.0f, 0.0f, 11.0f), Vector3(24.0f, 6.0f, 1.0f), grey);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.0f, -1.0f, -0.02f);
    sun.setIntensity(2.0f);
    sun.setShadows(true);
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.1f, 0.1f, 0.15f);
    fog.setAttenuationDistance(25.0f);
    fog.setBaseHeight(20.0f);
    fog.setMaximumHeight(60.0f);
    fog.setAnisotropy(0.0f);
    fog.setDirectionalInscattering(0.5f);
    fog.setVolumetric(true);
    fog.setVolumetricDistance(40.0f);
    camera.setPosition(0.0f, 2.4f, 5.4f);
    camera.setTarget(0.0f, 2.4f, -6.0f);
    camera.setFarClip(100.0f);
    Primitive& pane = box(Vector3(0.0f, 0.0f, 0.0f), Vector3(30.0f, 20.0f, 0.02f), Vector3(0.0f, 0.0f, 0.0f));
    pane.setReceiveLights(false);
    auto at = [&](float distance, bool blended){
        pane.setTransparent(blended);
        pane.setColor(0.0f, 0.0f, 0.0f, blended ? 0.998f : 1.0f);
        pane.setPosition(0.0f, 2.4f, 5.4f - distance);
        EXPECT_TRUE(render());
        return readAtmosphereTarget();
    };
    // the curtain within the marched distance, and behind it (#1529). There an opaque surface has few jittered
    // taps for it, so what is right is the opaque one marched through, at High: the pictures of the first round
    std::map<float, std::vector<uint8_t>> through;
    std::vector<uint8_t> opaque;
    for (float marched : {40.0f, 4.0f}){
        for (AtmosphereQuality quality : {AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
            const std::string name = std::string(AtmosphereTiers::getName(quality)) + ", " + std::to_string((int)marched) + " m marched";
            for (float distance : {2.5f, 7.0f, 12.0f, 24.0f}){
                Engine::setAtmosphereQuality(quality);
                fog.setVolumetricDistance(marched);
                if (marched >= distance){
                    opaque = at(distance, false);
                    if (quality == AtmosphereQuality::HIGH)
                        through[distance] = opaque;
                }else
                    opaque = through.at(distance);
                const std::vector<uint8_t> blended = at(distance, true);
                int largest = 0;
                for (size_t i = 0; i < opaque.size(); i++)
                    largest = std::max(largest, std::abs((int)opaque[i] - (int)blended[i]));
                const double mean = atmosphereMeanDifference(opaque, blended);
                std::printf("[atmosphere] curtain %s, pane at %.1f m: blended against opaque mean %.2f, largest %d\n", name.c_str(), distance, mean, largest);
                EXPECT_LE(mean, 6.0) << name << " " << distance;
                // (behind the marched distance the parts are longer than the curtain is wide)
                EXPECT_LE(largest, marched < distance ? 24 : 16) << name << " " << distance;
            }
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// A blended sheet of water under a long roof, seen from 5 m above it: dark up to the end of the shadows and lit
// from there on, with no seam where the marched fog ends.
TEST_F(AtmosphereGpu, ABlendedSurfaceShowsNoSeamAtTheVolumetricDistance){
    JASPER_REQUIRE_GPU();
    box(Vector3(0.0f, 12.0f, -100.0f), Vector3(400.0f, 1.0f, 300.0f), Vector3(0.1f, 0.1f, 0.1f));
    Primitive& water = box(Vector3(0.0f, 3.0f, -100.0f), Vector3(400.0f, 0.02f, 300.0f), Vector3(0.0f, 0.0f, 0.0f));
    water.setReceiveLights(false);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.0f, -1.0f, 0.0f);
    sun.setIntensity(1.0f);
    sun.setShadows(true);
    sun.setShadowDistance(60.0f);
    scene.setGlobalIllumination(0.0f, Vector3(0.0f, 0.0f, 0.0f));
    camera.setPosition(0.0f, 8.0f, 0.0f);
    camera.setTarget(0.0f, 4.0f, -40.0f);
    camera.setFarClip(400.0f);
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.0f, 0.0f, 0.0f);
    fog.setAttenuationDistance(80.0f);
    fog.setBaseHeight(50.0f);
    fog.setMaximumHeight(100.0f);
    fog.setDirectionalInscattering(0.5f);
    fog.setAnisotropy(0.0f);
    fog.setSkyFill(false);
    fog.setVolumetric(true);
    const int width = (int)GpuEnvironment::target().getWidth();
    const int height = (int)GpuEnvironment::target().getHeight();
    auto picture = [&](bool blended, float marched, const std::string& name){
        water.setTransparent(blended);
        water.setColor(0.0f, 0.0f, 0.0f, blended ? 0.998f : 1.0f);
        fog.setVolumetricDistance(marched);
        EXPECT_TRUE(render());
        GpuEnvironment::drawFrames(2);
        const std::vector<uint8_t> image = readAtmosphereTarget();
        writePng(getOutputDirectory() + "/atmosphere_water_" + name + ".png", image, width, height);
        return image;
    };
    int x = 0, y = 0;
    ASSERT_TRUE(render());
    ASSERT_TRUE(project(camera, Vector3(0.0f, 3.0f, -200.0f), x, y));
    for (AtmosphereQuality quality : {AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
        const std::string name = AtmosphereTiers::getName(quality);
        Engine::setAtmosphereQuality(quality);
        const std::vector<uint8_t> opaque = picture(false, 15.0f, name + "_opaque");
        const std::vector<uint8_t> blended = picture(true, 15.0f, name + "_blended");
        const std::vector<uint8_t> through = picture(false, 250.0f, name + "_marched_through");
        // the rows of the water alone
        double mean = 0.0;
        double meanThrough = 0.0;
        int largest = 0;
        for (size_t i = (size_t)(y + 1) * width * 4; i < opaque.size(); i++){
            const int difference = std::abs((int)opaque[i] - (int)blended[i]);
            largest = std::max(largest, difference);
            mean += difference;
            meanThrough += std::abs((int)through[i] - (int)blended[i]);
        }
        const double bytes = (double)(opaque.size() - (size_t)(y + 1) * width * 4);
        std::printf("[atmosphere] water %s, 15 m marched: blended against opaque mean %.2f, largest %d; against an opaque one marched through mean %.2f\n",
                    name.c_str(), mean / bytes, largest, meanThrough / bytes);
        EXPECT_GT(atmosphereLuminance(blended, x - 8, y + 1, 16, 4), 60.0) << "lit past the shadows";
        EXPECT_LE(mean / bytes, 2.0) << name;
        EXPECT_LE(meanThrough / bytes, 3.0) << name;
        EXPECT_LE(largest, 24) << name;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    // shaders/Crowded: a blended project shader that applies the scene's fog and has as many textures as
    // a fragment stage may bind
    bool readCrowded(const std::string& path, std::string& content){
        if (path == "shaders/Crowded.vert"){
            content = "#version 450\n#include \"includes/surface_vs.glsl\"\n";
            return true;
        }
        if (path != "shaders/Crowded.frag")
            return false;
        std::string manifest, uniforms, sum;
        for (int i = 0; i < 16; i++){
            const std::string name = "u_layer" + std::to_string(i);
            manifest += "// @texture " + name + "Texture white \"Layer\"\n";
            uniforms += "uniform texture2D " + name + "Texture;\nuniform sampler " + name + "_smp;\n";
            sum += "    layers += texture(sampler2D(" + name + "Texture, " + name + "_smp), vec2(0.5)).rgb;\n";
        }
        content = "#version 450\n// @shader mesh\n// @lighting none\n// @require position\n" + manifest +
                  "// @state blend=alpha zwrite=off cull=off shadows=off\n" + uniforms +
                  "in vec3 v_position;\nout vec4 g_finalColor;\n#include \"includes/output.glsl\"\n"
                  "void main(){\n    vec3 layers = vec3(0.0);\n" + sum +
                  "    g_finalColor = finalizeStraightColor(vec4(layers / 64.0 + v_position * 0.0, 0.998));\n}\n";
        return true;
    }

}

// A variant whose textures leave none for the slices is built without them (FOG_SLICES_LEFT_OUT): it
// draws, with the analytic fog it has at Low, and asks for no slices.
TEST_F(AtmosphereGpu, AShaderWithoutATextureLeftKeepsTheAnalyticFog){
    JASPER_REQUIRE_GPU();
    if (!ShaderPool::isRuntimeCompilationSupported())
        GTEST_SKIP() << "this build compiles no shaders";
    ShaderManifests::setForkReader(readCrowded);
    ShaderManifests::clearForks();
    {
        Light sun(&scene);
        Fog fog(&scene);
        sealedRoom(sun, fog);
        fog.setVolumetric(true);
        Primitive& pane = box(Vector3(0.0f, 1.0f, -3.0f), Vector3(4.0f, 3.0f, 0.05f), Vector3(1.0f, 1.0f, 1.0f));
        Material material;
        material.shader = "shaders/Crowded";
        pane.setMaterial(material);
        pane.setTransparent(true);
        ASSERT_TRUE(render());
        int x = 0, y = 0;
        ASSERT_TRUE(project(camera, Vector3(0.0f, 2.5f, -3.0f), x, y));
        auto centre = [&](AtmosphereQuality quality){
            Engine::setAtmosphereQuality(quality);
            EXPECT_TRUE(render());
            GpuEnvironment::drawFrames(2);
            EXPECT_FALSE(ranFogSlices(info())) << AtmosphereTiers::getName(quality);
            return atmosphereLuminance(readAtmosphereTarget(), x - 8, y - 8, 16, 16);
        };
        const double low = centre(AtmosphereQuality::LOW), high = centre(AtmosphereQuality::HIGH);
        pane.setVisible(false);
        const double behind = centre(AtmosphereQuality::HIGH);
        std::printf("[atmosphere] a pane with 16 textures: %.1f at Low, %.1f at High, %.1f behind it\n", low, high, behind);
        EXPECT_NEAR(high, low, 1.0);
        EXPECT_GT(high, behind + 20.0) << "it draws";
    }
    ShaderManifests::setForkReader(nullptr);
    ShaderManifests::clearForks();
    EXPECT_NO_ENGINE_ERRORS();
}

// The slices cost nothing where nothing reads them: a fog that is not volumetric, the qualities without
// them, no transparent surface in view. Their target goes with the last reader.
TEST_F(AtmosphereGpu, TheFogSlicesRunOnlyForWhatReadsThem){
    JASPER_REQUIRE_GPU();
    smallView();
    Light sun(&scene);
    Fog fog(&scene);
    sealedRoom(sun, fog);
    sun.setShadowDistance(60.0f);
    fog.setVolumetric(true);
    ASSERT_TRUE(render());
    EXPECT_FALSE(ranFogSlices(info())) << "opaque surfaces only";
    const size_t without = info().vramBytes;

    Primitive& pane = box(Vector3(0.0f, 1.0f, -3.0f), Vector3(4.0f, 3.0f, 0.05f), Vector3(1.0f, 1.0f, 1.0f));
    pane.setColor(0.3f, 0.3f, 0.35f, 0.8f);
    pane.setTransparent(true);
    // a fifth row of tiles only where the sun's shadow reaches behind the marched distance
    struct Atlas { AtmosphereQuality quality; float distance; size_t bytes; };
    for (const auto& [quality, distance, slices] : {Atlas{AtmosphereQuality::HIGH, 40.0f, 640 * 450 * 8}, Atlas{AtmosphereQuality::HIGH, 300.0f, 640 * 360 * 8},
                                                    Atlas{AtmosphereQuality::MEDIUM, 300.0f, 512 * 288 * 8}, Atlas{AtmosphereQuality::MEDIUM, 40.0f, 512 * 360 * 8}}){
        Engine::setAtmosphereQuality(quality);
        fog.setVolumetricDistance(distance);
        pane.setPosition(0.0f, 1.0f, -3.0f);
        ASSERT_TRUE(render());
        GpuEnvironment::drawFrames(2);
        EXPECT_TRUE(ranFogSlices(info())) << AtmosphereTiers::getName(quality);
        const size_t with = info().vramBytes;
        // behind the camera
        pane.setPosition(0.0f, 1.0f, 30.0f);
        GpuEnvironment::drawFrames(3);
        EXPECT_FALSE(ranFogSlices(info())) << AtmosphereTiers::getName(quality);
        EXPECT_EQ(with - info().vramBytes, slices) << AtmosphereTiers::getName(quality) << ": one target, freed with its last reader";
        if (quality == AtmosphereQuality::HIGH){
            EXPECT_EQ(info().vramBytes, without);
        }
    }
    // a Text Mesh reads them too: hidden, or behind the camera, it does not
    {
        TextMesh text(&scene);
        text.setText("FOG");
        text.setFontSize(200);
        text.setPosition(-1.0f, 1.0f, -3.0f);
        ASSERT_TRUE(render());
        GpuEnvironment::drawFrames(2);
        EXPECT_TRUE(ranFogSlices(info())) << "a text";
        text.setVisible(false);
        GpuEnvironment::drawFrames(2);
        EXPECT_FALSE(ranFogSlices(info())) << "a hidden text";
        text.setVisible(true);
        text.setPosition(-1.0f, 1.0f, 30.0f);
        GpuEnvironment::drawFrames(2);
        EXPECT_FALSE(ranFogSlices(info())) << "a text behind the camera";
    }
    pane.setPosition(0.0f, 1.0f, -3.0f);
    for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::OFF}){
        Engine::setAtmosphereQuality(quality);
        ASSERT_TRUE(render());
        GpuEnvironment::drawFrames(2);
        EXPECT_FALSE(ranFogSlices(info())) << AtmosphereTiers::getName(quality);
    }
    Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
    fog.setVolumetric(false);
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(2);
    EXPECT_FALSE(ranFogSlices(info())) << "Volumetric off";
    EXPECT_NO_ENGINE_ERRORS();
}

// The editor sets the scene again before every pass of its Game view (#1606): what reads the slices keeps
// their variants, or it would load again each time and the frame never settle
TEST_F(AtmosphereGpu, ASceneSetAgainEveryFrameKeepsItsFogSlices){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.0f, -1.0f, -0.3f);
    sun.setShadows(true);
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setVolumetric(true);
    camera.setPosition(0.0f, 0.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, -6.0f);
    Primitive& pane = box(Vector3(-2.0f, -1.0f, 0.0f), Vector3(1.5f, 1.5f, 0.05f), Vector3(1.0f, 0.0f, 0.0f));
    pane.setColor(1.0f, 0.0f, 0.0f, 0.5f);
    pane.setTransparent(true);
    OutlinedBox crate(&scene, Vector3(2.0f, 0.0f, 0.0f), 1.5f);
    Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
    Scene* current = &scene;
    ASSERT_TRUE(GpuEnvironment::runFrames([current](){
        Engine::setScene(current);
        return current->getSystem<RenderSystem>()->isAllLoaded() && Engine::isSettledForCapture();
    }, 600)) << "every frame loads the objects again";
    EXPECT_TRUE(ranFogSlices(info()));
    // (a load again within one frame leaves the frame settled: its new GPU buffers tell it)
    const uint32_t buffersMade = sg_query_stats().total.buffers.allocated;
    int again = 0;
    ASSERT_TRUE(GpuEnvironment::runFrames([current, &again](){
        Engine::setScene(current);
        return ++again > 5;
    }, 20));
    EXPECT_EQ(sg_query_stats().total.buffers.allocated, buffersMade) << "the pane loads again with the scene";
}

// A game that changes its quality while it runs takes the variants with the slices and back: nothing is
// missing from a frame meanwhile, and sprites batch with them as without
TEST_F(AtmosphereGpu, TheFogSlicesComeAndGoWithTheQuality){
    JASPER_REQUIRE_GPU();
    smallView();
    scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.0f, -1.0f, -0.3f);
    sun.setShadows(true);
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setColor(0.05f, 0.05f, 0.05f);
    fog.setAttenuationDistance(200.0f);
    fog.setVolumetric(true);
    fog.setSkyFill(false);
    camera.setPosition(0.0f, 0.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, -6.0f);
    camera.setFarClip(100.0f);
    // red the pane, green the sprites, blue the outline of a black box
    Primitive& pane = box(Vector3(-2.0f, -1.0f, 0.0f), Vector3(1.5f, 1.5f, 0.05f), Vector3(1.0f, 0.0f, 0.0f));
    pane.setColor(1.0f, 0.0f, 0.0f, 0.95f);
    pane.setTransparent(true);
    pane.setReceiveLights(false);
    OutlinedBox crate(&scene, Vector3(2.0f, 0.0f, 0.0f), 1.5f);
    crate.outline.setColor(Vector4(0.0f, 0.0f, 1.0f, 1.0f));
    crate.outline.setWidth(8.0f);
    std::vector<std::unique_ptr<Sprite>> sprites;
    for (int i = 0; i < 6; i++){
        sprites.push_back(std::make_unique<Sprite>(&scene));
        Sprite& sprite = *sprites.back();
        sprite.setSize(1, 1);
        sprite.setPosition(-0.8f + 0.3f * (float)i, 1.0f, 0.0f);
        sprite.setColor(0.0f, 1.0f, 0.0f, 0.95f);
        sprite.setTransparent(true);
    }
    auto counts = [&](){
        const std::vector<uint8_t> image = readAtmosphereTarget();
        std::array<int, 3> pixels = {0, 0, 0};
        for (size_t p = 0; p < image.size(); p += 4){
            for (int c = 0; c < 3; c++)
                pixels[c] += image[p + c] > 110 && image[p + (c + 1) % 3] < 90 && image[p + (c + 2) % 3] < 90;
        }
        return pixels;
    };
    auto batched = [&](){
        const RenderSystem::BatchFrame* frame = renderSystem().getBatchFrame(SystemRender::FRAME_STATS_FRAME);
        return frame ? frame->stats.batchedObjects : 0u;
    };
    Engine::setAtmosphereQuality(AtmosphereQuality::LOW);
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(3);
    const std::array<int, 3> before = counts();
    const uint32_t batchedBefore = batched();
    for (int c = 0; c < 3; c++)
        ASSERT_GT(before[c], 20) << "channel " << c;
    EXPECT_GE(batchedBefore, 6u);
    // the frames after a change without the pane, the sprites and the outline: watched until every object is
    // loaded and nothing is still being created in the background, and 3 frames more, 10 at least
    auto missing = [&](const std::string& change){
        std::array<int, 3> frames = {0, 0, 0};
        int lastMissing = -1;
        int frame = 0;
        for (int settled = 0; frame < 3000 && (frame < 10 || settled < 3); frame++){
            GpuEnvironment::drawFrames(1);
            const std::array<int, 3> now = counts();
            for (int c = 0; c < 3; c++){
                if (now[c] < before[c] / 2){
                    frames[c]++;
                    lastMissing = frame;
                }
            }
            settled = renderSystem().isAllLoaded() && SystemRender::isGpuCreationIdle() ? settled + 1 : 0;
        }
        std::printf("[atmosphere] %s: %d frames without the pane, %d without the sprites, %d without the outline; the last of them %d, watched %d\n",
                    change.c_str(), frames[0], frames[1], frames[2], lastMissing, frame);
        EXPECT_LT(frame, 3000) << change << " never settled";
        return frames;
    };
    auto drawsAll = [&](){
        const std::array<int, 3> now = counts();
        return now[0] >= before[0] / 2 && now[1] >= before[1] / 2 && now[2] >= before[2] / 2;
    };
    for (AtmosphereQuality quality : {AtmosphereQuality::MEDIUM, AtmosphereQuality::OFF, AtmosphereQuality::HIGH, AtmosphereQuality::LOW}){
        Engine::setAtmosphereQuality(quality);
        const std::array<int, 3> frames = missing(std::string("to ") + AtmosphereTiers::getName(quality));
        EXPECT_EQ(frames[0], 0) << AtmosphereTiers::getName(quality);
        EXPECT_EQ(frames[1], 0) << AtmosphereTiers::getName(quality);
        EXPECT_EQ(frames[2], 0) << AtmosphereTiers::getName(quality);
        ASSERT_TRUE(render());
        GpuEnvironment::drawFrames(2);
        EXPECT_TRUE(drawsAll()) << AtmosphereTiers::getName(quality);
        EXPECT_EQ(ranFogSlices(info()), quality == AtmosphereQuality::MEDIUM || quality == AtmosphereQuality::HIGH) << AtmosphereTiers::getName(quality);
        EXPECT_EQ(batched(), batchedBefore) << AtmosphereTiers::getName(quality);
    }
    // Volumetric loads every mesh again, and its outline with it, on the shader the reload waited for: nothing is
    // missing where pipelines are made at once (GL); where they compile, the frames that takes
    Engine::setAtmosphereQuality(AtmosphereQuality::HIGH);
    ASSERT_TRUE(render());
    for (bool volumetric : {false, true}){
        fog.setVolumetric(volumetric);
        const std::array<int, 3> frames = missing(volumetric ? "volumetric on" : "volumetric off");
        EXPECT_EQ(frames[0], 0) << volumetric;
        EXPECT_EQ(frames[1], 0) << volumetric;
        if (Engine::isOpenGL()){
            EXPECT_EQ(frames[2], 0) << volumetric;
        }else if (Engine::getGraphicBackend() != GraphicBackend::VULKAN){
            EXPECT_LE(frames[2], 1) << volumetric;
        }
        ASSERT_TRUE(render());
        EXPECT_TRUE(drawsAll()) << volumetric;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    // the valley fog written into the component itself: a running scene's Fog setters go to the
    // runtime layer (docs/specs/S101-vapor.md R43), which is a layer to resolve
    FogComponent& valleyFogComponent(Scene& scene, Fog& fog){
        FogComponent& component = scene.getComponent<FogComponent>(fog.getEntity());
        component.type = FogType::HEIGHT;
        component.color = Color::sRGBToLinear(Vector3(0.62f, 0.68f, 0.78f));
        component.attenuationDistance = 90.0f;
        component.baseHeight = 0.0f;
        component.maximumHeight = 30.0f;
        component.directionalInscattering = 0.5f;
        component.anisotropy = 0.6f;
        component.maxFogDistance = 3000.0f;
        return component;
    }


    // docs/specs/S101-vapor.md AC6: a ceiling (the wall between the light and the view) with one
    // hole under a point or spot light above it; the camera, below, looks along the room. The
    // light reaches the fog below only through the hole: a lit column in the middle of the view,
    // and none to its sides, where an unshadowed light shines through the ceiling.
    struct FogLightRoom{
        Light light;
        Fog fog;
        int columnX = 0, columnY = 0, sideX = 0, sideY = 0, band = 0;
        explicit FogLightRoom(Scene* scene): light(scene), fog(scene){}
    };

}

TEST_F(AtmosphereGpu, NoProfileNoResolve){
    // R11, R20 (AC4): with no profile, zone, blend or runtime write the passes read the Fog itself:
    // no resolve, the same uploads, the same passes; a profile holding the very same values renders
    // the very same frame through the resolve
    JASPER_REQUIRE_GPU();
    FogProfileLibrary::clear();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    FogComponent& component = valleyFogComponent(scene, fog);
    component.volumetric = true;
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);

    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getFogLook(), &component);
    EXPECT_EQ(component.runtime.get(), nullptr);
    const std::vector<uint8_t> plain = readAtmosphereTarget();
    const std::vector<std::string> plainPasses = info().passes;
    ASSERT_FALSE(plainPasses.empty());

    // the same look as a profile: resolved, and the frame is the same to the bit
    FogProfileLibrary::set("FogProfiles/same.fogprofile", FogProfileData::fromFog(component, "Same"));
    component.profile = "FogProfiles/same.fogprofile";
    ASSERT_TRUE(render());
    const FogComponent* look = renderSystem().getFogLook();
    ASSERT_NE(look, nullptr);
    EXPECT_NE(look, &component);
    EXPECT_EQ(atmosphereMeanDifference(readAtmosphereTarget(), plain), 0.0);
    EXPECT_EQ(info().passes, plainPasses);

    // unlinked: the Fog itself again
    component.profile.clear();
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getFogLook(), &component);
    EXPECT_EQ(atmosphereMeanDifference(readAtmosphereTarget(), plain), 0.0);
    FogProfileLibrary::clear();
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereGpu, ProfilesZonesAndWritesReachThePasses){
    // R7: what the renderer draws is the resolved look: a profile's colour, a zone around the
    // camera, a runtime write, each on the frame it is set
    JASPER_REQUIRE_GPU();
    FogProfileLibrary::clear();
    Light sun(&scene);
    buildValley(sun);
    Fog fog(&scene);
    FogComponent& component = valleyFogComponent(scene, fog);
    camera.setPosition(0.0f, 8.0f, 30.0f);
    camera.setTarget(0.0f, 4.0f, -100.0f);
    camera.setFarClip(3000.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> own = readAtmosphereTarget();

    // the far buildings sit in the fog: their colour follows the fog's
    int x = 0, y = 0;
    ASSERT_TRUE(project(camera, Vector3(0.0f, 2.0f, -400.0f), x, y));
    auto redness = [&](const std::vector<uint8_t>& rgba){
        const int width = (int)GpuEnvironment::target().getWidth();
        const size_t p = ((size_t)y * width + x) * 4;
        return (int)rgba[p] - (int)rgba[p + 2];
    };

    FogComponent red;
    red.color = Vector3(0.8f, 0.05f, 0.02f);
    FogProfileData redProfile;
    redProfile.setFrom(red, FogField::Color);
    FogProfileLibrary::set("FogProfiles/red.fogprofile", redProfile);
    component.profile = "FogProfiles/red.fogprofile";
    ASSERT_TRUE(render());
    const std::vector<uint8_t> linked = readAtmosphereTarget();
    EXPECT_GT(atmosphereMeanDifference(linked, own), 2.0);
    EXPECT_GT(redness(linked), redness(own) + 40);

    // an edit of the profile shows on the next frame (R5)
    FogComponent blue;
    blue.color = Vector3(0.02f, 0.05f, 0.8f);
    FogProfileData blueProfile;
    blueProfile.setFrom(blue, FogField::Color);
    FogProfileLibrary::set("FogProfiles/red.fogprofile", blueProfile);
    ASSERT_TRUE(render());
    EXPECT_LT(redness(readAtmosphereTarget()), redness(own) - 20);
    FogProfileLibrary::set("FogProfiles/red.fogprofile", redProfile);

    // a zone around the camera with the own look wins over the profile
    FogProfileLibrary::set("FogProfiles/own.fogprofile", FogProfileData::fromFog(component, "Own"));
    FogZone zone(&scene);
    zone.setPosition(0.0f, 8.0f, 30.0f);
    zone.setProfile("FogProfiles/own.fogprofile");
    zone.setPriority(1);
    ASSERT_TRUE(render());
    EXPECT_EQ(atmosphereMeanDifference(readAtmosphereTarget(), own), 0.0);
    // the camera leaves it: the profile's look again
    zone.setPosition(0.0f, 8.0f, 500.0f);
    ASSERT_TRUE(render());
    EXPECT_EQ(atmosphereMeanDifference(readAtmosphereTarget(), linked), 0.0);

    // a script's write (the scene runs) shows over all of it
    fog.setColor(0.62f, 0.68f, 0.78f);
    EXPECT_TRUE(FogScene::hasOverride(component, FogField::Color));
    ASSERT_TRUE(render());
    EXPECT_EQ(atmosphereMeanDifference(readAtmosphereTarget(), own), 0.0);
    FogScene::resetRuntime(&scene);
    FogProfileLibrary::clear();
    EXPECT_NO_ENGINE_ERRORS();
}

class AtmosphereFogLightGpu : public AtmosphereGpu {
protected:
    void buildRoom(FogLightRoom& room, LightType type){
        ground(200.0f, Vector3(0.3f, 0.3f, 0.3f));
        box(Vector3(0.0f, 0.0f, -50.0f), Vector3(80.0f, 11.0f, 1.0f), Vector3(0.1f, 0.1f, 0.1f));
        // the ceiling at 10 m, with a 4 x 4 m hole at x -2..2, z -27..-23
        const Vector3 dark(0.1f, 0.1f, 0.1f);
        box(Vector3(-21.0f, 10.0f, -20.0f), Vector3(38.0f, 1.0f, 60.0f), dark);
        box(Vector3(21.0f, 10.0f, -20.0f), Vector3(38.0f, 1.0f, 60.0f), dark);
        box(Vector3(0.0f, 10.0f, -38.5f), Vector3(4.0f, 1.0f, 23.0f), dark);
        box(Vector3(0.0f, 10.0f, -6.5f), Vector3(4.0f, 1.0f, 33.0f), dark);

        room.light.setType(type);
        room.light.setPosition(0.0f, 18.0f, -25.0f);
        room.light.setDirection(0.0f, -1.0f, 0.0f);
        room.light.setConeAngle(60.0f, 80.0f);
        room.light.setRange(40.0f);
        room.light.setColor(1.0f, 0.9f, 0.75f);
        room.light.setIntensity(300.0f);
        room.light.setShadows(true);

        room.fog.setType(FogType::HEIGHT);
        room.fog.setColor(0.01f, 0.01f, 0.015f);
        room.fog.setAttenuationDistance(30.0f);
        room.fog.setBaseHeight(20.0f);
        room.fog.setMaximumHeight(60.0f);
        room.fog.setDirectionalInscattering(0.0f);
        room.fog.setAnisotropy(0.0f);
        room.fog.setVolumetric(true);
        room.fog.setVolumetricDistance(60.0f);
        room.fog.setSkyFill(false);
        room.fog.setLightShafts(true);

        camera.setPosition(0.0f, 3.0f, 0.0f);
        camera.setTarget(0.0f, 3.0f, -25.0f);
        camera.setFarClip(150.0f);
        // the column under the hole, and a column of fog 8 m to its side (in the light's cone,
        // under the ceiling): the side's rays never cross the lit column
        const int height = (int)GpuEnvironment::target().getHeight();
        room.band = height / 8;
        ASSERT_TRUE(project(camera, Vector3(0.0f, 3.0f, -25.0f), room.columnX, room.columnY));
        ASSERT_TRUE(project(camera, Vector3(-8.0f, 3.0f, -25.0f), room.sideX, room.sideY));
    }

    double column(const FogLightRoom& room, const std::vector<uint8_t>& image){
        return atmosphereLuminance(image, room.columnX - 4, room.columnY - room.band / 2, 8, room.band);
    }

    double side(const FogLightRoom& room, const std::vector<uint8_t>& image){
        return atmosphereLuminance(image, room.sideX - 4, room.sideY - room.band / 2, 8, room.band);
    }

    // what get_atmosphere_info reports of the room's one light (non-fatal: the images are checked
    // whatever it says)
    void expectFogLight(const FogLightRoom& room, const char* name, bool scattered, bool shadowed, const char* reason){
        const std::vector<AtmosphereFogLight>& lights = info().fogLights;
        EXPECT_EQ(lights.size(), 1u) << name;
        if (lights.size() != 1)
            return;
        EXPECT_EQ(lights[0].entity, room.light.getEntity()) << name;
        EXPECT_EQ(lights[0].scattered, scattered) << name;
        EXPECT_EQ(lights[0].shadowed, shadowed) << name;
        EXPECT_EQ(lights[0].reason, reason) << name;
    }

    // every tier: the light scatters through the hole only; without light shafts (no shadows in
    // the fog) it shines through the ceiling too. High last: the golden.
    void checkRoom(FogLightRoom& room, const char* golden){
        for (AtmosphereQuality quality : {AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM, AtmosphereQuality::HIGH}){
            const char* name = AtmosphereTiers::getName(quality);
            Engine::setAtmosphereQuality(quality);
            room.light.setVolumetricIntensity(0.0f);
            room.fog.setLightShafts(true);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> dark = readAtmosphereTarget();
            expectFogLight(room, name, false, false, "volumetric_intensity");

            room.light.setVolumetricIntensity(1.0f);
            room.fog.setLightShafts(false);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> unshadowed = readAtmosphereTarget();
            expectFogLight(room, name, true, false, "");

            room.fog.setLightShafts(true);
            ASSERT_TRUE(render());
            const std::vector<uint8_t> shadowed = readAtmosphereTarget();
            expectFogLight(room, name, true, true, "");
            EXPECT_EQ(info().localLights, 1) << name;

            std::printf("[atmosphere] %s %s: column dark %.1f unshadowed %.1f shadowed %.1f, side dark %.1f unshadowed %.1f shadowed %.1f\n",
                        golden, name, column(room, dark), column(room, unshadowed), column(room, shadowed), side(room, dark),
                        side(room, unshadowed), side(room, shadowed));
            // the light through the hole
            EXPECT_GE(column(room, shadowed), column(room, dark) + 10.0) << name;
            // without shadows it shines through the ceiling (the scene shows what shadows remove)
            EXPECT_GE(side(room, unshadowed), side(room, dark) + 10.0) << name;
            // with them, no light behind the wall
            EXPECT_LE(side(room, shadowed), side(room, dark) + 1.5) << name;
        }
        EXPECT_GOLDEN_OPTIONS(golden, atmosphereGoldenTolerance());
    }
};

TEST_F(AtmosphereFogLightGpu, SpotLightShadowedInTheFog){
    JASPER_REQUIRE_GPU();
    FogLightRoom room(&scene);
    ASSERT_NO_FATAL_FAILURE(buildRoom(room, LightType::SPOT));
    ASSERT_NO_FATAL_FAILURE(checkRoom(room, "fog_spot_shadowed"));
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(AtmosphereFogLightGpu, PointLightShadowedInTheFog){
    JASPER_REQUIRE_GPU();
    FogLightRoom room(&scene);
    ASSERT_NO_FATAL_FAILURE(buildRoom(room, LightType::POINT));
    ASSERT_NO_FATAL_FAILURE(checkRoom(room, "fog_point_shadowed"));
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace AtmosphereGpuTest_cpp
