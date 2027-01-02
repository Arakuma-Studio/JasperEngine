// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S57's lighting on the headless device (docs/specs/S57-forge-lighting.md AC1-AC5): screen-tile
// light lists, capsule shadows, contact shadows, weighted blended OIT and the Hair shading model,
// against goldens in engine/tests/core/golden/ (JASPER_TEST_UPDATE_GOLDEN=1 rewrites them on
// glcore; Vulkan matches the same images), and the passes each adds only while on.

#include "Engine.h"
#include "Scene.h"
#include "component/RigidbodyComponent.h"
#include "device/Device.h"
#include "object/Camera.h"
#include "object/CapsuleShadowCaster.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/physics/Rigidbody.h"
#include "pool/ShaderPool.h"
#include "render/FramebufferRender.h"
#include "render/LightingTiers.h"
#include "render/OrderIndependentTransparency.h"
#include "render/SystemRender.h"
#include "render/shadow/ShadowTiers.h"
#include "shader/RuntimeShaderCompiler.h"
#include "subsystem/RenderSystem.h"
#include "texture/MaterialPbr.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "render/FrameReadback.h"
#include "texture/TexturePrepare.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace LightingGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class LightingGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            LightingTiers::setLightMode(LightMode::AUTOMATIC);
            LightingTiers::resetTier();
            OrderIndependentTransparency::setSupportOverride(nullptr);
            scene.setBackgroundColor(0.12f, 0.12f, 0.16f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 6.0f, 8.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
        }

        void TearDown() override{
            Engine::removeScene(&scene);
            Device::setSimulation({});
            LightingTiers::setLightMode(LightMode::AUTOMATIC);
            LightingTiers::resetTier();
            OrderIndependentTransparency::setSupportOverride(nullptr);
            FramebufferRender::setMsaaLimitForTesting(0);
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

        std::vector<uint8_t> readLightingTarget(){
            Framebuffer& target = GpuEnvironment::target();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
            return rgba;
        }

        // the frame's pass labels (the S15 pass list)
        std::vector<std::string> passLabels(){
            GpuEnvironment::drawFrames(2);
            const PassList list = SystemRender::getPassList(SystemRender::FRAME_STATS_FRAME, false);
            std::vector<std::string> labels;
            for (const PassRecord& pass : list.passes)
                labels.push_back(pass.label);
            return labels;
        }

        static bool hasPass(const std::vector<std::string>& labels, const char* label){
            return std::find(labels.begin(), labels.end(), std::string(label)) != labels.end();
        }
    };

    // the largest channel difference, the mean of it, and the share of pixels over 24
    struct LightingDifference{
        int maxDiff = 0;
        double meanDiff = 0.0;
        double badFraction = 0.0;
    };

    LightingDifference lightingDifferenceOf(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
        LightingDifference d;
        if (a.size() != b.size() || a.empty()){
            d.maxDiff = 255;
            d.meanDiff = 255.0;
            d.badFraction = 1.0;
            return d;
        }
        size_t bad = 0;
        double sum = 0.0;
        for (size_t i = 0; i + 3 < a.size(); i += 4){
            int largest = 0;
            for (int c = 0; c < 3; c++)
                largest = std::max(largest, std::abs((int)a[i + c] - (int)b[i + c]));
            d.maxDiff = std::max(d.maxDiff, largest);
            sum += largest;
            bad += largest > 24 ? 1 : 0;
        }
        const double pixels = (double)(a.size() / 4);
        d.meanDiff = sum / pixels;
        d.badFraction = (double)bad / pixels;
        return d;
    }

    // a grid of point lights low over a large grey plane, each its own colour
    void sixtyFourLights(Scene& scene, Primitive& plane, std::vector<std::unique_ptr<Light>>& lights, int count = 64){
        plane.createPlane(16.0f, 16.0f);
        plane.setColor(0.8f, 0.8f, 0.8f);
        const int side = (int)std::ceil(std::sqrt((float)count));
        for (int i = 0; i < count; i++){
            auto light = std::make_unique<Light>(&scene);
            light->setType(LightType::POINT);
            const float x = -7.0f + 14.0f * (float)(i % side) / (float)(side - 1);
            const float z = -7.0f + 14.0f * (float)(i / side) / (float)(side - 1);
            light->setPosition(x, 0.6f, z);
            light->setRange(2.2f);
            light->setIntensity(2.5f);
            light->setColor(0.3f + 0.7f * (float)((i * 37) % 11) / 10.0f, 0.3f + 0.7f * (float)((i * 53) % 7) / 6.0f,
                            0.3f + 0.7f * (float)((i * 71) % 5) / 4.0f);
            light->setShadows(false);
            lights.push_back(std::move(light));
        }
    }

}

// The lights that do not fit the platform's shadow memory are named in the log once, also when they come later
TEST_F(LightingGpu, ShadowMemoryIsWarnedAboutOnce){
    JASPER_REQUIRE_GPU();
    struct Memory{
        int platform = static_cast<int>(Device::getQualityPlatform());
        int before = ShadowTiers::getPlatformMemoryMiB(platform);
        explicit Memory(int mib){ ShadowTiers::setPlatformMemoryMiB(platform, mib); }
        ~Memory(){ ShadowTiers::setPlatformMemoryMiB(platform, before); }
    } memory(4);
    Primitive plane(&scene);
    plane.createPlane(8.0f, 8.0f);
    std::vector<std::unique_ptr<Light>> lights;
    const auto addSpot = [&](){
        lights.push_back(std::make_unique<Light>(&scene));
        Light& light = *lights.back();
        light.setType(LightType::SPOT);
        light.setPosition(-2.0f + (float)lights.size(), 3.0f, 0.0f);
        light.setDirection(0.0f, -1.0f, 0.1f);
        light.setRange(8.0f);
        light.setIntensity(4.0f);
        light.setShadows(true);
        light.setShadowMapSize(1024);
    };
    const auto warnings = [](){ return LogCapture::sinceTestStart().count(D_LOG_WARN, "The shadow maps of this scene need"); };
    addSpot();
    ASSERT_TRUE(render());
    EXPECT_EQ(warnings(), 0u) << "one map of 1024 is 4 MiB";
    for (int i = 0; i < 3; i++)
        addSpot();
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(5);
    EXPECT_EQ(warnings(), 1u);
    EXPECT_FALSE(renderSystem().getShadowMemoryReport(memory.platform).fit.fits());
    EXPECT_NO_ENGINE_ERRORS();
}

