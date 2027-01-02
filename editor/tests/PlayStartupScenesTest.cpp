// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Play and the project's scenes: a closed scene's scripts are read from its file once per version
// of it (ProjectScripts::collectClosedSceneCppScripts, run on every Play's startup), the played scene is
// found by id however the scenes vector moves (Project::runtimeOf), and no scene leaves the project
// while a scene plays (closing a never-saved scene, removing one, deleting a listed .scene file).
// Play itself runs in the editor (tools/mcp/tests/test_play_startup_scenes.py).

#include <gtest/gtest.h>

#include "Project.h"
#include "project/ProjectImpl.h"
#include "bundle/BundlePlaySession.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/CreatePrefabCmd.h"
#include "command/type/DeleteEntityCmd.h"
#include "command/type/DeleteFileCmd.h"
#include "command/type/ImportPrefabCmd.h"
#include "command/type/PropertyCmd.h"
#include "Stream.h"
#include "TempDir.h"
#include "asset/FileOpsTestProject.h"
#include "support/EditorTestSupport.h"
#include "support/QueuedEditorHost.h"
#include "reload/HotReloadService.h"
#include "window/HierarchyWindow.h"
#include "window/GameWindow.h"
#include "Workspace.h"
#include "input/InputScheme.h"
#include "Engine.h"
#include "EngineTestAccess.h"
#include "EngineTime.h"
#include "manager/SceneManager.h"
#include "manager/ObjectManager.h"
#include "component/Transform.h"
#include "component/CameraComponent.h"
#include "component/PrefabComponent.h"
#include "component/RectTransformComponent.h"
#include "component/TextComponent.h"
#include "component/TextEffectComponent.h"
#include "component/UIComponent.h"
#include "component/SplineComponent.h"
#include "component/SplineInstantiateComponent.h"
#include "manager/PrefabManager.h"
#include "action/PositionTween.h"
#include "object/ui/TextEffect.h"
#include "spline/SplineTypes.h"
#include "subsystem/SplineSystem.h"
#include "subsystem/UISystem.h"
#include "util/Prefab.h"
#include "util/TextEffects.h"
#ifdef JASPERENGINE_PHYSICS_2D
#include "component/Rigidbody2DComponent.h"
#include "object/physics/Rigidbody2D.h"
#include "subsystem/PhysicsSystem.h"
#endif
#if JASPERENGINE_VOXEL
#include "component/VoxelVolumeComponent.h"
#include "subsystem/VoxelSystem.h"
#endif

#include "support/PosixCompat.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace PlayStartupScenesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

}  // namespace PlayStartupScenesTest_cpp

namespace jasperengine::editor {

    // A play session as Project::preparePlayStartup leaves it, without starting the game
    struct PlaySessionTestAccess {
        static void beginSession(Project& project, uint32_t playedSceneId) {
            auto session = std::make_shared<Project::Impl::PlaySession>();
            session->mainSceneId = playedSceneId;
            Project::Impl::PlayRuntimeScene entry;
            entry.sourceSceneId = playedSceneId;
            entry.ownedRuntime = false;
            session->runtimeScenes.push_back(entry);
            project.impl->activePlaySession = session;
        }

        static void setProjectPath(Project& project, const fs::path& path) {
            project.impl->projectPath = path;
        }

        static void endSession(Project& project) {
            project.impl->activePlaySession.reset();
        }

        static SceneProject* playedRuntime(Project& project) {
            return project.impl->runtimeOf(project.impl->activePlaySession->runtimeScenes.front());
        }

        static Scene* playedScene(Project& project) {
            return project.impl->runtimeSceneOf(project.impl->activePlaySession->runtimeScenes.front());
        }

        static SceneProject* sceneProjectOf(Project& project, Scene* scene) {
            return project.impl->findSceneProjectByScene(scene);
        }

        // a session whose played scene a load has already replaced (retired): the next load builds it anew
        static void beginRetiredSession(Project& project, uint32_t playedSceneId) {
            auto session = std::make_shared<Project::Impl::PlaySession>();
            session->mainSceneId = playedSceneId;
            project.impl->activePlaySession = session;
        }

        // SceneManager.loadScene of the played scene in Play: what that load replaced is retired
        // (retireReplacedRuntimeScenes), then the load factory builds the stack; the played scene's copy
        static SceneProject* loadPlayedAgain(Project& project) {
            std::shared_ptr<Project::Impl::PlaySession> session = project.impl->activePlaySession;
            session->retiredRuntimeScenes.insert(session->retiredRuntimeScenes.end(), session->runtimeScenes.begin(),
                                                 session->runtimeScenes.end());
            session->runtimeScenes.clear();
            std::vector<size_t> stack;
            if (!project.impl->buildRuntimeSceneStack(session->mainSceneId, stack) || stack.empty()) return nullptr;
            return project.impl->runtimeOf(session->runtimeScenes[stack.front()]);
        }

        // persistence: the session's DontDestroyOnLoad scene, the editor's side of a move
        static void markStarted(Project& project) {
            project.impl->activePlaySession->startupSucceeded.store(true);
        }
        static Scene* createPersistent(Project& project) {
            return project.impl->createPersistentRuntimeScene();
        }
        static void objectsMoved(Project& project, Scene* from, Scene* to, const std::unordered_map<Entity, Entity>& moved) {
            project.impl->onPlayObjectsMoved(from, to, moved);
        }
        static void setInspectedScene(Project& project, uint32_t sceneId) {
            project.impl->selectedSceneForProperties = sceneId;
        }
        static uint32_t inspectedScene(Project& project) {
            return project.impl->selectedSceneForProperties;
        }
        // a scene of the played stack whose scripts already ran (Play's start, before finalizeStart)
        static void addStartedScene(Project& project, uint32_t sceneId) {
            for (Project::Impl::PlayRuntimeScene& entry : project.impl->activePlaySession->runtimeScenes) {
                entry.initialized = true;
            }
            Project::Impl::PlayRuntimeScene entry;
            entry.sourceSceneId = sceneId;
            entry.initialized = true;
            entry.scriptsRan = true;
            project.impl->activePlaySession->runtimeScenes.push_back(entry);
        }
        static void finalizeStart(Project& project, SceneProject* played) {
            project.impl->finalizeStart(played, project.impl->activePlaySession->runtimeScenes);
        }
        static void cleanup(Project& project) {
            project.impl->cleanupPlaySession(project.impl->activePlaySession);
            project.impl->activePlaySession.reset();
        }

        // What Play's start does with the scenes on the main thread (preparePlayStartup: saves, the
        // closed scenes' scripts, the runtime copies), then the session goes as a failed start's
        // does (failPlayStartup): no game runs. onPrepared sees the session's copies still alive.
        static bool preparePlay(Project& project, uint32_t sceneId, std::string& message,
                                const std::function<void()>& onPrepared = {}) {
            auto session = std::make_shared<Project::Impl::PlaySession>();
            session->mainSceneId = sceneId;
            project.impl->activePlaySession = session;
            const Project::Impl::PlayStartupPrepared prepared = project.impl->preparePlayStartup(session, sceneId);
            message = prepared.message;
            if (onPrepared) onPrepared();
            project.impl->cleanupPlaySession(session);
            bundleplay::end(project);
            SceneManager::clearAll();
            PrefabManager::clearAll();
            ObjectManager::clearAll();
            project.impl->clearPlayPrefabTemplates();
            project.impl->activePlaySession.reset();
            return prepared.status == Project::Impl::PlayStartupPrepared::Status::Ready;
        }
    };

    struct HierarchyTestAccess {
        static void rebuild(HierarchyWindow& window, SceneProject* sceneProject, TreeNode& root) {
            std::unordered_set<Entity> entities;
            window.rebuildEntityTree(sceneProject, root, entities);
        }
    };

}

namespace PlayStartupScenesTest_cpp {

namespace {

    fs::path tempDir(const std::string& name) {
        const fs::path dir = fs::temp_directory_path() / ("jasper-play-scenes-test-" + name + "-" + std::to_string(::getpid()));
        fs::remove_all(dir);
        fs::create_directories(dir);
        return dir;
    }

    // A scene whose only GameObject runs a Lua script: no C++ scripts to build
    void writeLuaOnlyScene(const fs::path& path, const std::string& entityName) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "id: 77\n"
                "name: Closed\n"
                "scene:\n"
                "  backgroundColor: [0.1, 0.1, 0.1, 1]\n"
                "sceneType: scene_3d\n"
                "mainCamera: 0\n"
                "entities:\n"
                "  - type: Entity\n"
                "    entity: 1001\n"
                "    name: " << entityName << "\n"
                "    components:\n"
                "      transform:\n"
                "        position: [0, 0, 0]\n"
                "        rotation: [1, 0, 0, 0]\n"
                "        scale: [1, 1, 1]\n"
                "        visible: true\n"
                "      script:\n"
                "        scripts:\n"
                "          - type: lua\n"
                "            path: Probe.lua\n"
                "            className: Probe\n"
                "            enabled: true\n";
    }

    SceneProject& addScene(Project& project, uint32_t id, const std::string& name) {
        SceneProject scene;
        scene.id = id;
        scene.name = name;
        project.getScenes().push_back(std::move(scene));
        return project.getScenes().back();
    }

