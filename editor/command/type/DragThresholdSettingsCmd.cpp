// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "DragThresholdSettingsCmd.h"
#include "project/ProjectSettings.h"
#include "project/ProjectCook.h"

using namespace jasperengine;

namespace {

    std::optional<float> chosenDragThreshold(const editor::Project& project){
        if (!project.settings().isDragThresholdChosen())
            return std::nullopt;
        return project.settings().getDragThreshold();
    }

}

editor::DragThresholdSettingsCmd::DragThresholdSettingsCmd(Project* project, std::optional<float> after)
    : project(project), before(chosenDragThreshold(*project)), after(after) {
}

bool editor::DragThresholdSettingsCmd::apply(std::optional<float> millimetres){
    // a refused save puts the previous value back, so memory and project.yaml never disagree
    const std::optional<float> previous = chosenDragThreshold(*project);
    project->settings().setDragThreshold(millimetres);
    if (!project->getProjectPath().empty() && !project->saveProjectFile()){
        project->settings().setDragThreshold(previous);
        return false;
    }
    // the exported game.json carries it
    project->cook().markGeneratedSourcesDirty();
    return true;
}

bool editor::DragThresholdSettingsCmd::execute(){
    return apply(after);
}

void editor::DragThresholdSettingsCmd::undo(){
    apply(before);
}

std::vector<editor::Command::Touched> editor::DragThresholdSettingsCmd::touchedPaths(bool) const{
    if (project->getProjectPath().empty())
        return {};
    return {{project->getProjectPath() / "project.yaml", false}};
}
