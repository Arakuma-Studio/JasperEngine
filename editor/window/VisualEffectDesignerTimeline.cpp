// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Visual Effect Designer's Timeline (docs/specs/VFX-visual-effects.md R64-R67, AC37): the
// TimelineBars widget on a model built each frame from the document, its edits applied through the
// typed ops with one undo step per gesture, the markers lane, the Duration field and the transport
// on the stage's clock.

#include "VisualEffectDesignerWindow.h"

#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/UIProbe.h"
#include "vfx/VfxOps.h"
#include "vfx/VfxPreviewStage.h"
#include "vfx/VfxTiming.h"
#include "vfx/VisualEffectDocument.h"
#include "vfx/designer/VfxDesignerModel.h"

#include "vfx/VfxDocumentOps.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;

const vfxedit::VfxTiming& VisualEffectDesignerWindow::timing() const {
    if (!timingCache || timingDocument != document.get() || (document && timingRev != document->rev())) {
        timingCache = std::make_shared<vfxedit::VfxTiming>(document ? vfxedit::VfxTimingTable::compute(document->doc()) : vfxedit::VfxTiming());
        timingDocument = document.get();
        timingRev = document ? document->rev() : 0;
    }
    return *timingCache;
}

timelinebars::Model VisualEffectDesignerWindow::timelineModel() const {
    if (!document) return timelinebars::Model();
    const vfx::VfxDocument& doc = document->doc();
    vfxedit::VfxTimelineState state;
    state.selected = selection.layers;
    state.playhead = (float)getTime();
    state.fps = (float)vfxedit::VfxPreviewStage::STEP_FPS;
    if (stage) {
        for (const auto& entry : doc.layers) {
            if (stage->isLayerHidden(entry.id)) state.hidden.push_back(entry.id);
        }
        state.solo = stage->getSoloLayer();
    }
    timelinebars::Model model = vfxedit::vfxTimelineModel(doc, timing(), state);
    if (stage && stage->hasLoopRange()) {
        model.loop = true;
        model.loopStart = (float)stage->getLoopStart();
        model.loopEnd = (float)stage->getLoopEnd();
    }
    return model;
}

void VisualEffectDesignerWindow::handleTimelineEdit(const timelinebars::Edit& edit) {
    if (!document) return;
    const std::string step = edit.label.empty() ? std::string("Edit Visual Effect Timeline") : edit.label;
    if (edit.phase == ui::EditPhase::None) return;
    if (edit.phase == ui::EditPhase::Begin) {
        timelineStart = std::make_unique<vfx::VfxDocument>(document->doc());
        return;
    }
    if (edit.phase == ui::EditPhase::Cancelled) {
        // Esc: the document as the gesture found it, merged into the gesture's step, which then
        // changes nothing and goes
        if (timelineStart) commit(*timelineStart, step, edit.mergeKey());
        timelineStart.reset();
        return;
    }
    // the bars as shown before this edit: a duration is written only when the edit changes it
    const timelinebars::Model shown = timelineModel();
    vfx::VfxDocument next = document->doc();
    std::string error;
    if (!vfxedit::vfxApplyTimelineEdit(next, edit, shown, &error)) {
        statusMessage = error;
        return;
    }
    const bool gesture = edit.phase == ui::EditPhase::Changing || edit.phase == ui::EditPhase::Committed;
    commit(next, step, gesture ? edit.mergeKey() : std::string());
    if (edit.phase == ui::EditPhase::Committed) timelineStart.reset();
}

void VisualEffectDesignerWindow::flushGesture(std::vector<timelinebars::Edit>& edits) {
    for (const timelinebars::Edit& edit : edits) handleTimelineEdit(edit);
    edits.clear();
}

