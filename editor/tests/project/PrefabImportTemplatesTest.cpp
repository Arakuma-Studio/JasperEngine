// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A prefab import copies the asset's GameObjects from templates decoded once (#1443,
// project/PrefabImportTemplates.h). What it makes is what encoding and decoding them for every
// instance made: the scene, its ids and order, the load reports, the cooked files, over nested
// prefabs, variants, overrides, unknown data and missing files. And what keeps the decode.

#include <gtest/gtest.h>

#include "asset/FileOpsTestProject.h"
#include "support/EditorTestSupport.h"
#include "support/PosixCompat.h"

#include "Catalog.h"
#include "Project.h"
#include "Stream.h"
#include "StreamPreserved.h"
#include "asset/AssetOps.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/CreatePrefabCmd.h"
#include "command/type/CreatePrefabVariantAssetCmd.h"
#include "command/type/DeleteEntityCmd.h"
#include "command/type/ImportPrefabCmd.h"
#include "command/type/PrefabOverrideCmd.h"
#include "command/type/PropertyCmd.h"
#include "component/CameraComponent.h"
#include "component/MeshComponent.h"
#include "component/RigidbodyComponent.h"
#include "component/ScriptComponent.h"
#include "component/Transform.h"
#include "util/CameraTextureLink.h"
#include "project/PrefabImportTemplates.h"
#include "project/ProjectCook.h"
#include "project/ProjectScripts.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace jasperengine::editor {

    class PrefabImportTemplatesTestAccess {
    public:
        static void setOff(bool off) { PrefabImportTemplates::off = off; }
        // as when this prefab was unloaded and the allocator gave its registry's address to another
        static void setRegistryAddress(PrefabImportTemplates& templates, const std::filesystem::path& path, const EntityRegistry* registry) {
            templates.entries.at(path).registry = registry;
        }
    };

}

namespace PrefabImportTemplatesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::editor::test::FileOpsProjectTest;
namespace fs = std::filesystem;

namespace {

    // every instance's GameObjects encoded and decoded, as every import did
    struct EachInstanceDecoded {
        explicit EachInstanceDecoded(bool off) { PrefabImportTemplatesTestAccess::setOff(off); }
        ~EachInstanceDecoded() { PrefabImportTemplatesTestAccess::setOff(false); }
    };

    // a node a step, as ProjectCookCacheTest's
    struct OneNodeAStep {
        OneNodeAStep() { setenv("JASPER_TEST_COOK_STEP_BUDGET_MS", "0", 1); }
        ~OneNodeAStep() { unsetenv("JASPER_TEST_COOK_STEP_BUDGET_MS"); }
    };

    // the kinds of GameObject the Kinds prefab holds one of: audited components and ones that decode
    const EntityCreationType KINDS[] = {
        EntityCreationType::BOX, EntityCreationType::PLANE, EntityCreationType::SPHERE, EntityCreationType::SPRITE,
        EntityCreationType::TILEMAP, EntityCreationType::PANEL, EntityCreationType::IMAGE, EntityCreationType::TEXT,
        EntityCreationType::BUTTON, EntityCreationType::SCROLLBAR, EntityCreationType::PROGRESSBAR, EntityCreationType::INPUT_FIELD,
        EntityCreationType::POLYGON, EntityCreationType::LAYOUT_GROUP, EntityCreationType::CANVAS_GROUP,
        EntityCreationType::POINT_LIGHT, EntityCreationType::SPOT_LIGHT, EntityCreationType::RIGIDBODY2D, EntityCreationType::RIGIDBODY,
        EntityCreationType::FOG, EntityCreationType::CAMERA, EntityCreationType::AUDIO_SOURCE, EntityCreationType::ANIMATION,
        EntityCreationType::POSITION_TWEEN, EntityCreationType::PARTICLE_SYSTEM, EntityCreationType::LINE_RENDERER,
        EntityCreationType::TRAIL_RENDERER, EntityCreationType::MESH_POLYGON, EntityCreationType::REFLECTION_PROBE,
        EntityCreationType::SPLINE_PATH, EntityCreationType::WORLD_MARKER, EntityCreationType::VIDEO_PLAYER,
    };

    const char* UNKNOWN_PREFAB = "prefabs/Unknown.prefab";
    // two holders alike but for where each has its nested Wheel, the same GameObject in both
    const char* LEFT_PREFAB = "prefabs/Left.prefab";
    const char* RIGHT_PREFAB = "prefabs/Right.prefab";

    class PrefabImportTemplatesTest : public FileOpsProjectTest {
    protected:
        uint32_t sceneId = NULL_PROJECT_SCENE;

        void prepare() override {
            dir.write("CMakeLists.txt", "# the project's build\n");
            for (const auto& [path, guid, x] : {std::tuple(LEFT_PREFAB, "e1e1e1e1e1e1e1e1e1e1e1e1e1e00011", "-5"),
                                                std::tuple(RIGHT_PREFAB, "e2e2e2e2e2e2e2e2e2e2e2e2e2e00012", "50")}) {
                std::string holder = dir.read("prefabs/Enemy.prefab");
                replaceOnce(holder, "guid: e0e0e0e0e0e0e0e0e0e0e0e0e0e00001", std::string("guid: ") + guid);
                replaceOnce(holder, "position: [0, -1, 0]", std::string("position: [") + x + ", -1, 0]");
                dir.write(path, holder);
            }
            dir.write("assets/physics/Ice.physicsmaterial", "{\"format\": \"jasperengine.physicsmaterial\", \"version\": 1}\n");
        }

