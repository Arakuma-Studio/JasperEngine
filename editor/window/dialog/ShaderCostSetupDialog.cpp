// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ShaderCostSetupDialog.h"

#include "AppSettings.h"
#include "DialogFrame.h"
#include "EditorHost.h"
#include "EditorSettingsWindow.h"
#include "Out.h"
#include "Platform.h"
#include "Project.h"
#include "Theme.h"
#include "HostServices.h"
#include "external/IconsFontAwesome6.h"
#include "project/ProjectSettings.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "window/EditorModal.h"

#include "imgui.h"

#include <algorithm>
#include <utility>

namespace jasperengine::editor {

namespace {

    constexpr double kLookSeconds = 2.0;

    void openWebPage(const char* url) {
        if (Platform::isHeadless() || !HostServices::openURL(url)) Out::info("Open %s", url);
    }

    // "1  Download it from Arm", with a check once it is done
    void setupStepTitle(int number, const char* title, bool done) {
        ImGui::Spacing();
        if (done) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
            ImGui::TextUnformatted(ICON_FA_CIRCLE_CHECK);
            ImGui::PopStyleColor();
        } else {
            ImGui::Text("%d", number);
        }
        ImGui::SameLine(ImGui::GetFontSize() * 1.6f);
        ImGui::TextUnformatted(title);
    }

    void warningText(const std::string& text) {
        ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::WarningText);
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
    }

    // A shell line that can be selected, and copied whole
    void commandLine(const char* id, std::string command) {
        if (command.empty()) return;
        ImGui::PushID(id);
        const float copy = ImGui::CalcTextSize(ICON_FA_COPY " Copy").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - copy - ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputText("##command", command.data(), command.size() + 1, ImGuiInputTextFlags_ReadOnly);
        ImGui::SetItemTooltip("%s", command.c_str());
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_COPY " Copy")) ImGui::SetClipboardText(command.c_str());
        ImGui::PopID();
    }

    const shadercost::SetupStep* setupStep(const shadercost::SetupInfo& setup, const char* id) {
        for (const shadercost::SetupStep& step : setup.steps)
            if (step.id == id) return &step;
        return nullptr;
    }

}

void ShaderCostSetupDialog::open(Project* project, const std::string& path, std::function<void(const std::string&)> pathChosen) {
    m_isOpen = true;
    m_project = project;
    m_path = path;
    m_pathChosen = std::move(pathChosen);
    m_checked.clear();
    m_check.reset();
    m_installError.clear();
    look();
}

void ShaderCostSetupDialog::close() {
    m_isOpen = false;
    scheduler().cancel(m_nextLook);
    if (m_check) m_check->cancel();
    m_check.reset();
    // an unpacking under way goes on: it ends by itself, and the next look finds it
}

shadercost::ToolSearch ShaderCostSetupDialog::search() const {
    shadercost::ToolSearch search = shadercost::ShaderCostService::searchFor(m_project);
    search.preferencePath = m_path;
    return search;
}

void ShaderCostSetupDialog::look() {
    shadercost::ShaderCostService::get().look(search(), true);
}

void ShaderCostSetupDialog::choosePath(const std::string& path) {
    if (path.empty()) return;
    m_path = path;
    if (m_pathChosen) {
        m_pathChosen(path);
    } else {
        AppSettings::setExternalToolPath("malioc", path);
        AppSettings::saveSettings();
    }
    look();
}

void ShaderCostSetupDialog::update(const shadercost::ShaderCostStatus& status) {
    using State = shadercost::ShaderCostStatus::State;
    shadercost::ShaderCostService& service = shadercost::ShaderCostService::get();
    if (m_install && m_install->done()) {
        m_installError = m_install->error() == "cancelled" ? std::string() : m_install->error();
        m_install.reset();
    }
    if (status.state != State::Ready) {
        m_checked.clear();
        m_check.reset();
        // looking again while it is open: an install made in another program appears by itself
        if (!status.detection.disabled && status.setup.supported && !service.looking() && !scheduler().isActive(m_nextLook))
            m_nextLook = scheduler().after(kLookSeconds, [this]() { if (m_isOpen) look(); }, TimeDomain::Real);
        return;
    }
    const std::string found = FileUtils::pathToUtf8(status.detection.install->executable) + " " + status.detection.install->version;
    if (m_checked == found) return;
    m_checked = found;
    shadercost::ShaderCostRequest request;
    request.specs = {shadercost::kCheckShader};
    request.gpus = {shadercost::mainGpu(shadercost::effectiveTargetGpus(m_project ? m_project->settings().getShaderCostGpus() : std::vector<shadercost::TargetGpu>()))};
    request.preferencePath = m_path;
    m_check = service.analyze(m_project, request);
}

