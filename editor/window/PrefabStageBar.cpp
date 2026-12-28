// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Prefab Mode's bar over its Scene view (Unity's breadcrumbs and Prefab Mode header): the
// stages from the scenes to the shown one, Save, Auto Save and the Context visibility

#include "SceneWindow.h"

#include "EditorHost.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "shortcuts/CommandCatalog.h"
#include "util/BidiText.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/UIUtils.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <functional>
#include <vector>

using namespace jasperengine;

namespace {

    // A breadcrumb: flat text-like button, the current one plain and not clickable
    bool crumb(const std::string& label, bool current, const ImVec4& color) {
        if (current) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(color, "%s", label.c_str());
            return false;
        }
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(color.x, color.y, color.z, color.w * 0.8f));
        const bool pressed = ImGui::Button(label.c_str());
        ImGui::PopStyleColor(2);
        return pressed;
    }

}

std::string editor::SceneWindow::getPrefabStageWindowTitle(const SceneProject& sceneProject) const {
    // one tab for Prefab Mode, named after the prefab it shows
    return std::string(ICON_FA_CUBE "  ") + BidiText::toVisual(sceneProject.name)
        + (project->prefabs().hasUnsavedPrefabStage(sceneProject.id) ? " *" : "") + PREFAB_STAGE_WINDOW_ID;
}

void editor::SceneWindow::requestExitPrefabStages(size_t depth) {
    // Deferred: the stage being drawn may be the one closing
    Project* proj = project;
    editor::getEditorHost().enqueueMainThreadTask([proj, depth]() {
        proj->prefabs().closePrefabStages(depth);
    });
}

