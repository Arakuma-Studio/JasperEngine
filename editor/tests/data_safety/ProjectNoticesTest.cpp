// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a project of an older format tells its developer (editor/ProjectNotices.h): format 2 cut quality
// on weak, hot and low-memory devices by default. The notice outlives a save, with what the project had;
// its button writes that back as the project's own in one undo step, for everyone; Dismiss is this user's.

#include <gtest/gtest.h>

#include "Exporter.h"
#include "Generator.h"
#include "Project.h"
#include "ProjectNotices.h"
#include "StreamMigrations.h"
#include "command/CommandHistory.h"
#include "component/CharacterControllerComponent.h"
#include "device/DeviceSettings.h"
#include "device/PlatformDefaults.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ProjectNoticesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // a project without these fields gets the notices of Async Loading, the Drag Threshold and Platform
    // Defaults beside the one a test is about
    const std::string ASYNC_LOADING = "loading: {asyncLoading: true}\n";
    const std::string DRAG_CHOSEN = "dragThreshold: 0\n";
    const std::string EQUAL = "platformDefaults: equal\n";
    const std::string CHOSEN = ASYNC_LOADING + DRAG_CHOSEN + EQUAL;

    class ProjectNoticesTest : public ::testing::Test {
    protected:
        jasperengine::test::TestTempDir dir{"project-notices"};

        void writeProject(const std::string& text) {
            std::ofstream(dir.path() / "project.yaml", std::ios::binary) << text;
        }

        static std::string format2() {
            std::ifstream file(jasperengine::editor::test::fixture("migrations/project-v2-device-tiers.yaml"), std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()) + ASYNC_LOADING;
        }

        std::string readProject() const {
            std::ifstream file(dir.path() / "project.yaml", std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }

        static std::vector<std::string> shown(Project& project) {
            std::vector<std::string> ids;
            for (const ProjectNotice* notice : project.getNotices().unanswered(project)) ids.push_back(notice->id);
            return ids;
        }
        using Ids = std::vector<std::string>;
    };

    const char* const DEVICE_QUALITY = "device-quality-off";
    const char* const DRAG_THRESHOLD = "drag-threshold";

}

TEST_F(ProjectNoticesTest, TheButtonBringsBackWhatTheProjectHadAfterASaveToo) {
    writeProject(format2() + DRAG_CHOSEN + EQUAL);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_EQ(shown(project), Ids{DEVICE_QUALITY});
        ASSERT_TRUE(project.saveProjectFile());
    }
    // the new format no longer says which cells were cleared: the notice does
    const YAML::Node saved = YAML::Load(readProject());
    ASSERT_EQ(saved["notices"].size(), 1u) << readProject();
    EXPECT_TRUE(saved["notices"][0]["before"]["tiers"]["mobile"]["low"]["ssao"].IsNull());
    EXPECT_FALSE(saved["notices"][0]["before"]["tiers"]["mobile"]["low"]["render_scale"].IsDefined()) << "only what a save loses";
    EXPECT_FALSE(saved["device"]["tiers"]["mobile"]["low"]["ssao"].IsDefined());

    Project project;
    ASSERT_TRUE(project.loadProject(dir.path(), false));
    ASSERT_EQ(shown(project), Ids{DEVICE_QUALITY}) << "a save answers nothing";
    const DeviceSettings loaded = project.settings().getDeviceSettings();
    ASSERT_TRUE(project.getNotices().restore(project, DEVICE_QUALITY));
    EXPECT_TRUE(shown(project).empty());
    const DeviceSettings now = project.settings().getDeviceSettings();
    const DeviceTierOverrides& low = now.tier(DevicePlatformGroup::Mobile, DeviceTier::Low);
    EXPECT_EQ(low.get(DeviceOverride::RenderScale), std::optional<float>(0.6f)) << "its own value";
    EXPECT_FALSE(low.get(DeviceOverride::SSAO).has_value()) << "the cell it had cleared";
    EXPECT_EQ(low.get(DeviceOverride::LodBias), std::optional<float>(0.5f)) << "an old default";
    EXPECT_EQ(now.tier(DevicePlatformGroup::Desktop, DeviceTier::Medium).get(DeviceOverride::RenderScale), std::optional<float>(0.85f));
    EXPECT_FALSE(now.thermalResponse[(size_t)DevicePlatformGroup::Mobile]) << "the response it had turned off";
    EXPECT_EQ(now.lowMemoryMips, 1);
    EXPECT_FALSE(YAML::Load(readProject())["notices"].IsDefined()) << "answered for everyone";

    EXPECT_FALSE(project.getNotices().restore(project, DEVICE_QUALITY)) << "already answered";

    // undone, the project is as it was before the answer: the notice too, with what a save loses
    project.getProjectCommandHistory()->undo();
    EXPECT_EQ(project.settings().getDeviceSettings(), loaded) << "one undo step";
    EXPECT_EQ(shown(project), Ids{DEVICE_QUALITY});
    ASSERT_TRUE(project.saveProjectFile());
    const YAML::Node undone = YAML::Load(readProject());
    ASSERT_EQ(undone["notices"].size(), 1u) << readProject();
    EXPECT_EQ(YAML::Dump(undone["notices"]), YAML::Dump(saved["notices"]));
    project.getProjectCommandHistory()->redo();
    EXPECT_EQ(project.settings().getDeviceSettings(), now);
    EXPECT_TRUE(shown(project).empty());
    ASSERT_TRUE(project.saveProjectFile());
    EXPECT_FALSE(YAML::Load(readProject())["notices"].IsDefined());

    Project again;
    again.setSkipProjectLock(true);
    ASSERT_TRUE(again.loadProject(dir.path(), false));
    EXPECT_TRUE(shown(again).empty());
    EXPECT_EQ(again.settings().getDeviceSettings(), now);
}