        void TearDown() override {
            PrefabImportTemplatesTestAccess::setOff(false);
            FileOpsProjectTest::TearDown();
        }

        SceneProject* sceneProject() { return project->getScene(sceneId); }
        Scene* scene() { return sceneProject()->scene; }
        CommandHistory* history() { return CommandHandle::get(sceneId); }

        Entity create(const std::string& name, EntityCreationType type, Entity parent = NULL_ENTITY) {
            auto* cmd = new CreateEntityCmd(project.get(), sceneId, name, type, parent);
            cmd->setQuiet(true);
            EXPECT_TRUE(history()->addCommandNoMerge(cmd)) << name;
            return cmd->getEntity();
        }

        Entity instantiate(const std::string& path, Entity parent = NULL_ENTITY) {
            auto* cmd = new ImportPrefabCmd(project.get(), sceneId, path, parent);
            cmd->setQuiet(true);
            EXPECT_TRUE(history()->addCommandNoMerge(cmd)) << path;
            return cmd->getRootEntity();
        }

        void makePrefab(Entity entity, const std::string& path) {
            ASSERT_TRUE(history()->addCommandNoMerge(new CreatePrefabCmd(project.get(), sceneId, path,
                Stream::encodeEntity(entity, scene(), project.get(), sceneProject()))));
        }

        // the GameObject of this name in the branch of `root`
        Entity below(Entity root, const std::string& name) {
            for (Entity entity : sceneProject()->entities) {
                if (scene()->getEntityName(entity) != name) continue;
                for (Entity up = entity; up != NULL_ENTITY;) {
                    if (up == root) return entity;
                    const Transform* transform = scene()->findComponent<Transform>(up);
                    up = transform ? transform->parent : NULL_ENTITY;
                }
            }
            ADD_FAILURE() << "no " << name << " below " << scene()->getEntityName(root);
            return NULL_ENTITY;
        }

        template<typename T>
        void set(Entity entity, ComponentType type, const std::string& property, const T& value) {
            ASSERT_TRUE(history()->addCommandNoMerge(new PropertyCmd<T>(project.get(), sceneId, entity, type, property, value))) << property;
        }

        void moveTo(Entity entity, float x) { set(entity, ComponentType::Transform, "position", Vector3(x, 2, 3)); }
        void remove(Entity entity) { ASSERT_TRUE(history()->addCommandNoMerge(new DeleteEntityCmd(project.get(), sceneId, entity))); }

        void applyTo(Entity entity, const std::string& property, const std::string& prefab) {
            ASSERT_TRUE(history()->addCommandNoMerge(new PrefabOverrideCmd(project.get(), sceneId, entity,
                PrefabOverrideCmd::Operation::ApplyProperty, ComponentType::Transform, {property}, 0, prefab)));
        }

        static std::string instanceNode(int entity, const std::string& name, const std::string& path, const std::string& guid) {
            return "  - type: Entity\n    entity: " + std::to_string(entity) + "\n    name: " + name + "\n    components:\n      transform:\n"
                   "        position: [0, 0, 0]\n        rotation: {x: 0, y: 0, z: 0, w: 1}\n        scale: [1, 1, 1]\n      prefab:\n"
                   "        name: " + name + "\n        path: " + path + "\n        guid: " + guid + "\n    prefabInstance:\n      version: 3\n";
        }

        static void replaceOnce(std::string& text, const std::string& from, const std::string& to) {
            const size_t at = text.find(from);
            ASSERT_NE(at, std::string::npos) << from;
            text.replace(at, from.size(), to);
        }

