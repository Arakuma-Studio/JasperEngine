// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A prefab file without a GameObject its instances have (another branch's file, a child deleted in
// it) and back again (#1592, editor/project/PREFABS.md "unused"): what the scene holds on that
// GameObject is written back meanwhile and applies again when it returns. On the prefab-runtime
// fixture: an Enemy with a Body and a nested Wheel, whose Hub is the Wheel prefab's

#include <gtest/gtest.h>

#include "asset/FileOpsTestProject.h"
#include "command/CommandHandle.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/DeleteEntityCmd.h"
#include "command/type/DuplicateEntityCmd.h"
#include "command/type/ImportPrefabCmd.h"
#include "command/type/MoveEntityOrderCmd.h"
#include "command/type/PrefabOverridesCmd.h"
#include "command/type/PropertyCmd.h"
#include "command/type/ReplacePrefabCmd.h"
#include "command/type/UnpackPrefabCmd.h"
#include "component/CameraFollowComponent.h"
#include "component/PrefabComponent.h"
#include "component/ScriptComponent.h"
#include "component/Transform.h"
#include "Stream.h"
#include "support/AllocationCounter.h"
#include "util/Prefab.h"
#include "util/AssetDatabase.h"
#include "project/ProjectScripts.h"
#include "project/ProjectPrefabs.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace PrefabMissingMemberTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    const char* ENEMY = "prefabs/Enemy.prefab";
    const char* WHEEL = "prefabs/Wheel.prefab";
    const char* MAIN = "Main Scene.scene";

    class PrefabMissingMember : public jasperengine::editor::test::FileOpsProjectTest {
    protected:
        std::string enemyFile;
        std::string wheelFile;

        void SetUp() override {
            FileOpsProjectTest::SetUp();
            ASSERT_NO_FATAL_FAILURE(open());
            // the prefabs in the current version, so that no save here writes them again
            ASSERT_NO_FATAL_FAILURE(save());
            enemyFile = text(ENEMY);
            wheelFile = text(WHEEL);
        }

        uint32_t sceneId() { return project->findSceneByPath(MAIN); }
        SceneProject* sceneProject() { return project->getScene(sceneId()); }
        Scene* scene() { return sceneProject()->scene; }

        void open() {
            if (sceneId() == NULL_PROJECT_SCENE || !scene()) {
                project->loadScene(MAIN, true, sceneId() == NULL_PROJECT_SCENE, true);
            }
            ASSERT_NE(sceneId(), NULL_PROJECT_SCENE);
            ASSERT_NE(scene(), nullptr);
        }
        void save() {
            std::string error;
            ASSERT_TRUE(project->saveSceneNow(sceneId(), {}, &error)) << error;
        }
        void close() {
            // the last open scene cannot close
            if (!project->getScene(other)) other = project->createNewScene("Other", SceneType::SCENE_3D);
            std::string error;
            ASSERT_TRUE(project->closeSceneNow(sceneId(), UnsavedChoice::Discard, &error)) << error;
        }
        // as a branch switch leaves a file: written by another program, then the editor's refresh
        void switchTo(const char* prefab, const std::string& content) {
            dir.write(prefab, content);
            project->refreshAssetDatabase(true);
        }
        static std::string withoutChildren(const std::string& file) {
            const size_t at = file.find("    children:");
            EXPECT_NE(at, std::string::npos);
            return file.substr(0, at);
        }

        static Entity childIn(const SceneProject& in, Entity parent, const std::string& name) {
            for (Entity entity : in.entities) {
                const Transform* transform = in.scene->findComponent<Transform>(entity);
                if (transform && transform->parent == parent && in.scene->getEntityName(entity) == name) return entity;
            }
            return NULL_ENTITY;
        }
        Entity childNamed(Entity parent, const std::string& name) { return childIn(*sceneProject(), parent, name); }
        Entity named(const std::string& name) {
            for (Entity entity : sceneProject()->entities) {
                if (scene()->getEntityName(entity) == name) return entity;
            }
            return NULL_ENTITY;
        }
        Entity addObject(const std::string& name, Entity parent) {
            const Entity entity = scene()->createEntity();
            scene()->setEntityName(entity, name);
            scene()->addComponent<Transform>(entity, {});
            sceneProject()->entities.push_back(entity);
            if (parent != NULL_ENTITY) scene()->addEntityChild(parent, entity, false);
            return entity;
        }
        void scale(Entity entity, float value) {
            ASSERT_NE(entity, NULL_ENTITY);
            ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(new PropertyCmd<Vector3>(
                project.get(), sceneId(), entity, ComponentType::Transform, "scale", Vector3(value, value, value))));
        }
        float scaleOf(Entity entity) {
            const Transform* transform = entity == NULL_ENTITY ? nullptr : scene()->findComponent<Transform>(entity);
            return transform ? transform->scale.x : -1.0f;
        }
        // the `body` of the Enemy script on it
        EntityReference* watched(const std::string& name = "Watcher") {
            ScriptComponent* component = scene()->findComponent<ScriptComponent>(named(name));
            if (!component) return nullptr;
            for (ScriptEntry& entry : component->scripts) {
                for (ScriptProperty& prop : entry.properties) {
                    if (prop.name == "body") return &prop.valueRef<EntityReference>();
                }
            }
            return nullptr;
        }

        // On the first Enemy: Body and the Wheel's Hub scaled, a Hat added below Body and a Sticker
        // below Hub. A Watcher whose script and Camera Follow refer to Body, the scene's main camera too.
        // A second Enemy, "Bare", without its Body and with its script's field overridden: the first one's Hub
        void editInstances() {
            const Entity enemy = named("Enemy");
            const Entity body = childNamed(enemy, "Body");
            const Entity hub = childNamed(childNamed(enemy, "Wheel"), "Hub");
            ASSERT_NO_FATAL_FAILURE(scale(body, 2));
            ASSERT_NO_FATAL_FAILURE(scale(hub, 3));
            addObject("Hat", body);
            addObject("Sticker", hub);

            const Entity watcher = addObject("Watcher", NULL_ENTITY);
            ScriptEntry script;
            script.type = ScriptType::LUA;
            script.enabled = true;
            script.path = "Enemy.lua";
            script.className = "Enemy";
            std::vector<ScriptEntry> scripts{script};
            project->scripts().updateScriptProperties(sceneProject(), watcher, scripts);
            ScriptComponent component;
            component.scripts = scripts;
            scene()->addComponent<ScriptComponent>(watcher, component);
            ASSERT_NE(watched(), nullptr);
            *watched() = EntityReference{body, 0};
            CameraFollowComponent follow;
            follow.target = body;
            scene()->addComponent<CameraFollowComponent>(watcher, follow);
            sceneProject()->mainCamera = body;

            auto* import = new ImportPrefabCmd(project.get(), sceneId(), ENEMY);
            ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(import));
            const Entity bare = import->getRootEntity();
            scene()->setEntityName(bare, "Bare");
            ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(
                new DeleteEntityCmd(project.get(), sceneId(), childNamed(bare, "Body"))));
            ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(new PropertyCmd<EntityReference>(
                project.get(), sceneId(), bare, ComponentType::ScriptComponent, "scripts[0].body", EntityReference{hub, 0})));
            ASSERT_NO_FATAL_FAILURE(save());
            ASSERT_NO_FATAL_FAILURE(expectEdits());
        }

        void expectEdits() {
            const Entity enemy = named("Enemy");
            const Entity body = childNamed(enemy, "Body");
            const Entity hub = childNamed(childNamed(enemy, "Wheel"), "Hub");
            EXPECT_FLOAT_EQ(scaleOf(body), 2);
            EXPECT_FLOAT_EQ(scaleOf(hub), 3);
            EXPECT_NE(childNamed(body, "Hat"), NULL_ENTITY);
            EXPECT_NE(childNamed(hub, "Sticker"), NULL_ENTITY);
            ASSERT_NE(watched(), nullptr);
            EXPECT_EQ(watched()->entity, body);
            const CameraFollowComponent* follow = scene()->findComponent<CameraFollowComponent>(named("Watcher"));
            ASSERT_NE(follow, nullptr);
            EXPECT_EQ(follow->target, body);
            EXPECT_EQ(sceneProject()->mainCamera, body);
            ASSERT_NE(named("Bare"), NULL_ENTITY);
            ASSERT_NE(watched("Bare"), nullptr);
            EXPECT_EQ(watched("Bare")->entity, hub);
            EXPECT_EQ(childNamed(named("Bare"), "Body"), NULL_ENTITY) << "removed from this instance";
            EXPECT_NE(childNamed(named("Bare"), "Wheel"), NULL_ENTITY);
        }

        // The scene's file as a save writes it while Enemy has no children: an instance without a Wheel is
        // not one of the prefabs the scene uses, and the root's own values are the prefab's, whose
        // script's `body` names no Body
        std::string withoutEnemysChildren(const std::string& file) {
            std::string there = file;
            const size_t wheel = there.find("  - path: prefabs/Wheel.prefab\n");
            const std::string value = "value: " + std::to_string(childNamed(named("Enemy"), "Body")) + "\n";
            EXPECT_NE(wheel, std::string::npos);
            if (wheel != std::string::npos) there.erase(wheel, there.find("  - path: ", wheel + 1) - wheel);
            const size_t body = there.find(value, there.find("- name: body\n", there.find("    name: Enemy\n")));
            EXPECT_NE(body, std::string::npos);
            if (body != std::string::npos) there.replace(body, value.size(), "value: 0\n");
            return there;
        }

        // To a branch whose `prefab` lacks its children, and back, with the scene open or opened
        // there, and saved there or not
        void thereAndBack(const char* prefab, const std::string& whole) {
            const std::string file = text(MAIN);
            std::string there = file;
            if (prefab == ENEMY) {
                ASSERT_NO_FATAL_FAILURE(there = withoutEnemysChildren(file));
            }
            for (const bool opened : {true, false}) {
                for (const bool saved : {false, true}) {
                    SCOPED_TRACE(std::string(opened ? "scene open" : "scene opened there") + (saved ? ", saved there" : ""));
                    if (!opened) {
                        ASSERT_NO_FATAL_FAILURE(close());
                    }
                    switchTo(prefab, withoutChildren(whole));
                    ASSERT_NO_FATAL_FAILURE(open());
                    EXPECT_EQ(childNamed(prefab == ENEMY ? named("Enemy") : childNamed(named("Enemy"), "Wheel"),
                                         prefab == ENEMY ? "Body" : "Hub"), NULL_ENTITY);
                    if (saved) {
                        ASSERT_NO_FATAL_FAILURE(save());
                        EXPECT_EQ(text(MAIN), there) << "nothing was changed there";
                        ASSERT_NO_FATAL_FAILURE(close());
                    }
                    switchTo(prefab, whole);
                    ASSERT_NO_FATAL_FAILURE(open());
                    expectEdits();
                    ASSERT_NO_FATAL_FAILURE(save());
                    EXPECT_EQ(text(MAIN), file);
                    if (HasFailure()) return;
                }
            }
        }

    private:
        uint32_t other = NULL_PROJECT_SCENE;
    };

}

