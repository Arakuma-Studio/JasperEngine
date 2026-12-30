// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The name, version and build a prebuilt iOS, macOS or Windows game shows: Project Settings > Player's
// unless the platform has its own, as a Compile build writes them. And what must never follow the shown
// name: file and folder names, the bundle identifier, the save folder.

#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include "Exporter.h"
#include "Project.h"
#include "buildprofile/BuildProfile.h"
#include "cook/GameConfig.h"
#include "player/PlayerConfig.h"
#include "project/ProjectSettings.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace PrebuiltIdentityTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

namespace {

    class PrebuiltIdentityTest : public ::testing::Test {
    protected:
        TestTempDir dir{"prebuilt-identity"};
        Project project;

        void SetUp() override {
            TestTempDir::write(dir / "game" / "project.yaml", "name: My Game\nassetsDir: assets\nluaDir: lua\n");
            project.setSkipProjectLock(true);
            ASSERT_TRUE(project.loadProject(dir / "game", false));
        }
        ApplicationSettings& player() { return project.settings().getApplicationSettings(); }

        // the finished macOS bundle's Info.plist
        std::string macPlist(fs::path& bundle, std::vector<BuildWarning>& warnings) {
            Exporter exporter;
            std::string error;
            EXPECT_TRUE(ExporterTestAccess::finalizeMacOS(exporter, &project, dir / ("mac" + std::to_string(builds++)), bundle, error)) << error;
            warnings = exporter.getResult().warnings;
            return TestTempDir::read(bundle / "Contents" / "Info.plist");
        }
        jasperengine::editor::platform::IosProjectSettings ios(std::vector<BuildWarning>& warnings) {
            Exporter exporter;
            return ExporterTestAccess::iosProjectSettings(exporter, &project, warnings);
        }
        static size_t belowOne(const std::vector<BuildWarning>& warnings) {
            return std::count_if(warnings.begin(), warnings.end(), [](const BuildWarning& w) { return w.code == "W-APPLE-VERSION-BELOW-1"; });
        }
        static std::string valueOf(const std::string& plist, const std::string& key) {
            const std::string tag = "<key>" + key + "</key>\n\t<string>";
            const size_t at = plist.find(tag);
            if (at == std::string::npos) return "(none)";
            return plist.substr(at + tag.size(), plist.find("</string>", at) - at - tag.size());
        }

    private:
        int builds = 0;
    };

}

// Red before: 1.0, build 1 and the project's name, whatever Project Settings > Player said
TEST_F(PrebuiltIdentityTest, PlayersNameVersionAndBuildReachTheGame) {
    player().name = "Moon Racers";
    player().version = "2.3.1-beta";
    player().build = 7;
    std::vector<BuildWarning> warnings;
    fs::path bundle;
    const std::string mac = macPlist(bundle, warnings);
    EXPECT_EQ(valueOf(mac, "CFBundleDisplayName"), "Moon Racers");
    EXPECT_EQ(valueOf(mac, "CFBundleShortVersionString"), "2.3.1");
    EXPECT_EQ(valueOf(mac, "CFBundleVersion"), "7");
    EXPECT_EQ(belowOne(warnings), 0u);

    const auto phone = ios(warnings);
    EXPECT_EQ(phone.displayName, "Moon Racers");
    EXPECT_EQ(phone.version, "2.3.1");
    EXPECT_EQ(phone.build, "7");
    EXPECT_EQ(belowOne(warnings), 0u);

    Exporter exporter;
    const auto windows = ExporterTestAccess::windowsVersionInfo(exporter, &project);
    EXPECT_EQ(windows.productName, "Moon Racers");
    EXPECT_EQ(windows.fileVersion, "2.3.1.0");
    EXPECT_EQ(windows.productVersion, "2.3.1.0");
}

