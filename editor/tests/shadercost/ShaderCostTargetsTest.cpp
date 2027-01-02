// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Which shader variants a GameObject, a scene and a shader's name stand for (docs/specs/S108-shader-cost.md R21, R22),
// without a device: a loaded mesh is one whose submeshes hold what a draw leaves on them.

#include "shadercost/ShaderCostTargets.h"
#include "shadercost/ShaderCostFork.h"
#include "shadercost/ShaderFrameCost.h"

#include "Project.h"
#include "Scene.h"
#include "command/type/ForkShaderCmd.h"
#include "component/FogComponent.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/PointsComponent.h"
#include "component/Transform.h"
#include "device/Device.h"
#include "device/DeviceSettings.h"
#include "device/QualityResolver.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "render/shadow/ShadowTiers.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderSourceOverrides.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"
#include "texture/MaterialPbr.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ShaderCostTargetsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

namespace {

    const uint64_t kTexture = shaderPropertyBit(1);

    class ShaderCostTargets : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            editor::test::ensureEngine();
        }

        void SetUp() override {
            for (const char* folder : {"assets/shaders", "scripts"}) fs::create_directories(dir.path() / folder);
            write("project.yaml", "name: Targets\nassetsDir: assets\nluaDir: scripts\n");
            write("assets/shaders/Rock.vert", "void main() {}\n");
            write("assets/shaders/Rock.frag", "void main() {}\n");
            editor::test::useProjectPaths(&project);
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path(), false));
            project.createNewScene("Level", SceneType::SCENE_3D);
            open = project.getSelectedScene();
            ASSERT_NE(open, nullptr);
            ASSERT_NE(open->scene, nullptr);
        }

        void TearDown() override {
            Device::resetSession();
            editor::test::closeProject(project);
        }

        void write(const std::string& file, const std::string& text) {
            std::ofstream(dir.path() / file, std::ios::binary | std::ios::trunc) << text;
        }

        Entity addObject(Entity parent = NULL_ENTITY) {
            const Entity entity = open->scene->createEntity();
            Transform transform;
            transform.parent = parent;
            open->scene->addComponent<Transform>(entity, transform);
            open->entities.push_back(entity);
            return entity;
        }

        // as RenderSystem leaves a mesh it loaded, one submesh per variant
        Entity addMesh(const std::vector<uint64_t>& variants, Entity parent = NULL_ENTITY, const std::string& shader = {}) {
            const Entity entity = addObject(parent);
            MeshComponent mesh;
            mesh.numSubmeshes = static_cast<unsigned int>(variants.size());
            mesh.customShader = shader;
            open->scene->addComponent<MeshComponent>(entity, mesh);
            MeshComponent& loaded = open->scene->getComponent<MeshComponent>(entity);
            loaded.loaded = true;
            loaded.needReload = false;
            for (size_t i = 0; i < variants.size(); i++) loaded.submeshes[i].shaderProperties = variants[i];
            return entity;
        }

        // a lit cube as this computer loaded it, under one light, which may cast shadows
        Entity addLitCube(LightType type = LightType::POINT, const std::string& shader = {}, bool shadows = false) {
            const Entity lamp = addObject();
            LightComponent light;
            light.type = type;
            light.shadows = shadows;
            open->scene->addComponent<LightComponent>(lamp, light);
            open->scene->setLightState(LightState::ON);
            const Entity cube = addMesh({0}, NULL_ENTITY, shader);
            MeshComponent& mesh = open->scene->getComponent<MeshComponent>(cube);
            open->scene->getSystem<MeshSystem>()->createBox(mesh, 1, 1, 1);
            const std::shared_ptr<RenderSystem> renderer = open->scene->getSystem<RenderSystem>();
            renderer->update(0.0);   // it looks for the lights; the cube cannot load without a device
            mesh.loaded = true;
            mesh.needReload = mesh.needVariantReload = false;
            const SubmeshShaderVariant drawn = renderer->getLoadedSubmeshVariant(cube, mesh, 0, renderer->getMeshShaderEnvironment());
            mesh.submeshes[0].shaderProperties = drawn.properties;
            mesh.submeshes[0].litDefineBits = MaterialPbr::getDefineBits(drawn.litDefines);
            return cube;
        }

        void addVolumetricFog() {
            FogComponent fog;
            fog.type = FogType::HEIGHT;
            fog.volumetric = true;
            open->scene->addComponent<FogComponent>(addObject(), fog);
        }

        void useRecommendedCuts() {
            DeviceSettings settings = project.settings().getDeviceSettings();
            settings.applyRecommended();
            project.settings().setDeviceSettings(settings);
        }

        static std::vector<std::string> passes(const ShaderTargets& targets) {
            std::vector<std::string> names;
            for (const DrawnShader& drawn : targets.shaders)
                if (drawn.entities.empty()) names.push_back(drawn.pass);
            return names;
        }
        static bool has(const std::vector<std::string>& names, const std::string& name) {
            return std::find(names.begin(), names.end(), name) != names.end();
        }

        static const DrawnShader* drawnBy(const ShaderTargets& targets, Entity entity) {
            for (const DrawnShader& drawn : targets.shaders)
                if (std::find(drawn.entities.begin(), drawn.entities.end(), entity) != drawn.entities.end()) return &drawn;
            return nullptr;
        }

        jasperengine::test::TestTempDir dir{"shader-cost-targets"};
        Project project;
        SceneProject* open = nullptr;
    };

}

