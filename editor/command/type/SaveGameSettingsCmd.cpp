// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SaveGameSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::SaveGameSettingsCmd::SaveGameSettingsCmd(Project* project, const SaveGameSettings& newSettings):
    project(project), oldSettings(project->settings().getSaveGameSettings()), newSettings(newSettings){
}

bool editor::SaveGameSettingsCmd::execute(){
    project->settings().setSaveGameSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::SaveGameSettingsCmd::undo(){
    project->settings().setSaveGameSettings(oldSettings);
    project->saveProjectFile();
}
