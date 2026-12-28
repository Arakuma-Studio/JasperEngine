// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Title Designer's toolbar and status bar (docs/specs/S82-title-designer.md R4, R9, R71, R72)

#include "TitleDesignerWindow.h"
#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"

#include "Project.h"
#include "external/IconsFontAwesome6.h"
#include "profiler/Profile.h"
#include "render/RenderUtil.h"
#include "render/SystemRender.h"
#include "titleart/TitleArtBaker.h"
#include "titleart/TitleArtRenderHost.h"
#include "titleart/TitleArtSettings.h"
#include "titleart/TitleArtSettingsCmd.h"
#include "command/CommandHistory.h"
#include "command/UndoPrompt.h"
#include "command/UndoTimeline.h"
#include "titleart/TitlePreviewQueue.h"
#include "titleart/designer/TitleCanvasView.h"
#include "util/FileUtils.h"
#include "window/DeviceProfiles.h"
#include "window/GameResolutions.h"

#include "imgui.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace ta = jasperengine::titleart;
namespace fs = std::filesystem;

namespace {

    void tooltip(const char* text) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
    }

    bool toolButton(const char* icon, const char* id, bool active, const char* tip) {
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        const bool clicked = ImGui::Button((std::string(icon) + "###" + id).c_str());
        if (active) ImGui::PopStyleColor();
        tooltip(tip);
        return clicked;
    }

    // a checkbox's width, its gap and label included
    float checkWidth(const char* label) {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
    }

}

const TitleBakeStatus& TitleDesignerWindow::bakeStatus() {
    JE_PROFILE_SCOPE("TD bakeStatus");
    const fs::path document = doc.document()->absolutePath();
    std::error_code ec;
    const auto sidecarTime = fs::last_write_time(titleArtSidecarPath(document), ec);
    const std::string key = document.string() + "|" + std::to_string(doc.changeCount()) + "|" + std::to_string(transient.revision()) + "|" +
                            (TitleArtAutoBake::get().baking(document) ? "1" : "0") + "|" +
                            std::to_string(ec ? 0 : (long long)sidecarTime.time_since_epoch().count());
    if (key != bakeStatusKey) {
        JE_PROFILE_SCOPE("TD bakeStatus compute");
        bakeStatusKey = key;
        bakeStatusCache = titleArtStatusOf(project, document, doc.committed());
        documentPasses++;
    }
    return bakeStatusCache;
}