// AC1: 64 lights on one plane, every one in view drawn by its tile; Per Object (8 a mesh) drops most
// into the plane's SH (the red control: its image is far from Tiled's)
TEST_F(LightingGpu, TiledDrawsSixtyFourLightsOnOnePlane){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    std::vector<std::unique_ptr<Light>> lights;
    sixtyFourLights(scene, plane, lights);

    LightingTiers::setLightMode(LightMode::TILED);
    ASSERT_TRUE(render()) << "the scene never finished loading";
    EXPECT_GOLDEN("lighting_tiled_64_lights");
    const RenderSystem::LightingStats stats = renderSystem().getLightingStats();
    EXPECT_TRUE(stats.tiledLights);
    ASSERT_TRUE(stats.tileStatsValid);
    // the default camera (a vertical field of 0.75 rad) sees 60 of the spheres: the
    // four corner lights of the two rows nearest it lie outside its frustum
    EXPECT_EQ(stats.tiles.lights, 60);
    EXPECT_GT(stats.tiles.maxPerTile, 0);
    EXPECT_EQ(stats.tiles.droppedFromTiles, 0);
    const std::vector<uint8_t> tiled = readLightingTarget();

    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    ASSERT_TRUE(render());
    EXPECT_FALSE(renderSystem().getLightingStats().tiledLights);
    const LightingDifference perObject = lightingDifferenceOf(tiled, readLightingTarget());
    EXPECT_GT(perObject.badFraction, 0.05) << "Per Object drew the 64 lights as Tiled does (mean " << perObject.meanDiff << ")";
    EXPECT_NO_ENGINE_ERRORS();
}

// AC1 and S57 6: a scene within the object cap lights the same in both modes (the tiles add the
// same lights in the same order)
TEST_F(LightingGpu, TiledMatchesPerObjectWithinTheCap){
    JASPER_REQUIRE_GPU();
    Primitive plane(&scene);
    std::vector<std::unique_ptr<Light>> lights;
    sixtyFourLights(scene, plane, lights, 4);
    Primitive cube(&scene);
    cube.createBox(1.0f, 1.0f, 1.0f);
    cube.setPosition(0.0f, 0.5f, 0.0f);
    cube.setColor(0.2f, 0.6f, 0.9f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -1.0f, -0.6f);
    sun.setIntensity(0.6f);
    sun.setShadows(false);

    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> perObject = readLightingTarget();
    LightingTiers::setLightMode(LightMode::TILED);
    ASSERT_TRUE(render());
    ASSERT_TRUE(renderSystem().getLightingStats().tiledLights);
    const LightingDifference difference = lightingDifferenceOf(perObject, readLightingTarget());
    EXPECT_LE(difference.maxDiff, 2) << "mean " << difference.meanDiff;
    EXPECT_NO_ENGINE_ERRORS();
}

// a scene of suns keeps the object lists: no texture, no job (the default scene draws as before)
TEST_F(LightingGpu, SunOnlySceneStaysPerObject){
    JASPER_REQUIRE_GPU();
    Primitive cube(&scene);
    cube.createBox(1.5f, 1.5f, 1.5f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -1.0f, -0.6f);
    LightingTiers::setLightMode(LightMode::TILED);
    ASSERT_TRUE(render());
    EXPECT_FALSE(renderSystem().getLightingStats().tiledLights);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {
    // a ground plane casting into the cache, a sun with shadows, and a "character": a tall box
    // whose Capsule Shadow Caster has a torso and two legs on the GameObject itself
    struct CapsuleScene{
        Primitive ground;
        Primitive body;
        Light sun;

        explicit CapsuleScene(Scene& scene): ground(&scene), body(&scene), sun(&scene){
            ground.createPlane(12.0f, 12.0f);
            ground.setColor(0.85f, 0.85f, 0.85f);
            ground.setStaticShadowCaster(true);
            body.createBox(0.6f, 1.8f, 0.4f);
            body.setPosition(0.0f, 0.9f, 0.0f);
            body.setColor(0.8f, 0.4f, 0.2f);
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-0.5f, -1.0f, -0.3f);
            sun.setIntensity(2.0f);
            sun.setShadows(true);

            scene.addComponent<CapsuleShadowCasterComponent>(body.getEntity(), CapsuleShadowCasterComponent());
            CapsuleShadowCaster caster(&scene, body.getEntity());
            caster.setCastShadows(CapsuleCastShadows::CAPSULES_ONLY);
            const int torso = caster.addCapsule("", 0.3f, 0.6f);
            caster.setCapsuleOffset(torso, Vector3(0.0f, 0.35f, 0.0f));
            for (float side : {-0.15f, 0.15f}){
                const int leg = caster.addCapsule("", 0.12f, 0.7f);
                caster.setCapsuleOffset(leg, Vector3(side, -0.45f, 0.0f));
            }
        }
    };
}

