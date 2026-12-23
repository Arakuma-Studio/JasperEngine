// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "recorder/CaptureScreenshotsDialog.h"

#include "Project.h"
#include "Theme.h"
#include "recorder/InputCapture.h"
#include "recorder/RecordInput.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/GameResolutions.h"
#include "window/dialog/EditorSettingsWindow.h"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <sstream>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace jasperengine::editor::recordinput {

namespace {

    constexpr const char* CAPTURE_WINDOW = "Capture Screenshots";

    bool captureTextField(const char* id, std::string& value) {
        std::array<char, 1024> buffer{};
        std::snprintf(buffer.data(), buffer.size(), "%s", value.c_str());
        if (!ImGui::InputText(id, buffer.data(), buffer.size())) return false;
        value = buffer.data();
        return true;
    }

    std::string defaultCaptureFolder(const std::string& file) {
        return "Recordings/Screenshots/" + (file.empty() ? std::string("capture") : fileStem(FileUtils::pathFromUtf8(file))) + "/";
    }

}

CaptureScreenshotsDialog& CaptureScreenshotsDialog::get() {
    static CaptureScreenshotsDialog instance;
    return instance;
}

void CaptureScreenshotsDialog::open(const std::string& newFile) {
    if (!newFile.empty() && newFile != file) {
        file = newFile;
        output.clear();
    }
    windowOpen = true;
    ImGui::SetWindowFocus(CAPTURE_WINDOW);
}

void CaptureScreenshotsDialog::capture(Project* project) {
    message.clear();
    messageIsError = true;
    CaptureRequest request;
    request.input = file;
    std::string error;
    if (!RecordInput::get().loadReplay(file, request.script, error)) {
        message = error;
        return;
    }
    for (const GameResolution& resolution : builtInGameResolutions()) {
        if (sizes.count(resolution.name)) request.sizes.push_back({resolution.width, resolution.height});
    }
    std::stringstream list(custom);
    std::string item;
    while (std::getline(list, item, ',')) {
        item.erase(0, item.find_first_not_of(" \t"));
        item.erase(item.find_last_not_of(" \t") + 1);
        if (item.empty()) continue;
        CaptureSize size;
        if (!parseResolution(item, size.width, size.height, error)) {
            message = "Custom: " + error;
            return;
        }
        request.sizes.push_back(size);
    }
    if (request.sizes.empty()) {
        message = "Check at least one resolution (or give a custom WxH).";
        return;
    }
    fs::path folder = FileUtils::pathFromUtf8(output.empty() ? defaultCaptureFolder(file) : output);
    if (folder.is_relative()) folder = project->getProjectPath() / folder;
    request.output = folder;
    request.shots = true;
    InputCapture::get().setOnFinished([this, folder](const InputCapture::Result& result) {
        capturing = false;
        messageIsError = !result.ok;
        if (result.ok) {
            message = "Captured " + std::to_string(result.files.size()) + " screenshot(s) into " + FileUtils::pathToGenericUtf8(folder) + ".";
            EditorSettingsWindow::openInFileManager(folder);
        } else {
            message = result.cancelled ? std::string("Cancelled.") : result.error;
        }
    });
    if (!InputCapture::get().start(std::move(request), error)) {
        message = error + ".";
        return;
    }
    capturing = true;
    messageIsError = false;
}

