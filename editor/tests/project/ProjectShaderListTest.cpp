// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A closed scene's shader keys computed from its file (docs/specs/S64-shader-lists.md). These
// binaries start the engine without a graphics device, so a read that asked for one would not get
// through: that is R2's "without GPU work". The consumers, an export among them, are compared in
// tools/mcp/tests/test_shader_lists.py.

#include <gtest/gtest.h>

#include "Out.h"
#include "Project.h"
#include "Scene.h"
#include "Stream.h"
#include "StreamMigrations.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "device/DeviceSettings.h"
#include "device/PlatformDefaults.h"
#include "device/QualityResolver.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/Terrain.h"
#include "player/PlayerConfig.h"
#include "player/PlayerModules.h"
#include "players/PlayerRuntimes.h"
#include "pool/ShaderPool.h"
#include "render/LightingTiers.h"
#include "render/SceneRender.h"
#include "render/SSAOVariants.h"
#include "render/shadow/ShadowTiers.h"
#include "serialization/CookedScene.h"
#include "shader/ShaderBuildTypes.h"
#include "shader/ShaderSourceOverrides.h"
#include "shader/ShaderVariantCollector.h"
#include "shader/ShaderVariantCompiler.h"
#include "shader/ShaderWarmup.h"
#include "terrain/TerrainQuality.h"
#include "util/Sha256.h"

#include "support/EditorTestSupport.h"
#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"
#include "project/ProjectCook.h"
#include "project/ProjectPrefabs.h"
#include "project/ProjectSettings.h"
#include "project/ProjectShaders.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace ProjectShaderListTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    void projectShaderListWriteText(const fs::path& path, const std::string& text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
    }

    // A scene as a file holds it, with no saved shader keys
    std::string sceneText(int id, const std::string& name, const std::string& marker = {}) {
        return "id: " + std::to_string(id) + "\nname: " + name + "\nsceneType: scene_2d\nscene:\n  backgroundColor: [0.1, 0.2, 0.3, 1]\n"
               "entities:\n  - type: Entity\n    entity: 1001\n    name: Marker\n    components:\n      transform:\n"
               "        position: [0, 0, 0]\n        scale: [1, 1, 1]\n        rotation: [1, 0, 0, 0]\n" + marker;
    }

    class ProjectShaderList : public ::testing::Test {
    protected:
        jasperengine::test::TestTempDir dir{"shader-list"};
        Project project;

        static void SetUpTestSuite() {
            editor::test::ensureEngine();
        }

        void SetUp() override {
            fs::create_directories(dir.path() / "assets");
            fs::create_directories(dir.path() / "scripts");
            projectShaderListWriteText(dir.path() / "Open.scene", sceneText(11, "Open"));
            projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed"));
            projectShaderListWriteText(dir.path() / "project.yaml",
                      "name: Lists\nassetsDir: assets\nluaDir: scripts\nscenes:\n  - filepath: Open.scene\n  - filepath: Closed.scene\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path(), false));
        }

        // a shadow tier of the project, with the engine's (which a test process keeps) put back
        struct TierScope {
            Project& project;
            int platform;
            ShadowTier before;
            TierScope(Project& project, Platform platform, ShadowTier tier)
                : project(project), platform(static_cast<int>(platform)), before(project.settings().getShadowTier(this->platform)) {
                project.settings().setShadowTier(this->platform, tier);
            }
            ~TierScope() { project.settings().setShadowTier(platform, before); }
        };

        const SceneProject* closedScene() {
            for (const SceneProject& scene : project.getScenes()) {
                if (scene.name == "Closed") return &scene;
            }
            return nullptr;
        }

        // the closed scene with a terrain of its own Quality; more layers than the cap keeps: High's
        // key is the one with the layer limit
        void writeClosedTerrain(TerrainQualitySetting quality) {
            Scene source;
            YAML::Node scene = YAML::Load(sceneText(12, "Closed"));
            scene["sceneType"] = "scene_3d";
            scene["entities"].push_back(terrainNode(source, quality));
            projectShaderListWriteText(dir.path() / "Closed.scene", YAML::Dump(scene) + "\n");
        }

        static YAML::Node terrainNode(Scene& source, TerrainQualitySetting quality) {
            Terrain terrain(&source);
            TerrainComponent& component = source.getComponent<TerrainComponent>(terrain.getEntity());
            component.heightMap.setPath("height.png");
            component.limitLayersPerPixel = true;
            component.surfaceLayers.resize(5);
            component.quality = quality;
            return Stream::encodeEntity(terrain.getEntity(), &source);
        }

        // which tiers' terrain programs the closed scene's keys hold
        std::set<std::string> closedTerrainTiers() {
            std::set<std::string> found;
            for (ShaderKey key : closedScene()->shaderKeys) {
                if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH || ShaderPool::getCustomIdFromKey(key) == 0) continue;
                const std::string name = ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key));
                if (name.find("TERRAIN_QUALITY_LOW") != std::string::npos) found.insert("low");
                if (name.find("TERRAIN_QUALITY_MEDIUM") != std::string::npos) found.insert("medium");
                if (name.find("TERRAIN_LAYER_LIMIT") != std::string::npos) found.insert("high");
            }
            return found;
        }
    };

    // Closed scenes a list reads one at a time, as Play's start does so the editor keeps drawing
    class ProjectShaderListPumped : public ProjectShaderList {
    protected:
        static constexpr size_t closedCount = 6;

        struct Pumped {
            size_t hashed = 0;
            size_t read = 0;
        };

        void SetUp() override {
            fs::create_directories(dir.path() / "assets");
            fs::create_directories(dir.path() / "scripts");
            projectShaderListWriteText(dir.path() / "Open.scene", sceneText(11, "Open"));
            std::string listed = "name: Pumped\nassetsDir: assets\nluaDir: scripts\nscenes:\n  - filepath: Open.scene\n";
            for (size_t i = 0; i < closedCount; ++i) {
                const std::string name = "Closed" + std::to_string(i);
                projectShaderListWriteText(dir.path() / (name + ".scene"), sceneText(20 + static_cast<int>(i), name));
                listed += "  - filepath: " + name + ".scene\n";
            }
            projectShaderListWriteText(dir.path() / "project.yaml", listed);
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path(), false));
        }

        Pumped pumpOneAtATime() {
            Pumped total;
            ShaderListLimit oneScene;
            oneScene.maxScenes = 1;
            for (size_t pass = 0; pass <= closedCount + 1; ++pass) {
                const ShaderListStatus status = project.shaders().refreshClosedSceneShaderKeys(oneScene);
                total.hashed += status.filesHashed;
                total.read += status.scenesRead;
                if (status.complete()) return total;
            }
            ADD_FAILURE() << "the list never completed";
            return total;
        }

        const SceneProject* sceneNamed(const std::string& name) {
            for (const SceneProject& scene : project.getScenes()) {
                if (scene.name == name) return &scene;
            }
            return nullptr;
        }
    };

}

TEST_F(ProjectShaderList, ReadsClosedScenesWithoutADevice) {
    const SceneProject* closed = closedScene();
    ASSERT_NE(closed, nullptr);
    ASSERT_EQ(closed->scene, nullptr) << "only the first scene opens";
    ASSERT_TRUE(closed->shaderKeys.empty()) << "its file saved none";

    const ShaderListStatus status = project.shaders().refreshClosedSceneShaderKeys();
    EXPECT_TRUE(status.complete());
    EXPECT_TRUE(status.unreadableScenes.empty());
    EXPECT_EQ(status.scenesRead, 1u);
    // every scene presents through the blit
    EXPECT_EQ(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::BLIT, 0)), 1u);
    EXPECT_EQ(closed->scene, nullptr) << "and it stays closed";
}

TEST_F(ProjectShaderList, AnUnchangedFileIsNotReadAgain) {
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);

    // new bytes: read; a new stamp with the same bytes is the same file
    projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed", "# changed\n"));
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    fs::last_write_time(dir.path() / "Closed.scene", fs::last_write_time(dir.path() / "Closed.scene") + std::chrono::hours(1));
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);
}