// AC2: the capsules' soft shadow on the ground, the body casting no shadow map
TEST_F(LightingGpu, CapsuleShadowsOfACapsulesOnlyCharacter){
    JASPER_REQUIRE_GPU();
    CapsuleScene setup(scene);
    scene.setCapsuleShadowsEnabled(true);
    scene.setCapsuleShadowSoftness(0.25f);
    ASSERT_TRUE(render());
    const RenderSystem::LightingStats stats = renderSystem().getLightingStats();
    EXPECT_TRUE(stats.capsuleShadows);
    EXPECT_EQ(stats.capsuleCasters, 1);
    EXPECT_EQ(stats.capsules, 3);
    EXPECT_GOLDEN("lighting_capsule_shadows");
    const std::vector<uint8_t> withCapsules = readLightingTarget();

    // Intensity 0 keeps the variant and draws the ground lit, as with the feature off
    scene.setCapsuleShadowIntensity(0.0f);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> faded = readLightingTarget();

    // off: the character has no shadow at all (Capsules Only), the ground is lit there. The
    // torso's soft shadow covers about 0.3% of this frame, its core much darker than the ground
    scene.setCapsuleShadowsEnabled(false);
    ASSERT_TRUE(render());
    EXPECT_FALSE(renderSystem().getLightingStats().capsuleShadows);
    const std::vector<uint8_t> off = readLightingTarget();
    const LightingDifference shadow = lightingDifferenceOf(withCapsules, off);
    EXPECT_GT(shadow.badFraction, 0.001);
    EXPECT_GT(shadow.maxDiff, 60);
    EXPECT_LE(lightingDifferenceOf(faded, off).maxDiff, 2) << "Intensity 0 still darkened the ground";
    EXPECT_NO_ENGINE_ERRORS();
}

// Physics writes every body back after each step: one that did not move is not a moved caster
TEST_F(LightingGpu, BodiesAtRestKeepTheShadowCache){
    JASPER_REQUIRE_GPU();
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.3f, -1.0f, -0.4f);
    sun.setShadows(true);
    Primitive ground(&scene), box(&scene);
    ground.createBox(12.0f, 1.0f, 12.0f);
    box.createBox(1.0f, 1.0f, 1.0f);
    box.setPosition(0.0f, 1.0f, 0.0f);
    for (Primitive* body : {&ground, &box}){
        RigidbodyComponent component;
        component.type = body == &ground ? BodyType::STATIC : BodyType::KINEMATIC;
        scene.addComponent<RigidbodyComponent>(body->getEntity(), component);
    }
    Rigidbody(&scene, ground.getEntity()).createBoxCollider(12.0f, 1.0f, 12.0f);
    Rigidbody(&scene, box.getEntity()).createBoxCollider(1.0f, 1.0f, 1.0f);
    Engine::setFixedDeltatime(1.0 / 60.0);   // a fixed step in every frame
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(3);

    uint32_t passes = 0;
    for (int frame = 0; frame < 10; frame++){
        GpuEnvironment::drawFrames(1);
        passes += renderSystem().getShadowStats().passes;
    }
    EXPECT_EQ(passes, 0u) << "bodies at rest redrew the shadow maps";

    box.setPosition(1.0f, 1.0f, 0.0f);
    GpuEnvironment::drawFrames(1);
    EXPECT_GT(renderSystem().getShadowStats().passes, 0u) << "a moved body kept its old shadow";
    Engine::setFixedDeltatime(0.0);
    EXPECT_NO_ENGINE_ERRORS();
}

// The normal matrices are kept only while the scene has lights: a light a script adds later
// finds those of the objects that stood still too
TEST_F(LightingGpu, AFirstLightLightsWhatStoodStill){
    JASPER_REQUIRE_GPU();
    Primitive box(&scene);
    box.createBox(1.0f, 1.0f, 1.0f);
    box.setRotation(Quaternion(40.0f, Vector3(0, 1, 0)));
    ASSERT_TRUE(render());
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    ASSERT_TRUE(render());
    const Transform& transform = scene.getComponent<Transform>(box.getEntity());
    const Matrix4 expected = transform.modelMatrix.inverse().transpose();
    for (int column = 0; column < 3; column++)
        for (int row = 0; row < 3; row++)
            EXPECT_NEAR(transform.normalMatrix[column][row], expected[column][row], 1e-5f) << column << ", " << row;
    EXPECT_NO_ENGINE_ERRORS();
}

// AC2: the static shadow cache stays valid while a Capsules Only character walks (no shadow
// pass); the same character casting its shadow map redraws every frame it moves
TEST_F(LightingGpu, CapsulesOnlyCharacterKeepsTheShadowCache){
    JASPER_REQUIRE_GPU();
    CapsuleScene setup(scene);
    scene.setCapsuleShadowsEnabled(true);
    ASSERT_TRUE(render());

    uint32_t passes = 0;
    for (int frame = 0; frame < 6; frame++){
        setup.body.setPosition(0.1f * (float)frame, 0.9f, 0.0f);
        GpuEnvironment::drawFrames(1);
        passes += renderSystem().getShadowStats().passes;
    }
    EXPECT_EQ(passes, 0u) << "a Capsules Only character's moves redrew the shadow maps";

    CapsuleShadowCaster(&scene, setup.body.getEntity()).setCastShadows(CapsuleCastShadows::ON);
    GpuEnvironment::drawFrames(2);
    passes = 0;
    for (int frame = 0; frame < 6; frame++){
        setup.body.setPosition(0.6f - 0.1f * (float)frame, 0.9f, 0.0f);
        GpuEnvironment::drawFrames(1);
        passes += renderSystem().getShadowStats().passes;
    }
    EXPECT_GT(passes, 0u) << "a shadow-casting character moved without a shadow pass";
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {
    // a box and a thin post on a plane, a low sun with shadows and contact shadows
    struct ContactScene{
        Primitive ground;
        Primitive box;
        Primitive post;
        Light sun;

        explicit ContactScene(Scene& scene): ground(&scene), box(&scene), post(&scene), sun(&scene){
            ground.createPlane(10.0f, 10.0f);
            ground.setColor(0.85f, 0.85f, 0.85f);
            box.createBox(1.0f, 0.4f, 1.0f);
            box.setPosition(-0.8f, 0.2f, 0.5f);
            box.setColor(0.3f, 0.5f, 0.8f);
            post.createBox(0.08f, 1.2f, 0.08f);
            post.setPosition(1.0f, 0.6f, 0.0f);
            post.setColor(0.8f, 0.7f, 0.3f);
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-0.8f, -0.45f, -0.4f);
            sun.setIntensity(2.0f);
            sun.setShadows(true);
            LightComponent& light = scene.getComponent<LightComponent>(sun.getEntity());
            light.contactShadows = true;
            light.contactShadowLength = 0.4f;
            light.contactShadowThickness = 0.1f;
            light.contactShadowSampleCount = 16;
        }
    };
}

