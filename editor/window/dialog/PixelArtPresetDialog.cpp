// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "PixelArtPresetDialog.h"
#include "DialogFrame.h"
#include "settings/SettingsRegistry.h"

#include "Project.h"
#include "Theme.h"
#include "window/EditorModal.h"

#include "imgui.h"

#include <algorithm>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace px = jasperengine::editor::pixelart;

void PixelArtPresetDialog::open(){
    requested = true;
    dirty = true;
    result.clear();
    // R2's default; the dialog shows what the project has as the current value
    pixelsPerUnit = 1;
}

px::PixelArtPresetOptions PixelArtPresetDialog::options() const{
    px::PixelArtPresetOptions o;
    const std::vector<px::PixelArtScreen>& sizes = px::presetBaseResolutions();
    if (baseIndex >= 0 && baseIndex < (int)sizes.size()){
        o.baseWidth = sizes[(size_t)baseIndex].width;
        o.baseHeight = sizes[(size_t)baseIndex].height;
    }else{
        o.baseWidth = std::clamp(customWidth, 16, 4096);
        o.baseHeight = std::clamp(customHeight, 16, 4096);
    }
    o.integerExpand = scalingIndex == 1;
    o.pixelsPerUnit = std::clamp(pixelsPerUnit, 1, 256);
    o.windowScale = std::clamp(windowScale, 2, 8);
    o.addCameras = addCameras;
    o.convertTextures = convertTextures;
    o.pointReferences = pointReferences;
    return o;
}

namespace {

    // A change in the words of the settings pages: "Graphics > Canvas Width", "tiles/world.png: Texture Import"
    std::string presetChangeLabel(const px::FixChange& change){
        if (change.target == "project"){
            const SettingRow* row = SettingsRegistry::get().find(change.field);
            return row ? row->page + " > " + row->label : change.field;
        }
        std::string field = change.field;
        if (field == "import.textureImporter" || field.rfind("import.", 0) == 0) field = "Texture Import";
        return change.target + ": " + field;
    }

    // "fit_width" -> "Fit Width", "pixelArt" -> "Pixel Art"
    std::string presetWords(const std::string& name){
        std::string text;
        for (char c : name){
            const bool start = text.empty() || text.back() == ' ';
            if (c == '_'){
                text += ' ';
                continue;
            }
            if (std::isupper((unsigned char)c) && !start) text += ' ';
            text += start ? (char)std::toupper((unsigned char)c) : c;
        }
        return text;
    }

    // A value as words; of a group of values, the ones `other` does not have the same
    std::string presetValueText(const mcp::Json& value, const mcp::Json& other){
        if (value.is_null()) return "None";
        if (value.is_boolean()) return value.get<bool>() ? "On" : "Off";
        if (value.is_string()) return presetWords(value.get<std::string>());
        if (!value.is_object()) return value.dump();
        std::string text;
        for (const auto& [key, member] : value.items()){
            if (other.is_object() && other.contains(key) && other[key] == member) continue;
            text += (text.empty() ? "" : "\n") + presetWords(key) + ": " + presetValueText(member, mcp::Json());
        }
        return text.empty() ? "The same" : text;
    }

}

void PixelArtPresetDialog::draw(){
    if (requested){
        ImGui::OpenPopup(POPUP_NAME);
        requested = false;
    }
    responsive::dialogSize(ImVec2(48.0f, 36.0f), ImVec2(22.0f, 14.0f));
    visible = EditorModal::begin(POPUP_NAME, nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!visible)
        return;

    // the options scroll in a short window; the buttons do not
    ImGui::BeginChild("##PresetBody", ImVec2(0.0f, -responsive::dialogFooterHeight()));
    responsive::Form form(12.0f);
    std::vector<std::string> bases;
    for (const px::PixelArtScreen& size : px::presetBaseResolutions())
        bases.push_back(std::to_string(size.width) + "x" + std::to_string(size.height));
    bases.push_back("Custom");
    form.row("Base Resolution");
    if (EditorModal::combo("##Base Resolution", "base_resolution", &baseIndex, bases)) dirty = true;
    if (baseIndex == (int)bases.size() - 1){
        form.row("Width");
        if (EditorModal::inputInt("##PresetCustomWidth", "custom_width", &customWidth)) dirty = true;
        form.row("Height");
        if (EditorModal::inputInt("##PresetCustomHeight", "custom_height", &customHeight)) dirty = true;
    }
    form.row("Scaling");
    if (EditorModal::combo("##Scaling", "scaling", &scalingIndex, {"Integer (Letterbox)", "Integer (Expand)"})) dirty = true;
    form.row("Pixels Per Unit");
    if (EditorModal::inputInt("##Pixels Per Unit", "pixels_per_unit", &pixelsPerUnit)) dirty = true;
    std::vector<std::string> scales;
    for (int k = 2; k <= 8; k++) scales.push_back(std::to_string(k) + "x");
    int scaleIndex = std::clamp(windowScale, 2, 8) - 2;
    form.row("Window Size");
    if (EditorModal::combo("##Window Size", "window_scale", &scaleIndex, scales)){
        windowScale = scaleIndex + 2;
        dirty = true;
    }
    if (EditorModal::checkbox("Add Pixel Perfect Cameras", "add_cameras", &addCameras)) dirty = true;
    if (EditorModal::checkbox("Import Textures as Pixel Art", "convert_textures", &convertTextures)) dirty = true;
    if (EditorModal::checkbox("Point-Filter Their References", "point_references", &pointReferences)) dirty = true;

    if (dirty){
        plan = px::planPixelArtPreset(*project, options());
        dirty = false;
    }
    const px::PresetCounts counts = px::countPresetChanges(plan);
    const std::string summary = std::to_string(plan.size()) + " change(s): " + std::to_string(counts.settings) + " setting(s), " +
                                std::to_string(counts.scenes) + " scene(s), " + std::to_string(counts.textures) + " texture(s), " +
                                std::to_string(counts.references) + " reference(s).";
    EditorModal::message(summary);
    ImGui::Separator();
    ImGui::TextWrapped("%s", summary.c_str());
    ImGui::BeginChild("##PresetChanges", ImVec2(0, std::max(ImGui::GetFontSize() * 10.0f, ImGui::GetContentRegionAvail().y)), ImGuiChildFlags_Borders);
    if (ImGui::BeginTable("##PresetTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)){
        ImGui::TableSetupColumn("Change");
        ImGui::TableSetupColumn("Current");
        ImGui::TableSetupColumn("New");
        ImGui::TableHeadersRow();
        for (const px::FixChange& change : plan){
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string what = presetChangeLabel(change);
            ImGui::TextWrapped("%s", what.c_str());
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", presetValueText(change.from, change.to).c_str());
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", presetValueText(change.to, change.from).c_str());
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::EndChild();
    if (!result.empty()){
        textfit::wrappedColored(Theme::Colors::ErrorText, result.c_str());
        EditorModal::error(result);
    }
    const int pressed = dialogui::footer({{"Apply", "ok"}, {"Cancel", "cancel"}}, plan.empty() ? "The project has these settings already." : "");
    if (pressed == 0){
        px::FixApplyReport report;
        std::string error;
        if (px::applyPixelArtPreset(*project, plan, report, error)){
            applied = true;
            ImGui::CloseCurrentPopup();
            visible = false;
        }else{
            result = "Nothing was changed: " + error;
        }
    }
    if (pressed == 1){
        ImGui::CloseCurrentPopup();
        visible = false;
    }
    ImGui::EndPopup();
}
