// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The fonts an export ships for its Realtime titles (docs/specs/S81-title-art-runtime.md R54, R56,
// AC15 export part): the font a runtime document reads ships as a subset of the characters the
// document, its instances' Additional Characters and their text overrides need; the build's copy
// of the document names the subset; the credits list it. Baked-only titles ship no font. A font an
// instance's override names ships whole too: the game loads it by that path.

#include <gtest/gtest.h>

#include "AppSettings.h"
#include "Project.h"
#include "Scene.h"
#include "component/ImageComponent.h"
#include "component/TitleArtRendererComponent.h"
#include "component/UIComponent.h"
#include "support/EditorTestSupport.h"
#include "titleart/TitleArtIO.h"
#include "titleart/runtime/TitleArtRuntimeFonts.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include "support/PosixCompat.h"
#include "asset/AssetIndex.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectSettings.h"

namespace TitleArtRuntimeFontsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    constexpr const char* FONT = "assets/fonts/SourceSans3-Regular.otf";
    constexpr const char* DOC = "assets/titles/score.titleart";
    constexpr const char* OVERRIDE_FONT = "assets/fonts/Event.otf";   // named by the document and by a prefab's override
    constexpr const char* OVERRIDE_DOC = "assets/titles/event.titleart";
    constexpr const char* SCRIPT_DOC = "assets/titles/script.titleart";   // reads FONT, in no scene
    // each named by its document and by a path Menu.lua builds, the first too broad to tell a folder by
    struct BuiltPathFont { const char* font; const char* document; };
    constexpr BuiltPathFont BUILT_PATH_FONTS[] = {{"menus/Broad.otf", "assets/titles/broad.titleart"},
                                                  {"assets/menu/Narrow.otf", "assets/titles/narrow.titleart"}};

    struct TitleArtRuntimeFontsHeadless {
        bool ready = false;
        std::unique_ptr<Project> project;
        fs::path dir;
    };

    std::string titleArtRuntimeFontsReadAll(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    TitleArtRuntimeFontsHeadless& titleArtRuntimeFontsHeadless() {
        static TitleArtRuntimeFontsHeadless h = []() {
            TitleArtRuntimeFontsHeadless out;
            jasperengine::editor::test::ensureEngine();
            const fs::path root = fs::temp_directory_path() / ("jasper-titleart-fonts-test-" + std::to_string(::getpid()));
            fs::remove_all(root);
            fs::create_directories(root / "config");
            setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
            out.dir = root / "project";
            fs::create_directories(out.dir / ".jasperengine");
            fs::create_directories(out.dir / "assets" / "titles");
            fs::create_directories(out.dir / "assets" / "fonts");
            std::ofstream(out.dir / "project.yaml") << "name: titleartfonts\n";
            fs::copy_file(fs::path(JASPER_TEST_REPO_DIR) / "engine" / "tests" / "core" / "titleart" / "fonts" / "SourceSans3-Regular.otf",
                          out.dir / FONT);
            fs::copy_file(out.dir / FONT, out.dir / OVERRIDE_FONT);
            // a text layer in the font, its Characters only the document's own text
            titleart::TitleArtDoc doc = titleart::makeNewTitleArt({800, 400, "WIN", ""});
            doc.layers()[0]["font"] = titleart::Json{{"path", FONT}, {"guid", ""}};
            doc.root["runtime"] = titleart::Json{{"characters", {{"presets", titleart::Json::array()}, {"document_text", true}}}};
            titleart::normalizeTitleArt(doc);
            for (const char* file : {DOC, SCRIPT_DOC}) std::ofstream(out.dir / file) << titleart::writeTitleArt(doc);
            doc.layers()[0]["font"]["path"] = OVERRIDE_FONT;
            std::ofstream(out.dir / OVERRIDE_DOC) << titleart::writeTitleArt(doc);
            for (const BuiltPathFont& built : BUILT_PATH_FONTS) {
                fs::create_directories((out.dir / built.font).parent_path());
                fs::copy_file(out.dir / FONT, out.dir / built.font);
                doc.layers()[0]["font"]["path"] = built.font;
                std::ofstream(out.dir / built.document) << titleart::writeTitleArt(doc);
            }
            std::ofstream(out.dir / "Menu.lua") << "function setFace(title, name)\n    title.font = \"menus/\" .. name .. \".otf\"\n"
                                                   "    title.font = \"assets/menu/\" .. name .. \".otf\"\nend\n";
            fs::create_directories(out.dir / "prefabs");
            std::ofstream(out.dir / "prefabs" / "Event.prefab")
                << "type: Prefab\nversion: 12\nguid: 5f0a6c1e2d3b4a59876e5d4c3b2a1920\nnextEntity: 2\nroot: 1\nmembers:\n  - type: Entity\n    entity: 1\n    name: Event\n"
                   "    components:\n      transform:\n        position: [0, 0, 0]\n"
                   "      titleart:\n        title: " << OVERRIDE_DOC << "\n        renderMode: realtime\n"
                   "        overrides:\n          - {name: Face, type: font, text: " << OVERRIDE_FONT << "}\n";
            AppSettings::initialize();
            out.project.reset(new Project());
            jasperengine::editor::test::useProjectPaths(out.project.get());
            out.ready = out.project->loadProject(out.dir, false);
            jasperengine::editor::test::releaseAtExit(out.project.get());
            return out;
        }();
        // the test System drops the project's paths at the end of every test
        if (h.project) jasperengine::editor::test::useProjectPaths(h.project.get());
        return h;
    }

    // the build's assets: the export copies every asset before the Title Art step
    fs::path buildAssets() {
        const fs::path build = titleArtRuntimeFontsHeadless().dir.parent_path() / "build-assets";
        fs::remove_all(build);
        fs::create_directories(build / "assets" / "titles");
        fs::create_directories(build / "assets" / "fonts");
        fs::copy_file(titleArtRuntimeFontsHeadless().dir / DOC, build / DOC);
        fs::copy_file(titleArtRuntimeFontsHeadless().dir / FONT, build / FONT);
        fs::copy_file(titleArtRuntimeFontsHeadless().dir / OVERRIDE_DOC, build / OVERRIDE_DOC);
        fs::copy_file(titleArtRuntimeFontsHeadless().dir / OVERRIDE_FONT, build / OVERRIDE_FONT);
        return build;
    }

    TitleArtExportPlan realtimePlan() {
        TitleArtExportPlan plan;
        plan.runtimeTitles.insert(DOC);
        TitleArtShippedInstance instance;
        instance.where = "scene Main";
        instance.object = "Score";
        instance.title = DOC;
        instance.mode = TitleArtRenderMode::REALTIME;
        instance.additionalCharacters = "0123456789";
        TitleArtOverride text;
        text.name = "text";
        text.type = "text";
        text.text = "JACKPOT";
        instance.overrides.push_back(text);
        plan.instances.push_back(instance);
        return plan;
    }

}

