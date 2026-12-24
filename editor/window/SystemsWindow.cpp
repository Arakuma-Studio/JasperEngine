// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SystemsWindow.h"

#include "Project.h"
#include "Catalog.h"
#include "Scene.h"
#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"
#include "external/IconsFontAwesome6.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    std::string componentLabel(const Scene* scene, ComponentId id){
        const std::string& name = scene->getComponentName(id);
        try {
            return Catalog::getComponentDisplayName(Catalog::getComponentType(name));
        } catch (const std::exception&) {
            return name;
        }
    }

    std::string bytesLabel(size_t bytes){
        char text[32];
        if (bytes >= 1024 * 1024){
            std::snprintf(text, sizeof(text), "%.1f MiB", (double)bytes / (1024.0 * 1024.0));
        }else{
            std::snprintf(text, sizeof(text), "%.1f KiB", (double)bytes / 1024.0);
        }
        return text;
    }

    bool nameContains(const std::string& name, const char* part){
        const std::string wanted(part);
        return std::search(name.begin(), name.end(), wanted.begin(), wanted.end(), [](unsigned char a, unsigned char b){
            return std::tolower(a) == std::tolower(b);
        }) != name.end();
    }

}

void SystemsWindow::setOpen(bool open){
    if (open && !windowOpen) focusRequested = true;
    windowOpen = open;
}

void SystemsWindow::show(){
    rowRects.clear();
    if (!windowOpen) return;

    if (focusRequested){
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)){
        ImGui::End();
        return;
    }

    // Play: the running game's scene; Edit: the selected scene (its statistics only)
    SceneProject* scene = nullptr;
    bool playing = false;
    const uint32_t playId = project->getPlaySessionSceneId();
    if (playId != NULL_PROJECT_SCENE){
        SceneProject* running = project->getScene(playId);
        if (running && running->scene && (running->playState == ScenePlayState::PLAYING || running->playState == ScenePlayState::PAUSED)){
            scene = running;
            playing = true;
        }
    }
    if (!scene){
        scene = project->getSelectedScene();
    }
    if (!scene || !scene->scene){
        ImGui::TextDisabled("No scene is open.");
        ImGui::End();
        return;
    }

    const char* note = playing ? "(Play)" : "(Edit: Enabled and Every N apply in Play mode)";
    responsive::Flow row;
    row.nextText(scene->name.c_str());
    textfit::text(scene->name.c_str());
    row.nextText(note);
    textfit::wrappedDisabled(note);
    ImGui::SetNextItemWidth(std::min(responsive::em(18.0f), ImGui::GetContentRegionAvail().x));
    ImGui::InputTextWithHint("##SystemsFilter", ICON_FA_MAGNIFYING_GLASS " Search systems", filter, sizeof(filter));

    // the table over the trace; beside it in a panel too short for both
    const bool shortPanel = ImGui::GetContentRegionAvail().y < responsive::em(20.0f);
    responsive::Split split("##SystemsPanes", &tableShare, &shownPane, "Systems", "Wave Trace",
                            ImVec2(shortPanel ? responsive::em(26.0f) : FLT_MAX * 0.25f, responsive::em(9.0f)),
                            ImVec2(responsive::em(18.0f), responsive::em(8.0f)), 0.0f, ImGuiChildFlags_None, 0.55f);
    if (split.beginFirst()){
        drawTable(scene, playing);
    }
    split.endFirst();
    if (split.beginSecond()){
        if (Theme::foldoutHeader("Wave trace", ImGuiTreeNodeFlags_DefaultOpen)){
            drawTrace(scene);
        }
        ImGui::Separator();
        drawFooter(scene);
    }
    split.endSecond();

    ImGui::End();
}

