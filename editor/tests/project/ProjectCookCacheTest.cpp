// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The project's own CMake build reads what a game reads (S98 REQ-2, AC4): a scene save cooks the
// scene and the build's prefabs into <internal>/cooked, beside the game.json naming them, and no
// generated C++ per scene or prefab is written; the generated scene_*/prefab_* an older editor
// left in <internal>/generated go when the project opens. A cooked prefab is named after its GUID
// (content-bundles R12), whatever else the build holds.

#include "asset/FileOpsTestProject.h"

#include <gtest/gtest.h>

#include "command/type/ImportPrefabCmd.h"
#include "component/Transform.h"
#include "cook/GameConfig.h"
#include "cook/SceneCooker.h"
#include "diag/HangWatchdog.h"
#include "jobs/JobSystem.h"
#include "log/LogSinks.h"
#include "log/Logger.h"
#include "player/PlayerConfig.h"
#include "SceneBackup.h"
#include "serialization/CookedScene.h"
#include "support/QueuedEditorHost.h"
#include "util/ParticleMigrationReport.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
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

        // the frames of a pass until it ends (a closed scene's frame waits for the job reading its
        // file): bounded, the pass still active if it never does
        void finishPass() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
            while (project->getCookProgress().active && std::chrono::steady_clock::now() < deadline) {
                project->updateGeneratedSources();
                std::this_thread::yield();
            }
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
    finishPass();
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
    finishPass();
    EXPECT_FALSE(project->getCookProgress().active);
    project->prepareScriptBuild();
    EXPECT_EQ(cooked(), passed);
}

// #1361: after Play, the pass cooks every closed scene a frame each on the main thread (55 scenes,
// one frame of 21 s, in a large project). A closed scene was decoded from its file, then encoded
// and decoded again (withAuthoredScene, for a loaded scene's unsaved edits): it is decoded once
// now, a warning its decode logs (a collider far from its body) counting the decodes, and its
// cooked bytes are those of the loaded scene's cook. The cook's frames name their phase
TEST_F(ProjectCookPassTest, AClosedSceneIsDecodedOnceAndCooksAsItsLoadedCopy) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    dir.write("Level2.scene", dir.read("Level2.scene") +
              "  - type: Entity\n    entity: 1900\n    name: FarCollider\n    components:\n      transform:\n"
              "        position: [0, 0, 0]\n        rotation: [1, 0, 0, 0]\n        scale: [1, 1, 1]\n"
              "      rigidbody:\n        enabled: false\n        colliders:\n          - position: [100, 0, 0]\n");
    SceneProject* level = nullptr;
    for (SceneProject& candidate : project->getScenes()) {
        if (candidate.name == "Level2") level = &candidate;
    }
    ASSERT_NE(level, nullptr);
    ASSERT_EQ(level->scene, nullptr) << "closed: the pass cooks it from its file";
    const uint32_t id = level->id;
    diag::WatchdogConfig config;
    config.pollMs = 0;
    config.product = "ProjectCookCacheTest";
    diag::watchdog::start(config);
    std::vector<std::string> phases;
    // an inline sink is called on the thread that logs, as it logs: inside the decode
    const Logger::SinkId sink = Logger::addSink(std::make_unique<CallbackSink>("decode-count", [&phases](const LogRecord& record) {
        if (std::string_view(record.text).find("Rigidbody shape position after transform scale is too large") != std::string_view::npos) {
            phases.push_back(diag::watchdog::health().phase);
        }
    }, LogSink::Delivery::Inline));
    project->markGeneratedSourcesDirty();
    project->updateGeneratedSources();
    finishPass();
    Logger::removeSink(sink);
    diag::watchdog::stop();
    EXPECT_EQ(phases.size(), 1u) << "the closed scene's cook decoded it " << phases.size() << " times";
    for (const std::string& phase : phases) {
        EXPECT_EQ(phase, "Cooking scenes for the project's build") << "a stall in the cook is named";
    }
    const std::string fromFile = text(".jasperengine/cooked/scenes/" + std::to_string(id) + ".jscn");
    ASSERT_FALSE(fromFile.empty());

    ASSERT_TRUE(project->loadScene(level->filepath, false, false, true));
    ASSERT_NE(project->getScene(id)->scene, nullptr);
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->prepareScriptBuild();
    EXPECT_EQ(text(".jasperengine/cooked/scenes/" + std::to_string(id) + ".jscn"), fromFile)
        << "the loaded scene's cook (through text) writes the same bytes";
}