// The Scene view's own bits are not what a phone runs
TEST_F(ShaderCostTargets, PhoneVariant) {
    ShaderKey key = ShaderPool::getShaderKey(ShaderType::MESH, kTexture | ShaderPool::getEditorViewMask() |
                                                                   ShaderPool::getShadowsHQProperty());
    const uint64_t left = ShaderPool::getPropertiesFromKey(phoneVariant(key));
    const bool highFilters = ShadowTiers::cooksHighFilters(static_cast<int>(ShaderBackend::GLES3));
    EXPECT_EQ(left, kTexture | (highFilters ? ShaderPool::getShadowsHQProperty() : 0));
    // the same bits mean something else in another shader
    key = ShaderPool::getShaderKey(ShaderType::UI, ShaderPool::getEditorViewMask());
    EXPECT_EQ(phoneVariant(key), key);
}

TEST_F(ShaderCostTargets, EntityListsWhatItDraws) {
    const Entity crate = addMesh({0, kTexture, kTexture});
    ShaderTargets targets = entityShaders(&project, open, crate);
    ASSERT_EQ(targets.shaders.size(), 2u) << "two submeshes draw with one variant";
    EXPECT_EQ(targets.shaders[0].key, ShaderPool::getShaderKey(ShaderType::MESH, 0));
    EXPECT_EQ(targets.shaders[1].key, ShaderPool::getShaderKey(ShaderType::MESH, kTexture));
    EXPECT_EQ(targets.shaders[1].entities, std::vector<Entity>{crate});
    EXPECT_EQ(targets.shaders[1].submesh, 1);
    EXPECT_EQ(sourceOf(targets.shaders[0].key), ShaderSource::Engine);

    targets = entityShaders(&project, open, crate, 2);
    ASSERT_EQ(targets.shaders.size(), 1u);
    EXPECT_EQ(targets.shaders[0].key, ShaderPool::getShaderKey(ShaderType::MESH, kTexture));

    // where a fork of the shader has to go
    EXPECT_FALSE(targets.shaders[0].material);
    open->scene->getComponent<MeshComponent>(crate).submeshes[2].material.shader = "shaders/Rock";
    targets = entityShaders(&project, open, crate, 2);
    ASSERT_EQ(targets.shaders.size(), 1u);
    EXPECT_EQ(shaderBase(targets.shaders[0].key), "shaders/Rock");
    EXPECT_TRUE(targets.shaders[0].material);

    // a parent with nothing of its own stands for what is below it, at any depth
    const Entity model = addObject();
    const Entity wheel = addMesh({kTexture}, addObject(model));
    targets = entityShaders(&project, open, model);
    ASSERT_EQ(targets.shaders.size(), 1u);
    EXPECT_EQ(targets.shaders[0].entities, std::vector<Entity>{wheel});
    EXPECT_TRUE(entityShaders(&project, open, addObject()).shaders.empty());
}

// A mesh that has not loaded gives the variants it will load with
TEST_F(ShaderCostTargets, MeshStillLoading) {
    const Entity crate = addMesh({0});
    MeshComponent& mesh = open->scene->getComponent<MeshComponent>(crate);
    open->scene->getSystem<MeshSystem>()->createBox(mesh, 1, 1, 1);
    mesh.loaded = false;
    EXPECT_FALSE(submeshShader(&project, open->scene, crate, 0)) << "the Inspector waits";
    const ShaderTargets targets = entityShaders(&project, open, crate);
    ASSERT_FALSE(targets.shaders.empty());
    for (const DrawnShader& drawn : targets.shaders) EXPECT_EQ(ShaderPool::getShaderTypeFromKey(drawn.key), ShaderType::MESH) << "no depth pass";
}

TEST_F(ShaderCostTargets, SceneListsEachVariantOnceWithItsUsers) {
    const Entity first = addMesh({kTexture});
    const Entity second = addMesh({kTexture});
    const Entity rock = addMesh({kTexture}, NULL_ENTITY, "shaders/Rock");
    const Entity points = addObject();
    open->scene->addComponent<PointsComponent>(points, {});
    PostProcessPass on, off;
    on.shader = "library:crt";
    off.shader = "library:gameboy";
    off.enabled = false;
    open->scene->setPostProcessPasses({on, off});

    const ShaderTargets targets = sceneShaders(&project, open);
    const DrawnShader* shared = drawnBy(targets, first);
    ASSERT_NE(shared, nullptr);
    EXPECT_EQ(shared->entities, (std::vector<Entity>{first, second}));
    const DrawnShader* fork = drawnBy(targets, rock);
    ASSERT_NE(fork, nullptr);
    EXPECT_NE(fork, shared) << "the same bits in another shader";
    EXPECT_EQ(shaderBase(fork->key), "shaders/Rock");
    EXPECT_EQ(sourceOf(fork->key), ShaderSource::Project);
    EXPECT_FALSE(fork->material) << "the mesh names it, for all its submeshes";
    ASSERT_NE(drawnBy(targets, points), nullptr);
    EXPECT_EQ(componentShader(&project, open->scene, points, ShaderType::POINTS), drawnBy(targets, points)->key);
    EXPECT_FALSE(componentShader(&project, open->scene, points, ShaderType::UI));

    std::vector<std::string> passes;
    for (const DrawnShader& drawn : targets.shaders)
        if (drawn.pass == "post_process") passes.push_back(shaderBase(drawn.key));
    EXPECT_EQ(passes, std::vector<std::string>{"library:crt"}) << "a pass that is off costs nothing";
}

