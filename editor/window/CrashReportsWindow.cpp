// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "CrashReportsWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"
#include "external/IconsFontAwesome6.h"
#include "Theme.h"

#include "AppSettings.h"
#include "Backend.h"
#include "Project.h"
#include "io/AtomicFile.h"
#include "texture/Texture.h"
#include "util/EditorDiagnostics.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "window/dialog/EditorSettingsWindow.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <fstream>
#include <iterator>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    const char* const kCrashReportKinds[] = {"crash", "hang", "abnormal_exit", "user", "anr"};
    const char* const kCrashReportKindLabels[] = {"Crash", "Hang", "Abnormal Exit", "User", "ANR"};

    const char* crashKindLabel(const std::string& kind) {
        for (size_t i = 0; i < 5; i++) {
            if (kind == kCrashReportKinds[i]) return kCrashReportKindLabels[i];
        }
        return kind.c_str();
    }

    // "2026-11-05T13:05:00Z" -> "2026-11-05 13:05" (the row's tooltip has it whole)
    std::string crashShortTime(const std::string& iso) {
        return iso.size() >= 16 && iso[10] == 'T' ? iso.substr(0, 10) + " " + iso.substr(11, 5) : iso;
    }

    std::string crashCountList(const std::map<std::string, size_t>& counts) {
        std::string out;
        for (const auto& [name, count] : counts) out += (out.empty() ? "" : ", ") + name + " (" + std::to_string(count) + ")";
        return out;
    }

    bool crashRowMatches(const std::string& text, const std::string& needle) {
        if (needle.empty()) return true;
        auto lower = [](std::string s) {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        };
        return lower(text).find(lower(needle)) != std::string::npos;
    }

    // what the Report tab shows: crash.txt, the newest hang report, user.txt, anr.txt, or the session marker
    fs::path crashPrimaryFile(const diag::crash::ReportInfo& report) {
        if (report.kind == "user") return report.folder / "user.txt";
        return EditorDiagnostics::primaryFile(report);
    }

}

CrashReportsWindow::CrashReportsWindow(Project* project): project(project) {}

void CrashReportsWindow::setOpen(bool openWindow) {
    windowOpen = openWindow;
    if (openWindow) {
        focusRequested = true;
        if (!loaded) {
            loadLocations();
            refresh();
        }
    }
}

void CrashReportsWindow::loadLocations() {
    const CrashReportsLocations locations = AppSettings::getCrashReportsLocations(project->getProjectPath() / "project.yaml");
    folder = locations.folder;
    symbols = locations.symbols;
}

void CrashReportsWindow::saveLocations() {
    AppSettings::setCrashReportsLocations(project->getProjectPath() / "project.yaml", CrashReportsLocations{folder, symbols});
}

void CrashReportsWindow::refresh() {
    loaded = true;
    error.clear();
    fileTexts.clear();
    shownFolder = folder.empty() ? diag::crash::reportsDirectory() : folder;
    reports = diag::crash::listReportsIn(shownFolder);
    // a game's crash root as pulled from a device holds reports/
    if (reports.empty() && !folder.empty()) {
        std::vector<diag::crash::ReportInfo> inner = diag::crash::listReportsIn(folder / "reports");
        if (!inner.empty()) {
            shownFolder = folder / "reports";
            reports = std::move(inner);
        }
    }
    if (reports.empty() && !folder.empty()) error = "No report folder at " + FileUtils::pathToUtf8(folder) + ": open a reports root (it holds <yyyymmddThhmmssZ>-<pid> folders).";
    signatures.clear();
    for (const diag::crash::ReportInfo& report : reports) signatures[report.id] = crashgroups::signatureOf(report);
    groups = crashgroups::group(reports);
    if (!selectedReport()) {
        selectedId.clear();
        selectedKey.clear();
    }
}

const diag::crash::ReportInfo* CrashReportsWindow::selectedReport() const {
    for (const diag::crash::ReportInfo& report : reports) {
        if (report.id == selectedId) return &report;
    }
    return nullptr;
}