// AC3: full resolution on High, half on Medium, with their pass in the frame
TEST_F(LightingGpu, ContactShadowsHighAndMedium){
    JASPER_REQUIRE_GPU();
    ContactScene setup(scene);
    LightingTiers::setTier(LightingTier::HIGH);
    ASSERT_TRUE(render());
    RenderSystem::LightingStats stats = renderSystem().getLightingStats();
    ASSERT_TRUE(stats.contactShadows);
    EXPECT_EQ(stats.contactWidth, (int)GpuEnvironment::target().getWidth());
    EXPECT_TRUE(hasPass(passLabels(), "contact shadows"));
    EXPECT_GOLDEN("lighting_contact_shadows_high");

    LightingTiers::setTier(LightingTier::MEDIUM);
    ASSERT_TRUE(render());
    stats = renderSystem().getLightingStats();
    ASSERT_TRUE(stats.contactShadows);
    EXPECT_EQ(stats.contactWidth, ((int)GpuEnvironment::target().getWidth() + 1) / 2);
    EXPECT_GOLDEN("lighting_contact_shadows_medium");

    // the mask darkens what the shadow map misses: the light without them draws another frame
    LightingTiers::setTier(LightingTier::HIGH);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> withContact = readLightingTarget();
    scene.getComponent<LightComponent>(setup.sun.getEntity()).contactShadows = false;
    ASSERT_TRUE(render());
    EXPECT_FALSE(renderSystem().getLightingStats().contactShadows);
    EXPECT_GT(lightingDifferenceOf(withContact, readLightingTarget()).maxDiff, 8) << "contact shadows changed nothing";
    EXPECT_NO_ENGINE_ERRORS();
}

// AC3: zero passes when off: the Low tier, or no light asking, draws no contact pass (and a
// scene without an Order Independent camera no OIT pass)
TEST_F(LightingGpu, OffFeaturesAddNoPass){
    JASPER_REQUIRE_GPU();
    ContactScene setup(scene);
    LightingTiers::setTier(LightingTier::LOW);
    ASSERT_TRUE(render());
    std::vector<std::string> labels = passLabels();
    EXPECT_FALSE(renderSystem().getLightingStats().contactShadows);
    EXPECT_FALSE(hasPass(labels, "contact shadows"));
    EXPECT_FALSE(hasPass(labels, "oit accumulation"));

    LightingTiers::setTier(LightingTier::HIGH);
    scene.getComponent<LightComponent>(setup.sun.getEntity()).contactShadows = false;
    ASSERT_TRUE(render());
    labels = passLabels();
    EXPECT_FALSE(hasPass(labels, "contact shadows"));
    EXPECT_FALSE(hasPass(labels, "oit accumulation"));
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {
    // three half-transparent coloured walls crossing in front of the camera, created in the
    // order given
    void threePlanes(Scene& scene, std::vector<std::unique_ptr<Primitive>>& planes, bool reversed){
        struct Wall{ float r, g, b, x, z, turn; };
        const Wall walls[3] = {
            {0.9f, 0.15f, 0.1f, -0.6f, 0.4f, 20.0f},
            {0.1f, 0.85f, 0.2f, 0.0f, 0.0f, -15.0f},
            {0.15f, 0.3f, 0.95f, 0.6f, -0.4f, 35.0f},
        };
        for (int k = 0; k < 3; k++){
            const Wall& wall = walls[reversed ? 2 - k : k];
            auto plane = std::make_unique<Primitive>(&scene);
            plane->createWall(2.4f, 2.0f);
            plane->setPosition(wall.x, 1.0f, wall.z);
            plane->setRotation(0.0f, wall.turn, 0.0f);
            Material material = plane->getMaterial();
            material.baseColorFactor = Vector4(wall.r, wall.g, wall.b, 0.55f);
            material.blendMode = MaterialBlendMode::ALPHA;
            material.cullMode = MaterialCullMode::OFF;
            material.lighting = MaterialLighting::NONE;
            plane->setMaterial(material);
            plane->setTransparent(true);
            planes.push_back(std::move(plane));
        }
    }
}

// AC4: the three planes give the same image in either order, through Order Independent
TEST_F(LightingGpu, OrderIndependentThreePlanesInBothOrders){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 1.5f, 5.0f);
    camera.setTarget(0.0f, 1.0f, 0.0f);
    scene.getComponent<CameraComponent>(camera.getEntity()).transparencyMode = TransparencyMode::ORDER_INDEPENDENT;
    Primitive ground(&scene);
    ground.createPlane(10.0f, 10.0f);
    ground.setColor(0.7f, 0.7f, 0.7f);
    ground.setReceiveLights(false);

    std::vector<std::unique_ptr<Primitive>> planes;
    threePlanes(scene, planes, false);
    ASSERT_TRUE(render());
    const RenderSystem::LightingStats stats = renderSystem().getLightingStats();
    EXPECT_TRUE(stats.oit);
    EXPECT_FALSE(stats.oitFallback);
    EXPECT_TRUE(hasPass(passLabels(), "oit accumulation"));
    EXPECT_GOLDEN("lighting_oit_three_planes");
    const std::vector<uint8_t> forward = readLightingTarget();

    planes.clear();
    threePlanes(scene, planes, true);
    ASSERT_TRUE(render());
    const LightingDifference difference = lightingDifferenceOf(forward, readLightingTarget());
    EXPECT_LE(difference.maxDiff, 2) << "the order of the planes changed the image (mean " << difference.meanDiff << ")";
    EXPECT_NO_ENGINE_ERRORS();
}

