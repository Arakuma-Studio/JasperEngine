// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// What GameObject > Create (CreateEntityCmd) makes, and deleting parts of it: the 3D Object
// Cone and Quad sizes (#77), an On-Screen Stick whose knob is not clipped by its base (#570),
// a Button's label deleted on its own, undoably (#590), a library shader's parameters set on a
// Sprite whose quad no frame has built yet (#36), and that Sprite's texture to the project's
// reference walks (moving the file, saving, Referenced Only, Find References) from the start.

#include "UndoFakeCommand.h"

#include "Catalog.h"
#include "Project.h"
#include "command/CommandHandle.h"
#include "command/type/AddComponentCmd.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/DeleteEntityCmd.h"
#include "command/type/MeshChangeCmd.h"
#include "Stream.h"
#include "asset/AssetIndex.h"
#include "asset/AssetOps.h"
#include "component/ButtonComponent.h"
#include "component/MeshComponent.h"
#include "component/OnScreenControlComponents.h"
#include "component/RectTransformComponent.h"
#include "component/SpriteComponent.h"
#include "component/TextComponent.h"
#include "component/Transform.h"
#include "export/AssetStripping.h"
#include "mcp/McpValues.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace CreateEntityCmdTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    class CreateEntityCmdTest : public ::testing::Test {
    protected:
        UndoStatics statics;
        jasperengine::test::TestTempDir dir{"create-entity-cmd"};
        std::unique_ptr<Project> project;
        SceneProject* scene = nullptr;

        void SetUp() override {
            fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", dir.path(),
                     fs::copy_options::recursive | fs::copy_options::overwrite_existing);
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
            for (SceneProject& candidate : project->getScenes()) {
                if (!candidate.filepath.empty() && !candidate.scene)
                    project->loadScene(candidate.filepath, false, false, true);
            }
            for (SceneProject& candidate : project->getScenes()) {
                if (candidate.scene && candidate.name == "Main Scene") scene = &candidate;
            }
            ASSERT_NE(scene, nullptr);
            project->setSelectedSceneId(scene->id);
        }

        void TearDown() override {
            if (project) closeProject(*project);
            project.reset();
        }

        CommandHistory* history() { return CommandHandle::get(scene->id); }

        Entity create(EntityCreationType type, const std::string& name) {
            auto* cmd = new CreateEntityCmd(project.get(), scene->id, name, type);
            EXPECT_TRUE(history()->addCommandNoMerge(cmd));
            return cmd->getEntity();
        }

        // the extent of the mesh's vertices along each axis
        Vector3 meshSize(Entity entity) {
            MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(entity);
            const float big = std::numeric_limits<float>::max();
            Vector3 low(big, big, big), high(-big, -big, -big);
            const unsigned int count = mesh.buffer.getCount();
            for (unsigned int i = 0; i < count; i++) {
                const Vector3 p = mesh.buffer.getVector3(AttributeType::POSITION, i);
                low = Vector3(std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z));
                high = Vector3(std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z));
            }
            return high - low;
        }
    };

}

TEST_F(CreateEntityCmdTest, ConeAndQuadAreOneUnitPrimitives) {
    const Entity cone = create(EntityCreationType::CONE, "Cone");
    ASSERT_NE(scene->scene->findComponent<MeshComponent>(cone), nullptr);
    const Vector3 coneSize = meshSize(cone);
    EXPECT_NEAR(coneSize.x, 1.0f, 1e-3f);
    EXPECT_NEAR(coneSize.y, 1.0f, 1e-3f);
    EXPECT_NEAR(coneSize.z, 1.0f, 1e-3f);
    // the apex: no vertex of the top ring is off the axis
    MeshComponent& coneMesh = scene->scene->getComponent<MeshComponent>(cone);
    for (unsigned int i = 0; i < coneMesh.buffer.getCount(); i++) {
        const Vector3 p = coneMesh.buffer.getVector3(AttributeType::POSITION, i);
        if (p.y > 0.499f) {
            EXPECT_NEAR(p.x, 0.0f, 1e-4f);
            EXPECT_NEAR(p.z, 0.0f, 1e-4f);
        }
    }

    // Unity's Quad: 1 x 1, upright (in XY), flat in Z
    const Entity quad = create(EntityCreationType::QUAD, "Quad");
    ASSERT_NE(scene->scene->findComponent<MeshComponent>(quad), nullptr);
    const Vector3 quadSize = meshSize(quad);
    EXPECT_NEAR(quadSize.x, 1.0f, 1e-3f);
    EXPECT_NEAR(quadSize.y, 1.0f, 1e-3f);
    EXPECT_NEAR(quadSize.z, 0.0f, 1e-3f);
}

