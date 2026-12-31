// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The variants of the Device Tiers (spec S56): a player applies the tier its GPU gets, and a
// thermal step may move it, so the export ships what every reachable tier draws with. The Low
// tier's render scale of 0.5 runs the uber pass's upscale (BLIT 'Scl'); a build without it showed
// nothing on a device detected as Low ("Missing shader: blit_Scl"). The collection leaves the
// editor's own QualityResolver state as it found it.

#include "shader/ShaderVariantCollector.h"

#include "Scene.h"
#include "device/DeviceSettings.h"
#include "device/QualityResolver.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/environment/PostProcessingVolume.h"
#include "pool/ShaderPool.h"
#include "render/PostProcessingProfile.h"
#include "render/PostProcessingResolve.h"
#include "render/SSAOVariants.h"
#include "subsystem/RenderSystem.h"
#include "texture/Material.h"
#include "vfx/VfxCodec.h"
#include "vfx/VfxRender.h"

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace DeviceTierVariantsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    class DeviceTierVariants : public ::testing::Test {
    protected:
        static void SetUpTestSuite(){
            editor::test::ensureEngine();
        }
        void TearDown() override{
            QualityResolver::reset();
        }
    };

    std::set<ShaderKey> collectTierKeys(Scene& scene){
        ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, content, {}, keys);
        return keys;
    }

    bool hasUpscale(const std::set<ShaderKey>& keys){
        return keys.count(ShaderPool::getShaderKey(ShaderType::BLIT, UBER_UPSCALE)) > 0;
    }

    std::set<uint64_t> tierVariantProperties(const std::set<ShaderKey>& keys, ShaderType type){
        std::set<uint64_t> properties;
        for (ShaderKey key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) == type)
                properties.insert(ShaderPool::getPropertiesFromKey(key));
        }
        return properties;
    }

}

TEST_F(DeviceTierVariants, ReachableTiersShipTheirVariants){
    Scene scene;
    // (only a lit mesh receives SSAO)
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 24, 12);
    scene.setSSAOEnabled(true);
    const auto meshesWithoutSSAO = [](const std::set<ShaderKey>& keys){
        size_t count = 0;
        for (uint64_t properties : tierVariantProperties(keys, ShaderType::MESH))
            count += (properties & shaderPropertyBit(21)) ? 0 : 1;
        return count;
    };

    // the defaults, no tier can change anything: the scene's own variants
    QualityResolver::setSettings(DeviceSettings());
    const std::set<ShaderKey> plain = collectTierKeys(scene);

    // the Recommended tiers: Low's half render scale and Medium's 0.85 need the upscale (which every
    // scene ships: ALoweredRenderScaleAlwaysHasItsVariants), and Low's SSAO off the meshes' variants without it
    DeviceSettings recommended;
    recommended.applyRecommended();
    QualityResolver::setSettings(recommended);
    const std::set<ShaderKey> tiered = collectTierKeys(scene);
    EXPECT_TRUE(hasUpscale(tiered)) << "the Low tier's render scale draws through BLIT 'Scl'";
    EXPECT_GT(meshesWithoutSSAO(tiered), meshesWithoutSSAO(plain)) << "Low draws without SSAO";
    for (const ShaderKey& key : plain)
        EXPECT_TRUE(tiered.count(key)) << ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(key), ShaderPool::getPropertiesFromKey(key), 0);
}

