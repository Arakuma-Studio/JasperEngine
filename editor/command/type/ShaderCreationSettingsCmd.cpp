// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ShaderCreationSettingsCmd.h"

#include "Project.h"
#include "project/ProjectShaders.h"

using namespace jasperengine;

editor::ShaderCreationSettingsCmd::ShaderCreationSettingsCmd(Project* project, const ShaderCreationProjectSettings& newSettings):
    project(project), oldSettings(project->shaders().getShaderCreationSettings()), newSettings(newSettings){
}

bool editor::ShaderCreationSettingsCmd::execute(){
    project->shaders().setShaderCreationSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::ShaderCreationSettingsCmd::undo(){
    project->shaders().setShaderCreationSettings(oldSettings);
    project->saveProjectFile();
}
