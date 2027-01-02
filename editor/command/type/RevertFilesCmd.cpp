// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "RevertFilesCmd.h"

#include "DocumentFile.h"
#include "EditorHost.h"
#include "Out.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "command/UndoOrigin.h"
#include "export/ExportFiles.h"
#include "io/AtomicFile.h"
#include "reload/HotReloadService.h"
#include "util/FileUtils.h"
#include "vcs/VcsService.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>

using namespace jasperengine;
namespace fs = std::filesystem;

namespace {

    std::atomic<uint64_t> backupCounter{0};

    // In a settled backup's folder (RevertBackup)
    constexpr const char* SETTLED = "settled";

    bool readBytes(const fs::path& path, std::string& out) {
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        std::ifstream in(path, std::ios::binary);
        if (ec || !in) return false;
        std::ostringstream content;
        content << in.rdbuf();
        out = content.str();
        return out.size() == size;
    }

    // A link's own type, not its target's: a link is never one of the files this copies, compares or writes through
    fs::file_type typeOf(const fs::path& path, std::error_code& ec) {
        const fs::file_type type = fs::symlink_status(path, ec).type();
        if (type == fs::file_type::not_found) ec.clear();
        return type;
    }

    // Whether the file holds the copy's bytes, a block of each in memory
    bool holdsCopy(const fs::path& path, const fs::path& copy) {
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (ec || size != fs::file_size(copy, ec) || ec) return false;
        std::ifstream a(path, std::ios::binary), b(copy, std::ios::binary);
        std::vector<char> blockA(1 << 16), blockB(1 << 16);
        while (a && b) {
            a.read(blockA.data(), static_cast<std::streamsize>(blockA.size()));
            b.read(blockB.data(), static_cast<std::streamsize>(blockB.size()));
            if (a.gcount() != b.gcount() || !std::equal(blockA.begin(), blockA.begin() + a.gcount(), blockB.begin())) return false;
        }
        return a.eof() && b.eof();
    }

}

editor::RevertBackup::RevertBackup(const Project& project, fs::path root, std::vector<File> files)
        : root(std::move(root)), files(std::move(files)) {
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    dir = project.getVcsBackupDir() /
          (std::to_string(stamp) + "-" + std::to_string(io::currentProcessId()) + "-" + std::to_string(backupCounter++));
}

fs::path editor::RevertBackup::copyPath(bool after, size_t index) const {
    return exportfiles::longPath(dir / (after ? "after" : "before") / FileUtils::pathFromUtf8(files[index].key));
}

bool editor::RevertBackup::copy(bool after, std::string& error) {
    for (size_t i = 0; i < files.size(); i++) {
        File& file = files[i];
        std::error_code ec;
        const fs::file_type type = typeOf(file.path, ec);
        const bool exists = type != fs::file_type::not_found;
        if (type == fs::file_type::symlink) {
            error = "could not back up " + FileUtils::pathToUtf8(file.path) + ": it is a link";
            return false;
        }
        if (!ec && exists) {
            const fs::path to = copyPath(after, i);
            fs::create_directories(to.parent_path(), ec);
            fs::copy_file(file.path, to, fs::copy_options::overwrite_existing, ec);
            // (a copy that is not whole would be found out only by the undo that needs it)
            if (!ec && !holdsCopy(file.path, to)) ec = std::make_error_code(std::errc::io_error);
        }
        if (ec) {
            error = "could not back up " + FileUtils::pathToUtf8(file.path) + ": " + ec.message();
            return false;
        }
        (after ? file.after : file.before) = exists;
    }
    if (!after) settle(!keepsOld());
    return true;
}

bool editor::RevertBackup::keepsOld() const {
    return std::any_of(files.begin(), files.end(), [](const File& file) { return file.before; });
}

bool editor::RevertBackup::holds(bool after, size_t index) const {
    const File& file = files[index];
    std::error_code ec;
    const fs::file_type type = typeOf(file.path, ec);
    if (after ? file.after : file.before) return type == fs::file_type::regular && holdsCopy(file.path, copyPath(after, index));
    return type == fs::file_type::not_found && !ec;
}

