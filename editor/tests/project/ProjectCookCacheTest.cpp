// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The project's own CMake build reads what a game reads (S98 REQ-2, AC4): a scene save cooks the
// scene and the build's prefabs into <internal>/cooked, beside the game.json naming them, and no
// generated C++ per scene or prefab is written; the generated scene_*/prefab_* an older editor
// left in <internal>/generated go when the project opens. A cooked prefab is named after its GUID
// (content-bundles R12), whatever else the build holds. A background save leaves its scene's cook
// to the cook pass (#1431).

#include "BackgroundSlots.h"
#include "asset/FileOpsTestProject.h"

#include <gtest/gtest.h>

#include "command/CommandHandle.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/ImportPrefabCmd.h"
#include "command/type/PropertyCmd.h"
#include "component/MeshComponent.h"
#include "component/ModelComponent.h"
#include "component/Transform.h"
#include "cook/GameConfig.h"
#include "cook/SceneCooker.h"
#include "diag/HangWatchdog.h"
#include "io/watch/FileWatchService.h"
#include "jobs/JobSystem.h"
#include "log/LogSinks.h"
#include "log/Logger.h"
#include "player/PlayerConfig.h"
#include "reload/HotReloadService.h"
#include "SceneBackup.h"
#include "subsystem/MeshSystem.h"
#include "io/AtomicFile.h"
#include "serialization/CookedScene.h"
#include "support/JobsTestUtil.h"
#include "support/PosixCompat.h"
#include "support/QueuedEditorHost.h"
#include "util/ParticleMigrationReport.h"
#include "asset/AssetIndex.h"
#include "util/AssetDatabase.h"
#include "util/Prefab.h"
#include "project/PrefabRecords.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectSettings.h"
#include "project/ProjectCook.h"
#include "project/ProjectScripts.h"
#include "organisation/AssetLabels.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ProjectCookCacheTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    // When a wait for a save or a cook pass gives up: only one that hangs gets there
    const int HANG_SECONDS = static_cast<int>(testsupport::hangGuardSeconds());
    std::chrono::steady_clock::time_point hangDeadline() {
        return std::chrono::steady_clock::now() + std::chrono::seconds(HANG_SECONDS);
    }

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

    // a node a step for the passes started in its scope. A test that expects what one step does needs
    // it: a step goes on while its 10 ms budget lasts, so how much it does depends on the machine
    struct OneNodeAStep {
        OneNodeAStep() { setenv("JASPER_TEST_COOK_STEP_BUDGET_MS", "0", 1); }
        ~OneNodeAStep() { unsetenv("JASPER_TEST_COOK_STEP_BUDGET_MS"); }
    };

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
            const auto deadline = hangDeadline();
            while (project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline) {
                project->cook().updateGeneratedSources();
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
    const OneNodeAStep budget;
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    ASSERT_GE(project->getScenes().size(), 3u);
    const uint32_t selected = project->getSelectedSceneId();
    project->cook().markGeneratedSourcesDirty();
    project->cook().updateGeneratedSources();
    ProjectCook::CookProgress progress = project->cook().getCookProgress();
    EXPECT_EQ(progress.total, project->getScenes().size()) << "every scene was without its cooked file";
    // a scene may take a few steps (#1397): the steps until the first one is cooked
    const auto firstCooked = [&]() {
        std::vector<std::string> names;
        std::error_code listError;
        for (const auto& entry : fs::directory_iterator(abs(".jasperengine/cooked/scenes"), listError)) names.push_back(entry.path().filename().string());
        return names;
    };
    const auto deadline = hangDeadline();
    while (firstCooked().empty() && project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline) {
        project->cook().updateGeneratedSources();
    }
    EXPECT_GE(project->cook().getCookProgress().done, 1u);
    EXPECT_EQ(firstCooked(), std::vector<std::string>{std::to_string(selected) + ".jscn"}) << "the selected scene first";
    finishPass();
    progress = project->cook().getCookProgress();
    EXPECT_FALSE(progress.active);
    EXPECT_EQ(progress.done, progress.total);
    const std::map<std::string, std::string> passed = cooked();
    for (const SceneProject& scene : project->getScenes()) {
        EXPECT_TRUE(passed.count("scenes/" + std::to_string(scene.id) + ".jscn")) << scene.name;
    }
    EXPECT_TRUE(passed.count("game.json"));

    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->scripts().prepareScriptBuild();
    EXPECT_EQ(cooked(), passed) << "the same files as one cook of them all";

    // a pass stopped half-way (cancel_job) leaves the rest, which a script build cooks at once
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->cook().markGeneratedSourcesDirty();
    project->cook().updateGeneratedSources();
    project->cook().cancelCookPass();
    finishPass();
    EXPECT_FALSE(project->cook().getCookProgress().active);
    project->scripts().prepareScriptBuild();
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
    project->cook().markGeneratedSourcesDirty();
    project->cook().updateGeneratedSources();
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
    project->scripts().prepareScriptBuild();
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
    project->cook().markGeneratedSourcesDirty();
    project->cook().updateGeneratedSources();
    finishPass();
    Logger::removeSink(sink);
    EXPECT_FALSE(project->cook().getCookProgress().active);
    {
        std::lock_guard<std::mutex> lock(mutex);
        ASSERT_EQ(readers.size(), 1u) << "the closed scene's file is read once";
        EXPECT_NE(readers[0], caller) << "read on a job, not on the thread that runs the frames";
    }
    const std::map<std::string, std::string> passed = cooked();
    ASSERT_TRUE(passed.count("scenes/3.jscn"));
    ASSERT_TRUE(passed.count("game.json"));

    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->scripts().prepareScriptBuild();
    EXPECT_EQ(cooked(), passed) << "the same files as the script build's cook";
}

namespace {

    // #1397: a closed scene's decode a few of its top-level GameObjects a step. The tests make it
    // one a step, and follow it through a decode-time warning GameObjects of Level2 give, each with
    // its own value: 300 first (a start of its decode), 100 and 200 last (after its Enemy instance)
    constexpr const char* FAR_WARNING = "Rigidbody shape position after transform scale is too large";

    std::string farCollider(int entity, int x) {
        return "  - type: Entity\n    entity: " + std::to_string(entity) + "\n    name: Far" + std::to_string(x) +
               "\n    components:\n      transform:\n        position: [0, 0, 0]\n        rotation: [1, 0, 0, 0]\n"
               "        scale: [1, 1, 1]\n      rigidbody:\n        enabled: false\n        colliders:\n          - position: [" +
               std::to_string(x) + ", 0, 0]\n";
    }

    // the step (an updateGeneratedSources call) each far collider of Level2 was decoded in
    struct FarDecodes {
        int step = 0;
        std::vector<std::pair<int, int>> seen;   // (collider: 100 or 200, step)
        Logger::SinkId sink;
        FarDecodes() {
            sink = Logger::addSink(std::make_unique<CallbackSink>("far-decodes", [this](const LogRecord& record) {
                const std::string_view text(record.text);
                if (text.find(FAR_WARNING) == std::string_view::npos) return;
                seen.push_back({text.find("(200.") != std::string_view::npos ? 200 : text.find("(300.") != std::string_view::npos ? 300 : 100, step});
            }, LogSink::Delivery::Inline));
        }
        ~FarDecodes() { Logger::removeSink(sink); }
        size_t count(int collider) const {
            return static_cast<size_t>(std::count_if(seen.begin(), seen.end(), [&](const auto& entry) { return entry.first == collider; }));
        }
    };

    class ProjectCookSliceTest : public ProjectCookPassTest {
    protected:
        void prepare() override {
            ProjectCookPassTest::prepare();
            // Spare: the fixture's Wheel under a GUID of its own, instanced in Level2 alone
            std::string spare = dir.read("prefabs/Wheel.prefab");
            const std::string guid = "guid: f0f0f0f0f0f0f0f0f0f0f0f0f0f00002";
            ASSERT_NE(spare.find(guid), std::string::npos);
            spare.replace(spare.find(guid), guid.size(), "guid: a0a0a0a0a0a0a0a0a0a0a0a0a0a00005");
            dir.write("prefabs/Spare.prefab", spare);
            const auto spareInstance = [](int entity) {
                return "  - type: Entity\n    entity: " + std::to_string(entity) + "\n    name: Spare\n    components:\n      transform:\n"
                       "        position: [0, 0, 0]\n        rotation: [1, 0, 0, 0]\n        scale: [1, 1, 1]\n      prefab:\n"
                       "        name: Spare\n        path: prefabs/Spare.prefab\n        guid: a0a0a0a0a0a0a0a0a0a0a0a0a0a00005\n"
                       "    prefabInstance:\n      version: 3\n";
            };
            std::string level = dir.read("Level2.scene");
            const std::string list = "\nentities:\n";
            ASSERT_NE(level.find(list), std::string::npos);
            level.insert(level.find(list) + 1, "  - path: prefabs/Spare.prefab\n    guid: a0a0a0a0a0a0a0a0a0a0a0a0a0a00005\n");   // (its prefabs:, before)
            level.insert(level.find(list) + list.size(), farCollider(1903, 300) + spareInstance(1904));
            dir.write("Level2.scene", level + farCollider(1901, 100) + farCollider(1902, 200));
        }

        // a pass's steps until it ends; `between` after each one (bounded, as finishPass)
        void runPass(FarDecodes& decodes, const std::function<void()>& between = {}) {
            const auto deadline = hangDeadline();
            project->cook().markGeneratedSourcesDirty();
            do {
                decodes.step++;
                project->cook().updateGeneratedSources();
                if (between) between();
                std::this_thread::yield();
            } while (project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline);
        }

        // the files the script build's cook writes, from the same editor state
        std::map<std::string, std::string> scriptBuildFiles() {
            std::error_code ec;
            fs::remove_all(abs(".jasperengine/cooked"), ec);
            project->scripts().prepareScriptBuild();
            return cooked();
        }

