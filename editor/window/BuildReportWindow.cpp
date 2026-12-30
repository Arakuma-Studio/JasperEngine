// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "BuildReportWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"

#include "App.h"
#include "AppMenuCommand.h"
#include "Backend.h"
#include "Project.h"
#include "audio/AudioImportRegistry.h"
#include "command/CommandHistory.h"
#include "command/type/SetAssetMetaCmd.h"
#include "cook/BuildReportHistory.h"
#include "cook/SceneMemory.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/UIProbe.h"
#include "window/ProjectWindow.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    const ImVec4 kSmallerColor(0.35f, 0.85f, 0.4f, 1.0f);
    const ImVec4 kLargerColor(1.0f, 0.6f, 0.2f, 1.0f);

    std::string platformTitle(const std::string& platform) {
        if (platform == "macos") return "macOS";
        if (platform == "ios") return "iOS";
        if (platform.empty()) return platform;
        std::string text = platform;
        text[0] = (char)std::toupper((unsigned char)text[0]);
        return text;
    }

    std::string deltaText(int64_t delta) {
        if (delta == 0) return "0";
        return (delta < 0 ? "-" : "+") + BuildReport::formatBytes((uint64_t)(delta < 0 ? -delta : delta));
    }

    void deltaCell(int64_t delta) {
        if (delta == 0) {
            ImGui::TextDisabled("0");
            return;
        }
        ImGui::TextColored(delta < 0 ? kSmallerColor : kLargerColor, "%s", deltaText(delta).c_str());
    }

    std::string lowerCopy(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return text;
    }

    // "entity:12/MeshComponent.material" -> "GameObject 12 > MeshComponent.material", "project/scenes[3]" stays
    std::string fieldTitle(const std::string& field, const std::string& object) {
        if (field.rfind("entity:", 0) != 0) return field;
        const size_t slash = field.find('/');
        const std::string rest = slash == std::string::npos ? std::string() : field.substr(slash + 1);
        return (object.empty() ? "GameObject " + field.substr(7, slash == std::string::npos ? std::string::npos : slash - 7) : object) +
               (rest.empty() ? std::string() : " > " + rest);
    }

}

BuildReportWindow::BuildReportWindow(Project* project): project(project) {}

void BuildReportWindow::setOpen(bool openWindow) {
    windowOpen = openWindow;
    if (openWindow) {
        focusRequested = true;
        // R6: the last export of the session, else the history's newest (after a restart)
        if (file.empty()) {
            const fs::path last = BuildReportHistory::last(project->getProjectPath());
            if (!last.empty()) load(last);
        }
    }
}

void BuildReportWindow::open(const fs::path& path) {
    load(path);
    windowOpen = true;
    focusRequested = true;
}

void BuildReportWindow::load(const fs::path& path) {
    file = path;
    std::snprintf(pathBuffer, sizeof(pathBuffer), "%s", FileUtils::pathToUtf8(path).c_str());
    error.clear();
    if (!BuildReport::load(path, report, error)) report = BuildReport();
    rowsStale = true;
    selected.clear();
    if (comparing) compareWith(baseFile);
}

void BuildReportWindow::compareWith(const fs::path& path) {
    compareError.clear();
    deltaByKey.clear();
    if (!BuildReport::load(path, base, compareError, true)) {
        comparing = false;
        return;
    }
    baseFile = path;
    comparing = true;
    diff = compareBuildReports(base, report);
    for (const BuildReportChange& change : diff.changes) deltaByKey[change.key] = change.delta;
}

void BuildReportWindow::clearComparison() {
    comparing = false;
    baseFile.clear();
    base = BuildReport();
    diff = BuildReportDiff();
    deltaByKey.clear();
    compareError.clear();
}

void BuildReportWindow::refreshHistory() {
    historyLoaded = true;
    historyFor = BuildReport::last();
    history.clear();
    for (const BuildReportHistory::Entry& entry : BuildReportHistory::list(project->getProjectPath())) {
        std::string& label = historyLabels[entry.file];
        if (label.empty()) {
            BuildReport item;
            std::string why;
            if (!BuildReport::load(entry.file, item, why)) continue;
            const std::string when = item.created.size() >= 16 ? item.created.substr(0, 10) + " " + item.created.substr(11, 5) : entry.id;
            label = platformTitle(item.platform) + " \xC2\xB7 " + when + " \xC2\xB7 " + item.method + " \xC2\xB7 " + BuildReport::formatBytes(item.totalBytes);
        }
        history.push_back({entry.file, entry.platform, label});
    }
    // the open report's platform first (R27), newest first within each
    std::stable_sort(history.begin(), history.end(), [this](const HistoryItem& a, const HistoryItem& b) {
        return (a.platform == report.platform) > (b.platform == report.platform);
    });
}

