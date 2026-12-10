// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Runtime decals on the headless device (docs/specs/scene-rendering-controls.md AC18, R35, R49): a
// decal spawned on a wall and one on a Terrain are drawn there and nowhere beside, and 256 decals of
// one material are one more draw of the colour pass. Unlit materials, so a pixel is the decal's
// colour or the receiver's; the decals' .material is found on a template mesh behind the camera,
// as a game's build finds it (Material.load's rule).

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "object/Terrain.h"
#include "render/RenderStats.h"
#include "render/RuntimeDecals.h"
#include "render/SystemRender.h"
#include "subsystem/RenderSystem.h"
#include "texture/Material.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace RuntimeDecalsGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    const char* const kRedDecal = "decals/red.material";

    Material decalsUnlit(float r, float g, float b){
        Material material;
        material.baseColorFactor = Vector4(r, g, b, 1.0f);
        material.metallicFactor = 0.0f;
        material.roughnessFactor = 1.0f;
        material.lighting = MaterialLighting::NONE;
        return material;
    }

    class RuntimeDecalsGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        // the .material the decals name, on a mesh behind the camera
        Primitive holder{&scene};

        void SetUp() override{
            GpuEnvironment::resetView();
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 0.0f);
            camera.setTarget(0.0f, 0.0f, -1.0f);
            camera.setFarClip(200.0f);
            camera.activate();
            Material red = decalsUnlit(1.0f, 0.0f, 0.0f);
            red.name = AssetRef(kRedDecal);
            holder.createBox(0.1f, 0.1f, 0.1f);
            holder.setPosition(0.0f, 0.0f, 20.0f);
            holder.setMaterial(red);
            Engine::setScene(&scene);
        }

        void TearDown() override{
            RuntimeDecals::clear(&scene);
            Engine::removeScene(&scene);
        }

        bool settle(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }, 600);
        }

        std::vector<uint8_t> frame(int& width, int& height){
            EXPECT_TRUE(settle());
            GpuEnvironment::drawFrames(3);
            Framebuffer& target = GpuEnvironment::target();
            width = (int)target.getWidth();
            height = (int)target.getHeight();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), width, height, rgba);
            return rgba;
        }

        bool project(const Vector3& world, int& x, int& y){
            const Vector4 clip = camera.getViewProjectionMatrix() * Vector4(world.x, world.y, world.z, 1.0f);
            if (clip.w <= 0.0f)
                return false;
            x = (int)std::lround((clip.x / clip.w * 0.5f + 0.5f) * (float)GpuEnvironment::target().getWidth());
            y = (int)std::lround((1.0f - (clip.y / clip.w * 0.5f + 0.5f)) * (float)GpuEnvironment::target().getHeight());
            return true;
        }

        static bool isRed(const std::vector<uint8_t>& rgba, int width, int x, int y){
            const uint8_t* p = &rgba[((size_t)y * width + x) * 4];
            return p[0] > 200 && p[1] < 40 && p[2] < 40;
        }

        bool redAt(const std::vector<uint8_t>& rgba, int width, const Vector3& world){
            int x = 0, y = 0;
            return project(world, x, y) && isRed(rgba, width, x, y);
        }

        uint32_t spawn(const Vector3& point, const Vector3& normal, float size){
            DecalSpawn decal;
            decal.material = kRedDecal;
            decal.point = point;
            decal.normal = normal;
            decal.size = Vector3(size, size, size);
            const uint32_t handle = RuntimeDecals::spawn(&scene, decal);
            RuntimeDecals::finishPending(&scene);
            return handle;
        }
    };

}

