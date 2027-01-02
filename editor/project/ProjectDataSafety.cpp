// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The project's side of data safety (docs/data-safety.md, docs/specs/S03-data-safety.md):
// the one-editor-per-project lock, the orphan sweep, scene Auto Save and crash recovery.

#include "terrain/TerrainMapPersistence.h"
#include "Project.h"
#include "project/ProjectImpl.h"
#include "log/LogFormatCheck.h"

#include "AppSettings.h"
#include "DocumentFile.h"
#include "EditorHost.h"
#include "EditorVersion.h"
#include "Out.h"
#include "Stream.h"
#include "StreamPreserved.h"
#include "Workspace.h"
#include "io/AtomicFile.h"
#include "jobs/JobSystem.h"
#include "util/FileUtils.h"
#include "util/TerrainMapUtils.h"
#include "voxel/VoxelAssetFile.h"
#include "window/TerrainEditWindow.h"

#include "json.hpp"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <thread>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#else
    #include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    std::string hostName() {
#if defined(_WIN32)
        wchar_t name[MAX_COMPUTERNAME_LENGTH + 1] = {};
        DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
        if (!GetComputerNameW(name, &size)) return std::string();
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size), nullptr, 0, nullptr, nullptr);
        std::string utf8(static_cast<size_t>(bytes > 0 ? bytes : 0), '\0');
        if (bytes > 0) WideCharToMultiByte(CP_UTF8, 0, name, static_cast<int>(size), utf8.data(), bytes, nullptr, nullptr);
        return utf8;
#else
        char name[256] = {};
        return gethostname(name, sizeof(name) - 1) == 0 ? std::string(name) : std::string();
#endif
    }

    JE_STRFTIME_FORMAT(2) std::string localClock(std::time_t time, const char* format) {
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &time);
#else
        localtime_r(&time, &local);
#endif
        char buffer[40];
        std::strftime(buffer, sizeof(buffer), format, &local);
        return buffer;
    }

    // JE_AUTOSAVE_INTERVAL_TEST=1 (tests): backups every 2 s instead of the setting's interval
    float configuredAutosaveInterval() {
        if (const char* test = std::getenv("JE_AUTOSAVE_INTERVAL_TEST"); test && std::string(test) == "1") {
            return 2.0f;
        }
        return (float)AppSettings::getAutosaveIntervalSeconds();
    }

    constexpr float kSlowEncodeSeconds = 0.05f;

}

// ---- the project lock (R10) ----

void editor::Project::setIgnoreProjectLock(bool ignore) {
    impl->ignoreProjectLock = ignore;
}

void editor::Project::setSkipProjectLock(bool skip) {
    impl->skipProjectLock = skip;
}

bool editor::Project::wasProjectLocked() const {
    return impl->projectLockedFailure;
}

const std::string& editor::Project::getProjectLockMessage() const {
    return impl->projectLockMessage;
}

fs::path editor::Project::getProjectLockPath() const {
    return Workspace::getUserDirectory(impl->projectPath) / "editor.lock";
}

bool editor::Project::holdsProjectLock() const {
    return impl->projectLock && impl->projectLock->isLocked();
}

