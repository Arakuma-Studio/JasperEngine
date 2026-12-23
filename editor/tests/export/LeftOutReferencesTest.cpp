// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// W-LEFT-OUT-REFERENCE: what a build ships and names a file Asset Stripping left out (docs/shipping.md),
// found in a cooked scene's strings and in the text documents, and what must not warn: the
// editor's own data, comments, prose, a file the build writes for itself.

#include <gtest/gtest.h>

#include "export/LeftOutReferences.h"

#include "TempDir.h"

#include <algorithm>
#include <string>
#include <vector>

namespace LeftOutReferencesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    class LeftOutReferencesTest : public ::testing::Test {
    protected:
        jasperengine::test::TempDir dir;       // the project
        jasperengine::test::TempDir build;     // the build's assets folder

        // a document the build ships as the project holds it
        void ship(const std::string& name, const std::string& text) {
            dir.write("assets/" + name, text);
            build.write(name, text);
        }
        LeftOutReferences references() {
            return LeftOutReferences(dir.path(), {"assets", "scripts"},
                                     {"assets/ui/icon.png", "assets/ui/big icon.png", "assets/video/intro.webm", "assets/models/hero.gltf"});
        }
        std::vector<LeftOutReference> documents() {
            LeftOutReferences found = references();
            found.addDocuments(build.path());
            return found.found();
        }
    };

}

TEST_F(LeftOutReferencesTest, ACookedScenesStringIsNamedByItsGameObjectAndField) {
    dir.write("Main.scene", "id: 1\nname: Main\nentities:\n  - type: Entity\n    entity: 1\n    name: Screen\n    components:\n      videoplayer:\n        clip: video/intro.webm\n"
                            "    children:\n      - type: Entity\n        entity: 2\n        name: Hero\n        components:\n          custom:\n            list:\n"
                            "              - {model: models/hero.gltf#Run}\n");
    LeftOutReferences found = references();
    found.addCooked({"Screen", "video/intro.webm", "Hero", "models/hero.gltf#Run", "ui/shipped.png", "https://example.com/ui/icon.png"}, "Main.scene", "Main");
    EXPECT_EQ(found.found(), (std::vector<LeftOutReference>{{"Main.scene", "Hero > custom.list[0].model", "assets/models/hero.gltf"},
                                                            {"Main.scene", "Screen > videoplayer.clip", "assets/video/intro.webm"}}));
}

// The cook drops an editor-only field, so its string is not among the cooked ones; an unsaved change is, and its file does not have it
TEST_F(LeftOutReferencesTest, OnlyWhatTheCookedSceneHoldsCounts) {
    dir.write("Main.scene", "name: Main\nentities:\n  - type: Entity\n    entity: 1\n    name: Screen\n    components:\n      videoplayer:\n        clip: video/intro.webm\n");
    LeftOutReferences dropped = references();
    dropped.addCooked({"Screen"}, "Main.scene", "Main");
    EXPECT_TRUE(dropped.found().empty());
    LeftOutReferences unsaved = references();
    unsaved.addCooked({"Screen", "ui/icon.png"}, "Main.scene", "Main");
    unsaved.addCooked({"ui/icon.png"}, "", "Untitled");
    EXPECT_EQ(unsaved.found(), (std::vector<LeftOutReference>{{"Main.scene", "", "assets/ui/icon.png"}, {"Untitled", "", "assets/ui/icon.png"}}));
}

TEST_F(LeftOutReferencesTest, ADocumentIsNamedWithThePlaceInIt) {
    ship("data/levels.json", "{\"levels\": [{\"icon\": \"ui/icon.png\"}, {\"icon\": \"ui/big icon.png\"}]}");
    ship("data/items.csv", "name,icon\nsword,ui/shipped.png\nshield,ui/icon.png\n");
    ship("ui/menu.html", "<p>\n<img srcset=\"icon.png 2x, other.png 1x\">\n");
    EXPECT_EQ(documents(), (std::vector<LeftOutReference>{{"assets/data/items.csv", "line 3", "assets/ui/icon.png"},
                                                          {"assets/data/levels.json", "levels[0].icon", "assets/ui/icon.png"},
                                                          {"assets/data/levels.json", "levels[1].icon", "assets/ui/big icon.png"},
                                                          {"assets/ui/menu.html", "line 2", "assets/ui/icon.png"}}));
}

TEST_F(LeftOutReferencesTest, WhatNoGameReadsDoesNotWarn) {
    ship("fx/hit.vfx", "{\"preview\": {\"backdrop\": \"ui/icon.png\"}, \"preview_model\": \"models/hero.gltf\"}");
    ship("ui/menu.html", "<!-- icon.png -->\n<style>/* url(icon.png) */</style>\n");
    ship("CREDITS.md", "ui/icon.png by Someone\n");
    build.write("je-assets.json", "{\"assets\": [\"ui/icon.png\"]}");
    EXPECT_TRUE(documents().empty());
}

TEST_F(LeftOutReferencesTest, TheWarningSaysWhatToDoAndALongListIsCut) {
    ship("a.json", "[\"ui/icon.png\", \"ui/icon.png\", \"video/intro.webm\", \"models/hero.gltf\"]");
    LeftOutReferences found = references();
    found.addDocuments(build.path());
    ASSERT_EQ(found.found().size(), 3u) << "one per file and document";
    const std::vector<std::string> warnings = found.warnings(2);
    ASSERT_EQ(warnings.size(), 3u);
    EXPECT_EQ(warnings[0].rfind("assets/a.json > [0] names assets/ui/icon.png, which Asset Stripping leaves out", 0), 0u) << warnings[0];
    EXPECT_NE(warnings[0].find("Always Include"), std::string::npos);
    EXPECT_EQ(warnings[2].rfind("1 more ", 0), 0u) << warnings[2];
}

}  // namespace LeftOutReferencesTest_cpp
