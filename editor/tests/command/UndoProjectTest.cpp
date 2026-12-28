// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S24 on a headless Project (tools/fixtures/prefab-runtime copied to a temp dir): no-op drops of
// real commands, selection steps, the prefab override matrix (R31, AC14) and the Play Mode
// Changes review (R26-R29, AC13).

#include "UndoFakeCommand.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/Transform.h"

#include "PrefabStage.h"
#include "Project.h"
#include "StreamMigrations.h"
#include "asset/AssetRefEditor.h"
#include "asset/AssetRefSchema.h"
#include "command/PlayChangeReview.h"
#include "command/CommandGroup.h"
#include "command/MadeFiles.h"
#include "command/PrefabEditUndo.h"
#include "command/type/AddComponentCmd.h"
#include "command/type/AssetRefCmds.h"
#include "command/type/ComponentValuesCmd.h"
#include "command/type/CreateDirCmd.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/CreateMaterialFileCmd.h"
#include "command/type/CreatePrefabCmd.h"
#include "command/type/CreatePrefabVariantAssetCmd.h"
#include "command/type/DeleteEntityCmd.h"
#include "command/type/EntityNameCmd.h"
#include "command/type/EntityStateCmd.h"
#include "command/type/ForkShaderCmd.h"
#include "command/type/MultiPropertyCmd.h"
#include "command/type/ObjectTransformCmd.h"
#include "command/type/PropertyCmd.h"
#include "command/type/RemoveComponentCmd.h"
#include "command/type/SetAssetMetaCmd.h"
#include "command/type/WriteFilesCmd.h"
#include "io/AtomicFile.h"
#include "log/LogSinks.h"
#include "log/Logger.h"
#include "Stream.h"
#include "reload/HotReloadService.h"
#include "diag/HangWatchdog.h"
#include "pose/HumanoidMapIO.h"
#include "pose/PoseRigProvider.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/TransformPropagation.h"
#include "texture/TextureCookQueue.h"
#include "support/EditorTestSupport.h"
#include "util/ProjectUtils.h"

#include "support/TestTempDir.h"
#include "util/AssetDatabase.h"
#include "util/Prefab.h"
#include "project/ProjectSettings.h"
#include "pixelart/PixelArtSettings.h"
#include "project/ProjectPrefabs.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace UndoProjectTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    constexpr Entity GAME = 1001;       // a plain GameObject
    constexpr Entity SPAWNER = 1002;    // a plain GameObject
    constexpr Entity ENEMY = 1003;      // a prefab instance root (Enemy.prefab)
    constexpr Entity BODY = 1004;       // a GameObject of that instance, from the prefab

    // The fixture project, loaded as the CLI's scene-dump loads one
    class UndoProjectTest : public ::testing::Test {
    protected:
        UndoStatics statics;
        jasperengine::test::TestTempDir dir{"undo"};
        std::unique_ptr<Project> project;
        SceneProject* scene = nullptr;
        uint32_t sceneId = 0;

        void SetUp() override {
            fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", dir.path(),
                     fs::copy_options::recursive | fs::copy_options::overwrite_existing);
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
            for (SceneProject& candidate : project->getScenes()) {
                if (!candidate.filepath.empty() && !candidate.scene) {
                    project->loadScene(candidate.filepath, false, false, true);
                }
            }
            for (SceneProject& candidate : project->getScenes()) {
                if (candidate.scene && candidate.name == "Main Scene") scene = &candidate;
            }
            ASSERT_NE(scene, nullptr);
            sceneId = scene->id;
            project->setSelectedSceneId(sceneId);
            scene->isModified = false;
        }
        void TearDown() override {
            PlayChangeReview::get().discardAll();
            // closes the scenes and their histories as a project switch does
            if (project) closeProject(*project);
            project.reset();
        }

        CommandHistory* history() { return CommandHandle::get(sceneId); }
        Vector3 position(Entity entity) { return scene->scene->getComponent<Transform>(entity).position; }
        Prefab::ObjectOverrides overrides(Entity entity) {
            Prefab::ObjectOverrides out;
            project->prefabs().getPrefabEditOverrides(sceneId, entity, out);
            return out;
        }
        static bool same(const Prefab::ObjectOverrides& a, const Prefab::ObjectOverrides& b) {
            return a.properties == b.properties && a.state == b.state && a.addedComponents == b.addedComponents &&
                a.removedComponents == b.removedComponents;
        }
        std::string encoded(Entity entity) {
            // without the project context: a prefab member is encoded too (with it, its prefab holds it)
            return YAML::Dump(Stream::encodeEntity(entity, scene->scene, nullptr, nullptr));
        }

        // Play as the CLI's playStart/playStop emulate it: the snapshot, the history's floor,
        // and Stop's capture, restore and review
        void beginPlay() {
            scene->playStateSnapshot = Stream::encodePlaySnapshot(nullptr, scene);
            scene->playPrefabState = project->prefabs().capturePlayPrefabState(scene);
            const std::vector<Entity> alive = scene->scene->getEntityList();
            scene->playStateEntities = std::set<Entity>(alive.begin(), alive.end());
            scene->playStateModified = scene->isModified;
            history()->beginPlaySession();
            scene->playState = ScenePlayState::PLAYING;
        }
        void stopPlay() {
            PlayChangeReview::get().capture(project.get(), scene);
            scene->isModified = scene->playStateModified;
            const bool restored = project->restorePlaySnapshot(scene);
            scene->playState = ScenePlayState::STOPPED;
            history()->endPlaySession(restored);
            ASSERT_TRUE(restored);
            PlayChangeReview::get().afterRestore(project.get(), scene);
        }
    };

    // Skip This Step (#1640) on a step that also edited the scene, as an agent's batch does
    class SkippedStepTests : public UndoProjectTest {
    protected:
        std::vector<UndoPrompt::Question> questions;
        fs::path file;

        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(UndoProjectTest::SetUp());
            UndoPrompt::ask = [this](UndoPrompt::Question question) { questions.push_back(std::move(question)); };
            UndoTimeline::setProjectHistory(project->getProjectCommandHistory());
            file = dir.path() / "shared.lua";
            dir.write(file, "before");
        }
        void run(Command* edit) {
            std::vector<std::unique_ptr<Command>> both;
            both.emplace_back(edit);
            both.push_back(std::make_unique<WriteFilesCmd>(std::vector<WriteFilesCmd::Item>{{file, "after"}}, nullptr));
            ASSERT_TRUE(history()->addCommandNoMerge(new CommandGroup(std::move(both), "Batch", false)));
        }
    };

    // Retarget References (#1713) on a closed scene, prefab and material naming one texture
    class RetargetedFilesTest : public SkippedStepTests {
    protected:
        static constexpr const char* SCENE = "Closed.scene";
        static constexpr const char* PREFAB = "prefabs/Closed.prefab";
        static constexpr const char* MATERIAL = "assets/Closed.material";
        const std::vector<std::string> owners{SCENE, PREFAB, MATERIAL};
        std::map<std::string, std::string> before, after;     // the files' bytes around the step
        std::vector<AssetRefTarget> targets;

        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(SkippedStepTests::SetUp());
            for (const char* name : {"old", "new", "theirs"}) put(std::string("assets/textures/") + name + ".png", name);
            const std::string mask = "{textureType: 2D, source: path, path: textures/old.png}";
            const std::string lamp = "  - type: Entity\n    entity: 1001\n    name: Lamp\n    components:\n      transform:\n"
                                     "        position: [0, 0, 0]\n      light:\n        spotMask: " + mask + "\n";
            before[SCENE] = "guid: c0c0c0c0c0c0c0c0c0c0c0c0c0c00001\nid: 7\nname: Closed\nscene:\n  backgroundColor: [0, 0, 0, 1]\n"
                            "sceneType: scene_3d\nentities:\n" + lamp;
            before[PREFAB] = "type: Prefab\nversion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Prefab)) +
                             "\nguid: c0c0c0c0c0c0c0c0c0c0c0c0c0c00002\nnextEntity: 1010\nroot: 1001\nmembers:\n" + lamp;
            before[MATERIAL] = "guid: c0c0c0c0c0c0c0c0c0c0c0c0c0c00003\nname: Closed\nbaseColorTexture: " + mask + "\n";
            for (const auto& [owner, bytes] : before) put(owner, bytes);
            project->refreshAssetDatabase(true);
            for (const std::string& owner : owners) {
                before[owner] = text(owner);
                addTargets(owner);
            }
            ASSERT_EQ(targets.size(), owners.size());
        }
        void TearDown() override {
            io::setAtomicFileFaultInjector(nullptr);
            SkippedStepTests::TearDown();
        }

        std::string text(const std::string& relative) { return dir.read(dir.path() / relative); }
        void put(const std::string& relative, const std::string& bytes) { dir.write(dir.path() / relative, bytes); }
        CommandHistory* files() { return project->getProjectCommandHistory(); }
        void addTargets(const std::string& owner) {
            const AssetRefEmitter emit = [&](const AssetRefFound& found) {
                if (found.ref.path == "textures/old.png") targets.push_back({owner, found.site.locator(found.scope), found.site.ordinal});
            };
            const YAML::Node root = YAML::Load(before[owner]);
            if (owner == MATERIAL) AssetRefSchema::extractMaterialFileRefs(root, emit);
            else AssetRefSchema::extractDocumentRefs(root, owner == PREFAB, emit);
        }
        bool retarget(std::string* error = nullptr) {
            const std::string to = "assets/textures/new.png";
            auto report = std::make_shared<AssetRefCmdReport>();
            const bool done = files()->addCommandNoMerge(new RetargetAssetRefsCmd(project.get(), targets, AssetRef(to, project->getAssetDatabase().getAssetGuid(to)), report));
            if (error) *error = report->error;
            for (const std::string& owner : owners) after[owner] = text(owner);
            return done;
        }
        static bool names(const std::string& bytes, const char* texture) { return bytes.find(std::string("textures/") + texture + ".png") != std::string::npos; }
        static std::string renamed(std::string bytes) {
            const size_t at = bytes.find("Lamp") == std::string::npos ? bytes.find("Closed") : bytes.find("Lamp");
            return bytes.replace(at, 4, "Their");
        }
        // Another program's change of the file, `count` times, each between the editor's read and its write
        void changeWhileItIsWritten(const std::string& owner, int count) {
            io::setAtomicFileFaultInjector([this, owner, count](std::string_view step, const fs::path& path) mutable {
                if (step == "write" && count > 0 && path.filename().string().find(fs::path(owner).filename().string()) != std::string::npos) {
                    count--;
                    std::ofstream(dir.path() / owner, std::ios::binary | std::ios::app) << "theirs" << count << ": 1\n";
                }
                return std::error_code();
            });
        }
        // the closed scene, opened
        SceneProject* openClosed() {
            project->loadScene(fs::path(SCENE), false, true, true);
            return project->getScene(project->findSceneByPath(SCENE));
        }
        static std::string maskOf(EntityRegistry* registry) { return registry->getComponent<LightComponent>(1001).spotMask.getPath(); }
    };

    // the suites the spec names (AC14, AC13), on the same loaded project
    class PrefabUndoTests : public UndoProjectTest {};
    class PlayChangeReviewTests : public UndoProjectTest {};

}

