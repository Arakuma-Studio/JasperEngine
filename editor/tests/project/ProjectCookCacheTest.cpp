// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The project's own CMake build reads what a game reads (S98 REQ-2, AC4): a scene save cooks the
// scene and the build's prefabs into <internal>/cooked, beside the game.json naming them, and no
// generated C++ per scene or prefab is written; the generated scene_*/prefab_* an older editor
// left in <internal>/generated go when the project opens.

#include "asset/FileOpsTestProject.h"

#include <gtest/gtest.h>

#include "player/PlayerConfig.h"
#include "serialization/CookedScene.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace ProjectCookCacheTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    class ProjectCookCacheTest : public FileOpsProjectTest {
    protected:
        void prepare() override {
            dir.write(".jasperengine/generated/scene_Main_Scene_1.cpp", "void create_scene_Main_Scene_1(Scene*) {}\n");
            dir.write(".jasperengine/generated/prefab_prefabs_Bullet.h", "#pragma once\n");
            dir.write(".jasperengine/generated/prefab_prefabs_Bullet.cpp", "bool create_prefab_prefabs_Bullet() { return true; }\n");
            dir.write(".jasperengine/generated/main.cpp", "// this editor's\n");
        }

        std::vector<std::string> generatedSceneSources() const {
            std::vector<std::string> names;
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(abs(".jasperengine/generated"), ec)) {
                const std::string name = entry.path().filename().string();
                if (name.rfind("scene_", 0) == 0 || name.rfind("prefab_", 0) == 0) names.push_back(name);
            }
            return names;
        }
    };

}

TEST_F(ProjectCookCacheTest, WritesCookedSceneOnSave) {
    EXPECT_EQ(generatedSceneSources(), std::vector<std::string>{}) << "an older editor's scene and prefab sources go when the project opens";
    EXPECT_TRUE(exists(".jasperengine/generated/main.cpp")) << "the rest of the cache stays";

    SceneProject* scene = nullptr;
    for (SceneProject& candidate : project->getScenes()) {
        if (candidate.filepath == "Main Scene.scene") scene = &candidate;
    }
    ASSERT_NE(scene, nullptr);
    if (!scene->scene) project->loadScene(scene->filepath, false, false, true);
    ASSERT_NE(scene->scene, nullptr);
    ASSERT_TRUE(project->saveSceneToPath(scene->id, scene->filepath));

    // the scene, cooked as a build cooks it, loads
    const fs::path cooked = abs(".jasperengine/cooked/scenes/" + std::to_string(scene->id) + ".jscn");
    ASSERT_TRUE(fs::exists(cooked)) << cooked;
    std::ifstream file(cooked, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Scene loaded;
    std::string error;
    ASSERT_TRUE(CookedSceneLoader::loadScene(&loaded, std::span<const uint8_t>(bytes.data(), bytes.size()), &error)) << error;
    ASSERT_FALSE(scene->entities.empty());
    for (Entity entity : scene->entities) {
        ASSERT_TRUE(loaded.isEntityCreated(entity)) << scene->scene->getEntityName(entity);
        EXPECT_EQ(loaded.getEntityName(entity), scene->scene->getEntityName(entity));
    }
    EXPECT_EQ(generatedSceneSources(), std::vector<std::string>{}) << "no generated C++ per scene or prefab";

    // the build's prefabs, and the game.json naming both
    player::PlayerConfig game;
    ASSERT_TRUE(player::PlayerConfig::parse(text(".jasperengine/cooked/game.json"), game, error)) << error;
    const player::GameScene* listed = game.findScene(scene->id);
    ASSERT_NE(listed, nullptr);
    EXPECT_TRUE(fs::exists(abs(".jasperengine/cooked/" + listed->file)));
    ASSERT_FALSE(game.prefabs.empty());
    for (const player::GamePrefab& prefab : game.prefabs) EXPECT_TRUE(fs::exists(abs(".jasperengine/cooked/" + prefab.file))) << prefab.name;
}

namespace {

    // the fixture with two more scenes (closed: only the first opens) and the build's CMakeLists
    class ProjectCookPassTest : public FileOpsProjectTest {
    protected:
        void prepare() override {
            const std::string main = dir.read("Main Scene.scene");
            const std::string head = "id: 1\nname: Main Scene\n";
            ASSERT_EQ(main.rfind(head, 0), 0u);
            for (int level : {2, 3}) {
                std::string copy = main;
                copy.replace(0, head.size(), "id: " + std::to_string(level) + "\nname: Level" + std::to_string(level) + "\n");
                dir.write("Level" + std::to_string(level) + ".scene", copy);
            }
            dir.write("project.yaml", dir.read("project.yaml") + "  - filepath: Level2.scene\n  - filepath: Level3.scene\n");
            dir.write("CMakeLists.txt", "# the project's build\n");
        }

        // <internal>/cooked, file -> bytes
        std::map<std::string, std::string> cooked() const {
            std::map<std::string, std::string> files;
            std::error_code ec;
            const fs::path root = abs(".jasperengine/cooked");
            for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                if (it->is_regular_file()) files[it->path().lexically_relative(root).generic_string()] = dir.read(".jasperengine/cooked/" + it->path().lexically_relative(root).generic_string());
            }
            return files;
        }
    };

}

// #515: one frame cooked every scene without its cooked file, and every prefab again after each.
// The pass cooks them a scene a frame (the selected one first, a job with done/total), the
// prefabs once after them: the same files as the script build's cook of them all at once
TEST_F(ProjectCookPassTest, AScenePerFrameWritesWhatOneFrameDid) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    ASSERT_GE(project->getScenes().size(), 3u);
    const uint32_t selected = project->getSelectedSceneId();
    project->markGeneratedSourcesDirty();
    project->updateGeneratedSources();
    Project::CookProgress progress = project->getCookProgress();
    EXPECT_EQ(progress.total, project->getScenes().size()) << "every scene was without its cooked file";
    EXPECT_GE(progress.done, 1u);
    EXPECT_TRUE(exists(".jasperengine/cooked/scenes/" + std::to_string(selected) + ".jscn")) << "the selected scene first";
    int frames = 1;
    while (project->getCookProgress().active && frames < 100) {
        project->updateGeneratedSources();
        frames++;
    }
    progress = project->getCookProgress();
    EXPECT_FALSE(progress.active);
    EXPECT_EQ(progress.done, progress.total);
    const std::map<std::string, std::string> passed = cooked();
    for (const SceneProject& scene : project->getScenes()) {
        EXPECT_TRUE(passed.count("scenes/" + std::to_string(scene.id) + ".jscn")) << scene.name;
    }
    EXPECT_TRUE(passed.count("game.json"));

    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->prepareScriptBuild();
    EXPECT_EQ(cooked(), passed) << "the same files as one cook of them all";

    // a pass stopped half-way (cancel_job) leaves the rest, which a script build cooks at once
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->markGeneratedSourcesDirty();
    project->updateGeneratedSources();
    project->cancelCookPass();
    for (int i = 0; i < 10; i++) project->updateGeneratedSources();
    EXPECT_FALSE(project->getCookProgress().active);
    project->prepareScriptBuild();
    EXPECT_EQ(cooked(), passed);
}

}  // namespace ProjectCookCacheTest_cpp
