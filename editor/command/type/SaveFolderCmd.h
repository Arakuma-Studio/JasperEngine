// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"

#include <string>

namespace jasperengine::editor{

    class Project;

    // Project Settings > Player > Saved Data > Save Folder as one step of the project history. Setting the
    // folder it already has says that it is the chosen one, not just the project's name
    class SaveFolderCmd: public Command{
    private:
        Project* project;
        std::string oldFolder, newFolder;
        bool oldFromName;

    public:
        SaveFolderCmd(Project* project, const std::string& folder);

        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }

        std::string describe() const override { return "Change Save Folder"; }
        const char* typeName() const override { return "SaveFolderCmd"; }
    };

}
