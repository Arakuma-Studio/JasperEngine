// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "HtmlUiRenderSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::HtmlUiRenderSettingsCmd::HtmlUiRenderSettingsCmd(Project* project, const HtmlUiRenderSettings& newSettings):
    project(project), oldSettings(project->settings().getHtmlUiRenderSettings()), newSettings(newSettings){
}

bool editor::HtmlUiRenderSettingsCmd::execute(){
    project->settings().setHtmlUiRenderSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::HtmlUiRenderSettingsCmd::undo(){
    project->settings().setHtmlUiRenderSettings(oldSettings);
    project->saveProjectFile();
}