void BuildReportWindow::rebuildRows() {
    rowsStale = false;
    rows.clear();
    const std::string needle = lowerCopy(search);
    const std::vector<std::string>& categories = BuildReport::categoryNames();
    for (size_t i = 0; i < report.files.size(); i++) {
        const BuildReportFile& entry = report.files[i];
        if (categoryFilter > 0 && entry.category != categories[(size_t)categoryFilter - 1]) continue;
        if (!needle.empty() && lowerCopy(entry.path).find(needle) == std::string::npos && lowerCopy(entry.source).find(needle) == std::string::npos)
            continue;
        rows.push_back(i);
    }
    auto deltaOf = [this](const BuildReportFile& entry) {
        const auto it = deltaByKey.find(entry.source.empty() ? entry.path : entry.source);
        return it == deltaByKey.end() ? (int64_t)0 : it->second;
    };
    const std::vector<BuildReportFile>& files = report.files;
    std::stable_sort(rows.begin(), rows.end(), [&](size_t a, size_t b) {
        const BuildReportFile& x = files[a];
        const BuildReportFile& y = files[b];
        bool less = false, greater = false;
        switch (sortColumn) {
            case 0: less = x.path < y.path; greater = y.path < x.path; break;
            case 1: less = x.category < y.category; greater = y.category < x.category; break;
            case 2: less = x.bytes < y.bytes; greater = y.bytes < x.bytes; break;
            case 3: less = x.source < y.source; greater = y.source < x.source; break;
            case 4: less = x.sourceBytes < y.sourceBytes; greater = y.sourceBytes < x.sourceBytes; break;
            default: less = deltaOf(x) < deltaOf(y); greater = deltaOf(y) < deltaOf(x); break;
        }
        if (!less && !greater) return x.path < y.path;
        return sortAscending ? less : greater;
    });
}

void BuildReportWindow::select(const std::string& path) {
    selected = path;
}

void BuildReportWindow::showAsset(const std::string& asset) {
    const fs::path absolute = project->getAssetsPath() / FileUtils::pathFromUtf8(asset);
    std::error_code ec;
    if (!fs::exists(absolute, ec)) return;
    // the importers (textures, models) read the list, every other asset's Inspector the one asset
    project->setInspectedAssets({project->normalizeToProjectRelative(absolute)});
    project->setInspectedAsset(absolute);
    if (ProjectWindow* projectWindow = Backend::getApp().getProjectWindow()) projectWindow->revealAsset(absolute);
}

