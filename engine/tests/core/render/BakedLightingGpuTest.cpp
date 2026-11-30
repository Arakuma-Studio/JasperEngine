// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S104's baked receivers on the headless device (docs/specs/S104-baked-dynamic-lighting.md AC12,
// AC16, AC19): Mixed lights shadowed by a shadow mask the test bakes by hand (BakedLightingData.h's
// conventions: what the baker writes), with and without shadow-casting lights, eight at once, two
// receivers of one mesh, a receiver at LOD 1, the bounce light, and a scene without a bake drawing
// what it drew. Goldens in engine/tests/core/golden/ (JASPER_TEST_UPDATE_GOLDEN=1 rewrites them
// on glcore; Vulkan matches the same images).

#include "Engine.h"
#include "Scene.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "lighting/BakedLightingRuntime.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Mesh.h"
#include "object/Primitive.h"
#include "pool/ShaderPool.h"
#include "render/LightingTiers.h"
#include "render/SystemRender.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace BakedLightingGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // a square floor of `side` metres at y 0 centred on (cx, cz), facing up, of n x n quads, both UV
    // sets spanning it (u along x, v along z)
    void bakedFloor(Mesh& floor, Scene& scene, float side, float cx, float cz, int n = 1){
        MeshComponent& mesh = floor.getComponent<MeshComponent>();
        mesh.submeshes[0].primitiveType = PrimitiveType::TRIANGLES;
        mesh.numSubmeshes = 1;
        mesh.buffer.clear();
        mesh.buffer.addAttribute(AttributeType::POSITION, 3);
        mesh.buffer.addAttribute(AttributeType::TEXCOORD1, 2);
        mesh.buffer.addAttribute(AttributeType::TEXCOORD2, 2);
        mesh.buffer.addAttribute(AttributeType::NORMAL, 3);
        for (int j = 0; j <= n; j++){
            for (int i = 0; i <= n; i++){
                const float u = (float)i / (float)n;
                const float v = (float)j / (float)n;
                mesh.buffer.addVector3(AttributeType::POSITION, Vector3(cx + (u - 0.5f) * side, 0.0f, cz + (v - 0.5f) * side));
                mesh.buffer.addVector2(AttributeType::TEXCOORD1, Vector2(u, v));
                mesh.buffer.addVector2(AttributeType::TEXCOORD2, Vector2(u, v));
                mesh.buffer.addVector3(AttributeType::NORMAL, Vector3(0.0f, 1.0f, 0.0f));
            }
        }
        std::vector<uint16_t> indices;
        for (int j = 0; j < n; j++){
            for (int i = 0; i < n; i++){
                const uint16_t a = (uint16_t)(j * (n + 1) + i);
                const uint16_t b = (uint16_t)(a + 1);
                const uint16_t c = (uint16_t)(a + n + 1);
                const uint16_t d = (uint16_t)(c + 1);
                // front faces up
                indices.insert(indices.end(), {a, c, d, a, d, b});
            }
        }
        mesh.indices.clear();
        mesh.indices.setValues(0, mesh.indices.getAttribute(AttributeType::INDEX), indices.size(), (char*)indices.data(), sizeof(uint16_t));
        scene.getSystem<MeshSystem>()->calculateMeshAABB(mesh);
        floor.setColor(0.8f, 0.8f, 0.8f);
        // a rough dielectric: the bounce light is diffuse alone (a metal has no diffuse albedo)
        Material material = floor.getMaterial();
        material.metallicFactor = 0.0f;
        material.roughnessFactor = 0.9f;
        floor.setMaterial(material);
    }

    // a bake made by hand: one page, its mask and bounce layers written texel by texel
    struct HandBake {
        std::shared_ptr<BakedLightingData> data = std::make_shared<BakedLightingData>();

        HandBake(int pageSize, int maskLayers, int bounceLayers){
            data->pageSize = pageSize;
            data->pageCount = 1;
            data->maskLayersPerPage = maskLayers;
            data->bounceLayersPerPage = bounceLayers;
            data->layers.assign((size_t)data->layerCount() * pageSize * pageSize * 4, 0);
        }

        void light(Light& light, int channel, int bounceChannel = -1, float bounceScale = 0.0f){
            BakedLight baked;
            baked.entity = light.getEntity();
            baked.position = light.getPosition();
            baked.range = light.getComponent<LightComponent>().range;
            baked.maskChannel = channel;
            baked.bounceChannel = bounceChannel;
            baked.bounceScale = bounceScale;
            data->lights.push_back(baked);
            light.getComponent<LightComponent>().bakeMode = LightBakeMode::MIXED;
        }

        // a receiver at (x, y) of the page, its world transform the identity (the floors' vertices are
        // placed in world space), listing every light at full mean coverage
        int receiver(Mesh& mesh, int x, int y, int size){
            BakedReceiver receiver;
            receiver.entity = mesh.getEntity();
            receiver.x = x;
            receiver.y = y;
            receiver.size = size;
            const Matrix4 identity;
            for (int c = 0; c < 4; c++)
                for (int r = 0; r < 4; r++)
                    receiver.worldTransform[c * 4 + r] = identity.get(c, r);
            for (uint32_t l = 0; l < (uint32_t)data->lights.size(); l++)
                receiver.lights.push_back({l, 255});
            data->receivers.push_back(receiver);
            return (int)data->receivers.size() - 1;
        }

        // every texel of the receiver's block, padding included (its UV clamped to the square)
        void each(int index, const std::function<void(float u, float v, size_t texel)>& write){
            const BakedReceiver& receiver = data->receivers[(size_t)index];
            const int block = receiver.size + 2 * bakedlighting::RECEIVER_PADDING;
            for (int j = 0; j < block; j++){
                for (int i = 0; i < block; i++){
                    const float u = std::clamp(((float)(i - bakedlighting::RECEIVER_PADDING) + 0.5f) / (float)receiver.size, 0.0f, 1.0f);
                    const float v = std::clamp(((float)(j - bakedlighting::RECEIVER_PADDING) + 0.5f) / (float)receiver.size, 0.0f, 1.0f);
                    write(u, v, (size_t)(receiver.y + j) * data->pageSize + (size_t)(receiver.x + i));
                }
            }
        }

        void mask(int index, int channel, const std::function<float(float u, float v)>& coverage){
            const size_t layer = (size_t)data->maskLayer(data->receivers[(size_t)index].page, channel) * data->pageSize * data->pageSize;
            each(index, [&](float u, float v, size_t texel){
                data->layers[(layer + texel) * 4 + (size_t)(channel % 4)] = (uint8_t)std::lround(std::clamp(coverage(u, v), 0.0f, 1.0f) * 255.0f);
            });
        }

        void bounce(int index, int channel, float scale, const std::function<float(float u, float v)>& factor){
            const size_t layer = (size_t)data->bounceLayer(data->receivers[(size_t)index].page, channel) * data->pageSize * data->pageSize;
            each(index, [&](float u, float v, size_t texel){
                data->layers[(layer + texel) * 4 + (size_t)(channel % 4)] = bakedlighting::encodeBounce(factor(u, v), scale);
            });
        }
    };

    // whether the segment from p to q crosses the box
    bool segmentHitsBox(const Vector3& p, const Vector3& q, const Vector3& low, const Vector3& high){
        float t0 = 0.0f;
        float t1 = 1.0f;
        for (int a = 0; a < 3; a++){
            const float d = q[a] - p[a];
            if (std::fabs(d) < 1e-8f){
                if (p[a] < low[a] || p[a] > high[a])
                    return false;
                continue;
            }
            float ta = (low[a] - p[a]) / d;
            float tb = (high[a] - p[a]) / d;
            if (ta > tb)
                std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1)
                return false;
        }
        return true;
    }

    // the room: an 8 m floor, a wall along z at x 0 (2 m high), a light on its -x side
    const Vector3 WALL_LOW(-0.1f, 0.0f, -4.0f);
    const Vector3 WALL_HIGH(0.1f, 2.0f, 4.0f);
    // the wall's height in the test being run (BakedMatchesRealtime lowers it, so the shadow's far
    // edge falls on the floor)
    float roomWallHeight = 2.0f;
    const Vector3 ROOM_LIGHT(-2.0f, 2.5f, 0.0f);
    constexpr int ROOM_PAGE = 64;
    constexpr int ROOM_SIZE = 60;

    // the coverage of the room's light at a floor texel: 1 where it sees the light past the wall
    float roomCoverage(float u, float v){
        const Vector3 point(u * 8.0f - 4.0f, 0.01f, v * 8.0f - 4.0f);
        return segmentHitsBox(point, ROOM_LIGHT, WALL_LOW, Vector3(WALL_HIGH.x, roomWallHeight, WALL_HIGH.z)) ? 0.0f : 1.0f;
    }

    class BakedLightingGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            LightingTiers::setLightMode(LightMode::AUTOMATIC);
            LightingTiers::resetTier();
            roomWallHeight = 2.0f;
            scene.setBackgroundColor(0.1f, 0.1f, 0.14f, 1.0f);
            scene.setGlobalIllumination(0.15f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 7.0f, 7.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
        }

        void TearDown() override{
            Engine::removeScene(&scene);
            LightingTiers::setLightMode(LightMode::AUTOMATIC);
            LightingTiers::resetTier();
        }

        bool render(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            });
        }

        RenderSystem& renderSystem(){
            return *scene.getSystem<RenderSystem>();
        }

        std::vector<uint8_t> shot(){
            Framebuffer& target = GpuEnvironment::target();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
            return rgba;
        }

        // a pixel of the fixed camera's image, at a place read off the test's golden (x right, y down,
        // of 640 x 360)
        static size_t pixelAt(int x, int y){
            const int width = (int)GpuEnvironment::target().getWidth();
            const int height = (int)GpuEnvironment::target().getHeight();
            return (size_t)std::clamp(y * height / 360, 0, height - 1) * width + (size_t)std::clamp(x * width / 640, 0, width - 1);
        }

        static int luma(const std::vector<uint8_t>& rgba, size_t pixel){
            return (rgba[pixel * 4] + rgba[pixel * 4 + 1] + rgba[pixel * 4 + 2]) / 3;
        }

        void roomLight(Light& light, bool shadows){
            light.setType(LightType::POINT);
            light.setPosition(ROOM_LIGHT.x, ROOM_LIGHT.y, ROOM_LIGHT.z);
            light.setRange(10.0f);
            light.setIntensity(14.0f);
            light.setShadows(shadows);
        }

        void roomWall(Primitive& wall){
            wall.createBox(WALL_HIGH.x - WALL_LOW.x, roomWallHeight - WALL_LOW.y, WALL_HIGH.z - WALL_LOW.z);
            wall.setPosition(0.0f, 0.5f * roomWallHeight, 0.0f);
            wall.setColor(0.6f, 0.5f, 0.4f);
        }

        const MeshComponent& meshOf(Mesh& mesh){
            return mesh.getComponent<MeshComponent>();
        }
    };

    // the largest channel difference of each pixel, averaged over those `use` keeps, out of 1
    double bakedMeanDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, const std::vector<bool>& use){
        double sum = 0.0;
        size_t count = 0;
        for (size_t p = 0; p < use.size(); p++){
            if (!use[p])
                continue;
            int largest = 0;
            for (int c = 0; c < 3; c++)
                largest = std::max(largest, std::abs((int)a[p * 4 + c] - (int)b[p * 4 + c]));
            sum += largest;
            count++;
        }
        return count ? sum / (double)count / 255.0 : 1.0;
    }

}

