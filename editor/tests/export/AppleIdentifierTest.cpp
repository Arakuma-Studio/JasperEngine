// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Which app an iOS or macOS build is (docs/shipping.md): its bundle identifier. Another one is another app to
// a phone and a store, without the first one's saves, so an existing project keeps the one its prebuilt
// builds have, a new one takes Player's, and an export says when its other build method makes another app.

#include "support/EditorTestSupport.h"
#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include "Exporter.h"
#include "Project.h"
#include "buildprofile/BuildProfile.h"
#include "command/CommandHistory.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "project/ProjectSettings.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace AppleIdentifierTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

namespace {

    constexpr BuildPlatform applePlatforms[] = {BuildPlatform::IOS, BuildPlatform::MacOS};

    std::string prebuiltId(const Project& project, BuildPlatform platform) { return Exporter::appleIdentifiersOf(project, platform, "My_Game").prebuilt; }
    std::string sourceId(const Project& project, BuildPlatform platform) { return Exporter::appleIdentifiersOf(project, platform, "My_Game").source; }

    std::string& overrideOf(Project& project, BuildPlatform platform) {
        return platform == BuildPlatform::IOS ? project.settings().getIOSProjectSettings().bundleIdentifier : project.settings().getMacOSProjectSettings().bundleIdentifier;
    }

    // a project.yaml from before the setting, with `application` as its Player values
    void openOlder(const TestTempDir& dir, Project& project, const std::string& application) {
        TestTempDir::write(dir / "game" / "project.yaml", "formatVersion: 2\nname: My Game\nassetsDir: assets\nluaDir: lua\n" + application);
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.loadProject(dir / "game", false));
    }

}

TEST(AppleIdentifier, AnOlderProjectStaysTheAppItShippedAs) {
    TestTempDir dir("apple-identifier-older");
    Project project;
    openOlder(dir, project, "application:\n  identifier: com.studio.mygame\n");
    EXPECT_FALSE(project.settings().getApplicationSettings().identifierOnApple);
    for (const BuildPlatform platform : applePlatforms) {
        SCOPED_TRACE(buildPlatformName(platform));
        EXPECT_EQ(prebuiltId(project, platform), "com.jasperengine.My_Game");
        EXPECT_EQ(sourceId(project, platform), "com.studio.mygame");
        overrideOf(project, platform) = "com.studio.mygame.apple";
        EXPECT_EQ(prebuiltId(project, platform), "com.studio.mygame.apple");
        EXPECT_EQ(sourceId(project, platform), "com.studio.mygame.apple");
    }
    // saving it does not decide for its developer
    ASSERT_TRUE(project.saveProject());
    EXPECT_EQ(TestTempDir::read(dir / "game" / "project.yaml").find("appleUsesPlayerIdentifier"), std::string::npos);
    ASSERT_TRUE(project.saveProjectToPath(dir / "copy"));
    EXPECT_EQ(TestTempDir::read(dir / "copy" / "project.yaml").find("appleUsesPlayerIdentifier"), std::string::npos) << "nor does Save Project As";
    EXPECT_EQ(Exporter::applicationIdOf(project, BuildPlatform::Android, "My_Game"), "com.studio.mygame") << "Android always followed Player's";
}

// Its developer can choose Player's, as one undoable step
TEST(AppleIdentifier, AnOlderProjectCanChoosePlayersIdentifier) {
    TestTempDir dir("apple-identifier-choice");
    Project project;
    openOlder(dir, project, "application:\n  identifier: com.studio.mygame\n");
    auto* command = new ProjectSettingsValuesCmd(&project, {{"player.identifier_on_apple", mcp::Json(true)}}, "Change Use Identifier on iOS and macOS");
    command->setNoMerge();
    ASSERT_TRUE(project.getProjectCommandHistory()->addCommand(command));
    EXPECT_EQ(prebuiltId(project, BuildPlatform::IOS), "com.studio.mygame");
    ASSERT_TRUE(project.getProjectCommandHistory()->undo());
    EXPECT_EQ(prebuiltId(project, BuildPlatform::IOS), "com.jasperengine.My_Game");
}

