// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "ShaderCompareDialog.h"

#include "Backend.h"
#include "DialogFrame.h"
#include "Project.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "pool/ShaderPool.h"
#include "render/TextureRender.h"
#include "texture/TextureData.h"
#include "util/TextFit.h"
#include "window/EditorModal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <utility>

namespace jasperengine::editor {

namespace {

    const std::vector<std::string> kTolerances = {"Identical", "Similar"};

    std::string cyclesCell(const std::optional<double>& cycles) {
        if (!cycles) return "unknown";
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", *cycles);
        return text;
    }

    // "-50%", "same", "" without both
    std::string changeCell(const std::optional<double>& before, const std::optional<double>& after) {
        if (!before || !after) return "";
        if (*before <= 0.0) return *after > 0.0 ? "new" : "same";
        const double percent = (*after / *before - 1.0) * 100.0;
        if (std::fabs(percent) < 0.5) return "same";
        char text[32];
        std::snprintf(text, sizeof(text), "%+.0f%%", percent);
        return text;
    }

    struct VerdictLook {
        const char* icon;
        const char* title;
        ImVec4 color;
    };

    VerdictLook verdictLook(shadercost::CompareVerdict verdict) {
        switch (verdict) {
            case shadercost::CompareVerdict::Keep: return {ICON_FA_CIRCLE_CHECK, "Keep: cheaper, and it looks the same", ImGui::GetStyleColorVec4(ImGuiCol_CheckMark)};
            case shadercost::CompareVerdict::Review: return {ICON_FA_TRIANGLE_EXCLAMATION, "Review: cheaper, with something to look at", Theme::Colors::WarningText};
            case shadercost::CompareVerdict::Revert: break;
        }
        return {ICON_FA_CIRCLE_XMARK, "Revert: not better than before", Theme::Colors::ErrorText};
    }

}

void ShaderCompareDialog::open(Project* target, const std::string& name, std::vector<ShaderKey> keys, uint32_t scene) {
    if (windowOpen || keys.empty()) return;
    project = target;
    shader = name;
    variants = std::move(keys);
    if (variants.size() > shadercost::kCompareVariants) variants.resize(shadercost::kCompareVariants);
    sceneId = scene;
    choices = shadercost::compareChoices(project, shader, ShaderPool::getShaderTypeFromKey(variants.front()));
    choice = 0;
    problem.clear();
    note.clear();
    windowOpen = true;
}

void ShaderCompareDialog::start() {
    shadercost::ShaderCompareRequest request;
    request.shaders = variants;
    request.compareTo = choices[static_cast<size_t>(choice)].id;
    request.sceneId = sceneId;
    request.tolerance = tolerance == 1 ? shadercost::ImageTolerance::Similar : shadercost::ImageTolerance::Identical;
    forget();
    comparison = shadercost::ShaderComparison::start(project, request);
}

void ShaderCompareDialog::forget() {
    if (comparison) comparison->cancel();
    // its report has the float pixels of the pictures
    comparison.reset();
    releaseGpu();
    shown = false;
    problem.clear();
    note.clear();
}

void ShaderCompareDialog::close() {
    windowOpen = false;
    if (comparison) comparison->cancel();
    comparison.reset();
    shown = false;
}

void ShaderCompareDialog::releaseGpu() {
    for (Picture& picture : pictures) {
        if (picture.width > 0) picture.texture.destroy();
        picture = Picture();
    }
}

void ShaderCompareDialog::makePictures(const shadercost::ShaderCompareReport& report) {
    releaseGpu();
    shown = true;
    if (!report.ok() || report.beforeImage.empty() || report.afterImage.empty()) return;
    const auto make = [](Picture& picture, const char* label, const char* id, int width, int height, const std::vector<unsigned char>& rgba) {
        // TextureData frees what it is given
        void* pixels = std::malloc(rgba.size());
        if (!pixels) return;
        std::memcpy(pixels, rgba.data(), rgba.size());
        picture.texture.setData(id, TextureData(width, height, static_cast<unsigned int>(rgba.size()), ColorFormat::RGBA, 4, pixels));
        picture.label = label;
        picture.width = width;
        picture.height = height;
        picture.texture.getRender();
        picture.texture.releaseData();
    };
    make(pictures[0], "Before", "editor:shader_compare_before", report.beforeImage.width, report.beforeImage.height, shadercost::toRgba8(report.beforeImage));
    make(pictures[1], "After", "editor:shader_compare_after", report.afterImage.width, report.afterImage.height, shadercost::toRgba8(report.afterImage));
    const std::vector<unsigned char> difference = shadercost::differenceRgba8(report.beforeImage, report.afterImage);
    if (!difference.empty()) make(pictures[2], "Difference x8", "editor:shader_compare_difference", report.beforeImage.width, report.beforeImage.height, difference);
}

bool ShaderCompareDialog::restore() {
    std::string error;
    bool changed = false;
    problem.clear();
    note.clear();
    if (!shadercost::ShaderVersions::restore(project, comparison->report().before, error, &changed)) problem = "Nothing was restored: " + error + ".";
    else if (!changed) note = "Nothing changed: the files are that version already.";
    return changed;
}

void ShaderCompareDialog::drawPictures(const shadercost::ShaderCompareReport& report) {
    if (pictures[0].width == 0) {
        ImGui::TextDisabled("No pictures: this kind of shader is compared by its cost alone.");
        return;
    }
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float width = std::floor((ImGui::GetContentRegionAvail().x - gap * 2.0f) / 3.0f);
    bool first = true;
    for (Picture& picture : pictures) {
        if (picture.width == 0) continue;
        if (!first) ImGui::SameLine();
        first = false;
        ImGui::BeginGroup();
        ImGui::TextUnformatted(picture.label.c_str());
        const ImVec2 size(width, std::floor(width * static_cast<float>(picture.height) / static_cast<float>(picture.width)));
        TextureRender* render = picture.texture.getRender();
        if (render && render->isCreated()) ImGui::Image(ImTextureRef(Backend::getImGuiTexture(render)), size);
        else ImGui::Dummy(size);
        ImGui::EndGroup();
    }
    if (report.worst) {
        const shadercost::CompareImage& worst = report.images[*report.worst];
        const std::string text = "The view that differs most of " + std::to_string(report.images.size()) + ": " + worst.view + (worst.sixteenBits ? ", at 16 bits" : "") + ".";
        ImGui::TextDisabled("%s", textfit::line(text, ImGui::GetContentRegionAvail().x).c_str());
        ImGui::SetItemTooltip("%s", text.c_str());
    }
}

void ShaderCompareDialog::drawCosts(const shadercost::ShaderCompareReport& report) {
    const bool several = report.variants.size() > 1;
    const float rows = static_cast<float>(std::min<size_t>(report.costs.size(), 10) + 1);
    const ImVec2 size(0.0f, rows * (ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.0f) + 2.0f);
    if (!ImGui::BeginTable("##compare_costs", several ? 7 : 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp, size)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    if (several) ImGui::TableSetupColumn("Variant", 0, 3.0f);
    ImGui::TableSetupColumn("GPU", 0, 2.0f);
    ImGui::TableSetupColumn("Stage", 0, 1.2f);
    ImGui::TableSetupColumn("Before", 0, 1.0f);
    ImGui::TableSetupColumn("After", 0, 1.0f);
    ImGui::TableSetupColumn("Change", 0, 1.0f);
    ImGui::TableSetupColumn("Limited By", 0, 2.5f);
    ImGui::TableHeadersRow();
    const auto cell = [](const std::string& text) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(textfit::line(text, ImGui::GetContentRegionAvail().x).c_str());
    };
    for (const shadercost::CompareCost& cost : report.costs) {
        ImGui::TableNextRow();
        if (several) cell(report.variants[cost.variant]);
        cell(cost.gpu + (cost.gpu == report.mainGpu ? " (Main)" : ""));
        cell(cost.stage == shadercost::CostStage::Fragment ? "pixel" : "vertex");
        cell(cyclesCell(cost.before));
        cell(cyclesCell(cost.after));
        const bool counted = cost.turns == shadercost::LoopTurns::Same;
        const bool cheaper = counted && cost.before && cost.after && *cost.after < *cost.before * 0.995;
        if (cost.worse()) ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::ErrorText);
        else if (cheaper) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
        // with other loop maximums a percentage would read as a gain
        cell((counted || cost.costWorse ? changeCell(cost.before, cost.after) : "not comparable") + (cost.spillWorse ? ", spills more" : "") + (cost.occupancyWorse ? ", fewer threads" : ""));
        if (cost.worse() || cheaper) ImGui::PopStyleColor();
        cell(cost.unitBefore == cost.unitAfter || cost.unitBefore.empty() ? cost.unitAfter : cost.unitBefore + ", then " + cost.unitAfter);
    }
    ImGui::EndTable();
}

