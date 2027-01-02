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
#include "command/type/PropertyCmd.h"
#include "component/CameraComponent.h"
#include "component/Transform.h"
#include "organisation/AssetLabels.h"
#include "reload/HotReloadService.h"
#include "util/AssetDatabase.h"
#include "util/Prefab.h"

#include "yaml-cpp/yaml.h"
#include "project/ProjectPrefabs.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
    #include <unistd.h>
#endif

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

    const Prefab* loaded = project->prefabs().getPrefab(fs::path("prefabs/Enemy.prefab"));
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
// (also one that accepts the loss of what a file held: the prefab has no edit to put over it)
class PrefabUpgradePolicy : public PrefabFileBeingWritten, public ::testing::WithParamInterface<DegradedSavePolicy> {};

INSTANTIATE_TEST_SUITE_P(Policies, PrefabUpgradePolicy, ::testing::Values(DegradedSavePolicy::Refuse, DegradedSavePolicy::SaveAnyway),
                         [](const auto& info) { return std::string(info.param == DegradedSavePolicy::Refuse ? "Refuse" : "SaveAnyway"); });

TEST_P(PrefabUpgradePolicy, TheUpgradeKeepsWhatWasWrittenSinceItWasRead) {
    open();
    ASSERT_NE(project->prefabs().getPrefab(ENEMY), nullptr);
    ASSERT_TRUE(project->prefabs().getPrefab(ENEMY)->needsUpgrade);
    std::string edited = whole;
    const std::string body = "name: Body\n";
    edited.replace(edited.find(body), body.size(), "name: Torso\n");
    dir.write(ENEMY, edited);

    std::string error;
    ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error, GetParam())) << error;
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
        ASSERT_NE(project->prefabs().getPrefab(ENEMY), nullptr);
        ASSERT_TRUE(project->prefabs().getPrefab(ENEMY)->needsUpgrade);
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

// The file of a version 1 prefab is its GameObject: read before or after the editor put the GUID in, a save
// writes the same one (#1708)
TEST(PrefabUpgradeSave, AVersion1FilesIdentityIsNotItsGameObjects) {
    const std::string object = "type: Entity\nentity: 1050\nname: Gem\nkept: 1\ncomponents:\n  transform:\n    position: [1, 2, 3]\n";
    const auto saved = [](const std::string& file) {
        Prefab prefab;
        prefab.loadRegistry(YAML::Load(file));
        return YAML::Dump(Stream::encodeEntity(1050, prefab.registry.get()));
    };
    const std::string without = saved(object);
    EXPECT_NE(without.find("kept: 1"), std::string::npos) << "a key nobody knows stays: " << without;
    EXPECT_EQ(saved("guid: 0123456789abcdef0123456789abcdef\nformerGuids: [fedcba9876543210fedcba9876543210]\nlabels: [Props]\n" + object), without);
    // one saved into it by an earlier editor stays, as any key nobody knows
    const std::string stray = "guid: 0123456789abcdef0123456789abcdef";
    EXPECT_NE(saved("type: Prefab\nversion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Prefab)) +
                    "\nnextEntity: 1051\nroot: 1050\nmembers:\n  - type: Entity\n    entity: 1050\n    name: Gem\n    " + stray + "\n").find(stray),
              std::string::npos);
}

// ... and the upgraded file has it in its header
TEST_F(PrefabFileBeingWritten, AVersion1FilesIdentityStaysTheFiles) {
    const std::string guid = project->getAssetDatabase().getGuid(ENEMY);
    const std::string former = "fedcba9876543210fedcba9876543210";
    project->getAssetLabels().waitUntilReady();
    dir.write(ENEMY, "guid: " + guid + "\nformerGuids: [" + former + "]\nlabels: [Props]\n"
                     "type: Entity\nentity: 1050\nname: Gem\ncomponents:\n  transform:\n    position: [1, 2, 3]\n");
    project->refreshAssetDatabase(true);
    open();
    std::string error;
    ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
    ASSERT_EQ(fileVersion(abs(ENEMY)), StreamMigrations::currentVersion(DocumentKind::Prefab));
    const YAML::Node file = YAML::Load(text(ENEMY));
    EXPECT_EQ(file["guid"].as<std::string>(""), guid);
    ASSERT_TRUE(file["formerGuids"] && file["labels"]) << text(ENEMY);
    EXPECT_EQ(file["formerGuids"][0].as<std::string>(""), former);
    EXPECT_EQ(file["labels"][0].as<std::string>(""), "Props");
    const YAML::Node object = file["members"][0]["children"][0];
    ASSERT_EQ(object["name"].as<std::string>(""), "Gem") << text(ENEMY);
    EXPECT_FALSE(object["guid"] || object["formerGuids"] || object["labels"]) << text(ENEMY);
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
    ASSERT_NE(project->prefabs().loadPrefabAsset(ENEMY), nullptr);
    dir.write(ENEMY, whole);
    open();
    project->refreshAssetDatabase(true);
    EXPECT_EQ(objects(), before);
}

