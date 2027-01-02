// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The undoable revert (docs/specs/S29-version-control.md R11, AC10): tools/fixtures/prefab-runtime
// committed to a temp repository, a texture with its .meta and the open scene changed (the scene
// dirty too), reverted, undone, redone.

#include "VcsTestSupport.h"

#include "Project.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/EntityNameCmd.h"
#include "command/type/RevertFilesCmd.h"
#include "export/ExportFiles.h"
#include "io/AtomicFile.h"
#include "vcs/VcsEditorOps.h"
#include "util/AssetDatabase.h"
#include "util/FileUtils.h"

namespace RevertFilesCmdTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    class RevertFilesTest : public ::testing::Test {
    protected:
        VcsSandbox box;
        fs::path dir;
        std::unique_ptr<Project> project;
        std::function<bool(std::string&)> beforeMutation = CommandHistory::beforeMutation;

        void SetUp() override {
            dir = box.path("game");
            fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", dir, fs::copy_options::recursive);
            writeFile(dir / "assets/hero.png", "png at HEAD");
            writeFile(dir / "assets/hero.png.meta", "guid: 0123456789abcdef0123456789abcdef\n");
            box.gitOk(dir, {"init", "-q"});
            writeFile(dir / ".gitignore", ".jasperengine/\n");
            box.gitOk(dir, {"add", "-A"});
            box.gitOk(dir, {"commit", "-q", "-m", "initial"});
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir, false));
            project->getVcs().open(dir, project->getProjectInternalPath() / "vcs", box.settings(), false);
            ASSERT_TRUE(pumpUntil(project->getVcs(), [this]() { return project->getVcs().snapshot() != nullptr; }));
        }

        void TearDown() override {
            io::setAtomicFileFaultInjector({});
            CommandHistory::beforeMutation = beforeMutation;
            close();
        }

        void close() {
            if (project) {
                for (SceneProject& scene : project->getScenes()) CommandHandle::remove(scene.id);
                project->releaseScenes();
            }
            project.reset();
            CommandHistory::flushReleased();
        }

        // Two files with an edit each; git reverts them in this order
        const std::string first = "assets/a.txt", second = "assets/b.txt";
        void editTwoFiles() {
            for (const std::string& file : {first, second}) writeFile(dir / file, "HEAD of " + file);
            box.gitOk(dir, {"add", "-A"});
            box.gitOk(dir, {"commit", "-q", "-m", "two files"});
            for (const std::string& file : {first, second}) writeFile(dir / file, edit(file));
            ASSERT_TRUE(refreshed(project->getVcs()));
        }
        static std::string edit(const std::string& file) { return "the user's edit of " + file; }

#ifndef _WIN32
        // HEAD has a link for the first file, the user an edited file
        void commitLinkAndEdit(const std::string& target) {
            fs::create_symlink(target, dir / first);
            box.gitOk(dir, {"add", "-A"});
            box.gitOk(dir, {"commit", "-q", "-m", "a link"});
            fs::remove(dir / first);
            writeFile(dir / first, edit(first));
            ASSERT_TRUE(refreshed(project->getVcs()));
        }
