// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/vcs/VcsCommitWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/widget/FitTable.h"

#include "AppSettings.h"
#include "Out.h"
#include "Project.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "vcs/VcsService.h"
#include "window/vcs/VcsOverlay.h"
#include "window/vcs/VcsUi.h"

#include "imgui.h"
#include "util/AssetDatabase.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstring>

namespace jasperengine::editor::vcs {

namespace fs = std::filesystem;

namespace {

    std::string lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    std::string stateText(const VcsChange& change) {
        if (change.conflict) return "Conflicted";
        if (change.copied) return "Copied";
        if (change.newFile()) return change.index == FileState::Added || change.worktree == FileState::Added ? "Added" : "Untracked";
        if (change.deleted()) return "Deleted";
        if (change.renamed()) return "Renamed";
        return "Modified";
    }

    bool isDocument(const RepoPath& key) {
        const std::string_view path = key;
        return path.size() > 6 && (path.substr(path.size() - 6) == ".scene" || (path.size() > 7 && path.substr(path.size() - 7) == ".prefab"));
    }

}

VcsCommitWindow::VcsCommitWindow(VcsUi* ui): ui(ui) {
}

void VcsCommitWindow::open(const std::vector<fs::path>& preselect) {
    windowOpen = true;
    ImGui::SetWindowFocus(VcsUi::COMMIT_WINDOW);
    preselected.clear();
    unchecked.clear();
    const VcsService& service = ui->getProject()->getVcs();
    for (const fs::path& file : preselect) {
        RepoPath key;
        if (service.toKey(file, key)) preselected.insert(key);
    }
    rowsVersion = ~uint64_t(0);
}

void VcsCommitWindow::rebuildRows() {
    const VcsService& service = ui->getProject()->getVcs();
    rows.clear();
    const SnapshotPtr& snapshot = service.snapshot();
    if (!snapshot) return;
    const auto [begin, end] = snapshot->range(service.projectKey());
    for (const VcsChange* change = begin; change != end; ++change) {
        if (!change->changed()) continue;
        // a .meta whose asset changed too is part of the asset's row (R8)
        const std::string_view asset = metaAssetOf(change->path);
        if (!asset.empty()) {
            const VcsChange* owner = snapshot->find(asset);
            if (owner && owner->changed()) continue;
        }
        Row row;
        row.key = change->path;
        row.state = stateText(*change);
        row.document = isDocument(change->path);
        const VcsChange* meta = snapshot->find(metaOf(change->path));
        if (meta && meta->changed()) row.meta = meta->path;
        rows.push_back(std::move(row));
    }
    // open(preselect): what it names is checked, the rest left out
    if (!preselected.empty()) {
        for (const Row& row : rows) {
            const bool chosen = std::any_of(preselected.begin(), preselected.end(),
                                            [&row](const RepoPath& key) { return pathKeyIsWithin(row.key, key); });
            if (!chosen) unchecked.insert(row.key);
        }
        preselected.clear();
    }
    rowsVersion = service.snapshotVersion();
}

void VcsCommitWindow::show() {
    if (!windowOpen) return;
    Project* project = ui->getProject();
    VcsService& service = project->getVcs();
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(620.0f, 520.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(VcsUi::COMMIT_WINDOW, &windowOpen)) {
        ImGui::End();
        return;
    }
    if (!service.active()) {
        ui->drawUnavailable();
        ImGui::End();
        return;
    }
    if (rowsVersion != service.snapshotVersion()) rebuildRows();

    // the changes over the message; beside it in a window too short for both. The message box and
    // Commit keep their room at any height: the list is what gets short
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const bool shortWindow = room.y < responsive::em(20.0f);
    responsive::Split split("##commit_panes", &listShare, &shownPane, "Changes", "Message",
                            ImVec2(shortWindow ? responsive::em(18.0f) : FLT_MAX * 0.25f, responsive::em(4.5f)),
                            ImVec2(responsive::em(17.0f), responsive::em(6.5f)), 0.0f, ImGuiChildFlags_None, 0.62f);
    size_t checkedCount = 0;
    for (const Row& row : rows) checkedCount += unchecked.count(row.key) ? 0 : 1;
    if (split.beginFirst()) drawChanges(checkedCount);
    split.endFirst();
    if (split.beginSecond()) drawMessage(checkedCount);
    split.endSecond();
    ImGui::End();
}

void VcsCommitWindow::drawChanges(size_t checkedCount) {
    VcsService& service = ui->getProject()->getVcs();
    if (rows.empty()) {
        textfit::wrappedDisabled("Nothing changed since the last commit.");
        return;
    }
    // the filter, All and None, the count: on one row while they fit, the list below
    const std::string count = std::to_string(checkedCount) + " of " + std::to_string(rows.size()) + " selected";
    responsive::Flow tools;
    const float buttons = textfit::buttonWidth("All") + textfit::buttonWidth("None") + ImGui::CalcTextSize(count.c_str()).x + 3.0f * ImGui::GetStyle().ItemSpacing.x;
    const float filterWidth = std::max(responsive::em(5.0f), std::min(ImGui::GetContentRegionAvail().x - buttons, responsive::em(24.0f)));
    tools.next(filterWidth);
    ImGui::SetNextItemWidth(filterWidth);
    ImGui::InputTextWithHint("##commit_filter", ICON_FA_MAGNIFYING_GLASS "  Filter", filter, sizeof(filter));
    tools.nextButton("All");
    if (ImGui::Button("All")) unchecked.clear();
    ImGui::SetItemTooltip("Commit every change");
    tools.nextButton("None");
    if (ImGui::Button("None")) {
        for (const Row& row : rows) unchecked.insert(row.key);
    }
    tools.nextText(count.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", count.c_str());

    const std::string needle = lower(filter);
    FitTable table("##commit_list", {{"##check", 1.5f, FitTable::KEEP, ImGuiTableColumnFlags_NoResize | ImGuiTableColumnFlags_NoHide}, {"Path", 11.0f, FitTable::MAIN}, {"Status", 5.5f, 10}});
    if (!table.begin(ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) return;
    for (const Row& row : rows) {
        const bool checked = !unchecked.count(row.key);
        if (!needle.empty() && lower(row.key).find(needle) == std::string::npos) continue;
        const std::vector<fs::path> file = {service.toAbsolute(row.key)};
        ImGui::PushID(row.key.c_str());
        table.nextRow(nullptr);
        ImGui::TableNextColumn();
        bool value = checked;
        if (ImGui::Checkbox("##checked", &value)) {
            if (value) unchecked.erase(row.key);
            else unchecked.insert(row.key);
        }
        ImGui::TableNextColumn();
        const VcsChange* change = service.findKey(row.key);
        if (change) {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const float badge = ImGui::GetFontSize() * 0.85f;
            const bool locked = change->lock == LockState::LockedByMe || change->lock == LockState::LockedByOther;
            drawBadges(ImGui::GetWindowDrawList(), pos, badge, badgeOf(*change), change->lock);
            ImGui::Dummy(ImVec2(badgeWidth(badge) * (locked ? 2.0f : 1.0f), ImGui::GetFontSize()));
            ImGui::SameLine();
        }
        // (its .meta goes with it: said while there is room for it)
        const char* withMeta = "  (+ .meta)";
        const bool saysMeta = !row.meta.empty() && ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize(withMeta).x + responsive::em(7.0f);
        const std::string suffix = saysMeta ? withMeta : "";
        const float pathRoom = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(suffix.c_str()).x;
        bool cut = false;
        const std::string label = responsive::middle(row.key, pathRoom, &cut) + suffix + "##path";
        if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns) &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            ui->run(VcsAction::DiffAgainstBaseline, file);
        }
        if (change) {
            ImGui::SetItemTooltip("%s%s%s\nDouble-click: %s", cut ? row.key.c_str() : "", cut ? "\n" : "", tooltipOf(*change).c_str(),
                                  row.document ? "Scene Diff" : "text diff");
        }
        if (ImGui::BeginPopupContextItem("##commit_row")) {
            struct Item { VcsAction action; const char* label; };
            for (const Item& item : {Item{VcsAction::DiffAgainstBaseline, "Diff Against Baseline"}, Item{VcsAction::ShowHistory, "Show History"},
                                     Item{VcsAction::Revert, "Revert..."}}) {
                std::string why;
                const bool enabled = ui->canRun(item.action, file, &why);
                if (item.action == VcsAction::Revert) ImGui::Separator();
                if (ImGui::MenuItem(item.label, nullptr, false, enabled)) ui->run(item.action, file);
                if (!enabled && !why.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why.c_str());
            }
            if (ImGui::MenuItem("Copy Path")) ImGui::SetClipboardText(row.key.c_str());
            ImGui::EndPopup();
        }
        if (ImGui::TableNextColumn()) ImGui::TextUnformatted(row.state.c_str());
        ImGui::PopID();
    }
    table.end();
}

void VcsCommitWindow::drawMessage(size_t checkedCount) {
    Project* project = ui->getProject();
    VcsService& service = project->getVcs();
    std::vector<uint32_t> dirtyDocuments;
    const ImGuiStyle& style = ImGui::GetStyle();

    // ---- the last commit's result, a few lines of it at most (a hook can say a lot)
    if (!output.empty()) {
        const float width = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - style.ItemSpacing.x;
        const float height = std::min(ImGui::CalcTextSize(output.c_str(), nullptr, false, width).y, ImGui::GetTextLineHeight() * 4.0f);
        if (ImGui::GetContentRegionAvail().y - height > responsive::em(6.5f)) {
            if (ImGui::SmallButton(ICON_FA_XMARK "##commit_output")) output.clear();
            ImGui::SetItemTooltip("Dismiss");
            ImGui::SameLine();
            ImGui::BeginChild("##commit_result", ImVec2(0.0f, height));
            if (outputError) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Deleted)));
            ImGui::TextWrapped("%s", output.c_str());
            if (outputError) ImGui::PopStyleColor();
            ImGui::EndChild();
        }
    }

    // ---- the message: it takes what the rows under it leave
    const std::string text = message;
    const size_t firstLine = std::min(text.find('\n'), text.size());
    std::string note = "A first line of at most 72 characters, then a blank line and the details";
    if (firstLine > 72) note = "The first line has " + std::to_string(firstLine) + " characters: keep it within 72";
    else if (outputError && !output.empty()) note = textfit::line(output, ImGui::GetContentRegionAvail().x * 2.0f);
    const float noteHeight = ImGui::CalcTextSize(note.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x).y + style.ItemSpacing.y;
    const float commitWidth = textfit::buttonWidth(ICON_FA_CODE_COMMIT "  Commit");
    const float pushWidth = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Commit and Push").x;
    const bool pushBeside = commitWidth + style.ItemSpacing.x + pushWidth <= ImGui::GetContentRegionAvail().x;
    const float commitRows = ImGui::GetFrameHeightWithSpacing() * (service.caps().push && !pushBeside ? 2.0f : 1.0f) +
                             (service.busy() ? ImGui::GetFrameHeightWithSpacing() : 0.0f);
    const float least = ImGui::GetTextLineHeight() * 2.0f + style.FramePadding.y * 2.0f;
    float boxHeight = ImGui::GetContentRegionAvail().y - commitRows - style.ItemSpacing.y;
    // the hint goes in a short window (the 72 characters warning too: the box's room is worth more)
    const bool noteShown = boxHeight - noteHeight - ImGui::GetTextLineHeightWithSpacing() >= least;
    if (noteShown) {
        boxHeight -= noteHeight + ImGui::GetTextLineHeightWithSpacing();
        ImGui::TextUnformatted("Message");
    }
    ImGui::InputTextMultiline("##commit_message", message, sizeof(message), ImVec2(-FLT_MIN, std::max(boxHeight, least)));
    if (noteShown) {
        if (firstLine > 72) textfit::wrappedColored(ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Modified)), note.c_str());
        else textfit::wrappedDisabled(note.c_str());
    }

    // ---- commit
    for (const Row& row : rows) {
        if (unchecked.count(row.key) || !row.document) continue;
        const fs::path file = service.toAbsolute(row.key);
        for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
            fs::path document = sceneProject->filepath;
            if (const PrefabStage* stage = project->prefabs().getPrefabStage(sceneProject->id)) document = stage->assetPath;
            if (document.empty()) continue;
            if (document.is_relative()) document = project->getProjectPath() / document;
            if (sceneProject->isModified && document.lexically_normal() == file.lexically_normal()) dirtyDocuments.push_back(sceneProject->id);
        }
    }
    const bool blank = text.find_first_not_of(" \t\r\n") == std::string::npos;
    std::string why;
    if (blank) why = "Write a message first";
    else if (checkedCount == 0) why = "Select the files to commit";
    else if (service.busy()) why = "Busy: " + service.busyLabel();
    ImGui::BeginDisabled(!why.empty());
    if (ImGui::Button(ICON_FA_CODE_COMMIT "  Commit")) {
        if (dirtyDocuments.empty()) {
            commit(false);
        } else {
            ui->ask("Save and Commit", "Some selected scenes have unsaved changes: they are saved before the commit.",
                    {{"Save and Commit", [this]() { commit(true); }}, {"Cancel", nullptr}});
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", why.empty() ? ("Commit " + std::to_string(checkedCount) + (checkedCount == 1 ? " file" : " files")).c_str() : why.c_str());
    }
    if (service.caps().push) {
        if (pushBeside) ImGui::SameLine();
        VersionControlSettings settings = AppSettings::getVersionControlSettings();
        bool push = settings.commitAndPush;
        if (ImGui::Checkbox("Commit and Push", &push)) {
            settings.commitAndPush = push;
            AppSettings::setVersionControlSettings(settings);
        }
        ImGui::SetItemTooltip("Commit also pushes to the branch's upstream");
    }
    if (service.busy()) {
        if (ImGui::SmallButton("Cancel")) service.cancelRunning();
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        textfit::text(service.busyLabel().c_str());
        ImGui::PopStyleColor();
    }
}