TEST_F(ShaderCostTargets, ByName) {
    std::string error;
    ShaderTargets targets = namedShaders(&project, "mesh:Uv1", error);
    ASSERT_EQ(targets.shaders.size(), 1u) << error;
    EXPECT_EQ(targets.shaders[0].key, ShaderPool::getShaderKey(ShaderType::MESH, kTexture));

    // a fork nothing draws has a default variant, by its path with or without the extension
    for (const char* name : {"shaders/Rock", "shaders/Rock.frag", "shaders/Rock.vert"}) {
        targets = namedShaders(&project, name, error);
        ASSERT_EQ(targets.shaders.size(), 1u) << name << ": " << error;
        EXPECT_EQ(shaderBase(targets.shaders[0].key), "shaders/Rock") << name;
    }
    // one an open scene draws has the variants it draws
    addMesh({kTexture, 0}, NULL_ENTITY, "shaders/Rock");
    targets = namedShaders(&project, "shaders/Rock", error);
    ASSERT_EQ(targets.shaders.size(), 2u) << error;
    EXPECT_EQ(ShaderPool::getPropertiesFromKey(targets.shaders[0].key), kTexture);

    targets = namedShaders(&project, "library:toon", error);
    ASSERT_EQ(targets.shaders.size(), 1u) << error;
    EXPECT_EQ(sourceOf(targets.shaders[0].key), ShaderSource::Library);

    EXPECT_TRUE(namedShaders(&project, "library:nope", error).shaders.empty());
    EXPECT_NE(error.find("library:toon"), std::string::npos) << "the names there are: " << error;
    error.clear();
    EXPECT_TRUE(namedShaders(&project, "shaders/Nope", error).shaders.empty());
    EXPECT_NE(error.find("list_shaders"), std::string::npos) << error;
}

// A counted frame lands on the scene's list: every variant one draw adds is the shader's, a listed one the frame did not
// draw shades nothing, and one it drew that no GameObject lists is added (R37, R38)
TEST_F(ShaderCostTargets, FrameShadersJoinTheScenesList) {
    const Entity crates = addMesh({kTexture});
    const Entity behind = addMesh({0});
    const Entity rock = addMesh({kTexture}, NULL_ENTITY, "shaders/Rock");
    const Entity points = addObject();
    open->scene->addComponent<PointsComponent>(points, {});
    const ShaderKey crate = ShaderPool::getShaderKey(ShaderType::MESH, kTexture);
    ShaderKey instanced = crate;
    instanced.properties |= ShaderPool::getAutoInstancingProperty(ShaderType::MESH);
    ShaderKey fading = crate;
    fading.properties |= ShaderPool::getLodFadeProperty();
    const ShaderKey bloom = ShaderPool::getShaderKey(ShaderType::BLOOM, 0);
    ShaderKey otherPoints = *componentShader(&project, open->scene, points, ShaderType::POINTS);
    otherPoints.properties ^= shaderPropertyBit(0);

    std::vector<FrameShader> drawn;
    const auto draw = [&](ShaderKey key, std::optional<double> fragments, Entity entity, const std::string& uncounted = {}) {
        FrameShader shader;
        shader.key = key;
        shader.fragments = fragments;
        shader.uncounted = uncounted;
        shader.entity = entity;
        shader.scene = open->scene;
        shader.fullScreen = entity == NULL_ENTITY;
        drawn.push_back(shader);
    };
    draw(crate, 100.0, crates);
    draw(instanced, 50.0, crates);
    draw(fading, 7.0, crates);
    draw(ShaderPool::getShaderKey(ShaderType::MESH, kTexture, ShaderPool::registerCustomShader("shaders/Rock")), std::nullopt, rock, "it does not compile");
    draw(otherPoints, 30.0, points);
    draw(bloom, 640.0, NULL_ENTITY);
    const ShaderTargets targets = frameShaders(&project, {open}, drawn, 1000.0);

    EXPECT_EQ(targets.framePixels, 1000.0);
    const DrawnShader* shared = drawnBy(targets, crates);
    ASSERT_NE(shared, nullptr);
    EXPECT_EQ(shared->fragments, 157.0) << "instanced and fading draws are the same shader";
    ASSERT_NE(drawnBy(targets, behind), nullptr);
    EXPECT_EQ(drawnBy(targets, behind)->fragments, 0.0);
    ASSERT_NE(drawnBy(targets, rock), nullptr);
    EXPECT_FALSE(drawnBy(targets, rock)->fragments) << "unknown, never zero";
    EXPECT_EQ(drawnBy(targets, rock)->uncounted, "it does not compile");
    ASSERT_NE(drawnBy(targets, points), nullptr);
    EXPECT_EQ(drawnBy(targets, points)->fragments, 30.0) << "the GameObject's own row, whatever bits the list derived";
    const auto pass = std::find_if(targets.shaders.begin(), targets.shaders.end(), [&bloom](const DrawnShader& row) { return row.key == bloom; });
    ASSERT_NE(pass, targets.shaders.end());
    EXPECT_EQ(pass->fragments, 640.0);
    EXPECT_TRUE(pass->entities.empty());
    EXPECT_EQ(targets.shaders.size(), sceneShaders(&project, open).shaders.size() + 1) << "only the pass is new";
}

