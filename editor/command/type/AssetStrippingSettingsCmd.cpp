// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AssetStrippingSettingsCmd.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;

editor::AssetStrippingSettingsCmd::AssetStrippingSettingsCmd(Project* project, const AssetStrippingSettings& newSettings, const std::string& description):
    project(project), oldSettings(project->settings().getAssetStripping()), newSettings(newSettings), description(description){
}

bool editor::AssetStrippingSettingsCmd::execute(){
    project->settings().setAssetStripping(newSettings);
    project->saveProjectFile();
    return true;
}

void editor::AssetStrippingSettingsCmd::undo(){
    project->settings().setAssetStripping(oldSettings);
    project->saveProjectFile();
}