// Each pass hashed every file not read yet, so a project's first Play hashed its closed scenes
// N(N+1)/2 times: 39 of the 63 s that 100 closed scenes of 900 KB took (#1418)
TEST_F(ProjectShaderListPumped, ASceneAtATimeHashesEachFileOnce) {
    const Pumped cold = pumpOneAtATime();
    EXPECT_EQ(cold.read, closedCount);
    EXPECT_EQ(cold.hashed, closedCount) << "each file hashed once, not again on every pass";

    const Pumped unchanged = pumpOneAtATime();
    EXPECT_EQ(unchanged.read, 0u);
    EXPECT_EQ(unchanged.hashed, 0u);

    const ShaderKey publish = ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::PUBLISH);
    const SceneProject* edited = sceneNamed("Closed3");
    ASSERT_NE(edited, nullptr);
    ASSERT_FALSE(edited->shaderKeys.empty());
    EXPECT_FALSE(edited->shaderKeys.count(publish));
    std::string scene = sceneText(23, "Closed3");
    scene.insert(scene.find("entities:"), "  ssaoEnabled: true\n  ssaoMethod: cortao\n  ssaoQuality: high\n  ssaoBentNormals: true\n");
    projectShaderListWriteText(dir.path() / "Closed3.scene", scene);

    const Pumped afterEdit = pumpOneAtATime();
    EXPECT_EQ(afterEdit.hashed, 1u) << "the edited file alone";
    EXPECT_EQ(afterEdit.read, 1u) << "the edited scene alone";
    EXPECT_TRUE(edited->shaderKeys.count(publish)) << "its new content's keys";
    for (size_t i = 0; i < closedCount; ++i) {
        const SceneProject* other = sceneNamed("Closed" + std::to_string(i));
        ASSERT_NE(other, nullptr);
        EXPECT_EQ(other->scene, nullptr);
        if (other != edited) {
            EXPECT_FALSE(other->shaderKeys.count(publish)) << other->name;
        }
    }
}

// A terrain's variants are one per tier the build ships (T3 R34): a closed scene's are read again
// when the project's Terrain Quality or Ship All Tiers changes, not kept from the last read
TEST_F(ProjectShaderList, AClosedTerrainFollowsTheShippedTiers) {
    writeClosedTerrain(TerrainQualitySetting::AUTO);
    terraincore::TerrainQuality original[terraincore::TerrainQualitySettings::PLATFORM_COUNT];
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        original[platform] = project.settings().getTerrainQualityTier(platform);
        project.settings().setTerrainQualityTier(platform, terraincore::TerrainQuality::HIGH);
    }

    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    EXPECT_EQ(closedTerrainTiers(), (std::set<std::string>{"high"})) << "every platform at High";

    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        project.settings().setTerrainQualityTier(platform, terraincore::TerrainQuality::LOW);
    }
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u) << "the tiers changed";
    EXPECT_EQ(closedTerrainTiers(), (std::set<std::string>{"low"})) << "every platform at Low";
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);

    project.settings().setShipAllTerrainTiers(true);
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u) << "Ship All Tiers";
    EXPECT_EQ(closedTerrainTiers(), (std::set<std::string>{"high", "medium", "low"}));

    project.settings().setShipAllTerrainTiers(false);
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        project.settings().setTerrainQualityTier(platform, original[platform]);
    }
    EXPECT_EQ(closedScene()->scene, nullptr);
}

// A Terrain's own Quality ships its tier whether its scene is open or closed, and so does that of a
// prefab a script can spawn: a tier left out is drawn at another one
TEST_F(ProjectShaderList, AClosedTerrainsOwnQualityShipsItsTier) {
    using terraincore::TerrainQuality;
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        project.settings().setTerrainQualityTier(platform, TerrainQuality::HIGH);
    }
    const uint32_t high = terraincore::terrainQualityBit(TerrainQuality::HIGH);
    const uint32_t medium = terraincore::terrainQualityBit(TerrainQuality::MEDIUM);
    const uint32_t low = terraincore::terrainQualityBit(TerrainQuality::LOW);

    writeClosedTerrain(TerrainQualitySetting::LOW);
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().unreadableScenes.empty());
    EXPECT_EQ(project.cook().getShippedTerrainTiers(), high | low);
    EXPECT_EQ(closedTerrainTiers(), (std::set<std::string>{"high", "low"}));
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u) << "read once";

    writeClosedTerrain(TerrainQualitySetting::AUTO);
    project.shaders().refreshClosedSceneShaderKeys();
    EXPECT_EQ(project.cook().getShippedTerrainTiers(), high) << "its file asks for no tier now";
    EXPECT_EQ(closedTerrainTiers(), (std::set<std::string>{"high"}));

    {
        Scene source;
        YAML::Node prefab = YAML::Load("type: Prefab\nversion: 11\nguid: 5f0a6c1e2d3b4a59876e5d4c3b2a1913\nnextEntity: 2002\nroot: 2001\nmembers: []\n");
        YAML::Node member = terrainNode(source, TerrainQualitySetting::MEDIUM);
        member["entity"] = 2001;
        prefab["members"].push_back(member);
        fs::create_directories(dir.path() / "prefabs");
        projectShaderListWriteText(dir.path() / "prefabs" / "Land.prefab", YAML::Dump(prefab) + "\n");
    }
    project.prefabs().setStandalonePrefabs({"prefabs/Land.prefab"});
    EXPECT_EQ(project.shaders().prefabTerrainTiers(), medium);
    project.shaders().refreshClosedSceneShaderKeys();
    EXPECT_EQ(closedTerrainTiers(), (std::set<std::string>{"high", "medium"}));
    project.cook().beginTerrainExport({}, project.shaders().prefabTerrainTiers());
    EXPECT_EQ(project.cook().getGeneratedTerrainTiers(), high | medium) << "what game.json ships";
    project.cook().endTerrainExport();
}

// Shader Cost draws an earlier version of a fork in the open scenes for some frames, under the fork's own name. A list
// made then is the files' all the same: it is cached under the scene's hash, and an export would lack the variants
TEST_F(ProjectShaderList, AVersionUnderComparisonIsInNoList) {
    fs::create_directories(dir.path() / "assets" / "shaders");
    projectShaderListWriteText(dir.path() / "assets" / "shaders" / "Rock.vert", "#version 450\nvoid main() {}\n");
    projectShaderListWriteText(dir.path() / "assets" / "shaders" / "Rock.frag",
                               "#version 450\n// @shader mesh\n// @feature RIM \"Rim\" default=on\nvoid main() {}\n");
    {
        Scene source;
        Primitive box(&source);
        box.createBox(1, 1, 1);
        box.setCustomShader("shaders/Rock");
        YAML::Node scene = YAML::Load(sceneText(12, "Closed"));
        scene["sceneType"] = "scene_3d";
        scene["entities"].push_back(Stream::encodeEntity(box.getEntity(), &source));
        projectShaderListWriteText(dir.path() / "Closed.scene", YAML::Dump(scene) + "\n");
    }
    auto earlier = std::make_shared<ShaderSourceOverride>();
    earlier->files = {{"shaders/Rock.vert", "#version 450\nvoid main() {}\n"}, {"shaders/Rock.frag", "#version 450\n// @shader mesh\nvoid main() {}\n"}};
    ShaderSourceOverrides::set("shaders/Rock", earlier);
    project.shaders().invalidateCustomShaders();
    const ShaderListStatus status = project.shaders().refreshClosedSceneShaderKeys();
    const std::set<ShaderKey> during = closedScene()->shaderKeys;
    Exporter exporter;
    const std::set<ShaderKey> exported = ExporterTestAccess::resolveShaderKeys(exporter, &project);
    ShaderSourceOverrides::set("shaders/Rock", nullptr);
    project.shaders().invalidateCustomShaders();

    ASSERT_EQ(status.scenesRead, 1u);
    const auto drawsRim = [](const std::set<ShaderKey>& keys) {
        for (ShaderKey key : keys) {
            const uint16_t custom = ShaderPool::getCustomIdFromKey(key);
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH && custom != 0 &&
                    ShaderPool::getCustomShaderName(custom).find("shaders/Rock#") == 0 &&
                    ShaderPool::getCustomShaderName(custom).find("RIM") != std::string::npos) return true;
        }
        return false;
    };
    EXPECT_TRUE(drawsRim(during)) << "the variant the files ask for";
    EXPECT_TRUE(drawsRim(exported)) << "in a build too";
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);
    EXPECT_EQ(closedScene()->shaderKeys, during) << "what is kept is right";
}

TEST_F(ProjectShaderList, WhatTheKeysAlsoReadCountsAsAChange) {
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    // a script can reach other variants (ProjectShaders::scriptsMention)
    projectShaderListWriteText(dir.path() / "scripts" / "game.lua", "scene.postProcessing = true\n");
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);
    // a Visual Effect's variants (VFX R56), and its bake: a current one ships the Baked quad's,
    // and baking writes only the index beside the unchanged .vfx
    projectShaderListWriteText(dir.path() / "assets" / "burst.vfx", "{}\n");
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    projectShaderListWriteText(dir.path() / "assets" / "burst.vfxbake.json", "{}\n");
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u) << "a new bake index is a change";
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);
}