#endif

        // git's checkout of the second file dies, as it does on one another program holds: the first is reverted by then
        void breakSecondRevert() {
            writeFile(dir / ".git/info/attributes", second + " filter=broken\n");
            box.gitOk(dir, {"config", "filter.broken.clean", "cat"});
            box.gitOk(dir, {"config", "filter.broken.smudge", "false"});
            box.gitOk(dir, {"config", "filter.broken.required", "true"});
        }

        // The editor's writes of one file fail, as on a locked one
        void lock(const std::string& file) {
            io::setAtomicFileFaultInjector([locked = (dir / file).parent_path(), name = fs::path(file).filename().string()](std::string_view step, const fs::path& path) {
                const bool its = path.parent_path() == locked && path.filename().string().find(name) != std::string::npos;
                return step == "open" && its ? std::make_error_code(std::errc::permission_denied) : std::error_code();
            });
        }

        VcsResult revert(const std::vector<std::string>& names) {
            std::vector<fs::path> files;
            for (const std::string& name : names) files.push_back(dir / name);
            return await(project->getVcs(), [&](VcsService::Done done) {
                revertFiles(*project, files, [done](const VcsResult& result, const std::string&) { done(result); });
            });
        }

        // The copies with these bytes among the backups
        std::vector<fs::path> copiesOf(const std::string& bytes) const {
            std::vector<fs::path> copies;
            std::error_code ec;
            for (fs::recursive_directory_iterator it(dir / ".jasperengine/vcs-backup", ec), end; !ec && it != end; it.increment(ec)) {
                if (it->is_regular_file() && readFile(it->path()) == bytes) copies.push_back(it->path());
            }
            return copies;
        }

        // `text` names the file and the folder whose copy of it holds the edit, after a close of the project too
        void expectKeptAndTold(const std::string& file, const std::string& text) {
            EXPECT_NE(text.find(file), std::string::npos) << text;
            for (const char* when : {"before the close", "after the close"}) {
                const std::vector<fs::path> copies = copiesOf(edit(file));
                ASSERT_EQ(copies.size(), 1u) << when << ": the only copy of the edit is gone";
                const fs::path folder = fs::path(copies[0].string().substr(0, copies[0].string().size() - file.size() - 1));
                EXPECT_EQ(folder / file, copies[0]) << "found by the file's own path";
                // (with the system's own separators, whatever the project's path has)
                EXPECT_NE(text.find(FileUtils::pathToShownUtf8(folder) + ":"), std::string::npos) << text;
                close();
            }
        }

        SceneProject* mainScene() {
            for (SceneProject& scene : project->getScenes()) {
                if (scene.filepath.filename() == "Main Scene.scene") return &scene;
            }
            return nullptr;
        }
    };

}