bool editor::Project::Impl::takeProjectLock(const fs::path& path, std::unique_ptr<io::ScopedFileLock>* left) {
    projectLockedFailure = false;
    projectLockMessage.clear();
    if (skipProjectLock) {
        projectLock.reset();
        return true;
    }
    const fs::path lockFile = Workspace::getUserDirectory(path) / "editor.lock";
    // the project this editor had open keeps its lock until the new one is taken; reopening
    // the same project keeps the lock it holds
    if (projectLock && projectLock->isLocked() && projectLock->getPath() == lockFile) {
        return true;
    }

    auto lock = std::make_unique<io::ScopedFileLock>(lockFile, io::ScopedFileLock::Mode::Exclusive, false);
    if (lock->isLocked()) {
        nlohmann::ordered_json owner;
        owner["pid"] = io::currentProcessId();
        owner["host"] = hostName();
        owner["started"] = localClock(std::time(nullptr), "%Y-%m-%dT%H:%M:%S");
        owner["editor_version"] = JASPERENGINE_EDITOR_VERSION;
        lock->writeOwnerInfo(owner.dump(2) + "\n");
        // the project this editor leaves (a project switch): closed cleanly, its lock file goes
        if (left) *left = std::move(projectLock);
        else if (projectLock) projectLock->releaseAndRemove();
        projectLock = std::move(lock);
        return true;
    }

    if (lock->getStatus() != io::ScopedFileLock::Status::Busy) {
        // a share without locks, a read-only volume: one warning, then on without the lock
        Out::warning("Project lock unavailable (%s): two editors opening this project will not be stopped.",
                     lock->failureReason().c_str());
        if (left) *left = std::move(projectLock);
        projectLock.reset();
        return true;
    }

    ProjectLockInfo info;
    info.projectPath = path;
    info.projectName = path.filename().string();
    try {
        const nlohmann::json owner = nlohmann::json::parse(io::ScopedFileLock::readOwnerInfo(lockFile));
        info.pid = owner.value("pid", (int64_t)0);
        info.host = owner.value("host", std::string());
        info.editorVersion = owner.value("editor_version", std::string());
        const std::string started = owner.value("started", std::string());
        // "2026-10-23T09:12:00" shows as 09:12
        info.since = started.size() >= 16 ? started.substr(11, 5) : started;
    } catch (const std::exception&) {
    }
    projectLockMessage = "\"" + info.projectName + "\" is already open in another JasperEngine editor (PID " +
            std::to_string(info.pid) + " on host \"" + info.host + "\"" + (info.since.empty() ? std::string() : ", since " + info.since) +
            "). Two editors on one project overwrite each other's changes.";
    // the lock, not the pid, says who has it: a pid gone while its lock is held means a process
    // it started still holds it (#594)
    if (info.pid > 0 && info.host == hostName() && !io::isProcessRunning(info.pid)) {
        projectLockMessage += " PID " + std::to_string(info.pid) + " is no longer running, but the lock is still held: "
                              "a process that editor started still has " + FileUtils::pathToUtf8(lockFile) + " open. "
                              "End that process to free the project.";
    }

    if (ignoreProjectLock) {
        Out::warning("%s Opened anyway (--ignore-lock).", projectLockMessage.c_str());
        if (left) *left = std::move(projectLock);
        projectLock.reset();
        return true;
    }
    info.openAnyway = [this, path]() {
        editor::getEditorHost().requestProjectChange([this, path]() {
            const bool previous = ignoreProjectLock;
            ignoreProjectLock = true;
            facade().loadProject(path);
            ignoreProjectLock = previous;
        });
    };
    if (editor::getEditorHost().confirmOpenLockedProject(info)) {
        if (left) *left = std::move(projectLock);
        projectLock.reset();
        return true;
    }
    projectLockedFailure = true;
    Out::error("project_locked: %s", projectLockMessage.c_str());
    return false;
}

// ---- the orphan sweep (R12) ----