// #1591: a prefab edited from a scene, and its file changed by another program since
class EditedPrefabFileChanged : public PrefabFileBeingWritten {
protected:
    std::string theirs;

    // The scene and its prefabs saved in the current version, Enemy's root scaled and unsaved, and another
    // program's Enemy on the disk, its Body renamed
    void SetUp() override {
        PrefabFileBeingWritten::SetUp();
        open();
        ASSERT_TRUE(save());
        edit(3);
        theirs = text(ENEMY);
        const std::string body = "name: Body\n";
        ASSERT_NE(theirs.find(body), std::string::npos);
        theirs.replace(theirs.find(body), body.size(), "name: Torso\n");
        dir.write(ENEMY, theirs);
    }

    Prefab& enemy() { return *project->prefabs().getPrefab(ENEMY); }
    float editedScale() { return enemy().registry->getComponent<Transform>(enemy().root).scale.x; }
    void edit(float value) {
        enemy().registry->getComponent<Transform>(enemy().root).scale = Vector3(value, value, value);
        enemy().isModified = true;
    }
    bool save(DegradedSavePolicy policy = DegradedSavePolicy::Refuse) {
        std::string error;
        const bool saved = project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error, policy);
        EXPECT_TRUE(saved) << error;
        return saved;
    }
    bool shows(const std::string& name) {
        const std::vector<std::string> list = objects();
        return std::any_of(list.begin(), list.end(), [&](const std::string& object) { return object.find(name) != std::string::npos; });
    }
    bool asks() { return project->prefabs().getReplacedPrefabs() == std::set<fs::path>{ENEMY}; }
};

TEST_F(EditedPrefabFileChanged, ASaveLeavesTheFileAndAsksAndKeepMineWritesOverIt) {
    ASSERT_TRUE(save()) << "the scene is written";
    EXPECT_EQ(text(ENEMY), theirs);
    EXPECT_TRUE(asks());
    EXPECT_EQ(project->prefabs().getRefusedPrefabFileSaves(), 1u);
    EXPECT_TRUE(enemy().isModified);
    EXPECT_EQ(editedScale(), 3) << "the edit stays in the editor";

    project->prefabs().keepPrefabFile(ENEMY);
    EXPECT_FALSE(asks());
    ASSERT_TRUE(save());
    EXPECT_EQ(text(ENEMY).find("name: Torso"), std::string::npos) << text(ENEMY);
    EXPECT_NE(text(ENEMY).find("scale: [3, 3, 3]"), std::string::npos) << text(ENEMY);
    EXPECT_FALSE(enemy().isModified);
}

TEST_F(EditedPrefabFileChanged, TheRefreshAsksAndReloadTakesTheFile) {
    project->refreshAssetDatabase(true);
    EXPECT_TRUE(asks()) << "before any save";
    EXPECT_EQ(editedScale(), 3);

    ASSERT_TRUE(project->prefabs().reloadPrefabFile(ENEMY));
    EXPECT_FALSE(asks());
    EXPECT_FALSE(enemy().isModified);
    EXPECT_EQ(editedScale(), 1);
    EXPECT_TRUE(shows("Torso")) << "its instances follow";
    ASSERT_TRUE(save());
    EXPECT_EQ(text(ENEMY), theirs);
}

TEST_F(EditedPrefabFileChanged, AnUndoneEditOrTheScenesReloadTakesTheFileToo) {
    project->refreshAssetDatabase(true);
    ASSERT_TRUE(asks());
    edit(1);
    enemy().isModified = false;   // as its undo leaves it
    project->prefabs().updateReplacedPrefabs();
    EXPECT_FALSE(asks());
    EXPECT_TRUE(shows("Torso"));

    edit(3);
    // (another length: two writes within one tick of the file clock, 16 ms on Windows, have the same time)
    std::string again = theirs;
    again.replace(again.find("name: Torso\n"), 12, "name: Ribcage\n");
    dir.write(ENEMY, again);
    project->refreshAssetDatabase(true);
    ASSERT_TRUE(asks());
    std::string error;
    ASSERT_TRUE(project->reloadSceneFromDisk(project->findSceneByPath(MAIN), &error)) << error;
    EXPECT_FALSE(asks());
    EXPECT_TRUE(shows("Ribcage"));
    EXPECT_EQ(text(ENEMY), again);
}

