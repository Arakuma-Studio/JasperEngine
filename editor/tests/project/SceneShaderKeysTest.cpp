// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The shader variant keys a scene save writes (SceneProject::shaderKeys, Project::
// collectSavedShaderKeys) are derived from what the scene holds, never from what has drawn: the
// same scene saves the same list before and after its meshes loaded (a loaded mesh records the
// variants it was loaded with, and a depth variant only while shadows or SSAO ran), so a file
// does not depend on the render history (test_reflection::test_golden_resave saw a depth variant
// come and go). What a scene's file listed stays (Play's keys go to the warm-up list, S98 REQ-27).
// The instances they read of the build's layered prefabs are kept between saves (#1456): each change
// of what those are made from makes them again, and the list is the one a fresh gathering gives.

#include <gtest/gtest.h>

#include "Project.h"
#include "project/ProjectImpl.h"
#include "Scene.h"
#include "asset/AssetRefEditor.h"
#include "asset/AssetRefSchema.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/Transform.h"
#include "component/UIDocumentComponent.h"
#include "io/watch/FileWatchService.h"
#include "jobs/JobSystem.h"
#include "pool/ShaderPool.h"
#include "project/ProjectFileList.h"
#include "reload/HotReloadService.h"
#include "shader/ShaderBuildTypes.h"
#include "util/Prefab.h"

#include "asset/FileOpsTestProject.h"
#include "support/EditorTestSupport.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor {

    struct ShaderKeyPreviewsTestAccess {
        static std::shared_ptr<Scene> kept(const Project& project, const std::filesystem::path& prefab) {
            const auto found = project.impl->shaderKeyPreviews.scenes.find(prefab);
            return found != project.impl->shaderKeyPreviews.scenes.end() ? found->second : nullptr;
        }
        static size_t count(const Project& project) { return project.impl->shaderKeyPreviews.scenes.size(); }
        static void drop(Project& project) { project.impl->shaderKeyPreviews = {}; }
        // as closing the last scene that uses it does
        static void unload(Project& project, const std::filesystem::path& prefab) { project.impl->prefabAssets.erase(prefab); }
    };

}

namespace SceneShaderKeysTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    class SceneShaderKeys : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            editor::test::ensureEngine();
        }
    };

    std::string sceneShaderKeysDescribe(const std::set<ShaderKey>& keys) {
        std::string text;
        for (ShaderKey key : keys) text += ShaderPool::getShaderKeyText(key) + " ";
        return text;
    }

}

TEST_F(SceneShaderKeys, ASaveDoesNotDependOnWhatHasDrawn) {
    Project project;
    auto scene = std::make_unique<Scene>();
    const Entity light = scene->createEntity();
    scene->addComponent<Transform>(light, {});
    LightComponent lightComponent;
    lightComponent.shadows = true;
    scene->addComponent<LightComponent>(light, lightComponent);
    const Entity entity = scene->createEntity();
    scene->addComponent<Transform>(entity, {});
    MeshComponent mesh;
    mesh.numSubmeshes = 1;
    scene->addComponent<MeshComponent>(entity, mesh);

    SceneProject sceneProject;
    sceneProject.id = 1;
    sceneProject.name = "Keys";
    sceneProject.scene = scene.get();
    sceneProject.entities = {light, entity};

    std::set<ShaderKey> beforeDraw;
    project.shaders().collectSavedShaderKeys(&sceneProject, beforeDraw);

    // what a draw leaves on the mesh: loaded, with the variants it was loaded with (a depth
    // variant RenderSystem computed while the light's shadows ran)
    MeshComponent& loaded = scene->getComponent<MeshComponent>(entity);
    loaded.loaded = true;
    loaded.submeshes[0].shaderProperties = shaderPropertyBit(4);
    loaded.submeshes[0].depthShaderProperties = shaderPropertyBit(9);
    std::set<ShaderKey> afterDraw;
    project.shaders().collectSavedShaderKeys(&sceneProject, afterDraw);

    EXPECT_EQ(afterDraw, beforeDraw) << "before: " << sceneShaderKeysDescribe(beforeDraw) << "\nafter: " << sceneShaderKeysDescribe(afterDraw);
    sceneProject.scene = nullptr;
}