void editor::Project::Impl::sweepOrphanedTemporaryFiles() {
    // the asset database walked the project already; .jasperengine is skipped by it
    std::vector<fs::path> candidates = assetDatabase.takeTemporaryFiles();
    const fs::path internal = projectPath / ".jasperengine";
    const fs::path quarantine = SceneBackups::root(projectPath) / "orphans";
    std::error_code ec;
    if (fs::is_directory(internal, ec)) {
        for (fs::recursive_directory_iterator it(internal, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code entryEc;
            if (it->is_directory(entryEc)) {
                // the generated build trees hold no documents
                const std::string name = it->path().filename().string();
                if (name == "build" || name == "externalbuild" || it->path() == quarantine)
                    it.disable_recursion_pending();
                continue;
            }
            if (io::isTemporarySiblingName(it->path().filename().string()))
                candidates.push_back(it->path());
        }
    }
    io::pruneQuarantine(quarantine);
    io::pruneQuarantine(TerrainMapUtils::mapBackupDir(facade()), TerrainMapUtils::MAP_BACKUP_TIME);
    if (candidates.empty()) {
        return;
    }
    const io::OrphanSweep sweep = io::quarantineOrphanedTemporaryFiles(candidates, quarantine, projectPath);
    if (!sweep.quarantined.empty()) {
        std::string list;
        for (const fs::path& moved : sweep.quarantined) {
            list += "\n  " + FileUtils::pathToUtf8(moved.lexically_relative(projectPath));
        }
        Out::warning("A previous session ended in the middle of %zu save(s); what it was writing is kept in %s (deleted after 7 days):%s",
                     sweep.quarantined.size(), FileUtils::pathToUtf8(quarantine.lexically_relative(projectPath)).c_str(), list.c_str());
    }
}

// ---- Auto Save (R13-R15) ----

float editor::Project::getAutosaveInterval(uint32_t sceneId) const {
    auto it = impl->autosaveScenes.find(sceneId);
    return it != impl->autosaveScenes.end() && it->second.interval > 0.0f ? it->second.interval : configuredAutosaveInterval();
}

// the temporary project the editor makes for itself (<temp>/<name>, deleted when the next one is
// made): backups there would not survive the restart they are for. Any other project below the
// temp directory (a test's scratch project, a checkout in /tmp) is a project like any other.
bool editor::Project::isEditorTempProject() const {
    if (!isTempProject()) {
        return false;
    }
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    if (ec) {
        return false;
    }
    const bool same = fs::equivalent(impl->projectPath.parent_path(), temp, ec);
    return same && !ec;
}

void editor::Project::tickAutosave(float deltaSeconds, bool userInteracting) {
    // with nothing to do this is the whole cost of a frame
    impl->autosaveClock += deltaSeconds;
    impl->autosaveLastTick = std::chrono::steady_clock::now();
    if (impl->autosaveClock < impl->autosaveNextCheck) {
        return;
    }
    if (userInteracting) {
        impl->autosaveNextCheck = impl->autosaveClock;  // the next frame
        return;
    }
    impl->autosaveNextCheck = impl->autosaveClock + 1.0f;
    if (!AppSettings::isAutosaveEnabled() || !impl->modelLoaded || impl->projectPath.empty() || isEditorTempProject() || isAnyScenePlaying()) {
        return;
    }

    const float interval = configuredAutosaveInterval();
    // T1 R30: what a backup refers to should be on disk by the time a crash needs it
    TerrainMapPersistence::get().handOverAll();
    for (SceneProject& sceneProject : impl->scenes) {
        if (sceneProject.opened && sceneProject.scene) {
            impl->autosaveDocument(sceneProject, sceneProject.filepath.empty() ? BackupKind::Untitled : BackupKind::Scene,
                             sceneProject.filepath, interval);
        }
    }
    // Prefab Mode writes the asset itself while Auto Save is on
    if (!impl->prefabAutoSave) {
        for (const auto& stage : impl->prefabStages) {
            if (prefabs().hasUnsavedPrefabStage(stage->sceneProject.id) && !prefabs().isPrefabStageDegraded(stage->sceneProject.id)) {
                impl->autosaveDocument(stage->sceneProject, BackupKind::Prefab, stage->assetPath, interval);
            }
        }
    }
}

bool editor::Project::isAutosaveDue() const {
    if (!AppSettings::isAutosaveEnabled() || !impl->modelLoaded || impl->projectPath.empty() || isEditorTempProject() || isAnyScenePlaying()) {
        return false;
    }
    // the clock as the next frame's tick will see it
    const float now = impl->autosaveClock + std::chrono::duration<float>(std::chrono::steady_clock::now() - impl->autosaveLastTick).count();
    if (now < impl->autosaveNextCheck) {
        return false;
    }
    auto due = [&](uint32_t sceneId) {
        auto it = impl->autosaveScenes.find(sceneId);
        // a change not seen yet starts its interval
        if (it == impl->autosaveScenes.end() || it->second.interval <= 0.0f) return true;
        if (now - it->second.lastWrite < it->second.interval) return false;
        // (a backup of it still being written is the next tick's)
        std::lock_guard<std::mutex> lock(it->second.written->mutex);
        return !it->second.written->writing;
    };
    // the same scenes autosaveDocument backs up
    for (const SceneProject& sceneProject : impl->scenes) {
        if (sceneProject.opened && sceneProject.scene && sceneProject.isModified &&
                sceneProject.playState == ScenePlayState::STOPPED && sceneProject.loadReport.dropped() == 0 && due(sceneProject.id)) {
            return true;
        }
    }
    if (!impl->prefabAutoSave) {
        for (const auto& stage : impl->prefabStages) {
            if (prefabs().hasUnsavedPrefabStage(stage->sceneProject.id) && !prefabs().isPrefabStageDegraded(stage->sceneProject.id) && due(stage->sceneProject.id)) {
                return true;
            }
        }
    }
    return false;
}

editor::Project::UnsavedWork editor::Project::backUpUnsavedWork() {
    UnsavedWork work;
    std::vector<std::pair<std::string, uint32_t>> handedOver;
    const bool possible = impl->modelLoaded && !impl->projectPath.empty() && !isEditorTempProject();
    if (possible) TerrainMapPersistence::get().handOverAll();
    const auto backUp = [&](SceneProject& sceneProject, BackupKind kind, const fs::path& source) {
        std::string name = source.empty() ? sceneProject.name : FileUtils::pathToUtf8(source.filename());
        // (nothing offers a prefab's copy when it opens)
        if (kind == BackupKind::Prefab) name += " (a copy in .jasperengine/backup/prefabs)";
        if (possible && impl->autosaveDocument(sceneProject, kind, source, configuredAutosaveInterval(), Impl::AutosaveWhen::Now))
            handedOver.emplace_back(name, sceneProject.id);
        else
            work.lost.push_back(name);
    };
    for (SceneProject& sceneProject : impl->scenes) {
        if (!sceneProject.opened || !sceneProject.scene) continue;
        if (sceneProject.playState != ScenePlayState::STOPPED) {
            // what is in memory is the game's; the edited scene went to its backup when Play started
            const bool started = sceneProject.playStateSnapshot && !sceneProject.playStateSnapshot.IsNull();
            if (started ? sceneProject.playStateModified : (bool)sceneProject.isModified)
                handedOver.emplace_back(sceneProject.filepath.empty() ? sceneProject.name : FileUtils::pathToUtf8(sceneProject.filepath.filename()),
                                        sceneProject.id);
            continue;
        }
        if (sceneProject.isModified)
            backUp(sceneProject, sceneProject.filepath.empty() ? BackupKind::Untitled : BackupKind::Scene, sceneProject.filepath);
    }
    for (const auto& stage : impl->prefabStages) {
        if (!prefabs().hasUnsavedPrefabStage(stage->sceneProject.id)) continue;
        if (prefabs().isPrefabStageDegraded(stage->sceneProject.id)) work.lost.push_back(FileUtils::pathToUtf8(stage->assetPath.filename()));
        else backUp(stage->sceneProject, BackupKind::Prefab, stage->assetPath);
    }
    // a disk that does not answer does not keep the editor from ending
    for (int i = 0; i < 2000 && impl->autosaveWritesInFlight->load() > 0; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (const auto& [name, id] : handedOver) {
        const std::shared_ptr<Impl::AutosaveScene::Written> written = impl->autosaveScenes[id].written;
        std::lock_guard<std::mutex> lock(written->mutex);
        (written->stored ? work.kept : work.lost).push_back(name);
    }
    return work;
}

bool editor::Project::Impl::autosaveDocument(SceneProject& sceneProject, BackupKind kind, const fs::path& source, float interval, AutosaveWhen when) {
    const bool prefab = kind == BackupKind::Prefab;
    const bool now = when != AutosaveWhen::Due;
    if (!prefab && (!sceneProject.isModified || (when != AutosaveWhen::PlayStart && sceneProject.playState != ScenePlayState::STOPPED))) {
        return false;
    }
    // a scene that did not load completely gets no backup: restoring it would write a file
    // that silently lacks what was dropped
    if (sceneProject.loadReport.dropped() > 0) {
        return false;
    }
    AutosaveScene& state = autosaveScenes[sceneProject.id];
    if (state.interval <= 0.0f) {
        state.interval = interval;
        state.lastWrite = autosaveClock;
        if (!now) return false;  // the first backup an interval after the first change seen
    }
    if (!now && autosaveClock - state.lastWrite < state.interval) {
        return false;
    }
    state.lastWrite = autosaveClock;

    // a backup of this scene still being written: the next tick (now: this one is written after it)
    if (!now) {
        std::lock_guard<std::mutex> lock(state.written->mutex);
        if (state.written->writing) {
            return false;
        }
    }

    // encoded here, on the main thread, without the pre-save steps of a save (nothing of the
    // scene changes); turned into text, compared with the last backup and written on a worker
    const auto start = std::chrono::steady_clock::now();
    YAML::Node root;
    std::string baseSha1;
    try {
        if (prefab) {
            PrefabStage* stage = facade().prefabs().getPrefabStage(sceneProject.id);
            if (!stage) return false;
            root = encodePrefabStage(*stage);
            if (!root || !root.IsMap()) return false;
            auto asset = prefabAssets.find(stage->assetPath);
            baseSha1 = asset != prefabAssets.end() ? asset->second.diskSha1 : std::string();
        } else {
            root = Stream::encodeSceneProject(&facade(), &sceneProject);
            baseSha1 = sceneProject.diskSha1;
        }
    } catch (const std::exception& e) {
        Out::warning("Auto Save skipped \"%s\": %s", sceneProject.name.c_str(), e.what());
        return false;
    }
    const float seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
    if (seconds > kSlowEncodeSeconds && state.interval < (float)AppSettings::maxAutosaveInterval) {
        state.interval = std::min(state.interval * 2.0f, (float)AppSettings::maxAutosaveInterval);
        Out::info("Auto Save of \"%s\" took %.0f ms to encode: its interval is now %.0f s.",
                  sceneProject.name.c_str(), seconds * 1000.0f, state.interval);
    }

    // T6 R77: its dirty Voxel Volumes go beside it; encoded here, written with it
    std::vector<VoxelBackup> voxelBackups;
    if (!prefab) {
        voxelBackups = collectVoxelBackups(facade(), sceneProject, state.voxelVersions);
    }

    const fs::path project = projectPath;
    const uint32_t sceneId = sceneProject.id;
    const int version = StreamMigrations::currentVersion(prefab ? DocumentKind::Prefab : DocumentKind::Scene);
    std::shared_ptr<AutosaveScene::Written> written = state.written;
    {
        std::lock_guard<std::mutex> lock(written->mutex);
        written->writing = true;
        written->stored = false;
    }
    std::shared_ptr<std::atomic<int>> inFlight = autosaveWritesInFlight;
    inFlight->fetch_add(1);
    // the flag and the count drop when the write ends, or when the job is dropped unrun (the
    // job system cancels jobs not started at shutdown)
    std::shared_ptr<void> finished(nullptr, [written, inFlight](void*) {
        {
            std::lock_guard<std::mutex> lock(written->mutex);
            written->writing = false;
        }
        inFlight->fetch_sub(1);
    });
    // a disk write: the io-write channel (one at a time, in order with the scene saves)
    jobs::SubmitOptions options;
    options.name = "autosave-write";
    jobs::system().ioWriteChannel().submit([project, kind, source, sceneId, root, baseSha1, version, prefab, written, finished, voxelBackups]() {
        // the volumes first: a scene backup always names complete copies
        writeVoxelBackups(project, voxelBackups);
        // the tree belongs to this thread now: nothing else holds its nodes
        const std::string text = (prefab ? YAML::Dump(root) : DocumentFiles::text(root)) + voxelBackupMarkers(voxelBackups);
        const std::string sha1 = DocumentFiles::sha1(text);
        bool unchanged;
        {
            std::lock_guard<std::mutex> lock(written->mutex);
            unchanged = sha1 == written->sha1;
        }
        // only when the bytes differ from the last backup
        const bool stored = unchanged || SceneBackups::write(project, kind, source, sceneId, text, baseSha1, version);
        std::lock_guard<std::mutex> lock(written->mutex);
        written->stored = stored;
        if (stored) written->sha1 = sha1;
    }, options);
    return true;
}

void editor::Project::Impl::deleteSceneBackup(const SceneProject& sceneProject, const fs::path& previousPath) {
    if (projectPath.empty()) {
        return;
    }
    if (previousPath.empty()) {
        SceneBackups::discard(projectPath, BackupKind::Untitled, {}, sceneProject.id);
    } else {
        SceneBackups::discard(projectPath, BackupKind::Scene, previousPath);
    }
    if (!sceneProject.filepath.empty() && sceneProject.filepath != previousPath) {
        SceneBackups::discard(projectPath, BackupKind::Scene, sceneProject.filepath);
    }
    // the autosave state belongs to the main thread (a save may run on a worker)
    const uint32_t sceneId = sceneProject.id;
    if (editor::getEditorHost().isMainThread()) {
        autosaveScenes.erase(sceneId);
    } else {
        editor::getEditorHost().enqueueMainThreadTask([this, sceneId]() {
            autosaveScenes.erase(sceneId);
        });
    }
}

std::string editor::Project::preservedNotInBuild(const SceneProject& sceneProject) const {
    const PreservedStore* store = findPreservedStore(sceneProject.scene);
    const size_t count = store ? store->preservedComponentCount() : 0;
    if (count == 0) {
        return std::string();
    }
    const std::string name = sceneProject.filepath.empty() ? sceneProject.name : sceneProject.filepath.filename().string();
    return name + ": " + std::to_string(count) + (count == 1 ? " component this editor does not know is" : " components this editor does not know are") +
           " kept in the file but not in the build.";
}

bool editor::Project::warnPreservedNotInBuild(const SceneProject& sceneProject) const {
    const std::string line = preservedNotInBuild(sceneProject);
    if (!line.empty()) Out::warning("%s", line.c_str());
    return !line.empty();
}

// ---- crash recovery (R16-R19) ----

void editor::Project::setNextRecoveryChoice(RecoveryChoice choice) {
    impl->nextRecoveryChoice = choice;
}

const editor::RecoveryOutcome& editor::Project::getLastRecovery() const {
    return impl->lastRecovery;
}

bool editor::Project::Impl::resolveSceneRecovery(const fs::path& relativePath, std::string& restoredBytes) {
    lastRecovery = RecoveryOutcome();
    lastRecovery.checked = true;
    const std::optional<RecoveryChoice> forced = nextRecoveryChoice;
    nextRecoveryChoice.reset();

    lastRecovery.backup = SceneBackups::scan(projectPath, relativePath);
    if (lastRecovery.backup.status != BackupStatus::Usable) {
        return false;
    }
    // never through the alert defaults: the agent's argument, else the host (Keep headless)
    const RecoveryChoice choice = forced ? *forced : editor::getEditorHost().resolveSceneRecovery(lastRecovery.backup);
    lastRecovery.applied = choice;
    if (choice == RecoveryChoice::Discard) {
        std::string backupText;
        if (SceneBackups::readBackup(lastRecovery.backup, backupText)) discardVoxelBackups(projectPath, backupText);
        SceneBackups::discard(lastRecovery.backup.backup);
        Out::info("Discarded the auto-saved changes of \"%s\".", relativePath.generic_string().c_str());
        return false;
    }
    if (choice == RecoveryChoice::Restore && SceneBackups::readBackup(lastRecovery.backup, restoredBytes)) {
        // before the scene loads: its VoxelSystem finds these instead of reading the files
        restoredVoxelAssets = restoreVoxelBackups(facade(), restoredBytes);
        Out::info("Restored \"%s\" from its auto-saved copy (%s); save to keep it.",
                  relativePath.generic_string().c_str(), lastRecovery.backup.savedAt.c_str());
        return true;
    }
    return false;
}

std::vector<SceneBackupInfo> editor::Project::listSceneBackups() const {
    return impl->projectPath.empty() ? std::vector<SceneBackupInfo>() : SceneBackups::list(impl->projectPath);
}

bool editor::Project::discardSceneBackup(uint32_t sceneId) {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return false;
    }
    std::string backupText;
    if (DocumentFiles::readBytes(SceneBackups::backupPath(impl->projectPath, sceneProject->filepath.empty() ? BackupKind::Untitled : BackupKind::Scene,
                                                          sceneProject->filepath, sceneId), backupText)) {
        discardVoxelBackups(impl->projectPath, backupText);
    }
    const bool removed = sceneProject->filepath.empty() ?
            SceneBackups::discard(impl->projectPath, BackupKind::Untitled, {}, sceneId) :
            SceneBackups::discard(impl->projectPath, BackupKind::Scene, sceneProject->filepath);
    impl->autosaveScenes.erase(sceneId);
    return removed;
}

bool editor::Project::discardSceneBackup(const fs::path& scenePath) {
    return SceneBackups::discard(impl->projectPath, BackupKind::Scene, normalizeToProjectRelative(scenePath));
}

bool editor::Project::restoreSceneFromBackup(uint32_t sceneId) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || sceneProject->filepath.empty() || isAnyScenePlaying()) {
        return false;
    }
    const fs::path path = sceneProject->filepath;
    const bool selected = getSelectedSceneId() == sceneId;
    // one out of the build leaves the editor as it closes (S98 REQ-28): it comes back as one
    const bool inBuild = sceneProject->inBuild;
    // reopened with the backup's content: a fresh scene, its undo history empty
    closeScene(sceneId, true);
    setNextRecoveryChoice(RecoveryChoice::Restore);
    const bool loaded = loadScene(getProjectPath() / path, true, !inBuild, true);
    impl->nextRecoveryChoice.reset();
    if (SceneProject* reopened = loaded && !inBuild ? getScene(findSceneByPath(getProjectPath() / path)) : nullptr) {
        reopened->inBuild = false;
    }
    if (loaded && selected) {
        const uint32_t reopened = findSceneByPath(getProjectPath() / path);
        if (reopened != NULL_PROJECT_SCENE) setSelectedSceneId(reopened);
    }
    saveWorkspaceFile();
    return loaded && impl->lastRecovery.applied == RecoveryChoice::Restore;
}