// Lit's variant for directional lights alone: a fork takes it by a line of its .frag, and what lacks it is told so
TEST_F(ShaderCostTargets, AnOlderCopyOfLitIsToldOfTheDirectionalVariant) {
    const uint64_t lit = shaderPropertyBit(3), shorter = ShaderPool::getDirectionalOnlyProperty();
    const std::string source = "#version 450\n#include \"includes/lights.glsl\"\nvoid main() {}\n", line = "#define LIT_DIRECTIONAL_VARIANT\n";
    DrawnShader drawn{ShaderPool::getShaderKey(ShaderType::MESH, lit, ShaderPool::registerCustomShader("shaders/Rock"))};
    drawn.directionalLights = true;
    struct Case {
        const char* name;
        std::function<void(DrawnShader&, ShaderVersion&)> change;
        bool told = false, takesIt = false;
    };
    std::string& (*const frag)(ShaderVersion&) = [](ShaderVersion& version) -> std::string& { return version.files["shaders/Rock.frag"]; };
    const Case cases[] = {
        {"an older copy", [](DrawnShader&, ShaderVersion&) {}, true},
        {"the line in a comment", [&](DrawnShader&, ShaderVersion& v) { frag(v) += "// " + line; }, true},
        {"with its own copy of the include", [](DrawnShader&, ShaderVersion& v) { v.files["shaders/includes/lights.glsl"] = "#ifdef DIRECTIONAL_LIGHTS_ONLY\n#endif\n"; }, true},
        {"one from before the variant", [](DrawnShader&, ShaderVersion& v) { v.files["shaders/includes/lights.glsl"] = "float a;\n"; }},
        {"with the line", [&](DrawnShader&, ShaderVersion& v) { frag(v) += line; }, false, true},
        {"manifest lines", [&](DrawnShader&, ShaderVersion& v) { frag(v) = "#version 450\n// @shader mesh\n" + line + source.substr(13); }},
        {"a shader of its own", [&](DrawnShader&, ShaderVersion& v) { frag(v) = "#version 450\nvoid main() {}\n"; }},
        {"a point light in the scene", [](DrawnShader& d, ShaderVersion&) { d.directionalLights = false; }},
        {"no light", [](DrawnShader& d, ShaderVersion&) { d.key.properties = shaderPropertyBit(0); }},
        {"tiled lights", [&](DrawnShader& d, ShaderVersion&) { d.key.properties |= ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS); }},
    };
    for (const Case& test : cases) {
        DrawnShader row = drawn;
        ShaderVersion version{"shaders/Rock", ShaderType::MESH, "shaders/Rock.vert", "shaders/Rock.frag", {{"shaders/Rock.frag", source}, {"shaders/Rock.vert", "void main() {}\n"}}};
        test.change(row, version);
        const std::optional<CostFinding> missing = directionalVariantMissing(row, version);
        EXPECT_EQ(missing.has_value(), test.told) << test.name;
        EXPECT_EQ(missing && missing->change.find("#define LIT_DIRECTIONAL_VARIANT") != std::string::npos, test.told) << test.name;
        // whatever the files of today draw with
        for (const uint64_t today : {uint64_t{0}, shorter}) {
            ShaderKey key = row.key;
            key.properties |= today;
            const uint64_t unlit = row.key.properties & lit ? 0 : today;
            const bool tiled = (row.key.properties & ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS)) != 0;
            EXPECT_EQ(directionalVariant(key, version).properties, row.key.properties | (tiled ? today : unlit | (test.takesIt ? shorter : 0))) << test.name;
        }
    }
}

// Two versions of one fork are each measured in the variant the engine draws that version with, whatever the other one is
TEST_F(ShaderCostTargets, AVersionIsMeasuredInTheVariantItDrawsWith) {
    const auto& library = ShaderVariantCompiler::getLibrarySources();
    const std::string frag = library.at("mesh.frag"), vert = library.at("mesh.vert"), line = "#define LIT_DIRECTIONAL_VARIANT\n";
    ASSERT_NE(frag.find(line), std::string::npos);
    std::string older = frag;
    older.erase(older.find(line), line.size());
    const ShaderKey key = ShaderPool::getShaderKey(ShaderType::MESH, shaderPropertyBit(3), ShaderPool::registerCustomShader("shaders/Rock"));
    struct Case {
        const char* name;
        std::string vert, frag;
        bool shorter, levels;   // levels: its vertices are the engine's, so it keeps detail levels and batches
    };
    const Case cases[] = {
        {"as it was copied", vert, frag, true, true},
        {"an edited .vert", vert + "\nconst float EDITED = 1.0;\n", frag, true, false},
        {"a .vert with a manifest line", "// @property wave range(0, 1) 0.5 \"Wave\"\n" + vert, frag, false, false},
        {"an older copy", vert, older, false, true},
    };
    for (const Case& test : cases) {
        SCOPED_TRACE(test.name);
        const ShaderVersion version{"shaders/Rock", ShaderType::MESH, "shaders/Rock.vert", "shaders/Rock.frag", {{"shaders/Rock.frag", test.frag}, {"shaders/Rock.vert", test.vert}}};
        EXPECT_EQ((directionalVariant(key, version).properties & ShaderPool::getDirectionalOnlyProperty()) != 0, test.shorter);
        const std::string alias = ShaderVersions::aliasOf(version.shader, "before");
        ShaderSourceOverrides::set(alias, ShaderVersions::as(version, alias));
        {
            const ShaderManifests::DrawnScope drawing;
            EXPECT_EQ(RenderSystem::supportsDirectionalOnly(alias), test.shorter) << "what the engine draws it with";
            EXPECT_EQ(RenderSystem::getVertexStage(alias).engine, test.levels);
        }
        ShaderSourceOverrides::set(alias, nullptr);
    }
}