        // Varied.scene, closed: instances of prefabs of every shape
        void makeVariedScene() {
            Material red;
            red.name = "materials/Red.material";
            red.baseColorFactor = Vector4(1, 0, 0, 1);
            dir.write("materials/Red.material", YAML::Dump(Stream::encodeMaterial(red)) + "\n");

            // as the fixture has it: a save below writes it in the format of now
            const std::string enemyFile = dir.read("prefabs/Enemy.prefab");
            std::string error;
            sceneId = project->createSceneNow("Varied", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
            ASSERT_NE(sceneProject(), nullptr) << error;

            const Entity kinds = create("Kinds", EntityCreationType::GAMEOBJECT);
            int index = 0;
            for (EntityCreationType type : KINDS) {
                const Entity made = create("Kind" + std::to_string(index++), type, kinds);
                if (type == EntityCreationType::BOX) {
                    scene()->getComponent<MeshComponent>(made).submeshes[0].material = red;
                    create("Grandchild", EntityCreationType::BOX, made);
                }
            }
            // textures showing the prefab's own camera: each instance's name its copy of it
            const Entity camera = below(kinds, "Kind20");
            ASSERT_NE(scene()->findComponent<CameraComponent>(camera), nullptr);
            scene()->getComponent<MeshComponent>(below(kinds, "Kind0")).submeshes[0].material.pbr.edit().clearcoat.map =
                CameraTextureLink::make(scene(), camera);
            scene()->getComponent<MeshComponent>(below(kinds, "Kind2")).submeshes[0].material.baseColorTexture =
                CameraTextureLink::make(scene(), camera);
            // a file named by its path, with its GUID beside it (asset/PathOnlyGuids.h), on a component that is copied
            ASSERT_NE(scene()->findComponent<RigidbodyComponent>(below(kinds, "Kind18")), nullptr);
            scene()->getComponent<RigidbodyComponent>(below(kinds, "Kind18")).material = "physics/Ice.physicsmaterial";
            makePrefab(kinds, "prefabs/Kinds.prefab");

            // nested instances, with what this prefab overrides, removes and adds of them
            const Entity holder = create("Holder", EntityCreationType::GAMEOBJECT);
            instantiate("prefabs/Kinds.prefab", holder);
            instantiate("prefabs/Enemy.prefab", holder);
            const Entity enemy = instantiate("prefabs/Enemy.prefab", holder);
            scene()->setEntityName(enemy, "Second Enemy");
            set(enemy, ComponentType::Transform, "scale", Vector3(2, 2, 2));
            set(enemy, ComponentType::ScriptComponent, "scripts[0].speed", 7.5f);
            moveTo(below(enemy, "Body"), 6);
            create("Hat", EntityCreationType::BOX, enemy);
            create("Buckle", EntityCreationType::BOX, below(enemy, "Body"));
            remove(below(enemy, "Wheel"));
            makePrefab(holder, "prefabs/Holder.prefab");

            // a variant, and a variant of it, each with an override of its own
            ASSERT_TRUE(history()->addCommandNoMerge(new CreatePrefabVariantAssetCmd(project.get(), "prefabs/Holder.prefab", "prefabs/Variant.prefab")));
            const Entity variant = instantiate("prefabs/Variant.prefab");
            moveTo(below(variant, "Kind0"), 11);
            applyTo(below(variant, "Kind0"), "position", "prefabs/Variant.prefab");
            ASSERT_TRUE(history()->addCommandNoMerge(new CreatePrefabVariantAssetCmd(project.get(), "prefabs/Variant.prefab", "prefabs/Variant2.prefab")));
            const Entity variant2 = instantiate("prefabs/Variant2.prefab");
            moveTo(below(variant2, "Kind2"), 12);
            applyTo(below(variant2, "Kind2"), "position", "prefabs/Variant2.prefab");

            // the scene's own overrides, removals and additions, at the first level and a nested one
            const Entity edited = instantiate("prefabs/Holder.prefab");
            moveTo(below(edited, "Kind1"), 21);
            set(below(edited, "Grandchild"), ComponentType::Transform, "scale", Vector3(3, 1, 1));
            remove(below(edited, "Kind5"));
            create("Mine", EntityCreationType::BOX, edited);
            instantiate("prefabs/Enemy.prefab", below(edited, "Kind0"));
            instantiate("prefabs/Kinds.prefab");
            ASSERT_TRUE(project->saveSceneNow(sceneId, "Varied.scene", &error)) << error;
            ASSERT_NO_FATAL_FAILURE(jasperengine::editor::test::closeProject(*project));
            project.reset();
            for (const char* suffix : {"", ".meta"}) {
                fs::rename(abs(std::string("assets/physics/Ice.physicsmaterial") + suffix), abs(std::string("assets/physics/Snow.physicsmaterial") + suffix));
            }

            // by hand, what the editor does not write: data it cannot read, on the root, on a member and
            // on a nested root, and prefabs that are not there
            std::string unknown = enemyFile;
            replaceOnce(unknown, "guid: e0e0e0e0e0e0e0e0e0e0e0e0e0e00001", "guid: c0c0c0c0c0c0c0c0c0c0c0c0c0c00009");
            replaceOnce(unknown, "      script:\n        scripts:", "      fromTheFuture: {power: 9}\n      script:\n        scripts:");
            replaceOnce(unknown, "        name: Body\n", "        name: Body\n        futureKey: [1, 2]\n");
            replaceOnce(unknown, "            position: [0, 1, 0]\n", "            position: [0, 1, 0]\n            futureField: 3\n");
            replaceOnce(unknown, "          prefab: {name: Wheel,", "          light: {type: gibberish, range: 4}\n          prefab: {name: Wheel,");
            dir.write(UNKNOWN_PREFAB, unknown);
            std::string nestsGone = enemyFile;
            replaceOnce(nestsGone, "guid: e0e0e0e0e0e0e0e0e0e0e0e0e0e00001", "guid: d0d0d0d0d0d0d0d0d0d0d0d0d0d00008");
            replaceOnce(nestsGone, "path: prefabs/Wheel.prefab, guid: f0f0f0f0f0f0f0f0f0f0f0f0f0f00002",
                        "path: prefabs/Gone.prefab, guid: a1a1a1a1a1a1a1a1a1a1a1a1a1a00007");
            dir.write("prefabs/NestsGone.prefab", nestsGone);
            std::string text = dir.read("Varied.scene");
            const std::string list = "\nentities:\n";
            ASSERT_NE(text.find(list), std::string::npos);
            text.insert(text.find(list) + list.size(),
                instanceNode(90001, "Unknown", UNKNOWN_PREFAB, "c0c0c0c0c0c0c0c0c0c0c0c0c0c00009") +
                instanceNode(90002, "Unknown Too", UNKNOWN_PREFAB, "c0c0c0c0c0c0c0c0c0c0c0c0c0c00009") +
                instanceNode(90003, "Nests Gone", "prefabs/NestsGone.prefab", "d0d0d0d0d0d0d0d0d0d0d0d0d0d00008") +
                instanceNode(90004, "Gone", "prefabs/Gone.prefab", "a1a1a1a1a1a1a1a1a1a1a1a1a1a00007"));
            dir.write("Varied.scene", text);
        }

        void openVaried() {
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
            std::string error;
            sceneId = project->openSceneNow(dir.path() / "Varied.scene", false, UnsavedChoice::Discard, &error);
            ASSERT_NE(sceneProject(), nullptr) << error;
            ASSERT_NE(scene(), nullptr);
        }

        using Parts = std::map<std::string, std::string>;

        // the open scene as text: every GameObject's own values, prefab members too, in the scene's
        // order, the Transforms' order, what a save writes and what the load reported
        void addScene(const std::string& stage, Parts& parts) {
            std::string order;
            for (Entity entity : sceneProject()->entities) {
                const std::string id = std::to_string(entity);
                order += id + " ";
                parts[stage + " GameObject " + id] = scene()->getEntityName(entity) + " active " + std::to_string(scene()->isEntityActive(entity)) +
                    " tag " + scene()->getEntityTag(entity) + " layer " + std::to_string(scene()->getEntityLayer(entity)) + "\n" +
                    YAML::Dump(Stream::encodeComponents(entity, scene(), scene()->getSignature(entity)));
                if (const Transform* transform = scene()->findComponent<Transform>(entity)) {
                    parts[stage + " GameObject " + id] += "\nparent " + std::to_string(transform->parent) + " needUpdate " +
                        std::to_string(transform->needUpdate);
                }
                if (const MeshComponent* mesh = scene()->findComponent<MeshComponent>(entity)) {
                    parts[stage + " GameObject " + id] += "\nneedReload " + std::to_string(mesh->needReload) + " loadCalled " +
                        std::to_string(mesh->loadCalled) + " submeshes " + std::to_string(mesh->numSubmeshes);
                }
            }
            parts[stage + " order"] = order;
            std::string transforms;
            auto array = scene()->getComponentArray<Transform>();
            for (size_t i = 0; i < array->size(); i++) transforms += std::to_string(array->getEntity(i)) + " ";
            parts[stage + " Transforms"] = transforms;
            parts[stage + " saved"] = YAML::Dump(Stream::encodeSceneProject(project.get(), sceneProject()));
            std::string report;
            for (const LoadIssue& issue : sceneProject()->loadReport.issues) {
                // (one without a path is of a copy in a registry of its own: how many an import makes
                // is its affair, and each repeats one of the scene's)
                if (issue.entityPath.empty()) continue;
                report += issue.entityPath + " | " + std::to_string(issue.entity) + " | " + issue.component + " | " + issue.field + " | " +
                    issue.message + " | " + issue.value + "\n";
            }
            parts[stage + " report"] = report;
            const PreservedStore* store = findPreservedStore(scene());
            parts[stage + " preserved"] = std::to_string(store ? store->count() : 0);
        }

        void addCooked(const std::string& stage, Parts& parts) {
            std::error_code ec;
            const fs::path root = abs(".jasperengine/cooked");
            for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                const std::string file = it->path().lexically_relative(root).generic_string();
                if (it->is_regular_file()) parts[stage + " " + file] = dir.read(".jasperengine/cooked/" + file);
            }
        }