TEST_F(PrebuiltIdentityTest, APlatformsOwnValuesWin) {
    player().name = "Moon Racers";
    player().version = "2.3";
    player().build = 7;
    IOSProjectSettings& phoneSettings = project.settings().getIOSProjectSettings();
    phoneSettings.applicationName = "Racers";
    phoneSettings.versionName = "4.1";
    phoneSettings.buildNumber = "90";
    WindowsProjectSettings& windowsSettings = project.settings().getWindowsProjectSettings();
    windowsSettings.productName = "Racers PC";
    windowsSettings.fileVersion = "5.6.7.8";
    std::vector<BuildWarning> warnings;
    const auto phone = ios(warnings);
    EXPECT_EQ(phone.displayName, "Racers");
    EXPECT_EQ(phone.version, "4.1");
    EXPECT_EQ(phone.build, "90");
    Exporter exporter;
    const auto windows = ExporterTestAccess::windowsVersionInfo(exporter, &project);
    EXPECT_EQ(windows.productName, "Racers PC");
    EXPECT_EQ(windows.fileVersion, "5.6.7.8");
    EXPECT_EQ(windows.productVersion, "2.3.0.0");
}

// An app out as 1.0 takes no update numbered below it: said at the export, not at the upload
TEST_F(PrebuiltIdentityTest, AVersionBelowTheOneShippedUntilNowIsSaid) {
    player().version = "0.4";
    std::vector<BuildWarning> warnings;
    fs::path bundle;
    EXPECT_EQ(valueOf(macPlist(bundle, warnings), "CFBundleShortVersionString"), "0.4");
    EXPECT_EQ(belowOne(warnings), 1u);
    EXPECT_EQ(ios(warnings).version, "0.4");
    EXPECT_EQ(belowOne(warnings), 1u);
    project.settings().getIOSProjectSettings().versionName = "0.4";
    ios(warnings);
    EXPECT_EQ(belowOne(warnings), 0u) << "chosen for the platform";
}

// The shown name is only shown
TEST_F(PrebuiltIdentityTest, NothingStoredOrInstalledFollowsTheShownName) {
    auto names = [&]() {
        std::vector<BuildWarning> warnings;
        fs::path bundle;
        const std::string mac = macPlist(bundle, warnings);
        const auto phone = ios(warnings);
        cook::GameConfigTarget target;
        const jasperengine::player::PlayerConfig game = cook::makeGameConfig(project, target);
        std::vector<std::string> all = {bundle.filename().string(), valueOf(mac, "CFBundleExecutable"), valueOf(mac, "CFBundleIdentifier"),
                                        phone.appName, phone.bundleIdentifier, game.name, game.storageId,
                                        Exporter::desktopDataIdentifier(project, project.getName())};
        for (BuildPlatform platform : {BuildPlatform::Android, BuildPlatform::IOS}) all.push_back(Exporter::applicationIdOf(project, platform, phone.appName));
        return all;
    };
    const std::vector<std::string> before = names();
    EXPECT_EQ(before[0], "My_Game.app");
    EXPECT_EQ(before[2], "com.jasperengine.My_Game");
    player().name = "Moon Racers";
    EXPECT_EQ(names(), before);
}

// The Build Profile pane and edit_build_profile show what the build writes
TEST_F(PrebuiltIdentityTest, ABuildProfileShowsTheSameValues) {
    player().name = "Moon Racers";
    player().version = "2.3";
    for (BuildPlatform platform : {BuildPlatform::IOS, BuildPlatform::MacOS, BuildPlatform::Windows}) {
        SCOPED_TRACE(buildPlatformName(platform));
        BuildProfile profile;
        profile.platform = platform;
        const auto identity = buildprofiles::resolveIdentity(project, profile);
        EXPECT_EQ(identity.at("product_name").value, "Moon Racers");
        EXPECT_EQ(identity.at("product_name").source, "player.application_name");
        EXPECT_EQ(identity.at("version").value, "2.3");
        EXPECT_EQ(identity.at("version").source, "player.version");
    }
}

}  // namespace PrebuiltIdentityTest_cpp
