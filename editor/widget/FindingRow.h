// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A row of a list of findings (Navigation's Problems, Lighting's Findings): a status icon and the
// whole message, wrapped beside it, so the reason and the fix it ends with are read in a panel of
// any width. The row is one clickable item under `id` ("##navproblem.<code>.<entity>").

#include "util/Responsive.h"

#include "imgui.h"

#include <algorithm>
#include <string>

namespace jasperengine::editor::ui {

    // rightReserve: room for a button beside the row's first line, drawn by the caller after it
    inline bool findingRow(const char* icon, const ImVec4& iconColor, const std::string& message, const std::string& id,
                           float rightReserve = 0.0f, bool selected = false) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float iconWidth = ImGui::CalcTextSize(icon).x + ImGui::GetStyle().ItemInnerSpacing.x;
        const float width = std::max(responsive::em(4.0f), ImGui::GetContentRegionAvail().x - rightReserve);
        const float wrap = std::max(responsive::em(2.0f), width - iconWidth);
        const float height = ImGui::CalcTextSize(message.c_str(), nullptr, false, wrap).y;
        const bool clicked = ImGui::Selectable(id.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(width, height));
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddText(at, ImGui::GetColorU32(iconColor), icon);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(at.x + iconWidth, at.y), ImGui::GetColorU32(ImGuiCol_Text), message.c_str(), nullptr, wrap);
        return clicked;
    }

}
