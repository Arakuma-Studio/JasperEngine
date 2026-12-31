// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "SceneCheckWindow.h"

#include "App.h"
#include "Backend.h"
#include "Project.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "math/AABB.h"
#include "mcp/McpRefs.h"
#include "shortcuts/CommandCatalog.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/UIProbe.h"
#include "widget/FindingRow.h"
#include "window/SceneWindow.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <functional>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    namespace lc = jasperengine::editor::levelcheck;

    ImVec4 sceneCheckColor(lc::Status status) {
        switch (status) {
            case lc::Status::Fail: return Theme::Colors::ErrorText;
            case lc::Status::Warn: return Theme::Colors::WarningText;
            case lc::Status::Pass: default: return Theme::Colors::DisabledGreenText;
        }
    }

    const char* sceneCheckIcon(lc::Status status) {
        switch (status) {
            case lc::Status::Fail: return ICON_FA_CIRCLE_XMARK;
            case lc::Status::Warn: return ICON_FA_TRIANGLE_EXCLAMATION;
            case lc::Status::Pass: default: return ICON_FA_CIRCLE_CHECK;
        }
    }

    // "2 errors, 1 warning"
    std::string sceneCheckCounts(size_t errors, size_t warnings) {
        if (errors == 0 && warnings == 0) return "No problems";
        std::string text;
        if (errors > 0) text = std::to_string(errors) + (errors == 1 ? " error" : " errors");
        if (warnings > 0) text += (text.empty() ? "" : ", ") + std::to_string(warnings) + (warnings == 1 ? " warning" : " warnings");
        return text;
    }

    // "stacked_duplicates" -> "Stacked Duplicates"
    std::string sceneCheckRuleLabel(const std::string& rule) {
        std::string label;
        bool upper = true;
        for (char c : rule) {
            if (c == '_') {
                label += ' ';
                upper = true;
                continue;
            }
            label += upper ? (char)std::toupper((unsigned char)c) : c;
            upper = false;
        }
        return label;
    }

}

SceneCheckWindow::SceneCheckWindow(Project* project): project(project) {
}

void SceneCheckWindow::open() {
    windowOpen = true;
    focusRequested = true;
    run();
}

void SceneCheckWindow::openFor(uint32_t scene, Entity entity) {
    sceneId = scene;
    scope = entity;
    open();
}

void SceneCheckWindow::clearScope() {
    sceneId = 0;
    scope = NULL_ENTITY;
    run();
}

void SceneCheckWindow::resetForProjectSwitch() {
    sceneId = 0;
    scope = NULL_ENTITY;
    hasResult = false;
    current = lc::Result();
    fixed.clear();
    selectedId.clear();
    notice.clear();
}

void SceneCheckWindow::bindCommands(CommandCatalog& catalog) {
    auto bind = [&catalog, this](const char* id, std::function<void()> action, std::function<bool()> enabled) {
        const CommandDef* existing = catalog.find(id);
        if (!existing) return;
        CommandDef def = *existing;
        def.run = [action](const CommandArgs&) { action(); };
        def.enabled = std::move(enabled);
        def.keyGate = [this]() { return isFocused() && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive(); };
        catalog.add(std::move(def));
    };
    bind("sceneCheck.run", [this]() { open(); }, []() { return true; });
    bind("sceneCheck.fixAll", [this]() { fixAll(); }, [this]() {
        return hasResult && !lc::planFixes(current, {"all"}).fixes.empty();
    });
}

void SceneCheckWindow::setOnly(lc::Only value) {
    only = value;
    run();
}

void SceneCheckWindow::setRules(std::set<std::string> value) {
    rules = std::move(value);
    run();
}

uint32_t SceneCheckWindow::targetSceneId() const {
    if (sceneId != 0 && project->getScene(sceneId)) return sceneId;
    return project->getSelectedSceneId();
}

void SceneCheckWindow::run() {
    fixed.clear();
    const uint32_t id = targetSceneId();
    SceneProject* sceneProject = project->getScene(id);
    if (!sceneProject || !sceneProject->scene) {
        hasResult = false;
        notice = "Open a scene to check it.";
        return;
    }
    if (scope != NULL_ENTITY && !sceneProject->scene->isEntityCreated(scope)) scope = NULL_ENTITY;
    lc::Options options;
    options.scope = scope;
    options.only = only;
    options.rules.assign(rules.begin(), rules.end());
    current = lc::run(project, id, options);
    resultSceneId = id;
    hasResult = true;
    notice = current.ok() ? std::string() : current.error.message + " (" + current.error.fix + ")";
}