TEST_F(PrefabMissingMember, TheInstancesEditsReturnWithThePrefabsChildren) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    thereAndBack(ENEMY, enemyFile);
}

// the same one level down: the child is the nested prefab's
TEST_F(PrefabMissingMember, TheInstancesEditsReturnWithTheNestedPrefabsChildren) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    thereAndBack(WHEEL, wheelFile);
}

// A copy made while the child is missing gets the edits too, and leaves the original its ids, which
// the references name
TEST_F(PrefabMissingMember, ACopyMadeMeanwhileLeavesTheOriginalItsIds) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    switchTo(ENEMY, withoutChildren(enemyFile));
    const Entity original = named("Enemy");
    ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(
        new DuplicateEntityCmd(project.get(), sceneId(), std::vector<Entity>{original})));
    switchTo(ENEMY, enemyFile);
    ASSERT_NE(watched(), nullptr);
    EXPECT_EQ(watched()->entity, childNamed(original, "Body"));

    size_t scaled = 0;
    for (Entity entity : sceneProject()->entities) {
        if (scene()->getEntityName(entity) == "Body" && scaleOf(entity) == 2) scaled++;
    }
    EXPECT_EQ(scaled, 2u) << "the original's and its copy's";
}

// The same for what a missing nested instance keeps, with the copy above the original in the scene's file,
// so read before it
TEST_F(PrefabMissingMember, ACopyReadBeforeTheOriginalLeavesItTheNestedInstancesIds) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    switchTo(ENEMY, withoutChildren(enemyFile));
    const Entity original = named("Enemy");
    auto* duplicate = new DuplicateEntityCmd(project.get(), sceneId(), std::vector<Entity>{original});
    ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(duplicate));
    ASSERT_EQ(duplicate->getCreatedRoots().size(), 1u);
    const Entity copy = duplicate->getCreatedRoots().front();
    scene()->setEntityName(copy, "Copy");
    ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(
        new MoveEntityOrderCmd(project.get(), sceneId(), copy, original, InsertionType::BEFORE)));
    ASSERT_NO_FATAL_FAILURE(save());
    ASSERT_LT(text(MAIN).find("name: Copy\n"), text(MAIN).find("name: Enemy\n"));
    ASSERT_NO_FATAL_FAILURE(close());
    switchTo(ENEMY, enemyFile);
    ASSERT_NO_FATAL_FAILURE(open());
    expectEdits();
    EXPECT_FLOAT_EQ(scaleOf(childNamed(childNamed(named("Copy"), "Wheel"), "Hub")), 3) << "the copy has the edits too";
}