// AC12: a Mixed light behind a wall lights the near half of a baked floor and not the far half
// (it casts no shadow map: the light is the bake's alone), and with Dynamic Shadows on the floor
// takes the minimum of the two, the same
TEST_F(BakedLightingGpu, BakedWallBlocksLight){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
    Primitive wall(&scene);
    roomWall(wall);
    Light light(&scene);
    roomLight(light, false);
    HandBake bake(ROOM_PAGE, 1, 0);
    bake.light(light, 0);
    const int receiver = bake.receiver(floor, 0, 0, ROOM_SIZE);
    bake.mask(receiver, 0, roomCoverage);
    scene.getBakedLightingRuntime().setData(bake.data);

    ASSERT_TRUE(render()) << "the scene never finished loading";
    EXPECT_EQ(ShaderPool::getBakedLighting(meshOf(floor).submeshes[0].shaderProperties), ShaderPool::BakedLighting::MASKS);
    EXPECT_TRUE(renderSystem().getBakedLightingTexture().isCreated());
    EXPECT_GOLDEN("baked_wall_blocks_light");
    const std::vector<uint8_t> image = shot();
    const int lit = luma(image, pixelAt(200, 200));
    const int dark = luma(image, pixelAt(440, 200));
    EXPECT_GT(lit, dark + 60) << "the far half is lit by the light behind the wall";

    // the red control: the same light Realtime lights both halves (no shadow anywhere)
    light.getComponent<LightComponent>().bakeMode = LightBakeMode::REALTIME;
    ASSERT_TRUE(render());
    const std::vector<uint8_t> realtime = shot();
    EXPECT_GT(luma(realtime, pixelAt(440, 200)), dark + 12);

    // Dynamic Shadows on: min(baked, shadow map), the same far half
    light.getComponent<LightComponent>().bakeMode = LightBakeMode::MIXED;
    light.setShadows(true);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> both = shot();
    EXPECT_LE(std::abs(luma(both, pixelAt(440, 200)) - dark), 6);
    EXPECT_LE(std::abs(luma(both, pixelAt(200, 200)) - lit), 6);
    EXPECT_NO_ENGINE_ERRORS();
}

