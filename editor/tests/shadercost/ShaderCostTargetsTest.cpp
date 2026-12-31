// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Which shader variants a GameObject, a scene and a shader's name stand for (docs/specs/S108-shader-cost.md R21, R22),
// without a device: a loaded mesh is one whose submeshes hold what a draw leaves on them.

#include "shadercost/ShaderCostTargets.h"

#include "Project.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/PointsComponent.h"
#include "component/Transform.h"
#include "pool/ShaderPool.h"
#include "render/shadow/ShadowTiers.h"
#include "subsystem/MeshSystem.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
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
    // (3 'Puc', 4 'Shw', 6 'Nor') an Android phone's shadows are Low by default, with a variant of their own
    if (!highFilters) {
        const uint64_t shadowed = kTexture | shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6);
        const ShaderKey desktop = ShaderPool::getShaderKey(ShaderType::MESH, shadowed | ShaderPool::getShadowsHQProperty());
        EXPECT_EQ(ShaderPool::getPropertiesFromKey(phoneVariant(desktop)), shadowed | ShaderPool::getShadowsLowProperty());
        ShadowTiers::setPlatformTier(static_cast<int>(Platform::Android), ShadowTier::MEDIUM);
        EXPECT_EQ(ShaderPool::getPropertiesFromKey(phoneVariant(desktop)), shadowed);
        ShadowTiers::setPlatformTier(static_cast<int>(Platform::Android), ShadowTier::LOW);
    }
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
    EXPECT_FALSE(submeshShader(&project, open->scene, mesh, 0)) << "the Inspector waits";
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
    EXPECT_EQ(componentShader(open->scene, points, ShaderType::POINTS), drawnBy(targets, points)->key);
    EXPECT_FALSE(componentShader(open->scene, points, ShaderType::UI));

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

}