// Prefab Mode of Enemy while its nested Wheel lacks the Hub: what Enemy holds on the Hub stays in its file
TEST_F(PrefabMissingMember, ASaveInPrefabModeKeepsThePrefabsOwnEdits) {
    const auto openStage = [&]() -> SceneProject* {
        if (!project->prefabs().getActivePrefabStage()) {
            EXPECT_TRUE(project->prefabs().openPrefabStage(ENEMY));
        }
        PrefabStage* stage = project->prefabs().getActivePrefabStage();
        return stage ? &stage->sceneProject : nullptr;
    };
    const auto setScale = [&](SceneProject* stage, Entity entity, float value) {
        ASSERT_NE(entity, NULL_ENTITY);
        ASSERT_TRUE(CommandHandle::get(stage->id)->addCommandNoMerge(new PropertyCmd<Vector3>(
            project.get(), stage->id, entity, ComponentType::Transform, "scale", Vector3(value, value, value))));
    };
    SceneProject* stage = openStage();
    ASSERT_NE(stage, nullptr);
    Entity root = project->prefabs().getActivePrefabStage()->root;
    const Entity hub = childIn(*stage, childIn(*stage, root, "Wheel"), "Hub");
    ASSERT_NO_FATAL_FAILURE(setScale(stage, hub, 4));
    const Entity cap = stage->scene->createEntity();
    stage->scene->setEntityName(cap, "Cap");
    stage->scene->addComponent<Transform>(cap, {});
    stage->entities.push_back(cap);
    stage->scene->addEntityChild(hub, cap, false);
    ASSERT_TRUE(CommandHandle::get(stage->id)->addCommandNoMerge(new PropertyCmd<EntityReference>(
        project.get(), stage->id, root, ComponentType::ScriptComponent, "scripts[0].body", EntityReference{hub, 0})));
    ASSERT_TRUE(project->prefabs().savePrefabStage(stage->id));

    float bodyScale = 5;
    for (const bool opened : {true, false}) {
        SCOPED_TRACE(opened ? "Prefab Mode open" : "Prefab Mode opened there");
        if (!opened) project->prefabs().closePrefabStages(0, nullptr, 2);
        switchTo(WHEEL, withoutChildren(wheelFile));
        stage = openStage();
        ASSERT_NE(stage, nullptr);
        root = project->prefabs().getActivePrefabStage()->root;
        ASSERT_EQ(childIn(*stage, childIn(*stage, root, "Wheel"), "Hub"), NULL_ENTITY);
        ASSERT_NO_FATAL_FAILURE(setScale(stage, childIn(*stage, root, "Body"), ++bodyScale));
        ASSERT_TRUE(project->prefabs().savePrefabStage(stage->id));

        switchTo(WHEEL, wheelFile);
        const auto expectIn = [&](const SceneProject& in, Entity enemy) {
            const Entity itsHub = childIn(in, childIn(in, enemy, "Wheel"), "Hub");
            ASSERT_NE(itsHub, NULL_ENTITY);
            EXPECT_FLOAT_EQ(in.scene->getComponent<Transform>(itsHub).scale.x, 4);
            EXPECT_NE(childIn(in, itsHub, "Cap"), NULL_ENTITY);
            EXPECT_FLOAT_EQ(in.scene->getComponent<Transform>(childIn(in, enemy, "Body")).scale.x, bodyScale);
            Entity refersTo = NULL_ENTITY;
            for (ScriptProperty& prop : in.scene->getComponent<ScriptComponent>(enemy).scripts.at(0).properties) {
                if (prop.name == "body") refersTo = prop.valueRef<EntityReference>().entity;
            }
            EXPECT_EQ(refersTo, itsHub);
        };
        {
            SCOPED_TRACE("the instance in the scene");
            expectIn(*sceneProject(), named("Enemy"));
        }
        SCOPED_TRACE("Prefab Mode opened again");
        project->prefabs().closePrefabStages(0, nullptr, 2);
        stage = openStage();
        ASSERT_NE(stage, nullptr);
        expectIn(*stage, project->prefabs().getActivePrefabStage()->root);
    }
    project->prefabs().closePrefabStages(0, nullptr, 2);
}