TEST_F(RevertFilesTest, UndoRedo) {
    VcsService& service = project->getVcs();
    // what HEAD holds (the project's load already wrote its asset identity into the files)
    const std::string headScene = box.gitOk(dir, {"show", "HEAD:Main Scene.scene"});
    const std::string headPng = box.gitOk(dir, {"show", "HEAD:assets/hero.png"});
    const std::string headMeta = box.gitOk(dir, {"show", "HEAD:assets/hero.png.meta"});

    // the scene open and saved with a change, then changed again without a save
    SceneProject* scene = mainScene();
    ASSERT_NE(scene, nullptr);
    if (!scene->scene) {
        project->loadScene(scene->filepath, true, false, true);
        scene = mainScene();
    }
    ASSERT_NE(scene->scene, nullptr);
    const uint32_t sceneId = scene->id;
    Entity game = NULL_ENTITY;
    for (Entity entity : scene->entities) {
        if (scene->scene->getEntityName(entity) == "Game") game = entity;
    }
    ASSERT_NE(game, NULL_ENTITY);
    ASSERT_TRUE(CommandHandle::get(sceneId)->addCommand(new EntityNameCmd(project.get(), sceneId, game, "Saved Name")));
    std::string error;
    ASSERT_TRUE(project->saveSceneNow(sceneId, {}, &error)) << error;
    ASSERT_TRUE(CommandHandle::get(sceneId)->addCommand(new EntityNameCmd(project.get(), sceneId, game, "Unsaved Name")));
    ASSERT_TRUE(mainScene()->isModified);
    const std::string modifiedScene = readFile(dir / "Main Scene.scene");
    ASSERT_NE(modifiedScene, headScene);
    writeFile(dir / "assets/hero.png", "png edited");
    writeFile(dir / "assets/hero.png.meta", "guid: 0123456789abcdef0123456789abcdef\nimport: {compression: high}\n");
    ASSERT_TRUE(refreshed(service));

    // R11: an open dirty document is named before the revert (the UI asks; auto-accepted here)
    const std::vector<fs::path> files = {dir / "assets/hero.png", dir / "Main Scene.scene"};
    EXPECT_EQ(dirtyDocumentsAmong(*project, files), std::vector<std::string>{"Main Scene"});
    std::string undoName;
    const VcsResult reverted = await(service, [&](VcsService::Done done) {
        revertFiles(*project, files, [done, &undoName](const VcsResult& result, const std::string& name) {
            undoName = name;
            done(result);
        });
    });
    ASSERT_TRUE(reverted.ok) << reverted.message;
    EXPECT_EQ(undoName, "Revert 2 files");
    EXPECT_EQ(readFile(dir / "assets/hero.png"), headPng);
    EXPECT_EQ(readFile(dir / "assets/hero.png.meta"), headMeta);
    EXPECT_EQ(readFile(dir / "Main Scene.scene"), headScene);
    // the scene read its file again: neither name, nothing unsaved
    scene = mainScene();
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(scene->scene, nullptr);
    EXPECT_FALSE(scene->isModified);
    EXPECT_EQ(scene->scene->getEntityName(game), "Game");
    const CommandHistory* history = project->getProjectCommandHistory();
    ASSERT_NE(history->top(), nullptr);
    EXPECT_EQ(history->top()->name(), "Revert 2 files");
    const auto* command = dynamic_cast<const RevertFilesCmd*>(history->top()->cmd.get());
    ASSERT_NE(command, nullptr);
    const fs::path backup = command->getBackupDir();
    EXPECT_TRUE(fs::exists(backup));

    // undo: the changed files come back byte for byte; redo: HEAD again
    ASSERT_TRUE(project->getProjectCommandHistory()->undo());
    EXPECT_EQ(readFile(dir / "assets/hero.png"), "png edited");
    EXPECT_EQ(readFile(dir / "assets/hero.png.meta"), "guid: 0123456789abcdef0123456789abcdef\nimport: {compression: high}\n");
    EXPECT_EQ(readFile(dir / "Main Scene.scene"), modifiedScene);
    EXPECT_EQ(mainScene()->scene->getEntityName(game), "Saved Name");
    ASSERT_TRUE(project->getProjectCommandHistory()->redo());
    EXPECT_EQ(readFile(dir / "assets/hero.png"), headPng);
    EXPECT_EQ(readFile(dir / "assets/hero.png.meta"), headMeta);
    EXPECT_EQ(readFile(dir / "Main Scene.scene"), headScene);

    // the GUID the editor writes into HEAD's scene is not another program's change
    project->getAssetDatabase().refresh();
    ASSERT_NE(readFile(dir / "Main Scene.scene"), headScene);
    ASSERT_TRUE(project->getProjectCommandHistory()->undo()) << project->getProjectCommandHistory()->lastRefusal();
    EXPECT_EQ(readFile(dir / "Main Scene.scene"), modifiedScene);
    ASSERT_TRUE(project->getProjectCommandHistory()->redo()) << project->getProjectCommandHistory()->lastRefusal();

    // an undo leaves what another program wrote since (#1640)
    writeFile(dir / "assets/hero.png", "png of another program");
    const std::vector<StepFile> listed = history->top()->cmd->stepFiles(true);
    ASSERT_EQ(listed.size(), 1u) << "only the changed one, and none of the copies in memory";
    EXPECT_TRUE(listed[0].changed && !listed[0].left && !listed[0].next);
    EXPECT_FALSE(project->getProjectCommandHistory()->undo());
    EXPECT_NE(project->getProjectCommandHistory()->lastRefusal().find("\"assets/hero.png\""), std::string::npos)
        << project->getProjectCommandHistory()->lastRefusal();
    EXPECT_EQ(readFile(dir / "assets/hero.png"), "png of another program");
    EXPECT_EQ(readFile(dir / "Main Scene.scene"), headScene);

    // Check eviction before the project-wide cleanup can hide a leaked command backup.
    project->getProjectCommandHistory()->clear();
    CommandHistory::flushReleased();
    EXPECT_FALSE(fs::exists(backup));

    // Closing also removes what a crash left of a revert that was a step, and the folder with the last one
    const fs::path backupRoot = project->getVcsBackupDir();
    writeFile(backup / "before/assets/hero.png", "png edited");
    writeFile(backup / "settled", "");
    close();
    EXPECT_FALSE(fs::exists(backup));
    EXPECT_FALSE(fs::exists(backupRoot));
}

// A revert that fails on one file, after it did others, leaves every file as it was
TEST_F(RevertFilesTest, ARevertThatFailsHalfWayPutsTheFilesBack) {
    editTwoFiles();
    breakSecondRevert();
    const size_t steps = project->getProjectCommandHistory()->entries().size();
    const VcsResult result = revert({first, second});
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(readFile(dir / first), edit(first));
    EXPECT_EQ(readFile(dir / second), edit(second));
    EXPECT_NE(result.message.find("The files it had reverted were put back."), std::string::npos) << result.message;
    EXPECT_EQ(project->getProjectCommandHistory()->entries().size(), steps);
    EXPECT_TRUE(copiesOf(edit(first)).empty()) << "every file holds its bytes: no copy is needed";
}