TEST_F(SceneShaderKeys, TheFilesKeysStay) {
    Project project;
    auto scene = std::make_unique<Scene>();
    SceneProject sceneProject;
    sceneProject.id = 1;
    sceneProject.scene = scene.get();
    // a key its file listed (an older editor's Stop added some): still saved
    const ShaderKey recorded = ShaderPool::getShaderKey(ShaderType::MESH, shaderPropertyBit(4) | shaderPropertyBit(7), 0);
    sceneProject.shaderKeys.insert(recorded);
    std::set<ShaderKey> saved;
    project.shaders().collectSavedShaderKeys(&sceneProject, saved);
    EXPECT_EQ(saved.count(recorded), 1u) << sceneShaderKeysDescribe(saved);
    sceneProject.scene = nullptr;
}

// #1891: a page whose file lists the HTML UI's one primitive program (an older editor's) ships both, so
// that a game's first gradient or blurred shadow, whenever it comes, has its program
TEST_F(SceneShaderKeys, AnHtmlUIPageShipsBothPrimitivePrograms) {
    Project project;
    auto scene = std::make_unique<Scene>();
    const Entity page = scene->createEntity();
    scene->addComponent<Transform>(page, {});
    scene->addComponent<UIDocumentComponent>(page, {});
    SceneProject sceneProject;
    sceneProject.id = 1;
    sceneProject.scene = scene.get();
    sceneProject.entities = {page};
    sceneProject.shaderKeys.insert(ShaderPool::getShaderKey(ShaderType::HTMLUI_PRIM, 0));
    std::set<ShaderKey> saved;
    project.shaders().collectSavedShaderKeys(&sceneProject, saved);
    for (bool simple : {false, true}) {
        EXPECT_EQ(saved.count(ShaderPool::getShaderKey(ShaderType::HTMLUI_PRIM, ShaderPool::getHtmlUIPrimProperties(simple))), 1u)
            << sceneShaderKeysDescribe(saved);
    }
    sceneProject.scene = nullptr;
}

namespace {

    const char* const PART = "prefabs/Part.prefab";
    const char* const KIT = "prefabs/Kit.prefab";
    const char* const PAINT = "materials/Paint.material";
    const char* const TRANSFORM = "      transform: {position: [0, 0, 0], rotation: {x: 0, y: 0, z: 0, w: 1}, scale: [1, 1, 1]}\n";

    // Kit nests Part and gives its two meshes another shader: the alpha-tested variants of that shader
    // are in the list only through an instance of Kit, once Part's own mesh (Shape) or the .material
    // of its other one (Painted) is alpha-tested
    std::string partFile(bool alphaTested) {
        const std::string polygon = "      meshpolygon: {width: 1, height: 1, points: [{position: [0, 0, 0]}, {position: [1, 0, 0]}, {position: [0, 1, 0]}]}\n";
        return "type: Prefab\nversion: " + std::to_string(Prefab::FILE_VERSION) + std::string("\nguid: a1a1a1a1a1a1a1a1a1a1a1a1a1a00001\nnextEntity: 1010\nroot: 1001\nmembers:\n") +
               "  - type: Entity\n    entity: 1001\n    name: Part\n    components:\n" + TRANSFORM +
               "    children:\n      - type: Entity\n        entity: 1002\n        name: Shape\n        components:\n" + "    " + TRANSFORM +
               "    " + polygon + "          mesh:\n            submeshes:\n              - material:\n                  baseColorTexture: {textureType: 2D, source: path, path: paint.png}\n" +
               (alphaTested ? "                  alphaMode: MASK\n" : "") +
               "      - type: Entity\n        entity: 1003\n        name: Painted\n        components:\n" + "    " + TRANSFORM +
               "    " + polygon + "          mesh:\n            submeshes:\n              - material: {name: " + PAINT + "}\n";
    }

    std::string kitFile(const std::string& shader) {
        std::string overrides;
        for (const char* object : {"1002", "1003"}) {
            overrides += std::string("            - registryEntity: ") + object + "\n              properties: {mesh: [customShader]}\n"
                         "              components: {mesh: {customShader: \"" + shader + "\"}}\n";
        }
        return "type: Prefab\nversion: " + std::to_string(Prefab::FILE_VERSION) + std::string("\nguid: a2a2a2a2a2a2a2a2a2a2a2a2a2a00002\nnextEntity: 1010\nroot: 1001\nmembers:\n") +
               "  - type: Entity\n    entity: 1001\n    name: Kit\n    components:\n" + TRANSFORM +
               "    children:\n      - type: Entity\n        entity: 1002\n        name: Part\n        components:\n"
               "          prefab: {name: Part, path: " + PART + ", guid: a1a1a1a1a1a1a1a1a1a1a1a1a1a00001}\n    " + TRANSFORM +
               "        prefabInstance:\n          version: " + std::to_string(Prefab::FILE_VERSION) + "\n          overrides:\n" + overrides;
    }

