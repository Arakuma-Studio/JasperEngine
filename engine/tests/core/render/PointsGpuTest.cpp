// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The picture of a Point Renderer, pixel by pixel, against the rule of point primitives: a point
// covers the pixels whose centre is in the square of its size around its position, and its
// texture runs over that square. Points were primitives until Direct3D 11 (which has no point
// size) needed quads; the quads draw the same pixels. glcore, Vulkan, Metal.

#include "Engine.h"
#include "Scene.h"
#include "component/PointsComponent.h"
#include "object/Camera.h"
#include "object/Points.h"
#include "pool/ShaderPool.h"
#include "shader/RuntimeShaderCompiler.h"
#include "shader/ShaderDataSerializer.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TestPack.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace PointsGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    constexpr int POINTS_VIEW = 128;
    constexpr int POINTS_ART = 4;

    // 4x4 texels, each its own colour of 0 and 255 (exact through the sRGB conversions) but the
    // repeats, which no two neighbours are; asymmetric both ways
    const std::array<uint8_t, POINTS_ART * POINTS_ART * 4>& pointsArt(){
        static const std::array<uint8_t, POINTS_ART * POINTS_ART * 4> art = [](){
            const int colors[POINTS_ART * POINTS_ART] = {1, 2, 3, 4, 5, 6, 7, 1, 2, 4, 1, 3, 6, 5, 2, 7};
            std::array<uint8_t, POINTS_ART * POINTS_ART * 4> out = {};
            for (int i = 0; i < POINTS_ART * POINTS_ART; i++){
                for (int channel = 0; channel < 3; channel++)
                    out[(size_t)i * 4 + channel] = (colors[i] >> channel) & 1 ? 255 : 0;
                out[(size_t)i * 4 + 3] = 255;
            }
            return out;
        }();
        return art;
    }

    class PointsGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Points points{&scene};

        // one world unit is one pixel
        void SetUp() override{
            GpuEnvironment::setView(POINTS_VIEW, POINTS_VIEW, POINTS_VIEW, POINTS_VIEW, Scaling::STRETCH);
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            camera.setType(CameraType::CAMERA_ORTHO);
            camera.setOrtho(0.0f, (float)POINTS_VIEW, 0.0f, (float)POINTS_VIEW, -100.0f, 100.0f);
            camera.setPosition(0.0f, 0.0f, 10.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
            points.setTexture("points-gpu|art", TextureData(POINTS_ART, POINTS_ART, (unsigned int)pointsArt().size(), ColorFormat::RGBA, 4,
                                                            (void*)pointsArt().data()));
            Texture& texture = scene.getComponent<PointsComponent>(points.getEntity()).texture;
            texture.setMinFilter(TextureFilter::NEAREST);
            texture.setMagFilter(TextureFilter::NEAREST);
        }

        void TearDown() override{
            Engine::removeScene(&scene);
            GpuEnvironment::resetView();
        }

        std::vector<uint8_t> image(){
            Scene* current = &scene;
            EXPECT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
            GpuEnvironment::drawFrames(2);
            std::vector<uint8_t> rgba;
            readTexture(GpuEnvironment::target().getRender().getColorTexture(), POINTS_VIEW, POINTS_VIEW, rgba);
            return rgba;
        }

        // the points in their order over black, later ones on top (one depth, less-or-equal)
        std::vector<uint8_t> expected(){
            std::vector<uint8_t> rgba((size_t)POINTS_VIEW * POINTS_VIEW * 4, 0);
            // GL draws an offscreen target upside down (RenderSystem::isRenderingFlipped) and counts a
            // point's coordinate from the window's top, so there the texture is upside down
            const bool flipped = Engine::isOpenGL();
            for (int y = 0; y < POINTS_VIEW; y++){
                for (int x = 0; x < POINTS_VIEW; x++){
                    uint8_t* pixel = &rgba[((size_t)y * POINTS_VIEW + x) * 4];
                    pixel[3] = 255;
                    for (const PointData& point : scene.getComponent<PointsComponent>(points.getEntity()).points){
                        float u = ((float)x + 0.5f - point.position.x) / point.size + 0.5f;
                        float v = ((float)y + 0.5f - ((float)POINTS_VIEW - point.position.y)) / point.size + 0.5f;
                        if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
                            continue;
                        if (flipped)
                            v = 1.0f - v;
                        const float c = std::cos(point.rotation), s = std::sin(point.rotation);
                        const float ru = c * (u - 0.5f) + s * (v - 0.5f) + 0.5f;
                        const float rv = c * (v - 0.5f) - s * (u - 0.5f) + 0.5f;
                        const Rect& rect = point.textureRect;
                        const int tx = std::min(POINTS_ART - 1, (int)((ru * rect.getWidth() + rect.getX()) * POINTS_ART));
                        const int ty = std::min(POINTS_ART - 1, (int)((rv * rect.getHeight() + rect.getY()) * POINTS_ART));
                        const uint8_t* texel = &pointsArt()[((size_t)ty * POINTS_ART + tx) * 4];
                        pixel[0] = point.color.x > 0.5f ? texel[0] : 0;
                        pixel[1] = point.color.y > 0.5f ? texel[1] : 0;
                        pixel[2] = point.color.z > 0.5f ? texel[2] : 0;
                    }
                }
            }
            return rgba;
        }

        void expectPicture(const char* name){
            const std::vector<uint8_t> drawn = image();
            const std::vector<uint8_t> wanted = expected();
            ASSERT_EQ(drawn.size(), wanted.size());
            size_t lit = 0, differing = 0;
            for (size_t i = 0; i < wanted.size(); i += 4){
                lit += (wanted[i] | wanted[i + 1] | wanted[i + 2]) ? 1 : 0;
                for (int channel = 0; channel < 3; channel++){
                    if (std::abs((int)drawn[i + channel] - (int)wanted[i + channel]) > 2){
                        differing++;
                        break;
                    }
                }
            }
            EXPECT_GT(lit, 0u);
            EXPECT_EQ(differing, 0u) << "pixels, of " << lit << " lit";
            if (differing > 0){
                writePng(getOutputDirectory() + "/" + name + ".actual.png", drawn, POINTS_VIEW, POINTS_VIEW);
                writePng(getOutputDirectory() + "/" + name + ".expected.png", wanted, POINTS_VIEW, POINTS_VIEW);
            }
        }
    };

}