TEST_F(EditedPrefabFileChanged, ASaveThatAcceptsTheLossWritesOverIt) {
    ASSERT_TRUE(save(DegradedSavePolicy::SaveAnyway));
    EXPECT_FALSE(asks());
    EXPECT_EQ(text(ENEMY).find("name: Torso"), std::string::npos);
    EXPECT_NE(text(ENEMY).find("scale: [3, 3, 3]"), std::string::npos) << text(ENEMY);
}

// Save Anyway answers for the values the scene's file lost alone, not for the prefab's file (#1632)
TEST_F(EditedPrefabFileChanged, SaveAnywayAsksAboutItFirst) {
    const uint32_t sceneId = project->findSceneByPath(MAIN);
    LoadIssue lost;
    lost.fate = LoadIssueFate::Dropped;
    project->getScene(sceneId)->loadReport.issues.push_back(lost);
    project->getScene(sceneId)->isModified = true;
    DegradedSaveHost host;
    HostScope scope(host);
    const auto saveScene = [&]() {
        auto result = std::make_shared<std::pair<bool, bool>>(false, false);
        project->saveScene(sceneId, [result](bool success) { *result = {true, success}; });
        EXPECT_TRUE(host.runUntil(result->first));
        return result->second;
    };
    EXPECT_FALSE(saveScene());
    EXPECT_EQ(host.asked, 0) << "no dialog before the answer about the prefab";
    EXPECT_TRUE(asks());
    EXPECT_EQ(text(ENEMY), theirs);

    project->prefabs().keepPrefabFile(ENEMY);
    EXPECT_TRUE(saveScene());
    EXPECT_EQ(host.asked, 1);
    EXPECT_NE(text(ENEMY).find("scale: [3, 3, 3]"), std::string::npos) << text(ENEMY);
}

// The same for a save that is refused: the next one may accept every loss (an agent's allow_data_loss)
TEST_F(EditedPrefabFileChanged, ASaveRefusedForLostValuesNamesItToo) {
    const uint32_t sceneId = project->findSceneByPath(MAIN);
    LoadIssue lost;
    lost.fate = LoadIssueFate::Dropped;
    project->getScene(sceneId)->loadReport.issues.push_back(lost);
    SaveResult outcome = SaveResult::Saved;
    EXPECT_FALSE(project->saveSceneNow(sceneId, {}, nullptr, DegradedSavePolicy::Refuse, &outcome));
    EXPECT_EQ(outcome, SaveResult::RefusedDegraded);
    EXPECT_TRUE(asks());
    EXPECT_EQ(project->prefabs().getRefusedPrefabFileSaves(), 1u);
    EXPECT_EQ(text(ENEMY), theirs);
}

// Nor do the values its own file lost hide it (#1639)
TEST_F(EditedPrefabFileChanged, ItsOwnLostValuesDoNotHideIt) {
    LoadIssue lost;
    lost.fate = LoadIssueFate::Dropped;
    enemy().loadReport.issues.push_back(lost);
    EXPECT_EQ(project->prefabs().savePrefabToDisk(ENEMY), SaveResult::RefusedDegraded);
    EXPECT_TRUE(asks());
    EXPECT_EQ(project->prefabs().getRefusedPrefabFileSaves(), 1u);
    EXPECT_EQ(text(ENEMY), theirs);
}

// The user's answers to the questions the bar asks
class AnsweringHost : public EditorHost {
public:
    bool yes = true;
    int asked = 0;
    void registerConfirmAlert(std::string, std::string, std::function<void()> onYes, std::function<void()>) override {
        asked++;
        if (yes && onYes) onYes();
    }
};

TEST_F(EditedPrefabFileChanged, ReloadAsksBeforeTheEditGoes) {
    AnsweringHost host;
    HostScope scope(host);
    HotReloadService& bar = HotReloadService::get();
    bar.startWatching(*project);
    project->refreshAssetDatabase(true);
    ASSERT_TRUE(asks());

    host.yes = false;
    bar.reloadPrefabFromDisk(ENEMY);
    EXPECT_EQ(host.asked, 1);
    EXPECT_TRUE(asks());
    EXPECT_EQ(editedScale(), 3);

    host.yes = true;
    bar.reloadPrefabFromDisk(ENEMY);
    EXPECT_FALSE(asks());
    EXPECT_EQ(editedScale(), 1);
    EXPECT_TRUE(shows("Torso"));
}