        // instance records of `prefab` under no project scene's id (a probe's, a scratch import's)
        size_t probeRecords(const char* prefab) const {
            const Prefab* asset = project->prefabs().getPrefab(prefab);
            size_t records = 0;
            if (!asset) return records;
            for (const auto& [sceneId, instances] : asset->instances) {
                if (!project->getScene(sceneId)) records += instances.size();
            }
            return records;
        }

        // once Level2's first far collider is in and its second is not: its decode is half way, its
        // Enemy instance built
        static bool halfWay(const FarDecodes& decodes) {
            return decodes.count(100) == 1 && decodes.count(200) == 0;
        }

        // Spare kept loaded when a probe drops its instances, as a prefab something keeps changing is
        // (a standalone prefab: loaded with the project, built without a scene instance)
        void keepSpareLoaded() {
            project->prefabs().setStandalonePrefabs({"prefabs/Spare.prefab"});
            ASSERT_NE(project->prefabs().getPrefab("prefabs/Spare.prefab"), nullptr);
        }

        // Spare's Hub moved in the asset itself, as a script or an animated preview would (the
        // prefab marked modified, not saved)
        void changeSpare(int value) {
            Prefab* spare = project->prefabs().getPrefab("prefabs/Spare.prefab");
            ASSERT_NE(spare, nullptr);
            ASSERT_TRUE(spare->registry && spare->registry->isEntityCreated(1002));
            spare->registry->getComponent<Transform>(1002).position = Vector3(static_cast<float>(value), 0, 0.5f);
            spare->isModified = true;
        }
    };

}

// #1397: a scene of many prefab instances was one frame (400 ms) of the pass after Play. A closed
// scene is decoded a few top-level GameObjects a step now, the files those of the script build's cook
TEST_F(ProjectCookSliceTest, AClosedSceneDecodesOverSeveralStepsAndCooksTheSameFiles) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const OneNodeAStep budget;
    FarDecodes decodes;
    runPass(decodes);
    EXPECT_FALSE(project->cook().getCookProgress().active);
    ASSERT_EQ(decodes.count(100), 1u);
    ASSERT_EQ(decodes.count(200), 1u);
    EXPECT_LT(decodes.seen[0].second, decodes.seen[1].second) << "Level2's GameObjects decoded over several steps, not one";
    // a pass's step times are kept only for the test report (JASPER_TEST_REPORT_COOK_STEPS, unset
    // here): one that goes on, a scene held, costs nothing more each frame
    EXPECT_GT(project->cook().getCookProgress().steps, 3u);
    EXPECT_EQ(project->cook().getCookProgress().stepTimesKept, 0u);
    const std::map<std::string, std::string> passed = cooked();
    ASSERT_TRUE(passed.count("scenes/2.jscn"));
    EXPECT_EQ(scriptBuildFiles(), passed) << "the same files as the script build's cook";
}

// A prefab Level2's decode holds changed between two of its steps (an override applied, then
// undone, never saved) would leave a scene half before the change and half after: the decode starts
// again from the prefab as it is
TEST_F(ProjectCookSliceTest, APrefabChangedBetweenStepsStartsTheDecodeAgain) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    SceneProject* main = project->getScene(1);
    ASSERT_NE(main, nullptr);
    ASSERT_NE(main->scene, nullptr) << "Main Scene is open, its Enemy's Body is 1004";
    const Entity body = 1004;
    ASSERT_TRUE(main->scene->isEntityCreated(body));
    const OneNodeAStep budget;
    FarDecodes decodes;
    bool edited = false;
    runPass(decodes, [&]() {
        if (edited || !halfWay(decodes)) return;
        edited = true;
        const PrefabUndoState undo = project->prefabs().capturePrefabUndoState(1, body, {"prefabs/Enemy.prefab"});
        ASSERT_TRUE(CommandHandle::get(1)->addCommandNoMerge(
            new PropertyCmd<Vector3>(project.get(), 1, body, ComponentType::Transform, "position", Vector3(4, 5, 6))));
        ASSERT_TRUE(project->prefabs().applyPropertyOverride(1, body, ComponentType::Transform, {"position"}));
        project->prefabs().restorePrefabUndoState(undo);
        CommandHandle::get(1)->undo();
    });
    ASSERT_TRUE(edited) << "the pass ran Level2 a node a step";
    EXPECT_FALSE(project->cook().getCookProgress().active);
    EXPECT_EQ(decodes.count(100), 2u) << "Level2's decode started again after Enemy changed";
    EXPECT_EQ(decodes.count(200), 1u);
    EXPECT_EQ(probeRecords("prefabs/Enemy.prefab"), 0u) << "the probe's instances went with it";
    const std::map<std::string, std::string> passed = cooked();
    EXPECT_EQ(scriptBuildFiles(), passed) << "the same files as the script build's cook";
}

// A prefab reloaded from its file between two steps (refreshPrefabInstances: every instance list of
// it written, the probe's too): the decode starts again
TEST_F(ProjectCookSliceTest, APrefabReloadedBetweenStepsStartsTheDecodeAgain) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const OneNodeAStep budget;
    FarDecodes decodes;
    bool reloaded = false;
    runPass(decodes, [&]() {
        if (reloaded || !halfWay(decodes)) return;
        reloaded = true;
        project->prefabs().refreshPrefabInstances("prefabs/Enemy.prefab", true);
    });
    ASSERT_TRUE(reloaded);
    EXPECT_EQ(decodes.count(100), 2u) << "Level2's decode started again after Enemy was reloaded";
    const std::map<std::string, std::string> passed = cooked();
    EXPECT_EQ(scriptBuildFiles(), passed);
}

// #1578: a prefab nothing had loaded was read in one step, a long one for a large file. The pass reads it on a job,
// also when its file changes after the scene that uses it and before the prefab's own bake
TEST_F(ProjectCookSliceTest, APrefabNotLoadedIsReadOffTheMainThread) {
    ASSERT_GT(jobs::system().getWorkerCount(), 0) << "the read runs on a worker";
    ASSERT_EQ(project->prefabs().getPrefab("prefabs/Spare.prefab"), nullptr) << "only the closed Level2 uses it";
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    // an older particle system, whose migration logs a line on the thread that reads the file
    const std::string sparks = dir.read("prefabs/Spare.prefab") +
        "      - type: Entity\n        entity: 1003\n        name: SpareSparks\n        components:\n          particlesystem:\n            rate: 3\n";
    dir.write("prefabs/Spare.prefab", sparks);
    ParticleMigrationReport::clear();
    const std::thread::id caller = std::this_thread::get_id();
    std::mutex mutex;
    std::vector<bool> onCaller;
    const Logger::SinkId sink = Logger::addSink(std::make_unique<CallbackSink>("prefab-read-thread", [&](const LogRecord& record) {
        // (a load's own report names the prefab project-relative, without this)
        if (std::string_view(record.text).find("Spare.prefab: Particle System of SpareSparks") != std::string_view::npos) {
            std::lock_guard<std::mutex> lock(mutex);
            onCaller.push_back(std::this_thread::get_id() == caller);
        }
    }, LogSink::Delivery::Inline));
    const OneNodeAStep budget;
    FarDecodes decodes;
    bool changed = false;
    runPass(decodes, [&]() {
        if (changed || !fs::exists(abs(".jasperengine/cooked/scenes/2.jscn"))) return;
        changed = true;
        ParticleMigrationReport::clear();   // (it logs a document's line once)
        dir.write("prefabs/Spare.prefab", sparks + "\n");
        project->refreshAssetDatabase(true);
    });
    Logger::removeSink(sink);
    ASSERT_TRUE(changed) << "Level2 is cooked before the prefabs' bakes";
    EXPECT_FALSE(project->cook().getCookProgress().active);
    {
        std::lock_guard<std::mutex> lock(mutex);
        EXPECT_EQ(onCaller, (std::vector<bool>{false, false})) << "read for the scene, and changed for the bake, on jobs";
    }
    EXPECT_FALSE(fs::exists(abs(".jasperengine/cooked/scenes/2.jscn"))) << "Level2 is stale since its prefab changed";
    runPass(decodes);
    const std::map<std::string, std::string> passed = cooked();
    EXPECT_EQ(scriptBuildFiles(), passed) << "the same files as the script build's cook";
}

// #1602: the build's prefabs are cooked and written as they are baked, not all in the last step
TEST_F(ProjectCookSliceTest, EachPrefabIsWrittenInAStepOfItsOwn) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const auto count = [&]() {
        std::error_code none;
        size_t files = 0;
        for (auto it = fs::directory_iterator(abs(".jasperengine/cooked/prefabs"), none); !none && it != fs::directory_iterator(); it.increment(none)) {
            files += it->path().extension() == ".jpfb" ? 1 : 0;
        }
        return files;
    };
    const OneNodeAStep budget;
    FarDecodes decodes;
    size_t before = 0;
    size_t most = 0;
    runPass(decodes, [&]() {
        const size_t now = count();
        most = std::max(most, now - before);
        before = now;
    });
    EXPECT_GT(count(), 1u);
    EXPECT_EQ(most, 1u);
    const std::map<std::string, std::string> passed = cooked();
    EXPECT_EQ(scriptBuildFiles(), passed) << "the same files as the script build's cook";
}

// #1602: the prefabs only a cooked scene used are unloaded with it, and freed in the steps after it
TEST_F(ProjectCookSliceTest, ThePrefabsOfACookedSceneAreFreedInTheStepsAfterIt) {
    ASSERT_EQ(project->prefabs().getPrefab("prefabs/Spare.prefab"), nullptr) << "only the closed Level2 uses it";
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const OneNodeAStep budget;
    FarDecodes decodes;
    std::vector<size_t> left;   // in the steps from Level2's cook on
    bool loaded = false;
    runPass(decodes, [&]() {
        if (!fs::exists(abs(".jasperengine/cooked/scenes/2.jscn"))) return;
        if (left.empty()) loaded = project->prefabs().getPrefab("prefabs/Spare.prefab") != nullptr;
        left.push_back(project->cook().getCookProgress().prefabsToFree);
    });
    ASSERT_GT(left.size(), 1u);
    EXPECT_FALSE(loaded) << "unloaded with the scene: a load now reads its file";
    EXPECT_GT(left[0], 0u);
    EXPECT_EQ(left[1], left[0] - 1);
    EXPECT_EQ(project->cook().getCookProgress().prefabsToFree, 0u);
    const std::map<std::string, std::string> passed = cooked();
    EXPECT_EQ(scriptBuildFiles(), passed) << "the same files as the script build's cook";
}

