// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Device::getQualityPlatform: a platform simulated in the Game view resolves every per-platform
// quality default to the value a device of that platform gets, iOS apart from Android, and Play's
// end goes back to the running platform. The table holds what a project with a different value per
// platform asks for, in Platform's order, not what a getter returns for a platform. Title Art's and
// Voxel Volumes' tiers are in TitleArt3DLua and VoxelTerrain, HTML UI's samples in HtmlUIContext.

#include "Engine.h"
#include "Scene.h"
#include "component/FogComponent.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "device/Device.h"
#include "device/PlatformDefaults.h"
#include "device/QualityResolver.h"
#include "navigation/NavTypes.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/Terrain.h"
#include "particles/ParticleWorld.h"
#include "pool/ShaderPool.h"
#include "render/LightingTiers.h"
#include "render/OrderIndependentTransparency.h"
#include "render/SystemRender.h"
#include "render/TextureRender.h"
#include "render/shadow/ShadowTiers.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/VoxelSystem.h"
#include "subsystem/WaterInteractionSystem.h"
#include "terrain/TerrainQuality.h"
#include "texture/MaterialPbr.h"
#include "titleart/render/TitleArtCaps.h"

#include "GpuEnvironment.h"
#include "sokol_gfx.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace QualityPlatformTest_cpp {

using namespace jasperengine;
using jasperengine::test::GpuEnvironment;

namespace {

    constexpr int PLATFORMS = 6;
    using PerPlatform = std::array<int, PLATFORMS>;   // MacOS, iOS, Web, Android, Linux, Windows

    void simulate(Platform platform){
        DeviceSimulation simulation;
        simulation.platform = platform;
        Device::setSimulation(simulation);
    }

    constexpr PerPlatform SHADOW_TIERS = {(int)ShadowTier::ULTRA, (int)ShadowTier::MEDIUM, (int)ShadowTier::MEDIUM,
                                          (int)ShadowTier::LOW, (int)ShadowTier::LOW, (int)ShadowTier::HIGH};

    // a project whose platforms all differ where its settings can
    class QualityPlatform : public ::testing::Test {
    protected:
        PerPlatform shadowsBefore{};
        std::array<AtmosphereQuality, 3> fogBefore{};
        PbrTier pbrBefore = PbrTier::REDUCED;

        void SetUp() override{
            using terraincore::TerrainQuality;
            using terraincore::TerrainQualitySettings;
            Device::resetSession();
            for (int p = 0; p < PLATFORMS; p++){
                shadowsBefore[p] = (int)ShadowTiers::getPlatformTier(p);
                ShadowTiers::setPlatformTier(p, (ShadowTier)SHADOW_TIERS[p]);
            }
            fogBefore = {Engine::getAtmosphereQualityDefault(Platform::Linux), Engine::getAtmosphereQualityDefault(Platform::Android),
                         Engine::getAtmosphereQualityDefault(Platform::Web)};
            pbrBefore = MaterialPbr::getMobileTier();
            Engine::setAtmosphereQualityDefaults(AtmosphereQuality::HIGH, AtmosphereQuality::LOW, AtmosphereQuality::MEDIUM);
            Engine::setFoliageQualityDefaults(FoliageQuality::HIGH, FoliageQuality::LOW, FoliageQuality::MEDIUM);
            Engine::setFoliageDistanceScaleDefaults(1.0f, 0.5f, 0.25f);
            MaterialPbr::setMobileTier(PbrTier::REDUCED);
            TerrainQualitySettings::reset();
            TerrainQualitySettings::setPlatformTier((int)Platform::iOS, TerrainQuality::MEDIUM);
            TerrainQualitySettings::setPlatformTier((int)Platform::Web, TerrainQuality::MEDIUM);
            TerrainQualitySettings::setPlatformTier((int)Platform::Android, TerrainQuality::LOW);
        }

        void TearDown() override{
            Device::resetSession();
            PlatformDefaults::setMode(PlatformDefaultsMode::PER_PLATFORM);
            for (int p = 0; p < PLATFORMS; p++)
                ShadowTiers::setPlatformTier(p, (ShadowTier)shadowsBefore[p]);
            Engine::setAtmosphereQualityDefaults(fogBefore[0], fogBefore[1], fogBefore[2]);
            Engine::setFoliageQualityDefaults(FoliageQuality::HIGH, FoliageQuality::HIGH, FoliageQuality::HIGH, true);
            Engine::setFoliageDistanceScaleDefaults(1.0f, 1.0f, 1.0f);
            MaterialPbr::setMobileTier(pbrBefore);
            terraincore::TerrainQualitySettings::reset();
            Engine::setTextureDefaults({}, {}, {});
        }
    };

