// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "MeshAuditWindow.h"
#include "Theme.h"

#include "Project.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/ScenePropertyCmd.h"
#include "component/ModelComponent.h"
#include "external/IconsFontAwesome6.h"
#include "model/ModelSettingsEdit.h"
#include "pose/PoseRigProvider.h"
#include "command/type/SetAssetMetaCmd.h"
#include "util/FileUtils.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    std::string lower(std::string text){
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c){ return (char)std::tolower(c); });
        return text;
    }

}

MeshAuditWindow::MeshAuditWindow(Project* project): project(project) {}

void MeshAuditWindow::setOpen(bool open){
    windowOpen = open;
    if (open){
        focusRequested = true;
        scanned = false;
    }
}

void MeshAuditWindow::rescan(){
    rows.clear();
    scannedAt = std::chrono::steady_clock::now();
    scanned = true;
    if (project->getProjectPath().empty())
        return;
    ModelUsageIndex::get().refresh(*project);
    const ModelFamily family = (ModelFamily)platform;
    // OBJ files too: nothing cooks them, the Audit reads their open edges from the file
    for (const std::string& path : projectModelSources(*project, true))
        rows.push_back(ModelAudit::row(*project, path, family));
}

void MeshAuditWindow::applyFix(const ModelAuditRow& row, const ModelIssue& issue){
    switch (issue.fix){
        case ModelIssue::Fix::Settings: {
            ModelSettingsEdit edit;
            for (const auto& [key, value] : issue.settings.items())
                edit.set.push_back({ModelAudit::metaKeyOf(key), value.is_boolean() ? YAML::Node(value.get<bool>()) : YAML::Node(value.get<std::string>())});
            const YAML::Node stored = SetAssetMetaCmd::read(project->getAssetsPath() / FileUtils::pathFromUtf8(row.assetPath), ModelImportSettings::metaKey);
            YAML::Node section;
            std::string error;
            std::vector<std::string> changed;
            if (editModelSection(stored, edit, section, error))
                writeModelSections(*project, {row.assetPath}, {section}, "Set Model Import Settings (" + fs::path(row.assetPath).filename().string() + ")", changed, error);
            break;
        }
        case ModelIssue::Fix::Reimport:
            PoseRigProvider::adoptNameRules(project, project->getAssetsPath() / FileUtils::pathFromUtf8(row.assetPath));
            ModelCookQueue::get().invalidate(row.assetPath);
            ModelCookQueue::get().request(row.assetPath, row.family, ModelCookQueue::Selected);
            break;
        case ModelIssue::Fix::SceneLod:
            for (SceneProject& scene : project->getScenes()){
                if (!scene.scene || project->normalizeToProjectRelative(scene.filepath).generic_string() != issue.scene)
                    continue;
                if (CommandHistory* history = CommandHandle::get(scene.id))
                    history->addCommand(new ScenePropertyCmd<bool>(project, scene.id, "mesh_lod_enabled", true));
            }
            break;
        case ModelIssue::Fix::OpenImporter:
            project->setInspectedAssets({fs::path(row.projectPath)});
            break;
        case ModelIssue::Fix::None:
            break;
    }
    scanned = false;
}

