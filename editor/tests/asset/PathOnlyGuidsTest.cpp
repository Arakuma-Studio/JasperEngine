// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The files a component names in a plain string (an Animator override's clips, a Title Art override's image)
// keep their GUID beside the path in the scene and prefab files (asset/PathOnlyGuids.h, #1505): renamed with
// the scene open or closed, replaced by another file at the old path, gone while the scene is saved

#include <gtest/gtest.h>

#include "asset/FileOpsTestProject.h"

#include "Out.h"
#include "Scene.h"
#include "animation/AnimatorAssetIO.h"
#include "asset/AssetIndex.h"
#include "asset/AssetOps.h"
#include "asset/AssetMap.h"
#include "asset/MissingAssetTracker.h"
#include "asset/PathOnlyGuids.h"
#include "command/CommandHandle.h"
#include "command/type/MultiPropertyCmd.h"
#include "command/type/PropertyCmd.h"
#include "component/AnimationPlayerComponent.h"
#include "component/AnimatorComponent.h"
#include "component/TitleArtRendererComponent.h"
#include "component/VideoPlayerComponent.h"
#include "cook/SceneCooker.h"
#include "export/AssetStripping.h"
#include "mcp/McpValues.h"
#include "reflect/Reflect.h"
#include "serialization/CookedScene.h"
#include "util/EntityClipboard.h"

#include "yaml-cpp/yaml.h"

#include <filesystem>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace PathOnlyGuidsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::mcp;
using jasperengine::editor::test::FileOpsProjectTest;
namespace fs = std::filesystem;

namespace {

    const std::string SCENE = "Main Scene.scene";
    const std::string RUN_GUID = "5f0a6c1e2d3b4a59876e5d4c3b2a2001";
    const std::string FAST_GUID = "5f0a6c1e2d3b4a59876e5d4c3b2a2002";
    const std::string OTHER_GUID = "5f0a6c1e2d3b4a59876e5d4c3b2a2003";
    constexpr Entity GAME = 1001;
    constexpr Entity ENEMY = 1003;

    std::string clip(const std::string& guid) {
        return "{\"format\": \"jasperengine.anim\", \"version\": 1, \"guid\": \"" + guid + "\", \"tracks\": []}\n";
    }

    // "Game" has an Animator with two overrides (a clip for a clip, a model's clip for a model's clip) and a Title
    // Art Renderer; the scene's Enemy instance has the prefab's Animator. No file has a "<key>Guid": they are as
    // an editor without #1505 wrote them
    class PathOnlyGuids : public FileOpsProjectTest {
    protected:
        void prepare() override {
            dir.write("assets/anim/Run.anim", clip(RUN_GUID));
            dir.write("assets/anim/Fast.anim", clip(FAST_GUID));
            dir.write("assets/models/hero.gltf", "{\"asset\": {\"version\": \"2.0\"}}");
            dir.write("assets/textures/logo.png", "png");
            anim::ControllerDef controller;
            anim::LayerDef layer;
            layer.name = "Base";
            for (const char* path : {"anim/Run.anim", "models/hero.gltf#Walk"}) {
                anim::StateDef state;
                state.name = "S" + std::to_string(layer.machine.states.size());
                state.motion.clip.path = path;
                if (path[0] == 'a') state.motion.clip.guid = RUN_GUID;
                layer.machine.states.push_back(state);
            }
            layer.machine.defaultState = "S0";
            controller.layers = {layer};
            dir.write("assets/anim/hero.controller", anim::writeController(controller));
            add(SCENE, "      animator:\n        controller: anim/hero.controller\n        clipOverrides:\n"
                       "          - original: anim/Run.anim\n            replacement: anim/Fast.anim\n"
                       "          - original: models/hero.gltf#Walk\n            replacement: models/hero.gltf#Jog\n"
                       "      titleart:\n        overrides:\n"
                       "          - name: logo\n            type: image\n            text: textures/logo.png\n"
                       "          - name: line\n            type: text\n            text: textures/logo.png\n");
            add("prefabs/Enemy.prefab", "      animator:\n        clipOverrides:\n          - original: anim/Run.anim\n            replacement: anim/Fast.anim\n");
        }