// Another scene saved between two steps cooks itself through withAuthoredScene, whose scratch scene
// id's instances go right after: the probe has an id of its own, so its decode goes on
TEST_F(ProjectCookSliceTest, AnotherSceneSavedBetweenStepsLeavesTheDecode) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const OneNodeAStep budget;
    FarDecodes decodes;
    bool saved = false;
    runPass(decodes, [&]() {
        if (saved || !halfWay(decodes)) return;
        saved = true;
        ASSERT_TRUE(project->saveSceneToPath(1, project->getScene(1)->filepath));
    });
    ASSERT_TRUE(saved);
    EXPECT_EQ(decodes.count(100), 1u) << "Level2's decode went on";
    EXPECT_EQ(decodes.count(200), 1u);
    const std::map<std::string, std::string> passed = cooked();
    EXPECT_EQ(scriptBuildFiles(), passed) << "unchanged cooked bytes";
}

// A prefab Level2's decode holds changed between every two steps for a while (a long Inspector drag
// applied to it, a script, a preview): Level2 is dropped once and held at the back of the queue,
// no decode of it starting while the changes go on, and Level3, which does not use it, cooks
// meanwhile; once the changes stop Level2 is decoded once more, with the prefab as they left it
TEST_F(ProjectCookSliceTest, APrefabChangingEveryStepHoldsItsSceneWhileTheOthersCook) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    keepSpareLoaded();
    const OneNodeAStep budget;
    FarDecodes decodes;
    // at least this many steps, and until Level3 is cooked (its file read on a job: a step count
    // alone may pass before the read ends)
    constexpr int changingSteps = 100;
    int changes = 0;
    bool changing = true;
    size_t startsWhileChanging = 0;
    runPass(decodes, [&]() {
        // from once Level2's decode holds Spare, after every step
        if (!changing || (changes == 0 && probeRecords("prefabs/Spare.prefab") == 0)) return;
        changeSpare(++changes);
        if (changes >= changingSteps && exists(".jasperengine/cooked/scenes/3.jscn")) {
            changing = false;
            startsWhileChanging = decodes.count(300);
        }
    });
    ASSERT_FALSE(changing) << "Level3 cooked while Spare kept changing, Level2 held: " << changes << " changes";
    EXPECT_EQ(startsWhileChanging, 1u) << "no decode of Level2 started while Spare kept changing";
    EXPECT_FALSE(project->cook().getCookProgress().active) << "the pass ends once the changes stop";
    EXPECT_EQ(decodes.count(300), 2u) << "Level2 decoded again once, after the changes";
    EXPECT_EQ(decodes.count(100), 1u);
    EXPECT_EQ(decodes.count(200), 1u);
    EXPECT_EQ(probeRecords("prefabs/Spare.prefab"), 0u);
    const std::string passed = text(".jasperengine/cooked/scenes/2.jscn");
    ASSERT_FALSE(passed.empty());
    scriptBuildFiles();
    EXPECT_EQ(text(".jasperengine/cooked/scenes/2.jscn"), passed) << "Level2 with Spare as the last change left it";
}

// While a scene is held (a prefab it uses keeps changing), nothing reads the pass's result: the
// script build (Play of a C++ project, prepareScriptBuild) cooks it at once from the prefab as it is
// then, not from an older decode
TEST_F(ProjectCookSliceTest, WhileASceneIsHeldTheScriptBuildCooksItWithThePrefabAsItIs) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    keepSpareLoaded();
    const std::string unchanged = scriptBuildFiles().at("scenes/2.jscn");
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const OneNodeAStep budget;
    FarDecodes decodes;
    int changes = 0;
    std::string built;
    runPass(decodes, [&]() {
        if (changes == 0 && probeRecords("prefabs/Spare.prefab") == 0) return;
        if (!built.empty()) return;
        changeSpare(++changes);
        if (changes == 40) {
            // held now: the script build, the last change just made
            project->scripts().prepareScriptBuild();
            built = text(".jasperengine/cooked/scenes/2.jscn");
        }
    });
    ASSERT_FALSE(built.empty());
    EXPECT_FALSE(project->cook().getCookProgress().active) << "the script build ends the pass";
    EXPECT_NE(built, unchanged) << "Spare's change is in it";
    EXPECT_EQ(scriptBuildFiles().at("scenes/2.jscn"), built) << "Spare as it is now, nothing older";
}

// The status bar's Cancel (cancelCookPass) while a scene is held ends the pass at once
TEST_F(ProjectCookSliceTest, ACancelWhileASceneIsHeldEndsThePass) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    keepSpareLoaded();
    const OneNodeAStep budget;
    FarDecodes decodes;
    int changes = 0;
    bool cancelled = false;
    runPass(decodes, [&]() {
        if (changes == 0 && probeRecords("prefabs/Spare.prefab") == 0) return;
        if (cancelled) return;
        changeSpare(++changes);
        if (changes == 40) {
            project->cook().cancelCookPass();
            cancelled = true;
        }
    });
    ASSERT_TRUE(cancelled);
    EXPECT_FALSE(project->cook().getCookProgress().active);
    EXPECT_EQ(probeRecords("prefabs/Spare.prefab"), 0u);
    EXPECT_FALSE(exists(".jasperengine/cooked/scenes/2.jscn")) << "Level2 waits for the next pass";
}

namespace {

    // the decode's progress report throws once armed (a decode that fails midway), as in
    // PlayStartupScenesTest's ClosedSceneProbe; the scenes deleted
    struct ThrowingDecodeHost : QueuedEditorHost {
        int throwsLeft = 0;
        std::vector<uint32_t> deleted;
        void reportLoadingProgress(const std::string& status) override {
            if (throwsLeft > 0) {
                throwsLeft--;
                throw std::runtime_error("the decode failed midway");
            }
            QueuedEditorHost::reportLoadingProgress(status);
        }
        void sceneDeleting(uint32_t sceneId) override { deleted.push_back(sceneId); }
    };

}

// A decode that throws half way through a closed scene: its probe's Scene is freed, its instance
// records go, the scene is left uncooked (said), and the pass goes on
TEST_F(ProjectCookSliceTest, ADecodeThatThrowsHalfWayFreesTheProbe) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    ThrowingDecodeHost host;
    HostScope scope(host);
    const OneNodeAStep budget;
    FarDecodes decodes;
    bool armed = false;
    bool checked = false;
    size_t deletedBefore = 0;
    size_t recordsAfterThrow = 0;
    std::vector<uint32_t> probesFreed;
    runPass(decodes, [&]() {
        if (armed && !checked && host.throwsLeft == 0) {
            // right after the step that threw, before another scene's probe comes and goes
            checked = true;
            recordsAfterThrow = probeRecords("prefabs/Enemy.prefab");
            for (size_t i = deletedBefore; i < host.deleted.size(); i++) {
                if (!project->getScene(host.deleted[i])) probesFreed.push_back(host.deleted[i]);
            }
        }
        if (armed || !halfWay(decodes)) return;
        armed = true;
        EXPECT_GT(probeRecords("prefabs/Enemy.prefab"), 0u);
        deletedBefore = host.deleted.size();
        host.throwsLeft = 1;
    });
    ASSERT_TRUE(checked) << "the next node's decode threw";
    EXPECT_EQ(probesFreed.size(), 1u) << "the probe's Scene is freed at the throw";
    EXPECT_EQ(recordsAfterThrow, 0u) << "its instance records go at the throw";
    EXPECT_FALSE(project->cook().getCookProgress().active) << "the pass goes on to its end";
    EXPECT_EQ(decodes.count(200), 0u) << "Level2's decode stopped at the throw";
    EXPECT_FALSE(exists(".jasperengine/cooked/scenes/2.jscn")) << "Level2 left uncooked";
    EXPECT_TRUE(exists(".jasperengine/cooked/scenes/3.jscn")) << "the pass went on to Level3";
}

// The script build's own cook while a scene's decode is half way, and a pass cancelled then: the
// probe goes with its instances
TEST_F(ProjectCookSliceTest, AScriptBuildOrACancelHalfWayDropsTheProbe) {
    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    const OneNodeAStep budget;
    {
        FarDecodes decodes;
        bool built = false;
        runPass(decodes, [&]() {
            if (built || !halfWay(decodes)) return;
            built = true;
            EXPECT_GT(probeRecords("prefabs/Enemy.prefab"), 0u) << "the probe holds Level2's Enemy";
            project->scripts().prepareScriptBuild();
            EXPECT_EQ(probeRecords("prefabs/Enemy.prefab"), 0u) << "the script build's cook drops the probe";
        });
        ASSERT_TRUE(built);
        EXPECT_TRUE(exists(".jasperengine/cooked/scenes/2.jscn"));
    }
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    {
        FarDecodes decodes;
        bool cancelled = false;
        runPass(decodes, [&]() {
            if (cancelled || !halfWay(decodes)) return;
            cancelled = true;
            project->cook().cancelCookPass();
        });
        ASSERT_TRUE(cancelled);
        EXPECT_FALSE(project->cook().getCookProgress().active);
        EXPECT_EQ(probeRecords("prefabs/Enemy.prefab"), 0u) << "a cancel drops the probe";
        EXPECT_FALSE(exists(".jasperengine/cooked/scenes/2.jscn")) << "Level2 waits for the next pass";
    }
}

namespace {

