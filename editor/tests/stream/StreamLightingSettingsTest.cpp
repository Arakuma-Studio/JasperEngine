// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// docs/specs/S105-baked-dynamic-lighting.md R82, R83 (AC24): the scene's baked lighting reference
// and bake settings in a scene file, written only away from their defaults, with no version bump,
// and edited through the scene property command (undoable)

#include "Catalog.h"
#include "Project.h"
#include "Scene.h"
#include "Stream.h"
#include "command/type/ScenePropertyCmd.h"
#include "component/LightProbeGroupComponent.h"
#include "component/MeshComponent.h"
#include "component/ReflectionProbeComponent.h"
#include "component/Transform.h"

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <string>

namespace StreamLightingSettingsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace stream_lighting_settings_test {

    std::string dumpScene(Scene* scene) {
        return YAML::Dump(Stream::encodeScene(scene));
    }

    const Guid kBakeGuid = Guid::parse("0123456789abcdef0123456789abcdef");

    void setEverySetting(Scene& scene) {
        scene.setBakedLighting(AssetRef("Levels/Main/LightBake-Main.lightbake", kBakeGuid));
        scene.setBakeTexelsPerMeter(12.5f);
        scene.setBakeMaxAtlasSize(4096);
        scene.setBakeMaskChannels(16);
        scene.setBakeBounceChannels(0);
        scene.setBakeBounceSamples(128);
        scene.setBakeDepthTileSize(32);
    }

    void expectDefaults(const Scene& scene) {
        const SceneSettings defaults;
        EXPECT_FALSE(scene.getBakedLighting().isSet());
        EXPECT_EQ(scene.getBakeTexelsPerMeter(), defaults.bakeTexelsPerMeter);
        EXPECT_EQ(scene.getBakeMaxAtlasSize(), defaults.bakeMaxAtlasSize);
        EXPECT_EQ(scene.getBakeMaskChannels(), defaults.bakeMaskChannels);
        EXPECT_EQ(scene.getBakeBounceChannels(), defaults.bakeBounceChannels);
        EXPECT_EQ(scene.getBakeBounceSamples(), defaults.bakeBounceSamples);
        EXPECT_EQ(scene.getBakeDepthTileSize(), defaults.bakeDepthTileSize);
    }

}
using namespace stream_lighting_settings_test;

TEST(StreamLightingTest, SceneSettingsOmitIfDefault) {
    Scene scene;
    const YAML::Node node = Stream::encodeScene(&scene);
    for (const char* key : {"bakedLighting", "bakedLightingGuid", "bakeTexelsPerMeter", "bakeMaxAtlasSize", "bakeMaskChannels",
                            "bakeBounceChannels", "bakeBounceSamples", "bakeDepthTileSize"}) {
        EXPECT_FALSE(node[key]) << key << " is written at its default";
    }
}

TEST(StreamLightingTest, SceneSettingsRoundTrip) {
    Scene scene;
    setEverySetting(scene);
    const YAML::Node node = Stream::encodeScene(&scene);
    EXPECT_EQ(node["bakedLighting"].as<std::string>(), "Levels/Main/LightBake-Main.lightbake");
    EXPECT_EQ(node["bakedLightingGuid"].as<std::string>(), kBakeGuid.str());

    Scene read;
    Stream::decodeScene(&read, YAML::Load(dumpScene(&scene)));
    EXPECT_EQ(read.getBakedLighting(), scene.getBakedLighting());
    EXPECT_FLOAT_EQ(read.getBakeTexelsPerMeter(), 12.5f);
    EXPECT_EQ(read.getBakeMaxAtlasSize(), 4096);
    EXPECT_EQ(read.getBakeMaskChannels(), 16);
    EXPECT_EQ(read.getBakeBounceChannels(), 0);
    EXPECT_EQ(read.getBakeBounceSamples(), 128);
    EXPECT_EQ(read.getBakeDepthTileSize(), 32);
    EXPECT_EQ(dumpScene(&read), dumpScene(&scene));

    // a value no editor writes reads as the nearest allowed one
    YAML::Node edited = YAML::Load(dumpScene(&scene));
    edited["bakeMaxAtlasSize"] = 3000;
    edited["bakeTexelsPerMeter"] = 900;
    Stream::decodeScene(&read, edited);
    EXPECT_EQ(read.getBakeMaxAtlasSize(), 2048);
    EXPECT_FLOAT_EQ(read.getBakeTexelsPerMeter(), 256.0f);
}

