// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DeviceSettingsCmd.h"

#include "Project.h"
#include "project/PlatformDefaultValues.h"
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

editor::PlatformDefaultsCmd::PlatformDefaultsCmd(Project* project, PlatformDefaultsMode mode):
    project(project), oldValues(std::make_unique<PlatformDefaultValues>(PlatformDefaultValues::of(*project))),
    newValues(std::make_unique<PlatformDefaultValues>(oldValues->withMode(mode))){
}

editor::PlatformDefaultsCmd::~PlatformDefaultsCmd() = default;

void editor::PlatformDefaultsCmd::replace(const PlatformDefaultValues& from, const PlatformDefaultValues& to){
    PlatformDefaultValues::of(*project).replaced(from, to).apply(*project);
    project->cook().markGeneratedSourcesDirty();
    project->saveProjectFile();
}

bool editor::PlatformDefaultsCmd::execute(){
    replace(*oldValues, *newValues);
    return true;
}

void editor::PlatformDefaultsCmd::undo(){
    replace(*newValues, *oldValues);
}