    // #1489: a script build with the project watched, as in the editor. Main Scene is open
    class ScriptBuildCookTest : public ProjectCookPassTest {
    protected:
        void SetUp() override {
            ProjectCookPassTest::SetUp();
            if (HasFatalFailure()) return;
            for (SceneProject& scene : project->getScenes()) {
                if (scene.scene) open.push_back(scene.id);
            }
            ASSERT_EQ(open, std::vector<uint32_t>{1});
        }
        void TearDown() override {
            HotReloadService::get().stopWatching();
            ProjectCookPassTest::TearDown();
        }
        void watch() {
            HotReloadService::get().startWatching(*project);
            ASSERT_TRUE(FileWatchService::get().isAttached());
            settle();
        }
        // a frame, with every change on disk so far in the watcher's journal
        void settle() {
            ASSERT_TRUE(FileWatchService::get().flush(std::chrono::milliseconds(5000)));
            FileWatchService::get().pump(0.0);
        }
        // whether a script build cooks the open scene: its cooked file, marked, is written again
        bool cooks() {
            settle();
            const std::string file = ".jasperengine/cooked/scenes/1.jscn";
            const std::string marked = text(file) + "marked";
            dir.write(file, marked);
            project->scripts().prepareScriptBuild();
            return text(file) != marked;
        }
        // script builds until nothing is left to cook: the first writes the project's CMakeLists.txt,
        // and a change may reach the editor's prefabs and asset database a frame after the file list
        void warm() {
            project->scripts().prepareScriptBuild();
            for (int i = 0; i < 5; i++) {
                if (!cooks()) return;
            }
            FAIL() << "a script build with nothing changed still cooks the open scene";
        }

        std::vector<uint32_t> open;
    };

}

// Every script build cooked every open scene from its file, 0.9 s for 2000 GameObjects
TEST_F(ScriptBuildCookTest, AnOpenSceneWithNothingChangedIsNotCookedAgain) {
    watch();
    EXPECT_TRUE(cooks()) << "the session's first script build cooks it";
    warm();
    // a C++ source, what a person edits between two builds, and the scene's own unsaved edits, which
    // are in no cook
    dir.write("cpp/CppBullet.cpp", dir.read("cpp/CppBullet.cpp") + "// edited\n");
    EXPECT_FALSE(cooks()) << "a C++ source is compiled, not cooked";
    project->getScene(1)->isModified = true;
    EXPECT_FALSE(cooks()) << "an unsaved edit of the scene";
    project->getScene(1)->isModified = false;
    std::error_code ec;
    fs::remove(abs(".jasperengine/cooked/scenes/1.jscn"), ec);
    project->scripts().prepareScriptBuild();
    EXPECT_TRUE(exists(".jasperengine/cooked/scenes/1.jscn")) << "a cooked file that is gone is made again";
}

TEST_F(ScriptBuildCookTest, AChangeOfWhatTheCookReadsCooksTheOpenSceneAgain) {
    watch();
    const std::vector<std::pair<const char*, std::function<void()>>> changes = {
        {"the scene's file", [&]() { dir.write("Main Scene.scene", dir.read("Main Scene.scene") + "# edited\n"); }},
        {"a prefab's file", [&]() { dir.write("prefabs/Wheel.prefab", dir.read("prefabs/Wheel.prefab") + "# edited\n"); }},
        {"a prefab's unsaved edit", [&]() { project->prefabs().loadPrefabAsset("prefabs/Enemy.prefab")->isModified = true; }},
        {"a script's header", [&]() { dir.write("cpp/CppBullet.h", dir.read("cpp/CppBullet.h") + "// edited\n"); }},
        {"a Lua script", [&]() { dir.write("scripts/Enemy.lua", dir.read("scripts/Enemy.lua") + "-- edited\n"); }},
        {"a new asset", [&]() { dir.write("assets/new.material", "alphaMode: ALPHA_OPAQUE\n"); }},
        {"a removed asset", [&]() { fs::remove(abs("assets/new.material")); }},
        {"an unsaved project setting", [&]() { project->settings().setVSyncEnabled(!project->settings().isVSyncEnabled()); }},
    };
    for (const auto& [what, change] : changes) {
        SCOPED_TRACE(what);
        warm();
        if (HasFatalFailure()) return;
        change();
        EXPECT_TRUE(cooks());
    }
}

// What the cook read is as it was, but the cook pass after a Play wrote the file meanwhile, from
// something else
TEST_F(ScriptBuildCookTest, AFileAnotherCookWroteIsMadeAgain) {
    watch();
    // (a setting no generated file has: VSync's is in the project's CMakeLists.txt)
    const auto passWithAnotherSetting = [&](const std::string& missing) {
        const AssetStrippingSettings before = project->settings().getAssetStripping();
        AssetStrippingSettings other = before;
        other.exclude.push_back("nothing.png");
        project->settings().setAssetStripping(other);
        fs::remove(abs(missing));
        project->cook().markGeneratedSourcesDirty();
        project->cook().updateGeneratedSources();
        finishPass();
        EXPECT_TRUE(exists(missing));
        project->settings().setAssetStripping(before);
    };
    warm();
    if (HasFatalFailure()) return;
    passWithAnotherSetting(".jasperengine/cooked/scenes/1.jscn");
    EXPECT_TRUE(cooks()) << "the open scene";

    // a closed scene's cook writes the build's prefabs, and leaves the open scene's file
    warm();
    if (HasFatalFailure()) return;
    passWithAnotherSetting(".jasperengine/cooked/scenes/2.jscn");
    std::string prefab;
    for (const auto& [file, bytes] : cooked()) {
        if (file.rfind("prefabs/", 0) == 0) prefab = ".jasperengine/cooked/" + file;
    }
    ASSERT_FALSE(prefab.empty());
    const std::string bytes = text(prefab);
    dir.write(prefab, bytes + "marked");
    EXPECT_FALSE(cooks()) << "the open scene's file is the script build's";
    EXPECT_EQ(text(prefab), bytes);
    // and once: the next one leaves them
    dir.write(prefab, bytes + "marked");
    EXPECT_FALSE(cooks());
    EXPECT_NE(text(prefab), bytes);
}

// What nothing vouches for is cooked every time, as before: no watcher, or a folder the file list
// leaves out and a scene may still name
TEST_F(ScriptBuildCookTest, WithoutAFileListThatVouchesEveryScriptBuildCooks) {
    for (int i = 0; i < 3; i++) {
        const std::string file = ".jasperengine/cooked/scenes/1.jscn";
        project->scripts().prepareScriptBuild();
        const std::string cooked = text(file);
        dir.write(file, cooked + "marked");
        project->scripts().prepareScriptBuild();
        EXPECT_EQ(text(file), cooked) << "no watcher";
    }
    watch();
    warm();
    project->settings().setExcludedFolders({"docs"});
    for (int i = 0; i < 3; i++) EXPECT_TRUE(cooks()) << "an Excluded Folder";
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
    project->prefabs().setStandalonePrefabs({"prefabs/Apple.prefab"});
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
    project->prefabs().setStandalonePrefabs({});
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
            // what a project switch has done by the time the host hears of it
            std::function<void()> onSwitch;
            void prepareForProjectSwitch() override {
                if (onSwitch) onSwitch();
            }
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
            const auto deadline = hangDeadline();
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

        // the background save of `id`, until it ends (true when it ended and succeeded)
        bool saveInTheBackground(uint32_t id) {
            auto result = std::make_shared<std::pair<bool, bool>>(false, false);
            project->saveSceneToPathAsync(id, project->getScene(id)->filepath, [result](bool success) { *result = {true, success}; });
            return host.runUntil(result->first, HANG_SECONDS) && result->second;
        }

        // the cook pass's steps until it ends (bounded), as the frames run it
        void runCookPass() {
            const auto deadline = hangDeadline();
            do {
                project->cook().updateGeneratedSources();
                std::this_thread::yield();
            } while (project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline);
        }

        // Main Scene saved in the background with its first GameObject named `savedName`, its cook left
        // to the pass; `expected`: the cooked bytes of what the save wrote (a synchronous save's)
        void saveNamed(const char* savedName, uint32_t& id, std::string& expected) {
            SceneProject* saved = mainScene();
            ASSERT_NE(saved, nullptr);
            ASSERT_NE(saved->scene, nullptr);
            ASSERT_FALSE(saved->entities.empty());
            id = saved->id;
            saved->scene->setEntityName(saved->entities.front(), savedName);
            ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
            expected = text(cookedScene(id));
            ASSERT_NE(expected.find(savedName), std::string::npos);
            saved->isModified = true;
            ASSERT_TRUE(saveInTheBackground(id));
            ASSERT_FALSE(exists(cookedScene(id)));
        }

        // an edit of the same GameObject, not saved
        void rename(uint32_t id, const char* name) {
            SceneProject* edited = project->getScene(id);
            edited->scene->setEntityName(edited->entities.front(), name);
            edited->isModified = true;
        }

        size_t enemyRecords(uint32_t sceneId) const {
            const Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
            if (!enemy) return 0;
            const auto records = enemy->instances.find(sceneId);
            return records != enemy->instances.end() ? records->second.size() : 0;
        }

        static std::string cookedScene(uint32_t id) { return ".jasperengine/cooked/scenes/" + std::to_string(id) + ".jscn"; }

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
    ASSERT_NE(project->prefabs().getPrefab("prefabs/Enemy.prefab"), nullptr) << "the saved scene holds an Enemy";
    EXPECT_GT(saveWhileInstantiating(mainId, other), 0);
    // (its cook is the pass's, #1431)
    runCookPass();
    EXPECT_TRUE(exists(cookedScene(mainId)));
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
    runCookPass();
    EXPECT_TRUE(exists(cookedScene(other)));
}