        // to the file's first GameObject
        void add(const std::string& file, const std::string& components) {
            std::string document = dir.read(file);
            const std::string key = "    components:\n";
            const size_t at = document.find(key);
            ASSERT_NE(at, std::string::npos) << file;
            document.insert(at + key.size(), components);
            dir.write(file, document);
        }

        Scene* scene() { return project->getScene(1)->scene; }
        AnimatorComponent& animator(Entity entity = GAME) { return *scene()->findComponent<AnimatorComponent>(entity); }
        std::vector<std::string> paths(Entity entity = GAME) {
            std::vector<std::string> out;
            for (const AnimatorClipOverride& entry : animator(entity).clipOverrides) {
                out.push_back(entry.original);
                out.push_back(entry.replacement);
            }
            return out;
        }
        std::string titleText(size_t index) { return scene()->findComponent<TitleArtRendererComponent>(GAME)->overrides.at(index).text; }

        void save() {
            std::string error;
            ASSERT_TRUE(project->saveSceneNow(1, {}, &error)) << error;
        }
        void closeEditor() {
            jasperengine::editor::test::closeProject(*project);
            project.reset();
        }
        void openEditor() {
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
            while (!project->applyOpenAssetChanges(1000.0)) {}
            if (!project->getScene(1)->scene) {
                std::string error;
                ASSERT_EQ(project->openSceneNow(abs(SCENE), false, UnsavedChoice::Discard, &error), 1u) << error;
            }
        }
        void rename(const std::string& from, const std::string& to) { ASSERT_TRUE(AssetOps::move(*project, abs(from), abs(to)).ok) << from; }

        // the component of a GameObject as the scene file has it
        YAML::Node saved(const std::string& component, Entity entity = GAME) {
            const YAML::Node document = YAML::Load(text(SCENE));
            for (const YAML::Node& node : document["entities"]) {
                if (node["entity"].as<Entity>() == entity) return node["components"][component];
            }
            return YAML::Node();
        }
        static size_t logged(uint64_t after, const std::string& part) {
            size_t lines = 0;
            for (const auto& entry : Out::getLogsSince(after)) lines += entry.message.find(part) != std::string::npos;
            return lines;
        }
        // the clips the controller file names
        std::set<std::string> controllerClips() {
            anim::ControllerParseResult parsed = anim::parseController(text("assets/anim/hero.controller"));
            std::set<std::string> out;
            anim::visitControllerRefs(parsed.data, [&](anim::AnimatorAssetRef& ref, const std::string&) { if (!ref.path.empty()) out.insert(ref.path); });
            return out;
        }
    };

}

TEST_F(PathOnlyGuids, ASceneWithoutTheKeysLoadsAsItIsAndItsSaveWritesThem) {
    EXPECT_EQ(paths(), (std::vector<std::string>{"anim/Run.anim", "anim/Fast.anim", "models/hero.gltf#Walk", "models/hero.gltf#Jog"}));
    save();
    const std::string model = project->getAssetDatabase().getGuid("assets/models/hero.gltf");
    ASSERT_FALSE(model.empty());
    const YAML::Node overrides = saved("animator")["clipOverrides"];
    EXPECT_EQ(overrides[0]["originalGuid"].as<std::string>(""), RUN_GUID);
    EXPECT_EQ(overrides[0]["replacementGuid"].as<std::string>(""), FAST_GUID);
    EXPECT_EQ(overrides[1]["originalGuid"].as<std::string>(""), model);
    EXPECT_EQ(overrides[1]["replacement"].as<std::string>(""), "models/hero.gltf#Jog");
    const YAML::Node title = saved("titleart")["overrides"];
    EXPECT_EQ(title[0]["textGuid"].as<std::string>(""), project->getAssetDatabase().getGuid("assets/textures/logo.png"));
    EXPECT_FALSE(title[1]["textGuid"]) << "a text override's text is no path";
}