void ShaderCostSetupDialog::show() {
    if (!m_isOpen) return;
    const char* popup = "Set Up Mali Offline Compiler##ShaderCostSetup";
    ImGui::OpenPopup(popup);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!EditorModal::begin(popup, &m_isOpen, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        if (!m_isOpen) close();
        return;
    }
    const std::shared_ptr<const shadercost::ShaderCostStatus> status = shadercost::ShaderCostService::get().status();
    update(*status);

    dialogui::beginBody(40.0f);
    ImGui::TextWrapped("Mali Offline Compiler shows what a shader costs on Mali phone GPUs, with no phone. It comes from Arm, it is free, "
                       "and it runs only on this computer.");
    drawSteps(*status);
    dialogui::endBody();
    const bool working = m_check && m_check->done() && m_check->report().complete();
    const int pressed = working ? dialogui::footer({{"Done", "ok"}}) : dialogui::footer({{"Close", "cancel"}});
    if (pressed == 0 || !m_isOpen) {
        close();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void ShaderCostSetupDialog::drawSteps(const shadercost::ShaderCostStatus& status) {
    using State = shadercost::ShaderCostStatus::State;
    const shadercost::SetupInfo& setup = status.setup;
    if (status.state == State::Unknown) {
        ImGui::Spacing();
        ImGui::TextDisabled("Looking for it...");
        return;
    }
    if (status.state == State::Missing && setup.steps.empty()) {
        // no package for this computer, or turned off: nothing here to press
        ImGui::Spacing();
        warningText(setup.message + ".");
        ImGui::TextWrapped("%s.", setup.next.c_str());
        EditorModal::message(setup.message + ". " + setup.next);
        return;
    }
    const bool ready = status.state == State::Ready;
    const shadercost::SetupStep* download = setupStep(setup, "download");
    const shadercost::SetupStep* install = setupStep(setup, "install");
    setupStepTitle(1, "Download it from Arm", ready || (download && download->done));
    if (!ready && download) {
        ImGui::TextWrapped("%s", download->text.c_str());
        if (!download->done) {
            if (EditorModal::button(ICON_FA_ARROW_UP_RIGHT_FROM_SQUARE " Open Arm's Download Page", "download_page")) openWebPage(shadercost::kMaliocDownloadPage);
            ImGui::SameLine();
        }
        if (EditorModal::button("Read the Licence", "licence")) openWebPage(shadercost::kMaliocLicenceUrl);
    }
    setupStepTitle(2, "Install it", ready);
    if (!ready && install) drawInstall(setup, *install);
    setupStepTitle(3, "The editor finds it", ready);
    drawFind(status);
    setupStepTitle(4, "Check it", m_check && m_check->done() && m_check->report().complete());
    drawCheck(status);
}

void ShaderCostSetupDialog::drawInstall(const shadercost::SetupInfo& setup, const shadercost::SetupStep& step) {
    ImGui::TextWrapped("%s", step.text.c_str());
    if (m_install) {
        const std::string text = m_install->step();
        ImGui::ProgressBar(m_install->progress(), ImVec2(ImGui::GetFontSize() * 16.0f, 0.0f), text.empty() ? "Starting..." : text.c_str());
        ImGui::SameLine();
        if (EditorModal::button("Stop", "stop")) m_install->cancel();
        getEditorHost().enqueueMainThreadTask([]() {});   // the bar moves
        return;
    }
    auto unpack = [this](const std::filesystem::path& package) {
        m_installError.clear();
        m_install = shadercost::ShaderCostService::get().installPackage(package, search());
    };
    if (setup.archive) {
        if (!setup.downloaded.empty()) {
            if (EditorModal::button("Install the Downloaded File", "install")) unpack(setup.downloaded);
            ImGui::SameLine();
        }
        if (EditorModal::button("Use Downloaded File...", "use_file")) {
            const std::string file = FileDialogs::openFileDialog(FileUtils::pathToUtf8(setup.downloaded.parent_path()), FILE_DIALOG_ALL, false);
            if (!file.empty()) unpack(FileUtils::pathFromUtf8(file));
        }
    } else if (!setup.downloaded.empty() && EditorModal::button(setup.platform.os == "windows" ? "Run the Installer" : "Open the Disk Image", "install")) {
        if (!Platform::isHeadless()) EditorSettingsWindow::openInFileManager(setup.downloaded);
    }
    if (!m_installError.empty()) {
        warningText(m_installError + ".");
        EditorModal::error(m_installError);
    }
    commandLine("install", step.command);
}

void ShaderCostSetupDialog::drawFind(const shadercost::ShaderCostStatus& status) {
    if (status.state == shadercost::ShaderCostStatus::State::Ready) {
        const shadercost::ToolInstall& install = *status.detection.install;
        const std::string text = "Found: version " + install.version + ", " + FileUtils::pathToUtf8(install.executable);
        ImGui::TextWrapped("%s", text.c_str());
        EditorModal::message(text);
    } else {
        ImGui::TextWrapped("Looking for it... This page changes by itself once it is installed. If you put it somewhere else, choose malioc or its folder.");
        EditorModal::message(status.setup.message + ". " + status.setup.next);
        // found, but it does not run
        if (status.detection.preferenceProblem.empty() && status.detection.problem.find("cannot be used") != std::string::npos) warningText(status.detection.problem + ".");
    }
    if (!status.detection.preferenceProblem.empty()) warningText("Note: " + status.detection.preferenceProblem + ".");
    if (EditorModal::button("Choose malioc...", "browse"))
        choosePath(FileDialogs::openFileDialog(m_path, FILE_DIALOG_ALL, false));
    ImGui::SameLine();
    if (EditorModal::button("Choose Its Folder...", "browse_folder"))
        choosePath(FileDialogs::openFileDialog(m_path, FILE_DIALOG_ALL, true));
}

void ShaderCostSetupDialog::drawCheck(const shadercost::ShaderCostStatus& status) {
    if (status.state != shadercost::ShaderCostStatus::State::Ready || !m_check) {
        ImGui::TextDisabled("Measures the engine's sprite shader once it is found.");
        return;
    }
    if (!m_check->done()) {
        ImGui::TextDisabled("Measuring the sprite shader...");
        return;
    }
    const std::string text = shadercost::checkResultText(m_check->report());
    if (m_check->report().complete()) {
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::TextDisabled("An estimate of the shader's work per pixel, not a time.");
        EditorModal::message("It works. " + text);
        return;
    }
    warningText(text + ".");
    EditorModal::error(text);
    if (EditorModal::button("Check Again", "check_again")) m_checked.clear();
}

}