TEST_F(DeviceTierVariants, CortaoKeepsClassicFallbackAndOnlyTheRequestedOptions){
    QualityResolver::setSettings(DeviceSettings());
    Scene scene;
    scene.setSSAOMethod(SSAOMethod::CORTAO);
    scene.setSSAOQuality(SSAOQuality::MEDIUM);
    scene.setSSAOBentNormals(true);
    scene.setSSAODepthPyramid(true);
    scene.setSSAOTemporal(true);
    const auto disabled = collectTierKeys(scene);
    EXPECT_TRUE(tierVariantProperties(disabled, ShaderType::SSAO).empty());
    EXPECT_TRUE(tierVariantProperties(disabled, ShaderType::SSAO_BLUR).empty());

    scene.setSSAOEnabled(true);
    scene.setSSAOMethod(SSAOMethod::CLASSIC);
    const auto classic = collectTierKeys(scene);
    EXPECT_EQ(tierVariantProperties(classic, ShaderType::SSAO), std::set<uint64_t>{0});
    EXPECT_EQ(tierVariantProperties(classic, ShaderType::SSAO_BLUR), std::set<uint64_t>{0});

    scene.setSSAOMethod(SSAOMethod::CORTAO);
    const auto cortao = collectTierKeys(scene);
    EXPECT_EQ(tierVariantProperties(cortao, ShaderType::SSAO),
              (std::set<uint64_t>{0, ssao::estimatorKey(0, true, true), ssao::estimatorKey(1, true, true)}));
    EXPECT_EQ(tierVariantProperties(cortao, ShaderType::SSAO_BLUR),
              (std::set<uint64_t>{0, ssao::FILTER, ssao::REDUCE, ssao::PUBLISH, ssao::TEMPORAL, ssao::HISTORY}));

    scene.setSSAOBentNormals(false);
    scene.setSSAODepthPyramid(false);
    scene.setSSAOTemporal(false);
    scene.setSSAOHalfResolution(true);
    scene.setSSAOCombine(SSAOCombine::MINIMUM);
    const auto scalar = collectTierKeys(scene);
    EXPECT_EQ(tierVariantProperties(scalar, ShaderType::SSAO),
              (std::set<uint64_t>{0, ssao::estimatorKey(0, false, false), ssao::estimatorKey(1, false, false)}));
    EXPECT_EQ(tierVariantProperties(scalar, ShaderType::SSAO_BLUR), (std::set<uint64_t>{0, ssao::FILTER}));
}

TEST_F(DeviceTierVariants, CortaoCapsApplyToPlayWithoutStrippingHigherExportTiers){
    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Desktop, DeviceTier::Medium).set(DeviceOverride::SSAOQuality, 0.0f);
    settings.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).set(DeviceOverride::SSAO, 0.0f);
    QualityResolver::setSettings(settings);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Desktop);
    Scene scene;
    scene.setSSAOEnabled(true);
    scene.setSSAOMethod(SSAOMethod::CORTAO);
    scene.setSSAOQuality(SSAOQuality::HIGH);

    std::set<ShaderKey> play;
    QualityResolver::setTier(DeviceTier::Medium);
    ShaderVariantCollector::addSSAOKeys(scene, play);
    EXPECT_EQ(tierVariantProperties(play, ShaderType::SSAO), (std::set<uint64_t>{0, ssao::estimatorKey(0, false, false)}));
    QualityResolver::setTier(DeviceTier::Low);
    play.clear();
    ShaderVariantCollector::addSSAOKeys(scene, play);
    EXPECT_TRUE(play.empty());

    const auto shipped = collectTierKeys(scene);
    EXPECT_EQ(tierVariantProperties(shipped, ShaderType::SSAO),
              (std::set<uint64_t>{0, ssao::estimatorKey(0, false, false), ssao::estimatorKey(1, false, false), ssao::estimatorKey(2, false, false)}));
    EXPECT_EQ(QualityResolver::getTier(), DeviceTier::Low);
}

TEST_F(DeviceTierVariants, ScriptedCortaoShipsPrefabReceiversAndBothDepthFormsWithoutCavity){
    QualityResolver::setSettings(DeviceSettings());
    Scene scene;
    scene.setLightState(LightState::ON);
    Scene prefab;
    Primitive cube(&prefab);
    cube.createBox(1.0f, 1.0f, 1.0f);
    ScriptedSSAO scripted;
    scripted.enabled = true;
    scripted.method = true;
    std::set<ShaderKey> keys;
    ShaderVariantCollector::collectScene(&scene, {&scene, {}}, {{&prefab, prefab.getEntityList()}}, keys,
                                         {}, false, false, {}, false, false, PbrTier::FULL, terraincore::TERRAIN_ALL_TIERS,
                                         false, false, scripted);

    const auto meshes = tierVariantProperties(keys, ShaderType::MESH);
    const uint64_t sao = shaderPropertyBit(21);
    bool receiver = false;
    for (uint64_t properties : meshes){
        if (properties & sao){
            receiver = true;
            EXPECT_TRUE(meshes.count(properties & ~sao)) << "the prefab still draws when the script turns AO off";
        }
    }
    EXPECT_TRUE(receiver);
    const auto depth = tierVariantProperties(keys, ShaderType::DEPTH);
    size_t withNormals = 0;
    for (uint64_t properties : depth){
        if (properties & ShaderPool::getDepthNormalsProperty())
            ++withNormals;
    }
    EXPECT_GT(withNormals, 0u);
    EXPECT_LT(withNormals, depth.size()) << "Classic fallback also needs ordinary depth";
    EXPECT_TRUE(tierVariantProperties(keys, ShaderType::CAVITY).empty());
}

