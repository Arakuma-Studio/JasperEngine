// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Device::getQualityPlatform: a platform simulated in the Game view resolves every per-platform
// quality default to the value a device of that platform gets, iOS apart from Android, and Play's
// end goes back to the running platform. The table holds what a project with a different value per
// platform asks for, in Platform's order, not what a getter returns for a platform. Title Art's and
// Voxel Volumes' tiers are in TitleArt3DLua and VoxelTerrain, HTML UI's samples in HtmlUIContext.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "device/Device.h"
#include "device/QualityResolver.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/Terrain.h"
#include "render/LightingTiers.h"
#include "render/shadow/ShadowTiers.h"
#include "subsystem/RenderSystem.h"
#include "terrain/TerrainQuality.h"
#include "texture/MaterialPbr.h"

#include "GpuEnvironment.h"

#include <gtest/gtest.h>

#include <array>
#include <functional>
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
            for (int p = 0; p < PLATFORMS; p++)
                ShadowTiers::setPlatformTier(p, (ShadowTier)shadowsBefore[p]);
            Engine::setAtmosphereQualityDefaults(fogBefore[0], fogBefore[1], fogBefore[2]);
            Engine::setFoliageQualityDefaults(FoliageQuality::HIGH, FoliageQuality::HIGH, FoliageQuality::HIGH, true);
            Engine::setFoliageDistanceScaleDefaults(1.0f, 1.0f, 1.0f);
            MaterialPbr::setMobileTier(pbrBefore);
            terraincore::TerrainQualitySettings::reset();
        }
    };

    class QualityPlatformGpu : public QualityPlatform {};

}

TEST_F(QualityPlatform, ASimulatedPlatformResolvesToItsOwnValues){
    Scene scene;
    Terrain terrain(&scene);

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

}
