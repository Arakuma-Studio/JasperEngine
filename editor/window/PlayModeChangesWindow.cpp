// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "PlayModeChangesWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"

#include "Out.h"
#include "Project.h"
#include "command/CommandNames.h"
#include "command/PlayChangeReview.h"

#include "imgui.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // What the row changes, as the Property column shows it
    std::string rowLabel(const KeepRow& row) {
        switch (row.kind) {
            case KeepRow::Kind::Property: return CommandNames::property(row.property);
            case KeepRow::Kind::Transform: return "Position, Rotation, Scale";
            case KeepRow::Kind::Component: return row.property.empty() ? std::string("Values") : row.property;
            case KeepRow::Kind::AddComponent: return "Added";
            case KeepRow::Kind::RemoveComponent: return "Removed";
            case KeepRow::Kind::Name: return "Name";
            case KeepRow::Kind::State: return row.property;
            case KeepRow::Kind::Created: return "Created";
            case KeepRow::Kind::Deleted: return "Deleted";
            case KeepRow::Kind::Unsupported: return row.property;
        }
        return row.property;
    }

    std::string componentLabel(const KeepRow& row) {
        return row.hasComponent ? CommandNames::component(row.component) : std::string("GameObject");
    }

}

PlayModeChangesWindow::PlayModeChangesWindow(Project* project): project(project) {
}

void PlayModeChangesWindow::setOpen(bool open) {
    if (open && !windowOpen) focusRequested = true;
    if (!open && windowOpen) {
        // closing the window discards (R35)
        discard();
    }
    windowOpen = open;
}

void PlayModeChangesWindow::openFor(uint32_t id) {
    sceneId = id;
    checked.clear();
    if (const PlayChangeReview::Pending* pending = PlayChangeReview::get().pending(id)) {
        for (const KeepRow& row : pending->rows) {
            checked[row.id] = row.keepable;
        }
    }
    focusRequested = true;
    windowOpen = true;
}

void PlayModeChangesWindow::keep(bool all) {
    std::vector<uint64_t> ids;
    for (const auto& [id, keepIt] : checked) {
        if (all || keepIt) ids.push_back(id);
    }
    const PlayChangeReview::ApplyResult result = PlayChangeReview::get().apply(project, sceneId, &ids);
    for (const auto& [rowId, why] : result.skipped) {
        Out::warning("Play Mode Changes: a change was not kept: %s", why.c_str());
    }
    checked.clear();
}

void PlayModeChangesWindow::discard() {
    PlayChangeReview::get().discard(sceneId);
    checked.clear();
}

void PlayModeChangesWindow::show() {
    if (!windowOpen) return;

    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    bool open = true;
    if (!ImGui::Begin(WINDOW_NAME, &open)) {
        ImGui::End();
        if (!open) setOpen(false);
        return;
    }

    // the scene the review is for, else any scene with one
    const PlayChangeReview::Pending* pending = PlayChangeReview::get().pending(sceneId);
    if (!pending) {
        for (uint32_t id : PlayChangeReview::get().pendingScenes()) {
            openFor(id);
            pending = PlayChangeReview::get().pending(id);
            break;
        }
    }
    if (!pending) {
        responsive::emptyState(nullptr, "No changes from Play mode to review", "Edits made while playing are listed here after Stop.");
        ImGui::End();
        if (!open) setOpen(false);
        return;
    }

    ImGui::TextWrapped("Changes made while '%s' played. Keep the ones you want: they are applied as one undo step.", pending->sceneName.c_str());

    const float buttonsWidth = textfit::buttonWidth("Keep Selected") + textfit::buttonWidth("Keep All") + textfit::buttonWidth("Discard") +
                               ImGui::GetStyle().ItemSpacing.x * 2.0f;
    const int footerRows = buttonsWidth <= ImGui::GetContentRegionAvail().x ? 1 : 2;
    const float footerHeight = ImGui::GetFrameHeightWithSpacing() * static_cast<float>(footerRows) + ImGui::GetStyle().ItemSpacing.y;
    // a narrow panel keeps the change and its two values; the step is in the row's tooltip
    const bool showStep = ImGui::GetContentRegionAvail().x >= responsive::em(32.0f);
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
        ImGuiTableFlags_ScrollY;
    if (ImGui::BeginTable("##PlayModeChanges", 4, flags, ImVec2(0, -footerHeight))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Change", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Edit Value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Play Value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Step", ImGuiTableColumnFlags_WidthStretch | (showStep ? 0 : ImGuiTableColumnFlags_Disabled), 1.2f);
        ImGui::TableHeadersRow();

        // GameObject > component > rows, in the order the rows came
        std::vector<Entity> gameObjects;
        for (const KeepRow& row : pending->rows) {
            if (std::find(gameObjects.begin(), gameObjects.end(), row.entity) == gameObjects.end()) gameObjects.push_back(row.entity);
        }
        for (Entity entity : gameObjects) {
            std::string name;
            for (const KeepRow& row : pending->rows) {
                if (row.entity == entity) { name = row.entity == NULL_ENTITY ? "Other Steps" : row.gameObject; break; }
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID((int)entity);
            const bool expanded = ImGui::TreeNodeEx(name.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_LabelSpanAllColumns);
            // a click on the GameObject selects it (an undo step like any selection)
            if (ImGui::IsItemClicked() && entity != NULL_ENTITY && project->getScene(sceneId)) {
                SceneProject* scene = project->getScene(sceneId);
                if (scene->scene->isEntityCreated(entity)) project->setSelectedEntity(sceneId, entity);
            }
            if (expanded) {
                std::vector<std::string> components;
                for (const KeepRow& row : pending->rows) {
                    if (row.entity != entity) continue;
                    const std::string component = componentLabel(row);
                    if (std::find(components.begin(), components.end(), component) == components.end()) components.push_back(component);
                }
                for (const std::string& component : components) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    const bool open = ImGui::TreeNodeEx(component.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_LabelSpanAllColumns);
                    if (!open) continue;
                    for (const KeepRow& row : pending->rows) {
                        if (row.entity != entity || componentLabel(row) != component) continue;
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::PushID((int)row.id);
                        ImGui::BeginDisabled(!row.keepable);
                        bool keepIt = checked[row.id] && row.keepable;
                        const std::string label = rowLabel(row);
                        const float labelRoom = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x;
                        bool cut = false;
                        const std::string shown = textfit::line(label, std::max(labelRoom, responsive::em(2.0f)), &cut);
                        if (ImGui::Checkbox(shown.c_str(), &keepIt)) checked[row.id] = keepIt;
                        ImGui::EndDisabled();
                        if (row.keepable && (cut || !showStep) && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                            ImGui::SetTooltip("%s\n%s", label.c_str(), row.source.c_str());
                        }
                        if (!row.keepable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                            ImGui::SetTooltip("%s", row.reason.c_str());
                        }
                        ImGui::TableNextColumn();
                        textfit::text(row.editValue.c_str());
                        ImGui::TableNextColumn();
                        textfit::text(row.playValue.c_str());
                        if (ImGui::TableNextColumn()) {
                            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                            textfit::text(row.source.c_str());
                            ImGui::PopStyleColor();
                        }
                        ImGui::PopID();
                    }
                    ImGui::TreePop();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    responsive::Flow buttons;
    buttons.nextButton("Keep Selected");
    if (ImGui::Button("Keep Selected")) keep(false);
    buttons.nextButton("Keep All");
    if (ImGui::Button("Keep All")) keep(true);
    buttons.nextButton("Discard");
    if (ImGui::Button("Discard")) discard();

    ImGui::End();
    if (!open) setOpen(false);
}