// S71: Stop puts back a Mesh only when Play changed it; its decode reloads it at the next frame
TEST_F(UndoProjectTest, StopKeepsAMeshAPlayOnlyMoved) {
    scene->scene->addComponent<MeshComponent>(GAME, MeshComponent{});
    const Vector3 edit = position(GAME);
    MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(GAME);
    // what create_entity's box holds: the geometry the encoding writes
    scene->scene->getSystem<MeshSystem>()->createBox(mesh, 1, 1, 1);
    mesh.worldAABB = AABB(Vector3(-1, -1, -1), Vector3(1, 1, 1));
    beginPlay();
    scene->scene->getComponent<Transform>(GAME).position = edit + Vector3(5, 5, 5);
    mesh.worldAABB = AABB(Vector3(4, 4, 4), Vector3(6, 6, 6));
    mesh.needReload = false;
    stopPlay();
    EXPECT_EQ(position(GAME), edit);
    const MeshComponent& restored = scene->scene->getComponent<MeshComponent>(GAME);
    EXPECT_FALSE(restored.needReload);
    EXPECT_EQ(YAML::Dump(Stream::encodeAABB(restored.worldAABB)), YAML::Dump(Stream::encodeAABB(AABB(Vector3(-1, -1, -1), Vector3(1, 1, 1)))));
}

TEST_F(UndoProjectTest, StopDecodesAMeshAPlayChanged) {
    scene->scene->addComponent<MeshComponent>(GAME, MeshComponent{});
    beginPlay();
    MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(GAME);
    mesh.castShadows = !mesh.castShadows;
    const bool played = mesh.castShadows;
    mesh.needReload = false;
    stopPlay();
    const MeshComponent& restored = scene->scene->getComponent<MeshComponent>(GAME);
    EXPECT_NE(restored.castShadows, played);
    EXPECT_TRUE(restored.needReload);
}

// Stop's restore puts a GameObject a script re-parented or un-parented back under its edit
// parent: the move inside the Transform array must not write its edit Transform onto the
// GameObject that slid into its old slot (#534, #353, #531), nor leave a split branch (#518)
TEST_F(UndoProjectTest, StopRestoresReparentedGameObjects) {
    Scene* world = scene->scene;
    auto make = [&](Entity parent, const Vector3& at) {
        const Entity entity = world->createEntity();
        Transform transform;
        transform.position = at;
        world->addComponent<Transform>(entity, transform);
        if (parent != NULL_ENTITY) world->addEntityChild(parent, entity, false);
        scene->entities.push_back(entity);
        return entity;
    };
    // A, B{B1}, Root{P{X, Z}, W}, in that storage order
    const Entity a = make(NULL_ENTITY, Vector3(10, 0, 0));
    const Entity b = make(NULL_ENTITY, Vector3(20, 0, 0));
    const Entity b1 = make(b, Vector3(21, 0, 0));
    const Entity root = make(NULL_ENTITY, Vector3(100, 0, 0));
    const Entity p = make(root, Vector3(1, 0, 0));
    const Entity x = make(p, Vector3(2, 0, 0));
    const Entity z = make(p, Vector3(3, 0, 0));
    const Entity w = make(root, Vector3(4, 0, 0));
    const std::map<Entity, std::pair<Entity, Vector3>> edit = {
        {a, {NULL_ENTITY, Vector3(10, 0, 0)}}, {b, {NULL_ENTITY, Vector3(20, 0, 0)}}, {b1, {b, Vector3(21, 0, 0)}},
        {root, {NULL_ENTITY, Vector3(100, 0, 0)}}, {p, {root, Vector3(1, 0, 0)}}, {x, {p, Vector3(2, 0, 0)}},
        {z, {p, Vector3(3, 0, 0)}}, {w, {root, Vector3(4, 0, 0)}}};
    ASSERT_EQ(ProjectUtils::findSplitBranch(world), NULL_ENTITY);

    beginPlay();
    // a script moves B1 into an earlier branch (re-parent) and takes X out of its nested one
    world->addEntityChild(a, b1, false);
    world->getComponent<Transform>(b1).position = Vector3(99, 99, 99);
    world->addEntityChild(NULL_ENTITY, x, false);
    world->getComponent<Transform>(x).position = Vector3(88, 88, 88);
    stopPlay();

    for (const auto& [entity, expected] : edit) {
        const Transform& transform = world->getComponent<Transform>(entity);
        EXPECT_EQ(transform.parent, expected.first) << "entity " << entity;
        EXPECT_EQ(transform.position, expected.second) << "entity " << entity;
    }
    // what the next save checks (it warned "the Transform order splits the branch")
    EXPECT_EQ(ProjectUtils::findSplitBranch(world), NULL_ENTITY);
}

// A heavy scene's load is known long work (#81): while it reads, the watchdog sees its busy
// scope, whose budget keeps it quiet. Read from inside the load, at the line it logs for a file
// outside the project (an inline log sink runs on the logging thread), so no timing decides it
TEST_F(UndoProjectTest, SceneLoadIsABusyScope) {
    jasperengine::test::TestTempDir outside{"undo-outside"};
    const fs::path file = outside.path() / "Outside.scene";
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << "id: 9077\nname: Outside\nscene:\n  backgroundColor: [0.1, 0.1, 0.1, 1]\nsceneType: scene_3d\nmainCamera: 0\n"
               "entities:\n  - type: Entity\n    entity: 1001\n    name: Probe\n    components:\n      transform:\n"
               "        position: [0, 0, 0]\n";
    }
    diag::WatchdogConfig config;
    config.pollMs = 0;
    config.product = "UndoProjectTest";
    diag::watchdog::start(config);
    std::vector<std::vector<std::string>> seen;
    // an inline sink is called on the thread that logs, as it logs: inside the load
    const jasperengine::Logger::SinkId sink = jasperengine::Logger::addSink(std::make_unique<jasperengine::CallbackSink>(
        "busy-scope-probe", [&seen](const jasperengine::LogRecord& record) {
        if (std::string_view(record.text).find("is outside the project folder") != std::string_view::npos) {
            seen.push_back(diag::watchdog::health().busyScopes);
        }
    }, jasperengine::LogSink::Delivery::Inline));
    const bool loaded = project->loadScene(file, false, true, true, true);
    jasperengine::Logger::removeSink(sink);
    const std::vector<std::string> after = diag::watchdog::health().busyScopes;
    diag::watchdog::stop();

    ASSERT_TRUE(loaded);
    ASSERT_EQ(seen.size(), 1u) << "the load logs the outside file once, inside its scope";
    EXPECT_EQ(seen[0], std::vector<std::string>{"Loading scene Outside.scene"});
    EXPECT_TRUE(after.empty()) << "the scope ends with the load";
}

