// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "InspectorRows.h"

#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "util/TextFit.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    constexpr const char* kRowsSettings = "JasperInspector";
    constexpr const char* kRowsHelpMark = "(?)";

    float inspectorLabelShare = 0.0f;

    // the row being drawn
    struct CurrentRow {
        std::string help;
        ImRect label;
        ImGuiID window = 0;
        ImGuiID table = 0;
        bool hidden = false;
        bool canReset = false;
        inspectorrow::Place place;
        float width = 0.0f;
    };
    CurrentRow inspectorCurrentRow;

    std::vector<std::string> inspectorSearchWords;
    std::set<std::string>* inspectorLabels = nullptr;

    std::string rowsLower(const std::string& text) {
        std::string lower = text;
        for (char& c : lower) {
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        }
        return lower;
    }

    // a tint behind what the search found in a label drawn at `at`
    void rowsMarkFound(const std::string& text, const ImVec2& at) {
        if (inspectorSearchWords.empty()) return;
        const std::string lower = rowsLower(text);
        for (const std::string& word : inspectorSearchWords) {
            const size_t found = lower.find(word);
            if (found == std::string::npos) continue;
            const float x = at.x + ImGui::CalcTextSize(text.c_str(), text.c_str() + found).x;
            const float width = ImGui::CalcTextSize(text.c_str() + found, text.c_str() + found + word.size()).x;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, at.y), ImVec2(x + width, at.y + ImGui::GetFontSize()), ImGui::GetColorU32(ImGuiCol_TextSelectedBg));
        }
    }

    float rowsLongestWord(const char* text) {
        float longest = 0.0f;
        while (*text) {
            const char* end = text;
            while (*end && *end != ' ') end++;
            longest = std::max(longest, ImGui::CalcTextSize(text, end).x);
            text = *end ? end + 1 : end;
        }
        return longest;
    }

    // what the arrow takes at the end of a label
    float rowsArrowWidth() {
        return ImGui::CalcTextSize(ICON_FA_ROTATE_LEFT).x + 6.0f;
    }

    // the row before, in this table, was hidden
    bool rowsFollowHidden() {
        const ImGuiTable* table = ImGui::GetCurrentContext()->CurrentTable;
        return inspectorCurrentRow.hidden && table && inspectorCurrentRow.table == table->ID;
    }

    float rowsHelpWidth() {
        return ImGui::CalcTextSize(kRowsHelpMark).x + ImGui::GetStyle().ItemSpacing.x;
    }

    void rowsHelpMark(const char* text) {
        ImGui::TextDisabled("%s", kRowsHelpMark);
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    float rowsTextWidth(const char* text) {
        return ImGui::CalcTextSize(text).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    }

    // the field is being typed into, or this press starts it: it takes the text of its whole format
    bool rowsTyping(ImGuiID id) {
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        if (g.ActiveId == id || g.NavActivateId == id || ImGui::TempInputIsActive(id)) return true;
        return g.HoveredIdPreviousFrame == id && (g.IO.KeyCtrl || g.IO.MouseClickedCount[0] == 2);
    }

}

// ---- decisions ----------------------------------------------------------------------------------

float inspectorrow::labelWidth(float room, float indent, float longest, float share, float em, float most) {
    float width;
    if (share > 0.0f) {
        const float least = em * 5.5f;
        width = std::max(least, std::min(room * share, room - em * 6.0f));
    } else {
        // Unity keeps one label width (about 40% of the Inspector) so values line up across
        // components; a longer label widens its own table up to half the Inspector
        width = std::min(std::max(longest + indent, std::min(room * 0.4f, most)), room * 0.5f);
    }
    return std::floor(std::max(width - indent, em * 4.0f));
}

inspectorrow::Place inspectorrow::place(float column, float need, float helpWidth, bool canStack) {
    Place place;
    place.stacked = canStack && need > column;
    place.helpBeside = !place.stacked && helpWidth > 0.0f && column - helpWidth >= need;
    return place;
}

