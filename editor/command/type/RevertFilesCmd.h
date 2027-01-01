// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// A version control revert as an undoable command, after OpenEngine's VcsRevertCommand
// (Apps/Editor/Include/UndoRedo/VcsRevertCommand.h, MIT, Copyright (c) 2026 Gamecrafters Guild
// Limited and contributors; NOTICE.md). Theirs backs up to memory and ignores failures; this one
// backs up to disk, takes the .meta along, reloads open scenes and reports failure.

#pragma once

#include "command/Command.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;

    // The files a version control revert replaces, as they were before it and as it left them: copies in
    // .jasperengine/vcs-backup/<id>/before and /after, under the files' paths in the repository. The folder
    // is deleted only once it is settled: nothing in it is the only copy of what a file should hold. That is
    // marked on the disk too, so a project close or a crash in between keeps the others.
    class RevertBackup {
    public:
        struct File {
            std::filesystem::path path;      // absolute
            std::string key;                 // its path below the repository root
            bool before = false;             // the file existed before the revert
            bool after = false;              // ... and after it
        };

        RevertBackup() = default;
        RevertBackup(const Project& project, std::filesystem::path root, std::vector<File> files);

        // Copies the files as they are now to a side
        bool copy(bool after, std::string& error);
        // Gives the files a side's bytes again (those that hold them stay untouched) and lists the written ones
        // in `changed`. Returns those it could not, with why for the first; the backup is then not settled
        std::vector<size_t> put(bool after, std::vector<std::filesystem::path>& changed, std::string& why);
        // Settled: every file holds what it should, or the whole revert is one undo step
        void settle(bool settled);
        bool isSettled() const { return settled; }
        // Deletes the folder
        void remove();

        // What put(false) left, and where the files from before the revert are
        std::string leftText(const std::vector<size_t>& left) const;
        // Where they are after a revert that has no undo step
        std::string keptText() const;

        const std::vector<File>& getFiles() const { return files; }
        const std::filesystem::path& getDir() const { return dir; }
        // For the disk, not for a message: below the backup's folder a path can pass Windows' MAX_PATH
        std::filesystem::path copyPath(bool after, size_t index) const;

        // A project close: the settled folders go, the others stay
        static void removeSettled(const std::filesystem::path& backupsDir);

    private:
        bool keepsOld() const;   // some of the files existed before the revert
        bool holds(bool after, size_t index) const;
        std::string names(const std::vector<size_t>& which) const;

        std::filesystem::path dir;
        std::filesystem::path root;
        std::vector<File> files;
        bool settled = false;
    };

    // "Revert N files" (docs/specs/S29-version-control.md R11). The revert itself ran before the command
    // was made (VcsEditorOps::revertFiles: a process, never on the main thread), so the first
    // execute only reloads what it changed; undo writes the "before" copies back through atomic
    // writes, redo the "after" ones. The backup goes when the command leaves the history (the
    // undo cap, a project close), unless an undo that failed left files only it still has.
    class RevertFilesCmd : public Command {
    public:
        // backup: both sides of the reverted files and their .meta sidecars; reverted: how many files the
        // user reverted (the name)
        RevertFilesCmd(Project* project, RevertBackup backup, size_t reverted);
        ~RevertFilesCmd() override;

        bool execute() override;
        void undo() override;
        std::string failure() const override { return redoProblem; }
        std::vector<StepFile> stepFiles(bool undo) const override;
        bool writesOnlyFiles() const override { return true; }

        std::string describe() const override;
        const char* typeName() const override { return "RevertFilesCmd"; }
        size_t memoryBytes() const override;

        const std::filesystem::path& getBackupDir() const { return backup.getDir(); }

        // After the files changed on disk: the open scenes and prefabs among them read again,
        // the other assets reloaded (the hot reload)
        static void reloadChanged(Project* project, const std::vector<std::filesystem::path>& paths);

    private:
        Project* project;
        RevertBackup backup;
        size_t reverted;
        bool firstRun = true;
        std::string redoProblem;
    };

}