TEST_F(UndoProjectTest, NoOpDropped) {
    const size_t before = history()->entries().size();
    EXPECT_TRUE(history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, SPAWNER, ComponentType::Transform,
                                                              "position", position(SPAWNER))));
    EXPECT_EQ(history()->entries().size(), before);
    EXPECT_FALSE(scene->isModified);

    // a real change is a step, named after the inspector label
    EXPECT_TRUE(history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, SPAWNER, ComponentType::Transform,
                                                              "position", Vector3(4, 5, 6))));
    ASSERT_NE(history()->top(), nullptr);
    EXPECT_EQ(history()->top()->name(), "Set Position (Spawner)");
    EXPECT_TRUE(scene->isModified);
    history()->undo();
    EXPECT_FALSE(scene->isModified);

    // the same TRS, name and state again are no steps either
    const size_t count = history()->entries().size();
    Transform& transform = scene->scene->getComponent<Transform>(SPAWNER);
    history()->addCommand(new ObjectTransformCmd(project.get(), sceneId, SPAWNER, transform.position, transform.rotation, transform.scale));
    history()->addCommand(new EntityNameCmd(project.get(), sceneId, SPAWNER, "Spawner"));
    history()->addCommand(EntityStateCmd::active(project.get(), sceneId, {SPAWNER}, true));
    EXPECT_EQ(history()->entries().size(), count);
    EXPECT_FALSE(scene->isModified);
}

TEST_F(UndoProjectTest, CommandNames) {
    history()->addCommand(new ObjectTransformCmd(project.get(), sceneId, SPAWNER, Vector3(1, 1, 1), Quaternion(), Vector3(1, 1, 1)));
    EXPECT_EQ(history()->top()->name(), "Move Spawner");
    history()->addCommand(new EntityNameCmd(project.get(), sceneId, SPAWNER, "Hero"));
    EXPECT_EQ(history()->top()->name(), "Rename Spawner \xE2\x86\x92 Hero");
    auto* multi = new MultiPropertyCmd();
    multi->addPropertyCmd<Vector3>(project.get(), sceneId, GAME, ComponentType::Transform, "position", Vector3(7, 0, 0));
    multi->addPropertyCmd<Vector3>(project.get(), sceneId, SPAWNER, ComponentType::Transform, "scale", Vector3(2, 2, 2));
    history()->addCommand(multi);
    EXPECT_EQ(history()->top()->name(), "Set Properties (2 Objects)");
    history()->addCommand(new DeleteEntityCmd(project.get(), sceneId, std::vector<Entity>{GAME, SPAWNER}));
    EXPECT_EQ(history()->top()->name(), "Delete 2 Objects");
    history()->undo();
    history()->addCommand(new AddComponentCmd(project.get(), sceneId, SPAWNER, ComponentType::LightComponent));
    EXPECT_EQ(history()->top()->name(), "Add Component Light (Hero)");
}

TEST_F(UndoProjectTest, SelectionSteps) {
    const size_t start = history()->entries().size();
    project->setSelectedEntity(sceneId, GAME);
    project->nextSelectionFrame();
    project->setSelectedEntity(sceneId, SPAWNER);
    // two standalone selections: two steps
    ASSERT_EQ(history()->entries().size(), start + 2);
    EXPECT_EQ(history()->top()->name(), "Select Spawner");
    EXPECT_TRUE(history()->top()->info.selectionOnly);
    EXPECT_FALSE(scene->isModified);

    // changes of one frame are one step (a click: clear, then add)
    project->nextSelectionFrame();
    project->clearSelectedEntities(sceneId);
    project->addSelectedEntity(sceneId, GAME);
    project->addSelectedEntity(sceneId, SPAWNER);
    ASSERT_EQ(history()->entries().size(), start + 3);
    EXPECT_EQ(history()->top()->name(), "Select 2 Objects");

    // undo gives the previous selection back
    history()->undo();
    EXPECT_EQ(project->getSelectedEntities(sceneId), std::vector<Entity>{SPAWNER});

    // nothing is recorded while there is a redo tail
    project->nextSelectionFrame();
    project->setSelectedEntity(sceneId, GAME);
    EXPECT_EQ(history()->entries().size(), start + 3);
    EXPECT_TRUE(history()->canRedo());
    history()->redo();

    // a selection made inside a command is that command's: undoing a delete re-selects
    project->nextSelectionFrame();
    project->replaceSelectedEntities(sceneId, {GAME, SPAWNER});
    const size_t beforeDelete = history()->entries().size();
    history()->addCommand(new DeleteEntityCmd(project.get(), sceneId, std::vector<Entity>{GAME, SPAWNER}));
    EXPECT_EQ(history()->entries().size(), beforeDelete + 1);
    EXPECT_TRUE(project->getSelectedEntities(sceneId).empty());
    history()->undo();
    EXPECT_EQ(project->getSelectedEntities(sceneId), (std::vector<Entity>{GAME, SPAWNER}));
    // A redo tail would suppress the next selection even with the setting on.
    ASSERT_TRUE(history()->redo());

    // the setting off: no standalone steps; the commands still keep their selections
    Project::recordSelectionInUndo = false;
    project->nextSelectionFrame();
    const size_t off = history()->entries().size();
    project->setSelectedEntity(sceneId, ENEMY);
    EXPECT_EQ(project->getSelectedEntities(sceneId), std::vector<Entity>{ENEMY});
    EXPECT_EQ(history()->entries().size(), off);
    EXPECT_TRUE(history()->undo());
    EXPECT_EQ(project->getSelectedEntities(sceneId), (std::vector<Entity>{GAME, SPAWNER}));
    Project::recordSelectionInUndo = true;
}

// --- R31 / AC14: every value-changing command on a GameObject of a prefab instance restores
// the value and its override record on undo, and redo puts the edit back

namespace {

    struct OverrideCase {
        const char* name;
        std::function<Command*(Project*, uint32_t)> make;
    };

}

TEST_F(PrefabUndoTests, ValueCommandsRestoreValuesAndOverrides) {
    const std::vector<OverrideCase> cases = {
        {"PropertyCmd", [](Project* p, uint32_t s) -> Command* {
            return new PropertyCmd<Vector3>(p, s, BODY, ComponentType::Transform, "position", Vector3(9, 8, 7)); }},
        {"ObjectTransformCmd", [](Project* p, uint32_t s) -> Command* {
            return new ObjectTransformCmd(p, s, BODY, Vector3(3, 3, 3), Quaternion(), Vector3(2, 2, 2)); }},
        {"ComponentValuesCmd", [](Project* p, uint32_t s) -> Command* {
            return ComponentValuesCmd::buildReset(p, s, {BODY}, ComponentType::Transform); }},
        {"AddComponentCmd", [](Project* p, uint32_t s) -> Command* {
            return new AddComponentCmd(p, s, BODY, ComponentType::LightComponent); }},
        {"EntityNameCmd", [](Project* p, uint32_t s) -> Command* { return new EntityNameCmd(p, s, BODY, "Renamed"); }},
        {"EntityStateCmd", [](Project* p, uint32_t s) -> Command* {
            return EntityStateCmd::tag(p, s, {BODY}, "Tagged"); }},
        {"MultiPropertyCmd", [](Project* p, uint32_t s) -> Command* {
            auto* multi = new MultiPropertyCmd();
            multi->addPropertyCmd<Vector3>(p, s, BODY, ComponentType::Transform, "scale", Vector3(5, 5, 5));
            return multi; }},
    };
    for (const OverrideCase& testCase : cases) {
        SCOPED_TRACE(testCase.name);
        const std::string valueBefore = encoded(BODY);
        const Prefab::ObjectOverrides overridesBefore = overrides(BODY);
        Command* cmd = testCase.make(project.get(), sceneId);
        ASSERT_NE(cmd, nullptr);
        ASSERT_TRUE(history()->addCommandNoMerge(cmd));
        const std::string valueEdited = encoded(BODY);
        const Prefab::ObjectOverrides overridesEdited = overrides(BODY);
        EXPECT_NE(valueEdited, valueBefore);
        EXPECT_FALSE(same(overridesEdited, overridesBefore)) << "the edit records an override";

        history()->undo();
        EXPECT_EQ(encoded(BODY), valueBefore);
        EXPECT_TRUE(same(overrides(BODY), overridesBefore));

        history()->redo();
        EXPECT_EQ(encoded(BODY), valueEdited);
        EXPECT_TRUE(same(overrides(BODY), overridesEdited));
        history()->undo();
    }

    // removing a component the prefab gave the GameObject: a removed component override
    {
        history()->addCommandNoMerge(new AddComponentCmd(project.get(), sceneId, ENEMY, ComponentType::LightComponent));
        const std::string valueBefore = encoded(ENEMY);
        const Prefab::ObjectOverrides overridesBefore = overrides(ENEMY);
        ASSERT_TRUE(history()->addCommandNoMerge(new RemoveComponentCmd(project.get(), sceneId, ENEMY, ComponentType::LightComponent)));
        history()->undo();
        EXPECT_EQ(encoded(ENEMY), valueBefore);
        EXPECT_TRUE(same(overrides(ENEMY), overridesBefore));
        history()->undo();
    }
}

