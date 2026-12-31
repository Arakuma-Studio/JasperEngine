// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "MouseDeltaCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::MouseDeltaCmd::MouseDeltaCmd(Project* project, bool raw):
    project(project), oldRaw(project->settings().isRawMouseDelta()), oldDeclared(project->settings().isMouseDeltaDeclared()), newRaw(raw){
}

bool editor::MouseDeltaCmd::execute(){
    project->settings().setRawMouseDelta(newRaw);
    project->saveProjectFile();
    return true;
}

void editor::MouseDeltaCmd::undo(){
    project->settings().setRawMouseDelta(oldRaw, oldDeclared);
    project->saveProjectFile();
}