void BuildReportWindow::drawToolbar() {
    ImGui::SetNextItemWidth(std::max(responsive::em(3.0f), ImGui::GetContentRegionAvail().x - textfit::buttonWidth("Open") - ImGui::GetStyle().ItemSpacing.x));
    const bool entered = ImGui::InputTextWithHint("##report_path", "an export's build-report.json", pathBuffer, sizeof(pathBuffer),
                                                  ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Open") || entered) {
        fs::path path = FileUtils::pathFromUtf8(pathBuffer);
        std::error_code ec;
        if (fs::is_directory(path, ec)) path /= BuildReport::kFileName;
        load(path);
    }
    if (!historyLoaded || historyFor != BuildReport::last()) refreshHistory();

    // Report: the project's history (R27)
    std::string current = "Report";
    for (const HistoryItem& item : history)
        if (item.file == file) current = item.label;
    responsive::Flow row;
    const float historyWidth = row.fieldWidth(responsive::em(18.0f));
    row.next(historyWidth);
    ImGui::SetNextItemWidth(historyWidth);
    bool currentCut = false;
    const std::string currentShown = textfit::line(current, historyWidth - ImGui::GetFrameHeight() - 2.0f * ImGui::GetStyle().FramePadding.x, &currentCut);
    if (ImGui::BeginCombo("##report_history", currentShown.c_str())) {
        if (history.empty()) ImGui::TextDisabled("No report in this project's history yet");
        for (const HistoryItem& item : history)
            if (ImGui::Selectable(item.label.c_str(), item.file == file)) load(item.file);
        ImGui::EndCombo();
    }
    else if (currentCut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", current.c_str());
    UIProbe::item("Report");
    row.nextButton("Compare With...");
    if (ImGui::Button("Compare With...")) ImGui::OpenPopup("##compare_with");
    if (ImGui::BeginPopup("##compare_with")) {
        if (history.size() <= 1) ImGui::TextDisabled("No other report in the history");
        for (const HistoryItem& item : history) {
            if (item.file == file) continue;
            const std::string label = item.label + (item.platform != report.platform ? "  (another platform)" : "");
            if (ImGui::Selectable(label.c_str(), item.file == baseFile)) compareWith(item.file);
        }
        ImGui::Separator();
        if (ImGui::Selectable("Browse...")) {
            const std::string picked = FileDialogs::openFileDialog(FileUtils::pathToUtf8(file.parent_path()));
            if (!picked.empty()) {
                fs::path path = FileUtils::pathFromUtf8(picked);
                std::error_code ec;
                if (fs::is_directory(path, ec)) path /= BuildReport::kFileName;
                compareWith(path);
            }
        }
        ImGui::EndPopup();
    }
    if (comparing) {
        row.nextButton("Clear Comparison");
        if (ImGui::Button("Clear Comparison")) {
            clearComparison();
            rowsStale = true;
        }
    }
    if (!compareError.empty()) textfit::wrappedColored(kLargerColor, ("Compare With: " + compareError).c_str());
}

void BuildReportWindow::drawCategories() {
    std::string title = "Build Report (" + report.platform + ", " + report.method + "): " + BuildReport::formatBytes(report.totalBytes);
    if (comparing) {
        title += "   " + deltaText((int64_t)diff.totalAfter - (int64_t)diff.totalBefore) + " vs " +
                 (base.id.empty() ? FileUtils::pathToUtf8(baseFile) : base.id);
        if (diff.platformDiffers) title += " (another platform: texture families differ)";
        if (diff.partial) title += " (partial: the older report lists its 25 largest files)";
    }
    ImGui::TextWrapped("%s", title.c_str());
    // S99 R12: the size the Download Budget holds this build to, against the project's budget now
    ModelFamily family;
    if (BuildReport::budgetFamilyOf(report.platform, family)){
        const uint64_t actual = report.budgetedBytes();
        const uint64_t budget = BuildReport::budgetBytesOf(project->settings().getDownloadBudgetMB(family));
        const std::string size = (report.platform == "web" ? "Download " + BuildReport::formatBytes(actual) + " (gzip estimate)"
                                                           : "Size " + BuildReport::formatBytes(actual));
        const std::string label = std::string("Download Budget (") + modelFamilyLabel(family) + ")";
        ImGui::PushTextWrapPos(0.0f);
        if (!budget)
            ImGui::TextDisabled("%s; %s: off (Project Settings > Player > Publishing Settings)", size.c_str(), label.c_str());
        else if (actual > budget)
            ImGui::TextColored(Theme::Colors::ErrorText, ICON_FA_TRIANGLE_EXCLAMATION " %s, over the %s of %s", size.c_str(), label.c_str(),
                               BuildReport::formatBytes(budget).c_str());
        else
            ImGui::Text("%s, within the %s of %s", size.c_str(), label.c_str(), BuildReport::formatBytes(budget).c_str());
        ImGui::PopTextWrapPos();
    }
    // folded in a short window until it is opened there: the files are what one comes for
    const bool tall = ImGui::GetContentRegionAvail().y > responsive::em(30.0f);
    const bool open = categoriesOpen < 0 ? tall : categoriesOpen == 1;
    ImGui::SetNextItemOpen(open, ImGuiCond_Always);
    const bool shown = Theme::foldoutHeader("Size by Category");
    if (ImGui::IsItemToggledOpen()) categoriesOpen = shown ? 1 : 0;
    if (!shown) return;
    const int columns = comparing ? 5 : 3;
    if (!ImGui::BeginTable("build_report_categories", columns, ImGuiTableFlags_SizingFixedFit)) return;
    ImGui::TableSetupColumn("Category");
    if (comparing) {
        ImGui::TableSetupColumn("Before");
        ImGui::TableSetupColumn("After");
        ImGui::TableSetupColumn("Delta");
    } else {
        ImGui::TableSetupColumn("Size");
    }
    ImGui::TableSetupColumn("##bar", ImGuiTableColumnFlags_WidthStretch);
    if (comparing) ImGui::TableHeadersRow();
    for (const std::string& category : BuildReport::categoryNames()) {
        const auto it = report.categories.find(category);
        const uint64_t bytes = it == report.categories.end() ? 0 : it->second;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(category.c_str());
        if (comparing) {
            const auto sizes = diff.categories[category];
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(BuildReport::formatBytes(sizes.first).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(BuildReport::formatBytes(sizes.second).c_str());
            ImGui::TableNextColumn();
            deltaCell((int64_t)sizes.second - (int64_t)sizes.first);
        } else {
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(BuildReport::formatBytes(bytes).c_str());
        }
        ImGui::TableNextColumn();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float share = report.totalBytes ? (float)bytes / (float)report.totalBytes : 0.0f;
        ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + std::max(1.0f, width * share), at.y + ImGui::GetTextLineHeight()),
                                                  IM_COL32(86, 180, 233, 220));
        ImGui::Dummy(ImVec2(1.0f, ImGui::GetTextLineHeight()));
    }
    ImGui::EndTable();
}