TEST_F(CreateEntityCmdTest, OnScreenStickBaseAndKnobIgnoreTheParentImageScissor) {
    for (EntityCreationType type : {EntityCreationType::ONSCREEN_STICK_FIXED, EntityCreationType::ONSCREEN_STICK_FLOATING,
                                    EntityCreationType::ONSCREEN_STICK_DYNAMIC}) {
        const Entity stick = create(type, "On-Screen Stick");
        const OnScreenStickComponent& component = scene->scene->getComponent<OnScreenStickComponent>(stick);
        ASSERT_NE(component.background, NULL_ENTITY);
        ASSERT_NE(component.handle, NULL_ENTITY);
        // the knob at full tilt reaches past the base's rect, a floating base past the area's
        EXPECT_TRUE(scene->scene->getComponent<RectTransformComponent>(component.handle).ignoreScissor);
        EXPECT_TRUE(scene->scene->getComponent<RectTransformComponent>(component.background).ignoreScissor);
    }
}

TEST_F(CreateEntityCmdTest, AButtonLabelDeletesAloneAndUndoGivesItBack) {
    const Entity button = create(EntityCreationType::ONSCREEN_BUTTON, "On-Screen Button");
    const Entity label = scene->scene->getComponent<ButtonComponent>(button).label;
    ASSERT_NE(label, NULL_ENTITY);
    ASSERT_NE(scene->scene->findComponent<TextComponent>(label), nullptr);

    ASSERT_TRUE(history()->addCommandNoMerge(new DeleteEntityCmd(project.get(), scene->id, label)));
    EXPECT_FALSE(scene->scene->isEntityCreated(label)) << "the label is deleted";
    EXPECT_TRUE(scene->scene->isEntityCreated(button)) << "the Button stays";
    EXPECT_EQ(scene->scene->getComponent<ButtonComponent>(button).label, NULL_ENTITY) << "the Button has no label";

    ASSERT_TRUE(history()->undo());
    const Entity restored = scene->scene->getComponent<ButtonComponent>(button).label;
    ASSERT_NE(restored, NULL_ENTITY) << "undo gives the label back";
    EXPECT_TRUE(scene->scene->isEntityCreated(restored));
    EXPECT_NE(scene->scene->findComponent<TextComponent>(restored), nullptr);
    EXPECT_EQ(scene->scene->getComponent<Transform>(restored).parent, button);

    ASSERT_TRUE(history()->redo());
    EXPECT_EQ(scene->scene->getComponent<ButtonComponent>(button).label, NULL_ENTITY) << "redo deletes it again";
    EXPECT_FALSE(scene->scene->isEntityCreated(restored));

    // the Button with its label: both go, as before
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(history()->addCommandNoMerge(new DeleteEntityCmd(project.get(), scene->id, button)));
    EXPECT_FALSE(scene->scene->isEntityCreated(button));
    EXPECT_FALSE(scene->scene->isEntityCreated(restored));
}


