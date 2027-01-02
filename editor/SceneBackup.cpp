// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SceneBackup.h"
#include "log/LogFormatCheck.h"

#include "DocumentFile.h"
#include "EditorVersion.h"
#include "Out.h"
#include "io/AtomicFile.h"
#include "util/FileUtils.h"

#include "json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>
#include <system_error>

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // "scenes/Level1.scene" on every platform
    std::string genericUtf8(const fs::path& path) {
        std::string text = FileUtils::pathToUtf8(path);
        std::replace(text.begin(), text.end(), '\\', '/');
        return text;
    }

    const char* kindDirectory(BackupKind kind) {
        switch (kind) {
            case BackupKind::Scene: return "scenes";
            case BackupKind::Untitled: return "untitled";
            case BackupKind::Prefab: return "prefabs";
            case BackupKind::Voxel: return "voxels";
            case BackupKind::Code: return "code";
        }
        return "scenes";
    }

    // This run of the editor, in every backup it writes. Its process number does not say it: a crashed
    // editor can have had the same one (after a restart of the system, in a container). A name of its own
    // holds where the system tells no start time, and in the copies Save Project As makes
    const std::string& thisRun() {
        static const std::string run = []() {
            std::random_device random;
            std::string text;
            for (int i = 0; i < 4; i++) {
                char part[9];
                std::snprintf(part, sizeof(part), "%08x", (unsigned int)random());
                text += part;
            }
            return text;
        }();
        return run;
    }

    bool writtenHere(const SceneBackupInfo& info) {
        return info.pid == io::currentProcessId() && info.run == thisRun();
    }

    // Whether the editor that wrote a backup, another one or this one, is still working with it
    bool writerRuns(const SceneBackupInfo& info) {
        if (info.pid == io::currentProcessId()) return writtenHere(info);
        const io::WriterState state = io::writerState(info.pid, info.pidStart, info.savedAtEpoch);
        if (state == io::WriterState::Unknown) {
            // offering it could offer what an open editor is still working on
            Out::warning("The auto-saved copy \"%s\" is not offered: process %lld may be the editor that wrote it, and the system does not say.",
                         genericUtf8(info.backup.filename()).c_str(), (long long)info.pid);
        }
        return state != io::WriterState::Gone;
    }

    std::tm localTime(std::time_t time) {
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &time);
#else
        localtime_r(&time, &local);
#endif
        return local;
    }

    JE_STRFTIME_FORMAT(2) std::string formatTime(std::time_t time, const char* format) {
        const std::tm local = localTime(time);
        char buffer[40];
        std::strftime(buffer, sizeof(buffer), format, &local);
        return buffer;
    }

    // backup/stale/<relative path>.<timestamp>, free of collisions
    fs::path stalePath(const fs::path& projectPath, const fs::path& source) {
        const fs::path base = SceneBackups::root(projectPath) / "stale" / source;
        const std::string stamp = formatTime(std::time(nullptr), "%Y%m%d-%H%M%S");
        fs::path candidate = base;
        candidate += "." + stamp;
        std::error_code ec;
        for (int n = 1; fs::exists(candidate, ec) && n < 1000; n++) {
            candidate = base;
            candidate += "." + stamp + "-" + std::to_string(n);
        }
        return candidate;
    }

    bool moveFile(const fs::path& from, const fs::path& to) {
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        return io::renameWithRetry(from, to, ec);
    }

    // Every backup of a kind that has its sidecar, as the sidecar tells it
    template <typename Visit>
    void forEachBackup(const fs::path& projectPath, BackupKind kind, const Visit& visit) {
        const fs::path base = SceneBackups::root(projectPath) / kindDirectory(kind);
        std::error_code ec;
        if (!fs::is_directory(base, ec)) return;
        for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code entryEc;
            if (!it->is_regular_file(entryEc) || it->path().extension() == ".json" || io::isTemporarySiblingName(it->path().filename().string()))
                continue;
            SceneBackupInfo info;
            if (!SceneBackups::readSidecar(it->path(), info)) continue;
            info.kind = kind;
            visit(info);
        }
    }

}