    SceneProject* findScene(Project& project, uint32_t id) {
        for (SceneProject& scene : project.getScenes()) {
            if (scene.id == id) return &scene;
        }
        return nullptr;
    }

}

// ---- closed scenes' scripts ------------------------------------------------------------------

TEST(ClosedSceneScripts, ReadOncePerVersionOfTheFile) {
    const fs::path dir = tempDir("closed");
    const fs::path file = dir / "Closed.scene";
    writeLuaOnlyScene(file, "First");

    Project project;
    SceneProject& closed = addScene(project, 501, "Closed");
    closed.opened = false;
    closed.filepath = file;

    EXPECT_TRUE(project.scripts().collectClosedSceneCppScripts(closed)) << "the first Play reads the file";
    EXPECT_EQ(project.scripts().getClosedSceneScriptReads(), 1u);
    EXPECT_TRUE(closed.cppScripts.empty()) << "a Lua-only scene has no C++ scripts";
    EXPECT_TRUE(closed.cppScriptsRead);

    EXPECT_FALSE(project.scripts().collectClosedSceneCppScripts(closed)) << "the next Play does not decode it again";
    EXPECT_FALSE(project.scripts().collectClosedSceneCppScripts(closed));
    EXPECT_EQ(project.scripts().getClosedSceneScriptReads(), 1u);

    // the file changes (saved from elsewhere): read again, once
    writeLuaOnlyScene(file, "Second");
    fs::last_write_time(file, closed.cppScriptsReadStamp + std::chrono::seconds(5));
    EXPECT_TRUE(project.scripts().collectClosedSceneCppScripts(closed));
    EXPECT_FALSE(project.scripts().collectClosedSceneCppScripts(closed));
    EXPECT_EQ(project.scripts().getClosedSceneScriptReads(), 2u);

    // the same write time, another size (a copy keeping the time, two writes within one tick)
    writeLuaOnlyScene(file, "Third, with a longer name");
    fs::last_write_time(file, closed.cppScriptsReadStamp);
    EXPECT_TRUE(project.scripts().collectClosedSceneCppScripts(closed));
    EXPECT_FALSE(project.scripts().collectClosedSceneCppScripts(closed));
    EXPECT_EQ(project.scripts().getClosedSceneScriptReads(), 3u);

    // an open scene, or one with no file, is never read
    SceneProject& unsaved = addScene(project, 502, "Unsaved");
    unsaved.opened = false;
    EXPECT_FALSE(project.scripts().collectClosedSceneCppScripts(unsaved));
    EXPECT_EQ(project.scripts().getClosedSceneScriptReads(), 3u);

    fs::remove_all(dir);
}

// ---- closed scenes' probes (#1433) ----------------------------------------------------------

namespace {

    // the decode's progress report throws (a decode that fails midway); the scenes it deletes
    struct ThrowingDecodeHost : jasperengine::editor::test::QueuedEditorHost {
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

// A probe of a closed scene whose decode throws at a GameObject: the Scene the decode made is freed
// (a SceneProject does not own its Scene; it was left behind)
TEST(ClosedSceneProbe, ADecodeThatThrowsFreesTheSceneItMade) {
    jasperengine::editor::test::ensureEngine();
    const fs::path dir = tempDir("probe-throw");
    const fs::path file = dir / "Closed.scene";
    writeLuaOnlyScene(file, "Probed");

    Project project;
    SceneProject& closed = addScene(project, 601, "Closed");
    closed.opened = false;
    closed.filepath = file;
    ThrowingDecodeHost host;
    jasperengine::editor::test::HostScope scope(host);

    // a decode that ends: its probe's Scene goes with the release
    SceneProject* probe = project.loadSceneProbe(601);
    ASSERT_NE(probe, nullptr);
    project.releaseSceneProbe(probe);
    EXPECT_EQ(host.deleted, std::vector<uint32_t>{601});

    host.deleted.clear();
    host.throwsLeft = 1;
    EXPECT_EQ(project.loadSceneProbe(601), nullptr) << "the decode threw";
    EXPECT_EQ(host.throwsLeft, 0) << "at its GameObject";
    EXPECT_EQ(host.deleted, std::vector<uint32_t>{601}) << "the Scene the decode made is freed";
    fs::remove_all(dir);
}

TEST(ClosedSceneScripts, TheFileListAgainWhenTheSceneCloses) {
    const fs::path dir = tempDir("reopened");
    fs::create_directories(dir / "scripts");
    for (const char* name : {"Kept.cpp", "Kept.h", "Unsaved.cpp", "Unsaved.h"}) {
        std::ofstream(dir / "scripts" / name) << "// " << name << "\n";
    }
    // saved with one C++ script: its header lists it (what a closed scene gets at project load)
    {
        std::ofstream file(dir / "Reopened.scene", std::ios::binary | std::ios::trunc);
        file << "id: 78\n"
                "name: Reopened\n"
                "scene:\n"
                "  backgroundColor: [0.1, 0.1, 0.1, 1]\n"
                "sceneType: scene_3d\n"
                "mainCamera: 0\n"
                "cppScripts:\n"
                "  - path: scripts/Kept.cpp\n"
                "    headerPath: scripts/Kept.h\n"
                "    className: Kept\n"
                "entities: []\n";
    }
    writeLuaOnlyScene(dir / "LuaOnly.scene", "LuaOnly");

    Project project;
    PlaySessionTestAccess::setProjectPath(project, dir);
    SceneProject& cpp = addScene(project, 511, "Reopened");
    cpp.filepath = "Reopened.scene";
    cpp.scene = new Scene();
    // open, its scripts changed in memory and not saved
    cpp.cppScripts.push_back(SceneScriptSource{"scripts/Unsaved.cpp", "scripts/Unsaved.h", "Unsaved", {}});
    SceneProject& lua = addScene(project, 512, "LuaOnly");
    lua.filepath = "LuaOnly.scene";
    lua.scene = new Scene();
    lua.cppScriptsRead = true;  // read once before it was opened

    auto buildClasses = [&project]() {
        std::vector<std::string> classes;
        for (const SceneScriptSource& script : project.scripts().getBuildCppScripts()) classes.push_back(script.className);
        return classes;
    };
    EXPECT_EQ(buildClasses(), std::vector<std::string>{"Unsaved"}) << "an open scene builds what it has";

    project.closeScene(511, true);
    project.closeScene(512, true);

    SceneProject* closed = findScene(project, 511);
    ASSERT_NE(closed, nullptr);
    EXPECT_FALSE(closed->opened);
    EXPECT_EQ(closed->scene, nullptr);
    ASSERT_EQ(closed->cppScripts.size(), 1u) << "the file's list again, not what memory had";
    EXPECT_EQ(closed->cppScripts[0].className, "Kept");
    // exports (Exporter::copyCppScripts) and script builds (prepareScriptBuild) build this list
    EXPECT_EQ(buildClasses(), std::vector<std::string>{"Kept"});

    SceneProject* luaClosed = findScene(project, 512);
    ASSERT_NE(luaClosed, nullptr);
    EXPECT_TRUE(luaClosed->cppScripts.empty());
    EXPECT_FALSE(luaClosed->cppScriptsRead) << "the next Play reads its file again";
    EXPECT_TRUE(project.scripts().collectClosedSceneCppScripts(*luaClosed));
    EXPECT_FALSE(project.scripts().collectClosedSceneCppScripts(*luaClosed));
    EXPECT_EQ(project.scripts().getClosedSceneScriptReads(), 1u);

    fs::remove_all(dir);
}

// ---- Play's reads of the other scenes and their prefab instances (#1427) ---------------------

namespace {

    // A project of two saved scenes: Level, with two instances of a prefab (Crate, with a Lid),
    // and Start, the played one. Each test plays a copy of it and edits Level as a user would, and
    // the same steps without Play give the files to compare with.
    class PlayPrefabRecords : public ::testing::Test {
    protected:
        enum class Mode { Closed, ClosedChild, InlineChild };

        struct Outcome {
            bool ok = false;
            size_t sceneReads = 0;        // the closed scenes' script reads of the Play
            size_t recordsInPlay = 0;     // Level's instance records while the session's copies live
            size_t recordsAfterPlay = 0;  // and once the session went
            size_t recordsAtEdit = 0;     // as the edit below starts (Level open or inline)
            std::string scene;            // Level.scene and Crate.prefab after the edit, saved
            std::string prefab;
        };

        static constexpr const char* CRATE = "prefabs/Crate.prefab";

        jasperengine::test::TempDir dir;
        fs::path base;
        bool asyncWas = false;