void VisualEffectDesignerWindow::drawTimeline(float width, float height) {
    ImGui::BeginChild("##vfx_timeline", ImVec2(width, height), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    // (as a tab of a narrow window it has nothing to fold for)
    const bool folded = timelineCollapsed && !narrow;
    if (!narrow) {
        if (ImGui::Button(folded ? ICON_FA_CHEVRON_UP "##vfx_timeline_fold" : ICON_FA_CHEVRON_DOWN "##vfx_timeline_fold")) {
            timelineCollapsed = !timelineCollapsed;
            savePrefs();
        }
        ImGui::SetItemTooltip("%s", folded ? "Show the Timeline" : "Fold the Timeline to its transport");
        ImGui::SameLine();
    }
    drawTransport();
    if (!folded && document) {
        // (a read-only effect still scrubs: its commits are refused and say why)
        timelinebars::Model model = timelineModel();
        const ui::TimelineBarsResult result = timeline.draw("##vfx_timeline_bars", model, ImVec2(0.0f, 0.0f));
        if (result.playheadChanged && stage) stage->seek(model.playhead);
        // a scrub holds the clock where the pointer is
        if (result.scrubbing && stage && stage->isPlaying()) stage->pause();
        for (const timelinebars::Edit& edit : result.edits) handleTimelineEdit(edit);
        if (result.selectionChanged) {
            const std::string primary = selection.primaryLayer();
            std::vector<std::string> picked = timelinebars::selectedRows(model);
            // the primary layer stays primary while it stays selected
            selection.clear();
            for (const std::string& id : picked) {
                if (id != primary) selection.selectLayer(id, true);
            }
            if (std::find(picked.begin(), picked.end(), primary) != picked.end()) selection.selectLayer(primary, true);
        }
        if (!result.eyeToggled.empty() && stage) {
            const timelinebars::Row* row = model.findRow(result.eyeToggled);
            stage->setLayerHidden(result.eyeToggled, row ? !row->visible : !stage->isLayerHidden(result.eyeToggled));
        }
        if (!result.soloToggled.empty() && stage) stage->setSoloLayer(stage->getSoloLayer() == result.soloToggled ? std::string() : result.soloToggled);
        if (!result.contextRow.empty()) {
            menuRow = result.contextRow;
            if (!selection.hasLayer(menuRow)) selection.selectLayer(menuRow);
            ImGui::OpenPopup("##vfx_row_menu");
        }
        drawRowMenu();
    }
    ImGui::EndChild();
}

void VisualEffectDesignerWindow::drawRowMenu() {
    if (!ImGui::BeginPopup("##vfx_row_menu")) return;
    const bool editable = document && document->editable();
    std::string error;
    if (ImGui::MenuItem("Duplicate", nullptr, false, editable) && !duplicateSelection(&error)) statusMessage = error;
    if (ImGui::MenuItem("Delete", nullptr, false, editable) && !deleteSelection(&error)) statusMessage = error;
    ImGui::Separator();
    if (ImGui::MenuItem("Copy")) copySelection();
    if (ImGui::MenuItem("Paste", nullptr, false, editable) && !paste(&error)) statusMessage = error;
    ImGui::Separator();
    if (stage && ImGui::MenuItem("Solo", nullptr, stage->getSoloLayer() == menuRow)) setSolo(stage->getSoloLayer() == menuRow ? std::string() : menuRow);
    if (document) {
        const vfx::Layer* layer = document->doc().layers.find(menuRow);
        if (layer && layer->type == vfx::LayerType::Particles && ImGui::MenuItem("Open in Particle Effect") && !openInParticleEffect(menuRow, &error))
            statusMessage = error;
    }
    ImGui::EndPopup();
}

void VisualEffectDesignerWindow::drawTransport() {
    if (!stage || !document) return;
    // one row: Play stays, what has no room is behind the »
    responsive::OverflowBar bar("##vfx_transport");
    auto button = [&bar, this](const char* label, const char* name, int priority, const char* tooltip, const char* probe, const char* command) {
        bar.add(textfit::buttonWidth(label), priority,
                [=, this] {
                    if (ImGui::Button(label)) runCommand(command);
                    ImGui::SetItemTooltip("%s", tooltip);
                    if (probe) UIProbe::item(probe);
                },
                [=, this] {
                    if (ImGui::MenuItem(name)) runCommand(command);
                });
    };
    button(ICON_FA_BACKWARD_FAST "##vfx_home", "Go to Start", 60, "Go to the start (Home)", nullptr, "vfxDesigner.home");
    button(ICON_FA_BACKWARD_STEP "##vfx_step_back", "One Frame Back", 80, "One frame back (,)", "vfx_designer.step_back", "vfxDesigner.stepBack");
    button(stage->isPlaying() ? ICON_FA_PAUSE "##vfx_play" : ICON_FA_PLAY "##vfx_play", "Play or Pause", 100, "Play or pause (Space)", "vfx_designer.play",
           "vfxDesigner.playPause");
    button(ICON_FA_FORWARD_STEP "##vfx_step_forward", "One Frame On", 80, "One frame on (.)", "vfx_designer.step_forward", "vfxDesigner.stepForward");
    button(ICON_FA_FORWARD_FAST "##vfx_end", "Go to End", 55, "Go to the end (End)", nullptr, "vfxDesigner.end");

    const float checkbox = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
    bar.add(checkbox + ImGui::CalcTextSize(ICON_FA_REPEAT).x, 45,
            [this] {
                bool loop = stage->getLoop();
                if (ImGui::Checkbox(ICON_FA_REPEAT "##vfx_loop", &loop)) stage->setLoop(loop);
                ImGui::SetItemTooltip("Play again from the start (the preview only; the effect's own Loop is a document field)");
            },
            [this] {
                if (ImGui::MenuItem("Loop the Preview", nullptr, stage->getLoop())) stage->setLoop(!stage->getLoop());
            });
    auto speeds = [this] {
        for (float speed : {0.1f, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f}) {
            char label[16];
            std::snprintf(label, sizeof(label), "%gx", speed);
            if (ImGui::Selectable(label, stage->getSpeed() == speed)) stage->setSpeed(speed);
        }
    };
    const float speedWidth = responsive::em(4.5f);
    bar.add(speedWidth, 40,
            [=, this] {
                char label[16];
                std::snprintf(label, sizeof(label), "%gx", stage->getSpeed());
                ImGui::SetNextItemWidth(speedWidth);
                if (ImGui::BeginCombo("##vfx_speed", label)) {
                    speeds();
                    ImGui::EndCombo();
                }
                ImGui::SetItemTooltip("Speed");
            },
            [=] {
                if (ImGui::BeginMenu("Speed")) {
                    speeds();
                    ImGui::EndMenu();
                }
            });
    auto setRange = [this](bool on) {
        const vfx::VfxDocument& doc = document->doc();
        if (!on) {
            stage->setLoopRange(0.0, 0.0);
            return;
        }
        // the primary layer's bar, else the whole clip
        const vfx::Layer* layer = doc.layers.find(selection.primaryLayer());
        const double start = layer ? vfx::resolveStart(doc, *layer) : 0.0;
        const double end = layer ? vfx::layerEnd(doc, *layer) : doc.duration;
        stage->setLoopRange(start, std::max(end, start + 1.0 / vfxedit::VfxPreviewStage::STEP_FPS));
    };
    bar.add(checkbox + ImGui::CalcTextSize("Range").x, 30,
            [=, this] {
                bool range = stage->hasLoopRange();
                if (ImGui::Checkbox("Range##vfx_loop_range", &range)) setRange(range);
                ImGui::SetItemTooltip("Loop over a range of the clip (the selected layer's bar)");
            },
            [=, this] {
                if (ImGui::MenuItem("Loop a Range", nullptr, stage->hasLoopRange())) setRange(!stage->hasLoopRange());
            });
    if (stage->hasLoopRange()) {
        auto range = [this](float width) {
            float from = (float)stage->getLoopStart(), to = (float)stage->getLoopEnd();
            ImGui::SetNextItemWidth(width);
            if (ImGui::DragFloatRange2("##vfx_range", &from, &to, 0.01f, 0.0f, document->doc().duration, "%.2f", "%.2f s", ImGuiSliderFlags_AlwaysClamp)) {
                stage->setLoopRange(from, std::max(to, from + 0.01f));
            }
        };
        const float width = responsive::em(9.0f);
        bar.add(width, 29, [=] { range(width); }, [=] { range(responsive::em(12.0f)); });
    }
    const float fieldWidth = responsive::em(5.5f);
    auto time = [this, fieldWidth] {
        double value = getTime();
        ImGui::SetNextItemWidth(fieldWidth);
        if (ImGui::InputDouble("##vfx_time", &value, 0.0, 0.0, "%.3f s", ImGuiInputTextFlags_EnterReturnsTrue))
            setTime(std::clamp(value, 0.0, (double)document->doc().duration));
        ImGui::SetItemTooltip("The playhead, in seconds");
        UIProbe::item("vfx_designer.time");
    };
    bar.add(fieldWidth, 70, time, time);
    auto duration = [this, fieldWidth] {
        const vfx::VfxDocument& doc = document->doc();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Duration");
        ImGui::SameLine();
        if (!durationActive) durationValue = doc.duration;
        ImGui::SetNextItemWidth(fieldWidth);
        ImGui::BeginDisabled(!document->editable());
        const bool changed = ImGui::DragFloat("##vfx_duration", &durationValue, 0.01f, 0.05f, 600.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) durationDrag++;
        durationActive = ImGui::IsItemActive();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("The clip's length; bars past it are pulled inside, in the same undo step");
        UIProbe::item("vfx_designer.duration");
        if (changed && durationValue != doc.duration) {
            vfx::VfxDocument next = doc;
            if (vfxedit::clampToDuration(next, durationValue)) commit(next, "Set Visual Effect Duration", "duration." + std::to_string(durationDrag));
        }
    };
    bar.add(ImGui::CalcTextSize("Duration").x + ImGui::GetStyle().ItemSpacing.x + fieldWidth, 50, duration, duration);
    bar.draw();
}

// ---------------------------------------------------------------- the scripted gestures

bool VisualEffectDesignerWindow::dragBar(const std::string& ref, const std::string& edge, float by, bool cancel, bool detach, std::string* error) {
    const std::string id = layerId(ref);
    if (id.empty()) {
        if (error) *error = "There is no layer \"" + ref + "\" in the open effect.";
        return false;
    }
    if (!document->editable()) {
        if (error) *error = "The effect is read-only: " + document->readOnlyReason();
        return false;
    }
    timelinebars::Model model = timelineModel();
    const timelinebars::Row* row = model.findRow(id);
    if (!row) {
        if (error) *error = "The layer \"" + ref + "\" has no bar.";
        return false;
    }
    timelinebars::Gesture gesture;
    const uint32_t gestureId = scriptGesture++;
    float anchor = row->bar.start;
    if (edge == "body" || edge.empty()) {
        gesture.beginMove(model, id, anchor, gestureId);
    } else if (edge == "start") {
        gesture.beginRetime(model, id, timelinebars::Edge::Start, anchor, gestureId);
    } else if (edge == "end") {
        anchor = row->bar.start + row->bar.duration;
        gesture.beginRetime(model, id, timelinebars::Edge::End, anchor, gestureId);
    } else {
        if (error) *error = "edge is body, start or end.";
        return false;
    }
    timelinebars::View view;
    view.x1 = 1000.0f;
    timelinebars::Modifiers modifiers;
    modifiers.noSnap = true;
    modifiers.detach = detach;
    std::vector<timelinebars::Edit> edits;
    // three moves, as a pointer makes them: the commits merge into the gesture's one step
    for (int i = 1; i <= 3; i++) {
        gesture.update(model, view, anchor + by * (float)i / 3.0f, modifiers, edits);
        flushGesture(edits);
    }
    if (cancel) gesture.cancel(model, edits);
    else gesture.commit(model, edits);
    flushGesture(edits);
    return true;
}

bool VisualEffectDesignerWindow::dragMarker(const std::string& marker, float by, bool cancel, std::string* error) {
    if (!document || !document->doc().markers.contains(marker)) {
        if (error) *error = "There is no marker \"" + marker + "\" in the open effect.";
        return false;
    }
    timelinebars::Model model = timelineModel();
    const timelinebars::Marker* shown = model.findMarker(marker);
    if (!shown) return false;
    timelinebars::Gesture gesture;
    const float anchor = shown->time;
    gesture.beginMarker(model, marker, anchor, scriptGesture++);
    timelinebars::View view;
    view.x1 = 1000.0f;
    timelinebars::Modifiers modifiers;
    modifiers.noSnap = true;
    std::vector<timelinebars::Edit> edits;
    for (int i = 1; i <= 3; i++) {
        gesture.update(model, view, anchor + by * (float)i / 3.0f, modifiers, edits);
        flushGesture(edits);
    }
    if (cancel) gesture.cancel(model, edits);
    else gesture.commit(model, edits);
    flushGesture(edits);
    return true;
}

bool VisualEffectDesignerWindow::reorderLayers(const std::vector<std::string>& refsFrontFirst, std::string* error) {
    if (!document) {
        if (error) *error = "No Visual Effect is open.";
        return false;
    }
    std::vector<std::string> ids;
    for (const std::string& ref : refsFrontFirst) {
        const std::string id = layerId(ref);
        if (id.empty()) {
            if (error) *error = "There is no layer \"" + ref + "\" in the open effect.";
            return false;
        }
        ids.push_back(id);
    }
    // the layers not named keep their order after the named ones
    timelinebars::Model model = timelineModel();
    timelinebars::applyOrder(model, ids);
    timelinebars::Edit edit;
    edit.phase = ui::EditPhase::Applied;
    edit.kind = timelinebars::EditKind::Order;
    edit.label = "Reorder Layers";
    edit.order = timelinebars::rowOrder(model);
    handleTimelineEdit(edit);
    return true;
}

bool VisualEffectDesignerWindow::setDuration(float seconds, std::string* error) {
    if (!document || !(seconds > 0.0f)) {
        if (error) *error = document ? "duration is a number of seconds above 0." : "No Visual Effect is open.";
        return false;
    }
    vfx::VfxDocument next = document->doc();
    if (!vfxedit::clampToDuration(next, seconds)) return true;
    return commit(next, "Set Visual Effect Duration", std::string(), error);
}
