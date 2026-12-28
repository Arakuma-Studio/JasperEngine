// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a build ships (docs/specs/S98-editor-tooling-gaps.md REQ-8 to REQ-12, REQ-50): the globs of
// Always Include and Exclude From Build, the string literals a Lua or C++ source holds, the closure
// Referenced Only keeps, the project.yaml keys (absent: Ship All Assets, nothing written) and the
// undo step of the window and the Project window.

#include "asset/FileOpsTestProject.h"
#include "Scene.h"
#include "component/AnimatorComponent.h"
#include "component/MeshComponent.h"
#include "component/TitleArtRendererComponent.h"
#include "component/Transform.h"
#include "component/VideoPlayerComponent.h"
#include "asset/AssetIndex.h"
#include "asset/AssetOps.h"
#include "asset/AssetRefEditor.h"
#include "asset/TextReferences.h"
#include "command/type/AssetStrippingSettingsCmd.h"
#include "cook/BuildReport.h"
#include "export/AssetStripping.h"
#include "asset/MissingAssetTracker.h"
#include "TestSystem.h"
#include "preset/DefaultPreset.h"
#include "util/Prefab.h"
#include "project/ProjectPrefabs.h"
#include "project/ProjectSettings.h"

#include <yaml-cpp/yaml.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <utility>

namespace AssetStrippingTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

TEST(AssetStripping, GlobsMatchFilesFoldersAndWildcards) {
    EXPECT_TRUE(buildglob::matches("assets/ui/logo.png", "assets/ui/logo.png"));
    EXPECT_FALSE(buildglob::matches("assets/ui/logo.png", "assets/ui/logo.png.bak"));
    // a glob without wildcards names a folder's contents too
    EXPECT_TRUE(buildglob::matches("assets/levels", "assets/levels/one/map.png"));
    EXPECT_TRUE(buildglob::matches("assets/levels/", "assets/levels/map.png"));
    EXPECT_FALSE(buildglob::matches("assets/levels", "assets/levels2/map.png"));
    // * stays in one folder, ** crosses them, ? is one character
    EXPECT_TRUE(buildglob::matches("assets/*.png", "assets/a.png"));
    EXPECT_FALSE(buildglob::matches("assets/*.png", "assets/sub/a.png"));
    EXPECT_TRUE(buildglob::matches("assets/**/*.png", "assets/a.png"));
    EXPECT_TRUE(buildglob::matches("assets/**/*.png", "assets/x/y/a.png"));
    EXPECT_TRUE(buildglob::matches("assets/dev/**", "assets/dev/a/b.ogg"));
    EXPECT_TRUE(buildglob::matches("assets/level?.json", "assets/level7.json"));
    EXPECT_FALSE(buildglob::matches("assets/level?.json", "assets/level17.json"));
    EXPECT_EQ(buildglob::forSelection("assets/levels", true), "assets/levels/**");
    EXPECT_EQ(buildglob::forSelection("assets/a.png", false), "assets/a.png");

    std::string error;
    EXPECT_TRUE(buildglob::isValid("assets/**", error));
    EXPECT_FALSE(buildglob::isValid("", error));
    EXPECT_FALSE(buildglob::isValid("/abs/path", error));
    EXPECT_FALSE(buildglob::isValid("../outside/**", error));
    EXPECT_FALSE(buildglob::isValid("assets\\a.png", error));
    EXPECT_NE(error.find("'/'"), std::string::npos) << error;
}

TEST(AssetStripping, StringLiteralsOfLuaAndCppSkipComments) {
    const std::string lua = "local t = Texture(\"ui/logo.png\") -- \"ui/commented.png\"\n"
                            "local s = 'sounds/hit.ogg'\n"
                            "--[[ 'ui/block.png' ]]\n"
                            "local l = [[data/long.json]]\n"
                            "local e = \"a\\\"b.png\"\n";
    EXPECT_EQ(TextReferences::scanStringLiterals(lua, true),
              (std::vector<std::string>{"ui/logo.png", "sounds/hit.ogg", "data/long.json", "a\\\"b.png"}));
    const std::string cpp = "// \"ui/commented.png\"\nauto t = load(\"ui/logo.png\"); /* \"x.png\" */ char c = 'q';\n";
    EXPECT_EQ(TextReferences::scanStringLiterals(cpp, false), (std::vector<std::string>{"ui/logo.png", "q"}));
}

TEST(AssetStripping, BuildGlobToggles) {
    AssetStrippingSettings settings;
    settings = withBuildGlob(settings, true, "assets/dev/**", true);
    settings = withBuildGlob(settings, true, "assets/dev/**", true);
    EXPECT_EQ(settings.exclude, std::vector<std::string>{"assets/dev/**"});
    settings = withBuildGlob(settings, false, "assets/levels/**", true);
    EXPECT_EQ(settings.alwaysInclude, std::vector<std::string>{"assets/levels/**"});
    settings = withBuildGlob(settings, true, "assets/dev/**", false);
    EXPECT_TRUE(settings.exclude.empty());
}

namespace {

    // the prefab-runtime fixture (assets dir "assets", Lua dir "scripts") with textures a scene,
    // a Lua literal, an HTML document, project.yaml or nothing names
    class AssetStrippingProjectTest : public editor::test::FileOpsProjectTest {
    protected:
        void prepare() override {
            dir.write("assets/textures/used_by_lua.png", "png");
            dir.write("assets/textures/unused.png", "png-unused");
            dir.write("assets/textures/from_html.png", "png");
            dir.write("assets/textures/icon.png", "png");
            dir.write("assets/textures/computed_1.png", "png");
            dir.write("assets/dev/debug.png", "png");
            dir.write("assets/ui/menu.html", "<html><body><img src=\"../textures/from_html.png\"></body></html>\n");
            dir.write("assets/data/levels.json", "{\"next\": \"textures/icon.png\"}\n");
            dir.write("scripts/Loader.lua", "local t = Texture('textures/used_by_lua.png')\nlocal n = 'textures/computed_' .. 1\n");
            std::string yaml = dir.read("project.yaml");
            yaml += "windowIcon: textures/icon.png\n";
            dir.write("project.yaml", yaml);
        }
        AssetStrippingPlan referencedOnly() {
            project->getAssetIndex().waitUntilReady();
            AssetStrippingSettings settings;
            settings.mode = AssetStrippingMode::ReferencedOnly;
            project->settings().setAssetStripping(settings);
            return AssetStrippingPlan::make(*project);
        }
        // points the one field of a closed file whose locator ends in `field` at another file, as Missing Assets does
        void point(const std::string& owner, const std::string& field, const std::string& target) {
            project->getAssetIndex().waitUntilReady();
            std::vector<std::string> locators;
            project->getAssetIndex().forEachEdge([&](const DepEdge& edge) {
                if (project->getAssetIndex().referrerPath(edge.referrer) == owner && edge.field.find(field) != std::string::npos) locators.push_back(edge.field);
            });
            ASSERT_EQ(locators.size(), 1u) << field;
            std::vector<AssetRefEditor::Undo> undo;
            std::vector<std::string> written;
            std::string error;
            ASSERT_TRUE(AssetRefEditor::apply(*project, {{owner, locators[0], 0}}, AssetRef(target, project->getAssetDatabase().getAssetGuid(target)), undo, written, error)) << error;
            EXPECT_EQ(written, std::vector<std::string>{owner}) << "a closed file";
        }
    };

}