#ifndef _WIN32
// Not taken for one that is gone, which a save writes again
TEST_F(EditedPrefabFileChanged, ASaveLeavesAFileThatCannotBeRead) {
    if (::geteuid() == 0) GTEST_SKIP() << "root reads every file";
    fs::permissions(abs(ENEMY), fs::perms::owner_write);
    ASSERT_TRUE(save()) << "the scene is written";
    EXPECT_TRUE(asks());
    EXPECT_TRUE(enemy().isModified);
    fs::permissions(abs(ENEMY), fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_EQ(text(ENEMY), theirs);

    fs::remove(abs(ENEMY));
    ASSERT_TRUE(save());
    EXPECT_NE(text(ENEMY).find("scale: [3, 3, 3]"), std::string::npos) << "one that is gone is written again";
}
#endif

// The same prefab open in Prefab Mode with an edit there, and maybe one of a scene too (the parameter):
// one question, whose answer is the stage's and its asset's
class PrefabStageFileChanged : public PrefabFileBeingWritten, public ::testing::WithParamInterface<bool> {
protected:
    AnsweringHost host;
    HostScope scope{host};
    HotReloadService& bar = HotReloadService::get();
    std::string ours;
    std::string theirs;

    void SetUp() override {
        PrefabFileBeingWritten::SetUp();
        open();
        std::string error;
        ASSERT_TRUE(project->saveSceneNow(project->findSceneByPath(MAIN), {}, &error)) << error;
        bar.startWatching(*project);
        project->prefabs().setPrefabAutoSave(false);
        ours = text(ENEMY);
        theirs = ours;
        const std::string body = "name: Body\n";
        ASSERT_NE(theirs.find(body), std::string::npos);
        theirs.replace(theirs.find(body), body.size(), "name: Torso\n");
        if (GetParam()) {
            Prefab& prefab = *project->prefabs().getPrefab(ENEMY);
            prefab.registry->getComponent<Transform>(prefab.root).position = Vector3(7, 7, 7);
            prefab.isModified = true;
        }
        ASSERT_TRUE(project->prefabs().openPrefabStage(ENEMY));
        ASSERT_TRUE(CommandHandle::get(id())->addCommandNoMerge(new PropertyCmd<Vector3>(project.get(), id(), stage().root, ComponentType::Transform,
            "scale", Vector3(3, 3, 3))));
        dir.write(ENEMY, theirs);
    }

    PrefabStage& stage() { return *project->prefabs().getActivePrefabStage(); }
    uint32_t id() { return stage().sceneProject.id; }
    bool asks() { return bar.hasExternalChange(id()) || !project->prefabs().getReplacedPrefabs().empty(); }
    void watcherSeesIt() { bar.apply(ChangeSet::fromPaths({abs(ENEMY)}), ApplyOptions()); }
    bool stageShows(const std::string& name) {
        for (Entity entity : stage().sceneProject.entities) {
            if (stage().sceneProject.scene->getEntityName(entity) == name) return true;
        }
        return false;
    }
    void expectTheirs() {
        EXPECT_FALSE(asks()) << "one answer";
        EXPECT_FALSE(project->prefabs().getPrefab(ENEMY)->isModified);
        EXPECT_FALSE(project->prefabs().hasUnsavedPrefabStage(id()));
        EXPECT_TRUE(stageShows("Torso"));
        EXPECT_FLOAT_EQ(stage().sceneProject.scene->getComponent<Transform>(stage().root).scale.x, 1.0f);
        EXPECT_EQ(text(ENEMY), theirs);
    }
    void expectMine() {
        EXPECT_NE(text(ENEMY).find("scale: [3, 3, 3]"), std::string::npos) << text(ENEMY);
        EXPECT_EQ(text(ENEMY).find("name: Torso"), std::string::npos);
        EXPECT_FALSE(asks());
        EXPECT_FALSE(project->prefabs().hasUnsavedPrefabStage(id()));
    }
};

INSTANTIATE_TEST_SUITE_P(Asset, PrefabStageFileChanged, ::testing::Bool(),
                         [](const auto& info) { return std::string(info.param ? "Edited" : "Unedited"); });

TEST_P(PrefabStageFileChanged, ARefusedSaveThenReloadTakesTheFile) {
    EXPECT_FALSE(project->prefabs().savePrefabStage(id()));
    EXPECT_EQ(text(ENEMY), theirs);
    EXPECT_TRUE(bar.hasExternalChange(id()));
    watcherSeesIt();
    EXPECT_FALSE(project->prefabs().savePrefabStage(id())) << "not before the answer";
    EXPECT_EQ(text(ENEMY), theirs);

    bar.reloadFromDisk(id());
    EXPECT_EQ(host.asked, 1);
    expectTheirs();
}

TEST_P(PrefabStageFileChanged, ARefusedSaveThenKeepMineWritesOverTheFile) {
    EXPECT_FALSE(project->prefabs().savePrefabStage(id()));
    watcherSeesIt();
    bar.keepMine(id());
    EXPECT_FALSE(asks()) << "one answer";
    EXPECT_EQ(text(ENEMY), theirs) << "the next save writes";
    EXPECT_TRUE(project->prefabs().savePrefabStage(id()));
    expectMine();
}

// An agent's allow_data_loss accepts both, so the save refused before it names both (#1639)
TEST_P(PrefabStageFileChanged, ASaveRefusedForLostValuesAsksToo) {
    LoadIssue lost;
    lost.fate = LoadIssueFate::Dropped;
    project->prefabs().getPrefab(ENEMY)->loadReport.issues.push_back(lost);
    const uint64_t refusals = project->getRefusedChangedSaves();
    SaveResult outcome = SaveResult::Failed;
    EXPECT_FALSE(project->saveSceneNow(id(), {}, nullptr, DegradedSavePolicy::Refuse, &outcome));
    EXPECT_TRUE(bar.hasExternalChange(id()));
    EXPECT_GT(project->getRefusedChangedSaves(), refusals);
    EXPECT_EQ(text(ENEMY), theirs);
    // (an asset without edits of its own took their file, which loads completely)
    EXPECT_EQ(project->prefabs().isPrefabStageDegraded(id()), GetParam());
    EXPECT_EQ(outcome, GetParam() ? SaveResult::RefusedDegraded : SaveResult::Failed);
}

// The bar of a scene behind the stage asks for the prefab's edit: its answer is the stage's too
TEST_P(PrefabStageFileChanged, TheAnswerForThePrefabIsTheStages) {
    watcherSeesIt();
    bar.reloadPrefabFromDisk(ENEMY);
    EXPECT_EQ(host.asked, 1);
    expectTheirs();
}

// A branch switched there and back: the file is the one the stage came from
TEST_P(PrefabStageFileChanged, TheOldContentsAgainLeaveNothingToAsk) {
    watcherSeesIt();
    project->prefabs().updatePrefabStages(false);
    ASSERT_TRUE(bar.hasExternalChange(id()));

    dir.write(ENEMY, ours);
    watcherSeesIt();
    project->prefabs().updatePrefabStages(false);
    EXPECT_FALSE(asks());
    EXPECT_EQ(host.asked, 0);
    EXPECT_TRUE(project->prefabs().savePrefabStage(id()));
    expectMine();
}

// The asset stays the one the stage came from, but the file is not that
TEST_P(PrefabStageFileChanged, AFileThatCannotBeReadStillAsks) {
    dir.write(ENEMY, ours.substr(0, ours.size() / 2));
    watcherSeesIt();
    project->prefabs().updatePrefabStages(false);
    EXPECT_TRUE(bar.hasExternalChange(id()));
}

#ifndef _WIN32
TEST_P(PrefabStageFileChanged, ASaveLeavesAFileThatCannotBeRead) {
    if (::geteuid() == 0) GTEST_SKIP() << "root reads every file";
    fs::permissions(abs(ENEMY), fs::perms::owner_write);
    EXPECT_FALSE(project->prefabs().savePrefabStage(id()));
    EXPECT_TRUE(bar.hasExternalChange(id()));
    fs::permissions(abs(ENEMY), fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_EQ(text(ENEMY), theirs);
}
#endif

TEST_P(PrefabStageFileChanged, AutoSaveWaitsForTheAnswer) {
    project->prefabs().setPrefabAutoSave(true);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!bar.hasExternalChange(id()) && std::chrono::steady_clock::now() < until) project->prefabs().updatePrefabStages(false);
    ASSERT_TRUE(bar.hasExternalChange(id())) << "its save asks";
    for (int frame = 0; frame < 3; frame++) project->prefabs().updatePrefabStages(false);
    EXPECT_EQ(text(ENEMY), theirs);

    bar.keepMine(id());
    while (project->prefabs().hasUnsavedPrefabStage(id()) && std::chrono::steady_clock::now() < until) project->prefabs().updatePrefabStages(false);
    expectMine();
}

}  // namespace prefab_upgrade_save_test