TEST_F(RevertFilesTest, AFileThatCannotBePutBackIsKeptAndTold) {
    editTwoFiles();
    breakSecondRevert();
    lock(first);
    const VcsResult result = revert({first, second});
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(readFile(dir / first), "HEAD of " + first) << "the case: reverted, and not put back";
    EXPECT_EQ(readFile(dir / second), edit(second));
    EXPECT_EQ(result.message.find("could not be put back: " + second), std::string::npos) << result.message;
    expectKeptAndTold(first, result.message);
}

TEST_F(RevertFilesTest, ASubversionRevertThatFailsHalfWayPutsTheFilesBack) {
    ASSERT_FALSE(box.svn.empty()) << "svn is in the build image";
    project->getVcs().close();
    fs::remove_all(dir / ".git");
    const fs::path repo = box.path("repo");
    ASSERT_TRUE(box.run(box.svnadmin, box.dir.path(), {"create", repo.string()}).ok());
    box.svnOk(box.dir.path(), {"checkout", "-q", "file://" + std::string(repo.generic_string()[0] == '/' ? "" : "/") + repo.generic_string(), dir.string()});
    for (const std::string& file : {first, second}) writeFile(dir / file, "HEAD of " + file);
    box.svnOk(dir, {"add", "-q", "--parents", first, second});
    box.svnOk(dir, {"commit", "-q", "-m", "two files"});
    for (const std::string& file : {first, second}) writeFile(dir / file, edit(file));
    project->getVcs().open(dir, project->getProjectInternalPath() / "vcs", box.settings(), false);
    ASSERT_TRUE(pumpUntil(project->getVcs(), [this]() { return project->getVcs().snapshot() != nullptr; }));
    ASSERT_EQ(project->getVcs().caps().provider, "svn");
    // svn has nothing to give the second file back from
    size_t removed = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir / ".svn/pristine")) {
        if (entry.is_regular_file() && readFile(entry.path()) == "HEAD of " + second) removed += fs::remove(entry.path());
    }
    ASSERT_EQ(removed, 1u);
    const VcsResult result = revert({first, second});
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(readFile(dir / first), edit(first));
    EXPECT_EQ(readFile(dir / second), edit(second));
    EXPECT_NE(result.message.find("The files it had reverted were put back."), std::string::npos) << result.message;
}

// The history counts a failed undo as done: the next step drops it, and its copies may not go with it
TEST_F(RevertFilesTest, AnUndoThatFailsKeepsTheFileOnceItsStepIsGone) {
    editTwoFiles();
    ASSERT_TRUE(revert({first, second}).ok);
    CommandHistory* history = project->getProjectCommandHistory();
    lock(first);
    ASSERT_TRUE(history->undo());
    const std::string problem = history->lastUndoProblem();
    EXPECT_EQ(readFile(dir / first), "HEAD of " + first);
    EXPECT_EQ(readFile(dir / second), edit(second)) << "the others come back";
    io::setAtomicFileFaultInjector({});

    history->freeRedo();   // as the next step does
    CommandHistory::flushReleased();
    ASSERT_EQ(history->nextRedo(), nullptr);
    expectKeptAndTold(first, problem);
}

TEST_F(RevertFilesTest, RedoThenUndoTriesAFailedUndoAgain) {
    editTwoFiles();
    ASSERT_TRUE(revert({first, second}).ok);
    CommandHistory* history = project->getProjectCommandHistory();
    lock(first);
    ASSERT_TRUE(history->undo());
    EXPECT_FALSE(history->lastUndoProblem().empty());
    io::setAtomicFileFaultInjector({});
    ASSERT_TRUE(history->redo()) << history->lastRefusal();
    ASSERT_TRUE(history->undo()) << history->lastRefusal();
    EXPECT_TRUE(history->lastUndoProblem().empty()) << history->lastUndoProblem();
    EXPECT_EQ(readFile(dir / first), edit(first));
    EXPECT_EQ(readFile(dir / second), edit(second));
    history->freeRedo();
    CommandHistory::flushReleased();
    EXPECT_TRUE(copiesOf(edit(first)).empty()) << "verified back: the copies go with the step";
}