TEST_F(PrefabUndoTests, InteractiveEditCancel) {
    const std::string valueBefore = encoded(BODY);
    const Prefab::ObjectOverrides overridesBefore = overrides(BODY);
    const bool modifiedBefore = scene->isModified;
    InteractiveEdit edit = history()->beginInteractive("Move Body");
    for (int i = 1; i <= 10; i++) {
        history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, BODY, ComponentType::Transform, "position",
                                                       Vector3((float)i, 0, 0)));
    }
    EXPECT_FALSE(same(overrides(BODY), overridesBefore));
    edit.cancel();
    EXPECT_EQ(encoded(BODY), valueBefore);
    EXPECT_TRUE(same(overrides(BODY), overridesBefore));
    EXPECT_EQ(scene->isModified, modifiedBefore);
}

// --- R26-R29 / AC13: fresh commands from the final play values, undone to the edit values

TEST_F(PlayChangeReviewTests, FreshCommandsUndoToEditValues) {
    const Vector3 editGame = position(GAME);
    const Vector3 editSpawner = position(SPAWNER);
    beginPlay();
    // two play-time edits, then a GameObject made by a command and one a script made
    history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, GAME, ComponentType::Transform, "position", Vector3(1, 1, 1)));
    history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, GAME, ComponentType::Transform, "position", Vector3(2, 2, 2)));
    history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, SPAWNER, ComponentType::Transform, "position", Vector3(5, 5, 5)));
    auto* create = new CreateEntityCmd(project.get(), sceneId, "Made In Play");
    history()->addCommand(create);
    const Entity made = history()->top()->cmd ? static_cast<CreateEntityCmd*>(history()->top()->cmd.get())->getEntity() : NULL_ENTITY;
    ASSERT_NE(made, NULL_ENTITY);
    const Entity scripted = scene->scene->createEntity();
    scene->scene->addComponent<Transform>(scripted);
    history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, scripted, ComponentType::Transform, "position", Vector3(3, 3, 3)));
    stopPlay();

    // back to the edit values; four rows (the two GAME edits are one), the script's disabled
    EXPECT_EQ(position(GAME), editGame);
    EXPECT_EQ(position(SPAWNER), editSpawner);
    const PlayChangeReview::Pending* pending = PlayChangeReview::get().pending(sceneId);
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->rows.size(), 4u);
    uint64_t gameRow = 0;
    for (const KeepRow& row : pending->rows) {
        if (row.entity == GAME) {
            gameRow = row.id;
            EXPECT_EQ(row.playValue, "(2, 2, 2)");
            EXPECT_TRUE(row.keepable);
        }
        if (row.entity == scripted) {
            EXPECT_FALSE(row.keepable);
            EXPECT_EQ(row.reason, "Created by a script during Play");
        }
        if (row.entity == made) {
            EXPECT_EQ(row.kind, KeepRow::Kind::Created);
            EXPECT_TRUE(row.keepable);
        }
    }
    ASSERT_NE(gameRow, 0u);

    // keep only GAME's: it gets its play value, SPAWNER keeps its edit value, one step
    const size_t steps = history()->entries().size();
    std::vector<uint64_t> ids = {gameRow};
    PlayChangeReview::ApplyResult result = PlayChangeReview::get().apply(project.get(), sceneId, &ids);
    EXPECT_TRUE(result.applied);
    EXPECT_EQ(result.kept, ids);
    EXPECT_EQ(position(GAME), Vector3(2, 2, 2));
    EXPECT_EQ(position(SPAWNER), editSpawner);
    EXPECT_EQ(history()->entries().size(), steps + 1);
    EXPECT_EQ(history()->top()->name(), "Apply Play Mode Changes (1)");
    EXPECT_EQ(history()->top()->info.origin.kind, UndoOriginKind::PlayReview);
    EXPECT_EQ(PlayChangeReview::get().pending(sceneId), nullptr);

    // one undo: the edit value (the fresh command captured it on the restored scene)
    history()->undo();
    EXPECT_EQ(position(GAME), editGame);
}

TEST_F(PlayChangeReviewTests, KeepAllRestoresCreatedGameObjects) {
    beginPlay();
    history()->addCommand(new CreateEntityCmd(project.get(), sceneId, "Kept Object"));
    const Entity made = static_cast<CreateEntityCmd*>(history()->top()->cmd.get())->getEntity();
    stopPlay();
    EXPECT_FALSE(scene->scene->isEntityCreated(made));
    PlayChangeReview::ApplyResult result = PlayChangeReview::get().apply(project.get(), sceneId, nullptr);
    EXPECT_TRUE(result.applied);
    ASSERT_TRUE(scene->scene->isEntityCreated(made));
    EXPECT_EQ(scene->scene->getEntityName(made), "Kept Object");
    history()->undo();
    EXPECT_FALSE(scene->scene->isEntityCreated(made));
}

TEST_F(PlayChangeReviewTests, OverrideRecordedOnTheRestoredInstance) {
    const Prefab::ObjectOverrides overridesBefore = overrides(BODY);
    beginPlay();
    history()->addCommand(new PropertyCmd<Vector3>(project.get(), sceneId, BODY, ComponentType::Transform, "scale", Vector3(4, 4, 4)));
    stopPlay();
    EXPECT_TRUE(same(overrides(BODY), overridesBefore));
    PlayChangeReview::get().apply(project.get(), sceneId, nullptr);
    EXPECT_FALSE(same(overrides(BODY), overridesBefore)) << "kept on the restored instance, an override";
    history()->undo();
    EXPECT_TRUE(same(overrides(BODY), overridesBefore)) << "undo removes it";
}

TEST_F(PlayChangeReviewTests, KeepValuesAfterPlay) {
    beginPlay();
    // a script's change: no command, only the mark
    scene->scene->getComponent<Transform>(SPAWNER).position = Vector3(20, 0, 0);
    PlayChangeReview::get().markComponent(sceneId, SPAWNER, ComponentType::Transform);
    stopPlay();
    const PlayChangeReview::Pending* pending = PlayChangeReview::get().pending(sceneId);
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->rows.size(), 1u);
    EXPECT_EQ(pending->rows[0].kind, KeepRow::Kind::Component);
    EXPECT_NE(pending->rows[0].property.find("position"), std::string::npos);
    PlayChangeReview::get().apply(project.get(), sceneId, nullptr);
    EXPECT_EQ(position(SPAWNER), Vector3(20, 0, 0));
}

// --- R22: asset metadata edits are steps of the project history

// runtime-core spec 6.4: removing a Transform reparents its children, and the undo puts them
// back; neither is a visibility change, so a descendant hidden on its own stays hidden
TEST_F(UndoProjectTest, RemovingATransformAndItsUndoKeepGrandchildFlags) {
    Scene* world = scene->scene;
    auto make = [&](Entity parent) {
        const Entity entity = world->createEntity();
        world->addComponent<Transform>(entity, Transform());
        if (parent != NULL_ENTITY) world->addEntityChild(parent, entity, false);
        return entity;
    };
    auto settle = [&]() {
        propagateTransforms(*world, [](Transform&, Entity) {});
        auto transforms = world->getComponentArray<Transform>();
        for (size_t i = 0; i < transforms->size(); i++) transforms->getComponentFromIndex(i).needUpdateChildVisibility = false;
    };
    const Entity parent = make(NULL_ENTITY);
    const Entity child = make(parent);
    const Entity grandchild = make(child);
    const Entity hidden = make(grandchild);
    world->getComponent<Transform>(hidden).visible = false;
    settle();

    ASSERT_TRUE(history()->addCommandNoMerge(new RemoveComponentCmd(project.get(), sceneId, child, ComponentType::Transform)));
    settle();
    EXPECT_EQ(world->getComponent<Transform>(grandchild).parent, parent);
    EXPECT_FALSE(world->getComponent<Transform>(hidden).visible) << "the removal reparents, it shows nothing";

    history()->undo();
    settle();
    EXPECT_EQ(world->getComponent<Transform>(grandchild).parent, child);
    EXPECT_FALSE(world->getComponent<Transform>(hidden).visible) << "the undo reparents back, it shows nothing";
}