TEST_F(DeviceTierVariants, AlwaysOnCavityKeepsOrdinaryDepthOnlyWhenCortaoCanRun){
    QualityResolver::setSettings(DeviceSettings());
    Scene scene;
    Primitive cube(&scene);
    cube.createBox(1.0f, 1.0f, 1.0f);
    Material cutout;
    cutout.alphaMode = MaterialAlphaMode::MASK;
    cube.setMaterial(cutout);
    scene.setSSAOEnabled(true);
    const auto depth = [&](){ return tierVariantProperties(collectTierKeys(scene), ShaderType::DEPTH); };
    const auto ordinary = depth();
    ASSERT_FALSE(ordinary.empty());

    PostProcessingSettings post = scene.getPostProcessing();
    post.cavityEnabled = true;
    scene.setPostProcessing(post);
    const auto normals = depth();
    ASSERT_FALSE(normals.empty());
    for (uint64_t properties : normals)
        EXPECT_NE(properties & ShaderPool::getDepthNormalsProperty(), 0u) << "Classic alone never needs the fallback";

    auto both = normals;
    both.insert(ordinary.begin(), ordinary.end());
    ASSERT_GT(both.size(), normals.size());
    scene.setSSAOMethod(SSAOMethod::CORTAO);
    EXPECT_EQ(depth(), both) << "the device can reject the normals variant of the cutout";
    scene.setSSAOEnabled(false);
    EXPECT_EQ(depth(), normals) << "a saved but inactive method must not enlarge the build";

    scene.setSSAOMethod(SSAOMethod::CLASSIC);
    ScriptedSSAO scripted;
    scripted.enabled = true;
    scripted.method = true;
    std::set<ShaderKey> keys;
    ShaderVariantCollector::collectScene(&scene, {&scene, scene.getEntityList()}, {}, keys,
                                         {}, false, false, {}, false, false, PbrTier::FULL, terraincore::TERRAIN_ALL_TIERS,
                                         false, false, scripted);
    EXPECT_EQ(tierVariantProperties(keys, ShaderType::DEPTH), both) << "scripts alone can select CORTAO";
}

// Whatever lowers the render scale at runtime finds its variants in the build: the upscale, and with
// a grade or vignette the uber pass that takes them from the scene's shaders, which then draw without.
// A script the scan does not follow, C++ or a native plugin may, so nothing in the project has to say so
TEST_F(DeviceTierVariants, ALoweredRenderScaleAlwaysHasItsVariants){
    Scene plain;
    Primitive sphere(&plain);
    sphere.createSphere(1.0f, 24, 12);
    Scene graded;
    Primitive cube(&graded);
    cube.createBox(1.0f, 1.0f, 1.0f);
    PostProcessingSettings vignette;
    vignette.vignetteEnabled = true;
    vignette.vignetteIntensity = 0.5f;
    graded.setPostProcessing(vignette);
    std::ifstream file(std::filesystem::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/vfx/reference_blast.vfx", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    vfx::VfxDocument effect;
    std::vector<vfx::Issue> issues;
    ASSERT_TRUE(vfx::VfxCodec::read(text, effect, issues));
    // the effect's programs with the post-processing colour in them, and without
    std::set<ShaderKey> effectGraded, effectPlain;
    vfx::collectShaderKeys(effect, true, effectGraded);
    vfx::collectShaderKeys(effect, false, effectPlain);
    ASSERT_NE(effectGraded, effectPlain);
    const auto holds = [](const std::set<ShaderKey>& keys, const std::set<ShaderKey>& wanted){
        return std::includes(keys.begin(), keys.end(), wanted.begin(), wanted.end());
    };

    const auto meshPostColor = [](const std::set<ShaderKey>& keys, bool on){
        for (const ShaderKey& key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH &&
                    ((ShaderPool::getPropertiesFromKey(key) & ShaderPool::getPostColorProperty(ShaderType::MESH)) != 0) == on)
                return true;
        }
        return false;
    };

    DeviceSettings thermalOnly;
    thermalOnly.thermalResponse[(size_t)DevicePlatformGroup::Mobile] = true;
    DeviceSettings anotherPlatform;
    anotherPlatform.tier(DevicePlatformGroup::Web, DeviceTier::Low).set(DeviceOverride::RenderScale, 0.6f);
    const std::pair<const char*, DeviceSettings> projects[] = {
        {"nothing set", DeviceSettings()}, {"only the thermal response", thermalOnly}, {"a cell of one platform", anotherPlatform}};
    for (const auto& [name, settings] : projects){
        SCOPED_TRACE(name);
        QualityResolver::setSettings(settings);
        QualityResolver::setPlatformGroup(DevicePlatformGroup::Desktop);
        EXPECT_TRUE(hasUpscale(collectTierKeys(plain)));
        const std::set<ShaderKey> keys = collectTierKeys(graded);
        EXPECT_TRUE(keys.count(ShaderPool::getShaderKey(ShaderType::BLIT, UBER_VIGNETTE))) << "the uber pass takes the vignette";
        EXPECT_TRUE(meshPostColor(keys, true)) << "at full scale the meshes apply it";
        EXPECT_TRUE(meshPostColor(keys, false)) << "at a lowered one they do not";
        std::set<ShaderKey> effectKeys;
        ShaderVariantCollector::addVfxKeys(effect, false, vignette, false, effectKeys);
        EXPECT_TRUE(holds(effectKeys, effectGraded)) << "so does a Visual Effect at full scale";
        EXPECT_TRUE(holds(effectKeys, effectPlain)) << "and at a lowered one";
        effectKeys.clear();
        ShaderVariantCollector::addVfxKeys(effect, false, PostProcessingSettings(), false, effectKeys);
        EXPECT_FALSE(holds(effectKeys, effectGraded)) << "without a grade there is one form only";
    }
}