// Its copy's path is longer than Windows' MAX_PATH where the file's own is not (only there can this fail)
TEST_F(RevertFilesTest, AFileDeepInTheProjectHasItsCopies) {
    // 225 characters: a temporary file beside it still fits (.<name>.<pid>-<n>.je-tmp), and the copy's path
    // is at least 50 longer (.jasperengine/vcs-backup/<time>-<pid>-<n>/before)
    constexpr size_t LENGTH = 225;
    std::string deep = "assets/";
    while ((dir / deep).native().size() < 200) deep += "a-deep-folder/";
    ASSERT_LT((dir / deep).native().size() + 4, LENGTH) << "the temp folder's own path is too long for this case";
    deep += std::string(LENGTH - 4 - (dir / deep).native().size(), 'a') + ".txt";
    ASSERT_EQ((dir / deep).native().size(), LENGTH);
    writeFile(dir / deep, "HEAD of it");
    box.gitOk(dir, {"add", "-A"});
    box.gitOk(dir, {"commit", "-q", "-m", "a deep file"});
    writeFile(dir / deep, edit(deep));
    ASSERT_TRUE(refreshed(project->getVcs()));
    const VcsResult result = revert({deep});
    ASSERT_TRUE(result.ok) << result.message;
    CommandHistory* history = project->getProjectCommandHistory();
    const fs::path backup = dynamic_cast<const RevertFilesCmd*>(history->top()->cmd.get())->getBackupDir();
    EXPECT_GE((backup / "before" / deep).native().size(), 260u);
    EXPECT_EQ(readFile(exportfiles::longPath(backup / "before" / deep)), edit(deep));
    EXPECT_TRUE(history->top()->cmd->stepFiles(true).empty());
    ASSERT_TRUE(history->undo()) << history->lastRefusal();
    EXPECT_EQ(readFile(dir / deep), edit(deep));
    ASSERT_TRUE(history->redo()) << history->lastRefusal();
    EXPECT_EQ(readFile(dir / deep), "HEAD of it");
    history->clear();
    CommandHistory::flushReleased();
    EXPECT_FALSE(fs::exists(exportfiles::longPath(backup)));
}

TEST_F(RevertFilesTest, ARedoThatFailsIsNotTaken) {
    editTwoFiles();
    ASSERT_TRUE(revert({first, second}).ok);
    CommandHistory* history = project->getProjectCommandHistory();
    ASSERT_TRUE(history->undo());
    lock(second);
    EXPECT_FALSE(history->redo());
    EXPECT_NE(history->lastRefusal().find(second), std::string::npos) << history->lastRefusal();
    EXPECT_EQ(readFile(dir / first), edit(first));
    EXPECT_EQ(readFile(dir / second), edit(second));
}

TEST_F(RevertFilesTest, ARevertWithoutAnUndoStepSaysWhereTheFilesAre) {
    editTwoFiles();
    CommandHistory::beforeMutation = [](std::string& why) {
        why = "a scene is saving";
        return false;
    };
    const VcsResult result = revert({first});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.message.find("The files are reverted, but without an undo step: a scene is saving."), std::string::npos) << result.message;
    EXPECT_EQ(readFile(dir / first), "HEAD of " + first);
    expectKeptAndTold(first, result.message);
}

#ifndef _WIN32
// The copies redo needs cannot be made: HEAD has a link where the user has a file. One to nothing, as a link into
// a folder that is not in the repository, is there too
TEST_F(RevertFilesTest, ARevertWhoseResultCannotBeCopiedSaysWhereTheFilesAre) {
    commitLinkAndEdit("assets");
    ASSERT_FALSE(fs::exists(dir / "assets/assets"));
    const VcsResult result = revert({first});
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(fs::is_symlink(dir / first)) << "the case: reverted";
    EXPECT_NE(result.message.find("The files are reverted, but without an undo step: could not back up"), std::string::npos) << result.message;
    expectKeptAndTold(first, result.message);
}