        void removeCooked() {
            std::error_code ec;
            fs::remove_all(abs(".jasperengine/cooked"), ec);
        }

        // a cook pass from start to end; `between` after each step
        void runPass(const std::function<void()>& between = {}) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
            project->cook().markGeneratedSourcesDirty();
            do {
                project->cook().updateGeneratedSources();
                if (between) between();
                std::this_thread::yield();
            } while (project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline);
            ASSERT_FALSE(project->cook().getCookProgress().active);
        }

        // A pass in which `change` comes when Enemy's templates are made and its bake is still to come
        // (every scene is cooked), against the script build's bake after it, which is returned
        Parts bakeWithAChangeBetweenSteps(const std::function<void(Prefab&)>& change) {
            removeCooked();
            const OneNodeAStep budget;
            bool changed = false;
            runPass([&]() {
                const ProjectCook::CookProgress progress = project->cook().getCookProgress();
                if (changed || !progress.active || progress.done < progress.total) return;
                changed = true;
                Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
                ASSERT_NE(enemy, nullptr);
                change(*enemy);
            });
            EXPECT_TRUE(changed);
            Parts passed;
            addCooked("", passed);
            removeCooked();
            project->scripts().prepareScriptBuild();
            Parts built;
            addCooked("", built);
            size_t prefabs = 0;
            for (const auto& [file, bytes] : built) {
                if (file.rfind(" prefabs/", 0) != 0) continue;
                prefabs++;
                EXPECT_TRUE(passed.count(file) && passed.at(file) == bytes) << file << " was baked from the prefab as it was";
            }
            EXPECT_GE(prefabs, 2u);
            return built;
        }

