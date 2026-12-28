// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "NavigationSettingsCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::NavigationSettingsCmd::NavigationSettingsCmd(Project* project, const NavigationProjectSettings& newSettings, std::string name):
    project(project), oldSettings(project->settings().getNavigationSettings()), newSettings(newSettings), name(std::move(name)) {
}

bool editor::NavigationSettingsCmd::execute() {
    project->settings().setNavigationSettings(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::NavigationSettingsCmd::undo() {
    project->settings().setNavigationSettings(oldSettings);
    project->saveProjectFile();
}