    // Main Scene open and watched, as in the editor; a closed scene brings Kit into the build
    class ShaderKeyPreviews : public editor::test::FileOpsProjectTest {
    protected:
        static void SetUpTestSuite() { editor::test::ensureEngine(); }

        void prepare() override {
            dir.write(PART, partFile(false));
            dir.write(KIT, kitFile("library:vertex_blend"));
            dir.write(PAINT, "name: materials/Paint.material\nmetallicFactor: 0\n");
            dir.write("assets/paint.png", "not read by any list");
            dir.write("Kits.scene", std::string("id: 9\nname: Kits\nsceneType: scene_3d\nentities:\n"
                      "  - type: Entity\n    entity: 1001\n    name: Kit\n    components:\n"
                      "      prefab: {name: Kit, path: ") + KIT + ", guid: a2a2a2a2a2a2a2a2a2a2a2a2a2a00002}\n" + TRANSFORM +
                      "    prefabInstance: {version: " + std::to_string(Prefab::FILE_VERSION) + "}\nprefabs:\n  - path: " + KIT + "\n    guid: a2a2a2a2a2a2a2a2a2a2a2a2a2a00002\n");
            dir.write("project.yaml", dir.read("project.yaml") + "  - filepath: Kits.scene\n");
        }
        void TearDown() override {
            HotReloadService::get().stopWatching();
            FileOpsProjectTest::TearDown();
        }
        void watch() {
            HotReloadService::get().startWatching(*project);
            ASSERT_TRUE(FileWatchService::get().isAttached());
            settle();
            // the project's first save makes its build files and upgrades the prefabs it uses
            (void)savedKeys();
            settle();
        }
        // every change on disk so far known, and what the editor reads again of it read
        void settle() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            ASSERT_TRUE(FileWatchService::get().flush(std::chrono::seconds(5)));
            do {
                HotReloadService::get().update();
                FileWatchService::get().pump(0.0);
                jobs::pump(1.0);
                ASSERT_LT(std::chrono::steady_clock::now(), deadline);
            } while (!HotReloadService::get().idle());
            project->refreshAssetDatabase(true);
        }
        // ...known to the file list, which the editor's prefabs and asset database follow a frame later
        void listFollows() { ASSERT_TRUE(FileWatchService::get().flushJournal(std::chrono::seconds(5))); }

        // the list a save of Main Scene writes, without what its file had before
        std::set<ShaderKey> savedKeys() {
            SceneProject* main = project->getScene(1);
            main->shaderKeys.clear();
            EXPECT_TRUE(project->saveSceneToPath(1, main->filepath));
            return main->shaderKeys;
        }
        // ...or would write now: a save is more (it cooks, which reads prefabs and drops them again)
        std::set<ShaderKey> keys() {
            SceneProject* main = project->getScene(1);
            main->shaderKeys.clear();
            std::set<ShaderKey> found;
            project->shaders().collectSavedShaderKeys(main, found);
            return found;
        }
        std::shared_ptr<Scene> kit() { return ShaderKeyPreviewsTestAccess::kept(*project, KIT); }

        // Part's Shape as it is in memory
        Material& shape() {
            Prefab* part = project->prefabs().loadPrefabAsset(PART);
            return part->registry->getComponent<MeshComponent>(1002).submeshes[0].material;
        }
        void alphaTest() {
            shape().alphaMode = MaterialAlphaMode::MASK;
            project->prefabs().loadPrefabAsset(PART)->isModified = true;
        }
    };

}