std::string SceneBackupInfo::savedAtClock() const {
    return savedAtEpoch > 0 ? formatTime((std::time_t)savedAtEpoch, "%H:%M:%S") : std::string();
}

fs::path SceneBackups::root(const fs::path& projectPath) {
    return projectPath / ".jasperengine" / "backup";
}

fs::path SceneBackups::backupPath(const fs::path& projectPath, BackupKind kind, const fs::path& source, uint32_t sceneId) {
    if (kind == BackupKind::Untitled)
        return root(projectPath) / kindDirectory(kind) / (std::to_string(sceneId) + ".scene");
    fs::path backup = root(projectPath) / kindDirectory(kind) / source.lexically_normal();
    // (a .json the Code Editor has open is not another backup's sidecar)
    if (kind == BackupKind::Code)
        backup += ".backup";
    return backup;
}

fs::path SceneBackups::sidecarPath(const fs::path& backup) {
    fs::path sidecar = backup;
    sidecar += ".json";
    return sidecar;
}

bool SceneBackups::write(const fs::path& projectPath, BackupKind kind, const fs::path& source, uint32_t sceneId,
        const std::string& bytes, const std::string& baseSha1, int formatVersion) {
    const fs::path backup = backupPath(projectPath, kind, source, sceneId);
    const std::time_t now = std::time(nullptr);
    nlohmann::ordered_json sidecar;
    sidecar["source"] = genericUtf8(source);
    sidecar["base_sha1"] = baseSha1;
    sidecar["saved_at"] = formatTime(now, "%Y-%m-%dT%H:%M:%S");
    sidecar["saved_at_epoch"] = (int64_t)now;
    sidecar["format_version"] = formatVersion;
    sidecar["editor_version"] = JASPERENGINE_EDITOR_VERSION;
    sidecar["pid"] = io::currentProcessId();
    sidecar["pid_start"] = io::processStartId(io::currentProcessId());
    sidecar["run"] = thisRun();
    if (kind == BackupKind::Untitled)
        sidecar["scene_id"] = sceneId;

    // the backup first: a sidecar always describes a complete backup
    io::WriteResult written = DocumentFiles::write(backup, bytes);
    if (written.ok())
        written = DocumentFiles::write(sidecarPath(backup), sidecar.dump(2) + "\n");
    if (!written.ok()) {
        Out::warning("Auto Save could not write \"%s\": %s", FileUtils::pathToUtf8(backup).c_str(), io::describeWriteError(written).c_str());
        return false;
    }
    return true;
}