// R82: a scene saved before S105 has none of the keys: it loads at the defaults, even into a scene
// that held other values (Play's restore reuses one), and saves back as it was
TEST(StreamLightingTest, OldSceneLoadsUnchanged) {
    Scene plain;
    const std::string before = dumpScene(&plain);
    EXPECT_EQ(before.find("bake"), std::string::npos) << "the settings of a scene from before S105";

    Scene reused;
    setEverySetting(reused);
    Stream::decodeScene(&reused, YAML::Load(before));
    expectDefaults(reused);
    EXPECT_EQ(dumpScene(&reused), before);
}

// R66: the settings are scene properties (snake case), edited through the one undoable command
TEST(StreamLightingTest, SceneSettingsEditsAreUndoable) {
    Project project;
    Scene scene;
    SceneProject sceneProject;
    sceneProject.id = 9104;
    sceneProject.name = "Lighting";
    sceneProject.scene = &scene;
    project.getScenes().push_back(std::move(sceneProject));
    const uint32_t sceneId = 9104;

    ScenePropertyCmd<int> atlas(&project, sceneId, "bake_max_atlas_size", 1024);
    ASSERT_TRUE(atlas.execute());
    EXPECT_EQ(scene.getBakeMaxAtlasSize(), 1024);
    ScenePropertyCmd<float> density(&project, sceneId, "bake_texels_per_meter", 8.0f);
    ASSERT_TRUE(density.execute());
    EXPECT_EQ(scene.getBakeTexelsPerMeter(), 8.0f);
    ScenePropertyCmd<AssetRef> bake(&project, sceneId, "baked_lighting", AssetRef("Lighting/LightBake-Lighting.lightbake", kBakeGuid));
    ASSERT_TRUE(bake.execute());
    EXPECT_EQ(scene.getBakedLighting().guid, kBakeGuid);
    EXPECT_EQ(Catalog::getSceneProperty<int>(&scene, "bake_mask_channels"), 8);
    EXPECT_TRUE(project.getScene(sceneId)->isModified);

    bake.undo();
    density.undo();
    atlas.undo();
    expectDefaults(scene);
    EXPECT_FALSE(project.getScene(sceneId)->isModified);

    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_max_atlas_size"), 2048);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_mask_channels"), 8);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_bounce_channels"), 4);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_bounce_samples"), 32);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_depth_tile_size"), 64);
    EXPECT_EQ(Catalog::getScenePropertyDefault<float>("bake_texels_per_meter"), 32.0f);
    EXPECT_FALSE(Catalog::getScenePropertyDefault<AssetRef>("baked_lighting").isSet());
    project.getScene(sceneId)->scene = nullptr;
}

// docs/specs/baked-probes-and-indirect.md R1, R10, R23, R59 (AC1): the Baked Indirect, Light Probes and
// Reflection Bounces settings are optional keys, omitted at their defaults, snapped when out of range
TEST(StreamLightingTest, IndirectAndProbeSettingsRoundTrip) {
    Scene plain;
    const YAML::Node defaults = Stream::encodeScene(&plain);
    for (const char* key : {"bakeIndirect", "bakeIndirectBounces", "bakeSkySamples", "bakeIndirectResolution", "bakeLightProbes",
                            "bakeProbeSpacing", "bakeMaxProbes", "bakeReflectionBounces"}) {
        EXPECT_FALSE(defaults[key]) << key << " is written at its default";
    }
    Scene scene;
    scene.setBakeIndirect(true);
    scene.setBakeIndirectBounces(3);
    scene.setBakeSkySamples(512);
    scene.setBakeIndirectResolution(2.5f);
    scene.setBakeLightProbes((int)LightProbeBakeMode::AUTO);
    scene.setBakeProbeSpacing(3.0f);
    scene.setBakeMaxProbes(1000);
    scene.setBakeReflectionBounces(2);
    const YAML::Node node = Stream::encodeScene(&scene);
    EXPECT_EQ(node["bakeLightProbes"].as<std::string>(), "auto");
    Scene read;
    Stream::decodeScene(&read, YAML::Load(dumpScene(&scene)));
    EXPECT_TRUE(read.getBakeIndirect());
    EXPECT_EQ(read.getBakeIndirectBounces(), 3);
    EXPECT_EQ(read.getBakeSkySamples(), 512);
    EXPECT_FLOAT_EQ(read.getBakeIndirectResolution(), 2.5f);
    EXPECT_EQ(read.getBakeLightProbes(), (int)LightProbeBakeMode::AUTO);
    EXPECT_FLOAT_EQ(read.getBakeProbeSpacing(), 3.0f);
    EXPECT_EQ(read.getBakeMaxProbes(), 1000);
    EXPECT_EQ(read.getBakeReflectionBounces(), 2);
    EXPECT_EQ(dumpScene(&read), dumpScene(&scene));

    YAML::Node edited = YAML::Load(dumpScene(&scene));
    edited["bakeIndirectBounces"] = 9;
    edited["bakeSkySamples"] = 2;
    edited["bakeLightProbes"] = "sometimes";
    Stream::decodeScene(&read, edited);
    EXPECT_EQ(read.getBakeIndirectBounces(), 4);
    EXPECT_EQ(read.getBakeSkySamples(), 16);
    EXPECT_EQ(read.getBakeLightProbes(), (int)LightProbeBakeMode::OFF) << "an unknown name reads as off";

    EXPECT_FALSE(Catalog::getScenePropertyDefault<bool>("bake_indirect"));
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_indirect_bounces"), 2);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_sky_samples"), 128);
    EXPECT_EQ(Catalog::getScenePropertyDefault<float>("bake_indirect_resolution"), 4.0f);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_light_probes"), 0);
    EXPECT_EQ(Catalog::getScenePropertyDefault<float>("bake_probe_spacing"), 2.0f);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_max_probes"), 2048);
    EXPECT_EQ(Catalog::getScenePropertyDefault<int>("bake_reflection_bounces"), 1);
}

