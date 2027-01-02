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
#include "command/type/SaveGameSettingsCmd.h"
#include "cook/GameConfig.h"
#include "hub/TemplateCatalog.h"
#include "player/PlayerConfig.h"
#include "project/ProjectSettings.h"
#include "settings/SettingsRegistry.h"
#include "support/ExporterTestAccess.h"
#include "util/CppIdentifier.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace export_SaveFolderIdTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    const std::string FOLDER_LINE = "saveFolder: \"com.studio.game\"\n";
    const std::string COMPILED_LINE = "compiledGameBuilt: true\n";
    const std::string PROFILE = "Steam";

    class SaveFolderId : public FileOpsProjectTest {
    protected:
        // A build that ends at its first check, the folder it may not write to: what it stores is stored before.
        // A player build says its warnings after that check, so it ends at the next, a graphics API there is not
        // Returns the warnings about the folder
        std::vector<std::string> build(ExportMode mode = ExportMode::Desktop, BuildPlatform platform = hostBuildPlatform()) {
            Exporter exporter;
            return build(exporter, mode, platform);
        }
        std::vector<std::string> build(Exporter& exporter, ExportMode mode, BuildPlatform platform = hostBuildPlatform(), const std::string& profile = "") {
            ExportConfig config;
            config.buildProfile = profile;
            config.mode = mode;
            config.platform = platform;
            config.targetDir = config.destinationDir = mode == ExportMode::Player ? outside.path() / "build" : project->getProjectPath() / "assets";
            if (mode == ExportMode::Player) config.graphicBackend = "none";
            EXPECT_FALSE(exporter.exportProject(project.get(), config));
            std::vector<std::string> warnings;
            reminder.clear();
            for (const BuildWarning& warning : exporter.getResult().warnings) {
                if (warning.code == "W-SAVE-FOLDER-NAME") warnings.push_back(warning.message);
                if (warning.code == "W-SAVE-LOCATION") reminder = warning.message;
            }
            return warnings;
        }
        // A Build Profile for this computer's desktop, whose one setting is its Build Method
        void storeProfile(const std::string& buildMethod) {
            BuildProfile profile;
            profile.name = PROFILE;
            profile.platform = hostBuildPlatform();
            profile.overrides["player.build_method"] = buildMethod;
            ASSERT_TRUE(BuildProfileFile::write(BuildProfileFile::pathOf(project->getProjectPath(), PROFILE), profile).ok());
        }
        jasperengine::test::TempDir outside;
        std::string reminder;   // the last build's W-SAVE-LOCATION
        // As set_project_settings and the window do
        bool set(const std::string& folder, const char* key = "save_folder") {
            SettingsContext context;
            context.projectPtr = project.get();
            std::string error;
            return SettingsRegistry::get().find(std::string("player.saved_data.") + key)->set(context, mcp::Json(folder), true, error);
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

// A build writes its own values: not the project's unsaved changes, nor the file's comments and line ends
TEST_F(SaveFolderId, ABuildWritesItsOwnValuesAlone) {
    struct Case { std::string before, after; };
    const std::string head = "# mine\nname: Game\napplication:\n  identifier: com.studio.game\n";
    for (const Case& c : {Case{head, head + FOLDER_LINE + COMPILED_LINE},
                          Case{"saveGame:\n    backups: 3   # few\n" + head + "saveGameNotes: x", "saveGame:\n    backups: 3   # few\n" + head + "saveGameNotes: x\n" + FOLDER_LINE + COMPILED_LINE},
                          Case{"{name: Game, application: {identifier: com.studio.game}}\n", "{name: Game, application: {identifier: com.studio.game}}\n"}}) {
        dir.write("project.yaml", c.before);
        reload();
        project->settings().setSaveGameSettings({.backups = 5});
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
    EXPECT_EQ(text("project.yaml"), before + "saveFolder: \"Same_20Name\"\nsaveFolderFromName: true\n" + COMPILED_LINE);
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
    EXPECT_EQ(text("project.yaml"), before + "saveFolder: \"Same_20Name\"\nsaveFolderFromName: true\n" + COMPILED_LINE);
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
        EXPECT_EQ(stored.find("compiledGameBuilt"), std::string::npos) << "only a desktop build says that\n" << stored;
        EXPECT_EQ(reminder, "") << "nor does Save Location matter to a web game";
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

// A project made now: a name no other has from the start, and with it a place of its own on the site
TEST_F(SaveFolderId, AProjectMadeNowHasAPlaceOfItsOwnOnTheWeb) {
    EXPECT_EQ(project->settings().getWebSaveFolder(), "") << "one that is opened";
    jasperengine::test::TempDir other;
    std::set<std::string> names;
    // (the last has no Latin letter, and a prebuilt build of a project from before would be "var")
    for (const std::string& name : {std::string("Box Quest"), std::string("Box Quest"), std::string("\xE5\x86\x92\xE9\x99\xBA")}) {
        const std::string folder = "made" + std::to_string(names.size());
        closeProject(*project);
        project = std::make_unique<Project>();
        project->setSkipProjectLock(true);
        std::string error;
        ASSERT_TRUE(project->createProjectAt(other.path() / folder, name, &error)) << error;
        const std::string place = project->settings().getWebSaveFolder(), yaml = other.read(folder + "/project.yaml");
        EXPECT_TRUE(isWebOwnPlace(place) && isSaveFolderId(place)) << place;
        EXPECT_EQ(place.size(), (toIdentifier(name) + "-01234567._web").size()) << place;
        EXPECT_EQ(place.rfind(toIdentifier(name) + "-", 0), 0u) << place;
        EXPECT_NE(yaml.find("\nwebSaveFolder: " + place + "\n"), std::string::npos) << yaml;
        names.insert(place);

        // no build and no new name changes it
        project->setName("Other Name");
        project->settings().getApplicationSettings().identifier = "com.studio.other";
        for (const ExportMode mode : {ExportMode::Player, ExportMode::Web}) build(mode, BuildPlatform::Web);
        for (const bool compiledBuild : {false, true}) EXPECT_EQ(web(compiledBuild), place + "<");

        // a demo has a place of its own too
        BuildProfile profile;
        profile.name = "Demo";
        profile.identifier = "com.studio.demo";
        std::vector<BuildWarning> warnings;
        std::shared_ptr<Project> settings = resolveBuildSettings(*project, &profile, warnings, error);
        ASSERT_TRUE(settings) << error;
        EXPECT_EQ(web(true, settings.get()), "com.studio.demo._web<");
        EXPECT_EQ(web(false, settings.get()), place + "<");

        // and a copy is another game
        ASSERT_TRUE(project->saveProjectToPath(other.path() / (folder + "copy")));
        const std::string copy = project->settings().getWebSaveFolder();
        EXPECT_TRUE(isWebOwnPlace(copy)) << copy;
        EXPECT_TRUE(names.insert(copy).second) << copy;
        EXPECT_NE(other.read(folder + "copy/project.yaml").find("\nwebSaveFolder: " + copy + "\n"), std::string::npos);
    }
    EXPECT_EQ(names.size(), 6u);
}

// Save Location: a project from before it stays where it is and hears about it at each desktop build, whatever the
// method; the choice is one undo step and reaches the game
TEST_F(SaveFolderId, SaveLocationIsRemindedOfUntilItIsChosen) {
    const auto location = [&]() {
        editor::cook::GameConfigTarget target;
        target.fallbackName = "game";
        const auto game = editor::cook::makeGameConfig(*project, target).toJson();
        player::PlayerConfig read;
        std::string error;
        EXPECT_TRUE(player::PlayerConfig::fromJson(game, read, error)) << error;
        EXPECT_EQ(game.at("userData").contains("location"), !read.saveLocation.empty()) << "not chosen: the game.json of before the setting";
        return read.saveLocation;
    };
    for (const char* method : {"prebuilt", "compile", "auto"}) {
        project->settings().setBuildMethod(method);
        for (int time = 0; time < 2; time++) {
            build();
            EXPECT_NE(reminder, "") << method;
        }
    }
    build(ExportMode::Player, BuildPlatform::Android);
    EXPECT_EQ(reminder, "");
    build(ExportMode::Web);
    EXPECT_EQ(reminder, "");

    EXPECT_EQ(location(), "");
    EXPECT_FALSE(set("game_folder", "save_location"));
    ASSERT_TRUE(set("user_folder", "save_location"));
    EXPECT_EQ(location(), "user");
    ASSERT_TRUE(history().undo());
    EXPECT_EQ(location(), "");
    ASSERT_TRUE(history().redo());
    build();
    EXPECT_EQ(reminder, "");
    ASSERT_TRUE(project->saveProjectFile());
    EXPECT_NE(text("project.yaml").find("\nsaveLocation: user_folder"), std::string::npos) << "at the root, where an older editor's save keeps it";
    reload();
    EXPECT_EQ(location(), "user");
    build();
    EXPECT_EQ(reminder, "");
    ASSERT_TRUE(set("not_chosen", "save_location"));
    ASSERT_TRUE(project->saveProjectFile());
    reload();
    EXPECT_EQ(location(), "") << "the file does not bring it back";
}

TEST_F(SaveFolderId, AProjectMadeNowUsesTheUserFolder) {
    EXPECT_EQ(project->settings().getSaveGameSettings().location, SaveLocation::NotChosen) << "one that is opened";
    jasperengine::test::TempDir other;
    Project made;
    made.setSkipProjectLock(true);
    std::string error;
    ASSERT_TRUE(made.createProjectAt(other.path() / "New", "New", &error)) << error;
    EXPECT_EQ(made.settings().getSaveGameSettings().location, SaveLocation::UserFolder);
    EXPECT_NE(other.read("New/project.yaml").find("\nsaveLocation: user_folder"), std::string::npos) << other.read("New/project.yaml");
    closeProject(made);
}

// The build that compiles first says so in project.yaml, in the one write that stores the folder when that is due
// too, so that a prebuilt build can say whose saves it hides. No later build writes the file again
TEST_F(SaveFolderId, APrebuiltBuildAfterACompiledOneSaysWhoseSavesItHides) {
    const std::string head = "name: Game\napplication:\n  identifier: com.studio.game\n";
    const auto open = [&](const std::string& yaml) {
        dir.write("project.yaml", yaml);
        reload();
    };
    const auto method = [&](const char* name) { project->settings().setBuildMethod(name); };
    open(head);
    method("prebuilt");
    build(ExportMode::Player);
    EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE);
    const std::string general = reminder;
    EXPECT_NE(general, "");
    EXPECT_EQ(general.find("compiled builds, which"), std::string::npos) << general;
    method("compile");
    build(ExportMode::Player);
    EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE + COMPILED_LINE) << "a folder stored before";
    EXPECT_EQ(reminder, general);

    open(head);
    method("compile");
    build(ExportMode::Player);
    const std::string both = head + FOLDER_LINE + COMPILED_LINE;
    EXPECT_EQ(text("project.yaml"), both);
    // compared as counts: gtest printing a time_point needs std::format, missing at the macOS deployment target
    const auto writtenAt = [&] {
        return static_cast<long long>(std::filesystem::last_write_time(dir.path() / "project.yaml").time_since_epoch().count());
    };
    const long long written = writtenAt();
    build(ExportMode::Player);
    reload();
    method("prebuilt");
    build(ExportMode::Player);
    EXPECT_NE(reminder.find("compiled builds, which"), std::string::npos) << reminder;
    EXPECT_EQ(writtenAt(), written);
    // a save of the project keeps it, a copy starts without it
    ASSERT_TRUE(project->saveProjectFile());
    EXPECT_NE(text("project.yaml").find("compiledGameBuilt: true"), std::string::npos);
    jasperengine::test::TempDir other;
    ASSERT_TRUE(project->saveProjectToPath(other.path() / "Copy"));
    EXPECT_EQ(other.read("Copy/project.yaml").find("compiledGameBuilt"), std::string::npos);
    build(ExportMode::Player);
    EXPECT_EQ(reminder, general);
}

// Whether a build compiles is what its own settings say: a Build Profile's Build Method, not the open project's. The
// folder the build stores reaches the profile's settings, which are made from the project's
TEST_F(SaveFolderId, ABuildProfilesBuildMethodSaysWhetherACompiledGameWasBuilt) {
    const std::string head = "name: Game\napplication:\n  identifier: com.studio.game\n";
    const std::string ownFile = "ProjectBuild.cmake";   // what makes Auto compile
    struct Case { const char* project; const char* profile; bool nativeCode, compiled; };
    for (const Case& c : {Case{"prebuilt", "compile", false, true}, Case{"compile", "prebuilt", false, false}, Case{"auto", "compile", false, true},
                          Case{"auto", "prebuilt", true, false}, Case{"prebuilt", "auto", true, true}, Case{"compile", "auto", false, false},
                          Case{"prebuilt", "", false, false}, Case{"compile", "", false, true}, Case{"auto", "", true, true}}) {
        SCOPED_TRACE(std::string("project ") + c.project + ", profile " + (*c.profile ? c.profile : "none") + (c.nativeCode ? ", native code" : ""));
        open(head);
        std::filesystem::remove(dir.path() / ownFile);
        if (c.nativeCode) dir.write(ownFile, "# the game's own\n");
        project->settings().setBuildMethod(c.project);
        if (*c.profile) storeProfile(c.profile);
        Exporter exporter;
        build(exporter, ExportMode::Player, hostBuildPlatform(), *c.profile ? PROFILE : "");
        EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE + (c.compiled ? COMPILED_LINE : ""));
        const Project* settings = ExporterTestAccess::buildSettings(exporter);
        ASSERT_NE(settings, nullptr);
        EXPECT_EQ(settings != project.get(), *c.profile != 0);
        EXPECT_EQ(settings->settings().getSaveFolderId(), "com.studio.game");
    }
}

// The next build of one Exporter asks its own settings, and a build that could not read its profile leaves none
TEST_F(SaveFolderId, ABuildAfterAProfilesReadsItsOwnSettings) {
    const std::string head = "name: Game\napplication:\n  identifier: com.studio.game\n";
    open(head);
    storeProfile("prebuilt");
    project->settings().setBuildMethod("compile");
    Exporter exporter;
    build(exporter, ExportMode::Player, hostBuildPlatform(), PROFILE);
    EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE);
    EXPECT_NE(ExporterTestAccess::buildSettings(exporter), project.get());
    build(exporter, ExportMode::Player);
    EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE + COMPILED_LINE);
    EXPECT_EQ(ExporterTestAccess::buildSettings(exporter), project.get());

    open(head);
    project->settings().setBuildMethod("prebuilt");
    storeProfile("compile");
    build(exporter, ExportMode::Player, hostBuildPlatform(), "Missing");
    EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE) << "no build was made";
    build(exporter, ExportMode::Player, hostBuildPlatform(), PROFILE);
    EXPECT_EQ(text("project.yaml"), head + FOLDER_LINE + COMPILED_LINE);
}

