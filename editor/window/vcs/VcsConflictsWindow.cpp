// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/vcs/VcsConflictsWindow.h"

#include "Out.h"
#include "Platform.h"
#include "Project.h"
#include "Theme.h"
#include "util/ProjectChecks.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "external/IconsFontAwesome6.h"
#include "io/AtomicFile.h"
#include "vcs/VcsEditorOps.h"
#include "vcs/VcsService.h"
#include "window/vcs/VcsOverlay.h"
#include "window/vcs/VcsUi.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>

namespace jasperengine::editor::vcs {

namespace fs = std::filesystem;

namespace {

    bool isDocument(const RepoPath& key) {
        const fs::path extension = pathFromUtf8(key).extension();
        return extension == ".scene" || extension == ".prefab";
    }

}

VcsConflictsWindow::VcsConflictsWindow(VcsUi* ui): ui(ui) {
}

void VcsConflictsWindow::open() {
    windowOpen = true;
    ImGui::SetWindowFocus(VcsUi::CONFLICTS_WINDOW);
}

void VcsConflictsWindow::startSmartMerge(const RepoPath& key) {
    VcsService& service = ui->getProject()->getVcs();
    selected = key;
    merging = true;
    merged = false;
    error.clear();
    status.clear();
    resolutions.clear();
    conflicts.clear();
    smartMerge(service, key, {}, [this, key](const SmartMergeOutcome& outcome) {
        merging = false;   // also when another file was selected meanwhile: one merge runs at a time
        if (selected != key) return;
        if (!outcome.ok) {
            error = outcome.error;
            return;
        }
        sides = outcome.sides;
        result = outcome.merge;
        conflicts = result.conflicts;
        mergedOver.clear();
        ProjectChecks::readFile(ui->getProject()->getVcs().toAbsolute(key), mergedOver);
        merged = true;
    });
}

void VcsConflictsWindow::remerge() {
    // the sides are here already: the merge is pure and quick
    result = scene::mergeSceneTexts(sides.hasBase ? sides.base : std::string(), sides.ours, sides.theirs, resolutions);
    if (!result.ok) error = result.error;
}

void VcsConflictsWindow::markResolved() {
    Project* project = ui->getProject();
    VcsService& service = project->getVcs();
    const fs::path file = service.toAbsolute(selected);
    std::string now;
    if (ProjectChecks::readFile(file, now) && now != mergedOver) {
        mergedOver = std::move(now);
        error = file.filename().string() + " changed on disk since the merge, and nothing was written. Mark Resolved again writes the merge over it.";
        return;
    }
    error.clear();
    const io::WriteResult written = io::writeFileAtomic(file, result.text);
    if (!written.ok()) {
        error = "Could not write " + file.filename().string() + ": " + io::describeWriteError(written);
        return;
    }
    const RepoPath key = selected;
    service.run("Marking " + key + " resolved...", [key](IVcsProvider& provider, const jobs::CancelToken&) {
        return provider.markResolved(std::vector<RepoPath>{key});
    }, [this, key](const VcsResult& done) {
        if (!done.ok) {
            error = "Mark Resolved failed: " + done.message;
            return;
        }
        Out::info("Resolved %s", key.c_str());
        if (selected == key) {
            selected.clear();
            merged = false;
            status = key + " resolved";
        }
    });
}

void VcsConflictsWindow::show() {
    if (!windowOpen) return;
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(720.0f, 460.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(VcsUi::CONFLICTS_WINDOW, &windowOpen)) {
        ImGui::End();
        return;
    }
    Project* project = ui->getProject();
    VcsService& service = project->getVcs();
    if (!service.active() || !service.snapshot()) {
        if (service.active()) textfit::wrappedDisabled("Reading the status...");
        else ui->drawUnavailable();
        ImGui::End();
        return;
    }
    std::vector<RepoPath> conflicted;
    for (const VcsChange& change : service.snapshot()->entries) {
        if (change.conflict) conflicted.push_back(change.path);
    }
    if (conflicted.empty()) {
        responsive::emptyState(ICON_FA_CIRCLE_CHECK, "No conflicts", status.empty() ? "A merge that changes the same lines or properties on both sides lists its files here." : status.c_str());
        ImGui::End();
        return;
    }
    // the only one needs no choosing
    if (conflicted.size() == 1 && selected != conflicted[0]) {
        selected = conflicted[0];
        merged = false;
        error.clear();
    }
    // the files beside the merge, over it, or one at a time in a small window
    responsive::Split split("##conflict_panes", &filesShare, &shownPane, "Files", "Merge", ImVec2(responsive::em(11.0f), responsive::em(4.5f)),
                            ImVec2(responsive::em(22.0f), responsive::em(12.0f)), 0.0f, ImGuiChildFlags_None, 0.3f);
    if (split.beginFirst()) {
        for (const RepoPath& key : conflicted) {
            const std::string icon = ICON_FA_TRIANGLE_EXCLAMATION "  ";
            bool cut = false;
            const std::string label = icon + responsive::middle(key, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(icon.c_str()).x, &cut) + "##" + key;
            if (ImGui::Selectable(label.c_str(), key == selected, static_cast<ImGuiSelectableFlags>(ImGuiSelectableFlags_NoPadWithHalfSpacing))) {
                if (key != selected) {
                    selected = key;
                    merged = false;
                    error.clear();
                }
                shownPane = 1;
            }
            if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", key.c_str());
        }
    }
    split.endFirst();
    if (split.beginSecond()) drawDetail(conflicted);
    split.endSecond();
    ImGui::End();
}

void VcsConflictsWindow::drawDetail(const std::vector<RepoPath>& conflicted) {
    VcsService& service = ui->getProject()->getVcs();
    if (selected.empty() || std::find(conflicted.begin(), conflicted.end(), selected) == conflicted.end()) {
        textfit::wrappedDisabled("Choose a file to resolve it.");
    } else if (isDocument(selected)) {
        responsive::pathText(selected.c_str());
        ImGui::BeginDisabled(merging || service.busy());
        if (ImGui::Button(ICON_FA_CODE_MERGE "  Smart Merge")) startSmartMerge(selected);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Merge the two versions GameObject by GameObject, property by property; what both changed is left for you");
        if (merging) ImGui::TextDisabled("Merging...");
        else if (!merged && error.empty())
            textfit::wrappedDisabled("Smart Merge joins the two versions GameObject by GameObject, and leaves you only what both changed.");
        if (merged) {
            ImGui::TextWrapped("%zu conflict(s) in the merge; %zu GameObject(s) of theirs renumbered", conflicts.size(), result.renumbered.size());
            drawMergeConflicts();
            ImGui::BeginDisabled(!result.ok || service.busy());
            if (ImGui::Button(ICON_FA_CHECK "  Mark Resolved")) markResolved();
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Write the merged file (Ours where nothing was chosen) and mark it resolved");
        }
    } else {
        responsive::pathText(selected.c_str());
        const RepoPath key = selected;
        responsive::Flow row;
        ImGui::BeginDisabled(service.busy());
        for (const bool ours : {true, false}) {
            row.nextButton(ours ? "Use Ours" : "Use Theirs");
            if (ImGui::Button(ours ? "Use Ours" : "Use Theirs")) {
                service.run(ours ? "Using ours..." : "Using theirs...", [key, ours](IVcsProvider& provider, const jobs::CancelToken&) {
                    return provider.resolveWith(key, ours);
                }, [this](const VcsResult& done) {
                    if (!done.ok) error = done.message;
                });
            }
        }
        ImGui::EndDisabled();
        row.nextButton("Open in External Tool");
        if (ImGui::Button("Open in External Tool")) {
            std::string why;
            if (!Platform::openWithSystemDefault(service.toAbsolute(key).string(), &why)) error = why;
        }
    }
    if (!error.empty()) textfit::wrappedColored(ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Deleted)), error.c_str());
}