void editor::Project::Impl::offerUntitledBackups() {
    for (const SceneBackupInfo& backup : SceneBackups::orphanedUntitled(projectPath)) {
        const RecoveryChoice choice = editor::getEditorHost().resolveSceneRecovery(backup);
        if (choice == RecoveryChoice::Discard) {
            SceneBackups::discard(backup.backup);
        } else if (choice == RecoveryChoice::Restore) {
            facade().restoreUntitledBackup(backup);
        }
    }
}

bool editor::Project::restoreUntitledBackup(const SceneBackupInfo& backup) {
    std::string bytes;
    if (!SceneBackups::readBackup(backup, bytes)) {
        return false;
    }
    const uint32_t id = loadUntitledScene(bytes, backup.backup.filename().string());
    if (id == NULL_PROJECT_SCENE) {
        return false;
    }
    // the restored scene backs up under its own id from now on
    if (id != backup.sceneId) {
        SceneBackups::discard(backup.backup);
    }
    return true;
}

void editor::Project::Impl::finishProjectSession(bool keepBackups, bool quick) {
    // T1 R30: the maps waiting for their debounce reach their files now, under the lock and before
    // a quit returns from main. ~Project would write them too, but the editor's is a static App's,
    // destroyed at exit after statics the write path reads (the trusted roots safewrite pinned)
    TerrainMapPersistence::get().flushAll();
    // what a background save left to the cook pass, which ends with the session
    try {
        cookWhatSavesLeft(!quick);
    } catch (const std::exception& e) {
        Out::error("Cooking the saved scenes for the project's build failed: %s", e.what());
    }
    // a meta deleted alone gets its GUID back before the editor ends (the cache keeps it after a crash)
    if (assetDatabase.isOpen()) assetDatabase.writeMissingMetas();
    // nor does a file that arrived a moment ago stay without its GUID, unless it is still being written
    if (!quick) {
        for (const std::string& file : facade().settleAssetIdentities(std::chrono::seconds(3))) {
            Out::warning("%s is still being written by another program: it gets its GUIDs when the project is opened again", file.c_str());
        }
    }
    const bool collectsMaps = terrainMapsToCollect && !quick;
    if (!projectPath.empty() && (!keepBackups || collectsMaps)) {
        // a backup still being written would come back after the cleanup, or name a map that was moved away
        for (int i = 0; i < 200 && autosaveWritesInFlight->load() > 0; i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    if (!projectPath.empty() && !keepBackups) {
        SceneBackups::removeWrittenByThisRun(projectPath);
    }
    // after the backups: one still there may name a map, and so may a scene or a backup whose write is
    // not over. No undo is left to ask for one. (A stop by a signal is over at once, and leaves them to
    // the next session)
    if (collectsMaps && autosaveWritesInFlight->load() == 0 && !facade().isAnySceneSaving()) {
        TerrainEditWindow::collectUnusedTerrainMaps(&facade());
    }
    terrainMapsToCollect = false;
    autosaveScenes.clear();
}

void editor::Project::endProjectSession(bool keepBackups, bool quick) {
    impl->finishProjectSession(keepBackups, quick);
    // a clean end leaves no editor.lock behind (#594); a crash leaves one the next editor takes over
    if (impl->projectLock) impl->projectLock->releaseAndRemove();
    impl->projectLock.reset();
}