TEST_F(ProjectNoticesTest, DismissIsThisUsersAnswer) {
    writeProject("formatVersion: 1\nname: Older\n" + CHOSEN);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_EQ(shown(project), Ids{DEVICE_QUALITY});
        const DeviceSettings loaded = project.settings().getDeviceSettings();
        EXPECT_FALSE(project.getNotices().dismiss(project, "another"));
        ASSERT_TRUE(project.getNotices().dismiss(project, DEVICE_QUALITY));
        EXPECT_TRUE(shown(project).empty());
        EXPECT_EQ(project.settings().getDeviceSettings(), loaded);
        ASSERT_TRUE(project.saveProjectFile());
    }
    {
        Project again;
        ASSERT_TRUE(again.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(again).empty());
    }
    // a teammate's checkout: project.yaml without this user's folder
    fs::remove(ProjectNotices::file(dir.path()));
    Project teammate;
    ASSERT_TRUE(teammate.loadProject(dir.path(), false));
    EXPECT_EQ(shown(teammate), Ids{DEVICE_QUALITY});
}

TEST_F(ProjectNoticesTest, NoneWhenNothingChangedForTheProject) {
    writeProject("formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Current\n" + CHOSEN);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty());
    }
    // the cuts chosen by hand while the notice was open: there is nothing left to bring back
    writeProject("formatVersion: 2\nname: Chosen\n" + CHOSEN);
    Project project;
    ASSERT_TRUE(project.loadProject(dir.path(), false));
    ASSERT_EQ(shown(project), Ids{DEVICE_QUALITY});
    DeviceSettings chosen = project.settings().getDeviceSettings();
    chosen.applyRecommended();
    project.settings().setDeviceSettings(chosen);
    EXPECT_TRUE(shown(project).empty());
    ASSERT_TRUE(project.saveProjectFile());
    EXPECT_FALSE(YAML::Load(readProject())["notices"].IsDefined());
    // taken back after that save
    project.settings().setDeviceSettings(DeviceSettings());
    EXPECT_EQ(shown(project), Ids{DEVICE_QUALITY});
    ASSERT_TRUE(project.saveProjectFile());
    ASSERT_EQ(YAML::Load(readProject())["notices"].size(), 1u) << readProject();
}