void SystemsWindow::drawTable(SceneProject* sceneProject, bool playing){
    SystemScheduler& scheduler = sceneProject->scene->getScheduler();
    rowRects.clear();

    struct Row {
        SystemPhase phase;
        size_t wave;
        ScheduledSystem* system;
    };
    std::vector<Row> rows;
    for (SystemPhase phase : {SystemPhase::FixedUpdate, SystemPhase::Update, SystemPhase::PostUpdate, SystemPhase::Draw}){
        const auto waves = scheduler.getWaves(phase);
        for (size_t wave = 0; wave < waves.size(); wave++){
            for (ScheduledSystem* system : waves[wave]){
                if (!filter[0] || nameContains(system->getName(), filter)) rows.push_back({phase, wave, system});
            }
        }
    }
    if (rows.empty()){
        textfit::wrappedDisabled(filter[0] ? "No system of that name." : "This scene has no systems.");
        return;
    }

    const ImGuiTableColumnFlags number = ImGuiTableColumnFlags_PreferSortDescending;
    FitTable table("##systems", {{"Phase", 5.5f, 30, ImGuiTableColumnFlags_NoSort},
                                 {"Wave", 2.6f, 10, ImGuiTableColumnFlags_NoSort},
                                 {"System", 9.0f, FitTable::MAIN},
                                 {"Avg ms", 3.6f, 80, number},
                                 {"Max ms", 3.6f, 40, number},
                                 {"Last ms", 3.6f, 20, number},
                                 {"Enabled", 4.0f, 70, ImGuiTableColumnFlags_NoSort},
                                 {"Every N", 4.2f, 50, ImGuiTableColumnFlags_NoSort}});
    // unsorted: the order they run in. A click on a time puts the slowest first, a third one goes back
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate;
    if (sortColumn >= 0) table.sortedBy(sortColumn, sortAscending);
    if (!table.begin(flags)){
        return;
    }
    if (ImGuiTableSortSpecs* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsDirty){
        sortColumn = sort->SpecsCount > 0 ? sort->Specs[0].ColumnIndex : -1;
        sortAscending = sort->SpecsCount > 0 && sort->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
        sort->SpecsDirty = false;
    }
    if (sortColumn >= 0){
        std::stable_sort(rows.begin(), rows.end(), [this](const Row& a, const Row& b){
            const Row& x = sortAscending ? a : b;
            const Row& y = sortAscending ? b : a;
            switch (sortColumn){
                case 3: return x.system->getTiming().averageMs() < y.system->getTiming().averageMs();
                case 4: return x.system->getTiming().maxMs() < y.system->getTiming().maxMs();
                case 5: return x.system->getTiming().lastMs() < y.system->getTiming().lastMs();
                default: return x.system->getName() < y.system->getName();
            }
        });
    }
    // the rows' visible area: under the frozen header row, inside the table's scroll view
    ImRect view = ImGui::GetCurrentTable()->InnerClipRect;
    view.Min.y = std::max(view.Min.y, ImGui::GetCursorScreenPos().y);

    for (const Row& row : rows){
        ScheduledSystem* system = row.system;
        const SystemTiming& timing = system->getTiming();
        auto value = [&](int column) -> std::string {
            char text[32] = "";
            switch (column){
                case 0: return systemPhaseName(row.phase);
                case 1: return std::to_string(row.wave);
                case 3: std::snprintf(text, sizeof(text), "%.3f", timing.averageMs()); return text;
                case 4: std::snprintf(text, sizeof(text), "%.3f", timing.maxMs()); return text;
                case 5: std::snprintf(text, sizeof(text), "%.3f", timing.lastMs()); return text;
                case 6: return system->isEnabled() ? "On" : "Off";
                case 7: return std::to_string(system->getEveryNFrames());
                default: return system->getName();
            }
        };
        ImGui::PushID(system);
        table.nextRow(value);
        for (int column = 0; column < 6; column++){
            if (ImGui::TableNextColumn()){
                table.text(value(column));
            }
            // the switch is here too: a narrow panel has no room for its column
            if (column == 2 && ImGui::BeginPopupContextItem("##system_menu")){
                bool enabled = system->isEnabled();
                if (ImGui::MenuItem("Enabled", nullptr, &enabled, playing)){
                    scheduler.setEnabled(system->getName(), enabled);
                }
                ImGui::EndPopup();
            }
        }

        ImGui::BeginDisabled(!playing);
        if (ImGui::TableNextColumn()){
            bool enabled = system->isEnabled();
            if (ImGui::Checkbox("##enabled", &enabled)){
                scheduler.setEnabled(system->getName(), enabled);
            }
            const ImRect box(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            rowRects.push_back({systemPhaseName(row.phase), system->getName(), box.Min.x, box.Min.y, box.GetWidth(), box.GetHeight(),
                                view.Contains(box)});
        }else{
            rowRects.push_back({systemPhaseName(row.phase), system->getName(), 0.0f, 0.0f, 0.0f, 0.0f, false});
        }
        if (ImGui::TableNextColumn()){
            int every = (int)system->getEveryNFrames();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputInt("##every", &every, 0, 0)){
                scheduler.setEveryNFrames(system->getName(), (uint32_t)std::clamp(every, 1, 1000));
            }
        }
        ImGui::EndDisabled();
        if (!playing && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)){
            ImGui::SetTooltip("Every N applies in Play mode");
        }
        ImGui::PopID();
    }
    table.end();
}