// The Recorder's linear capture (S27): a transparent surface brighter than white stays so through
// the accumulation and its resolve
TEST_F(LightingGpu, OrderIndependentKeepsHighlightsInTheFloatCapture){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 1.0f, 5.0f);
    camera.setTarget(0.0f, 1.0f, 0.0f);
    scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    scene.getComponent<CameraComponent>(camera.getEntity()).transparencyMode = TransparencyMode::ORDER_INDEPENDENT;
    Primitive wall(&scene);
    wall.createWall(4.0f, 4.0f);
    wall.setPosition(0.0f, 1.0f, 0.0f);
    Material material = wall.getMaterial();
    material.baseColorFactor = Vector4(8.0f, 8.0f, 8.0f, 0.5f);
    material.blendMode = MaterialBlendMode::ALPHA;
    material.lighting = MaterialLighting::NONE;
    wall.setMaterial(material);
    wall.setTransparent(true);
    RenderSystem::setFloatSceneCapture(true);
    struct Off{ ~Off(){ RenderSystem::setFloatSceneCapture(false); } } off;
    ASSERT_TRUE(render());
    EXPECT_TRUE(hasPass(passLabels(), "oit accumulation"));
    TextureRender* captured = renderSystem().getFloatScene();
    ASSERT_NE(captured, nullptr);
    const int width = captured->getWidth(), height = captured->getHeight();
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(FrameReadback::readTexture(*captured, width, height, 8, bytes));
    uint16_t red = 0;
    std::memcpy(&red, &bytes[((size_t)(height / 2) * width + width / 2) * 8], sizeof(red));
    // (blended as the engine blends: half of the encoded colour over black)
    const float encoded = 0.5f * std::pow(8.0f, 1.0f / 2.2f);
    EXPECT_NEAR(halfToFloat(red), encoded, 0.01f * encoded);
    EXPECT_NO_ENGINE_ERRORS();
}

// S32 x S57: while the Order Independent programs (the resolve and the walls' OIT variant) are
// still building, the camera draws Sorted and the scene's load waits for them; once they are
// built Order Independent turns on. The builder holds them "building" for as long as the test
// says (the ShaderPool hook AsyncCreateTest uses), the other variants compile as usual.
TEST_F(LightingGpu, OrderIndependentWaitsForItsPrograms){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 1.5f, 5.0f);
    camera.setTarget(0.0f, 1.0f, 0.0f);
    std::vector<std::unique_ptr<Primitive>> planes;
    threePlanes(scene, planes, false);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> sorted = readLightingTarget();

    std::atomic<bool> held{true};
    std::atomic<int> heldAsks{0};
    const uint64_t oitBit = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::OIT);
    ShaderPool::setShaderBuilder([&held, &heldAsks, oitBit](ShaderKey key){
        const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
        const uint64_t properties = ShaderPool::getPropertiesFromKey(key);
        const bool oitProgram = (type == ShaderType::LIGHTING_PASS && (properties & 1u)) ||
                                (type == ShaderType::MESH && (properties & oitBit));
        if (oitProgram && held.load()){
            heldAsks.fetch_add(1);
            return ShaderBuildResult({}, ResourceLoadState::Loading);
        }
        return RuntimeShaderCompiler::request(key);
    });
    struct BuilderReset{ ~BuilderReset(){ ShaderPool::setShaderBuilder(nullptr); } } reset;

    scene.getComponent<CameraComponent>(camera.getEntity()).transparencyMode = TransparencyMode::ORDER_INDEPENDENT;
    ASSERT_TRUE(GpuEnvironment::runFrames([&heldAsks](){ return heldAsks.load() > 0; }))
        << "the Order Independent programs were never asked for";
    EXPECT_TRUE(renderSystem().getLightingStats().oit);
    EXPECT_FALSE(renderSystem().isAllLoaded()) << "the scene counted as loaded with its OIT programs building";
    EXPECT_FALSE(hasPass(passLabels(), "oit accumulation"));
    const LightingDifference whileBuilding = lightingDifferenceOf(sorted, readLightingTarget());
    EXPECT_LE(whileBuilding.maxDiff, 2) << "while its programs build the camera does not draw as Sorted does (mean "
                                        << whileBuilding.meanDiff << ")";

    held.store(false);
    ASSERT_TRUE(render()) << "the scene never finished loading once the OIT programs could build";
    EXPECT_TRUE(hasPass(passLabels(), "oit accumulation")) << "Order Independent never turned on once its programs were built";
    EXPECT_GT(lightingDifferenceOf(sorted, readLightingTarget()).maxDiff, 2) << "built, the camera still draws as Sorted does";
    EXPECT_NO_ENGINE_ERRORS();
}

// AC4: a device without renderable half floats draws the camera Sorted, warning once
TEST_F(LightingGpu, OrderIndependentFallsBackToSorted){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 1.5f, 5.0f);
    camera.setTarget(0.0f, 1.0f, 0.0f);
    std::vector<std::unique_ptr<Primitive>> planes;
    threePlanes(scene, planes, false);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> sorted = readLightingTarget();

    const bool unsupported = false;
    OrderIndependentTransparency::setSupportOverride(&unsupported);
    scene.getComponent<CameraComponent>(camera.getEntity()).transparencyMode = TransparencyMode::ORDER_INDEPENDENT;
    ASSERT_TRUE(render());
    const RenderSystem::LightingStats stats = renderSystem().getLightingStats();
    EXPECT_FALSE(stats.oit);
    EXPECT_TRUE(stats.oitFallback);
    EXPECT_FALSE(hasPass(passLabels(), "oit accumulation"));
    EXPECT_LE(lightingDifferenceOf(sorted, readLightingTarget()).maxDiff, 1);
    EXPECT_NO_ENGINE_ERRORS();
}

