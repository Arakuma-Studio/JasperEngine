// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The name of the players' data folder (project.yaml saveFolder): the first desktop build stores the one
// it ships, and no later change of the project's names moves the players' saves (docs/saved-data.md)

#include "asset/FileOpsTestProject.h"

#include <gtest/gtest.h>

#include "DocumentFile.h"
#include "Exporter.h"
#include "SaveGameSettings.h"
#include "ShippingTypes.h"
#include "Stream.h"
#include "StreamSchema.h"
#include "buildprofile/BuildProfile.h"
#include "cook/GameConfig.h"
#include "hub/TemplateCatalog.h"
#include "player/PlayerConfig.h"
#include "project/ProjectSettings.h"
#include "settings/SettingsRegistry.h"
#include "util/CppIdentifier.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace export_SaveFolderIdTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    const std::string FOLDER_LINE = "saveFolder: \"com.studio.game\"\n";

    class SaveFolderId : public FileOpsProjectTest {
    protected:
        // A build that ends at its first check, the folder it may not write to: what it stores is stored before
        // Returns the warnings about the folder
        std::vector<std::string> build(ExportMode mode = ExportMode::Desktop, BuildPlatform platform = hostBuildPlatform()) {
            Exporter exporter;
            ExportConfig config;
            config.mode = mode;
            config.platform = platform;
            config.targetDir = config.destinationDir = project->getProjectPath() / "assets";
            EXPECT_FALSE(exporter.exportProject(project.get(), config));
            std::vector<std::string> warnings;
            for (const BuildWarning& warning : exporter.getResult().warnings)
                if (warning.code == "W-SAVE-FOLDER-NAME") warnings.push_back(warning.message);
            return warnings;
        }
        // As set_project_settings and the window do
        bool set(const std::string& folder) {
            SettingsContext context;
            context.projectPtr = project.get();
            std::string error;
            return SettingsRegistry::get().find("player.saved_data.save_folder")->set(context, mcp::Json(folder), true, error);
        }
        void reload() {
            closeProject(*project);
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
        }
        // What a compiled build is built with, and what game.json tells a prebuilt player
        std::string compiled() const { return Exporter::desktopDataIdentifier(*project, project->getName()); }
        // What the slots and settings of a web build are named by, and the names it looks for
        std::string web(bool compiledBuild, Project* settings = nullptr) const {
            const Exporter::WebSaveNames names = Exporter::webSaveNames(*project, settings ? *settings : *project, compiledBuild);
            if (!compiledBuild) {
                editor::cook::GameConfigTarget target;
                target.platform = BuildPlatform::Web;
                target.settings = settings;
                const player::PlayerConfig game = editor::cook::makeGameConfig(*project, target);
                EXPECT_EQ(game.storageId + "<" + game.olderStorageIds, names.id + "<" + names.older) << "game.json says the same";
            }
            return names.id + "<" + names.older;
        }
        void open(const std::string& yaml) {
            dir.write("project.yaml", yaml);
            reload();
        }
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
    for (const Start& start : {Start{"My Game", "com.studio.game", "com.studio.game"}, Start{"My Game", "", "My_20Game"}}) {
        dir.write("project.yaml", "name: " + start.name + "\n" + (start.identifier.empty() ? "" : "application:\n  identifier: " + start.identifier + "\n"));
        reload();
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
    for (const Case& c : {Case{head, head + FOLDER_LINE},
                          Case{"saveGame:\n    backups: 3   # few\n" + head + "saveGameNotes: x", "saveGame:\n    backups: 3   # few\n" + head + "saveGameNotes: x\n" + FOLDER_LINE},
                          Case{"{name: Game, application: {identifier: com.studio.game}}\n", "{name: Game, application: {identifier: com.studio.game}}\n"}}) {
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

// An editor from before the name writes project.yaml from what it knows, and keeps the root keys it does not know
// (DocumentFiles::overlayUnknownRootKeys); a saveGame it writes has nothing it does not know. A renamed game would
// lose its players' saves there, so the name has root keys of its own
TEST_F(SaveFolderId, AnOlderEditorsSaveKeepsTheName) {
    const std::string before = "name: Same Name\nsaveGame:\n  backups: 3\n";
    dir.write("project.yaml", before);
    reload();
    build();
    EXPECT_EQ(text("project.yaml"), before + "saveFolder: \"Same_20Name\"\nsaveFolderFromName: true\n");
    ASSERT_TRUE(project->saveProjectFile());
    // its save: this editor's without the two, over the file that has them. A Material's root knows neither
    YAML::Node older = Stream::encodeProject(project.get());
    for (const char* key : {"saveFolder", "saveFolderFromName"}) {
        EXPECT_TRUE(older[key]) << key << " is no root key";
        older.remove(key);
    }
    DocumentFiles::overlayUnknownRootKeys(older, dir.path() / "project.yaml", RootKind::Material);
    EXPECT_EQ(older["saveFolder"].as<std::string>(""), "Same_20Name");
    EXPECT_TRUE(older["saveFolderFromName"].as<bool>(false));

    // and the same rule for a project's keys: a later editor's setting survives this one's save, at the root
    dir.write("project.yaml", text("project.yaml") + "aLaterSetting: 5\n");
    reload();
    ASSERT_TRUE(project->saveProjectFile());
    EXPECT_NE(text("project.yaml").find("\naLaterSetting: 5"), std::string::npos);

    // what this editor knows and clears does not come back from the file
    ASSERT_TRUE(set(""));
    ASSERT_TRUE(project->saveProjectFile());
    reload();
    EXPECT_EQ(project->settings().getSaveFolderId(), "");
    EXPECT_EQ(text("project.yaml").find("saveFolder"), std::string::npos);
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
    EXPECT_EQ(text("project.yaml"), before);
    build(ExportMode::Player, BuildPlatform::Web);
    EXPECT_EQ(text("project.yaml").find("\nsaveFolder"), std::string::npos) << "a web build stores the web's name alone";
    build(ExportMode::Player, BuildPlatform::Windows);
    EXPECT_NE(text("project.yaml"), before);
}

// A test build before the identifier was set stored the project's name: the players' folder does not move, and
// each build says that another game of that name shares it, until somebody chooses
TEST_F(SaveFolderId, AFolderNamedAfterTheProjectIsAskedAbout) {
    const std::string before = "name: Same Name\n";
    dir.write("project.yaml", before);
    reload();
    EXPECT_TRUE(build().empty());
    EXPECT_EQ(text("project.yaml"), before + "saveFolder: \"Same_20Name\"\nsaveFolderFromName: true\n");
    reload();
    EXPECT_TRUE(build().empty()) << "no identifier: nothing to choose";
    project->settings().getApplicationSettings().identifier = "com.studio.game";
    ASSERT_TRUE(project->saveProjectFile());
    reload();
    for (const ExportMode mode : {ExportMode::Desktop, ExportMode::SourceCode}) {
        const std::vector<std::string> warnings = build(mode);
        ASSERT_EQ(warnings.size(), 1u);
        EXPECT_NE(warnings[0].find("\"Same_20Name\""), std::string::npos) << warnings[0];
        EXPECT_NE(warnings[0].find("\"com.studio.game\""), std::string::npos) << warnings[0];
    }
    EXPECT_TRUE(build(ExportMode::Web).empty()) << "it has no such folder";
    EXPECT_EQ(compiled(), "Same_20Name");

    // the same one, on purpose
    EXPECT_FALSE(set("../other"));
    ASSERT_TRUE(set("Same_20Name"));
    EXPECT_TRUE(build().empty());
    reload();
    EXPECT_TRUE(build().empty());
    EXPECT_EQ(compiled(), "Same_20Name");
    // another, and back
    project->settings().setSaveFolderId("Same_20Name", true);
    ASSERT_TRUE(set("com.studio.game"));
    EXPECT_TRUE(build().empty());
    EXPECT_EQ(compiled(), "com.studio.game");
    EXPECT_EQ(prebuilt(), "com.studio.game");
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(compiled(), "Same_20Name");
    EXPECT_EQ(build().size(), 1u);
}

// A copy may become another game: it starts without a folder, the original keeps its own
TEST_F(SaveFolderId, SaveProjectAsLeavesTheFolderBehind) {
    build();
    const std::string original = text("project.yaml"), folder = project->settings().getSaveFolderId();
    EXPECT_NE(folder, "");
    jasperengine::test::TempDir other;
    ASSERT_TRUE(project->saveProjectToPath(other.path() / "Copy"));
    EXPECT_EQ(text("project.yaml"), original);
    EXPECT_EQ(project->settings().getSaveFolderId(), "");
    EXPECT_EQ(other.read("Copy/project.yaml").find("saveFolder"), std::string::npos);
    project->settings().getApplicationSettings().identifier = "com.studio.second";
    build();
    EXPECT_EQ(compiled(), "com.studio.second");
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
    // or the one the profile names itself
    profile.overrides["player.saved_data.save_folder"] = "DemoSaves";
    settings = resolveBuildSettings(*project, &profile, warnings, error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(Exporter::desktopDataIdentifier(*settings, project->getName()), "DemoSaves");
    EXPECT_EQ(project->settings().getSaveFolderId(), "com.studio.game");
}

// ---- the name a web game saves under (webSaveFolder)

// Each case: the project, the build, what both build methods use from then on, whatever is renamed
TEST_F(SaveFolderId, AWebGameKeepsTheNameOfItsFirstWebBuild) {
    struct Case { const char* yaml; ExportMode mode; const char* names; };
    const std::vector<std::pair<std::string, std::function<void(Project&)>>> changes = {
        {"nothing", [](Project&) {}},
        {"Save Folder", [](Project& p) { p.settings().setSaveFolderId("com.studio.other"); }},
        {"Save Folder cleared", [](Project& p) { p.settings().setSaveFolderId(""); }},
        {"Player > Identifier", [](Project& p) { p.settings().getApplicationSettings().identifier = "com.publisher.other"; }},
        {"Product Name", [](Project& p) { p.settings().getApplicationSettings().name = "Other"; }},
        {"the project's name", [](Project& p) { p.setName("Other Name"); }},
    };
    for (const Case& c : {Case{"name: Box Quest\n", ExportMode::Player, "Box_Quest<Box_20Quest"}, Case{"name: Box Quest\n", ExportMode::Web, "Box_20Quest<Box_Quest"},
                          Case{"name: Box Quest\napplication:\n  identifier: com.studio.box\n", ExportMode::Player, "Box_Quest<com.studio.box"},
                          Case{"name: Box Quest\napplication:\n  identifier: com.studio.box\n", ExportMode::Web, "com.studio.box<Box_Quest"},
                          // renamed after its first desktop build, which stored the older name
                          Case{"name: Box Quest\nsaveFolder: Crates\n", ExportMode::Web, "Crates<Box_20Quest,Box_Quest"},
                          Case{"name: Box Quest\nsaveFolder: Crates\napplication:\n  identifier: com.studio.box\n", ExportMode::Web, "Crates<com.studio.box,Box_Quest"},
                          Case{"name: Box Quest\nsaveFolder: Crates\n", ExportMode::Player, "Box_Quest<Box_20Quest,Crates"},
                          Case{"name: Quest\n", ExportMode::Player, "Quest<"}}) {
        open(c.yaml);
        EXPECT_EQ(web(c.mode == ExportMode::Web), c.names) << "what this build ships before anything is stored";
        build(c.mode, BuildPlatform::Web);
        const std::string stored = text("project.yaml");
        EXPECT_EQ(stored.rfind(c.yaml, 0), 0u) << stored;
        for (const auto& [what, change] : changes) {
            open(stored);
            change(*project);
            for (const bool compiledBuild : {false, true}) EXPECT_EQ(web(compiledBuild), c.names) << c.yaml << what;
            build(ExportMode::Web, BuildPlatform::Web);
            build(ExportMode::Player, BuildPlatform::Web);
            ASSERT_TRUE(project->saveProjectFile()) << what;
            reload();
            for (const bool compiledBuild : {false, true}) EXPECT_EQ(web(compiledBuild), c.names) << c.yaml << what << ", built, saved and opened again";
        }
    }
}

// Another game of the site may be behind a name that many games have
TEST_F(SaveFolderId, ACommonOlderNameIsNotLookedFor) {
    open("name: My Game\napplication:\n  identifier: com.studio.box\n");
    EXPECT_EQ(web(true), "com.studio.box<");
    EXPECT_EQ(web(false), "My_Game<com.studio.box") << "the game's own name stays, whatever it is";
    open("name: \"\xE5\x86\x92\xE9\x99\xBA\"\n");
    EXPECT_EQ(web(true), "_E5_86_92_E9_99_BA<") << "every prebuilt game named without a Latin letter is \"var\"";
    open("name: Box\nwebSaveFolder: Box\nwebSaveFolderBefore: \"New_Project,../up,Crates,Box\"\n");
    EXPECT_EQ(web(true), "Box<Crates") << "nor one written by hand";
    for (const char* common : {"", "A", "_", "a_20", "New_Project", "New_20Project", "com.yourcompany.project", "JasperEngine", "jasperengine_project", "var"})
        EXPECT_TRUE(Exporter::isCommonSaveName(common)) << common;
    for (const hub::ProjectTemplate& t : hub::templates::all(dir.path() / "no templates")) EXPECT_TRUE(Exporter::isCommonSaveName(t.name)) << t.name;
    for (const char* own : {"Box_Quest", "com.studio.game", "_E5_86_92_E9_99_BA", "Demolition"}) EXPECT_FALSE(Exporter::isCommonSaveName(own)) << own;
}

// A demo that a Build Profile names keeps a name of its own, and never the full game's slots
TEST_F(SaveFolderId, ABuildProfilesWebGameIsAnother) {
    open("name: Box Quest\napplication:\n  identifier: com.studio.box\nwebSaveFolder: com.studio.box\nwebSaveFolderBefore: Box_Quest\n");
    BuildProfile profile;
    profile.name = "Demo";
    profile.identifier = "com.studio.boxdemo";
    std::vector<BuildWarning> warnings;
    std::string error;
    std::shared_ptr<Project> settings = resolveBuildSettings(*project, &profile, warnings, error);
    ASSERT_TRUE(settings) << error;
    EXPECT_EQ(web(true, settings.get()), "com.studio.boxdemo<");
    EXPECT_EQ(web(false, settings.get()), "com.studio.box<Box_Quest") << "a prebuilt web build of a profile has always shared the game's";
}

// What a profile overrides, and the name its compiled web build has always had: the full game's players and the
// demo's each keep their slots. Before the project's first web build and after it, with a stored Save Folder or none
TEST_F(SaveFolderId, ABuildProfilesCompiledWebGameKeepsItsName) {
    struct Case { const char* what; const char* identifier; const char* folder; const char* id; };
    const std::string names = "name: Box Quest\napplication:\n  identifier: com.studio.box\n";
    for (const std::string& yaml : {names, names + "saveFolder: Crates\n", names + "webSaveFolder: Box_Quest\nwebSaveFolderBefore: com.studio.box\n",
                                    names + "saveFolder: Crates\nwebSaveFolder: Crates\nwebSaveFolderBefore: \"com.studio.box,Box_Quest\"\n"}) {
        open(yaml);
        const std::string full = web(true);
        for (const Case& c : {Case{"neither", "", "", ""}, Case{"Save Folder", "", "DemoSaves", "DemoSaves"},
                              Case{"Identifier", "com.studio.boxdemo", "", "com.studio.boxdemo"}, Case{"both", "com.studio.boxdemo", "DemoSaves", "DemoSaves"}}) {
            BuildProfile profile;
            profile.name = "Demo";
            profile.identifier = c.identifier;
            if (*c.folder) profile.overrides["player.saved_data.save_folder"] = c.folder;
            std::vector<BuildWarning> warnings;
            std::string error;
            std::shared_ptr<Project> settings = resolveBuildSettings(*project, &profile, warnings, error);
            ASSERT_TRUE(settings) << error;
            EXPECT_EQ(web(true, settings.get()), *c.id ? std::string(c.id) + "<" : full) << yaml << "the profile overrides: " << c.what;
            EXPECT_EQ(web(false, settings.get()), web(false)) << yaml << "prebuilt, the profile overrides: " << c.what;
        }
    }
}

// game.json names it by what the target is called, as before the project stored a name
TEST_F(SaveFolderId, AProjectWithoutANameSavesUnderTheTargets) {
    // (one loaded without a name is called like its folder)
    project->setName("");
    editor::cook::GameConfigTarget target;
    target.fallbackName = "crate-game";
    EXPECT_EQ(editor::cook::makeGameConfig(*project, target).storageId, toIdentifier("crate-game"));
    project->settings().setWebSaveFolder("Crates", "");
    EXPECT_EQ(editor::cook::makeGameConfig(*project, target).storageId, "Crates");
}

TEST_F(SaveFolderId, OnlyAWebBuildNamesTheWebGameAndACopyStartsWithoutIt) {
    build(ExportMode::Desktop);
    build(ExportMode::Player, BuildPlatform::Android);
    EXPECT_EQ(project->settings().getWebSaveFolder(), "");
    build(ExportMode::Web, BuildPlatform::Web);
    const std::string original = text("project.yaml"), name = project->settings().getWebSaveFolder();
    ASSERT_NE(name, "");
    EXPECT_NE(original.find("\nwebSaveFolder: \"" + name + "\""), std::string::npos) << original;
    jasperengine::test::TempDir other;
    ASSERT_TRUE(project->saveProjectToPath(other.path() / "Copy"));
    EXPECT_EQ(project->settings().getWebSaveFolder() + project->settings().getWebSaveFolderBefore(), "");
    EXPECT_EQ(other.read("Copy/project.yaml").find("webSaveFolder"), std::string::npos);
    EXPECT_EQ(text("project.yaml"), original);
}

TEST_F(SaveFolderId, ABrokenIdIsNotUsed) {
    for (const char* broken : {"../other", "..", "a b", ""}) {
        dir.write("project.yaml", "name: Game\nsaveFolder: \"" + std::string(broken) + "\"\n");
        reload();
        EXPECT_EQ(compiled(), "Game") << broken;
        dir.write("project.yaml", "name: Quest\nwebSaveFolder: \"" + std::string(broken) + "\"\n");
        reload();
        EXPECT_EQ(web(true), "Quest<") << broken;
    }
}

}