// A project from before Platform Defaults, of whatever format, is told that its platforms differ; the button
// makes them equal for everyone in one undo step, and a project made equal is never told
TEST_F(ProjectNoticesTest, PlatformsDifferUntilTheyAreEqualized) {
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Current\n" + ASYNC_LOADING + DRAG_CHOSEN;
    writeProject(current);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_EQ(shown(project), Ids{"platforms-differ"});
        EXPECT_EQ(readProject(), current) << "opening writes nothing";
        ASSERT_TRUE(project.saveProjectFile());
        EXPECT_FALSE(YAML::Load(readProject())["notices"].IsDefined()) << "the missing field says it already";
        EXPECT_FALSE(YAML::Load(readProject())["platformDefaults"].IsDefined());
    }
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_EQ(shown(project), Ids{"platforms-differ"}) << "a save answers nothing";
        ASSERT_TRUE(project.getNotices().restore(project, "platforms-differ"));
        EXPECT_EQ(project.settings().getPlatformDefaults(), PlatformDefaultsMode::EQUAL);
        EXPECT_TRUE(shown(project).empty());
        project.getProjectCommandHistory()->undo();
        EXPECT_EQ(project.settings().getPlatformDefaults(), PlatformDefaultsMode::PER_PLATFORM);
        EXPECT_EQ(shown(project), Ids{"platforms-differ"}) << "undone, it differs again";
        project.getProjectCommandHistory()->redo();
        ASSERT_TRUE(project.saveProjectFile());
    }
    EXPECT_EQ(YAML::Load(readProject())["platformDefaults"].as<std::string>(), "equal");
    Project again;
    ASSERT_TRUE(again.loadProject(dir.path(), false));
    EXPECT_TRUE(shown(again).empty());
}

// An optional field that came without a new format: a project without it is told, also one of the current
// format (saved between two builds of it); opening writes nothing, and an answer holds
TEST_F(ProjectNoticesTest, AMissingFieldRaisesItWhateverTheFormat) {
    ProjectNotice notice;
    notice.id = "test-missing-width";
    notice.text = "The window width has a default now.";
    notice.button = "Set A Width";
    notice.setting = "graphics.canvas_width";
    notice.raisedBy = [](const YAML::Node& root) { return !root["canvasWidth"].IsDefined(); };
    notice.restore = [](Project& project, const mcp::Json&) { project.settings().setCanvasSize(800, 600); };
    ProjectNotices::define(notice);
    struct Forget {
        ~Forget() { ProjectNotices::define({"test-missing-width"}); }
    } forget;
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Current\n" + CHOSEN;
    const auto open = [this](Project& project) {
        project.setSkipProjectLock(true);
        return project.loadProject(dir.path(), false);
    };

    // a condition that throws raises nothing, and the project opens
    ProjectNotice broken = notice;
    broken.raisedBy = [](const YAML::Node& root) { return root["canvasWidth"].as<int>() == 0; };
    ProjectNotices::define(broken);
    writeProject(current);
    Project unread;
    ASSERT_TRUE(open(unread));
    EXPECT_TRUE(shown(unread).empty());
    ProjectNotices::define(notice);

    writeProject(current + "canvasWidth: 640\ncanvasHeight: 360\n");
    Project chosen;
    ASSERT_TRUE(open(chosen));
    EXPECT_TRUE(shown(chosen).empty()) << "it has the field";

    writeProject(current);
    {
        Project project;
        ASSERT_TRUE(open(project));
        EXPECT_EQ(shown(project), Ids{"test-missing-width"});
        EXPECT_EQ(readProject(), current) << "opening writes nothing";
        ASSERT_TRUE(project.getNotices().dismiss(project, "test-missing-width"));
        EXPECT_EQ(readProject(), current) << "neither does Dismiss";
    }
    {
        Project again;
        ASSERT_TRUE(open(again));
        EXPECT_TRUE(shown(again).empty()) << "dismissed, though the field is still missing";
        // the save writes the field, and the notice stays for whoever has not answered
        ASSERT_TRUE(again.saveProjectFile());
    }
    ASSERT_TRUE(YAML::Load(readProject())["canvasWidth"].IsDefined());
    fs::remove(ProjectNotices::file(dir.path()));
    Project teammate;
    ASSERT_TRUE(open(teammate));
    ASSERT_EQ(shown(teammate), Ids{"test-missing-width"});
    ASSERT_TRUE(teammate.getNotices().restore(teammate, "test-missing-width"));
    Project answered;
    ASSERT_TRUE(open(answered));
    EXPECT_TRUE(shown(answered).empty()) << "answered for everyone";
}