bool SceneCheckWindow::applySelectors(const std::vector<std::string>& selectors) {
    if (!hasResult || !current.ok()) return false;
    if (project->isAnyScenePlaying()) {
        notice = "Stop Play to fix: the check works while playing, fixes do not.";
        return false;
    }
    // the fix applies to the scene as it is now: check first, then plan on that
    run();
    const lc::FixPlan plan = lc::planFixes(current, selectors);
    if (plan.fixes.empty()) {
        notice = "Nothing to fix: the selected findings need a person.";
        return false;
    }
    const lc::Result before = current;
    std::string error;
    if (!lc::applyFixes(project, resultSceneId, before, plan, error)) {
        notice = "The fix did not apply: " + error;
        return false;
    }
    run();
    // what the fix removed stays listed as Fixed until the next Check
    for (const lc::FixAction& action : plan.fixes) {
        const bool stillThere = std::any_of(current.findings.begin(), current.findings.end(),
                                            [&](const lc::Finding& finding) { return finding.id == action.id; });
        if (stillThere) continue;
        for (const lc::Finding& finding : before.findings) {
            if (finding.id == action.id) fixed.push_back(finding);
        }
    }
    return true;
}

bool SceneCheckWindow::fixFinding(const std::string& id) {
    return applySelectors({id});
}

bool SceneCheckWindow::fixKind(const std::string& rule) {
    return applySelectors({rule});
}

bool SceneCheckWindow::fixAll() {
    return applySelectors({"all"});
}

void SceneCheckWindow::selectTarget(const lc::Finding& finding, bool frame) {
    SceneProject* sceneProject = project->getScene(resultSceneId);
    if (!sceneProject || !sceneProject->scene) return;
    Scene* scene = sceneProject->scene;
    const Entity select = finding.entity != NULL_ENTITY ? finding.entity : finding.layer;
    if (select == NULL_ENTITY || !scene->isEntityCreated(select)) return;
    project->setSelectedSceneId(resultSceneId);
    project->replaceSelectedEntities(resultSceneId, {select});
    if (!frame) return;
    SceneWindow* sceneWindow = Backend::getApp().getSceneWindow();
    if (!sceneWindow) return;
    Vector3 low, high;
    if (finding.layer != NULL_ENTITY && scene->isEntityCreated(finding.layer) &&
        lc::cellsWorldBounds(scene, finding.layer, finding.cells, low, high)) {
        sceneWindow->frameBounds(resultSceneId, AABB(low, high));
    } else {
        sceneWindow->frameEntities(resultSceneId, resultSceneId, {select});
    }
}

void SceneCheckWindow::show() {
    if (!windowOpen) return;
    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(720.0f), Theme::dpi(460.0f)), ImGuiCond_FirstUseEver);
    if (focusRequested) {
        ImGui::SetNextWindowFocus();
        focusRequested = false;
    }
    bool keepOpen = true;
    if (ImGui::Begin(WINDOW_NAME, &keepOpen)) {
        focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        // a scene closed or switched under a whole-scene check: check the selected one
        if (hasResult && sceneId == 0 && resultSceneId != project->getSelectedSceneId()) run();
        drawToolbar();
        if (!notice.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::WarningText);
            ImGui::TextWrapped("%s", notice.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::Separator();
        drawFindings();
    } else {
        focused = false;
    }
    ImGui::End();
    if (!keepOpen) windowOpen = false;
}