// S48: a game whose scripts play a screen transition ships the transition's program
TEST_F(ProjectShaderList, AScriptNamingATransitionAddsItsProgram) {
    const ShaderKey transition = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::TRANSITION, 0));
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());
    std::set<ShaderKey> keys;
    project.shaders().collectBuildShaderKeys(keys);
    EXPECT_EQ(project.shaders().finishBuildShaderKeys(keys, {}, {}).count(transition), 0u) << "no script names one";

    projectShaderListWriteText(dir.path() / "scripts" / "game.lua", "Transition.play('iris', 0.5)\n");
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());
    keys.clear();
    project.shaders().collectBuildShaderKeys(keys);
    EXPECT_EQ(project.shaders().finishBuildShaderKeys(keys, {}, {}).count(transition), 1u) << "the script names one: its program ships";
}

// The High shadow filters ('Shq') of a phone's or the web's build, whose platforms default to Low and
// Medium: a closed scene of Quality High ships them (red before: they were left out, and a game with
// no shader compiler drew Medium), and game.json tells the game they are there. Quality Auto, the
// platform's tier, ships none, as before.
TEST_F(ProjectShaderList, ASceneOfHighShadowsShipsTheirFiltersForEveryPlatform) {
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);   // Puc, Shw, Nor
    const std::set<ShaderKey> keys = {ShaderPool::getShaderKey(ShaderType::MESH, lit),
                                      ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getShadowsHQProperty())};
    const auto shipped = [&](const std::string& quality, player::PlayerConfig& game) {
        std::string scene = sceneText(12, "Closed");
        scene.insert(scene.find("entities:"), "  shadowQuality: " + quality + "\n");
        projectShaderListWriteText(dir.path() / "Closed.scene", scene);
        Exporter exporter;
        std::string error;
        EXPECT_TRUE(ExporterTestAccess::cookShaders(exporter, &project, dir / ("build-" + quality), {ShaderBackend::GLES3}, keys, game, error)) << error;
        std::set<std::string> names;
        std::error_code ec;
        for (const fs::directory_entry& entry : fs::directory_iterator(dir / ("build-" + quality) / "shaders", ec)) {
            if (entry.path().extension() == ".sdat") names.insert(entry.path().stem().string());
        }
        return names;
    };
    const std::string plain = "mesh_PucShwNor_glsl300es", filters = "mesh_PucShwNorShq_glsl300es";

    player::PlayerConfig automatic;
    EXPECT_EQ(shipped("auto", automatic), std::set<std::string>{plain});
    EXPECT_FALSE(automatic.toJson().contains("highShadowFilters")) << "an Auto project's game.json stays as it was";

    player::PlayerConfig high;
    EXPECT_EQ(shipped("high", high), (std::set<std::string>{plain, filters}));
    EXPECT_TRUE(high.highShadowFilters);
}

// A project whose platforms all stay below High, as a new one does, lists no High variants: no build has them
// (red before: get_build_info and generate_shaders named variants no export shipped). One platform of High or
// a script that asks brings them back
TEST_F(ProjectShaderList, HighShadowVariantsAreListedWhereABuildCanDrawThem) {
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);   // Puc, Shw, Nor
    const ShaderKey general = ShaderPool::getShaderKey(ShaderType::MESH, lit);
    const ShaderKey high = ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getShadowsHQProperty());
    const auto lists = [&] {
        const std::set<ShaderKey> keys = project.shaders().finishBuildShaderKeys({general, high}, {}, {});
        EXPECT_TRUE(keys.count(general));
        return keys.count(high) > 0;
    };
    EXPECT_TRUE(lists()) << "a desktop's tier is High";
    const TierScope windows(project, Platform::Windows, ShadowTier::MEDIUM), linuxTier(project, Platform::Linux, ShadowTier::MEDIUM),
        macOS(project, Platform::MacOS, ShadowTier::MEDIUM);
    EXPECT_FALSE(lists());
    {
        const TierScope web(project, Platform::Web, ShadowTier::HIGH);
        EXPECT_TRUE(lists());
    }
    projectShaderListWriteText(dir.path() / "scripts" / "game.lua", "self.scene.shadowQuality = ShadowQuality.HIGH\n");
    project.shaders().refreshClosedSceneShaderKeys();
    EXPECT_TRUE(lists());
}

// The variants of a build are its settings': a Build Profile's own Shadow Tier, Light Mode, Device Tiers and
// Terrain Quality, which game.json has (red before: the open project's were asked, so a profile of High shadows
// drew Medium and one of Tiled lights had no variant for them). The project is as it was afterwards
TEST_F(ProjectShaderList, ABuildProfilesSettingsDecideItsVariants) {
    const int linuxPlatform = static_cast<int>(Platform::Linux);
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);   // Puc, Shw, Nor
    // every desktop's: the GL 4.1 shaders of a build serve them all
    const TierScope medium(project, Platform::Linux, ShadowTier::MEDIUM), windows(project, Platform::Windows, ShadowTier::MEDIUM),
        macOS(project, Platform::MacOS, ShadowTier::MEDIUM);
    const LightMode mode = LightingTiers::getLightMode();
    project.settings().setLightMode(LightMode::PER_OBJECT);

    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(project);
    profile->settings().setShadowTier(linuxPlatform, ShadowTier::HIGH);
    profile->settings().setLightMode(LightMode::TILED);
    profile->settings().setDeviceSettings(DeviceSettings::recommended());
    profile->settings().setTerrainQualityTier(linuxPlatform, terraincore::TerrainQuality::LOW);

    const ShaderKey sun = ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getDirectionalOnlyProperty());
    const ShaderKey tiled = ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS));
    const std::set<ShaderKey> keys = {ShaderPool::getShaderKey(ShaderType::MESH, lit), ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getShadowsHQProperty())};
    struct Build {
        bool highFilters, tiledLights;
        uint32_t terrain;
    };
    const auto build = [&](Project* settings, const std::string& out) {
        player::PlayerConfig game;
        std::string error;
        Exporter shaders;
        EXPECT_TRUE(ExporterTestAccess::cookShaders(shaders, &project, dir / out, {ShaderBackend::GLCore}, keys, game, error, BuildPlatform::Linux, settings)) << error;
        EXPECT_EQ(game.shadowTiers[linuxPlatform], (settings ? settings : &project)->settings().getShadowTier(linuxPlatform));
        Exporter lists;
        const std::set<ShaderKey> listed = ExporterTestAccess::resolveShaderKeys(lists, &project, settings, {sun});
        EXPECT_EQ(project.settings().getLightMode(), LightMode::PER_OBJECT);
        EXPECT_EQ(LightingTiers::getLightMode(), LightMode::PER_OBJECT);
        EXPECT_EQ(project.settings().getShadowTier(linuxPlatform), ShadowTier::MEDIUM);
        EXPECT_EQ(ShadowTiers::getPlatformTier(linuxPlatform), ShadowTier::MEDIUM);
        EXPECT_TRUE(QualityResolver::getSettings() == project.settings().getDeviceSettings());
        return Build{fs::exists(dir / out / "shaders" / "mesh_PucShwNorShq_glsl410.sdat"), listed.count(tiled) > 0, game.terrainShippedTiers};
    };
    const Build own = build(nullptr, "build-project"), profiled = build(profile.get(), "build-profile");
    EXPECT_FALSE(own.highFilters);
    EXPECT_TRUE(profiled.highFilters);
    EXPECT_FALSE(own.tiledLights);
    EXPECT_TRUE(profiled.tiledLights);
    EXPECT_EQ(own.terrain, terraincore::terrainQualityBit(terraincore::TerrainQuality::HIGH));
    EXPECT_EQ(profiled.terrain, terraincore::terrainQualityBit(terraincore::TerrainQuality::LOW));
    project.settings().setLightMode(mode);
}

// The list a Build Profile's export read from a scene stays the export's: the project's own is what the editor shows,
// stores under the scene's hash and ships next
TEST_F(ProjectShaderList, ABuildProfilesListIsNotKept) {
    {
        Scene source;
        Primitive box(&source);
        box.createBox(1, 1, 1);
        Light lamp(&source);
        lamp.setType(LightType::POINT);
        YAML::Node scene = YAML::Load(sceneText(12, "Closed"));
        scene["sceneType"] = "scene_3d";
        for (const Entity entity : {box.getEntity(), lamp.getEntity()}) scene["entities"].push_back(Stream::encodeEntity(entity, &source));
        projectShaderListWriteText(dir.path() / "Closed.scene", YAML::Dump(scene) + "\n");
    }
    const LightMode mode = LightingTiers::getLightMode();
    project.settings().setLightMode(LightMode::PER_OBJECT);
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(project);
    profile->settings().setLightMode(LightMode::TILED);
    const auto tiled = [](const std::set<ShaderKey>& keys) {
        return std::any_of(keys.begin(), keys.end(), [](const ShaderKey& key) {
            return ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH &&
                   (key.properties & ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS));
        });
    };
    const auto build = [&](Project* settings, const std::string& out) {
        Exporter exporter;
        ExporterTestAccess::compiledModules(exporter, &project, dir / out, ExportMode::Desktop, settings);
        return tiled(ExporterTestAccess::shaderKeys(exporter));
    };
    EXPECT_TRUE(build(profile.get(), "build-profile"));
    EXPECT_FALSE(tiled(closedScene()->shaderKeys));
    EXPECT_FALSE(build(&project, "build-project"));
    project.settings().setLightMode(mode);
}

