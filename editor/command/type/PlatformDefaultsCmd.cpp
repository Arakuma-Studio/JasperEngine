// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "PlatformDefaultsCmd.h"

#include "Project.h"
#include "project/ProjectCook.h"

using namespace jasperengine;

editor::PlatformDefaultsCmd::PlatformDefaultsCmd(Project* project, PlatformDefaultsMode mode):
    project(project), oldValues(PlatformDefaultValues::of(*project)), newValues(oldValues.withMode(mode)){
}

void editor::PlatformDefaultsCmd::replace(const PlatformDefaultValues& from, const PlatformDefaultValues& to){
    PlatformDefaultValues::of(*project).replaced(from, to).apply(*project);
    project->cook().markGeneratedSourcesDirty();
    project->saveProjectFile();
}

bool editor::PlatformDefaultsCmd::execute(){
    replace(oldValues, newValues);
    return true;
}

void editor::PlatformDefaultsCmd::undo(){
    replace(newValues, oldValues);
}