namespace {

    // a default preset (a Preset Manager row in project.yaml) whose mesh names a texture no scene uses
    class AssetStrippingPresetTest : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            dir.write("assets/Presets/Cookie.preset",
                      "preset:\n  component: mesh\n  values:\n    submeshes:\n      - material:\n          baseColorTexture:\n"
                      "            textureType: 2D\n            source: path\n            path: textures/unused.png\n");
            std::string yaml = dir.read("project.yaml");
            yaml += "presetManager:\n  - component: mesh\n    preset:\n      path: assets/Presets/Cookie.preset\n";
            dir.write("project.yaml", yaml);
        }
    };

}

namespace {

    // #1003: Enemy.prefab (in the build through the scene) holds a Particle System whose inline
    // effect names its texture as main's Unity importer wrote it in a project whose assets folder
    // is "assets": project-relative, which an assets-relative field reads as assets/assets/...
    class AssetStrippingDoubledEffectTest : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            dir.write("assets/fx/textures/flame.png", "png");
            std::string prefab = dir.read("prefabs/Enemy.prefab");
            const size_t at = prefab.find("      script:\n");
            ASSERT_NE(at, std::string::npos);
            prefab.insert(at, "      particlesystem:\n        inlineEffect: \"{\\\"version\\\": 1, \\\"modules\\\": [{\\\"type\\\": "
                              "\\\"renderer\\\", \\\"texture\\\": \\\"assets/fx/textures/flame.png\\\"}]}\"\n");
            dir.write("prefabs/Enemy.prefab", prefab);
            // the game's asset folder, as the editor's Platform gives it, before the project indexes its files
            jasperengine::test::TestSystem::get().setAssetPath((dir.path() / "assets").string());
        }
        void TearDown() override {
            AssetStrippingProjectTest::TearDown();
            jasperengine::test::TestSystem::get().setAssetPath("");
        }
    };

}

// #1003: the build keeps that texture (Referenced Only ships it as assets/fx/textures/flame.png) and
// its Missing Assets check, which a failed export reports, lists nothing for it
TEST_F(AssetStrippingDoubledEffectTest, AnEffectWithTheAssetsFolderTwiceShipsItsTexture) {
    ASSERT_NE(text("prefabs/Enemy.prefab").find("assets/fx/textures/flame.png"), std::string::npos);
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    project->settings().setAssetStripping(settings);
    const AssetStrippingPlan plan = AssetStrippingPlan::make(*project);
    ASSERT_TRUE(plan.referencedOnly());
    EXPECT_EQ(plan.leftOutReason("assets/fx/textures/flame.png"), "") << "the effect's texture ships";
    EXPECT_EQ(plan.leftOutReason("assets/textures/unused.png"), "unreferenced") << "the closure ran";
    MissingAssetTracker& tracker = project->getMissingAssets();
    tracker.update(project->getAssetDatabase(), project->getAssetIndex(), true);
    for (const MissingAssetTracker::Group& group : tracker.getGroups()) {
        EXPECT_EQ(group.lastPath.find("flame.png"), std::string::npos) << "missing: " << group.lastPath;
    }
}

namespace {

    // Scripts whose List properties hold prefabs and assets, by GUID and by path alone: in a scene of the
    // build that is not open, and in a prefab
    class AssetStrippingScriptListTest : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            for (const char* name : {"skin_a", "skin_b", "enemy_skin", "none"}) dir.write(std::string("assets/skins/") + name + ".png", "png");
            const std::string skins = "              - name: skins\n                type: List\n                elementType: Asset\n                assetType: texture\n                value:\n";
            const std::string wave = "              - name: wave\n                type: List\n                elementType: Prefab\n                value:\n"
                                     "                  - {guid: d0d0d0d0d0d0d0d0d0d0d0d0d0d00009, path: prefabs/Boss.prefab}\n";
            dir.write("prefabs/Boss.prefab", "type: Prefab\nversion: 3\nguid: d0d0d0d0d0d0d0d0d0d0d0d0d0d00009\nnextEntity: 1002\nroot: 1001\nmembers:\n  - type: Entity\n"
                                             "    entity: 1001\n    name: Boss\n    components:\n      transform:\n        position: [0, 0, 0]\n");
            // (declared: opening a scene drops the values its script does not declare)
            const std::string declared = "{name = \"skins\", type = \"list\", of = \"asset\", assetType = \"texture\"},\n";
            dir.write("scripts/Level.lua", "local Level = {properties = {\n" + declared + "{name = \"wave\", type = \"list\", of = \"prefab\"},\n}}\nreturn Level\n");
            std::string enemy = dir.read("scripts/Enemy.lua");
            const std::string list = "    properties = {\n";
            const size_t entries = enemy.find(list);
            ASSERT_NE(entries, std::string::npos);
            dir.write("scripts/Enemy.lua", enemy.insert(entries + list.size(), declared));
            dir.write("Level.scene", "id: 2\nname: Level\nscene:\n  backgroundColor: [0, 0, 0, 1]\nentities:\n  - type: Entity\n    entity: 1001\n    name: Level\n    components:\n"
                                     "      transform:\n        position: [0, 0, 0]\n      script:\n        scripts:\n          - type: lua\n            path: Level.lua\n"
                                     "            className: Level\n            enabled: true\n            properties:\n" + skins +
                                     "                  - {path: assets/skins/skin_a.png}\n                  - {path: assets/skins/skin_b.png}\n" + wave);
            std::string yaml = dir.read("project.yaml");
            const std::string listed = "  - filepath: Main Scene.scene\n";
            const size_t at = yaml.find(listed);
            ASSERT_NE(at, std::string::npos);
            yaml.insert(at + listed.size(), "  - filepath: Level.scene\n");
            dir.write("project.yaml", yaml);
            std::string prefab = dir.read("prefabs/Enemy.prefab");
            const std::string properties = "            properties:\n";
            const size_t first = prefab.find(properties);
            ASSERT_NE(first, std::string::npos);
            prefab.insert(first + properties.size(), skins + "                  - {path: assets/skins/enemy_skin.png}\n");
            dir.write("prefabs/Enemy.prefab", prefab);
        }
        void expectListsShip(const AssetStrippingPlan& plan, const char* when) {
            for (const char* file : {"assets/skins/skin_a.png", "assets/skins/skin_b.png", "assets/skins/enemy_skin.png", "prefabs/Boss.prefab"})
                EXPECT_EQ(plan.leftOutReason(file), "") << file << ", " << when;
            EXPECT_EQ(plan.leftOutReason("assets/skins/none.png"), "unreferenced") << when;
        }
    };

    // a Prefab not saved since instances kept their changes in prefabOverrides and prefabLocalEntities
    class AssetStrippingOldInstanceTest : public AssetStrippingProjectTest {
    protected:
        static std::string mesh(const std::string& indent, const std::string& texture) {
            return indent + "mesh:\n" + indent + "  submeshes:\n" + indent + "    - material:\n" + indent + "        baseColorTexture:\n" +
                   indent + "          textureType: 2D\n" + indent + "          source: path\n" + indent + "          path: textures/" + texture + ".png\n";
        }
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            for (const char* name : {"override", "local"}) dir.write(std::string("assets/textures/") + name + ".png", "png");
            dir.write("prefabs/Closed.prefab", "type: Prefab\nversion: 3\nguid: d0d0d0d0d0d0d0d0d0d0d0d0d0d00010\nnextEntity: 1002\nroot: 1001\nmembers:\n  - type: Entity\n"
                                               "    entity: 1001\n    name: Closed\n    components:\n      transform:\n        position: [0, 0, 0]\n");
            // the project opens no scene with it, so its file is what the build reads
            dir.write("scripts/Spawn.lua", "local p = 'prefabs/Closed.prefab'\n");
            std::string document = dir.read("prefabs/Closed.prefab");
            const std::string components = "    components:\n";
            const size_t at = document.find(components);
            ASSERT_NE(at, std::string::npos);
            document.insert(at, "    prefabOverrides:\n      - registryEntity: 7\n        components:\n" + mesh("          ", "override") +
                                "    prefabLocalEntities:\n      - type: Entity\n        entity: 9001\n        name: Local\n        components:\n" + mesh("          ", "local"));
            dir.write("prefabs/Closed.prefab", document);
        }
    };

}

