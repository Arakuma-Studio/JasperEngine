// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// "Retarget All" and its undo (AddFormerGuidCmd): the references of the scenes and prefabs that are loaded go back
// to the GUID and the path they had, also while that file is still missing. They used to keep the other asset, and
// the next save wrote it

#include <gtest/gtest.h>

#include "asset/FileOpsTestProject.h"

#include "Scene.h"
#include "asset/AssetRefSchema.h"
#include "command/type/AssetRefCmds.h"
#include "command/type/DeleteFileCmd.h"
#include "project/ProjectPrefabs.h"
#include "registry/EntityRegistry.h"
#include "util/AssetDatabase.h"
#include "util/Prefab.h"

#include <filesystem>
#include <map>
#include <string>

namespace UndoneRedirectTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    const std::string MASK = "assets/textures/mask.png";
    const std::string ROCK = "assets/textures/rock.png";
    const std::string GONE = "assets/textures/gone.png";
    const std::string LAMP = "prefabs/Lamp.prefab";

    // mask.png: the spot light of Closed.scene, the Lamp prefab and its instance in Main.scene, and a script's
    // Asset property. gone.png: the other light of Closed.scene, by path alone, as a file older than GUIDs
    class UndoneRedirect : public jasperengine::editor::test::FileOpsProjectTest {
    protected:
        uint32_t closed = 0;

        const char* fixture() const override { return "legacy_paths_project"; }

        void prepare() override {
            replace("Main.scene", "value: {guid: 92a36f3a96dfd54f20523c694d9a5872, path: assets/textures/rock.png}", "value: {path: " + MASK + "}");
            replace("Closed.scene", "path: textures/brick.png", "path: textures/gone.png");
            // (the instance had its light removed)
            replace("Main.scene", "prefab: {name: Lamp, path: " + LAMP + "}\n",
                    "prefab: {name: Lamp, path: " + LAMP + "}\n      light:\n        type: spot\n        spotMask: {textureType: 2D, source: path, path: textures/mask.png}\n");
        }

        void SetUp() override {
            FileOpsProjectTest::SetUp();
            ASSERT_FALSE(HasFatalFailure());
            ASSERT_NO_FATAL_FAILURE(open("Main.scene"));
            ASSERT_NO_FATAL_FAILURE(closed = open("Closed.scene"));
            ASSERT_NE(project->prefabs().loadPrefabAsset(LAMP), nullptr);
        }

        void replace(const std::string& file, const std::string& from, const std::string& to) {
            std::string document = dir.read(file);
            const size_t at = document.find(from);
            ASSERT_NE(at, std::string::npos) << file;
            document.replace(at, from.size(), to);
            dir.write(file, document);
        }

        uint32_t open(const std::string& scene) {
            std::string error;
            const uint32_t id = project->openSceneNow(abs(scene), false, UnsavedChoice::Discard, &error);
            EXPECT_NE(id, 0u) << error;
            return id;
        }
        Guid guidOf(const std::string& path) { return project->getAssetDatabase().getAssetGuid(path); }

        // the textures every loaded document names: "<document> <locator>" -> "<path> <guid>"
        std::map<std::string, std::string> references() {
            std::map<std::string, std::string> out;
            const auto collect = [&](const std::string& document, EntityRegistry& registry) {
                AssetRefSchema::forEachAssetRef(registry, [&](AssetRef& ref, const AssetRefSite& site) {
                    if (site.expected == AssetType::Texture && ref.isSet()) out[document + " " + site.locator()] = ref.path + " " + ref.guid.str();
                });
            };
            for (SceneProject* scene : project->getScenesAndPrefabStages()) {
                if (scene->scene) collect(scene->name, *scene->scene);
            }
            collect(LAMP, *project->prefabs().getPrefab(LAMP)->registry);
            return out;
        }
        static size_t naming(const std::map<std::string, std::string>& references, const std::string& text) {
            size_t count = 0;
            for (const auto& [site, reference] : references) count += reference.find(text) != std::string::npos;
            return count;
        }

        void redirect(const Guid& from) { ASSERT_TRUE(history().addCommandNoMerge(new AddFormerGuidCmd(project.get(), ROCK, from))); }
        void saveClosed() {
            std::string error;
            ASSERT_TRUE(project->saveSceneNow(closed, {}, &error)) << error;
        }
    };

}