// #1371: after Play, the pass read, parsed and migrated each closed scene on the main thread, two
// thirds of a large scene's frame. A Background job reads it now (a legacy Particle System's
// migration logs where it ran), and the main thread decodes and cooks what it read. The files, the
// prefabs baked a frame at a time among them, are those of the script build's cook, which reads
// every closed scene on the calling thread
TEST_F(ProjectCookPassTest, AClosedSceneIsReadOffTheMainThreadAndCooksTheSameFiles) {
    ASSERT_GT(jobs::system().getWorkerCount(), 0) << "the read runs on a worker";
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    dir.write("Level3.scene", dir.read("Level3.scene") +
              "  - type: Entity\n    entity: 1901\n    name: OldSparks\n    components:\n      particlesystem:\n        rate: 3\n");
    // the migration logs a document's line once a process
    ParticleMigrationReport::clear();
    const std::thread::id caller = std::this_thread::get_id();
    std::mutex mutex;
    std::vector<std::thread::id> readers;
    const Logger::SinkId sink = Logger::addSink(std::make_unique<CallbackSink>("read-thread", [&](const LogRecord& record) {
        if (std::string_view(record.text).find("Particle System of OldSparks") != std::string_view::npos) {
            std::lock_guard<std::mutex> lock(mutex);
            readers.push_back(std::this_thread::get_id());
        }
    }, LogSink::Delivery::Inline));
    project->markGeneratedSourcesDirty();
    project->updateGeneratedSources();
    finishPass();
    Logger::removeSink(sink);
    EXPECT_FALSE(project->getCookProgress().active);
    {
        std::lock_guard<std::mutex> lock(mutex);
        ASSERT_EQ(readers.size(), 1u) << "the closed scene's file is read once";
        EXPECT_NE(readers[0], caller) << "read on a job, not on the thread that runs the frames";
    }
    const std::map<std::string, std::string> passed = cooked();
    ASSERT_TRUE(passed.count("scenes/3.jscn"));
    ASSERT_TRUE(passed.count("game.json"));

    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->prepareScriptBuild();
    EXPECT_EQ(cooked(), passed) << "the same files as the script build's cook";
}

namespace {

    // the fixture (Bullet, Enemy and Wheel in its build) with one more prefab, Apple, in none of its
    // scenes: it sorts before the others
    class CookedPrefabNamesTest : public FileOpsProjectTest {
    protected:
        void prepare() override {
            std::string apple = dir.read("prefabs/Wheel.prefab");
            const std::string guid = "guid: f0f0f0f0f0f0f0f0f0f0f0f0f0f00002";
            ASSERT_NE(apple.find(guid), std::string::npos);
            apple.replace(apple.find(guid), guid.size(), "guid: a0a0a0a0a0a0a0a0a0a0a0a0a0a00004");
            dir.write("prefabs/Apple.prefab", apple);
        }

        // what a build cooks of the prefabs, file -> bytes
        std::map<std::string, std::vector<uint8_t>> cooked(std::vector<editor::cook::CookedPrefabInfo>& prefabs) {
            std::vector<editor::cook::CookedFileBytes> files;
            prefabs.clear();
            editor::cook::SceneCooker::cookPrefabs(project.get(), files, prefabs);
            std::map<std::string, std::vector<uint8_t>> out;
            for (editor::cook::CookedFileBytes& file : files)
                if (file.relativePath.rfind("prefabs/", 0) == 0) out[file.relativePath] = std::move(file.bytes);
            return out;
        }
    };

}