// A scene's encode looks its GameObjects' prefabs up once, for all of them (#1456): the answers are the
// ones each would get, with a nested prefab, a variant, whose root is its base's root too (and whose
// file comes after its base's), a GameObject added to an instance, and one of no prefab
TEST_F(SceneSaveWhileEditingTest, TheScenesPrefabLookupAnswersAsEachGameObjectsDoes) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->prefabs().createPrefabVariantAsset("prefabs/Enemy.prefab", "prefabs/Raider.prefab"));
    std::vector<Entity> roots;
    for (const char* prefab : {"prefabs/Enemy.prefab", "prefabs/Raider.prefab", "prefabs/Wheel.prefab"}) {
        ImportPrefabCmd instantiate(project.get(), id, prefab, NULL_ENTITY, false);
        instantiate.setQuiet(true);
        ASSERT_TRUE(instantiate.execute()) << prefab;
    }
    for (Entity entity : saved->entities) {
        if (project->prefabs().findPrefabPathFor(id, entity) == "prefabs/Raider.prefab") roots.push_back(entity);
    }
    ASSERT_FALSE(roots.empty()) << "the variant's instance";
    for (Entity parent : {roots.front(), Entity(NULL_ENTITY)}) {
        CreateEntityCmd create(project.get(), id, "Added", EntityCreationType::EMPTY, parent);
        ASSERT_TRUE(create.execute());
    }

    const std::unordered_map<Entity, fs::path> paths = project->prefabs().getPrefabPathsForScene(id);
    size_t inPrefabs = 0;
    for (Entity entity : saved->entities) {
        const fs::path each = project->prefabs().findPrefabPathFor(id, entity);
        const auto found = paths.find(entity);
        EXPECT_EQ(found != paths.end() ? found->second : fs::path(), each) << saved->scene->getEntityName(entity);
        inPrefabs += each.empty() ? 0 : 1;
    }
    EXPECT_GT(inPrefabs, 0u);
    EXPECT_LT(inPrefabs, saved->entities.size());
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
    ASSERT_TRUE(host.runUntil(result->first, HANG_SECONDS)) << "the save ended";
    EXPECT_TRUE(result->second);
    EXPECT_EQ(text("Main Scene.scene"), before) << "the file holds the scene as the save found it, without the later Enemy";
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
}

namespace {

    MeshComponent savedCube(Scene& scene) {
        MeshComponent mesh;
        scene.getSystem<MeshSystem>()->createBox(mesh, 1, 1, 1, 1);
        return mesh;
    }

}

// #1456: the worker makes the nodes of the GameObjects of plain values, from copies: edits of those
// GameObjects while it does are the next save's (under ThreadSanitizer: it reads nothing of the scene)
TEST_F(SceneSaveWhileEditingTest, EditsOfPlainGameObjectsWhileTheSaveRunsAreNotInTheFile) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    std::vector<Entity> plain;
    for (int i = 0; i < 2000; i++) {
        plain.push_back(saved->scene->createUserEntity());
        saved->scene->setEntityName(plain.back(), "Plain" + std::to_string(i));
        saved->scene->addComponent<Transform>(plain.back(), Transform());
        // (a cube with every second one, a Model with every fourth)
        if (i % 2 == 0) saved->scene->addComponent<MeshComponent>(plain.back(), savedCube(*saved->scene));
        if (i % 4 == 0) saved->scene->addComponent<ModelComponent>(plain.back(), ModelComponent());
        saved->entities.push_back(plain.back());
    }
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    const std::string before = text("Main Scene.scene");

    HostScope scope(host);
    auto result = std::make_shared<std::pair<bool, bool>>(false, false);
    project->saveSceneToPathAsync(id, saved->filepath, [result](bool success) { *result = {true, success}; });
    const auto deadline = hangDeadline();
    int rounds = 0;
    while (!result->first && std::chrono::steady_clock::now() < deadline) {
        rounds++;
        for (const Entity entity : plain) {
            saved->scene->getComponent<Transform>(entity).position = Vector3(static_cast<float>(rounds), 0, 0);
            saved->scene->setEntityName(entity, "Edited" + std::to_string(rounds));
            saved->scene->setEntityTag(entity, "Edited");
            if (MeshComponent* mesh = saved->scene->findComponent<MeshComponent>(entity)) {
                mesh->submeshes[0].material.metallicFactor = static_cast<float>(rounds % 100) / 100.0f;
                mesh->submeshes[0].material.baseColorTexture.setPath("textures/edited" + std::to_string(rounds) + ".png");
                saved->scene->getSystem<MeshSystem>()->createBox(*mesh, 1.0f + static_cast<float>(rounds), 1, 1, 1);
            }
            if (ModelComponent* model = saved->scene->findComponent<ModelComponent>(entity)) {
                model->filename = "models/edited" + std::to_string(rounds) + ".glb";
            }
        }
        host.processMainThreadTasks();
    }
    ASSERT_TRUE(result->first) << "the save ended";
    EXPECT_TRUE(result->second);
    EXPECT_GT(rounds, 0);
    EXPECT_TRUE(text("Main Scene.scene") == before);
}

// #1630: a file another program changed without a trace in its size and time (within the tick of the
// editor's own write) is not read as the save starts, so the save is not refused yet: the worker
// reads it before it writes, and leaves it. The scene stays unsaved, and the next save is refused at once
TEST_F(SceneSaveWhileEditingTest, AFileChangedWithoutATraceIsNotWrittenOver) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    HostScope scope(host);
    const auto save = [&]() {
        auto result = std::make_shared<std::pair<bool, bool>>(false, false);
        project->saveScene(id, [result](bool success) { *result = {true, success}; });
        return result;
    };
    const auto first = save();
    ASSERT_TRUE(host.runUntil(first->first, HANG_SECONDS));
    ASSERT_TRUE(first->second);

    const fs::path file = dir.path() / "Main Scene.scene";
    std::string others = text("Main Scene.scene");
    const size_t name = others.find("Main Scene");
    ASSERT_NE(name, std::string::npos);
    others[name] = 'm';
    const auto time = fs::last_write_time(file);
    {
        std::ofstream out(file, std::ios::binary);
        out << others;
    }
    fs::last_write_time(file, time);
    ASSERT_EQ(text("Main Scene.scene"), others);

    saved = project->getScene(id);
    saved->isModified = true;
    const uint64_t refused = project->getRefusedChangedSaves();
    const auto second = save();
    EXPECT_FALSE(second->first) << "not read on the main thread";
    ASSERT_TRUE(host.runUntil(second->first, HANG_SECONDS)) << "the save ended";
    EXPECT_FALSE(second->second);
    EXPECT_EQ(text("Main Scene.scene"), others) << "the other program's file is left";
    EXPECT_EQ(project->getRefusedChangedSaves(), refused + 1);
    EXPECT_TRUE(HotReloadService::get().hasExternalChange(id)) << "the Scene view's bar asks";
    EXPECT_TRUE(project->getScene(id)->isModified);
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
    EXPECT_TRUE(host.alerts.empty());

    const auto third = save();
    EXPECT_TRUE(third->first && !third->second) << "refused at once";
    EXPECT_EQ(text("Main Scene.scene"), others);
    // Keep Mine
    project->keepSceneFile(id);
    const auto fourth = save();
    ASSERT_TRUE(host.runUntil(fourth->first, HANG_SECONDS));
    EXPECT_TRUE(fourth->second);
    EXPECT_NE(text("Main Scene.scene"), others);
}

// ...and one it changes while the save waits for the disk, or writes the new file beside it, is left
// too; other line endings are no change
TEST_F(SceneSaveWhileEditingTest, AFileChangedWhileTheSaveWaitsForTheDiskIsNotWrittenOver) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    const std::string own = text("Main Scene.scene");
    HostScope scope(host);
    const auto saveAsTheFileBecomes = [&](const std::string& bytes) {
        std::promise<void> release;
        std::shared_future<void> released = release.get_future().share();
        auto earlier = jobs::system().ioWriteChannel().submit([released]() { released.wait(); });
        auto result = std::make_shared<std::pair<bool, bool>>(false, false);
        project->saveSceneToPathAsync(id, project->getScene(id)->filepath, [result](bool success) { *result = {true, success}; });
        dir.write("Main Scene.scene", bytes);
        release.set_value();
        earlier.wait();
        EXPECT_TRUE(host.runUntil(result->first, HANG_SECONDS)) << "the save ended";
        return result->second;
    };
    std::string crlf;
    for (const char c : own) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    EXPECT_TRUE(saveAsTheFileBecomes(crlf));
    EXPECT_EQ(text("Main Scene.scene"), crlf) << "the same scene, with the line endings the file has";
    const std::string others = own + "# another program's\n";
    EXPECT_FALSE(saveAsTheFileBecomes(others));
    EXPECT_EQ(text("Main Scene.scene"), others);
    EXPECT_TRUE(HotReloadService::get().hasExternalChange(id));

    project->keepSceneFile(id);
    const std::string later = own + "# another program's, later\n";
    std::atomic<bool> changed{false};
    io::setAtomicFileFaultInjector([&](std::string_view step, const fs::path& path) -> std::error_code {
        if (step == "sync" && path.filename().string().find("Main Scene.scene") != std::string::npos && !changed.exchange(true)) {
            dir.write("Main Scene.scene", later);
        }
        return {};
    });
    const uint64_t refused = project->getRefusedChangedSaves();
    EXPECT_FALSE(saveAsTheFileBecomes(others));
    EXPECT_TRUE(changed.exchange(false)) << "the new file was being written";
    EXPECT_EQ(text("Main Scene.scene"), later);
    EXPECT_EQ(project->getRefusedChangedSaves(), refused + 1);
    // the same for a save that runs whole on the main thread
    dir.write("Main Scene.scene", others);
    project->keepSceneFile(id);
    EXPECT_FALSE(project->saveSceneToPath(id, project->getScene(id)->filepath));
    io::setAtomicFileFaultInjector(nullptr);
    EXPECT_TRUE(changed);
    EXPECT_EQ(text("Main Scene.scene"), later);
    EXPECT_EQ(project->getRefusedChangedSaves(), refused + 2);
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
    ASSERT_TRUE(host.runUntil(result->first, HANG_SECONDS)) << "the save ended";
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
    Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
    ASSERT_NE(enemy, nullptr);
    enemy->isModified = true;
    saved->isModified = true;

    HostScope scope(host);
    host.throwsLeft = 1;
    auto failed = std::make_shared<std::pair<bool, bool>>(false, true);
    EXPECT_NO_THROW(project->saveSceneToPathAsync(id, saved->filepath, [failed](bool success) { *failed = {true, success}; }));
    host.throwsLeft = 0;
    ASSERT_TRUE(host.runUntil(failed->first, HANG_SECONDS)) << "the save ended";
    EXPECT_FALSE(failed->second);
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
    EXPECT_TRUE(project->getScene(id)->isModified);
    EXPECT_EQ(text("Main Scene.scene"), before);
    ASSERT_EQ(host.alerts.size(), 1u);
    EXPECT_NE(host.alerts[0].find("a step of the save failed"), std::string::npos) << host.alerts[0];

    auto again = std::make_shared<std::pair<bool, bool>>(false, false);
    project->saveSceneToPathAsync(id, saved->filepath, [again](bool success) { *again = {true, success}; });
    ASSERT_TRUE(host.runUntil(again->first, HANG_SECONDS)) << "the next save ended";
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
    ASSERT_TRUE(host.runUntil(result->first, HANG_SECONDS)) << "the save ended";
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
    ASSERT_TRUE(host.runUntil(written->first, HANG_SECONDS)) << "the save ended";
    EXPECT_TRUE(written->second);
    EXPECT_FALSE(project->hasSceneUnsavedChanges(id)) << "after its file is written";

    // a write that fails: the file is read only
    saved->isModified = true;
    const fs::path file = abs("Main Scene.scene");
    const fs::perms permissions = fs::status(file).permissions();
    fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    auto failed = std::make_shared<std::pair<bool, bool>>(false, true);
    project->saveSceneToPathAsync(id, saved->filepath, [failed](bool success) { *failed = {true, success}; });
    const bool ended = host.runUntil(failed->first, HANG_SECONDS);
    fs::permissions(file, permissions, fs::perm_options::replace);
    ASSERT_TRUE(ended) << "the failed save ended";
    EXPECT_FALSE(failed->second);
    EXPECT_TRUE(project->hasSceneUnsavedChanges(id)) << "after its write failed";
    EXPECT_EQ(project->getScene(id)->playState, ScenePlayState::STOPPED);
}