std::vector<size_t> editor::RevertBackup::put(bool after, std::vector<fs::path>& changed, std::string& why) {
    std::vector<size_t> left;
    // (until they all are: a crash in between leaves some of them only here)
    settle(false);
    for (size_t i = 0; i < files.size(); i++) {
        if (holds(after, i)) continue;
        const File& file = files[i];
        std::string error, bytes;
        if (!(after ? file.after : file.before)) {
            std::error_code ec;
            fs::remove(file.path, ec);
            if (ec) error = ec.message();
        } else if (!readBytes(copyPath(after, i), bytes)) {
            error = "its copy in " + FileUtils::pathToUtf8(dir) + " could not be read";
        } else {
            // (the write goes through a link, into a file that is not one of these)
            std::error_code ec;
            if (typeOf(file.path, ec) == fs::file_type::symlink) fs::remove(file.path, ec);
            if (ec) {
                error = ec.message();
            } else {
                // S03: the copy replaces the file atomically (a crash leaves either version)
                const io::WriteResult written = io::writeFileAtomic(file.path, bytes);
                if (!written.ok()) error = io::describeWriteError(written);
            }
        }
        if (error.empty()) {
            changed.push_back(file.path);
            continue;
        }
        error = "\"" + file.key + "\": " + error;
        Out::error("Couldn't restore %s", error.c_str());
        if (left.empty()) why = error;
        left.push_back(i);
    }
    settle(std::none_of(left.begin(), left.end(), [this](size_t i) { return files[i].before; }));
    return left;
}

void editor::RevertBackup::settle(bool value) {
    settled = value;
    const fs::path mark = exportfiles::longPath(dir / SETTLED);
    std::error_code ec;
    // (a mark that cannot be written only keeps the folder)
    if (settled) io::writeFileAtomic(mark, "", {.durability = io::Durability::Cache});
    else fs::remove(mark, ec);
}

void editor::RevertBackup::remove() {
    std::error_code ec;
    if (!dir.empty()) fs::remove_all(exportfiles::longPath(dir), ec);
}

void editor::RevertBackup::removeSettled(const fs::path& backupsDir) {
    const fs::path root = exportfiles::longPath(backupsDir);
    std::error_code ec;
    std::vector<fs::path> settled;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unmarked;
        if (fs::exists(it->path() / SETTLED, unmarked)) settled.push_back(it->path());
    }
    for (const fs::path& dir : settled) fs::remove_all(dir, ec);
    // (only when it is empty)
    fs::remove(root, ec);
}

std::string editor::RevertBackup::names(const std::vector<size_t>& which) const {
    constexpr size_t MOST = 8;
    std::string text;
    for (size_t i = 0; i < std::min(which.size(), MOST); i++) text += (i ? ", " : "") + files[which[i]].key;
    return which.size() > MOST ? text + " and " + std::to_string(which.size() - MOST) + " more" : text;
}

std::string editor::RevertBackup::leftText(const std::vector<size_t>& left) const {
    std::vector<size_t> old, made;
    for (const size_t i : left) (files[i].before ? old : made).push_back(i);
    const std::string where = FileUtils::pathToShownUtf8(root);
    std::string text;
    if (!old.empty()) {
        text += " These files were changed by the revert and could not be put back: " + names(old) + ". Their old files are kept in " +
                FileUtils::pathToShownUtf8(dir / "before") + ": copy them over those in " + where + ".";
    }
    if (!made.empty()) text += " These files came with the revert and could not be removed: " + names(made) + ". Delete them in " + where + ".";
    return text;
}

std::string editor::RevertBackup::keptText() const {
    std::vector<size_t> old;
    for (size_t i = 0; i < files.size(); i++) {
        if (files[i].before) old.push_back(i);
    }
    if (old.empty()) return std::string();
    return " These files were changed by the revert: " + names(old) + ". Their old files are kept in " + FileUtils::pathToShownUtf8(dir / "before") +
           ": copy them over those in " + FileUtils::pathToShownUtf8(root) + " to get them back.";
}

editor::RevertFilesCmd::RevertFilesCmd(Project* project, RevertBackup backup, size_t reverted)
        : project(project), backup(std::move(backup)), reverted(reverted) {
}

editor::RevertFilesCmd::~RevertFilesCmd() {
    // the command leaves the history (trimmed, cleared, the project closed): its copies go, but for
    // those of files that should have them and do not
    if (backup.isSettled()) backup.remove();
}