void ShaderCompareDialog::drawResult(const shadercost::ShaderCompareReport& report) {
    if (!report.ok()) {
        EditorModal::error(report.error);
        ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::ErrorText);
        ImGui::TextWrapped("%s", report.error.c_str());
        ImGui::PopStyleColor();
        return;
    }
    const VerdictLook look = verdictLook(report.verdict);
    ImGui::PushStyleColor(ImGuiCol_Text, look.color);
    ImGui::Text("%s %s", look.icon, look.title);
    ImGui::PopStyleColor();
    for (const shadercost::CompareReason& reason : report.reasons) {
        // the pictures below do not show this one: a phone may still draw it differently
        if (reason.code == "precision_unverified") {
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::WarningText);
            ImGui::TextWrapped("%s %s", ICON_FA_TRIANGLE_EXCLAMATION, reason.message.c_str());
            ImGui::PopStyleColor();
            continue;
        }
        ImGui::Bullet();
        ImGui::TextWrapped("%s", reason.message.c_str());
        if (reason.code == "loop_maximum_changed")
            ImGui::TextWrapped("If a lower maximum is the whole edit, it saves nothing while the scene's own value stays within it. "
                               "Compare again with the old maximum to see what a turn costs.");
    }
    EditorModal::message(shadercost::verdictText(report));
    ImGui::Spacing();
    drawPictures(report);
    ImGui::Spacing();
    drawCosts(report);
    ImGui::TextDisabled("Estimated cycles per pixel and per vertex, not time.");
}