// #1456: a save made an instance of every Prefab Variant and prefab nesting others, only to list
// their shader keys. They are kept, and made again after each change of what they were made from.
// Every row fails without the reason it names (a file gone: the asset database tells of it too)
TEST_F(ShaderKeyPreviews, EachChangeOfWhatTheyAreMadeFromGivesTheListAFreshSaveDoes) {
    watch();
    PrefabUndoState beforeEdit;
    std::vector<AssetRefEditor::Undo> cleared;
    struct Row {
        const char* what;
        std::function<void()> first;    // before the saves that make and find them
        std::function<void()> change;
        bool changesTheList;
        bool late = false;              // `first` leaves the change under way: only one save finds it so
    };
    const auto nothing = []() {};
    const std::vector<Row> rows = {
        {"files: a nested prefab's, written by another program", nothing, [&]() { dir.write(PART, partFile(true)); }, true},
        {"files: the holder's own", nothing, [&]() { dir.write(KIT, kitFile("library:simple_lit")); }, true},
        {"files: a .material a nested prefab links", nothing,
         [&]() { dir.write(PAINT, std::string("name: materials/Paint.material\n") + "alphaMode: MASK\n"); }, true},
        {"files: a nested prefab's, gone", nothing, [&]() { std::filesystem::remove(abs(PART)); }, true},
        {"memory: a file the editor reads again some frames after it changed",
         [&]() { (void)shape(); dir.write(PART, partFile(true)); listFollows(); }, nothing, true},
        {"memory: an unsaved edit of a nested prefab", [&]() { (void)shape(); }, [&]() { alphaTest(); }, true},
        {"memory: its undo",
         [&]() {
             (void)shape();
             beforeEdit = PrefabUndoState();
             PrefabUndoState::Asset part;
             part.path = PART;
             part.node = project->prefabs().encodePrefabNode(PART);
             part.savedAt = project->prefabs().getPrefab(PART)->savedAt;
             beforeEdit.assets.push_back(part);
             alphaTest();
         },
         [&]() { project->prefabs().restorePrefabUndoState(beforeEdit); }, true},
        // (a texture's: whether a mesh has one decides none of these variants)
        {"memory: a cleared reference of a nested prefab undone",
         [&]() {
             (void)shape();
             std::vector<AssetRefTarget> targets;
             AssetRefSchema::forEachAssetRef(*project->prefabs().getPrefab(PART)->registry, [&](AssetRef& ref, const AssetRefSite& site) {
                 if (ref.path == "paint.png") targets.push_back({PART, site.locator(""), site.ordinal});
             });
             ASSERT_EQ(targets.size(), 1u);
             std::vector<std::string> written;
             std::string error;
             cleared.clear();
             ASSERT_TRUE(AssetRefEditor::apply(*project, targets, AssetRef(), cleared, written, error)) << error;
         },
         [&]() { AssetRefEditor::revert(*project, cleared); }, false},
        {"memory: unloaded with its unsaved edit", [&]() { alphaTest(); }, [&]() { ShaderKeyPreviewsTestAccess::unload(*project, PART); }, true},
        {"asset database: a nested prefab's new place reaches it after the file list",
         [&]() {
             std::filesystem::create_directories(abs("prefabs/moved"));
             std::filesystem::rename(abs(PART), abs("prefabs/moved/Part.prefab"));
             listFollows();
         },
         nothing, true, true},
        // (no preview reads a setting today: whatever one may read later is covered)
        {"project settings: an unsaved change", nothing, [&]() { project->settings().setVSyncEnabled(!project->settings().isVSyncEnabled()); }, false},
    };
    for (const Row& row : rows) {
        SCOPED_TRACE(row.what);
        // the project as it opened
        std::error_code ec;
        std::filesystem::remove(abs("prefabs/moved/Part.prefab"), ec);
        dir.write(PART, partFile(false));
        dir.write(KIT, kitFile("library:vertex_blend"));
        dir.write(PAINT, "name: materials/Paint.material\nmetallicFactor: 0\n");
        ShaderKeyPreviewsTestAccess::unload(*project, PART);
        ShaderKeyPreviewsTestAccess::unload(*project, KIT);
        settle();
        ShaderKeyPreviewsTestAccess::drop(*project);

        row.first();
        if (HasFatalFailure()) return;
        const std::set<ShaderKey> before = keys();
        const std::shared_ptr<Scene> made = kit();
        ASSERT_NE(made, nullptr);
        if (!row.late) {
            EXPECT_TRUE(keys() == before);
            EXPECT_TRUE(kit() == made) << "a save with nothing changed finds it";
        }

        row.change();
        settle();
        const std::set<ShaderKey> after = keys();
        EXPECT_TRUE(kit() != made) << "made again";
        ShaderKeyPreviewsTestAccess::drop(*project);
        const std::set<ShaderKey> fresh = keys();
        EXPECT_TRUE(after == fresh) << sceneShaderKeysDescribe(after) << "\nfresh: " << sceneShaderKeysDescribe(fresh);
        if (row.changesTheList) {
            EXPECT_TRUE(after != before) << "a list left as it was would be wrong: " << sceneShaderKeysDescribe(before);
        }
    }
}

