// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AnimationStatisticsWindow.h"

#include "App.h"
#include "Backend.h"
#include "Project.h"
#include "Scene.h"
#include "Theme.h"
#include "animation/AnimationClipDocument.h"
#include "animation/ModelSubClips.h"
#include "component/AnimationPlayerComponent.h"
#include "pool/AnimationClipPool.h"
#include "util/FileUtils.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/UIProbe.h"
#include "window/ProjectWindow.h"

#include "external/IconsFontAwesome6.h"
#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <thread>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    bool containsInsensitive(const std::string& text, const char* pattern) {
        if (!pattern || !pattern[0]) return true;
        const std::string needle(pattern);
        return std::search(text.begin(), text.end(), needle.begin(), needle.end(), [](char a, char b) {
            return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
        }) != text.end();
    }

    // a value the tests can read where it is drawn (find_ui_item)
    void cell(const std::string& text, const std::string& id) {
        ImGui::TableNextColumn();
        ImGui::Selectable((text + "##" + id).c_str(), false);
    }

    const char* const kFilters[] = {"All", "Loaded", "Unused", "Over budget"};

}

AnimationStatisticsWindow::~AnimationStatisticsWindow() {
    if (scan) scan->cancel = true;
}

void AnimationStatisticsWindow::setOpen(bool open) {
    if (open && !windowOpen) focusRequested = true;
    windowOpen = open;
}

void AnimationStatisticsWindow::startScan() {
    if (scan) scan->cancel = true;
    auto next = std::make_shared<Scan>();
    scan = next;
    const fs::path root = project->getProjectPath();
    // the open scenes' clips, read here: scenes belong to the main thread
    const bool openScenes = scope == 1;
    std::set<std::string> used;
    if (openScenes) {
        for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
            if (!sceneProject->scene) continue;
            for (Entity entity : sceneProject->entities) {
                const AnimationPlayerComponent* player = sceneProject->scene->findComponent<AnimationPlayerComponent>(entity);
                if (!player) continue;
                for (const AnimationPlayerClip& entry : player->clips) used.insert(entry.clip);
            }
        }
    }
    const fs::path assets = project->getAssetsPath();
    std::thread([next, root, assets, openScenes, used]() {
        std::vector<anim::ProjectClip> clips = anim::listProjectClips(root, next->notes, &next->cancel);
        if (openScenes) {
            const auto isUsed = [&](const anim::ProjectClip& clip) {
                anim::SubClipReference parts;
                const bool subClip = anim::parseSubClipReference(clip.reference, parts);
                const fs::path file = FileUtils::pathFromUtf8(subClip ? parts.model : clip.reference);
                std::error_code ec;
                const std::string relative = FileUtils::pathToGenericUtf8(fs::relative(file, assets, ec));
                return used.count(subClip ? relative + "#" + parts.clip : relative) > 0;
            };
            clips.erase(std::remove_if(clips.begin(), clips.end(), [&](const anim::ProjectClip& clip) { return !isUsed(clip); }), clips.end());
        }
        next->count = clips.size();
        for (const anim::ProjectClip& clip : clips) {
            if (next->cancel.load()) break;
            next->rows.push_back(anim::readClipStatRow(clip));
            next->finished++;
        }
        next->done = true;
    }).detach();
}

// Users and Loaded are the open scenes' and the pool's now: the main thread's part
void AnimationStatisticsWindow::finishScan() {
    rows = std::move(scan->rows);
    notes = std::move(scan->notes);
    scan.reset();
    for (anim::ClipStatRow& row : rows) {
        row.users = findClipUsers(project, row.clip.display).size();
        row.loaded = AnimationClipPool::get(row.clip.reference) != nullptr;
    }
    sortRows(rows, sortColumn, sortDescending);
}

void AnimationStatisticsWindow::sortRows(std::vector<anim::ClipStatRow>& rows, Column column, bool descending) {
    auto less = [column](const anim::ClipStatRow& a, const anim::ClipStatRow& b) {
        switch (column) {
            case Column::Clip: return a.name < b.name;
            case Column::Source: return a.source < b.source;
            case Column::Length: return a.report.lengthSeconds < b.report.lengthSeconds;
            case Column::Tracks: return a.report.tracks < b.report.tracks;
            case Column::Keys: return a.report.keys < b.report.keys;
            case Column::Memory: return a.report.runtimeBytes < b.report.runtimeBytes;
            case Column::MaxError: return a.maxErrorMm.value_or(-1.0) < b.maxErrorMm.value_or(-1.0);
            case Column::Users: return a.users < b.users;
            case Column::Loaded: return a.loaded < b.loaded;
        }
        return false;
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const anim::ClipStatRow& a, const anim::ClipStatRow& b) { return descending ? less(b, a) : less(a, b); });
}

