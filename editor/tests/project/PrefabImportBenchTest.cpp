// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The cook pass's longest step with one top-level instance of a large prefab (#1443): the decode of
// a closed scene holding it, and the prefab's own bake. Slicing cuts a scene between its top-level
// GameObjects (#1397), so what is below one of them is one frame.

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"

#include "Project.h"
#include "Stream.h"
#include "TempDir.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/CreatePrefabCmd.h"
#include "command/type/ImportPrefabCmd.h"
#include "project/ProjectPrefabs.h"
#include "project/ProjectCook.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace PrefabImportBenchTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::editor::test::perfSlack;
namespace fs = std::filesystem;

namespace {

    constexpr int BENCH_COOKS = 5;
    constexpr int NESTED = 16;
    constexpr int NESTED_IN_EACH = 4;
    constexpr int PARTS = 4;
    constexpr size_t GAMEOBJECTS = 1 + NESTED * (1 + NESTED_IN_EACH * (1 + PARTS));
    static_assert(GAMEOBJECTS == 337);

    class PrefabImportBenchSlow : public ::testing::Test {
    protected:
        jasperengine::test::TempDir dir;
        fs::path root;
        std::unique_ptr<Project> project;
        uint32_t base = NULL_PROJECT_SCENE;

        void SetUp() override {
            jasperengine::editor::test::ensureEngine();
            root = dir.path() / "project";
            fs::create_directories(root / ".jasperengine");
            std::ofstream(root / "project.yaml") << "name: prefabimport\n";
            std::ofstream(root / "CMakeLists.txt") << "# the project's build\n";
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(root, false));
            base = newScene("Base");
        }

        void TearDown() override {
            if (project) jasperengine::editor::test::closeProject(*project);
        }

        uint32_t newScene(const std::string& name) {
            std::string error;
            const uint32_t id = project->createSceneNow(name, SceneType::SCENE_3D, {}, false, UnsavedChoice::Discard, &error);
            EXPECT_NE(project->getScene(id), nullptr) << error;
            return id;
        }

        Entity create(const std::string& name, EntityCreationType type, Entity parent = NULL_ENTITY) {
            auto* cmd = new CreateEntityCmd(project.get(), base, name, type, parent);
            cmd->setQuiet(true);
            EXPECT_TRUE(CommandHandle::get(base)->addCommandNoMerge(cmd));
            return cmd->getEntity();
        }

        Entity instantiate(uint32_t scene, const std::string& path, Entity parent, const Vector3& position) {
            auto* cmd = new ImportPrefabCmd(project.get(), scene, path, parent);
            cmd->setQuiet(true);
            cmd->setPlacement(position, Quaternion(), Vector3(1, 1, 1));
            EXPECT_TRUE(CommandHandle::get(scene)->addCommandNoMerge(cmd)) << path;
            return cmd->getRootEntity();
        }

        void makePrefab(Entity entity, const std::string& path) {
            SceneProject* scene = project->getScene(base);
            ASSERT_TRUE(CommandHandle::get(base)->addCommandNoMerge(new CreatePrefabCmd(project.get(), base, path,
                Stream::encodeEntity(entity, scene->scene, project.get(), scene))));
        }

        void makeNested() {
            const Entity leaf = create("Leaf", EntityCreationType::BOX);
            for (int i = 0; i < PARTS; i++) create("Part" + std::to_string(i), EntityCreationType::BOX, leaf);
            makePrefab(leaf, "prefabs/Leaf.prefab");
            const Entity comp = create("Comp", EntityCreationType::GAMEOBJECT);
            for (int i = 0; i < NESTED_IN_EACH; i++) instantiate(base, "prefabs/Leaf.prefab", comp, Vector3(2.0f * i, 0, 0));
            makePrefab(comp, "prefabs/Comp.prefab");
            const Entity mega = create("Mega", EntityCreationType::GAMEOBJECT);
            for (int i = 0; i < NESTED; i++) instantiate(base, "prefabs/Comp.prefab", mega, Vector3(9.0f * (i % 4), 0, 9.0f * (i / 4)));
            makePrefab(mega, "prefabs/Mega.prefab");
        }

        void makeFlat() {
            const Entity flat = create("Flat", EntityCreationType::BOX);
            for (size_t i = 1; i < GAMEOBJECTS; i++) create("Part" + std::to_string(i), EntityCreationType::BOX, flat);
            makePrefab(flat, "prefabs/Flat.prefab");
        }

