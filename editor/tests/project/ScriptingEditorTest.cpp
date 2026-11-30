// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The scripting catch-up's editor side, on a headless project whose Lua directory is "lua":
// - script properties: a saved script without a `properties` table has none (Doriax 3d7a91e4e),
//   code being edited keeps them until saved, errors keep the last ones; the code editor's live
//   refresh finds Lua entries under that Lua directory; a scene opened after its scripts changed
//   shows their current fields; one refresh pass runs each file once; a value that follows its
//   property's changed default says so in the Console, and none follows under Changed Property
//   Defaults: Keep (#580);
// - ScriptAttach, the one attach path of the Inspector, the Hierarchy and MCP attach_script;
// - ModelLoadCmd carrying the mesh settings of a model's parts across a rebuild.

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"
#include "support/TwoPartGltf.h"

#include "AppSettings.h"
#include "EditorHost.h"
#include "Engine.h"
#include "Project.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/ModelLoadCmd.h"
#include "component/MeshComponent.h"
#include "component/ModelComponent.h"
#include "component/ScriptComponent.h"
#include "component/Transform.h"
#include "util/ScriptAttach.h"
#include "util/ScriptPropertyCache.h"
#include "window/CodeEditor.h"
#include "log/Logger.h"

#include "LogCapture.h"

#include "support/PosixCompat.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace ScriptingEditorTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    struct ScriptingHeadless {
        bool ready = false;
        fs::path dir;
        std::unique_ptr<Project> project;
    };

    ScriptingHeadless& scriptingHeadless() {
        static ScriptingHeadless h = []() {
            ScriptingHeadless out;
            const fs::path root = fs::temp_directory_path() / ("jasper-scripting-editor-test-" + std::to_string(::getpid()));
            fs::remove_all(root);
            fs::create_directories(root / "config");
            setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
            out.dir = root / "project";
            fs::create_directories(out.dir / ".jasperengine");
            fs::create_directories(out.dir / "assets");
            fs::create_directories(out.dir / "lua");
            fs::create_directories(out.dir / "scripts");
            std::ofstream(out.dir / "project.yaml") << "name: scripting\nassetsDir: assets\nluaDir: lua\nscriptDirs:\n  - scripts\n";
            AppSettings::initialize();
            out.project.reset(new Project());
            editor::test::useProjectPaths(out.project.get());
            Engine::pauseGameEvents(true);
            Engine::setAsyncLoading(false);
            out.ready = out.project->loadProject(out.dir, false);
            return out;
        }();
        if (h.project) editor::test::useProjectPaths(h.project.get());
        return h;
    }

    bool scriptingHeadlessStarted = false;
    Project* scriptingProject() {
        scriptingHeadlessStarted = true;
        return scriptingHeadless().project.get();
    }

    struct ScriptingCleanup : public ::testing::Environment {
        void TearDown() override {
            if (!scriptingHeadlessStarted) return;
            std::error_code ec;
            fs::remove_all(scriptingHeadless().dir.parent_path(), ec);
        }
    };
    [[maybe_unused]] ::testing::Environment* const scriptingCleanup = ::testing::AddGlobalTestEnvironment(new ScriptingCleanup);

    void scriptingWriteFile(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
    }

    const char* kSpeedScript = "return { properties = { { name = 'speed', type = 'float', default = 1 } } }\n";
    const char* kSpeedJumpScript =
        "return { properties = { { name = 'speed', type = 'float', default = 1 }, { name = 'jump', type = 'float', default = 2 } } }\n";

    std::vector<std::string> scriptingNames(const std::vector<ScriptProperty>& properties) {
        std::vector<std::string> out;
        for (const ScriptProperty& property : properties) out.push_back(property.name);
        return out;
    }

    ScriptEntry luaEntry(const std::string& file) {
        ScriptEntry entry;
        entry.type = ScriptType::LUA;
        entry.enabled = true;
        entry.path = file;
        entry.className = fs::path(file).stem().string();
        return entry;
    }

    // a new scene with one GameObject (Transform) per name
    SceneProject* scriptingNewScene(const std::string& name, std::vector<Entity>& entities, size_t count) {
        Project* p = scriptingProject();
        if (SceneProject* current = p->getSelectedScene()) current->isModified = false;
        p->createNewScene(name, SceneType::SCENE_3D);
        SceneProject* sceneProject = p->getScene(p->getSelectedSceneId());
        for (size_t i = 0; i < count; i++) {
            const Entity entity = sceneProject->scene->createUserEntity();
            sceneProject->scene->setEntityName(entity, name + std::to_string(i));
            sceneProject->scene->addComponent<Transform>(entity, Transform());
            sceneProject->entities.push_back(entity);
            entities.push_back(entity);
        }
        return sceneProject;
    }

    class ScriptingEditor : public ::testing::Test {
    protected:
        EditorHost host;
        void SetUp() override {
            ASSERT_TRUE(scriptingHeadless().ready);
            setEditorHost(&host);
        }
        void TearDown() override {
            setEditorHost(nullptr);
        }
        fs::path lua(const std::string& name) { return scriptingProject()->getProjectPath() / "lua" / name; }
    };

}