// Which scene a variant is from: one point light is enough for the longer one
TEST_F(ShaderCostTargets, TheScenesLightsAreKnown) {
    const Entity cube = addLitCube(LightType::DIRECTIONAL, "shaders/Rock");
    std::string error;
    const auto directional = [&](const ShaderTargets& targets) { return targets.shaders.size() == 1 && targets.shaders.front().directionalLights; };
    EXPECT_TRUE(directional(entityShaders(&project, open, cube)));
    EXPECT_TRUE(directional(namedShaders(&project, "shaders/Rock", error))) << error;
    LightComponent lamp;
    lamp.type = LightType::POINT;
    open->scene->addComponent<LightComponent>(addObject(), lamp);
    open->scene->getSystem<RenderSystem>()->update(0.0);
    EXPECT_FALSE(directional(entityShaders(&project, open, cube)));
    EXPECT_FALSE(directional(namedShaders(&project, "shaders/Rock", error))) << error;
}

// R22: with the Recommended cuts a Low device lights by object lists and a better one by tiles, whatever this computer does
TEST_F(ShaderCostTargets, VariantsAreOfTheMainGpusTier) {
    useRecommendedCuts();
    const Entity cube = addLitCube();
    const uint64_t tiled = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS);
    const MeshComponent& mesh = open->scene->getComponent<MeshComponent>(cube);
    const uint64_t loaded = mesh.submeshes[0].shaderProperties;
    const uint32_t revision = QualityResolver::getRevision();
    const auto lit = [&](const std::string& gpu) { return submeshShader(&project, open->scene, cube, 0, gpu).value().properties; };
    EXPECT_FALSE(lit("Mali-G57") & tiled);
    EXPECT_TRUE(lit("Mali-G615") & tiled);
    EXPECT_TRUE(lit("Immortalis-G925") & tiled);
    EXPECT_EQ(lit(""), lit("Mali-G57")) << "the project's main GPU";
    // R48: a phone a game ran on says its tier itself, and that wins over its GPU's
    EXPECT_EQ(submeshShader(&project, open->scene, cube, 0, CostDevice("Mali-G57 MC2", DeviceTier::High))->properties, lit("Immortalis-G925"));
    for (const char* gpu : {"Mali-G57", "Mali-G615"}) {
        const ShaderTargets targets = sceneShaders(&project, open, gpu);
        ASSERT_TRUE(targets.tier);
        EXPECT_EQ(targets.tier->gpu, gpu);
        ASSERT_NE(drawnBy(targets, cube), nullptr);
        EXPECT_EQ(drawnBy(targets, cube)->key.properties, lit(gpu)) << gpu << ": the list and the Inspector agree";
    }
    // while it loads too
    open->scene->getComponent<MeshComponent>(cube).loaded = false;
    EXPECT_FALSE(drawnBy(entityShaders(&project, open, cube, -1, "Mali-G57"), cube)->key.properties & tiled);
    EXPECT_TRUE(drawnBy(entityShaders(&project, open, cube, -1, "Mali-G615"), cube)->key.properties & tiled);

    EXPECT_EQ(mesh.submeshes[0].shaderProperties, loaded);
    EXPECT_FALSE(mesh.needVariantReload);
    EXPECT_FALSE(open->isModified) << "asking changes nothing";
    EXPECT_EQ(QualityResolver::getRevision(), revision);
    EXPECT_FALSE(Device::isTierApplied());
}

// A Build Profile's variants are those of its own settings; the editor goes on with the project's
TEST_F(ShaderCostTargets, ABuildProfilesSettingsDecideTheVariants) {
    useRecommendedCuts();
    const Entity cube = addLitCube();
    const uint64_t tiled = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS);
    const LightMode mode = project.settings().getLightMode();
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(project);
    DeviceSettings devices = profile->settings().getDeviceSettings();
    devices.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)] = DeviceTier::Medium;
    profile->settings().setDeviceSettings(devices);
    const auto lit = [&](const Project* settings) {
        const ShaderTargets targets = sceneShaders(&project, open, "Mali-G57", settings);
        EXPECT_TRUE(targets.tier && targets.tier->tier == (settings ? DeviceTier::Medium : DeviceTier::Low));
        const DrawnShader* drawn = drawnBy(targets, cube);
        EXPECT_NE(drawn, nullptr);
        return drawn ? drawn->key.properties : 0;
    };
    EXPECT_FALSE(lit(nullptr) & tiled);
    EXPECT_TRUE(lit(profile.get()) & tiled);
    profile->settings().setLightMode(LightMode::PER_OBJECT);
    EXPECT_FALSE(lit(profile.get()) & tiled);

    // what a frame of this editor drew with the project's variant counts for the profile's
    profile->settings().setLightMode(mode);
    const MeshComponent& mesh = open->scene->getComponent<MeshComponent>(cube);
    FrameShader color;
    color.key = ShaderPool::getShaderKey(ShaderType::MESH, mesh.submeshes[0].shaderProperties);
    color.fragments = 50.0;
    color.entity = cube;
    color.scene = open->scene;
    const ShaderTargets frame = frameShaders(&project, {open}, {color}, 100.0, "Mali-G57", profile.get());
    const DrawnShader* drawn = drawnBy(frame, cube);
    ASSERT_NE(drawn, nullptr);
    EXPECT_TRUE(drawn->key.properties & tiled);
    EXPECT_EQ(drawn->fragments, std::optional<double>(50.0));

    EXPECT_EQ(project.settings().getLightMode(), mode);
    EXPECT_EQ(LightingTiers::getLightMode(), mode);
    EXPECT_FALSE(mesh.needVariantReload);
    EXPECT_FALSE(open->isModified);
}