// The same project builds the same game whichever scene is open in the editor
TEST_F(AssetStrippingScriptListTest, AScriptListsFilesShipWhetherItsSceneIsOpenOrNot) {
    expectListsShip(referencedOnly(), "with the scene closed");
    project->openScene(abs("Level.scene"), false);
    SceneProject* level = project->getScene(2);
    ASSERT_NE(level, nullptr);
    ASSERT_NE(level->scene, nullptr);
    expectListsShip(referencedOnly(), "with the scene open");
}

// The scene is closed: its old path is found through the moved file's identity
TEST_F(AssetStrippingScriptListTest, ARenamedFileOfAListStillShips) {
    project->getAssetIndex().waitUntilReady();
    ASSERT_TRUE(AssetOps::move(*project, abs("assets/skins/skin_b.png"), abs("assets/skins/skin_c.png")).ok);
    const AssetStrippingPlan plan = referencedOnly();
    EXPECT_EQ(plan.leftOutReason("assets/skins/skin_a.png"), "") << "the other element";
    EXPECT_EQ(plan.leftOutReason("assets/skins/skin_c.png"), "");
}

TEST_F(AssetStrippingOldInstanceTest, ReferencedOnlyKeepsWhatTheOldBlocksName) {
    const AssetStrippingPlan plan = referencedOnly();
    ASSERT_EQ(plan.leftOutReason("prefabs/Closed.prefab"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/override.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/local.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/unused.png"), "unreferenced");
}

TEST_F(AssetStrippingOldInstanceTest, AFieldOfTheOldBlocksIsPointedAtAnotherFile) {
    point("prefabs/Closed.prefab", "prefabInstance[7]", "assets/textures/unused.png");
    point("prefabs/Closed.prefab", "entity:9001/", "assets/textures/icon.png");
    const YAML::Node member = YAML::Load(text("prefabs/Closed.prefab"))["members"][0];
    const auto texture = [](const YAML::Node& node) { return node["components"]["mesh"]["submeshes"][0]["material"]["baseColorTexture"]["path"].as<std::string>(); };
    EXPECT_EQ(texture(member["prefabOverrides"][0]), "textures/unused.png");
    EXPECT_EQ(texture(member["prefabLocalEntities"][0]), "textures/icon.png");
}

TEST_F(AssetStrippingScriptListTest, OneElementOfAListIsPointedAtAnotherFile) {
    point("Level.scene", "properties[0][1]", "assets/skins/none.png");
    const YAML::Node value = YAML::Load(text("Level.scene"))["entities"][0]["components"]["script"]["scripts"][0]["properties"][0]["value"];
    ASSERT_EQ(value.size(), 2u);
    EXPECT_EQ(value[0]["path"].as<std::string>(), "assets/skins/skin_a.png") << "the other element";
    EXPECT_EQ(value[1]["path"].as<std::string>(), "assets/skins/none.png");
}

namespace {

    // a document that names its files in the ways a src="..." does not cover, its own Lua among them
    class AssetStrippingDocumentTest : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            dir.write("assets/ui/hud.html",
                      "<html><head><style>.a { background: image-set(\"set.png\" 1x) }</style></head><body>\n"
                      "<img src=bare.png>\n<img alt=\"a > b\" src=\"after.png\">\n<img srcset=\"one.png 1x, two.png 2x\">\n"
                      "<img data-attr-src=\"on ? 'on.png' : 'gone.png'\">\n"
                      "<script type=\"text/lua\">\nlocal t = 'textures/lua_named.png'\nlocal u = 'textures/hud/' .. name .. '.png'\nlocal v = require('hud_parts')\n</script>\n</body></html>\n");
            dir.write("scripts/Hud.lua", "local d = 'ui/hud.html'\n");
            dir.write("assets/ui/unused.png", "png");
            if (imagesFirst()) writeImages();
        }
        virtual bool imagesFirst() const { return true; }
        static std::vector<std::string> images() {
            return {"assets/ui/set.png", "assets/ui/bare.png", "assets/ui/after.png", "assets/ui/one.png", "assets/ui/two.png", "assets/ui/on.png",
                    "assets/textures/lua_named.png", "assets/textures/hud/built.png"};
        }
        void writeImages() {
            for (const std::string& image : images()) dir.write(image, "png");
        }
        void expectImagesShip(const char* when) {
            const AssetStrippingPlan plan = referencedOnly();
            ASSERT_EQ(plan.leftOutReason("assets/ui/hud.html"), "") << when;
            for (const std::string& image : images()) EXPECT_EQ(plan.leftOutReason(image), "") << image << ", " << when;
            EXPECT_EQ(plan.leftOutReason("assets/ui/unused.png"), "unreferenced") << when;
        }
    };

    // the document is saved before its images exist
    class AssetStrippingLateImagesTest : public AssetStrippingDocumentTest {
    protected:
        bool imagesFirst() const override { return false; }
    };

}

TEST_F(AssetStrippingDocumentTest, ReferencedOnlyKeepsWhatADocumentNamesInAnyForm) {
    expectImagesShip("as the project opens");
    for (const std::string& image : images()) {
        fs::remove(abs(image));
        fs::remove(abs(image + ".meta"));
    }
    project->refreshAssetDatabase(true);
    writeImages();
    project->refreshAssetDatabase(true);
    expectImagesShip("deleted and put back");
}

// No change to the document says that its images came
TEST_F(AssetStrippingLateImagesTest, ImagesAddedAfterTheirDocumentShip) {
    project->getAssetIndex().waitUntilReady();
    writeImages();
    project->refreshAssetDatabase(true);
    expectImagesShip("added with the project open");
}

TEST_F(AssetStrippingLateImagesTest, ImagesAddedWhileTheProjectIsClosedShip) {
    project->getAssetIndex().waitUntilReady();
    editor::test::closeProject(*project);
    writeImages();
    project = std::make_unique<Project>();
    project->setSkipProjectLock(true);
    ASSERT_TRUE(project->loadProject(dir.path(), false));
    expectImagesShip("added with the project closed");
}