void SceneCheckWindow::drawToolbar() {
    responsive::Flow flow;
    flow.nextButton(ICON_FA_LIST_CHECK " Check");
    if (ImGui::Button(ICON_FA_LIST_CHECK " Check")) run();
    if (UIProbe::enabled()) UIProbe::item("sceneCheck.check");
    ImGui::SetItemTooltip("Check the scene again (%s)", CommandCatalog::editor().menuShortcutText("sceneCheck.run").c_str());
    static const char* const scopes[] = {"Scene", "Visible Only", "Selection Only"};
    int index = (int)only;
    flow.next(Theme::dpi(130.0f));
    ImGui::SetNextItemWidth(flow.fieldWidth(Theme::dpi(130.0f)));
    if (ImGui::Combo("##SceneCheckOnly", &index, scopes, 3)) setOnly((lc::Only)index);
    ImGui::SetItemTooltip("Scene: every GameObject. Visible Only: active ones the Scene view's camera sees. Selection Only: the "
                          "selected GameObjects and their children");
    const std::string rulesLabel = rules.empty() ? std::string("Default Rules") : std::to_string(rules.size()) + (rules.size() == 1 ? " Rule" : " Rules");
    flow.nextButton(rulesLabel.c_str());
    if (ImGui::Button((rulesLabel + "##SceneCheckRules").c_str())) ImGui::OpenPopup("##SceneCheckRulesPopup");
    ImGui::SetItemTooltip("Choose what to look for");
    if (ImGui::BeginPopup("##SceneCheckRulesPopup")) {
        bool changed = false;
        std::set<std::string> next = rules;
        if (next.empty()) {
            for (const std::string& id : lc::ruleIds()) {
                if (!lc::isOptInRule(id)) next.insert(id);
            }
        }
        for (const std::string& id : lc::ruleIds()) {
            // reachable needs a start and movement: check_level's
            if (id == "reachable") continue;
            bool on = next.count(id) != 0;
            if (ImGui::Checkbox(sceneCheckRuleLabel(id).c_str(), &on)) {
                if (on) next.insert(id);
                else next.erase(id);
                changed = true;
            }
        }
        if (ImGui::SmallButton("Default")) {
            next.clear();
            changed = true;
        }
        if (changed) setRules(next);
        ImGui::EndPopup();
    }
    if (scope != NULL_ENTITY) {
        SceneProject* sceneProject = project->getScene(resultSceneId);
        const std::string where = sceneProject ? mcp::McpRefs::entityPath(sceneProject, scope) : std::string("?");
        const std::string label = ICON_FA_XMARK " " + where;
        const float width = flow.fieldWidth(textfit::buttonWidth(label.c_str()));
        flow.next(width);
        const std::string shown = ICON_FA_XMARK " " + responsive::middle(where, width - textfit::buttonWidth(ICON_FA_XMARK " "));
        if (ImGui::Button((shown + "##SceneCheckScope").c_str(), ImVec2(width, 0.0f))) clearScope();
        ImGui::SetItemTooltip("Checking %s only; click to check the whole scene", where.c_str());
    }
    if (!hasResult || !current.ok()) return;
    const std::string verdict = std::string(sceneCheckIcon(current.verdict)) + " " +
                                sceneCheckCounts(current.count(lc::Status::Fail), current.count(lc::Status::Warn));
    flow.nextText(verdict.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(sceneCheckColor(current.verdict), "%s", verdict.c_str());
    const size_t fixable = lc::planFixes(current, {"all"}).fixes.size();
    const std::string fixLabel = "Fix All (" + std::to_string(fixable) + ")";
    flow.nextButton(fixLabel.c_str());
    ImGui::BeginDisabled(fixable == 0);
    if (ImGui::Button(fixLabel.c_str())) fixAll();
    if (UIProbe::enabled()) UIProbe::item("sceneCheck.fixAll");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", fixable == 0 ? "Nothing the check can fix by itself" : "Apply every fix the check can make, as one undo step");
    }
}