void editor::RevertFilesCmd::reloadChanged(Project* project, const std::vector<fs::path>& paths) {
    if (!project || paths.empty()) return;
    // the assets first (a prefab's instances in the open scenes), quietly: the editor made
    // these changes itself
    HotReloadService& reload = HotReloadService::get();
    if (reload.getProject() == project) {
        ApplyOptions options;
        options.force = true;
        options.quiet = true;
        reload.apply(ChangeSet::fromPaths(paths), options);
    }
    // then the open documents among them read their files again
    std::vector<uint32_t> documents;
    for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
        if (sceneProject->filepath.empty()) continue;
        fs::path file = sceneProject->filepath;
        if (file.is_relative()) file = project->getProjectPath() / file;
        for (const fs::path& path : paths) {
            if (file.lexically_normal() == path.lexically_normal()) documents.push_back(sceneProject->id);
        }
    }
    for (uint32_t sceneId : documents) {
        std::string error;
        if (!project->reloadSceneFromDisk(sceneId, &error)) Out::error("Revert: %s", error.c_str());
        if (reload.getProject() == project) reload.keepMine(sceneId);
    }
}

bool editor::RevertFilesCmd::execute() {
    redoProblem.clear();
    std::vector<fs::path> changed;
    if (firstRun) {
        // the revert ran already: what it changed reads its files again
        firstRun = false;
        backup.settle(true);
        for (const RevertBackup::File& file : backup.getFiles()) changed.push_back(file.path);
        reloadChanged(project, changed);
        return true;
    }
    std::string why, ignored;
    if (!backup.put(true, changed, why).empty()) {
        // a redo that fails is not taken: what it reverted goes back
        const std::vector<size_t> left = backup.put(false, changed, ignored);
        redoProblem = "The files could not be reverted again: " + why + "." + (left.empty() ? " No file was changed." : backup.leftText(left));
    }
    reloadChanged(project, changed);
    if (project) project->getVcs().wake();
    return redoProblem.empty();
}

void editor::RevertFilesCmd::undo() {
    std::vector<fs::path> changed;
    std::string why;
    const std::vector<size_t> left = backup.put(false, changed, why);
    reloadChanged(project, changed);
    if (project) project->getVcs().wake();
    if (left.empty()) return;
    // the history counts the step undone: the next step made drops it, and the folder outlives it
    undoProblem = "The revert could not be undone for every file: " + why + "." + backup.leftText(left) + " Or Redo, then Undo, to try again";
    if (UndoOriginScope::current().kind != UndoOriginKind::Agent) getEditorHost().registerAlert("Undo Incomplete", undoProblem + ".");
}

std::vector<editor::StepFile> editor::RevertFilesCmd::stepFiles(bool undo) const {
    // (compared here: the copies are on disk because together they can be larger than the memory)
    std::vector<StepFile> out;
    if (firstRun) return out;
    const std::vector<RevertBackup::File>& files = backup.getFiles();
    for (size_t i = 0; i < files.size(); i++) {
        std::error_code ec;
        const fs::file_type type = typeOf(files[i].path, ec);
        if (type == fs::file_type::not_found) continue;
        // (a link there, whatever it points to, came since: neither side ever has one)
        if (type == fs::file_type::regular) {
            const bool left = undo ? files[i].after : files[i].before;
            const bool next = undo ? files[i].before : files[i].after;
            if (left && holdsCopy(files[i].path, backup.copyPath(undo, i))) continue;
            if (next && holdsCopy(files[i].path, backup.copyPath(!undo, i))) continue;
            const auto sha1Of = [&](bool exists, bool after) { return exists ? DocumentFiles::fileSha1(backup.copyPath(after, i)) : std::string(); };
            const std::string now = DocumentFiles::fileSha1(files[i].path);
            if (assetio::madeByOwnWrites(now, sha1Of(left, undo)) || assetio::madeByOwnWrites(now, sha1Of(next, !undo))) continue;
        }
        StepFile file;
        file.path = files[i].path;
        file.changed = true;
        out.push_back(std::move(file));
    }
    return out;
}

std::string editor::RevertFilesCmd::describe() const {
    return "Revert " + std::to_string(reverted) + (reverted == 1 ? " file" : " files");
}

size_t editor::RevertFilesCmd::memoryBytes() const {
    size_t bytes = sizeof(*this) + backup.getDir().native().size();
    for (const RevertBackup::File& file : backup.getFiles()) bytes += sizeof(file) + file.path.native().size() + file.key.size();
    return bytes;
}