// Two builds of a project name a prefab alike, whatever else they hold: content exported apart (a
// bundle) names it as the base game does. Red before R12: prefabs/<position in the build's list>.jpfb,
// so a prefab sorting first renamed (and renumbered) every other
TEST_F(CookedPrefabNamesTest, ACookedPrefabIsNamedAfterItsGuidWhateverElseTheBuildHolds) {
    std::vector<editor::cook::CookedPrefabInfo> prefabs;
    const std::map<std::string, std::vector<uint8_t>> first = cooked(prefabs);
    std::vector<std::string> names, files;
    for (const editor::cook::CookedPrefabInfo& prefab : prefabs) {
        names.push_back(prefab.name);
        files.push_back(prefab.file);
        EXPECT_EQ(prefab.file, "prefabs/" + prefab.guid + ".jpfb") << prefab.name;
        EXPECT_TRUE(first.count(prefab.file)) << prefab.file;
    }
    // (in path order: the order a game registers them in, which gives Lua's handles)
    EXPECT_EQ(names, (std::vector<std::string>{"prefabs/Bullet", "prefabs/Enemy", "prefabs/Wheel"}));
    EXPECT_EQ(files, (std::vector<std::string>{"prefabs/b0b0b0b0b0b0b0b0b0b0b0b0b0b00003.jpfb", "prefabs/e0e0e0e0e0e0e0e0e0e0e0e0e0e00001.jpfb",
                                               "prefabs/f0f0f0f0f0f0f0f0f0f0f0f0f0f00002.jpfb"}));
    EXPECT_EQ(first.size(), 3u);

    // game.json names them by GUID, with no id: a game hands out the ids when it registers them
    editor::cook::GameConfigTarget target;
    target.fallbackName = "game";
    target.prefabs = prefabs;
    const nlohmann::json game = editor::cook::makeGameConfig(*project, target).toJson();
    ASSERT_EQ(game["prefabs"].size(), 3u);
    for (const nlohmann::json& entry : game["prefabs"]) {
        EXPECT_FALSE(entry.contains("id")) << entry.dump();
        EXPECT_EQ(entry["file"], "prefabs/" + entry["guid"].get<std::string>() + ".jpfb") << entry.dump();
    }
    player::PlayerConfig read;
    std::string error;
    ASSERT_TRUE(player::PlayerConfig::fromJson(game, read, error)) << error;
    ASSERT_EQ(read.prefabs.size(), 3u);
    EXPECT_EQ(read.prefabs[1].guid, "e0e0e0e0e0e0e0e0e0e0e0e0e0e00001");
    EXPECT_EQ(read.prefabs[1].name, "prefabs/Enemy");

    // a prefab that sorts first joins the build: the others keep their files, byte for byte
    project->setStandalonePrefabs({"prefabs/Apple.prefab"});
    std::vector<editor::cook::CookedPrefabInfo> added;
    const std::map<std::string, std::vector<uint8_t>> withApple = cooked(added);
    ASSERT_EQ(added.size(), 4u);
    EXPECT_EQ(added.front().name, "prefabs/Apple");
    EXPECT_EQ(added.front().file, "prefabs/a0a0a0a0a0a0a0a0a0a0a0a0a0a00004.jpfb");
    for (const auto& [file, bytes] : first) {
        ASSERT_TRUE(withApple.count(file)) << file << " was renamed";
        EXPECT_EQ(withApple.at(file), bytes) << file;
    }

    // ...and leaves it: the build is what it was
    project->setStandalonePrefabs({});
    std::vector<editor::cook::CookedPrefabInfo> removed;
    EXPECT_EQ(cooked(removed), first);
}

namespace {

