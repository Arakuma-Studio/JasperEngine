// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The bar over a Scene view whose scene (or prefab, or project.yaml) another program changed
// on disk (S05 R11, D5): "<name> changed on disk. [Reload] [Keep Mine]". Open documents are
// never reloaded on their own: overwriting unsaved work, or dropping the external edit
// silently, are both worse than asking.

#include "SceneWindow.h"

#include "Project.h"
#include "asset/EditedAssetFiles.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "reload/HotReloadService.h"
#include "util/FileUtils.h"
#include "util/TextFit.h"
#include "project/ProjectPrefabs.h"

using namespace jasperengine;

void editor::SceneWindow::drawExternalChangeBar(SceneProject& sceneProject) {
    HotReloadService& reloads = HotReloadService::get();
    const bool sceneChanged = reloads.hasExternalChange(sceneProject.id);
    const bool projectChanged = reloads.hasProjectFileChange();
    const bool prefabChanged = !project->prefabs().getReplacedPrefabs().empty();
    const std::set<std::filesystem::path> assetFiles = EditedAssetFiles::get().waiting();
    if (!sceneChanged && !projectChanged && !prefabChanged && assetFiles.empty()) {
        return;
    }
    // one at a time, the scene's own first
    const std::filesystem::path prefab = !sceneChanged && prefabChanged ? *project->prefabs().getReplacedPrefabs().begin() : std::filesystem::path();

    const std::filesystem::path assetFile = !sceneChanged && !prefabChanged && !assetFiles.empty() ? *assetFiles.begin() : std::filesystem::path();

    ImGui::PushID("ExternalChangeBar");
    const std::string name = sceneChanged ? sceneProject.name : !prefab.empty() ? FileUtils::pathToGenericUtf8(prefab.filename()) :
                             !assetFile.empty() ? FileUtils::pathToGenericUtf8(assetFile.filename()) :
                             std::string("project.yaml");
    const std::string message = std::string(ICON_FA_TRIANGLE_EXCLAMATION "  ") + name + " changed on disk.";
    const ImGuiStyle& style = ImGui::GetStyle();
    const float inset = Theme::dpi(6.0f);
    const float room = ImGui::GetContentRegionAvail().x - inset * 2.0f;
    const float buttons = textfit::buttonWidth("Reload") + style.ItemSpacing.x + textfit::buttonWidth("Keep Mine");
    // on one row, else the buttons on their own under the message: neither is ever out of the view
    const bool oneRow = ImGui::CalcTextSize(message.c_str()).x + style.ItemSpacing.x + buttons <= room;
    const float messageHeight = ImGui::CalcTextSize(message.c_str(), nullptr, false, room).y;
    const ImVec2 barMin = ImGui::GetCursorScreenPos();
    const float barHeight = ImGui::GetFrameHeight() + style.FramePadding.y + (oneRow ? 0.0f : messageHeight + style.ItemSpacing.y);
    ImGui::GetWindowDrawList()->AddRectFilled(barMin, ImVec2(barMin.x + ImGui::GetContentRegionAvail().x, barMin.y + barHeight),
                                              ImGui::GetColorU32(ImVec4(0.45f, 0.33f, 0.08f, 0.85f)));
    const float left = ImGui::GetCursorPosX() + inset;
    ImGui::SetCursorPosX(left);
    if (oneRow) ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(left + room);
    ImGui::TextUnformatted(message.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SetItemTooltip(sceneChanged ? "Another program wrote the file. Reload reads it (your unsaved changes and the scene's undo history go);\n"
                                         "Keep Mine keeps the editor's copy, written over the file on the next save."
                          : !prefab.empty() ? "Another program wrote the prefab's file and the prefab has unsaved changes. Reload reads the file\n"
                                         "(the changes go); Keep Mine keeps them, written over the file on the next save."
                          : !assetFile.empty() ? "Another program wrote the file and the scene has unsaved changes for it. Reload reads the file\n"
                                         "(the changes go); Keep Mine keeps them, written over the file on the next save."
                                       : "Another program wrote the project settings. Reload opens the project again;\n"
                                         "Keep Mine keeps the editor's settings, written over the file on the next save.");
    if (oneRow) ImGui::SameLine();
    else ImGui::SetCursorPosX(left);
    if (ImGui::Button("Reload")) {
        if (sceneChanged) reloads.reloadFromDisk(sceneProject.id);
        else if (!prefab.empty()) reloads.reloadPrefabFromDisk(prefab);
        else if (!assetFile.empty()) reloads.reloadAssetFileFromDisk(assetFile);
        else reloads.reloadProjectFile();
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep Mine")) {
        if (sceneChanged) reloads.keepMine(sceneProject.id);
        else if (!prefab.empty()) reloads.keepMinePrefab(prefab);
        else if (!assetFile.empty()) EditedAssetFiles::get().keepMine(*project, assetFile);
        else reloads.keepMineProjectFile();
    }
    ImGui::PopID();
}