// What they are not made from leaves them: the scene the save writes, its edits, a C++ source, a
// prefab loaded with nothing changed
TEST_F(ShaderKeyPreviews, WhatTheyAreNotMadeFromLeavesThem) {
    watch();
    (void)savedKeys();
    const std::shared_ptr<Scene> made = kit();
    ASSERT_NE(made, nullptr);
    SceneProject* main = project->getScene(1);
    main->scene->setEntityName(main->entities.front(), "Renamed");
    main->isModified = true;
    settle();
    (void)savedKeys();
    EXPECT_TRUE(kit() == made) << "an edit of the scene, and its file written";
    dir.write("cpp/CppBullet.cpp", dir.read("cpp/CppBullet.cpp") + "// edited\n");
    settle();
    (void)savedKeys();
    EXPECT_TRUE(kit() == made) << "a C++ source";
    ASSERT_NE(project->prefabs().loadPrefabAsset(PART), nullptr);
    settle();
    (void)savedKeys();
    EXPECT_TRUE(kit() == made) << "a nested prefab loaded as its file has it";
}

// Where nothing says what changed, none is kept: no watcher, a prefab the list leaves out (below a
// nested project), an Excluded Folder
TEST_F(ShaderKeyPreviews, NoneIsKeptWhereTheFileListCannotVouch) {
    const std::set<ShaderKey> unwatched = savedKeys();
    EXPECT_EQ(ShaderKeyPreviewsTestAccess::count(*project), 0u);
    watch();
    EXPECT_EQ(savedKeys(), unwatched);
    EXPECT_NE(kit(), nullptr);
    dir.write("prefabs/project.yaml", "name: Nested\n");
    listFollows();
    EXPECT_EQ(keys(), unwatched);
    EXPECT_EQ(ShaderKeyPreviewsTestAccess::count(*project), 0u);
    std::filesystem::remove(abs("prefabs/project.yaml"));
    listFollows();
    EXPECT_EQ(keys(), unwatched);
    EXPECT_NE(kit(), nullptr);
    project->settings().setExcludedFolders({"docs"});
    EXPECT_EQ(savedKeys(), unwatched);
    EXPECT_EQ(ShaderKeyPreviewsTestAccess::count(*project), 0u);
}

// Their memory: one goes with its prefab, before any save, and all with the project
TEST_F(ShaderKeyPreviews, OneGoesWithItsPrefabAndAllWithTheProject) {
    watch();
    (void)savedKeys();
    std::weak_ptr<Scene> kitPreview = kit();
    std::weak_ptr<Scene> enemyPreview = ShaderKeyPreviewsTestAccess::kept(*project, "prefabs/Enemy.prefab");
    ASSERT_FALSE(kitPreview.expired());
    ASSERT_FALSE(enemyPreview.expired());
    std::filesystem::remove(abs(KIT));
    settle();
    EXPECT_TRUE(kitPreview.expired());
    EXPECT_FALSE(enemyPreview.expired());
    editor::test::closeProject(*project);
    EXPECT_TRUE(enemyPreview.expired());
}

// Without the watcher each look at the file list walks the project, and a save's shader keys look 18
// times: they walk once
TEST_F(ShaderKeyPreviews, ASaveWalksAnUnwatchedProjectOnceForItsShaderKeys) {
    (void)savedKeys();
    const size_t before = project->getProjectFileList()->stats().walks;
    (void)savedKeys();
    EXPECT_LE(project->getProjectFileList()->stats().walks - before, 4u) << "(the other three come after the file is written)";
    // the answer is the save's: a file added since is in the next one
    dir.write("scripts/Added.lua", "return {}\n");
    const std::vector<std::string>& files = project->getProjectFileList()->files();
    EXPECT_NE(std::find(files.begin(), files.end(), "scripts/Added.lua"), files.end());
}

}  // namespace SceneShaderKeysTest_cpp