// A rule's findings in a narrow panel: where and what under each other, the fix at the first line's end
void SceneCheckWindow::drawFindingBlocks(const std::string& rule, std::string& fixId) {
    SceneProject* sceneProject = project->getScene(resultSceneId);
    const float buttons = textfit::buttonWidth("Can't Fix") + ImGui::GetStyle().ItemSpacing.x;
    for (const lc::Finding& finding : current.findings) {
        if (finding.rule != rule) continue;
        const Entity target = finding.entity != NULL_ENTITY ? finding.entity : finding.layer;
        const std::string where = sceneProject && target != NULL_ENTITY ? mcp::McpRefs::entityPath(sceneProject, target) : std::string("Scene");
        if (ui::findingRow(sceneCheckIcon(finding.status), sceneCheckColor(finding.status), finding.message.rfind(where, 0) == 0 ? finding.message : where + "\n" + finding.message, "##" + finding.id, buttons,
                           selectedId == finding.id)) {
            selectedId = finding.id;
            selectTarget(finding, ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
        }
        if (UIProbe::enabled()) UIProbe::item("sceneCheck.row." + finding.id);
        ImGui::SetItemTooltip("%s\nDouble-click to select and frame it", finding.id.c_str());
        ImGui::SameLine();
        if (finding.fixable()) {
            if (ImGui::SmallButton(("Fix##" + finding.id).c_str())) fixId = finding.id;
            ImGui::SetItemTooltip("%s (one undo step)", finding.fixAction.c_str());
        } else {
            ImGui::TextColored(Theme::Colors::SubtleText, "Can't Fix");
            ImGui::SetItemTooltip("%s", finding.fix.c_str());
        }
    }
    for (const lc::Finding& finding : fixed) {
        if (finding.rule != rule) continue;
        ImGui::TextColored(Theme::Colors::DisabledGreenText, ICON_FA_CHECK " Fixed");
        textfit::wrappedDisabled(finding.fixAction.c_str());
    }
}

void SceneCheckWindow::drawFindings() {
    if (!hasResult || !current.ok()) return;
    if (!current.notRun.empty()) textfit::wrappedDisabled("Screen Shapes did not run: it checks the scene in Edit mode");
    if (current.findings.empty() && fixed.empty()) {
        const std::string checked = (scope != NULL_ENTITY ? std::string("Checked one GameObject and its children") : only == lc::Only::Visible ? std::string("Checked what the Scene view shows")
                                     : only == lc::Only::Selection ? std::string("Checked the selected GameObjects") : std::string("Checked the whole scene")) +
                                    " with " + std::to_string(current.rules.size()) + (current.rules.size() == 1 ? " rule." : " rules.");
        responsive::emptyState(ICON_FA_CIRCLE_CHECK, "No problems found", checked.c_str());
        return;
    }
    std::string fixId, fixRule;
    ImGui::BeginChild("##SceneCheckFindings");
    for (const lc::RuleSummary& rule : current.rules) {
        size_t fixedHere = 0;
        for (const lc::Finding& finding : fixed) fixedHere += finding.rule == rule.rule ? 1 : 0;
        if (rule.findings == 0 && fixedHere == 0) continue;
        ImGui::PushStyleColor(ImGuiCol_Text, sceneCheckColor(rule.status));
        const std::string header = std::string(sceneCheckIcon(rule.status)) + " " + sceneCheckRuleLabel(rule.rule) + "  (" +
                                   std::to_string(rule.findings) + ")###rule_" + rule.rule;
        const bool openRule = Theme::foldoutHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        ImGui::PopStyleColor();
        if (!openRule) continue;
        size_t fixableHere = 0;
        for (const lc::Finding& finding : current.findings) fixableHere += finding.rule == rule.rule && finding.fixable() ? 1 : 0;
        if (fixableHere > 1) {
            if (ImGui::SmallButton(("Fix All of Kind (" + std::to_string(fixableHere) + ")##kind_" + rule.rule).c_str())) fixRule = rule.rule;
            ImGui::SetItemTooltip("Fix every %s finding, as one undo step", sceneCheckRuleLabel(rule.rule).c_str());
        }
        if (ImGui::GetContentRegionAvail().x < responsive::em(34.0f)) {
            drawFindingBlocks(rule.rule, fixId);
            continue;
        }
        if (!ImGui::BeginTable(("##findings_" + rule.rule).c_str(), 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
            continue;
        ImGui::TableSetupColumn("GameObject", ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Problem", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, Theme::dpi(90.0f));
        ImGui::TableHeadersRow();
        SceneProject* sceneProject = project->getScene(resultSceneId);
        for (const lc::Finding& finding : current.findings) {
            if (finding.rule != rule.rule) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const Entity target = finding.entity != NULL_ENTITY ? finding.entity : finding.layer;
            const std::string where = sceneProject && target != NULL_ENTITY ? mcp::McpRefs::entityPath(sceneProject, target) : std::string("Scene");
            ImGui::PushStyleColor(ImGuiCol_Text, sceneCheckColor(finding.status));
            const std::string label = std::string(sceneCheckIcon(finding.status)) + " " +
                                      responsive::middle(where, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(ICON_FA_CIRCLE_XMARK " ").x) + "##" + finding.id;
            if (ImGui::Selectable(label.c_str(), selectedId == finding.id, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns)) {
                selectedId = finding.id;
                selectTarget(finding, ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
            }
            if (UIProbe::enabled()) {
                // the row's part in its first column (the selectable spans the row, past the column's clip)
                const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                const ImVec2 clipMin = ImGui::GetWindowDrawList()->GetClipRectMin(), clipMax = ImGui::GetWindowDrawList()->GetClipRectMax();
                UIProbe::rect("sceneCheck.row." + finding.id, std::max(min.x, clipMin.x), std::max(min.y, clipMin.y),
                              std::min(max.x, clipMax.x), std::min(max.y, clipMax.y));
            }
            ImGui::PopStyleColor();
            ImGui::SetItemTooltip("%s\n%s\nDouble-click to select and frame it", where.c_str(), finding.id.c_str());
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", finding.message.c_str());
            ImGui::TableNextColumn();
            if (finding.fixable()) {
                if (ImGui::SmallButton(("Fix##" + finding.id).c_str())) fixId = finding.id;
                ImGui::SetItemTooltip("%s (one undo step)", finding.fixAction.c_str());
            } else {
                ImGui::TextColored(Theme::Colors::SubtleText, "Can't Fix");
                ImGui::SetItemTooltip("%s", finding.fix.c_str());
            }
        }
        for (const lc::Finding& finding : fixed) {
            if (finding.rule != rule.rule) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            textfit::wrappedDisabled(finding.id.c_str());
            ImGui::TableNextColumn();
            textfit::wrappedDisabled(finding.fixAction.c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(Theme::Colors::DisabledGreenText, ICON_FA_CHECK " Fixed");
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    if (!fixId.empty()) fixFinding(fixId);
    else if (!fixRule.empty()) fixKind(fixRule);
}
