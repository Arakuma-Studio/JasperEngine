// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Crash backups: what makes one usable, stale or nothing (docs/specs/S03-data-safety.md
// R13, R16-R18, AC10). The editor's Restore/Discard/Keep on an opening scene runs in
// test_data_safety.py::test_crash_recovery.

#include "SceneBackup.h"
#include "AppSettings.h"
#include "DocumentFile.h"
#include "Project.h"
#include "Scene.h"
#include "io/AtomicFile.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include "json.hpp"

#include <ctime>

#if defined(_WIN32)
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#else
    #include <signal.h>
    #include <sys/wait.h>
    #include <unistd.h>
#endif

namespace SceneBackupTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

namespace {

    int64_t deadPid() {
#if defined(_WIN32)
        return 4294966;
#else
        const pid_t child = ::fork();
        if (child == 0) ::_exit(0);
        int status = 0;
        ::waitpid(child, &status, 0);
        return (int64_t)child;
#endif
    }

    // A process that runs and wrote nothing, until the end of the test
    class RunningProcess {
    public:
        RunningProcess() {
#if defined(_WIN32)
            wchar_t self[MAX_PATH] = {};
            ::GetModuleFileNameW(nullptr, self, MAX_PATH);
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            if (::CreateProcessW(self, nullptr, nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &startup, &process)) pid = process.dwProcessId;
#else
            const pid_t child = ::fork();
            if (child == 0) {
                for (;;) ::pause();
            }
            // (kill(-1) would reach every process of the user)
            if (child > 0) pid = child;
#endif
        }
        ~RunningProcess() {
#if defined(_WIN32)
            if (!process.hProcess) return;
            ::TerminateProcess(process.hProcess, 0);
            ::CloseHandle(process.hThread);
            ::CloseHandle(process.hProcess);
#else
            if (pid <= 0) return;
            ::kill((pid_t)pid, SIGKILL);
            ::waitpid((pid_t)pid, nullptr, 0);
#endif
        }
        int64_t pid = 0;

    private:
#if defined(_WIN32)
        PROCESS_INFORMATION process{};
#endif
    };

    // A backup as another session, `pid`, left it (not SceneBackups::write: this run did not write it).
    // pidStart empty: an older editor's, which has only the number
    void plantBackup(const fs::path& project, const fs::path& source, const std::string& bytes, const std::string& baseSha1, int64_t pid,
                     const std::string& pidStart = "a-boot-before-this-one 4711", BackupKind kind = BackupKind::Scene, uint32_t sceneId = 0) {
        const fs::path backup = SceneBackups::backupPath(project, kind, source, sceneId);
        nlohmann::json json = {{"source", source.generic_string()}, {"base_sha1", baseSha1}, {"saved_at", "2026-12-30T10:00:00"},
                               {"saved_at_epoch", (int64_t)std::time(nullptr)}, {"format_version", 1}, {"pid", pid}};
        if (!pidStart.empty()) json["pid_start"] = pidStart;
        if (kind == BackupKind::Untitled) json["scene_id"] = sceneId;
        TestTempDir::write(backup, bytes);
        TestTempDir::write(SceneBackups::sidecarPath(backup), json.dump(2));
    }

}

