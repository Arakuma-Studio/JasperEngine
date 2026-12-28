// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "NavigationWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "widget/ColorField.h"
#include "widget/FindingRow.h"

#include "App.h"
#include "Backend.h"
#include "Project.h"
#include "Theme.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/AddComponentCmd.h"
#include "component/NavGridComponent.h"
#include "component/NavMeshSurfaceComponent.h"
#include "external/IconsFontAwesome6.h"
#include "imgui.h"
#include "navigation/NavigationEditor.h"
#include "navigation/NavigationSettingsCmd.h"
#include "subsystem/NavigationSystem.h"
#include "window/SceneWindow.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;

struct NavigationWindow::SurfaceRow {
    SceneProject* sceneProject = nullptr;
    Entity entity = NULL_ENTITY;
    NavSurfaceStatus status;
    const NavBakeResult* last = nullptr;
    const nav::NavCoverage* coverage = nullptr;     // null: not baked
    bool baking = false;
    bool playing = false;
};

NavigationWindow::NavigationWindow(Project* project): project(project) {
}

void NavigationWindow::setOpen(bool open) {
    windowOpen = open;
}

void NavigationWindow::commit(const char* name) {
    draft.settings.sanitize();
    if (draft != project->settings().getNavigationSettings())
        project->getProjectCommandHistory()->addCommand(new NavigationSettingsCmd(project, draft, name));
    dirty = false;
}

