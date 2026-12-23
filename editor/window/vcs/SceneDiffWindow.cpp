// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/vcs/SceneDiffWindow.h"

#include "Project.h"
#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "command/CommandHandle.h"
#include "command/type/RevertToBaselineCmd.h"
#include "external/IconsFontAwesome6.h"
#include "vcs/SceneDiffTracker.h"
#include "vcs/VcsService.h"
#include "window/vcs/VcsOverlay.h"
#include "window/vcs/VcsUi.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <tuple>

namespace jasperengine::editor::vcs {

namespace fs = std::filesystem;

namespace {

    ImVec4 stateColor(scene::ChangeState state) {
        switch (state) {
            case scene::ChangeState::Added: return ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Added));
            case scene::ChangeState::Removed: return ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Deleted));
            case scene::ChangeState::Modified: return ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Modified));
            case scene::ChangeState::Unchanged: return ImGui::GetStyleColorVec4(ImGuiCol_Text);
        }
        return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    }

    const char* stateWord(scene::ChangeState state) {
        switch (state) {
            case scene::ChangeState::Added: return "added";
            case scene::ChangeState::Removed: return "removed";
            case scene::ChangeState::Modified: return "modified";
            case scene::ChangeState::Unchanged: return "";
        }
        return "";
    }

    // a value for a tooltip: a material or a list can be pages of YAML
    std::string shortValue(bool present, const std::string& value) {
        return present ? textfit::wrapped(value, responsive::em(33.0f), 8) : std::string("(none)");
    }

}

SceneDiffWindow::SceneDiffWindow(VcsUi* ui): ui(ui) {
}

void SceneDiffWindow::open(uint32_t id, const std::string& revision) {
    windowOpen = true;
    ImGui::SetWindowFocus(VcsUi::SCENE_DIFF_WINDOW);
    sceneId = id;
    setRev(revision);
    file.clear();
    fileDiff.reset();
    status.clear();
}

void SceneDiffWindow::openFile(const fs::path& path) {
    windowOpen = true;
    ImGui::SetWindowFocus(VcsUi::SCENE_DIFF_WINDOW);
    sceneId = 0;
    setRev("HEAD");
    file = path;
    fileDiff.reset();
    fileError.clear();
    fileDiffPending = true;
    SceneDiffTracker::Request request;
    request.file = path;
    request.fromEditor = false;
    request.changedOnly = true;
    Project* project = ui->getProject();
    project->getSceneDiffs().diffNow(*project, request,
        [this, path](const std::string& error, std::shared_ptr<const scene::SceneYamlModel>, std::shared_ptr<const scene::SceneDiffResult> diff) {
            if (file != path) return;
            fileDiffPending = false;
            fileError = error;
            fileDiff = diff;
        });
}

void SceneDiffWindow::setRev(const std::string& revision) {
    const VcsService& service = ui->getProject()->getVcs();
    const std::string baseline = service.baselineRevision();
    // the baseline is watched as "HEAD", as the Hierarchy and Inspector watch it (one diff), and
    // shown by its provider's name (svn: BASE)
    rev = !baseline.empty() && service.effectiveRevision(revision) == baseline ? std::string("HEAD") : revision;
    std::snprintf(revInput, sizeof(revInput), "%s", service.effectiveRevision(rev).c_str());
}

void SceneDiffWindow::watch() {
    if (!windowOpen || sceneId == 0) return;
    ui->getProject()->getSceneDiffs().watch(sceneId, rev);
}

void SceneDiffWindow::revert(const scene::ObjectDiff& object, const scene::ComponentDiff* component, const scene::PropertyDiff* property) {
    Project* project = ui->getProject();
    const SceneDiffView* view = project->getSceneDiffs().view(sceneId, rev);
    if (!view || !view->baseline) return;
    std::string why;
    RevertToBaselineCmd* command = RevertToBaselineCmd::build(project, sceneId, *view->baseline, object, component, property, &why);
    if (!command) {
        status = "Cannot revert: " + why;
        return;
    }
    status.clear();
    CommandHandle::get(sceneId)->addCommandNoMerge(command);
}

