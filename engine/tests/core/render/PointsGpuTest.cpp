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
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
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

}  // namespace PointsGpuTest_cpp