// #1431: a background save's end cooked the scene and the build's prefabs for the project's build
// in that one frame (1.3 s for 5000 GameObjects and 200 nested prefab instances). It removes the
// scene's cooked file now, and the cook pass makes it again over the next steps, with the bytes a
// save_scene (the synchronous save) writes. A script build right after the save (Play's C++ build,
// compile_scripts) cooks the saved scene itself. The file's hash and its references for the asset
// index are worked out by the worker too, after its write
TEST_F(SceneSaveWhileEditingTest, ABackgroundSaveLeavesItsCookToThePassWhichWritesWhatASaveNowWrites) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    ASSERT_FALSE(saved->entities.empty());
    const uint32_t id = saved->id;
    const Entity renamed = saved->entities.front();
    // every scene cooked, the build's files there
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    runCookPass();
    ASSERT_TRUE(exists(cookedScene(id)));

    project->getAssetIndex().waitUntilReady();

    HostScope scope(host);
    saved->scene->setEntityName(renamed, "Named before the save");
    saved->isModified = true;
    ASSERT_TRUE(saveInTheBackground(id));
    ASSERT_NE(text("Main Scene.scene").find("Named before the save"), std::string::npos);
    // its worker read the file's references for the asset index: those a read now gives
    AssetDatabase::AssetInfo info;
    ASSERT_TRUE(project->getAssetDatabase().getInfo(fs::path("Main Scene.scene"), info));
    const std::vector<DepEdge> indexed = project->getAssetIndex().fileEdgesOf(info.guid);
    EXPECT_FALSE(indexed.empty()) << "the scene's prefabs and scripts";
    project->getAssetIndex().updateReferrer("Main Scene.scene");
    EXPECT_EQ(project->getAssetIndex().fileEdgesOf(info.guid), indexed);
    EXPECT_FALSE(exists(cookedScene(id))) << "the save's end leaves the cook to the pass, and no stale cooked scene";
    runCookPass();
    EXPECT_FALSE(project->cook().getCookProgress().active);
    const std::map<std::string, std::string> passed = cooked();
    ASSERT_TRUE(passed.count("scenes/" + std::to_string(id) + ".jscn")) << "the pass cooked it";
    EXPECT_NE(passed.at("scenes/" + std::to_string(id) + ".jscn").find("Named before the save"), std::string::npos);
    ASSERT_TRUE(passed.count("game.json"));

    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    EXPECT_EQ(cooked(), passed) << "the files save_scene writes";

    saved->scene->setEntityName(renamed, "Named before the next save");
    saved->isModified = true;
    ASSERT_TRUE(saveInTheBackground(id));
    EXPECT_FALSE(exists(cookedScene(id)));
    project->scripts().prepareScriptBuild();
    ASSERT_TRUE(exists(cookedScene(id))) << "the script build cooks what it needs";
    EXPECT_NE(text(cookedScene(id)).find("Named before the next save"), std::string::npos) << "the saved scene";
    EXPECT_FALSE(project->cook().getCookProgress().active);
}

// A quit or a project switch before the pass reached the scene a background save left it: the end of
// the session cooks it, as the project's own build reads it
TEST_F(SceneSaveWhileEditingTest, TheSessionsEndCooksWhatABackgroundSaveLeftToThePass) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    ASSERT_FALSE(saved->entities.empty());
    const uint32_t id = saved->id;
    HostScope scope(host);
    saved->scene->setEntityName(saved->entities.front(), "Named before the quit");
    saved->isModified = true;
    ASSERT_TRUE(saveInTheBackground(id));
    ASSERT_FALSE(exists(cookedScene(id)));
    project->endProjectSession();
    ASSERT_TRUE(exists(cookedScene(id))) << "cooked as the session ended";
    EXPECT_NE(text(cookedScene(id)).find("Named before the quit"), std::string::npos);
}

// #1491: another project opened in the same editor ends the session too. The old project gets the cooks its
// saves left and those a discarded prefab change went into, under its lock
TEST_F(SceneSaveWhileEditingTest, AnotherProjectOpeningCooksWhatTheOldOneIsOwed) {
    jasperengine::test::TempDir other;
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", other.path(),
             fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    HostScope scope(host);
    project->setSkipProjectLock(false);
    ASSERT_TRUE(project->loadProject(dir.path(), false)) << "with its lock from here on";
    const fs::path lock = project->getProjectLockPath();
    ASSERT_TRUE(fs::exists(lock));
    uint32_t id = 0;
    std::string expected;
    ASSERT_NO_FATAL_FAILURE(saveNamed("Saved name", id, expected));
    Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
    ASSERT_NE(enemy, nullptr);
    ASSERT_NE(enemy->registry, nullptr);
    enemy->registry->getComponent<Transform>(enemy->root).scale = Vector3(7, 7, 7);
    enemy->isModified = true;
    rename(id, "Discarded name");

    // another editor has it: the load is refused, and the open project is as it was
    {
        Project holder;
        ASSERT_TRUE(holder.loadProject(other.path(), false));
        EXPECT_FALSE(project->loadProject(other.path(), false));
        EXPECT_TRUE(project->wasProjectLocked());
        EXPECT_TRUE(project->holdsProjectLock());
        EXPECT_FALSE(exists(cookedScene(id))) << "nothing ended";
        EXPECT_TRUE(project->getScene(id)->isModified);
        EXPECT_TRUE(enemy->isModified);
        closeProject(holder);
    }

    bool heard = false;
    host.onSwitch = [&]() {
        heard = true;
        EXPECT_TRUE(exists(cookedScene(id))) << "cooked before the old project goes";
        EXPECT_TRUE(fs::exists(lock)) << "still locked while it is written";
    };
    ASSERT_TRUE(project->loadProject(other.path(), false));
    host.onSwitch = nullptr;
    EXPECT_TRUE(heard);
    ASSERT_TRUE(exists(cookedScene(id)));
    EXPECT_EQ(text(cookedScene(id)), expected) << "the saved file's cook, with the prefab as saved";
    EXPECT_FALSE(fs::exists(lock)) << "a clean end leaves no editor.lock";
    EXPECT_TRUE(project->holdsProjectLock());
    EXPECT_EQ(project->getProjectLockPath().parent_path().parent_path().parent_path(), other.path());
}

// ...and so does the same project opened again, which keeps its lock
TEST_F(SceneSaveWhileEditingTest, TheSameProjectOpenedAgainCooksWhatASaveLeft) {
    HostScope scope(host);
    project->setSkipProjectLock(false);
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    uint32_t id = 0;
    std::string expected;
    ASSERT_NO_FATAL_FAILURE(saveNamed("Saved name", id, expected));
    rename(id, "Discarded name");
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    ASSERT_TRUE(exists(cookedScene(id)));
    EXPECT_EQ(text(cookedScene(id)), expected) << "the saved file's cook";
    EXPECT_TRUE(project->holdsProjectLock());
}

// A project whose load stopped halfway has no session to end: opening another one leaves its files, and the
// backups of what was open before, as they are
TEST_F(SceneSaveWhileEditingTest, AProjectThatFailedToLoadKeepsItsBackups) {
    jasperengine::test::TempDir other;
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", other.path(),
             fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    HostScope scope(host);
    ASSERT_TRUE(SceneBackups::write(dir.path(), BackupKind::Untitled, {}, 77, "unsaved\n", "", 1));
    YAML::Node file = YAML::LoadFile((dir.path() / "project.yaml").string());
    file["name"] = std::vector<std::string>{"not", "a", "name"};
    std::ofstream(dir.path() / "project.yaml", std::ios::binary) << YAML::Dump(file);
    ASSERT_FALSE(project->loadProject(dir.path(), false));
    EXPECT_EQ(project->getProjectPath(), dir.path()) << "it stopped after the switch";
    ASSERT_TRUE(project->loadProject(other.path(), false));
    EXPECT_EQ(SceneBackups::removeWrittenByThisRun(dir.path()), 1u) << "still there";
}