bool SceneBackups::readSidecar(const fs::path& backup, SceneBackupInfo& info) {
    std::string text;
    if (!DocumentFiles::readBytes(sidecarPath(backup), text))
        return false;
    try {
        const nlohmann::json sidecar = nlohmann::json::parse(text);
        info.backup = backup;
        info.source = FileUtils::pathFromUtf8(sidecar.value("source", std::string()));
        info.baseSha1 = sidecar.value("base_sha1", std::string());
        info.savedAt = sidecar.value("saved_at", std::string());
        info.savedAtEpoch = sidecar.value("saved_at_epoch", (int64_t)0);
        info.formatVersion = sidecar.value("format_version", 0);
        info.editorVersion = sidecar.value("editor_version", std::string());
        info.pid = sidecar.value("pid", (int64_t)0);
        info.pidStart = sidecar.value("pid_start", std::string());
        info.run = sidecar.value("run", std::string());
        info.sceneId = sidecar.value("scene_id", 0u);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool SceneBackups::readBackup(const SceneBackupInfo& info, std::string& bytes) {
    return DocumentFiles::readBytes(info.backup, bytes);
}

bool SceneBackups::discard(const fs::path& backup) {
    std::error_code ec;
    const bool removed = fs::remove(backup, ec);
    fs::remove(sidecarPath(backup), ec);
    return removed;
}

bool SceneBackups::discard(const fs::path& projectPath, BackupKind kind, const fs::path& source, uint32_t sceneId) {
    return discard(backupPath(projectPath, kind, source, sceneId));
}

SceneBackupInfo SceneBackups::scan(const fs::path& projectPath, const fs::path& source, BackupKind kind) {
    SceneBackupInfo info;
    info.kind = kind;
    info.source = source;
    const fs::path backup = backupPath(projectPath, kind, source);
    std::error_code ec;
    if (!fs::is_regular_file(backup, ec) || !readSidecar(backup, info)) {
        return info;
    }
    info.source = source;
    // a running editor (another instance, or this one) is still working with it
    if (writerRuns(info)) {
        info.status = BackupStatus::None;
        return info;
    }

    const auto setStale = [&](const char* why) {
        const fs::path target = stalePath(projectPath, source);
        if (moveFile(backup, target)) {
            moveFile(sidecarPath(backup), sidecarPath(target));
            info.backup = target;
            Out::warning("The auto-saved copy of \"%s\" %s and was set aside: %s",
                         genericUtf8(source).c_str(), why, FileUtils::pathToUtf8(target).c_str());
        }
        info.status = BackupStatus::Stale;
    };

    std::string fileBytes;
    const bool fileExists = DocumentFiles::readBytes(projectPath / source, fileBytes);
    const std::string fileSha1 = fileExists ? DocumentFiles::sha1(fileBytes) : std::string();
    if (!fileExists || fileSha1 != info.baseSha1) {
        // the file changed since the backup was made (a pull, another editor): set aside
        setStale("belongs to a file that is gone, changed or cannot be read");
        return info;
    }

    std::string backupBytes;
    if (!DocumentFiles::readBytes(backup, backupBytes)) {
        // it may hold the only copy of unsaved work, and the next auto save would write over it here
        setStale("cannot be read");
        return info;
    }
    if (backupBytes == fileBytes) {
        // nothing in it the file does not have
        discard(backup);
        info.status = BackupStatus::None;
        return info;
    }
    info.status = BackupStatus::Usable;
    return info;
}

std::vector<SceneBackupInfo> SceneBackups::list(const fs::path& projectPath) {
    std::vector<SceneBackupInfo> backups;
    for (const BackupKind kind : {BackupKind::Scene, BackupKind::Untitled, BackupKind::Prefab, BackupKind::Code}) {
        forEachBackup(projectPath, kind, [&](SceneBackupInfo& info) {
            if (info.kind == BackupKind::Untitled) {
                info.status = !writtenHere(info) && writerRuns(info) ? BackupStatus::None : BackupStatus::Usable;
            } else if (!writtenHere(info) && writerRuns(info)) {
                info.status = BackupStatus::None;
            } else {
                const std::string fileSha1 = DocumentFiles::fileSha1(projectPath / info.source);
                info.status = fileSha1 == info.baseSha1 ? BackupStatus::Usable : BackupStatus::Stale;
            }
            backups.push_back(std::move(info));
        });
    }
    return backups;
}

std::vector<SceneBackupInfo> SceneBackups::orphanedUntitled(const fs::path& projectPath) {
    std::vector<SceneBackupInfo> orphans;
    for (SceneBackupInfo& info : list(projectPath)) {
        // (the listing asked whether the writer runs; asking again would warn twice)
        if (info.kind == BackupKind::Untitled && info.status == BackupStatus::Usable && !writtenHere(info))
            orphans.push_back(std::move(info));
    }
    return orphans;
}

size_t SceneBackups::removeWrittenByThisRun(const fs::path& projectPath) {
    // (a volume's copies are its scene's, and no listing shows them)
    std::vector<fs::path> written;
    for (const BackupKind kind : {BackupKind::Scene, BackupKind::Untitled, BackupKind::Prefab, BackupKind::Voxel, BackupKind::Code}) {
        forEachBackup(projectPath, kind, [&](SceneBackupInfo& info) {
            if (writtenHere(info)) written.push_back(info.backup);
        });
    }
    return (size_t)std::count_if(written.begin(), written.end(), [](const fs::path& backup) { return discard(backup); });
}