// AC12: the bake of the room against the same light Realtime and shadowed: the mean difference is
// under 2 % outside a 4-texel band around the shadow's edges (the band: where masks eroded and
// dilated by 4 texels draw differently)
TEST_F(BakedLightingGpu, BakedMatchesRealtime){
    JASPER_REQUIRE_GPU();
    roomWallHeight = 1.0f;
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
    Primitive wall(&scene);
    roomWall(wall);
    Light light(&scene);
    roomLight(light, true);
    LightComponent& component = light.getComponent<LightComponent>();
    component.softShadows = false;

    // the realtime shadow
    ASSERT_TRUE(render());
    const std::vector<uint8_t> realtime = shot();

    // the bake's, the light casting no shadow map
    light.setShadows(false);
    auto bakeWith = [&](int grow){
        HandBake bake(ROOM_PAGE, 1, 0);
        bake.light(light, 0);
        const int receiver = bake.receiver(floor, 0, 0, ROOM_SIZE);
        const float texel = 1.0f / (float)ROOM_SIZE;
        bake.mask(receiver, 0, [&](float u, float v){
            float value = roomCoverage(u, v);
            for (int dj = -std::abs(grow); dj <= std::abs(grow); dj++){
                for (int di = -std::abs(grow); di <= std::abs(grow); di++){
                    const float other = roomCoverage(std::clamp(u + di * texel, 0.0f, 1.0f), std::clamp(v + dj * texel, 0.0f, 1.0f));
                    value = grow > 0 ? std::max(value, other) : std::min(value, other);
                }
            }
            return value;
        });
        scene.getBakedLightingRuntime().setData(bake.data);
        EXPECT_TRUE(render());
        return shot();
    };
    const std::vector<uint8_t> dilated = bakeWith(4);
    const std::vector<uint8_t> eroded = bakeWith(-4);
    const std::vector<uint8_t> baked = bakeWith(0);
    EXPECT_GOLDEN("baked_matches_realtime");

    std::vector<bool> outsideBand(realtime.size() / 4);
    size_t band = 0;
    for (size_t p = 0; p < outsideBand.size(); p++){
        bool same = true;
        for (int c = 0; c < 3; c++)
            same = same && std::abs((int)dilated[p * 4 + c] - (int)eroded[p * 4 + c]) <= 2;
        outsideBand[p] = same;
        band += same ? 0 : 1;
    }
    EXPECT_GT(band, 0u) << "no shadow edge in view";
    const double difference = bakedMeanDifference(baked, realtime, outsideBand);
    std::printf("[baked] baked against realtime: mean difference %.4f outside a band of %zu pixels\n", difference, band);
    EXPECT_LT(difference, 0.02);
    EXPECT_NO_ENGINE_ERRORS();
}