// A prefab instantiated meanwhile whose own ids include the missing child's: that id stays free for
// the child, which the references name
TEST_F(PrefabMissingMember, AnotherPrefabMadeMeanwhileDoesNotTakeTheMissingChildsId) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    const Entity body = childNamed(named("Enemy"), "Body");
    std::string rival = enemyFile;
    const auto replace = [&](const std::string& from, const std::string& to) {
        ASSERT_NE(rival.find(from), std::string::npos) << from;
        for (size_t at = 0; (at = rival.find(from, at)) != std::string::npos; at += to.size()) rival.replace(at, from.size(), to);
    };
    ASSERT_NE(body, 1002u) << "the Body's id in the prefab";
    ASSERT_EQ(rival.find("entity: " + std::to_string(body) + "\n"), std::string::npos);
    ASSERT_NO_FATAL_FAILURE(replace("entity: 1002\n", "entity: " + std::to_string(body) + "\n"));
    ASSERT_NO_FATAL_FAILURE(replace("value: 1002\n", "value: " + std::to_string(body) + "\n"));
    ASSERT_NO_FATAL_FAILURE(replace("e0e0e0e0e0e0e0e0e0e0e0e0e0e00001", "e0e0e0e0e0e0e0e0e0e0e0e0e0e00009"));

    switchTo(ENEMY, withoutChildren(enemyFile));
    switchTo("prefabs/Rival.prefab", rival);
    auto* import = new ImportPrefabCmd(project.get(), sceneId(), "prefabs/Rival.prefab");
    ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(import));
    const Entity rivalBody = childNamed(import->getRootEntity(), "Body");
    ASSERT_NE(rivalBody, NULL_ENTITY);
    EXPECT_NE(rivalBody, body);
    scene()->setEntityName(import->getRootEntity(), "Rival");

    switchTo(ENEMY, enemyFile);
    EXPECT_EQ(childNamed(named("Enemy"), "Body"), body);
    expectEdits();
}

