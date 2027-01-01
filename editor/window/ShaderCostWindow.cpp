// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "ShaderCostWindow.h"
#include "Theme.h"

#include "AppSettings.h"
#include "Backend.h"
#include "App.h"
#include "Project.h"
#include "Scene.h"
#include "command/type/ForkShaderCmd.h"
#include "external/IconsFontAwesome6.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectShaders.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderManifest.h"
#include "shadercost/ShaderCostFork.h"
#include "shadercost/ShaderCostSettings.h"
#include "util/FileUtils.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/Util.h"
#include "window/CodeEditor.h"
#include "window/InspectorWindow.h"
#include "window/widget/FitTable.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cstdio>
#include <optional>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    enum CostColumn { COST_SHADER, COST_USERS, COST_SCREEN, COST_CYCLES, COST_LIMIT, COST_FP16, COST_SPILL, COST_SHARE, COST_MENU };

    std::string costNumber(const std::optional<double>& value, const char* format, double scale = 1.0){
        if (!value) return "unknown";
        char text[32];
        std::snprintf(text, sizeof(text), format, *value * scale);
        return text;
    }

    const char* costPercentFormat(const std::optional<double>& fraction){
        return fraction && *fraction > 0.0 && *fraction < 0.0995 ? "%.1f%%" : "%.0f%%";
    }

}

ShaderCostWindow::ShaderCostWindow(Project* project):
    project(project), list(shadercost::ShaderCostService::get()), sortColumn(COST_SHARE) {}

void ShaderCostWindow::setOpen(bool open){
    windowOpen = open;
    if (open){
        focusRequested = true;
        query.gpu = AppSettings::getShaderCostGpu();
    }else{
        list.clear();
        compareDialog.close();
    }
}

uint32_t ShaderCostWindow::sceneOf(const shadercost::ShaderCostItem& item) const {
    const shadercost::DrawnShader& drawn = list.targets().shaders[item.shader];
    return drawn.sceneId != 0 ? drawn.sceneId : query.sceneId;
}

void ShaderCostWindow::selectUser(const shadercost::ShaderCostItem& item){
    const shadercost::DrawnShader& drawn = list.targets().shaders[item.shader];
    const SceneProject* scene = project->getScene(sceneOf(item));
    if (scene && scene->scene && !drawn.entities.empty() && scene->scene->isEntityCreated(drawn.entities.front()))
        project->setSelectedEntity(scene->id, drawn.entities.front());
}

void ShaderCostWindow::openFiles(const shadercost::ShaderCostItem& item){
    CodeEditor* codeEditor = Backend::getApp().getCodeEditor();
    if (!codeEditor) return;
    const std::string base = shadercost::shaderBase(list.targets().shaders[item.shader].key);
    // a UI effect is its .frag alone
    const std::string vert = item.file != base ? project->shaders().resolveCustomShaderFiles(base).vert : std::string();
    if (!vert.empty()) codeEditor->openFile((project->getProjectPath() / FileUtils::pathFromUtf8(vert)).string(), true);
    codeEditor->openFile((project->getProjectPath() / FileUtils::pathFromUtf8(item.file)).string(), true);
}

void ShaderCostWindow::compare(const shadercost::ShaderCostItem& item){
    const shadercost::DrawnShader& clicked = list.targets().shaders[item.shader];
    // every variant of the shader in the list: a change to its files is a change to all of them
    std::vector<ShaderKey> variants{clicked.key};
    bool directionalLights = clicked.directionalLights;
    for (const shadercost::DrawnShader& drawn : list.targets().shaders){
        if (drawn.key == clicked.key || drawn.key.type != clicked.key.type || shadercost::shaderBase(drawn.key) != item.name) continue;
        variants.push_back(drawn.key);
        directionalLights = directionalLights && drawn.directionalLights;
    }
    compareDialog.open(project, item.name, std::move(variants), sceneOf(item), directionalLights);
}