namespace {

    // Files a component names by path alone, in the scene and in the prefabs the build reaches through it: a
    // Video Player's clip in both spellings a player opens and its url, an Animator's replacement clips
    class AssetStrippingVideoTest : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            for (const char* name : {"scene", "clip", "prefixed", "url", "unused", "unsaved"}) dir.write(std::string("assets/video/") + name + ".webm", "webm");
            // (each clip with a GUID of its own, as the editor writes them)
            for (const char* name : {"1/Walk", "2/Replaced", "3/Unused"}) {
                dir.write(std::string("assets/anim/") + (name + 2) + ".anim", std::string("{\"format\": \"jasperengine.anim\", \"version\": 1, \"guid\": \"5f0a6c1e2d3b4a59876e5d4c3b2a200") + name[0] + "\", \"tracks\": []}\n");
            }
            for (const char* name : {"hero", "unused"}) dir.write(std::string("assets/models/") + name + ".gltf", "{\"asset\": {\"version\": \"2.0\"}}");
            addComponent("Main Scene.scene", "videoplayer", "        clip: video/scene.webm\n        url: https://example.com/stream.webm\n");
            addComponent("prefabs/Enemy.prefab", "videoplayer", "        clip: video/clip.webm\n");
            addComponent("prefabs/Bullet.prefab", "videoplayer", "        clip: assets/video/prefixed.webm\n");
            addComponent("prefabs/Wheel.prefab", "videoplayer", "        source: url\n        url: video/url.webm\n");
            addComponent("prefabs/Wheel.prefab", "animator",
                         "        clipOverrides:\n          - original: anim/Walk.anim\n            replacement: anim/Replaced.anim\n"
                         "          - original: anim/Run.anim\n            replacement: models/hero.gltf#Run\n");
            // in no scene, so in no build, and never loaded
            dir.write("prefabs/Spare.prefab", "type: Prefab\nversion: 12\nguid: 5f0a6c1e2d3b4a59876e5d4c3b2a1998\nnextEntity: 2\nroot: 1\nmembers:\n  - type: Entity\n    entity: 1\n"
                                              "    name: Spare\n    components:\n      transform:\n        position: [0, 0, 0]\n");
            addComponent("prefabs/Spare.prefab", "videoplayer", "        clip: video/gone.webm\n        url: https://example.com/stream.webm\n");
            addComponent("prefabs/Spare.prefab", "animator", "        clipOverrides:\n          - original: anim/Walk.anim\n            replacement: models/hero.gltf#Run\n");
        }
        // to the file's first GameObject
        void addComponent(const std::string& file, const std::string& component, const std::string& values) {
            std::string document = dir.read(file);
            const std::string components = "    components:\n";
            const size_t at = document.find(components);
            ASSERT_NE(at, std::string::npos) << file;
            document.insert(at + components.size(), "      " + component + ":\n" + values);
            dir.write(file, document);
        }
    };

}

TEST_F(AssetStrippingVideoTest, ShipAllShipsEveryVideo) {
    const AssetStrippingPlan plan = AssetStrippingPlan::make(*project);
    for (const char* file : {"assets/video/clip.webm", "assets/video/prefixed.webm", "assets/video/unused.webm"}) EXPECT_EQ(plan.leftOutReason(file), "") << file;
}

TEST_F(AssetStrippingVideoTest, ReferencedOnlyKeepsAVideoPlayersClip) {
    const AssetStrippingPlan plan = referencedOnly();
    EXPECT_EQ(plan.leftOutReason("prefabs/Enemy.prefab"), "");
    EXPECT_EQ(plan.leftOutReason("prefabs/Bullet.prefab"), "");
    EXPECT_EQ(plan.leftOutReason("assets/video/scene.webm"), "") << "a clip in the scene";
    EXPECT_EQ(plan.leftOutReason("assets/video/clip.webm"), "") << "an assets-relative clip in a prefab";
    EXPECT_EQ(plan.leftOutReason("assets/video/prefixed.webm"), "") << "a clip written with the assets folder";
    EXPECT_EQ(plan.leftOutReason("assets/video/url.webm"), "") << "a url that names a file of the project";
    EXPECT_EQ(plan.leftOutReason("assets/video/unused.webm"), "unreferenced");
}

TEST_F(AssetStrippingVideoTest, ReferencedOnlyKeepsAnAnimatorsReplacementClips) {
    const AssetStrippingPlan plan = referencedOnly();
    EXPECT_EQ(plan.leftOutReason("prefabs/Wheel.prefab"), "");
    EXPECT_EQ(plan.leftOutReason("assets/anim/Replaced.anim"), "");
    EXPECT_EQ(plan.leftOutReason("assets/models/hero.gltf"), "") << "a model's clip";
    EXPECT_EQ(plan.leftOutReason("assets/anim/Unused.anim"), "unreferenced");
    EXPECT_EQ(plan.leftOutReason("assets/models/unused.gltf"), "unreferenced");
}

TEST_F(AssetStrippingVideoTest, ReferencedOnlyKeepsTheClipOfASceneNeverSaved) {
    if (SceneProject* current = project->getSelectedScene()) current->isModified = false;
    project->createNewScene("Unsaved", SceneType::SCENE_3D);
    SceneProject* unsaved = project->getScene(project->getSelectedSceneId());
    ASSERT_NE(unsaved, nullptr);
    ASSERT_TRUE(unsaved->filepath.empty());
    const Entity entity = unsaved->scene->createUserEntity();
    unsaved->scene->addComponent<Transform>(entity, {});
    VideoPlayerComponent player;
    player.clip = "assets/video/unsaved.webm";
    unsaved->scene->addComponent<VideoPlayerComponent>(entity, player);
    unsaved->entities.push_back(entity);
    const AssetStrippingPlan plan = referencedOnly();
    EXPECT_EQ(plan.leftOutReason("assets/video/unsaved.webm"), "");
    EXPECT_EQ(plan.leftOutReason("assets/video/unused.webm"), "unreferenced");
}

// A video that is there is never listed as missing, in either spelling
TEST_F(AssetStrippingVideoTest, OnlyAFileThatIsNotThereIsMissing) {
    project->getAssetIndex().waitUntilReady();
    MissingAssetTracker& tracker = project->getMissingAssets();
    tracker.update(project->getAssetDatabase(), project->getAssetIndex(), true);
    std::vector<std::string> videos;
    for (const MissingAssetTracker::Group& group : tracker.getGroups()) {
        if (group.lastPath.find("video/") != std::string::npos || group.lastPath.find("example.com") != std::string::npos) videos.push_back(group.lastPath);
    }
    EXPECT_EQ(videos, std::vector<std::string>{"assets/video/gone.webm"});
    for (const char* file : {"assets/video/clip.webm", "assets/video/prefixed.webm"}) {
        const Guid guid = project->getAssetDatabase().getAssetGuid(file);
        EXPECT_FALSE(guid.isNull()) << file;
        EXPECT_FALSE(project->getAssetIndex().referencesTo(guid, file, false, 10).empty()) << file << ": Find References";
    }
}