// Red before: a prebuilt iOS or macOS game was com.jasperengine.<name> whatever Player > Application Identifier said
TEST(AppleIdentifier, ANewProjectTakesPlayersIdentifier) {
    TestTempDir dir("apple-identifier-new");
    Project project;
    project.setSkipProjectLock(true);
    std::string error;
    ASSERT_TRUE(project.createProjectAt(dir / "My Game", "My Game", &error)) << error;
    for (const BuildPlatform platform : applePlatforms) EXPECT_EQ(prebuiltId(project, platform), "com.jasperengine.My_Game") << "no identifier chosen yet";
    project.settings().getApplicationSettings().identifier = "com.studio.mygame";
    for (const BuildPlatform platform : applePlatforms) {
        EXPECT_EQ(prebuiltId(project, platform), "com.studio.mygame");
        BuildProfile profile;
        profile.platform = platform;
        EXPECT_EQ(buildprofiles::resolveIdentity(project, profile).at("identifier").value, "com.studio.mygame") << "as the profile pane shows it";
    }
    fs::path bundle;
    Exporter exporter;
    ASSERT_TRUE(ExporterTestAccess::finalizeMacOS(exporter, &project, dir / "staging", bundle, error)) << error;
    EXPECT_NE(TestTempDir::read(bundle / "Contents" / "Info.plist").find("<string>com.studio.mygame</string>"), std::string::npos);
    EXPECT_EQ(bundle.filename(), "My_Game.app");
    ASSERT_TRUE(project.saveProject());
    // at the root of project.yaml, where an editor from before the key keeps it (DocumentFiles::overlayUnknownRootKeys)
    EXPECT_NE(TestTempDir::read(dir / "My Game" / "project.yaml").find("\nappleUsesPlayerIdentifier: true"), std::string::npos);
    ASSERT_TRUE(project.saveProjectToPath(dir / "copy"));
    EXPECT_NE(TestTempDir::read(dir / "copy" / "project.yaml").find("\nappleUsesPlayerIdentifier: true"), std::string::npos);
    jasperengine::editor::test::closeProject(project);

    Project reopened;
    reopened.setSkipProjectLock(true);
    ASSERT_TRUE(reopened.loadProject(dir / "copy", false));
    EXPECT_EQ(prebuiltId(reopened, BuildPlatform::IOS), "com.studio.mygame");
}

// Red before: nothing said that adding a C++ script, which moves an iOS game to a source export, made it another app
TEST(AppleIdentifier, AnExportSaysWhenTheOtherMethodMakesAnotherApp) {
    TestTempDir dir("apple-identifier-warnings");
    Project project;
    openOlder(dir, project, "application:\n  identifier: com.studio.mygame\n");
    for (const BuildPlatform platform : applePlatforms) {
        SCOPED_TRACE(buildPlatformName(platform));
        const std::string setting = std::string("Project Settings > ") + (platform == BuildPlatform::IOS ? "iOS" : "macOS") + " > Bundle Identifier";
        for (const bool prebuilt : {true, false}) {
            const std::string mine = prebuilt ? "com.jasperengine.My_Game" : "com.studio.mygame";
            const std::vector<BuildWarning> warnings = ExporterTestAccess::appleIdentifierWarnings(&project, platform, prebuilt);
            ASSERT_EQ(warnings.size(), 1u);
            EXPECT_EQ(warnings[0].code, "W-APPLE-IDENTIFIER");
            for (const std::string& part : {std::string("com.jasperengine.My_Game"), std::string("com.studio.mygame"), "is the app " + mine + ",", "To stay " + mine, setting})
                EXPECT_NE(warnings[0].message.find(part), std::string::npos) << part << ": " << warnings[0].message;
        }
        overrideOf(project, platform) = "com.jasperengine.My_Game";
        for (const bool prebuilt : {true, false}) EXPECT_TRUE(ExporterTestAccess::appleIdentifierWarnings(&project, platform, prebuilt).empty()) << "the setting it named";
        overrideOf(project, platform).clear();
    }
    project.settings().getApplicationSettings().identifierOnApple = true;
    for (const bool prebuilt : {true, false}) EXPECT_TRUE(ExporterTestAccess::appleIdentifierWarnings(&project, BuildPlatform::IOS, prebuilt).empty()) << "both take Player's";

    // nobody chose an identifier: its own warning, in both methods, with both apps
    project.settings().getApplicationSettings().identifier = ApplicationSettings{}.identifier;
    for (const bool prebuilt : {true, false}) {
        const std::vector<BuildWarning> warnings = ExporterTestAccess::appleIdentifierWarnings(&project, BuildPlatform::IOS, prebuilt);
        ASSERT_EQ(warnings.size(), 1u);
        EXPECT_EQ(warnings[0].code, "W-APPLE-IDENTIFIER-PLACEHOLDER");
        for (const char* part : {"com.yourcompany.project", "com.jasperengine.My_Game", "Project Settings > iOS > Bundle Identifier"})
            EXPECT_NE(warnings[0].message.find(part), std::string::npos) << part << ": " << warnings[0].message;
    }
}

}  // namespace AppleIdentifierTest_cpp