// An address, an absolute path, a file outside the project and a built-in name are no assets
TEST_F(PathOnlyGuids, WhatNamesNoAssetGetsNoGuid) {
    animator().clipOverrides = {{"https://example.com/a.anim", (dir.path() / "assets/anim/Run.anim").generic_string()}, {"../../outside.anim", "NoSuchClip"}};
    VideoPlayerComponent player;
    player.url = "https://example.com/stream.webm";
    scene()->addComponent<VideoPlayerComponent>(GAME, player);
    save();
    for (const YAML::Node& entry : saved("animator")["clipOverrides"]) {
        EXPECT_FALSE(entry["originalGuid"]) << entry["original"].as<std::string>();
        EXPECT_FALSE(entry["replacementGuid"]) << entry["replacement"].as<std::string>();
    }
    EXPECT_FALSE(saved("videoplayer")["urlGuid"]);
}

// Renamed outside the editor while the project is closed. The controller and the override's `original` are
// compared as text (AnimatorInstance), so both name the clip by its new path
TEST_F(PathOnlyGuids, AFileRenamedWhileTheProjectIsClosedIsFollowed) {
    save();
    closeEditor();
    fs::rename(abs("assets/anim/Run.anim"), abs("assets/anim/Sprint.anim"));
    fs::rename(abs("assets/anim/Fast.anim"), abs("assets/Quick.anim"));
    for (const char* suffix : {"", ".meta"}) {
        fs::rename(abs(std::string("assets/models/hero.gltf") + suffix), abs(std::string("assets/models/villain.gltf") + suffix));
        fs::rename(abs(std::string("assets/textures/logo.png") + suffix), abs(std::string("assets/textures/brand.png") + suffix));
    }
    openEditor();
    EXPECT_EQ(paths(), (std::vector<std::string>{"anim/Sprint.anim", "Quick.anim", "models/villain.gltf#Walk", "models/villain.gltf#Jog"}));
    EXPECT_EQ(controllerClips(), (std::set<std::string>{"anim/Sprint.anim", "models/villain.gltf#Walk"}));
    EXPECT_EQ(titleText(0), "textures/brand.png");
    EXPECT_EQ(titleText(1), "textures/logo.png") << "a text override's text is no path";
}

// A fresh clone, a build server: no cache of a last session tells that the clip was renamed, its GUID does
TEST_F(PathOnlyGuids, AFileRenamedBeforeAFirstOpenIsFollowedByItsControllerToo) {
    save();
    closeEditor();
    fs::rename(abs("assets/anim/Run.anim"), abs("assets/anim/Sprint.anim"));
    fs::remove_all(abs(".jasperengine"));
    if (!Out::memorySinkId()) Out::startLogging();
    const uint64_t before = Out::lastLogId();
    openEditor();
    EXPECT_EQ(logged(before, "updated in: assets/anim/hero.controller"), 1u) << "the file it wrote is named";
    EXPECT_EQ(paths()[0], "anim/Sprint.anim");
    EXPECT_EQ(controllerClips(), (std::set<std::string>{"anim/Sprint.anim", "models/hero.gltf#Walk"}));
}