std::vector<CrashReportsWindow::Row> CrashReportsWindow::rows() const {
    std::vector<Row> out;
    auto kindShownFor = [&](const std::string& kind) {
        for (size_t i = 0; i < 5; i++) {
            if (kind == kCrashReportKinds[i]) return kindShown[i];
        }
        return true;
    };
    std::map<int64_t, std::string> isoOf;
    for (const diag::crash::ReportInfo& report : reports) isoOf[report.timeUnix] = report.time;
    if (groupSimilar) {
        for (const crashgroups::Group& g : groups) {
            if (!kindShownFor(g.kind)) continue;
            Row row;
            row.kind = crashKindLabel(g.kind);
            row.text = g.signature;
            row.versions = crashCountList(g.versions);
            row.platforms = crashCountList(g.platforms);
            row.count = g.count;
            row.firstSeen = isoOf[g.firstSeen];
            row.lastSeen = isoOf[g.lastSeen];
            size_t handled = 0;
            for (const diag::crash::ReportInfo& report : reports) {
                if (report.handled && std::find(g.reportIds.begin(), g.reportIds.end(), report.id) != g.reportIds.end()) handled++;
            }
            row.handled = handled == 0 ? "No" : handled == g.count ? "Yes" : std::to_string(handled) + " of " + std::to_string(g.count);
            row.reportId = g.reportIds.empty() ? std::string() : g.reportIds.front();
            row.key = "group " + g.signature;
            if (crashRowMatches(row.text + " " + row.versions + " " + row.platforms + " " + row.kind, search)) out.push_back(std::move(row));
        }
        return out;
    }
    for (const diag::crash::ReportInfo& report : reports) {
        if (!kindShownFor(report.kind)) continue;
        const auto signature = signatures.find(report.id);
        Row row;
        row.kind = crashKindLabel(report.kind);
        row.text = report.reason;
        row.versions = report.version;
        row.platforms = signature == signatures.end() ? std::string() : signature->second.platform;
        row.firstSeen = row.lastSeen = report.time;
        row.handled = report.handled ? "Yes" : "No";
        row.reportId = report.id;
        row.key = report.id;
        if (crashRowMatches(report.id + " " + row.text + " " + row.versions + " " + row.platforms + " " + row.kind, search)) out.push_back(std::move(row));
    }
    return out;
}

void CrashReportsWindow::select(const Row& row) {
    selectedKey = row.key;
    if (selectedId != row.reportId) fileTexts.clear();
    selectedId = row.reportId;
}

const std::string& CrashReportsWindow::fileText(const std::string& name) {
    auto it = fileTexts.find(name);
    if (it != fileTexts.end()) return it->second;
    std::string text;
    if (const diag::crash::ReportInfo* report = selectedReport()) {
        const fs::path file = name == "Report" ? crashPrimaryFile(*report) : report->folder / name;
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) {
            std::ifstream in(file, std::ios::binary);
            text.resize(256 << 10);
            in.read(text.data(), static_cast<std::streamsize>(text.size()));
            text.resize(static_cast<size_t>(in.gcount()));
        }
    }
    return fileTexts.emplace(name, std::move(text)).first->second;
}

std::vector<std::string> CrashReportsWindow::unhandledSelection() const {
    std::vector<std::string> ids;
    if (selectedId.empty()) return ids;
    std::vector<std::string> wanted = {selectedId};
    // a group's row stands for every report in it
    if (groupSimilar) {
        for (const crashgroups::Group& g : groups) {
            if ("group " + g.signature == selectedKey) wanted = g.reportIds;
        }
    }
    for (const diag::crash::ReportInfo& report : reports) {
        if (!report.handled && std::find(wanted.begin(), wanted.end(), report.id) != wanted.end()) ids.push_back(report.id);
    }
    return ids;
}