// AC12: eight Mixed lights in two mask layers, each its own channel and pattern; Tiled and Per
// Object (the lights' rows and the block's vectors) draw them alike
TEST_F(BakedLightingGpu, BakedEightLights){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
    std::vector<std::unique_ptr<Light>> lights;
    HandBake bake(ROOM_PAGE, 2, 0);
    for (int i = 0; i < 8; i++){
        auto light = std::make_unique<Light>(&scene);
        light->setType(LightType::POINT);
        light->setPosition(-3.5f + (float)i, 1.2f, (i % 2) ? 1.5f : -1.5f);
        light->setRange(3.0f);
        light->setIntensity(4.0f);
        light->setColor(0.3f + 0.7f * (float)((i * 37) % 11) / 10.0f, 0.3f + 0.7f * (float)((i * 53) % 7) / 6.0f,
                        0.3f + 0.7f * (float)((i * 71) % 5) / 4.0f);
        light->setShadows(false);
        bake.light(*light, i);
        lights.push_back(std::move(light));
    }
    const int receiver = bake.receiver(floor, 0, 0, ROOM_SIZE);
    for (int i = 0; i < 8; i++){
        // stripes of i + 2 a side, slanted by the light
        bake.mask(receiver, i, [i](float u, float v){
            return ((int)std::floor((u + v * (float)(i % 3)) * (float)(i + 2)) % 2) ? 1.0f : 0.15f;
        });
    }
    scene.getBakedLightingRuntime().setData(bake.data);

    LightingTiers::setLightMode(LightMode::TILED);
    ASSERT_TRUE(render());
    EXPECT_NE(meshOf(floor).submeshes[0].shaderProperties & ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS), 0u);
    EXPECT_GOLDEN("baked_eight_lights");
    const std::vector<uint8_t> tiled = shot();

    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    ASSERT_TRUE(render());
    const std::vector<bool> all(tiled.size() / 4, true);
    EXPECT_LT(bakedMeanDifference(tiled, shot(), all), 0.01) << "Per Object draws the baked lights otherwise";
    EXPECT_NO_ENGINE_ERRORS();
}