void ShaderCostWindow::releaseGpu(){
    compareDialog.close();
    compareDialog.releaseGpu();
}

void ShaderCostWindow::fork(const shadercost::ShaderCostItem& item){
    const uint32_t sceneId = sceneOf(item);
    const shadercost::ForkTarget target = shadercost::forkTarget(project->getScene(sceneId), list.targets().shaders[item.shader]);
    const std::shared_ptr<const ShaderManifest> manifest = target.library.empty() ? nullptr : ShaderManifests::get(target.library);
    const std::string name = manifest && !manifest->name.empty() ? manifest->name : item.users.substr(0, item.users.find(" and "));
    // the dialog answers frames later: the scene and the GameObjects are looked up again
    forkDialog.open(project, target.type, name, [this, sceneId, target](const std::filesystem::path& directory, const std::string& chosen, bool includes){
        InspectorWindow* inspector = Backend::getApp().getInspectorWindow();
        // the linked .material files follow the undo too: it deletes the copy they name
        const auto materialChanged = [sceneId](const shadercost::ForkTarget::Use& use){
            if (InspectorWindow* writer = Backend::getApp().getInspectorWindow()) writer->writeLinkedMaterial(sceneId, use.entity, use.submesh);
        };
        std::unique_ptr<ForkShaderCmd> command = shadercost::forkCommand(project, project->getScene(sceneId), target, directory, chosen, includes, materialChanged);
        if (!command || !inspector){
            Backend::getApp().registerAlert("Error", "The scene is no longer available.");
            return;
        }
        inspector->commitShaderFork(sceneId, std::move(command));
    }, nullptr, target.library);
}