void CrashReportsWindow::markHandled() {
    const std::vector<std::string> ids = unhandledSelection();
    for (diag::crash::ReportInfo& report : reports) {
        if (std::find(ids.begin(), ids.end(), report.id) == ids.end()) continue;
        bool written = false;
        if (folder.empty()) {
            // the editor's own: the notice's Dismiss (it closes the notice when it is about this report)
            written = EditorDiagnostics::dismiss(report.id);
        } else {
            io::AtomicWriteOptions options;
            options.durability = io::Durability::Cache;
            written = io::writeFileAtomic(report.folder / "handled", std::string_view(), options).ok();
        }
        if (!written) {
            error = "Could not write " + FileUtils::pathToUtf8(report.folder / "handled") + ".";
            return;
        }
        report.handled = true;
    }
}

std::string CrashReportsWindow::symbolicateCommand() const {
    const diag::crash::ReportInfo* report = selectedReport();
    // a group: every report folder beside it; one report: its own folder
    const fs::path target = groupSimilar || !report ? shownFolder : report->folder;
    std::string command = "python3 -I tools/crash/symbolicate.py --group \"" + FileUtils::pathToUtf8(target) + "\"";
    command += symbols.empty() ? std::string(" --symbols <symbols folder>") : " --symbols \"" + FileUtils::pathToUtf8(symbols) + "\"";
    return command;
}

