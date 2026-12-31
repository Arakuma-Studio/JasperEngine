// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DataSafetyDialogs.h"
#include "DialogFrame.h"

#include "Backend.h"
#include "App.h"
#include "Out.h"
#include "Project.h"
#include "Theme.h"
#include "window/CodeEditor.h"
#include "window/ConsoleWindow.h"

#include "imgui.h"
#include "window/EditorModal.h"

#include <algorithm>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    constexpr const char* kRecoveryTitle = "Recover Unsaved Changes##DataSafety";
    constexpr const char* kDegradedTitle = "Saving Would Lose Data##DataSafety";
    constexpr const char* kLockedTitle = "Project Already Open##DataSafety";
    constexpr size_t kListedIssues = 20;

    bool beginModal(const char* title) {
        if (!ImGui::IsPopupOpen(title)) {
            ImGui::OpenPopup(title);
        }
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        return EditorModal::begin(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    }

}

void DataSafetyDialogs::requestRecovery(const SceneBackupInfo& backup) {
    queue.emplace_back(backup);
}

void DataSafetyDialogs::requestDegradedSave(const DegradedSaveRequest& request) {
    queue.emplace_back(request);
}

void DataSafetyDialogs::requestLockedProject(const ProjectLockInfo& info) {
    queue.emplace_back(info);
}

bool DataSafetyDialogs::isShowing() const {
    return !queue.empty();
}

void DataSafetyDialogs::pop() {
    ImGui::CloseCurrentPopup();
    if (!queue.empty()) {
        queue.pop_front();
    }
    confirmingDiscard = false;
}

void DataSafetyDialogs::showFileInConsole(const std::string& file) {
    if (ConsoleWindow* console = Backend::getApp().getConsoleWindow()) {
        console->setSearchText(file);
        console->requestFocus();
    }
}

void DataSafetyDialogs::show(Project& current) {
    if (queue.empty()) {
        return;
    }
    project = &current;
    // copied: a button may queue the next request
    auto front = queue.front();
    if (auto* backup = std::get_if<SceneBackupInfo>(&front)) {
        showRecovery(*backup);
    } else if (auto* request = std::get_if<DegradedSaveRequest>(&front)) {
        showDegradedSave(*request);
    } else if (auto* info = std::get_if<ProjectLockInfo>(&front)) {
        showLockedProject(*info);
    }
}

void DataSafetyDialogs::showRecovery(const SceneBackupInfo& backup) {
    if (!beginModal(kRecoveryTitle)) {
        return;
    }
    const std::string name = backup.source.empty() ? backup.backup.filename().string() : backup.source.filename().string();
    dialogui::beginBody(30.0f);
    if (!confirmingDiscard) {
        ImGui::Text("\"%s\" has changes from a session that did not close normally (auto-saved %s).",
                    name.c_str(), backup.savedAtClock().c_str());
        EditorModal::message("\"" + name + "\" has changes from a session that did not close normally (auto-saved " + backup.savedAtClock() +
                             "). Decide Later offers them again the next time the " + (backup.kind == BackupKind::Code ? "file" : "scene") + " opens.");
        dialogui::endBody();
        switch (dialogui::footer({{"Restore", "yes"}, {"Discard", "no"}, {"Decide Later", "cancel"}})) {
            case 0: {
                const SceneBackupInfo copy = backup;
                pop();
                // between frames: the scene reopens, its windows must not be drawing it
                Project* target = project;
                Backend::getApp().enqueueMainThreadTask([target, copy, name]() {
                    if (copy.kind == BackupKind::Untitled) {
                        target->restoreUntitledBackup(copy);
                        return;
                    }
                    if (copy.kind == BackupKind::Code) {
                        CodeEditor* code = Backend::getApp().getCodeEditor();
                        if (!code || !code->restoreBackup(copy)) Out::error("Could not restore \"%s\" from its auto-saved copy.", name.c_str());
                        return;
                    }
                    const uint32_t sceneId = target->findSceneByPath(target->getProjectPath() / copy.source);
                    if (sceneId == NULL_PROJECT_SCENE || !target->restoreSceneFromBackup(sceneId)) {
                        Out::error("Could not restore \"%s\" from its auto-saved copy.", name.c_str());
                    }
                });
                break;
            }
            case 1: confirmingDiscard = true; break;
            // the backup stays and is offered again the next time the scene opens
            case 2: pop(); break;
            default: break;
        }
    } else {
        ImGui::TextUnformatted("The auto-saved changes will be deleted.");
        EditorModal::message("The auto-saved changes will be deleted.");
        dialogui::endBody();
        // Enter keeps them
        switch (dialogui::footer({{"Delete", "yes", true}, {"Cancel", "cancel"}}, {}, false, 1)) {
            case 0:
                SceneBackups::discard(backup.backup);
                Out::info("Discarded the auto-saved changes of \"%s\".", name.c_str());
                pop();
                break;
            case 1: confirmingDiscard = false; break;
            default: break;
        }
    }
    ImGui::EndPopup();
}

