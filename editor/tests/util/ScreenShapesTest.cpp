// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The scenes' UI on other screens (util/ScreenShapes.h): what a 20:9, 16:9 and 4:3 screen cut of a UI
// that is whole on the project's canvas, by scaling mode and orientation; what a phone's cutout covers
// and a Safe Area panel or env() keeps clear; what is no problem (parked, backgrounds, a listed
// element's children); the scene and Screen left as they were; the Scene Check's rule and the export's line.

#include <gtest/gtest.h>

#include "Engine.h"
#include "Scene.h"
#include "Screen.h"
#include "Stream.h"
#include "TestSystem.h"
#include "asset/FileOpsTestProject.h"
#include "command/CommandHandle.h"
#include "component/ButtonComponent.h"
#include "component/ImageComponent.h"
#include "component/InputFieldComponent.h"
#include "component/LayoutGroupComponent.h"
#include "component/RectTransformComponent.h"
#include "component/SafeAreaComponent.h"
#include "component/Transform.h"
#include "component/UIComponent.h"
#include "component/UIDocumentComponent.h"
#include "project/ProjectSettings.h"
#include "subsystem/TransformPropagation.h"
#include "subsystem/UISystem.h"
#include "support/ExporterTestAccess.h"
#include "tilemap/LevelCheck.h"
#include "util/ScreenShapes.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace ScreenShapesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace lc = jasperengine::editor::levelcheck;

namespace {

    class ScreenShapes : public editor::test::FileOpsProjectTest {
    protected:
        SceneProject* hud = nullptr;

        void SetUp() override {
            FileOpsProjectTest::SetUp();
            if (SceneProject* current = project->getSelectedScene()) current->isModified = false;
            project->createNewScene("Hud", SceneType::SCENE_UI);
            hud = project->getScene(project->getSelectedSceneId());
            ASSERT_NE(hud, nullptr);
            ASSERT_NE(hud->scene, nullptr);
            project->settings().setCanvasSize(1280, 720);
            project->settings().setScalingMode(Scaling::FITWIDTH);
            project->setEditViewSize(1280.0f, 720.0f, 0.0f);
        }

        void TearDown() override {
            jasperengine::test::TestSystem::get().setAssetPath("");
            FileOpsProjectTest::TearDown();
        }

        Entity element(const std::string& name, RectTransformComponent rect, Vector3 position = Vector3(0, 0, 0), Entity parent = NULL_ENTITY) {
            Scene* scene = hud->scene;
            const Entity entity = scene->createUserEntity();
            scene->setEntityName(entity, name);
            Transform transform;
            transform.position = position;
            scene->addComponent<Transform>(entity, transform);
            scene->addComponent<RectTransformComponent>(entity, rect);
            scene->addComponent<UIComponent>(entity, {});
            if (parent != NULL_ENTITY) scene->addEntityChild(parent, entity, false);
            hud->entities.push_back(entity);
            return entity;
        }

        static RectTransformComponent size(unsigned int width, unsigned int height, AnchorPreset preset = AnchorPreset::NONE) {
            RectTransformComponent rect;
            rect.width = width;
            rect.height = height;
            rect.anchorPreset = preset;
            rect.usingAnchors = preset != AnchorPreset::NONE;
            return rect;
        }

        Entity button(const std::string& name, RectTransformComponent rect, Vector3 position = Vector3(0, 0, 0), Entity parent = NULL_ENTITY) {
            const Entity entity = element(name, rect, position, parent);
            hud->scene->addComponent<ButtonComponent>(entity, {});
            return entity;
        }

        void settle() {
            hud->scene->getSystem<UISystem>()->update(0);
            hud->scene->getSystem<UISystem>()->update(0);
        }

        // "Play: outside the screen at ..." per problem
        std::vector<std::string> found(bool cutouts = false) {
            std::vector<std::string> lines;
            for (const screenshapes::Problem& problem : screenshapes::check(project.get(), hud, cutouts)) {
                lines.push_back(hud->scene->getEntityName(problem.entity) + (problem.element.empty() ? "" : " " + problem.element) + ": " +
                                screenshapes::describe(problem));
            }
            return lines;
        }
    };

    using Lines = std::vector<std::string>;

}