TEST_F(ScriptingEditor, SavedFileWithoutTableClears) {
    scriptingWriteFile(lua("clears.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Clears", entities, 1);
    std::vector<ScriptEntry> scripts = {luaEntry("clears.lua")};
    scriptingProject()->updateScriptProperties(scene, entities[0], scripts);
    ASSERT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"});

    scriptingWriteFile(lua("clears.lua"), "return { update = function() end }\n");
    EXPECT_TRUE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts));
    EXPECT_TRUE(scripts[0].properties.empty());
}

TEST_F(ScriptingEditor, MissingCppHeaderKeepsFields) {
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("MissingHeader", entities, 1);
    ScriptEntry entry;
    entry.type = ScriptType::CPP;
    entry.enabled = true;
    entry.headerPath = "scripts/Gone.h";
    entry.path = "scripts/Gone.cpp";
    entry.className = "Gone";
    ScriptProperty speed;
    speed.name = "speed";
    speed.type = ScriptPropertyType::Float;
    entry.properties.push_back(speed);
    std::vector<ScriptEntry> scripts = {entry};

    // a header that is not there says nothing about the fields: a refresh keeps them, cached or not
    EXPECT_FALSE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts));
    EXPECT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"});
    ScriptPropertyCache cache;
    EXPECT_FALSE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts, "", "", &cache));
    EXPECT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"});
}

TEST_F(ScriptingEditor, NonTablePropertiesKeepFieldsCachedOrNot) {
    scriptingWriteFile(lua("odd.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Odd", entities, 1);
    std::vector<ScriptEntry> scripts = {luaEntry("odd.lua")};
    scriptingProject()->updateScriptProperties(scene, entities[0], scripts);
    scriptingWriteFile(lua("odd.lua"), "return { properties = 5 }\n");
    EXPECT_FALSE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts));
    EXPECT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"});
    ScriptPropertyCache cache;
    EXPECT_FALSE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts, "", "", &cache));
    EXPECT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"});
}

TEST_F(ScriptingEditor, LiveBufferWithoutTableKeeps) {
    scriptingWriteFile(lua("live.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Live", entities, 1);
    std::vector<ScriptEntry> scripts = {luaEntry("live.lua")};
    scriptingProject()->updateScriptProperties(scene, entities[0], scripts);

    // the table cut from the buffer (to paste it back): kept until the file is saved
    EXPECT_FALSE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts, "return {}\n", lua("live.lua").string()));
    EXPECT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"});
    // an empty table is a script without properties, edited or saved
    EXPECT_TRUE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts, "return { properties = {} }\n", lua("live.lua").string()));
    EXPECT_TRUE(scripts[0].properties.empty());
}