// #1893: an Android phone at the Low shadow tier draws with that tier's own variant ('Lim'), not with this computer's;
// where the project or the scene gives it a better tier, with the general one
TEST_F(ShaderCostTargets, AnAndroidPhonesLowShadowsHaveTheirOwnVariant) {
    const Entity cube = addLitCube(LightType::POINT, {}, true);
    const uint64_t low = ShaderPool::getShadowsLowProperty(), high = ShaderPool::getShadowsHQProperty(), shadows = shaderPropertyBit(4);
    const int android = static_cast<int>(Platform::Android);
    const ShadowTier before = ShadowTiers::getPlatformTier(android);
    const auto listed = [&] {
        const ShaderTargets targets = sceneShaders(&project, open, "Mali-G57");
        EXPECT_TRUE(targets.tier && targets.tier->tier == DeviceTier::Low);
        const DrawnShader* drawn = drawnBy(targets, cube);
        EXPECT_NE(drawn, nullptr);
        if (!drawn) return std::pair<uint64_t, std::string>();
        if (const std::optional<ShaderKey> own = submeshShader(&project, open->scene, cube, 0, "Mali-G57")) {
            EXPECT_EQ(own->properties, drawn->key.properties) << "the Inspector agrees";
        }
        return std::pair(drawn->key.properties & (shadows | low | high), shaderName(drawn->key));
    };
    EXPECT_FALSE(open->scene->getComponent<MeshComponent>(cube).submeshes[0].shaderProperties & low) << "a computer never draws with it";
    ShadowTiers::setPlatformTier(android, ShadowTier::LOW);
    EXPECT_EQ(listed().first, shadows | low);
    EXPECT_NE(listed().second.find("Lim"), std::string::npos) << listed().second;
    ShadowTiers::setPlatformTier(android, ShadowTier::MEDIUM);
    EXPECT_EQ(listed().first, shadows);
    ShadowTiers::setPlatformTier(android, ShadowTier::LOW);
    open->scene->setShadowQuality(ShadowQuality::MEDIUM);
    EXPECT_EQ(listed().first, shadows) << "the scene asks for Medium itself";
    // while it loads too
    open->scene->setShadowQuality(ShadowQuality::AUTO);
    open->scene->getComponent<MeshComponent>(cube).loaded = false;
    EXPECT_EQ(listed().first, shadows | low);
    ShadowTiers::setPlatformTier(android, before);
}

// Play's simulated tier is what is drawn: it wins over the main GPU's
TEST_F(ShaderCostTargets, ASimulatedTierWins) {
    useRecommendedCuts();
    const Entity cube = addLitCube();
    const uint64_t tiled = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS);
    DeviceSimulation simulation;
    simulation.platform = Platform::Android;
    simulation.tier = DeviceTier::Medium;
    Device::setSimulation(simulation);
    const ShaderTargets targets = sceneShaders(&project, open, "Mali-G57");
    ASSERT_TRUE(targets.tier);
    EXPECT_EQ(targets.tier->tier, DeviceTier::Medium);
    EXPECT_EQ(targets.tier->source, CostTier::Source::Simulated);
    EXPECT_TRUE(drawnBy(targets, cube)->key.properties & tiled);
}

// The passes follow the tier too, and one it does not draw is named instead of listed
TEST_F(ShaderCostTargets, PassesTheTierDoesNotDrawAreNamed) {
    useRecommendedCuts();
    open->scene->setSSAOEnabled(true);
    addVolumetricFog();
    const ShaderTargets low = sceneShaders(&project, open, "Mali-G57");
    const ShaderTargets high = sceneShaders(&project, open, "Immortalis-G925");
    for (const char* pass : {"ssao", "volumetricfog"}) {
        EXPECT_TRUE(has(passes(high), pass)) << pass;
        EXPECT_FALSE(has(high.skippedPasses, pass)) << pass;
        EXPECT_FALSE(has(passes(low), pass)) << pass;
        EXPECT_TRUE(has(low.skippedPasses, pass)) << pass;
    }
    EXPECT_FLOAT_EQ(low.renderScale, 0.5f);
    EXPECT_FLOAT_EQ(high.renderScale, 1.0f);
}