void editor::SceneWindow::drawPrefabStageBar(SceneProject& sceneProject) {
    PrefabStage* stage = project->prefabs().getPrefabStage(sceneProject.id);
    if (!stage) {
        return;
    }
    const size_t count = project->prefabs().getPrefabStageCount();
    const size_t depth = project->prefabs().getPrefabStageDepth(sceneProject.id);

    ImGui::PushID("PrefabStageBar");
    const ImVec2 barMin = ImGui::GetCursorScreenPos();
    const float barHeight = ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.y;
    ImGui::GetWindowDrawList()->AddRectFilled(barMin,
        ImVec2(barMin.x + ImGui::GetContentRegionAvail().x, barMin.y + barHeight),
        ImGui::GetColorU32(ImGuiCol_FrameBg));

    // Back: one level up (the stage below, or the scenes)
    if (ImGui::Button(ICON_FA_ARROW_LEFT)) {
        requestExitPrefabStages(depth > 0 ? depth - 1 : 0);
    }
    if (depth > 1) {
        const PrefabStage* below = project->prefabs().getPrefabStageAt(depth - 2);
        ImGui::SetItemTooltip("Back to %s", below ? below->sceneProject.name.c_str() : "the previous prefab");
    } else {
        ImGui::SetItemTooltip("Back to the scene (exits Prefab Mode)");
    }

    // Right side: Save (Auto Save off), Auto Save, Context; in a narrow view Save stays longest and
    // the others go into the bar's menu
    const ImGuiStyle& style = ImGui::GetStyle();
    const uint32_t stageId = sceneProject.id;
    const bool autoSave = project->prefabs().isPrefabAutoSave();
    const bool unsaved = project->prefabs().hasUnsavedPrefabStage(stageId);
    // Auto Save never writes over an asset that did not load completely
    const bool degraded = project->prefabs().isPrefabStageDegraded(stageId);
    static const char* const visibilityNames[] = {"Normal", "Gray", "Hidden"};
    responsive::OverflowBar bar("PrefabStageTools");
    float toolsWidth = 0.0f;
    float leastWidth = 0.0f;    // what never goes, and the menu's button
    auto add = [&](float width, int priority, std::function<void()> draw, std::function<void()> menu) {
        toolsWidth += width + style.ItemSpacing.x;
        if (priority >= 3) leastWidth += width + style.ItemSpacing.x;
        bar.add(width, priority, std::move(draw), std::move(menu));
    };
    if (autoSave && degraded) {
        add(ImGui::CalcTextSize(ICON_FA_TRIANGLE_EXCLAMATION).x, 4, [] {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(Theme::Colors::WarningText, ICON_FA_TRIANGLE_EXCLAMATION);
            ImGui::SetItemTooltip("Auto Save paused: this prefab did not load completely.\n"
                                  "Saving it would remove values this editor could not read. Save asks first.");
        }, nullptr);
    }
    if (!autoSave || degraded) {
        add(textfit::buttonWidth("Save"), 3, [this, stageId, unsaved] {
            ImGui::BeginDisabled(!unsaved);
            if (ImGui::Button("Save")) project->prefabs().savePrefabStage(stageId);
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s", unsaved ? CommandCatalog::editor().tooltip("file.save", "Save the prefab asset").c_str() : "Nothing to save");
        }, [this, stageId, unsaved] {
            if (ImGui::MenuItem("Save", CommandCatalog::editor().menuShortcutText("file.save").c_str(), false, unsaved)) project->prefabs().savePrefabStage(stageId);
        });
    }
    add(ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Auto Save").x, 2, [this, autoSave] {
        bool value = autoSave;
        if (ImGui::Checkbox("Auto Save", &value)) project->prefabs().setPrefabAutoSave(value);
        ImGui::SetItemTooltip("Save the prefab asset after each change made in Prefab Mode");
    }, [this, autoSave] {
        if (ImGui::MenuItem("Auto Save", nullptr, autoSave)) project->prefabs().setPrefabAutoSave(!autoSave);
        ImGui::SetItemTooltip("Save the prefab asset after each change made in Prefab Mode");
    });
    if (stage->inContext()) {
        const int visibility = static_cast<int>(project->prefabs().getPrefabContextVisibility());
        auto visibilityItems = [this, visibility] {
            for (int i = 0; i < 3; i++) {
                if (ImGui::MenuItem(visibilityNames[i], nullptr, visibility == i)) project->prefabs().setPrefabContextVisibility(static_cast<PrefabContextVisibility>(i));
            }
        };
        const std::string contextLabel = std::string("Context: ") + visibilityNames[visibility] + " " ICON_FA_CARET_DOWN;
        add(textfit::buttonWidth(contextLabel.c_str()), 1, [contextLabel, visibilityItems] {
            if (ImGui::Button(contextLabel.c_str())) ImGui::OpenPopup("PrefabContextVisibility");
            ImGui::SetItemTooltip("How the scene the prefab was opened from shows behind it");
            if (ImGui::BeginPopup("PrefabContextVisibility")) {
                visibilityItems();
                ImGui::EndPopup();
            }
        }, [visibilityItems] {
            if (ImGui::BeginMenu("Context")) {
                visibilityItems();
                ImGui::EndMenu();
            }
        });
    }
    leastWidth = std::min(toolsWidth, leastWidth + textfit::buttonWidth("\xC2\xBB") + style.ItemSpacing.x);

    // Breadcrumbs: Scenes > Outer > Inner. The shown prefab's name keeps the most room; the ones
    // between are a menu when the row is short
    const ImVec4 textColor = style.Colors[ImGuiCol_Text];
    const float crumbGap = Theme::dpi(2.0f);
    const float chevronWidth = ImGui::CalcTextSize(ICON_FA_CHEVRON_RIGHT).x + crumbGap * 2.0f;
    auto crumbLabel = [this](const PrefabStage& of) {
        return std::string(ICON_FA_CUBE "  ") + BidiText::toVisual(of.sceneProject.name) + (project->prefabs().hasUnsavedPrefabStage(of.sceneProject.id) ? " *" : "");
    };
    ImGui::SameLine(0, Theme::dpi(6.0f));
    const float room = ImGui::GetContentRegionAvail().x;
    const float rowEnd = ImGui::GetCursorPosX() + room;
    std::vector<size_t> shownStages;
    float crumbsWidth = textfit::buttonWidth(ICON_FA_CUBES "  Scenes");
    float lastWidth = 0.0f;
    for (size_t i = 0; i < count; i++) {
        const PrefabStage* crumbStage = project->prefabs().getPrefabStageAt(i);
        if (!crumbStage) continue;
        shownStages.push_back(i);
        lastWidth = ImGui::CalcTextSize(crumbLabel(*crumbStage).c_str()).x;
        crumbsWidth += chevronWidth + lastWidth + (i + 1 == count ? 0.0f : style.FramePadding.x * 2.0f);
    }
    const float crumbRoom = std::max(room - toolsWidth, std::min(room - leastWidth, crumbsWidth));
    const bool narrow = crumbsWidth > crumbRoom;
    std::vector<size_t> foldedStages;
    if (narrow && shownStages.size() > 2) {
        // (the outermost ones first: the one a click goes back to is worth more)
        foldedStages.assign(shownStages.begin(), shownStages.end() - 1);
        shownStages.erase(shownStages.begin(), shownStages.end() - 1);
    }
    const char* scenesLabel = narrow ? ICON_FA_CUBES "##Scenes" : ICON_FA_CUBES "  Scenes";
    const SceneProject* behind = project->getScene(project->prefabs().getSceneBehindPrefabStage(stageId));
    if (crumb(scenesLabel, false, textColor)) {
        requestExitPrefabStages(0);
    }
    ImGui::SetItemTooltip("Exit Prefab Mode%s%s", behind ? ", back to " : "", behind ? behind->name.c_str() : "");
    float used = textfit::buttonWidth(scenesLabel);
    auto chevron = [&] {
        ImGui::SameLine(0, crumbGap);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled(ICON_FA_CHEVRON_RIGHT);
        ImGui::SameLine(0, crumbGap);
        used += chevronWidth;
    };
    if (!foldedStages.empty()) {
        chevron();
        if (crumb(ICON_FA_ELLIPSIS "##PrefabCrumbs", false, textColor)) ImGui::OpenPopup("PrefabCrumbList");
        ImGui::SetItemTooltip("The prefabs this one was opened from");
        used += textfit::buttonWidth(ICON_FA_ELLIPSIS);
        if (ImGui::BeginPopup("PrefabCrumbList")) {
            for (const size_t i : foldedStages) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::MenuItem(crumbLabel(*project->prefabs().getPrefabStageAt(i)).c_str())) requestExitPrefabStages(i + 1);
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
    }
    for (const size_t i : shownStages) {
        const PrefabStage* crumbStage = project->prefabs().getPrefabStageAt(i);
        chevron();
        const bool current = i + 1 == count;
        // an outer name gives way to the shown one, down to a third of the row
        const float padding = current ? 0.0f : style.FramePadding.x * 2.0f;
        const float left = crumbRoom - used - padding;
        const float mine = current ? left : std::max(crumbRoom / 3.0f, left - chevronWidth - lastWidth);
        const std::string label = textfit::line(crumbLabel(*crumbStage), std::max(ImGui::GetFontSize() * 2.0f, mine));
        used += ImGui::CalcTextSize(label.c_str()).x + padding;
        ImGui::PushID(static_cast<int>(i));
        if (crumb(label, current, Theme::Colors::PrefabText)) {
            requestExitPrefabStages(i + 1);
        }
        ImGui::PopID();
        // a Prefab Variant: Unity's variant icon, its base in the tooltip
        const std::filesystem::path base = project->prefabs().getPrefabFileBase(crumbStage->assetPath);
        if (!base.empty()) {
            const ImVec2 itemMin = ImGui::GetItemRectMin();
            const float fontSize = ImGui::GetFontSize();
            const float iconX = itemMin.x + (current ? 0.0f : ImGui::GetStyle().FramePadding.x);
            const float iconY = itemMin.y + (ImGui::GetItemRectSize().y - fontSize) * 0.5f;
            UIUtils::drawPrefabVariantBadge(ImGui::GetWindowDrawList(), ImVec2(iconX, iconY),
                ImVec2(iconX + ImGui::CalcTextSize(ICON_FA_CUBE).x, iconY + fontSize), ImGui::GetColorU32(Theme::Colors::PrefabText));
        }
        ImGui::SetItemTooltip("%s%s%s%s", crumbStage->assetPath.generic_string().c_str(),
            base.empty() ? "" : "\nPrefab Variant of ", base.empty() ? "" : base.generic_string().c_str(),
            crumbStage->inContext() ? "\nIn Context" : "");
    }
    ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), rowEnd - toolsWidth + style.ItemSpacing.x));
    bar.draw();

    ImGui::PopID();
    ImGui::Dummy(ImVec2(0.0f, style.FramePadding.y * 0.5f));
}