// Saved there, opened again and given a GameObject: it takes none of the ids the scene's references name
TEST_F(PrefabMissingMember, AGameObjectMadeInTheReopenedSceneTakesNoKeptId) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    switchTo(ENEMY, withoutChildren(enemyFile));
    ASSERT_NO_FATAL_FAILURE(save());
    ASSERT_NO_FATAL_FAILURE(close());
    ASSERT_NO_FATAL_FAILURE(open());
    ASSERT_NE(watched(), nullptr);
    const Entity missing = watched()->entity;
    ASSERT_NE(missing, NULL_ENTITY);
    ASSERT_FALSE(scene()->isEntityCreated(missing));
    for (int i = 0; i < 12; i++) {
        ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(
            new CreateEntityCmd(project.get(), sceneId(), "New" + std::to_string(i), EntityCreationType::GAMEOBJECT)));
    }
    EXPECT_FALSE(scene()->isEntityCreated(missing)) << "the Watcher would refer to a new GameObject";
    ASSERT_NO_FATAL_FAILURE(save());
    ASSERT_NO_FATAL_FAILURE(close());
    switchTo(ENEMY, enemyFile);
    ASSERT_NO_FATAL_FAILURE(open());
    expectEdits();
}

// What an edit of the instance does with what is kept, and its undo, which brings it all back
TEST_F(PrefabMissingMember, EditsOfTheInstanceMeanwhile) {
    ASSERT_NO_FATAL_FAILURE(editInstances());
    const Entity enemy = named("Enemy");
    ASSERT_NO_FATAL_FAILURE(scale(enemy, 5));   // what Apply All has to apply
    ASSERT_NO_FATAL_FAILURE(save());
    const std::string there = withoutEnemysChildren(text(MAIN));
    switchTo(ENEMY, withoutChildren(enemyFile));
    const std::string kept = "scale: [2, 2, 2]";   // Body's override
    ASSERT_NE(there.find(kept), std::string::npos);
    const auto instance = [&]() { return YAML::Dump(Stream::encodeEntity(enemy, scene(), project.get(), sceneProject())); };
    ASSERT_NE(instance().find(kept), std::string::npos);

    struct Case {
        const char* name;
        std::function<Command*()> make;
        bool keeps;
    };
    const std::vector<Case> cases{
        {"Revert All", [&]() { return PrefabOverridesCmd::revertAll(project.get(), sceneId(), enemy); }, true},
        {"Apply All", [&]() { return PrefabOverridesCmd::applyAll(project.get(), sceneId(), enemy); }, true},
        {"Unpack", [&]() { return new UnpackPrefabCmd(project.get(), sceneId(), {enemy}, false); }, false},
        {"Replace", [&]() { return new ReplacePrefabCmd(project.get(), sceneId(), {enemy}, WHEEL); }, false},
    };
    for (const Case& edit : cases) {
        SCOPED_TRACE(edit.name);
        Command* command = edit.make();
        ASSERT_NE(command, nullptr);
        ASSERT_TRUE(CommandHandle::get(sceneId())->addCommandNoMerge(command));
        EXPECT_EQ(instance().find(kept) != std::string::npos, edit.keeps);
        const std::string prefab = YAML::Dump(project->prefabs().encodePrefabNode(ENEMY));
        EXPECT_EQ(prefab.find(kept), std::string::npos) << "never in the prefab";
        EXPECT_EQ(prefab.find("name: Hat"), std::string::npos) << "its place in the prefab is not known now";
        CommandHandle::get(sceneId())->undo();
        ASSERT_NO_FATAL_FAILURE(save());
        EXPECT_EQ(text(MAIN), there) << "undone";
    }
    switchTo(ENEMY, enemyFile);
    expectEdits();
}