// ... and an undo step would write the edit through this one, into the other file
TEST_F(RevertFilesTest, ARevertToALinkToAFileSaysWhereTheFilesAre) {
    writeFile(dir / second, "another file");
    commitLinkAndEdit("b.txt");
    const VcsResult result = revert({first});
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(fs::is_symlink(dir / first)) << "the case: reverted";
    EXPECT_NE(result.message.find("The files are reverted, but without an undo step: could not back up"), std::string::npos) << result.message;
    EXPECT_EQ(readFile(dir / second), "another file");
    expectKeptAndTold(first, result.message);
}

TEST_F(RevertFilesTest, ARevertThatFailsPutsAFileBackInPlaceOfALink) {
    const fs::path other = dir / "assets/c.txt";
    writeFile(other, "another file");
    writeFile(dir / second, "HEAD of " + second);
    commitLinkAndEdit("c.txt");
    writeFile(dir / second, edit(second));
    ASSERT_TRUE(refreshed(project->getVcs()));
    breakSecondRevert();
    const VcsResult result = revert({first, second});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.message.find("The files it had reverted were put back."), std::string::npos) << result.message;
    EXPECT_FALSE(fs::is_symlink(dir / first));
    EXPECT_EQ(readFile(dir / first), edit(first));
    EXPECT_EQ(readFile(dir / second), edit(second));
    EXPECT_EQ(readFile(other), "another file") << "written through the link";
}

// A link put in place of a reverted file is changed by another program, also one that reads as the file did
TEST_F(RevertFilesTest, ALinkPutThereSinceStopsUndoAndRedo) {
    editTwoFiles();
    ASSERT_TRUE(revert({first}).ok);
    CommandHistory* history = project->getProjectCommandHistory();
    const fs::path file = dir / first;
    fs::create_directory(dir / "assets/folder");
    const auto expectRefused = [&](const std::string& bytes, const std::function<bool()>& step) {
        writeFile(dir / "assets/c.txt", bytes);
        for (const char* target : {"nothing", "folder", "c.txt"}) {
            fs::remove(file);
            fs::create_symlink(target, file);
            EXPECT_FALSE(step()) << target;
            EXPECT_NE(history->lastRefusal().find(first), std::string::npos) << target << ": " << history->lastRefusal();
            EXPECT_TRUE(fs::is_symlink(file) && fs::read_symlink(file) == target) << target << ": the link is gone";
        }
        fs::remove(file);
        writeFile(file, bytes);
        EXPECT_TRUE(step()) << history->lastRefusal();
    };
    expectRefused("HEAD of " + first, [&]() { return history->undo(); });
    EXPECT_EQ(readFile(file), edit(first));
    expectRefused(edit(first), [&]() { return history->redo(); });
    EXPECT_EQ(readFile(file), "HEAD of " + first);
}

// The user's own link cannot be kept, so it is not reverted
TEST_F(RevertFilesTest, ALinkIsNotReverted) {
    editTwoFiles();
    fs::remove(dir / first);
    fs::create_symlink("nothing", dir / first);
    ASSERT_TRUE(refreshed(project->getVcs()));
    const VcsResult result = revert({first, second});
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.message.find("it is a link. No file was changed."), std::string::npos) << result.message;
    EXPECT_TRUE(fs::is_symlink(dir / first));
    EXPECT_EQ(readFile(dir / second), edit(second));
}
#endif

TEST_F(RevertFilesTest, NewFilesAndFailuresPushNothing) {
    VcsService& service = project->getVcs();
    writeFile(dir / "assets/new.png", "new");
    ASSERT_TRUE(refreshed(service));
    const size_t steps = project->getProjectCommandHistory()->entries().size();
    const VcsResult refused = await(service, [&](VcsService::Done done) {
        revertFiles(*project, {dir / "assets/new.png"}, [done](const VcsResult& result, const std::string&) { done(result); });
    });
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.message.find("Delete it instead"), std::string::npos) << refused.message;
    const VcsResult unchanged = await(service, [&](VcsService::Done done) {
        revertFiles(*project, {dir / "project.yaml"}, [done](const VcsResult& result, const std::string&) { done(result); });
    });
    EXPECT_FALSE(unchanged.ok);
    EXPECT_EQ(project->getProjectCommandHistory()->entries().size(), steps);
    EXPECT_TRUE(fs::exists(dir / "assets/new.png"));
}

}  // namespace RevertFilesCmdTest_cpp