void BuildReportWindow::drawFilesTab() {
    responsive::Flow tools;
    const float searchWidth = tools.fieldWidth(responsive::em(14.0f));
    tools.next(searchWidth);
    ImGui::SetNextItemWidth(searchWidth);
    if (ImGui::InputTextWithHint("##files_search", "Search files", search, sizeof(search))) rowsStale = true;
    const std::vector<std::string>& categories = BuildReport::categoryNames();
    const float categoryRoom = tools.fieldWidth(responsive::em(8.5f));
    tools.next(categoryRoom);
    ImGui::SetNextItemWidth(categoryRoom);
    if (ImGui::BeginCombo("##files_category", categoryFilter == 0 ? "All categories" : categories[(size_t)categoryFilter - 1].c_str())) {
        if (ImGui::Selectable("All categories", categoryFilter == 0)) { categoryFilter = 0; rowsStale = true; }
        for (size_t i = 0; i < categories.size(); i++)
            if (ImGui::Selectable(categories[i].c_str(), categoryFilter == (int)i + 1)) { categoryFilter = (int)i + 1; rowsStale = true; }
        ImGui::EndCombo();
    }
    // a report from before every file was listed has its largest only
    const std::vector<BuildReportFile>& source = report.hasFiles ? report.files : report.largest;
    if (!report.hasFiles) textfit::wrappedDisabled("This report predates the full file list: its 25 largest files.");
    const ImGuiTableColumnFlags number = ImGuiTableColumnFlags_PreferSortDescending;
    std::vector<FitTable::Column> columns = {{"File", 12.0f, FitTable::MAIN},
                                             {"Category", 5.0f, 30},
                                             {"Size", 5.0f, 80, number},
                                             {"Source", 10.0f, 50, ImGuiTableColumnFlags_WidthStretch},
                                             {"Source Size", 5.0f, 20, number}};
    if (comparing) columns.push_back({"Delta", 5.0f, 70, number});
    FitTable table("build_report_files", columns);
    table.sortedBy(std::min(sortColumn, static_cast<int>(columns.size()) - 1), sortAscending);
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable)) return;
    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
        if (specs->SpecsDirty && specs->SpecsCount > 0) {
            sortColumn = (int)specs->Specs[0].ColumnIndex;
            sortAscending = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
            rowsStale = true;
            specs->SpecsDirty = false;
        }
    }
    if (report.hasFiles && rowsStale) rebuildRows();
    const size_t count = report.hasFiles ? rows.size() : source.size();
    ImGuiListClipper clipper;
    clipper.Begin((int)count);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
            const BuildReportFile& entry = source[report.hasFiles ? rows[(size_t)row] : (size_t)row];
            ImGui::PushID(row);
            const auto delta = comparing ? deltaByKey.find(entry.source.empty() ? entry.path : entry.source) : deltaByKey.end();
            const int64_t change = delta == deltaByKey.end() ? 0 : delta->second;
            table.nextRow([&](int column) -> std::string {
                switch (column) {
                    case 1: return entry.category;
                    case 2: return BuildReport::formatBytes(entry.bytes);
                    case 3: return entry.source;
                    case 4: return entry.sourceBytes ? BuildReport::formatBytes(entry.sourceBytes) : std::string();
                    case 5: return deltaText(change);
                    default: return entry.path;
                }
            });
            ImGui::TableSetColumnIndex(0);
            if (ImGui::Selectable("##row", selected == entry.path, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap))
                select(entry.path);
            ImGui::SameLine(0.0f, 0.0f);
            table.text(entry.path, true);
            if (ImGui::TableSetColumnIndex(1)) table.text(entry.category);
            if (ImGui::TableSetColumnIndex(2)) ImGui::TextUnformatted(BuildReport::formatBytes(entry.bytes).c_str());
            // a click shows the source in the Inspector
            if (ImGui::TableSetColumnIndex(3) && !entry.source.empty()) {
                bool cut = false;
                const float room = ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().FramePadding.x;
                if (ImGui::SmallButton(FitTable::label(entry.source, room, entry.source, true, &cut).c_str())) showAsset(BuildReport::sourceAsset(entry.source));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Show %s in the Inspector", cut ? entry.source.c_str() : "it");
            }
            if (ImGui::TableSetColumnIndex(4) && entry.sourceBytes) ImGui::TextUnformatted(BuildReport::formatBytes(entry.sourceBytes).c_str());
            if (comparing && ImGui::TableSetColumnIndex(5)) deltaCell(change);
            ImGui::PopID();
        }
    }
    table.end();
}