// The steps around a skipped one run on the scene they were recorded on
TEST_F(SkippedStepTests, ARedoneStepStillHasItsGameObject) {
    auto* create = new CreateEntityCmd(project.get(), sceneId, "Made");
    ASSERT_NO_FATAL_FAILURE(run(create));
    const Entity made = create->getEntity();
    ASSERT_TRUE(history()->addCommandNoMerge(new AddComponentCmd(project.get(), sceneId, made, ComponentType::LightComponent)));
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_FALSE(scene->scene->isEntityCreated(made));

    dir.write(file, "theirs");
    ASSERT_TRUE(UndoPrompt::redo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    EXPECT_NE(questions[0].message.find("Skipping it leaves the file and redoes the rest of the step."), std::string::npos) << questions[0].message;
    questions[0].onSkip();
    ASSERT_TRUE(UndoPrompt::redo(sceneId));
    ASSERT_TRUE(scene->scene->isEntityCreated(made));
    EXPECT_EQ(scene->scene->getEntityName(made), "Made") << "the component went onto a GameObject nobody made";
    EXPECT_NE(scene->scene->findComponent<LightComponent>(made), nullptr);
    EXPECT_EQ(dir.read(file), "theirs");
    EXPECT_EQ(questions.size(), 1u);
}

TEST_F(SkippedStepTests, AnOlderStepStillHasItsGameObject) {
    ASSERT_TRUE(history()->addCommandNoMerge(new AddComponentCmd(project.get(), sceneId, GAME, ComponentType::LightComponent)));
    ASSERT_NO_FATAL_FAILURE(run(new DeleteEntityCmd(project.get(), sceneId, GAME)));
    ASSERT_FALSE(scene->scene->isEntityCreated(GAME));

    dir.write(file, "theirs");
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    questions[0].onSkip();
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_TRUE(scene->scene->isEntityCreated(GAME));
    EXPECT_EQ(scene->scene->findComponent<LightComponent>(GAME), nullptr);
    EXPECT_EQ(dir.read(file), "theirs");
    EXPECT_EQ(questions.size(), 1u);
}

// A step that made files does not take another program's change of them away with its undo
TEST_F(SkippedStepTests, AForkedShaderChangedSinceIsAskedAbout) {
    scene->scene->addComponent<MeshComponent>(GAME, MeshComponent{});
    auto* fork = new ForkShaderCmd(project.get(), sceneId, GAME, ComponentType::MeshComponent, ShaderType::MESH, "shaders", "mine");
    const std::string base = fork->getBase();
    ASSERT_TRUE(history()->addCommandNoMerge(fork));
    const auto shader = [&] { return scene->scene->getComponent<MeshComponent>(GAME).customShader; };
    const fs::path vert = dir.path() / (base + ".vert");
    const fs::path frag = dir.path() / (base + ".frag");
    ASSERT_TRUE(fs::is_regular_file(frag));
    const std::string made = dir.read(frag);

    // as the step left them: no question, and the redo makes them again
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    EXPECT_FALSE(fs::exists(frag));
    ASSERT_TRUE(UndoPrompt::redo(sceneId));
    ASSERT_EQ(questions.size(), 0u);
    EXPECT_EQ(dir.read(frag), made);

    dir.write(frag, "theirs");
    EXPECT_FALSE(history()->undo()) << "an agent's undo";
    EXPECT_NE(history()->lastRefusal().find("mine.frag"), std::string::npos) << history()->lastRefusal();
    EXPECT_EQ(dir.read(frag), "theirs");
    EXPECT_EQ(shader(), base);

    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    EXPECT_NE(questions[0].message.find("Undoing it removes the file"), std::string::npos) << questions[0].message;
    questions[0].onSkip();
    EXPECT_EQ(dir.read(frag), "theirs");
    EXPECT_TRUE(fs::is_regular_file(vert));
    EXPECT_EQ(shader(), "") << "the rest of the step is undone";
    // the files it left are the fork again
    ASSERT_TRUE(UndoPrompt::redo(sceneId));
    EXPECT_EQ(shader(), base);
    EXPECT_EQ(dir.read(frag), "theirs");
    EXPECT_EQ(questions.size(), 1u);

    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 2u);
    questions[1].onAnyway();
    EXPECT_FALSE(fs::exists(frag));
    EXPECT_FALSE(fs::exists(vert));
}

TEST_F(SkippedStepTests, AFolderMadeKeepsWhatWasPutIntoIt) {
    CommandHistory* files = project->getProjectCommandHistory();
    ASSERT_TRUE(files->addCommand(new CreateDirCmd("made", (dir.path() / "assets").string())));
    const fs::path made = dir.path() / "assets/made";
    ASSERT_TRUE(files->undo());
    EXPECT_FALSE(fs::exists(made)) << "nothing in it: it goes";
    ASSERT_TRUE(files->redo());
    dir.write(made / "sub/theirs.txt", "theirs");
    ASSERT_TRUE(files->undo());
    EXPECT_EQ(dir.read(made / "sub/theirs.txt"), "theirs");
    ASSERT_TRUE(files->redo());
    EXPECT_EQ(dir.read(made / "sub/theirs.txt"), "theirs");
    EXPECT_EQ(questions.size(), 0u);
}

TEST_F(SkippedStepTests, AMaterialMadeAndChangedSinceIsAskedAbout) {
    CommandHistory* files = project->getProjectCommandHistory();
    const std::string content = YAML::Dump(Stream::encodeMaterial(Material()));
    ASSERT_TRUE(files->addCommandNoMerge(new CreateMaterialFileCmd(project.get(), dir.path() / "assets", content.c_str(), content.size())));
    const fs::path material = dir.path() / "assets/Material.material";
    const std::string made = dir.read(material);
    ASSERT_TRUE(files->undo());
    EXPECT_FALSE(fs::exists(material));
    // a file another program made there meanwhile
    dir.write(material, "theirs");
    EXPECT_FALSE(files->redo());
    EXPECT_EQ(dir.read(material), "theirs");
    fs::remove(material);
    ASSERT_TRUE(files->redo());
    EXPECT_EQ(dir.read(material), made);

    dir.write(material, "theirs");
    EXPECT_FALSE(files->undo());
    EXPECT_EQ(dir.read(material), "theirs");
}

TEST_F(SkippedStepTests, APrefabMadeAndChangedSinceIsAskedAbout) {
    const YAML::Node node = Stream::encodeEntity(GAME, scene->scene, project.get(), scene);
    ASSERT_TRUE(history()->addCommandNoMerge(new CreatePrefabCmd(project.get(), sceneId, "prefabs/Made.prefab", node)));
    const fs::path prefab = dir.path() / "prefabs/Made.prefab";
    ASSERT_TRUE(project->prefabs().isPrefabInstanceRoot(sceneId, GAME));
    // the editor's own save of an edit undone since is no change of another program
    project->prefabs().getPrefab("prefabs/Made.prefab")->registry->setEntityName(project->prefabs().getPrefab("prefabs/Made.prefab")->root, "Saved");
    project->prefabs().getPrefab("prefabs/Made.prefab")->isModified = true;
    ASSERT_EQ(project->prefabs().savePrefabToDisk("prefabs/Made.prefab"), SaveResult::Saved);
    ASSERT_NE(dir.read(prefab).find("Saved"), std::string::npos);
    // nor is a GUID it writes into the file by itself
    const std::string saved = dir.read(prefab);
    ASSERT_TRUE(project->getAssetDatabase().addFormerGuid("prefabs/Made.prefab", Guid::parse("9c1d0f3e5b7a42c8a1e06d2f4b8c7a19")));
    ASSERT_NE(dir.read(prefab), saved);
    ASSERT_TRUE(history()->undo()) << history()->lastRefusal();
    EXPECT_FALSE(fs::exists(prefab));
    ASSERT_TRUE(history()->redo());

    const std::string theirs = dir.read(prefab) + "\n# theirs\n";
    dir.write(prefab, theirs);
    EXPECT_FALSE(history()->undo());
    EXPECT_EQ(dir.read(prefab), theirs);
    EXPECT_TRUE(project->prefabs().isPrefabInstanceRoot(sceneId, GAME));

    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    ASSERT_TRUE(questions[0].onSkip);
    questions[0].onSkip();
    EXPECT_FALSE(project->prefabs().isPrefabInstanceRoot(sceneId, GAME));
    EXPECT_EQ(dir.read(prefab), theirs);
    // the redo has no file to make: it takes none over
    EXPECT_FALSE(history()->redo());
    EXPECT_EQ(dir.read(prefab), theirs);
}

// their change read back by the hot reload, then an edit saved over it: still theirs to lose
TEST_F(SkippedStepTests, APrefabSavedOverAnothersChangeIsAskedAbout) {
    const YAML::Node node = Stream::encodeEntity(GAME, scene->scene, project.get(), scene);
    ASSERT_TRUE(history()->addCommandNoMerge(new CreatePrefabCmd(project.get(), sceneId, "prefabs/Made.prefab", node)));
    const fs::path prefab = dir.path() / "prefabs/Made.prefab";
    // a change the editor's own save keeps (it drops a comment: the file is the made one again)
    std::string theirs = dir.read(prefab);
    const std::string name = "name: " + scene->scene->getEntityName(GAME);
    ASSERT_NE(theirs.find(name), std::string::npos) << theirs;
    dir.write(prefab, theirs.replace(theirs.find(name), name.size(), "name: Theirs"));
    ASSERT_TRUE(project->prefabs().readPrefabIfChanged("prefabs/Made.prefab"));
    project->prefabs().getPrefab("prefabs/Made.prefab")->isModified = true;
    ASSERT_EQ(project->prefabs().savePrefabToDisk("prefabs/Made.prefab"), SaveResult::Saved);
    EXPECT_FALSE(history()->undo());
    EXPECT_NE(dir.read(prefab).find("name: Theirs"), std::string::npos);
}

