// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A file named in the wrong upper or lower case (docs/shipping.md, W-ASSET-NAME-SPELLING): the editor warns
// once per path when something loads one, and an export lists what its scenes, scripts and documents
// name. Both answer from the folder's listing, so these cases hold on every disk.

#include "asset/FileOpsTestProject.h"
#include "Exporter.h"
#include "export/AssetNameSpelling.h"
#include "io/Data.h"
#include "io/File.h"

#include "LogCapture.h"
#include "TempDir.h"
#include "TestSystem.h"
#include "support/ExporterTestAccess.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace AssetNameSpellingTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::LogCapture;

namespace {

    class AssetNameSpellingTest : public editor::test::FileOpsProjectTest {
    protected:
        void prepare() override {
            dir.write("assets/sprites/Hero.png", "png");
            dir.write("assets/sprites/Hero.json", "{}\n");
            dir.write("assets/video/Intro.webm", "webm");
            dir.write("assets/ui/menu.html", "<html><body><img src=\"../sprites/HERO.png\"><img src=\"../sprites/Hero.png\"></body></html>\n");
            dir.write("assets/data/levels.json", "{\"icon\": \"sprites/hero.png\", \"music\": \"sprites/none.png\", \"text\": \"hero.png\"}\n");
            dir.write("scripts/Loader.lua", "local a = Texture('sprites/hero.png')\nlocal b = Texture('Sprites/Hero.png')\nlocal c = Texture('sprites/Hero.png')\n-- 'sprites/HERO.PNG'\n");
            std::string scene = dir.read("Main Scene.scene");
            const std::string components = "    components:\n";
            const size_t at = scene.find(components);
            ASSERT_NE(at, std::string::npos);
            scene.insert(at + components.size(), "      videoplayer:\n        clip: video/intro.webm\n");
            dir.write("Main Scene.scene", scene);
            jasperengine::test::TestSystem::get().setAssetPath((dir.path() / "assets").string());
        }
        void TearDown() override {
            editor::test::FileOpsProjectTest::TearDown();
            jasperengine::test::TestSystem::get().setAssetPath("");
        }
        static size_t caseWarnings(const LogCapture& log) { return log.count(D_LOG_WARN, "wrong upper or lower case"); }
    };

}

TEST(AssetNameSpelling, TheListingTellsTheRealName) {
    jasperengine::test::TempDir dir;
    dir.write("Sprites/Hero.PNG", "png");
    NameSpellingLookup lookup(dir.path());
    EXPECT_EQ(lookup.realName("Sprites/Hero.PNG"), "") << "spelled right";
    EXPECT_EQ(lookup.realName("Sprites/hero.png"), "Sprites/Hero.PNG") << "the file";
    EXPECT_EQ(lookup.realName("sprites/Hero.PNG"), "Sprites/Hero.PNG") << "a folder";
    EXPECT_EQ(lookup.realName("Sprites/enemy.png"), "") << "no such file";
    EXPECT_EQ(lookup.realName("nowhere/hero.png"), "");
    EXPECT_EQ(lookup.realName(""), "");
}

// "canción" with one code point for the ó, as a keyboard types it, and with the letter and its accent apart,
// as files that come from a Mac may have it: macOS opens either by the other
TEST(AssetNameSpelling, AnAccentStoredInAnotherFormIsFoundAndSaid) {
    const std::string together = "sounds/canci\xC3\xB3n.ogg", apart = "sounds/cancio\xCC\x81n.ogg";
    for (const auto& [file, named] : {std::pair{apart, together}, std::pair{together, apart}}) {
        jasperengine::test::TempDir dir;
        dir.write(file, "ogg");
        NameSpellingLookup lookup(dir.path());
        EXPECT_EQ(lookup.realName(file), "");
        EXPECT_EQ(lookup.realName(named), file);
        const std::string message = assetnames::message(named, file);
        EXPECT_NE(message.find("its accented letters are stored in another form"), std::string::npos) << message;
        EXPECT_EQ(message.find("upper or lower"), std::string::npos) << message;
    }
    jasperengine::test::TempDir dir;
    dir.write(apart, "ogg");
    NameSpellingLookup lookup(dir.path());
    EXPECT_EQ(lookup.realName("Sounds/CANCI\xC3\x93N.ogg"), apart) << "and its case";
    EXPECT_EQ(lookup.realName("sounds/cancion.ogg"), "") << "without the accent it is another name";
}