void BuildReportWindow::drawChangesTab() {
    // each kind with its count
    struct Kind { const char* name; bool* on; size_t count; };
    responsive::Flow kinds;
    for (const Kind& kind : {Kind{"Added", &showAdded, diff.added}, Kind{"Removed", &showRemoved, diff.removed}, Kind{"Grown", &showGrown, diff.grown},
                             Kind{"Shrunk", &showShrunk, diff.shrunk}}) {
        const std::string label = std::string(kind.name) + " (" + std::to_string(kind.count) + ")###" + kind.name;
        kinds.nextCheckbox(label.c_str());
        ImGui::Checkbox(label.c_str(), kind.on);
    }
    const std::string unchanged = std::to_string(diff.unchanged) + " unchanged";
    kinds.nextText(unchanged.c_str());
    ImGui::TextDisabled("%s", unchanged.c_str());
    std::vector<const BuildReportChange*> shown;
    for (const BuildReportChange& change : diff.changes) {
        if ((change.change == "added" && !showAdded) || (change.change == "removed" && !showRemoved) ||
            (change.change == "grown" && !showGrown) || (change.change == "shrunk" && !showShrunk))
            continue;
        shown.push_back(&change);
    }
    if (shown.empty()) {
        textfit::wrappedDisabled("No change of the checked kinds.");
        return;
    }
    FitTable table("build_report_changes", {{"Change", 4.5f, 60},
                                            {"File", 12.0f, FitTable::MAIN},
                                            {"Category", 5.0f, 10},
                                            {"Before", 5.0f, 20},
                                            {"After", 5.0f, 30},
                                            {"Delta", 5.0f, 80}});
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) return;
    ImGuiListClipper clipper;
    clipper.Begin((int)shown.size());
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
            const BuildReportChange& change = *shown[(size_t)row];
            ImGui::PushID(row);
            std::string kind = change.change;
            kind[0] = (char)std::toupper((unsigned char)kind[0]);
            auto value = [&](int column) -> std::string {
                switch (column) {
                    case 0: return kind;
                    case 2: return change.category;
                    case 3: return change.before ? BuildReport::formatBytes(change.before) : std::string();
                    case 4: return change.after ? BuildReport::formatBytes(change.after) : std::string();
                    case 5: return deltaText(change.delta);
                    default: return change.key;
                }
            };
            table.nextRow(value);
            if (ImGui::TableNextColumn()) ImGui::TextColored(change.delta < 0 ? kSmallerColor : kLargerColor, "%s", kind.c_str());
            ImGui::TableNextColumn();
            // the row is the file's key (a removed file has no path in this build)
            bool cut = false;
            if (ImGui::Selectable(FitTable::label(change.key, ImGui::GetContentRegionAvail().x, change.key, true, &cut).c_str(), selected == change.path,
                                  ImGuiSelectableFlags_SpanAllColumns))
                select(change.change == "removed" ? change.key : change.path);
            if (cut && !table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", change.key.c_str());
            for (int column = 2; column < 5; column++)
                if (ImGui::TableNextColumn()) table.text(value(column));
            if (ImGui::TableNextColumn()) deltaCell(change.delta);
            ImGui::PopID();
        }
    }
    table.end();
}

void BuildReportWindow::drawUnreferencedTab() {
    if (!report.reachability) {
        textfit::wrappedDisabled(report.hasFiles ? "This export had no Referenced By data (the asset index was still building): export again."
                                            : "This report predates Referenced By: export again.");
        return;
    }
    const std::vector<const BuildReportFile*> files = report.unreferenced();
    uint64_t total = 0;
    for (const BuildReportFile* entry : files) total += entry->bytes;
    ImGui::Text("%zu file(s), %s", files.size(), BuildReport::formatBytes(total).c_str());
    textfit::wrappedDisabled("Nothing in the index reaches them; a script may still load one by a path it builds at run time.");
    if (!ImGui::BeginTable("build_report_unreferenced", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Size");
    ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    clipper.Begin((int)files.size());
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
            const BuildReportFile& entry = *files[(size_t)row];
            ImGui::PushID(row);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool cut = false;
            if (ImGui::Selectable(FitTable::label(entry.path, ImGui::GetContentRegionAvail().x, entry.path, true, &cut).c_str(), selected == entry.path,
                                  ImGuiSelectableFlags_SpanAllColumns))
                select(entry.path);
            if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", entry.path.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(BuildReport::formatBytes(entry.bytes).c_str());
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void BuildReportWindow::drawLeftOutTab() {
    // S98 REQ-10, REQ-45: what Asset Stripping (unreferenced) and Exclude From Build left out; the
    // two lists share the height
    if (!report.stripped.empty()) {
        textfit::wrappedDisabled(("Left out of the build: " + std::to_string(report.strippedCount()) + " asset(s), " +
                                  BuildReport::formatBytes(report.strippedBytes()) + " (Project Settings > Player > Build)").c_str());
        FitTable table("build_report_stripped", {{"Asset", 11.0f, FitTable::MAIN}, {"Size", 5.0f, 20}, {"Reason", 7.0f, 10, ImGuiTableColumnFlags_WidthStretch}});
        if (table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                        ImVec2(0.0f, std::max(responsive::em(6.0f), ImGui::GetContentRegionAvail().y * 0.5f)))) {
            int row = 0;
            for (const BuildReportStripped& entry : report.stripped) {
                ImGui::PushID(row++);
                table.nextRow([&](int column) { return column == 0 ? entry.path : column == 1 ? BuildReport::formatBytes(entry.bytes) : entry.reason; });
                ImGui::TableSetColumnIndex(0);
                // a click shows it in the Inspector
                bool cut = false;
                if (ImGui::Selectable(FitTable::label(entry.path, ImGui::GetContentRegionAvail().x, entry.path, true, &cut).c_str()))
                    project->setInspectedAssets({FileUtils::pathFromUtf8(entry.path)});
                if (cut && !table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", entry.path.c_str());
                if (ImGui::TableSetColumnIndex(1)) ImGui::TextUnformatted(BuildReport::formatBytes(entry.bytes).c_str());
                if (ImGui::TableSetColumnIndex(2)) table.text(entry.reason);
                if (table.isShown(2) && entry.reason == "unreferenced" && ImGui::IsItemHovered())
                    ImGui::SetTooltip("Nothing the build ships references it. A script that loads it by a path no Lua literal starts (a scene name, C++, a path put together in another file) needs it in Always Include.");
                ImGui::PopID();
            }
            table.end();
        }
        ImGui::Separator();
    }
    // what Referenced Only kept because a script may load it by a path it builds at runtime
    if (!report.runtimeKept.empty()) {
        textfit::wrappedDisabled("Kept: possibly loaded by a path built at runtime");
        FitTable table("build_report_runtime_kept", {{"Script", 8.0f, 30, ImGuiTableColumnFlags_WidthStretch}, {"Path", 10.0f, FitTable::MAIN}, {"Assets", 4.0f, 10}, {"Size", 5.0f, 20}});
        if (table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
            int row = 0;
            for (const BuildReportRuntimeKept& entry : report.runtimeKept) {
                ImGui::PushID(row++);
                const std::string where = entry.script + ":" + std::to_string(entry.line);
                const std::string pattern = entry.pattern + (entry.broad ? " (too broad: everything under it)" : "");
                auto value = [&](int column) {
                    return column == 0 ? where : column == 1 ? pattern : column == 2 ? std::to_string(entry.count) : BuildReport::formatBytes(entry.bytes);
                };
                table.nextRow(value);
                if (ImGui::TableSetColumnIndex(0) && ImGui::Selectable(FitTable::label(where, ImGui::GetContentRegionAvail().x, where, true).c_str()))
                    project->setInspectedAssets({FileUtils::pathFromUtf8(entry.script)});
                for (int column = 1; column < 4; column++)
                    if (ImGui::TableSetColumnIndex(column)) table.text(value(column));
                ImGui::PopID();
            }
            table.end();
        }
        ImGui::Separator();
    }
    ImGui::TextWrapped("%zu source(s), %s not shipped as themselves", report.leftOut.size(), BuildReport::formatBytes(report.leftOutBytes()).c_str());
    FitTable table("build_report_left_out", {{"Source", 11.0f, FitTable::MAIN}, {"Reason", 10.0f, 10, ImGuiTableColumnFlags_WidthStretch}, {"Size", 5.0f, 20}});
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable, ImVec2(0.0f, std::max(responsive::em(6.0f), ImGui::GetContentRegionAvail().y))))
        return;
    ImGuiListClipper clipper;
    clipper.Begin((int)report.leftOut.size());
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
            const BuildReportLeftOut& item = report.leftOut[(size_t)row];
            ImGui::PushID(row);
            auto value = [&](int column) {
                return column == 0 ? item.source : column == 1 ? BuildReport::leftOutReasonText(item.reason) : BuildReport::formatBytes(item.bytes);
            };
            table.nextRow(value);
            ImGui::TableNextColumn();
            bool cut = false;
            if (ImGui::Selectable(FitTable::label(item.source, ImGui::GetContentRegionAvail().x, item.source, true, &cut).c_str(), false, ImGuiSelectableFlags_SpanAllColumns))
                showAsset(item.source);
            if (cut && !table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", item.source.c_str());
            for (int column = 1; column < 3; column++)
                if (ImGui::TableNextColumn()) table.text(value(column));
            ImGui::PopID();
        }
    }
    table.end();
}