TEST(TitleArtRuntimeFonts, ARealtimeTitlesFontShipsAsTheSubsetItsDocumentNames) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    const fs::path build = buildAssets();
    const TitleArtFontShipResult result = shipTitleArtFonts(titleArtRuntimeFontsHeadless().project.get(), realtimePlan(), build);
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(result.shipped.size(), 1u);
    ASSERT_EQ(result.credits.size(), 1u);
    EXPECT_TRUE(result.credits[0].subset);
    EXPECT_TRUE(result.credits[0].ofl) << "SourceSans3 is OFL";
    EXPECT_LT(result.bytesAfter * 4, result.bytesBefore) << "a few characters of a full Latin font: " << result.shipped[0];

    // the build's document names the subset, which is there and keeps the characters asked for
    const titleart::TitleArtParseResult shipped = titleart::parseTitleArt(titleArtRuntimeFontsReadAll(build / DOC));
    ASSERT_TRUE(shipped.ok);
    const std::string fontPath = shipped.doc.layers()[0]["font"]["path"].get<std::string>();
    EXPECT_NE(fontPath, FONT);
    EXPECT_EQ(fontPath.rfind("assets/fonts/SourceSans3-Regular.subset-", 0), 0u) << fontPath;
    EXPECT_EQ(fs::path(fontPath).extension(), ".otf");
    ASSERT_TRUE(fs::is_regular_file(build / fontPath)) << fontPath;
    EXPECT_EQ(result.credits[0].file, fontPath);
    EXPECT_NE(result.shipped[0].find("(20 characters"), std::string::npos)
        << "W, I, N (the document), J, A, C, K, P, O, T (the override), 0-9 (Additional Characters): " << result.shipped[0];
    // the project's own document is not touched
    EXPECT_NE(titleArtRuntimeFontsReadAll(titleArtRuntimeFontsHeadless().dir / DOC).find(FONT), std::string::npos);
}