// A block per conflict: the property, then each side with its value, whole width each. The values
// (a transform, a material) are what one decides on, and columns had no room for them
void VcsConflictsWindow::drawMergeConflicts() {
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + (error.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing() * 2.0f);
    bool changed = false;
    if (conflicts.size() > 1) {
        responsive::Flow row;
        for (const scene::MergeSide side : {scene::MergeSide::Ours, scene::MergeSide::Theirs}) {
            const char* label = side == scene::MergeSide::Ours ? "All Ours" : "All Theirs";
            row.nextSmallButton(label);
            const bool pressed = ImGui::SmallButton(label);
            ImGui::SetItemTooltip("Every conflict below takes this side, also the ones already chosen. Nothing is written before Mark Resolved");
            if (!pressed) continue;
            for (const scene::MergeConflict& conflict : conflicts) resolutions[conflict.key()] = side;
            changed = true;
        }
    }
    ImGui::BeginChild("##merge_conflicts", ImVec2(0.0f, std::max(ImGui::GetContentRegionAvail().y - footer, responsive::em(5.0f))));
    for (const scene::MergeConflict& conflict : conflicts) {
        ImGui::PushID(conflict.key().c_str());
        ImGui::Separator();
        const std::string title = conflict.name + "  " ICON_FA_ANGLE_RIGHT "  " + (conflict.path.empty() ? std::string("(the GameObject)") : conflict.path);
        bool cut = false;
        ImGui::TextUnformatted(responsive::middle(title, ImGui::GetContentRegionAvail().x, &cut).c_str());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            ImGui::SetTooltip("%s%s%s\nBase: %s", cut ? title.c_str() : "", cut ? "\n" : "", conflict.reason.c_str(),
                              textfit::wrapped(conflict.base, responsive::em(33.0f), 8).c_str());
        }
        auto it = resolutions.find(conflict.key());
        int side = it != resolutions.end() && it->second == scene::MergeSide::Theirs ? 1 : 0;
        bool picked = false;
        for (int i = 0; i < 2; i++) {
            const char* name = i == 0 ? "Ours" : "Theirs";
            const std::string& value = i == 0 ? conflict.ours : conflict.theirs;
            picked = ImGui::RadioButton(name, &side, i) || picked;
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(side == i ? ImGuiCol_Text : ImGuiCol_TextDisabled));
            ImGui::TextUnformatted(textfit::line(value, ImGui::GetContentRegionAvail().x, &cut).c_str());
            ImGui::PopStyleColor();
            if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", textfit::wrapped(value, responsive::em(33.0f), 16).c_str());
        }
        if (picked) {
            resolutions[conflict.key()] = side == 1 ? scene::MergeSide::Theirs : scene::MergeSide::Ours;
            changed = true;
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (changed) remerge();
}

}
