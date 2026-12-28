// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DeviceSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"
#include "project/ProjectCook.h"

using namespace jasperengine;

editor::DeviceSettingsCmd::DeviceSettingsCmd(Project* project, const DeviceSettings& newSettings):
    project(project), oldSettings(project->settings().getDeviceSettings()), newSettings(newSettings){
}

bool editor::DeviceSettingsCmd::execute(){
    project->settings().setDeviceSettings(newSettings);
    // the standalone build's main.cpp bakes them in
    project->cook().markGeneratedSourcesDirty();
    project->saveProjectFile();
    return true;
}

void editor::DeviceSettingsCmd::undo(){
    project->settings().setDeviceSettings(oldSettings);
    project->cook().markGeneratedSourcesDirty();
    project->saveProjectFile();
}