TEST_F(PathOnlyGuids, AFileRenamedWithTheSceneOpenIsFollowedAndUndone) {
    rename("assets/anim/Run.anim", "assets/anim/Sprint.anim");
    rename("assets/models/hero.gltf", "assets/models/villain.gltf");
    rename("assets/textures/logo.png", "assets/textures/brand.png");
    EXPECT_EQ(paths(), (std::vector<std::string>{"anim/Sprint.anim", "anim/Fast.anim", "models/villain.gltf#Walk", "models/villain.gltf#Jog"}));
    EXPECT_EQ(controllerClips(), (std::set<std::string>{"anim/Sprint.anim", "models/villain.gltf#Walk"}));
    EXPECT_EQ(titleText(0), "textures/brand.png");
    EXPECT_TRUE(project->getScene(1)->isModified);
    rename("assets/anim/Sprint.anim", "assets/anim/Run.anim");
    EXPECT_EQ(paths()[0], "anim/Run.anim");
}

// As every reference: the GUID wins over a path that names another file now
TEST_F(PathOnlyGuids, AnotherFileAtTheOldPathDoesNotTakeTheReference) {
    save();
    // with the scene open
    rename("assets/anim/Fast.anim", "assets/anim/Quick.anim");
    dir.write("assets/anim/Fast.anim", clip(OTHER_GUID));
    project->refreshAssetDatabase(true);
    EXPECT_EQ(paths()[1], "anim/Quick.anim");
    // closed: the file still names Fast.anim
    project->getScene(1)->isModified = false;
    closeEditor();
    openEditor();
    EXPECT_EQ(saved("animator")["clipOverrides"][0]["replacement"].as<std::string>(), "anim/Fast.anim");
    EXPECT_EQ(paths()[1], "anim/Quick.anim");
    // and the new file is what the user picks when they pick it
    animator().clipOverrides[0].replacement = "anim/Fast.anim";
    save();
    EXPECT_EQ(saved("animator")["clipOverrides"][0]["replacementGuid"].as<std::string>(), OTHER_GUID);
    closeEditor();
    openEditor();
    EXPECT_EQ(paths()[1], "anim/Fast.anim");
}

// The same path and another file in one walk, with the scene open
TEST_F(PathOnlyGuids, AFileReplacedOutsideTheEditorIsFollowedInTheOpenScene) {
    fs::rename(abs("assets/anim/Fast.anim"), abs("assets/anim/Quick.anim"));
    dir.write("assets/anim/Fast.anim", clip(OTHER_GUID));
    project->refreshAssetDatabase(true);
    EXPECT_EQ(paths()[1], "anim/Quick.anim");
}

// Whatever sets the field, the file's GUID is of the path it has: nothing in memory can be stale
TEST_F(PathOnlyGuids, UndoOfAPathChangeKeepsPathAndGuidTogether) {
    save();
    CommandHandle::get(1)->addCommandNoMerge(new PropertyCmd<std::string>(project.get(), 1, GAME, ComponentType::AnimatorComponent, "clipOverrides[0].replacement", "anim/Run.anim"));
    ASSERT_EQ(paths()[1], "anim/Run.anim");
    save();
    EXPECT_EQ(saved("animator")["clipOverrides"][0]["replacementGuid"].as<std::string>(), RUN_GUID);
    // the old file is renamed before the undo gives its old path back
    rename("assets/anim/Fast.anim", "assets/anim/Quick.anim");
    CommandHandle::get(1)->undo();
    save();
    EXPECT_EQ(saved("animator")["clipOverrides"][0]["replacementGuid"].as<std::string>(), FAST_GUID);
    closeEditor();
    openEditor();
    EXPECT_EQ(paths()[1], "anim/Quick.anim");
}

TEST_F(PathOnlyGuids, ASaveWhileTheFileIsGoneKeepsItsGuid) {
    save();
    closeEditor();
    const std::string bytes = text("assets/anim/Fast.anim");
    fs::remove(abs("assets/anim/Fast.anim"));
    openEditor();
    EXPECT_EQ(paths()[1], "anim/Fast.anim");
    save();
    EXPECT_EQ(saved("animator")["clipOverrides"][0]["replacementGuid"].as<std::string>(""), FAST_GUID);
    // it comes back under another name: the open scene follows it too
    dir.write("assets/anim/Back.anim", bytes);
    project->refreshAssetDatabase(true);
    EXPECT_EQ(paths()[1], "anim/Back.anim");
}