std::string inspectorrow::fittedFormat(double value, const char* format, float width) {
    const char* percent = std::strchr(format, '%');
    // "%.Nf" with whatever follows it: other formats are shown as they are
    if (!percent || percent[1] != '.' || percent[2] < '1' || percent[2] > '9' || percent[3] != 'f') return format;
    std::string fitted = format;
    const size_t digit = (size_t)(percent - format) + 2;
    char text[64];
    for (;;) {
        std::snprintf(text, sizeof(text), fitted.c_str(), value);
        if (fitted[digit] == '0' || ImGui::CalcTextSize(text).x <= width) return fitted;
        fitted[digit]--;
    }
}

double inspectorrow::Range::held(double number) const {
    return any() ? number : std::clamp(number, min, max);
}

// ---- what a value needs -------------------------------------------------------------------------

float inspectorrow::need(Field field) {
    const float em = ImGui::GetFontSize();
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    switch (field) {
        case Field::Toggle: return 0.0f;
        case Field::Number: return em * 4.0f;
        case Field::Slider: return em * 6.0f;
        case Field::Color: return em * 3.0f;
        case Field::Text: return em * 7.5f;
        case Field::Object: return em * 8.5f;
        case Field::Vector2: return 2.0f * rowsTextWidth("-0.00") + gap;
        case Field::Vector3: return 3.0f * rowsTextWidth("-0.00") + 2.0f * gap;
        case Field::Vector4: return 4.0f * rowsTextWidth("-0.00") + 3.0f * gap;
    }
    return 0.0f;
}

float inspectorrow::needCombo(const char* const* names, int count) {
    float longest = 0.0f;
    for (int i = 0; i < count; i++) longest = std::max(longest, ImGui::CalcTextSize(names[i]).x);
    return std::min(longest + 2.0f * ImGui::GetStyle().FramePadding.x + ImGui::GetFrameHeight(), ImGui::GetFontSize() * 8.5f);
}

float inspectorrow::needCombo(const std::vector<const char*>& names) {
    return needCombo(names.data(), (int)names.size());
}

// ---- tables and rows ----------------------------------------------------------------------------

bool inspectorrow::beginTable(const char* id, float longestLabel, ImGuiTableFlags flags) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const float indent = std::max(0.0f, window->DC.CursorPos.x - window->WorkRect.Min.x);
    const float room = ImGui::GetContentRegionAvail().x + indent;

    // a double-click on the divider, before the table fits its column to it
    float before = 0.0f;
    if (ImGuiTable* known = ImGui::TableFindByID(ImGui::GetID(id))) {
        if (known->AutoFitSingleColumn == 0) {
            known->AutoFitSingleColumn = -1;
            setLabelShare(0.0f);
        }
        if (known->ColumnsCount > 0) before = known->Columns[0].WidthRequest;
    }

    // compact rows; the widths are this frame's, so ImGui keeps none in the layout
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, Theme::dpi(1.0f)));
    const bool open = ImGui::BeginTable(id, 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings | flags);
    ImGui::PopStyleVar();
    if (!open) return false;
    ImGuiTable* table = g.CurrentTable;
    if (table->LastResizedColumn == 0 && before > 0.0f && room > 0.0f && std::fabs(table->Columns[0].WidthRequest - before) >= 1.0f) {
        setLabelShare((table->Columns[0].WidthRequest + indent) / room);
    }
    const float width = labelWidth(room, indent, longestLabel + 6.0f, inspectorLabelShare, ImGui::GetFontSize(), Theme::dpi(180.0f));
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, width);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
    // a resizable column takes its width only once, when the table is new
    table->Columns[0].WidthRequest = width;
    return true;
}

void inspectorrow::endTable() {
    ImGui::EndTable();
}

