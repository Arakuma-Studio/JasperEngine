// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TransitionSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::TransitionSettingsCmd::TransitionSettingsCmd(Project* project, const jasperengine::pixelart::TransitionDefaults& newSettings):
    project(project), oldSettings(project->settings().getTransitionDefaults()), newSettings(newSettings){
}

bool editor::TransitionSettingsCmd::execute(){
    project->settings().setTransitionDefaults(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::TransitionSettingsCmd::undo(){
    project->settings().setTransitionDefaults(oldSettings);
    project->saveProjectFile();
}