// What only Play recorded (a material a script swaps in) has the features of the computer it was played on.
// A phone draws the same object without some of them, and a build without the runtime compiler shows nothing
// for a variant it lacks: the list has those forms too
TEST_F(ProjectShaderList, AVariantOnlyPlayRecordedShipsForLowerTiersToo) {
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);   // Puc, Shw, Nor
    const uint64_t filters = ShaderPool::getShadowsHQProperty(), ssao = shaderPropertyBit(21);
    const uint64_t tiles = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS);
    const uint64_t contact = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::CONTACT_SHADOWS);
    const uint64_t low = ShaderPool::getShadowsLowProperty();   // the Low shadow tier's own variant, beside each general one
    const auto mesh = [](uint64_t properties) { return ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::MESH, properties)); };
    std::set<ShaderKey> onlyPlayed;
    const auto listed = [&](uint64_t recorded, const std::set<ShaderKey>& sceneKeys = {}) {
        projectShaderListWriteText(project.shaders().getShaderWarmupPath(),
                                   R"({"version": 1, "family": "gl", "shaders": [{"key": ")" +
                                       ShaderPool::getShaderKeyText(ShaderPool::getStorageKey(mesh(recorded))) + R"(", "custom": ""}], "pipelines": []})");
        onlyPlayed.clear();
        std::set<ShaderKey> keys = project.shaders().finishBuildShaderKeys(sceneKeys, {}, {}, nullptr, &onlyPlayed);
        std::erase_if(keys, [](const ShaderKey& key) { return ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH; });
        return keys;
    };

    const LightMode mode = LightingTiers::getLightMode();
    LightingTiers::setLightMode(LightMode::AUTOMATIC);
    EXPECT_EQ(listed(lit | filters | tiles | contact | ssao),
              (std::set<ShaderKey>{mesh(lit | filters | tiles | contact | ssao), mesh(lit | tiles | contact | ssao), mesh(lit | filters | ssao), mesh(lit | ssao),
                                   mesh(lit | filters | tiles | contact), mesh(lit | tiles | contact), mesh(lit | filters), mesh(lit),
                                   mesh(lit | low | tiles | contact | ssao), mesh(lit | low | ssao), mesh(lit | low | tiles | contact), mesh(lit | low)}));
    EXPECT_EQ(onlyPlayed, std::set<ShaderKey>{mesh(lit | filters | tiles | contact | ssao)}) << "the added forms are not what Play drew";
    EXPECT_EQ(listed(lit | filters, {mesh(lit | filters)}), std::set<ShaderKey>{mesh(lit | filters)}) << "a scene's own are collected under every tier";
    LightingTiers::setLightMode(LightMode::TILED);
    EXPECT_EQ(listed(lit | tiles), (std::set<ShaderKey>{mesh(lit | tiles), mesh(lit | low | tiles)})) << "every tier draws from tiles";
    LightingTiers::setLightMode(mode);

    // a phone at the Low tier draws its own form, and a build for it ships that one alone; with a
    // scene that asks for Medium it ships the general form beside it
    const std::set<ShaderKey> phone = listed(lit | filters);
    const auto shipped = [&](const std::string& quality) {
        std::string scene = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Scene)) + "\n" + sceneText(12, "Closed");
        scene.insert(scene.find("entities:"), "  shadowQuality: " + quality + "\n");
        projectShaderListWriteText(dir.path() / "Closed.scene", scene);
        Exporter exporter;
        player::PlayerConfig game;
        std::string error;
        const fs::path out = dir / ("phone-" + quality);
        EXPECT_TRUE(ExporterTestAccess::cookShaders(exporter, &project, out, {ShaderBackend::GLES3}, phone, game, error, BuildPlatform::Android)) << error;
        std::set<std::string> names;
        std::error_code ec;
        for (const fs::directory_entry& entry : fs::directory_iterator(out / "shaders", ec)) {
            if (entry.path().extension() == ".sdat") names.insert(entry.path().stem().string());
        }
        return names;
    };
    EXPECT_EQ(shipped("auto"), std::set<std::string>{"mesh_PucShwNorLim_glsl300es"});
    EXPECT_EQ(shipped("medium"), (std::set<std::string>{"mesh_PucShwNorLim_glsl300es", "mesh_PucShwNor_glsl300es"}));
}

// Build right after Stop: the open scene may still be loaded with such a variant (a light a script added keeps
// its form in use), so the recorded list names nothing the scene's own keys lack
TEST_F(ProjectShaderList, AVariantOnlyTheOpenSceneDrewShipsForLowerTiersToo) {
    SceneProject* open = project.getScene(project.getSelectedSceneId());
    ASSERT_NE(open, nullptr);
    ASSERT_NE(open->scene, nullptr);
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);   // Puc, Shw, Nor
    const ShaderKey drew = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getShadowsHQProperty()));
    const ShaderKey general = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::MESH, lit));
    std::set<ShaderKey> own;
    project.shaders().collectBuildShaderKeys(own);
    ASSERT_EQ(own.count(general), 0u);

    const Entity entity = open->scene->createUserEntity();
    MeshComponent mesh;
    mesh.numSubmeshes = 1;
    mesh.loaded = true;
    mesh.submeshes[0].shaderProperties = drew.properties;
    open->scene->addComponent<MeshComponent>(entity, mesh);
    open->entities.push_back(entity);

    std::set<ShaderKey> keys, onlyDrawn;
    project.shaders().collectBuildShaderKeys(keys, nullptr, nullptr, &onlyDrawn);
    EXPECT_EQ(keys.count(drew), 1u);
    EXPECT_EQ(keys.count(general), 1u);
    EXPECT_EQ(onlyDrawn, std::set<ShaderKey>{drew}) << "the added form is not what the scene drew";

    // and with the list naming it too
    ShaderWarmup::clear();
    ShaderWarmup::addShaderKeys({drew});
    ASSERT_TRUE(ShaderWarmup::save(project.shaders().getShaderWarmupPath().string()));
    ShaderWarmup::clear();
    EXPECT_EQ(project.shaders().finishBuildShaderKeys(keys, {}, {}).count(general), 1u);
}