    class QualityPlatformGpu : public QualityPlatform {};

}

TEST_F(QualityPlatform, ASimulatedPlatformResolvesToItsOwnValues){
    Scene scene;
    Terrain terrain(&scene);
    const TerrainWorldRuntime played(&scene, NULL_ENTITY, nullptr, true);
    const TerrainWorldRuntime edited(&scene, NULL_ENTITY, nullptr, false);

    struct Row {
        const char* name;
        std::function<int()> now;
        PerPlatform expected;
    };
    const int fogHigh = (int)AtmosphereQuality::HIGH, fogMedium = (int)AtmosphereQuality::MEDIUM, fogLow = (int)AtmosphereQuality::LOW;
    const int foliageHigh = (int)FoliageQuality::HIGH, foliageMedium = (int)FoliageQuality::MEDIUM, foliageLow = (int)FoliageQuality::LOW;
    const int lightHigh = (int)LightingTier::HIGH, lightMedium = (int)LightingTier::MEDIUM, lightLow = (int)LightingTier::LOW;
    const int pbrFull = (int)PbrTier::FULL, pbrReduced = (int)PbrTier::REDUCED;
    const std::vector<Row> rows = {
        {"tier table", [](){ return (int)QualityResolver::getPlatformGroup(); }, {0, 1, 2, 1, 0, 0}},
        {"fog and clouds", [](){ return (int)Engine::getAtmosphereQuality(); }, {fogHigh, fogLow, fogMedium, fogLow, fogHigh, fogHigh}},
        {"foliage quality", [](){ return (int)Engine::getFoliageQuality(); },
            {foliageHigh, foliageLow, foliageMedium, foliageLow, foliageHigh, foliageHigh}},
        {"foliage distance (%)", [](){ return (int)(Engine::getFoliageDistanceScale() * 100.0f); }, {100, 50, 25, 50, 100, 100}},
        {"lighting tier", [](){ return (int)LightingTiers::getTier(); }, {lightHigh, lightLow, lightMedium, lightLow, lightHigh, lightHigh}},
        {"tiled lights", [](){ return LightingTiers::usesTiledLights() ? 1 : 0; }, {1, 0, 1, 0, 1, 1}},
        {"material lobes", [](){ return (int)MaterialPbr::getRuntimeTier(); }, {pbrFull, pbrReduced, pbrReduced, pbrReduced, pbrFull, pbrFull}},
        // the first letter: high, medium, low
        // the defaults of settings left automatic
        {"particles", [](){ return (int)particles::defaultWorldBudget(); }, {262144, 65536, 131072, 65536, 262144, 262144}},
        {"carved tiles", [](){ return nav::NavigationSettings::defaults().effectiveCarveTilesPerTick(); }, {4, 2, 2, 2, 4, 4}},
        {"wake map", [](){ return WaterInteractionSystem::getWakeMapSize((int)WaterWakeResolution::AUTO); }, {256, 128, 128, 128, 256, 256}},
        {"voxel dimension", [](){ return voxelPlatformLimits().maxDimension; }, {1024, 1024, 1024, 1024, 1024, 1024}},
        {"voxel memory (MiB)", [](){ return (int)(voxelPlatformLimits().cpuBudget >> 20); }, {256, 256, 32, 64, 256, 256}},
        {"voxel tier", [](){ return (int)voxelPlatformLimits().autoTier; }, {1, 1, 3, 3, 1, 1}},
        {"texture budget (MB)", [](){
            Engine::setTextureDefaults({0, 0, false}, {1, 512, false}, {2, 384, true});
            return Engine::getTextureMemoryBudget();
        }, {0, 512, 384, 512, 0, 0}},
        // a played Terrain World; one being edited keeps the computer's (below)
        {"world tiles kept", [&played](){ return played.platformBudget().poolSize; }, {64, 64, 16, 20, 64, 64}},
        {"world collision", [&played](){ return (int)played.platformBudget().collisionRadius; }, {128, 128, 64, 96, 128, 128}},
        {"world edited", [&edited](){ return edited.platformBudget().poolSize; }, {64, 64, 64, 64, 64, 64}},
        {"terrain quality", [&terrain](){ return (int)terrain.getEffectiveQuality()[0]; }, {'h', 'm', 'm', 'l', 'h', 'h'}},
    };
    const int running = (int)Engine::getPlatform();
    for (const Row& row : rows){
        for (int p = 0; p < PLATFORMS; p++){
            simulate((Platform)p);
            EXPECT_EQ(row.now(), row.expected[p]) << row.name << " on " << DeviceNames::platform((Platform)p);
        }
        Device::resetSession();
        EXPECT_EQ(row.now(), row.expected[running]) << row.name << " after the simulation";
    }
}

