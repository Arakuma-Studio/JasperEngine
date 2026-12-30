// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The name of the players' data folder (project.yaml saveGame.folderId): the first desktop build stores the one
// it ships, and no later change of the project's names moves the players' saves (docs/saved-data.md)

#include "asset/FileOpsTestProject.h"

#include <gtest/gtest.h>

#include "Exporter.h"
#include "SaveGameSettings.h"
#include "ShippingTypes.h"
#include "buildprofile/BuildProfile.h"
#include "cook/GameConfig.h"
#include "player/PlayerConfig.h"
#include "project/ProjectSettings.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace export_SaveFolderIdTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    const std::string MODE_LINE = "  folderId: \"com.studio.game\"\n";

    class SaveFolderId : public FileOpsProjectTest {
    protected:
        // A build that ends at its first check, the folder it may not write to: what it stores is stored before
        void build(ExportMode mode = ExportMode::Desktop, BuildPlatform platform = hostBuildPlatform()) {
            Exporter exporter;
            ExportConfig config;
            config.mode = mode;
            config.platform = platform;
            config.targetDir = config.destinationDir = project->getProjectPath() / "assets";
            EXPECT_FALSE(exporter.exportProject(project.get(), config));
        }
        void reload() {
            closeProject(*project);
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
        }
        // What a compiled build is built with, and what game.json tells a prebuilt player
        std::string compiled() const { return Exporter::desktopDataIdentifier(*project, project->getName()); }
        std::string prebuilt() const {
            editor::cook::GameConfigTarget target;
            target.fallbackName = "game";
            return editor::cook::makeGameConfig(*project, target).userDataId;
        }
    };

}

TEST_F(SaveFolderId, NoLaterNameMovesThePlayersSaves) {
    struct Start { std::string name, identifier, id; };
    const std::vector<std::pair<std::string, std::function<void(Project&)>>> changes = {
        {"Player > Identifier", [](Project& p) { p.settings().getApplicationSettings().identifier = "com.publisher.other"; }},
        {"the macOS bundle identifier", [](Project& p) { p.settings().getMacOSProjectSettings().bundleIdentifier = "com.publisher.mac"; }},
        {"Product Name", [](Project& p) { p.settings().getApplicationSettings().name = "Other"; }},
        {"the project's name", [](Project& p) { p.setName("Other Name"); }},
        {"the build method", [](Project& p) { p.settings().setBuildMethod(p.settings().getBuildMethod() == "compile" ? "prebuilt" : "compile"); }},
    };
    const std::string untouched = text("project.yaml");
    for (const Start& start : {Start{"My Game", "com.studio.game", "com.studio.game"}, Start{"My Game", "", "My_20Game"}}) {
        dir.write("project.yaml", untouched);
        reload();
        project->setName(start.name);
        if (!start.identifier.empty()) project->settings().getApplicationSettings().identifier = start.identifier;
        ASSERT_TRUE(project->saveProjectFile());
        EXPECT_EQ(compiled(), start.id) << "the folder an older editor's builds use";
        build();
        EXPECT_EQ(project->settings().getSaveFolderId(), start.id);
        const std::string stored = text("project.yaml");
        for (const auto& [what, change] : changes) {
            dir.write("project.yaml", stored);
            reload();
            change(*project);
            EXPECT_EQ(compiled(), start.id) << what;
            EXPECT_EQ(prebuilt(), start.id) << what;
            build();
            ASSERT_TRUE(project->saveProjectFile()) << what;
            reload();
            EXPECT_EQ(compiled(), start.id) << what << ", saved and opened again";
            EXPECT_EQ(prebuilt(), start.id) << what << ", saved and opened again";
        }
    }
}

// A build writes that one value: not the project's unsaved changes, nor the file's comments and line ends
TEST_F(SaveFolderId, ABuildWritesThatValueAlone) {
    struct Case { std::string before, after; };
    const std::string head = "# mine\nname: Game\napplication:\n  identifier: com.studio.game\n";
    for (const Case& c : {Case{head, head + "saveGame:\n" + MODE_LINE},
                          Case{"saveGame:\n    backups: 3   # few\n" + head, "saveGame:\n    folderId: \"com.studio.game\"\n    backups: 3   # few\n" + head},
                          Case{head + "saveGame: {backups: 3}\n", head + "saveGame: {backups: 3}\n"}}) {
        dir.write("project.yaml", c.before);
        reload();
        project->settings().setSaveGameSettings({5, 8});
        build();
        EXPECT_EQ(text("project.yaml"), c.after);
        EXPECT_EQ(project->settings().getSaveFolderId(), "com.studio.game");
        EXPECT_FALSE(project->isProjectFileReplaced()) << "the editor's own write";
        // an undo of the other Saved Data settings leaves it
        project->settings().setSaveGameSettings({});
        EXPECT_EQ(project->settings().getSaveFolderId(), "com.studio.game");
    }
}

TEST_F(SaveFolderId, AFileAnotherProgramChangedIsLeftAlone) {
    const std::string theirs = text("project.yaml") + "\n# a teammate's\n";
    dir.write("project.yaml", theirs);
    build();
    EXPECT_EQ(text("project.yaml"), theirs);
    EXPECT_NE(project->settings().getSaveFolderId(), "") << "the next save has it";
}

TEST_F(SaveFolderId, OnlyADesktopBuildStoresIt) {
    const std::string before = text("project.yaml");
    build(ExportMode::Player, BuildPlatform::Android);
    build(ExportMode::Player, BuildPlatform::Web);
    EXPECT_EQ(text("project.yaml"), before);
    build(ExportMode::Player, BuildPlatform::Windows);
    EXPECT_NE(text("project.yaml"), before);
}

// A demo with an identifier of its own never shares the full game's saves
TEST_F(SaveFolderId, ABuildProfilesOwnIdentifierKeepsAFolderOfItsOwn) {
    project->settings().setSaveFolderId("com.studio.game");
    std::vector<BuildWarning> warnings;
    std::string error;
    BuildProfile profile;
    profile.name = "Demo";
    profile.productName = "Box Demo";
    std::shared_ptr<Project> settings = resolveBuildSettings(*project, &profile, warnings, error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(Exporter::desktopDataIdentifier(*settings, project->getName()), "com.studio.game");
    profile.identifier = "com.studio.demo";
    settings = resolveBuildSettings(*project, &profile, warnings, error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(Exporter::desktopDataIdentifier(*settings, project->getName()), "com.studio.demo");
}

TEST_F(SaveFolderId, ABrokenIdIsNotUsed) {
    for (const char* broken : {"../other", "..", "a b", ""}) {
        dir.write("project.yaml", "name: Game\nsaveGame:\n  folderId: \"" + std::string(broken) + "\"\n");
        reload();
        EXPECT_EQ(compiled(), "Game") << broken;
    }
}

}