        void SetUp() override {
            jasperengine::editor::test::ensureEngine();
            asyncWas = Engine::isAsyncLoading();
            Engine::setAsyncLoading(false);
            base = dir.path() / "base";
            fs::create_directories(base / ".jasperengine");
            std::ofstream(base / "project.yaml") << "name: playprefabrecords\n";
            Project project;
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(base, false));
            std::string error;
            const uint32_t levelId = project.createSceneNow("Level", SceneType::SCENE_3D, "scenes/Level.scene", false, UnsavedChoice::Discard, &error);
            SceneProject* level = project.getScene(levelId);
            ASSERT_NE(level, nullptr) << error;
            Scene* scene = level->scene;
            auto add = [&](const std::string& name, Entity parent) {
                const Entity entity = scene->createEntity();
                scene->setEntityName(entity, name);
                Transform transform;
                transform.parent = parent;
                scene->addComponent<Transform>(entity, transform);
                level->entities.push_back(entity);
                return entity;
            };
            const Entity crate = add("Crate", NULL_ENTITY);
            add("Lid", crate);
            CommandHistory* history = CommandHandle::get(levelId);
            history->addCommandNoMerge(new CreatePrefabCmd(&project, levelId, CRATE, Stream::encodeEntity(crate, scene, &project, level)));
            ASSERT_TRUE(project.prefabs().isPrefabInstanceRoot(levelId, crate));
            ImportPrefabCmd* second = new ImportPrefabCmd(&project, levelId, CRATE);
            ASSERT_TRUE(history->addCommandNoMerge(second));
            ASSERT_NE(second->getRootEntity(), NULL_ENTITY);
            ASSERT_EQ(recordsUnder(project, levelId), 2u);
            ASSERT_TRUE(project.saveSceneNow(levelId, {}, &error)) << error;
            ASSERT_NE(project.createSceneNow("Start", SceneType::SCENE_3D, "scenes/Start.scene", true, UnsavedChoice::Discard, &error),
                      NULL_PROJECT_SCENE) << error;
            ASSERT_EQ(project.getScene(levelId)->scene, nullptr) << "Level is closed";
            jasperengine::editor::test::closeProject(project);
        }

        void TearDown() override {
            Engine::setAsyncLoading(asyncWas);
        }

        static size_t recordsUnder(const Project& project, uint32_t sceneId) {
            const Prefab* crate = project.prefabs().getPrefab(CRATE);
            if (!crate) return 0;
            auto it = crate->instances.find(sceneId);
            return it == crate->instances.end() ? 0 : it->second.size();
        }

        // a copy of the base project, Level as `mode` has it, played or not; then the Lid of
        // Level's first Crate moved, the move applied to the prefab, and Level saved
        Outcome run(const std::string& name, Mode mode, bool play) {
            Outcome outcome;
            const fs::path root = dir.path() / name;
            fs::copy(base, root, fs::copy_options::recursive);
            Project project;
            project.setSkipProjectLock(true);
            if (!project.loadProject(root, false)) {
                ADD_FAILURE() << name << ": the project did not load";
                return outcome;
            }
            run(project, root, mode, play, outcome);
            jasperengine::editor::test::closeProject(project);
            return outcome;
        }

        void run(Project& project, const fs::path& root, Mode mode, bool play, Outcome& outcome) {
            std::string error;
            const uint32_t startId = project.findSceneByPath(root / "scenes" / "Start.scene");
            const uint32_t levelId = project.findSceneByPath(root / "scenes" / "Level.scene");
            ASSERT_NE(startId, NULL_PROJECT_SCENE);
            ASSERT_NE(levelId, NULL_PROJECT_SCENE);
            if (!project.getScene(startId)->scene) {
                ASSERT_EQ(project.openSceneNow(root / "scenes" / "Start.scene", false, UnsavedChoice::Discard, &error), startId) << error;
            }
            if (project.getScene(levelId)->scene) {
                ASSERT_TRUE(project.closeSceneNow(levelId, UnsavedChoice::Discard, &error)) << error;
            }
            ASSERT_EQ(project.getScene(levelId)->scene, nullptr);
            ASSERT_EQ(recordsUnder(project, levelId), 0u) << "a closed scene has no instance records";
            if (mode != Mode::Closed) {
                ASSERT_TRUE(project.addChildScene(startId, levelId));
            }
            if (mode == Mode::InlineChild) {
                ASSERT_TRUE(project.loadChildSceneInline(levelId));
                ASSERT_EQ(recordsUnder(project, levelId), 2u);
            }

            if (play) {
                const size_t readsBefore = project.scripts().getClosedSceneScriptReads();
                std::string message;
                EXPECT_TRUE(PlaySessionTestAccess::preparePlay(project, startId, message, [&]() {
                    outcome.recordsInPlay = recordsUnder(project, levelId);
                })) << message;
                outcome.sceneReads = project.scripts().getClosedSceneScriptReads() - readsBefore;
            } else {
                outcome.recordsInPlay = recordsUnder(project, levelId);
            }
            outcome.recordsAfterPlay = recordsUnder(project, levelId);

            if (mode != Mode::InlineChild) {
                ASSERT_EQ(project.openSceneNow(root / "scenes" / "Level.scene", false, UnsavedChoice::Discard, &error), levelId) << error;
            }
            SceneProject* level = project.getScene(levelId);
            ASSERT_NE(level, nullptr);
            ASSERT_NE(level->scene, nullptr);
            outcome.recordsAtEdit = recordsUnder(project, levelId);

            Scene* scene = level->scene;
            Entity lid = NULL_ENTITY;
            for (Entity entity : level->entities) {
                const Transform* transform = scene->findComponent<Transform>(entity);
                if (scene->getEntityName(entity) == "Lid" && transform && project.prefabs().isPrefabInstanceRoot(levelId, transform->parent)) {
                    lid = entity;
                    break;
                }
            }
            ASSERT_NE(lid, NULL_ENTITY);
            ASSERT_TRUE(CommandHandle::get(levelId)->addCommandNoMerge(
                new PropertyCmd<Vector3>(&project, levelId, lid, ComponentType::Transform, "position", Vector3(1, 2, 3))));
            ASSERT_TRUE(project.prefabs().applyPropertyOverride(levelId, lid, ComponentType::Transform, {"position"}));
            ASSERT_TRUE(project.saveSceneNow(levelId, {}, &error)) << error;
            if (project.prefabs().getPrefab(CRATE) && project.prefabs().getPrefab(CRATE)->isModified) {
                ASSERT_EQ(project.prefabs().savePrefabToDisk(CRATE), SaveResult::Saved);
            }
            outcome.scene = jasperengine::editor::test::readText(root / "scenes" / "Level.scene");
            outcome.prefab = jasperengine::editor::test::readText(root / CRATE);
            outcome.ok = !outcome.scene.empty() && !outcome.prefab.empty();
        }
    };

}

// The closed scenes' scripts are read from their files at Play (collectClosedSceneCppScripts): the
// decode builds Level's prefab instances, which go with it
TEST_F(PlayPrefabRecords, AClosedSceneHasNoneAfterPlay) {
    const Outcome played = run("played", Mode::Closed, true);
    ASSERT_TRUE(played.ok);
    EXPECT_EQ(played.sceneReads, 1u) << "Play read Level's file";
    EXPECT_EQ(played.recordsAfterPlay, 0u);
}

// Opened after that Play, Level has one record per instance, and the edit saves the files the same
// steps without Play save
TEST_F(PlayPrefabRecords, AClosedSceneOpenedAfterPlaySavesAsWithoutPlay) {
    const Outcome unplayed = run("unplayed", Mode::Closed, false);
    const Outcome played = run("played", Mode::Closed, true);
    ASSERT_TRUE(unplayed.ok);
    ASSERT_TRUE(played.ok);
    EXPECT_EQ(unplayed.recordsAtEdit, 2u);
    EXPECT_EQ(played.recordsAtEdit, 2u) << "one record per instance";
    EXPECT_EQ(played.scene, unplayed.scene);
    EXPECT_EQ(played.prefab, unplayed.prefab);
}

// A closed child scene of the played one: Play reads its scripts and makes its runtime copy, which
// goes at Stop with every instance record of it; opened then, it saves as without Play
TEST_F(PlayPrefabRecords, AClosedChildSceneHasNoneAfterPlay) {
    const Outcome unplayed = run("unplayed", Mode::ClosedChild, false);
    const Outcome played = run("played", Mode::ClosedChild, true);
    ASSERT_TRUE(unplayed.ok);
    ASSERT_TRUE(played.ok);
    EXPECT_EQ(played.recordsInPlay, 0u) << "the copy's instances are not Level's";
    EXPECT_EQ(played.recordsAfterPlay, 0u);
    EXPECT_EQ(played.recordsAtEdit, 2u) << "one record per instance";
    EXPECT_EQ(played.scene, unplayed.scene);
    EXPECT_EQ(played.prefab, unplayed.prefab);
}

// A child scene shown inline stays loaded through Play: its runtime copy adds no records to it,
// and its edit after Stop saves as without Play
TEST_F(PlayPrefabRecords, AnInlineChildSceneKeepsOneRecordPerInstance) {
    const Outcome unplayed = run("unplayed", Mode::InlineChild, false);
    const Outcome played = run("played", Mode::InlineChild, true);
    ASSERT_TRUE(unplayed.ok);
    ASSERT_TRUE(played.ok);
    EXPECT_EQ(played.recordsInPlay, 2u) << "the copy's instances are not Level's";
    EXPECT_EQ(played.recordsAfterPlay, 2u);
    EXPECT_EQ(played.recordsAtEdit, 2u);
    EXPECT_EQ(played.scene, unplayed.scene);
    EXPECT_EQ(played.prefab, unplayed.prefab);
}

// ---- the played scene and the scenes vector --------------------------------------------------

// #1397: Play started while the cook pass is half way through a closed scene's decode (it decodes a
// few top-level GameObjects a step): the probe goes with its instances, and the scene is cooked again
// once Play has gone
TEST_F(PlayPrefabRecords, APlayHalfWayThroughACookDropsItsProbe) {
    const fs::path root = dir.path() / "cooking";
    fs::copy(base, root, fs::copy_options::recursive);
    std::ofstream(root / "CMakeLists.txt") << "# the project's build\n";
    // (Level's save cooked it: the pass has it to cook again)
    std::error_code ec;
    fs::remove_all(root / ".jasperengine" / "cooked", ec);
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(root, false));
    std::string error;
    const uint32_t startId = project.findSceneByPath(root / "scenes" / "Start.scene");
    const uint32_t levelId = project.findSceneByPath(root / "scenes" / "Level.scene");
    ASSERT_NE(startId, NULL_PROJECT_SCENE);
    ASSERT_NE(levelId, NULL_PROJECT_SCENE);
    if (!project.getScene(startId)->scene) {
        ASSERT_EQ(project.openSceneNow(root / "scenes" / "Start.scene", false, UnsavedChoice::Discard, &error), startId) << error;
    }
    if (project.getScene(levelId)->scene) {
        ASSERT_TRUE(project.closeSceneNow(levelId, UnsavedChoice::Discard, &error)) << error;
    }
    // Crate's instance records under no project scene's id: the cook pass's probe's
    const auto probeRecords = [&project]() {
        const Prefab* crate = project.prefabs().getPrefab(CRATE);
        size_t records = 0;
        if (!crate) return records;
        for (const auto& [sceneId, instances] : crate->instances) {
            if (!project.getScene(sceneId)) records += instances.size();
        }
        return records;
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    setenv("JASPER_TEST_COOK_STEP_BUDGET_MS", "0", 1);
    project.cook().markGeneratedSourcesDirty();
    do {
        project.cook().updateGeneratedSources();
        std::this_thread::yield();
    } while (probeRecords() == 0 && project.cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline);
    unsetenv("JASPER_TEST_COOK_STEP_BUDGET_MS");
    ASSERT_GT(probeRecords(), 0u) << "Level's decode holds a Crate, a node a step";
    ASSERT_TRUE(project.cook().getCookProgress().active);

    std::string message;
    EXPECT_TRUE(PlaySessionTestAccess::preparePlay(project, startId, message)) << message;
    EXPECT_EQ(probeRecords(), 0u) << "Play drops the probe";

    while (project.cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline) {
        project.cook().updateGeneratedSources();
        std::this_thread::yield();
    }
    EXPECT_FALSE(project.cook().getCookProgress().active);
    EXPECT_TRUE(fs::exists(root / ".jasperengine" / "cooked" / "scenes" / (std::to_string(levelId) + ".jscn"))) << "Level cooked after Play";
    EXPECT_EQ(probeRecords(), 0u);
    jasperengine::editor::test::closeProject(project);
}

TEST(PlayedScene, FoundByIdWhenTheScenesVectorMoves) {
    Project project;
    addScene(project, 601, "Before");
    Scene* playedScene = new Scene();
    addScene(project, 602, "Played").scene = playedScene;
    PlaySessionTestAccess::beginSession(project, 602);
    ASSERT_EQ(PlaySessionTestAccess::playedRuntime(project), findScene(project, 602));

    // the scene in front goes (the played one moves down) and many come (the vector reallocates)
    std::vector<SceneProject>& scenes = project.getScenes();
    scenes.erase(scenes.begin());
    for (uint32_t id = 700; id < 764; id++) {
        addScene(project, id, "Added " + std::to_string(id));
    }

    SceneProject* played = PlaySessionTestAccess::playedRuntime(project);
    ASSERT_NE(played, nullptr);
    EXPECT_EQ(played, findScene(project, 602)) << "the element where it is now";
    EXPECT_EQ(played->name, "Played");
    EXPECT_EQ(PlaySessionTestAccess::playedScene(project), playedScene);
    EXPECT_EQ(PlaySessionTestAccess::sceneProjectOf(project, playedScene), played);

    PlaySessionTestAccess::endSession(project);
    findScene(project, 602)->scene = nullptr;
    delete playedScene;
}

// #1599: Play runs a scene whose file another program changed from memory, and its question stays open
class PlaySaves : public jasperengine::editor::test::FileOpsProjectTest {};
TEST_F(PlaySaves, ASceneChangedOnDiskPlaysUnsaved) {
    const char* MAIN = "Main Scene.scene";
    project->loadScene(MAIN, true, project->findSceneByPath(MAIN) == NULL_PROJECT_SCENE, true);
    const uint32_t id = project->findSceneByPath(MAIN);
    ASSERT_NE(id, NULL_PROJECT_SCENE);
    ASSERT_TRUE(project->saveSceneNow(id));
    const std::string theirs = text(MAIN) + "# edited outside\n";
    dir.write(MAIN, theirs);
    project->getScene(id)->isModified = true;

    std::string message;
    EXPECT_TRUE(PlaySessionTestAccess::preparePlay(*project, id, message)) << message;
    EXPECT_EQ(text(MAIN), theirs);
    EXPECT_TRUE(project->getScene(id)->isModified);
    EXPECT_TRUE(HotReloadService::get().hasExternalChange(id));
    const auto& saves = project->getPlaySaveReport();
    EXPECT_TRUE(saves.saved.empty());
    ASSERT_EQ(saves.notSaved.size(), 1u);
    EXPECT_EQ(saves.notSaved[0].why, "changed_on_disk");
}

// A scene that plays unsaved and could not be backed up when Play started: if the editor has to end
// during Play, its backup from before is older than the edits, so the scene is said to be lost
TEST(PlayedScene, AnOlderBackupDoesNotCountForWhatPlayStartCouldNotBackUp) {
    const fs::path dir = tempDir("old-backup");
    // (a project right in the temporary folder is the editor's own and has no backups)
    const fs::path file = dir / "Game" / "Main Scene.scene";
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", dir / "Game", fs::copy_options::recursive);
    {
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir / "Game", false));
        if (!project.getScene(project.findSceneByPath(file)) || !project.getScene(project.findSceneByPath(file))->scene) {
            ASSERT_TRUE(project.loadScene(file, true, false, true));
        }
        const uint32_t id = project.findSceneByPath(file);
        ASSERT_NE(id, NULL_PROJECT_SCENE);
        ASSERT_TRUE(project.saveSceneNow(id));
        const std::vector<std::string> main{"Main Scene.scene"};
        project.getScene(id)->isModified = true;
        ASSERT_EQ(project.backUpUnsavedWork().kept, main);