// A loaded prefab follows a rename, for a clip with a GUID of its own and for a model whose GUID was made from
// its path. Its file has no GUID beside the paths yet (PathOnlyGuidsTest has those)
TEST_F(AssetStrippingVideoTest, ARenamedFileIsFollowed) {
    for (const auto& [from, to] : {std::pair("assets/anim/Replaced.anim", "assets/anim/Other.anim"), std::pair("assets/models/hero.gltf", "assets/models/villain.gltf")}) {
        project->getAssetIndex().waitUntilReady();
        ASSERT_TRUE(AssetOps::move(*project, abs(from), abs(to)).ok) << from;
    }
    EXPECT_EQ(referencedOnly().leftOutReason("assets/models/villain.gltf"), "");
    MissingAssetTracker& tracker = project->getMissingAssets();
    tracker.update(project->getAssetDatabase(), project->getAssetIndex(), true);
    std::set<std::string> missing;
    for (const MissingAssetTracker::Group& group : tracker.getGroups()) missing.insert(group.lastPath);
    EXPECT_EQ(missing.count("assets/anim/Replaced.anim"), 0u);
    EXPECT_EQ(missing.count("assets/models/hero.gltf"), 0u);
    Prefab* wheel = project->prefabs().loadPrefabAsset("prefabs/Wheel.prefab");
    ASSERT_NE(wheel, nullptr);
    const AnimatorComponent* animator = wheel->registry->findComponent<AnimatorComponent>(wheel->root);
    ASSERT_NE(animator, nullptr);
    ASSERT_EQ(animator->clipOverrides.size(), 2u);
    EXPECT_EQ(animator->clipOverrides[0].replacement, "anim/Other.anim");
    EXPECT_EQ(animator->clipOverrides[1].replacement, "models/villain.gltf#Run");
}

// Missing Assets points a field of a closed file at another file: its path, and the GUID beside it
TEST_F(AssetStrippingVideoTest, PointingAFieldAtAnotherFileWritesItsPathAndGuid) {
    project->getAssetIndex().waitUntilReady();
    auto point = [&](const std::string& field, const AssetRef& target) {
        std::string locator;
        project->getAssetIndex().forEachEdge([&](const DepEdge& edge) {
            if (project->getAssetIndex().referrerPath(edge.referrer) == "prefabs/Spare.prefab" && edge.field.ends_with(field)) locator = edge.field;
        });
        ASSERT_FALSE(locator.empty()) << field;
        std::vector<AssetRefEditor::Undo> undo;
        std::vector<std::string> written;
        std::string error;
        ASSERT_TRUE(AssetRefEditor::apply(*project, {{"prefabs/Spare.prefab", locator, 0}}, target, undo, written, error)) << error;
        EXPECT_EQ(written, std::vector<std::string>{"prefabs/Spare.prefab"}) << "a closed file";
    };
    point(".clip", AssetRef("assets/video/clip.webm"));
    point("clipOverrides[0].replacement", AssetRef("assets/models/unused.gltf", project->getAssetDatabase().getAssetGuid("assets/models/unused.gltf")));
    const YAML::Node components = YAML::Load(text("prefabs/Spare.prefab"))["members"][0]["components"];
    EXPECT_EQ(components["videoplayer"]["clip"].as<std::string>(), "video/clip.webm");
    EXPECT_EQ(components["animator"]["clipOverrides"][0]["replacement"].as<std::string>(), "models/unused.gltf#Run") << "the model's clip is kept";
    EXPECT_EQ(components["animator"]["clipOverrides"][0]["replacementGuid"].as<std::string>(""), project->getAssetDatabase().getGuid("assets/models/unused.gltf"));
}

namespace {

    // Files named inside another file the build ships: a Dialogue line's voice, and the textures of the
    // .mtl library an .obj model names
    class AssetStrippingNamedInsideTest : public AssetStrippingVideoTest {
    protected:
        void prepare() override {
            AssetStrippingVideoTest::prepare();
            for (const char* file : {"assets/voices/unused.wav", "assets/models/tex/unused.png", "assets/items/unused.png"}) dir.write(file, "unused");
            if (namedFirst()) writeNamed();
            dir.write("assets/talk/guard.dialogue",
                      "{\"formatVersion\": 1, \"kind\": \"dialogue\", \"kindVersion\": 1, \"nextId\": 5, \"nodes\": ["
                      "{\"id\": \"n1\", \"type\": \"entry\", \"params\": {\"name\": \"start\"}},"
                      "{\"id\": \"n2\", \"type\": \"line\", \"params\": {\"text\": \"Halt!\", \"voice\": {\"guid\": \"\", \"path\": \"voices/line.wav\"}}},"
                      "{\"id\": \"n3\", \"type\": \"line\", \"params\": {\"text\": \"Pass.\", \"voice\": \"voices/typed.wav\"}},"
                      "{\"id\": \"n5\", \"type\": \"line\", \"params\": {\"text\": \"Go.\", \"voice\": \"assets/voices/rooted.wav\"}},"
                      "{\"id\": \"n4\", \"type\": \"line\", \"params\": {\"text\": \"...\", \"voice\": {\"guid\": 4, \"path\": 7}}}], \"edges\": []}\n");
            dir.write("assets/models/crate.obj", "mtllib crate.mtl\no Crate\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Wood\nf 1 2 3\n");
            dir.write("assets/models/crate.mtl",
                      "newmtl Wood\nmap_Kd tex\\wood.png\nnorm C:\\art\\wood_n.png\nmap_Ke /art/wood_e.png\nmap_Ka tex/wood_o.png\n");
            dir.write("scripts/Talk.lua", "local m = 'models/crate.obj'\n");
            dir.write("assets/items/sword.dataasset", "{\"version\": 1, \"class\": \"ItemData\", \"values\": {\"icon\": {\"guid\": \"\", \"path\": \"items/sword.png\"}}}\n");
        }
        virtual bool namedFirst() const { return true; }
        static std::vector<std::string> named() {
            return {"assets/voices/line.wav", "assets/voices/typed.wav", "assets/voices/rooted.wav", "assets/items/sword.png",
                    "assets/models/tex/wood.png", "assets/models/wood_n.png", "assets/models/wood_e.png", "assets/models/tex/wood_o.png"};
        }
        void writeNamed() {
            for (const std::string& file : named()) dir.write(file, "named");
        }
    };

    // those files come after the ones that name them
    class AssetStrippingLateNamedTest : public AssetStrippingNamedInsideTest {
    protected:
        bool namedFirst() const override { return false; }
    };

}

TEST_F(AssetStrippingLateNamedTest, FilesAddedAfterWhatNamesThemShip) {
    project->getAssetIndex().waitUntilReady();
    writeNamed();
    project->refreshAssetDatabase(true);
    const AssetStrippingPlan plan = referencedOnly();
    for (const std::string& file : named()) EXPECT_EQ(plan.leftOutReason(file), "") << file;
    EXPECT_EQ(plan.leftOutReason("assets/voices/unused.wav"), "unreferenced");
}

