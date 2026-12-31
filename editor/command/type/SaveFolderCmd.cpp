// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SaveFolderCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::SaveFolderCmd::SaveFolderCmd(Project* project, const std::string& folder):
    project(project), oldFolder(project->settings().getSaveFolderId()), newFolder(folder),
    oldFromName(project->settings().isSaveFolderFromName()){
}

bool editor::SaveFolderCmd::execute(){
    project->settings().setSaveFolderId(newFolder);
    project->saveProjectFile();
    return true;
}

void editor::SaveFolderCmd::undo(){
    project->settings().setSaveFolderId(oldFolder, oldFromName);
    project->saveProjectFile();
}