TEST_F(UndoneRedirect, TheReferencesGoBackToTheAssetTheyHad) {
    const Guid mask = guidOf(MASK);
    const std::map<std::string, std::string> before = references();
    ASSERT_EQ(naming(before, "mask.png " + mask.str()), 4u) << ::testing::PrintToString(before);

    ASSERT_TRUE(history().addCommandNoMerge(new DeleteFileCmd(project.get(), {abs(MASK)}, project->getProjectPath())));
    EXPECT_EQ(references(), before) << "missing, and named as it was";
    ASSERT_NO_FATAL_FAILURE(redirect(mask));
    EXPECT_EQ(naming(references(), "rock.png " + mask.str()), 4u);

    ASSERT_TRUE(history().undo());
    EXPECT_EQ(references(), before) << "while the file is still missing";
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(references(), before) << "and with the file back";

    // the same once more, by Redo
    ASSERT_TRUE(history().redo());
    ASSERT_TRUE(history().redo());
    EXPECT_EQ(naming(references(), "rock.png " + mask.str()), 4u);
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(references(), before);
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(references(), before);

    ASSERT_NO_FATAL_FAILURE(saveClosed());
    EXPECT_NE(text("Closed.scene").find(mask.str()), std::string::npos);
    EXPECT_EQ(text("Closed.scene").find("rock.png"), std::string::npos);
}

// The scene was written with the redirect's path, and opens again after the undo while the file is still missing
TEST_F(UndoneRedirect, ASceneSavedMeanwhileDoesNotTakeTheOtherAsset) {
    const Guid mask = guidOf(MASK);
    ASSERT_TRUE(history().addCommandNoMerge(new DeleteFileCmd(project.get(), {abs(MASK)}, project->getProjectPath())));
    ASSERT_NO_FATAL_FAILURE(redirect(mask));
    ASSERT_NO_FATAL_FAILURE(saveClosed());
    std::string error;
    ASSERT_TRUE(project->closeSceneNow(closed, UnsavedChoice::Cancel, &error)) << error;
    ASSERT_TRUE(history().undo());
    ASSERT_NO_FATAL_FAILURE(closed = open("Closed.scene"));
    project->refreshAssetHints();
    EXPECT_EQ(naming(references(), guidOf(ROCK).str()), 0u);
    ASSERT_NO_FATAL_FAILURE(saveClosed());
    EXPECT_NE(text("Closed.scene").find(mask.str()), std::string::npos);

    ASSERT_TRUE(history().undo());
    EXPECT_EQ(naming(references(), "mask.png " + mask.str()), 4u) << ::testing::PrintToString(references());
}

// An open scene saved with the redirect has something to save again after the undo
TEST_F(UndoneRedirect, AnOpenSceneThatWasSavedIsModifiedByTheUndo) {
    const Guid mask = guidOf(MASK);
    ASSERT_TRUE(history().addCommandNoMerge(new DeleteFileCmd(project.get(), {abs(MASK)}, project->getProjectPath())));
    ASSERT_NO_FATAL_FAILURE(redirect(mask));
    ASSERT_NO_FATAL_FAILURE(saveClosed());
    ASSERT_FALSE(project->getScene(closed)->isModified);
    ASSERT_TRUE(history().undo());
    EXPECT_TRUE(project->getScene(closed)->isModified);
    ASSERT_NO_FATAL_FAILURE(saveClosed());
    EXPECT_EQ(text("Closed.scene").find("rock.png"), std::string::npos);
}

TEST_F(UndoneRedirect, AReferenceByPathAloneGoesBackToIt) {
    ASSERT_EQ(naming(references(), "textures/gone.png"), 1u);
    ASSERT_NO_FATAL_FAILURE(redirect(Guid::parse(AssetDatabase::legacyGuid(GONE))));
    EXPECT_EQ(naming(references(), "textures/gone.png"), 0u);
    ASSERT_TRUE(history().undo());
    const std::map<std::string, std::string> after = references();
    EXPECT_EQ(naming(after, "textures/gone.png"), 1u);
    EXPECT_EQ(naming(after, guidOf(ROCK).str()), 0u);
}

// "Keep" of Resolved by path: the references named this asset's path before it too, and its undo changes none
TEST_F(UndoneRedirect, TheUndoOfAKeepLeavesThePath) {
    const Guid unknown = Guid::parse("0123456789abcdef0123456789abcdef");
    AssetDatabase& database = project->getAssetDatabase();
    AssetRefSchema::forEachAssetRef(*project->getScene(closed)->scene, [&](AssetRef& ref, const AssetRefSite&) {
        if (ref.path == "textures/mask.png") ref = AssetRef("textures/rock.png", unknown);
    });
    ASSERT_NO_FATAL_FAILURE(redirect(unknown));
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(database.resolve(unknown, ROCK, AssetType::Texture, true).by, AssetDatabase::ResolvedBy::PathFallback);
    EXPECT_EQ(naming(references(), "textures/rock.png"), 1u);
}

}