// The spelling with the assets folder: the controller has the same text, so neither side is written anew
TEST_F(PathOnlyGuids, APathThatNamesItsFileKeepsItsSpelling) {
    animator().clipOverrides[0].original = "assets/anim/Run.anim";
    save();
    EXPECT_EQ(saved("animator")["clipOverrides"][0]["originalGuid"].as<std::string>(""), RUN_GUID);
    closeEditor();
    openEditor();
    EXPECT_EQ(paths()[0], "assets/anim/Run.anim");
    project->getScene(1)->isModified = false;
    project->refreshAssetHints();
    EXPECT_EQ(paths()[0], "assets/anim/Run.anim");
    EXPECT_FALSE(project->getScene(1)->isModified);
}

TEST_F(PathOnlyGuids, APrefabInstancesOverrideFollowsItsFile) {
    CommandHandle::get(1)->addCommandNoMerge(new PropertyCmd<std::string>(project.get(), 1, ENEMY, ComponentType::AnimatorComponent, "clipOverrides[0].replacement", "models/hero.gltf#Jog"));
    save();
    closeEditor();
    for (const char* suffix : {"", ".meta"}) fs::rename(abs(std::string("assets/models/hero.gltf") + suffix), abs(std::string("assets/models/villain.gltf") + suffix));
    openEditor();
    EXPECT_EQ(paths(ENEMY), (std::vector<std::string>{"anim/Run.anim", "models/villain.gltf#Jog"}));
}

// An Animation Player's entry has a GUID for its .anim and none for a model's clip: the model's is beside the path
TEST_F(PathOnlyGuids, AModelsClipOfAnAnimationPlayerFollowsItsModel) {
    AnimationPlayerComponent player;
    player.clips.resize(2);
    player.clips[0].clip = "models/hero.gltf#Walk";
    player.clips[1].clip = "anim/Run.anim";
    player.clips[1].guid = RUN_GUID;
    scene()->addComponent<AnimationPlayerComponent>(GAME, player);
    save();
    const YAML::Node clips = saved("animationplayer")["clips"];
    EXPECT_EQ(clips[0]["clipGuid"].as<std::string>(""), project->getAssetDatabase().getGuid("assets/models/hero.gltf"));
    EXPECT_FALSE(clips[1]["clipGuid"]) << "an .anim's GUID is the entry's";
    closeEditor();
    for (const char* suffix : {"", ".meta"}) fs::rename(abs(std::string("assets/models/hero.gltf") + suffix), abs(std::string("assets/models/villain.gltf") + suffix));
    dir.write("assets/models/hero.gltf", "{\"asset\": {\"version\": \"2.0\"}}");
    openEditor();
    const AnimationPlayerComponent& loaded = *scene()->findComponent<AnimationPlayerComponent>(GAME);
    ASSERT_EQ(loaded.clips.size(), 2u);
    EXPECT_EQ(loaded.clips[0].clip, "models/villain.gltf#Walk");
    EXPECT_EQ(loaded.clips[0].guid, "");
    EXPECT_EQ(loaded.clips[1].clip, "anim/Run.anim");
}

// One project's GUIDs are not the next one's, also when it goes without a switch to another
TEST_F(PathOnlyGuids, AProjectThatGoesTakesItsGuids) {
    save();
    EXPECT_EQ(editor::PathOnlyGuids::known("anim/Fast.anim").str(), FAST_GUID);
    project.reset();
    EXPECT_TRUE(editor::PathOnlyGuids::known("anim/Fast.anim").isNull());
}