void inspectorrow::beginRow(float need, const char* help, bool canReset) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    CurrentRow& row = inspectorCurrentRow;
    row.help = help ? help : "";
    row.canReset = canReset;
    row.hidden = false;
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);

    ImGuiWindow* window = g.CurrentWindow;
    ImGuiTable* table = g.CurrentTable;
    row.window = window->ID;
    row.table = table->ID;
    const ImGuiTableColumn& value = table->Columns[table->ColumnsCount - 1];
    // a window that grows with its content has no narrow value column to escape from
    const bool canStack = table->ColumnsCount == 2 && !(window->Flags & ImGuiWindowFlags_AlwaysAutoResize);
    row.place = place(value.WorkMaxX - value.WorkMinX, need, row.help.empty() ? 0.0f : rowsHelpWidth(), canStack);
    if (row.place.stacked) {
        // the value's cell from the row's left edge, over both columns, as a Selectable's highlight
        // spans them; the next cell sets its own clip rectangle, channel and work area again
        const ImVec2 start = window->DC.CursorPos;
        ImGui::TableSetColumnIndex(1);
        ImGui::TablePushBackgroundChannel();
        window->WorkRect.Min.x = start.x;
        window->DC.ColumnsOffset.x = start.x - window->Pos.x - window->DC.Indent.x;
        window->DC.CursorPos = window->DC.CursorMaxPos = start;
    }
    row.label = ImRect(window->DC.CursorPos, ImVec2(window->WorkRect.Max.x, window->DC.CursorPos.y + ImGui::GetFrameHeight()));
}

bool inspectorrow::label(const char* text) {
    CurrentRow& row = inspectorCurrentRow;
    if (!*text && row.place.stacked) {
        // a line of buttons has no label to leave a line for
        row.help.clear();
        return false;
    }
    if (inspectorLabels && *text) inspectorLabels->insert(text);
    float width = ImGui::GetContentRegionAvail().x;
    if (row.canReset) width -= rowsArrowWidth();
    if (row.place.stacked && !row.help.empty()) width -= rowsHelpWidth();
    width = std::max(ImGui::GetFontSize(), width);
    bool cut = false;
    std::string shown = textfit::line(text, width, &cut);
    // two lines where the words allow it; a word wider than the column keeps its ellipsis
    if (cut && !row.place.stacked && rowsLongestWord(text) <= width) shown = textfit::wrapped(text, width, 2, &cut);
    ImGui::AlignTextToFramePadding();
    if (shown.find('\n') == std::string::npos) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        rowsMarkFound(shown, ImVec2(at.x, at.y + ImGui::GetStyle().FramePadding.y));
    }
    ImGui::TextUnformatted(shown.c_str());
    row.label.Max.y = std::max(row.label.Max.y, ImGui::GetItemRectMax().y);
    if ((cut || !row.help.empty()) && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
        if (cut) ImGui::TextUnformatted(text);
        if (!row.help.empty()) ImGui::TextUnformatted(row.help.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    return cut;
}

bool inspectorrow::resetArrow(const char* id) {
    ImGui::SameLine(0.0f, 2.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, ImGui::GetStyle().FramePadding.y));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    const bool pressed = ImGui::Button((std::string(ICON_FA_ROTATE_LEFT "##") + id).c_str());
    // the arrow is its own button, not a part of the label to drag
    inspectorCurrentRow.label.Max.x = ImGui::GetItemRectMin().x;
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    return pressed;
}

void inspectorrow::beginValue(float width) {
    CurrentRow& row = inspectorCurrentRow;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (row.place.stacked) {
        if (!row.help.empty()) {
            ImGui::SameLine();
            row.label.Max.x = std::min(row.label.Max.x, ImGui::GetCursorScreenPos().x);
            rowsHelpMark(row.help.c_str());
        }
    } else {
        ImGui::TableSetColumnIndex(ImGui::TableGetColumnCount() - 1);
        // whatever fills the cell leaves the mark its place
        if (row.place.helpBeside) window->WorkRect.Max.x -= rowsHelpWidth();
    }
    // room kept for a button after the field: a field that takes what the cell has leaves it too
    if (width < -1.0f) {
        window->WorkRect.Max.x += width;
        width = 0.0f;
    }
    const float room = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    row.width = width > 0.0f ? std::min(width, room) : std::max(1.0f, room + width);
    ImGui::SetNextItemWidth(row.width);
}

void inspectorrow::hideRow() {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiTable* table = g.CurrentTable;
    if (!table) return;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetStyle().CellPadding.x, 0.0f));
    ImGui::TableNextRow();
    ImGui::PopStyleVar();
    // ImGui skips every item until a cell of the row is entered, which none is; and nothing the
    // caller asks about "the last item" is about the row above
    g.LastItemData = ImGuiLastItemData();
    inspectorCurrentRow = CurrentRow();
    inspectorCurrentRow.table = table->ID;
    inspectorCurrentRow.hidden = true;
    inspectorCurrentRow.width = 1.0f;
}

