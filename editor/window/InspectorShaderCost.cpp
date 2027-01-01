// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/InspectorShaderCost.h"

#include "AppSettings.h"
#include "external/IconsFontAwesome6.h"
#include "imgui.h"
#include "shader/ShaderBuilder.h"
#include "window/InspectorRows.h"

namespace jasperengine::editor {

namespace {

    constexpr double kVariantSeconds = 0.25;
    constexpr size_t kVariantsKept = 64;

    void shaderCostTooltip(const std::string& text) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

}

InspectorShaderCost::InspectorShaderCost(): rows(shadercost::ShaderCostService::get()) {}

void InspectorShaderCost::row(Project* project, const Target& target, const std::function<std::optional<ShaderKey>()>& variant) {
    if (!rows.ready(project)) return;
    if (variants.size() > kVariantsKept) variants.clear();
    const auto [it, inserted] = variants.try_emplace(target);
    if (inserted || ImGui::GetTime() - it->second.asked > kVariantSeconds) it->second = {variant(), ImGui::GetTime()};
    const std::optional<ShaderKey>& key = it->second.key;
    if (!key) return;
    const std::optional<shadercost::ShaderCostRow> shown = rows.row(project, *key, ShaderBuilder::getCustomSourceRevision());
    if (!shown) return;
    inspectorrow::noteRow();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped(ICON_FA_MICROCHIP " %s", shown->text.c_str());
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) shaderCostTooltip(shown->details);
}

void InspectorShaderCost::pickerEntry(Project* project) {
    if (!rows.toolMissing(project)) return;
    ImGui::Separator();
    if (ImGui::Selectable("Set Up Shader Cost...")) setup.open(project, AppSettings::getExternalToolPath("malioc"));
    if (ImGui::IsItemHovered())
        shaderCostTooltip("Shows what each shader costs on phone GPUs, under its rows. It needs Arm's Mali Offline Compiler, a free download: "
                          "this opens the steps.");
}

void InspectorShaderCost::show() {
    setup.show();
}

}