// The build drops a full font only Title Art documents read; an override's font is read by its path
TEST(TitleArtRuntimeFonts, AFontAnOverrideNamesShipsWholeBesideTheSubset) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    titleArtRuntimeFontsHeadless().project->getAssetIndex().waitUntilReady();
    const fs::path build = buildAssets();
    TitleArtExportPlan plan = realtimePlan();
    plan.runtimeTitles.insert(OVERRIDE_DOC);
    const TitleArtFontShipResult result = shipTitleArtFonts(titleArtRuntimeFontsHeadless().project.get(), plan, build);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.shipped.size(), 2u);
    EXPECT_FALSE(fs::exists(build / FONT)) << "only documents name it: the shipped one names its subset now, the other is not in the build";
    for (const std::string& line : result.shipped)
        EXPECT_EQ(line.find("the whole font is left out") != std::string::npos, line.rfind(FONT, 0) == 0) << line;
    EXPECT_TRUE(fs::exists(build / OVERRIDE_FONT));
}

// A document no scene places (a script or a Visual Effect loads it) ships as it is, naming the whole font
TEST(TitleArtRuntimeFonts, AFontADocumentNotRelinkedReadsShipsWholeBesideTheSubset) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    titleArtRuntimeFontsHeadless().project->getAssetIndex().waitUntilReady();
    const fs::path build = buildAssets();
    fs::copy_file(titleArtRuntimeFontsHeadless().dir / SCRIPT_DOC, build / SCRIPT_DOC);
    const TitleArtFontShipResult result = shipTitleArtFonts(titleArtRuntimeFontsHeadless().project.get(), realtimePlan(), build);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.shipped.size(), 1u);
    EXPECT_TRUE(fs::exists(build / FONT));
}

// Always Include keeps the whole font too: a script may load it by a path no file holds
TEST(TitleArtRuntimeFonts, AFontInAlwaysIncludeShipsWholeBesideTheSubset) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    Project& project = *titleArtRuntimeFontsHeadless().project;
    project.getAssetIndex().waitUntilReady();
    const AssetStrippingSettings before = project.settings().getAssetStripping();
    AssetStrippingSettings settings = before;
    settings.alwaysInclude.push_back(FONT);
    project.settings().setAssetStripping(settings);
    const fs::path build = buildAssets();
    const TitleArtFontShipResult result = shipTitleArtFonts(&project, realtimePlan(), build);
    project.settings().setAssetStripping(before);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.shipped.size(), 1u) << "the document still names its subset";
    EXPECT_TRUE(fs::exists(build / FONT));

    // a Build Profile's list, not the project's (red before: the project's alone was asked)
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(project);
    for (const bool listed : {false, true}) {
        profile->settings().setAssetStripping(listed ? settings : before);
        const fs::path profiled = buildAssets();
        ASSERT_TRUE(shipTitleArtFonts(&project, realtimePlan(), profiled, profile.get()).ok);
        EXPECT_EQ(fs::exists(profiled / FONT), listed);
    }
}