        // a closed scene of one top-level instance of `prefab`, its import timed as the cook pass makes it
        // (`loaded`: another open scene holds the prefab; else each cook reads its file twice, for the
        // scene and for the bake)
        void bench(const std::string& what, const std::string& prefab, size_t gameObjects, bool loaded = true) {
            const uint32_t scene = newScene("Huge");
            const size_t before = project->getScene(scene)->entities.size();   // a new scene's own
            instantiate(scene, prefab, NULL_ENTITY, Vector3(0, 0, 0));
            ASSERT_EQ(project->getScene(scene)->entities.size() - before, gameObjects);
            std::string error;
            ASSERT_TRUE(project->saveSceneNow(scene, "Huge.scene", &error)) << error;
            ASSERT_TRUE(project->saveSceneNow(base, "Base.scene", &error)) << error;
            ASSERT_TRUE(project->closeSceneNow(scene, UnsavedChoice::Discard, &error)) << error;
            if (!loaded) {
                const uint32_t front = newScene("Front");
                ASSERT_TRUE(project->saveSceneNow(front, "Front.scene", &error)) << error;
                ASSERT_TRUE(project->closeSceneNow(base, UnsavedChoice::Discard, &error)) << error;
                ASSERT_EQ(project->prefabs().getPrefab(prefab), nullptr);
            }

            std::vector<double> decodes;
            std::vector<double> bakes;
            std::vector<double> longest;
            for (int cook = 0; cook < BENCH_COOKS; cook++) {
                std::error_code ec;
                fs::remove_all(root / ".jasperengine/cooked", ec);
                project->cook().markGeneratedSourcesDirty();
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
                do {
                    project->cook().updateGeneratedSources();
                    std::this_thread::yield();
                } while (project->cook().getCookProgress().active && std::chrono::steady_clock::now() < deadline);
                ASSERT_FALSE(project->cook().getCookProgress().active);
                ASSERT_TRUE(fs::exists(root / ".jasperengine/cooked/scenes" / (std::to_string(scene) + ".jscn")));
                decodes.push_back(project->cook().getCookProgress().longestClosedMs);
                bakes.push_back(project->cook().getCookProgress().longestBakeMs);
                longest.push_back(project->cook().getCookProgress().longestStepMs);
            }
            const auto text = [](std::vector<double> values) {
                std::sort(values.begin(), values.end());
                char line[96];
                std::snprintf(line, sizeof(line), "%.1f ms [%.1f, %.1f]", values[values.size() / 2], values.front(), values.back());
                return std::string(line);
            };
            std::printf("[ bench ] %s, %zu GameObjects in one top-level instance, median [min, max] of %d cooks: the scene's longest step "
                        "%s, the longest bake %s, the longest step of all %s (budget 50)\n",
                        what.c_str(), gameObjects, BENCH_COOKS, text(decodes).c_str(), text(bakes).c_str(), text(longest).c_str());
            std::fflush(stdout);
            if (const double slack = perfSlack(); slack > 0.0) {
                std::sort(longest.begin(), longest.end());
                EXPECT_LE(longest[longest.size() / 2], 50.0 * slack);
            }
        }
    };

}

// The issue's case: 16 nested prefabs of 4 nested prefabs of 5 cubes
TEST_F(PrefabImportBenchSlow, OneInstanceOfNestedPrefabs) {
    makeNested();
    bench("nested prefabs (16 of 4 of 5)", "prefabs/Mega.prefab", GAMEOBJECTS);
}

TEST_F(PrefabImportBenchSlow, OneInstanceOfNestedPrefabsNotLoaded) {
    makeNested();
    bench("nested prefabs (16 of 4 of 5), not loaded", "prefabs/Mega.prefab", GAMEOBJECTS, false);
}

// The same number of GameObjects in one prefab with nothing nested: each is its own work
TEST_F(PrefabImportBenchSlow, OneInstanceOfAFlatPrefab) {
    makeFlat();
    bench("one flat prefab", "prefabs/Flat.prefab", GAMEOBJECTS);
}

// The same with no open scene holding the prefab: its file is read in the pass too
TEST_F(PrefabImportBenchSlow, OneInstanceOfAFlatPrefabNotLoaded) {
    makeFlat();
    bench("one flat prefab, not loaded", "prefabs/Flat.prefab", GAMEOBJECTS, false);
}

}  // namespace PrefabImportBenchTest_cpp