void SceneDiffWindow::drawObject(const scene::ObjectDiff& object, const scene::SceneYamlModel*, bool canRevert) {
    Project* project = ui->getProject();
    ImGui::PushID(static_cast<int>(object.id & 0x7fffffff));
    ImGui::PushID(static_cast<int>(object.id >> 31));
    const float revertWidth = ImGui::CalcTextSize(ICON_FA_ROTATE_LEFT).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    auto revertButton = [&](const scene::ComponentDiff* component, const scene::PropertyDiff* property) {
        if (!canRevert) return;
        ImGui::SameLine(std::max(0.0f, ImGui::GetContentRegionMax().x - revertWidth));
        if (ImGui::SmallButton(ICON_FA_ROTATE_LEFT)) revert(object, component, property);
        ImGui::SetItemTooltip("Revert to Baseline");
    };

    std::string label = object.name.empty() ? "GameObject " + std::to_string(object.id) : object.name;
    if (object.prefabMember) label += "  (prefab instance member)";
    std::string notes;
    if (object.state != scene::ChangeState::Unchanged) notes += stateWord(object.state);
    if (object.reparented) notes += (notes.empty() ? "" : ", ") + std::string("reparented");
    if (object.reordered) notes += (notes.empty() ? "" : ", ") + std::string("reordered");
    ImGui::PushStyleColor(ImGuiCol_Text, stateColor(object.state == scene::ChangeState::Unchanged && (object.reparented || object.reordered) ?
                                                    scene::ChangeState::Modified : object.state));
    // the name is what gets cut: what happened to it stays
    const float treeSpacing = ImGui::GetTreeNodeToLabelSpacing();
    auto rowRoom = [&]() { return ImGui::GetContentRegionAvail().x - treeSpacing - (canRevert ? revertWidth + ImGui::GetStyle().ItemSpacing.x : 0.0f); };
    const std::string note = notes.empty() ? std::string() : "  - " + notes;
    bool cut = false;
    const std::string shownName = textfit::line(label, rowRoom() - ImGui::CalcTextSize(note.c_str()).x, &cut);
    const bool open = ImGui::TreeNodeEx("##object", ImGuiTreeNodeFlags_SpanAvailWidth | (object.components.empty() ? ImGuiTreeNodeFlags_Leaf : 0), "%s%s",
                                        shownName.c_str(), note.c_str());
    ImGui::PopStyleColor();
    if (cut && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", label.c_str());
    // a click selects it in the Hierarchy
    if (ImGui::IsItemClicked() && !object.settings && object.state != scene::ChangeState::Removed) {
        const SceneProject* sceneProject = project->getScene(sceneId);
        if (sceneProject && sceneProject->scene && sceneProject->scene->isEntityCreated(static_cast<Entity>(object.id))) {
            project->setSelectedEntity(sceneId, static_cast<Entity>(object.id));
        }
    }
    revertButton(nullptr, nullptr);
    if (open) {
        for (const scene::ComponentDiff& component : object.components) {
            ImGui::PushID(component.key.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, stateColor(component.state));
            const std::string componentText = component.key + "  " + stateWord(component.state);
            const bool componentOpen = ImGui::TreeNodeEx("##component", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen, "%s",
                                                         textfit::line(componentText, rowRoom()).c_str());
            ImGui::PopStyleColor();
            revertButton(&component, nullptr);
            if (componentOpen) {
                for (const scene::PropertyDiff& property : component.properties) {
                    ImGui::PushID(property.path.c_str());
                    const std::string path = property.path.empty() ? component.key : property.path;
                    // on one line while it fits, else the baseline over the current value, each cut to its line
                    const std::string base = property.inBase ? property.baseValue : std::string("(none)");
                    const std::string current = property.inCurrent ? property.currentValue : std::string("(none)");
                    const std::string whole = path + ":  " + base + "  " ICON_FA_ARROW_RIGHT "  " + current;
                    const float room = rowRoom();
                    const bool oneLine = whole.find('\n') == std::string::npos && ImGui::CalcTextSize(whole.c_str()).x <= room;
                    ImGui::TreeNodeEx("##property", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth, "%s",
                                      oneLine ? whole.c_str() : textfit::line(path + ":", room).c_str());
                    const std::string tip = scene::propertyPath(component, property) + "\nBaseline: " + shortValue(property.inBase, property.baseValue) +
                                            "\nCurrent: " + shortValue(property.inCurrent, property.currentValue);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip.c_str());
                    if (ImGui::BeginPopupContextItem("##property_menu")) {
                        if (ImGui::MenuItem("Copy Baseline Value", nullptr, false, property.inBase)) ImGui::SetClipboardText(property.baseValue.c_str());
                        if (ImGui::MenuItem("Copy Current Value", nullptr, false, property.inCurrent)) ImGui::SetClipboardText(property.currentValue.c_str());
                        ImGui::EndPopup();
                    }
                    revertButton(&component, &property);
                    if (!oneLine) {
                        ImGui::Indent(treeSpacing);
                        const float valueRoom = ImGui::GetContentRegionAvail().x;
                        for (const bool before : {true, false}) {
                            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(colorOf(before ? Badge::Deleted : Badge::Added)));
                            ImGui::TextUnformatted(textfit::line((before ? "- " : "+ ") + (before ? base : current), valueRoom).c_str());
                            ImGui::PopStyleColor();
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip.c_str());
                        }
                        ImGui::Unindent(treeSpacing);
                    }
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
    ImGui::PopID();
}

void SceneDiffWindow::show() {
    if (!windowOpen) return;
    ImGui::SetNextWindowSize(Theme::dpi(ImVec2(640.0f, 520.0f)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(VcsUi::SCENE_DIFF_WINDOW, &windowOpen)) {
        ImGui::End();
        return;
    }
    Project* project = ui->getProject();
    VcsService& service = project->getVcs();
    if (!service.active()) {
        ui->drawUnavailable();
        ImGui::End();
        return;
    }
    // the document: an open scene or prefab stage, or a file
    std::string current = file.empty() ? std::string("(choose a scene)") : file.filename().string() + " (saved)";
    for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
        if (sceneProject->id == sceneId) current = sceneProject->name;
    }
    if (sceneId == 0 && file.empty() && project->getSelectedScene()) sceneId = project->getSelectedSceneId();
    responsive::Flow row;
    const float sceneWidth = row.fieldWidth(responsive::em(14.0f));
    row.next(sceneWidth);
    ImGui::SetNextItemWidth(sceneWidth);
    if (ImGui::BeginCombo("##scene", current.c_str())) {
        for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
            if (!sceneProject->scene || sceneProject->filepath.empty()) continue;
            if (ImGui::Selectable(sceneProject->name.c_str(), sceneProject->id == sceneId)) open(sceneProject->id, rev);
        }
        ImGui::EndCombo();
    }
    const float against = ImGui::CalcTextSize("against").x;
    row.next(against + ImGui::GetStyle().ItemSpacing.x + responsive::em(7.0f));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("against");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(responsive::em(7.0f));
    if (ImGui::InputText("##rev", revInput, sizeof(revInput), ImGuiInputTextFlags_EnterReturnsTrue)) {
        std::shared_ptr<IVcsProvider> provider = service.providerForReads();
        if (provider && provider->validRevision(revInput)) {
            setRev(revInput);
            status.clear();
        } else {
            status = std::string("Not a revision: ") + revInput;
        }
    }
    const std::string baselineName = service.baselineRevision();
    // (a window opened before version control was active shows the provider's name once it is)
    if (rev == "HEAD" && baselineName != "HEAD" && std::strcmp(revInput, "HEAD") == 0 && !ImGui::IsItemActive()) setRev(rev);
    ImGui::SetItemTooltip("The baseline (%s), or a revision (History's Diff with Working Copy sets it). Enter applies it.", baselineName.c_str());
    // back to the baseline, while another revision is compared
    if (rev != "HEAD") {
        const std::string back = ICON_FA_ROTATE_LEFT " " + baselineName;
        row.nextButton(back.c_str());
        if (ImGui::Button(back.c_str())) setRev("HEAD");
        ImGui::SetItemTooltip("Compare with the baseline again");
    }
    row.nextCheckbox("Changed only");
    ImGui::Checkbox("Changed only", &changedOnly);
    ImGui::SetItemTooltip("Off: the GameObjects without changes are listed too");

    std::shared_ptr<const scene::SceneDiffResult> diff;
    const scene::SceneYamlModel* baseline = nullptr;
    bool canRevert = false;
    if (!file.empty() && sceneId == 0) {
        if (fileDiffPending) ImGui::TextDisabled("Comparing...");
        else if (!fileError.empty()) textfit::wrappedColored(ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Deleted)), fileError.c_str());
        else textfit::wrappedDisabled("The saved file: open it to revert its rows");
        diff = fileDiff;
    } else if (const SceneDiffView* view = project->getSceneDiffs().view(sceneId, rev)) {
        if (!view->error.empty()) textfit::wrappedColored(ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Deleted)), view->error.c_str());
        else if (view->pending && !view->diff) ImGui::TextDisabled("Comparing...");
        if (view->fromDisk) textfit::wrappedColored(ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Modified)), "Showing saved changes (the scene is too big to compare its unsaved edits as you type)");
        diff = view->diff;
        baseline = view->baseline.get();
        canRevert = baseline != nullptr && project->getScene(sceneId) != nullptr;
    } else {
        ImGui::TextDisabled("Comparing...");
    }
    if (!status.empty()) textfit::wrappedColored(ImGui::ColorConvertU32ToFloat4(colorOf(Badge::Modified)), status.c_str());
    ImGui::Separator();
    if (diff) {
        // in the rows' colours
        responsive::Flow counts;
        for (const auto& [count, word, badge] : {std::tuple{diff->added, "added", Badge::Added}, std::tuple{diff->removed, "removed", Badge::Deleted},
                                                 std::tuple{diff->modified, "modified", Badge::Modified}}) {
            const std::string text = std::to_string(count) + " " + word;
            counts.nextText(text.c_str());
            if (count) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(colorOf(badge)), "%s", text.c_str());
            else ImGui::TextDisabled("%s", text.c_str());
        }
        ImGui::BeginChild("##scene_diff_tree", ImVec2(0.0f, std::max(ImGui::GetContentRegionAvail().y, responsive::em(6.0f))));
        for (const scene::ObjectDiff& object : diff->objects) drawObject(object, baseline, canRevert);
        // "Changed only" off: the GameObjects without changes too
        if (!changedOnly && sceneId != 0) {
            if (const SceneProject* sceneProject = project->getScene(sceneId); sceneProject && sceneProject->scene) {
                for (Entity entity : sceneProject->entities) {
                    bool listed = false;
                    for (const scene::ObjectDiff& object : diff->objects) listed = listed || object.id == entity;
                    if (listed) continue;
                    ImGui::PushID(static_cast<int>(entity));
                    ImGui::TreeNodeEx("##unchanged", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth, "%s",
                                      sceneProject->scene->getEntityName(entity).c_str());
                    if (ImGui::IsItemClicked()) project->setSelectedEntity(sceneId, entity);
                    ImGui::PopID();
                }
            }
        }
        if (diff->objects.empty()) textfit::wrappedDisabled(("No changes against " + service.effectiveRevision(rev) + ".").c_str());
        ImGui::EndChild();
    }
    ImGui::End();
}

}
