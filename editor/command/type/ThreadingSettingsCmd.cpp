// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ThreadingSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::ThreadingSettingsCmd::ThreadingSettingsCmd(Project* project, const ThreadingProjectSettings& newSettings):
    project(project), oldSettings(project->settings().getThreadingSettings()), newSettings(newSettings){
}

bool editor::ThreadingSettingsCmd::execute(){
    project->settings().setThreadingSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::ThreadingSettingsCmd::undo(){
    project->settings().setThreadingSettings(oldSettings);
    project->saveProjectFile();
}