void CrashReportsWindow::drawToolbar() {
    responsive::Flow row;
    row.nextText("Folder");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Folder");
    const std::string preview = folder.empty() ? std::string("Editor Reports") : FileUtils::pathToUtf8(folder);
    const float folderWidth = row.fieldWidth(responsive::em(folder.empty() ? 9.0f : 16.0f));
    row.next(folderWidth);
    ImGui::SetNextItemWidth(folderWidth);
    const float previewRoom = folderWidth - ImGui::GetFrameHeight() - 2.0f * ImGui::GetStyle().FramePadding.x;
    if (ImGui::BeginCombo("##crash_reports_folder", responsive::middle(preview, previewRoom).c_str())) {
        if (ImGui::Selectable("Editor Reports", folder.empty()) && !folder.empty()) {
            folder.clear();
            saveLocations();
            refresh();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", FileUtils::pathToUtf8(shownFolder).c_str());
    row.nextButton("Open Folder...");
    if (ImGui::Button("Open Folder...")) pickFolder();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("A game's reports root pulled from a device (it holds <yyyymmddThhmmssZ>-<pid> folders)");
    row.nextCheckbox("Group Similar");
    ImGui::Checkbox("Group Similar", &groupSimilar);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("One row per signature: the kind, the signal and the first 3 frames of the game");
    // the button says when some are left out
    const bool someHidden = std::find(std::begin(kindShown), std::end(kindShown), false) != std::end(kindShown);
    const char* kinds = someHidden ? ICON_FA_FILTER " Kinds" : "Kinds";
    row.nextButton(kinds);
    if (ImGui::Button(kinds)) ImGui::OpenPopup("##crash_reports_kinds");
    ImGui::SetItemTooltip(someHidden ? "The kinds of report listed: some are left out" : "The kinds of report listed");
    if (ImGui::BeginPopup("##crash_reports_kinds")) {
        for (size_t i = 0; i < 5; i++) ImGui::Checkbox(kCrashReportKindLabels[i], &kindShown[i]);
        ImGui::EndPopup();
    }
    const float refreshWidth = textfit::buttonWidth("Refresh") + ImGui::GetStyle().ItemSpacing.x;
    row.next(responsive::em(8.0f) + refreshWidth);
    ImGui::SetNextItemWidth(std::max(responsive::em(3.0f), std::min(ImGui::GetContentRegionAvail().x - refreshWidth, responsive::em(24.0f))));
    ImGui::InputTextWithHint("##crash_reports_search", ICON_FA_MAGNIFYING_GLASS " Search", search, sizeof(search));
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) refresh();
}

void CrashReportsWindow::pickFolder() {
    const std::string picked = FileDialogs::openFileDialog(FileUtils::pathToUtf8(folder.empty() ? shownFolder : folder), FILE_DIALOG_ALL, true);
    if (picked.empty()) return;
    folder = FileUtils::pathFromUtf8(picked);
    saveLocations();
    selectedId.clear();
    selectedKey.clear();
    refresh();
}

void CrashReportsWindow::drawTable(const std::vector<Row>& shown) {
    if (shown.empty()) {
        textfit::wrappedDisabled("No report matches the search and the kinds.");
        return;
    }
    // a group's count says how much it hurts; one report's is always 1
    FitTable table("##crash_reports_list", {{"Kind", 6.5f, 70},
                                            {groupSimilar ? "Signature" : "Reason", 12.0f, FitTable::MAIN},
                                            {"Version", 7.0f, 40},
                                            {"Platform", 7.0f, 20},
                                            {"Count", 3.0f, groupSimilar ? 60 : 5},
                                            {"First Seen", 8.5f, 10},
                                            {"Last Seen", 8.5f, 50},
                                            {"Handled", 4.5f, 30}});
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) return;
    for (const Row& row : shown) {
        table.nextRow([&](int column) -> std::string {
            switch (column) {
                case 0: return row.kind;
                case 2: return row.versions;
                case 3: return row.platforms;
                case 4: return groupSimilar ? std::to_string(row.count) : std::string();
                case 5: return row.firstSeen;
                case 6: return row.lastSeen;
                case 7: return row.handled;
                default: return row.text;
            }
        });
        // the row's click, in the first column there is
        const std::string id = "row_" + row.key;
        const bool kind = ImGui::TableNextColumn();
        if (kind && ImGui::Selectable((row.kind + "##" + id).c_str(), row.key == selectedKey, ImGuiSelectableFlags_SpanAllColumns)) select(row);
        ImGui::TableNextColumn();
        if (!kind) {
            if (ImGui::Selectable(FitTable::label(row.text, ImGui::GetContentRegionAvail().x, id).c_str(), row.key == selectedKey, ImGuiSelectableFlags_SpanAllColumns)) select(row);
        } else {
            table.text(row.text);
        }
        if (ImGui::TableNextColumn()) table.text(row.versions);
        if (ImGui::TableNextColumn()) table.text(row.platforms);
        if (ImGui::TableNextColumn()) ImGui::Text("%zu", row.count);
        for (const std::string& time : {row.firstSeen, row.lastSeen}) {
            if (!ImGui::TableNextColumn()) continue;
            ImGui::TextUnformatted(crashShortTime(time).c_str());
            if (!table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", time.c_str());
        }
        if (ImGui::TableNextColumn()) ImGui::TextUnformatted(row.handled.c_str());
    }
    table.end();
}

void CrashReportsWindow::drawActions() {
    const diag::crash::ReportInfo* report = selectedReport();
    // always there, greyed out until a report is selected: one sees what a report offers
    const char* none = reports.empty() ? "There is no report" : "Select a report first";
    responsive::Flow row;
    ImGui::BeginDisabled(!report);
    row.nextButton("Show in Folder");
    if (ImGui::Button("Show in Folder") && report) EditorSettingsWindow::openInFileManager(report->folder);
    row.nextButton("Copy Path");
    if (ImGui::Button("Copy Path") && report) ImGui::SetClipboardText(FileUtils::pathToUtf8(report->folder).c_str());
    row.nextButton("Mark Handled");
    const bool handled = report && unhandledSelection().empty();
    ImGui::BeginDisabled(handled);
    if (ImGui::Button("Mark Handled")) markHandled();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", !report ? none : handled ? "Handled already" : "Writes `handled` in the report's folder: it is not offered again");
    row.nextButton("Copy Symbolicate Command");
    if (ImGui::Button("Copy Symbolicate Command")) ImGui::SetClipboardText(symbolicateCommand().c_str());
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", report ? "tools/crash/symbolicate.py --group names the frames from your build's symbols" : none);
    }
    row.nextButton("Symbols Folder...");
    if (ImGui::Button("Symbols Folder...")) {
        const std::string picked = FileDialogs::openFileDialog(FileUtils::pathToUtf8(symbols), FILE_DIALOG_ALL, true);
        if (!picked.empty()) {
            symbols = FileUtils::pathFromUtf8(picked);
            saveLocations();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", symbols.empty() ? "The symbols Copy Symbolicate Command names: a release's symbols/ folder"
                                                : FileUtils::pathToUtf8(symbols).c_str());
    }
}