// Positions off the pixel grid: no pixel centre lies on an edge, where the APIs may differ
TEST_F(PointsGpu, SizesTexturesColoursAndRotations){
    JASPER_REQUIRE_GPU();
    const Vector4 white(1.0f, 1.0f, 1.0f, 1.0f);
    points.addPoint(Vector3(10.2f, 110.3f, 0.0f), white, 1.0f);
    points.addPoint(Vector3(20.2f, 110.3f, 0.0f), white, 4.0f);
    points.addPoint(Vector3(40.3f, 105.8f, 0.0f), white, 20.6f);
    points.addPoint(Vector3(90.7f, 90.2f, 0.0f), white, 50.0f);
    points.addPoint(Vector3(30.3f, 60.2f, 0.0f), Vector4(1.0f, 0.0f, 1.0f, 1.0f), 30.0f);
    // a quarter turn, and a sprite-sheet frame (the right half of the top row)
    points.addPoint(Vector3(30.3f, 22.2f, 0.0f), white, 32.0f, (float)(M_PI / 2.0));
    points.addPoint(Vector3(90.3f, 30.2f, 0.0f), white, 34.0f, 0.0f, Rect(0.5f, 0.0f, 0.5f, 0.5f));
    // over the one before
    points.addPoint(Vector3(100.3f, 20.2f, 0.0f), white, 12.0f);
    expectPicture("points");
    EXPECT_NO_ENGINE_ERRORS();
}

// A point of any size, its centre outside the view: a primitive vanished with its centre, and no
// GPU drew one over its own largest size
TEST_F(PointsGpu, ABigPointWithItsCentreOutsideTheView){
    JASPER_REQUIRE_GPU();
    points.addPoint(Vector3(528.3f, 64.2f, 0.0f), Vector4(1.0f, 1.0f, 1.0f, 1.0f), 1200.0f);
    expectPicture("points-big");
    EXPECT_NO_ENGINE_ERRORS();
}