// AC12: two receivers with one geometry, each its own place in the atlas and its own mask
TEST_F(BakedLightingGpu, BakedTwoInstancesOfOneMesh){
    JASPER_REQUIRE_GPU();
    Mesh left(&scene);
    Mesh right(&scene);
    bakedFloor(left, scene, 3.5f, -2.0f, 0.0f);
    bakedFloor(right, scene, 3.5f, 2.0f, 0.0f);
    Light light(&scene);
    light.setType(LightType::POINT);
    light.setPosition(0.0f, 2.0f, 0.0f);
    light.setRange(8.0f);
    light.setIntensity(10.0f);
    light.setShadows(false);
    HandBake bake(ROOM_PAGE, 1, 0);
    bake.light(light, 0);
    const int a = bake.receiver(left, 0, 0, 28);
    const int b = bake.receiver(right, 32, 32, 28);
    bake.mask(a, 0, [](float u, float v){ return (u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f) < 0.09f ? 0.0f : 1.0f; });
    bake.mask(b, 0, [](float u, float v){ return ((int)(u * 4.0f) + (int)(v * 4.0f)) % 2 ? 1.0f : 0.0f; });
    scene.getBakedLightingRuntime().setData(bake.data);

    ASSERT_TRUE(render());
    EXPECT_GOLDEN("baked_two_instances_of_one_mesh");
    const std::vector<uint8_t> image = shot();
    EXPECT_LT(luma(image, pixelAt(225, 183)) + 20, luma(image, pixelAt(215, 234)))
        << "the left receiver's disc of shadow";
    EXPECT_NO_ENGINE_ERRORS();
}

// AC12, R36: a receiver drawn at LOD 1 reads the masks as at LOD 0 (the levels share its vertices)
TEST_F(BakedLightingGpu, BakedLod1){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f, 24);
    Primitive wall(&scene);
    roomWall(wall);
    Light light(&scene);
    roomLight(light, false);
    HandBake bake(ROOM_PAGE, 1, 0);
    bake.light(light, 0);
    const int receiver = bake.receiver(floor, 0, 0, ROOM_SIZE);
    bake.mask(receiver, 0, roomCoverage);
    scene.getBakedLightingRuntime().setData(bake.data);

    const MeshComponent& mesh = meshOf(floor);
    ASSERT_TRUE(render());
    for (int i = 0; i < 600 && mesh.numLods < 2; i++)
        GpuEnvironment::drawFrames(1);
    ASSERT_GT(mesh.numLods, 1u) << "the floor has no level 1";
    const std::vector<uint8_t> lod0 = shot();
    floor.forceLod(1);
    ASSERT_TRUE(render());
    EXPECT_GOLDEN("baked_lod1");
    const std::vector<bool> all(lod0.size() / 4, true);
    EXPECT_LT(bakedMeanDifference(lod0, shot(), all), 0.01);
    floor.forceLod(-1);
    EXPECT_NO_ENGINE_ERRORS();
}