void AnimationStatisticsWindow::drawTable(uint64_t budgetBytes) {
    ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable;
    // names at the left take the free width; the numbers are as wide as they are. Narrower than all
    // of them it scrolls sideways, the clip's name staying in view
    const float number = responsive::em(5.6f);
    const float needed = responsive::em(10.0f) + responsive::em(9.0f) + 7.0f * number;
    const float inner = responsive::tableInnerWidth(needed);
    if (inner > 0.0f) flags |= ImGuiTableFlags_ScrollX;
    if (!ImGui::BeginTable("animation_statistics", 9, flags, ImVec2(0.0f, 0.0f), inner)) return;
    ImGui::TableSetupScrollFreeze(inner > 0.0f ? 1 : 0, 1);
    const ImGuiTableColumnFlags figure = ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending;
    ImGui::TableSetupColumn("Clip", ImGuiTableColumnFlags_WidthStretch, 1.1f);
    ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(anim::findClipReportField("length_s")->label, figure, number);
    ImGui::TableSetupColumn(anim::findClipReportField("tracks")->label, figure, number);
    ImGui::TableSetupColumn(anim::findClipReportField("keys")->label, figure, number);
    ImGui::TableSetupColumn(anim::findClipReportField("runtime_bytes")->label, figure | ImGuiTableColumnFlags_DefaultSort, number);
    ImGui::TableSetupColumn(anim::findClipReportField("max_error_mm")->label, figure, number);
    ImGui::TableSetupColumn("Users", figure, number);
    ImGui::TableSetupColumn("Loaded", figure, number);
    ImGui::TableHeadersRow();
    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsDirty && specs->SpecsCount > 0) {
        sortColumn = (Column)specs->Specs[0].ColumnIndex;
        sortDescending = specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
        sortRows(rows, sortColumn, sortDescending);
        specs->SpecsDirty = false;
    }
    for (size_t i = 0; i < rows.size(); i++) {
        const anim::ClipStatRow& row = rows[i];
        if (!anim::clipStatRowShown(row, (anim::ClipStatFilter)filter, budgetBytes)) continue;
        if (!containsInsensitive(row.clip.display, search)) continue;
        const std::string id = std::to_string(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool clicked = ImGui::Selectable((textfit::line(row.name, ImGui::GetContentRegionAvail().x) + "##stat_clip_" + row.clip.display).c_str(), false, ImGuiSelectableFlags_AllowDoubleClick);
        if (clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            anim::SubClipReference parts;
            const std::string file = anim::parseSubClipReference(row.clip.display, parts) ? parts.model : row.clip.display;
            Backend::getApp().getProjectWindow()->revealAsset(project->getProjectPath() / FileUtils::pathFromUtf8(file));
        }
        ImGui::SetItemTooltip("%s\nDouble-click selects its file in the Project window", row.clip.display.c_str());
        ImGui::TableNextColumn();
        ImGui::Selectable((responsive::middle(row.source, ImGui::GetContentRegionAvail().x) + "##stat_source_" + id).c_str(), false, 0, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f));
        ImGui::SetItemTooltip("%s", row.source.c_str());
        if (!row.report.ok) {
            ImGui::TableNextColumn();
            ImGui::TextColored(Theme::Colors::ErrorText, "%s", row.report.error.c_str());
            continue;
        }
        cell(anim::formatClipField("length_s", row.report.lengthSeconds), "stat_length_" + row.clip.display);
        cell(anim::formatClipField("tracks", (double)row.report.tracks), "stat_tracks_" + row.clip.display);
        cell(anim::formatClipField("keys", (double)row.report.keys), "stat_keys_" + row.clip.display);
        cell(anim::formatClipField("runtime_bytes", (double)row.report.runtimeBytes), "stat_memory_" + row.clip.display);
        cell(row.maxErrorMm ? anim::formatClipField("max_error_mm", *row.maxErrorMm) : std::string("-"), "stat_error_" + row.clip.display);
        cell(std::to_string(row.users), "stat_users_" + row.clip.display);
        cell(row.loaded ? "yes" : "no", "stat_loaded_" + row.clip.display);
    }
    ImGui::EndTable();
}