void NavigationWindow::show() {
    if (!windowOpen) return;
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(640, 460)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    // what the project holds, unless an edit of this window is in progress
    if (!dirty) draft = project->settings().getNavigationSettings();
    if (ImGui::BeginTabBar("##NavigationTabs", ImGuiTabBarFlags_FittingPolicyShrink)) {
        if (ImGui::BeginTabItem("Agents")) {
            drawAgents();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Areas")) {
            drawAreas();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Surfaces")) {
            drawSurfaces();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Grids")) {
            drawGrids();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void NavigationWindow::drawAgents() {
    std::vector<nav::AgentTypeSettings>& agents = draft.settings.agentTypes;
    int removeIndex = -1;
    const auto nameField = [&](size_t i, float width) {
        nav::AgentTypeSettings& agent = agents[i];
        char name[128];
        std::snprintf(name, sizeof(name), "%s", agent.name.c_str());
        ImGui::SetNextItemWidth(width);
        if (ImGui::InputText("##name", name, sizeof(name))) {
            agent.name = name;
            dirty = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            // names stay unique and non-empty
            if (agent.name.empty()) agent.name = "Agent " + std::to_string(agent.id);
            for (size_t j = 0; j < agents.size(); j++) {
                if (j != i && agents[j].name == agent.name) agent.name += " " + std::to_string(agent.id);
            }
            commit("Rename Agent Type");
        }
    };
    const auto valueField = [&](const char* id, float& value, float minimum, float maximum, const char* format) {
        ImGui::PushID(id);
        if (ImGui::DragFloat("##v", &value, 0.01f, minimum, maximum, format)) dirty = true;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit("Change Agent Type");
        ImGui::PopID();
    };
    const auto removeButton = [&](size_t i) {
        ImGui::BeginDisabled(agents.size() <= 1);
        if (ImGui::SmallButton(ICON_FA_TRASH_CAN)) removeIndex = (int)i;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(agents.size() <= 1 ? "A project keeps one agent type" : "Remove this agent type (surfaces and agents of it fall back to the first)");
    };
    if (ImGui::GetContentRegionAvail().x < responsive::em(36.0f)) {
        // too narrow for a column each: every agent type is a block of rows
        for (size_t i = 0; i < agents.size(); i++) {
            nav::AgentTypeSettings& agent = agents[i];
            ImGui::PushID((int)agent.id);
            if (i > 0) ImGui::Separator();
            const float removeWidth = textfit::buttonWidth(ICON_FA_TRASH_CAN) + ImGui::GetStyle().ItemSpacing.x;
            nameField(i, std::max(responsive::em(4.0f), ImGui::GetContentRegionAvail().x - removeWidth));
            ImGui::SameLine();
            removeButton(i);
            responsive::Form form(8.0f, 5.0f);
            form.row("Radius");
            valueField("r", agent.radius, 0.01f, 100.0f, "%.2f m");
            form.row("Height");
            valueField("h", agent.height, 0.01f, 100.0f, "%.2f m");
            form.row("Step Height", "The highest step the agent walks up");
            valueField("s", agent.stepHeight, 0.0f, 100.0f, "%.2f m");
            form.row("Max Slope", "The steepest ground the agent walks on");
            valueField("a", agent.maxSlope, 0.0f, 89.0f, "%.0f deg");
            ImGui::PopID();
        }
    } else if (ImGui::BeginTable("##NavAgents", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        for (const char* label : {"Radius", "Height", "Step Height", "Max Slope"}) ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(28.0f));
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < agents.size(); i++) {
            nav::AgentTypeSettings& agent = agents[i];
            ImGui::PushID((int)agent.id);
            ImGui::TableNextRow();
            const auto cell = [&](const char* id, float& value, float minimum, float maximum, const char* format) {
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-1);
                valueField(id, value, minimum, maximum, format);
            };
            ImGui::TableNextColumn();
            nameField(i, -1.0f);
            cell("r", agent.radius, 0.01f, 100.0f, "%.2f m");
            cell("h", agent.height, 0.01f, 100.0f, "%.2f m");
            cell("s", agent.stepHeight, 0.0f, 100.0f, "%.2f m");
            cell("a", agent.maxSlope, 0.0f, 89.0f, "%.0f deg");
            ImGui::TableNextColumn();
            removeButton(i);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeIndex >= 0) {
        agents.erase(agents.begin() + removeIndex);
        commit("Remove Agent Type");
    }
    if (ImGui::Button(ICON_FA_PLUS " Add Agent Type")) {
        nav::AgentTypeSettings agent;
        agent.id = draft.settings.nextAgentTypeId();
        agent.name = "Agent " + std::to_string(agent.id);
        agents.push_back(agent);
        commit("Add Agent Type");
    }
    textfit::wrappedDisabled("A NavMesh Surface is baked for one agent type. Changing a type puts its bakes out of date: bake them again.");
}

void NavigationWindow::drawAreas() {
    if (!ImGui::BeginTable("##NavAreas", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(28.0f));
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Color", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(44.0f));
    ImGui::TableHeadersRow();
    for (int i = 0; i < nav::AREA_COUNT; i++) {
        nav::AreaSettings& area = draft.settings.areas[(size_t)i];
        ImGui::PushID(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%d", i);
        ImGui::TableNextColumn();
        const bool fixed = i <= nav::AREA_JUMP;
        ImGui::BeginDisabled(fixed);
        char name[128];
        std::snprintf(name, sizeof(name), "%s", area.name.c_str());
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##name", name, sizeof(name))) {
            area.name = name;
            dirty = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) commit("Rename Area");
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(i == nav::AREA_NOT_WALKABLE);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::DragFloat("##cost", &area.cost, 0.05f, 1.0f, 1000.0f, "%.2f")) {
            area.cost = std::max(1.0f, area.cost);
            dirty = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) commit("Change Area Cost");
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        ui::ColorFieldOptions colorOptions;
        colorOptions.linearStorage = false;
        colorOptions.label = "Area Color";
        Vector4 color = area.color;
        const ui::EditPhase colorPhase = ui::colorField("##color", color, colorOptions);
        if (colorPhase == ui::EditPhase::Changing || colorPhase == ui::EditPhase::Cancelled) {
            area.color = color;
            dirty = true;
        }
        // the window's session is one Navigation settings step (a cancel restores, adding none)
        if (colorPhase == ui::EditPhase::Committed || colorPhase == ui::EditPhase::Cancelled) commit("Change Area Color");
        ImGui::PopID();
    }
    ImGui::EndTable();
    textfit::wrappedDisabled("Cost multiplies the distance walked over an area: agents go around a costly one when that is cheaper. It applies at once, with no bake. Not Walkable is never entered.");
}

void NavigationWindow::refresh() {
    const double now = ImGui::GetTime();
    if (refreshedAt >= 0.0 && now - refreshedAt < REFRESH_SECONDS) return;
    refreshedAt = now;
    NavigationEditor& navEditor = NavigationEditor::get();
    ProjectFindingOptions options;
    // the stale counts the editor already keeps (one collection a second at most)
    options.dirtyTilesOf = [this, &navEditor](uint32_t sceneId, Entity surface) { return navEditor.dirtyTiles(project, sceneId, surface); };
    findings = collectProjectFindings(project, nullptr, options);
    coverages.clear();
    for (SceneProject& sceneProject : project->getScenes()) {
        if (!sceneProject.scene) continue;
        NavigationSystem* system = NavigationEditor::systemOf(sceneProject);
        auto array = sceneProject.scene->getComponentArray<NavMeshSurfaceComponent>();
        for (size_t i = 0; system && i < array->size(); i++) {
            Coverage coverage;
            coverage.sceneId = sceneProject.id;
            coverage.surface = array->getEntity(i);
            coverage.coverage = system->getCoverage(coverage.surface);
            coverages.push_back(coverage);
        }
    }
}

void NavigationWindow::drawSurfaces() {
    refresh();
    NavigationEditor& navEditor = NavigationEditor::get();
    bool any = false;
    for (SceneProject& sceneProject : project->getScenes()) {
        if (!sceneProject.scene) continue;
        auto array = sceneProject.scene->getComponentArray<NavMeshSurfaceComponent>();
        if (array->size() == 0) continue;
        any = true;
        std::vector<SurfaceRow> rows;
        NavigationSystem* system = NavigationEditor::systemOf(sceneProject);
        ImGui::PushID((int)sceneProject.id);
        ImGui::SeparatorText(sceneProject.name.c_str());
        const bool playing = sceneProject.playState != ScenePlayState::STOPPED;
        ImGui::BeginDisabled(playing || !nav::isNavMeshAvailable());
        if (ImGui::Button(ICON_FA_HAMMER " Bake All")) {
            // (NavigationEditor logs what it refuses)
            std::string error;
            navEditor.bakeAll(project, sceneProject.id, NavBakeMode::DIRTY, error);
        }
        ImGui::EndDisabled();
        std::vector<Entity> entities;
        for (size_t i = 0; i < array->size(); i++) entities.push_back(array->getEntity(i));
        std::sort(entities.begin(), entities.end());
        for (Entity entity : entities) {
            SurfaceRow row;
            row.sceneProject = &sceneProject;
            row.entity = entity;
            row.playing = playing;
            if (system) {
                row.status = system->getSurfaceStatus(entity);
                row.last = system->getLastBakeResult(entity);
            }
            row.baking = row.status.state == NavBakeState::BAKING || navEditor.isBaking(sceneProject.id, entity);
            const auto coverage = std::find_if(coverages.begin(), coverages.end(), [&](const Coverage& c) {
                return c.sceneId == sceneProject.id && c.surface == entity;
            });
            if (coverage != coverages.end() && row.status.state != NavBakeState::NOT_BAKED) row.coverage = &coverage->coverage;
            rows.push_back(row);
        }
        if (ImGui::GetContentRegionAvail().x < responsive::em(54.0f)) {
            for (const SurfaceRow& row : rows) drawSurfaceBlock(row);
        } else {
            drawSurfaceTable(rows);
        }
        ImGui::PopID();
    }
    if (!any) {
        SceneProject* selected = project->getSelectedScene();
        const std::vector<Entity> entities = selected && selected->scene ? project->getSelectedEntities(selected->id) : std::vector<Entity>();
        const bool canAdd = entities.size() == 1 && selected->playState == ScenePlayState::STOPPED;
        const char* hint = canAdd ? "It marks the ground agents walk on. Add one to the selected GameObject, then bake it."
                                  : "It marks the ground agents walk on. Select the ground in the Hierarchy, or use Add Component > Navigation > NavMesh Surface.";
        const int pressed = canAdd ? responsive::emptyState(nullptr, "No NavMesh Surface in the open scenes", hint, {"Add NavMesh Surface to Selection"})
                                   : responsive::emptyState(nullptr, "No NavMesh Surface in the open scenes", hint);
        if (pressed == 0) CommandHandle::get(selected->id)->addCommandNoMerge(new AddComponentCmd(project, selected->id, entities[0], ComponentType::NavMeshSurfaceComponent));
    }
    if (any || !findings.empty()) drawProblems();
}

// One text of a surface's row: a click selects the surface, a double-click frames it too
void NavigationWindow::surfaceCell(const SurfaceRow& row, const std::string& text, const char* key, float width) {
    const std::string id = std::to_string(row.sceneProject->id) + "." + std::to_string(row.entity);
    if (!ImGui::Selectable((text + "##" + key + id).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(width, 0.0f))) return;
    project->setSelectedEntity(row.sceneProject->id, row.entity);
    if (!ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) return;
    if (SceneWindow* sceneWindow = Backend::getApp().getSceneWindow()) sceneWindow->frameEntities(row.sceneProject->id, row.sceneProject->id, {row.entity});
}

void NavigationWindow::drawSurfaceState(const SurfaceRow& row) {
    NavigationEditor& navEditor = NavigationEditor::get();
    const NavigationEditor::LastBake* failed = navEditor.lastBake(row.sceneProject->id, row.entity);
    if (row.baking) {
        ImGui::ProgressBar(row.status.progress, ImVec2(-1, 0));
    } else if (failed && !failed->ok && !failed->cancelled) {
        // the session's last bake failed (S74 R3): until a bake succeeds
        ImGui::TextColored(Theme::Colors::ErrorText, "Bake failed");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", failed->error.c_str());
    } else if (row.status.state == NavBakeState::NOT_BAKED) {
        ImGui::TextUnformatted("Not baked");
        if (!row.status.loadError.empty()) ImGui::SetItemTooltip("Its NavMesh Data cannot be read: %s. Bake it again.", row.status.loadError.c_str());
    } else {
        const int dirtyTiles = row.playing ? row.status.dirtyTiles : navEditor.dirtyTiles(project, row.sceneProject->id, row.entity);
        if (dirtyTiles > 0) {
            ImGui::TextColored(Theme::Colors::WarningText, "Out of date");
            ImGui::SetItemTooltip("%d tile%s changed since the bake. Bake builds only those.", dirtyTiles, dirtyTiles == 1 ? "" : "s");
        } else {
            ImGui::TextUnformatted("Baked");
        }
    }
}

// The last bake of this session: time, tiles, warnings; the row opens to them, the error and its hint
void NavigationWindow::drawSurfaceLastBake(const SurfaceRow& row) {
    const NavBakeResult* last = row.last;
    if (!last) {
        ImGui::TextDisabled("\xE2\x80\x93");
        ImGui::SetItemTooltip("Not baked in this session");
        return;
    }
    const std::string id = std::to_string(row.sceneProject->id) + "." + std::to_string(row.entity);
    char summary[160];
    if (last->ok) {
        std::snprintf(summary, sizeof(summary), "%.0f ms, %d/%d tiles", last->milliseconds, last->tilesBuilt, last->tilesTotal);
    } else {
        std::snprintf(summary, sizeof(summary), "%s", last->cancelled ? "Cancelled" : "Failed");
    }
    std::string label = summary;
    if (!last->warnings.empty()) label += "  " ICON_FA_TRIANGLE_EXCLAMATION " " + std::to_string(last->warnings.size());
    const bool details = !last->warnings.empty() || !last->ok;
    if (!last->ok && !last->cancelled) ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::ErrorText);
    const bool open = ImGui::TreeNodeEx((label + "##lastbake" + id).c_str(),
                                        ImGuiTreeNodeFlags_SpanAvailWidth | (details ? 0 : ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen));
    if (!last->ok && !last->cancelled) ImGui::PopStyleColor();
    if (!open || !details) return;
    ImGui::PushTextWrapPos(0.0f);
    if (!last->ok && !last->error.empty()) {
        ImGui::TextColored(Theme::Colors::ErrorText, "%s", last->error.c_str());
        ImGui::SetItemTooltip("%s", nav::bakeErrorName(last->errorCode));
        if (!last->hint.empty()) ImGui::TextDisabled("%s", last->hint.c_str());
    }
    for (const std::string& warning : last->warnings) ImGui::TextColored(Theme::Colors::WarningText, "%s", warning.c_str());
    ImGui::PopTextWrapPos();
    ImGui::TreePop();
}

void NavigationWindow::drawSurfaceActions(const SurfaceRow& row) {
    NavigationEditor& navEditor = NavigationEditor::get();
    std::string error;   // (NavigationEditor logs what it refuses)
    responsive::Flow flow;
    if (row.baking) {
        flow.nextSmallButton("Cancel");
        if (ImGui::SmallButton("Cancel")) navEditor.cancel(project, row.sceneProject->id, row.entity);
    } else {
        ImGui::BeginDisabled(row.playing || !nav::isNavMeshAvailable());
        flow.nextSmallButton("Bake");
        if (ImGui::SmallButton("Bake")) navEditor.bake(project, row.sceneProject->id, row.entity, NavBakeMode::DIRTY, error);
        flow.nextSmallButton("Clear");
        if (ImGui::SmallButton("Clear")) navEditor.clear(project, row.sceneProject->id, row.entity, error);
        ImGui::EndDisabled();
    }
    flow.nextSmallButton("Select");
    if (ImGui::SmallButton("Select")) project->setSelectedEntity(row.sceneProject->id, row.entity);
}

namespace {

    std::string navAreaText(const nav::NavCoverage& coverage) {
        char text[64];
        std::snprintf(text, sizeof(text), "%.1f m\xC2\xB2", coverage.walkableArea);
        return text;
    }

    void navAreaTooltip(const nav::NavCoverage& coverage) {
        ImGui::SetItemTooltip("Walkable area; %.0f%% of its tiles' footprint", coverage.fraction * 100.0f);
    }

    void navIslandsTooltip(const nav::NavCoverage& coverage) {
        ImGui::SetItemTooltip("Connected parts (links join them); largest %.1f m\xC2\xB2. Scene view: Color By Islands", coverage.largestIslandArea);
    }

}

// A surface in a narrow panel: its name and state, what it holds, its last bake and its buttons
void NavigationWindow::drawSurfaceBlock(const SurfaceRow& row) {
    ImGui::PushID((int)row.entity);
    const std::string name = row.sceneProject->scene->getEntityName(row.entity);
    // the state beside the name, or under it when both do not fit
    const float room = ImGui::GetContentRegionAvail().x;
    const float nameWidth = ImGui::CalcTextSize(name.c_str()).x;
    const bool beside = !row.baking && nameWidth + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize("Out of date").x <= room;
    bool cut = false;
    surfaceCell(row, textfit::line(name, room, &cut), "name", beside ? nameWidth : 0.0f);
    if (cut) ImGui::SetItemTooltip("%s", name.c_str());
    if (beside) ImGui::SameLine();
    drawSurfaceState(row);
    if (row.coverage) {
        // every figure keeps its own item: a click on it selects the surface, as in the table
        responsive::Flow flow;
        const auto figure = [&](const std::string& value, const char* unit, const char* key) {
            const float width = ImGui::CalcTextSize(value.c_str()).x;
            flow.next(width + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(unit).x);
            surfaceCell(row, value, key, width);
            const bool area = key[0] == 'w';
            if (area) navAreaTooltip(*row.coverage);
            else navIslandsTooltip(*row.coverage);
            ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::TextDisabled("%s", unit);
        };
        figure(navAreaText(*row.coverage), "walkable", "walkable");
        figure(std::to_string(row.coverage->islandCount), row.coverage->islandCount == 1 ? "island" : "islands", "islands");
        char text[96];
        std::snprintf(text, sizeof(text), "%d tiles, %d polys, %.1f KB", row.status.tiles, row.status.polys, (double)row.status.bytes / 1024.0);
        textfit::wrappedDisabled(text);
    }
    if (row.last) drawSurfaceLastBake(row);
    drawSurfaceActions(row);
    ImGui::Separator();
    ImGui::PopID();
}

void NavigationWindow::drawSurfaceTable(const std::vector<SurfaceRow>& rows) {
    if (!ImGui::BeginTable("##NavSurfaces", 8, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float actions = textfit::buttonWidth("Bake") + textfit::buttonWidth("Clear") + textfit::buttonWidth("Select") + style.ItemSpacing.x * 2.0f + 1.0f;
    ImGui::TableSetupColumn("Surface", ImGuiTableColumnFlags_WidthStretch, 1.6f);
    ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Last Bake", ImGuiTableColumnFlags_WidthStretch, 1.6f);
    ImGui::TableSetupColumn("Tiles / Polys", ImGuiTableColumnFlags_WidthStretch, 1.1f);
    ImGui::TableSetupColumn("Walkable", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Islands", ImGuiTableColumnFlags_WidthStretch, 0.7f);
    ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthStretch, 0.9f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, actions);
    ImGui::TableHeadersRow();
    for (const SurfaceRow& row : rows) {
        ImGui::PushID((int)row.entity);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const std::string name = row.sceneProject->scene->getEntityName(row.entity);
        bool cut = false;
        surfaceCell(row, textfit::line(name, ImGui::GetContentRegionAvail().x, &cut), "name", 0.0f);
        if (cut) ImGui::SetItemTooltip("%s", name.c_str());
        ImGui::TableNextColumn();
        drawSurfaceState(row);
        ImGui::TableNextColumn();
        drawSurfaceLastBake(row);
        ImGui::TableNextColumn();
        ImGui::Text("%d / %d", row.status.tiles, row.status.polys);
        ImGui::TableNextColumn();
        if (row.coverage) {
            surfaceCell(row, navAreaText(*row.coverage), "walkable", 0.0f);
            navAreaTooltip(*row.coverage);
            ImGui::TableNextColumn();
            surfaceCell(row, std::to_string(row.coverage->islandCount), "islands", 0.0f);
            navIslandsTooltip(*row.coverage);
        } else {
            ImGui::TextDisabled("\xE2\x80\x93");
            ImGui::TableNextColumn();
            ImGui::TextDisabled("\xE2\x80\x93");
        }
        ImGui::TableNextColumn();
        ImGui::Text("%.1f KB", (double)row.status.bytes / 1024.0);
        ImGui::TableNextColumn();
        drawSurfaceActions(row);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void NavigationWindow::drawProblems() {
    ImGui::Spacing();
    const std::string header = "Problems (" + std::to_string(findings.size()) + ")###NavProblems";
    if (!Theme::foldoutHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (findings.empty()) {
        textfit::wrappedDisabled("No navigation problems in the open scenes.");
        return;
    }
    int index = 0;
    for (const ProjectNavFinding& item : findings) {
        ImGui::PushID(index++);
        const nav::FindingSeverity severity = item.finding.severity;
        const char* icon = severity == nav::FindingSeverity::Error ? ICON_FA_CIRCLE_XMARK
                         : severity == nav::FindingSeverity::Warning ? ICON_FA_TRIANGLE_EXCLAMATION : ICON_FA_CIRCLE_INFO;
        const ImVec4 color = severity == nav::FindingSeverity::Error ? Theme::Colors::ErrorText
                           : severity == nav::FindingSeverity::Warning ? Theme::Colors::WarningText : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        const std::string text = navFindingText(item.finding);
        // the message names its GameObject itself, nearly always
        const std::string who = item.entityName.empty() ? item.sceneName : item.entityName;
        const std::string shown = who.empty() || text.find(who) != std::string::npos ? text : who + ": " + text;
        // the id names the finding (find_ui_item "##navproblem.<code>.<entity>")
        const std::string id = "##navproblem." + item.finding.code + "." + std::to_string(item.finding.entity);
        // a click selects its GameObject, a double-click frames it in the Scene view
        const bool selectable = item.finding.entity != NULL_ENTITY && item.sceneId != 0;
        if (ui::findingRow(icon, color, shown, id) && selectable) {
            project->setSelectedEntity(item.sceneId, item.finding.entity);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (SceneWindow* sceneWindow = Backend::getApp().getSceneWindow())
                    sceneWindow->frameEntities(item.sceneId, item.sceneId, {item.finding.entity});
            }
        }
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
            ImGui::Text("%s (%s) in %s", item.finding.code.c_str(), nav::findingSeverityName(severity), item.scenePath.empty() ? item.sceneName.c_str() : item.scenePath.c_str());
            for (const auto& detail : item.finding.details) ImGui::TextDisabled("%s: %g", detail.first.c_str(), detail.second);
            if (selectable) ImGui::TextDisabled("Click: select; double-click: frame it");
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        ImGui::PopID();
    }
}

void NavigationWindow::drawGrids() {
    bool any = false;
    for (SceneProject& sceneProject : project->getScenes()) {
        if (!sceneProject.scene) continue;
        auto array = sceneProject.scene->getComponentArray<NavGridComponent>();
        if (array->size() == 0) continue;
        any = true;
        ImGui::PushID((int)sceneProject.id);
        ImGui::SeparatorText(sceneProject.name.c_str());
        std::vector<Entity> entities;
        for (size_t i = 0; i < array->size(); i++) entities.push_back(array->getEntity(i));
        std::sort(entities.begin(), entities.end());
        for (Entity entity : entities) {
            ImGui::PushID((int)entity);
            const NavGridComponent& grid = sceneProject.scene->getComponent<NavGridComponent>(entity);
            char size[64];
            std::snprintf(size, sizeof(size), ": %d x %d %s", grid.width, grid.height, grid.layout == nav::GridLayout::Hex ? "hex" : "square");
            const std::string text = sceneProject.scene->getEntityName(entity) + size;
            responsive::Flow flow;
            flow.nextText(text.c_str());
            ImGui::TextWrapped("%s", text.c_str());
            flow.nextSmallButton("Rebuild from source");
            ImGui::BeginDisabled(grid.source == NavGridSource::NONE || sceneProject.playState != ScenePlayState::STOPPED);
            if (ImGui::SmallButton("Rebuild from source")) NavigationEditor::get().rebuildGrid(project, sceneProject.id, entity);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", grid.source == NavGridSource::NONE ? "This grid is painted by hand: set a Source in the Inspector to rebuild from it"
                                        : sceneProject.playState != ScenePlayState::STOPPED ? "Stop Play to rebuild it" : "Fill the grid from its Source again");
            }
            flow.nextSmallButton("Select");
            if (ImGui::SmallButton("Select")) project->setSelectedEntity(sceneProject.id, entity);
            ImGui::PopID();
        }
        ImGui::PopID();
    }
    if (!any) {
        responsive::emptyState(nullptr, "No Nav Grid in the open scenes",
                               "It is the ground of a tile or board game, one walkable cell at a time. Add it with Add Component > Navigation > Nav Grid.");
    }
}