// What only shows after the load (an export, Play) opens its notice then, however often it comes up
TEST_F(ProjectNoticesTest, RaisedAfterTheLoad) {
    ProjectNotice notice;
    notice.id = "test-raised-later";
    notice.text = "The canvas is not 800 wide.";
    notice.button = "Use 800";
    notice.setting = "graphics.canvas_width";
    notice.pending = [](const Project& project, const mcp::Json&) { return project.settings().getCanvasWidth() != 800; };
    notice.restore = [](Project& project, const mcp::Json&) { project.settings().setCanvasSize(800, 600); };
    ProjectNotices::define(notice);
    struct Forget {
        ~Forget() { ProjectNotices::define({"test-raised-later"}); }
    } forget;
    const Ids later{"test-raised-later"};
    const auto open = [this](Project& project) {
        project.setSkipProjectLock(true);
        return project.loadProject(dir.path(), false);
    };
    writeProject("formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) +
                 "\nname: Later\ncanvasWidth: 640\ncanvasHeight: 360\n" + CHOSEN);
    const std::string written = readProject();
    {
        Project project;
        ASSERT_TRUE(open(project));
        EXPECT_TRUE(shown(project).empty()) << "a load never raises it";
        EXPECT_FALSE(project.getNotices().raise(project, "test-not-defined"));
        EXPECT_TRUE(project.getNotices().raise(project, later[0], {{"width", 640}}));
        EXPECT_FALSE(project.getNotices().raise(project, later[0])) << "it is open";
        EXPECT_EQ(shown(project), later);
        EXPECT_EQ(readProject(), written) << "raising writes nothing";
        ASSERT_TRUE(project.saveProjectFile());
    }
    EXPECT_EQ(YAML::Load(readProject())["notices"][0]["before"]["width"].as<int>(), 640) << readProject();
    {
        Project again;
        ASSERT_TRUE(open(again));
        EXPECT_EQ(shown(again), later);
        ASSERT_TRUE(again.getNotices().restore(again, later[0]));
        EXPECT_FALSE(again.getNotices().raise(again, later[0])) << "answered";
        EXPECT_TRUE(shown(again).empty());
    }
    writeProject(written);
    {
        Project project;
        ASSERT_TRUE(open(project));
        ASSERT_TRUE(project.getNotices().raise(project, later[0]));
        ASSERT_TRUE(project.getNotices().dismiss(project, later[0]));
        EXPECT_FALSE(project.getNotices().raise(project, later[0]));
    }
    Project dismissed;
    ASSERT_TRUE(open(dismissed));
    EXPECT_FALSE(dismissed.getNotices().raise(dismissed, later[0])) << "dismissed for good";
    EXPECT_TRUE(shown(dismissed).empty());
}

// A web build's notice: its button turns the setting on in one undo step, and an undo brings it back
TEST_F(ProjectNoticesTest, WebSettingsNeverChosen) {
    writeProject("formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Web\n" + CHOSEN);
    const std::vector<std::pair<std::string, std::function<bool(const WebProjectSettings&)>>> notices = {
        {"web-canvas-solid", [](const WebProjectSettings& web) { return web.transparentCanvas.value_or(false); }},
        {"web-wheel-strength", [](const WebProjectSettings& web) { return web.oneStepPerWheelNotch.value_or(false); }},
        {"web-pixel-ratio", [](const WebProjectSettings& web) { return web.maxPixelRatio.value_or(1.0f) == 2.0f; }},
    };
    for (const auto& [id, isOn] : notices) {
        const auto on = [isOn = isOn](Project& project) { return isOn(project.settings().getWebProjectSettings()); };
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty()) << "a load never raises it";
        ASSERT_TRUE(project.getNotices().raise(project, id));
        EXPECT_EQ(shown(project), Ids{id});
        ASSERT_TRUE(project.getNotices().restore(project, id));
        EXPECT_TRUE(on(project));
        EXPECT_TRUE(shown(project).empty());
        project.getProjectCommandHistory()->undo();
        EXPECT_FALSE(on(project));
        EXPECT_EQ(shown(project), Ids{id});
        ASSERT_TRUE(project.getNotices().dismiss(project, id));
    }
}