void BuildReportWindow::drawBudgetsTab() {
    if (ImGui::Button("Edit Budgets...")) Backend::getApp().getProjectSettingsWindow().open(project, "Player", "Size Budgets");
    if (report.budgets.empty()) {
        textfit::wrappedDisabled("No size budget applied to this build (Project Settings > Player > Size Budgets).");
        return;
    }
    FitTable table("build_report_budgets", {{"Category", 5.0f, 60}, {"Platform", 5.0f, 10}, {"Size / Limit", 8.0f, 30}, {"##bar", 4.0f, FitTable::MAIN}, {"Status", 7.0f, 40}});
    if (!table.begin(ImGuiTableFlags_RowBg)) return;
    for (const BuildReportBudget& budget : report.budgets) {
        const std::string sizes = BuildReport::formatBytes(budget.bytes) + " / " + BuildReport::formatBytes(budget.limitBytes);
        const std::string status = budget.overBytes() ? "Over by " + BuildReport::formatBytes(budget.overBytes()) : std::string("Under");
        table.nextRow([&](int column) {
            return column == 0 ? budget.category : column == 1 ? platformTitle(budget.platform) : column == 2 ? sizes : column == 4 ? status : std::string();
        });
        if (ImGui::TableNextColumn()) table.text(budget.category);
        if (ImGui::TableNextColumn()) table.text(platformTitle(budget.platform));
        if (ImGui::TableNextColumn()) table.text(sizes);
        ImGui::TableNextColumn();
        const float fraction = budget.limitBytes ? std::min(1.0f, (float)((double)budget.bytes / (double)budget.limitBytes)) : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, budget.overBytes() ? kLargerColor : kSmallerColor);
        ImGui::ProgressBar(fraction, ImVec2(-FLT_MIN, 0.0f), "");
        ImGui::PopStyleColor();
        if (ImGui::TableNextColumn()) ImGui::TextColored(budget.overBytes() ? kLargerColor : kSmallerColor, "%s", status.c_str());
    }
    table.end();
}

