// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Missing Assets actions (S04 R16), on the project history: Retarget All (a former GUID
// added to the chosen asset, so every reference to the missing one resolves to it, no
// referrer rewritten), Retarget Selected and Clear (the chosen fields rewritten).

#pragma once

#include "command/Command.h"
#include "command/CommandNames.h"
#include "asset/AssetRefEditor.h"
#include "asset/Guid.h"

#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;

    // What a command did, for the caller (MCP): it outlives a command the history drops
    struct AssetRefCmdReport {
        std::string error;
        std::vector<std::string> filesWritten;
    };

    class AddFormerGuidCmd : public Command {
    public:
        AddFormerGuidCmd(Project* project, std::filesystem::path assetPath, const Guid& formerGuid,
                         std::shared_ptr<AssetRefCmdReport> report = nullptr);
        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }
        // "Retarget References to hero.png" (Missing Assets: Retarget All, Keep)
        std::string describe() const override {
            return CommandNames::clip("Retarget References to " + CommandNames::file(assetPath));
        }
        const char* typeName() const override { return "AddFormerGuidCmd"; }

    private:
        // What the undo cannot read off the references any more: the path they have now, and the plain ones
        void learnReferences();

        Project* project;
        std::filesystem::path assetPath;
        Guid formerGuid;
        std::string lastPath;               // project-relative; "" when nothing references the GUID
        std::set<std::string> plainPaths;   // "<document>|<locator>" of those that hold a path and no GUID
        std::shared_ptr<AssetRefCmdReport> report;
    };

    class RetargetAssetRefsCmd : public Command {
    public:
        // newRef: project-relative path + GUID; empty clears the fields
        RetargetAssetRefsCmd(Project* project, std::vector<AssetRefTarget> targets, AssetRef newRef,
                             std::shared_ptr<AssetRefCmdReport> report = nullptr);
        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }
        std::vector<StepFile> stepFiles(bool undo) const override;
        // (a loaded document's fields are edited in memory)
        bool writesOnlyFiles() const override;
        bool canLeaveFiles() const override { return true; }
        std::string failure() const override { return report->error; }
        size_t memoryBytes() const override;
        // "Retarget 3 References to rock.png" / "Clear 2 References"
        std::string describe() const override {
            const std::string count = targets.size() == 1 ? std::string("Reference")
                                                          : std::to_string(targets.size()) + " References";
            if (newRef.path.empty()) return "Clear " + count;
            return CommandNames::clip("Retarget " + count + " to " + CommandNames::file(newRef.path));
        }
        const char* typeName() const override { return "RetargetAssetRefsCmd"; }

    private:
        Project* project;
        std::vector<AssetRefTarget> targets;
        AssetRef newRef;
        std::vector<AssetRefEditor::Undo> undoData;     // of the last execute, kept after its undo for the redo's comparison
        std::shared_ptr<AssetRefCmdReport> report;
    };

}