// A device with the half-float targets of Order Independent transparency but not multisampled: the
// camera keeps its transparency and drops its MSAA, whichever is switched on first; Sorted keeps the MSAA
TEST_F(LightingGpu, OrderIndependentDropsMsaaBeforeTheOrder){
    JASPER_REQUIRE_GPU();
    if (FramebufferRender::getMaxMsaaSamples(4) < 4 || !OrderIndependentTransparency::isSupported(1))
        GTEST_SKIP() << "this device has no MSAA 4x or no OIT to lose";
    camera.setPosition(0.0f, 1.5f, 5.0f);
    camera.setTarget(0.0f, 1.0f, 0.0f);
    std::vector<std::unique_ptr<Primitive>> planes;
    threePlanes(scene, planes, false);
    const Entity cameraEntity = camera.getEntity();
    scene.getComponent<CameraComponent>(cameraEntity).transparencyMode = TransparencyMode::ORDER_INDEPENDENT;
    ASSERT_TRUE(render());
    const std::vector<uint8_t> independent = readLightingTarget();
    ASSERT_TRUE(hasPass(passLabels(), "oit accumulation"));

    const bool supported = true;
    const bool multisampled = false;
    OrderIndependentTransparency::setSupportOverride(&supported, &multisampled);
    PostProcessingSettings post = scene.getPostProcessing();
    post.msaaSamples = 4;
    scene.setPostProcessing(post);
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getMsaaStats().requested, 4);
    EXPECT_EQ(renderSystem().getMsaaStats().used, 1);
    EXPECT_TRUE(renderSystem().getLightingStats().oit);
    EXPECT_FALSE(renderSystem().getLightingStats().oitFallback);
    EXPECT_TRUE(hasPass(passLabels(), "oit accumulation")) << "it drew Sorted";
    EXPECT_LE(lightingDifferenceOf(independent, readLightingTarget()).maxDiff, 2);

    scene.getComponent<CameraComponent>(cameraEntity).transparencyMode = TransparencyMode::SORTED;
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getMsaaStats().used, 4) << "a Sorted camera lost its MSAA";
    scene.getComponent<CameraComponent>(cameraEntity).transparencyMode = TransparencyMode::ORDER_INDEPENDENT;
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getMsaaStats().used, 1);
    EXPECT_TRUE(hasPass(passLabels(), "oit accumulation"));

    // a device with everything: both
    OrderIndependentTransparency::setSupportOverride(nullptr);
    if (OrderIndependentTransparency::isSupported(4)){
        ASSERT_TRUE(render());
        EXPECT_EQ(renderSystem().getMsaaStats().used, 4);
        EXPECT_TRUE(hasPass(passLabels(), "oit accumulation"));
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// MSAA the device has fewer samples for: the log names both counts once, and the stats keep them
TEST_F(LightingGpu, FewerMsaaSamplesThanAskedForAreSaid){
    JASPER_REQUIRE_GPU();
    if (FramebufferRender::getMaxMsaaSamples(4) < 4)
        GTEST_SKIP() << "this device has no MSAA 4x to lose";
    std::vector<std::unique_ptr<Primitive>> planes;
    threePlanes(scene, planes, false);
    PostProcessingSettings post = scene.getPostProcessing();
    post.msaaSamples = 4;
    scene.setPostProcessing(post);
    ASSERT_TRUE(render());
    EXPECT_EQ(renderSystem().getMsaaStats().used, 4);
    EXPECT_FALSE(LogCapture::sinceTestStart().contains("was asked for")) << "said of a device with every sample";

    FramebufferRender::setMsaaLimitForTesting(1);
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(5);
    EXPECT_EQ(renderSystem().getMsaaStats().requested, 4);
    EXPECT_EQ(renderSystem().getMsaaStats().used, 1);
    EXPECT_EQ(LogCapture::sinceTestStart().count(D_LOG_WARN, "MSAA 4x was asked for, the scene draws with none"), 1u);
    EXPECT_NO_ENGINE_ERRORS();
}

// AC5: a hair card sphere: Kajiya-Kay's two highlights along the strands
TEST_F(LightingGpu, HairShadingModelSphere){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 0.5f, 3.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 48, 32);
    Material material = sphere.getMaterial();
    material.baseColorFactor = Vector4(0.45f, 0.28f, 0.12f, 1.0f);
    material.roughnessFactor = 0.6f;
    material.metallicFactor = 0.0f;
    MaterialPbrExtensions& pbr = material.pbr.edit();
    MaterialPbr::setShadingModel(pbr, ShadingModel::HAIR);
    pbr.hair.primaryColor = Vector3(0.9f, 0.85f, 0.8f);
    pbr.hair.secondaryColor = Vector3(0.6f, 0.6f, 0.6f);
    pbr.hair.rotation = 1.5707963f;
    sphere.setMaterial(material);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.3f, -0.6f, -1.0f);
    sun.setIntensity(2.0f);
    sun.setShadows(false);

    ASSERT_TRUE(render());
    EXPECT_GOLDEN("lighting_hair_sphere");
    const std::vector<uint8_t> hair = readLightingTarget();

    MaterialPbr::setShadingModel(material.pbr.edit(), ShadingModel::STANDARD);
    sphere.setMaterial(material);
    ASSERT_TRUE(render());
    EXPECT_GT(lightingDifferenceOf(hair, readLightingTarget()).badFraction, 0.01) << "Hair shaded as Standard does";
    EXPECT_NO_ENGINE_ERRORS();
}