void TitleDesignerWindow::drawToolbar() {
    JE_PROFILE_SCOPE("TD drawToolbar");
    const bool open = doc.isOpen();
    const bool editable = doc.editable();
    // document chip: name, recent list, Show in Project, Duplicate As...; dragging it into a scene
    // drops the shown file (R61)
    // the toolbar wraps onto further rows when the next item does not fit (R4)
    responsive::Flow row;
    const std::string chip = open ? fs::path(doc.document()->assetPath()).filename().string() : std::string("Open a Title Art");
    // the menu opens on the release of a click: opened on the press it took the drag (R61)
    const std::string chipShown = textfit::line(chip, row.fieldWidth(responsive::em(18.0f)) - ImGui::CalcTextSize(ICON_FA_FILE_IMAGE "  " ICON_FA_CARET_DOWN).x -
                                                          2.0f * ImGui::GetStyle().FramePadding.x);
    row.next(0.0f);
    const bool chipClicked = ImGui::Button((ICON_FA_FILE_IMAGE " " + chipShown + " " ICON_FA_CARET_DOWN "###docchip").c_str());
    if (open && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
        // the Project window's payload: the project-relative path
        const std::string payload = doc.document()->projectPath();
        ImGui::SetDragDropPayload("resource_files", payload.c_str(), payload.size() + 1);
        ImGui::Text(ICON_FA_FILE_IMAGE " %s", chip.c_str());
        ImGui::EndDragDropSource();
    } else if (chipClicked) {
        ImGui::OpenPopup("##docmenu");
    }
    tooltip(open ? "The shown Title Art: drag it into the Hierarchy or the Scene view to place it" : "Recent Title Art documents");
    if (ImGui::BeginPopup("##docmenu")) {
        if (workspace.recent().empty()) ImGui::TextDisabled("No recent Title Art");
        for (const std::string& recent : workspace.recent()) {
            if (ImGui::MenuItem(recent.c_str(), nullptr, open && recent == doc.document()->assetPath())) {
                std::string error;
                if (!this->open(project->getAssetsPath() / FileUtils::pathFromUtf8(recent), &error)) {
                    reportError(error);
                    workspace.forget(recent);
                }
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Show in Project", nullptr, false, open)) {
            project->setInspectedAsset(doc.document()->absolutePath());
        }
        if (ImGui::MenuItem("Duplicate As...", nullptr, false, open)) {
            const fs::path source = doc.document()->absolutePath();
            fs::path target = source.parent_path() / (source.stem().string() + " Copy" + ta::TITLE_ART_EXTENSION);
            for (int n = 2; fs::exists(target); n++) target = source.parent_path() / (source.stem().string() + " Copy " + std::to_string(n) + ta::TITLE_ART_EXTENSION);
            ta::TitleArtDoc copy = doc.committed();
            copy.root["guid"] = "";
            std::string error;
            const fs::path relative = fs::relative(target, project->getProjectPath());
            if (TitleArtDocument::create(project, relative.generic_string(), &copy, "Duplicate Title Art", &error)) this->open(target, &error);
            if (!error.empty()) reportError(error);
        }
        ImGui::EndPopup();
    }

    // tools (Unity's Q W E R T) and Pivot/Center (Z)
    float tools = 8.0f + ImGui::GetStyle().ItemSpacing.x + std::max(textfit::buttonWidth("Pivot"), textfit::buttonWidth("Center"));
    for (const char* icon : {ICON_FA_HAND, ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT, ICON_FA_ROTATE, ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, ICON_FA_VECTOR_SQUARE})
        tools += textfit::buttonWidth(icon);
    row.next(tools);
    if (toolButton(ICON_FA_HAND, "toolHand", currentTool == titledesigner::Tool::Hand, "Hand Tool (Q): drag to pan")) setTool(titledesigner::Tool::Hand);
    ImGui::SameLine(0, 2);
    if (toolButton(ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT, "toolMove", currentTool == titledesigner::Tool::Move, "Move Tool (W)")) setTool(titledesigner::Tool::Move);
    ImGui::SameLine(0, 2);
    if (toolButton(ICON_FA_ROTATE, "toolRotate", currentTool == titledesigner::Tool::Rotate, "Rotate Tool (E)")) setTool(titledesigner::Tool::Rotate);
    ImGui::SameLine(0, 2);
    if (toolButton(ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, "toolScale", currentTool == titledesigner::Tool::Scale, "Scale Tool (R)")) setTool(titledesigner::Tool::Scale);
    ImGui::SameLine(0, 2);
    if (toolButton(ICON_FA_VECTOR_SQUARE, "toolRect", currentTool == titledesigner::Tool::Rect, "Rect Tool (T)")) setTool(titledesigner::Tool::Rect);
    ImGui::SameLine();
    if (ImGui::Button(pivotMode ? "Pivot###pivot" : "Center###pivot")) pivotMode = !pivotMode;
    tooltip("Toggle Pivot/Center (Z): rotate and scale about the layer's position or its centre");

    // Add
    row.nextButton(ICON_FA_PLUS " Add " ICON_FA_CARET_DOWN);
    if (!editable) ImGui::BeginDisabled();
    if (ImGui::Button(ICON_FA_PLUS " Add " ICON_FA_CARET_DOWN "###add")) openAddPalette({});
    if (!editable) ImGui::EndDisabled();
    tooltip(editable ? "Add a layer, generator or effect (Ctrl+Shift+N)" : doc.readOnlyReason().c_str());

    if (!open || newerVersion()) return;
    titledesigner::DocumentView& v = view();

    // what changes only how the title is looked at: in the row where there is room, else one View
    // menu, so a small window's canvas is not under five rows of them
    if (compact) {
        row.nextButton(ICON_FA_EYE " View " ICON_FA_CARET_DOWN);
        if (ImGui::Button(ICON_FA_EYE " View " ICON_FA_CARET_DOWN "###viewoptions")) ImGui::OpenPopup("##viewoptionsmenu");
        tooltip("Preview, quality, background, device, guides and panels");
        if (ImGui::BeginPopup("##viewoptionsmenu")) {
            responsive::Form form(7.0f, 5.0f);
            drawViewOptions([&form](const char* label, float width) {
                form.row(label);
                ImGui::SetNextItemWidth(width);
            });
            drawPanelToggles();
            ImGui::EndPopup();
        }
    } else {
        drawViewOptions([&row](const char*, float width) {
            row.next(width);
            ImGui::SetNextItemWidth(width);
        });
    }

    // zoom
    const float zoomWidth = responsive::em(5.0f);
    row.next(zoomWidth);
    char zoomText[32];
    if (v.fit) std::snprintf(zoomText, sizeof(zoomText), "Fit");
    else std::snprintf(zoomText, sizeof(zoomText), "%.0f%%", xform.zoom * 100.0f);
    ImGui::SetNextItemWidth(zoomWidth);
    if (ImGui::BeginCombo("##zoomcombo", zoomText)) {
        if (ImGui::Selectable("Fit (Home)", v.fit)) fit();
        for (float z : {0.5f, 1.0f, 2.0f, 4.0f}) {
            char label[16];
            std::snprintf(label, sizeof(label), "%.0f%%", z * 100.0f);
            if (ImGui::Selectable(label, !v.fit && std::abs(v.zoom - z) < 1e-3f)) setZoom(z);
        }
        ImGui::EndCombo();
    }

    // Bake (R9)
    const TitleBakeStatus& status = bakeStatus();
    const bool baking = TitleArtAutoBake::get().baking(doc.document()->absolutePath());
    std::string bakeLabel = baking ? "Baking..." : status.allFresh() ? "Up to date" : status.anyBaked() ? "Out of date" : "Not baked";
    row.nextButton((ICON_FA_FIRE " Bake (" + bakeLabel + ")").c_str());
    if (!editable) ImGui::BeginDisabled();
    if (ImGui::Button((ICON_FA_FIRE " Bake (" + bakeLabel + ")###bake").c_str())) bake();
    if (!editable) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        std::string text = "Bake every output now (Ctrl+B)";
        for (const TitleOutputState& output : status.outputs) {
            text += "\n" + output.id + ": " + titleOutputStatusLabel(output.status) + (output.reason.empty() ? std::string() : " (" + output.reason + ")");
        }
        ImGui::SetTooltip("%s", text.c_str());
    }
    row.nextCheckbox("Auto");
    bool autoBake = project->settings().getTitleArtSettings().autoBake;
    if (ImGui::Checkbox("Auto###autobake", &autoBake)) {
        TitleArtProjectSettings next = project->settings().getTitleArtSettings();
        next.autoBake = autoBake;
        project->getProjectCommandHistory()->addCommand(new TitleArtSettingsCmd(project, project->settings().getTitleArtSettings(), next));
    }
    tooltip("Auto Bake: rebake the outputs 500 ms after the last edit (Project Settings > Title Art)");

    // lint badge (R53)
    const size_t issues = findings.size();
    char lintText[64];
    if (issues == 0) std::snprintf(lintText, sizeof(lintText), ICON_FA_CHECK " %zu checks###lint", checksRun);
    else std::snprintf(lintText, sizeof(lintText), ICON_FA_TRIANGLE_EXCLAMATION " %zu###lint", issues);
    row.nextButton(lintText);
    if (ImGui::Button(lintText)) {
        lintPopup = true;
        ImGui::OpenPopup("##lintpopup");
    }
    tooltip(issues == 0 ? "No issues found by the checks (measurements, not approval)" : "Style lint: findings with fixes");
    drawLintPopup();

    for (const titledesigner::ToolbarItemDef& item : titledesigner::toolbarItems()) {
        if (item.overflowOnly || !item.draw) continue;
        row.next(item.width ? item.width(doc) : responsive::em(5.0f));
        item.draw(doc);
    }
    if (project && project->isPlaySessionActive()) {
        const char* playing = ICON_FA_PLAY " Playing: changes are saved to the asset";
        row.nextText(playing);
        textfit::wrappedColored(ImVec4(0.4f, 0.75f, 1.0f, 1.0f), playing);
    }
}

