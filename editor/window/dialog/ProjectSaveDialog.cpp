// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ProjectSaveDialog.h"
#include "DialogFrame.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/ShellEnv.h"
#include "Backend.h"
#include "window/Widgets.h"
#include "external/IconsFontAwesome6.h"
#include "window/EditorModal.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <utility>

namespace jasperengine {
namespace editor {

void ProjectSaveDialog::finishSave(const std::string& projectName, const fs::path& projectPath) {
    m_isOpen = false;
    m_cancelRequested = false;
    auto onSave = std::exchange(m_onSave, nullptr);
    m_onCancel = nullptr;
    if (onSave) onSave(projectName, projectPath);
}

void ProjectSaveDialog::finishCancel() {
    m_isOpen = false;
    m_cancelRequested = false;
    auto onCancel = std::exchange(m_onCancel, nullptr);
    m_onSave = nullptr;
    if (onCancel) onCancel();
}

void ProjectSaveDialog::close() {
    if (m_isOpen) {
        finishCancel();
    }
}

void ProjectSaveDialog::abandon() {
    m_isOpen = false;
    m_cancelRequested = false;
    m_onSave = nullptr;
    m_onCancel = nullptr;
}

void ProjectSaveDialog::open(const std::string& defaultName,
        std::function<void(const std::string&, const fs::path&)> onSave,
        std::function<void()> onCancel) {
    m_isOpen = true;
    m_projectPath.clear();
    m_onSave = std::move(onSave);
    m_onCancel = std::move(onCancel);
    m_cancelRequested = false;

    strncpy(m_projectNameBuffer, defaultName.c_str(), sizeof(m_projectNameBuffer) - 1);
    m_projectNameBuffer[sizeof(m_projectNameBuffer) - 1] = '\0';
}

void ProjectSaveDialog::show() {
    if (!m_isOpen) {
        return;
    }

    ImGui::OpenPopup("Save Project##SaveProjectModal");

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_Modal;

    bool popupOpen = EditorModal::begin("Save Project##SaveProjectModal", nullptr, flags);

    if (popupOpen) {
        EditorModal::message("Where to save the project: name and location (an empty folder), then ok; or cancel it and save with an explicit path.");
        dialogui::beginBody(28.0f);
        ImGui::TextUnformatted("Project Name");
        ImGui::SetNextItemWidth(-FLT_MIN);
        EditorModal::inputText("##projectName", "name", m_projectNameBuffer, sizeof(m_projectNameBuffer));
        const bool enter = ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));

        ImGui::TextUnformatted("Location");

        Vector2 pathDisplaySize = Vector2(std::max(1.0f, ImGui::GetContentRegionAvail().x - textfit::buttonWidth("Browse") - ImGui::GetStyle().ItemSpacing.x), ImGui::GetFrameHeight());
        std::string agentLocation = FileUtils::pathToUtf8(m_projectPath);
        if (EditorModal::pathField("location", agentLocation)) m_projectPath = FileUtils::pathFromUtf8(agentLocation);
        Widgets::pathDisplay("##ProjectPath", m_projectPath, pathDisplaySize);

        ImGui::SameLine();
        if (ImGui::Button("Browse")) {
            // the user's home folder (none when the system has none to give)
            const std::string homeDirPath = FileUtils::pathToUtf8(ShellEnv::homeDirectory());

            std::string selectedPath = FileDialogs::openFileDialog(homeDirPath, 0, true);
            
            if (!selectedPath.empty()) {
                m_projectPath = selectedPath;
            }
        }

        std::string projectName = m_projectNameBuffer;
        bool canSave = !projectName.empty() && !m_projectPath.empty();
        EditorModal::error(canSave ? std::string() : std::string("The name and the location are needed."));
        
        // Check if the selected directory is empty if it exists
        if (!m_projectPath.empty() && std::filesystem::exists(m_projectPath)) {
            if (!std::filesystem::is_empty(m_projectPath)) {
                canSave = false;
                textfit::wrappedColored(Theme::Colors::ErrorText, "Choose an empty folder for the project.");
                EditorModal::error("Choose an empty folder for the project.");
            }
        }

        const std::string problem = canSave ? std::string()
                                  : projectName.empty() ? "Type a project name."
                                  : m_projectPath.empty() ? "Choose a location." : "Choose an empty folder for the project.";
        dialogui::endBody();
        const int pressed = dialogui::footer({{"Save", "ok"}, {"Cancel", "cancel"}}, problem, enter);
        bool finished = false;
        if (pressed == 0) {
            ImGui::CloseCurrentPopup();
            finishSave(projectName, m_projectPath);
            finished = true;
        }
        if ((pressed == 1 || m_cancelRequested) && !finished) {
            ImGui::CloseCurrentPopup();
            finishCancel();
        }

        ImGui::EndPopup();
    }
    else {
        // If the popup isn't open anymore but our state says it should be,
        // update our state and make sure to call the cancel callback
        if (m_isOpen) {
            // closed without a button (Escape, a click outside): that is Cancel
            finishCancel();
        }
    }
}

} // namespace editor
} // namespace jasperengine