// #1604: a refresh takes as long for each instance however many the scenes hold. Counted in allocations,
// which are the same in every run. The instances are where they were, in the list and in the world
TEST_F(PrefabMissingMember, ARefreshCostsNoMoreForEachInstanceWithMoreOfThem) {
    const auto bodyAt = [&](const std::string& height) {
        std::string file = enemyFile;
        const std::string line = "position: [0, 1, 0]";
        const size_t at = file.find(line, file.find("name: Body"));
        EXPECT_NE(at, std::string::npos);
        return at == std::string::npos ? file : file.replace(at, line.size(), "position: [0, " + height + ", 0]");
    };
    const auto instantiate = [&](uint32_t id) {
        auto* import = new ImportPrefabCmd(project.get(), id, ENEMY);
        import->setQuiet(true);
        EXPECT_TRUE(CommandHandle::get(id)->addCommandNoMerge(import));
        return import->getRootEntity();
    };
    const uint32_t first = sceneId();
    project->createNewScene("Second", SceneType::SCENE_3D);
    const uint32_t second = project->getSelectedSceneId();
    ASSERT_NE(second, first);
    ASSERT_NE(project->getScene(second), nullptr);
    ASSERT_NO_FATAL_FAILURE(open());   // the new one took its place
    ASSERT_NE(project->getScene(second)->scene, nullptr);
    const Entity far = instantiate(second);

    std::vector<Entity> roots;
    const auto allocationsForEach = [&](size_t count, const std::string& height, float expected) {
        while (roots.size() < count) {
            roots.push_back(instantiate(sceneId()));
            if (roots.size() % 10 == 0) {
                // without a Transform: its place is the one it has in the list
                const Entity loose = scene()->createEntity();
                scene()->setEntityName(loose, "Loose");
                sceneProject()->entities.push_back(loose);
            }
        }
        const std::vector<Entity> before = sceneProject()->entities;
        dir.write(ENEMY, bodyAt(height));
        const testsupport::ThreadAllocationCount allocations;
        project->refreshAssetDatabase(true);
        const double each = (double)allocations.count() / (double)count;
        EXPECT_TRUE(sceneProject()->entities == before) << "the list keeps its order";
        for (Entity root : roots) {
            const Transform& rootTransform = scene()->getComponent<Transform>(root);
            const Transform& body = scene()->getComponent<Transform>(childNamed(root, "Body"));
            EXPECT_FLOAT_EQ(body.position.y, expected);
            EXPECT_FLOAT_EQ(body.worldPosition.y, rootTransform.worldPosition.y + expected);
        }
        const SceneProject& other = *project->getScene(second);
        const Entity farBody = childIn(other, far, "Body");
        EXPECT_NE(farBody, NULL_ENTITY);
        if (farBody != NULL_ENTITY) {
            EXPECT_FLOAT_EQ(other.scene->getComponent<Transform>(farBody).position.y, expected);
        }
        return each;
    };
    const double few = allocationsForEach(20, "4.5", 4.5f);
    const double many = allocationsForEach(120, "6.25", 6.25f);
    std::printf("[ measure ] a refresh: %.0f allocations an instance with 20, %.0f with 120\n", few, many);
    if (testsupport::countsAllocations()) {
        EXPECT_GT(few, 0.0);
        EXPECT_LT(many, few * 1.1);
    }
}