// A project from before new ones had Async Loading on: Play now pauses for its loads as its exports do. Turning
// it on is one undo step, and a project whose developer turned it off is not told
TEST_F(ProjectNoticesTest, AProjectWithoutAsyncLoadingIsTold) {
    const char* const ASYNC_OFF = "async-loading-off";
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Older\n" + DRAG_CHOSEN + EQUAL;
    const auto isOn = [](const Project& project) { return project.settings().getLoadingSettings().asyncLoading; };
    writeProject(current);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_EQ(shown(project), Ids{ASYNC_OFF});
        EXPECT_FALSE(isOn(project)) << "nothing changes by itself";
        ASSERT_TRUE(project.saveProjectFile());
        EXPECT_FALSE(YAML::Load(readProject())["loading"].IsDefined());
    }
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_EQ(shown(project), Ids{ASYNC_OFF}) << "a save answers nothing";
        ASSERT_TRUE(project.getNotices().restore(project, ASYNC_OFF));
        EXPECT_TRUE(isOn(project));
        project.getProjectCommandHistory()->undo();
        EXPECT_FALSE(isOn(project)) << "one undo step";
        ASSERT_TRUE(project.saveProjectFile());
        EXPECT_FALSE(YAML::Load(readProject())["loading"].IsDefined()) << "on and off again: back at never chosen";
        project.getProjectCommandHistory()->redo();
        ASSERT_TRUE(project.saveProjectFile());
    }
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(isOn(project));
        EXPECT_TRUE(shown(project).empty()) << "answered for everyone";
        project.settings().getLoadingSettings().asyncLoading = false;
        ASSERT_TRUE(project.saveProjectFile());
    }
    Project chosen;
    ASSERT_TRUE(chosen.loadProject(dir.path(), false));
    EXPECT_FALSE(isOn(chosen));
    EXPECT_TRUE(shown(chosen).empty()) << "its developer turned it off";
}

// Project Settings > Input > Drag Threshold: a project where nobody chose is told; its button writes the
// value of new projects, an undo gives back "nobody chose", and a chosen Off is an answer
TEST_F(ProjectNoticesTest, DragThresholdUntilSomebodyChooses) {
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Fingers\n" + ASYNC_LOADING + EQUAL;
    writeProject(current);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_EQ(shown(project), Ids{DRAG_THRESHOLD});
        EXPECT_EQ(project.settings().getDragThreshold(), 0.0f) << "telling changes nothing";
        ASSERT_TRUE(project.getNotices().restore(project, DRAG_THRESHOLD));
        EXPECT_TRUE(shown(project).empty());
        EXPECT_EQ(project.settings().getDragThreshold(), ProjectSettings::newProjectDragThreshold);
        EXPECT_TRUE(YAML::Load(readProject())["dragThreshold"].IsDefined()) << readProject();
        project.getProjectCommandHistory()->undo();
        EXPECT_FALSE(project.settings().isDragThresholdChosen());
        EXPECT_FALSE(YAML::Load(readProject())["dragThreshold"].IsDefined()) << readProject();
        EXPECT_EQ(shown(project), Ids{DRAG_THRESHOLD}) << "undone: not answered";
        project.getProjectCommandHistory()->redo();
        EXPECT_TRUE(shown(project).empty());
    }
    {
        Project answered;
        ASSERT_TRUE(answered.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(answered).empty()) << "answered for everyone";
    }
    // dismissed: today's distances stay and it is not told again, after a save too
    writeProject(current);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_TRUE(project.getNotices().dismiss(project, DRAG_THRESHOLD));
        ASSERT_TRUE(project.saveProjectFile());
    }
    {
        Project dismissed;
        ASSERT_TRUE(dismissed.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(dismissed).empty());
        EXPECT_FALSE(dismissed.settings().isDragThresholdChosen()) << "nor was a value taken";
        // a value set by hand answers it for everyone, who dismissed nothing
        dismissed.settings().setDragThreshold(2.0f);
        ASSERT_TRUE(dismissed.saveProjectFile());
    }
    fs::remove(ProjectNotices::file(dir.path()));
    {
        Project byHand;
        ASSERT_TRUE(byHand.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(byHand).empty()) << "a value somebody set by hand";
        EXPECT_EQ(byHand.settings().getDragThreshold(), 2.0f);
        EXPECT_FALSE(YAML::Load(readProject())["notices"].IsDefined()) << readProject();
    }
    writeProject(current + DRAG_CHOSEN);
    Project off;
    ASSERT_TRUE(off.loadProject(dir.path(), false));
    EXPECT_TRUE(shown(off).empty()) << "Off that somebody chose";
}