TEST(SceneBackup, ScanUsableStaleNone) {
    TestTempDir dir("backups");
    const fs::path project = dir.path();
    const fs::path source = "scenes/Level1.scene";
    const std::string saved = "name: Level1\n";
    const std::string edited = "name: Level1\nentities: []\n";
    TestTempDir::write(project / source, saved);
    const std::string base = DocumentFiles::sha1(saved);
    const int64_t gone = deadPid();

    // no backup
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);

    // made from these bytes by a session that is gone, and holding more: offered
    plantBackup(project, source, edited, base, gone);
    SceneBackupInfo usable = SceneBackups::scan(project, source);
    EXPECT_EQ(usable.status, BackupStatus::Usable);
    EXPECT_EQ(usable.baseSha1, base);
    EXPECT_FALSE(usable.savedAt.empty());
    std::string restored;
    ASSERT_TRUE(SceneBackups::readBackup(usable, restored));
    EXPECT_EQ(restored, edited);

    // Keep leaves it: offered again
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::Usable);

    // its writer still runs (this process): not offered, not touched
    ASSERT_TRUE(SceneBackups::write(project, BackupKind::Scene, source, 0, edited, base, 1));
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);
    EXPECT_TRUE(fs::exists(SceneBackups::backupPath(project, BackupKind::Scene, source)));

    // nothing the file does not have: deleted
    plantBackup(project, source, saved, base, gone);
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);
    EXPECT_FALSE(fs::exists(SceneBackups::backupPath(project, BackupKind::Scene, source)));

    // the file changed since (a pull): set aside under stale/, never offered, never deleted
    plantBackup(project, source, edited, DocumentFiles::sha1("name: Before the pull\n"), gone);
    SceneBackupInfo stale = SceneBackups::scan(project, source);
    EXPECT_EQ(stale.status, BackupStatus::Stale);
    EXPECT_FALSE(fs::exists(SceneBackups::backupPath(project, BackupKind::Scene, source)));
    EXPECT_TRUE(fs::exists(stale.backup));
    EXPECT_EQ(stale.backup.lexically_relative(SceneBackups::root(project)).begin()->string(), "stale");
    EXPECT_EQ(TestTempDir::read(stale.backup), edited);
    EXPECT_TRUE(fs::exists(SceneBackups::sidecarPath(stale.backup)));
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);
}

#if !defined(_WIN32)
// It may be the only copy of unsaved work: not taken for one with nothing in it, which is deleted
TEST(SceneBackup, OneThatCannotBeReadIsSetAside) {
    if (::geteuid() == 0) GTEST_SKIP() << "root reads every file";
    TestTempDir dir("backup-unreadable");
    const fs::path project = dir.path();
    const fs::path source = "scenes/Level1.scene";
    const std::string saved = "name: Level1\n";
    const std::string edited = "name: Level1\nentities: []\n";
    TestTempDir::write(project / source, saved);
    plantBackup(project, source, edited, DocumentFiles::sha1(saved), deadPid());
    const fs::path backup = SceneBackups::backupPath(project, BackupKind::Scene, source);
    fs::permissions(backup, fs::perms::owner_write);

    const SceneBackupInfo found = SceneBackups::scan(project, source);
    EXPECT_EQ(found.status, BackupStatus::Stale);
    EXPECT_FALSE(fs::exists(backup)) << "the next auto save writes there";
    ASSERT_TRUE(fs::exists(found.backup)) << "deleted";
    fs::permissions(found.backup, fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_EQ(TestTempDir::read(found.backup), edited);
    EXPECT_TRUE(fs::exists(SceneBackups::sidecarPath(found.backup)));
}
#endif

TEST(SceneBackup, ResolveRestoreDiscardKeep) {
    TestTempDir dir("backups");
    const fs::path project = dir.path();
    const fs::path source = "Main.scene";
    TestTempDir::write(project / source, "a: 1\n");
    plantBackup(project, source, "a: 2\n", DocumentFiles::sha1("a: 1\n"), deadPid());

    // Restore reads the backup's content; the document stays at its path
    SceneBackupInfo backup = SceneBackups::scan(project, source);
    ASSERT_EQ(backup.status, BackupStatus::Usable);
    EXPECT_EQ(backup.source, source);
    std::string content;
    ASSERT_TRUE(SceneBackups::readBackup(backup, content));
    EXPECT_EQ(content, "a: 2\n");
    EXPECT_EQ(TestTempDir::read(project / source), "a: 1\n");

    // the listing shows it until it is discarded
    std::vector<SceneBackupInfo> listed = SceneBackups::list(project);
    ASSERT_EQ(listed.size(), 1u);
    EXPECT_EQ(listed[0].status, BackupStatus::Usable);

    EXPECT_TRUE(SceneBackups::discard(project, BackupKind::Scene, source));
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);
    EXPECT_TRUE(SceneBackups::list(project).empty());
}