// What a script makes in Play is drawn with the variant of this computer, its lights and its settings. Stop
// lists the others the object can draw with too, so a build ships for it what it ships for the same object
// placed in the scene; those the game must not make at its start, and a second Play leaves the file alone
TEST_F(ProjectShaderList, WhatAScriptMadeShipsAsIfItStoodInTheScene) {
    SceneProject* open = project.getScene(project.getSelectedSceneId());
    ASSERT_NE(open, nullptr);
    ASSERT_NE(open->scene, nullptr);
    Scene* scene = open->scene;
    project.settings().setShipAllTerrainTiers(true);
    scene->setLitQuality(LitQuality::HIGH);
    PostProcessingSettings post = scene->getPostProcessing();
    post.tonemap = TonemapMode::ACES;   // a curve: the meshes apply the post colour
    scene->setPostProcessing(post);
    using Made = std::vector<std::unique_ptr<GameObject>>;
    const auto sphere = [scene](Made& made, const std::function<void(Material&)>& change) {
        auto object = std::make_unique<Primitive>(scene);
        object->createSphere(1);
        Material material = object->getMaterial();
        change(material);
        object->setMaterial(material);
        made.push_back(std::move(object));
    };
    const auto light = [scene](Made& made, LightType type) {
        auto object = std::make_unique<Light>(scene);
        object->setType(type);
        object->setShadows(true);
        made.push_back(std::move(object));
    };
    const struct {
        const char* name;
        const char* shader;   // in the name of a variant the case is about
        std::function<void(Made&)> make;
    } cases[] = {
        {"lobes", "PBR_CLEARCOAT", [&](Made& made) { light(made, LightType::DIRECTIONAL); sphere(made, [](Material& material) { material.pbr.edit().clearcoat.enabled = true; material.pbr.edit().clearcoat.factor = 1; }); }},
        {"Lit Quality", "USE_LIT_QUALITY", [&](Made& made) { light(made, LightType::DIRECTIONAL); sphere(made, [](Material&) {}); }},
        {"light count", "Shw", [&](Made& made) { sphere(made, [](Material&) {}); light(made, LightType::DIRECTIONAL); light(made, LightType::POINT); }},
        {"post colour", "Pcl", [&](Made& made) { sphere(made, [](Material& material) { material.blendMode = MaterialBlendMode::ALPHA; }); }},
        {"terrain tiers", "TERRAIN_QUALITY_LOW", [&](Made& made) {
            auto terrain = std::make_unique<Terrain>(scene);
            TerrainComponent& component = scene->getComponent<TerrainComponent>(terrain->getEntity());
            component.heightMap.setPath("height.png");
            component.limitLayersPerPixel = true;
            component.surfaceLayers.resize(5);
            made.push_back(std::move(terrain));
        }},
        // (the last one: the project keeps the prefab) a muzzle flash, gone at Stop or never spawned
        {"the light of a prefab", "Shw", [&](Made& made) {
            Scene source;
            Light flash(&source);
            flash.setType(LightType::POINT);
            flash.setShadows(true);
            YAML::Node prefab = YAML::Load("type: Prefab\nversion: 11\nguid: 6a1b7d2f3e4c5b60987f6e5d4c3b2a24\nnextEntity: 2002\nroot: 2001\nmembers: []\n");
            YAML::Node member = Stream::encodeEntity(flash.getEntity(), &source);
            member["entity"] = 2001;
            prefab["members"].push_back(member);
            fs::create_directories(dir.path() / "prefabs");
            projectShaderListWriteText(dir.path() / "prefabs" / "Flash.prefab", YAML::Dump(prefab) + "\n");
            project.prefabs().setStandalonePrefabs({"prefabs/Flash.prefab"});
            sphere(made, [](Material&) {});
        }},
    };
    const auto nameOf = [](ShaderKey key) {
        const uint16_t custom = ShaderPool::getCustomIdFromKey(key);
        return ShaderPool::getShaderKeyText(key) + " " + ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(key), key.properties, custom) + " " +
               (custom != 0 ? ShaderPool::getCustomShaderName(custom) : "");
    };
    const fs::path list = project.shaders().getShaderWarmupPath();
    const auto text = [&list]() {
        std::ifstream file(list, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    };
    for (const auto& test : cases) {
        SCOPED_TRACE(test.name);
        std::error_code ec;
        fs::remove(list, ec);
        std::set<ShaderKey> placed, own;
        ProjectShaders::PlayedShaderKeys played;
        {
            Made made;
            test.make(made);
            project.shaders().collectPlayedShaderKeys(open, played.reachable, *project.shaders().gatherShaderKeyPrefabs());
            const std::vector<Entity> authored = open->entities;
            for (const auto& object : made) open->entities.push_back(object->getEntity());
            project.shaders().collectRequiredShaderKeys(open, placed);
            open->entities = authored;
        }
        project.shaders().collectRequiredShaderKeys(open, own);
        const std::set<ShaderKey> expected = project.shaders().finishBuildShaderKeys(placed, {}, {});
        EXPECT_NE(project.shaders().finishBuildShaderKeys(own, {}, {}), expected) << "the scene alone does not give them";

        project.shaders().addPlayShaderKeysToWarmup({{open->id, played}});
        const std::set<ShaderKey> shipped = project.shaders().finishBuildShaderKeys(own, {}, {});
        bool found = false;
        for (ShaderKey key : expected) {
            EXPECT_TRUE(shipped.count(key)) << "missing " << nameOf(key);
            found = found || (!own.count(key) && nameOf(key).find(test.shader) != std::string::npos);
        }
        EXPECT_TRUE(found) << "no variant of the case is in the list: " << test.shader;

        // none is one the game makes at its start, until a Play draws with it
        const std::string first = text();
        std::vector<ShaderKey> listed, unreplayed;
        ASSERT_TRUE(ShaderWarmup::readShaderKeys(first, listed, nullptr, &unreplayed));
        ASSERT_FALSE(listed.empty());
        EXPECT_EQ(unreplayed.size(), listed.size());
        project.shaders().addPlayShaderKeysToWarmup({{open->id, played}});
        EXPECT_EQ(text(), first) << "the same Play again";
        played.drawn.insert(listed.front());
        project.shaders().addPlayShaderKeysToWarmup({{open->id, played}});
        std::vector<ShaderKey> after;
        unreplayed.clear();
        ASSERT_TRUE(ShaderWarmup::readShaderKeys(text(), after, nullptr, &unreplayed));
        EXPECT_EQ(after.size(), listed.size());
        EXPECT_EQ(unreplayed.size(), listed.size() - 1);
        EXPECT_EQ(std::count(unreplayed.begin(), unreplayed.end(), listed.front()), 0);
    }
    project.settings().setShipAllTerrainTiers(false);
    ShaderWarmup::clear();
}

// A points shader's file, a project's own included, is not called what an older player asks for; the
// variants keep their name in the lists
TEST_F(ProjectShaderList, PointsShadersShipUnderAFileNameOfTheirOwn) {
    fs::create_directories(dir.path() / "assets" / "shaders");
    projectShaderListWriteText(dir.path() / "assets" / "shaders" / "Dots.vert",
                               "#version 450\nuniform u_vs_pointsParams {\n    mat4 mvpMatrix;\n    float pointScale;\n} pointsParams;\n"
                               "in vec3 a_position;\nin float a_pointsize;\n"
                               "void main() {\n    gl_Position = pointsParams.mvpMatrix * vec4(a_position, 1.0);\n    gl_PointSize = a_pointsize;\n}\n");
    projectShaderListWriteText(dir.path() / "assets" / "shaders" / "Dots.frag",
                               "#version 450\nout vec4 g_finalColor;\nvoid main() { g_finalColor = vec4(1.0); }\n");
    const uint64_t coloured = ShaderPool::getPointsProperties(false, false, true, false);
    const std::set<ShaderKey> keys = {ShaderPool::getShaderKey(ShaderType::POINTS, coloured),
                                      ShaderPool::getShaderKey(ShaderType::POINTS, coloured, ShaderPool::registerCustomShader("shaders/Dots")),
                                      ShaderPool::getShaderKey(ShaderType::SKYBOX, 0)};
    Exporter exporter;
    player::PlayerConfig game;
    std::string error;
    ASSERT_TRUE(ExporterTestAccess::cookShaders(exporter, &project, dir / "build", {ShaderBackend::GLES3}, keys, game, error)) << error;
    std::set<std::string> names;
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(dir / "build" / "shaders", ec)) {
        if (entry.path().extension() == ".sdat") names.insert(entry.path().stem().string());
    }
    EXPECT_EQ(names, (std::set<std::string>{"pointquads_Vc4_glsl300es", "pointquads_shaders_Dots_Vc4_glsl300es", "sky_glsl300es"}));
    EXPECT_EQ(ShaderPool::getShaderStr(ShaderType::POINTS, coloured), "points_Vc4");
}