// #36 (test_pixel_fx_inspector_ui's race): a Sprite just made holds its material in submeshes[0]
// before a frame builds its quad (not until its texture has loaded, which a loaded CI runner takes
// long for). A library shader set there is the one its shader parameters are read
// against: a choice by its name stores its index. They were read against the scene's shader, which
// has no such choice ("outlineColorFrom" takes a number or up to 4 numbers).
TEST_F(CreateEntityCmdTest, AnUnbuiltSpritesShaderParametersAreItsShaders) {
    const Entity sprite = create(EntityCreationType::SPRITE, "Hero");
    MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(sprite);
    ASSERT_EQ(mesh.buffer.getCount(), 0u) << "no frame has built the quad";
    mesh.submeshes[0].material.shader = "library:sprite";
    mesh.submeshes[0].material.shaderFeatures = {"DISSOLVE", "OUTLINE", "OUTLINE_STYLE_PIXEL4"};
    const std::string name = "submeshes[0].material.shaderParams";
    EXPECT_EQ(Catalog::getShaderReferenceForProperty(scene->scene, sprite, ComponentType::MeshComponent, name), "library:sprite");

    const PropertyData property = Catalog::getProperty(scene->scene, sprite, ComponentType::MeshComponent, name);
    std::string error;
    Command* cmd = mcp::McpValues::buildPropertyCommand(project.get(), scene->id, sprite, ComponentType::MeshComponent, name, property,
                                                        mcp::Json{{"outlineColorFrom", "Ramp darkest"}}, error);
    ASSERT_NE(cmd, nullptr) << error;
    ASSERT_TRUE(history()->addCommandNoMerge(cmd));
    const ShaderUniformValues& params = scene->scene->getComponent<MeshComponent>(sprite).submeshes[0].material.shaderParams;
    const auto stored = std::find_if(params.begin(), params.end(), [](const auto& entry) { return entry.first == "outlineColorFrom"; });
    ASSERT_NE(stored, params.end());
    EXPECT_EQ(stored->second.x, 1.0f) << "a choice set by its name stores its index";
}

// What GameObject > Create and Add Component make on a Mesh whose geometry a frame builds (a
// Sprite, a Mesh Polygon, a Tilemap) has the submesh count the saved GameObject loads with: its
// material in submeshes[0] is then the mesh's to every reader before that frame. They had 0 where a
// load gives 1, and the readers that walk the count missed it
TEST_F(CreateEntityCmdTest, AGeneratedMeshHasTheSubmeshCountItLoadsWith) {
    struct Kind { EntityCreationType type; const char* name; };
    const std::vector<Kind> kinds = {
        {EntityCreationType::SPRITE, "Sprite"}, {EntityCreationType::SPRITE_BATCH, "Sprite Batch"},
        {EntityCreationType::FLUID_SIMULATION, "Fluid"}, {EntityCreationType::TITLE_ART_SPRITE, "Title Art"},
        {EntityCreationType::MESH_POLYGON, "Mesh Polygon"}, {EntityCreationType::TILEMAP, "Free Tilemap"}};
    for (const Kind& kind : kinds) {
        const Entity entity = create(kind.type, kind.name);
        const MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(entity);
        EXPECT_EQ(mesh.buffer.getCount(), 0u) << kind.name << ": no frame has built the geometry";
        EXPECT_EQ(mesh.numSubmeshes, Stream::savedSubmeshCount(mesh, scene->scene, scene->scene->getSignature(entity))) << kind.name;
        EXPECT_EQ(mesh.numSubmeshes, 1u) << kind.name;
    }
    // Add Component: a Mesh, then a Sprite on it
    const Entity added = create(EntityCreationType::EMPTY, "Added");
    ASSERT_TRUE(history()->addCommandNoMerge(new AddComponentCmd(project.get(), scene->id, added, ComponentType::MeshComponent)));
    ASSERT_TRUE(history()->addCommandNoMerge(new AddComponentCmd(project.get(), scene->id, added, ComponentType::SpriteComponent)));
    EXPECT_EQ(scene->scene->getComponent<MeshComponent>(added).numSubmeshes, 1u) << "Add Component";
}

