// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Inspector's lines that are not rows: a status, a hint, a warning, which wrap at the panel's
// edge (in a table's cell, at the cell's), so a narrow Inspector shows the whole sentence; and the
// header of a list's item.

#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "util/TextFit.h"
#include "util/UiLayoutAudit.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdarg>
#include <string>

namespace jasperengine::editor::inspectornotes {

    inline void coloredV(const ImVec4& color, const char* format, va_list args) IM_FMTLIST(2);
    inline void coloredV(const ImVec4& color, const char* format, va_list args) {
        const char* text = nullptr;
        ImFormatStringToTempBufferV(&text, nullptr, format, args);
        // (a copy: the wrapping measures with the same buffer)
        textfit::wrappedColored(color, std::string(text).c_str());
    }

    // ImGui::TextColored, wrapped
    inline void colored(const ImVec4& color, const char* format, ...) IM_FMTARGS(2);
    inline void colored(const ImVec4& color, const char* format, ...) {
        va_list args;
        va_start(args, format);
        coloredV(color, format, args);
        va_end(args);
    }

    // ImGui::TextDisabled, wrapped
    inline void dim(const char* format, ...) IM_FMTARGS(1);
    inline void dim(const char* format, ...) {
        va_list args;
        va_start(args, format);
        coloredV(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), format, args);
        va_end(args);
    }

    // The warning triangle and its message, the lines after the first under the message
    inline void warning(const std::string& text) {
        ImGui::TextColored(Theme::Colors::WarningText, ICON_FA_TRIANGLE_EXCLAMATION);
        ImGui::SameLine();
        ImGui::TextWrapped("%s", text.c_str());
    }

    // The room of a list's summary row: how many there are, the button that adds one and, when the
    // list folds, its arrow (drawSummaryAddButton)
    inline float summaryNeed(const char* addLabel, bool arrow = true) {
        return textfit::buttonWidth(addLabel) + 2.0f * ImGui::GetFontSize() + (arrow ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.0f);
    }

    // A field whose label is its row's own text answers to that text too: find_ui_item, and the UI
    // tests, find the last item by `label`
    inline void answersTo(const char* label) {
#ifdef IMGUI_ENABLE_TEST_ENGINE
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (!g.TestEngineHookItems) return;
        // the layout audit measures the label where it is drawn: here it would compare it with the field
        const bool audited = UiLayoutAudit::recording();
        if (audited) UiLayoutAudit::setRecording(false);
        ImGuiTestEngineHook_ItemInfo(&g, g.LastItemData.ID, label, g.LastItemData.StatusFlags);
        if (audited) UiLayoutAudit::setRecording(true);
#else
        (void)label;
#endif
    }

    // The header of an item of a list (a collider): a foldout, open at first, with the button that
    // removes the item at its right end. False: it is folded
    inline bool itemHeader(const char* title, const char* removeLabel, bool& remove) {
        const float button = ImGui::GetFrameHeight();
        const float x = ImGui::GetCursorScreenPos().x;
        const float right = x + ImGui::GetContentRegionAvail().x;
        // the arrow, the title and the button
        const std::string shown = textfit::line(title, right - x - button - ImGui::GetTreeNodeToLabelSpacing()) + "###item";
        const bool open = Theme::foldoutHeader(shown.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(right - button, ImGui::GetItemRectMin().y));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
        remove = ImGui::Button((std::string(ICON_FA_TRASH_CAN "##") + removeLabel).c_str(), ImVec2(button, 0.0f));
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::SetItemTooltip("%s", removeLabel);
        return open;
    }

}