// An export with a Build Profile makes one and lets it go
TEST_F(PathOnlyGuids, ASettingsSnapshotThatGoesLeavesTheOpenProjectsFiles) {
    save();
    Project::makeSettingsSnapshot(*project).reset();
    EXPECT_NE(AssetMap::getResolver(), nullptr) << "the open project answers for its files";
    EXPECT_EQ(editor::PathOnlyGuids::known("anim/Fast.anim").str(), FAST_GUID);
    EXPECT_EQ(editor::PathOnlyGuids::forValue("anim/hero.controller", AssetType::AnimatorController).str(),
              project->getAssetDatabase().getGuid("assets/anim/hero.controller")) << "a path no file or component had yet";
}

// A build of a scene nobody opened since the rename: what ships, what is missing and what the game plays all
// follow the GUID in the file
TEST_F(PathOnlyGuids, ABuildFollowsAFileRenamedWhileItsSceneIsClosed) {
    save();
    std::string error;
    project->createNewScene("Other", SceneType::SCENE_3D);
    ASSERT_TRUE(project->closeSceneNow(1, UnsavedChoice::Discard, &error)) << error;
    ASSERT_EQ(project->getScene(1)->scene, nullptr);
    project->getAssetIndex().waitUntilReady();
    rename("assets/anim/Fast.anim", "assets/anim/Quick.anim");
    dir.write("assets/anim/Fast.anim", clip(OTHER_GUID));
    project->refreshAssetDatabase(true);
    ASSERT_NE(text(SCENE).find("anim/Fast.anim"), std::string::npos) << "the scene file still has the old path";

    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    project->setAssetStripping(settings);
    const AssetStrippingPlan plan = AssetStrippingPlan::make(*project);
    EXPECT_EQ(plan.leftOutReason("assets/anim/Quick.anim"), "");
    MissingAssetTracker& tracker = project->getMissingAssets();
    tracker.update(project->getAssetDatabase(), project->getAssetIndex(), true);
    for (const MissingAssetTracker::Group& group : tracker.getGroups()) EXPECT_EQ(group.lastPath.find("assets/anim/"), std::string::npos) << group.lastPath;

    ASSERT_EQ(project->openSceneNow(abs(SCENE), false, UnsavedChoice::Discard, &error), 1u) << error;
    std::vector<editor::cook::CookedFileBytes> files;
    std::vector<editor::cook::CookedPrefabInfo> prefabs;
    const std::set<uint32_t> scenes = {1};
    ASSERT_TRUE(editor::cook::SceneCooker::cookProject(project.get(), files, prefabs, error, &scenes)) << error;
    bool cooked = false;
    for (const editor::cook::CookedFileBytes& file : files) {
        if (file.relativePath != "scenes/1.jscn") continue;
        cooked = true;
        const std::string bytes(file.bytes.begin(), file.bytes.end());
        EXPECT_EQ(bytes.find("originalGuid"), std::string::npos);
        Scene game;
        ASSERT_TRUE(CookedSceneLoader::loadScene(&game, std::span<const uint8_t>(file.bytes.data(), file.bytes.size()), &error)) << error;
        const AnimatorComponent* played = game.findComponent<AnimatorComponent>(GAME);
        ASSERT_NE(played, nullptr);
        ASSERT_EQ(played->clipOverrides.size(), 2u);
        EXPECT_EQ(played->clipOverrides[0].replacement, "anim/Quick.anim");
    }
    EXPECT_TRUE(cooked);
}

namespace {

    // A path inside a list: the list, the path's field below an element, a value of it and another file of its kind
    struct PathList {
        ComponentType type;
        std::string list;
        std::string field;
        std::string value;
        std::string path;
    };
    const std::vector<PathList> PATH_LISTS = {
        {ComponentType::AnimatorComponent, "clipOverrides", "original", "/0/original", "anim/Other.anim"},
        {ComponentType::AnimatorComponent, "clipOverrides", "replacement", "/0/replacement", "anim/Other.anim"},
        {ComponentType::TitleArtRendererComponent, "overrides", "text", "/0/text", "textures/other.png"},
        {ComponentType::AnimationPlayerComponent, "clips", "clip", "/0/clip", "anim/Other.anim"},
    };