void VcsCommitWindow::commit(bool saveFirst) {
    Project* project = ui->getProject();
    // a meta deleted alone is written back first: the commit does not record its deletion
    project->getAssetDatabase().writeMissingMetas();
    // and a file that arrived a moment ago is committed with its GUID
    for (const std::string& file : project->settleAssetIdentities(std::chrono::seconds(3))) {
        Out::warning("%s is still being written by another program: the commit may record it without its GUIDs", file.c_str());
    }
    VcsService& service = project->getVcs();
    std::vector<RepoPath> keys;
    for (const Row& row : rows) {
        if (unchecked.count(row.key)) continue;
        keys.push_back(row.key);
        if (!row.meta.empty()) keys.push_back(row.meta);
    }
    if (saveFirst) {
        for (const Row& row : rows) {
            if (unchecked.count(row.key) || !row.document) continue;
            const fs::path file = service.toAbsolute(row.key);
            for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
                fs::path document = sceneProject->filepath;
                const bool stage = project->prefabs().getPrefabStage(sceneProject->id) != nullptr;
                if (stage) document = project->prefabs().getPrefabStage(sceneProject->id)->assetPath;
                if (document.empty() || !sceneProject->isModified) continue;
                if (document.is_relative()) document = project->getProjectPath() / document;
                if (document.lexically_normal() != file.lexically_normal()) continue;
                std::string error;
                const bool saved = stage ? project->prefabs().savePrefabStage(sceneProject->id) : project->saveSceneNow(sceneProject->id, {}, &error);
                if (!saved) {
                    output = "Not committed: " + sceneProject->name + " could not be saved" + (error.empty() ? std::string() : ": " + error);
                    outputError = true;
                    return;
                }
            }
        }
    }
    const bool push = service.caps().push && AppSettings::getVersionControlSettings().commitAndPush;
    output = "Committing...";
    outputError = false;
    service.commit(keys, message, push, [this](const VcsResult& result, const std::string& revision) {
        outputError = !result.ok;
        if (result.ok) {
            output = "Committed " + revision + (result.message.empty() ? std::string() : "\n" + result.message);
            message[0] = '\0';
            Out::info("Committed %s", revision.c_str());
        } else {
            output = "Commit failed: " + result.message;
            Out::error("Commit failed: %s", result.message.c_str());
        }
    });
}

}
