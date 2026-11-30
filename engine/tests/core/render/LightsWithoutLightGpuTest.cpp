// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// #362: a scene whose Light State is On but that has no Light component. A lit mode of a library
// shader draws the shader's unlit colour there, as docs/shaders/library.md promises for a scene
// without lights, instead of the ambient light alone (near black at a low Global Illumination);
// the built-in Lit keeps drawing its ambient.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <vector>

namespace LightsWithoutLightGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class LightsWithoutLightGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            scene.setLightState(LightState::ON);
            scene.setGlobalIllumination(0.05f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 4.0f, 0.01f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
        }

        void TearDown() override{
            Engine::removeScene(&scene);
        }

        // the centre pixel after the scene settled (rgba, 0..255)
        std::vector<int> centre(){
            Scene* current = &scene;
            EXPECT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
            Framebuffer& target = GpuEnvironment::target();
            std::vector<uint8_t> rgba;
            EXPECT_TRUE(readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba));
            const size_t p = ((size_t)(target.getHeight() / 2) * target.getWidth() + target.getWidth() / 2) * 4;
            if (rgba.size() < p + 4)
                return {0, 0, 0, 0};
            return {rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]};
        }
    };

}

TEST_F(LightsWithoutLightGpu, LibraryShaderDrawsItsUnlitColour){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    plane.createPlane(6.0f, 6.0f);
    scene.getComponent<MeshComponent>(plane.getEntity()).submeshes[0].material.shader = "library:simple_lit";

    std::vector<int> pixel = centre();
    EXPECT_GT(pixel[0], 200) << "white base colour, unlit";
    EXPECT_GT(pixel[1], 200);
    EXPECT_GT(pixel[2], 200);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(LightsWithoutLightGpu, BuiltInLitKeepsItsAmbient){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    plane.createPlane(6.0f, 6.0f);

    // the built-in Lit lit by the scene's Global Illumination alone: dark
    std::vector<int> pixel = centre();
    EXPECT_LT(pixel[0], 120);
    EXPECT_LT(pixel[1], 120);
    EXPECT_LT(pixel[2], 120);
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace LightsWithoutLightGpuTest_cpp