void BuildReportWindow::drawDeviceTab() {
    const std::string platform = platformTitle(report.platform);
    if (report.sceneMemory.empty() && report.deviceDifferences.empty()) {
        textfit::wrappedDisabled(("This build has nothing here: the game runs the same on " + platform + ", or the report is from an older editor.").c_str());
        return;
    }
    if (!report.sceneMemory.empty()) {
        ImGui::TextUnformatted("Scene Memory");
        FitTable table("build_report_scene_memory", {{"Scene", 11.0f, 60}, {"Memory", 5.0f, 40}, {"Needs / Limit", 8.0f, 50}, {"##bar", 4.0f, FitTable::MAIN}, {"Largest", 7.0f, 20}});
        if (table.begin(ImGuiTableFlags_RowBg)) {
            for (const BuildReportSceneMemory& row : report.sceneMemory) {
                const std::string kind = row.kind == "textures" ? "Textures" : row.kind == "terrain_world" ? "Terrain World" : "Voxels";
                const std::string sizes = BuildReport::formatBytes(row.bytes) + " / " + BuildReport::formatBytes(row.limitBytes);
                table.nextRow([&](int column) { return column == 0 ? row.scene : column == 1 ? kind : column == 2 ? sizes : column == 4 ? row.largest : std::string(); });
                if (ImGui::TableNextColumn()) table.text(row.scene);
                if (ImGui::TableNextColumn()) table.text(kind);
                if (ImGui::TableNextColumn()) ImGui::TextColored(row.isNearLimit() ? kLargerColor : kSmallerColor, "%s", sizes.c_str());
                ImGui::TableNextColumn();
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, row.isNearLimit() ? kLargerColor : kSmallerColor);
                ImGui::ProgressBar(row.limitBytes ? std::min(1.0f, (float)((double)row.bytes / (double)row.limitBytes)) : 1.0f, ImVec2(-FLT_MIN, 0.0f), "");
                ImGui::PopStyleColor();
                if (row.isNearLimit()) ImGui::SetItemTooltip("%s", sceneMemoryWarning(row, platform).c_str());
                if (ImGui::TableNextColumn()) table.text(row.largest);
            }
            table.end();
        }
        ImGui::Spacing();
    }
    if (report.deviceDifferences.empty()) return;
    ImGui::TextUnformatted(("Different on " + platform + " than on the computer that built it").c_str());
    FitTable table("build_report_differences", {{"Setting", 11.0f, 60}, {"That Computer", 13.0f, 40}, {platform.c_str(), 13.0f, 50}, {"What It Means", 12.0f, FitTable::MAIN}});
    if (!table.begin(ImGuiTableFlags_RowBg)) return;
    for (const BuildReportDeviceDifference& row : report.deviceDifferences) {
        table.nextRow([&](int column) { return column == 0 ? row.label : column == 1 ? row.here : column == 2 ? row.there : row.what; });
        if (ImGui::TableNextColumn()) table.text(row.label);
        if (ImGui::TableNextColumn()) table.text(row.here);
        if (ImGui::TableNextColumn()) {
            ImGui::PushStyleColor(ImGuiCol_Text, row.kind == "missing" ? kLargerColor : Theme::Colors::PrefabText);
            table.text(row.there);
            ImGui::PopStyleColor();
        }
        if (ImGui::TableNextColumn()) table.text(row.what);
    }
    table.end();
}

void BuildReportWindow::drawAudioDetail(const std::string& asset) {
    const fs::path absolute = project->getAssetsPath() / FileUtils::pathFromUtf8(asset);
    if (audioFor != asset) {
        audioFor = asset;
        audioChannels = AudioImportRegistry::channelsOf(*project, absolute);
        std::string why;
        audioSettings = AudioImportSettings();
        audioSettingsRead = AudioImportSettings::load(absolute, audioSettings, why);
    }
    if (audioChannels.channels < 2 || !audioSettingsRead) return;
    static const char* const modes[] = {"Off", "On", "Auto"};
    char width[48] = "";
    if (audioChannels.sideMidDb) std::snprintf(width, sizeof(width), " \xC2\xB7 width %.1f dB", *audioChannels.sideMidDb);
    ImGui::SeparatorText("Audio");
    ImGui::TextWrapped("Channels: %s%s \xC2\xB7 Force To Mono: %s", audioChannels.channels == 2 ? "Stereo" : "Multichannel", width,
                modes[(int)audioSettings.forceToMono]);
    // Auto would fold this clip: a positional voice pans it whole and a WAV ships at half the bytes
    if (audioSettings.forceToMono == AudioImportSettings::ForceToMono::Off && audioChannels.autoPicksMono() &&
        ImGui::Button("Set Force To Mono: Auto")) {
        AudioImportSettings next = audioSettings;
        next.forceToMono = AudioImportSettings::ForceToMono::Auto;
        auto* command = new SetAssetMetaCmd(project, project->normalizeToProjectRelative(absolute), AudioImportSettings::metaKey, next.toYaml());
        command->setNoMerge();
        if (project->getProjectCommandHistory()->addCommand(command)) audioFor.clear();
    }
}

