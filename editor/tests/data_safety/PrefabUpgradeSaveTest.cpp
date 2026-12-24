// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A prefab file of an older version is written again in the current format the next time a
// scene using it is saved (Prefab::needsUpgrade), so a project upgraded from origin/main (prefab
// version 3) migrates once and stays migrated: tools/ci/upgrade_from_main/check.sh. A scene of an
// older format migrated, saved and read again by the next session is the scene the migration gave
// (#89: a migrated and re-saved scene was reported to render wrong). And a prefab file read while
// another program writes it (truncated, then written: a git checkout, a copy) keeps what that
// program wrote, and its instances end with it (#1585).

#include "asset/FileOpsTestProject.h"
#include "support/EditorTestSupport.h"
#include "support/QueuedEditorHost.h"

#include "Project.h"
#include "Scene.h"
#include "Stream.h"
#include "StreamMigrations.h"
#include "TempDir.h"
#include "command/CommandHandle.h"
#include "component/CameraComponent.h"
#include "component/Transform.h"
#include "util/Prefab.h"

#include "yaml-cpp/yaml.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace prefab_upgrade_save_test {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;


    int fileVersion(const fs::path& path, DocumentKind kind = DocumentKind::Prefab) {
        std::ifstream in(path);
        std::stringstream text;
        text << in.rdbuf();
        return StreamMigrations::readVersion(kind, YAML::Load(text.str()));
    }

    std::string upgradeNumbers(std::initializer_list<float> values) {
        std::string text;
        char buffer[32];
        for (float value : values) {
            std::snprintf(buffer, sizeof(buffer), " %.4f", static_cast<double>(value));
            text += buffer;
        }
        return text;
    }

    // What a scene holds whatever its file spells: each GameObject by its path of names, with its
    // local transform and its camera, sorted (ids aside)
    std::vector<std::string> upgradeSceneObjects(SceneProject& sceneProject) {
        std::vector<std::string> objects;
        Scene* scene = sceneProject.scene;
        for (Entity entity : sceneProject.entities) {
            std::string path = scene->getEntityName(entity);
            const Transform* transform = scene->findComponent<Transform>(entity);
            for (Entity parent = transform ? transform->parent : NULL_ENTITY; parent != NULL_ENTITY;) {
                path = scene->getEntityName(parent) + "/" + path;
                const Transform* above = scene->findComponent<Transform>(parent);
                parent = above ? above->parent : NULL_ENTITY;
            }
            if (transform) {
                path += " t" + upgradeNumbers({transform->position.x, transform->position.y, transform->position.z,
                                               transform->rotation.w, transform->rotation.x, transform->rotation.y, transform->rotation.z,
                                               transform->scale.x, transform->scale.y, transform->scale.z});
            }
            if (const CameraComponent* camera = scene->findComponent<CameraComponent>(entity)) {
                path += " c" + std::to_string(static_cast<int>(camera->type)) +
                        upgradeNumbers({camera->yfov, camera->nearClip, camera->farClip, camera->leftClip, camera->rightClip,
                                        camera->bottomClip, camera->topClip});
            }
            objects.push_back(path);
        }
        std::sort(objects.begin(), objects.end());
        return objects;
    }

    uint32_t upgradeLoadScene(Project& project, const fs::path& relative) {
        uint32_t sceneId = project.findSceneByPath(relative);
        if (sceneId == NULL_PROJECT_SCENE || !project.getScene(sceneId)->scene) {
            project.loadScene(relative, true, sceneId == NULL_PROJECT_SCENE, true);
            sceneId = project.findSceneByPath(relative);
        }
        return sceneId;
    }

}