// Fit Width gives a 20:9 phone 576 of the canvas's 720: what stood below is cut; a 4:3 tablet has more.
// A menu parked outside, a background and the children of a listed element are not listed
TEST_F(ScreenShapes, FitWidthCutsWhatA20To9PhoneHasNoHeightFor) {
    const Entity background = element("Background", size(1280, 720));
    hud->scene->addComponent<ImageComponent>(background, {});
    const Entity play = button("Play", size(200, 80), Vector3(500, 600, 0));
    button("Icon", size(40, 40), Vector3(10, 30, 0), play);
    button("Parked", size(200, 80), Vector3(-300, 600, 0));
    button("Off", size(200, 80), Vector3(700, 600, 0));
    hud->scene->setEntityActive(hud->entities.back(), false);
    button("Anchored", size(200, 80, AnchorPreset::BOTTOM_LEFT));
    settle();
    EXPECT_EQ(found(), (Lines{"Play: outside the screen at 20:9 (104 units past the bottom)"}));

    project->settings().setScalingMode(Scaling::FITHEIGHT);
    EXPECT_EQ(found(), (Lines{})) << "a 4:3 screen keeps 960 of the width, where Play still is";
    hud->scene->getComponent<Transform>(play).position.x = 900;
    settle();
    EXPECT_EQ(found(), (Lines{"Play: outside the screen at 4:3 (140 units past the right)"}));

    for (const Scaling scaling : {Scaling::EXPAND, Scaling::LETTERBOX}) {
        project->settings().setScalingMode(scaling);
        EXPECT_EQ(found(), (Lines{})) << "the whole canvas is on every screen";
    }
}

TEST_F(ScreenShapes, APortraitCanvasIsCheckedOnTurnedScreens) {
    project->settings().setCanvasSize(720, 1280);
    project->settings().setScalingMode(Scaling::FITHEIGHT);
    project->setEditViewSize(720.0f, 1280.0f, 0.0f);
    button("Shop", size(200, 80), Vector3(510, 100, 0));
    settle();
    EXPECT_EQ(found(), (Lines{"Shop: outside the screen at 9:20 (134 units past the right)"}));
}

// 4% of a phone's long side at each end: 51 of a 1280 wide canvas
TEST_F(ScreenShapes, APhonesCutoutCoversWhatIsNotInTheSafeArea) {
    button("Corner", size(100, 60, AnchorPreset::BOTTOM_RIGHT));
    const Entity panel = element("Safe", size(1280, 720));
    hud->scene->addComponent<SafeAreaComponent>(panel, {});
    button("Inside", size(100, 60, AnchorPreset::BOTTOM_RIGHT), Vector3(0, 0, 0), panel);
    settle();
    EXPECT_EQ(found(true), (Lines{"Corner: under a phone's camera cutout or rounded corners at 20:9 (51 units at the right)"}));
    EXPECT_EQ(found(false), (Lines{})) << "a build for computers";
}

// The shapes tried leave nothing behind: a group grows on a small shape and does not shrink by itself
TEST_F(ScreenShapes, TheSceneAndTheScreenStayAsTheyWere) {
    const Entity group = element("Group", size(1280, 100, AnchorPreset::BOTTOM_WIDE));
    hud->scene->addComponent<LayoutGroupComponent>(group, {});
    for (int i = 0; i < 3; i++) button("Item", size(500, 200), Vector3(0, 0, 0), group);
    button("Corner", size(100, 60, AnchorPreset::BOTTOM_RIGHT));
    button("Loose", size(200, 80), Vector3(500, 600, 0));
    const Entity panel = element("Safe", size(1280, 720));
    hud->scene->addComponent<SafeAreaComponent>(panel, {});
    settle();
    hud->isModified = false;
    Screen::setPlatformSafeArea(EdgeInsets(30, 0, 20, 0), {Rect(0, 100, 30, 60)});
    settle();

    struct Values {
        Vector3 position;
        unsigned int width, height;
        int left, top, right, bottom;
        float anchors[4];
        bool operator==(const Values& other) const {
            return position == other.position && width == other.width && height == other.height && left == other.left && top == other.top &&
                   right == other.right && bottom == other.bottom && anchors[0] == other.anchors[0] && anchors[1] == other.anchors[1] &&
                   anchors[2] == other.anchors[2] && anchors[3] == other.anchors[3];
        }
    };
    const auto values = [&]() {
        std::vector<Values> all;
        for (Entity entity : hud->entities) {
            const RectTransformComponent* r = hud->scene->findComponent<RectTransformComponent>(entity);
            if (!r) continue;
            all.push_back({hud->scene->getComponent<Transform>(entity).position, r->width, r->height, r->anchorOffsetLeft, r->anchorOffsetTop,
                           r->anchorOffsetRight, r->anchorOffsetBottom, {r->anchorPointLeft, r->anchorPointTop, r->anchorPointRight, r->anchorPointBottom}});
        }
        return all;
    };
    const std::vector<Values> before = values();
    const std::string saved = YAML::Dump(Stream::encodeSceneProject(project.get(), hud));
    const Rect safe = Screen::getSafeArea();
    const std::vector<Rect> cutouts = Screen::getCutouts();

    EXPECT_FALSE(found(true).empty());

    EXPECT_TRUE(values() == before);
    EXPECT_FALSE(hud->isModified);
    EXPECT_TRUE(Screen::getSafeArea() == safe);
    EXPECT_EQ(Screen::getCutouts().size(), cutouts.size());
    EXPECT_FLOAT_EQ(Screen::getPlatformInsetsPixels().left, 30.0f);
    // nor does the next frame move anything
    settle();
    EXPECT_TRUE(values() == before);
    EXPECT_EQ(YAML::Dump(Stream::encodeSceneProject(project.get(), hud)), saved);
    Screen::setPlatformSafeArea(EdgeInsets());
}