// Preview As, Quality, Background, Device, Guides, Snap and Stats; `place` puts the next one where it
// goes and gives it its width (its label is for a menu's rows, "" for what names itself)
void TitleDesignerWindow::drawViewOptions(const std::function<void(const char* label, float width)>& place) {
    titledesigner::DocumentView& v = view();
    // Preview As (S81's Render Modes; S86 adds its tiers through the hooks)
    std::string previewLabel = v.previewAs == "baked" ? "Baked" : "Realtime";
    for (const titledesigner::PreviewModeDef& mode : titledesigner::previewModes()) {
        if (mode.id == v.previewAs) previewLabel = mode.label;
    }
    place("Preview", responsive::em(9.5f));
    if (ImGui::BeginCombo("##previewas", (compact ? previewLabel : "Preview: " + previewLabel).c_str())) {
        if (ImGui::Selectable("Realtime", v.previewAs == "realtime")) setPreviewAs("realtime");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The renderer on the working document (what a Realtime title shows)");
        if (ImGui::Selectable("Baked", v.previewAs == "baked")) setPreviewAs("baked");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The baked PNG the game ships (stale when the recipe differs)");
        for (const titledesigner::PreviewModeDef& mode : titledesigner::previewModes()) {
            if (ImGui::Selectable(mode.label.c_str(), v.previewAs == mode.id)) setPreviewAs(mode.id);
            if (ImGui::IsItemHovered() && !mode.note.empty()) ImGui::SetTooltip("%s", mode.note.c_str());
        }
        ImGui::EndCombo();
    }
    // Quality
    place("Quality", responsive::em(6.0f));
    const char* qualities[] = {"Auto", "Draft", "Full"};
    int q = (int)settings.quality;
    if (ImGui::Combo("##quality", &q, qualities, 3)) {
        settings.quality = (titledesigner::Quality)q;
        settings.qualitySet = true;
        settings.save();
    }
    tooltip("Quality: Auto renders Draft while you drag and Full when it settles");

    // Background
    static const char* const kinds[][2] = {{"checker", "Checker"}, {"black", "Black"},       {"white", "White"},           {"gray", "50% Gray"},
                                           {"color", "Color..."},  {"image", "Image..."},    {"game_scene", "Game Scene"}, {"in_context", "In Context"}};
    std::string bgLabel = v.backdrop.kind;
    for (const auto& k : kinds) {
        if (v.backdrop.kind == k[0]) bgLabel = k[1];
    }
    place("Background", responsive::em(8.5f));
    if (ImGui::BeginCombo("##background", (compact ? bgLabel : "BG: " + bgLabel).c_str())) {
        for (const auto& k : kinds) {
            const bool needsContext = std::string(k[0]) == "in_context";
            if (needsContext && !inContext) {
                ImGui::BeginDisabled();
                ImGui::Selectable(k[1], false);
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Open the title from a Title Art Renderer's Edit button");
                continue;
            }
            if (ImGui::Selectable(k[1], v.backdrop.kind == k[0])) {
                titledesigner::BackdropChoice b = v.backdrop;
                b.kind = k[0];
                if (b.kind == "game_scene" && b.scene.empty() && project) {
                    if (const SceneProject* scene = project->getSelectedScene()) b.scene = scene->filepath.generic_string();
                }
                setBackground(b);
            }
        }
        if (v.backdrop.kind == "game_scene") {
            ImGui::Separator();
            if (ImGui::Selectable(snapshotRgba.empty() ? "Snapshot" : "Refresh")) {
                std::string error;
                if (!snapshotScene(&error)) reportError(error);
            }
        }
        ImGui::EndCombo();
    }
    tooltip("The backdrop behind the title (view only: the document's own background is on the Document page)");
    // Device
    std::string deviceLabel = "None";
    if (!v.device.profile.empty()) {
        if (const DeviceProfile* p = findDeviceProfile(v.device.profile)) deviceLabel = p->name;
        else deviceLabel = v.device.profile.substr(v.device.profile.rfind(':') + 1);
    }
    const float deviceWidth = responsive::em(9.0f);
    place("Device", deviceWidth);
    const float deviceRoom = deviceWidth - ImGui::GetFrameHeight() - 2.0f * ImGui::GetStyle().FramePadding.x;
    if (ImGui::BeginCombo("##device", textfit::line(compact ? deviceLabel : "Device: " + deviceLabel, deviceRoom).c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("None", v.device.profile.empty())) {
            titledesigner::DeviceChoice d = v.device;
            d.profile.clear();
            setDevice(d);
        }
        ImGui::SeparatorText("Resolutions");
        for (const GameResolution& r : builtInGameResolutions()) {
            const std::string id = "res:" + r.name;
            if (ImGui::Selectable(gameResolutionLabel(r).c_str(), v.device.profile == id)) {
                titledesigner::DeviceChoice d = v.device;
                d.profile = id;
                setDevice(d);
            }
        }
        ImGui::SeparatorText("Devices");
        for (const DeviceProfile& p : deviceProfiles()) {
            for (const char* orientation : {"portrait", "landscape_left"}) {
                const std::string label = std::string(p.name) + (std::string(orientation) == "portrait" ? " (Portrait)" : " (Landscape)");
                if (ImGui::Selectable(label.c_str(), v.device.profile == p.id && v.device.orientation == orientation)) {
                    titledesigner::DeviceChoice d = v.device;
                    d.profile = p.id;
                    d.orientation = orientation;
                    setDevice(d);
                }
            }
        }
        if (!v.device.profile.empty()) {
            ImGui::SeparatorText("Placement");
            float height = (float)v.device.displayHeight;
            ImGui::SetNextItemWidth(Theme::dpi(140.0f));
            if (ImGui::DragFloat("Display Height", &height, 0.5f, 1.0f, v.device.displayHeightPx ? 8192.0f : 100.0f,
                                 v.device.displayHeightPx ? "%.0f px" : "%.0f %%")) {
                v.device.displayHeight = height;
            }
            ImGui::Checkbox("In pixels", &v.device.displayHeightPx);
            ImGui::TextUnformatted("Anchor");
            for (int i = 0; i < 9; i++) {
                if (i % 3) ImGui::SameLine(0, 2);
                ImGui::PushID(i);
                if (ImGui::RadioButton("##a", v.device.anchor == i)) v.device.anchor = i;
                ImGui::PopID();
            }
        }
        ImGui::EndCombo();
    }
    // Guides
    place("", textfit::buttonWidth("Guides " ICON_FA_CARET_DOWN));
    if (ImGui::Button("Guides " ICON_FA_CARET_DOWN "###guides")) ImGui::OpenPopup("##guidesmenu");
    if (ImGui::BeginPopup("##guidesmenu")) {
        ImGui::MenuItem("Rulers", nullptr, &v.rulers);
        ImGui::MenuItem("Guides", nullptr, &v.showGuides);
        ImGui::MenuItem("Safe Areas", nullptr, &v.safeAreas);
        ImGui::MenuItem("Pixel Grid", nullptr, &v.pixelGrid);
        ImGui::MenuItem("Effect Reach", nullptr, &v.effectReach);
        ImGui::Separator();
        if (ImGui::MenuItem("Clear Guides", nullptr, false, !v.guides.empty())) v.guides.clear();
        ImGui::SeparatorText("Snap Increments (Ctrl)");
        ImGui::SetNextItemWidth(Theme::dpi(100.0f));
        if (ImGui::DragFloat("Move", &settings.snapMove, 0.5f, 0.1f, 1000.0f, "%.1f px")) settings.save();
        ImGui::SetNextItemWidth(Theme::dpi(100.0f));
        if (ImGui::DragFloat("Rotate", &settings.snapRotate, 0.5f, 0.1f, 180.0f, "%.1f\xC2\xB0")) settings.save();
        ImGui::SetNextItemWidth(Theme::dpi(100.0f));
        if (ImGui::DragFloat("Scale", &settings.snapScale, 0.01f, 0.001f, 10.0f, "%.2f")) settings.save();
        ImGui::EndPopup();
    }
    place("", checkWidth("Snap"));
    ImGui::Checkbox("Snap###snap", &v.snap);
    tooltip("Snap to edges, centres, other layers and guides within 8 px (hold Ctrl for increments)");

    // Stats (R72)
    place("", checkWidth("Stats"));
    if (ImGui::Checkbox("Stats###stats", &settings.stats)) settings.save();
    tooltip("Per-pass GPU times and preview budget use (acquires GPU timing while on)");
}