// No build fails, nor says it twice, when that cannot be written: the reminder is the general one then
TEST_F(SaveFolderId, AFileThatCannotSayItLeavesTheGeneralReminder) {
    const std::string flow = "{name: Game, saveFolder: com.studio.game}\n";
    dir.write("project.yaml", flow);
    reload();
    project->settings().setBuildMethod("compile");
    build(ExportMode::Player);
    EXPECT_EQ(text("project.yaml"), flow);
    EXPECT_NE(reminder, "");
    // User Folder chosen: nothing is left to say, so nothing is stored
    dir.write("project.yaml", "name: Game\nsaveLocation: user_folder\n" + FOLDER_LINE);
    reload();
    const std::string chosen = text("project.yaml");
    project->settings().setBuildMethod("compile");
    build(ExportMode::Player);
    EXPECT_EQ(text("project.yaml"), chosen);
}

// The other two rows of Player > Saved Data: a value back at its default is not written, and the one the file had
// does not come back in its place
TEST_F(SaveFolderId, SavedDataBackAtItsDefaultStaysThere) {
    const SaveGameSettings defaults;
    struct Case { std::string lines; SaveGameSettings stored; };
    for (const Case& c : {Case{"  backups: 5\n", {.backups = 5}}, Case{"  maxSlotMiB: 16\n", {.maxSlotMiB = 16}},
                          Case{"  backups: 5\n  maxSlotMiB: 16\n", {.backups = 5, .maxSlotMiB = 16}}}) {
        dir.write("project.yaml", "name: Game\nsaveGame:\n" + c.lines);
        reload();
        ASSERT_TRUE(project->settings().getSaveGameSettings() == c.stored) << c.lines;
        ASSERT_TRUE(project->saveProjectFile());
        reload();
        EXPECT_TRUE(project->settings().getSaveGameSettings() == c.stored) << "a save keeps\n" << c.lines;
        project->settings().setSaveGameSettings(defaults);
        ASSERT_TRUE(project->saveProjectFile());
        reload();
        EXPECT_TRUE(project->settings().getSaveGameSettings() == defaults) << "back in the file:\n" << text("project.yaml");
    }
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