// S99 AC7: Environment Lighting Source Gradient, through the per-object SH alone: a white sphere
// on a white plane under a blue sky, grey equator and orange ground, a dim sun so the objects
// are lit (the Color source draws the same scene with its flat Ambient Color)
TEST_F(LightingGpu, GradientAmbientSphere){
    JASPER_REQUIRE_GPU();
    camera.setPosition(0.0f, 1.2f, 4.0f);
    camera.setTarget(0.0f, 0.4f, 0.0f);
    Primitive ground(&scene);
    ground.createPlane(8.0f, 8.0f);
    ground.setColor(0.9f, 0.9f, 0.9f);
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 48, 32);
    sphere.setPosition(0.0f, 1.0f, 0.0f);
    sphere.setColor(0.9f, 0.9f, 0.9f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0.6f, -0.4f, -0.7f);
    sun.setIntensity(0.3f);
    sun.setShadows(false);
    scene.setGlobalIllumination(0.3f, Vector3(1.0f, 1.0f, 1.0f));

    ASSERT_TRUE(render());
    const std::vector<uint8_t> flat = readLightingTarget();

    scene.setAmbientMode(AmbientMode::GRADIENT);
    scene.setAmbientSkyColor(Vector3(0.35f, 0.55f, 1.0f));
    scene.setAmbientEquatorColor(Vector3(0.5f, 0.5f, 0.5f));
    scene.setAmbientGroundColor(Vector3(0.8f, 0.4f, 0.1f));
    ASSERT_TRUE(render());
    EXPECT_GOLDEN("lighting_gradient_ambient");
    const std::vector<uint8_t> gradient = readLightingTarget();
    EXPECT_GT(lightingDifferenceOf(flat, gradient).badFraction, 0.05) << "the Gradient drew as the flat Ambient Color";

    // the plane facing up (most of the lit pixels) takes the sky's blue: the frame turns bluer
    // against the white ambient (the background, the same in both, adds nothing)
    long bluer = 0;
    for (size_t i = 0; i + 3 < gradient.size() && i + 3 < flat.size(); i += 4)
        bluer += ((long)gradient[i + 2] - (long)gradient[i]) - ((long)flat[i + 2] - (long)flat[i]);
    EXPECT_GT(bluer, 0) << "the upward faces are not lit by the Sky Color";

    // back to Color: the flat Ambient Color again
    scene.setAmbientMode(AmbientMode::COLOR);
    ASSERT_TRUE(render());
    EXPECT_LE(lightingDifferenceOf(flat, readLightingTarget()).maxDiff, 2);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {
    // every shadow tier, and Low again as a phone draws it: with that tier's own variant ('Lim')
    struct ShadowTierCase{
        ShadowQuality quality;
        bool phone;
        const char* name;

        void apply(Scene& scene) const{
            DeviceSimulation simulation;
            if (phone)
                simulation.platform = Platform::Android;
            Device::setSimulation(simulation);
            scene.setShadowQuality(quality);
        }
    };
    const ShadowTierCase SHADOW_TIERS[] = {{ShadowQuality::LOW, false, "Low"}, {ShadowQuality::LOW, true, "a phone's Low"},
        {ShadowQuality::MEDIUM, false, "Medium"}, {ShadowQuality::HIGH, false, "High"}, {ShadowQuality::ULTRA, false, "Ultra"}};

    // a closed room, 6 x 3 x 10 m inside with 0.3 m walls, no light of its own: nothing lights it but a leak
    struct SealedRoom{
        std::vector<std::unique_ptr<Primitive>> walls;

        explicit SealedRoom(Scene& scene){
            const float parts[][6] = {{0.0f, -0.15f, -1.0f, 6.6f, 0.3f, 10.6f}, {0.0f, 3.15f, -1.0f, 6.6f, 0.3f, 10.6f},
                                      {0.0f, 1.5f, -6.15f, 6.6f, 3.6f, 0.3f},   {0.0f, 1.5f, 4.15f, 6.6f, 3.6f, 0.3f},
                                      {-3.15f, 1.5f, -1.0f, 0.3f, 3.6f, 10.6f}, {3.15f, 1.5f, -1.0f, 0.3f, 3.6f, 10.6f}};
            for (const float (&part)[6] : parts){
                auto wall = std::make_unique<Primitive>(&scene);
                wall->createBox(part[3], part[4], part[5]);
                wall->setPosition(part[0], part[1], part[2]);
                walls.push_back(std::move(wall));
            }
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            scene.setGlobalIllumination(0.0f);
        }
    };

    // the brightest channel of the frame and how many pixels are over 2
    std::pair<int, int> brightestOf(const std::vector<uint8_t>& rgba){
        int brightest = 0, lit = 0;
        for (size_t i = 0; i + 3 < rgba.size(); i += 4){
            const int value = std::max({(int)rgba[i], (int)rgba[i + 1], (int)rgba[i + 2]});
            brightest = std::max(brightest, value);
            lit += value > 2 ? 1 : 0;
        }
        return {brightest, lit};
    }

    // how much of a frame's light the same frame with shadows still has
    double lightKept(const std::vector<uint8_t>& unshadowed, const std::vector<uint8_t>& shadowed){
        double kept = 0.0, all = 0.0;
        for (size_t i = 0; i + 3 < unshadowed.size() && i + 3 < shadowed.size(); i += 4){
            kept += shadowed[i];
            all += unshadowed[i];
        }
        return all > 0.0 ? kept / all : 0.0;
    }
}

// #1463: a wall almost parallel to the light stays in the shadow of the wall beside it, in every tier
// and for every kind of light (a tap's receiver plane rose past the caster, and read lit through it),
// and an opening the light does come through, as nearly parallel to it, stays lit
class LightLeakGpu : public LightingGpu, public ::testing::WithParamInterface<LightType> {};

