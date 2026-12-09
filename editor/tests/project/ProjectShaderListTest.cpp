// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A closed scene's shader keys computed from its file (docs/specs/S64-shader-lists.md). These
// binaries start the engine without a graphics device, so a read that asked for one would not get
// through: that is R2's "without GPU work". The consumers, an export among them, are compared in
// tools/mcp/tests/test_shader_lists.py.

#include <gtest/gtest.h>

#include "Out.h"
#include "Project.h"
#include "pool/ShaderPool.h"
#include "render/SceneRender.h"
#include "shader/ShaderBuildTypes.h"

#include "support/EditorTestSupport.h"
#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

namespace ProjectShaderListTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    void projectShaderListWriteText(const fs::path& path, const std::string& text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
    }

    // A scene as a file holds it, with no saved shader keys
    std::string sceneText(int id, const std::string& name, const std::string& marker = {}) {
        return "id: " + std::to_string(id) + "\nname: " + name + "\nsceneType: scene_2d\nscene:\n  backgroundColor: [0.1, 0.2, 0.3, 1]\n"
               "entities:\n  - type: Entity\n    entity: 1001\n    name: Marker\n    components:\n      transform:\n"
               "        position: [0, 0, 0]\n        scale: [1, 1, 1]\n        rotation: [1, 0, 0, 0]\n" + marker;
    }

    class ProjectShaderList : public ::testing::Test {
    protected:
        jasperengine::test::TestTempDir dir{"shader-list"};
        Project project;

        static void SetUpTestSuite() {
            editor::test::ensureEngine();
        }

        void SetUp() override {
            fs::create_directories(dir.path() / "assets");
            fs::create_directories(dir.path() / "scripts");
            projectShaderListWriteText(dir.path() / "Open.scene", sceneText(11, "Open"));
            projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed"));
            projectShaderListWriteText(dir.path() / "project.yaml",
                      "name: Lists\nassetsDir: assets\nluaDir: scripts\nscenes:\n  - filepath: Open.scene\n  - filepath: Closed.scene\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir.path(), false));
        }

        const SceneProject* closedScene() {
            for (const SceneProject& scene : project.getScenes()) {
                if (scene.name == "Closed") return &scene;
            }
            return nullptr;
        }
    };

}

TEST_F(ProjectShaderList, ReadsClosedScenesWithoutADevice) {
    const SceneProject* closed = closedScene();
    ASSERT_NE(closed, nullptr);
    ASSERT_EQ(closed->scene, nullptr) << "only the first scene opens";
    ASSERT_TRUE(closed->shaderKeys.empty()) << "its file saved none";

    const ShaderListStatus status = project.refreshClosedSceneShaderKeys();
    EXPECT_TRUE(status.complete());
    EXPECT_TRUE(status.unreadableScenes.empty());
    EXPECT_EQ(status.scenesRead, 1u);
    // every scene presents through the blit
    EXPECT_EQ(closed->shaderKeys.count(ShaderPool::getShaderKey(ShaderType::BLIT, 0)), 1u);
    EXPECT_EQ(closed->scene, nullptr) << "and it stays closed";
}

TEST_F(ProjectShaderList, AnUnchangedFileIsNotReadAgain) {
    ASSERT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 1u);
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 0u);

    // new bytes: read; a new stamp with the same bytes is the same file
    projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed", "# changed\n"));
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 1u);
    fs::last_write_time(dir.path() / "Closed.scene", fs::last_write_time(dir.path() / "Closed.scene") + std::chrono::hours(1));
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 0u);
}

TEST_F(ProjectShaderList, WhatTheKeysAlsoReadCountsAsAChange) {
    ASSERT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 1u);
    // a script can reach other variants (Project::scriptsMention)
    projectShaderListWriteText(dir.path() / "scripts" / "game.lua", "scene.postProcessing = true\n");
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 1u);
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 0u);
    // a Visual Effect's variants (VFX R56), and its bake: a current one ships the Baked quad's,
    // and baking writes only the index beside the unchanged .vfx
    projectShaderListWriteText(dir.path() / "assets" / "burst.vfx", "{}\n");
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 1u);
    projectShaderListWriteText(dir.path() / "assets" / "burst.vfxbake.json", "{}\n");
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 1u) << "a new bake index is a change";
    EXPECT_EQ(project.refreshClosedSceneShaderKeys().scenesRead, 0u);
}