// Platform Defaults Equal: what no setting decides has one value on every platform, one a phone can
// carry; what is memory keeps the platform's
TEST_F(QualityPlatform, EqualDefaultsAreTheSameOnEveryPlatform){
    PlatformDefaults::setMode(PlatformDefaultsMode::EQUAL);
    struct Row {
        const char* name;
        std::function<double(Platform)> now;
        double expected;
    };
    const std::vector<Row> rows = {
        {"shadow tier", [](Platform p){ return (double)(int)ShadowTiers::defaultTier((int)p); }, (double)(int)ShadowTier::MEDIUM},
        {"lighting tier", [](Platform){ return (double)(int)LightingTiers::getTier(); }, (double)(int)LightingTier::MEDIUM},
        {"tiled lights", [](Platform){ return LightingTiers::usesTiledLights() ? 1.0 : 0.0; }, 1},
        {"particles", [](Platform){ return (double)particles::defaultWorldBudget(); }, 65536},
        {"carved tiles", [](Platform){ return (double)nav::NavigationSettings::defaults().effectiveCarveTilesPerTick(); }, 2},
        {"wake map", [](Platform){ return (double)WaterInteractionSystem::getWakeMapSize((int)WaterWakeResolution::AUTO); }, 128},
        {"voxel tier", [](Platform){ return (double)(int)voxelPlatformLimits().autoTier; }, (double)(int)VoxelTier::Medium},
        {"world detail distance", [](Platform p){ return (double)terrainWorldPlatformBudget(p).lodDistance; }, 0.5},
        {"world near tiles", [](Platform p){ return (double)terrainWorldPlatformBudget(p).nearTiles; }, 6},
        {"world collision", [](Platform p){ return (double)terrainWorldPlatformBudget(p).collisionRadius; }, 128},
    };
    for (const Row& row : rows){
        for (int p = 0; p < PLATFORMS; p++){
            simulate((Platform)p);
            EXPECT_DOUBLE_EQ(row.now((Platform)p), row.expected) << row.name << " on " << DeviceNames::platform((Platform)p);
        }
    }
    const PerPlatform voxelMiB = {256, 256, 32, 64, 256, 256}, worldTiles = {64, 64, 16, 20, 64, 64};
    for (int p = 0; p < PLATFORMS; p++){
        simulate((Platform)p);
        EXPECT_EQ((int)(voxelPlatformLimits().cpuBudget >> 20), voxelMiB[p]) << DeviceNames::platform((Platform)p);
        EXPECT_EQ(terrainWorldPlatformBudget((Platform)p).poolSize, worldTiles[p]) << DeviceNames::platform((Platform)p);
    }
}

TEST_F(QualityPlatform, NamesOfThePlatforms){
    for (int p = 0; p < PLATFORMS; p++){
        Platform platform = Platform::MacOS;
        EXPECT_TRUE(DeviceNames::platformFromName(DeviceNames::platform((Platform)p), platform));
        EXPECT_EQ((int)platform, p);
    }
    Platform platform = Platform::MacOS;
    EXPECT_FALSE(DeviceNames::platformFromName("mobile", platform)) << "a family is not a platform";
}

// the shadow tier is chosen while a frame draws
TEST_F(QualityPlatformGpu, ShadowsDrawAtTheSimulatedPlatformsTier){
    JASPER_REQUIRE_GPU();
    GpuEnvironment::resetView();
    Scene scene;
    Camera camera(&scene);
    camera.setPosition(0.0f, 3.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    Primitive box(&scene);
    box.createBox(1.0f, 1.0f, 1.0f);
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -1.0f, -0.3f);
    sun.setShadows(true);
    Engine::setScene(&scene);
    for (int p = 0; p < PLATFORMS; p++){
        simulate((Platform)p);
        ASSERT_TRUE(GpuEnvironment::runFrames([&scene](){ return scene.getSystem<RenderSystem>()->isAllLoaded(); }));
        GpuEnvironment::drawFrames(1);
        EXPECT_EQ((int)scene.getEffectiveShadowTier(), SHADOW_TIERS[p]) << DeviceNames::platform((Platform)p);
    }
    Engine::removeScene(&scene);
}

