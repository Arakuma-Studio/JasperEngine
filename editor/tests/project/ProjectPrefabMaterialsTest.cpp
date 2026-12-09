// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A prefab's submesh linked to a .material file (Material::name, S04 deviation 1) takes the file's
// current values everywhere the prefab is read, as a scene's do when it opens (S98 REQ-29, AC29):
// Prefab Mode, an instance in a scene, the cooked prefab, Play's template. The prefab file keeps
// its embedded copy until the prefab itself is saved. A prefab file from before (version 9) keeps
// using the copies it embeds, as it did (StreamMigrations prefab 9 -> 10). A copy replaced by its
// file's values is said once per scene or prefab (#568). An instance's overridden Mesh leaves out
// the attribute flags its load scans (#608).

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"

#include "Engine.h"
#include "Out.h"
#include "PrefabStage.h"
#include "Project.h"
#include "Stream.h"
#include "StreamMigrations.h"
#include "TempDir.h"
#include "command/CommandHandle.h"
#include "command/type/CreatePrefabCmd.h"
#include "component/MeshComponent.h"
#include "component/Transform.h"
#include "cook/SceneCooker.h"
#include "serialization/CookedScene.h"

#include "yaml-cpp/yaml.h"

#include <fstream>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace ProjectPrefabMaterialsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

}  // namespace ProjectPrefabMaterialsTest_cpp

namespace jasperengine::editor {

    // Play's prefab templates (a prefab a script instantiates is copied from one)
    struct PrefabMaterialsTestAccess {
        static Vector4 templateColor(Project& project, const fs::path& prefabPath) {
            const Project::PlayPrefabTemplate* found = project.getPlayPrefabTemplate(prefabPath);
            Vector4 color(-1.0f, -1.0f, -1.0f, -1.0f);
            if (found && project.playTemplateProject && project.playTemplateProject->scene) {
                for (Entity entity : found->entities) {
                    if (const MeshComponent* mesh = project.playTemplateProject->scene->findComponent<MeshComponent>(entity)) {
                        color = mesh->submeshes[0].material.baseColorFactor;
                    }
                }
            }
            project.clearPlayPrefabTemplates();
            return color;
        }
    };

}

namespace ProjectPrefabMaterialsTest_cpp {

namespace prefab_materials_test {

    const Vector4 RED(1.0f, 0.0f, 0.0f, 1.0f);
    const Vector4 BLUE(0.0f, 0.0f, 1.0f, 1.0f);
    const char* MATERIAL = "materials/Box.material";
    const char* PREFAB = "prefabs/Box.prefab";

    void writeMaterial(const fs::path& root, const Vector4& color) {
        Material material;
        material.name = MATERIAL;
        material.baseColorFactor = color;
        fs::create_directories(root / "materials");
        std::ofstream(root / MATERIAL, std::ios::binary) << YAML::Dump(Stream::encodeMaterial(material)) << "\n";
    }

    std::string readBytes(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    }

    std::unique_ptr<Project> openProject(const fs::path& root) {
        auto project = std::make_unique<Project>();
        project->setSkipProjectLock(true);
        EXPECT_TRUE(project->loadProject(root, false));
        return project;
    }

    // the warnings logged since `cursor` that contain `text`
    std::vector<std::string> warningsSince(uint64_t cursor, const std::string& text) {
        std::vector<std::string> found;
        for (const jasperengine::editor::LogEntry& entry : Out::getLogsSince(cursor, 0, true)) {
            if (entry.type == jasperengine::editor::LogType::Warning && entry.message.find(text) != std::string::npos) found.push_back(entry.message);
        }
        return found;
    }

