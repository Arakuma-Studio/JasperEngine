// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ModelSettingsCmd.h"

#include "Project.h"
#include "project/ProjectModels.h"

using namespace jasperengine;

editor::ModelSettingsCmd::ModelSettingsCmd(Project* project, const ModelProjectSettings& newSettings, std::string name):
    project(project), oldSettings(project->models().getModelSettings()), newSettings(newSettings), name(std::move(name)) {
}

bool editor::ModelSettingsCmd::execute() {
    project->models().setModelSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::ModelSettingsCmd::undo() {
    project->models().setModelSettings(oldSettings);
    project->saveProjectFile();
}
