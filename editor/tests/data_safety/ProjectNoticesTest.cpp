// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a project of an older format tells its developer (editor/ProjectNotices.h): format 2 cut quality
// on weak, hot and low-memory devices by default. The notice outlives a save, with what the project had;
// its button writes that back as the project's own in one undo step, for everyone; Dismiss is this user's.

#include <gtest/gtest.h>

#include "Exporter.h"
#include "Project.h"
#include "ProjectNotices.h"
#include "StreamMigrations.h"
#include "command/CommandHistory.h"
#include "device/DeviceSettings.h"
#include "project/ProjectSettings.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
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

}

TEST_F(ProjectNoticesTest, TheButtonBringsBackWhatTheProjectHadAfterASaveToo) {
    writeProject(format2());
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
    writeProject("formatVersion: 1\nname: Older\n");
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
    writeProject("formatVersion: 3\nname: Current\n");
    {
        Project project;
        ASSERT_TRUE(project.loadProject(dir.path(), false));
        EXPECT_TRUE(shown(project).empty());
    }
    // the cuts chosen by hand while the notice was open: there is nothing left to bring back
    writeProject("formatVersion: 2\nname: Chosen\n");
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
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Current\n";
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
                 "\nname: Later\ncanvasWidth: 640\ncanvasHeight: 360\n");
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

// Player > Voice Processing, a field that came without a new format: a web build tells the owner of a project
// that declared the microphone before it, and the button's undo is back at never chosen
TEST_F(ProjectNoticesTest, AWebBuildTellsOfTheMicrophonesVoiceProcessing) {
    const Ids processing{"microphone-voice-processing"};
    const std::string current = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Pet\n";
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

// Mouse Delta came without a new format: an older project hears of it when its game captures the mouse
// in Play, not at every load. A project that has chosen, also Canvas Units, never does
TEST_F(ProjectNoticesTest, MouseDeltaIsTheUsersChoice) {
    const std::string id = "mouse-delta-canvas";
    const std::string older = "formatVersion: " + std::to_string(StreamMigrations::currentVersion(DocumentKind::Project)) + "\nname: Older\n";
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
    writeProject("formatVersion: 2\nname: Older\ncanvasWidth: 1280\n");
    Project older;
    older.setSkipProjectLock(true);
    ASSERT_TRUE(older.loadProject(dir.path(), false));
    EXPECT_EQ(shown(older), Ids{DEVICE_QUALITY});

    // a project older than that format without the value it stores (`before` throws) opens as any other
    writeProject("formatVersion: 1\nname: Oldest\n");
    Project oldest;
    oldest.setSkipProjectLock(true);
    ASSERT_TRUE(oldest.loadProject(dir.path(), false));
    EXPECT_EQ(shown(oldest), Ids{DEVICE_QUALITY});
}

}