// R16, R2, R22, R11 (AC1): a mesh's Light Probes, a material's Emission Global Illumination, a Baked
// Reflection Probe and a Light Probe Group are written away from their defaults and read back
TEST(StreamLightingTest, ProbeAndEmissionFieldsRoundTrip) {
    Scene scene;
    const Entity mesh = scene.createEntity();
    scene.addComponent<Transform>(mesh, Transform());
    scene.addComponent<MeshComponent>(mesh, MeshComponent());
    const Entity plain = scene.createEntity();
    scene.addComponent<Transform>(plain, Transform());
    scene.addComponent<MeshComponent>(plain, MeshComponent());
    const Entity probe = scene.createEntity();
    scene.addComponent<Transform>(probe, Transform());
    ReflectionProbeComponent baked;
    baked.mode = ReflectionProbeMode::BAKED;
    scene.addComponent<ReflectionProbeComponent>(probe, baked);
    const Entity group = scene.createEntity();
    scene.addComponent<Transform>(group, Transform());
    LightProbeGroupComponent box;
    box.size = Vector3(6, 3, 8);
    box.spacing = 0.75f;
    scene.addComponent<LightProbeGroupComponent>(group, box);
    MeshComponent& m = scene.getComponent<MeshComponent>(mesh);
    m.numSubmeshes = 1;
    scene.getComponent<MeshComponent>(plain).numSubmeshes = 1;
    m.lightProbeUsage = LightProbeUsage::OFF;
    m.submeshes[0].material.emissionGI = MaterialEmissionGI::NONE;

    std::string text;
    YAML::Node entities(YAML::NodeType::Sequence);
    for (Entity entity : {mesh, plain, probe, group}){
        const YAML::Node node = Stream::encodeEntity(entity, &scene);
        text += YAML::Dump(node) + "\n";
        entities.push_back(node);
    }
    EXPECT_NE(text.find("lightProbeUsage: off"), std::string::npos) << text;
    EXPECT_NE(text.find("emissionGI: none"), std::string::npos);
    EXPECT_NE(text.find("mode: baked"), std::string::npos);
    EXPECT_NE(text.find("lightprobegroup"), std::string::npos);
    // the defaults leave no key: one mesh wrote each once
    EXPECT_EQ(text.find("lightProbeUsage"), text.rfind("lightProbeUsage"));
    EXPECT_EQ(text.find("emissionGI"), text.rfind("emissionGI"));

    Scene read;
    for (const YAML::Node& node : entities) Stream::decodeEntity(YAML::Load(YAML::Dump(node)), &read);
    auto meshes = read.getComponentArray<MeshComponent>();
    int off = 0, none = 0;
    for (size_t i = 0; i < meshes->size(); i++) {
        off += meshes->getComponentFromIndex(i).lightProbeUsage == LightProbeUsage::OFF ? 1 : 0;
        none += meshes->getComponentFromIndex(i).submeshes[0].material.emissionGI == MaterialEmissionGI::NONE ? 1 : 0;
    }
    EXPECT_EQ(off, 1);
    EXPECT_EQ(none, 1);
    auto probes = read.getComponentArray<ReflectionProbeComponent>();
    ASSERT_EQ(probes->size(), 1u);
    EXPECT_EQ(probes->getComponentFromIndex(0).mode, ReflectionProbeMode::BAKED);
    auto groups = read.getComponentArray<LightProbeGroupComponent>();
    ASSERT_EQ(groups->size(), 1u);
    EXPECT_EQ(groups->getComponentFromIndex(0).size, Vector3(6, 3, 8));
    EXPECT_FLOAT_EQ(groups->getComponentFromIndex(0).spacing, 0.75f);
}

}  // namespace StreamLightingSettingsTest_cpp
