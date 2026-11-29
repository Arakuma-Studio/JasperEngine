// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// docs/specs/S104-baked-dynamic-lighting.md R82, R83 (AC24): the scene's baked lighting reference
// and bake settings in a scene file, written only away from their defaults, with no version bump,
// and edited through the scene property command (undoable)

#include "Catalog.h"
#include "Project.h"
#include "Scene.h"
#include "Stream.h"
#include "command/type/ScenePropertyCmd.h"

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
        EXPECT_FALSE(node["scene"][key]) << key << " is written at its default";
    }
}

TEST(StreamLightingTest, SceneSettingsRoundTrip) {
    Scene scene;
    setEverySetting(scene);
    const YAML::Node node = Stream::encodeScene(&scene);
    EXPECT_EQ(node["scene"]["bakedLighting"].as<std::string>(), "Levels/Main/LightBake-Main.lightbake");
    EXPECT_EQ(node["scene"]["bakedLightingGuid"].as<std::string>(), kBakeGuid.str());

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
    edited["scene"]["bakeMaxAtlasSize"] = 3000;
    edited["scene"]["bakeTexelsPerMeter"] = 900;
    Stream::decodeScene(&read, edited);
    EXPECT_EQ(read.getBakeMaxAtlasSize(), 2048);
    EXPECT_FLOAT_EQ(read.getBakeTexelsPerMeter(), 256.0f);
}

// R82: a scene saved before S104 has none of the keys: it loads at the defaults, even into a scene
// that held other values (Play's restore reuses one), and saves back as it was
TEST(StreamLightingTest, OldSceneLoadsUnchanged) {
    Scene plain;
    const std::string before = dumpScene(&plain);
    EXPECT_EQ(YAML::Dump(YAML::Load(before)["scene"]).find("bake"), std::string::npos);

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

}  // namespace StreamLightingSettingsTest_cpp