TEST_P(LightLeakGpu, ASealedRoomIsDarkAndADoorwayLit){
    JASPER_REQUIRE_GPU();
    const LightType type = GetParam();
    auto room = std::make_unique<SealedRoom>(scene);
    camera.setPosition(0.0f, 1.5f, 2.5f);
    camera.setTarget(0.0f, 1.4f, -3.0f);
    Light light(&scene);
    light.setType(type);
    light.setShadows(true);
    light.setNumCascades(1);
    light.setShadowDistance(30.0f);
    light.setDirection(-0.75f, -0.45f, -0.1f);
    light.setIntensity(type == LightType::DIRECTIONAL ? 3.0f : 200.0f);
    light.setRange(30.0f);
    // outside, up the same direction from the back wall's corner with the right wall
    light.setPosition(3.0f + 0.75f * 6.0f, 1.0f + 0.45f * 6.0f, -5.9f + 0.1f * 6.0f);
    for (const ShadowTierCase& tier : SHADOW_TIERS){
        tier.apply(scene);
        ASSERT_TRUE(render());
        const auto [brightest, lit] = brightestOf(readLightingTarget());
        EXPECT_LE(brightest, 2) << "sealed room, tier " << tier.name << ": " << lit << " lit pixels";
    }

    // a doorway 0.9 m wide in a wall 0.2 m thick, seen from inside: the light, 5 degrees from the
    // jamb, reaches all of it
    room.reset();
    std::vector<std::unique_ptr<Primitive>> wall;
    for (float x : {-2.95f, 2.95f}){
        wall.push_back(std::make_unique<Primitive>(&scene));
        wall.back()->createBox(5.0f, 12.0f, 0.2f);
        wall.back()->setPosition(x, 1.5f, 0.1f);
    }
    camera.setPosition(0.1f, 1.5f, -0.8f);
    camera.setTarget(-0.45f, 1.5f, 0.1f);
    light.setDirection(-0.08f, -0.35f, -0.93f);
    light.setPosition(-0.45f + 0.08f * 6.0f, 1.5f + 0.35f * 6.0f, 0.1f + 0.93f * 6.0f);
    light.setShadows(false);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> unshadowed = readLightingTarget();
    ASSERT_GT(brightestOf(unshadowed).second, 1000) << "the light reaches the jamb";
    light.setShadows(true);
    // the depth shaders load once a light casts: the frames before them have no shadow, and all the light
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(3);
    for (const ShadowTierCase& tier : SHADOW_TIERS){
        tier.apply(scene);
        ASSERT_TRUE(render());
        const double kept = lightKept(unshadowed, readLightingTarget());
        EXPECT_GT(kept, 0.97) << "doorway, tier " << tier.name << ": the jamb lost light";
    }
    EXPECT_NO_ENGINE_ERRORS();
}

INSTANTIATE_TEST_SUITE_P(Lights, LightLeakGpu, ::testing::Values(LightType::DIRECTIONAL, LightType::SPOT, LightType::POINT),
    [](const ::testing::TestParamInfo<LightType>& info) -> std::string {
        return info.param == LightType::DIRECTIONAL ? "Directional" : info.param == LightType::SPOT ? "Spot" : "Point";
    });

// ... and so does a slit 40 mm wide through a wall 0.2 m thick, a texel or two of Low's shadow map: there
// the limited lookup alone (shadow_sampling.glsl, SHADOW_MAX_LIFT_TEXELS) took a third of its light
TEST_F(LightingGpu, ASlitAlmostAlongTheSunKeepsItsLight){
    JASPER_REQUIRE_GPU();
    scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    scene.setGlobalIllumination(0.0f);
    // the wall's boards lean by 8 degrees, so the slit crosses the shadow map's rows
    const float lean = 8.0f, c = std::cos(lean * 3.14159265f / 180.0f), s = std::sin(lean * 3.14159265f / 180.0f);
    std::vector<std::unique_ptr<Primitive>> boards;
    for (float x : {-1.02f, 1.02f}){
        boards.push_back(std::make_unique<Primitive>(&scene));
        boards.back()->createBox(2.0f, 6.0f, 0.2f);
        boards.back()->setPosition(x * c, 1.5f + x * s, 0.1f);
        boards.back()->setRotation(0.0f, 0.0f, lean);
    }
    camera.setPosition(0.12f, 1.5f, -0.8f);
    camera.setTarget(-0.02f, 1.5f, 0.1f);
    camera.setYFov(0.35f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.08f * c + 0.10f * s, -0.08f * s - 0.10f * c, -0.99f);
    sun.setIntensity(3.0f);
    sun.setShadowDistance(60.0f);
    sun.setShadows(false);
    ASSERT_TRUE(render());
    const std::vector<uint8_t> unshadowed = readLightingTarget();
    ASSERT_GT(brightestOf(unshadowed).second, 1000) << "the sun reaches the side of the slit";
    sun.setShadows(true);
    // the depth shaders load once a light casts: the frames before them have no shadow, and all the light
    ASSERT_TRUE(render());
    GpuEnvironment::drawFrames(3);
    for (const ShadowTierCase& tier : SHADOW_TIERS){
        tier.apply(scene);
        ASSERT_TRUE(render());
        const double kept = lightKept(unshadowed, readLightingTarget());
        EXPECT_GT(kept, 0.95) << "tier " << tier.name;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// ... and a lit surface almost parallel to the light still does not shadow itself: the ground under a
// sun 3 to 12 degrees up draws as it does without shadows
TEST_F(LightingGpu, GroundUnderALowSunDoesNotShadowItself){
    JASPER_REQUIRE_GPU();
    Primitive ground(&scene);
    ground.createBox(40.0f, 0.5f, 40.0f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setIntensity(6.0f);
    for (float degrees : {3.0f, 6.0f, 12.0f}){
        const float elevation = degrees * 3.14159265f / 180.0f;
        sun.setDirection(-0.8f * std::cos(elevation), -std::sin(elevation), -0.6f * std::cos(elevation));
        sun.setShadows(false);
        ASSERT_TRUE(render());
        const std::vector<uint8_t> unshadowed = readLightingTarget();
        ASSERT_GT(brightestOf(unshadowed).first, 60) << degrees << " degrees: the sun lights the ground";
        sun.setShadows(true);
        for (const ShadowTierCase& tier : SHADOW_TIERS){
            tier.apply(scene);
            ASSERT_TRUE(render());
            const LightingDifference acne = lightingDifferenceOf(unshadowed, readLightingTarget());
            EXPECT_LE(acne.maxDiff, 2) << degrees << " degrees, tier " << tier.name << ": mean " << acne.meanDiff;
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace LightingGpuTest_cpp