void ShaderCompareDialog::show() {
    if (!windowOpen) {
        // the last frame may still have drawn them
        releaseGpu();
        return;
    }
    const bool finished = comparison && comparison->done();
    if (finished && !shown) makePictures(comparison->report());

    const char* popup = "Compare Shader##ShaderCompare";
    ImGui::OpenPopup(popup);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!EditorModal::begin(popup, &windowOpen, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        if (!windowOpen) close();
        return;
    }
    dialogui::beginBody(56.0f);
    ImGui::TextWrapped("%s as it is now, compared with an earlier version of it.", shader.c_str());
    std::vector<std::string> labels;
    for (const shadercost::CompareChoice& version : choices) labels.push_back(version.label);
    ImGui::BeginDisabled(comparison && !finished);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    if (EditorModal::combo("Compare With", "compare_with", &choice, labels)) forget();
    ImGui::SetItemTooltip("A version is kept each time its cost is measured.");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    if (EditorModal::combo("Has to Look", "tolerance", &tolerance, kTolerances)) forget();
    ImGui::SetItemTooltip("Identical: not one step of 8-bit colour more than the noise of the shader itself. Similar: a difference nobody sees at a glance.");
    ImGui::EndDisabled();

    if (comparison && finished) {
        ImGui::Separator();
        drawResult(comparison->report());
        if (!problem.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::ErrorText);
            ImGui::TextWrapped("%s", problem.c_str());
            ImGui::PopStyleColor();
        }
        if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
    } else if (comparison) {
        ImGui::Separator();
        ImGui::ProgressBar(comparison->progress(), ImVec2(-1.0f, 0.0f), comparison->step().c_str());
        EditorModal::message(comparison->step());
    }
    dialogui::endBody();

    bool ends = !windowOpen;
    if (comparison && finished && comparison->report().ok()) {
        const std::string same = comparison->report().before.sameSources(comparison->report().after) ? "Both versions are the same." : "";
        switch (dialogui::footer({{"Restore", "restore"}, {"Keep", "cancel"}}, same, false, 1)) {
            case 0: ends = restore() || ends; break;
            case 1: ends = true; break;
            default: break;
        }
    } else {
        switch (dialogui::footer({{"Compare", "ok"}, {"Cancel", "cancel"}}, comparison && !finished ? "It is comparing." : "")) {
            case 0: start(); break;
            case 1: ends = true; break;
            default: break;
        }
    }
    if (ends) {
        close();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}