    // Ctrl+S on one open scene, while the frames go on with another: the save runs on the io-write
    // worker, and the main thread (the test's) instantiates a prefab into the other scene and
    // undoes it, as a drop from the Project window and Ctrl+Z do, until the save has ended
    class SceneSaveWhileEditingTest : public FileOpsProjectTest {
    protected:
        // the alerts a person would see; throwsLeft: the next checks of the thread throw, as
        // any step of a save may
        struct AlertingHost : QueuedEditorHost {
            std::vector<std::string> alerts;
            mutable int throwsLeft = 0;
            void registerAlert(std::string, std::string message) override { alerts.push_back(std::move(message)); }
            bool isMainThread() const override {
                if (throwsLeft > 0) {
                    throwsLeft--;
                    throw std::runtime_error("a step of the save failed");
                }
                return QueuedEditorHost::isMainThread();
            }
        };
        AlertingHost host;

        SceneProject* mainScene() {
            for (SceneProject& candidate : project->getScenes()) {
                if (candidate.filepath == "Main Scene.scene") {
                    if (!candidate.scene) project->loadScene(candidate.filepath, false, false, true);
                    return &candidate;
                }
            }
            return nullptr;
        }

        // the save of `saved` while `edited` gets prefab instances; the rounds the edits made
        int saveWhileInstantiating(uint32_t saved, uint32_t edited) {
            HostScope scope(host);
            // (shared: a save that outlives the wait reports to its own copy)
            auto result = std::make_shared<std::pair<bool, bool>>(false, false);
            const SceneProject* sceneProject = project->getScene(saved);
            project->saveSceneToPathAsync(saved, sceneProject->filepath, [result](bool success) {
                *result = {true, success};
            });
            int rounds = 0;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            while (!result->first && std::chrono::steady_clock::now() < deadline) {
                ImportPrefabCmd instantiate(project.get(), edited, "prefabs/Enemy.prefab", NULL_ENTITY, false);
                instantiate.setQuiet(true);
                EXPECT_TRUE(instantiate.execute());
                instantiate.undo();
                rounds++;
                host.processMainThreadTasks();
            }
            EXPECT_TRUE(result->first) << "the save ended";
            EXPECT_TRUE(result->second) << "the save succeeded";
            return rounds;
        }
    };

}

// #1426: the save made the file's shader keys on its worker, instancing the build's nested prefabs
// in the project's prefab registry (gatherShaderKeyPrefabs, importPrefab), then cooked the scene
// for the project's build there, decoding a copy of it whose prefab instances it made and dropped
// there too (cleanupPrefabsForScene), unlocked, while the main thread made instances of its own:
// ThreadSanitizer reports, and crashes in the registry's maps
TEST_F(SceneSaveWhileEditingTest, ASceneWithPrefabInstancesSavesWhileAnotherSceneGetsOne) {
    SceneProject* withPrefabs = mainScene();
    ASSERT_NE(withPrefabs, nullptr);
    ASSERT_NE(withPrefabs->scene, nullptr);
    const uint32_t mainId = withPrefabs->id;
    const uint32_t other = project->createSceneNow("Other", SceneType::SCENE_3D, "Other.scene");
    ASSERT_NE(other, NULL_PROJECT_SCENE);
    ASSERT_NE(project->getPrefab("prefabs/Enemy.prefab"), nullptr) << "the saved scene holds an Enemy";
    EXPECT_GT(saveWhileInstantiating(mainId, other), 0);
    EXPECT_TRUE(exists(".jasperengine/cooked/scenes/" + std::to_string(mainId) + ".jscn"));
}

// ...and every save did, a scene without prefabs too: the shader keys and the cook read every
// prefab of the build
TEST_F(SceneSaveWhileEditingTest, ASceneWithoutPrefabsSavesWhileAnotherSceneGetsAnInstance) {
    SceneProject* withPrefabs = mainScene();
    ASSERT_NE(withPrefabs, nullptr);
    ASSERT_NE(withPrefabs->scene, nullptr);
    const uint32_t mainId = withPrefabs->id;
    const uint32_t other = project->createSceneNow("Other", SceneType::SCENE_3D, "Other.scene");
    ASSERT_NE(other, NULL_PROJECT_SCENE);
    EXPECT_GT(saveWhileInstantiating(other, mainId), 0);
    EXPECT_TRUE(exists(".jasperengine/cooked/scenes/" + std::to_string(other) + ".jscn"));
}

