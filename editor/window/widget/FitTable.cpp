// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "FitTable.h"

#include "util/Responsive.h"
#include "util/TextFit.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;

FitTable::FitTable(const char* id, std::vector<Column> columns) : id(id), columns(std::move(columns)), shown(this->columns.size(), true) {}

FitTable& FitTable::sortedBy(int column, bool ascending) {
    sortColumn = column;
    sortAscending = ascending;
    return *this;
}

std::vector<bool> FitTable::fit(const std::vector<float>& widths, const std::vector<int>& priorities, const std::vector<bool>& hidden, float padding, float room) {
    // the user's hidden columns are out before the others share the room
    std::vector<float> asked;
    std::vector<int> order;
    std::vector<size_t> index;
    for (size_t i = 0; i < widths.size(); i++) {
        if (hidden[i]) continue;
        asked.push_back(widths[i]);
        order.push_back(priorities[i]);
        index.push_back(i);
    }
    // (every column has the padding, fitItems puts it between them only)
    const std::vector<bool> fits = responsive::fitItems(asked, order, padding, room - padding, -padding);
    std::vector<bool> out(widths.size(), false);
    for (size_t i = 0; i < index.size(); i++) out[index[i]] = fits[i];
    for (size_t i = 0; i < widths.size(); i++) {
        if (priorities[i] >= KEEP) out[i] = true;
    }
    return out;
}

bool FitTable::begin(ImGuiTableFlags flags, const ImVec2& size) {
    const ImGuiStyle& style = ImGui::GetStyle();
    // the scrollbar's room is kept while there is none too: a column does not come and go with it
    const float room = ImGui::GetContentRegionAvail().x - ((flags & ImGuiTableFlags_ScrollY) ? style.ScrollbarSize : 0.0f);
    if (!ImGui::BeginTable(id, static_cast<int>(columns.size()), flags | ImGuiTableFlags_Hideable, size)) return false;

    const ImGuiTable* table = ImGui::GetCurrentTable();
    std::vector<float> widths;
    std::vector<int> priorities;
    std::vector<bool> hidden;
    for (size_t i = 0; i < columns.size(); i++) {
        const Column& column = columns[i];
        const ImGuiTableColumn& state = table->Columns[static_cast<int>(i)];
        const bool stretched = column.priority >= MAIN || (column.flags & ImGuiTableColumnFlags_WidthStretch) != 0;
        const bool sortable = (flags & ImGuiTableFlags_Sortable) && !(column.flags & ImGuiTableColumnFlags_NoSort);
        const float header = ImGui::CalcTextSize(column.name, nullptr, true).x + (sortable ? ImGui::GetFontSize() : 0.0f);
        float width = std::max(responsive::em(column.ems), std::ceil(header));
        // a width the user dragged counts as it is
        if (!stretched && (flags & ImGuiTableFlags_Resizable) && state.WidthRequest > 0.0f) width = state.WidthRequest;
        widths.push_back(width);
        priorities.push_back(static_cast<int>(i) == sortColumn ? MAIN : column.priority);
        hidden.push_back(!state.IsUserEnabled && column.priority < MAIN && static_cast<int>(i) != sortColumn);
    }
    shown = fit(widths, priorities, hidden, style.CellPadding.x * 2.0f + 1.0f, room);
    leftOut = std::find(shown.begin(), shown.end(), false) != shown.end();

    if (flags & ImGuiTableFlags_ScrollY) ImGui::TableSetupScrollFreeze(0, 1);
    for (size_t i = 0; i < columns.size(); i++) {
        const Column& column = columns[i];
        ImGuiTableColumnFlags own = column.flags;
        const bool main = column.priority >= MAIN;
        if (main || static_cast<int>(i) == sortColumn) own |= ImGuiTableColumnFlags_NoHide;
        if (main) own |= ImGuiTableColumnFlags_WidthStretch;
        else if (!(own & ImGuiTableColumnFlags_WidthStretch)) own |= ImGuiTableColumnFlags_WidthFixed;
        if (static_cast<int>(i) == sortColumn) {
            // ImGui sorts by the default column in the direction it prefers
            own |= ImGuiTableColumnFlags_DefaultSort;
            // (a tristate table steps from the preferred direction through the other one to none: a
            // preference that followed the current direction would never get there)
            if (!(flags & ImGuiTableFlags_SortTristate)) {
                own &= ~(ImGuiTableColumnFlags_PreferSortAscending | ImGuiTableColumnFlags_PreferSortDescending);
                own |= sortAscending ? ImGuiTableColumnFlags_PreferSortAscending : ImGuiTableColumnFlags_PreferSortDescending;
            }
        }
        // left out for want of room, not the user's choice: ImGui keeps that one apart
        if (!shown[i] && !hidden[i]) own |= ImGuiTableColumnFlags_Disabled;
        const bool stretched = (own & ImGuiTableColumnFlags_WidthStretch) != 0;
        ImGui::TableSetupColumn(column.name, own, stretched ? (column.weight > 0.0f ? column.weight : column.ems) : widths[i]);
    }
    ImGui::TableHeadersRow();
    return true;
}

void FitTable::end() {
    ImGui::EndTable();
}

void FitTable::nextRow(const std::function<std::string(int)>& value) {
    ImGui::TableNextRow();
    if (!leftOut || !value) return;
    // before the row's cells are drawn: a cell with a tooltip of its own replaces this one
    if (ImGui::TableGetHoveredRow() != ImGui::TableGetRowIndex() || !ImGui::IsWindowHovered()) return;
    if (!ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
    for (size_t i = 0; i < columns.size(); i++) {
        if (shown[i] && columns[i].priority < MAIN) continue;
        const std::string text = value(static_cast<int>(i));
        if (text.empty()) continue;
        if (columns[i].priority >= MAIN) ImGui::TextUnformatted(text.c_str());
        else ImGui::Text("%s: %s", columns[i].name, text.c_str());
    }
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void FitTable::text(std::string_view text, bool path) const {
    const float width = ImGui::GetContentRegionAvail().x;
    bool cut = false;
    const std::string drawn = path ? responsive::middle(text, width, &cut) : textfit::line(text, width, &cut);
    ImGui::TextUnformatted(drawn.c_str());
    if (cut && !leftOut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%.*s", static_cast<int>(text.size()), text.data());
}

std::string FitTable::label(std::string_view text, float width, std::string_view id, bool path, bool* cut) {
    std::string out = path ? responsive::middle(text, width, cut) : textfit::line(text, width, cut);
    out += "##";
    out += id;
    return out;
}