void BuildReportWindow::drawDetail() {
    if (selected.empty()) {
        textfit::wrappedDisabled("Select a file to see why it ships.");
        return;
    }
    responsive::pathText(selected.c_str());
    const BuildReportReferrers why = report.referencedBy(selected);
    if (!why.asset.empty() && BuildReport::categoryOf(why.file.empty() ? why.asset : why.file) == "audio") drawAudioDetail(why.asset);
    ImGui::SeparatorText("Referenced By");
    if (!report.reachability) {
        textfit::wrappedDisabled("This report has no Referenced By data: export again.");
        return;
    }
    if (why.reason == "engine") {
        textfit::wrappedDisabled("Part of the engine (the player and its libraries).");
    } else if (why.reason == "generated") {
        textfit::wrappedDisabled("Written by the export (the asset map, cook indexes, import tables...).");
    } else if (why.reason == "unreferenced") {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Unreferenced: %s.", BuildReport::unreferencedNote());
        ImGui::PopTextWrapPos();
    } else if (why.reason == "not_in_build" && why.chain.empty()) {
        ImGui::TextDisabled("Not in this build.");
    }
    for (size_t i = 0; i < why.chain.size(); i++) {
        const BuildReportStep& step = why.chain[i];
        ImGui::PushID((int)i);
        // what references the one above it
        const std::string arrow = i ? ICON_FA_ARROW_UP "  " : "";
        const bool root = step.kind == "root";
        const std::string label = root ? step.asset + "  (root)" : step.asset;
        bool cut = false;
        const float room = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(arrow.c_str()).x;
        if (ImGui::Selectable((arrow + FitTable::label(label, room, label, true, &cut)).c_str(), false,
                              static_cast<ImGuiSelectableFlags>(ImGuiSelectableFlags_NoPadWithHalfSpacing))) showAsset(step.asset);
        if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", label.c_str());
        if (!root && !step.field.empty()) {
            const auto reach = report.reachability->find(step.asset);
            const std::string via = reach == report.reachability->end() ? std::string() : reach->second.via;
            ImGui::Indent();
            textfit::wrappedDisabled((via + ": " + fieldTitle(step.field, step.object) + " (" + step.kind + ")").c_str());
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
}

void BuildReportWindow::show() {
    if (!windowOpen)
        return;
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(900, 620)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    drawToolbar();
    if (!error.empty()) {
        textfit::wrappedColored(kLargerColor, error.c_str());
        textfit::wrappedDisabled("Every export writes one next to what it builds.");
        ImGui::End();
        return;
    }
    if (file.empty()) {
        const int pressed = responsive::emptyState(ICON_FA_CHART_PIE, "No build report yet", "Every build writes one: what is in it, how big, and why. You can also open a build-report.json.",
                                                   {"Build Settings...", "Open Report..."});
        if (pressed == 0) {
            Backend::getApp().runMenuCommand(PlatformMenuCommand{static_cast<uint32_t>(AppMenuCommand::ExportProject), {}});
        } else if (pressed == 1) {
            const std::string picked = FileDialogs::openFileDialog(FileUtils::pathToUtf8(project->getProjectPath()));
            if (!picked.empty()) load(FileUtils::pathFromUtf8(picked));
        }
        ImGui::End();
        return;
    }
    drawCategories();
    ImGui::Separator();
    // the tables keep the window's width, Referenced By below them; beside them in a short wide window.
    // Both keep a few rows: the window scrolls when they do not fit
    const float bodyHeight = std::max(ImGui::GetContentRegionAvail().y, responsive::em(18.0f));
    ImGui::BeginChild("##build_report_body", ImVec2(0.0f, bodyHeight));
    const bool shortWindow = bodyHeight < responsive::em(20.0f);
    responsive::Split split("##build_report_panes", &filesShare, &shownPane, "Report", "Referenced By",
                            ImVec2(shortWindow ? responsive::em(24.0f) : FLT_MAX * 0.25f, responsive::em(8.0f)),
                            ImVec2(responsive::em(16.0f), responsive::em(9.0f)), 0.0f, ImGuiChildFlags_None, 0.6f);
    const std::string before = selected;
    if (split.beginFirst() && ImGui::BeginTabBar("##build_report_tab_bar", ImGuiTabBarFlags_FittingPolicyShrink)) {
        if (ImGui::BeginTabItem("Files")) {
            drawFilesTab();
            ImGui::EndTabItem();
        }
        if (comparing && ImGui::BeginTabItem("Changes")) {
            drawChangesTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Unreferenced")) {
            drawUnreferencedTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Left Out")) {
            drawLeftOutTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Budgets")) {
            drawBudgetsTab();
            ImGui::EndTabItem();
        }
        if (report.method != "source" && ImGui::BeginTabItem("Device")) {
            drawDeviceTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    split.endFirst();
    if (split.mode() == responsive::Panes::Tabs && selected != before) shownPane = 1;
    if (split.beginSecond()) drawDetail();
    split.endSecond();
    ImGui::EndChild();
    ImGui::End();
}