// A prefab used while another program still writes it has a GUID of the editor's own until its file
// shows one: the instances and the scenes naming the first one follow the file
TEST_F(PrefabMissingMember, APrefabUsedWhileItIsWrittenKeepsItsInstances) {
    AssetDatabase::setSettling(AssetDatabase::SETTLE_TIME);
    struct Whole {
        ~Whole() { AssetDatabase::setSettling(std::chrono::milliseconds(0)); }
    } whole;
    const char* LATE = "prefabs/Late.prefab";
    const std::string own = "0123456789abcdef0123456789abcdef";
    const std::string guidLine = enemyFile.substr(enemyFile.find("guid: "), 39);
    std::string there = enemyFile;
    there.erase(there.find(guidLine), guidLine.size());
    dir.write(LATE, there);
    project->refreshAssetDatabase(true);
    const std::string made = project->getAssetDatabase().getGuid(LATE);
    ASSERT_FALSE(made.empty());
    auto* import = new ImportPrefabCmd(project.get(), sceneId(), LATE);
    CommandHandle::get(sceneId())->addCommandNoMerge(import);
    const auto instance = [&]() {
        for (Entity entity : sceneProject()->entities) {
            const PrefabComponent* component = scene()->findComponent<PrefabComponent>(entity);
            if (component && component->path == LATE) return entity;
        }
        return Entity(NULL_ENTITY);
    };
    const Entity root = instance();
    ASSERT_NE(root, NULL_ENTITY);
    EXPECT_EQ(scene()->getComponent<PrefabComponent>(root).guid, made);
    ASSERT_NO_FATAL_FAILURE(save());
    ASSERT_NE(text(MAIN).find(made), std::string::npos);
    EXPECT_EQ(text(LATE), there) << "nothing written into it yet";

    there.insert(there.find('\n') + 1, "guid: " + own + "\n");
    dir.write(LATE, there);
    project->refreshAssetDatabase(true);
    ASSERT_EQ(project->getAssetDatabase().getGuid(LATE), own);
    EXPECT_EQ(project->prefabs().getMissingPrefab(sceneId(), root), nullptr);
    EXPECT_EQ(scene()->getComponent<PrefabComponent>(root).guid, own);
    EXPECT_NE(childNamed(root, "Body"), NULL_ENTITY);
    EXPECT_TRUE(sceneProject()->isModified) << "its file still names the other";

    // the scene file as saved, with the dropped GUID (the new scene close() makes saves one with changes)
    sceneProject()->isModified = false;
    ASSERT_NO_FATAL_FAILURE(close());
    ASSERT_NE(text(MAIN).find(made), std::string::npos);
    ASSERT_NO_FATAL_FAILURE(open());
    const Entity again = instance();
    ASSERT_NE(again, NULL_ENTITY);
    EXPECT_EQ(project->prefabs().getMissingPrefab(sceneId(), again), nullptr);
    EXPECT_EQ(scene()->getComponent<PrefabComponent>(again).guid, own);
    ASSERT_NO_FATAL_FAILURE(save());
    EXPECT_EQ(text(MAIN).find(made), std::string::npos);
    EXPECT_NE(text(MAIN).find(own), std::string::npos);
}