// scene-rendering-controls R3: a Post-processing Volume's profile turns its effects on in the
// whole scene (at zero strength outside it), so the export ships their variants: the in-shader
// colour of its exposure on the meshes, and the uber pass with its bloom; a scene without the
// volume ships neither
TEST_F(DeviceTierVariants, PostProcessingVolumeEffectsShip){
    QualityResolver::setSettings(DeviceSettings());
    constexpr const char* kCave = "PostProcessingProfiles/collector_cave.postprofile";
    PostProcessingSettings values;
    values.exposure = -2.0f;
    values.bloomIntensity = 2.0f;
    PostProcessingProfileLibrary::set(kCave, PostProcessingProfileData::fromSettings(values, "Cave"));

    Scene scene;
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 24, 12);
    auto meshPostColor = [](const std::set<ShaderKey>& keys){
        for (const ShaderKey& key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH &&
                    (ShaderPool::getPropertiesFromKey(key) & ShaderPool::getPostColorProperty(ShaderType::MESH)))
                return true;
        }
        return false;
    };
    const std::set<ShaderKey> plain = collectTierKeys(scene);
    EXPECT_FALSE(meshPostColor(plain)) << "a new scene has no post-processing colour";

    PostProcessingVolume volume(&scene);
    volume.setShape(PostProcessingVolumeShape::BOX);
    volume.setProfile(kCave);
    const PostProcessingTiers tiers = RenderSystem::getPostProcessingTiers(PostProcessingScene::passSettings(&scene));
    ASSERT_TRUE(tiers.tailColor);
    ASSERT_TRUE(tiers.uber);
    ASSERT_TRUE(tiers.uberFeatures & UBER_BLOOM);
    const std::set<ShaderKey> withVolume = collectTierKeys(scene);
    EXPECT_TRUE(meshPostColor(withVolume)) << "the meshes' variants with the volume's exposure curve";
    EXPECT_TRUE(withVolume.count(ShaderPool::getShaderKey(ShaderType::BLIT, tiers.uberFeatures))) << "the uber pass with bloom";
    EXPECT_FALSE(plain.count(ShaderPool::getShaderKey(ShaderType::BLIT, tiers.uberFeatures)));
    EXPECT_TRUE(withVolume.count(ShaderPool::getShaderKey(ShaderType::BLOOM, 0))) << "bloom's chain";
    PostProcessingProfileLibrary::clear();
}

TEST_F(DeviceTierVariants, TheEditorsStateComesBack){
    Scene scene;
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 24, 12);
    QualityResolver::setSettings(DeviceSettings());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Desktop);
    QualityResolver::setTier(std::nullopt);
    collectTierKeys(scene);
    EXPECT_FALSE(QualityResolver::getTier().has_value());
    EXPECT_EQ(QualityResolver::getPlatformGroup(), DevicePlatformGroup::Desktop);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Nominal);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 1.0f);
}

}  // namespace DeviceTierVariantsTest_cpp