        // a closed scene with one instance of `prefab`, and nothing else that keeps it loaded
        void makeClosedScene(const std::string& name, const std::string& prefab) {
            std::string error;
            sceneId = project->createSceneNow(name, SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
            ASSERT_NE(sceneProject(), nullptr) << error;
            instantiate(prefab);
            ASSERT_TRUE(project->saveSceneNow(sceneId, name + ".scene", &error)) << error;
            ASSERT_TRUE(project->closeSceneNow(sceneId, UnsavedChoice::Discard, &error)) << error;
            ASSERT_EQ(project->prefabs().getPrefab(prefab), nullptr);
        }

        // what the editor makes of Varied.scene, in one session of its own
        Parts session(bool eachInstanceDecoded) {
            const EachInstanceDecoded decoded(eachInstanceDecoded);
            Parts parts;
            removeCooked();
            openVaried();
            if (::testing::Test::HasFatalFailure()) return parts;
            addScene("opened", parts);

            const Entity added = instantiate("prefabs/Variant2.prefab");
            addScene("instantiated", parts);
            history()->undo();
            addScene("undone", parts);
            history()->redo();
            addScene("redone", parts);
            remove(added);
            history()->undo();
            addScene("delete undone", parts);
            // the asset edited: every instance of it, and of what nests it, made again
            Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
            EXPECT_NE(enemy, nullptr);
            if (!enemy) return parts;
            enemy->registry->getComponent<Transform>(1002).scale = Vector3(4, 4, 4);
            enemy->isModified = true;
            project->prefabs().refreshPrefabInstances("prefabs/Enemy.prefab");
            addScene("refreshed", parts);

            runPass();
            addCooked("pass", parts);
            removeCooked();
            project->scripts().prepareScriptBuild();
            addCooked("script build", parts);
            jasperengine::editor::test::closeProject(*project);
            project.reset();
            return parts;
        }
    };

    class PrefabImportTemplatesSlow : public PrefabImportTemplatesTest {};

}

TEST_F(PrefabImportTemplatesSlow, AnImportMakesWhatDecodingEveryInstanceMade) {
    ASSERT_NO_FATAL_FAILURE(makeVariedScene());
    const Parts decoded = session(true);
    ASSERT_FALSE(HasFatalFailure());
    const Parts copied = session(false);
    ASSERT_FALSE(HasFatalFailure());

    // what the comparison covers is there
    ASSERT_GT(decoded.size(), 1000u);
    EXPECT_NE(decoded.at("opened report").find("futureField"), std::string::npos);
    EXPECT_NE(decoded.at("opened report").find("gibberish"), std::string::npos);
    EXPECT_NE(decoded.at("opened preserved"), "0");
    EXPECT_TRUE(std::any_of(decoded.begin(), decoded.end(), [](const auto& part) {
        return part.first.rfind("opened GameObject ", 0) == 0 && part.second.find("material: physics/Snow.physicsmaterial") != std::string::npos;
    })) << "a physics material renamed while the project was closed is found by its GUID";
    EXPECT_NE(decoded.at("opened saved").find("prefabs/Gone.prefab"), std::string::npos);
    EXPECT_NE(decoded.at("opened order"), decoded.at("instantiated order"));
    EXPECT_NE(decoded.at("refreshed Transforms"), "");
    std::set<std::string> cameras;
    for (const auto& [name, value] : decoded) {
        const size_t link = name.rfind("opened GameObject ", 0) == 0 ? value.find("camera: ") : std::string::npos;
        if (link != std::string::npos) cameras.insert(value.substr(link, value.find('\n', link) - link));
    }
    EXPECT_GE(cameras.size(), 6u) << "each instance's textures show its own camera";

    size_t cookedFiles = 0;
    for (const auto& [name, value] : decoded) {
        cookedFiles += name.rfind("pass prefabs/", 0) == 0;
        const auto other = copied.find(name);
        ASSERT_NE(other, copied.end()) << name;
        // (a cooked file is not text to print)
        if (name.rfind("pass ", 0) == 0 || name.rfind("script build ", 0) == 0) EXPECT_TRUE(other->second == value) << name;
        else EXPECT_EQ(other->second, value) << name;
        if (HasFailure()) return;
    }
    EXPECT_EQ(copied.size(), decoded.size());
    EXPECT_GE(cookedFiles, 6u);
}