// The file is the scene as it was when the save started, whole: the worker only writes the text
// the main thread made. Red before #1426's fix: the worker encoded the scene when its turn on the
// io-write channel came, with what the main thread had changed meanwhile, half-way or not
TEST_F(SceneSaveWhileEditingTest, AnEditWhileTheSaveWaitsForTheDiskIsNotInTheFile) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    const std::string before = text("Main Scene.scene");

    HostScope scope(host);
    // the channel busy with an earlier write until the edit is made
    std::promise<void> release;
    std::shared_future<void> released = release.get_future().share();
    auto earlier = jobs::system().ioWriteChannel().submit([released]() { released.wait(); });
    auto result = std::make_shared<std::pair<bool, bool>>(false, false);
    project->saveSceneToPathAsync(id, saved->filepath, [result](bool success) { *result = {true, success}; });
    ImportPrefabCmd instantiate(project.get(), id, "prefabs/Enemy.prefab", NULL_ENTITY, false);
    instantiate.setQuiet(true);
    ASSERT_TRUE(instantiate.execute());
    release.set_value();
    earlier.wait();
    ASSERT_TRUE(host.runUntil(result->first)) << "the save ended";
    EXPECT_TRUE(result->second);
    EXPECT_EQ(text("Main Scene.scene"), before) << "the file holds the scene as the save found it, without the later Enemy";
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
}

// A save that cannot make the file (an encode that would lose a GameObject) writes nothing, tells
// the person why, and leaves the scene to save again
TEST_F(SceneSaveWhileEditingTest, ASaveThatCannotMakeTheFileSaysSoAndWritesNothing) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    const std::string before = text("Main Scene.scene");
    // a GameObject below a parent the scene does not hold: no branch of the file has it
    const Entity orphan = saved->scene->createUserEntity();
    Transform transform;
    transform.parent = saved->scene->createUserEntity();
    saved->scene->addComponent<Transform>(orphan, transform);
    saved->entities.push_back(orphan);

    HostScope scope(host);
    auto result = std::make_shared<std::pair<bool, bool>>(false, true);
    project->saveSceneToPathAsync(id, saved->filepath, [result](bool success) { *result = {true, success}; });
    ASSERT_TRUE(host.runUntil(result->first)) << "the save ended";
    EXPECT_FALSE(result->second);
    EXPECT_EQ(text("Main Scene.scene"), before);
    ASSERT_EQ(host.alerts.size(), 1u);
    EXPECT_NE(host.alerts[0].find("Couldn't save"), std::string::npos) << host.alerts[0];
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED) << "it can be saved again";
}

// A save step that throws before the file is made (here the save of the scene's changed prefab)
// is told, and the scene is left to save again. Red before: the exception left the scene saving
// for good, so every edit, Play and the exit waited for a save that had ended
TEST_F(SceneSaveWhileEditingTest, AThrowWhileTheSaveMakesTheFileLeavesTheSceneToSaveAgain) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    const std::string before = text("Main Scene.scene");
    Prefab* enemy = project->getPrefab("prefabs/Enemy.prefab");
    ASSERT_NE(enemy, nullptr);
    enemy->isModified = true;
    saved->isModified = true;

    HostScope scope(host);
    host.throwsLeft = 1;
    auto failed = std::make_shared<std::pair<bool, bool>>(false, true);
    EXPECT_NO_THROW(project->saveSceneToPathAsync(id, saved->filepath, [failed](bool success) { *failed = {true, success}; }));
    host.throwsLeft = 0;
    ASSERT_TRUE(host.runUntil(failed->first)) << "the save ended";
    EXPECT_FALSE(failed->second);
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
    EXPECT_TRUE(project->getScene(id)->isModified);
    EXPECT_EQ(text("Main Scene.scene"), before);
    ASSERT_EQ(host.alerts.size(), 1u);
    EXPECT_NE(host.alerts[0].find("a step of the save failed"), std::string::npos) << host.alerts[0];

    auto again = std::make_shared<std::pair<bool, bool>>(false, false);
    project->saveSceneToPathAsync(id, saved->filepath, [again](bool success) { *again = {true, success}; });
    ASSERT_TRUE(host.runUntil(again->first)) << "the next save ended";
    EXPECT_TRUE(again->second);
    EXPECT_FALSE(project->getScene(id)->isModified);
}