// Red before: nothing was said, and the game missed the file on Android, iOS, Linux and the web
TEST_F(AssetNameSpellingTest, ALoadWarnsOncePerPathWithTheRealName) {
    const LogCapture log;
    for (int i = 0; i < 3; i++) {
        Data data;
        data.open("asset://sprites/hero.json");
        Data plain;
        plain.open("sprites/hero.json");
        File file;
        file.open("asset://sprites/hero.json");
    }
    EXPECT_EQ(caseWarnings(log), 1u) << "however often, and in every spelling of the root";
    EXPECT_EQ(log.count(D_LOG_WARN, "assets/sprites/hero.json is written with the wrong upper or lower case: the file is assets/sprites/Hero.json."), 1u);
    Data other;
    other.open("asset://Sprites/Hero.json");
    EXPECT_EQ(caseWarnings(log), 2u) << "another wrong path";
    Data right, missing;
    right.open("asset://sprites/Hero.json");
    missing.open("asset://sprites/Nobody.json");
    EXPECT_EQ(caseWarnings(log), 2u) << "spelled right, or not there";

    // the next Play looks again at what changed since, and says nothing twice
    std::filesystem::rename(abs("assets/sprites/Hero.json"), abs("assets/sprites/HERO.json"));
    assetnames::recheck();
    other.open("asset://Sprites/Hero.json");
    right.open("asset://sprites/Hero.json");
    EXPECT_EQ(caseWarnings(log), 3u) << "renamed in the meantime";
    EXPECT_EQ(log.count(D_LOG_WARN, "assets/sprites/Hero.json is written with"), 1u);

    editor::test::closeProject(*project);
    project.reset();
    Data closed;
    closed.open("asset://sprites/hErO.json");
    EXPECT_EQ(caseWarnings(log), 3u) << "no project open";
}

TEST_F(AssetNameSpellingTest, AnExportListsWhatItsContentNames) {
    const std::vector<std::pair<std::string, std::vector<std::string>>> cooked = {
        {"Scene \"Main\"", {"Hero", "video/intro.webm", "video/Intro.webm", "asset://sprites/HERO.PNG", "https://example.com/sprites/hero.png"}}};
    auto all = [](const std::string&) { return true; };
    EXPECT_EQ(assetnames::findIn(*project, cooked, all),
              (std::vector<assetnames::Named>{{"Scene \"Main\"", "assets/video/intro.webm", "assets/video/Intro.webm"},
                                              {"Scene \"Main\"", "assets/sprites/HERO.PNG", "assets/sprites/Hero.png"},
                                              {"assets/data/levels.json", "assets/sprites/hero.png", "assets/sprites/Hero.png"},
                                              {"assets/ui/menu.html", "assets/sprites/HERO.png", "assets/sprites/Hero.png"},
                                              {"scripts/Loader.lua", "assets/sprites/hero.png", "assets/sprites/Hero.png"},
                                              {"scripts/Loader.lua", "assets/Sprites/Hero.png", "assets/sprites/Hero.png"}}));
    // a file the build leaves out names nothing in it
    EXPECT_TRUE(assetnames::findIn(*project, {}, [](const std::string&) { return false; }).empty());
}

TEST_F(AssetNameSpellingTest, TheExportWarnsAndGoesOn) {
    Exporter exporter;
    std::vector<BuildWarning> warnings;
    ASSERT_TRUE(ExporterTestAccess::nameSpellingWarnings(exporter, project.get(), warnings));
    auto count = [&](const std::string& start) {
        return std::count_if(warnings.begin(), warnings.end(), [&](const BuildWarning& warning) {
            return warning.code == "W-ASSET-NAME-SPELLING" && warning.message.rfind(start, 0) == 0;
        });
    };
    EXPECT_EQ(count("Scene \"Main Scene\": assets/video/intro.webm is written with the wrong upper or lower case: the file is assets/video/Intro.webm."), 1);
    EXPECT_EQ(count("scripts/Loader.lua: assets/sprites/hero.png is written with"), 1);
    EXPECT_EQ(warnings.size(), 5u);
}

}  // namespace AssetNameSpellingTest_cpp