void ShaderCostWindow::drawBar(){
    static const char* const scopes[] = {"Scene", "Project", "Shader"};
    const auto labelled = [](const char* label, float width){ return width + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label).x; };
    responsive::Flow row;
    row.next(labelled("Scope", responsive::em(7.0f)));
    ImGui::SetNextItemWidth(responsive::em(7.0f));
    int scope = static_cast<int>(query.scope);
    if (ImGui::Combo("Scope", &scope, scopes, 3)) query.scope = static_cast<shadercost::CostScope>(scope);
    ImGui::SetItemTooltip("Scene: the frame of the open scene's Game camera. Project: every open scene and the project's own shaders, by "
                          "cycles alone. Shader: one, by name.");
    if (query.scope == shadercost::CostScope::Shader){
        const float width = row.fieldWidth(responsive::em(16.0f));
        row.next(width);
        ImGui::SetNextItemWidth(width);
        ImGui::InputTextWithHint("##cost_shader", "shaders/Rock, library:water", shaderName, sizeof(shaderName));
        if (ImGui::IsItemDeactivatedAfterEdit()) query.shader = shaderName;
    }

    const std::vector<shadercost::TargetGpu>& gpus = shadercost::effectiveTargetGpus(project->settings().getShaderCostGpus());
    const std::string main = shadercost::mainGpu(gpus);
    row.next(labelled("GPU", responsive::em(11.0f)));
    ImGui::SetNextItemWidth(responsive::em(11.0f));
    if (ImGui::BeginCombo("GPU", query.gpu.empty() ? main.c_str() : query.gpu.c_str())){
        const auto choice = [this](const std::string& core, const std::string& label, bool selected){
            if (ImGui::Selectable(label.c_str(), selected)){
                query.gpu = core;
                AppSettings::setShaderCostGpu(core);
                AppSettings::saveSettings();
            }
        };
        choice("", main + " (Main)", query.gpu.empty());
        for (const shadercost::TargetGpu& gpu : gpus)
            if (gpu.core != main) choice(gpu.core, gpu.core, query.gpu == gpu.core);
        ImGui::SeparatorText("Other GPUs");
        for (const std::string& core : shadercost::ShaderCostService::get().status()->gpus){
            if (std::none_of(gpus.begin(), gpus.end(), [&core](const shadercost::TargetGpu& gpu){ return gpu.core == core; }))
                choice(core, core, query.gpu == core);
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("The GPU the list is by. The project's are in Project Settings > Quality > Shader Cost.");
    row.nextButton(ICON_FA_ARROWS_ROTATE " Refresh");
    ImGui::BeginDisabled(list.running());
    if (ImGui::Button(ICON_FA_ARROWS_ROTATE " Refresh")) list.refresh();
    ImGui::EndDisabled();
}

void ShaderCostWindow::drawSummary(){
    const shadercost::FrameCost& cost = list.cost();
    std::string text;
    if (cost.counted){
        text = costNumber(cost.cyclesPerPixel, "%.2f") + " cycles per screen pixel on " + cost.gpu + ", " + std::to_string(list.items().size()) + " shaders.";
        if (cost.unknown > 0) text += " Not in the total, because their cost or their pixels are unknown: " + std::to_string(cost.unknown) + ".";
    }else{
        text = std::to_string(list.items().size()) + " shaders on " + cost.gpu + ", by cycles per pixel.";
        if (!list.targets().frameError.empty()) text += " Their share of the frame is unknown: " + list.targets().frameError;
    }
    if (const std::optional<shadercost::CostTier>& tier = list.targets().tier){
        text += " Measured " + shadercost::tierText(*tier) + ".";
        for (const std::string& note : {shadercost::otherTiersText(*tier, {cost.gpu}, project->settings().getDeviceSettings()), shadercost::tierFrameText(list.targets())})
            if (!note.empty()) text += " " + note;
    }
    for (const std::string& unlisted : list.targets().unlisted) text += " " + unlisted;
    if (list.running()) text += " (" + list.message() + "...)";
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::SetItemTooltip("Estimated GPU cycles from the shaders' code, not time. Vertex shaders, shadows and depth passes are not in it.\n"
                          "The shaders are the ones a phone with the main GPU draws, by its device tier (Project Settings > Quality).");
}

void ShaderCostWindow::sortItems(std::vector<const shadercost::ShaderCostItem*>& items) const {
    using Item = shadercost::ShaderCostItem;
    const auto number = [this](const Item* item) -> std::optional<double> {
        switch (sortColumn){
            case COST_SCREEN: return item->screen;
            case COST_CYCLES: return item->cycles;
            case COST_FP16: return item->fp16;
            case COST_SPILL: return item->spill;
            default: return item->share;
        }
    };
    if (sortColumn == COST_SHADER || sortColumn == COST_USERS || sortColumn == COST_LIMIT){
        const auto name = [this](const Item* item) -> const std::string& {
            return sortColumn == COST_SHADER ? item->name : sortColumn == COST_USERS ? item->users : item->limitedBy;
        };
        std::stable_sort(items.begin(), items.end(), [&](const Item* a, const Item* b){ return sortAscending ? name(a) < name(b) : name(a) > name(b); });
        return;
    }
    // an unknown number is neither the largest nor zero: last either way
    std::stable_sort(items.begin(), items.end(), [&](const Item* a, const Item* b){
        const std::optional<double> x = number(a), y = number(b);
        if (!x || !y) return x.has_value() && !y.has_value();
        return sortAscending ? *x < *y : *x > *y;
    });
}

void ShaderCostWindow::drawRowMenu(const shadercost::ShaderCostItem& item){
    const shadercost::DrawnShader& drawn = list.targets().shaders[item.shader];
    SceneProject* scene = project->getScene(sceneOf(item));
    if (ImGui::MenuItem("Select GameObject", nullptr, false, !drawn.entities.empty())) selectUser(item);
    ImGui::Separator();
    const bool stopped = scene && scene->playState == ScenePlayState::STOPPED;
    const shadercost::ForkTarget target = stopped ? shadercost::forkTarget(scene, drawn) : shadercost::ForkTarget();
    const bool forkable = target.kind == shadercost::ForkTarget::Kind::PostProcess ? target.pass >= 0 : !target.uses.empty();
    if (ImGui::MenuItem("Fork...", nullptr, false, forkable)) fork(item);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", forkable         ? "Copies the shader into the project and points what draws with it at the copy."
                                : !item.file.empty() ? "It is the project's own shader already: Open it."
                                : !stopped           ? "Stop Play first; a shader no open scene draws has nothing to point at a copy."
                                                     : "This engine pass has no copy: change the effect's settings.");
    if (ImGui::MenuItem("Open", nullptr, false, !item.file.empty())) openFiles(item);
    if (item.file.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("The engine's own shader: Fork it to change it.");
    if (ImGui::MenuItem("Compare With...", nullptr, false, !item.file.empty())) compare(item);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", item.file.empty() ? "Only the project's own shaders have versions: Fork it first."
                                                  : "The shader now against an earlier version: its picture, its cost and a verdict.");
    ImGui::Separator();
    if (ImGui::MenuItem("Copy Agent Prompt")){
        const SceneProject* named = list.cost().counted ? project->getScene(query.sceneId) : nullptr;
        ImGui::SetClipboardText(shadercost::agentPrompt(item, list.cost(), named ? named->name : std::string()).c_str());
    }
    ImGui::SetItemTooltip("What to ask an AI agent connected to the editor to make this shader cheaper.");
}