// R35: on a wall the decal's square is red, the wall beside it grey
TEST_F(RuntimeDecalsGpu, DrawsOnAWall){
    JASPER_REQUIRE_GPU();
    Primitive wall(&scene);
    wall.createBox(40.0f, 40.0f, 0.2f);
    wall.setPosition(0.0f, 0.0f, -5.1f);
    wall.setMaterial(decalsUnlit(0.5f, 0.5f, 0.5f));
    int width = 0, height = 0;
    std::vector<uint8_t> rgba = frame(width, height);
    EXPECT_FALSE(redAt(rgba, width, Vector3(0.0f, 0.0f, -5.0f))) << "red before any decal";

    ASSERT_NE(spawn(Vector3(0.0f, 0.0f, -5.0f), Vector3(0.0f, 0.0f, 1.0f), 1.0f), 0u);
    rgba = frame(width, height);
    EXPECT_TRUE(redAt(rgba, width, Vector3(0.0f, 0.0f, -5.0f))) << "no decal on the wall";
    EXPECT_TRUE(redAt(rgba, width, Vector3(0.4f, 0.4f, -5.0f))) << "the decal's corner";
    EXPECT_FALSE(redAt(rgba, width, Vector3(0.8f, 0.0f, -5.0f))) << "the decal spilled past its box";
    EXPECT_NO_ENGINE_ERRORS();
}

// R34: on a Terrain seen from above the decal's square is red, the ground beside it not
TEST_F(RuntimeDecalsGpu, DrawsOnTerrain){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 8.0f, 0.01f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    std::vector<uint8_t> heights((size_t)65 * 65, 0);
    Terrain terrain(&scene);
    terrain.setSize(64.0f);
    terrain.setMaxHeight(1.0f);
    terrain.setColor(0.4f, 0.5f, 0.3f);
    TerrainComponent& component = scene.getComponent<TerrainComponent>(terrain.getEntity());
    component.heightMap.setData("runtime-decals-gpu-height", TextureData(65, 65, (unsigned int)heights.size(), ColorFormat::RED, 1, heights.data()));
    component.heightMap.setReleaseDataAfterLoad(false);
    component.needUpdateTexture = true;
    component.needUpdateTerrain = true;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba = frame(width, height);
    ASSERT_TRUE(component.heightMapLoaded) << "the terrain never loaded";

    ASSERT_NE(spawn(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 2.0f), 0u);
    rgba = frame(width, height);
    EXPECT_TRUE(redAt(rgba, width, Vector3(0.0f, 0.0f, 0.0f))) << "no decal on the terrain";
    EXPECT_TRUE(redAt(rgba, width, Vector3(0.7f, 0.0f, 0.7f))) << "the decal's corner";
    EXPECT_FALSE(redAt(rgba, width, Vector3(2.0f, 0.0f, 0.0f))) << "the decal spilled past its box";
    EXPECT_NO_ENGINE_ERRORS();
}

// R35, R49: 256 decals of one material are one draw more in the colour pass than none
TEST_F(RuntimeDecalsGpu, ManyDecalsOfOneMaterialAreOneDraw){
    JASPER_REQUIRE_GPU();
    Primitive wall(&scene);
    wall.createBox(40.0f, 40.0f, 0.2f);
    wall.setPosition(0.0f, 0.0f, -10.1f);
    wall.setMaterial(decalsUnlit(0.5f, 0.5f, 0.5f));
    int width = 0, height = 0;
    frame(width, height);
    const uint32_t without = SystemRender::getRenderStats(SystemRender::FRAME_STATS_FRAME).mainDraws;

    ASSERT_GE(RuntimeDecals::maxDecals(), 256u);
    for (int i = 0; i < 256; i++){
        const float x = -4.8f + 0.6f * (float)(i % 16);
        const float y = -4.8f + 0.6f * (float)(i / 16);
        ASSERT_NE(spawn(Vector3(x, y, -10.0f), Vector3(0.0f, 0.0f, 1.0f), 0.4f), 0u) << i;
    }
    EXPECT_EQ(RuntimeDecals::count(&scene), 256u);
    const std::vector<uint8_t> rgba = frame(width, height);
    const uint32_t with = SystemRender::getRenderStats(SystemRender::FRAME_STATS_FRAME).mainDraws;
    std::printf("[measured] colour-pass draws: %u without decals, %u with 256 of one material\n", without, with);
    EXPECT_EQ(with, without + 1u) << "the decals of a material are one mesh, one draw";
    // (two decal centres inside the view: the grid's corners at 10 m lie past its edges)
    EXPECT_TRUE(redAt(rgba, width, Vector3(-1.8f, -1.8f, -10.0f)));
    EXPECT_TRUE(redAt(rgba, width, Vector3(1.2f, 1.2f, -10.0f)));
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace RuntimeDecalsGpuTest_cpp
