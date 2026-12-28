// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "PresetManagerCmd.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::PresetManagerCmd::PresetManagerCmd(Project* project, std::vector<DefaultPreset> after, std::string name):
    project(project), before(project->settings().getPresetManager()), after(std::move(after)), name(std::move(name)){
    setNoMerge();
}

void editor::PresetManagerCmd::set(const std::vector<DefaultPreset>& rows){
    project->settings().setPresetManager(rows);
    project->saveProjectFile();
}

bool editor::PresetManagerCmd::execute(){
    set(after);
    return true;
}

void editor::PresetManagerCmd::undo(){
    set(before);
}