namespace prefab_upgrade_save_test {

using namespace prefab_upgrade_save_test;

TEST(PrefabUpgradeSave, MigratedPrefabIsWrittenInTheCurrentVersionWithItsScene) {
    ensureEngine();
    jasperengine::test::TempDir dir;
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", dir.path(),
             fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    const fs::path enemy = dir.path() / "prefabs" / "Enemy.prefab";
    // what origin/main writes (Prefab::FILE_VERSION 3 there): migrated 3 -> current on load
    ASSERT_EQ(fileVersion(enemy), 3);
    ASSERT_GT(StreamMigrations::currentVersion(DocumentKind::Prefab), 3);

    auto project = std::make_unique<Project>();
    project->setSkipProjectLock(true);
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    uint32_t sceneId = 0;
    for (SceneProject& candidate : project->getScenes()) {
        if (candidate.filepath.filename() == "Main Scene.scene") sceneId = candidate.id;
    }
    ASSERT_NE(sceneId, 0u);
    if (!project->getScene(sceneId)->scene) project->loadScene(project->getScene(sceneId)->filepath, true, false, true);
    ASSERT_NE(project->getScene(sceneId)->scene, nullptr);

    const Prefab* loaded = project->getPrefab(fs::path("prefabs/Enemy.prefab"));
    ASSERT_NE(loaded, nullptr);
    EXPECT_TRUE(loaded->needsUpgrade) << "a prefab read from an older version is due to be written again";

    std::string error;
    ASSERT_TRUE(project->saveSceneNow(sceneId, {}, &error)) << error;
    EXPECT_EQ(fileVersion(enemy), StreamMigrations::currentVersion(DocumentKind::Prefab))
        << "saving a scene that uses the prefab writes it in the current version";

    for (SceneProject& open : project->getScenes()) CommandHandle::remove(open.id);
    project->releaseScenes();
}

// #89: open an old scene (migrated in memory), save it, open the project again: the scene read back
// is the one the migration gave, GameObject for GameObject (transforms, cameras, prefab instances),
// and its file encodes the same again
TEST(PrefabUpgradeSave, MigratedSceneReadsBackAsMigrated) {
    ensureEngine();
    struct UpgradeCase {
        const char* project;
        const char* scene;
        const char* copyFrom;   // a scene of another fixture copied into the project first
    };
    const UpgradeCase cases[] = {
        {"prefab-runtime", "Main Scene.scene", nullptr},   // prefab instances (nested), prefabs at version 3
        {"shadows", "Legacy.scene", nullptr},              // shadow settings of format 0
        {"shadows", "Particles.scene", "particles/legacy/Legacy.scene"},   // a camera, old particle systems
    };
    for (const UpgradeCase& upgrade : cases) {
        SCOPED_TRACE(std::string(upgrade.project) + "/" + upgrade.scene);
        jasperengine::test::TempDir dir;
        const fs::path repo = fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures";
        fs::copy(repo / upgrade.project, dir.path(), fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        const fs::path relative = upgrade.scene;
        if (upgrade.copyFrom) fs::copy_file(repo / upgrade.copyFrom, dir.path() / relative, fs::copy_options::overwrite_existing);
        ASSERT_LT(fileVersion(dir.path() / relative, DocumentKind::Scene), StreamMigrations::currentVersion(DocumentKind::Scene));

        std::vector<std::string> migrated;
        std::string written;
        {
            auto project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
            const uint32_t sceneId = upgradeLoadScene(*project, relative);
            ASSERT_NE(project->getScene(sceneId), nullptr);
            ASSERT_NE(project->getScene(sceneId)->scene, nullptr);
            migrated = upgradeSceneObjects(*project->getScene(sceneId));
            ASSERT_FALSE(migrated.empty());
            std::string error;
            ASSERT_TRUE(project->saveSceneNow(sceneId, {}, &error)) << error;
            written = YAML::Dump(Stream::encodeSceneProject(project.get(), project->getScene(sceneId)));
            closeProject(*project);
        }
        EXPECT_EQ(fileVersion(dir.path() / relative, DocumentKind::Scene), StreamMigrations::currentVersion(DocumentKind::Scene));

        auto project = std::make_unique<Project>();
        project->setSkipProjectLock(true);
        ASSERT_TRUE(project->loadProject(dir.path(), false));
        const uint32_t sceneId = upgradeLoadScene(*project, relative);
        ASSERT_NE(project->getScene(sceneId), nullptr);
        ASSERT_NE(project->getScene(sceneId)->scene, nullptr);
        EXPECT_EQ(upgradeSceneObjects(*project->getScene(sceneId)), migrated) << "the saved scene reads back as the migrated one";
        EXPECT_EQ(YAML::Dump(Stream::encodeSceneProject(project.get(), project->getScene(sceneId))), written)
            << "and encodes as it was written";
        closeProject(*project);
    }
}

class PrefabFileBeingWritten : public FileOpsProjectTest {
protected:
    const std::string ENEMY = "prefabs/Enemy.prefab";
    const fs::path MAIN = "Main Scene.scene";
    std::string whole;
    uint32_t other = NULL_PROJECT_SCENE;

    void SetUp() override {
        FileOpsProjectTest::SetUp();
        whole = text(ENEMY);
    }

    // the scene opened anew: its objects (its instances' too)
    std::vector<std::string> open() {
        const uint32_t sceneId = upgradeLoadScene(*project, MAIN);
        SceneProject* sceneProject = project->getScene(sceneId);
        if (!sceneProject || !sceneProject->scene) {
            ADD_FAILURE() << "the scene did not open";
            return {};
        }
        return upgradeSceneObjects(*sceneProject);
    }

    std::vector<std::string> objects() { return upgradeSceneObjects(*project->getScene(project->findSceneByPath(MAIN))); }

    void close() {
        // the last open scene cannot close
        if (!project->getScene(other)) other = project->createNewScene("Other", SceneType::SCENE_3D);
        std::string error;
        ASSERT_TRUE(project->closeSceneNow(project->findSceneByPath(MAIN), UnsavedChoice::Discard, &error)) << error;
    }

    // Save (Ctrl+S), whose end the main thread takes
    bool saveInBackground() {
        QueuedEditorHost host;
        HostScope scope(host);
        auto result = std::make_shared<std::pair<bool, bool>>(false, false);
        project->saveSceneToPathAsync(project->findSceneByPath(MAIN), MAIN, [result](bool success) { *result = {true, success}; });
        return host.runUntil(result->first) && result->second;
    }

    // the scene's file with its instances' members, and the references to them, by the prefab's ids
    // instead of the scene's (a member the cut file lacks comes back with another of those)
    std::string sceneFile() const {
        std::string file = text(MAIN.string());
        const std::regex pair("\\[([0-9]+), ([0-9]+)\\]");
        std::vector<std::pair<std::string, std::string>> members;
        for (std::sregex_iterator it(file.begin(), file.end(), pair), end; it != end; ++it) members.emplace_back((*it)[1], (*it)[2]);
        file = std::regex_replace(file, pair, "[$1, member]");
        for (const auto& [registry, local] : members) {
            file = std::regex_replace(file, std::regex("value: " + local + "\n"), "value: member " + registry + "\n");
        }
        return file;
    }

    std::string upTo(const std::string& mark) const {
        const size_t at = whole.find(mark);
        EXPECT_NE(at, std::string::npos) << mark;
        return whole.substr(0, at);
    }
};

// The save that brings a version 3 file to the current version starts from the file as it is now
TEST_F(PrefabFileBeingWritten, TheUpgradeKeepsWhatWasWrittenSinceItWasRead) {
    open();
    ASSERT_NE(project->getPrefab(ENEMY), nullptr);
    ASSERT_TRUE(project->getPrefab(ENEMY)->needsUpgrade);
    std::string edited = whole;
    const std::string body = "name: Body\n";
    edited.replace(edited.find(body), body.size(), "name: Torso\n");
    dir.write(ENEMY, edited);

    std::string error;
    ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
    EXPECT_NE(text(ENEMY).find("name: Torso"), std::string::npos) << text(ENEMY);
    EXPECT_EQ(fileVersion(abs(ENEMY)), StreamMigrations::currentVersion(DocumentKind::Prefab));
}

// ... and a file that cannot be read at that moment (truncated, or deleted before its new version)
// is left alone
TEST_F(PrefabFileBeingWritten, TheUpgradeDoesNotReplaceAnEmptyOrDeletedFile) {
    open();
    dir.write(ENEMY, "");
    std::string error;
    ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
    EXPECT_EQ(text(ENEMY), "");
    fs::remove(abs(ENEMY));
    ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
    EXPECT_FALSE(exists(ENEMY));
}

// A cut file that reads as an old prefab, then the whole one of the current version with the same
// time: a save of the scene, in the background as the menu's or at once, leaves every byte of it, and
// the open scene and its file have the whole instance
TEST_F(PrefabFileBeingWritten, ASaveBetweenTheCutFileAndTheRefreshLeavesTheWholeFileAsWritten) {
    open();
    std::string error;
    ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
    const std::string current = text(ENEMY);
    ASSERT_NE(current, whole);
    const std::vector<std::string> before = objects();
    const std::string scene = sceneFile();

    for (const bool background : {true, false}) {
        SCOPED_TRACE(background ? "in the background" : "at once");
        ASSERT_NO_FATAL_FAILURE(close());
        dir.write(ENEMY, upTo("    children:"));
        project->refreshAssetDatabase(true);
        open();
        ASSERT_NE(project->getPrefab(ENEMY), nullptr);
        ASSERT_TRUE(project->getPrefab(ENEMY)->needsUpgrade);
        ASSERT_NE(objects(), before);
        const fs::file_time_type time = fs::last_write_time(abs(ENEMY));
        dir.write(ENEMY, current);
        fs::last_write_time(abs(ENEMY), time);

        if (background) {
            ASSERT_TRUE(saveInBackground());
        } else {
            ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
        }
        EXPECT_EQ(text(ENEMY), current);
        EXPECT_EQ(objects(), before);
        EXPECT_EQ(sceneFile(), scene) << "no override nobody made";
        project->refreshAssetDatabase(true);
        EXPECT_EQ(objects(), before);
        ASSERT_NO_FATAL_FAILURE(close());
        EXPECT_EQ(open(), before) << "the saved scene read again";
        EXPECT_EQ(text(ENEMY), current);
    }
}

// An empty file has no version, as the oldest prefabs: it is not one of them
TEST_F(PrefabFileBeingWritten, AFileWithoutGameObjectsIsNotAnOldPrefab) {
    for (const char* file : {"", "type: Prefab\n", "type: Prefab\nversion: 2\nmembers:\n"}) {
        Prefab prefab;
        prefab.loadRegistry(YAML::Load(file));
        EXPECT_EQ(prefab.root, NULL_ENTITY) << file;
    }
    Prefab old;
    old.loadRegistry(YAML::Load("type: Prefab\nversion: 2\nmembers: []\n"));
    EXPECT_NE(old.root, NULL_ENTITY) << "an old prefab with nothing in it still loads";
}

// A scene opened while the file holds only its first lines: a Missing Prefab, back with the rest
TEST_F(PrefabFileBeingWritten, ASceneOpenedOnAFilesFirstLinesGetsItsInstancesWithTheRest) {
    const std::vector<std::string> before = open();
    ASSERT_NO_FATAL_FAILURE(close());
    fs::remove(abs(ENEMY));
    project->refreshAssetDatabase(true);
    dir.write(ENEMY, upTo("members:"));
    EXPECT_NE(open(), before);
    dir.write(ENEMY, whole);
    project->refreshAssetDatabase(true);
    EXPECT_EQ(objects(), before);
}

// The same file cut where it still reads as a prefab, loaded before the asset database knew it
TEST_F(PrefabFileBeingWritten, APrefabLoadedFromACutFileIsReadAgainWhenTheFileArrives) {
    const std::vector<std::string> before = open();
    ASSERT_NO_FATAL_FAILURE(close());
    fs::remove(abs(ENEMY));
    project->refreshAssetDatabase(true);
    dir.write(ENEMY, upTo("    children:"));
    ASSERT_NE(project->loadPrefabAsset(ENEMY), nullptr);
    dir.write(ENEMY, whole);
    open();
    project->refreshAssetDatabase(true);
    EXPECT_EQ(objects(), before);
}

}  // namespace prefab_upgrade_save_test
