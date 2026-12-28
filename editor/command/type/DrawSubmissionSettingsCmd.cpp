// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DrawSubmissionSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::DrawSubmissionSettingsCmd::DrawSubmissionSettingsCmd(Project* project, const DrawSubmissionSettings& newSettings):
    project(project), oldSettings(project->settings().getDrawSubmissionSettings()), newSettings(newSettings){
}

bool editor::DrawSubmissionSettingsCmd::execute(){
    project->settings().setDrawSubmissionSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::DrawSubmissionSettingsCmd::undo(){
    project->settings().setDrawSubmissionSettings(oldSettings);
    project->saveProjectFile();
}