// A Fixed Resolution draws at its own size on every tier: no word of the tier's render scale then
TEST_F(ShaderCostTargets, AFixedResolutionTakesNoRenderScale) {
    useRecommendedCuts();
    const auto renderScale = [this](bool said) {
        ShaderTargets low = sceneShaders(&project, open, "Mali-G57");
        EXPECT_TRUE(low.tier);
        low.framePixels = 1000.0;
        EXPECT_EQ(tierFrameText(low).find("of its width and height") != std::string::npos, said) << tierFrameText(low);
        return low.renderScale;
    };
    EXPECT_FLOAT_EQ(renderScale(true), 0.5f);
    open->scene->setFixedResolutionSize(640, 360);
    open->scene->setFixedResolutionEnabled(true);
    EXPECT_FLOAT_EQ(renderScale(false), 1.0f) << "the scene's own";
    open->scene->setFixedResolutionEnabled(false);
    EXPECT_FLOAT_EQ(renderScale(true), 0.5f);

    DeviceSettings settings = project.settings().getDeviceSettings();
    settings.fixedResolution.width = 640;
    settings.fixedResolution.height = 360;
    project.settings().setDeviceSettings(settings);
    EXPECT_FLOAT_EQ(renderScale(false), 1.0f) << "the project's";
    open->scene->setFixedResolutionSize(0, 0);
    open->scene->setFixedResolutionEnabled(true);
    EXPECT_FLOAT_EQ(renderScale(true), 0.5f) << "off for this scene";
}

// A frame is drawn as this computer draws it: its counts land on the phone's variant, a pass only the phone has is
// unknown, and one only the computer has is not a row
TEST_F(ShaderCostTargets, FrameCountsReachThePhonesVariant) {
    useRecommendedCuts();
    open->scene->setSSAOEnabled(true);   // before the cube: a loaded one loads again for it
    addVolumetricFog();
    const Entity cube = addLitCube();
    std::vector<FrameShader> drawn;
    const auto draw = [&](ShaderKey key, double fragments, Entity entity) {
        FrameShader shader;
        shader.key = key;
        shader.fragments = fragments;
        shader.entity = entity;
        shader.scene = open->scene;
        shader.fullScreen = entity == NULL_ENTITY;
        drawn.push_back(shader);
    };
    const MeshComponent& mesh = open->scene->getComponent<MeshComponent>(cube);
    const Submesh& submesh = mesh.submeshes[0];
    const std::string shader = RenderSystem::getSubmeshShaderReference(mesh, submesh, "", MaterialPbr::getDefinesFromBits(submesh.litDefineBits));
    const ShaderKey here = ShaderPool::getShaderKey(ShaderType::MESH, submesh.shaderProperties, ShaderPool::registerCustomShader(shader));
    ShaderKey instanced = here;
    instanced.properties |= ShaderPool::getAutoInstancingProperty(ShaderType::MESH);
    draw(here, 100.0, cube);
    draw(instanced, 20.0, cube);
    draw(ShaderPool::getShaderKey(ShaderType::SSAO, 0), 640.0, NULL_ENTITY);
    draw(ShaderPool::getShaderKey(ShaderType::BLIT, 0), 1000.0, NULL_ENTITY);   // the fog's copy of the colour

    const ShaderTargets medium = frameShaders(&project, {open}, drawn, 1000.0, "Mali-G615");
    ASSERT_NE(drawnBy(medium, cube), nullptr);
    EXPECT_NE(drawnBy(medium, cube)->key.properties, here.properties) << "tiles here, or on the phone";
    EXPECT_EQ(drawnBy(medium, cube)->fragments, 120.0);

    const ShaderTargets low = frameShaders(&project, {open}, drawn, 1000.0, "Mali-G57");
    EXPECT_EQ(drawnBy(low, cube)->fragments, 120.0);
    EXPECT_FALSE(has(passes(low), "ssao"));
    EXPECT_TRUE(has(low.skippedPasses, "ssao"));
    // the render scale's upscale is the phone's alone, and not the copy the fog made here
    const auto upscale = std::find_if(low.shaders.begin(), low.shaders.end(), [](const DrawnShader& row) { return row.pass == "blit"; });
    ASSERT_NE(upscale, low.shaders.end());
    EXPECT_NE(upscale->key.properties, 0u);
    EXPECT_FALSE(upscale->fragments) << "unknown, never zero";
    EXPECT_NE(upscale->uncounted.find("only the phone"), std::string::npos) << upscale->uncounted;
}

// The HUD scene the game draws over the level: its shaders are the frame's, its GameObjects its own
TEST_F(ShaderCostTargets, FrameShadersOfALayerScene) {
    const uint32_t levelId = open->id;
    addMesh({kTexture});
    // as a scene opened for its level: the new scene of the menu closes the one before it
    SceneProject hud;
    hud.id = levelId + 1;
    hud.name = "Hud";
    hud.scene = new Scene();
    hud.sceneType = SceneType::SCENE_UI;
    project.getScenes().push_back(hud);
    open = project.getScene(hud.id);
    const Entity gauge = addMesh({0});
    SceneProject* level = project.getScene(levelId);
    FrameShader shader;
    shader.key = ShaderPool::getShaderKey(ShaderType::MESH, 0);
    shader.fragments = 12.0;
    shader.entity = gauge;
    shader.scene = open->scene;
    const ShaderTargets targets = frameShaders(&project, {level, open}, {shader}, 100.0);
    const auto row = std::find_if(targets.shaders.begin(), targets.shaders.end(), [&shader](const DrawnShader& listed) { return listed.key == shader.key; });
    ASSERT_NE(row, targets.shaders.end());
    EXPECT_EQ(row->sceneId, open->id);
    EXPECT_EQ(row->entities, std::vector<Entity>{gauge});
    EXPECT_EQ(row->fragments, 12.0);
}