// S48: a game whose scripts play a screen transition ships the transition's program
TEST_F(ProjectShaderList, AScriptNamingATransitionAddsItsProgram) {
    const ShaderKey transition = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::TRANSITION, 0));
    ASSERT_TRUE(project.refreshClosedSceneShaderKeys().complete());
    std::set<ShaderKey> keys;
    project.collectBuildShaderKeys(keys);
    EXPECT_EQ(project.finishBuildShaderKeys(keys, {}, {}).count(transition), 0u) << "no script names one";

    projectShaderListWriteText(dir.path() / "scripts" / "game.lua", "Transition.play('iris', 0.5)\n");
    ASSERT_TRUE(project.refreshClosedSceneShaderKeys().complete());
    keys.clear();
    project.collectBuildShaderKeys(keys);
    EXPECT_EQ(project.finishBuildShaderKeys(keys, {}, {}).count(transition), 1u) << "the script names one: its program ships";
}

TEST_F(ProjectShaderList, ALimitLeavesTheRestPending) {
    ShaderListLimit none;
    none.maxScenes = 0;
    const ShaderListStatus waiting = project.refreshClosedSceneShaderKeys(none);
    EXPECT_FALSE(waiting.complete());
    ASSERT_EQ(waiting.pendingScenes.size(), 1u);
    EXPECT_EQ(waiting.pendingScenes[0], "Closed");
    EXPECT_EQ(waiting.scenesRead, 0u);
    EXPECT_TRUE(closedScene()->shaderKeys.empty());

    ShaderListLimit tooBig;
    tooBig.maxFileBytes = 1;
    EXPECT_FALSE(project.refreshClosedSceneShaderKeys(tooBig).complete());

    EXPECT_TRUE(project.refreshClosedSceneShaderKeys().complete());
}

TEST_F(ProjectShaderList, AFileThatDoesNotReadIsNamed) {
    ASSERT_TRUE(project.refreshClosedSceneShaderKeys().complete());
    const std::set<ShaderKey> known = closedScene()->shaderKeys;

    for (const std::string& text : {std::string("id: [not yaml\n"), std::string("id: 12\nname: Empty\n")}) {
        projectShaderListWriteText(dir.path() / "Closed.scene", text);
        const ShaderListStatus status = project.refreshClosedSceneShaderKeys();
        EXPECT_TRUE(status.complete()) << text;
        ASSERT_EQ(status.unreadableScenes.size(), 1u) << text;
        EXPECT_EQ(status.unreadableScenes[0].path, "Closed.scene");
        EXPECT_EQ(status.unreadableScenes[0].name, "Closed");
        EXPECT_FALSE(status.unreadableScenes[0].error.empty());
        EXPECT_EQ(closedScene()->shaderKeys, known) << "the list keeps what it last knew";
    }

    fs::remove(dir.path() / "Closed.scene");
    const ShaderListStatus gone = project.refreshClosedSceneShaderKeys();
    ASSERT_EQ(gone.unreadableScenes.size(), 1u);
    EXPECT_NE(gone.unreadableScenes[0].error.find("missing"), std::string::npos);

    projectShaderListWriteText(dir.path() / "Closed.scene", sceneText(12, "Closed"));
    EXPECT_TRUE(project.refreshClosedSceneShaderKeys().unreadableScenes.empty()) << "and a fixed file reads again";
}