        // Play does not save it (another program changed its file) and cannot back it up either
        std::ofstream(file, std::ios::app | std::ios::binary) << "# edited outside\n";
        LoadIssue dropped;
        dropped.fate = LoadIssueFate::Dropped;
        project.getScene(id)->loadReport.issues.push_back(dropped);
        std::string message;
        ASSERT_TRUE(PlaySessionTestAccess::preparePlay(project, id, message)) << message;

        SceneProject* scene = project.getScene(id);
        ASSERT_TRUE(scene->isModified);
        scene->playState = ScenePlayState::PLAYING;
        scene->playStateSnapshot["scene"] = "as edited";
        scene->playStateModified = true;
        const Project::UnsavedWork work = project.backUpUnsavedWork();
        scene->playState = ScenePlayState::STOPPED;
        scene->playStateSnapshot = YAML::Node();
        EXPECT_TRUE(work.kept.empty());
        EXPECT_EQ(work.lost, main);
        jasperengine::editor::test::closeProject(project);
    }
    fs::remove_all(dir);
}

TEST(PlayedScene, NoSceneLeavesTheProjectWhilePlaying) {
    const fs::path dir = tempDir("removal");
    fs::create_directories(dir / "scenes");
    const fs::path closedFile = dir / "scenes" / "Listed.scene";
    const fs::path openFile = dir / "scenes" / "Open.scene";
    const fs::path playedFile = dir / "Played.scene";
    writeLuaOnlyScene(closedFile, "Listed");
    writeLuaOnlyScene(openFile, "Open");
    writeLuaOnlyScene(playedFile, "Played");

    Project project;
    PlaySessionTestAccess::setProjectPath(project, dir);
    SceneProject& played = addScene(project, 801, "Played");
    played.filepath = "Played.scene";
    SceneProject& untitled = addScene(project, 802, "Untitled");
    untitled.opened = true;
    SceneProject& listed = addScene(project, 803, "Listed");
    listed.opened = false;
    listed.filepath = "scenes/Listed.scene";  // project-relative, as the project lists it
    SceneProject& open = addScene(project, 804, "Open");
    open.filepath = "scenes/Open.scene";
    addScene(project, 805, "Other");

    EXPECT_FALSE(project.refuseSceneRemovalWhilePlaying("remove a scene")) << "stopped: allowed";

    PlaySessionTestAccess::beginSession(project, 801);
    std::string reason;
    EXPECT_TRUE(project.refuseSceneRemovalWhilePlaying("remove a scene", &reason, false));
    EXPECT_NE(reason.find("while a scene is playing"), std::string::npos) << reason;

    project.closeScene(802, true);
    EXPECT_NE(findScene(project, 802), nullptr) << "closing a never-saved scene is refused while playing";
    project.closeScene(801, true);
    EXPECT_TRUE(findScene(project, 801)->opened) << "closing the played scene is refused";
    project.removeScene(805);
    EXPECT_NE(findScene(project, 805), nullptr) << "removing a scene is refused while playing";

    // Deleting a scene's file never takes its scene out of the project (S04 R15: the entry stays,
    // Missing until the file comes back), the closed one's and the played one's alike: no
    // deletion needs refusing while playing
    DeleteFileCmd deleteClosed(&project, {closedFile}, dir);
    EXPECT_TRUE(deleteClosed.execute());
    EXPECT_FALSE(fs::exists(closedFile));
    EXPECT_NE(findScene(project, 803), nullptr) << "the closed scene stays listed";
    DeleteFileCmd deletePlayed(&project, {playedFile}, dir);
    EXPECT_TRUE(deletePlayed.execute());
    ASSERT_NE(findScene(project, 801), nullptr) << "the played scene stays, run in place";
    deletePlayed.undo();
    deleteClosed.undo();
    EXPECT_TRUE(fs::exists(closedFile)) << "undo puts the files back";
    EXPECT_TRUE(fs::exists(playedFile));

    PlaySessionTestAccess::endSession(project);
    EXPECT_FALSE(project.refuseSceneRemovalWhilePlaying("remove a scene"));
    fs::remove_all(dir);
}