// AC12, R33: baked shadows show in a scene where no light has shadows on (and nothing could cast)
TEST_F(BakedLightingGpu, BakedWithoutAShadowCastingLight){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
    Light light(&scene);
    roomLight(light, false);
    light.setPosition(0.0f, 2.0f, 0.0f);
    HandBake bake(ROOM_PAGE, 1, 0);
    bake.light(light, 0);
    const int receiver = bake.receiver(floor, 0, 0, ROOM_SIZE);
    // a ring of shadow with a soft inner edge
    bake.mask(receiver, 0, [](float u, float v){
        const float r = std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f));
        return (r > 0.2f && r < 0.3f) ? 0.0f : std::clamp((r - 0.08f) * 10.0f, 0.0f, 1.0f);
    });
    scene.getBakedLightingRuntime().setData(bake.data);

    ASSERT_TRUE(render());
    EXPECT_EQ(meshOf(floor).submeshes[0].shaderProperties & shaderPropertyBit(4), 0u) << "a variant with shadows";
    EXPECT_GOLDEN("baked_without_a_shadow_casting_light");
    const std::vector<uint8_t> image = shot();
    EXPECT_LT(luma(image, pixelAt(320, 257)) + 20, luma(image, pixelAt(320, 310)));
    EXPECT_NO_ENGINE_ERRORS();
}

// R33: that variant binds no shadow atlas
TEST_F(BakedLightingGpu, NoShadowAtlasBoundWithoutShadowCasters){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
    Light light(&scene);
    roomLight(light, false);
    HandBake bake(ROOM_PAGE, 1, 0);
    bake.light(light, 0);
    bake.mask(bake.receiver(floor, 0, 0, ROOM_SIZE), 0, roomCoverage);
    scene.getBakedLightingRuntime().setData(bake.data);

    ASSERT_TRUE(render());
    const Submesh& submesh = meshOf(floor).submeshes[0];
    ASSERT_NE(submesh.shaderProperties & ShaderPool::getBakedLightingMask(), 0u);
    ASSERT_TRUE(submesh.shader);
    ShaderData& data = submesh.shader->shaderData;
    EXPECT_EQ(data.getTextureIndex(TextureShaderType::SHADOWATLAS).first, -1);
    EXPECT_EQ(data.getTextureIndex(TextureShaderType::SHADOWPOINTATLAS).first, -1);
    EXPECT_NE(data.getTextureIndexByName("u_bakedLighting").first, -1);
    EXPECT_NO_ENGINE_ERRORS();
}