// The Low shadow tier's own variant ('Lim') and the general one ship only where the build's platform can
// draw with them (red before: there was no Low variant, and a phone's build carried the general one). An
// Android build's tier is Low by default; a scene or a script asking for more, a Medium Android or a Device
// Tier's cap on the web needs both; a desktop draws every tier with the general one.
TEST_F(ProjectShaderList, AnExportShipsTheShadowVariantsItsPlatformCanDraw) {
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);   // Puc, Shw, Nor
    const std::set<ShaderKey> general = {ShaderPool::getShaderKey(ShaderType::MESH, lit)};
    std::set<ShaderKey> both = general;
    ShaderVariantCollector::addShadowTierTwins(both);
    ASSERT_EQ(both.size(), 2u);
    int builds = 0;
    const auto shipped = [&](const std::string& quality, BuildPlatform platform, ShaderBackend backend, const std::set<ShaderKey>& keys) {
        // (today's format: an unstamped scene's Low becomes Auto as it loads)
        std::string scene = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Scene)) + "\n" + sceneText(12, "Closed");
        scene.insert(scene.find("entities:"), "  shadowQuality: " + quality + "\n");
        projectShaderListWriteText(dir.path() / "Closed.scene", scene);
        Exporter exporter;
        std::string error;
        player::PlayerConfig game;
        const fs::path out = dir / ("build-" + std::to_string(builds++));
        EXPECT_TRUE(ExporterTestAccess::cookShaders(exporter, &project, out, {backend}, keys, game, error, platform)) << error;
        std::string names;
        std::error_code ec;
        std::set<std::string> sorted;
        for (const fs::directory_entry& entry : fs::directory_iterator(out / "shaders", ec)) {
            if (entry.path().extension() == ".sdat") sorted.insert(entry.path().stem().string());
        }
        for (const std::string& name : sorted) names += (names.empty() ? "" : " ") + name.substr(0, name.rfind('_'));
        return names;
    };
    const std::string plain = "mesh_PucShwNor", low = "mesh_PucShwNorLim", all = low + " " + plain;
    struct Tier {
        int platform;
        ShadowTier before;
        Tier(Platform platform, ShadowTier tier) : platform(static_cast<int>(platform)), before(ShadowTiers::getPlatformTier(this->platform)) {
            ShadowTiers::setPlatformTier(this->platform, tier);
        }
        ~Tier() { ShadowTiers::setPlatformTier(platform, before); }
    };

    EXPECT_EQ(shipped("auto", BuildPlatform::Android, ShaderBackend::GLES3, both), low);
    EXPECT_EQ(shipped("auto", BuildPlatform::Android, ShaderBackend::Vulkan, both), low);
    EXPECT_EQ(shipped("medium", BuildPlatform::Android, ShaderBackend::GLES3, both), all) << "a scene of the build asks for Medium";
    {
        Tier medium(Platform::Android, ShadowTier::MEDIUM);
        EXPECT_EQ(shipped("auto", BuildPlatform::Android, ShaderBackend::GLES3, both), plain);
        EXPECT_EQ(shipped("low", BuildPlatform::Android, ShaderBackend::GLES3, both), all);
    }
    EXPECT_EQ(shipped("auto", BuildPlatform::Web, ShaderBackend::GLES3, both), plain) << "the web's tier is Medium";
    EXPECT_EQ(shipped("low", BuildPlatform::Linux, ShaderBackend::GLCore, both), plain) << "a desktop draws Low with the general variant";
    // a list naming one of the two keeps it
    EXPECT_EQ(shipped("auto", BuildPlatform::Android, ShaderBackend::GLES3, general), plain);
    // a script that sets the quality can ask for any of them
    projectShaderListWriteText(dir.path() / "scripts" / "game.lua", "self.scene.shadowQuality = settings.shadows\n");
    project.shaders().refreshClosedSceneShaderKeys();
    EXPECT_EQ(shipped("auto", BuildPlatform::Android, ShaderBackend::GLES3, both), all);
}

// ... the tiers a platform can reach: its own under every Device Tier's cap (the recommended table takes the
// Low tier's shadows to Low), and what scenes and scripts set. The build's list holds each variant with its
// other tier's, and an exclusion takes both
TEST_F(ProjectShaderList, TheReachableShadowTiersFollowTheDeviceTiers) {
    const auto bit = [](ShadowTier tier) { return 1u << static_cast<int>(tier); };
    const uint32_t automatic = 1u << static_cast<int>(ShadowQuality::AUTO);
    const int web = static_cast<int>(Platform::Web), android = static_cast<int>(Platform::Android);
    QualityResolver::pushState();
    QualityResolver::setSettings(DeviceSettings());
    EXPECT_EQ(ShaderVariantCollector::reachableShadowTiers(web, automatic), bit(ShadowTier::MEDIUM));
    EXPECT_EQ(ShaderVariantCollector::reachableShadowTiers(android, automatic), bit(ShadowTier::LOW));
    EXPECT_EQ(ShaderVariantCollector::reachableShadowTiers(android, automatic | (1u << static_cast<int>(ShadowQuality::HIGH))),
              bit(ShadowTier::LOW) | bit(ShadowTier::HIGH));
    QualityResolver::setSettings(DeviceSettings::recommended());
    EXPECT_EQ(ShaderVariantCollector::reachableShadowTiers(web, automatic), bit(ShadowTier::LOW) | bit(ShadowTier::MEDIUM));
    // ... so a phone of a project whose Platform Defaults are Equal (Medium) ships both forms too
    for (const int phone : {android, static_cast<int>(Platform::iOS)}) {
        const ShadowTier before = ShadowTiers::getPlatformTier(phone);
        ShadowTiers::setPlatformTier(phone, ShadowTiers::defaultTier(phone, PlatformDefaultsMode::EQUAL));
        EXPECT_EQ(ShaderVariantCollector::reachableShadowTiers(phone, automatic), bit(ShadowTier::LOW) | bit(ShadowTier::MEDIUM)) << phone;
        ShadowTiers::setPlatformTier(phone, before);
    }
    QualityResolver::popState();

    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);
    const ShaderKey general = ShaderPool::getShaderKey(ShaderType::MESH, lit);
    const ShaderKey low = ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getShadowsLowProperty());
    const std::set<ShaderKey> listed = project.shaders().finishBuildShaderKeys({general}, {}, {});
    EXPECT_TRUE(listed.count(general) && listed.count(low));
    // Play with a phone simulated recorded the Low one alone: a desktop build still has the general one
    EXPECT_EQ(project.shaders().finishBuildShaderKeys({low}, {}, {}), listed);
    const std::set<ShaderKey> without = project.shaders().finishBuildShaderKeys({general}, {}, {general});
    EXPECT_FALSE(without.count(general) || without.count(low));
}

// ... and so does a script that names High or Ultra, or sets a level read from elsewhere; one that
// only names the lower levels does not
TEST_F(ProjectShaderList, AScriptAsksForHighShadowsWhenItCanSetThem) {
    const auto asks = [&](const std::string& script) {
        projectShaderListWriteText(dir.path() / "scripts" / "game.lua", script);
        project.shaders().refreshClosedSceneShaderKeys();
        return project.shaders().buildAsksForHighShadows();
    };
    EXPECT_FALSE(asks("self.scene.shadowDistance = 30\n"));
    EXPECT_FALSE(asks("self.scene.shadowQuality = ShadowQuality.LOW\n"));
    EXPECT_TRUE(asks("self.scene.shadowQuality = phone and ShadowQuality.MEDIUM or ShadowQuality.HIGH\n"));
    EXPECT_TRUE(asks("self.scene.shadowQuality = ShadowQuality.ULTRA -- a cutscene\n"));
    EXPECT_TRUE(asks("self.scene.shadowQuality = settings.shadows\n"));
}

TEST_F(ProjectShaderList, PlayRecordsTheCurrentCortaoPassesWithoutASavedSceneEdit) {
    SceneProject* open = project.getScene(project.getSelectedSceneId());
    ASSERT_NE(open, nullptr);
    ASSERT_NE(open->scene, nullptr);
    open->scene->setSSAOEnabled(true);
    open->scene->setSSAOMethod(SSAOMethod::CORTAO);
    open->scene->setSSAODepthPyramid(true);
    open->scene->setSSAOTemporal(true);
    std::set<ShaderKey> play;
    project.shaders().collectSceneShaderKeys(open, play, true);
    EXPECT_TRUE(play.count(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(0, true, false))));
    EXPECT_TRUE(play.count(ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::REDUCE)));
    EXPECT_TRUE(play.count(ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::HISTORY)));
    EXPECT_FALSE(play.count(ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::PUBLISH)));
}

TEST_F(ProjectShaderList, ClosedCortaoSceneRebuildsItsKeysWhenTierCapsChange) {
    std::string scene = sceneText(12, "Closed");
    scene.insert(scene.find("entities:"), "  ssaoEnabled: true\n  ssaoMethod: cortao\n  ssaoQuality: high\n  ssaoBentNormals: true\n");
    projectShaderListWriteText(dir.path() / "Closed.scene", scene);
    const SceneProject* closed = closedScene();
    ASSERT_NE(closed, nullptr);
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);
    for (int quality = 0; quality <= 2; ++quality) {
        EXPECT_TRUE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(quality, false, true))));
        EXPECT_FALSE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(quality, false, false))));
    }
    const ShaderKey publish = ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::PUBLISH);
    EXPECT_TRUE(closed->shaderKeys.count(publish));
    EXPECT_FALSE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::REDUCE)));

    const DeviceSettings original = project.settings().getDeviceSettings();
    DeviceSettings capped = original;
    capped.tier(DevicePlatformGroup::Web, DeviceTier::High).set(DeviceOverride::SSAOQuality, 0.0f);
    project.settings().setDeviceSettings(capped);
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 0u);
    project.settings().setDeviceSettings(original);
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    // (red before: a closed scene kept the lights' variants of the Light Mode it was read under)
    const LightMode mode = project.settings().getLightMode();
    project.settings().setLightMode(mode == LightMode::TILED ? LightMode::PER_OBJECT : LightMode::TILED);
    EXPECT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    project.settings().setLightMode(mode);
    EXPECT_EQ(closed->scene, nullptr);
    Exporter exporter;
    EXPECT_TRUE(ExporterTestAccess::resolveShaderKeys(exporter, &project).count(publish));
}

