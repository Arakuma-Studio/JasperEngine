// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/vcs/VcsHistoryWindow.h"

#include "Project.h"
#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"
#include "external/IconsFontAwesome6.h"
#include "vcs/VcsService.h"
#include "window/vcs/VcsUi.h"

#include "imgui.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <cctype>

namespace jasperengine::editor::vcs {

namespace fs = std::filesystem;

namespace {

    // "2026-12-22T23:02:23+00:00" -> "2026-12-22 23:02" (the tooltip has it whole)
    std::string shortDate(const std::string& iso) {
        return iso.size() >= 16 && iso[10] == 'T' ? iso.substr(0, 10) + " " + iso.substr(11, 5) : iso;
    }

    std::string shortRevision(const std::string& revision) {
        return revision.size() > 10 ? revision.substr(0, 10) : revision;
    }

    bool historyContains(const std::string& text, const char* part) {
        const std::string wanted(part);
        return std::search(text.begin(), text.end(), wanted.begin(), wanted.end(), [](unsigned char a, unsigned char b) {
            return std::tolower(a) == std::tolower(b);
        }) != text.end();
    }

}

VcsHistoryWindow::VcsHistoryWindow(VcsUi* ui): ui(ui) {
}

void VcsHistoryWindow::open(const fs::path& path) {
    windowOpen = true;
    ImGui::SetWindowFocus(VcsUi::HISTORY_WINDOW);
    if (path != file || !loaded) {
        file = path;
        entries.clear();
        exhausted = false;
        selected = -1;
        error.clear();
        // (an answer still on its way is for the old file: it is dropped, and must not hold this one)
        generation++;
        loading = false;
        load(false);
    }
}

void VcsHistoryWindow::load(bool more) {
    VcsService& service = ui->getProject()->getVcs();
    if (!service.active() || loading) return;
    std::optional<RepoPath> key;
    if (!file.empty()) {
        RepoPath path;
        if (!service.toKey(file, path)) {
            error = file.string() + " is not in the repository";
            return;
        }
        key = path;
    }
    loading = true;
    loaded = true;
    const uint64_t asked = generation;
    service.log(key, kPage, more ? static_cast<int>(entries.size()) : 0, [this, asked](const VcsResult& result, std::vector<VcsLogEntry> page) {
        if (asked != generation) return;
        loading = false;
        if (!result.ok) {
            error = result.message;
            return;
        }
        exhausted = page.size() < static_cast<size_t>(kPage);
        entries.insert(entries.end(), page.begin(), page.end());
    });
}

void VcsHistoryWindow::show() {
    if (!windowOpen) return;
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(720.0f, 420.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(VcsUi::HISTORY_WINDOW, &windowOpen)) {
        ImGui::End();
        return;
    }
    VcsService& service = ui->getProject()->getVcs();
    if (!service.active()) {
        ui->drawUnavailable();
        ImGui::End();
        return;
    }
    if (!loaded) load(false);
    responsive::Flow row;
    const std::string title = file.empty() ? "The project's history" : "History of " + file.filename().string();
    row.nextText(title.c_str());
    ImGui::AlignTextToFramePadding();
    textfit::text(title.c_str());
    if (!file.empty()) {
        row.nextButton("Show the Project's");
        if (ImGui::Button("Show the Project's")) open({});
    }
    row.nextButton(ICON_FA_ROTATE " Refresh");
    if (ImGui::Button(ICON_FA_ROTATE " Refresh")) {
        entries.clear();
        exhausted = false;
        generation++;
        loading = false;
        selected = -1;
        load(false);
    }
    const float searchWidth = row.fieldWidth(responsive::em(13.0f));
    row.next(searchWidth);
    ImGui::SetNextItemWidth(searchWidth);
    ImGui::InputTextWithHint("##history_search", ICON_FA_MAGNIFYING_GLASS " Search", search, sizeof(search));
    ImGui::SetItemTooltip("In the message, the author and the revision of the revisions read so far");
    if (!error.empty()) textfit::wrappedColored(ImVec4(0.9f, 0.35f, 0.3f, 1.0f), error.c_str());

    if (!loading && error.empty() && entries.empty()) {
        textfit::wrappedDisabled(file.empty() ? "No commit yet." : "No commit has this file yet.");
        ImGui::End();
        return;
    }
    // the selected revision's actions under the list
    const float footer = ImGui::GetFrameHeightWithSpacing() * (ImGui::GetContentRegionAvail().x < responsive::em(26.0f) ? 2.0f : 1.0f);
    FitTable table("##history_list", {{"Message", 12.0f, FitTable::MAIN}, {"Author", 8.0f, 10}, {"Date", 8.5f, 30}, {"Revision", 6.0f, 20}});
    size_t matches = 0;
    if (table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable,
                    ImVec2(0.0f, std::max(ImGui::GetContentRegionAvail().y - footer, responsive::em(4.0f))))) {
        for (size_t i = 0; i < entries.size(); i++) {
            const VcsLogEntry& entry = entries[i];
            if (search[0] && !historyContains(entry.message, search) && !historyContains(entry.author, search) && !historyContains(entry.revision, search)) continue;
            matches++;
            ImGui::PushID(static_cast<int>(i));
            table.nextRow([&entry](int column) {
                return column == 0 ? entry.message : column == 1 ? entry.author : column == 2 ? entry.date : entry.revision;
            });
            ImGui::TableNextColumn();
            bool cut = false;
            const std::string label = FitTable::label(entry.message, ImGui::GetContentRegionAvail().x, "revision", false, &cut);
            if (ImGui::Selectable(label.c_str(), selected == static_cast<int>(i), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                selected = static_cast<int>(i);
                if (!file.empty() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) compare(entry);
            }
            if (cut && !table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", entry.message.c_str());
            if (ImGui::BeginPopupContextItem("##revision_menu")) {
                if (!file.empty() && ImGui::MenuItem("Diff with Working Copy")) compare(entry);
                if (ImGui::MenuItem("Copy Revision")) ImGui::SetClipboardText(entry.revision.c_str());
                if (ImGui::MenuItem("Copy Message")) ImGui::SetClipboardText(entry.message.c_str());
                ImGui::EndPopup();
            }
            if (ImGui::TableNextColumn()) table.text(entry.author);
            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(shortDate(entry.date).c_str());
                if (!table.anyLeftOut() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", entry.date.c_str());
            }
            if (ImGui::TableNextColumn()) table.text(shortRevision(entry.revision));
            ImGui::PopID();
        }
        table.end();
    }
    responsive::Flow actions;
    const VcsLogEntry* chosen = selected >= 0 && selected < static_cast<int>(entries.size()) ? &entries[static_cast<size_t>(selected)] : nullptr;
    if (chosen && !file.empty()) {
        actions.nextButton("Diff with Working Copy");
        if (ImGui::Button("Diff with Working Copy")) compare(*chosen);
        ImGui::SetItemTooltip("What changed since this revision. Double-click a revision for the same");
    }
    if (!loading && !exhausted && !entries.empty()) {
        actions.nextButton("Load More");
        if (ImGui::Button("Load More")) load(true);
    }
    const std::string status = loading ? std::string("Reading the history...")
                                       : (search[0] ? std::to_string(matches) + " of " : std::string()) + std::to_string(entries.size()) + " revision(s)";
    actions.nextText(status.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", status.c_str());
    ImGui::End();
}

void VcsHistoryWindow::compare(const VcsLogEntry& entry) {
    Project* project = ui->getProject();
    if (file.extension() == ".scene" || file.extension() == ".prefab") {
        // the Scene Diff with this revision as the baseline, while the scene is open
        for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
            fs::path path = sceneProject->filepath;
            if (const PrefabStage* stage = project->prefabs().getPrefabStage(sceneProject->id)) path = stage->assetPath;
            if (path.empty()) continue;
            if (path.is_relative()) path = project->getProjectPath() / path;
            if (path.lexically_normal() == file.lexically_normal() && sceneProject->scene) {
                ui->openSceneDiff(sceneProject->id, entry.revision);
                return;
            }
        }
    }
    ui->openTextDiff(file, entry.revision);
}

}