// ---- the played scene loaded again (SceneManager.loadScene of the current scene) -------------

namespace {

    std::vector<std::string> childNames(Scene* scene, Entity parent) {
        std::vector<std::string> names;
        auto transforms = scene->getComponentArray<Transform>();
        for (size_t i = 0; i < transforms->size(); i++) {
            if (transforms->getComponentFromIndex(i).parent == parent) names.push_back(scene->getEntityName(transforms->getEntity(i)));
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    Entity childNamed(Scene* scene, Entity parent, const std::string& name) {
        auto transforms = scene->getComponentArray<Transform>();
        for (size_t i = 0; i < transforms->size(); i++) {
            const Entity entity = transforms->getEntity(i);
            if (transforms->getComponentFromIndex(i).parent == parent && scene->getEntityName(entity) == name) return entity;
        }
        return NULL_ENTITY;
    }

    std::set<Entity> branchOf(Scene* scene, Entity root) {
        std::set<Entity> branch{root};
        auto transforms = scene->getComponentArray<Transform>();
        for (bool grew = true; grew;) {
            grew = false;
            for (size_t i = 0; i < transforms->size(); i++) {
                const Entity entity = transforms->getEntity(i);
                if (!branch.count(entity) && branch.count(transforms->getComponentFromIndex(i).parent)) {
                    branch.insert(entity);
                    grew = true;
                }
            }
        }
        return branch;
    }

}

// #1048: the Play snapshot holds every prefab instance's members already, with the scene's overrides
// and removals; the copy a load of the played scene builds from it has each member once, as at Play
// start, load after load. One instance under a GameObject (the report's), one at the root.
TEST(PlayedScene, LoadedAgainHasEachPrefabInstanceMemberOnce) {
    jasperengine::editor::test::ensureEngine();
    struct AsyncLoadingRestore { bool was = Engine::isAsyncLoading(); ~AsyncLoadingRestore() { Engine::setAsyncLoading(was); } } asyncRestore;
    Engine::setAsyncLoading(false);
    jasperengine::test::TempDir dir;
    const fs::path root = dir.path() / "project";
    fs::create_directories(root / ".jasperengine");
    std::ofstream(root / "project.yaml") << "name: playedreload\n";
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(root, false));
    std::string error;
    const uint32_t sceneId = project.createSceneNow("Level", SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
    SceneProject* level = project.getScene(sceneId);
    ASSERT_NE(level, nullptr) << error;
    Scene* scene = level->scene;
    CommandHistory* history = CommandHandle::get(sceneId);

    auto add = [&](const std::string& name, Entity parent) {
        const Entity entity = scene->createEntity();
        scene->setEntityName(entity, name);
        Transform transform;
        transform.parent = parent;
        scene->addComponent<Transform>(entity, transform);
        level->entities.push_back(entity);
        return entity;
    };
    const fs::path prefabPath = "prefabs/Dou.prefab";
    const Entity rootInstance = add("Dou", NULL_ENTITY);
    add("Body", rootInstance);
    add("Shadow", rootInstance);
    add("Hat", rootInstance);
    history->addCommandNoMerge(new CreatePrefabCmd(&project, sceneId, prefabPath, Stream::encodeEntity(rootInstance, scene, &project, level)));
    ASSERT_TRUE(project.prefabs().isPrefabInstanceRoot(sceneId, rootInstance));

    const Entity player = add("Player", NULL_ENTITY);
    ImportPrefabCmd* import = new ImportPrefabCmd(&project, sceneId, prefabPath, player);
    ASSERT_TRUE(history->addCommandNoMerge(import));
    const Entity nested = import->getRootEntity();
    ASSERT_NE(nested, NULL_ENTITY);
    // the scene's override of one member, and a member removed from this instance
    const Entity shadow = childNamed(scene, nested, "Shadow");
    ASSERT_NE(shadow, NULL_ENTITY);
    ASSERT_TRUE(history->addCommandNoMerge(new PropertyCmd<Vector3>(&project, sceneId, shadow, ComponentType::Transform, "position", Vector3(3, 4, 0))));
    const Entity hat = childNamed(scene, nested, "Hat");
    ASSERT_NE(hat, NULL_ENTITY);
    ASSERT_TRUE(history->addCommandNoMerge(new DeleteEntityCmd(&project, sceneId, hat)));
    ASSERT_EQ(childNames(scene, nested), (std::vector<std::string>{"Body", "Shadow"}));
    ASSERT_EQ(childNames(scene, rootInstance), (std::vector<std::string>{"Body", "Hat", "Shadow"}));

    // Play start's snapshot (Project::preparePlayStartup), then two loads of the played scene
    level->playStateSnapshot = Stream::encodePlaySnapshot(nullptr, level);
    PlaySessionTestAccess::beginRetiredSession(project, sceneId);
    for (int load = 1; load <= 2; load++) {
        SceneProject* copy = PlaySessionTestAccess::loadPlayedAgain(project);
        ASSERT_NE(copy, nullptr) << "load " << load;
        ASSERT_NE(copy, level);
        Scene* played = copy->scene;
        // the same GameObjects with the same ids (the copy's own Scene: a load builds a new one)
        EXPECT_EQ(childNames(played, nested), (std::vector<std::string>{"Body", "Shadow"})) << "load " << load;
        EXPECT_EQ(childNames(played, rootInstance), (std::vector<std::string>{"Body", "Hat", "Shadow"})) << "load " << load;
        EXPECT_EQ(childNames(played, player), childNames(scene, player)) << "load " << load;
        EXPECT_EQ(branchOf(played, player), branchOf(scene, player)) << "load " << load;
        EXPECT_EQ(branchOf(played, rootInstance), branchOf(scene, rootInstance)) << "load " << load;
        EXPECT_EQ(copy->entities.size(), level->entities.size()) << "load " << load;
        // the scene's override holds
        const Entity playedShadow = childNamed(played, nested, "Shadow");
        ASSERT_EQ(playedShadow, shadow) << "load " << load;
        EXPECT_EQ(played->getComponent<Transform>(playedShadow).position, Vector3(3, 4, 0)) << "load " << load;
        // the instance roots still name their prefab
        for (Entity instanceRoot : {nested, rootInstance}) {
            const PrefabComponent* link = played->findComponent<PrefabComponent>(instanceRoot);
            ASSERT_NE(link, nullptr) << "load " << load;
            EXPECT_EQ(fs::path(link->path), prefabPath) << "load " << load;
        }
    }

    PlaySessionTestAccess::cleanup(project);
    level = project.getScene(sceneId);
    ASSERT_NE(level, nullptr);
    level->playStateSnapshot = YAML::Node();
    jasperengine::editor::test::closeProject(project);
}

// ---- persistence: the DontDestroyOnLoad scene of a Play session ------------------------------

TEST(PersistentPlayScene, HierarchyRowAndSelectionFollowTheMove) {
    Project project;
    Scene* played = new Scene();
    SceneProject& menu = addScene(project, 910, "Menu");
    menu.scene = played;
    menu.sceneType = SceneType::SCENE_2D;
    const Entity manager = played->createEntity();
    played->addComponent<Transform>(manager, Transform());
    played->setEntityName(manager, "Manager");
    menu.entities = {manager};
    menu.selectedEntities = {manager};
    PlaySessionTestAccess::beginSession(project, 910);
    PlaySessionTestAccess::markStarted(project);
    findScene(project, 910)->playState = ScenePlayState::PLAYING;
    PlaySessionTestAccess::setInspectedScene(project, 910);
    const std::vector<Scene*> previousScenes = Engine::getSceneLayers();
    Engine::removeAllScenes();
    Engine::setScene(played);

    Scene* persistent = PlaySessionTestAccess::createPersistent(project);
    ASSERT_NE(persistent, nullptr);
    Engine::addSceneLayer(persistent);
    const uint32_t persistentId = project.getPersistentPlaySceneId();
    ASSERT_NE(persistentId, NULL_PROJECT_SCENE);
    EXPECT_TRUE(project.isPersistentPlayScene(persistentId));
    SceneProject* persistentProject = project.getScene(persistentId);
    ASSERT_NE(persistentProject, nullptr);
    EXPECT_EQ(persistentProject->name, "DontDestroyOnLoad");
    EXPECT_EQ(persistentProject->playState, ScenePlayState::PLAYING);

    ObjectManager::setMoveListener([&project](Scene* from, Scene* to, const std::unordered_map<Entity, Entity>& moved) {
        PlaySessionTestAccess::objectsMoved(project, from, to, moved);
    });
    const std::vector<Entity> moved = ObjectManager::moveToScene(played, manager, persistent);
    ObjectManager::setMoveListener(nullptr);
    ASSERT_EQ(moved.size(), 1u);
    SceneProject* menuNow = findScene(project, 910);
    EXPECT_TRUE(menuNow->entities.empty()) << "it left the Menu's list";
    EXPECT_TRUE(menuNow->selectedEntities.empty());
    EXPECT_EQ(persistentProject->entities, moved) << "listed (editable) in the persistent scene";
    EXPECT_EQ(persistentProject->selectedEntities, moved) << "the selection follows";
    EXPECT_EQ(PlaySessionTestAccess::inspectedScene(project), persistentId) << "and the Inspector";

    const std::vector<SceneProject*> layers = project.getRunningRuntimeLayerScenes(910);
    ASSERT_FALSE(layers.empty());
    EXPECT_EQ(layers.back(), persistentProject);

    HierarchyWindow window(&project, nullptr);
    TreeNode root;
    HierarchyTestAccess::rebuild(window, menuNow, root);
    ASSERT_FALSE(root.children.empty());
    const TreeNode& row = root.children.back();
    EXPECT_TRUE(row.isPersistent) << "the last root row";
    EXPECT_EQ(row.name, "DontDestroyOnLoad");
    EXPECT_EQ(row.runtimeSceneId, persistentId);
    ASSERT_EQ(row.children.size(), 1u);
    EXPECT_EQ(row.children.front().name, "Manager");
    EXPECT_EQ(row.children.front().id, moved[0]);

    Engine::removeAllScenes();
    PlaySessionTestAccess::cleanup(project);
    findScene(project, 910)->scene = nullptr;
    delete played;
    for (size_t i = 0; i < previousScenes.size(); i++) {
        if (i == 0) Engine::setScene(previousScenes[i]);
        else Engine::addSceneLayer(previousScenes[i]);
    }
}

// #1081: a DontDestroyOnLoad in the init of the played stack's child scene (a popup singleton in
// the UI scene) makes the persistent scene before Play's start adds that child as a layer; the
// start puts the persistent scene back above it (Lua API guide 2.8.1), as an exported game's
// first load does (PersistenceTest.LayerOrder)
TEST(PersistentPlayScene, StaysAboveThePlayedStacksChildScenes) {
    Project project;
    Scene* played = new Scene();
    Scene* child = new Scene();
    addScene(project, 920, "Boot");
    addScene(project, 921, "BootUI");
    SceneProject* boot = findScene(project, 920);
    boot->scene = played;
    boot->sceneType = SceneType::SCENE_3D;
    boot->childScenes.push_back(ChildSceneRef{921, true});
    SceneProject* bootUI = findScene(project, 921);
    bootUI->scene = child;
    bootUI->sceneType = SceneType::SCENE_UI;
    PlaySessionTestAccess::beginSession(project, 920);
    PlaySessionTestAccess::addStartedScene(project, 921);
    findScene(project, 920)->playState = ScenePlayState::PLAYING;
    const std::vector<Scene*> previousScenes = Engine::getSceneLayers();
    Engine::removeAllScenes();
    Engine::setScene(played);

    // the child's scripts ran: their DontDestroyOnLoad made the persistent scene
    SceneManager::setPersistentSceneFactory([&project]() { return PlaySessionTestAccess::createPersistent(project); }, [](Scene*) {});
    Scene* persistent = SceneManager::ensurePersistentScene();
    ASSERT_NE(persistent, nullptr);

    PlaySessionTestAccess::finalizeStart(project, findScene(project, 920));
    EXPECT_EQ(Engine::getSceneLayers(), (std::vector<Scene*>{played, child, persistent}))
        << "the persistent scene draws above the child scene's UI";

    Engine::removeAllScenes();
    PlaySessionTestAccess::cleanup(project);
    SceneManager::setPersistentSceneFactory(nullptr, nullptr);
    EXPECT_EQ(SceneManager::getPersistentScene(), nullptr);
    findScene(project, 920)->scene = nullptr;
    findScene(project, 921)->scene = nullptr;
    delete played;
    delete child;
    for (size_t i = 0; i < previousScenes.size(); i++) {
        if (i == 0) Engine::setScene(previousScenes[i]);
        else Engine::addSceneLayer(previousScenes[i]);
    }
}

// ---- the Game view's Input Scheme (input-device-awareness AC16) -------------------------------

// the toolbar's choice is a workspace preference, forced at Play start (at once during Play) and
// independent of Simulate Touch
TEST(GameWindowTest, InputSchemeMenu) {
    const fs::path dir = tempDir("input-scheme");
    InputSchemeTracker::setOverride(std::nullopt);
    InputSchemeTracker::reset(false);
    {
        Project project;
        PlaySessionTestAccess::setProjectPath(project, dir);
        EXPECT_EQ(project.settings().getInputSchemeOverride(), "auto");
        ASSERT_TRUE(GameWindow::chooseInputScheme(&project, "gamepad"));
        EXPECT_FALSE(GameWindow::chooseInputScheme(&project, "joystick"));
        EXPECT_EQ(project.settings().getInputSchemeOverride(), "gamepad");
        EXPECT_FALSE(project.settings().isSimulateTouch());
        // edit mode: nothing forced until Play starts
        EXPECT_FALSE(InputSchemeTracker::getOverride().has_value());

        {
            // closed before the next save: Windows cannot replace a file a reader holds open
            std::ifstream file(Workspace::getUserDirectory(dir) / "workspace.yaml");
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            EXPECT_NE(text.find("inputScheme: gamepad"), std::string::npos) << text;
            EXPECT_NE(text.find("simulateTouch: false"), std::string::npos) << text;
        }

        // Play start (Project::start: applyInputSchemeOverride, then the input reset)
        project.settings().applyInputSchemeOverride();
        InputSchemeTracker::reset(false);
        EXPECT_EQ(InputSchemeTracker::getOverride().value_or(InputScheme::KeyboardMouse), InputScheme::Gamepad);
        EXPECT_EQ(InputSchemeTracker::getCurrent(), InputScheme::Gamepad);

        // during Play a choice applies at once
        Scene* playedScene = new Scene();
        addScene(project, 950, "Played").scene = playedScene;
        PlaySessionTestAccess::beginSession(project, 950);
        ASSERT_TRUE(GameWindow::chooseInputScheme(&project, "touch"));
        EXPECT_EQ(InputSchemeTracker::getOverride().value_or(InputScheme::KeyboardMouse), InputScheme::Touch);
        ASSERT_TRUE(GameWindow::chooseInputScheme(&project, "auto"));
        EXPECT_FALSE(InputSchemeTracker::getOverride().has_value());
        ASSERT_TRUE(GameWindow::chooseInputScheme(&project, "keyboard_mouse"));
        PlaySessionTestAccess::endSession(project);
        findScene(project, 950)->scene = nullptr;
        delete playedScene;
    }
    // a new session of the editor reads it back
    Workspace workspace;
    workspace.load(dir);
    EXPECT_EQ(workspace.getInputScheme(), "keyboard_mouse");
    InputSchemeTracker::setOverride(std::nullopt);
    InputSchemeTracker::reset(false);
    fs::remove_all(dir);
}

// a simulated phone turns Simulate Touch on; without it again, it is what the user had, also in a later session
TEST(GameWindowTest, SimulateTouchComesBackWithoutThePhone) {
    for (const bool had : {false, true}) {
        const fs::path dir = tempDir("device-touch");
        Workspace workspace;
        {
            Project project;
            PlaySessionTestAccess::setProjectPath(project, dir);
            project.settings().setSimulateTouch(had);
            GameWindow::takeDeviceTouch(&project, true);
            EXPECT_TRUE(project.settings().isSimulateTouch());
            workspace.load(dir);
            EXPECT_TRUE(workspace.isSimulateTouch());
            EXPECT_EQ(workspace.getTouchBeforeDevice(), std::optional<bool>(had));
        }
        Project reopened;
        PlaySessionTestAccess::setProjectPath(reopened, dir);
        reopened.settings().setSimulateTouch(!had);     // the toolbar's button, with the phone
        reopened.settings().setTouchBeforeDevice(workspace.getTouchBeforeDevice());
        GameWindow::takeDeviceTouch(&reopened, false);
        EXPECT_EQ(reopened.settings().isSimulateTouch(), had);
        workspace.load(dir);
        EXPECT_EQ(workspace.isSimulateTouch(), had);
        EXPECT_FALSE(workspace.getTouchBeforeDevice().has_value());
        // no phone had turned it on: a choice of the user's stays
        reopened.settings().setSimulateTouch(true);
        GameWindow::takeDeviceTouch(&reopened, false);
        EXPECT_TRUE(reopened.settings().isSimulateTouch());
        fs::remove_all(dir);
    }
}


// ---- a paused Play holds the Text Effects ------------------------------------------------------

namespace {

    Entity playPauseWaveText(Scene& scene, const std::string& text, bool autoPlay){
        Entity entity = scene.createEntity();
        scene.addComponent<Transform>(entity, Transform());
        scene.addComponent<RectTransformComponent>(entity, RectTransformComponent());
        scene.addComponent<UIComponent>(entity, UIComponent());
        TextComponent component;
        component.text = text;
        component.fontSize = 20;
        scene.addComponent<TextComponent>(entity, component);
        TextEffectComponent effect;
        TextEffects::setType(effect.layers[0], TextEffectType::Wave);
        effect.layers[0].duration = 1.0f;
        effect.autoPlay = autoPlay;   // (useUnscaledTime, the default: the editor's pause is no time scale 0)
        scene.addComponent<TextEffectComponent>(entity, effect);
        return entity;
    }

    std::vector<Vector3> playPausePositions(Scene& scene, Entity entity){
        Buffer& buffer = scene.getComponent<UIComponent>(entity).buffer;
        Attribute* attribute = buffer.getAttribute(AttributeType::POSITION);
        std::vector<Vector3> out;
        for (unsigned int i = 0; attribute && i < attribute->getCount(); i++)
            out.push_back(buffer.getVector3(attribute, i));
        return out;
    }

}

// Owner decision 2026-12-06 (found by #802): the editor's Pause held the Text Effects as edit mode
// does, the plain text while paused, then an Auto Play effect started again from 0 on Resume and a
// script-started one stayed stopped. A paused Play keeps the frame it paused on and goes on from it
TEST(PlayPause, TextEffectsKeepTheirPoseAndGoOnFromIt) {
    Project project;
    SceneProject& played = addScene(project, 531, "Effects");
    played.scene = new Scene();
    Scene& scene = *played.scene;
    Entity camera = scene.createEntity();
    scene.addComponent<Transform>(camera, Transform());
    CameraComponent cameraComponent;
    cameraComponent.type = CameraType::CAMERA_UI;
    scene.addComponent<CameraComponent>(camera, cameraComponent);
    scene.setCamera(camera);
    const Entity autoPlayed = playPauseWaveText(scene, "Auto", true);
    const Entity scripted = playPauseWaveText(scene, "Script", false);
    UISystem& ui = *scene.getSystem<UISystem>();

    played.playState = ScenePlayState::PLAYING;
    PlaySessionTestAccess::beginSession(project, 531);
    ui.update(0.0);
    TextEffect(&scene, scripted).play();
    ui.update(0.0);
    ui.update(0.3);
    const std::vector<Vector3> autoPose = playPausePositions(scene, autoPlayed);
    const std::vector<Vector3> scriptPose = playPausePositions(scene, scripted);
    ASSERT_FALSE(autoPose.empty());
    ASSERT_FALSE(scriptPose.empty());

    project.pause(531);
    ASSERT_EQ(played.playState, ScenePlayState::PAUSED);
    // a paused Play's frames still update the scene
    ui.update(0.25);
    ui.update(0.25);
    EXPECT_EQ(playPausePositions(scene, autoPlayed), autoPose) << "the Auto Play effect keeps its pose while paused";
    EXPECT_EQ(playPausePositions(scene, scripted), scriptPose) << "the script's effect keeps its pose while paused";
    EXPECT_NEAR(scene.getComponent<TextEffectComponent>(autoPlayed).time, 0.3, 1e-9);
    EXPECT_NEAR(scene.getComponent<TextEffectComponent>(scripted).time, 0.3, 1e-9);

    project.resume(531);
    ui.update(0.2);
    for (Entity entity : {autoPlayed, scripted}){
        const TextEffectComponent& effect = scene.getComponent<TextEffectComponent>(entity);
        EXPECT_TRUE(effect.playing) << "it plays on after Resume";
        EXPECT_NEAR(effect.time, 0.5, 1e-9) << "it goes on from the paused time, not from 0";
    }
    EXPECT_NE(playPausePositions(scene, autoPlayed), autoPose) << "and moves again";

    PlaySessionTestAccess::endSession(project);
    Engine::pauseGameEvents(false);
}


// ---- a paused Play holds every clock and system, a Step runs one frame ------------------------------

namespace {

    // The engine's frames over a played scene, as the editor's Play runs them, at a fixed 1/60 s
    class PlayPauseFrames {
    public:
        explicit PlayPauseFrames(Scene& scene){
            Engine::removeAllScenes();
            Engine::setScene(&scene);
            Engine::pauseGameEvents(false);
            Engine::setFixedDeltatime(1.0 / 60.0);
        }
        ~PlayPauseFrames(){
            Engine::removeAllScenes();
            Engine::setFixedDeltatime(0.0);
            Engine::pauseGameEvents(!eventsWereEnabled);
            for (size_t i = 0; i < previous.size(); i++){
                if (i == 0) Engine::setScene(previous[i]);
                else Engine::addSceneLayer(previous[i]);
            }
        }
        void run(int frames){
            for (int i = 0; i < frames; i++) Engine::systemUpdate();
        }
        // the Step button: one frame of the paused game, as App's loop draws it
        void step(Project& project, uint32_t sceneId){
            project.step(sceneId);
            ASSERT_TRUE(project.beginStepFrame(sceneId));
            Engine::systemUpdate();
            project.endStepFrame(sceneId);
        }

    private:
        std::vector<Scene*> previous = Engine::getSceneLayers();
        bool eventsWereEnabled = Engine::onUpdate.isEnabled();
    };

    std::vector<Entity> playPauseSorted(std::vector<Entity> entities){
        std::sort(entities.begin(), entities.end());
        return entities;
    }

}

// Owner decision 2026-12-08 (the family of #818): a paused Play's frames ran the game's update with
// the full frame delta, so Time.time, Time.frameCount and Time.fixedTime went on while paused and
// jumped on Resume, and whatever counts the game delta without a pause flag of its own (a delayed
// Destroy here) went on too
TEST(PlayPause, GameClocksHoldStepOneFrameAndResumeWithoutAJump) {
    Project project;
    SceneProject& played = addScene(project, 532, "Clocks");
    played.scene = new Scene();
    Scene& scene = *played.scene;
    const Entity doomed = scene.createEntity();
    scene.addComponent<Transform>(doomed, Transform());
    // a tween (Actions hold on their own pause flag too)
    const Entity mover = scene.createEntity();
    scene.addComponent<Transform>(mover, Transform());
    PositionTween tween(&scene);
    tween.setTarget(mover);
    tween.setAction(Vector3(0.0f, 0.0f, 0.0f), Vector3(600.0f, 0.0f, 0.0f), 10.0f);
    const auto moved = [&scene, mover](){ return scene.getComponent<Transform>(mover).position.x; };
#ifdef JASPERENGINE_PHYSICS_2D
    // a falling body: each physics step adds gravity x the fixed step to its speed
    scene.getSystem<PhysicsSystem>()->setGravity2D(0.0f, -10.0f);
    const Entity ball = scene.createEntity();
    scene.addComponent<Transform>(ball, Transform());
    Rigidbody2DComponent body;
    body.type = BodyType::DYNAMIC;
    body.colliders.resize(1);
    body.colliders[0].type = Collider2DType::CIRCLE;
    body.colliders[0].radius = 10.0f;
    scene.addComponent<Rigidbody2DComponent>(ball, body);
    const auto fall = [&scene, ball](){ return Rigidbody2D(&scene, ball).getLinearVelocity().y; };
#endif
    played.playState = ScenePlayState::PLAYING;
    PlaySessionTestAccess::beginSession(project, 532);
    {
        PlayPauseFrames frames(scene);
        tween.start();
        frames.run(3);
#ifdef JASPERENGINE_PHYSICS_2D
        // what one frame (one fixed step) does to its speed
        const float before = fall();
        frames.run(1);
        const float speed = fall();
        const float oneStep = speed - before;
        ASSERT_LT(oneStep, 0.0f) << "the body falls";
#endif
        // ten frames of game time
        ObjectManager::destroy(&scene, doomed, 10.0f / 60.0f);
        const double time = Engine::getGameTime();
        const uint64_t count = Engine::getGameFrames();
        const double fixed = Engine::getFixedTime();
        const double frame = 1.0 / 60.0;
        const float tweened = moved();
        ASSERT_GT(tweened, 0.0f) << "the tween runs";

        project.pause(532);
        ASSERT_EQ(played.playState, ScenePlayState::PAUSED);
        frames.run(20);
#ifdef JASPERENGINE_PHYSICS_2D
        EXPECT_EQ(fall(), speed) << "no physics step while paused";
#endif
        EXPECT_EQ(Engine::getGameTime(), time) << "Time.time holds while paused";
        EXPECT_EQ(Engine::getGameFrames(), count) << "Time.frameCount holds while paused";
        EXPECT_EQ(Engine::getFixedTime(), fixed) << "Time.fixedTime holds while paused";
        EXPECT_EQ(Engine::getDeltatime(), 0.0f) << "Time.deltaTime is 0 while paused";
        EXPECT_TRUE(scene.isEntityCreated(doomed)) << "a delayed Destroy waits for game time";
        EXPECT_EQ(moved(), tweened) << "the tween holds while paused";

        frames.step(project, 532);
        EXPECT_NEAR(Engine::getGameTime(), time + frame, 1e-9) << "Step runs one frame";
        EXPECT_EQ(Engine::getGameFrames(), count + 1);
        EXPECT_NEAR(Engine::getFixedTime(), fixed + Engine::getUpdateTime(), 1e-9) << "and its fixed step";
#ifdef JASPERENGINE_PHYSICS_2D
        EXPECT_NEAR(fall(), speed + oneStep, std::fabs(oneStep) * 1e-3f) << "one physics step";
#endif
        const float stepped = moved();
        EXPECT_GT(stepped, tweened) << "the tween takes the Step's frame";
        frames.run(20);
        EXPECT_NEAR(Engine::getGameTime(), time + frame, 1e-9) << "then holds again";
        EXPECT_EQ(moved(), stepped);

        project.resume(532);
        frames.run(1);
        EXPECT_NEAR(Engine::getGameTime(), time + 2.0 * frame, 1e-9) << "Resume goes on from there, the pause is no game time";
        EXPECT_EQ(Engine::getGameFrames(), count + 2);
        EXPECT_TRUE(scene.isEntityCreated(doomed)) << "two of its ten frames went by";
        EXPECT_NEAR(moved() - stepped, stepped - tweened, 1e-3f) << "the tween goes on, a frame's worth";
        frames.run(10);
        EXPECT_FALSE(scene.isEntityCreated(doomed)) << "and it goes when its game time is up";
    }
    ObjectManager::forgetScene(&scene);
    PlaySessionTestAccess::endSession(project);
    Engine::pauseGameEvents(false);
}

// The held game clock and #574's frame caps: a pause right after a load takes none of the load's
// smooth-start frames (they are frames that run the game), and the first frame after the pause,
// which measured it, is capped at the fixed step like a load's or a resume's
TEST(PlayPause, HeldFramesKeepTheSmoothStartAndTheFrameAfterIsCapped) {
    Project project;
    SceneProject& played = addScene(project, 533, "SmoothStart");
    played.scene = new Scene();
    played.playState = ScenePlayState::PLAYING;
    PlaySessionTestAccess::beginSession(project, 533);
    // After warmup stm_diff returns at least one nanosecond. Cap every raw frame
    // below that tick so it lasts four steps unless pause or smooth start caps it at one.
    constexpr float step = 0.2e-9f;
    constexpr float slow = step * 4;
    const int savedFrames = Time::getSmoothStartFrames();
    std::vector<double> deltas;
    {
        PlayPauseFrames frames(*played.scene);
        // A fraction of a normal frame carried in here would be millions of these steps.
        const auto savedTiming = EngineTestAccess::setFrameTiming({step, slow, 0.0, 1.0});
        Engine::setFixedDeltatime(0.0);
        Engine::onUpdate.add("playpause-smooth-start", std::function<void()>([&deltas](){
            deltas.push_back(Engine::getDeltatime());
        }));
        const auto loadPauseResume = [&](int smoothStartFrames){
            Time::setSmoothStartFrames(smoothStartFrames);
            frames.run(1);
            Engine::markLevelLoad();
            project.pause(533);
            frames.run(3);
            project.resume(533);
            deltas.clear();
            frames.run(smoothStartFrames + 2);
            return deltas;
        };
        const std::vector<double> plain = loadPauseResume(0);
        const std::vector<double> smooth = loadPauseResume(2);
        Engine::onUpdate.remove("playpause-smooth-start");
        Time::setSmoothStartFrames(savedFrames);
        EngineTestAccess::setFrameTiming(savedTiming);
        EXPECT_EQ(plain, (std::vector<double>{step, slow})) << "only the first frame after a pause is capped";
        EXPECT_EQ(smooth, (std::vector<double>{step, step, slow, slow})) << "paused frames consume no smooth-start frame";
    }
    PlaySessionTestAccess::endSession(project);
    Engine::pauseGameEvents(false);
}

// Owner decision 2026-12-08: a paused Play put the Splines in edit mode, which places the prefab
// pieces again: on Pause, on each Step and on Resume they were destroyed and made anew, and what the
// game did to them was gone
TEST(PlayPause, SplinePrefabPiecesStayAsTheGameLeftThem) {
    PrefabManager::registerPrefab("playpause/post.prefab", [](Scene* scene, Entity root){
        if (!scene->findComponent<Transform>(root)) scene->addComponent<Transform>(root, Transform());
    });
    Project project;
    SceneProject& played = addScene(project, 533, "Splines");
    played.scene = new Scene();
    Scene& scene = *played.scene;
    const Entity fence = scene.createEntity();
    scene.addComponent<Transform>(fence, Transform());
    std::vector<spline::SplineKnot> knots(3);
    for (size_t i = 0; i < knots.size(); i++) knots[i].position = Vector3(10.0f * (float)i, 0.0f, 0.0f);
    SplineComponent curve;
    curve.spline.setKnots(knots);
    scene.addComponent<SplineComponent>(fence, curve);
    SplineInstantiateComponent instantiate;
    SplinePoolEntry post;
    post.asset.path = "playpause/post.prefab";
    instantiate.items.push_back(post);
    instantiate.spacing = 5.0f;
    scene.addComponent<SplineInstantiateComponent>(fence, instantiate);
    SplineSystem& splines = *scene.getSystem<SplineSystem>();
    splines.rebuildNow(fence);
    const std::vector<Entity> pieces = playPauseSorted(splines.getGeneratedEntities(fence));
    ASSERT_GE(pieces.size(), 2u);

    played.playState = ScenePlayState::PLAYING;
    PlaySessionTestAccess::beginSession(project, 533);
    {
        PlayPauseFrames frames(scene);
        frames.run(2);
        // the game moved a piece
        scene.getComponent<Transform>(pieces[0]).position.y = 4.0f;
        frames.run(1);
        const auto stays = [&](const char* when){
            // (a rebuild that was started is finished here: it would replace the pieces)
            splines.rebuildNow(fence);
            EXPECT_EQ(playPauseSorted(splines.getGeneratedEntities(fence)), pieces) << when;
            ASSERT_TRUE(scene.isEntityCreated(pieces[0])) << when;
            EXPECT_EQ(scene.getComponent<Transform>(pieces[0]).position.y, 4.0f) << when << ": the game's move stays";
        };

        project.pause(533);
        frames.run(2);
        EXPECT_FALSE(splines.isRebuildPending(fence)) << "a paused Play rebuilds nothing";
        stays("paused");
        frames.step(project, 533);
        frames.run(1);
        stays("after a Step");
        project.resume(533);
        frames.run(2);
        stays("resumed");
    }
    PlaySessionTestAccess::endSession(project);
    Engine::pauseGameEvents(false);
}

#if JASPERENGINE_VOXEL
// Owner decision 2026-12-08: a paused Play put the Voxel Volumes in edit mode, which swaps Play's copy
// of the tables for the asset's: what the game dug was not shown while paused and was lost on Resume
// (a new copy of the asset) and on each Step
TEST(PlayPause, VoxelVolumesKeepThePlayCopyTheGameEdited) {
    voxel::VolumeDesc desc;
    desc.dimensions = voxel::Int3{32, 32, 32};
    voxel::GeneratorDesc generator;
    generator.kind = "empty";
    const std::shared_ptr<VoxelAsset> asset = VoxelAssets::create("mem://playpause", desc, generator, 1);
    Project project;
    SceneProject& played = addScene(project, 534, "Voxels");
    played.scene = new Scene();
    Scene& scene = *played.scene;
    const Entity volume = scene.createEntity();
    scene.addComponent<Transform>(volume, Transform());
    VoxelVolumeComponent component;
    component.volumeData.path = "mem://playpause";
    component.collision = false;
    scene.addComponent<VoxelVolumeComponent>(volume, component);
    VoxelSystem& voxels = *scene.getSystem<VoxelSystem>();

    played.playState = ScenePlayState::PLAYING;
    PlaySessionTestAccess::beginSession(project, 534);
    {
        PlayPauseFrames frames(scene);
        frames.run(1);
        voxel::Store* const copy = voxels.getStore(volume);
        ASSERT_NE(copy, nullptr);
        ASSERT_NE(copy, asset->store.get()) << "Play works on a copy";
        voxel::EditOp op;
        op.kind = voxel::EditKind::Add;
        op.shape.kind = voxel::ShapeKind::Sphere;
        op.shape.center = voxel::Vec3d{16.0, 16.0, 16.0};
        op.shape.radius = 6.0;
        ASSERT_TRUE(voxels.edit(volume, std::span<const voxel::EditOp>(&op, 1), voxel::EditOptions{}).ok);
        frames.run(1);

        project.pause(534);
        frames.run(2);
        EXPECT_EQ(voxels.getStore(volume), copy) << "a paused Play shows the copy the game edited";
        frames.step(project, 534);
        EXPECT_EQ(voxels.getStore(volume), copy) << "a Step goes on with it";
        project.resume(534);
        frames.run(2);
        EXPECT_EQ(voxels.getStore(volume), copy) << "and Resume";
        voxels.finishPendingWork();
    }
    PlaySessionTestAccess::endSession(project);
    Engine::pauseGameEvents(false);
}
#endif

}  // namespace PlayStartupScenesTest_cpp
