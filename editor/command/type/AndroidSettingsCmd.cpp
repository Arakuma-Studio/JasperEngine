// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AndroidSettingsCmd.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::AndroidSettingsCmd::AndroidSettingsCmd(Project* project, const AndroidProjectSettings& newSettings):
    project(project), oldSettings(project->settings().getAndroidProjectSettings()), newSettings(newSettings){
}

bool editor::AndroidSettingsCmd::execute(){
    project->settings().getAndroidProjectSettings() = newSettings;
    project->saveProjectFile();
    return true;
}

void editor::AndroidSettingsCmd::undo(){
    project->settings().getAndroidProjectSettings() = oldSettings;
    project->saveProjectFile();
}