void SystemsWindow::drawTrace(SceneProject* sceneProject){
    const auto& trace = sceneProject->scene->getScheduler().getLastTrace();
    if (trace.empty()){
        ImGui::TextDisabled("No frame has run yet.");
        return;
    }
    double end = 0.0;
    for (const WaveTraceEntry& entry : trace){
        end = std::max(end, entry.endUs);
    }
    end = std::max(end, 1.0);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    // the longest label's width, up to half of the panel (without the phase when that is too little)
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float room = ImGui::GetContentRegionAvail().x;
    float longest = 0.0f;
    for (const WaveTraceEntry& entry : trace){
        longest = std::max(longest, ImGui::CalcTextSize((std::string(systemPhaseName(entry.phase)) + "/" + *entry.system).c_str()).x);
    }
    const float half = std::floor(room * 0.5f);
    const bool phaseInLabel = longest + gap <= half;
    const float labelWidth = std::min(longest + gap, half);
    const float barHeight = ImGui::GetTextLineHeight();
    const float width = std::max(room - labelWidth, 1.0f);
    for (const WaveTraceEntry& entry : trace){
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        bool cut = false;
        const std::string label = std::string(systemPhaseName(entry.phase)) + "/" + *entry.system;
        ImGui::TextUnformatted(textfit::line(phaseInLabel ? label : *entry.system, labelWidth - gap, &cut).c_str());
        if ((cut || !phaseInLabel) && ImGui::IsItemHovered()){
            ImGui::SetTooltip("%s", label.c_str());
        }
        const float x0 = std::min(origin.x + labelWidth + (float)(entry.startUs / end) * width, origin.x + room - 1.0f);
        const float x1 = std::max(x0 + 1.0f, origin.x + labelWidth + (float)(entry.endUs / end) * width);
        draw->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x1, origin.y + barHeight),
                            ImGui::GetColorU32(entry.wave % 2 ? ImGuiCol_PlotHistogramHovered : ImGuiCol_PlotHistogram));
        // (a bar can be a pixel wide: its whole line answers)
        if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(origin.x + labelWidth, origin.y), ImVec2(origin.x + room, origin.y + barHeight))){
            ImGui::SetTooltip("%s, wave %u: %.1f us to %.1f us", entry.system->c_str(), entry.wave, entry.startUs, entry.endUs);
        }
    }
    ImGui::TextDisabled("Frame: %.1f us", end);
}

void SystemsWindow::drawFooter(SceneProject* sceneProject){
    Scene* scene = sceneProject->scene;
    size_t holes = 0, dirty = 0, bytes = scene->getMetadataBytes(), heap = 0, used = 0;
    // what each type's components hold in arrays of their own (one pass: while the window draws)
    std::vector<size_t> heapOf(scene->getComponentTypeCount(), 0);
    for (size_t id = 0; id < scene->getComponentTypeCount(); id++){
        ComponentArrayBase* array = scene->getComponentArray((ComponentId)id);
        holes += array->getHoleCount();
        dirty += array->isOrderDirty() ? 1 : 0;
        bytes += array->componentBytes() + array->overheadBytes();
        heapOf[id] = array->arrayHeapBytes();
        heap += heapOf[id];
        used += array->size() > 0 ? 1 : 0;
    }
    const size_t entities = scene->getEntityCount();
    const size_t systemEntities = scene->getSystemEntityCount();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::Text("Entities: %zu (%zu user, %zu system)", entities, entities - systemEntities, systemEntities);
    ImGui::Text("Component types: %zu / %zu (%zu in use)", scene->getComponentTypeCount(), kMaxComponentTypes, used);
    ImGui::Text("Pending holes: %zu   Arrays to re-sort: %zu   ECS memory: %s (+ %s in component arrays)", holes, dirty,
                bytesLabel(bytes).c_str(), bytesLabel(heap).c_str());
    if (ImGui::TreeNode("Components per type")){
        for (size_t id = 0; id < scene->getComponentTypeCount(); id++){
            const ComponentArrayBase* array = scene->getComponentArray((ComponentId)id);
            if (array->size() > 0){
                ImGui::Text("%s: %zu (%s each, %s in arrays)", componentLabel(scene, (ComponentId)id).c_str(), array->size(),
                            bytesLabel(array->componentSize()).c_str(), bytesLabel(heapOf[id]).c_str());
            }
        }
        ImGui::TreePop();
    }
    ImGui::PopTextWrapPos();
}