bool inspectorrow::hideIfFollowing() {
    if (!rowsFollowHidden()) return false;
    hideRow();
    return true;
}

bool inspectorrow::row(const char* text, float need, const char* help, bool canReset) {
    if (!*text && hideIfFollowing()) return false;
    beginRow(need, help, canReset);
    label(text);
    const bool pressed = canReset && resetArrow(text);
    beginValue();
    return pressed;
}

void inspectorrow::noteRow(bool wide) {
    if (hideIfFollowing()) return;
    beginRow(wide ? FLT_MAX : ImGui::GetFontSize() * 12.0f, nullptr);
    beginValue();
}

void inspectorrow::help() {
    CurrentRow& row = inspectorCurrentRow;
    if (!row.place.helpBeside) return;
    row.place.helpBeside = false;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    g.CurrentWindow->WorkRect.Max.x += rowsHelpWidth();
    // the row's last item stays its field: what the caller asks about it is not about the mark
    const ImGuiLastItemData field = g.LastItemData;
    ImGui::SameLine();
    rowsHelpMark(row.help.c_str());
    g.LastItemData = field;
}

bool inspectorrow::stacked() {
    return inspectorCurrentRow.place.stacked;
}

float inspectorrow::valueWidth() {
    return inspectorCurrentRow.width;
}

// ---- the search over rows ----------------------------------------------------------------------

void inspectorrow::setSearch(const std::string& text) {
    inspectorSearchWords.clear();
    std::string word;
    for (char c : rowsLower(text) + " ") {
        if (c != ' ') word += c;
        else if (!word.empty()) inspectorSearchWords.push_back(std::exchange(word, std::string()));
    }
}

bool inspectorrow::searchMatches(const std::string& label) {
    if (inspectorSearchWords.empty()) return true;
    const std::string lower = rowsLower(label);
    return std::all_of(inspectorSearchWords.begin(), inspectorSearchWords.end(), [&lower](const std::string& word) { return lower.find(word) != std::string::npos; });
}

void inspectorrow::recordLabels(std::set<std::string>* labels) {
    inspectorLabels = labels;
}

