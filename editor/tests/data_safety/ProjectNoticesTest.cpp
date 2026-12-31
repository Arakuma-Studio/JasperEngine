// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a project of an older format tells its developer (editor/ProjectNotices.h): format 2 cut quality
// on weak, hot and low-memory devices by default. The notice outlives a save, with what the project had;
// its button writes that back as the project's own in one undo step, for everyone; Dismiss is this user's.

#include <gtest/gtest.h>

#include "Project.h"
#include "ProjectNotices.h"
#include "StreamMigrations.h"
#include "command/CommandHistory.h"
#include "device/DeviceSettings.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace ProjectNoticesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    class ProjectNoticesTest : public ::testing::Test {
    protected:
        jasperengine::test::TestTempDir dir{"project-notices"};

        void writeProject(const std::string& text) {
            std::ofstream(dir.path() / "project.yaml", std::ios::binary) << text;
        }

        static std::string format2() {
            std::ifstream file(jasperengine::editor::test::fixture("migrations/project-v2-device-tiers.yaml"), std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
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
    // a project without the field gets the notice of the Drag Threshold beside the one a test is about
    const char* const DRAG_CHOSEN = "dragThreshold: 0\n";

}

TEST_F(ProjectNoticesTest, TheButtonBringsBackWhatTheProjectHadAfterASaveToo) {
    writeProject(format2() + DRAG_CHOSEN);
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
    writeProject(std::string("formatVersion: 1\nname: Older\n") + DRAG_CHOSEN);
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
    writeProject(std::string("formatVersion: 3\nname: Current\n") + DRAG_CHOSEN);
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty());
    }
    // the cuts chosen by hand while the notice was open: there is nothing left to bring back
    writeProject(std::string("formatVersion: 2\nname: Chosen\n") + DRAG_CHOSEN);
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
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Current\n" + DRAG_CHOSEN;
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
                 "\nname: Later\ncanvasWidth: 640\ncanvasHeight: 360\n" + DRAG_CHOSEN);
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

// Project Settings > Input > Drag Threshold: a project where nobody chose is told; its button writes the
// value of new projects, an undo gives back "nobody chose", and a chosen Off is an answer
TEST_F(ProjectNoticesTest, DragThresholdUntilSomebodyChooses) {
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Fingers\n";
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
    writeProject("formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Penguin\n" + DRAG_CHOSEN);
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

// Another feature's notice: its own format, what it stores and its button; one this editor does not know
// (a newer editor's) is kept as it was
TEST_F(ProjectNoticesTest, AnotherFeaturesNotice) {
    ProjectNotice notice;
    notice.id = "test-canvas-width";
    notice.format = 2;
    notice.text = "The canvas is wider now.";
    notice.button = "Use The Old Width";
    notice.setting = "graphics.canvas_width";
    notice.before = [](const YAML::Node& root) { return mcp::Json{{"width", root["canvasWidth"].as<unsigned int>()}}; };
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

    writeProject(std::string(DRAG_CHOSEN) + "formatVersion: 3\nname: Two\ncanvasWidth: 1280\ncanvasHeight: 720\nnotices:\n"
                 "  - {id: from-a-newer-editor, before: {some: 1}}\n  - {id: test-canvas-width, before: {width: 640}}\n");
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
    writeProject(std::string("formatVersion: 2\nname: Older\ncanvasWidth: 1280\n") + DRAG_CHOSEN);
    Project older;
    older.setSkipProjectLock(true);
    ASSERT_TRUE(older.loadProject(dir.path(), false));
    EXPECT_EQ(shown(older), Ids{DEVICE_QUALITY});

    // a project older than that format without the value it stores (`before` throws) opens as any other
    writeProject(std::string("formatVersion: 1\nname: Oldest\n") + DRAG_CHOSEN);
    Project oldest;
    oldest.setSkipProjectLock(true);
    ASSERT_TRUE(oldest.loadProject(dir.path(), false));
    EXPECT_EQ(shown(oldest), Ids{DEVICE_QUALITY});
}

}