TEST_F(ProjectShaderList, LuaAndCppCanSwitchEveryCortaoProgramWithRuntimeCompilationOff) {
    project.shaders().setRuntimeShadersEnabled(false);
    const SceneProject* closed = closedScene();
    ASSERT_NE(closed, nullptr);
    const ShaderKey classic = ShaderPool::getShaderKey(ShaderType::SSAO, 0);
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());
    EXPECT_FALSE(closed->shaderKeys.count(classic));

    std::set<ShaderKey> required{classic};
    for (int quality = 0; quality <= 2; ++quality) {
        for (bool pyramid : {false, true}) {
            for (bool bent : {false, true}) {
                required.insert(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(quality, pyramid, bent)));
            }
        }
    }
    for (uint64_t pass : std::set<uint64_t>{0, ssao::FILTER, ssao::REDUCE, ssao::TEMPORAL, ssao::HISTORY, ssao::PUBLISH}) {
        required.insert(ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, pass));
    }
    const struct { const char* file; const char* code; } scripts[] = {
        {"game.lua", "scene.ssaoEnabled = true\nscene.ssaoMethod = SSAOMethod.CORTAO\nscene.ssaoQuality = SSAOQuality.HIGH\n"
                     "scene.ssaoBentNormals = true\nscene.ssaoDepthPyramid = true\nscene.ssaoTemporal = true\n"},
        {"game.cpp", "void enable(Scene& scene) { scene.setSSAOEnabled(true); scene.setSSAOMethod(SSAOMethod::CORTAO); "
                     "scene.setSSAOQuality(SSAOQuality::HIGH); scene.setSSAOBentNormals(true); "
                     "scene.setSSAODepthPyramid(true); scene.setSSAOTemporal(true); }\n"},
        {"menu.xhtml", "<button onclick=\"scene['ssaoEnabled'] = true\">AO</button><script>\n"
                       "scene.ssaoMethod = SSAOMethod.CORTAO\nscene.ssaoQuality = SSAOQuality.HIGH\n"
                       "scene.ssaoBentNormals = true\nscene.ssaoDepthPyramid = true\nscene.ssaoTemporal = true\n</script>\n"}
    };
    for (const auto& script : scripts) {
        SCOPED_TRACE(script.file);
        const fs::path file = dir.path() / "scripts" / script.file;
        projectShaderListWriteText(file, script.code);
        ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
        ASSERT_EQ(closed->scene, nullptr);
        Exporter exporter;
        const auto shipped = ExporterTestAccess::resolveShaderKeys(exporter, &project);
        EXPECT_EQ(shipped, project.shaders().collectStandaloneShaderKeys());
        for (ShaderKey key : required) {
            EXPECT_TRUE(closed->shaderKeys.count(key)) << ShaderPool::getShaderKeyText(key);
            EXPECT_TRUE(shipped.count(key)) << ShaderPool::getShaderKeyText(key);
        }
        ASSERT_TRUE(fs::remove(file));
        ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
        EXPECT_FALSE(closed->shaderKeys.count(classic)) << "the saved scene never enabled AO";
    }
}

TEST_F(ProjectShaderList, ExternalLuaSwitchesOnlyTheNamedCortaoOptions) {
    jasperengine::test::TestTempDir scripts("external-ao");
    project.settings().setLuaDir(scripts.path());
    projectShaderListWriteText(scripts / "game.lua", "scene.ssaoMethod = SSAOMethod.CORTAO\nscene.ssaoBentNormals = true\n");
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    const SceneProject* closed = closedScene();
    ASSERT_NE(closed, nullptr);
    EXPECT_FALSE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO, 0)));
    projectShaderListWriteText(scripts / "start.lua", "scene.ssaoEnabled = true\n");
    ASSERT_EQ(project.shaders().refreshClosedSceneShaderKeys().scenesRead, 1u);
    for (bool bent : {false, true}) {
        EXPECT_TRUE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(1, false, bent))));
        EXPECT_FALSE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(2, false, bent))));
        EXPECT_FALSE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO, ssao::estimatorKey(1, true, bent))));
    }
    EXPECT_FALSE(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::SSAO_BLUR, ssao::TEMPORAL)));
    project.settings().setLuaDir("scripts");
}

TEST_F(ProjectShaderList, ALimitLeavesTheRestPending) {
    ShaderListLimit none;
    none.maxScenes = 0;
    const ShaderListStatus waiting = project.shaders().refreshClosedSceneShaderKeys(none);
    EXPECT_FALSE(waiting.complete());
    ASSERT_EQ(waiting.pendingScenes.size(), 1u);
    EXPECT_EQ(waiting.pendingScenes[0], "Closed");
    EXPECT_EQ(waiting.scenesRead, 0u);
    EXPECT_TRUE(closedScene()->shaderKeys.empty());

    ShaderListLimit tooBig;
    tooBig.maxFileBytes = 1;
    EXPECT_FALSE(project.shaders().refreshClosedSceneShaderKeys(tooBig).complete());

    EXPECT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());
}

TEST_F(ProjectShaderList, AFileThatDoesNotReadIsNamed) {
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());
    const std::set<ShaderKey> known = closedScene()->shaderKeys;

    for (const std::string& text : {std::string("id: [not yaml\n"), std::string("id: 12\nname: Empty\n")}) {
        projectShaderListWriteText(dir.path() / "Closed.scene", text);
        const ShaderListStatus status = project.shaders().refreshClosedSceneShaderKeys();
        EXPECT_TRUE(status.complete()) << text;
        ASSERT_EQ(status.unreadableScenes.size(), 1u) << text;
        EXPECT_EQ(status.unreadableScenes[0].path, "Closed.scene");
        EXPECT_EQ(status.unreadableScenes[0].name, "Closed");
        EXPECT_FALSE(status.unreadableScenes[0].error.empty());
        EXPECT_EQ(closedScene()->shaderKeys, known) << "the list keeps what it last knew";
    }

    fs::remove(dir.path() / "Closed.scene");
    const ShaderListStatus gone = project.shaders().refreshClosedSceneShaderKeys();
    ASSERT_EQ(gone.unreadableScenes.size(), 1u);
    EXPECT_NE(gone.unreadableScenes[0].error.find("missing"), std::string::npos);

    projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed"));
    EXPECT_TRUE(project.shaders().refreshClosedSceneShaderKeys().unreadableScenes.empty()) << "and a fixed file reads again";
}

TEST_F(ProjectShaderList, EveryConsumerGetsTheSameList) {
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());
    std::set<ShaderKey> sceneKeys;
    project.shaders().collectBuildShaderKeys(sceneKeys);
    EXPECT_EQ(sceneKeys.count(ShaderPool::getShaderKey(ShaderType::BLIT, 0)), 1u);

    const ShaderOverrides& overrides = project.shaders().getShaderOverrides();
    EXPECT_EQ(project.shaders().collectStandaloneShaderKeys(), project.shaders().finishBuildShaderKeys(sceneKeys, overrides.additions, overrides.exclusions));

    const ShaderKey blit = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::BLIT, 0));
    const ShaderKey added = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::SKYBOX, 1));
    const std::set<ShaderKey> finished = project.shaders().finishBuildShaderKeys(sceneKeys, {added}, {blit});
    EXPECT_EQ(finished.count(added), 1u);
    EXPECT_EQ(finished.count(blit), 0u);
}

// The command line's `build` and `export` draw no frame: the open scene's list is what its content
// names, as a closed scene's is, and the export does not wait for a draw that never comes (it
// waited 60 s and warned the scene was still loading, every time)
TEST_F(ProjectShaderList, AnExportWhereNothingDrawsListsTheOpenSceneAtOnce) {
    SceneProject* open = nullptr;
    for (SceneProject& scene : project.getScenes()) {
        if (scene.name == "Open") open = &scene;
    }
    ASSERT_NE(open, nullptr);
    ASSERT_NE(open->scene, nullptr);
    ASSERT_NE(open->sceneRender, nullptr);
    ASSERT_TRUE(open->inBuild);
    ASSERT_EQ(project.getSelectedSceneId(), open->id);
    ASSERT_EQ(open->sceneRender->getRenderSystemUpdates(), 0u) << "nothing has drawn it";
    ASSERT_TRUE(project.shaders().refreshClosedSceneShaderKeys().complete());

    if (!Out::memorySinkId()) Out::startLogging();
    // a scene the export waits for is asked for a frame
    open->needUpdateRender = false;
    const uint64_t cursor = Out::lastLogId();
    Exporter exporter;
    const std::set<ShaderKey> keys = ExporterTestAccess::resolveShaderKeys(exporter, &project);
    EXPECT_FALSE(open->needUpdateRender) << "the export waited for the scene to be drawn";
    for (const editor::LogEntry& entry : Out::getLogsSince(cursor)) {
        EXPECT_EQ(entry.message.find("still loading"), std::string::npos) << entry.message;
    }
    std::set<ShaderKey> sceneKeys;
    project.shaders().collectBuildShaderKeys(sceneKeys);
    EXPECT_EQ(keys, project.shaders().finishBuildShaderKeys(sceneKeys, {}, {}));
}