void ShaderCostWindow::drawTable(){
    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV;
    const ImGuiTableColumnFlags number = ImGuiTableColumnFlags_PreferSortDescending;
    FitTable table("shader_cost", {{"Shader", 14.0f, FitTable::MAIN},
                                   {"Used By", 9.0f, 50, ImGuiTableColumnFlags_WidthStretch},
                                   {"Screen", 5.0f, 60, number},
                                   {"Cycles", 5.0f, 80, number},
                                   {"Limited By", 9.0f, 70},
                                   {"16-bit", 4.5f, 30, number},
                                   {"Spill", 4.5f, 40, number},
                                   {"Share of Frame", 7.5f, 90, number},
                                   {"##menu", 2.0f, FitTable::KEEP, ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoResize}});
    table.sortedBy(sortColumn, sortAscending);
    if (!table.begin(flags)) return;
    if (ImGui::TableGetHoveredRow() == 0 && (ImGui::TableGetColumnFlags(COST_SHARE) & ImGuiTableColumnFlags_IsHovered))
        ImGui::SetTooltip("Its pixels times its cycles, as a part of all the shading counted.\n"
                          "The cycles are the worst case. With \"max\" a loop is counted at its maximum: point at the shader for the turns.");
    if (const ImGuiTableSortSpecs* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsCount > 0){
        sortColumn = sort->Specs[0].ColumnIndex;
        sortAscending = sort->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
    }
    std::vector<const shadercost::ShaderCostItem*> items;
    for (const shadercost::ShaderCostItem& item : list.items()) items.push_back(&item);
    sortItems(items);
    const bool counted = list.cost().counted;
    for (const shadercost::ShaderCostItem* item : items){
        ImGui::PushID(static_cast<int>(item->shader));
        const auto value = [item, counted](int column) -> std::string {
            switch (column){
                case COST_SHADER: return item->name;
                case COST_USERS: return item->users;
                case COST_SCREEN: return counted ? costNumber(item->screen, costPercentFormat(item->screen), 100.0) : "";
                case COST_CYCLES: return costNumber(item->cycles, item->atMost ? "%.2f max" : "%.2f");
                case COST_LIMIT: return item->limitedBy;
                case COST_FP16: return costNumber(item->fp16, "%.0f%%");
                case COST_SPILL: return !item->spill ? "unknown" : *item->spill > 0.0 ? costNumber(item->spill, "%.0f bytes") : "none";
                case COST_SHARE: return counted ? costNumber(item->share, costPercentFormat(item->share), 100.0) + (item->shareAtMost ? " max" : "") : "";
                default: return "";
            }
        };
        table.nextRow(value);
        ImGui::TableSetColumnIndex(COST_SHADER);
        const std::string mark = item->problem.empty() ? "" : ICON_FA_TRIANGLE_EXCLAMATION " ";
        bool cut = false;
        const std::string label = mark + FitTable::label(item->name, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(mark.c_str()).x, item->name, true, &cut);
        ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) selectUser(*item);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)){
            std::string note;
            for (const std::string* part : {&item->problem, &item->hint, &item->bound})
                if (!part->empty()) note += (note.empty() ? "" : "\n") + *part;
            if (!note.empty()){
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
                ImGui::Text("%s\n%s", item->name.c_str(), note.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            } else if (cut && !table.anyLeftOut()) ImGui::SetTooltip("%s", item->name.c_str());
        }
        if (ImGui::BeginPopupContextItem("##cost_row")){
            drawRowMenu(*item);
            ImGui::EndPopup();
        }
        for (int column = COST_USERS; column < COST_MENU; column++)
            if (ImGui::TableSetColumnIndex(column)) table.text(value(column));
        if (ImGui::TableSetColumnIndex(COST_MENU)){
            if (ImGui::SmallButton(ICON_FA_ELLIPSIS_VERTICAL)) ImGui::OpenPopup("##cost_actions");
            if (ImGui::BeginPopup("##cost_actions")){
                drawRowMenu(*item);
                ImGui::EndPopup();
            }
        }
        ImGui::PopID();
    }
    table.end();
}