// (nothing names the Dialogue: one ships all the same, for a script that builds its path)
TEST_F(AssetStrippingNamedInsideTest, ReferencedOnlyKeepsADialoguesVoices) {
    const AssetStrippingPlan plan = referencedOnly();
    ASSERT_EQ(plan.leftOutReason("assets/talk/guard.dialogue"), "");
    EXPECT_EQ(plan.leftOutReason("assets/voices/line.wav"), "");
    EXPECT_EQ(plan.leftOutReason("assets/voices/typed.wav"), "") << "a voice written as a path alone";
    EXPECT_EQ(plan.leftOutReason("assets/voices/rooted.wav"), "") << "a voice written from the project's root";
    EXPECT_EQ(plan.leftOutReason("assets/voices/unused.wav"), "unreferenced");
}

TEST_F(AssetStrippingNamedInsideTest, ReferencedOnlyKeepsWhatADataAssetNoTextNamesHolds) {
    const AssetStrippingPlan plan = referencedOnly();
    ASSERT_EQ(plan.leftOutReason("assets/items/sword.dataasset"), "");
    EXPECT_EQ(plan.leftOutReason("assets/items/sword.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/items/unused.png"), "unreferenced");
}

TEST_F(AssetStrippingNamedInsideTest, ReferencedOnlyKeepsTheTexturesOfAnObjsMaterials) {
    const AssetStrippingPlan plan = referencedOnly();
    ASSERT_EQ(plan.leftOutReason("assets/models/crate.obj"), "");
    EXPECT_EQ(plan.leftOutReason("assets/models/tex/wood.png"), "") << "a path with backslashes";
    EXPECT_EQ(plan.leftOutReason("assets/models/wood_n.png"), "") << "a path of the author's disk, read beside the model";
    EXPECT_EQ(plan.leftOutReason("assets/models/wood_e.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/models/tex/wood_o.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/models/tex/unused.png"), "unreferenced");
}

namespace {

    // A Title Art Renderer whose overrides name an image and a font, and a text that reads like a path
    class AssetStrippingTitleTest : public AssetStrippingVideoTest {
    protected:
        void prepare() override {
            AssetStrippingVideoTest::prepare();
            for (const char* file : {"textures/icon_event.png", "textures/plain_text.png", "fonts/event.ttf", "fonts/unused.ttf"}) dir.write(std::string("assets/") + file, "data");
            dir.write("assets/titles/logo.titleart", "{}");
            addComponent("prefabs/Enemy.prefab", "titleart",
                         "        title: assets/titles/logo.titleart\n        overrides:\n          - {name: Icon, type: image, text: textures/icon_event.png}\n"
                         "          - {name: Face, type: font, text: assets/fonts/event.ttf}\n          - {name: Line, type: text, text: textures/plain_text.png}\n");
        }
    };

}

TEST_F(AssetStrippingTitleTest, ReferencedOnlyKeepsWhatATitlesOverridesName) {
    const AssetStrippingPlan plan = referencedOnly();
    EXPECT_EQ(plan.leftOutReason("assets/titles/logo.titleart"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/icon_event.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/fonts/event.ttf"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/plain_text.png"), "unreferenced") << "a text override is text, whatever it reads like";
    EXPECT_EQ(plan.leftOutReason("assets/fonts/unused.ttf"), "unreferenced");
}

// The old path finds a file whose GUID was made from it (one added with none), by the build and by the next load
TEST_F(AssetStrippingTitleTest, ARenamedFileIsFollowedByTheOverridesThatNameItsOldPath) {
    for (const auto& [from, to] : {std::pair("assets/textures/icon_event.png", "assets/textures/icon_summer.png"), std::pair("assets/fonts/event.ttf", "assets/fonts/summer.ttf"),
                                   std::pair("assets/textures/plain_text.png", "assets/textures/other.png")}) {
        project->getAssetIndex().waitUntilReady();
        ASSERT_TRUE(AssetOps::move(*project, abs(from), abs(to)).ok) << from;
    }
    const AssetStrippingPlan plan = referencedOnly();
    EXPECT_EQ(plan.leftOutReason("assets/textures/icon_summer.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/fonts/summer.ttf"), "");
    Prefab* enemy = project->prefabs().loadPrefabAsset("prefabs/Enemy.prefab");
    ASSERT_NE(enemy, nullptr);
    const TitleArtRendererComponent* title = enemy->registry->findComponent<TitleArtRendererComponent>(enemy->root);
    ASSERT_NE(title, nullptr);
    ASSERT_EQ(title->overrides.size(), 3u);
    EXPECT_EQ(title->overrides[0].text, "textures/icon_summer.png");
    EXPECT_EQ(title->overrides[1].text, "fonts/summer.ttf");
    EXPECT_EQ(title->overrides[2].text, "textures/plain_text.png") << "the author's text";
}

// scene-check-presets-build-content R33: a preset is editor-only, so what it references is no root
// of Referenced Only, even when project.yaml names it as a default preset
TEST_F(AssetStrippingPresetTest, PresetReferencesAreNoRoots) {
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    project->settings().setAssetStripping(settings);
    ASSERT_EQ(project->settings().getPresetManager().size(), 1u) << "the row reads";
    const AssetStrippingPlan plan = AssetStrippingPlan::make(*project);
    EXPECT_EQ(plan.leftOutReason("assets/textures/unused.png"), "unreferenced");
}

TEST_F(AssetStrippingProjectTest, ShipAllLeavesOutOnlyExclusions) {
    AssetStrippingSettings settings;
    settings.exclude = {"assets/dev/**"};
    project->settings().setAssetStripping(settings);
    const AssetStrippingPlan plan = AssetStrippingPlan::make(*project);
    EXPECT_FALSE(plan.referencedOnly());
    EXPECT_TRUE(plan.referenced().empty()) << "Ship All Assets runs no closure (REQ-43)";
    EXPECT_EQ(plan.leftOutReason("assets/textures/unused.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/dev/debug.png"), "excluded: assets/dev/**");
}