    // the first submesh colour of a GameObject with a mesh among `entities`
    Vector4 meshColor(EntityRegistry* registry, const std::vector<Entity>& entities) {
        for (Entity entity : entities) {
            if (const MeshComponent* mesh = registry->findComponent<MeshComponent>(entity)) {
                return mesh->submeshes[0].material.baseColorFactor;
            }
        }
        return Vector4(-1.0f, -1.0f, -1.0f, -1.0f);
    }

}

using namespace prefab_materials_test;

TEST(ProjectPrefabMaterials, LinkedMaterialWinsOverEmbeddedCopy) {
    jasperengine::editor::test::ensureEngine();
    Engine::pauseGameEvents(true);
    Engine::setAsyncLoading(false);
    jasperengine::test::TempDir dir;
    const fs::path root = dir.path() / "project";
    fs::create_directories(root / ".jasperengine");
    std::ofstream(root / "project.yaml") << "name: prefabmaterials\n";
    writeMaterial(root, RED);

    // a prefab made from a GameObject whose submesh links the red .material: its file embeds red
    {
        std::unique_ptr<Project> project = openProject(root);
        std::string error;
        const uint32_t sceneId = project->createSceneNow("Boxes", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
        SceneProject* sceneProject = project->getScene(sceneId);
        ASSERT_NE(sceneProject, nullptr) << error;
        Scene* scene = sceneProject->scene;
        const Entity box = scene->createEntity();
        scene->addComponent<Transform>(box);
        sceneProject->entities.push_back(box);
        MeshComponent mesh;
        mesh.numSubmeshes = 1;
        mesh.submeshes[0].material.name = MATERIAL;
        mesh.submeshes[0].material.baseColorFactor = RED;
        scene->addComponent<MeshComponent>(box, mesh);
        CommandHandle::get(sceneId)->addCommandNoMerge(new CreatePrefabCmd(project.get(), sceneId, PREFAB,
            Stream::encodeEntity(box, scene, project.get(), sceneProject)));
        ASSERT_TRUE(project->isPrefabInstanceRoot(sceneId, box));
        // and a GameObject of the scene's own linking it
        const Entity loose = scene->createEntity();
        scene->setEntityName(loose, "Loose");
        scene->addComponent<Transform>(loose);
        sceneProject->entities.push_back(loose);
        scene->addComponent<MeshComponent>(loose, mesh);
        ASSERT_TRUE(project->saveSceneNow(sceneId, "scenes/Boxes.scene", &error)) << error;
        jasperengine::editor::test::closeProject(*project);
    }
    ASSERT_NE(readBytes(root / PREFAB).find("materials/Box.material"), std::string::npos);

    // the .material turns blue while the prefab is closed
    writeMaterial(root, BLUE);
    const std::string prefabBefore = readBytes(root / PREFAB);

    if (!Out::memorySinkId()) Out::startLogging();
    const uint64_t cursor = Out::lastLogId();
    std::unique_ptr<Project> project = openProject(root);
    uint32_t sceneId = project->findSceneByPath(root / "scenes/Boxes.scene");
    ASSERT_NE(sceneId, NULL_PROJECT_SCENE);
    if (!project->getScene(sceneId)->scene) {
        project->loadScene(project->getScene(sceneId)->filepath, true, false, true);
    }
    SceneProject* sceneProject = project->getScene(sceneId);
    ASSERT_NE(sceneProject->scene, nullptr);

    // the red copies the files held were replaced, and that is said once per document (#568)
    const std::vector<std::string> prefabWarnings = warningsSince(cursor, "Prefab prefabs/Box.prefab: 1 submesh material(s)");
    EXPECT_EQ(prefabWarnings.size(), 1u) << "the prefab asset's copy";
    const std::vector<std::string> sceneWarnings = warningsSince(cursor, "Scene 'Boxes': 1 submesh material(s)");
    ASSERT_EQ(sceneWarnings.size(), 1u) << "the scene's own GameObject";
    EXPECT_NE(sceneWarnings[0].find("\"Loose\" submeshes[0] (materials/Box.material)"), std::string::npos) << sceneWarnings[0];
    EXPECT_NE(sceneWarnings[0].find("Property Override"), std::string::npos) << sceneWarnings[0];

    // the instance in the scene
    EXPECT_EQ(meshColor(sceneProject->scene, sceneProject->entities), BLUE) << "the scene's instance";
    // the asset every instance, Play and the build read
    const Prefab* asset = project->getPrefab(fs::path(PREFAB));
    ASSERT_NE(asset, nullptr);
    EXPECT_EQ(meshColor(asset->registry.get(), asset->registryEntities), BLUE) << "the prefab asset";

    // Prefab Mode
    ASSERT_TRUE(project->openPrefabStage(PREFAB));
    PrefabStage* stage = project->getActivePrefabStage();
    ASSERT_NE(stage, nullptr);
    EXPECT_EQ(meshColor(stage->sceneProject.scene, stage->sceneProject.entities), BLUE) << "Prefab Mode";
    project->closePrefabStages(0, nullptr, 2);

    // Play's template
    EXPECT_EQ(PrefabMaterialsTestAccess::templateColor(*project, PREFAB), BLUE) << "Play's template";

    // the cooked prefab a prebuilt player reads
    const auto baked = project->bakePrefabsForExport();
    const auto found = baked.find(fs::path(PREFAB));
    ASSERT_NE(found, baked.end());
    const std::vector<uint8_t> cooked = jasperengine::editor::cook::SceneCooker::cookPrefab(PREFAB, *found->second, project->getPrefabGuid(PREFAB), 1);
    Scene player;
    const Entity playerRoot = player.createEntity();
    std::vector<Entity> members;
    std::string error;
    ASSERT_TRUE(CookedSceneLoader::instantiatePrefab(&player, playerRoot, std::span<const uint8_t>(cooked.data(), cooked.size()), &members, &error))
        << error;
    members.push_back(playerRoot);
    EXPECT_EQ(meshColor(&player, members), BLUE) << "the cooked prefab";

    // nothing wrote the prefab: its embedded copy changes only when it is saved
    ASSERT_TRUE(project->saveSceneNow(sceneId, {}, &error)) << error;
    EXPECT_EQ(readBytes(root / PREFAB), prefabBefore) << "the .prefab file is unchanged";

    jasperengine::editor::test::closeProject(*project);
}

// A prefab saved before REQ-29 (version 9) whose submesh links a .material: the migration stamps
// followMaterialFiles: false, and the asset, Prefab Mode and the cooked prefab keep the red copy
// the file embeds while the .material is blue, before and after a save. A version 9 prefab without
// a link gets no key.
TEST(ProjectPrefabMaterials, AnOlderPrefabKeepsItsEmbeddedCopies) {
    const fs::path fixturePath = jasperengine::editor::test::fixture("migrations/prefab-v9-linked-material.prefab");
    YAML::Node migrated = YAML::Load(readBytes(fixturePath));
    ASSERT_EQ(migrated["version"].as<int>(), 9);
    const MigrationResult result = StreamMigrations::migrate(DocumentKind::Prefab, migrated);
    EXPECT_EQ(migrated["version"].as<int>(), Prefab::FILE_VERSION);
    ASSERT_TRUE(migrated["followMaterialFiles"]);
    EXPECT_FALSE(migrated["followMaterialFiles"].as<bool>());
    ASSERT_EQ(result.log.lines.size(), 1u);
    EXPECT_NE(result.log.lines[0].find("keeps the material copies"), std::string::npos) << result.log.lines[0];
    YAML::Node unlinked = YAML::Load(readBytes(fixturePath));
    unlinked["members"][0]["components"]["mesh"]["submeshes"][0]["material"].remove("name");
    StreamMigrations::migrate(DocumentKind::Prefab, unlinked);
    EXPECT_FALSE(unlinked["followMaterialFiles"]) << "no link, nothing to keep";

    jasperengine::editor::test::ensureEngine();
    Engine::pauseGameEvents(true);
    Engine::setAsyncLoading(false);
    jasperengine::test::TempDir dir;
    const fs::path root = dir.path() / "project";
    fs::create_directories(root / ".jasperengine");
    fs::create_directories(root / "prefabs");
    std::ofstream(root / "project.yaml") << "name: prefabmaterials\n";
    fs::copy_file(fixturePath, root / PREFAB);
    writeMaterial(root, BLUE);

    auto check = [&](Project& project, const char* when) {
        const Prefab* asset = project.loadPrefabAsset(PREFAB);
        ASSERT_NE(asset, nullptr) << when;
        EXPECT_FALSE(asset->followMaterialFiles) << when;
        EXPECT_EQ(meshColor(asset->registry.get(), asset->registryEntities), RED) << when << ": the prefab asset";
        ASSERT_TRUE(project.openPrefabStage(PREFAB)) << when;
        PrefabStage* stage = project.getActivePrefabStage();
        ASSERT_NE(stage, nullptr) << when;
        EXPECT_EQ(meshColor(stage->sceneProject.scene, stage->sceneProject.entities), RED) << when << ": Prefab Mode";
        project.closePrefabStages(0, nullptr, 2);
        // (closing the stage dropped the asset no scene uses: read again)
        asset = project.loadPrefabAsset(PREFAB);
        ASSERT_NE(asset, nullptr) << when;
        // a change of the .material reaches no copy of it
        project.reapplyLinkedMaterialFiles();
        EXPECT_EQ(meshColor(asset->registry.get(), asset->registryEntities), RED) << when << ": after the files are read again";
        const auto baked = project.bakePrefabsForExport();
        const auto found = baked.find(fs::path(PREFAB));
        ASSERT_NE(found, baked.end()) << when;
        const std::vector<uint8_t> cooked = jasperengine::editor::cook::SceneCooker::cookPrefab(PREFAB, *found->second, project.getPrefabGuid(PREFAB), 1);
        Scene player;
        const Entity playerRoot = player.createEntity();
        std::vector<Entity> members;
        std::string error;
        ASSERT_TRUE(CookedSceneLoader::instantiatePrefab(&player, playerRoot, std::span<const uint8_t>(cooked.data(), cooked.size()), &members, &error))
            << error;
        members.push_back(playerRoot);
        EXPECT_EQ(meshColor(&player, members), RED) << when << ": the cooked prefab";
    };

    {
        std::unique_ptr<Project> project = openProject(root);
        check(*project, "migrated");
        // a save writes the current version and keeps the key
        ASSERT_EQ(project->savePrefabToDisk(PREFAB, DegradedSavePolicy::Refuse), SaveResult::Saved);
        jasperengine::editor::test::closeProject(*project);
    }
    const YAML::Node saved = YAML::Load(readBytes(root / PREFAB));
    EXPECT_EQ(saved["version"].as<int>(), Prefab::FILE_VERSION);
    ASSERT_TRUE(saved["followMaterialFiles"]) << readBytes(root / PREFAB);
    EXPECT_FALSE(saved["followMaterialFiles"].as<bool>());

    std::unique_ptr<Project> project = openProject(root);
    check(*project, "saved");
    jasperengine::editor::test::closeProject(*project);
}

// #608: an instance member whose Mesh is overridden (its material here) writes that Mesh into the
// scene's instance block, but not the attribute flags the mesh's load scans from its geometry: a
// change of the prefab's mesh would rewrite them in every instance block of every scene saved next.
// The override still reads back.
TEST(ProjectPrefabMaterials, InstanceMeshOverrideLeavesOutScannedFlags) {
    jasperengine::editor::test::ensureEngine();
    Engine::pauseGameEvents(true);
    Engine::setAsyncLoading(false);
    jasperengine::test::TempDir dir;
    const fs::path root = dir.path() / "project";
    fs::create_directories(root / ".jasperengine");
    std::ofstream(root / "project.yaml") << "name: prefabflags\n";
    const Vector4 GREEN(0.0f, 1.0f, 0.0f, 1.0f);
    {
        std::unique_ptr<Project> project = openProject(root);
        std::string error;
        const uint32_t sceneId = project->createSceneNow("Rooms", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
        SceneProject* sceneProject = project->getScene(sceneId);
        ASSERT_NE(sceneProject, nullptr) << error;
        Scene* scene = sceneProject->scene;
        const Entity room = scene->createEntity();
        scene->setEntityName(room, "Room");
        scene->addComponent<Transform>(room);
        sceneProject->entities.push_back(room);
        const Entity wall = scene->createEntity();
        scene->setEntityName(wall, "Wall");
        scene->addComponent<Transform>(wall);
        sceneProject->entities.push_back(wall);
        MeshComponent mesh;
        mesh.numSubmeshes = 1;
        mesh.submeshes[0].material.baseColorFactor = RED;
        scene->addComponent<MeshComponent>(wall, mesh);
        scene->addEntityChild(room, wall, false);
        CommandHandle::get(sceneId)->addCommandNoMerge(new CreatePrefabCmd(project.get(), sceneId, "prefabs/Room.prefab",
            Stream::encodeEntity(room, scene, project.get(), sceneProject)));
        ASSERT_TRUE(project->isPrefabInstanceRoot(sceneId, room));

        // the instance's Wall turns green (an override), with flags a load of its mesh scanned
        MeshComponent& instanceMesh = scene->getComponent<MeshComponent>(wall);
        instanceMesh.submeshes[0].material.baseColorFactor = GREEN;
        instanceMesh.submeshes[0].hasTexCoord1 = true;
        instanceMesh.submeshes[0].hasNormalMap = true;
        instanceMesh.submeshes[0].hasVertexColor4 = true;
        ASSERT_TRUE(project->recordPrefabEdit(sceneId, wall, ComponentType::MeshComponent, {"submeshes[0].material.baseColorFactor"}));
        ASSERT_TRUE(project->saveSceneNow(sceneId, "scenes/Rooms.scene", &error)) << error;
        jasperengine::editor::test::closeProject(*project);
    }

    const std::string text = readBytes(root / "scenes/Rooms.scene");
    const YAML::Node sceneFile = YAML::Load(text);
    YAML::Node overriddenMesh;
    for (const YAML::Node& entity : sceneFile["entities"]) {
        if (!entity["prefabInstance"] || !entity["prefabInstance"]["overrides"]) continue;
        for (const YAML::Node& entry : entity["prefabInstance"]["overrides"]) {
            if (entry["components"] && entry["components"]["mesh"]) overriddenMesh = entry["components"]["mesh"];
        }
    }
    ASSERT_TRUE(overriddenMesh && overriddenMesh["submeshes"] && overriddenMesh["submeshes"].size() == 1u) << text;
    const YAML::Node submesh = overriddenMesh["submeshes"][0];
    EXPECT_TRUE(submesh["material"]) << "the overridden value is written";
    for (const char* flag : {"hasTexCoord1", "hasTexCoord2", "hasNormalMap", "hasTangent", "hasVertexColor3", "hasVertexColor4",
                             "hasSkinning", "hasMorphTarget", "hasMorphNormal", "hasMorphTangent"}) {
        EXPECT_FALSE(submesh[flag]) << flag << " is scanned at load, not an override:\n" << YAML::Dump(submesh);
    }

    std::unique_ptr<Project> project = openProject(root);
    const uint32_t sceneId = project->findSceneByPath(root / "scenes/Rooms.scene");
    ASSERT_NE(sceneId, NULL_PROJECT_SCENE);
    if (!project->getScene(sceneId)->scene) {
        project->loadScene(project->getScene(sceneId)->filepath, true, false, true);
    }
    SceneProject* sceneProject = project->getScene(sceneId);
    ASSERT_NE(sceneProject->scene, nullptr);
    EXPECT_EQ(meshColor(sceneProject->scene, sceneProject->entities), GREEN) << "the override reads back";
    jasperengine::editor::test::closeProject(*project);
}

// A scene an older editor saved whose submeshes link .material files holding the same values (the
// upgrade-from-main project, tools/ci/upgrade_from_main): its copies' textures have the GUIDs the
// load resolved, the files name them by path alone. The same textures: nothing was replaced, so
// nothing is said (#568's warning is for a copy that differs), on the first open and after a save.
TEST(ProjectPrefabMaterials, AMatchingCopyIsNoReplacement) {
    jasperengine::editor::test::ensureEngine();
    Engine::pauseGameEvents(true);
    Engine::setAsyncLoading(false);
    jasperengine::test::TempDir dir;
    const fs::path root = dir.path() / "project";
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/test-projects/upgrade-from-main/project", root, fs::copy_options::recursive);
    if (!Out::memorySinkId()) Out::startLogging();
    for (const char* when : {"first open", "after its save"}) {
        const uint64_t cursor = Out::lastLogId();
        std::unique_ptr<Project> project = openProject(root);
        const uint32_t sceneId = project->findSceneByPath(root / "scenes/Level1.scene");
        ASSERT_NE(sceneId, NULL_PROJECT_SCENE) << when;
        if (!project->getScene(sceneId)->scene) {
            project->loadScene(project->getScene(sceneId)->filepath, true, false, true);
        }
        ASSERT_NE(project->getScene(sceneId)->scene, nullptr) << when;
        const std::vector<std::string> warnings = warningsSince(cursor, "held other values");
        EXPECT_TRUE(warnings.empty()) << when << ": " << (warnings.empty() ? std::string() : warnings[0]);
        std::string error;
        ASSERT_TRUE(project->saveSceneNow(sceneId, {}, &error)) << when << ": " << error;
        jasperengine::editor::test::closeProject(*project);
    }
}

// Play's Stop reads every linked .material again (reapplyLinkedMaterialFiles), for the open scenes
// that did not play too. A file that names its textures by path alone holds what the copy loaded
// with the GUIDs resolved: the same material, so nothing is replaced and no scene is marked modified
// (a game's zones were after every Stop, and each next Play saved them again: #477, item 22)
TEST(ProjectPrefabMaterials, ReadingTheFilesAgainChangesNoMatchingCopy) {
    jasperengine::editor::test::ensureEngine();
    Engine::pauseGameEvents(true);
    Engine::setAsyncLoading(false);
    jasperengine::test::TempDir dir;
    const fs::path root = dir.path() / "project";
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/test-projects/upgrade-from-main/project", root, fs::copy_options::recursive);
    std::unique_ptr<Project> project = openProject(root);
    const uint32_t sceneId = project->findSceneByPath(root / "scenes/Level1.scene");
    ASSERT_NE(sceneId, NULL_PROJECT_SCENE);
    if (!project->getScene(sceneId)->scene) {
        project->loadScene(project->getScene(sceneId)->filepath, true, false, true);
    }
    SceneProject* scene = project->getScene(sceneId);
    ASSERT_NE(scene->scene, nullptr);
    ASSERT_FALSE(project->getLinkedMaterialFiles().empty()) << "the fixture links .material files";
    scene->isModified = false;
    std::vector<Material> before;
    for (Entity entity : scene->entities) {
        if (const MeshComponent* mesh = scene->scene->findComponent<MeshComponent>(entity)) {
            for (unsigned int i = 0; i < mesh->numSubmeshes; i++) before.push_back(mesh->submeshes[i].material);
        }
    }
    project->reapplyLinkedMaterialFiles();
    EXPECT_FALSE(scene->isModified) << "files holding what the copies hold change nothing";
    std::vector<Material> after;
    for (Entity entity : scene->entities) {
        if (const MeshComponent* mesh = scene->scene->findComponent<MeshComponent>(entity)) {
            for (unsigned int i = 0; i < mesh->numSubmeshes; i++) after.push_back(mesh->submeshes[i].material);
        }
    }
    EXPECT_TRUE(before == after) << "no copy replaced";
    jasperengine::editor::test::closeProject(*project);
}

}  // namespace ProjectPrefabMaterialsTest_cpp