TEST(SceneBackup, CleanCloseRemovesOwnBackupsOnly) {
    TestTempDir dir("backups");
    const fs::path project = dir.path();
    TestTempDir::write(project / "A.scene", "a\n");
    TestTempDir::write(project / "B.scene", "b\n");
    ASSERT_TRUE(SceneBackups::write(project, BackupKind::Scene, "A.scene", 0, "a2\n", DocumentFiles::sha1("a\n"), 1));
    ASSERT_TRUE(SceneBackups::write(project, BackupKind::Untitled, {}, 77, "u\n", "", 1));
    plantBackup(project, "B.scene", "b2\n", DocumentFiles::sha1("b\n"), deadPid());

    EXPECT_EQ(SceneBackups::removeWrittenByThisRun(project), 2u);
    std::vector<SceneBackupInfo> left = SceneBackups::list(project);
    ASSERT_EQ(left.size(), 1u);
    EXPECT_EQ(left[0].source, fs::path("B.scene"));
}

// The number of an editor that is gone (a power loss, a crash) belongs to another process by now, as
// numbers start again with the system: its backup is offered all the same
TEST(SceneBackup, ANumberTakenByAnotherProcessDoesNotHideABackup) {
    TestTempDir dir("backups");
    const fs::path project = dir.path();
    const fs::path source = "Main.scene";
    TestTempDir::write(project / source, "a: 1\n");
    const std::string base = DocumentFiles::sha1("a: 1\n");
    const RunningProcess other;
    ASSERT_TRUE(io::isProcessRunning(other.pid));

    plantBackup(project, source, "a: 2\n", base, other.pid);
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::Usable);
    ASSERT_EQ(SceneBackups::list(project).size(), 1u);
    EXPECT_EQ(SceneBackups::list(project)[0].status, BackupStatus::Usable);
    plantBackup(project, {}, "name: Untitled\n", "", other.pid, "a-boot-before-this-one 4711", BackupKind::Untitled, 42);
    EXPECT_EQ(SceneBackups::orphanedUntitled(project).size(), 1u);

    // the editor that wrote it is really open: its unsaved work is not offered
    const std::string started = io::processStartId(other.pid);
    ASSERT_FALSE(started.empty());
    plantBackup(project, source, "a: 2\n", base, other.pid, started);
    plantBackup(project, {}, "name: Untitled\n", "", other.pid, started, BackupKind::Untitled, 42);
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);
    EXPECT_TRUE(SceneBackups::orphanedUntitled(project).empty());
    // an older editor's backup says only the number, which runs
    plantBackup(project, source, "a: 2\n", base, other.pid, "");
    EXPECT_EQ(SceneBackups::scan(project, source).status, BackupStatus::None);
    EXPECT_TRUE(fs::exists(SceneBackups::backupPath(project, BackupKind::Scene, source)));
}

// A crashed editor had the number this one got. Its backup is offered, and a clean close leaves it: only
// what this run wrote goes
TEST(SceneBackup, ACleanCloseKeepsACrashedEditorsBackupWithOurNumber) {
    TestTempDir dir("backups");
    const fs::path project = dir.path();
    TestTempDir::write(project / "A.scene", "a\n");
    TestTempDir::write(project / "B.scene", "b\n");
    TestTempDir::write(project / "C.scene", "c\n");
    plantBackup(project, "A.scene", "a2\n", DocumentFiles::sha1("a\n"), io::currentProcessId());
    plantBackup(project, "B.scene", "b2\n", DocumentFiles::sha1("b\n"), io::currentProcessId(), "");
    ASSERT_TRUE(SceneBackups::write(project, BackupKind::Scene, "C.scene", 0, "c2\n", DocumentFiles::sha1("c\n"), 1));

    EXPECT_EQ(SceneBackups::scan(project, "A.scene").status, BackupStatus::Usable);
    EXPECT_EQ(SceneBackups::removeWrittenByThisRun(project), 1u);
    EXPECT_FALSE(fs::exists(SceneBackups::backupPath(project, BackupKind::Scene, "C.scene")));
    EXPECT_EQ(SceneBackups::scan(project, "A.scene").status, BackupStatus::Usable);
    EXPECT_EQ(SceneBackups::scan(project, "B.scene").status, BackupStatus::Usable);
}