TEST_F(SkippedStepTests, AnOverwrittenPrefabChangedSinceIsAskedAbout) {
    LightComponent light;
    light.intensity = 3.0f;
    scene->scene->addComponent<LightComponent>(GAME, light);
    const YAML::Node node = Stream::encodeEntity(GAME, scene->scene, project.get(), scene);
    auto* overwrite = new CreatePrefabCmd(project.get(), sceneId, "prefabs/Enemy.prefab", node);
    overwrite->setOverwrite(0, true);
    const fs::path prefab = dir.path() / "prefabs/Enemy.prefab";
    ASSERT_TRUE(history()->addCommandNoMerge(overwrite));
    ASSERT_TRUE(history()->undo()) << history()->lastRefusal();
    ASSERT_TRUE(history()->redo()) << history()->lastRefusal();
    std::string theirs = dir.read(prefab);
    const std::string mine = "intensity: 3";
    ASSERT_NE(theirs.find(mine), std::string::npos) << theirs;
    dir.write(prefab, theirs.replace(theirs.find(mine), mine.size(), "intensity: 7"));
    EXPECT_FALSE(history()->undo());
    EXPECT_EQ(dir.read(prefab), theirs);

    // Skip This Step: the file stays theirs, and the prefab's other instances show it
    ASSERT_TRUE(project->prefabs().isPrefabInstanceRoot(sceneId, GAME));
    ASSERT_TRUE(project->prefabs().isPrefabInstanceRoot(sceneId, ENEMY));
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    ASSERT_TRUE(questions[0].onSkip);
    questions[0].onSkip();
    EXPECT_EQ(dir.read(prefab), theirs);
    EXPECT_FALSE(project->prefabs().isPrefabInstanceRoot(sceneId, GAME));
    EXPECT_TRUE(project->prefabs().isPrefabInstanceRoot(sceneId, ENEMY));
    const LightComponent* shown = scene->scene->findComponent<LightComponent>(ENEMY);
    ASSERT_NE(shown, nullptr);
    EXPECT_FLOAT_EQ(shown->intensity, 7.0f);
}

// A made file that cannot be removed (a folder with something in it has its name by now) keeps its .meta, and
// with it its GUID
TEST_F(UndoProjectTest, AMadeFileThatStaysKeepsItsMeta) {
    const fs::path folder = dir.path() / "assets/made";
    for (const char* name : {"a.png", "b.png"}) {
        dir.write(folder / name, name);
        dir.write(folder / (std::string(name) + ".meta"), "guid: 0123456789abcdef0123456789abcdef\n");
    }
    for (const bool wholeFolder : {false, true}) {
        SCOPED_TRACE(wholeFolder);
        MadeFiles made;
        made.add(wholeFolder ? folder : folder / "a.png");
        std::error_code ec;
        fs::remove(folder / "a.png", ec);
        dir.write(folder / "a.png/theirs.txt", "theirs");
        EXPECT_NE(made.remove().find("a.png is still there"), std::string::npos);
        EXPECT_EQ(dir.read(folder / "a.png/theirs.txt"), "theirs");
        EXPECT_TRUE(fs::exists(folder / "a.png.meta"));
        EXPECT_EQ(fs::exists(folder / "b.png"), !wholeFolder);
        EXPECT_EQ(fs::exists(folder / "b.png.meta"), !wholeFolder);
        fs::remove_all(folder / "a.png");
        dir.write(folder / "a.png", "a.png");
    }
}

TEST_F(SkippedStepTests, AVariantMadeAndChangedSinceIsAskedAbout) {
    CommandHistory* files = project->getProjectCommandHistory();
    ASSERT_TRUE(files->addCommand(new CreatePrefabVariantAssetCmd(project.get(), "prefabs/Enemy.prefab", "prefabs/Made.prefab")));
    const fs::path prefab = dir.path() / "prefabs/Made.prefab";
    ASSERT_TRUE(files->undo()) << files->lastRefusal();
    EXPECT_FALSE(fs::exists(prefab));
    ASSERT_TRUE(files->redo());
    const std::string theirs = dir.read(prefab) + "\n# theirs\n";
    dir.write(prefab, theirs);
    EXPECT_FALSE(files->undo());
    EXPECT_EQ(dir.read(prefab), theirs);
}

TEST_F(RetargetedFilesTest, AnUndoGivesTheFilesBackAndARedoTheEdit) {
    ASSERT_TRUE(retarget());
    for (const std::string& owner : owners) EXPECT_TRUE(names(after[owner], "new")) << after[owner];
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
        for (const std::string& owner : owners) EXPECT_EQ(text(owner), before[owner]);
        ASSERT_TRUE(files()->redo()) << files()->lastRefusal();
        for (const std::string& owner : owners) EXPECT_EQ(text(owner), after[owner]);
    }
    EXPECT_EQ(questions.size(), 0u);
}

// One of the files changed since: an agent's undo names it and touches none, the user is asked
TEST_F(RetargetedFilesTest, AFileChangedSinceIsAskedAbout) {
    for (const std::string& owner : owners) {
        SCOPED_TRACE(owner);
        ASSERT_TRUE(retarget());
        const std::string theirs = renamed(after[owner]);
        put(owner, theirs);
        EXPECT_FALSE(files()->undo());
        EXPECT_NE(files()->lastRefusal().find(fs::path(owner).filename().string()), std::string::npos) << files()->lastRefusal();
        for (const std::string& other : owners) EXPECT_EQ(text(other), other == owner ? theirs : after[other]);

        questions.clear();
        ASSERT_TRUE(UndoPrompt::undo(sceneId));
        ASSERT_EQ(questions.size(), 1u);
        questions[0].onAnyway();
        for (const std::string& other : owners) EXPECT_EQ(text(other), before[other]);
    }
}

// Skip This Step: a step of closed files leaves the history; one that edited an open scene too takes that
// part back
TEST_F(RetargetedFilesTest, ASkippedStepLeavesTheFiles) {
    ASSERT_TRUE(retarget());
    const std::string theirs = renamed(after[PREFAB]);
    put(PREFAB, theirs);
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    ASSERT_TRUE(questions[0].onSkip);
    questions[0].onSkip();
    EXPECT_FALSE(files()->canUndo());
    for (const std::string& owner : owners) EXPECT_EQ(text(owner), owner == PREFAB ? theirs : after[owner]);

    for (const auto& [owner, bytes] : before) put(owner, bytes);
    project->refreshAssetDatabase(true);
    SceneProject* open = openClosed();
    ASSERT_TRUE(open && open->scene);
    ASSERT_TRUE(retarget());
    EXPECT_EQ(maskOf(open->scene), "textures/new.png");
    EXPECT_EQ(text(SCENE), before[SCENE]);
    put(PREFAB, renamed(after[PREFAB]));
    questions.clear();
    ASSERT_TRUE(UndoPrompt::undo(sceneId));
    ASSERT_EQ(questions.size(), 1u);
    questions[0].onSkip();
    EXPECT_EQ(maskOf(open->scene), "textures/old.png");
    EXPECT_EQ(text(PREFAB), renamed(after[PREFAB]));
    EXPECT_EQ(text(MATERIAL), after[MATERIAL]);
}

// A redo edits the files as they are now: it asks only when an edited field holds another value
TEST_F(RetargetedFilesTest, ARedoKeepsWhatChangedSince) {
    ASSERT_TRUE(retarget());
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    for (const std::string& owner : owners) put(owner, renamed(before[owner]));
    ASSERT_TRUE(files()->redo()) << files()->lastRefusal();
    for (const std::string& owner : owners) {
        EXPECT_NE(text(owner).find("Their"), std::string::npos) << text(owner);
        EXPECT_TRUE(names(text(owner), "new")) << text(owner);
    }
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    for (const std::string& owner : owners) {
        EXPECT_EQ(text(owner), renamed(before[owner]));
        std::string theirs = before[owner];
        put(owner, theirs.replace(theirs.find("old.png"), 7, "theirs.png"));
        EXPECT_FALSE(files()->redo());
        EXPECT_EQ(text(owner), theirs);
        put(owner, before[owner]);
    }
    EXPECT_TRUE(files()->redo()) << files()->lastRefusal();
}

TEST_F(RetargetedFilesTest, AFileDeletedSinceStaysDeletedAndAMovedOneIsFollowed) {
    ASSERT_TRUE(retarget());
    fs::remove(dir.path() / MATERIAL);
    fs::rename(dir.path() / SCENE, dir.path() / "Moved.scene");
    project->refreshAssetDatabase(true);
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    EXPECT_FALSE(fs::exists(dir.path() / MATERIAL));
    EXPECT_FALSE(fs::exists(dir.path() / SCENE)) << "a second scene with the same GUID";
    EXPECT_EQ(text("Moved.scene"), before[SCENE]);
    EXPECT_EQ(text(PREFAB), before[PREFAB]);
}

// Opened since the step: the scene keeps what it holds and offers its file, the prefab is read again
TEST_F(RetargetedFilesTest, AFileOpenedSinceIsOffered) {
    ASSERT_TRUE(retarget());
    SceneProject* open = openClosed();
    ASSERT_TRUE(open && open->scene);
    ASSERT_NE(project->prefabs().loadPrefabAsset(PREFAB), nullptr);
    EXPECT_EQ(maskOf(open->scene), "textures/new.png");
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    EXPECT_EQ(text(SCENE), before[SCENE]);
    EXPECT_EQ(maskOf(open->scene), "textures/new.png");
    EXPECT_TRUE(HotReloadService::get().hasExternalChange(open->id));
    EXPECT_EQ(maskOf(project->prefabs().getPrefab(PREFAB)->registry.get()), "textures/old.png");
}