// The comparison above is not of templates with themselves: a GameObject with data this editor
// cannot read, and a component type nobody audited, are decoded for each instance
TEST_F(PrefabImportTemplatesSlow, WhatACopyCouldNotMakeIsDecodedForEachInstance) {
    ASSERT_NO_FATAL_FAILURE(makeVariedScene());
    ASSERT_NO_FATAL_FAILURE(openVaried());
    PrefabImportTemplates templates;
    std::vector<Entity> roots;
    {
        const PrefabImportTemplates::Use use(templates);
        roots = {instantiate(UNKNOWN_PREFAB), instantiate(UNKNOWN_PREFAB)};
        instantiate("prefabs/Kinds.prefab");
    }
    const Prefab* unknown = project->prefabs().getPrefab(UNKNOWN_PREFAB);
    ASSERT_NE(unknown, nullptr);
    const auto asset = templates.forAsset(UNKNOWN_PREFAB, *unknown, project->getAssetDatabase().getVersion());
    ASSERT_NE(asset, nullptr);
    for (Entity entity : {1001, 1002, 1003}) {
        ASSERT_TRUE(asset->has(entity));
        EXPECT_FALSE(asset->object(entity).plain) << unknown->registry->getEntityName(entity);
        EXPECT_TRUE(asset->object(entity).components.empty());
    }
    // each instance has the unknown data of its own
    const PreservedStore* store = findPreservedStore(scene());
    ASSERT_NE(store, nullptr);
    for (Entity root : roots) {
        const PreservedEntity* body = store->find(below(root, "Body"));
        ASSERT_NE(body, nullptr);
        EXPECT_EQ(body->rootKeys.size(), 1u);
        EXPECT_EQ(body->fieldGroups.size(), 1u);
    }

    const Prefab* kinds = project->prefabs().getPrefab("prefabs/Kinds.prefab");
    ASSERT_NE(kinds, nullptr);
    const auto kindsAsset = templates.forAsset("prefabs/Kinds.prefab", *kinds, project->getAssetDatabase().getVersion());
    ASSERT_NE(kindsAsset, nullptr);
    std::set<ComponentType> copied;
    std::set<ComponentType> decoded;
    for (Entity entity : kinds->registryEntities) {
        ASSERT_TRUE(kindsAsset->has(entity));
        const PrefabImportTemplates::Object& object = kindsAsset->object(entity);
        EXPECT_TRUE(object.plain) << kinds->registry->getEntityName(entity);
        for (const PrefabImportTemplates::Component& component : object.components) {
            (component.value.empty() ? decoded : copied).insert(component.desc->type);
            if (component.value.empty()) EXPECT_TRUE(component.node.IsMap()) << component.desc->key;
            else EXPECT_TRUE(PrefabImportTemplates::copiesDecodedValue(component.desc->type)) << component.desc->key;
        }
    }
    for (ComponentType type : {ComponentType::Transform, ComponentType::MeshComponent, ComponentType::LightComponent, ComponentType::UIComponent,
                               ComponentType::RectTransformComponent, ComponentType::RigidbodyComponent, ComponentType::TextComponent}) {
        EXPECT_TRUE(copied.count(type)) << Catalog::getComponentName(type);
    }
    // a camera owns a framebuffer: a copy would share it
    for (ComponentType type : {ComponentType::CameraComponent, ComponentType::ParticleSystemComponent, ComponentType::Rigidbody2DComponent}) {
        EXPECT_TRUE(decoded.count(type)) << Catalog::getComponentName(type);
        EXPECT_FALSE(copied.count(type)) << Catalog::getComponentName(type);
    }
}

// A component type is decoded for each instance until someone audits it: a new one is not copied by
// default. Adding one here says its decode reads its node alone and points to nothing it shares
TEST(PrefabImportTemplatesAudit, OnlyTheAuditedComponentsAreCopied) {
    const std::set<ComponentType> audited = {
        ComponentType::Transform, ComponentType::ScriptComponent, ComponentType::MeshComponent, ComponentType::LightComponent,
        ComponentType::UIComponent, ComponentType::RectTransformComponent, ComponentType::RigidbodyComponent, ComponentType::PrefabComponent,
        ComponentType::ButtonComponent, ComponentType::ImageComponent, ComponentType::PanelComponent, ComponentType::TextComponent,
        ComponentType::LayoutGroupComponent, ComponentType::SpriteComponent,
    };
    int last = 0;
    size_t copied = 0;
    for (const reflect::ComponentDesc* desc : reflect::all()) {
        EXPECT_EQ(PrefabImportTemplates::copiesDecodedValue(desc->type), audited.count(desc->type) != 0) << desc->cppName;
        copied += PrefabImportTemplates::copiesDecodedValue(desc->type);
        last = std::max(last, static_cast<int>(desc->type));
    }
    EXPECT_EQ(copied, audited.size());
    // the next type to be appended
    EXPECT_FALSE(PrefabImportTemplates::copiesDecodedValue(static_cast<ComponentType>(last + 1)));
}

