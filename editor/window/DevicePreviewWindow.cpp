// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "DevicePreviewWindow.h"

#include "App.h"
#include "Backend.h"
#include "Project.h"
#include "Theme.h"
#include "command/type/DeviceSettingsCmd.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "device/Device.h"
#include "device/PlatformDefaults.h"
#include "external/IconsFontAwesome6.h"
#include "settings/SettingsRegistry.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/UIProbe.h"
#include "window/GameWindow.h"

#include "imgui.h"

using namespace jasperengine;
using namespace jasperengine::editor;

DevicePreviewWindow::DevicePreviewWindow(Project* project, GameWindow* gameWindow): project(project), gameWindow(gameWindow) {
}

void DevicePreviewWindow::open() {
    windowOpen = true;
    focusRequested = true;
}

DeviceTarget DevicePreviewWindow::targetOf(const GameWindow& gameWindow) {
    const DeviceSimulation simulation = gameWindow.getDeviceSimulation();
    return {simulation.platform, simulation.tier};
}

std::string DevicePreviewWindow::summary(const DeviceTarget& target, size_t differences) {
    if (target.isThisComputer()) return "Full quality";
    return "As " + deviceTargetLabel(target) + ": " +
           (differences == 0 ? std::string("no differences") : std::to_string(differences) + (differences == 1 ? " difference" : " differences"));
}

void DevicePreviewWindow::show() {
    if (!windowOpen) return;
    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(720.0f), Theme::dpi(460.0f)), ImGuiCond_FirstUseEver);
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    bool keepOpen = true;
    if (ImGui::Begin(WINDOW_NAME, &keepOpen)) {
        const DeviceTarget target = targetOf(*gameWindow);
        drawToolbar(target);
        ImGui::Separator();
        if (target.isThisComputer()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted("Play shows the game as this computer runs it. Choose a platform to see what is different there.");
            ImGui::PopTextWrapPos();
        } else {
            const std::shared_ptr<const DeviceComparison> comparison = latestDeviceDifferences(*project, target);
            const size_t count = comparison->different;
            ImGui::PushTextWrapPos(0.0f);
            if (count == 0) ImGui::Text("Nothing in this list is different on %s.", deviceTargetLabel(target).c_str());
            else ImGui::Text("%zu %s different on %s than on this computer.", count, count == 1 ? "thing is" : "things are", deviceTargetLabel(target).c_str());
            if (const std::string note = gameWindow->getDeviceTierNote(); !note.empty()) textfit::wrappedDisabled(note.c_str());
            textfit::wrappedDisabled(deviceNotShownText());
            ImGui::PopTextWrapPos();
            drawRows(comparison->rows, target);
        }
    }
    ImGui::End();
    if (!keepOpen) windowOpen = false;
}

void DevicePreviewWindow::drawToolbar(const DeviceTarget& target) {
    responsive::Flow flow;
    const float width = Theme::dpi(170.0f);
    const std::string platform = target.platform ? DeviceNames::platformLabel(*target.platform) : "This Computer";
    flow.next(width);
    ImGui::SetNextItemWidth(flow.fieldWidth(width));
    if (ImGui::BeginCombo("##DevicePreviewPlatform", platform.c_str())) {
        gameWindow->drawDevicePlatformItems();
        ImGui::EndCombo();
    }
    if (UIProbe::enabled()) UIProbe::item("devicePreview.platform");
    ImGui::SetItemTooltip("Platform: whose quality settings the Game view and Play use, the Game view's own choice");
    const std::string tier = std::string("Tier: ") + (target.tier ? DeviceNames::tierLabel(*target.tier) : "None");
    flow.next(width);
    ImGui::SetNextItemWidth(flow.fieldWidth(width));
    if (ImGui::BeginCombo("##DevicePreviewTier", tier.c_str())) {
        gameWindow->drawDeviceTierChoices();
        ImGui::EndCombo();
    }
    if (UIProbe::enabled()) UIProbe::item("devicePreview.tier");
    ImGui::SetItemTooltip("Device Tier: how strong the device is. Auto takes the project's Forced Tier of the platform, else the simulated phone's");
    flow.nextCheckbox("Show All");
    ImGui::Checkbox("Show All", &showAll);
    if (UIProbe::enabled()) UIProbe::item("devicePreview.showAll");
    ImGui::SetItemTooltip("List what is the same on both too");
    if (!PlatformDefaults::isEqual()) {
        flow.nextButton("Equalize");
        if (ImGui::Button("Equalize")) {
            auto* command = new PlatformDefaultsCmd(project, PlatformDefaultsMode::EQUAL);
            command->setNoMerge();
            project->getProjectCommandHistory()->addCommand(command);
        }
        if (UIProbe::enabled()) UIProbe::item("devicePreview.equalize");
        ImGui::SetItemTooltip("Give every quality setting you did not set yourself one value on all platforms, chosen with phones in mind, as new projects have. "
                              "Phones and browsers draw more than today, computers less: try it on a weak phone. One undo step.");
    }
}

