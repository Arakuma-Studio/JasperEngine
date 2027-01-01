// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "SettingsSearch.h"

#include "search/SearchScorer.h"
#include "external/IconsFontAwesome6.h"
#include "util/TextFit.h"

#include "imgui.h"

#include <algorithm>
#include <cassert>

using namespace jasperengine::editor;

namespace {

    struct State {
        std::string page;
        std::string rawQuery;
        std::string query;            // normalized
        bool pageMatchesItself = false;
        std::string revealKey;
        bool revealPending = false;   // not drawn yet
        int revealUntil = 0;          // the last frame that scrolls to it
        double flashUntil = 0.0;
        std::optional<float> revealedAt;
        std::string currentKey;       // the row being drawn
        bool currentRevealed = false;
        std::string profile;          // the active Build Profile overriding profileKeys
        std::set<std::string> profileKeys;
        std::string platform;         // the platform tab's ("" all)
        std::set<std::string>* record = nullptr;
        std::set<std::string>* recordUnregistered = nullptr;
    };

    State& state() {
        static State instance;
        return instance;
    }

    // "Desktop" of "Optimize Mesh (Desktop)", "" for a row of every platform. Android's own cook is one
    // of Mobile's
    std::string platformOf(const std::string& label) {
        for (const char* name : {"Desktop", "Mobile", "Web"}) {
            if (label.ends_with(std::string(" (") + name + ")")) return name;
        }
        return label.ends_with(" (Android ETC2)") ? "Mobile" : "";
    }

    bool rowVisible(const char* key) {
        State& s = state();
        const SettingRow* row = SettingsRegistry::get().find(key);
        // every drawn row is registered (R30): a new row needs its registry entry
        assert(row && "a settings row is drawn that SettingsRegistry does not have");
        if (s.query.empty() && !s.platform.empty() && row) {
            const std::string platform = platformOf(row->label);
            if (!platform.empty() && platform != s.platform) return false;
        }
        if (s.query.empty() || s.pageMatchesItself) return true;
        return row && SettingsRegistry::rowMatches(*row, s.query);
    }

    void noteRow(const char* key) {
        State& s = state();
        s.currentKey = key;
        if (s.record) s.record->insert(key);
        s.currentRevealed = s.revealKey == key;
        if (s.currentRevealed && s.revealPending) {
            s.revealPending = false;
            s.revealUntil = ImGui::GetFrameCount() + 2;
            s.flashUntil = ImGui::GetTime() + 1.5;
        }
        // not once: the rows over it have other heights while a window that just opened lays its page out
        if (s.currentRevealed && ImGui::GetFrameCount() <= s.revealUntil) ImGui::SetScrollHereY(0.3f);
    }

}

void settingsui::beginPage(const std::string& page, const char* search) {
    State& s = state();
    s.page = page;
    s.rawQuery = search ? search : "";
    s.query = jasperengine::editor::search::normalize(s.rawQuery);
    s.pageMatchesItself = false;
    if (!s.query.empty()) {
        if (const SettingsPage* settingsPage = SettingsRegistry::get().findPage(page)) {
            s.pageMatchesItself = jasperengine::editor::search::filterMatch(
                s.query, jasperengine::editor::search::normalize(settingsPage->displayName() + " " + settingsPage->keywords));
        }
    }
}

void settingsui::setPlatform(const std::string& platform) {
    state().platform = platform;
}

std::string settingsui::pendingRevealPlatform() {
    State& s = state();
    const SettingRow* row = s.revealPending ? SettingsRegistry::get().find(s.revealKey) : nullptr;
    return row ? platformOf(row->label) : std::string();
}

bool settingsui::revealingSection(const char* section) {
    State& s = state();
    const SettingRow* row = s.revealPending ? SettingsRegistry::get().find(s.revealKey) : nullptr;
    return row && row->page == s.page && row->section == section;
}

void settingsui::recordRows(std::set<std::string>* into, std::set<std::string>* unregistered) {
    state().record = into;
    state().recordUnregistered = unregistered;
}

void settingsui::setBuildProfileOverrides(const std::string& profile, std::set<std::string> keys) {
    State& s = state();
    s.profile = profile;
    s.profileKeys = std::move(keys);
}

void settingsui::endPage() {
    State& s = state();
    s.profile.clear();
    s.profileKeys.clear();
    s.platform.clear();
    s.page.clear();
    s.currentKey.clear();
    s.currentRevealed = false;
}

bool settingsui::searching() {
    return !state().query.empty();
}