// What Shader Cost lists for a phone while the computer draws: the variants that phone's tier loads.
// Capsule shadows are not in it: no tier decides them, so they are the same on every one.
TEST_F(QualityPlatformGpu, ATiersVariantsAreKnownBeforeItDraws){
    JASPER_REQUIRE_GPU();
    GpuEnvironment::resetView();
    QualityResolver::setSettings(DeviceSettings::recommended());
    Scene scene;
    Camera camera(&scene);
    camera.setPosition(0.0f, 3.0f, 6.0f);
    // away from the boxes: what loads is compared, and a software GPU takes seconds to draw with each variant
    camera.setTarget(0.0f, 3.0f, 12.0f);
    camera.activate();
    Primitive box(&scene), glass(&scene);
    for (Primitive* shape : {&box, &glass}) shape->createBox(1.0f, 1.0f, 1.0f);
    Material clear;
    clear.alphaMode = MaterialAlphaMode::BLEND;
    clear.baseColorFactor.w = 0.5f;
    glass.setMaterial(clear);
    Light sun(&scene), lamp(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.4f, -1.0f, -0.3f);
    sun.setShadows(true);
    scene.getComponent<LightComponent>(sun.getEntity()).contactShadows = true;
    lamp.setType(LightType::POINT);
    lamp.setPosition(0.0f, 2.0f, 2.0f);
    lamp.setRange(10.0f);
    FogComponent fog;
    fog.type = FogType::HEIGHT;
    fog.volumetric = true;
    scene.addComponent<FogComponent>(scene.createEntity(), fog);
    scene.setSSAOEnabled(true);
    PostProcessingSettings post = scene.getPostProcessing();
    post.vignetteEnabled = true;   // in the objects' shaders, but in the uber pass where a tier scales the image
    scene.setPostProcessing(post);
    ShadowTiers::setPlatformTier((int)Platform::Android, ShadowTier::HIGH);
    Engine::setScene(&scene);

    const std::shared_ptr<RenderSystem> renderer = scene.getSystem<RenderSystem>();
    const auto draw = [&](){
        GpuEnvironment::drawFrames(3);   // the update that sees the tier asks for the variants
        EXPECT_TRUE(GpuEnvironment::runFrames([&renderer](){ return renderer->isAllLoaded(); }));
        GpuEnvironment::drawFrames(3);
    };
    // the colour variant of both boxes: loaded, or as resolved in an environment
    using Variants = std::vector<std::pair<uint64_t, uint64_t>>;
    const auto loaded = [&](){
        Variants variants;
        for (Primitive* shape : {&box, &glass}){
            const Submesh& submesh = scene.getComponent<MeshComponent>(shape->getEntity()).submeshes[0];
            variants.push_back({submesh.shaderProperties, submesh.litDefineBits});
        }
        return variants;
    };
    const auto resolved = [&](const MeshShaderEnvironment& environment){
        Variants variants;
        for (Primitive* shape : {&box, &glass}){
            const SubmeshShaderVariant variant = renderer->getLoadedSubmeshVariant(
                shape->getEntity(), scene.getComponent<MeshComponent>(shape->getEntity()), 0, environment);
            variants.push_back({variant.properties, MaterialPbr::getDefineBits(variant.litDefines)});
        }
        return variants;
    };

    draw();
    const Variants computer = loaded();
    EXPECT_EQ(resolved(renderer->getMeshShaderEnvironment()), computer);
    EXPECT_EQ(resolved(renderer->resolveMeshShaderEnvironment()), computer) << "no other tier asked for";
    const std::array<DeviceTier, 3> tiers = {DeviceTier::Low, DeviceTier::Medium, DeviceTier::High};
    std::vector<Variants> perTier;
    for (DeviceTier tier : tiers){
        {
            const QualityTargetScope phone(Platform::Android, tier);
            perTier.push_back(resolved(renderer->resolveMeshShaderEnvironment()));
        }
        EXPECT_EQ(resolved(renderer->resolveMeshShaderEnvironment()), computer) << DeviceNames::tierLabel(tier) << ": asked for, and over";
    }
    draw();
    EXPECT_EQ(loaded(), computer) << "asking changes nothing that draws";
    for (size_t t = 0; t < tiers.size(); t++){
        const DeviceTier tier = tiers[t];
        DeviceSimulation simulation;
        simulation.platform = Platform::Android;
        simulation.tier = tier;
        Device::setSimulation(simulation);
        draw();
        EXPECT_EQ(perTier[t], loaded()) << DeviceNames::tierLabel(tier);
        EXPECT_EQ((loaded()[0].first & ShaderPool::getShadowsLowProperty()) != 0, tier == DeviceTier::Low)
            << DeviceNames::tierLabel(tier) << ": the cap alone gives a phone the Low shadow variants";
    }
    Device::resetSession();
    EXPECT_NE(perTier[0], perTier[1]) << "Low has no tiles, SSAO, fog slices nor High shadows";
    EXPECT_NE(perTier[0], perTier[2]);
    Engine::removeScene(&scene);
    QualityResolver::reset();
}