TEST_F(ScreenShapes, AnHtmlDocumentIsLaidOutOnEachScreen) {
    // where the engine reads the page from
    jasperengine::test::TestSystem::get().setAssetPath(abs("assets").string());
    std::filesystem::create_directories(abs("assets/ui"));
    std::ofstream(abs("assets/ui/hud.html"), std::ios::binary)
           << "<!DOCTYPE html><html><head><style>body { margin: 0; }"
              "button { position: absolute; width: 200px; height: 80px; }"
              "#play { left: 500px; top: 600px; } #shop { left: 60px; bottom: 20px; }"
              "#safe { left: env(safe-area-inset-left); top: 20px; } #edge { left: 0; top: 120px; }"
              "#small { left: 700px; top: 600px; } @media (max-height: 600px) { #small { top: 200px; } }"
              "</style></head><body><button id=\"play\">Play</button><button id=\"shop\">Shop</button><button id=\"safe\">Safe</button>"
              "<button id=\"edge\">Edge</button><button id=\"small\">Small</button></body></html>";
    const Entity entity = hud->scene->createUserEntity();
    hud->scene->setEntityName(entity, "Page");
    hud->scene->addComponent<Transform>(entity, {});
    UIDocumentComponent document;
    document.filename = "ui/hud.html";
    hud->scene->addComponent<UIDocumentComponent>(entity, document);
    hud->entities.push_back(entity);

    EXPECT_EQ(found(true), (Lines{"Page #play: outside the screen at 20:9 (104 units past the bottom)",
                                  "Page #edge: under a phone's camera cutout or rounded corners at 20:9 (51 units at the left)"}));
}

// The Scene Check's rule and the export's one line say the same
TEST_F(ScreenShapes, TheSceneCheckAndTheExportNameTheElement) {
    button("Play", size(200, 80), Vector3(500, 600, 0));
    button("Corner", size(100, 60, AnchorPreset::BOTTOM_RIGHT));
    settle();
    lc::Options options;
    options.rules = {"screen_shapes"};
    const lc::Result result = lc::run(project.get(), hud->id, options);
    ASSERT_TRUE(result.ok()) << result.error.message;
    ASSERT_EQ(result.findings.size(), 2u);
    EXPECT_EQ(result.verdict, lc::Status::Warn);
    EXPECT_EQ(result.findings[0].id, "screen_shapes/outside/Play");
    EXPECT_NE(result.findings[0].message.find("outside the screen at 20:9 (104 units past the bottom)"), std::string::npos) << result.findings[0].message;
    EXPECT_NE(result.findings[0].fix.find("set_rect_layout"), std::string::npos);
    EXPECT_EQ(result.findings[1].id, "screen_shapes/covered/Corner");
    EXPECT_NE(result.findings[1].fix.find("Safe Area"), std::string::npos);
    EXPECT_FALSE(result.findings[0].fixable());

    EXPECT_EQ(screenshapes::summary(*hud, screenshapes::check(project.get(), hud, true)),
              "Scene \"Hud\": 1 element is outside the screen at 20:9 (\"Play\"); 1 element is under a phone's camera cutout or rounded corners at "
              "20:9 (\"Corner\"). Open it and run Window > General > Scene Check to see each one");
    EXPECT_EQ(screenshapes::summary(*hud, {}), "");
}

// A 20:9 phone lying shows 576 of the 720 units, its keyboard covers them from about 265 down
TEST_F(ScreenShapes, APhonesKeyboardCoversALowTextField) {
    button("Send", size(200, 80, AnchorPreset::BOTTOM_LEFT));
    hud->scene->addComponent<InputFieldComponent>(element("Name", size(300, 40), Vector3(100, 100, 0)), {});
    settle();
    EXPECT_EQ(screenshapes::fieldUnderKeyboard(project.get(), hud), "") << "the keyboard covers a button and no field";
    const Entity chat = element("Chat", size(300, 40, AnchorPreset::BOTTOM_LEFT));
    hud->scene->addComponent<InputFieldComponent>(chat, {});
    settle();
    EXPECT_EQ(screenshapes::fieldUnderKeyboard(project.get(), hud), "\"Chat\" in scene \"Hud\"");
    hud->scene->setEntityActive(chat, false);
    EXPECT_EQ(screenshapes::fieldUnderKeyboard(project.get(), hud), "") << "not shown";
}