void MeshAuditWindow::show(){
    if (!windowOpen)
        return;
    if (focusRequested){
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    // wide enough for every column and the issues; a narrower window drops the least needed columns
    ImGui::SetNextWindowSize(ImVec2(std::min(Theme::dpi(1320.0f), ImGui::GetMainViewport()->WorkSize.x * 0.95f), Theme::dpi(480.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)){
        ImGui::End();
        return;
    }
    // what the queue lands shows up: a rescan every few seconds while it works
    if (!scanned || (ModelCookQueue::get().isBusy() && std::chrono::steady_clock::now() - scannedAt > std::chrono::seconds(3)))
        rescan();

    static const char* const platforms[] = {"Desktop", "Mobile", "Web"};
    responsive::Flow row;
    row.next(responsive::em(8.0f) + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Platform").x);
    ImGui::SetNextItemWidth(responsive::em(8.0f));
    if (ImGui::Combo("Platform", &platform, platforms, 3)){
        for (const ModelAuditRow& row : rows)
            ModelCookQueue::get().request(row.assetPath, (ModelFamily)platform, ModelCookQueue::Background);
        scanned = false;
    }
    row.nextButton(ICON_FA_ARROWS_ROTATE " Rescan");
    if (ImGui::Button(ICON_FA_ARROWS_ROTATE " Rescan")) scanned = false;
    const float filterWidth = row.fieldWidth(responsive::em(15.0f));
    row.next(filterWidth);
    ImGui::SetNextItemWidth(filterWidth);
    ImGui::InputTextWithHint("##audit_filter", ICON_FA_MAGNIFYING_GLASS " Search by path", filter, sizeof(filter));
    const char* const scopes[] = {"All", "Problems", "In the open scene"};
    for (int i = 0; i < 3; i++){
        row.nextCheckbox(scopes[i]);
        ImGui::RadioButton(scopes[i], &scope, i);
    }

    // the scope's models
    std::set<std::string> sceneModels;
    if (scope == 2){
        if (SceneProject* scene = project->getScene(project->getSelectedSceneId())){
            if (scene->scene && scene->scene->isComponentRegistered<ModelComponent>()){
                auto models = scene->scene->getComponentArray<ModelComponent>();
                for (size_t i = 0; i < models->size(); i++){
                    const std::string& filename = models->getComponentFromIndex(i).filename;
                    if (filename.empty()) continue;
                    const fs::path absolute = project->resolveAssetPath(filename).lexically_normal();
                    if (project->isInsideAssetsPath(absolute)) sceneModels.insert(project->normalizeToAssetsRelative(absolute).generic_string());
                }
            }
        }
    }
    const std::string needle = lower(filter);
    std::vector<const ModelAuditRow*> shown;
    long long triangles = 0;
    uint64_t memory = 0, download = 0, sourceDownload = 0;
    for (const ModelAuditRow& row : rows){
        if (!needle.empty() && lower(row.projectPath).find(needle) == std::string::npos) continue;
        if (scope == 1 && std::none_of(row.issues.begin(), row.issues.end(), [](const ModelIssue& i){ return i.severity != "info"; })) continue;
        if (scope == 2 && !sceneModels.count(row.assetPath)) continue;
        shown.push_back(&row);
        triangles += row.triangles();
        memory += row.memoryBytes();
        download += row.downloadBytes();
        sourceDownload += row.header.fileBytes;
    }
    ImGui::TextWrapped("%zu models: %lld tris | memory %s | download %s (sources %s)", shown.size(), triangles, ModelAudit::formatBytes(memory).c_str(),
                ModelAudit::formatBytes(download).c_str(), ModelAudit::formatBytes(sourceDownload).c_str());

    if (rows.empty()){
        responsive::emptyState(ICON_FA_CUBES, "No models", "Import a glTF, FBX or OBJ file: its cost and what to fix in it show here.");
        ImGui::End();
        return;
    }
    if (shown.empty()){
        textfit::wrappedDisabled(scope == 1 && needle.empty() ? "No problems found." : "No model matches.");
        ImGui::End();
        return;
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_BordersInnerV;
    const ImGuiTableColumnFlags number = ImGuiTableColumnFlags_PreferSortDescending;
    FitTable table("mesh_audit", {{"Path", 12.0f, FitTable::MAIN},
                                  {"Triangles", 5.0f, 80, number},
                                  {"Vertices", 5.0f, 50, number},
                                  {"Duplicate %", 5.0f, 20, number},
                                  {"ACMR", 3.0f, 10, number},
                                  {"Overdraw", 4.0f, 30, number},
                                  {"Memory", 5.0f, 70, number},
                                  {"Download", 5.0f, 60, number},
                                  {"LODs", 3.0f, 40, number},
                                  {"Status", 5.5f, 45},
                                  {"Issue", 14.0f, 90, ImGuiTableColumnFlags_WidthStretch}});
    table.sortedBy(sortColumn, sortAscending);
    if (table.begin(flags)){
        auto cooked = [](const ModelAuditRow* r){ return r->hasState && r->state.status == ModelCookStatus::Cooked; };
        if (ImGuiTableSortSpecs* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsCount > 0){
            const ImGuiTableColumnSortSpecs& spec = sort->Specs[0];
            sortColumn = spec.ColumnIndex;
            sortAscending = spec.SortDirection == ImGuiSortDirection_Ascending;
            auto value = [&](const ModelAuditRow* r) -> double {
                switch (spec.ColumnIndex){
                    case 1: return (double)r->triangles();
                    case 2: return (double)r->vertices();
                    case 3: return cooked(r) ? r->state.record.duplicatePercent : -1.0;
                    case 4: return cooked(r) ? r->state.record.after.acmr : -1.0;
                    case 5: return cooked(r) ? r->state.record.after.overdraw : -1.0;
                    case 6: return (double)r->memoryBytes();
                    case 7: return (double)r->downloadBytes();
                    case 8: return (double)r->lodLevels();
                    case 10: return (double)r->issues.size();
                    default: return 0.0;
                }
            };
            std::stable_sort(shown.begin(), shown.end(), [&](const ModelAuditRow* a, const ModelAuditRow* b){
                if (spec.ColumnIndex == 0 || spec.ColumnIndex == 9){
                    const std::string x = spec.ColumnIndex == 0 ? a->projectPath : a->status(), y = spec.ColumnIndex == 0 ? b->projectPath : b->status();
                    return spec.SortDirection == ImGuiSortDirection_Ascending ? x < y : x > y;
                }
                return spec.SortDirection == ImGuiSortDirection_Ascending ? value(a) < value(b) : value(a) > value(b);
            });
        }
        ImGuiListClipper clipper;
        clipper.Begin((int)shown.size());
        const ModelAuditRow* fixRow = nullptr;
        const ModelIssue* fixIssue = nullptr;
        while (clipper.Step()){
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++){
                const ModelAuditRow& row = *shown[(size_t)i];
                ImGui::PushID(i);
                auto value = [&](int column) -> std::string {
                    char text[32] = "";
                    switch (column){
                        case 0: return row.projectPath;
                        case 1: return std::to_string(row.triangles());
                        case 2: return std::to_string(row.vertices());
                        case 3: if (cooked(&row)) std::snprintf(text, sizeof(text), "%.0f%%", row.state.record.duplicatePercent); return text;
                        case 4: if (cooked(&row)) std::snprintf(text, sizeof(text), "%.2f", row.state.record.after.acmr); return text;
                        case 5: if (cooked(&row)) std::snprintf(text, sizeof(text), "%.2f", row.state.record.after.overdraw); return text;
                        case 6: return ModelAudit::formatBytes(row.memoryBytes());
                        case 7: return ModelAudit::formatBytes(row.downloadBytes());
                        case 8: return std::to_string(row.lodLevels());
                        case 9: return row.status();
                        default: {
                            std::string all;
                            for (const ModelIssue& issue : row.issues) all += (all.empty() ? "" : "\n") + issue.message;
                            return all;
                        }
                    }
                };
                table.nextRow(value);
                ImGui::TableSetColumnIndex(0);
                const bool error = std::any_of(row.issues.begin(), row.issues.end(), [](const ModelIssue& issue){ return issue.severity == "error"; });
                bool cut = false;
                const std::string mark = error ? ICON_FA_TRIANGLE_EXCLAMATION " " : "";
                const std::string label = mark + FitTable::label(row.projectPath, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(mark.c_str()).x, row.projectPath, true, &cut);
                if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
                    project->setInspectedAssets({fs::path(row.projectPath)});
                if (cut && !table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", row.projectPath.c_str());
                // the fixes are here too: the Issue column goes in a narrow window
                if (ImGui::BeginPopupContextItem("##audit_row")){
                    if (ImGui::MenuItem("Show in Inspector")) project->setInspectedAssets({fs::path(row.projectPath)});
                    if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(row.projectPath.c_str());
                    bool first = true;
                    for (const ModelIssue& issue : row.issues){
                        if (issue.fix == ModelIssue::Fix::None) continue;
                        if (first) ImGui::Separator();
                        first = false;
                        if (ImGui::MenuItem(issue.fixLabel.c_str())){
                            fixRow = &row;
                            fixIssue = &issue;
                        }
                        ImGui::SetItemTooltip("%s", issue.message.c_str());
                    }
                    ImGui::EndPopup();
                }
                for (int column = 1; column < 10; column++){
                    if (ImGui::TableSetColumnIndex(column)) table.text(value(column));
                }
                if (!ImGui::TableSetColumnIndex(10)){
                    ImGui::PopID();
                    continue;
                }
                int number = 1;
                for (const ModelIssue& issue : row.issues){
                    if (issue.fix == ModelIssue::Fix::None) continue;
                    const std::string fix = std::to_string(number) + ". " + issue.fixLabel;
                    // (the ones without room are in the row's menu)
                    if (textfit::buttonWidth(fix.c_str()) > ImGui::GetContentRegionAvail().x) break;
                    ImGui::PushID(number);
                    if (ImGui::SmallButton(fix.c_str())){
                        fixRow = &row;
                        fixIssue = &issue;
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", issue.message.c_str());
                    ImGui::PopID();
                    ImGui::SameLine();
                    number++;
                }
                if (!row.issues.empty()){
                    ImGui::TextDisabled("%s", textfit::line(row.issues.front().message, ImGui::GetContentRegionAvail().x).c_str());
                    if (ImGui::IsItemHovered()){
                        // the column cuts it: every issue of the model, whole
                        ImGui::BeginTooltip();
                        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0f);
                        for (const ModelIssue& issue : row.issues) ImGui::TextUnformatted(issue.message.c_str());
                        ImGui::PopTextWrapPos();
                        ImGui::EndTooltip();
                    }
                }
                ImGui::PopID();
            }
        }
        table.end();
        if (fixRow && fixIssue)
            applyFix(*fixRow, *fixIssue);
    }
    ImGui::End();
}