// "Web / Old Phone" in the Game view: what asks for a GPU feature falls back as without its extension,
// and Play's end gives the device's back
TEST_F(QualityPlatformGpu, BasicGraphicsLeaveOutTheOptionalFeatures){
    JASPER_REQUIRE_GPU();
    const RenderFeatures device = SystemRender::getFeatures();
    ASSERT_TRUE(device.renderRGBA16F && OrderIndependentTransparency::isSupported(1)) << "this device has what is left out";
    ASSERT_TRUE(titleart::TitleArtCaps::select(device, 0).floatPath);

    DeviceSimulation simulation;
    simulation.basicGraphics = true;
    Device::setSimulation(simulation);
    const RenderFeatures& basic = SystemRender::getFeatures();
    EXPECT_FALSE(basic.renderRGBA16F || basic.blendRGBA16F || basic.renderRGBA32F || basic.renderR16F || basic.renderRG16F || basic.renderR32F);
    EXPECT_FALSE(basic.filterRGBA32F || basic.msaaRGBA16F || basic.msaaR16F);
    EXPECT_FALSE(OrderIndependentTransparency::isSupported(1));
    EXPECT_FALSE(titleart::TitleArtCaps::select(basic, 0).floatPath);
    EXPECT_EQ(basic.maxTextureSize2D, std::min(device.maxTextureSize2D, 4096));
    // in OpenGL ES 3.0 and WebGL 2 themselves
    EXPECT_EQ(basic.filterRGBA16F, device.filterRGBA16F);
    EXPECT_EQ(basic.msaaRGBA8, device.msaaRGBA8);
    EXPECT_EQ(basic.originTopLeft, device.originTopLeft);
    EXPECT_TRUE(SystemRender::getDeviceFeatures().renderRGBA16F) << "the editor's own tools";
    {
        const DeviceFeaturesScope saved;
        EXPECT_TRUE(SystemRender::getFeatures().renderRGBA16F) << "a render the editor saves";
    }
    EXPECT_FALSE(SystemRender::getFeatures().renderRGBA16F);
    // the pool gives a texture to what is drawn and baked after Play too: never smaller than the device's
    if (device.maxTextureSize2D >= 8192){
        const std::vector<uint8_t> big(8192 * 4, 200), half(4096 * 4, 200);
        const TextureLevel levels[] = {{8192, 1, big.data(), big.size()}, {4096, 1, half.data(), half.size()}};
        TextureRender texture;
        ASSERT_TRUE(texture.createTextureLevels("basic-graphics-8192", TextureType::TEXTURE_2D, GpuTextureFormat::RGBA8, 8192, 1, 1, levels,
                                                TextureFilter::NEAREST, TextureFilter::NEAREST, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE));
        EXPECT_EQ(texture.getLevelCount(), 2) << "its first level is not left out";
        texture.destroyTexture();
    }
    if (device.filterRGBA32F){
        std::vector<float> texels(4 * 4 * 4, 0.5f);
        void* data[] = {texels.data()};
        size_t size[] = {texels.size() * sizeof(float)};
        TextureRender texture;
        ASSERT_TRUE(texture.createTexture("basic-graphics-rgba32f", 4, 4, ColorFormat::RGBA32F, TextureType::TEXTURE_2D, 1, data, size,
                                          TextureFilter::LINEAR, TextureFilter::LINEAR, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE));
        EXPECT_EQ(sg_query_sampler_desc(texture.backend.getSampler()).min_filter, SG_FILTER_LINEAR);
        texture.destroyTexture();
    }

    Device::resetSession();
    EXPECT_TRUE(SystemRender::getFeatures().renderRGBA16F);
    EXPECT_EQ(SystemRender::getFeatures().maxTextureSize2D, device.maxTextureSize2D);
}

}