void CrashReportsWindow::drawDetail() {
    drawActions();
    const diag::crash::ReportInfo* report = selectedReport();
    if (!report) {
        textfit::wrappedDisabled("Select a report to read it.");
        return;
    }
    if (!ImGui::BeginTabBar("##crash_reports_tabs")) return;
    struct Tab { const char* label; const char* file; };
    const Tab tabs[] = {{"Report", "Report"}, {"Journal", "journal.txt"}, {"Log Tail", "log-tail.txt"}, {"Device", "device.json"}};
    for (const Tab& tab : tabs) {
        if (!ImGui::BeginTabItem(tab.label)) continue;
        const std::string& text = fileText(tab.file);
        if (ImGui::BeginChild("##crash_report_text", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
            if (text.empty()) ImGui::TextWrapped("This report has no %s.", tab.file == std::string("Report") ? "report file" : tab.file);
            else ImGui::TextUnformatted(text.data(), text.data() + text.size());
        }
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Screenshot")) {
        const fs::path file = report->folder / "screenshot.jpg";
        SheetPreviewTextures::Image* image = screenshots.get(project, FileUtils::pathToUtf8(file));
        TextureRender* render = image ? image->texture.getRender() : nullptr;
        if (render && render->isCreated()) {
            // fit, keeping the aspect
            const ImVec2 room = ImGui::GetContentRegionAvail();
            const float scale = std::min(std::max(room.x, 1.0f) / static_cast<float>(image->width), room.y / static_cast<float>(image->height));
            const ImVec2 size(std::max(1.0f, image->width * scale), std::max(1.0f, image->height * scale));
            if (ImGui::ImageButton("##crash_report_screenshot", ImTextureRef(Backend::getImGuiTexture(render)), size)) {
                EditorSettingsWindow::openInFileManager(file);
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open %s", FileUtils::pathToUtf8(file).c_str());
        } else {
            ImGui::TextDisabled("This report has no screenshot.jpg.");
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void CrashReportsWindow::show() {
    if (!windowOpen) return;
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(980, 620)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(WINDOW_NAME, &windowOpen)) {
        ImGui::End();
        return;
    }
    if (!loaded) {
        loadLocations();
        refresh();
    }
    drawToolbar();
    if (!error.empty()) textfit::wrappedColored(Theme::Colors::WarningText, error.c_str());
    const std::vector<Row> shown = rows();
    if (reports.empty()) {
        drawActions();
        const std::string where = "The editor and the games it plays write one here when they crash or hang: " + FileUtils::pathToUtf8(shownFolder) +
                                  ". A game's own reports can be read from a folder.";
        if (error.empty() && responsive::emptyState(ICON_FA_CIRCLE_CHECK, "No crash reports", where.c_str(), {"Open Reports Folder..."}) == 0) pickFolder();
        ImGui::End();
        return;
    }
    // the list over the report; beside it in a window too short for both
    const bool shortWindow = ImGui::GetContentRegionAvail().y < responsive::em(18.0f);
    responsive::Split split("##crash_reports_panes", &listShare, &shownPane, "Reports", "Selected Report",
                            ImVec2(shortWindow ? responsive::em(20.0f) : FLT_MAX * 0.25f, responsive::em(6.0f)),
                            ImVec2(responsive::em(24.0f), responsive::em(10.0f)), 0.0f, ImGuiChildFlags_None, 0.42f);
    const std::string before = selectedKey;
    if (split.beginFirst()) drawTable(shown);
    split.endFirst();
    if (split.mode() == responsive::Panes::Tabs && selectedKey != before) shownPane = 1;
    if (split.beginSecond()) drawDetail();
    split.endSecond();
    ImGui::End();
}