// A player without the runtime compiler, and what the build and its content bundles ship of a points
// shader, a project's own too: the shader from before the quads alone draws point primitives as it
// did, the new one draws quads, also with the old one beside it. Nothing is reported missing. The old
// shader here swaps red and green, so the picture tells which one drew.
TEST_F(PointsGpu, AnOldExportDrawsPointsAndItsNewBundleQuads){
    JASPER_REQUIRE_GPU();
    // the fixture's own points, before the compiler goes
    points.addPoint(Vector3(-50.0f, -50.0f, 0.0f), Vector4(1.0f, 1.0f, 1.0f, 1.0f), 2.0f);
    image();

    const uint64_t properties = ShaderPool::getPointsProperties(false, false, true, false);
    std::string error;
    ShaderData made, old;
    ASSERT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::POINTS, properties), ShaderPool::getShaderBackend(), nullptr, made, &error)) << error;
    ASSERT_TRUE(ShaderVariantCompiler::compileSources(
        "#version 450\nuniform u_vs_pointsParams {\n    mat4 mvpMatrix;\n    float pointScale;\n} pointsParams;\n"
        "in vec3 a_position;\nin float a_pointsize;\nin vec4 a_color;\nout vec4 v_color;\n"
        "void main(){\n    v_color = a_color.grba;\n    gl_Position = pointsParams.mvpMatrix * vec4(a_position, 1.0);\n"
        "    gl_PointSize = max(a_pointsize * pointsParams.pointScale / gl_Position.w, 1.0);\n}\n",
        "#version 450\nin vec4 v_color;\nout vec4 g_finalColor;\nvoid main(){ g_finalColor = v_color; }\n",
        ShaderPool::getShaderBackend(), old, &error)) << error;
    const auto bytes = [&](ShaderData& data){
        std::vector<unsigned char> out;
        EXPECT_TRUE(ShaderDataSerializer::writeToBytes(out, ShaderPool::getStorageKey(ShaderPool::getShaderKey(ShaderType::POINTS, properties)), data, &error)) << error;
        return std::string(out.begin(), out.end());
    };
    const std::string madeBytes = bytes(made), oldBytes = bytes(old);

    // (the project's shader files name no parameters)
    struct Player {
        Player(){
            RuntimeShaderCompiler::setEnabled(false);
            ShaderManifests::setForkReader([](const std::string&, std::string& content){ content = "#version 450\nvoid main(){}\n"; return true; });
        }
        ~Player(){
            ShaderManifests::setForkReader(nullptr);
            RuntimeShaderCompiler::setEnabled(true);
        }
    } player;
    const LogCapture log;
    for (const std::string& fork : {std::string(), std::string("shaders/points_gpu_dots")}){
        const uint16_t customId = ShaderPool::registerCustomShader(fork);
        const std::string variant = (fork.empty() ? "" : "_shaders_points_gpu_dots") + std::string("_Vc4_") + ShaderPool::getShaderLangStr() + ".sdat";
        const std::pair<std::string, std::string> before{"assets/shaders/points" + variant, oldBytes}, now{"assets/shaders/pointquads" + variant, madeBytes};
        struct Shipped { const char* what; testsupport::ScopedContentPack::Files files; bool quads; };
        for (const Shipped& shipped : {Shipped{"an old export", {before}, false}, Shipped{"an old export and a new bundle", {before, now}, true},
                                       Shipped{"a new export", {now}, true}}){
            SCOPED_TRACE(std::string(shipped.what) + ", " + (fork.empty() ? "the built-in shader" : fork));
            ShaderPool::remove(ShaderType::POINTS, properties, customId);
            testsupport::ScopedContentPack pack(shipped.files);
            {
                Points dots(&scene);
                if (!fork.empty())
                    dots.setCustomShader(fork);
                dots.addPoint(Vector3(64.3f, 64.2f, 0.0f), Vector4(1.0f, 0.0f, 0.0f, 1.0f), 20.0f);
                const std::vector<uint8_t> drawn = image();
                const PointsComponent& component = scene.getComponent<PointsComponent>(dots.getEntity());
                EXPECT_EQ(component.shaderProperties, properties);
                EXPECT_EQ(component.customShaderId, customId);
                EXPECT_EQ(component.slotVSQuadParams != -1, shipped.quads);
                size_t red = 0, green = 0;
                for (size_t i = 0; i < drawn.size(); i += 4){
                    red += drawn[i] > 250 && drawn[i + 1] < 5 ? 1 : 0;
                    green += drawn[i + 1] > 250 && drawn[i] < 5 ? 1 : 0;
                }
                EXPECT_EQ(red, shipped.quads ? 400u : 0u);
                EXPECT_EQ(green, shipped.quads ? 0u : 400u);
                if (fork.empty()){
                    const std::vector<ShaderKey> listed = ShaderPool::getPrecompiledShaderKeys();
                    EXPECT_NE(std::find(listed.begin(), listed.end(), ShaderPool::getShaderKey(ShaderType::POINTS, properties)), listed.end())
                        << "the warm-up of all shaders does not see it";
                }
            }
            GpuEnvironment::drawFrames(3);
        }
        ShaderPool::remove(ShaderType::POINTS, properties, customId);
    }
    EXPECT_TRUE(log.warnings().empty()) << log.warnings()[0].message;
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace PointsGpuTest_cpp