void DevicePreviewWindow::drawRows(const std::vector<DeviceDifference>& rows, const DeviceTarget& target) {
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("##DeviceDifferences", 5, flags, ImVec2(0.0f, 0.0f))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, 2.4f);
    ImGui::TableSetupColumn("This Computer", ImGuiTableColumnFlags_WidthStretch, 1.6f);
    ImGui::TableSetupColumn(deviceTargetLabel(target).c_str(), ImGuiTableColumnFlags_WidthStretch, 1.6f);
    ImGui::TableSetupColumn("In Play", ImGuiTableColumnFlags_WidthStretch, 0.9f);
    ImGui::TableSetupColumn("##Open", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.x);
    ImGui::TableHeadersRow();
    bool first = true;
    DeviceDifferenceKind kind = DeviceDifferenceKind::Missing;
    for (const DeviceDifference& row : rows) {
        const bool different = row.isDifferent();
        if (!different && !showAll) continue;
        if (first || row.kind != kind) {
            kind = row.kind;
            first = false;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool missing = kind == DeviceDifferenceKind::Missing;
            const std::string title = std::string(missing ? ICON_FA_TRIANGLE_EXCLAMATION " " : "") + deviceDifferenceKindLabel(kind);
            ImGui::TextColored(missing ? Theme::Colors::WarningText : Theme::Colors::SubtleText, "%s", title.c_str());
        }
        ImGui::PushID(row.id.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(row.label.c_str());
        ImGui::SetItemTooltip("%s", row.what.c_str());
        if (UIProbe::enabled()) UIProbe::item("devicePreview.row." + row.id);
        if (different) textfit::wrappedDisabled(row.what.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.here.c_str());
        ImGui::TableNextColumn();
        if (different) ImGui::TextColored(row.kind == DeviceDifferenceKind::Missing ? Theme::Colors::WarningText : Theme::Colors::PrefabText, "%s", row.there.c_str());
        else ImGui::TextDisabled("%s", row.there.c_str());
        ImGui::TableNextColumn();
        if (different) {
            if (row.notInPlay.empty()) ImGui::TextUnformatted("Shown");
            else ImGui::TextDisabled("Not shown");
            ImGui::SetItemTooltip("%s", row.notInPlay.empty() ? "Play shows this value while the Game view simulates the device" : row.notInPlay.c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::TableNextColumn();
        if (!row.setting.empty()) {
            if (ImGui::SmallButton(ICON_FA_GEAR "##Open")) Backend::getApp().showSetting(row.setting);
            if (UIProbe::enabled()) UIProbe::item("devicePreview.open." + row.id);
            const SettingRow* setting = SettingsRegistry::get().find(row.setting);
            ImGui::SetItemTooltip("Open %s", setting ? SettingsRegistry::get().location(*setting).c_str() : row.setting.c_str());
        } else {
            ImGui::TextDisabled(ICON_FA_LOCK);
            ImGui::SetItemTooltip("%s", PlatformDefaults::isEqual()
                                            ? "No project setting changes this" : "No setting of its own: Equalize above makes the ones that change the game or its look equal");
        }
        const std::vector<std::pair<std::string, mcp::Json>> equal = equalizeDeviceDifference(*project, row, target);
        if (!equal.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton(ICON_FA_EQUALS "##Equalize")) {
                auto* command = new ProjectSettingsValuesCmd(project, equal, "Equalize " + row.label);
                command->setNoMerge();
                project->getProjectCommandHistory()->addCommand(command);
            }
            if (UIProbe::enabled()) UIProbe::item("devicePreview.equalize." + row.id);
            ImGui::SetItemTooltip("Give %s this computer's value: %s", deviceTargetLabel(target).c_str(), row.here.c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}