// A change made while the file is written without the history (a light bake ending, a sculpt
// stroke) is not in the file: the scene stays modified and keeps its backup. Red before: the end of
// the save marked it saved and deleted the backup
TEST_F(SceneSaveWhileEditingTest, AChangeWhileTheFileIsWrittenStaysUnsavedWithItsBackup) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    ASSERT_FALSE(saved->entities.empty());
    const uint32_t id = saved->id;
    const fs::path backup = SceneBackups::backupPath(project->getProjectPath(), BackupKind::Scene, saved->filepath);
    ASSERT_TRUE(SceneBackups::write(project->getProjectPath(), BackupKind::Scene, saved->filepath, id, "an earlier backup\n", "", 1));
    ASSERT_TRUE(fs::exists(backup));
    saved->isModified = true;

    HostScope scope(host);
    std::promise<void> release;
    std::shared_future<void> released = release.get_future().share();
    auto earlier = jobs::system().ioWriteChannel().submit([released]() { released.wait(); });
    auto result = std::make_shared<std::pair<bool, bool>>(false, false);
    project->saveSceneToPathAsync(id, saved->filepath, [result](bool success) { *result = {true, success}; });
    // what a bake's end does to the scene it baked
    saved->scene->setEntityName(saved->entities.front(), "Renamed while saving");
    saved->isModified = true;
    release.set_value();
    earlier.wait();
    ASSERT_TRUE(host.runUntil(result->first)) << "the save ended";
    EXPECT_TRUE(result->second);
    EXPECT_EQ(text("Main Scene.scene").find("Renamed while saving"), std::string::npos);
    EXPECT_TRUE(project->getScene(id)->isModified) << "the change is not in the file";
    EXPECT_TRUE(fs::exists(backup)) << "the backup still protects it";
}

// A scene stays unsaved until its file is written: closing its tab or switching project while the
// write runs still asks, and a write that fails leaves it unsaved. Red before: the save marked it
// saved as it made the text, so a failed write lost the changes without a prompt
TEST_F(SceneSaveWhileEditingTest, ASceneStaysUnsavedUntilItsFileIsWritten) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    saved->isModified = true;

    HostScope scope(host);
    std::promise<void> release;
    std::shared_future<void> released = release.get_future().share();
    auto earlier = jobs::system().ioWriteChannel().submit([released]() { released.wait(); });
    auto written = std::make_shared<std::pair<bool, bool>>(false, false);
    project->saveSceneToPathAsync(id, saved->filepath, [written](bool success) { *written = {true, success}; });
    EXPECT_TRUE(project->hasSceneUnsavedChanges(id)) << "while its write waits";
    release.set_value();
    earlier.wait();
    ASSERT_TRUE(host.runUntil(written->first)) << "the save ended";
    EXPECT_TRUE(written->second);
    EXPECT_FALSE(project->hasSceneUnsavedChanges(id)) << "after its file is written";

    // a write that fails: the file is read only
    saved->isModified = true;
    const fs::path file = abs("Main Scene.scene");
    const fs::perms permissions = fs::status(file).permissions();
    fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    auto failed = std::make_shared<std::pair<bool, bool>>(false, true);
    project->saveSceneToPathAsync(id, saved->filepath, [failed](bool success) { *failed = {true, success}; });
    const bool ended = host.runUntil(failed->first);
    fs::permissions(file, permissions, fs::perm_options::replace);
    ASSERT_TRUE(ended) << "the failed save ended";
    EXPECT_FALSE(failed->second);
    EXPECT_TRUE(project->hasSceneUnsavedChanges(id)) << "after its write failed";
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
}

}  // namespace ProjectCookCacheTest_cpp