bool settingsui::rowShown(const char* key) {
    return rowVisible(key);
}

bool settingsui::beginRow(const char* key) {
    if (!rowVisible(key)) return false;
    noteRow(key);
    return true;
}

bool settingsui::beginRow(std::initializer_list<const char*> keys) {
    const char* shown = nullptr;
    for (const char* key : keys) {
        if (!rowVisible(key)) continue;
        if (!shown) shown = key;
        if (state().record) state().record->insert(key);
    }
    if (!shown) return false;
    // a reveal of any of them lands on the row
    for (const char* key : keys) {
        if (state().revealKey == key) shown = key;
    }
    noteRow(shown);
    return true;
}

bool settingsui::sectionVisible(const char* section) {
    State& s = state();
    if (s.query.empty() || s.pageMatchesItself) return true;
    for (const SettingRow* row : SettingsRegistry::get().rowsOf(s.page)) {
        if (row->section == section && SettingsRegistry::rowMatches(*row, s.query)) return true;
    }
    return false;
}

void settingsui::highlightedText(const char* text) {
    State& s = state();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    if (!s.query.empty()) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImU32 color = ImGui::GetColorU32(ImVec4(0.95f, 0.75f, 0.2f, 0.35f));
        for (const auto& [begin, end] : jasperengine::editor::search::highlightRanges(s.rawQuery, text)) {
            const float x0 = ImGui::CalcTextSize(text, text + begin).x;
            const float x1 = ImGui::CalcTextSize(text, text + end).x;
            drawList->AddRectFilled(ImVec2(pos.x + x0, pos.y), ImVec2(pos.x + x1, pos.y + ImGui::GetTextLineHeightWithSpacing()), color, 2.0f);
        }
    }
    ImGui::TextUnformatted(text);
}

void settingsui::rowLabel(const char* label, float reserve) {
    State& s = state();
    // every row is a registry row: drawn after its beginRow (R30); a line that is none is a subRow
    if (s.currentKey.empty() && s.recordUnregistered) s.recordUnregistered->insert(s.page + " > " + label);
    assert(!s.currentKey.empty() && "a settings row is drawn without settingsui::beginRow");
    if (s.currentRevealed) s.revealedAt = (ImGui::GetCursorScreenPos().y - ImGui::GetWindowPos().y) / ImGui::GetWindowHeight();
    if (s.currentRevealed && ImGui::GetTime() < s.flashUntil) {
        // the row the palette jumped to: a fading flash behind its label
        const float alpha = static_cast<float>((s.flashUntil - ImGui::GetTime()) / 1.5);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(pos.x - 4.0f, pos.y - 2.0f), ImVec2(pos.x + ImGui::GetContentRegionAvail().x, pos.y + ImGui::GetFrameHeight()),
            ImGui::GetColorU32(ImVec4(0.30f, 0.55f, 0.95f, 0.45f * alpha)), 3.0f);
    }
    // the label column is as wide as the page allows: a longer label ends with an ellipsis, the
    // whole of it in a tooltip, instead of running under the value beside it. Room is kept for
    // the row's reset arrow and Build Profile mark.
    std::string text = label;
    if (s.query.empty() && !s.platform.empty() && text.ends_with(" (" + s.platform + ")")) text.resize(text.size() - s.platform.size() - 3);
    const bool profiled = !s.profileKeys.empty() && s.profileKeys.count(s.currentKey);
    const ImGuiStyle& style = ImGui::GetStyle();
    float room = ImGui::GetContentRegionAvail().x - reserve;
    if (profiled) room -= ImGui::CalcTextSize("(P)").x + style.ItemSpacing.x;
    bool cut = false;
    const std::string shown = textfit::line(text, std::max(room, ImGui::GetFontSize()), &cut);
    highlightedText(shown.c_str());
    if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", text.c_str());
    if (profiled) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.95f, 0.70f, 0.25f, 1.0f), "%s", "(P)");
        ImGui::SetItemTooltip("Overridden by Build Profile '%s' in builds", s.profile.c_str());
    }
    s.currentKey.clear();
    s.currentRevealed = false;
}

void settingsui::requestReveal(const std::string& key) {
    State& s = state();
    s.revealKey = key;
    s.revealPending = true;
    s.revealedAt.reset();
}

std::optional<float> settingsui::revealedRowAt() {
    return state().revealedAt;
}

std::string settingsui::pendingRevealPage() {
    State& s = state();
    if (!s.revealPending) return {};
    const SettingRow* row = SettingsRegistry::get().find(s.revealKey);
    return row ? row->page : std::string();
}