// Project Settings > Input > Touch Screens on Linux: an export that serves Linux raises it once
TEST_F(ProjectNoticesTest, LinuxTouchOnceAndUntilSomebodyChooses) {
    writeProject("formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Penguin\n" + CHOSEN);
    const Ids touch{"linux-touch"};
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty()) << "a load never raises it";
        EXPECT_TRUE(project.getNotices().raise(project, touch[0]));
        EXPECT_FALSE(project.getNotices().raise(project, touch[0])) << "the next export says nothing";
        ASSERT_TRUE(project.saveProjectFile());
    }
    Project project;
    ASSERT_TRUE(project.loadProject(dir.path(), false));
    EXPECT_EQ(shown(project), touch);
    EXPECT_FALSE(project.getNotices().raise(project, touch[0])) << "nor after the project was opened again";
    ASSERT_TRUE(project.getNotices().restore(project, touch[0]));
    EXPECT_EQ(project.settings().getLinuxTouch(), LinuxTouch::Touches);
    EXPECT_TRUE(shown(project).empty());
    project.getProjectCommandHistory()->undo();
    EXPECT_EQ(project.settings().getLinuxTouch(), LinuxTouch::NotChosen);
    EXPECT_EQ(shown(project), touch) << "undone: not answered";
    project.settings().setLinuxTouch(LinuxTouch::MouseClick);
    EXPECT_TRUE(shown(project).empty()) << "the click that somebody chose is an answer";
    EXPECT_FALSE(project.getNotices().raise(project, touch[0]));
}

// Player > Voice Processing, a field that came without a new format: a web build tells the owner of a project
// that declared the microphone before it, and the button's undo is back at never chosen
TEST_F(ProjectNoticesTest, AWebBuildTellsOfTheMicrophonesVoiceProcessing) {
    const Ids processing{"microphone-voice-processing"};
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Pet\nlinuxTouch: mouse_click\n" + CHOSEN;
    // it has no scene: the build fails after it was prepared
    const auto build = [](Project& project, BuildPlatform platform) {
        ExportConfig config;
        config.mode = ExportMode::Player;
        config.platform = platform;
        config.destinationDir = project.getProjectPath() / "out";
        Exporter exporter;
        EXPECT_FALSE(exporter.exportProject(&project, config));
    };
    const auto chosen = [](Project& project) { return project.settings().getApplicationSettings().microphoneVoiceProcessing; };

    writeProject(current + "application:\n  microphoneUsageDescription: The pet repeats what you say.\n");
    {
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        build(project, BuildPlatform::Linux);
        EXPECT_TRUE(shown(project).empty()) << "only the web's microphone has it";
        build(project, BuildPlatform::Web);
        ASSERT_EQ(shown(project), processing);
        ASSERT_TRUE(project.getNotices().restore(project, processing[0]));
        EXPECT_EQ(chosen(project), std::optional<bool>(false));
        EXPECT_FALSE(YAML::Load(readProject())["application"]["microphoneVoiceProcessing"].as<bool>()) << readProject();
        EXPECT_TRUE(shown(project).empty());

        project.getProjectCommandHistory()->undo();
        EXPECT_FALSE(chosen(project).has_value()) << "one undo step";
        EXPECT_FALSE(YAML::Load(readProject())["application"]["microphoneVoiceProcessing"].IsDefined()) << readProject();
        EXPECT_EQ(shown(project), processing);
        project.getProjectCommandHistory()->redo();
        build(project, BuildPlatform::Web);
        EXPECT_TRUE(shown(project).empty()) << "answered";
    }
    // chosen on, and no microphone at all: nothing to tell
    for (const char* application : {"application:\n  microphoneUsageDescription: Talk.\n  microphoneVoiceProcessing: true\n", ""}) {
        writeProject(current + application);
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        build(project, BuildPlatform::Web);
        EXPECT_TRUE(shown(project).empty()) << application;
    }
}