// A loaded prefab with unsaved changes keeps them, and the Scene view's bar asks
TEST_F(RetargetedFilesTest, ALoadedPrefabWithUnsavedChangesIsNotReadAgain) {
    ASSERT_TRUE(retarget());
    Prefab* prefab = project->prefabs().loadPrefabAsset(PREFAB);
    ASSERT_NE(prefab, nullptr);
    prefab->registry->getComponent<Transform>(1001).position = Vector3(7, 7, 7);
    prefab->isModified = true;
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    EXPECT_EQ(text(PREFAB), before[PREFAB]);
    prefab = project->prefabs().getPrefab(PREFAB);
    EXPECT_TRUE(prefab->isModified);
    EXPECT_FLOAT_EQ(prefab->registry->getComponent<Transform>(1001).position.x, 7.0f);
    EXPECT_EQ(project->prefabs().getReplacedPrefabs(), std::set<fs::path>{PREFAB});

    ASSERT_TRUE(project->prefabs().reloadPrefabFile(PREFAB));
    EXPECT_EQ(maskOf(project->prefabs().getPrefab(PREFAB)->registry.get()), "textures/old.png");
    EXPECT_TRUE(project->prefabs().getReplacedPrefabs().empty());
}

// While a scene plays its instances cannot follow: the prefab is read once it stops
TEST_F(RetargetedFilesTest, ALoadedPrefabIsReadAgainAfterPlay) {
    ASSERT_TRUE(retarget());
    ASSERT_NE(project->prefabs().loadPrefabAsset(PREFAB), nullptr);
    project->getScene(sceneId)->playState = ScenePlayState::PLAYING;
    const bool undone = files()->undo();
    project->prefabs().updateReplacedPrefabs();
    const std::string during = maskOf(project->prefabs().getPrefab(PREFAB)->registry.get());
    project->getScene(sceneId)->playState = ScenePlayState::STOPPED;
    ASSERT_TRUE(undone) << files()->lastRefusal();
    EXPECT_EQ(during, "textures/new.png");
    project->prefabs().updateReplacedPrefabs();
    EXPECT_EQ(maskOf(project->prefabs().getPrefab(PREFAB)->registry.get()), "textures/old.png");
    EXPECT_TRUE(project->prefabs().getReplacedPrefabs().empty());
}

// In Prefab Mode the asset under the stage follows its file; the stage does too, or asks when it has edits
class RetargetedPrefabModeTest : public RetargetedFilesTest, public ::testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(Stage, RetargetedPrefabModeTest, ::testing::Bool(),
                         [](const auto& info) { return std::string(info.param ? "Edited" : "Unedited"); });

TEST_P(RetargetedPrefabModeTest, TheAssetFollowsItsFile) {
    const bool edited = GetParam();
    project->prefabs().setPrefabAutoSave(false);
    ASSERT_TRUE(retarget());
    ASSERT_TRUE(project->prefabs().openPrefabStage(PREFAB));
    const auto stage = [&]() -> PrefabStage& { return *project->prefabs().getActivePrefabStage(); };
    const uint32_t id = stage().sceneProject.id;
    const auto stageMask = [&] { return stage().sceneProject.scene->getComponent<LightComponent>(stage().root).spotMask.getPath(); };
    ASSERT_EQ(stageMask(), "textures/new.png");
    if (edited) {
        ASSERT_TRUE(CommandHandle::get(id)->addCommandNoMerge(new PropertyCmd<Vector3>(project.get(), id, stage().root,
            ComponentType::Transform, "scale", Vector3(3, 3, 3))));
    }
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    EXPECT_EQ(text(PREFAB), before[PREFAB]);
    EXPECT_EQ(maskOf(project->prefabs().getPrefab(PREFAB)->registry.get()), "textures/old.png");
    project->prefabs().updatePrefabStages(false);
    EXPECT_EQ(HotReloadService::get().hasExternalChange(id), edited);
    EXPECT_EQ(project->prefabs().hasUnsavedPrefabStage(id), edited);
    EXPECT_EQ(stageMask(), edited ? "textures/new.png" : "textures/old.png");
}

// An open scene saved after the step holds, after the undo, what its file does not
TEST_F(RetargetedFilesTest, ASceneSavedSinceIsModifiedAfterTheUndo) {
    SceneProject* open = openClosed();
    ASSERT_TRUE(open && open->scene);
    const uint32_t id = open->id;
    ASSERT_TRUE(retarget());
    std::string error;
    ASSERT_TRUE(project->saveSceneNow(id, {}, &error)) << error;
    ASSERT_TRUE(names(text(SCENE), "new"));
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    open = project->getScene(id);
    EXPECT_EQ(maskOf(open->scene), "textures/old.png");
    EXPECT_TRUE(open->isModified);
}

// A change that comes between the read and the write of a file is read too; one that never stops leaves
// every file of the step as it was, and the step says which file
TEST_F(RetargetedFilesTest, AFileChangedWhileItIsEditedIsReadAgain) {
    changeWhileItIsWritten(PREFAB, 1);
    std::string error;
    ASSERT_TRUE(retarget(&error)) << error;
    EXPECT_NE(after[PREFAB].find("theirs0"), std::string::npos) << after[PREFAB];
    EXPECT_TRUE(names(after[PREFAB], "new")) << after[PREFAB];
    ASSERT_TRUE(files()->undo()) << files()->lastRefusal();
    EXPECT_EQ(text(PREFAB), before[PREFAB] + "theirs0: 1\n");

    changeWhileItIsWritten(PREFAB, 100);
    EXPECT_FALSE(retarget(&error));
    EXPECT_NE(error.find("Closed.prefab"), std::string::npos) << error;
    EXPECT_TRUE(names(after[PREFAB], "old")) << after[PREFAB];
    EXPECT_EQ(after[SCENE], before[SCENE]);
    EXPECT_EQ(after[MATERIAL], before[MATERIAL]);
}

TEST_F(RetargetedFilesTest, MigrateReferencesReadsAFileThatChangesAgain) {
    changeWhileItIsWritten(PREFAB, 1);
    std::string error;
    bool written = false;
    ASSERT_TRUE(AssetRefEditor::migrateFile(*project, PREFAB, written, error)) << error;
    EXPECT_TRUE(written);
    const std::string guid = project->getAssetDatabase().getAssetGuid("assets/textures/old.png").str();
    EXPECT_NE(text(PREFAB).find(guid), std::string::npos) << text(PREFAB);
    EXPECT_NE(text(PREFAB).find("theirs0"), std::string::npos) << text(PREFAB);
    ASSERT_TRUE(AssetRefEditor::migrateFile(*project, PREFAB, written, error)) << error;
    EXPECT_FALSE(written) << "nothing left to migrate";

    changeWhileItIsWritten(MATERIAL, 100);
    EXPECT_FALSE(AssetRefEditor::migrateFile(*project, MATERIAL, written, error));
    EXPECT_NE(error.find("Closed.material"), std::string::npos) << error;
    EXPECT_EQ(text(MATERIAL).find(guid), std::string::npos) << text(MATERIAL);
}

TEST_F(UndoProjectTest, AnImportSettingChangedSinceIsNotWrittenOver) {
    CommandHistory* files = project->getProjectCommandHistory();
    const fs::path asset = project->getProjectPath() / "prefabs/Enemy.prefab";
    const auto value = [&] { return SetAssetMetaCmd::read(asset, "import.settings.format").as<std::string>(); };
    ASSERT_TRUE(files->addCommand(new SetAssetMetaCmd(project.get(), "prefabs/Enemy.prefab", "import.settings", YAML::Load("{format: 'yes', size: 0.50}"))));
    ASSERT_TRUE(files->undo()) << files->lastRefusal();
    ASSERT_TRUE(files->redo()) << files->lastRefusal();
    // another key of the same file is not this step's
    const fs::path meta = SetAssetMetaCmd::metaPathOf(asset);
    dir.write(meta, dir.read(meta) + "labels: [theirs]\n");
    ASSERT_TRUE(files->undo()) << files->lastRefusal();
    ASSERT_TRUE(files->redo()) << files->lastRefusal();
    dir.write(meta, "import:\n  settings:\n    format: theirs\n");
    EXPECT_FALSE(files->undo());
    EXPECT_EQ(value(), "theirs");
}