TEST_F(AssetStrippingProjectTest, ReferencedOnlyKeepsWhatTheBuildNames) {
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    settings.alwaysInclude = {"assets/ui/**", "assets/dev/**"};
    settings.exclude = {"assets/dev/**"};
    project->settings().setAssetStripping(settings);
    const AssetStrippingPlan plan = AssetStrippingPlan::make(*project);
    ASSERT_TRUE(plan.referencedOnly());
    // a Lua literal, an Always Include document's image, project.yaml's icon, a data file's literal
    EXPECT_EQ(plan.leftOutReason("assets/textures/used_by_lua.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/ui/menu.html"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/from_html.png"), "");
    EXPECT_EQ(plan.leftOutReason("assets/textures/icon.png"), "");
    // the scene's prefabs
    EXPECT_EQ(plan.leftOutReason("prefabs/Enemy.prefab"), "");
    EXPECT_EQ(plan.leftOutReason("prefabs/Bullet.prefab"), "");
    // nothing names these: a computed path needs Always Include
    EXPECT_EQ(plan.leftOutReason("assets/textures/unused.png"), "unreferenced");
    EXPECT_EQ(plan.leftOutReason("assets/textures/computed_1.png"), "unreferenced");
    // Exclude wins over Always Include
    EXPECT_EQ(plan.leftOutReason("assets/dev/debug.png"), "excluded: assets/dev/**");
    // Lua sources and data files always ship
    EXPECT_EQ(plan.leftOutReason("scripts/Loader.lua"), "");
    EXPECT_EQ(plan.leftOutReason("assets/data/levels.json"), "");
}

TEST_F(AssetStrippingProjectTest, ReadsLoadedDocumentsOncePerPlan) {
    AssetIndex& index = project->getAssetIndex();
    index.waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    settings.alwaysInclude = {"assets/ui/**"};
    project->settings().setAssetStripping(settings);

    const Guid menu = project->getAssetDatabase().getAssetGuid("assets/ui/menu.html");
    ASSERT_FALSE(menu.isNull());
    int reads = 0;
    bool removed = true;
    index.setOverlayProvider([&](auto& memory) {
        reads++;
        if (removed) memory[menu] = {};  // the last image was removed without saving
    });
    AssetStrippingPlan::Builder builder(*project);
    removed = false;  // the next plan will see the file again
    while (!builder.step(0.0)) {}
    const AssetStrippingPlan edited = builder.take();
    EXPECT_EQ(reads, 1);
    EXPECT_EQ(edited.leftOutReason("assets/textures/from_html.png"), "unreferenced");

    const AssetStrippingPlan reverted = AssetStrippingPlan::make(*project);
    index.setOverlayProvider({});
    EXPECT_EQ(reads, 2);
    EXPECT_EQ(reverted.leftOutReason("assets/textures/from_html.png"), "");
}

// A scene never saved ships as the editor holds it (S98 REQ-4) and has no file the index read:
// what it names ships
TEST_F(AssetStrippingProjectTest, ReferencedOnlyKeepsWhatANeverSavedSceneNames) {
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    project->settings().setAssetStripping(settings);
    if (SceneProject* current = project->getSelectedScene()) current->isModified = false;
    project->createNewScene("Unsaved", SceneType::SCENE_3D);
    SceneProject* unsaved = project->getScene(project->getSelectedSceneId());
    ASSERT_NE(unsaved, nullptr);
    ASSERT_TRUE(unsaved->filepath.empty());
    Scene* scene = unsaved->scene;
    const Entity entity = scene->createUserEntity();
    scene->addComponent<Transform>(entity, {});
    MeshComponent mesh;
    mesh.numSubmeshes = 1;
    mesh.submeshes[0].material.baseColorTexture.setPath("textures/unused.png");
    scene->addComponent<MeshComponent>(entity, mesh);
    unsaved->entities.push_back(entity);
    EXPECT_EQ(AssetStrippingPlan::make(*project).leftOutReason("assets/textures/unused.png"), "");
    EXPECT_EQ(AssetStrippingPlan::make(*project).leftOutReason("assets/textures/computed_1.png"), "unreferenced");
}

namespace {

    // scripts that build asset paths at runtime: from the assets root, assets-relative into a
    // loader or with an asset's extension, a broad one, and strings that are no paths
    class AssetStrippingRuntimePathTest : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            dir.write("assets/ui/icons/coin.png", "png-coin");
            dir.write("assets/ui/icons/heart.png", "png-heart");
            dir.write("assets/ui/icons/notes.txt", "not an icon");
            dir.write("assets/sfx/hits/hit_1.ogg", "ogg");
            dir.write("assets/levels/level_1.png", "png");
            dir.write("assets/bg/sky.png", "png-sky");
            dir.write("assets/bg/sea.png", "png-sea");
            dir.write("assets/textures/score_1.png", "png");
            dir.write("scripts/Hud.lua",
                      "local Hud = {}\n"
                      "function Hud.icon(name) return Texture(\"/ui/icons/\" .. name .. \".png\") end\n"   // 2: from the root
                      "function Hud.hit(n) audio:loadSound(\"sfx/hits/hit_\" .. n) end\n"                   // 3: into a loader
                      "function Hud.level(n) local file = \"levels/level_\" .. n .. \".png\" return file end\n"  // 4: an asset's extension
                      "function Hud.bg(name) return Texture(\"/bg/\" .. name) end\n"                        // 5: broad
                      "function Hud.score(n) label.text = \"textures/score_\" .. n end\n"                    // 6: no path
                      "function Hud.say(n) print(\"score: \" .. n) end\n"                                    // 7: no path
                      "return Hud\n");
        }

        AssetStrippingPlan plan() {
            project->getAssetIndex().waitUntilReady();
            AssetStrippingSettings settings;
            settings.mode = AssetStrippingMode::ReferencedOnly;
            project->settings().setAssetStripping(settings);
            return AssetStrippingPlan::make(*project);
        }
    };

}

// follow-up of #261: what a path a shipped script builds at runtime may name ships under Referenced
// Only (it was left out as unreferenced), and the plan says which pattern kept what
TEST_F(AssetStrippingRuntimePathTest, ReferencedOnlyKeepsWhatARuntimeBuiltPathMayName) {
    const AssetStrippingPlan built = plan();
    EXPECT_EQ(built.leftOutReason("assets/ui/icons/coin.png"), "");
    EXPECT_EQ(built.leftOutReason("assets/ui/icons/heart.png"), "");
    EXPECT_EQ(built.leftOutReason("assets/sfx/hits/hit_1.ogg"), "");
    EXPECT_EQ(built.leftOutReason("assets/levels/level_1.png"), "");
    // a string that reaches no loader and ends in no asset's extension is no path
    EXPECT_EQ(built.leftOutReason("assets/textures/score_1.png"), "unreferenced");
    EXPECT_EQ(built.leftOutReason("assets/textures/computed_1.png"), "unreferenced");
    EXPECT_EQ(built.leftOutReason("assets/textures/unused.png"), "unreferenced");
}

// the plan says which pattern kept what, and its cost
TEST_F(AssetStrippingRuntimePathTest, ThePlanListsEachRuntimePathWithWhatItKept) {
    const AssetStrippingPlan built = plan();
    std::vector<std::string> kept;
    for (const RuntimePathKept& entry : built.runtimePathsKept())
        kept.push_back(entry.script + ":" + std::to_string(entry.line) + " " + entry.pattern + (entry.broad ? " broad " : " ") +
                       std::to_string(entry.count) + " " + std::to_string(entry.bytes));
    EXPECT_EQ(kept, (std::vector<std::string>{
        "scripts/Hud.lua:2 assets/ui/icons/*.png 2 17",
        "scripts/Hud.lua:3 assets/sfx/hits/hit_* 1 3",
        "scripts/Hud.lua:4 assets/levels/level_*.png 1 3",
        "scripts/Hud.lua:5 assets/bg/* broad 2 14"}));
}

// a broad pattern keeps everything it may name (the build warns with its cost); Exclude From
// Build still wins
TEST_F(AssetStrippingRuntimePathTest, ABroadRuntimePathKeepsAllUnderItAndExcludeWins) {
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    settings.exclude = {"assets/bg/sea.png"};
    project->settings().setAssetStripping(settings);
    const AssetStrippingPlan built = AssetStrippingPlan::make(*project);
    EXPECT_EQ(built.leftOutReason("assets/bg/sky.png"), "");
    EXPECT_EQ(built.leftOutReason("assets/bg/sea.png"), "excluded: assets/bg/sea.png");
}