// A path a script builds is no reference the index can follow, but Referenced Only keeps what it may name: so does this
TEST(TitleArtRuntimeFonts, AFontAPathBuiltAtRuntimeMayNameShipsWholeBesideTheSubset) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    titleArtRuntimeFontsHeadless().project->getAssetIndex().waitUntilReady();
    for (const BuiltPathFont& built : BUILT_PATH_FONTS) {
        const fs::path build = buildAssets();
        fs::create_directories((build / built.font).parent_path());
        fs::copy_file(titleArtRuntimeFontsHeadless().dir / built.font, build / built.font);
        fs::copy_file(titleArtRuntimeFontsHeadless().dir / built.document, build / built.document);
        TitleArtExportPlan plan;
        plan.runtimeTitles.insert(built.document);
        const TitleArtFontShipResult result = shipTitleArtFonts(titleArtRuntimeFontsHeadless().project.get(), plan, build);
        ASSERT_TRUE(result.ok) << result.error;
        ASSERT_EQ(result.shipped.size(), 1u);
        EXPECT_EQ(result.shipped[0].find("left out"), std::string::npos) << result.shipped[0];
        EXPECT_TRUE(fs::exists(build / built.font)) << built.font;
    }
}

TEST(TitleArtRuntimeFonts, BakedOnlyTitlesShipNoFont) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    const fs::path build = buildAssets();
    TitleArtExportPlan plan;
    plan.bakedTitles.insert(DOC);
    const TitleArtFontShipResult result = shipTitleArtFonts(titleArtRuntimeFontsHeadless().project.get(), plan, build);
    EXPECT_TRUE(result.ok);
    EXPECT_TRUE(result.shipped.empty());
    EXPECT_TRUE(result.credits.empty());
    EXPECT_NE(titleArtRuntimeFontsReadAll(build / DOC).find(FONT), std::string::npos) << "the document is left as it is";
}

// A live title's prebaked scale is of the build's canvas, a Build Profile's own one too (red before: the project's)
TEST(TitleArtRuntimeFonts, APlansScaleIsOfTheBuildsCanvas) {
    ASSERT_TRUE(titleArtRuntimeFontsHeadless().ready);
    Project& project = *titleArtRuntimeFontsHeadless().project;
    project.createNewScene("Hud", SceneType::SCENE_UI);
    SceneProject* hud = project.getSelectedScene();
    ASSERT_TRUE(hud && hud->scene);
    hud->filepath = "Hud.scene";   // (a scene without a file is none of the build's)
    const Entity entity = hud->scene->createEntity();
    hud->entities.push_back(entity);
    TitleArtRendererComponent title;
    title.title = AssetRef(SCRIPT_DOC);
    title.renderMode = TitleArtRenderMode::REALTIME;
    hud->scene->addComponent<UIComponent>(entity, {});
    hud->scene->addComponent<ImageComponent>(entity, {});
    hud->scene->addComponent<TitleArtRendererComponent>(entity, std::move(title));
    const TitleArtProjectSettings before = project.settings().getTitleArtSettings();
    TitleArtProjectSettings settings = before;
    settings.referenceHeight = 2 * static_cast<int>(project.settings().getCanvasHeight());
    project.settings().setTitleArtSettings(settings);
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(project);
    profile->settings().setCanvasSize(project.settings().getCanvasWidth(), 2 * project.settings().getCanvasHeight());
    const auto scale = [&](const Project* of) {
        for (const TitleArtShippedInstance& instance : planTitleArtExport(&project, of).instances)
            if (instance.title == SCRIPT_DOC) return instance.resolution;
        return 0.0f;
    };
    EXPECT_FLOAT_EQ(scale(nullptr), 2.0f);
    EXPECT_FLOAT_EQ(scale(profile.get()), 1.0f);
    project.settings().setTitleArtSettings(before);
    project.deleteSceneProject(hud);
}

}  // namespace TitleArtRuntimeFontsTest_cpp