// The settings the editor infers where the undo left none do not stop the redo
TEST_F(UndoProjectTest, ImportSettingsInferredSinceAreNotAnotherPrograms) {
    CommandHistory* files = project->getProjectCommandHistory();
    auto pixelArt = project->settings().getPixelArtSettings();
    pixelArt.enabled = true;
    project->settings().setPixelArtSettings(pixelArt);
    const std::string relative = "sprites/coin.png";
    const fs::path image = project->getAssetsPath() / relative;
    const fs::path meta = SetAssetMetaCmd::metaPathOf(image);
    dir.write(image, "png");
    // (a checkout's, not one the editor made)
    dir.write(meta, "metaVersion: 1\nguid: 0123456789abcdef0123456789abcdef\n");
    project->getAssetDatabase().refresh();
    const std::string key = TextureImportSettings::metaKey;
    ASSERT_TRUE(files->addCommand(new SetAssetMetaCmd(project.get(), project->normalizeToProjectRelative(image), key, YAML::Load("{type: default, maxSize: 64}"))));
    ASSERT_TRUE(files->undo()) << files->lastRefusal();
    ASSERT_TRUE(writeImportSettingsNow(*project, relative));
    ASSERT_TRUE(SetAssetMetaCmd::read(image, key).IsMap());
    ASSERT_TRUE(files->redo()) << files->lastRefusal();
    EXPECT_EQ(SetAssetMetaCmd::read(image, key)["maxSize"].as<int>(), 64);

    // another program's settings, with the editor's GUID bookkeeping over them
    ASSERT_TRUE(files->undo()) << files->lastRefusal();
    dir.write(meta, "metaVersion: 1\nguid: 0123456789abcdef0123456789abcdef\nimport:\n  textureImporter: {maxSize: 32}\n");
    project->getAssetDatabase().refresh();
    ASSERT_TRUE(project->getAssetDatabase().addFormerGuid(project->normalizeToProjectRelative(image).generic_string(), Guid::parse("9c1d0f3e5b7a42c8a1e06d2f4b8c7a19")));
    EXPECT_FALSE(files->redo());
    EXPECT_EQ(SetAssetMetaCmd::read(image, key)["maxSize"].as<int>(), 32);
}

TEST_F(UndoProjectTest, SetAssetMetaCmdIsAProjectStep) {
    const fs::path asset = project->getProjectPath() / "prefabs/Enemy.prefab";
    const fs::path meta = SetAssetMetaCmd::metaPathOf(asset);
    ASSERT_FALSE(fs::exists(meta));
    CommandHistory* projectHistory = project->getProjectCommandHistory();
    ASSERT_TRUE(projectHistory->addCommand(new SetAssetMetaCmd(project.get(), "prefabs/Enemy.prefab", "import.compression", YAML::Node("astc"))));
    EXPECT_EQ(projectHistory->top()->name(), "Set Import Compression (Enemy.prefab)");
    EXPECT_EQ(SetAssetMetaCmd::read(asset, "import.compression").as<std::string>(), "astc");
    // the same value again is no step
    const size_t steps = projectHistory->entries().size();
    projectHistory->addCommand(new SetAssetMetaCmd(project.get(), "prefabs/Enemy.prefab", "import.compression", YAML::Node("astc")));
    EXPECT_EQ(projectHistory->entries().size(), steps);
    // on the one timeline, after the scene's steps
    EXPECT_EQ(UndoTimeline::undoLabel(sceneId), "Undo Set Import Compression (Enemy.prefab)");
    ASSERT_TRUE(UndoTimeline::undo(sceneId));
    EXPECT_FALSE(fs::exists(meta)) << "the sidecar the step made goes with its undo";
    ASSERT_TRUE(UndoTimeline::redo(sceneId));
    EXPECT_EQ(SetAssetMetaCmd::read(asset, "import.compression").as<std::string>(), "astc");
}

// A GUID and a texture's inferred import settings are written outside the history: they are no reason to ask
// about a step's file, unless another program changed it too, before them or after
TEST_F(UndoProjectTest, TheEditorsOwnWritesInAStepsFileAreNotAnotherPrograms) {
    CommandHistory* projectHistory = project->getProjectCommandHistory();
    auto pixelArt = project->settings().getPixelArtSettings();
    pixelArt.enabled = true;
    project->settings().setPixelArtSettings(pixelArt);
    const std::string relative = "sprites/coin.png";
    const fs::path image = project->getAssetsPath() / relative;
    const fs::path meta = SetAssetMetaCmd::metaPathOf(image);
    const std::string step = "pixelCleanup: {recipe: \"{}\"}\n";
    const auto editorWrites = [&] {
        const std::string before = dir.read(meta);
        project->getAssetDatabase().refresh();
        const std::string identified = dir.read(meta);
        EXPECT_NE(identified, before) << "no GUID written";
        EXPECT_TRUE(writeImportSettingsNow(*project, relative));
        EXPECT_NE(dir.read(meta), identified) << "no import settings written";
    };
    ASSERT_TRUE(projectHistory->addCommandNoMerge(new WriteFilesCmd({{image, "png"}, {meta, step}}, nullptr)));
    editorWrites();
    ASSERT_TRUE(projectHistory->undo()) << projectHistory->lastRefusal();
    EXPECT_FALSE(fs::exists(image) || fs::exists(meta));
    ASSERT_TRUE(projectHistory->redo()) << projectHistory->lastRefusal();
    ASSERT_EQ(dir.read(meta), step);

    // another program's change, then the editor's writes over it; and the other way round
    const std::string theirs = "theirs: 1\n";
    dir.write(meta, step + theirs);
    editorWrites();
    EXPECT_FALSE(projectHistory->undo());
    EXPECT_NE(projectHistory->lastRefusal().find("coin.png.meta"), std::string::npos) << projectHistory->lastRefusal();
    dir.write(meta, step);
    editorWrites();
    dir.write(meta, dir.read(meta) + theirs);
    EXPECT_FALSE(projectHistory->undo());
    EXPECT_NE(dir.read(meta).find(theirs), std::string::npos);

    // both gone, then the image there again: the editor makes it a new sidecar
    ASSERT_TRUE(fs::remove(meta) && fs::remove(image));
    project->getAssetDatabase().refresh();
    dir.write(image, "png");
    project->getAssetDatabase().refresh();
    ASSERT_TRUE(fs::exists(meta));
    EXPECT_TRUE(projectHistory->undo()) << projectHistory->lastRefusal();
}

TEST_F(UndoProjectTest, AGuidWrittenIntoAStepsFileIsNotAnotherPrograms) {
    CommandHistory* projectHistory = project->getProjectCommandHistory();
    const fs::path file = project->getAssetsPath() / "Gold.material";
    const std::string before = "name: Before\n", after = "name: After\n";
    dir.write(file, before);
    ASSERT_TRUE(projectHistory->addCommandNoMerge(new WriteFilesCmd({{file, after}}, nullptr)));
    const auto identify = [&] {
        const std::string held = dir.read(file);
        project->getAssetDatabase().refresh();
        EXPECT_NE(dir.read(file), held) << "no GUID written";
    };
    identify();
    ASSERT_TRUE(projectHistory->undo()) << projectHistory->lastRefusal();
    ASSERT_EQ(dir.read(file), before);
    identify();
    ASSERT_TRUE(projectHistory->redo()) << projectHistory->lastRefusal();
    dir.write(file, "name: Theirs\n");
    identify();
    EXPECT_FALSE(projectHistory->undo());
    EXPECT_NE(dir.read(file).find("Theirs"), std::string::npos);
}

// Opening a scene whose id another scene has writes a fresh one into its file, outside the history
TEST_F(UndoProjectTest, ASceneIdWrittenIntoAStepsFileIsNotAnotherPrograms) {
    CommandHistory* projectHistory = project->getProjectCommandHistory();
    ASSERT_TRUE(project->saveSceneToPath(scene->id, "Main.scene"));
    const std::string text = dir.read(dir.path() / "Main.scene");
    const fs::path twin = dir.path() / "Twin.scene";
    ASSERT_TRUE(projectHistory->addCommandNoMerge(new WriteFilesCmd({{twin, text}}, nullptr)));
    ASSERT_TRUE(project->loadScene(twin, false, true, true));
    ASSERT_NE(dir.read(twin), text) << "no id written";
    EXPECT_TRUE(projectHistory->undo()) << projectHistory->lastRefusal();
    EXPECT_FALSE(fs::exists(twin));
}

// A model's import writes the naming rules that map its bones into its .humanoid, outside the history
TEST_F(UndoProjectTest, TheNamingRulesWrittenIntoAStepsSidecarAreNotAnotherPrograms) {
    CommandHistory* projectHistory = project->getProjectCommandHistory();
    const fs::path model = project->getAssetsPath() / "models/b_rig_proxy.gltf";
    fs::create_directories(model.parent_path());
    fs::copy_file(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/b-rig/assets/models/b_rig_proxy.gltf", model);
    const fs::path sidecar = model.string() + ".humanoid";
    pose::HumanoidOverrides overrides;
    overrides.animationType = pose::AnimationType::Humanoid;
    const std::string step = pose::writeHumanoidOverrides(overrides);
    ASSERT_TRUE(projectHistory->addCommandNoMerge(new WriteFilesCmd({{sidecar, step}}, nullptr)));
    ASSERT_TRUE(PoseRigProvider::adoptNameRules(project.get(), model));
    ASSERT_NE(dir.read(sidecar), step) << "no naming rules written";
    EXPECT_TRUE(projectHistory->undo()) << projectHistory->lastRefusal();
    EXPECT_FALSE(fs::exists(sidecar));
}

}  // namespace UndoProjectTest_cpp