// An old project's first phone build names the field; a choice, either one, ends the message
TEST_F(ScreenShapes, APhonesBuildTellsOfACoveredFieldUntilTheProjectChooses) {
    jasperengine::test::TestSystem::get().setAssetPath(abs("assets").string());
    std::filesystem::create_directories(abs("assets/ui"));
    const auto page = [&](const std::string& name, const std::string& fields) {
        std::ofstream(abs("assets/ui/" + name + ".html"), std::ios::binary)
            << "<!DOCTYPE html><html><head><style>input { position: absolute; left: 100px; width: 300px; height: 40px; }"
               "#top { top: 60px; } #low { bottom: 20px; }</style></head><body>" << fields << "</body></html>";
        const Entity entity = hud->scene->createUserEntity();
        hud->scene->setEntityName(entity, name);
        hud->scene->addComponent<Transform>(entity, {});
        UIDocumentComponent document;
        document.filename = "ui/" + name + ".html";
        hud->scene->addComponent<UIDocumentComponent>(entity, document);
        hud->entities.push_back(entity);
    };
    page("Menu", "<input type=\"text\" id=\"top\"><input type=\"range\" id=\"low\">");
    hud->inBuild = true;
    project->settings().setUIKeyboardAvoidance(std::nullopt);
    const auto warnings = [&](BuildPlatform platform) { return ExporterTestAccess::keyboardWarnings(project.get(), platform); };
    EXPECT_TRUE(warnings(BuildPlatform::Android).empty()) << "a slider opens no keyboard, and the text field is above it";

    // a page that is not there or breaks off is passed over, and a page's script does not run
    page("Broken", "<input type=\"text\" id=\"");
    page("Gone", "<input type=\"text\" id=\"low\">");
    std::filesystem::remove(abs("assets/ui/Gone.html"));
    page("Login", "<input type=\"password\" id=\"low\"><script type=\"text/lua\">document:getElementById('low'):remove()</script>");
    // the scene is the one the user has open, with native UI and a selection
    const Entity ok = button("Ok", size(300, 40, AnchorPreset::BOTTOM_LEFT));
    settle();
    updateWorldTransforms(*hud->scene);   // a frame of the editor does it after the layout
    project->setSelectedEntity(hud->id, ok);
    hud->isModified = false;
    const std::string saved = YAML::Dump(Stream::encodeSceneProject(project.get(), hud));
    const size_t steps = CommandHandle::get(hud->id)->position();
    const Vector3 place = hud->scene->getComponent<Transform>(ok).worldPosition;
    EXPECT_EQ(place, Vector3(0, 680, 0)) << "at the bottom of the project's canvas";
    const Rect safeArea = Screen::getSafeArea();
    for (const BuildPlatform platform : {BuildPlatform::Android, BuildPlatform::IOS}) {
        const std::vector<BuildWarning> told = warnings(platform);
        ASSERT_EQ(told.size(), 1u);
        EXPECT_EQ(told[0].code, "W-KEYBOARD-COVERS-FIELDS");
        EXPECT_NE(told[0].message.find("#low of \"Login\" in scene \"Hud\""), std::string::npos) << told[0].message;
    }
    EXPECT_FALSE(hud->isModified);
    EXPECT_EQ(YAML::Dump(Stream::encodeSceneProject(project.get(), hud)), saved);
    EXPECT_EQ(project->getSelectedEntities(hud->id), std::vector<Entity>{ok});
    EXPECT_EQ(CommandHandle::get(hud->id)->position(), steps) << "nothing to undo";
    EXPECT_EQ(hud->scene->getComponent<Transform>(ok).worldPosition, place);
    EXPECT_TRUE(Screen::getSafeArea() == safeArea);
    EXPECT_TRUE(warnings(BuildPlatform::Linux).empty());
    for (const bool choice : {false, true}) {
        project->settings().setUIKeyboardAvoidance(choice);
        EXPECT_TRUE(warnings(BuildPlatform::Android).empty());
    }
}

// Every export runs it on every scene
TEST_F(ScreenShapes, AThousandElementsAreCheckedInLittleTime) {
    for (int i = 0; i < 1000; i++) button("Item", size(30, 30), Vector3((float)(i % 40) * 32.0f, (float)(i / 40) * 28.0f, 0));
    settle();
    const auto start = std::chrono::steady_clock::now();
    const size_t problems = screenshapes::check(project.get(), hud, true).size();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    EXPECT_GT(problems, 0u);
    std::printf("[ PERF ] Screen Shapes of 1000 UI elements: %.1f ms (budget 50 ms)\n", ms);
    if (editor::test::perfSlack() > 0.0) {
        EXPECT_LT(ms, 50.0 * editor::test::perfSlack());
    }
}

}