void AnimationStatisticsWindow::show() {
    windowFocused = false;
    if (!windowOpen) return;
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    // nine columns: room for them all the first time it opens (a narrow window clips the right ones)
    ImGui::SetNextWindowSize(ImVec2(std::min(Theme::dpi(980.0f), ImGui::GetMainViewport()->WorkSize.x * 0.95f), Theme::dpi(440.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    windowFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (scan && scan->done.load()) finishScan();

    ImGui::BeginDisabled(scan != nullptr);
    if (ImGui::Button(scope == 0 ? ICON_FA_MAGNIFYING_GLASS " Scan project##stat_scan" : ICON_FA_MAGNIFYING_GLASS " Scan open scenes##stat_scan")) startScan();
    ImGui::EndDisabled();
    UIProbe::item("animationStatistics.scan");
    responsive::Flow row;
    row.breakRow();
    auto labelled = [&row](const char* label, float field) { return row.next(field + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x); };
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + Theme::dpi(130.0f) + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Scope").x <=
        ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
    ImGui::SetNextItemWidth(Theme::dpi(130.0f));
    const char* const scopes[] = {"Project", "Open scenes"};
    ImGui::Combo("Scope##stat_scope", &scope, scopes, 2);
    if (scan) {
        ImGui::TextDisabled("%zu of %zu clips...", scan->finished.load(), scan->count.load());
        ImGui::SameLine();
        if (ImGui::SmallButton("Cancel##stat_cancel")) {
            scan->cancel = true;
        }
    }

    const float searchWidth = row.fieldWidth(Theme::dpi(180.0f));
    row.next(searchWidth);
    ImGui::SetNextItemWidth(searchWidth);
    ImGui::InputTextWithHint("##stat_search", "Search", search, sizeof(search));
    row.next(ImGui::CalcTextSize("Show").x + ImGui::GetStyle().ItemSpacing.x + Theme::dpi(120.0f));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Show");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(Theme::dpi(120.0f));
    ImGui::Combo("##stat_filter", &filter, kFilters, 4);
    labelled("Budget per clip", Theme::dpi(90.0f));
    ImGui::SetNextItemWidth(Theme::dpi(90.0f));
    ImGui::DragFloat("Budget per clip##stat_budget", &budgetKB, 1.0f, 1.0f, 1024.0f * 1024.0f, "%.0f KB", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SetItemTooltip("Over budget lists the clips that take more memory than this");
    const uint64_t budgetBytes = (uint64_t)(budgetKB * 1024.0f);

    const anim::ClipStatTotals totals = anim::clipStatTotals(rows);
    const std::string line = "Totals: " + anim::formatClipField("tracks", (double)totals.clips) + (totals.clips == 1 ? " clip" : " clips") +
                             "   Memory " + anim::formatClipField("runtime_bytes", (double)totals.memoryBytes) +
                             "   Loaded now " + anim::formatClipField("runtime_bytes", (double)totals.loadedBytes) +
                             "   Unused " + anim::formatClipField("tracks", (double)totals.unusedClips) + (totals.unusedClips == 1 ? " clip (" : " clips (") +
                             anim::formatClipField("runtime_bytes", (double)totals.unusedBytes) + ")";
    // broken between its figures where the panel is narrower than the line
    std::string shown;
    {
        const float room = ImGui::GetContentRegionAvail().x;
        std::string current;
        for (size_t at = 0; at < line.size();) {
            const size_t gap = line.find("   ", at);
            const std::string part = line.substr(at, gap == std::string::npos ? std::string::npos : gap - at);
            const std::string joined = current.empty() ? part : current + "   " + part;
            if (!current.empty() && ImGui::CalcTextSize(joined.c_str()).x > room) {
                shown += current + "\n";
                current = part;
            } else {
                current = joined;
            }
            at = gap == std::string::npos ? line.size() : gap + 3;
        }
        shown += current;
    }
    if (!rows.empty()) ImGui::Selectable((shown + "##stat_totals").c_str(), false);
    if (filter == (int)anim::ClipStatFilter::Unused) {
        textfit::wrappedColored(Theme::Colors::WarningText, "Unused means no Animation Player in an open scene lists it. Scripts can name clips: check before you delete one.");
    }
    for (const std::string& note : notes) textfit::wrappedColored(Theme::Colors::SubtleText, note.c_str());
    if (rows.empty() && !scan) {
        if (responsive::emptyState(ICON_FA_FILM, "No clips listed yet", "A scan lists what every animation clip costs: its keys, memory, error and users.", {"Scan"}) == 0) startScan();
    } else {
        drawTable(budgetBytes);
    }
    ImGui::End();
}