    void addPathLists(const reflect::StructDesc& desc, const std::string& at, bool inList, std::set<std::string>& out) {
        for (const reflect::FieldDesc& field : desc.fields) {
            const bool list = field.kind == reflect::Kind::Array;
            const bool path = field.assetForm == reflect::AssetForm::PathOnly || field.assetForm == reflect::AssetForm::TypedPath ||
                              field.assetForm == reflect::AssetForm::ClipEntry;
            if (path && (inList || list)) out.insert(at + "." + field.yamlKey);
            if (field.structDesc) addPathLists(*field.structDesc, at + "." + field.yamlKey, inList || list, out);
        }
    }

}

// get_entity detail="yaml" shows the GUIDs, so a list an agent reads and sets again has them
TEST_F(PathOnlyGuids, AListReadBackIsTakenByMcpAndItsNewPathWins) {
    std::set<std::string> covered, lists;
    for (const PathList& entry : PATH_LISTS) covered.insert(std::string(reflect::find(entry.type)->key) + "." + entry.list + "." + entry.field);
    for (const reflect::ComponentDesc* desc : reflect::all()) addPathLists(desc->body, desc->key, false, lists);
    EXPECT_EQ(lists, covered) << "a new list of paths needs its row in PATH_LISTS";

    dir.write("assets/anim/Other.anim", clip(OTHER_GUID));
    dir.write("assets/textures/other.png", "other");
    project->refreshAssetDatabase(true);
    AnimationPlayerComponent player;
    player.clips.resize(1);
    player.clips[0].clip = "models/hero.gltf#Walk";
    scene()->addComponent<AnimationPlayerComponent>(GAME, player);

    const auto read = [&](ComponentType type) { return McpValues::yamlToJson(EntityClipboard::encodeComponent(scene(), GAME, type)); };
    const auto set = [&](ComponentType type, const std::string& property, const Json& value) {
        std::vector<McpValues::Change> changes;
        std::string error;
        MultiPropertyCmd multi;
        const Json values = {{reflect::find(type)->key, {{property, value}}}};
        EXPECT_TRUE(McpValues::parseChanges(values, changes, error) &&
                    McpValues::appendChangeCommands(project.get(), project->getScene(1), {GAME}, changes, multi, error) && multi.execute())
            << values.dump() << ": " << error;
    };
    for (const PathList& entry : PATH_LISTS) {
        SCOPED_TRACE(entry.list + entry.value);
        const Json before = read(entry.type);
        ASSERT_TRUE(before.contains(entry.list)) << before.dump();
        Json list = before[entry.list];
        const Json::json_pointer value(entry.value);
        ASSERT_TRUE(list.contains(value)) << list.dump();
        ASSERT_NE(list.dump().find(entry.field.substr(entry.field.rfind('.') + 1) + "Guid"), std::string::npos) << list.dump();
        set(entry.type, entry.list, list);
        EXPECT_EQ(read(entry.type), before);
        list[value] = entry.path;
        set(entry.type, entry.list, list);
        EXPECT_EQ(read(entry.type)[entry.list].at(value), entry.path);
        set(entry.type, entry.list, before[entry.list]);
        EXPECT_EQ(read(entry.type), before);
    }
    // another list of the component: the clips go through the same edit
    const Json clips = read(ComponentType::AnimationPlayerComponent)["clips"];
    set(ComponentType::AnimationPlayerComponent, "layers", Json::array({Json{{"name", "Base Layer"}}, Json{{"name", "Upper"}}}));
    EXPECT_EQ(read(ComponentType::AnimationPlayerComponent)["layers"].size(), 2u);
    EXPECT_EQ(read(ComponentType::AnimationPlayerComponent)["clips"], clips);
}

}  // namespace PathOnlyGuidsTest_cpp