// A Character Controller saved before it had an Interpolation is drawn on the fixed steps while the
// scene draws its Rigidbodies between them: told once such a scene is loaded, with no button
TEST_F(ProjectNoticesTest, ACharacterDrawnOnTheStepsAmongSmoothBodies) {
    const Ids judder{"character-interpolation-none"};
    const auto writeScene = [this](const std::string& settings, const std::string& controller) {
        std::ofstream(dir.path() / "Main.scene", std::ios::binary)
            << "formatVersion: 13\nid: 4478\nname: Main\nscene:\n  backgroundColor: [0, 0, 0, 1]\n" << settings
            << "sceneType: scene_3d\nmainCamera: 0\nentities:\n  - type: Entity\n    entity: 1001\n    name: Player\n    components:\n"
               "      transform:\n        position: [0, 0, 0]\n      charactercontroller:\n        radius: 0.5\n" << controller;
    };
    const std::string noScene = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Judder\n" + CHOSEN;
    writeProject(noScene);
    const auto shownWith = [&](const std::string& settings, const std::string& controller) {
        writeScene(settings, controller);
        Project project;
        project.setSkipProjectLock(true);
        EXPECT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty()) << "no scene is loaded";
        EXPECT_TRUE(project.loadScene(dir.path() / "Main.scene", true, true, true));
        return shown(project);
    };
    EXPECT_EQ(shownWith("", ""), judder) << "an old scene's";
    EXPECT_EQ(shownWith("", "        interpolation: scene\n"), Ids{});
    EXPECT_EQ(shownWith("  physicsInterpolation: false\n", ""), Ids{}) << "nothing is smooth there";

    // project.yaml is the same whether the scene was loaded at the save or not, and loses the notice an
    // earlier build wrote there
    writeScene("", "");
    std::ofstream(dir.path() / "First.scene", std::ios::binary)
        << "formatVersion: 13\nid: 4479\nname: First\nscene:\n  backgroundColor: [0, 0, 0, 1]\nsceneType: scene_3d\nmainCamera: 0\nentities: []\n";
    writeProject(noScene + "scenes:\n  - filepath: First.scene\n    id: 4479\n  - filepath: Main.scene\n    id: 4478\n"
                           "notices:\n  - {id: character-interpolation-none}\n");
    {
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_EQ(project.getScene(4478)->scene, nullptr);
        EXPECT_TRUE(shown(project).empty());
        ASSERT_TRUE(project.saveProjectFile());
        const std::string notLoaded = readProject();
        EXPECT_FALSE(YAML::Load(notLoaded)["notices"].IsDefined()) << notLoaded;
        ASSERT_TRUE(project.loadScene(dir.path() / "Main.scene", true, false));
        ASSERT_EQ(shown(project), judder);
        ASSERT_TRUE(project.saveProjectFile());
        EXPECT_EQ(readProject(), notLoaded);
        EXPECT_EQ(shown(project), judder) << "a save answers nothing";
    }

    // the scene is open when the project loads
    writeProject(noScene + "scenes:\n  - filepath: Main.scene\n    id: 4478\n    opened: true\n");
    fs::remove_all(dir.path() / ".jasperengine");
    {
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        ASSERT_EQ(shown(project), judder);
        EXPECT_FALSE(project.getNotices().restore(project, judder[0])) << "it has no button";
        EXPECT_EQ(ProjectNotices::agentText(*ProjectNotices::find(judder[0])).find("restore"), std::string::npos);

        // set: gone, and back when that is undone
        Scene* scene = project.getScene(4478)->scene;
        CharacterControllerComponent& controller = scene->getComponent<CharacterControllerComponent>(project.getScene(4478)->entities.front());
        controller.interpolation = RigidbodyInterpolation::SCENE;
        EXPECT_TRUE(shown(project).empty());
        controller.interpolation = RigidbodyInterpolation::NONE;
        EXPECT_EQ(shown(project), judder);
        ASSERT_TRUE(project.getNotices().dismiss(project, judder[0]));
        ASSERT_TRUE(project.saveProjectFile());
        EXPECT_FALSE(YAML::Load(readProject())["notices"].IsDefined()) << readProject();
    }
    Project again;
    again.setSkipProjectLock(true);
    ASSERT_TRUE(again.loadProject(dir.path(), false));
    ASSERT_NE(again.getScene(4478)->scene, nullptr);
    EXPECT_TRUE(shown(again).empty()) << "dismissed for good";
}