void CaptureScreenshotsDialog::show(Project* project) {
    if (!windowOpen || !project) return;
    responsive::dialogSize(ImVec2(34.0f, 34.0f), ImVec2(17.0f, 14.0f));
    if (!ImGui::Begin(CAPTURE_WINDOW, &windowOpen, ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }
    const float browseWidth = Theme::dpi(28.0f);
    const float footerHeight = responsive::dialogFooterHeight(capturing ? 2 : 1) +
                               (message.empty() ? 0.0f : ImGui::CalcTextSize(message.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x).y + ImGui::GetStyle().ItemSpacing.y);
    ImGui::BeginDisabled(capturing);
    // the settings scroll, the button and its answer stay in view
    if (ImGui::BeginChild("##CaptureSettings", ImVec2(0.0f, -footerHeight), ImGuiChildFlags_None)) {
        responsive::Form form(8.0f, 10.0f);
        const float browseReserve = browseWidth + ImGui::GetStyle().ItemSpacing.x;
        form.row("Input File", nullptr, browseReserve);
        if (captureTextField("##CaptureInput", file)) output.clear();
        ImGui::SameLine();
        if (ImGui::Button("...##CaptureInputBrowse", ImVec2(browseWidth, 0.0f))) {
            const fs::path folder = recordingsFolder(project->getProjectPath());
            std::error_code ec;
            const std::string picked = FileDialogs::openFileDialogFiltered(
                FileUtils::pathToUtf8(fs::is_directory(folder, ec) ? folder : project->getProjectPath()), "Input recordings and scripts", "json");
            if (!picked.empty()) {
                file = FileUtils::pathToGenericUtf8(project->normalizeToProjectRelative(FileUtils::pathFromUtf8(picked)));
                output.clear();
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A .input.json whose shot steps name the screenshots");

        form.row("Resolutions");
        const float rowsBelow = ImGui::GetFrameHeightWithSpacing() * (form.isStacked() ? 4.0f : 2.0f);
        if (ImGui::BeginChild("##CaptureSizes", ImVec2(0.0f, std::max(responsive::em(8.0f), ImGui::GetContentRegionAvail().y - rowsBelow)), ImGuiChildFlags_Borders)) {
            for (const GameResolution& resolution : builtInGameResolutions()) {
                bool checked = sizes.count(resolution.name) > 0;
                if (ImGui::Checkbox(gameResolutionLabel(resolution).c_str(), &checked)) {
                    if (checked) sizes.insert(resolution.name);
                    else sizes.erase(resolution.name);
                }
            }
        }
        ImGui::EndChild();

        form.row("Custom");
        captureTextField("##CaptureCustom", custom);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("More sizes, comma-separated: 1290x2796, 2048x2732");

        form.row("Output Folder", nullptr, browseReserve);
        std::string shown = output.empty() ? defaultCaptureFolder(file) : output;
        if (captureTextField("##CaptureOutput", shown)) output = shown;
        ImGui::SameLine();
        if (ImGui::Button("...##CaptureOutputBrowse", ImVec2(browseWidth, 0.0f))) {
            const std::string picked = FileDialogs::openFileDialog(FileUtils::pathToUtf8(project->getProjectPath()), FILE_DIALOG_ALL, true);
            if (!picked.empty()) output = FileUtils::pathToGenericUtf8(project->normalizeToProjectRelative(FileUtils::pathFromUtf8(picked)));
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("One folder per resolution inside it (1290x2796/01_menu.png)");
    }
    ImGui::EndChild();
    ImGui::EndDisabled();

    ImGui::Separator();
    if (capturing) {
        ImGui::ProgressBar(static_cast<float>(InputCapture::get().progress()), ImVec2(-FLT_MIN, 0.0f), InputCapture::get().progressText().c_str());
        if (ImGui::Button("Cancel##CaptureCancel")) InputCapture::get().cancel();
    } else {
        const bool playing = project->getPlaySessionSceneId() != NULL_PROJECT_SCENE;
        ImGui::BeginDisabled(file.empty() || playing || InputCapture::get().active());
        if (ImGui::Button("Capture##CaptureStart", ImVec2(Theme::dpi(120.0f), 0.0f))) capture(project);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (playing) ImGui::SetTooltip("Stop Play first: each resolution replays the file in its own session");
            else if (file.empty()) ImGui::SetTooltip("Choose an Input File first");
            else if (InputCapture::get().active()) ImGui::SetTooltip("Another capture runs");
        }
    }
    if (!message.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        if (messageIsError) ImGui::TextColored(Theme::Colors::WarningText, "%s", message.c_str());
        else ImGui::TextUnformatted(message.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

}  // namespace jasperengine::editor::recordinput