void inspectorrow::noteColored(const ImVec4& color, const char* format, ...) {
    char text[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    textfit::wrappedColored(color, text);
}

void inspectorrow::noteDisabled(const char* format, ...) {
    char text[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    textfit::wrappedDisabled(text);
}

// ---- fields -------------------------------------------------------------------------------------

void inspectorrow::labelDrags(const char* fieldLabel) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* window = g.CurrentWindow;
    const CurrentRow& row = inspectorCurrentRow;
    if (row.window != window->ID || (g.CurrentItemFlags & ImGuiItemFlags_Disabled)) return;
    // what shows of the table: a component's header kept at the top covers the rows under it
    const ImRect& shown = g.CurrentTable ? g.CurrentTable->HostClipRect : window->ClipRect;
    if (g.HoveredWindow != window || g.HoveredId != 0 || !shown.Contains(g.IO.MousePos) || !row.label.Contains(g.IO.MousePos)) return;
    if (g.ActiveId != 0 || !ImGui::IsWindowHovered()) return;
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (!g.IO.MouseClicked[0] || g.IO.KeyCtrl) return;
    // the field takes the press as its own: its drag, clamp and undo step are the ones it has
    const ImGuiID id = window->GetID(fieldLabel);
    ImGui::SetActiveID(id, window);
    ImGui::SetFocusID(id, window);
    ImGui::FocusWindow(window);
    g.ActiveIdSource = ImGuiInputSource_Mouse;
    g.ActiveIdMouseButton = 0;
}

const char* inspectorrow::displayFormat(const char* fieldLabel, double value, const char* format, float width, bool mixed) {
    static std::string shown;
    if (rowsTyping(ImGui::GetID(fieldLabel))) return format;
    if (mixed) return "\xE2\x80\x94";
    shown = fittedFormat(value, format, width - 2.0f * ImGui::GetStyle().FramePadding.x);
    // the value it is short for, while the mouse is on it
    const ImGuiID id = ImGui::GetID(fieldLabel);
    if (shown != format && ImGui::GetCurrentContext()->HoveredIdPreviousFrame == id) ImGui::SetTooltip(format, value);
    return shown.c_str();
}

bool inspectorrow::beginCombo(const char* id, const std::string& shown, ImGuiComboFlags flags) {
    bool cut = false;
    const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 2.0f * ImGui::GetStyle().FramePadding.x;
    const std::string preview = textfit::line(shown, room, &cut);
    const bool open = ImGui::BeginCombo(id, preview.c_str(), flags);
    if (cut && !open) ImGui::SetItemTooltip("%s", shown.c_str());
    return open;
}

inspectorrow::VectorFields::VectorFields(int count, float total) : perLine(count) {
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    if (count == 4 && total < 4.0f * rowsTextWidth("-0.00") + 3.0f * gap) perLine = 2;
    width = std::max(1.0f, std::floor((total - gap * (float)(perLine - 1)) / (float)perLine));
}

void inspectorrow::VectorFields::next() {
    if (index % perLine) ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    index++;
    ImGui::SetNextItemWidth(width);
}

void inspectorrow::axisBar(int axis) {
    if (ImGui::GetCurrentWindow()->SkipItems) return;
    static const ImU32 colors[4] = {
        IM_COL32(220, 60, 60, 255),   // Red for X
        IM_COL32(60, 220, 60, 255),   // Green for Y
        IM_COL32(60, 60, 220, 255),   // Blue for Z
        IM_COL32(220, 220, 220, 255)  // White/Grey for W
    };
    static const char* names[4] = {"X", "Y", "Z", "W"};
    const ImVec2 min = ImGui::GetItemRectMin();
    const float inset = Theme::dpi(2.0f);
    // thin enough to stay in the field's padding, beside the number
    const ImVec2 barMin(min.x + 1.0f, min.y + inset);
    const ImVec2 barMax(barMin.x + Theme::dpi(3.0f), ImGui::GetItemRectMax().y - inset);
    ImGui::GetWindowDrawList()->AddRectFilled(barMin, barMax, colors[axis & 3]);
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(barMin, barMax)) ImGui::SetTooltip("%s", names[axis & 3]);
}

bool inspectorrow::dragVector(const char* id, float* values, int count, float speed, const char* format) {
    bool changed = false;
    ImGui::BeginGroup();
    ImGui::PushID(id);
    VectorFields fields(count, ImGui::CalcItemWidth());
    for (int i = 0; i < count; i++) {
        ImGui::PushID(i);
        fields.next();
        const std::string shown = displayFormat("", values[i], format, fields.fieldWidth(), false);
        changed |= ImGui::DragFloat("", &values[i], speed, 0.0f, 0.0f, shown.c_str());
        ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::EndGroup();
    return changed;
}

// ---- the label column's share -------------------------------------------------------------------

float inspectorrow::labelShare() {
    return inspectorLabelShare;
}

void inspectorrow::setLabelShare(float share) {
    if (!std::isfinite(share)) share = 0.0f;
    share = share > 0.0f ? std::clamp(share, 0.15f, 0.8f) : 0.0f;
    if (share == inspectorLabelShare) return;
    inspectorLabelShare = share;
    if (ImGui::GetCurrentContext()) ImGui::MarkIniSettingsDirty();
}

void inspectorrow::registerSettingsHandler() {
    if (!ImGui::GetCurrentContext() || ImGui::FindSettingsHandler(kRowsSettings)) return;
    ImGuiSettingsHandler handler;
    handler.TypeName = kRowsSettings;
    handler.TypeHash = ImHashStr(kRowsSettings);
    handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler*, const char*) -> void* {
        // a layout without the line has the default column
        inspectorLabelShare = 0.0f;
        return reinterpret_cast<void*>(1);
    };
    handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void*, const char* line) {
        float share = 0.0f;
        if (std::sscanf(line, "LabelShare=%f", &share) == 1) setLabelShare(share);
    };
    handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* own, ImGuiTextBuffer* buf) {
        if (inspectorLabelShare > 0.0f) buf->appendf("[%s][Rows]\nLabelShare=%.4f\n\n", own->TypeName, inspectorLabelShare);
    };
    ImGui::AddSettingsHandler(&handler);
}