// A Compile build leaves out the runtime shader compiler when no script can need it. It stays, and a note
// says so, for what the list cannot be sure of: a variant only Play drew, a mesh no file holds
TEST_F(ProjectShaderList, ABuildKeepsTheShaderCompilerWhenItsListMayLackSomething) {
    auto compiler = [&](const char* folder, std::string& note) {
        Exporter exporter;
        const std::vector<std::string> modules = ExporterTestAccess::compiledModules(exporter, &project, dir.path() / folder);
        EXPECT_NE(std::find(modules.begin(), modules.end(), "navigation"), modules.end()) << "the scenes loaded and the modules are known";
        note.clear();
        for (const std::string& line : exporter.getResult().notes)
            if (line.find("runtime shader compiler") != std::string::npos) note += line;
        return std::find(modules.begin(), modules.end(), "runtimeshaders") != modules.end();
    };
    std::string note;
    EXPECT_FALSE(compiler("plain", note));
    EXPECT_EQ(note, "");

    // a variant the scenes give, as Play recorded it
    std::set<ShaderKey> keys;
    project.shaders().collectBuildShaderKeys(keys);
    ASSERT_FALSE(keys.empty());
    auto record = [&](ShaderKey key) {
        projectShaderListWriteText(project.shaders().getShaderWarmupPath(),
                                   R"({"version": 1, "family": "gl", "shaders": [{"key": ")" + ShaderPool::getShaderKeyText(ShaderPool::getStorageKey(key)) +
                                       R"(", "custom": ""}], "pipelines": []})");
    };
    record(*keys.begin());
    EXPECT_FALSE(compiler("listed", note)) << note;

    // and one they do not
    const ShaderKey played = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::MESH, ShaderPool::getTerrainWorldProperty(ShaderType::MESH)));
    ASSERT_EQ(keys.count(played), 0u);
    record(played);
    EXPECT_TRUE(compiler("played", note));
    EXPECT_NE(note.find("Twd"), std::string::npos) << note;

    // the user turned the compiler off: it stays out
    project.shaders().setRuntimeShadersEnabled(false);
    EXPECT_FALSE(compiler("off", note));
    EXPECT_EQ(note, "");
    project.shaders().setRuntimeShadersEnabled(true);

    fs::remove(project.shaders().getShaderWarmupPath());
    projectShaderListWriteText(dir.path() / "Closed.scene",
                               sceneText(12, "Closed", "  - type: Entity\n    entity: 1002\n    name: Filled\n    components:\n      transform:\n"
                                                       "        position: [0, 0, 0]\n        scale: [1, 1, 1]\n        rotation: [1, 0, 0, 0]\n"
                                                       "      mesh:\n        numSubmeshes: 1\n"));
    EXPECT_TRUE(compiler("filled", note));
    EXPECT_NE(note.find("the mesh of Filled"), std::string::npos) << note;

    // a prebuilt build takes a player with the compiler where there is one, else the one it took before:
    // a doubt stops no build and warns of nothing
    auto install = [&](const char* suffix, const std::vector<std::string>& modules, size_t bytes) {
        PlayerInfo player;
        player.id = std::string("linux-x64-glcore-release") + suffix;
        player.platform = "linux";
        player.arch = "x64";
        player.backend = "glcore";
        player.flavour = "release";
        player.engineVersion = PlayerRuntimes::editorVersion();
        player.contentFormatVersion = ::jasperengine::cook::buildContentFormatVersion(true);
        player.features = modules;
        player.executable = "jasperengine-player";
        const std::string binary(bytes, 'p');
        player.executables["files/jasperengine-player"] = sha256Hex(binary);
        jasperengine::test::TestTempDir::write(dir.path() / "players" / player.id / "player-info.json", player.toJson());
        jasperengine::test::TestTempDir::write(dir.path() / "players" / player.id / "files" / "jasperengine-player", binary);
    };
    auto chosen = [&](std::string& notes) {
        Exporter exporter;
        const std::string id = ExporterTestAccess::chosenPlayer(exporter, &project, dir.path() / "prebuilt", dir.path() / "players");
        EXPECT_EQ(exporter.getProgress().errorMessage, "");
        for (const BuildWarning& warning : exporter.getResult().warnings) EXPECT_NE(warning.code, "W-PLAYER-VARIANT") << warning.message;
        notes.clear();
        for (const std::string& line : exporter.getResult().notes) notes += line;
        return id;
    };
    install("-lite3d", {"physics3d", "physics2d", "navigation"}, 10);
    EXPECT_EQ(chosen(note), "linux-x64-glcore-release-lite3d");
    EXPECT_NE(note.find("leaves the runtime shader compiler out (no installed player has it)"), std::string::npos) << note;
    install("", player::allModules(), 20);
    EXPECT_EQ(chosen(note), "linux-x64-glcore-release");
    EXPECT_NE(note.find("keeps the runtime shader compiler"), std::string::npos) << note;
    projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed"));
    EXPECT_EQ(chosen(note), "linux-x64-glcore-release-lite3d") << "nothing in doubt: the small player as before";
}

// A fork whose files are gone can't be built: its variants leave the list a build makes, whether a
// scene's saved keys, Build Settings' additions or the warm-up list name them, and the fork is
// named so the export can warn (export-pipeline 6.5, W-SHADER-FORK-MISSING). A live split
// vert|frag fork staying is tools/mcp/tests/test_export_pipeline.py's.
TEST_F(ProjectShaderList, ADeletedForkLeavesTheList) {
    const ShaderKey gone = ShaderPool::getShaderKey(ShaderType::MESH, 0, ShaderPool::registerCustomShader("shaders/gone"));
    const ShaderKey builtIn = ShaderPool::getShaderKey(ShaderType::MESH, 0, 0);
    std::set<std::string> deadForks;
    const std::set<ShaderKey> keys = project.shaders().finishBuildShaderKeys({builtIn}, {gone}, {}, &deadForks);
    EXPECT_EQ(keys.count(ShaderPool::normalizeKey(gone)), 0u) << "the addition of a deleted fork is left out";
    EXPECT_EQ(keys.count(ShaderPool::normalizeKey(builtIn)), 1u);
    EXPECT_EQ(deadForks, (std::set<std::string>{"shaders/gone"}));

    std::set<ShaderKey> saved = {gone, builtIn};
    deadForks.clear();
    project.shaders().dropDeadForkKeys(saved, &deadForks);
    EXPECT_EQ(saved, (std::set<ShaderKey>{builtIn}));
    EXPECT_EQ(deadForks, (std::set<std::string>{"shaders/gone"}));
}

// #1901: a game does not ship a fork's includes, so game.json says which forks kept the engine's vertex
// shader (their meshes draw detail levels and join GPU Instancing); an edited copied include is enough for no
TEST_F(ProjectShaderList, GameJsonNamesTheForksWithTheEnginesVertexShader) {
    const auto& library = ShaderVariantCompiler::getLibrarySources();
    const uint64_t lit = shaderPropertyBit(3) | shaderPropertyBit(6);   // Puc, Nor
    std::set<ShaderKey> keys;
    for (const std::string fork : {"shaders/lit", "shaders/bones/lit"}) {
        fs::create_directories((dir.path() / fork).parent_path());
        projectShaderListWriteText(dir.path() / (fork + ".vert"), library.at("mesh.vert"));
        projectShaderListWriteText(dir.path() / (fork + ".frag"), library.at("mesh.frag"));
        keys.insert(ShaderPool::getShaderKey(ShaderType::MESH, lit, ShaderPool::registerCustomShader(fork)));
    }
    fs::create_directories(dir.path() / "shaders" / "bones" / "includes");
    projectShaderListWriteText(dir.path() / "shaders" / "bones" / "includes" / "skinning.glsl", library.at("includes/skinning.glsl") + "\n// edited\n");

    Exporter exporter;
    player::PlayerConfig game;
    std::string error;
    ASSERT_TRUE(ExporterTestAccess::cookShaders(exporter, &project, dir / "build-forks", {ShaderBackend::GLES3}, keys, game, error)) << error;
    EXPECT_EQ(game.toJson()["engineVertexForks"], (nlohmann::json{{"shaders/lit", {{"instancing", true}, {"lodFade", true}}}}));
}

}  // namespace ProjectShaderListTest_cpp