void TitleDesignerWindow::drawStatusBar() {
    JE_PROFILE_SCOPE("TD drawStatusBar");
    ImGui::Separator();
    if (!doc.isOpen() || newerVersion()) {
        textfit::wrappedDisabled("Open a Title Art: double-click one in the Project window, or Assets > Create > Title Art");
        return;
    }
    // one row: what just happened first, then what the title is as far as there is room
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    bool first = true;
    // `buttons`: the width of the ones that belong to the message, after it
    auto message = [&](const ImVec4& color, const std::string& text, float buttons = 0.0f) {
        first = false;
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        textfit::text(text.c_str(), std::max(1.0f, ImGui::GetContentRegionAvail().x - (buttons > 0.0f ? buttons + ImGui::GetStyle().ItemSpacing.x : 0.0f)));
        ImGui::PopStyleColor();
    };
    auto fits = [&](float width) { return ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right; };
    auto segment = [&](const std::string& text, bool dim = true) {
        if (!first && !fits(ImGui::CalcTextSize(text.c_str()).x)) return;
        if (!first) ImGui::SameLine();
        first = false;
        if (dim) ImGui::TextDisabled("%s", text.c_str());
        else textfit::text(text.c_str());
    };
    if (!errorText.empty()) message(ImVec4(0.95f, 0.45f, 0.35f, 1.0f), ICON_FA_CIRCLE_EXCLAMATION " " + errorText);
    if (first && !renamePromptOld.empty()) {
        const float buttons = textfit::buttonWidth("Rename") + textfit::buttonWidth("Keep") + ImGui::GetStyle().ItemSpacing.x;
        message(ImGui::GetStyleColorVec4(ImGuiCol_Text), "Rename title to " + renamePromptNew + "?", buttons);
        ImGui::SameLine();
        if (ImGui::SmallButton("Rename###renametitle")) {
            commitNamed(titledesigner::editsToOps({{std::string(), "name", renamePromptNew}}), "Rename Title");
            renamePromptOld.clear();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Keep###keeptitle")) renamePromptOld.clear();
    }
    if (first && !chipText.empty()) {
        // Undo while the agent's step is the timeline's newest (it undoes that step only)
        const UndoTimeline::EntryView next = UndoTimeline::nextUndo(project->getSelectedSceneId());
        const bool undoable = chipEntry && next && next.entry->info.id == chipEntry;
        message(ImVec4(0.75f, 0.7f, 1.0f, 1.0f), ICON_FA_ROBOT " " + chipText, undoable ? textfit::buttonWidth("Undo") : 0.0f);
        if (undoable) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Undo###chipundo")) {
                std::string why;
                if (!UndoPrompt::undo(project->getSelectedSceneId(), &why)) reportError(why);
                chipText.clear();
            }
        }
    }
    if (first && !toasts.empty()) message(ImVec4(0.6f, 0.9f, 0.6f, 1.0f), toasts.back());
    if (first && !notice.empty()) message(ImVec4(1.0f, 0.8f, 0.4f, 1.0f), notice);
    if (first && textEditing()) message(ImVec4(0.6f, 0.85f, 1.0f, 1.0f), "Enter: new line \xC2\xB7 Ctrl+Enter: done \xC2\xB7 Esc: cancel");

    char line[160];
    const ta::TitleArtDoc& shown = doc.shown();
    if (TitleArtAutoBake::get().baking(doc.document()->absolutePath())) segment(ICON_FA_FIRE " Baking...", false);
    std::snprintf(line, sizeof(line), "%d \xC3\x97 %d", shown.canvasWidth(), shown.canvasHeight());
    segment(line, false);
    std::snprintf(line, sizeof(line), "%.0f%%", xform.zoom * 100.0f);
    segment(line);
    const std::vector<std::string> layers = doc.selectedLayers();
    if (!layers.empty()) {
        titledesigner::TitleRect box = layerBounds(layers.back());
        std::snprintf(line, sizeof(line), "%s %.0f \xC3\x97 %.0f", layers.size() > 1 ? (std::to_string(layers.size()) + " layers").c_str() : "selection", box.width, box.height);
        segment(line);
    }
    if (canvas) {
        const titledesigner::CanvasRenderInfo& info = canvas->info();
        if (info.busy && info.runningMs > 250.0) {
            std::snprintf(line, sizeof(line), "Rendering %u/%u passes", info.passesDone, info.passesTotal);
            segment(line, false);
        } else if (info.hasImage) {
            std::snprintf(line, sizeof(line), "%s \xC2\xB7 %.1f ms \xC2\xB7 %d \xC3\x97 %d \xC2\xB7 cached %zu of %zu layers", info.draft ? "Draft" : "Full",
                          info.lastRenderMs, info.imageWidth, info.imageHeight, info.cachedLayers, info.totalLayers);
            segment(line);
        } else if (!info.error.empty()) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.35f, 1.0f));
            textfit::text(("Render failed: " + info.error).c_str());
            ImGui::PopStyleColor();
        }
    }
    if (cursorInCanvas) {
        std::snprintf(line, sizeof(line), "x %.0f  y %.0f", cursorDoc.x, cursorDoc.y);
        segment(line);
    }
}