// Ctrl+S, then another edit before the pass reached the scene: the pass cooks what the save wrote.
// The edit is not saved yet, and a quit may discard it
TEST_F(SceneSaveWhileEditingTest, AnEditAfterABackgroundSaveIsNotInThePassesCook) {
    HostScope scope(host);
    uint32_t id = 0;
    std::string expected;
    ASSERT_NO_FATAL_FAILURE(saveNamed("Saved name", id, expected));
    rename(id, "Discarded name");
    const OneNodeAStep budget;
    runCookPass();
    ASSERT_TRUE(exists(cookedScene(id)));
    EXPECT_EQ(text(cookedScene(id)).find("Discarded name"), std::string::npos) << "the unsaved edit";
    EXPECT_EQ(text(cookedScene(id)), expected) << "the saved file's cook";
    EXPECT_EQ(project->cook().getCookProgress().longestLoadedMs, 0.0) << "no step made the scene's text";
    EXPECT_EQ(project->cook().getCookProgress().mostNodesInAStep, 1u) << "an open scene is cut into steps too";
    EXPECT_TRUE(project->getScene(id)->isModified) << "the edit is still there to save";

    // cooked, so nothing of the save is left for the session's end
    fs::remove(abs(cookedScene(id)));
    project->endProjectSession();
    EXPECT_FALSE(exists(cookedScene(id)));
}

// ...and so does the session's end (a quit with Don't Save), whose decode leaves the open scene the
// records of its prefab instances
TEST_F(SceneSaveWhileEditingTest, AnEditAfterABackgroundSaveIsNotInTheSessionEndsCook) {
    HostScope scope(host);
    uint32_t id = 0;
    std::string expected;
    ASSERT_NO_FATAL_FAILURE(saveNamed("Saved name", id, expected));
    rename(id, "Discarded name");
    const size_t records = enemyRecords(id);
    ASSERT_GT(records, 0u) << "Main Scene holds an Enemy";
    project->endProjectSession();
    ASSERT_TRUE(exists(cookedScene(id)));
    EXPECT_EQ(text(cookedScene(id)).find("Discarded name"), std::string::npos) << "the unsaved edit";
    EXPECT_EQ(text(cookedScene(id)), expected) << "the saved file's cook";
    EXPECT_EQ(enemyRecords(id), records) << "the open scene's";
}

// A scene saved in the background and closed before the pass reached it is cooked at the session's end
TEST_F(SceneSaveWhileEditingTest, TheSessionsEndCooksASceneClosedAfterItsBackgroundSave) {
    HostScope scope(host);
    uint32_t id = 0;
    std::string expected;
    ASSERT_NO_FATAL_FAILURE(saveNamed("Saved name", id, expected));
    project->closeScene(id, true);
    ASSERT_NE(project->getScene(id), nullptr) << "a scene of the build stays, closed";
    ASSERT_EQ(project->getScene(id)->scene, nullptr);
    project->endProjectSession();
    ASSERT_TRUE(exists(cookedScene(id)));
    EXPECT_EQ(text(cookedScene(id)), expected);
}

// #1457: the project's own IDE build reads the cooked files, so they hold what is saved: an edit not saved
// and then discarded (the scene closed, a quit with Don't Save) is in none of them, whichever cook ran
TEST_F(SceneSaveWhileEditingTest, ADiscardedEditIsNotInTheScriptBuildsCook) {
    HostScope scope(host);
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    const std::string expected = text(cookedScene(id));
    ASSERT_FALSE(expected.empty());
    rename(id, "Discarded name");
    project->scripts().prepareScriptBuild();
    project->closeScene(id, true);
    ASSERT_EQ(project->getScene(id)->scene, nullptr);
    runCookPass();
    project->endProjectSession();
    EXPECT_EQ(text(cookedScene(id)).find("Discarded name"), std::string::npos);
    EXPECT_EQ(text(cookedScene(id)), expected) << "the saved file's cook";
}

TEST_F(SceneSaveWhileEditingTest, ADiscardedEditIsNotInThePassesCook) {
    HostScope scope(host);
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    const std::string expected = text(cookedScene(id));
    ASSERT_FALSE(expected.empty());
    rename(id, "Discarded name");
    // (a prefab's save clears the cooks of the scenes that use it, and marks the sources)
    fs::remove(abs(cookedScene(id)));
    project->cook().markGeneratedSourcesDirty();
    runCookPass();
    project->closeScene(id, true);
    project->endProjectSession();
    EXPECT_EQ(text(cookedScene(id)).find("Discarded name"), std::string::npos);
    EXPECT_EQ(text(cookedScene(id)), expected) << "the saved file's cook";
}

// #1457: a prefab's unsaved change is in what the script build cooked (Play shows it so). The session's end
// discards it, and the cooked files are those of the saved prefab again: the project's own IDE build reads them
TEST_F(SceneSaveWhileEditingTest, TheSessionsEndCooksADiscardedPrefabChangeAsSaved) {
    HostScope scope(host);
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    project->scripts().prepareScriptBuild();
    const std::map<std::string, std::string> expected = cooked();
    ASSERT_TRUE(expected.count("scenes/" + std::to_string(id) + ".jscn"));
    // an override applied to the prefab, its file not saved
    Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
    ASSERT_NE(enemy, nullptr);
    ASSERT_NE(enemy->registry, nullptr);
    ASSERT_NE(enemy->root, NULL_ENTITY);
    enemy->registry->getComponent<Transform>(enemy->root).scale = Vector3(7, 7, 7);
    enemy->isModified = true;
    project->scripts().prepareScriptBuild();
    ASSERT_FALSE(cooked() == expected) << "the change is in the script build's cook";
    project->endProjectSession();
    const std::map<std::string, std::string> after = cooked();
    ASSERT_EQ(after.size(), expected.size());
    for (const auto& [file, bytes] : expected) EXPECT_TRUE(after.at(file) == bytes) << file << " holds the prefab's unsaved change";
}

// The same when the pass ends between two prefabs (#1602, each is written in its own step): Enemy, which nests
// Wheel, was written with Wheel's unsaved change, and Wheel was not
TEST_F(SceneSaveWhileEditingTest, TheSessionsEndCooksADiscardedNestedPrefabChangeAsSaved) {
    HostScope scope(host);
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    project->scripts().prepareScriptBuild();
    const std::map<std::string, std::string> expected = cooked();
    const std::string enemy = "prefabs/e0e0e0e0e0e0e0e0e0e0e0e0e0e00001.jpfb";
    const std::string wheel = "prefabs/f0f0f0f0f0f0f0f0f0f0f0f0f0f00002.jpfb";
    ASSERT_TRUE(expected.count(enemy) && expected.count(wheel));

    std::error_code ec;
    fs::remove_all(abs(".jasperengine/cooked"), ec);
    project->cook().markGeneratedSourcesDirty();
    const OneNodeAStep budget;
    bool changed = false;
    const auto deadline = hangDeadline();
    do {
        project->cook().updateGeneratedSources();
        std::this_thread::yield();
        if (!changed && fs::exists(abs(cookedScene(id)))) {
            changed = true;
            Prefab* asset = project->prefabs().getPrefab("prefabs/Wheel.prefab");
            ASSERT_NE(asset, nullptr);
            ASSERT_NE(asset->registry, nullptr);
            ASSERT_NE(asset->root, NULL_ENTITY);
            asset->registry->getComponent<Transform>(asset->root).scale = Vector3(7, 7, 7);
            asset->isModified = true;
        }
    } while (!fs::exists(abs(".jasperengine/cooked/" + enemy)) && project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline);
    ASSERT_TRUE(changed);
    ASSERT_TRUE(fs::exists(abs(".jasperengine/cooked/" + enemy)));
    ASSERT_FALSE(fs::exists(abs(".jasperengine/cooked/" + wheel))) << "the pass is between the two";
    ASSERT_NE(text(".jasperengine/cooked/" + enemy), expected.at(enemy)) << "Enemy's file holds Wheel's change";
    project->endProjectSession();
    const std::map<std::string, std::string> after = cooked();
    for (const auto& [file, bytes] : expected) {
        ASSERT_TRUE(after.count(file)) << file;
        EXPECT_TRUE(after.at(file) == bytes) << file << " holds the nested prefab's unsaved change";
    }
}

// The same when the change is undone after the cook: the prefab is not modified any more, the cooked files
// still hold it
TEST_F(SceneSaveWhileEditingTest, TheSessionsEndCooksAnUndonePrefabChangeAsSaved) {
    HostScope scope(host);
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    project->scripts().prepareScriptBuild();
    const std::map<std::string, std::string> expected = cooked();
    const Entity body = 1004;   // Enemy's Body
    ASSERT_TRUE(saved->scene->isEntityCreated(body));
    const PrefabUndoState undo = project->prefabs().capturePrefabUndoState(id, body, {"prefabs/Enemy.prefab"});
    ASSERT_TRUE(CommandHandle::get(id)->addCommandNoMerge(
        new PropertyCmd<Vector3>(project.get(), id, body, ComponentType::Transform, "position", Vector3(4, 5, 6))));
    ASSERT_TRUE(project->prefabs().applyPropertyOverride(id, body, ComponentType::Transform, {"position"}));
    project->scripts().prepareScriptBuild();
    ASSERT_FALSE(cooked() == expected) << "the change is in the script build's cook";
    project->prefabs().restorePrefabUndoState(undo);
    CommandHandle::get(id)->undo();
    ASSERT_FALSE(project->prefabs().getPrefab("prefabs/Enemy.prefab")->isModified);
    project->endProjectSession();
    const std::map<std::string, std::string> after = cooked();
    ASSERT_EQ(after.size(), expected.size());
    for (const auto& [file, bytes] : expected) EXPECT_TRUE(after.at(file) == bytes) << file << " holds the undone change";
}