TEST_F(ProjectShaderList, EveryConsumerGetsTheSameList) {
    ASSERT_TRUE(project.refreshClosedSceneShaderKeys().complete());
    std::set<ShaderKey> sceneKeys;
    project.collectBuildShaderKeys(sceneKeys);
    EXPECT_EQ(sceneKeys.count(ShaderPool::getShaderKey(ShaderType::BLIT, 0)), 1u);

    const ShaderOverrides& overrides = project.getShaderOverrides();
    EXPECT_EQ(project.collectStandaloneShaderKeys(), project.finishBuildShaderKeys(sceneKeys, overrides.additions, overrides.exclusions));

    const ShaderKey blit = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::BLIT, 0));
    const ShaderKey added = ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::SKYBOX, 1));
    const std::set<ShaderKey> finished = project.finishBuildShaderKeys(sceneKeys, {added}, {blit});
    EXPECT_EQ(finished.count(added), 1u);
    EXPECT_EQ(finished.count(blit), 0u);
}

// The command line's `build` and `export` draw no frame: the open scene's list is what its content
// names, as a closed scene's is, and the export does not wait for a draw that never comes (it
// waited 60 s and warned the scene was still loading, every time)
TEST_F(ProjectShaderList, AnExportWhereNothingDrawsListsTheOpenSceneAtOnce) {
    SceneProject* open = nullptr;
    for (SceneProject& scene : project.getScenes()) {
        if (scene.name == "Open") open = &scene;
    }
    ASSERT_NE(open, nullptr);
    ASSERT_NE(open->scene, nullptr);
    ASSERT_NE(open->sceneRender, nullptr);
    ASSERT_TRUE(open->inBuild);
    ASSERT_EQ(project.getSelectedSceneId(), open->id);
    ASSERT_EQ(open->sceneRender->getRenderSystemUpdates(), 0u) << "nothing has drawn it";
    ASSERT_TRUE(project.refreshClosedSceneShaderKeys().complete());

    if (!Out::memorySinkId()) Out::startLogging();
    // a scene the export waits for is asked for a frame
    open->needUpdateRender = false;
    const uint64_t cursor = Out::lastLogId();
    Exporter exporter;
    const std::set<ShaderKey> keys = ExporterTestAccess::resolveShaderKeys(exporter, &project);
    EXPECT_FALSE(open->needUpdateRender) << "the export waited for the scene to be drawn";
    for (const editor::LogEntry& entry : Out::getLogsSince(cursor)) {
        EXPECT_EQ(entry.message.find("still loading"), std::string::npos) << entry.message;
    }
    std::set<ShaderKey> sceneKeys;
    project.collectBuildShaderKeys(sceneKeys);
    EXPECT_EQ(keys, project.finishBuildShaderKeys(sceneKeys, {}, {}));
}

// A fork whose files are gone can't be built: its variants leave the list a build makes, whether a
// scene's saved keys, Build Settings' additions or the warm-up list name them, and the fork is
// named so the export can warn (export-pipeline 6.5, W-SHADER-FORK-MISSING). A live split
// vert|frag fork staying is tools/mcp/tests/test_export_pipeline.py's.
TEST_F(ProjectShaderList, ADeletedForkLeavesTheList) {
    const ShaderKey gone = ShaderPool::getShaderKey(ShaderType::MESH, 0, ShaderPool::registerCustomShader("shaders/gone"));
    const ShaderKey builtIn = ShaderPool::getShaderKey(ShaderType::MESH, 0, 0);
    std::set<std::string> deadForks;
    const std::set<ShaderKey> keys = project.finishBuildShaderKeys({builtIn}, {gone}, {}, &deadForks);
    EXPECT_EQ(keys.count(ShaderPool::normalizeKey(gone)), 0u) << "the addition of a deleted fork is left out";
    EXPECT_EQ(keys.count(ShaderPool::normalizeKey(builtIn)), 1u);
    EXPECT_EQ(deadForks, (std::set<std::string>{"shaders/gone"}));

    std::set<ShaderKey> saved = {gone, builtIn};
    deadForks.clear();
    project.dropDeadForkKeys(saved, &deadForks);
    EXPECT_EQ(saved, (std::set<ShaderKey>{builtIn}));
    EXPECT_EQ(deadForks, (std::set<std::string>{"shaders/gone"}));
}

}  // namespace ProjectShaderListTest_cpp