// The panels a strip of a window keeps out of sight (their headers would be all it shows)
void TitleDesignerWindow::drawPanelToggles() {
    if (!strip) return;
    ImGui::SeparatorText("Panels");
    if (library()) {
        if (ImGui::MenuItem("Library", nullptr, libraryNarrowOpen && !settings.libraryCollapsed)) {
            libraryNarrowOpen = settings.libraryCollapsed || !libraryNarrowOpen;
            settings.libraryCollapsed = false;
        }
    }
    for (const titledesigner::PanelDef& panel : titledesigner::panels()) {
        if (panel.region != titledesigner::PanelDef::Region::Bottom) continue;
        const bool shown = panelOpen(panel);
        if (ImGui::MenuItem(panel.title.c_str(), nullptr, shown)) panelOpenStates[panel.id] = !shown;
    }
}

void TitleDesignerWindow::drawStats() {
    if (!canvas) return;
    if (!ImGui::BeginTable("##stats", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) return;
    ImGui::TableSetupColumn("Layer / Pass");
    ImGui::TableSetupColumn("Passes");
    ImGui::TableSetupColumn("ms");
    ImGui::TableHeadersRow();
    for (const ta::NodeCost& cost : canvas->info().nodeCosts) {
        const ta::Json* layer = titledesigner::layerById(doc.shown(), cost.layerId);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(layer ? layer->value("name", std::string("?")).c_str() : cost.layerId.empty() ? "Document" : cost.layerId.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%u", cost.passes);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", cost.measuredUs / 1000.0);
    }
    const PassList passes = SystemRender::getPassList(TITLE_DESIGNER_VIEW_ID, true);
    for (const PassRecord& pass : passes.passes) {
        if (pass.hidden) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("  %s", pass.label);
        ImGui::TableNextColumn();
        ImGui::Text("%u draws", pass.draws);
        ImGui::TableNextColumn();
        if (pass.gpuValid) ImGui::Text("%.3f", pass.gpuMs);
        else ImGui::TextDisabled("-");
    }
    ImGui::EndTable();
    const TitlePreviewStats& queue = TitlePreviewQueue::editor().stats();
    const ta::RendererStats* renderer = TitleArtRenderHost::editor().stats();
    ImGui::TextDisabled("Preview queue %zu \xC2\xB7 last frame %.2f / %.1f ms \xC2\xB7 targets %.1f MB", queue.queued, queue.lastFrameMs,
                        settings.previewBudgetMs, renderer ? renderer->bytesLive / (1024.0 * 1024.0) : 0.0);
}