// Mouse Delta came without a new format: an older project hears of it when its game captures the mouse
// in Play, not at every load. A project that has chosen, also Canvas Units, never does
TEST_F(ProjectNoticesTest, MouseDeltaIsTheUsersChoice) {
    const std::string id = "mouse-delta-canvas";
    const std::string older = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Older\n" + CHOSEN;
    writeProject(older);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty()) << "a load never raises it";
        ASSERT_TRUE(project.getNotices().raise(project, id));
        EXPECT_EQ(shown(project), Ids{id});
        ASSERT_TRUE(project.getNotices().restore(project, id));
        EXPECT_TRUE(project.settings().isRawMouseDelta());
        EXPECT_TRUE(shown(project).empty());
        EXPECT_EQ(YAML::Load(readProject())["mouseDelta"].as<std::string>(), "raw") << readProject();
        // undone, the project has not chosen: its file is without the field and the notice is back
        project.getProjectCommandHistory()->undo();
        EXPECT_FALSE(project.settings().isRawMouseDelta());
        EXPECT_FALSE(YAML::Load(readProject())["mouseDelta"].IsDefined()) << readProject();
        EXPECT_EQ(shown(project), Ids{id});
        project.settings().setRawMouseDelta(false);
        EXPECT_TRUE(shown(project).empty()) << "Canvas Units is an answer too";
    }
    writeProject(older + "mouseDelta: canvas\n");
    Project chosen;
    ASSERT_TRUE(chosen.loadProject(dir.path(), false));
    EXPECT_FALSE(chosen.getNotices().raise(chosen, id));
}

// Another feature's notice: its own format, what it stores and its button; one this editor does not know
// (a newer editor's) is kept as it was
TEST_F(ProjectNoticesTest, AnotherFeaturesNotice) {
    ProjectNotice notice;
    notice.id = "test-canvas-width";
    notice.format = 2;
    notice.text = "The canvas is wider now.";
    notice.button = "Use The Old Width";
    notice.setting = "graphics.canvas_width";
    notice.before = [](const YAML::Node& root) {
        // read first: GCC 11 leaks the started initializer list when this throws in it
        const unsigned int width = root["canvasWidth"].as<unsigned int>();
        return mcp::Json{{"width", width}};
    };
    notice.pending = [](const Project& project, const mcp::Json& before) {
        return before.contains("width") && project.settings().getCanvasWidth() != before["width"].get<unsigned int>();
    };
    notice.restore = [](Project& project, const mcp::Json& before) {
        project.settings().setCanvasSize(before["width"].get<unsigned int>(), project.settings().getCanvasHeight());
    };
    ProjectNotices::define(notice);
    // no later test's project gets it
    struct Forget {
        ~Forget() { ProjectNotices::define({"test-canvas-width"}); }
    } forget;

    writeProject("formatVersion: 3\nname: Two\ncanvasWidth: 1280\ncanvasHeight: 720\nnotices:\n"
                 "  - {id: from-a-newer-editor, before: {some: 1}}\n  - {id: test-canvas-width, before: {width: 640}}\n" + CHOSEN);
    Project project;
    ASSERT_TRUE(project.loadProject(dir.path(), false));
    EXPECT_EQ(shown(project), Ids{"test-canvas-width"});
    ASSERT_TRUE(project.getNotices().restore(project, "test-canvas-width"));
    EXPECT_EQ(project.settings().getCanvasWidth(), 640u);
    const YAML::Node saved = YAML::Load(readProject());
    EXPECT_EQ(saved["canvasWidth"].as<unsigned int>(), 640u);
    ASSERT_EQ(saved["notices"].size(), 1u);
    EXPECT_EQ(saved["notices"][0]["id"].as<std::string>(), "from-a-newer-editor");
    EXPECT_EQ(saved["notices"][0]["before"]["some"].as<int>(), 1);

    // the format it belongs to is not older: only device-quality-off is raised for a format 2 project
    writeProject("formatVersion: 2\nname: Older\ncanvasWidth: 1280\n" + CHOSEN);
    Project older;
    older.setSkipProjectLock(true);
    ASSERT_TRUE(older.loadProject(dir.path(), false));
    EXPECT_EQ(shown(older), Ids{DEVICE_QUALITY});

    // a project older than that format without the value it stores (`before` throws) opens as any other
    writeProject("formatVersion: 1\nname: Oldest\n" + CHOSEN);
    Project oldest;
    oldest.setSkipProjectLock(true);
    ASSERT_TRUE(oldest.loadProject(dir.path(), false));
    EXPECT_EQ(shown(oldest), Ids{DEVICE_QUALITY});
}

}