// Scope Project: what the open scenes draw, then the project's own shaders nothing draws
TEST_F(ShaderCostTargets, ProjectListsShadersNoSceneDraws) {
    const Entity crate = addMesh({kTexture});
    const ShaderTargets targets = projectShaders(&project);
    ASSERT_NE(drawnBy(targets, crate), nullptr);
    EXPECT_EQ(drawnBy(targets, crate)->sceneId, open->id);
    const auto rock = std::find_if(targets.shaders.begin(), targets.shaders.end(), [](const DrawnShader& row) { return shaderBase(row.key) == "shaders/Rock"; });
    ASSERT_NE(rock, targets.shaders.end());
    EXPECT_TRUE(rock->entities.empty());
    EXPECT_EQ(shaderFile(&project, rock->key), "assets/shaders/Rock.frag");
    EXPECT_EQ(shaderFile(&project, drawnBy(targets, crate)->key), "");
    EXPECT_EQ(shaderName(drawnBy(targets, crate)->key), "mesh:Uv1");
}

// What Fork copies and what it then points at the copy: every GameObject of the row
TEST_F(ShaderCostTargets, ForkTargets) {
    const Entity first = addMesh({kTexture});
    const Entity second = addMesh({kTexture});
    ShaderTargets targets = sceneShaders(&project, open);
    ForkTarget fork = forkTarget(open, *drawnBy(targets, first));
    EXPECT_EQ(fork.kind, ForkTarget::Kind::Component);
    EXPECT_EQ(fork.library, "");
    ASSERT_EQ(fork.uses.size(), 2u);
    EXPECT_EQ(fork.uses[0].entity, first);
    EXPECT_EQ(fork.uses[1].entity, second);

    // a library shader is the material's
    const Entity water = addMesh({kTexture, kTexture});
    open->scene->getComponent<MeshComponent>(water).submeshes[1].material.shader = "library:toon";
    targets = entityShaders(&project, open, water, 1);
    ASSERT_EQ(targets.shaders.size(), 1u);
    fork = forkTarget(open, targets.shaders[0]);
    EXPECT_EQ(fork.kind, ForkTarget::Kind::Material);
    EXPECT_EQ(fork.library, "library:toon");
    ASSERT_EQ(fork.uses.size(), 1u);
    EXPECT_EQ(fork.uses[0].submesh, 1);

    const Entity rock = addMesh({kTexture}, NULL_ENTITY, "shaders/Rock");
    targets = sceneShaders(&project, open);
    EXPECT_EQ(forkTarget(open, *drawnBy(targets, rock)).kind, ForkTarget::Kind::None) << "the project's own already";
    PostProcessPass crt;
    crt.shader = "library:crt";
    open->scene->setPostProcessPasses({crt});
    for (const DrawnShader& drawn : sceneShaders(&project, open).shaders) {
        if (drawn.pass != "post_process") continue;
        fork = forkTarget(open, drawn);
        EXPECT_EQ(fork.kind, ForkTarget::Kind::PostProcess);
        EXPECT_EQ(fork.pass, 0);
    }
}

// Fork is one step: the files and every user, and undo takes both back
TEST_F(ShaderCostTargets, ForkIsOneUndoStep) {
    const Entity first = addMesh({kTexture});
    const Entity second = addMesh({kTexture});
    const ShaderTargets targets = sceneShaders(&project, open);
    std::unique_ptr<ForkShaderCmd> command = forkCommand(&project, open, forkTarget(open, *drawnBy(targets, first)), "shaders", "Crate", false);
    ASSERT_NE(command, nullptr);
    ASSERT_TRUE(command->isValid()) << command->getError();
    ASSERT_TRUE(command->execute());
    for (Entity entity : {first, second}) EXPECT_EQ(open->scene->getComponent<MeshComponent>(entity).customShader, "shaders/Crate");
    EXPECT_TRUE(fs::exists(dir.path() / "shaders" / "Crate.frag"));
    command->undo();
    for (Entity entity : {first, second}) EXPECT_EQ(open->scene->getComponent<MeshComponent>(entity).customShader, "");
    EXPECT_FALSE(fs::exists(dir.path() / "shaders" / "Crate.frag"));
}

// A material linked to a .material file is written there by the caller, for every GameObject of the row: by the undo
// too, which deletes the copy the file would go on naming, and by the redo
TEST_F(ShaderCostTargets, ForkTellsOfItsMaterialsOnUndoToo) {
    const Entity water = addMesh({kTexture});
    const Entity pond = addMesh({kTexture});
    for (Entity entity : {water, pond}) open->scene->getComponent<MeshComponent>(entity).submeshes[0].material.shader = "library:toon";
    const ShaderTargets targets = sceneShaders(&project, open);
    std::vector<std::pair<Entity, std::string>> written;
    const auto changed = [&](const ForkTarget::Use& use) {
        written.emplace_back(use.entity, open->scene->getComponent<MeshComponent>(use.entity).submeshes[use.submesh].material.shader);
    };
    const auto told = [&written](const std::vector<std::pair<Entity, std::string>>& expected) {
        std::sort(written.begin(), written.end());
        EXPECT_EQ(written, expected);
        written.clear();
    };
    std::unique_ptr<ForkShaderCmd> command = forkCommand(&project, open, forkTarget(open, *drawnBy(targets, water)), "shaders", "Ink", false, changed);
    ASSERT_NE(command, nullptr);
    ASSERT_TRUE(command->execute());
    told({{water, "shaders/Ink"}, {pond, "shaders/Ink"}});
    command->undo();
    told({{water, "library:toon"}, {pond, "library:toon"}});
    ASSERT_TRUE(command->execute());
    told({{water, "shaders/Ink"}, {pond, "shaders/Ink"}});
}

}