void DataSafetyDialogs::showDegradedSave(const DegradedSaveRequest& request) {
    if (!beginModal(kDegradedTitle)) {
        return;
    }
    dialogui::beginBody(34.0f);
    ImGui::Text("\"%s\" did not load completely. Saving it now permanently removes %zu value%s this editor could not read:",
                request.documentName.c_str(), request.dropped.size(), request.dropped.size() == 1 ? "" : "s");
    {
        std::string agentMessage = "\"" + request.documentName + "\" did not load completely. Saving it now permanently removes " +
                                   std::to_string(request.dropped.size()) + " value(s) this editor could not read:";
        for (size_t i = 0; i < request.dropped.size() && i < kListedIssues; i++) agentMessage += " " + request.dropped[i].describe() + ";";
        EditorModal::message(agentMessage);
    }
    ImGui::Spacing();
    for (size_t i = 0; i < request.dropped.size() && i < kListedIssues; i++) {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", request.dropped[i].describe().c_str());
    }
    if (request.dropped.size() > kListedIssues) {
        ImGui::TextDisabled("and %zu more", request.dropped.size() - kListedIssues);
    }
    if (ImGui::SmallButton("Show All in Console")) {
        for (const LoadIssue& issue : request.dropped) {
            Out::error(issue.consoleLine());
        }
        showFileInConsole(request.documentName);
    }
    dialogui::endBody();
    // Enter takes the way that loses nothing
    const int pressed = request.saveAs ? dialogui::footer({{"Save As...", "no"}, {"Save Anyway", "yes", true}, {"Cancel", "cancel"}})
                                       : dialogui::footer({{"Save Anyway", "yes", true}, {"Cancel", "cancel"}}, {}, false, 1);
    if (pressed >= 0) {
        const int choice = request.saveAs ? pressed : pressed + 1;
        const auto saveAs = request.saveAs;
        const auto saveAnyway = request.saveAnyway;
        pop();
        if (choice == 0 && saveAs) saveAs();
        if (choice == 1 && saveAnyway) saveAnyway();
    }
    ImGui::EndPopup();
}

void DataSafetyDialogs::showLockedProject(const ProjectLockInfo& info) {
    if (!beginModal(kLockedTitle)) {
        return;
    }
    dialogui::beginBody(32.0f);
    ImGui::Text("\"%s\" is already open in another JasperEngine editor (PID %lld on host \"%s\"%s%s).",
                info.projectName.c_str(), (long long)info.pid, info.host.c_str(),
                info.since.empty() ? "" : ", since ", info.since.c_str());
    ImGui::Text("Two editors on one project overwrite each other's changes.");
    EditorModal::message("\"" + info.projectName + "\" is already open in another JasperEngine editor (PID " + std::to_string((long long)info.pid) +
                         " on host \"" + info.host + "\"). Two editors on one project overwrite each other's changes.");
    dialogui::endBody();
    // Enter does not open it a second time
    const int pressed = dialogui::footer({{"Open Anyway", "yes"}, {"Cancel", "cancel"}}, {}, false, 1);
    if (pressed >= 0) {
        const auto openAnyway = info.openAnyway;
        pop();
        if (pressed == 0 && openAnyway) openAnyway();
    }
    ImGui::EndPopup();
}