void ShaderCostWindow::show(){
    if (!windowOpen){
        compareDialog.show();
        return;
    }
    if (focusRequested){
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    ImGui::SetNextWindowSize(ImVec2(std::min(Theme::dpi(1080.0f), ImGui::GetMainViewport()->WorkSize.x * 0.95f), Theme::dpi(420.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)){
        ImGui::End();
        if (!windowOpen) list.clear();
        return;
    }
    if (query.scope == shadercost::CostScope::Scene) query.sceneId = project->getSelectedSceneId();
    drawBar();
    if (query.scope == shadercost::CostScope::Shader && query.shader.empty()){
        responsive::emptyState(ICON_FA_MICROCHIP, "No shader chosen", "Type a project shader's path, library:<name> or a built-in one such as mesh:Ult,Uv1.");
    }else{
        // a comparison draws the scene with the other version: nothing is counted meanwhile
        if (!compareDialog.isComparing()) list.update(project, query, ShaderBuilder::getCustomSourceRevision());
        if (list.running()) Backend::getApp().requestContinuousFrames(0.5);
        switch (list.state()){
            case shadercost::ShaderCostList::State::ToolMissing:
                if (responsive::emptyState(ICON_FA_MICROCHIP, "The Mali Offline Compiler is not installed",
                                           "Arm's free program measures what a shader costs on a phone GPU, with no phone.", {"Set Up..."}) == 0)
                    setup.open(project, AppSettings::getExternalToolPath("malioc"));
                break;
            case shadercost::ShaderCostList::State::Running:
                responsive::emptyState(ICON_FA_HOURGLASS_HALF, "Analyzing", (list.message() + "...").c_str());
                break;
            case shadercost::ShaderCostList::State::Failed:
                responsive::emptyState(ICON_FA_TRIANGLE_EXCLAMATION, "Nothing was measured", list.message().c_str());
                break;
            case shadercost::ShaderCostList::State::Ready:
                if (list.items().empty()){
                    responsive::emptyState(ICON_FA_MICROCHIP, "No shaders", "Nothing in this scope draws. Add a GameObject that renders, then Refresh.");
                    break;
                }
                drawSummary();
                drawTable();
                break;
        }
    }
    setup.show();
    forkDialog.show();
    compareDialog.show();
    ImGui::End();
    if (!windowOpen) list.clear();
}