// One top-level instance of a prefab of many GameObjects was one step of the cook pass: its
// GameObjects are made ready over several now, before it is built and before its bake
TEST_F(PrefabImportTemplatesTest, TheCookPassMakesAPrefabsGameObjectsReadyOverSeveralSteps) {
    std::string error;
    sceneId = project->createSceneNow("Big", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
    ASSERT_NE(sceneProject(), nullptr) << error;
    constexpr size_t PARTS = 20;
    const Entity big = create("Big", EntityCreationType::BOX);
    for (size_t i = 0; i < PARTS; i++) create("Part" + std::to_string(i), EntityCreationType::BOX, big);
    makePrefab(big, "prefabs/Big.prefab");
    ASSERT_TRUE(project->saveSceneNow(sceneId, "Big.scene", &error)) << error;
    removeCooked();
    const OneNodeAStep budget;
    // the steps of a pass, none of them spent waiting for a scene's file
    const auto countSteps = [&]() {
        removeCooked();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        runPass([&]() {
            while (project->cook().getCookProgress().reading && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        });
        return project->cook().getCookProgress().steps;
    };
    size_t unprepared = 0;
    {
        const EachInstanceDecoded decoded(true);
        unprepared = countSteps();
    }
    EXPECT_GT(countSteps(), unprepared + PARTS) << "a GameObject a step at a budget of 0";
    Parts passed;
    addCooked("", passed);
    ASSERT_TRUE(passed.count(" scenes/" + std::to_string(sceneId) + ".jscn"));
    removeCooked();
    project->scripts().prepareScriptBuild();
    Parts built;
    addCooked("", built);
    EXPECT_TRUE(built == passed) << "the same files as the script build's cook";
}

// The pass keeps its templates between steps: a prefab changed after they were made is made again
TEST_F(PrefabImportTemplatesTest, APrefabChangedBetweenStepsIsNotBakedFromOldTemplates) {
    bakeWithAChangeBetweenSteps([&](Prefab& enemy) {
        enemy.registry->getComponent<Transform>(1002).position = Vector3(41, 42, 43);
        enemy.isModified = true;
    });
}

// A nested root brings its own GameObjects, and the ones its holder adds to it come once it exists:
// neither is made twice, by an import, a scene read again or a prefab file changed on disk
TEST_F(PrefabImportTemplatesTest, WhatAHolderAddsToANestedInstanceIsMadeOnce) {
    std::string error;
    sceneId = project->createSceneNow("Nested", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
    ASSERT_NE(sceneProject(), nullptr) << error;
    const Entity holder = create("Holder", EntityCreationType::GAMEOBJECT);
    const Entity enemy = instantiate("prefabs/Enemy.prefab", holder);
    create("Badge", EntityCreationType::BOX, create("Hat", EntityCreationType::BOX, enemy));
    create("Buckle", EntityCreationType::BOX, below(enemy, "Body"));
    makePrefab(holder, "prefabs/Holder.prefab");
    const auto expectOnceInEach = [&](const std::string& hatsChild) {
        std::map<std::string, size_t> made;
        for (Entity entity : sceneProject()->entities) made[scene()->getEntityName(entity)]++;
        for (const char* name : {"Enemy", "Body", "Wheel", "Hat", "Buckle"}) {
            EXPECT_EQ(made[name], 2u) << name;
        }
        EXPECT_EQ(made[hatsChild], 2u) << hatsChild;
    };
    const Entity second = instantiate("prefabs/Holder.prefab");
    expectOnceInEach("Badge");
    EXPECT_EQ(scene()->getComponent<Transform>(below(second, "Hat")).parent, below(second, "Enemy"));
    EXPECT_EQ(scene()->getComponent<Transform>(below(second, "Badge")).parent, below(second, "Hat"));
    EXPECT_EQ(scene()->getComponent<Transform>(below(second, "Buckle")).parent, below(second, "Body"));
    ASSERT_TRUE(project->saveSceneNow(sceneId, "Nested.scene", &error)) << error;

    ASSERT_NO_FATAL_FAILURE(jasperengine::editor::test::closeProject(*project));
    project = std::make_unique<Project>();
    project->setSkipProjectLock(true);
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    sceneId = project->openSceneNow(dir.path() / "Nested.scene", false, UnsavedChoice::Discard, &error);
    ASSERT_NE(sceneProject(), nullptr) << error;
    expectOnceInEach("Badge");

    std::string file = text("prefabs/Holder.prefab");
    replaceOnce(file, "name: Badge", "name: Medal");
    dir.write("prefabs/Holder.prefab", file);
    project->refreshAssetDatabase(true);
    expectOnceInEach("Medal");
}

// A decoded value has the path its GUID led to: a file moved after the templates were made
TEST_F(PrefabImportTemplatesTest, AFileMovedBetweenStepsIsBakedByItsNewPath) {
    Prefab* prefab = project->prefabs().getPrefab("prefabs/Enemy.prefab");
    ASSERT_NE(prefab, nullptr);
    RigidbodyComponent body;
    body.material = "physics/Ice.physicsmaterial";
    prefab->registry->addComponent<RigidbodyComponent>(1002, body);
    const Parts built = bakeWithAChangeBetweenSteps([&](Prefab&) {
        ASSERT_TRUE(AssetOps::move(*project, abs("assets/physics/Ice.physicsmaterial"), abs("assets/physics/Snow.physicsmaterial")).ok);
    });
    EXPECT_TRUE(std::any_of(built.begin(), built.end(), [](const auto& file) { return file.second.find("physics/Snow.physicsmaterial") != std::string::npos; }));
}

// A prefab unloaded with its last scene leaves its registry's address free, and the next one loaded
// can get it: a nested root then took its place from the GameObject of the same id of the other
TEST_F(PrefabImportTemplatesTest, AHolderAtAnUnloadedOnesAddressKeepsItsOwnValues) {
    std::string error;
    sceneId = project->createSceneNow("Holders", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
    ASSERT_NE(sceneProject(), nullptr) << error;
    instantiate(RIGHT_PREFAB);
    const Prefab* right = project->prefabs().getPrefab(RIGHT_PREFAB);
    ASSERT_NE(right, nullptr);
    PrefabImportTemplates templates;
    const PrefabImportTemplates::Use use(templates);
    EXPECT_EQ(scene()->getComponent<Transform>(below(instantiate(LEFT_PREFAB), "Wheel")).position.x, -5.0f);
    PrefabImportTemplatesTestAccess::setRegistryAddress(templates, LEFT_PREFAB, right->registry.get());
    EXPECT_EQ(scene()->getComponent<Transform>(below(instantiate(RIGHT_PREFAB), "Wheel")).position.x, 50.0f);
}

// The same through a pass: neither holder is loaded when it starts, and the first goes with its scene
TEST_F(PrefabImportTemplatesTest, ClosedScenesWithAHolderEachCookAsTheScriptBuildDoes) {
    ASSERT_NO_FATAL_FAILURE(makeClosedScene("First", LEFT_PREFAB));
    ASSERT_NO_FATAL_FAILURE(makeClosedScene("Second", RIGHT_PREFAB));
    removeCooked();
    bool together = false;
    runPass([&]() {
        const ProjectCook::CookProgress progress = project->cook().getCookProgress();
        if (!progress.active || progress.done >= progress.total) return;   // (the bakes load both)
        together = together || (project->prefabs().getPrefab(LEFT_PREFAB) && project->prefabs().getPrefab(RIGHT_PREFAB));
    });
    EXPECT_FALSE(together) << "one is unloaded before the other loads";
    Parts passed;
    addCooked("", passed);
    removeCooked();
    project->scripts().prepareScriptBuild();
    Parts built;
    addCooked("", built);
    ASSERT_GE(built.size(), 4u);
    for (const auto& [file, bytes] : built) {
        EXPECT_TRUE(passed.count(file) && passed.at(file) == bytes) << file;
    }
}

// Templates are of one load of a prefab, whatever address and counts the next one gets, and a load
// that finds the same content is no change of it
TEST_F(PrefabImportTemplatesTest, APrefabReadAgainGetsTemplatesOfItsOwnAndCountsAsNoChange) {
    const YAML::Node file = YAML::Load(dir.read(LEFT_PREFAB));
    Prefab first;
    first.loadRegistry(file);
    Prefab second;
    second.loadRegistry(file);
    PrefabImportTemplates templates;
    const auto ofFirst = templates.forAsset(LEFT_PREFAB, first, 1);
    EXPECT_EQ(templates.forAsset(LEFT_PREFAB, first, 1), ofFirst);
    PrefabImportTemplatesTestAccess::setRegistryAddress(templates, LEFT_PREFAB, second.registry.get());
    const auto ofSecond = templates.forAsset(LEFT_PREFAB, second, 1);
    EXPECT_NE(ofSecond, ofFirst);
    EXPECT_EQ(templates.getRestarts(LEFT_PREFAB), 0u);
    second.contentVersion++;
    EXPECT_NE(templates.forAsset(LEFT_PREFAB, second, 1), ofSecond);
    EXPECT_EQ(templates.getRestarts(LEFT_PREFAB), 1u);
}

// More closed scenes than a prefab may change times in a pass, each unloading it at its end: the
// last one's instance is still made ready ahead, a GameObject a step
TEST_F(PrefabImportTemplatesTest, APrefabUnloadedBetweenScenesIsMadeReadyInTheLastOneToo) {
    constexpr size_t SCENES = 20;
    constexpr size_t PARTS = 20;
    std::string error;
    sceneId = project->createSceneNow("Source", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
    ASSERT_NE(sceneProject(), nullptr) << error;
    const Entity big = create("Big", EntityCreationType::GAMEOBJECT);
    for (size_t i = 0; i < PARTS; i++) create("Part" + std::to_string(i), EntityCreationType::GAMEOBJECT, big);
    makePrefab(big, "prefabs/Big.prefab");
    ASSERT_TRUE(project->saveSceneNow(sceneId, "Source.scene", &error)) << error;
    ASSERT_TRUE(project->closeSceneNow(sceneId, UnsavedChoice::Discard, &error)) << error;
    for (size_t i = 1; i < SCENES; i++) ASSERT_NO_FATAL_FAILURE(makeClosedScene("Closed" + std::to_string(i), "prefabs/Big.prefab"));

    removeCooked();
    const OneNodeAStep budget;
    std::map<size_t, size_t> steps;   // by how many scenes were done
    size_t unloaded = 0;
    size_t scenes = 0;
    runPass([&]() {
        const ProjectCook::CookProgress progress = project->cook().getCookProgress();
        if (!progress.active) return;
        scenes = progress.total;
        if (steps[progress.done]++ == 0) unloaded += project->prefabs().getPrefab("prefabs/Big.prefab") == nullptr;
        while (project->cook().getCookProgress().reading) std::this_thread::yield();
    });
    ASSERT_GE(scenes, SCENES);
    EXPECT_GE(unloaded, SCENES - 1);
    EXPECT_GT(steps[scenes - 1], PARTS);
}

}  // namespace PrefabImportTemplatesTest_cpp