// AC19, R58: a scene without baked data draws the same passes with the same variants and textures,
// a runtime made and left empty changing nothing
TEST_F(BakedLightingGpu, NoBakeSamePassesAndBindings){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
    Primitive wall(&scene);
    roomWall(wall);
    Light light(&scene);
    roomLight(light, true);

    auto frame = [&](){
        EXPECT_TRUE(render());
        GpuEnvironment::drawFrames(2);
        std::vector<std::string> record;
        for (const PassRecord& pass : SystemRender::getPassList(SystemRender::FRAME_STATS_FRAME, false).passes)
            record.push_back(std::string("pass ") + pass.label);
        for (Mesh* mesh : {(Mesh*)&floor, (Mesh*)&wall}){
            const Submesh& submesh = meshOf(*mesh).submeshes[0];
            record.push_back(ShaderPool::getShaderStr(ShaderType::MESH, submesh.shaderProperties, submesh.customShaderId));
            if (submesh.shader){
                for (const ShaderStage& stage : submesh.shader->shaderData.stages){
                    record.push_back("textures " + std::to_string(stage.textures.size()));
                    for (const ShaderUniformBlock& block : stage.uniformblocks)
                        record.push_back(block.name + " " + std::to_string(block.sizeBytes));
                }
            }
        }
        return record;
    };
    const std::vector<std::string> before = frame();
    const std::vector<uint8_t> image = shot();
    EXPECT_EQ(scene.findBakedLightingRuntime(), nullptr);

    // the runtime made, given nothing (an empty bake), then cleared
    scene.getBakedLightingRuntime().setData(std::make_shared<BakedLightingData>());
    EXPECT_FALSE(scene.getBakedLightingRuntime().hasData());
    EXPECT_EQ(frame(), before);
    scene.getBakedLightingRuntime().clear();
    EXPECT_EQ(frame(), before);
    EXPECT_FALSE(renderSystem().getBakedLightingTexture().isCreated());
    for (const std::string& line : before)
        EXPECT_EQ(line.find("Bk"), std::string::npos) << line;
    const std::vector<bool> all(image.size() / 4, true);
    EXPECT_EQ(bakedMeanDifference(image, shot(), all), 0.0);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {
    // the bounce room: the floor lit by its light on the -x half only (the bake's mask) and bounced
    // on all of it, more towards +z
    void bounceRoom(Scene& scene, Mesh& floor, Light& light){
        bakedFloor(floor, scene, 8.0f, 0.0f, 0.0f);
        light.setType(LightType::POINT);
        light.setPosition(0.0f, 2.5f, 0.0f);
        light.setRange(10.0f);
        light.setIntensity(12.0f);
        light.setShadows(false);
        light.getComponent<LightComponent>().bakeBounce = true;
        HandBake bake(ROOM_PAGE, 1, 1);
        // (a bounce factor is irradiance per unit intensity divided by pi: BakedLightingData.h)
        bake.light(light, 0, 0, 0.2f);
        const int receiver = bake.receiver(floor, 0, 0, ROOM_SIZE);
        bake.mask(receiver, 0, [](float u, float){ return u < 0.5f ? 1.0f : 0.0f; });
        bake.bounce(receiver, 0, 0.2f, [](float u, float v){ return 0.2f * v * (0.5f + 0.5f * u); });
        scene.getBakedLightingRuntime().setData(bake.data);
    }
}

// AC16, R49: the bounce light of a baked light on its receiver, where the mask leaves it unlit too
TEST_F(BakedLightingGpu, BakedBounceRoom){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    Light light(&scene);
    bounceRoom(scene, floor, light);
    ASSERT_TRUE(render());
    EXPECT_EQ(ShaderPool::getBakedLighting(meshOf(floor).submeshes[0].shaderProperties), ShaderPool::BakedLighting::MASKS_AND_BOUNCE);
    EXPECT_GOLDEN("baked_bounce_room");
    const std::vector<uint8_t> image = shot();
    const int near = luma(image, pixelAt(400, 95));
    const int far = luma(image, pixelAt(440, 320));
    EXPECT_GT(far, near + 20) << "no bounce where the light is masked out";

    // the red control: Indirect Multiplier 0 takes it away
    light.getComponent<LightComponent>().indirectMultiplier = 0.0f;
    ASSERT_TRUE(render());
    const std::vector<uint8_t> unbounced = shot();
    EXPECT_LE(std::abs(luma(unbounced, pixelAt(440, 320)) - luma(unbounced, pixelAt(400, 95))), 6);
    EXPECT_LT(luma(unbounced, pixelAt(440, 320)) + 20, far);
    EXPECT_NO_ENGINE_ERRORS();
}

// AC16, R49: the same bake follows the light's colour (red, then blue) with no rebake
TEST_F(BakedLightingGpu, BakedBounceFollowsColor){
    JASPER_REQUIRE_GPU();
    Mesh floor(&scene);
    Light light(&scene);
    bounceRoom(scene, floor, light);
    const size_t bounced = pixelAt(440, 320);

    light.setColor(1.0f, 0.1f, 0.1f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> red = shot();
    EXPECT_GT(red[bounced * 4], red[bounced * 4 + 2] + 20);

    light.setColor(0.1f, 0.1f, 1.0f);
    ASSERT_TRUE(render());
    EXPECT_GOLDEN("baked_bounce_follows_color");
    const std::vector<uint8_t> blue = shot();
    EXPECT_GT(blue[bounced * 4 + 2], blue[bounced * 4] + 20);
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace BakedLightingGpuTest_cpp
