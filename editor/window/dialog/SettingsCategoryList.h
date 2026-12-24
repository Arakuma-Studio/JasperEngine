// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Unity-style settings layout shared by Preferences and Project Settings: a
// searchable page list on the left, a bold page title over the page.

#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "imgui.h"
#include "util/TextFit.h"
#include "search/SearchScorer.h"
#include "settings/SettingsRegistry.h"
#include "settings/SettingsSearch.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace jasperengine::editor::settingsui {

    // Text drawn twice, one pixel apart: the editor ships no bold face.
    inline void boldText(const char* text, float scale = 1.0f) {
        const float baseSize = ImGui::GetStyle().FontSizeBase;
        if (scale != 1.0f) ImGui::PushFont(nullptr, baseSize * scale);
        ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(ImVec2(pos.x + 1.0f, pos.y), ImGui::GetColorU32(ImGuiCol_Text), text);
        ImGui::TextUnformatted(text);
        if (scale != 1.0f) ImGui::PopFont();
    }

    // Bold page title with a rule under it, as at the top of each Unity settings page.
    inline void categoryTitle(const char* title) {
        boldText(title, 1.3f);
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    }

    // ---- the window

    // The layout of a settings window in `room`: with room for both, the page list beside the page;
    // else (a narrow window, or a short one, where every line counts) one line over the page with the
    // page to choose and the search
    enum class Frame { List, Compact };
    inline Frame frameFor(const ImVec2& room, float em) {
        return room.x < 46.0f * em || room.y < 24.0f * em ? Frame::Compact : Frame::List;
    }

    // ImGui::BeginCombo whose shown value ends with an ellipsis where the box is narrower than it (the
    // whole value in a tooltip)
    inline bool beginCombo(const char* id, const char* value, ImGuiComboFlags flags = 0) {
        const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x * 2.0f;
        bool cut = false;
        const std::string shown = textfit::line(value, std::max(1.0f, room), &cut);
        const bool open = ImGui::BeginCombo(id, shown.c_str(), flags);
        if (cut && !open) ImGui::SetItemTooltip("%s", value);
        return open;
    }

    // How many rows of the page the search shows
    inline int matchCount(const SettingsPage& page, const std::string& query) {
        const SettingsRegistry& registry = SettingsRegistry::get();
        int count = 0;
        for (const SettingRow& row : registry.rows())
            if (row.page == page.name && SettingsRegistry::rowMatches(row, query)) count++;
        return count;
    }

    // The search field: Ctrl+F goes to it, its cross (or Escape while typing) clears it
    inline void searchField(char* search, size_t searchSize, float width) {
        const float right = ImGui::GetCursorPosX() + width;
        const bool filled = search[0] != '\0';
        const float clear = filled ? ImGui::GetFrameHeight() : 0.0f;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F)) ImGui::SetKeyboardFocusHere();   // shortcut-lint: allow the modal settings windows' own search
        ImGui::SetNextItemWidth(std::max(1.0f, width - clear));
        ImGui::InputTextWithHint("##search", "Search", search, searchSize, ImGuiInputTextFlags_EscapeClearsAll);
        ImGui::SetItemTooltip("Finds settings by name: the pages that have one, then only its rows (Ctrl+F)");
        if (filled) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::SetCursorPosX(right - clear);
            if (ImGui::Button(ICON_FA_XMARK "##clearSearch", ImVec2(clear, 0.0f))) search[0] = '\0';
            ImGui::SetItemTooltip("Clear the search");
        }
    }

    // The page's name, with the number of rows found while a search is on
    inline std::string pageLabel(const SettingsPage& page, const std::string& query) {
        if (query.empty()) return page.displayName();
        const int count = matchCount(page, query);
        return count > 0 ? page.displayName() + "  (" + std::to_string(count) + ")" : page.displayName();
    }

    // Keeps `selected` (an index into the scope's pages) on a page the search shows
    inline void keepSelectionVisible(const std::vector<const SettingsPage*>& pages, const std::string& query, int& selected) {
        const SettingsRegistry& registry = SettingsRegistry::get();
        const int count = static_cast<int>(pages.size());
        if (selected >= 0 && selected < count && registry.pageMatches(*pages[selected], query)) return;
        for (int i = 0; i < count; i++) {
            if (registry.pageMatches(*pages[i], query)) {
                selected = i;
                return;
            }
        }
    }

    // Search field over the page list (the settings registry's pages of a scope, S25 R29-R30):
    // the search finds pages by their rows (label, keywords, key), and the page draws only the
    // rows that match
    inline void pageList(const char* id, SettingsScope scope, int& selected, char* search, size_t searchSize, ImVec2 size) {
        ImGui::BeginGroup();
        ImGui::PushID(id);
        searchField(search, searchSize, size.x);

        const SettingsRegistry& registry = SettingsRegistry::get();
        const std::vector<const SettingsPage*> pages = registry.pages(scope);
        const std::string query = jasperengine::editor::search::normalize(search);
        const int count = static_cast<int>(pages.size());
        keepSelectionVisible(pages, query, selected);

        const float listHeight = std::max(1.0f, size.y - ImGui::GetFrameHeightWithSpacing());
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Theme::dpi(ImVec2(6.0f, 6.0f)));
        if (ImGui::BeginChild("##categories", ImVec2(size.x, listHeight), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding)) {
            // the page chosen from elsewhere (a menu, the Search palette, an agent) scrolls into view
            ImGuiStorage* storage = ImGui::GetStateStorage();
            const ImGuiID shownId = ImGui::GetID("##shown");
            const bool changed = storage->GetInt(shownId, -1) != selected;
            storage->SetInt(shownId, selected);
            bool any = false;
            for (int i = 0; i < count; i++) {
                if (!registry.pageMatches(*pages[i], query)) continue;
                any = true;
                ImGui::PushID(i);
                if (ImGui::Selectable(textfit::line(pageLabel(*pages[i], query), ImGui::GetContentRegionAvail().x).c_str(), selected == i)) {
                    selected = i;
                }
                if (selected == i && changed && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
                ImGui::PopID();
            }
            if (!any) textfit::wrappedDisabled("No setting has this name.");
            // Unity's two windows are one search away from each other: what the other one has
            if (!query.empty()) {
                const SettingsScope other = scope == SettingsScope::Project ? SettingsScope::Preference : SettingsScope::Project;
                int there = 0;
                for (const SettingsPage* page : registry.pages(other)) there += matchCount(*page, query);
                if (there > 0) {
                    ImGui::Separator();
                    textfit::wrappedDisabled((std::to_string(there) + (other == SettingsScope::Project ? " in Project Settings" : " in Preferences")).c_str());
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::PopID();
        ImGui::EndGroup();
    }

    // The same on one line, for a window without room for the list
    inline void pageBar(const char* id, SettingsScope scope, int& selected, char* search, size_t searchSize) {
        ImGui::PushID(id);
        const SettingsRegistry& registry = SettingsRegistry::get();
        const std::vector<const SettingsPage*> pages = registry.pages(scope);
        const std::string query = jasperengine::editor::search::normalize(search);
        keepSelectionVisible(pages, query, selected);
        const float room = ImGui::GetContentRegionAvail().x;
        const float comboWidth = std::floor((room - ImGui::GetStyle().ItemSpacing.x) * 0.5f);
        const bool valid = selected >= 0 && selected < static_cast<int>(pages.size());
        ImGui::SetNextItemWidth(comboWidth);
        if (beginCombo("##pages", valid ? pageLabel(*pages[selected], query).c_str() : "", ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < static_cast<int>(pages.size()); i++) {
                if (!registry.pageMatches(*pages[i], query)) continue;
                ImGui::PushID(i);
                if (ImGui::Selectable(pageLabel(*pages[i], query).c_str(), selected == i)) selected = i;
                if (selected == i) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        searchField(search, searchSize, ImGui::GetContentRegionAvail().x);
        ImGui::PopID();
    }

    // The pages of a scope and the chosen one, over the footer of `footer` pixels: drawPage draws the
    // page's own rows. Escape closes the window; while a field is typed in it belongs to the field
    template <typename DrawPage>
    void drawPages(const char* id, SettingsScope scope, int& selected, char* search, size_t searchSize, float footer, DrawPage drawPage) {
        constexpr ImGuiWindowFlags noScroll = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        if (ImGui::BeginChild("##SettingsRegion", ImVec2(0.0f, -footer), ImGuiChildFlags_None, noScroll)) {
            // the Search palette opened a row: its page
            const std::string revealPage = pendingRevealPage();
            if (const SettingsPage* page = revealPage.empty() ? nullptr : SettingsRegistry::get().findPage(revealPage); page && page->scope == scope) {
                const std::vector<const SettingsPage*> pages = SettingsRegistry::get().pages(scope);
                for (int i = 0; i < static_cast<int>(pages.size()); i++)
                    if (pages[i] == page) selected = i;
            }
            const ImVec2 room = ImGui::GetContentRegionAvail();
            const float em = ImGui::GetFontSize();
            const bool list = frameFor(room, em) == Frame::List;
            if (list) {
                pageList(id, scope, selected, search, searchSize, ImVec2(std::min(13.0f * em, room.x * 0.3f), room.y));
                ImGui::SameLine();
            } else {
                pageBar(id, scope, selected, search, searchSize);
            }
            ImGui::BeginGroup();
            const std::vector<const SettingsPage*> pages = SettingsRegistry::get().pages(scope);
            const SettingsPage* page = selected >= 0 && selected < static_cast<int>(pages.size()) ? pages[selected] : nullptr;
            // the page bar names the page already
            if (list) categoryTitle(page ? page->displayName().c_str() : "");
            beginPage(page ? page->name : std::string(), search);
            drawPage();
            endPage();
            ImGui::EndGroup();
        }
        ImGui::EndChild();
    }

    // ---- rows

    // A page's rows: the label beside its value, or over it where both do not fit (one column then)
    inline bool beginRowTable(const char* id) {
        const float em = ImGui::GetFontSize();
        const float room = ImGui::GetContentRegionAvail().x;
        // Unity's share of the label (45% less its margin), never wider than the longest names need
        const float labelWidth = std::min(std::max(room * 0.45f - 3.3f * em, 10.0f * em), 17.0f * em);
        const bool stacked = room - labelWidth < 11.0f * em;
        if (!ImGui::BeginTable(id, stacked ? 1 : 2, (stacked ? 0 : ImGuiTableFlags_BordersInnerV) | ImGuiTableFlags_SizingStretchProp)) return false;
        if (!stacked) ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, labelWidth);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    inline bool rowsStacked() {
        return ImGui::TableGetColumnCount() == 1;
    }

    // From the label to the value's place: the next column, or the next line
    inline void valueColumn() {
        if (!rowsStacked()) ImGui::TableNextColumn();
    }

    // "(?)" with what the setting does
    inline void helpMark(const char* text) {
        ImGui::TextDisabled("(?)");
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    inline float helpMarkWidth() {
        return ImGui::CalcTextSize("(?)").x + ImGui::GetStyle().ItemSpacing.x;
    }

    // The width a changed value's reset arrow takes beside its label
    inline float resetArrowWidth(bool changed) {
        return changed ? ImGui::CalcTextSize(ICON_FA_ROTATE_LEFT).x + 6.0f : 0.0f;
    }

    // The reset arrow of a changed value, after its label; true when it is clicked
    inline bool resetArrow(const char* label, bool changed, const char* tooltip) {
        if (!changed) return false;
        const ImGuiStyle& style = ImGui::GetStyle();
        ImGui::SameLine(0.0f, 2.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, rowsStacked() ? 0.0f : style.FramePadding.y));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
        const bool reset = ImGui::Button((ICON_FA_ROTATE_LEFT "##" + std::string(label)).c_str());
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
        ImGui::SetItemTooltip("%s", tooltip);
        return reset;
    }

    // A row up to its value; true when its reset arrow (drawn for a changed value) is clicked
    inline bool settingRow(const char* label, bool changed, const char* resetTooltip, const char* tooltip = nullptr) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (!rowsStacked()) ImGui::AlignTextToFramePadding();
        // the search's matches highlighted, a row the Search palette opened flashing
        rowLabel(label, resetArrowWidth(changed) + (tooltip ? helpMarkWidth() : 0.0f));
        if (tooltip) {
            ImGui::SetItemTooltip("%s", tooltip);
            ImGui::SameLine();
            helpMark(tooltip);
        }
        const bool reset = resetArrow(label, changed, resetTooltip);
        valueColumn();
        return reset;
    }

    // A line with a label that is no setting of the registry's: a note, a row's status or command, a
    // field of the one value a row edits. True when its reset arrow is clicked
    inline bool subRow(const char* label, bool changed = false) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (!rowsStacked()) ImGui::AlignTextToFramePadding();
        textfit::text(label, ImGui::GetContentRegionAvail().x - resetArrowWidth(changed));
        const bool reset = resetArrow(label, changed, "Restore default");
        valueColumn();
        return reset;
    }

    // What follows is as wide as the page (a table of its own); endWide gives the rows back
    inline void beginWide() {
        ImGui::EndTable();
    }
    inline void endWide(const char* id) {
        beginRowTable(id);
    }

    // The width of a value that wants `wanted` pixels: no wider than its column less `reserve`
    inline float valueWidth(float wanted, float reserve = 0.0f) {
        return std::max(ImGui::GetFontSize() * 2.0f, std::min(wanted, ImGui::GetContentRegionAvail().x - reserve));
    }

    // The next item of a value on the same line while `width` fits its column, else on the next line
    inline bool sameLineFor(float width) {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width > right) return false;
        ImGui::SameLine();
        return true;
    }
    inline bool sameLineForButton(const char* label) {
        return sameLineFor(textfit::buttonWidth(label));
    }

    // The platforms of a page's per-platform rows, one at a time as Unity's import settings: the rows
    // of the others are hidden until endPage. A search shows them all, so it draws no tabs
    inline void platformTabs(int& platform) {
        static const char* const names[] = {"Desktop", "Mobile", "Web"};
        platform = std::clamp(platform, 0, 2);
        const std::string revealed = pendingRevealPlatform();
        for (int i = 0; i < 3; i++)
            if (revealed == names[i]) platform = i;
        if (searching()) return;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (!rowsStacked()) ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Settings for");
        valueColumn();
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        const float width = std::min(ImGui::GetFontSize() * 7.0f, (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f);
        for (int i = 0; i < 3; i++) {
            if (i) ImGui::SameLine(0.0f, spacing);
            const bool chosen = platform == i;
            if (chosen) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
            const bool pressed = textfit::button((std::string(names[i]) + "##platformTab").c_str(), ImVec2(width, 0.0f));
            if (chosen) ImGui::PopStyleColor();
            if (pressed) platform = i;
        }
        setPlatform(names[platform]);
    }

    // A row drawn from its registry entry (its label, description and type), for a setting no page
    // draws by hand: `edits` holds the values until OK (applyEdits); valueLabels: an enum's values in words,
    // in their order (else made from their names)
    inline void registryRow(const char* key, SettingsContext& ctx, std::map<std::string, mcp::Json>& edits, const mcp::Json& defaultValue,
                            const std::vector<std::string>& valueLabels = {}) {
        if (!beginRow(key)) return;
        const SettingRow* row = SettingsRegistry::get().find(key);
        if (!row || !row->get) return;
        const mcp::Json saved = row->get(ctx);
        auto edit = edits.find(key);
        mcp::Json value = edit != edits.end() ? edit->second : saved;
        const mcp::Json before = value;
        const std::string id = std::string("##") + key;
        // Preferences says what a setting does beside its label, Project Settings after its value
        const bool byLabel = row->scope == SettingsScope::Preference;
        if (settingRow(row->label.c_str(), !value.is_null() && value != defaultValue, "Restore default", byLabel ? row->description.c_str() : nullptr)) value = defaultValue;
        const float valueReserve = byLabel ? 0.0f : helpMarkWidth();
        ImGui::BeginDisabled(value.is_null());
        if (row->type == "bool") {
            bool on = value.is_boolean() && value.get<bool>();
            if (ImGui::Checkbox(id.c_str(), &on)) value = on;
        } else if (row->type == "enum") {
            const std::string current = value.is_string() ? value.get<std::string>() : std::string();
            // "simplified_chinese" -> "Simplified Chinese"
            auto shown = [&](std::string text) {
                for (size_t i = 0; i < valueLabels.size() && i < row->values.size(); i++)
                    if (row->values[i] == text) return valueLabels[i];
                bool start = true;
                for (char& c : text) {
                    if (c == '_') c = ' ';
                    else if (start) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    start = c == ' ';
                }
                return text;
            };
            ImGui::SetNextItemWidth(byLabel ? valueWidth(Theme::dpi(220.0f)) : valueWidth(FLT_MAX, valueReserve));
            if (beginCombo(id.c_str(), shown(current).c_str())) {
                for (const std::string& option : row->values)
                    if (ImGui::Selectable(shown(option).c_str(), option == current)) value = option;
                ImGui::EndCombo();
            }
        } else if (row->type == "int") {
            int number = value.is_number() ? value.get<int>() : 0;
            ImGui::SetNextItemWidth(byLabel ? valueWidth(Theme::dpi(220.0f)) : valueWidth(FLT_MAX, valueReserve));
            if (ImGui::InputInt(id.c_str(), &number)) value = std::max(number, 0);
        } else if (row->type == "string" || row->type == "path") {
            char text[1024];
            std::snprintf(text, sizeof(text), "%s", value.is_string() ? value.get<std::string>().c_str() : "");
            ImGui::SetNextItemWidth(byLabel ? valueWidth(Theme::dpi(220.0f)) : valueWidth(FLT_MAX, valueReserve));
            if (ImGui::InputText(id.c_str(), text, sizeof(text))) value = std::string(text);
        }
        ImGui::EndDisabled();
        if (!byLabel) {
            ImGui::SameLine();
            helpMark(row->description.c_str());
        }
        if (value != before) edits[key] = value;
        // why OK would not take it
        std::string error;
        if (edits.count(key) && row->set && !row->set(ctx, value, false, error))
            textfit::wrappedColored(Theme::Colors::WarningText, (row->label + " " + error).c_str());
    }

    // Sets what registryRow edited; false with why when a value is refused
    inline bool applyEdits(SettingsContext& ctx, std::map<std::string, mcp::Json>& edits, std::string& why) {
        for (const auto& [key, value] : edits) {
            const SettingRow* row = SettingsRegistry::get().find(key);
            std::string error;
            if (row && row->set && !row->set(ctx, value, true, error)) {
                why = row->label + " " + error;
                return false;
            }
        }
        edits.clear();
        return true;
    }

    // The scope's page at an index, and the index of a page name (-1 when none)
    inline const SettingsPage* pageAt(SettingsScope scope, int index) {
        const std::vector<const SettingsPage*> pages = SettingsRegistry::get().pages(scope);
        return index >= 0 && index < static_cast<int>(pages.size()) ? pages[index] : nullptr;
    }
    inline int pageIndex(SettingsScope scope, const std::string& name) {
        const std::vector<const SettingsPage*> pages = SettingsRegistry::get().pages(scope);
        for (int i = 0; i < static_cast<int>(pages.size()); i++) {
            if (pages[i]->name == name || pages[i]->displayName() == name) return i;
        }
        return -1;
    }

}