// Nobody touches the file again: the editor's own loop ends the wait. The end of a session does too
TEST_F(PrefabMissingMember, ANewFileGetsItsGuidWithoutAnotherChange) {
    std::chrono::steady_clock::time_point now{std::chrono::hours(1)};
    AssetDatabase::setSettling(AssetDatabase::SETTLE_TIME, [&now]() { return now; });
    struct Whole {
        ~Whole() { AssetDatabase::setSettling(std::chrono::milliseconds(0)); }
    } whole;
    const std::string file = "assets/gold.material";
    dir.write(file, "name: Gold\n");
    project->refreshAssetDatabase(true);
    const std::string guid = project->getAssetDatabase().getGuid(file);
    ASSERT_FALSE(guid.empty());
    EXPECT_FALSE(project->getAssetDatabase().identitiesDue());
    EXPECT_EQ(text(file), "name: Gold\n");
    now += AssetDatabase::SETTLE_TIME;
    for (int i = 0; i < 2000 && project->getAssetDatabase().identitiesDue(); i++) {
        project->updateAssetScan();   // one starts the walk, a later one applies it
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(text(file), "guid: " + guid + "\nname: Gold\n");

    // a path names the asset as its file is now, not as it was when it was half written
    const std::string own = "0123456789abcdef0123456789abcdef";
    dir.write("assets/rust.material", "name: Rust\n");
    project->refreshAssetDatabase(true);
    dir.write("assets/rust.material", "name: Rust\nguid: " + own + "\n");
    EXPECT_EQ(project->resolveAsset("assets/rust.material", "", AssetType::Unknown).guid.str(), own);

    // still written when the session ends: named, and not waited for without end
    dir.write("assets/slow.material", "name: Slow\n");
    project->refreshAssetDatabase(true);
    EXPECT_EQ(project->settleAssetIdentities(std::chrono::milliseconds(30)), std::vector<std::string>{"assets/slow.material"});
    now += AssetDatabase::SETTLE_TIME;
    EXPECT_TRUE(project->settleAssetIdentities(std::chrono::seconds(30)).empty());
    EXPECT_NE(text("assets/slow.material").find("guid: "), std::string::npos);
}

}  // namespace PrefabMissingMemberTest_cpp