// the build's W-RUNTIME-PATH-BROAD: the one broad pattern, what ships through it (not what Exclude
// From Build leaves out), and what the user can do
TEST_F(AssetStrippingRuntimePathTest, ABroadRuntimePathWarnsWithWhatItKeeps) {
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    settings.exclude = {"assets/bg/sea.png"};
    project->settings().setAssetStripping(settings);
    const std::vector<std::string> warnings = AssetStrippingPlan::make(*project).broadRuntimePathWarnings();
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_EQ(warnings[0].rfind("scripts/Hud.lua:5 builds a path at runtime (assets/bg/*) too broad to tell what it loads: Referenced Only keeps the 1 asset(s) it may name, " +
                                    BuildReport::formatBytes(7) + ".", 0), 0u) << warnings[0];
    EXPECT_NE(warnings[0].find("Name the folder in the script"), std::string::npos) << warnings[0];
    EXPECT_NE(warnings[0].find("Exclude From Build"), std::string::npos) << warnings[0];
}

// "score: " .. n, a label's text, never becomes a pattern; a local assigned once carries its
// literal into the path, and the call it is handed to
TEST(AssetStripping, RuntimePathsAreOnlyPaths) {
    const std::vector<LuaConcatenation> chains = TextReferences::scanLuaConcatenations(
        "print(\"score: \" .. n)\n"
        "local file = \"sfx/\" .. id\n"
        "audio:loadSound(file)\n"
        "img:setTexture(\"ui/\" .. a, 1)\n");
    ASSERT_EQ(chains.size(), 3u);
    EXPECT_EQ(chains[0].callees, std::vector<std::string>{"print"});
    EXPECT_EQ(chains[1].callees, std::vector<std::string>{"loadSound"});
    EXPECT_EQ(chains[2].callees, std::vector<std::string>{"setTexture"});
}

namespace {

    // a project of a few thousand strippable assets and a script of 20 runtime-built paths: what
    // the patterns cost a Referenced Only plan (one pass over the assets, each against every pattern)
    class AssetStrippingRuntimePathCost : public AssetStrippingProjectTest {
    protected:
        void prepare() override {
            AssetStrippingProjectTest::prepare();
            std::string lua = "local M = {}\n";
            for (int folder = 0; folder < 20; folder++) {
                for (int file = 0; file < 150; file++)
                    dir.write("assets/gen/f" + std::to_string(folder) + "/item_" + std::to_string(file) + ".png", "png");
                lua += "function M.f" + std::to_string(folder) + "(n) return Texture(\"/gen/f" + std::to_string(folder) + "/item_\" .. n .. \".png\") end\n";
            }
            dir.write("scripts/Gen.lua", lua + "return M\n");
        }
    };

}

// Opt-in measurement (--gtest_also_run_disabled_tests): prints the plan's time with the 20 patterns
// and with the script's paths written out as literals
TEST_F(AssetStrippingRuntimePathCost, DISABLED_PlanTimeWithRuntimePaths) {
    project->getAssetIndex().waitUntilReady();
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    project->settings().setAssetStripping(settings);
    auto timed = [&](const char* what) {
        const auto start = std::chrono::steady_clock::now();
        const AssetStrippingPlan built = AssetStrippingPlan::make(*project);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::printf("[bench] AssetStrippingPlan::make %s: %.1f ms, %zu kept, %zu runtime pattern(s)\n", what, ms, built.referenced().size(),
                    built.runtimePathsKept().size());
        return built;
    };
    const AssetStrippingPlan withPatterns = timed("3000 assets, 20 runtime patterns");
    EXPECT_EQ(withPatterns.leftOutReason("assets/gen/f7/item_99.png"), "");
    dir.write("scripts/Gen.lua", "return {}\n");
    project->getAssetIndex().updateReferrer("scripts/Gen.lua");
    const AssetStrippingPlan without = timed("3000 assets, no runtime pattern");
    EXPECT_EQ(without.leftOutReason("assets/gen/f7/item_99.png"), "unreferenced");
}

TEST_F(AssetStrippingProjectTest, SettingsAreOneUndoStep) {
    AssetStrippingSettings settings;
    settings.mode = AssetStrippingMode::ReferencedOnly;
    settings.alwaysInclude = {"assets/levels/**"};
    ASSERT_TRUE(history().addCommand(new AssetStrippingSettingsCmd(project.get(), settings)));
    EXPECT_EQ(project->settings().getAssetStripping(), settings);
    EXPECT_NE(text("project.yaml").find("assetStripping: referencedOnly"), std::string::npos) << text("project.yaml");
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(project->settings().getAssetStripping(), AssetStrippingSettings());
    EXPECT_EQ(text("project.yaml").find("assetStripping"), std::string::npos) << text("project.yaml");
}

namespace {

    class StreamProjectSettingsTest : public editor::test::FileOpsProjectTest {
    protected:
        bool withKeys = false;
        void prepare() override {
            if (!withKeys) return;
            std::string yaml = dir.read("project.yaml");
            yaml += "export:\n  assetStripping: referencedOnly\n  alwaysInclude:\n    - assets/levels/**\n  exclude:\n    - assets/dev/**\n";
            dir.write("project.yaml", yaml);
        }
    };

    class StreamProjectSettingsWithKeysTest : public StreamProjectSettingsTest {
    protected:
        void SetUp() override {
            withKeys = true;
            StreamProjectSettingsTest::SetUp();
        }
    };

}

// REQ-50, AC35: an old project.yaml means Ship All Assets with empty lists, and saving it writes none of the keys
TEST_F(StreamProjectSettingsTest, NewBuildKeysDefault) {
    EXPECT_EQ(project->settings().getAssetStripping(), AssetStrippingSettings());
    EXPECT_EQ(project->settings().getAssetStripping().mode, AssetStrippingMode::ShipAll);
    ASSERT_TRUE(project->saveProjectFile());
    const std::string yaml = text("project.yaml");
    EXPECT_EQ(yaml.find("assetStripping"), std::string::npos) << yaml;
    EXPECT_EQ(yaml.find("alwaysInclude"), std::string::npos) << yaml;
    EXPECT_EQ(yaml.find("exclude:"), std::string::npos) << yaml;
}

TEST_F(StreamProjectSettingsWithKeysTest, BuildKeysRoundTrip) {
    const AssetStrippingSettings& settings = project->settings().getAssetStripping();
    EXPECT_EQ(settings.mode, AssetStrippingMode::ReferencedOnly);
    EXPECT_EQ(settings.alwaysInclude, std::vector<std::string>{"assets/levels/**"});
    EXPECT_EQ(settings.exclude, std::vector<std::string>{"assets/dev/**"});
    ASSERT_TRUE(project->saveProjectFile());
    const std::string yaml = text("project.yaml");
    EXPECT_NE(yaml.find("assetStripping: referencedOnly"), std::string::npos) << yaml;
    EXPECT_NE(yaml.find("assets/levels/**"), std::string::npos) << yaml;
    EXPECT_NE(yaml.find("assets/dev/**"), std::string::npos) << yaml;
}

}  // namespace AssetStrippingTest_cpp