// A texture assigned to a Sprite before a frame builds its quad (an MCP call right after
// create_entity, a drop before the texture loaded) is a reference like any other: moving the file
// takes the Sprite along, a save writes its GUID, Referenced Only ships it and Find References
// (and a delete's warning) lists it. Each walk read only the submeshes below the count (0 then)
TEST_F(CreateEntityCmdTest, AnUnbuiltSpritesTextureIsAReferenceFromTheStart) {
    struct Kind { EntityCreationType type; const char* name; };
    const std::vector<Kind> kinds = {
        {EntityCreationType::SPRITE, "Sprite"}, {EntityCreationType::SPRITE_BATCH, "Sprite Batch"},
        {EntityCreationType::FLUID_SIMULATION, "Fluid"}, {EntityCreationType::MESH_POLYGON, "Mesh Polygon"},
        {EntityCreationType::EMPTY, "Add Component"}};
    AssetStrippingSettings stripping;
    stripping.mode = AssetStrippingMode::ReferencedOnly;
    project->setAssetStripping(stripping);
    int n = 0;
    for (const Kind& kind : kinds) {
        SCOPED_TRACE(kind.name);
        const std::string file = "textures/unbuilt_" + std::to_string(n) + ".png";
        const std::string moved = "textures/moved_" + std::to_string(n++) + ".png";
        fs::create_directories(dir.path() / "assets/textures");
        std::ofstream(dir.path() / "assets" / file, std::ios::binary) << "png " << kind.name;
        project->onAssetFilesChanged(project->getAssetDatabase().importAssets(dir.path() / "assets" / file));
        const Guid guid = project->getAssetDatabase().getAssetGuid(dir.path() / "assets" / file);
        ASSERT_FALSE(guid.isNull());

        const Entity entity = create(kind.type, kind.name);
        if (kind.type == EntityCreationType::EMPTY) {
            ASSERT_TRUE(history()->addCommandNoMerge(new AddComponentCmd(project.get(), scene->id, entity, ComponentType::MeshComponent)));
            ASSERT_TRUE(history()->addCommandNoMerge(new AddComponentCmd(project.get(), scene->id, entity, ComponentType::SpriteComponent)));
        }
        MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(entity);
        ASSERT_EQ(mesh.buffer.getCount(), 0u) << "no frame has built the quad";
        mesh.submeshes[0].material.baseColorTexture = Texture(file);
        scene->isModified = true;

        // Find References, which a delete's warning asks
        project->getAssetIndex().waitUntilReady();
        const std::vector<DepEdge> users = project->getAssetIndex().referencesTo(guid, "assets/" + file, false, 100);
        EXPECT_TRUE(std::any_of(users.begin(), users.end(), [&](const DepEdge& edge) { return edge.component == "MeshComponent"; }))
            << users.size() << " references";
        // Referenced Only
        EXPECT_EQ(AssetStrippingPlan::make(*project).leftOutReason("assets/" + file), "");
        // moving the file
        ASSERT_TRUE(AssetOps::move(*project, dir.path() / "assets" / file, dir.path() / "assets" / moved).ok);
        EXPECT_EQ(scene->scene->getComponent<MeshComponent>(entity).submeshes[0].material.baseColorTexture.getPath(), moved);
        // the save
        std::string error;
        ASSERT_TRUE(project->saveSceneNow(scene->id, {}, &error)) << error;
        fs::path saved = scene->filepath;
        if (saved.is_relative()) saved = dir.path() / saved;
        std::ifstream in(saved, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_NE(text.find(guid.str()), std::string::npos) << "the saved scene names the texture by its GUID";
        EXPECT_NE(text.find(moved), std::string::npos);
    }
}

// A Mesh whose generator has not run keeps its material in submeshes[0] below a count of 0 (a
// Decal Projector just made). The Inspector's Add Submesh on it is a Change Mesh step; undo gives
// the material back. The step's snapshot held only the submeshes below the count, so the undo left
// slot 0 empty
TEST_F(CreateEntityCmdTest, ChangeMeshUndoKeepsTheMaterialOfAMeshNotGeneratedYet) {
    const Entity decal = create(EntityCreationType::DECAL_PROJECTOR, "Decal");
    MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(decal);
    ASSERT_EQ(mesh.numSubmeshes, 0u) << "no frame has built it";
    mesh.submeshes[0].material.baseColorTexture = Texture("textures/decal.png");

    // what Add Submesh hands the step
    MeshComponent changed = mesh;
    changed.submeshes[changed.numSubmeshes] = Submesh();
    changed.numSubmeshes++;
    ASSERT_TRUE(history()->addCommandNoMerge(new MeshChangeCmd(project.get(), scene->id, decal, changed)));
    EXPECT_EQ(scene->scene->getComponent<MeshComponent>(decal).numSubmeshes, 1u);
    ASSERT_TRUE(history()->undo());
    const MeshComponent& undone = scene->scene->getComponent<MeshComponent>(decal);
    EXPECT_EQ(undone.numSubmeshes, 0u);
    EXPECT_EQ(undone.submeshes[0].material.baseColorTexture.getPath(), "textures/decal.png");
    ASSERT_TRUE(history()->redo());
    EXPECT_EQ(scene->scene->getComponent<MeshComponent>(decal).numSubmeshes, 1u);
}

}