TEST(SceneBackup, UntitledOfDeadSessionsAreOffered) {
    TestTempDir dir("backups");
    const fs::path project = dir.path();
    ASSERT_TRUE(SceneBackups::write(project, BackupKind::Untitled, {}, 42, "name: Untitled\n", "", 1));
    // this session's own untitled backup is not an orphan
    EXPECT_TRUE(SceneBackups::orphanedUntitled(project).empty());

    const fs::path sidecar = SceneBackups::sidecarPath(SceneBackups::backupPath(project, BackupKind::Untitled, {}, 42));
    nlohmann::json json = nlohmann::json::parse(TestTempDir::read(sidecar));
    json["pid"] = deadPid();
    TestTempDir::write(sidecar, json.dump());
    std::vector<SceneBackupInfo> orphans = SceneBackups::orphanedUntitled(project);
    ASSERT_EQ(orphans.size(), 1u);
    EXPECT_EQ(orphans[0].kind, BackupKind::Untitled);
    EXPECT_EQ(orphans[0].sceneId, 42u);
}

// The editor ends without a question (its graphics device was reset): what is not saved goes to the
// Auto Save backups at once, not an interval later, and nothing else is written
TEST(SceneBackup, UnsavedWorkIsBackedUpAtOnce) {
    TestTempDir dir("backups");
    // (a project right in the temporary folder is the editor's own and has no backups)
    const fs::path game = dir.path() / "Game";
    const fs::path source = "Main Scene.scene";
    fs::copy(fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/prefab-runtime", game, fs::copy_options::recursive);
    Project project;
    ASSERT_TRUE(project.loadProject(game, false));
    SceneProject* sceneProject = project.getScene(project.findSceneByPath(game / source));
    if (!sceneProject || !sceneProject->scene) {
        ASSERT_TRUE(project.loadScene(game / source, true, false, true));
        sceneProject = project.getScene(project.findSceneByPath(game / source));
    }
    ASSERT_NE(sceneProject, nullptr);
    const std::string saved = TestTempDir::read(game / source);
    const fs::path backup = SceneBackups::backupPath(project.getProjectPath(), BackupKind::Scene, source);

    sceneProject->isModified = false;
    Project::UnsavedWork work = project.backUpUnsavedWork();
    EXPECT_TRUE(work.kept.empty() && work.lost.empty()) << "nothing was changed";
    EXPECT_FALSE(fs::exists(backup));

    const bool autosave = AppSettings::isAutosaveEnabled();
    AppSettings::setAutosaveEnabled(false);
    ASSERT_FALSE(sceneProject->entities.empty());
    sceneProject->scene->setEntityName(sceneProject->entities.front(), "Survivor");
    sceneProject->isModified = true;
    work = project.backUpUnsavedWork();
    EXPECT_EQ(work.kept, std::vector<std::string>{"Main Scene.scene"});
    EXPECT_TRUE(work.lost.empty());
    const std::string first = TestTempDir::read(backup);
    EXPECT_NE(first.find("Survivor"), std::string::npos);
    EXPECT_EQ(TestTempDir::read(game / source), saved) << "the user's file";

    AppSettings::setAutosaveEnabled(autosave);

    // the session that ends keeps it for the next start
    project.endProjectSession(true, true);
    EXPECT_EQ(TestTempDir::read(backup), first);

    // in Play what is in memory is the game's: the backup made when Play started counts, untouched
    ASSERT_EQ(project.backUpUnsavedWork().kept.size(), 1u);
    sceneProject->playState = ScenePlayState::PLAYING;
    sceneProject->playStateSnapshot["scene"] = "as edited";
    sceneProject->playStateModified = true;
    sceneProject->scene->setEntityName(sceneProject->entities.front(), "Made By The Game");
    work = project.backUpUnsavedWork();
    EXPECT_EQ(work.kept, std::vector<std::string>{"Main Scene.scene"});
    EXPECT_EQ(TestTempDir::read(backup), first);
    sceneProject->playStateModified = false;
    work = project.backUpUnsavedWork();
    EXPECT_TRUE(work.kept.empty() && work.lost.empty()) << "saved before Play: only the game changed it";
    sceneProject->playState = ScenePlayState::STOPPED;
    sceneProject->playStateSnapshot = YAML::Node();

    // one that cannot be written (a folder is where it goes) is said to be lost
    fs::remove(backup);
    fs::create_directories(backup / "in the way");
    work = project.backUpUnsavedWork();
    EXPECT_TRUE(work.kept.empty());
    EXPECT_EQ(work.lost, std::vector<std::string>{"Main Scene.scene"});
    sceneProject->isModified = false;
    editor::test::closeProject(project);
}

}  // namespace SceneBackupTest_cpp