TEST_F(ScriptingEditor, ErrorsKeepLastProperties) {
    scriptingWriteFile(lua("errors.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Errors", entities, 1);
    std::vector<ScriptEntry> scripts = {luaEntry("errors.lua")};
    scriptingProject()->updateScriptProperties(scene, entities[0], scripts);
    for (const char* broken : {"return {\n", "error('at load')\n", "return 5\n"}) {
        scriptingWriteFile(lua("errors.lua"), broken);
        EXPECT_FALSE(scriptingProject()->updateScriptProperties(scene, entities[0], scripts)) << broken;
        EXPECT_EQ(scriptingNames(scripts[0].properties), std::vector<std::string>{"speed"}) << broken;
    }
}

TEST_F(ScriptingEditor, CustomLuaRootMatchesLiveEdit) {
    scriptingWriteFile(lua("enemy.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Enemy", entities, 1);
    ScriptComponent component;
    component.scripts = {luaEntry("enemy.lua")};
    scene->scene->addComponent<ScriptComponent>(entities[0], component);
    scriptingProject()->updateScriptProperties(scene, entities[0], scene->scene->getComponent<ScriptComponent>(entities[0]).scripts);

    const ScriptEntry& entry = scene->scene->getComponent<ScriptComponent>(entities[0]).scripts[0];
    EXPECT_TRUE(scriptingProject()->scriptEntryUsesFile(entry, lua("enemy.lua")));
    EXPECT_EQ(scriptingProject()->scriptPropertyFile(entry), lua("enemy.lua").lexically_normal());

    // the code editor's live refresh: its path is project-relative, the entry's Lua-root-relative
    CodeEditor codeEditor(scriptingProject());
    codeEditor.updateScriptPropertiesForPath("lua/enemy.lua", kSpeedJumpScript);
    EXPECT_EQ(scriptingNames(scene->scene->getComponent<ScriptComponent>(entities[0]).scripts[0].properties),
              (std::vector<std::string>{"speed", "jump"}));
}

TEST_F(ScriptingEditor, SceneOpenRefreshes) {
    scriptingWriteFile(lua("opened.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Opened", entities, 1);
    ScriptComponent component;
    component.scripts = {luaEntry("opened.lua")};
    scene->scene->addComponent<ScriptComponent>(entities[0], component);
    scriptingProject()->updateScriptProperties(scene, entities[0], scene->scene->getComponent<ScriptComponent>(entities[0]).scripts);
    const fs::path path = scriptingProject()->getProjectPath() / "Opened.scene";
    const uint32_t openedId = scene->id;
    ASSERT_TRUE(scriptingProject()->saveSceneToPath(openedId, path));
    std::vector<Entity> none;
    scriptingNewScene("AfterOpened", none, 0);  // the last open scene can't close
    std::string error;
    ASSERT_TRUE(scriptingProject()->closeSceneNow(openedId, UnsavedChoice::Discard, &error)) << error;

    // changed while the scene was closed
    scriptingWriteFile(lua("opened.lua"), kSpeedJumpScript);
    const uint32_t id = scriptingProject()->openSceneNow(path, false, UnsavedChoice::Discard, &error);
    ASSERT_NE(id, NULL_PROJECT_SCENE) << error;
    SceneProject* opened = scriptingProject()->getScene(id);
    bool found = false;
    for (Entity entity : opened->entities) {
        if (const ScriptComponent* scripts = opened->scene->findComponent<ScriptComponent>(entity)) {
            ASSERT_EQ(scripts->scripts.size(), 1u);
            EXPECT_EQ(scriptingNames(scripts->scripts[0].properties), (std::vector<std::string>{"speed", "jump"}));
            found = true;
        }
    }
    EXPECT_TRUE(found);
    EXPECT_FALSE(opened->isModified);
}

TEST_F(ScriptingEditor, CacheRunsEachFileOnce) {
    scriptingWriteFile(lua("shared.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Shared", entities, 50);
    for (Entity entity : entities) {
        ScriptComponent component;
        component.scripts = {luaEntry("shared.lua")};
        scene->scene->addComponent<ScriptComponent>(entity, component);
    }
    const int before = ScriptPropertyCache::runsForTest();
    scriptingProject()->updateAllScriptsProperties(scene->id);
    EXPECT_EQ(ScriptPropertyCache::runsForTest() - before, 1);
    for (Entity entity : entities) {
        EXPECT_EQ(scriptingNames(scene->scene->getComponent<ScriptComponent>(entity).scripts[0].properties), std::vector<std::string>{"speed"});
    }
}

TEST_F(ScriptingEditor, FollowedDefaultsAreLogged) {
    const auto tuned = [](const char* accel) {
        return std::string("return { properties = { { name = 'accel', type = 'float', default = ") + accel + " } } }\n";
    };
    scriptingWriteFile(lua("tuned.lua"), tuned("5"));
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Tuned", entities, 3);
    for (Entity entity : entities) {
        ScriptComponent component;
        component.scripts = {luaEntry("tuned.lua")};
        scene->scene->addComponent<ScriptComponent>(entity, component);
    }
    // this project's project.yaml has no changedPropertyDefaults: an older project, which follows
    ASSERT_TRUE(scriptingProject()->followsPropertyDefaults());
    scriptingProject()->updateAllScriptsProperties(scene->id);
    auto accel = [&](size_t i) -> ScriptProperty& { return scene->scene->getComponent<ScriptComponent>(entities[i]).scripts[0].properties[0]; };
    accel(2).value = 7.0f;

    // one pass (a scene opened, Play): one line for the values that held the old default
    scriptingWriteFile(lua("tuned.lua"), tuned("8"));
    jasperengine::test::LogCapture log;
    scriptingProject()->updateAllScriptsProperties(scene->id);
    Logger::flush();
    EXPECT_EQ(std::get<float>(accel(0).value), 8.0f);
    EXPECT_EQ(std::get<float>(accel(1).value), 8.0f);
    EXPECT_EQ(std::get<float>(accel(2).value), 7.0f) << "a value of its own stays";
    const std::string pass = "Scene \"Tuned\": property 'accel' of tuned.lua changed its default from 5.0 to 8.0; 2 GameObjects";
    EXPECT_TRUE(log.contains(pass)) << "no line: " << pass;

    // a refresh outside a pass (the Inspector, the code editor) logs at once
    scriptingWriteFile(lua("tuned.lua"), tuned("9"));
    jasperengine::test::LogCapture single;
    scriptingProject()->updateScriptProperties(scene, entities[0], scene->scene->getComponent<ScriptComponent>(entities[0]).scripts);
    Logger::flush();
    EXPECT_TRUE(single.contains("from 8.0 to 9.0; 1 GameObject holding the old default now holds the new one"));
}

TEST_F(ScriptingEditor, KeptStoredValuesIgnoreChangedDefaults) {
    struct Restore {
        ~Restore() { scriptingProject()->setChangedPropertyDefaults(ChangedPropertyDefaults::Follow); }
    } restore;
    scriptingProject()->setChangedPropertyDefaults(ChangedPropertyDefaults::Keep);
    const auto kept = [](const char* accel) {
        return std::string("return { properties = { { name = 'accel', type = 'float', default = ") + accel + " } } }\n";
    };
    scriptingWriteFile(lua("kept.lua"), kept("5"));
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Kept", entities, 2);
    for (Entity entity : entities) {
        ScriptComponent component;
        component.scripts = {luaEntry("kept.lua")};
        scene->scene->addComponent<ScriptComponent>(entity, component);
    }
    scriptingProject()->updateAllScriptsProperties(scene->id);
    auto accel = [&](size_t i) -> ScriptProperty& { return scene->scene->getComponent<ScriptComponent>(entities[i]).scripts[0].properties[0]; };
    ASSERT_EQ(std::get<float>(accel(0).value), 5.0f);

    // Unity: a stored value never follows a default changed in code; nothing to log
    scriptingWriteFile(lua("kept.lua"), kept("8"));
    jasperengine::test::LogCapture log;
    scriptingProject()->updateAllScriptsProperties(scene->id);
    scriptingProject()->updateScriptProperties(scene, entities[1], scene->scene->getComponent<ScriptComponent>(entities[1]).scripts);
    Logger::flush();
    for (size_t i = 0; i < entities.size(); i++) {
        EXPECT_EQ(std::get<float>(accel(i).value), 5.0f) << "the stored value stays";
        EXPECT_EQ(std::get<float>(accel(i).defaultValue), 8.0f) << "the declared default is known";
    }
    EXPECT_FALSE(log.contains("changed its default"));
}

TEST_F(ScriptingEditor, ScriptAttachMakesEntries) {
    scriptingWriteFile(lua("ai/patrol.lua"), kSpeedScript);
    scriptingWriteFile(scriptingProject()->getProjectPath() / "outside.lua", kSpeedScript);
    scriptingWriteFile(scriptingProject()->getProjectPath() / "scripts" / "Mover.h",
              "#pragma once\n#include \"ScriptBase.h\"\nclass Mover : public jasperengine::ScriptBase {\npublic:\n    void update();\n};\n");
    scriptingWriteFile(scriptingProject()->getProjectPath() / "scripts" / "Mover.cpp", "#include \"Mover.h\"\nvoid Mover::update() {}\n");
    scriptingWriteFile(scriptingProject()->getProjectPath() / "scripts" / "Spinner.h",
              "#pragma once\n#include \"Mesh.h\"\nclass Spinner : public jasperengine::Mesh {\npublic:\n    void update();\n};\n");
    scriptingWriteFile(scriptingProject()->getProjectPath() / "scripts" / "Spinner.cpp", "#include \"Spinner.h\"\nvoid Spinner::update() {}\n");

    ScriptEntry entry;
    std::vector<std::string> warnings;
    std::string error;
    ASSERT_TRUE(ScriptAttach::makeEntry(scriptingProject(), lua("ai/patrol.lua"), "", entry, warnings, error)) << error;
    EXPECT_EQ(entry.type, ScriptType::LUA);
    EXPECT_EQ(entry.path.str(), "ai/patrol.lua");
    EXPECT_EQ(entry.className, "patrol");

    EXPECT_FALSE(ScriptAttach::makeEntry(scriptingProject(), scriptingProject()->getProjectPath() / "outside.lua", "", entry, warnings, error));
    EXPECT_NE(error.find("Lua directory"), std::string::npos) << error;

    ASSERT_TRUE(ScriptAttach::makeEntry(scriptingProject(), scriptingProject()->getProjectPath() / "scripts" / "Mover.cpp", "", entry, warnings, error)) << error;
    EXPECT_EQ(entry.type, ScriptType::CPP);
    EXPECT_EQ(entry.className, "Mover");
    EXPECT_EQ(entry.headerPath.str(), "scripts/Mover.h");

    const std::vector<ScriptCandidate> scripts = ScriptAttach::findProjectScripts(scriptingProject());
    auto find = [&](const std::string& name) {
        return std::find_if(scripts.begin(), scripts.end(), [&](const ScriptCandidate& c) { return c.name == name; });
    };
    ASSERT_NE(find("patrol"), scripts.end());
    EXPECT_EQ(find("patrol")->type, ScriptType::LUA);
    EXPECT_EQ(find("outside"), scripts.end());  // not in the Lua directory
    ASSERT_NE(find("Mover"), scripts.end());
    EXPECT_FALSE(find("Mover")->subclass);
    ASSERT_NE(find("Spinner"), scripts.end());
    EXPECT_TRUE(find("Spinner")->subclass);
    EXPECT_EQ(find("Spinner")->baseClass, "Mesh");
}

TEST_F(ScriptingEditor, ScriptAttachIsOneUndoStepAndSkipsDuplicates) {
    scriptingWriteFile(lua("guard.lua"), kSpeedScript);
    std::vector<Entity> entities;
    SceneProject* scene = scriptingNewScene("Guards", entities, 2);
    ScriptEntry entry;
    std::vector<std::string> warnings;
    std::string error;
    ASSERT_TRUE(ScriptAttach::makeEntry(scriptingProject(), lua("guard.lua"), "", entry, warnings, error)) << error;

    std::vector<Entity> skipped;
    ASSERT_TRUE(ScriptAttach::attach(scriptingProject(), scene, entities, entry, -1, skipped, error)) << error;
    EXPECT_TRUE(skipped.empty());
    for (Entity entity : entities) {
        const ScriptComponent* component = scene->scene->findComponent<ScriptComponent>(entity);
        ASSERT_NE(component, nullptr);
        ASSERT_EQ(component->scripts.size(), 1u);
        EXPECT_EQ(scriptingNames(component->scripts[0].properties), std::vector<std::string>{"speed"});
    }

    // attached again: both skipped, nothing done
    EXPECT_FALSE(ScriptAttach::attach(scriptingProject(), scene, entities, entry, -1, skipped, error));
    EXPECT_EQ(skipped.size(), 2u);

    // one undo step takes it off both
    ASSERT_TRUE(CommandHandle::get(scene->id)->undo());
    for (Entity entity : entities) {
        EXPECT_EQ(scene->scene->findComponent<ScriptComponent>(entity), nullptr);
    }
}

TEST_F(ScriptingEditor, PartMeshSettingsSurviveRebuild) {
    const fs::path assets = scriptingProject()->getAssetsPath();
    editor::test::writeTwoPartGltf(assets / "models", "parts");
    const std::string file = "models/parts.gltf";

    Project* p = scriptingProject();
    if (SceneProject* current = p->getSelectedScene()) current->isModified = false;
    p->createNewScene("Parts", SceneType::SCENE_3D);
    const uint32_t id = p->getSelectedSceneId();
    SceneProject* sceneProject = p->getScene(id);
    Scene* scene = sceneProject->scene;
    const Entity model = scene->createUserEntity();
    scene->setEntityName(model, "Parts");
    scene->addComponent<Transform>(model, Transform());
    scene->addComponent<MeshComponent>(model, {});
    scene->addComponent<ModelComponent>(model, {});
    sceneProject->entities.push_back(model);
    Engine::setAsyncLoading(false);
    ASSERT_TRUE(CommandHandle::get(id)->addCommand(new ModelLoadCmd(p, id, model, file)));

    auto eyes = [&]() {
        const ModelComponent& component = scene->getComponent<ModelComponent>(model);
        auto node = component.meshNodesMapping.find(1);
        return node == component.meshNodesMapping.end() ? NULL_ENTITY : node->second;
    };
    const Entity oldEyes = eyes();
    ASSERT_NE(oldEyes, NULL_ENTITY);
    scene->getComponent<MeshComponent>(oldEyes).castShadows = false;
    scene->getComponent<MeshComponent>(oldEyes).receiveLights = false;
    // the winding the loader gives a node follows its transform (a re-export may mirror it): not carried
    const WindingOrder loaderWinding = scene->getComponent<MeshComponent>(oldEyes).windingOrder;
    scene->getComponent<MeshComponent>(oldEyes).windingOrder =
        loaderWinding == WindingOrder::CW ? WindingOrder::CCW : WindingOrder::CW;

    // the same file again: the parts are made anew
    ASSERT_TRUE(CommandHandle::get(id)->addCommand(new ModelLoadCmd(p, id, model, file)));
    const Entity newEyes = eyes();
    ASSERT_NE(newEyes, NULL_ENTITY);
    EXPECT_NE(newEyes, oldEyes) << "a rebuild";
    EXPECT_FALSE(scene->getComponent<MeshComponent>(newEyes).castShadows);
    EXPECT_FALSE(scene->getComponent<MeshComponent>(newEyes).receiveLights);
    EXPECT_EQ(scene->getComponent<MeshComponent>(newEyes).windingOrder, loaderWinding);
    EXPECT_TRUE(scene->getComponent<MeshComponent>(scene->getComponent<ModelComponent>(model).meshNodesMapping.at(0)).castShadows);

    ASSERT_TRUE(CommandHandle::get(id)->undo());
    ASSERT_NE(eyes(), NULL_ENTITY);
    EXPECT_FALSE(scene->getComponent<MeshComponent>(eyes()).castShadows);
}

}  // namespace ScriptingEditorTest_cpp
