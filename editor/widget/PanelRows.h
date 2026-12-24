// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Label and value rows in two columns, for the tool panels (Terrain, Voxel Volume, Vertex Paint...):
// the label column is as wide as its longest label and hardly over half of the panel, and a label
// with less room than it needs ends with an ellipsis, whole in its tooltip.

#include "util/TextFit.h"

#include "imgui.h"

#include <algorithm>
#include <string>

namespace jasperengine::editor::ui {

    // BeginTable with the label column sized for `longest`; ImGui::EndTable when true
    inline bool beginPanelRows(const char* id, const char* longest, ImGuiTableFlags flags = 0) {
        const float room = ImGui::GetContentRegionAvail().x;
        if (!ImGui::BeginTable(id, 2, flags)) return false;
        const float label = ImGui::CalcTextSize(longest).x + ImGui::GetStyle().ItemInnerSpacing.x;
        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed, std::min(label, room * 0.54f));
        ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    // A label in the room its cell has
    inline void panelLabel(const char* label, const char* tooltip = nullptr, bool dim = false) {
        ImGui::AlignTextToFramePadding();
        bool cut = false;
        const std::string shown = textfit::line(label, ImGui::GetContentRegionAvail().x, &cut);
        if (dim) ImGui::TextDisabled("%s", shown.c_str());
        else ImGui::TextUnformatted(shown.c_str());
        if (!cut && !tooltip) return;
        if (cut && tooltip) ImGui::SetItemTooltip("%s\n%s", label, tooltip);
        else ImGui::SetItemTooltip("%s", cut ? label : tooltip);
    }

    // The next row's label; the cursor and the next item's width go to its value
    inline void panelRow(const char* label, const char* tooltip = nullptr, bool dim = false) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        panelLabel(label, tooltip, dim);
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0f);
    }

}