// What a background save left to cook is cooked with the prefabs as saved too: a change made since, in no
// cook yet, does not enter one at the session's end
TEST_F(SceneSaveWhileEditingTest, TheSessionsEndCooksWhatASaveLeftWithThePrefabsAsSaved) {
    HostScope scope(host);
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    ASSERT_TRUE(project->saveSceneToPath(id, saved->filepath));
    project->scripts().prepareScriptBuild();
    const std::map<std::string, std::string> expected = cooked();
    ASSERT_TRUE(saveInTheBackground(id));
    Prefab* enemy = project->prefabs().getPrefab("prefabs/Enemy.prefab");
    ASSERT_NE(enemy, nullptr);
    ASSERT_NE(enemy->registry, nullptr);
    enemy->registry->getComponent<Transform>(enemy->root).scale = Vector3(7, 7, 7);
    enemy->isModified = true;
    project->endProjectSession();
    const std::map<std::string, std::string> after = cooked();
    ASSERT_EQ(after.size(), expected.size());
    for (const auto& [file, bytes] : expected) EXPECT_TRUE(after.at(file) == bytes) << file << " holds the prefab's unsaved change";
}

// The pass's read of an unchanged open scene's file, made before a background save wrote the file
// again, is not what the pass cooks after the save
TEST_F(SceneSaveWhileEditingTest, AReadFromBeforeABackgroundSaveIsNotCooked) {
    HostScope scope(host);
    uint32_t id = 0;
    std::string before;
    ASSERT_NO_FATAL_FAILURE(saveNamed("Name before", id, before));
    // the job's slots held: the pass's first step leaves its read waiting, whatever its budget
    const OneNodeAStep budget;
    jobs::BackgroundGate& gate = jobs::system().getGate();
    // (a job that just ended may not have given its slot back yet: it would leave one free below)
    ASSERT_TRUE(jasperengine::test::waitForFreeBackgroundSlots(testsupport::hangGuardSeconds()));
    int held = 0;
    while (gate.tryAcquire(jobs::GateClass::Default)) held++;
    project->cook().updateGeneratedSources();
    const bool waiting = project->cook().getCookProgress().reading;
    for (; held > 0; held--) gate.release(jobs::GateClass::Default);
    ASSERT_TRUE(waiting) << "the read of the scene's file is queued";
    ASSERT_EQ(project->cook().getCookProgress().mostNodesInAStep, 0u);
    // the old file is read, whole, before the save
    const auto deadline = hangDeadline();
    while (project->cook().getCookProgress().reading && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    ASSERT_FALSE(project->cook().getCookProgress().reading) << "the read ended";

    rename(id, "Name after");
    ASSERT_TRUE(saveInTheBackground(id));
    runCookPass();
    ASSERT_TRUE(exists(cookedScene(id)));
    EXPECT_NE(text(cookedScene(id)).find("Name after"), std::string::npos) << "what the save wrote";
    EXPECT_EQ(text(cookedScene(id)).find("Name before"), std::string::npos) << "the file as read before the save";
}

// The first background save of a project without its build files writes them, which the pass needs
TEST_F(SceneSaveWhileEditingTest, TheFirstBackgroundSaveMakesTheBuildFilesThePassNeeds) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    ASSERT_FALSE(exists("CMakeLists.txt"));
    HostScope scope(host);
    ASSERT_TRUE(saveInTheBackground(saved->id));
    EXPECT_TRUE(exists("CMakeLists.txt"));
    EXPECT_TRUE(exists(".jasperengine/cooked/game.json"));
    runCookPass();
    EXPECT_TRUE(exists(cookedScene(saved->id)));
}

namespace {

    // #1431's measure: the fixture's Main Scene with 5000 GameObjects more and 200 instances of 50
    // prefabs (copies of Enemy under GUIDs of their own, each nesting a Wheel)
    constexpr int BENCH_GAMEOBJECTS = 5000;
    // (or that many cubes: their cook takes most of the test, 38 s in CI with 5000)
    constexpr int BENCH_CUBES = 1500;
    constexpr int BENCH_PREFABS = 50;
    constexpr int BENCH_INSTANCES = 200;
    constexpr int BENCH_SAVES = 3;

    class SceneSaveFrameBenchSlow : public SceneSaveWhileEditingTest {
    protected:
        void prepare() override {
            const std::string enemy = dir.read("prefabs/Enemy.prefab");
            const std::string guid = "guid: e0e0e0e0e0e0e0e0e0e0e0e0e0e00001";
            ASSERT_EQ(enemy.find(guid), enemy.find("guid: "));
            for (int k = 0; k < BENCH_PREFABS; k++) {
                char own[33];
                std::snprintf(own, sizeof(own), "c0c0c0c0c0c0c0c0c0c0c0c0c0c0%04x", k);
                std::string copy = enemy;
                copy.replace(copy.find(guid), guid.size(), std::string("guid: ") + own);
                dir.write("prefabs/Enemy" + std::to_string(k) + ".prefab", copy);
            }
        }
        void TearDown() override {
            HotReloadService::get().stopWatching();
            SceneSaveWhileEditingTest::TearDown();
        }
        void saveLargeScene(bool cubes);
    };

    double median(std::vector<double> values) {
        std::sort(values.begin(), values.end());
        return values[values.size() / 2];
    }

}

// The background save's main-thread time on that scene: the call (its text and shader keys, made
// before the worker writes it) and its end, which cooked the scene for the project's build and
// parsed the file for the asset index (1266 ms on Namespace 8x16 before #1431). The worker reads
// the file now, and the pass cooks the scene from it: that is checked, the times reported against a
// frame budget (how much a step does depends on the machine: the pass runs with its real budget here)
void SceneSaveFrameBenchSlow::saveLargeScene(bool cubes) {
    SceneProject* saved = mainScene();
    ASSERT_NE(saved, nullptr);
    ASSERT_NE(saved->scene, nullptr);
    const uint32_t id = saved->id;
    HostScope scope(host);
    const int added = cubes ? BENCH_CUBES : BENCH_GAMEOBJECTS;
    for (int i = 0; i < added; i++) {
        const Entity entity = saved->scene->createUserEntity();
        saved->scene->setEntityName(entity, "Bench" + std::to_string(i));
        saved->scene->addComponent<Transform>(entity, Transform());
        if (cubes) saved->scene->addComponent<MeshComponent>(entity, savedCube(*saved->scene));
        saved->entities.push_back(entity);
    }
    for (int n = 0; n < BENCH_INSTANCES; n++) {
        ImportPrefabCmd instantiate(project.get(), id, "prefabs/Enemy" + std::to_string(n % BENCH_PREFABS) + ".prefab", NULL_ENTITY, false);
        instantiate.setQuiet(true);
        ASSERT_TRUE(instantiate.execute()) << n;
    }
    ASSERT_GE(saved->entities.size(), static_cast<size_t>(added + 4 * BENCH_INSTANCES));
    // watched, as in the editor: what a save keeps for the next one (#1456) is kept only then
    HotReloadService::get().startWatching(*project);
    ASSERT_TRUE(FileWatchService::get().isAttached());
    // (as a frame of the editor does: until then a save reads the labels from the whole scene file)
    project->getAssetLabels().waitUntilReady();
    ASSERT_TRUE(project->getAssetLabels().isReady());

    std::vector<double> calls;
    std::vector<double> ends;
    double firstCall = 0;
    // (the first makes the build's files too, and what the later ones find)
    for (int save = -1; save < BENCH_SAVES; save++) {
        saved->isModified = true;
        auto result = std::make_shared<std::pair<bool, bool>>(false, false);
        const auto callStart = std::chrono::steady_clock::now();
        project->saveSceneToPathAsync(id, saved->filepath, [result](bool success) { *result = {true, success}; });
        const double call = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - callStart).count();
        // the longest main-thread task until the save ends: its end
        double longest = 0;
        const auto deadline = hangDeadline();
        while (!result->first && host.waitForTask(deadline)) {
            const auto taskStart = std::chrono::steady_clock::now();
            host.processMainThreadTasks();
            longest = std::max(longest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - taskStart).count());
        }
        ASSERT_TRUE(result->first) << "save " << save << " ended";
        ASSERT_TRUE(result->second) << "save " << save << " succeeded";
        if (save < 0) {
            firstCall = call;
            runCookPass();
            ASSERT_TRUE(exists(cookedScene(id)));
            continue;
        }
        calls.push_back(call);
        ends.push_back(longest);
        EXPECT_FALSE(exists(cookedScene(id))) << "save " << save << ": its end left the cook to the pass";
    }
    runCookPass();
    const ProjectCook::CookProgress pass = project->cook().getCookProgress();
    EXPECT_FALSE(pass.active);
    EXPECT_TRUE(exists(cookedScene(id))) << "the pass cooked it";
    EXPECT_EQ(pass.longestLoadedMs, 0.0) << "from the file the save wrote (read on a job), not from the scene's text made again here";

    const double end = median(ends);
    std::printf("[ bench ] background save of %zu GameObjects (%s, %d prefab instances), median of %d: call %.1f ms (the first save's %.1f), its end %.1f ms "
                "(budget 50); the pass after it: %zu steps, longest %.1f ms\n",
                saved->entities.size(), cubes ? "cubes" : "empty", BENCH_INSTANCES, BENCH_SAVES, median(calls), firstCall, end, pass.steps, pass.longestStepMs);
    if (const double slack = perfSlack(); slack > 0.0) {
        EXPECT_LE(end, 50.0 * slack);
    }
}

TEST_F(SceneSaveFrameBenchSlow, ABackgroundSaveOfALargeSceneEndsWithoutItsCook) {
    saveLargeScene(false);
}

TEST_F(SceneSaveFrameBenchSlow, ABackgroundSaveOfALargeSceneOfCubesEndsWithoutItsCook) {
    saveLargeScene(true);
}

}  // namespace ProjectCookCacheTest_cpp
