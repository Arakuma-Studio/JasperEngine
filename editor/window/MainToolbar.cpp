// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "MainToolbar.h"
#include "render/SceneRender.h"
#include "window/PhysicsPlacementWindow.h"
#include "window/ImporterFields.h"

#include "imgui_internal.h"
#include "App.h"
#include "Backend.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "util/EditorScripts.h"
#include "shortcuts/CommandCatalog.h"
#include "Out.h"
#include "recorder/CaptureScreenshotsDialog.h"
#include "recorder/RecordInput.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/dialog/EditorSettingsWindow.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;

namespace {

    // Unity's play mode tint for the Play/Pause buttons
    const ImVec4 PLAY_ACTIVE = ImVec4(0.24f, 0.45f, 0.70f, 1.00f);
    const ImVec4 PLAY_ACTIVE_HOVERED = ImVec4(0.30f, 0.52f, 0.78f, 1.00f);

    // What stays in a narrow window, the highest longest: Play, Pause and Step always
    constexpr int PIN = 1000;
    constexpr int TOOL = 400;
    constexpr int RECORD = 300;
    constexpr int SPACE = 200;
    constexpr int PHYSICS = 180;
    constexpr int BADGE = 150;
    constexpr int LAYOUT = 100;
    constexpr int SEARCH = 60;
    constexpr int SCRIPT = 50;

    bool isRunningState(editor::ScenePlayState state) {
        return state == editor::ScenePlayState::PLAYING || state == editor::ScenePlayState::PAUSED;
    }

    // Square-ish icon button with a highlighted "on" state
    bool toolbarButton(const char* label, bool on, ImVec2 size, const ImVec4* onColor = nullptr, const ImVec4* onHovered = nullptr) {
        const ImVec4 active = onColor ? *onColor : editor::Theme::Colors::ButtonActivated;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, active);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, onHovered ? *onHovered : active);
        }
        const bool pressed = ImGui::Button(label, size);
        if (on) ImGui::PopStyleColor(2);
        return pressed;
    }

}

editor::MainToolbar::MainToolbar(Project* project): project(project), scriptBadge(project) {
}

void editor::MainToolbar::runScriptTool(const std::string& id) {
    EditorMenuRunContext context;
    context.sceneId = project->getSelectedSceneId();
    for (Entity entity : project->getSelectedEntities(context.sceneId)) context.selection.push_back(entity);
    EditorScripts::get().runFromMenu(id, context);
}

//=== Play mode ===

bool editor::MainToolbar::isInPlayMode() const {
    return project->getPlaySessionSceneId() != NULL_PROJECT_SCENE;
}

bool editor::MainToolbar::isPaused() const {
    const SceneProject* sceneProject = project->getScene(project->getPlaySessionSceneId());
    return sceneProject && sceneProject->playState == ScenePlayState::PAUSED;
}

bool editor::MainToolbar::canTogglePlay() const {
    const uint32_t playSceneId = project->getPlaySessionSceneId();
    if (playSceneId != NULL_PROJECT_SCENE) {
        const SceneProject* sceneProject = project->getScene(playSceneId);
        return sceneProject && sceneProject->playState != ScenePlayState::CANCELLING
            && sceneProject->playState != ScenePlayState::SAVING;
    }
    // In Prefab Mode Play runs the scene Prefab Mode was entered from (Unity plays the open
    // scenes; the stage stays open and editable)
    const SceneProject* selected = project->getScene(project->prefabs().getSceneBehindPrefabStage(project->getSelectedSceneId()));
    return selected && selected->playState == ScenePlayState::STOPPED && !project->isAnyScenePlaying();
}

bool editor::MainToolbar::canPause() const {
    const SceneProject* sceneProject = project->getScene(project->getPlaySessionSceneId());
    return sceneProject && isRunningState(sceneProject->playState);
}

bool editor::MainToolbar::canStep() const {
    return canPause();
}

void editor::MainToolbar::togglePlay() {
    if (!canTogglePlay()) return;

    const uint32_t playSceneId = project->getPlaySessionSceneId();
    if (playSceneId != NULL_PROJECT_SCENE) {
        project->stop(playSceneId);
    } else if (ImporterPrompt::guard([this]() { togglePlay(); })) {
        // import settings edited and not applied (S53 R17): Play starts after Apply or Revert
    } else if (SceneProject* selected = project->getScene(project->prefabs().getSceneBehindPrefabStage(project->getSelectedSceneId()))) {
        project->start(selected->id);
    }
}

void editor::MainToolbar::togglePause() {
    const uint32_t playSceneId = project->getPlaySessionSceneId();
    const SceneProject* sceneProject = project->getScene(playSceneId);
    if (!sceneProject) return;

    if (sceneProject->playState == ScenePlayState::PLAYING) {
        project->pause(playSceneId);
    } else if (sceneProject->playState == ScenePlayState::PAUSED) {
        project->resume(playSceneId);
    }
}

void editor::MainToolbar::step() {
    if (!canStep()) return;
    project->step(project->getPlaySessionSceneId());
}

//=== Transform tools ===

bool editor::MainToolbar::toolSupported(const SceneProject& sceneProject, Tool tool) const {
    switch (tool) {
        case Tool::Hand:
            return true;
        case Tool::Move:
        case Tool::Rotate:
        case Tool::Scale:
            return sceneProject.sceneType != SceneType::SCENE_UI;
        case Tool::Rect:
            return sceneProject.sceneType != SceneType::SCENE_3D;
    }
    return false;
}

bool editor::MainToolbar::physicsSupported(const SceneProject& sceneProject) const {
    // 2D scenes are a later phase (Box2D)
    return sceneProject.sceneType == SceneType::SCENE_3D && toolSupported(sceneProject, Tool::Move);
}

void editor::MainToolbar::applyTool(SceneProject& sceneProject, Tool tool) const {
    SceneRender* sceneRender = sceneProject.sceneRender;
    if (!sceneRender) return;

    if (tool == Tool::Hand) {
        sceneRender->enableCursorHand();
    } else {
        // Unity has no separate select tool: every transform tool also selects
        sceneRender->enableCursorPointer();
        if (toolSupported(sceneProject, tool)) {
            ToolsLayer* toolsLayer = sceneRender->getToolsLayer();
            switch (tool) {
                case Tool::Move: toolsLayer->enableTranslateGizmo(); break;
                case Tool::Rotate: toolsLayer->enableRotateGizmo(); break;
                case Tool::Scale: toolsLayer->enableScaleGizmo(); break;
                case Tool::Rect: toolsLayer->enableObject2DGizmo(); break;
                default: break;
            }
        }
    }
    sceneProject.needUpdateRender = true;
}

editor::MainToolbar::Tool editor::MainToolbar::getTool() const {
    const SceneProject* sceneProject = project->getSelectedScene();
    if (!sceneProject || !sceneProject->sceneRender) return Tool::Move;

    if (sceneProject->sceneRender->getCursorSelected() == CursorSelected::HAND) {
        return Tool::Hand;
    }
    switch (sceneProject->sceneRender->getToolsLayer()->getGizmoSelected()) {
        case GizmoSelected::TRANSLATE: return Tool::Move;
        case GizmoSelected::ROTATE: return Tool::Rotate;
        case GizmoSelected::SCALE: return Tool::Scale;
        case GizmoSelected::OBJECT2D: return Tool::Rect;
    }
    return Tool::Move;
}

bool editor::MainToolbar::canUseTool(Tool tool) const {
    const SceneProject* sceneProject = project->getSelectedScene();
    if (!sceneProject || !sceneProject->sceneRender) return false;
    // Viewing through a camera leaves the editor tools inert
    if (sceneProject->playState == ScenePlayState::STOPPED && sceneProject->sceneRender->isPreviewCameraActive()) return false;
    return toolSupported(*sceneProject, tool);
}

void editor::MainToolbar::setTool(Tool tool) {
    if (!canUseTool(tool)) return;
    // Unity's tool is global, so every open Scene view follows it (Prefab Mode's too)
    for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
        if (sceneProject->opened) applyTool(*sceneProject, tool);
    }
    // Hand and Rect take no physics: a running gesture finishes (and commits)
    Backend::getApp().getPhysicsPlacementWindow()->toolChanged(tool == Tool::Move || tool == Tool::Rotate || tool == Tool::Scale);
}

bool editor::MainToolbar::isGlobalTransform() const {
    const SceneProject* sceneProject = project->getSelectedScene();
    return !sceneProject || !sceneProject->sceneRender || sceneProject->sceneRender->isUseGlobalTransform();
}

void editor::MainToolbar::toggleGlobalTransform() {
    const bool global = !isGlobalTransform();
    for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
        if (sceneProject->opened && sceneProject->sceneRender) {
            sceneProject->sceneRender->setUseGlobalTransform(global);
            sceneProject->needUpdateRender = true;
        }
    }
}

bool editor::MainToolbar::isPhysicsMode() const {
    return physicsMode;
}

bool editor::MainToolbar::canUsePhysics() const {
    if (project->isAnyScenePlaying()) return false;
    const SceneProject* sceneProject = project->getSelectedScene();
    if (!sceneProject || !sceneProject->sceneRender) return false;
    if (sceneProject->sceneRender->isPreviewCameraActive()) return false;
    return physicsSupported(*sceneProject);
}

void editor::MainToolbar::setPhysicsMode(bool on) {
    // off is always allowed, on only where physics works
    if (on == physicsMode || (on && !canUsePhysics())) return;
    physicsMode = on;
    for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
        if (sceneProject->opened) sceneProject->needUpdateRender = true;
    }
    Backend::getApp().getPhysicsPlacementWindow()->physicsModeChanged(on);
}

void editor::MainToolbar::togglePhysicsMode() {
    setPhysicsMode(!physicsMode);
}

//=== Play mode keys (F5 / F6 / F7) ===

void editor::MainToolbar::playOrResume() {
    if (!isInPlayMode()) {
        togglePlay();
    } else if (isPaused()) {
        togglePause();
    }
}

bool editor::MainToolbar::canPlayOrResume() const {
    return isInPlayMode() ? isPaused() : canTogglePlay();
}

void editor::MainToolbar::pauseOnly() {
    if (canPause() && !isPaused()) togglePause();
}

bool editor::MainToolbar::canStopSession() const {
    const SceneProject* sceneProject = project->getScene(project->getPlaySessionSceneId());
    return sceneProject && (isRunningState(sceneProject->playState) || sceneProject->playState == ScenePlayState::LOADING);
}

void editor::MainToolbar::stopSession() {
    if (canStopSession()) project->stop(project->getPlaySessionSceneId());
}

//=== Record Input (input-recorder-and-input-scripts R36) ===

void editor::MainToolbar::replayInput() {
    if (isInPlayMode()) return;
    const std::filesystem::path folder = recordinput::recordingsFolder(project->getProjectPath());
    std::error_code ec;
    const std::string start = FileUtils::pathToUtf8(std::filesystem::is_directory(folder, ec) ? folder : project->getProjectPath());
    const std::string file = FileDialogs::openFileDialogFiltered(start, "Input recordings and scripts", "json");
    if (file.empty()) return;
    std::string error;
    if (!recordinput::RecordInput::get().replayFile(FileUtils::pathToGenericUtf8(project->normalizeToProjectRelative(FileUtils::pathFromUtf8(file))), error))
        Out::error("Replay Input: %s", error.c_str());
}

void editor::MainToolbar::drawRecordInput(float rowHeight) {
    recordinput::RecordInput& input = recordinput::RecordInput::get();
    const recordinput::RecordInput::Button state = input.buttonState();
    using Button = recordinput::RecordInput::Button;
    static const ImVec4 RECORD_ACTIVE(0.75f, 0.12f, 0.12f, 1.0f);
    static const ImVec4 RECORD_ACTIVE_HOVERED(0.85f, 0.2f, 0.2f, 1.0f);
    const bool lit = state == Button::Armed || state == Button::Recording;
    // recording, the button says how long and how much: "REC 00:12 · 734 events"
    const std::string label = state == Button::Recording ? std::string(ICON_FA_CIRCLE_DOT " ") + input.recordingLabel() + "##Record Input"
                                                         : std::string(ICON_FA_CIRCLE_DOT "##Record Input");
    const ImVec2 size(state == Button::Recording ? 0.0f : Theme::dpi(34.0f), rowHeight);
    ImGui::BeginDisabled(state == Button::Disabled);
    if (toolbarButton(label.c_str(), lit, size, &RECORD_ACTIVE, &RECORD_ACTIVE_HOVERED)) input.toggle();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        const CommandCatalog& catalog = CommandCatalog::editor();
        switch (state) {
            case Button::Off:
                ImGui::SetTooltip("%s\nRecords the game's input into a .input.json from the next Play", catalog.tooltip("playmode.recordInput", "Record Input").c_str());
                break;
            case Button::Armed: ImGui::SetTooltip("Records from the next Play"); break;
            case Button::Recording: ImGui::SetTooltip("Stop Recording (Play goes on)"); break;
            case Button::Disabled: ImGui::SetTooltip("Record Input starts with Play: stop, turn it on, press Play"); break;
        }
    }
    ImGui::SameLine(0.0f, Theme::dpi(1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
    if (ImGui::Button(ICON_FA_CARET_DOWN "##Record Input Menu", ImVec2(Theme::dpi(16.0f), rowHeight))) ImGui::OpenPopup("RecordInputMenu");
    ImGui::PopStyleVar();
    ImGui::SetItemTooltip("Record Input menu");
    if (ImGui::BeginPopup("RecordInputMenu")) {
        recordInputItems();
        ImGui::EndPopup();
    }
}

float editor::MainToolbar::recordInputWidth() const {
    const recordinput::RecordInput& input = recordinput::RecordInput::get();
    // recording, the button says how long and how much
    const float button = input.buttonState() == recordinput::RecordInput::Button::Recording
        ? textfit::buttonWidth((std::string(ICON_FA_CIRCLE_DOT " ") + input.recordingLabel()).c_str()) : Theme::dpi(34.0f);
    return button + Theme::dpi(17.0f);
}

void editor::MainToolbar::recordInputItems() {
    recordinput::RecordInput& input = recordinput::RecordInput::get();
    const bool playing = isInPlayMode();
    if (ImGui::MenuItem("Replay Input...", nullptr, false, !playing && canTogglePlay())) replayInput();
    if (ImGui::MenuItem("Capture Screenshots...", nullptr, false, !playing)) recordinput::CaptureScreenshotsDialog::get().open("");
    if (ImGui::MenuItem("Open Recordings Folder")) {
        const std::filesystem::path folder = recordinput::recordingsFolder(project->getProjectPath());
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        EditorSettingsWindow::openInFileManager(folder);
    }
    if (input.writePendingFailed() && ImGui::MenuItem("Retry Saving Recording")) input.retryWrite();
    ImGui::Separator();
    if (ImGui::MenuItem("Record Input Settings...")) Backend::getApp().getEditorSettingsWindow().open(project, "Play Mode");
}

//=== Drawing ===

namespace {

    // One tool of the bar: drawn in it, or an entry of the "»" menu when the window has no room
    struct BarItem {
        float width = 0.0f;
        int priority = 0;
        float gap = 0.0f;                   // before it
        std::function<void()> draw;
        std::function<void()> menu;
    };

    std::string commandTooltip(const char* id) {
        const editor::CommandCatalog& catalog = editor::CommandCatalog::editor();
        const editor::CommandDef* def = catalog.find(id);
        if (!def) return std::string(id);
        std::string text = catalog.tooltip(id, def->name);
        if (!def->description.empty()) text += "\n" + def->description;
        return text;
    }

    // why a greyed-out tool does nothing now, under its tooltip
    std::string withReason(std::string text, bool disabled, const char* reason) {
        if (disabled && reason && *reason) text += std::string("\n") + reason;
        return text;
    }

    void commandItem(const char* label, const char* id, bool checked, bool enabled, const std::function<void()>& run) {
        const std::string shortcut = editor::CommandCatalog::editor().menuShortcutText(id);
        if (ImGui::MenuItem(label, shortcut.empty() ? nullptr : shortcut.c_str(), checked, enabled)) run();
    }

}

void editor::MainToolbar::show() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (!viewport) return;

    const float rowHeight = ImGui::GetFrameHeight() + Theme::dpi(2.0f);
    const ImVec2 padding = Theme::dpi(ImVec2(8.0f, 5.0f));
    const float barHeight = rowHeight + padding.y * 2.0f;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg).w > 0.0f
        ? ImGui::GetStyleColorVec4(ImGuiCol_MenuBarBg)
        : ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    const bool open = ImGui::BeginViewportSideBar("##MainToolbar", viewport, ImGuiDir_Up, barHeight, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) {
        ImGui::End();
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Theme::dpi(3.0f));

    const float one = Theme::dpi(1.0f);
    const float group = Theme::dpi(6.0f);
    const float arrow = Theme::dpi(16.0f);
    const CommandCatalog& catalog = CommandCatalog::editor();
    const SceneProject* sceneProject = project->getSelectedScene();
    const Tool current = getTool();
    const bool inPlayMode = isInPlayMode();
    const bool paused = isPaused();
    std::vector<BarItem> items;

    // Left: the transform tools
    struct ToolButton {
        Tool tool;
        const char* icon;
        const char* name;
        const char* command;    // its catalog command: the tooltip's name and shortcut
        const char* reason;     // why this scene does not take it
    };
    static const ToolButton buttons[] = {
        { Tool::Hand, ICON_FA_HAND "##ToolHand", "Hand", "tools.hand", "" },
        { Tool::Move, ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT "##ToolMove", "Move", "tools.move", "Not in a UI scene: use the Rect tool" },
        { Tool::Rotate, ICON_FA_ROTATE "##ToolRotate", "Rotate", "tools.rotate", "Not in a UI scene" },
        { Tool::Scale, ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER "##ToolScale", "Scale", "tools.scale", "Not in a UI scene" },
        { Tool::Rect, ICON_FA_VECTOR_SQUARE "##ToolRect", "Rect", "tools.rect", "For 2D and UI scenes" },
    };
    const ImVec2 toolSize(Theme::dpi(30.0f), rowHeight);
    for (const ToolButton& button : buttons) {
        const bool enabled = canUseTool(button.tool);
        const char* reason = sceneProject && !toolSupported(*sceneProject, button.tool) ? button.reason : sceneProject ? "Not while looking through a camera" : "Open a scene first";
        items.push_back({toolSize.x, TOOL, one,
            [this, &button, enabled, current, toolSize, reason]() {
                ImGui::BeginDisabled(!enabled);
                if (toolbarButton(button.icon, current == button.tool, toolSize)) setTool(button.tool);
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("%s", withReason(commandTooltip(button.command), !enabled, reason).c_str());
            },
            [this, &button, enabled, current]() { commandItem(button.name, button.command, current == button.tool, enabled, [&]() { setTool(button.tool); }); }});
    }
    // Physics (G), a modifier on the transform tools, and its panel
    // where physics can't work (2D, camera preview, Play) it can still be turned off
    const bool physicsEnabled = physicsMode || canUsePhysics();
    items.push_back({toolSize.x + one + arrow, PHYSICS, group,
        [this, toolSize, arrow, physicsEnabled, rowHeight]() {
            ImGui::BeginDisabled(!physicsEnabled);
            if (toolbarButton(ICON_FA_MAGNET "##ToolPhysics", physicsMode, toolSize, &Theme::Colors::PhysicsAccent, &Theme::Colors::PhysicsAccentHovered)) {
                togglePhysicsMode();
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Physics (G)\nMove, Rotate and Scale push the selection through a physics\n"
                                  "simulation: it slides along and stops at what it touches, then settles.\n"
                                  "Hold Space to drop, Shift-drag a selected object to snap, Esc to cancel.\n"
                                  "3D scenes, not in Play mode.");
            ImGui::SameLine(0.0f, Theme::dpi(1.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
            if (ImGui::Button(ICON_FA_CARET_DOWN "##PhysicsPanel", ImVec2(arrow, rowHeight))) {
                Backend::getApp().getPhysicsPlacementWindow()->open();
            }
            ImGui::PopStyleVar();
            ImGui::SetItemTooltip("Physics Placement settings");
        },
        [this, physicsEnabled]() {
            if (ImGui::MenuItem("Physics", "G", physicsMode, physicsEnabled)) togglePhysicsMode();
            if (ImGui::MenuItem("Physics Placement Settings...")) Backend::getApp().getPhysicsPlacementWindow()->open();
        }});
    // Global/Local handle orientation (Unity: X)
    const bool multiple = sceneProject && sceneProject->sceneRender && sceneProject->sceneRender->isMultipleEntitesSelected();
    const bool global = isGlobalTransform();
    const bool spaceEnabled = sceneProject && current != Tool::Rect && !multiple && canUseTool(Tool::Hand);
    const size_t spaceItem = items.size();
    auto spaceButton = [this, rowHeight, global, spaceEnabled, multiple](const char* label, float width) {
        ImGui::BeginDisabled(!spaceEnabled);
        if (ImGui::Button(label, ImVec2(width, rowHeight))) toggleGlobalTransform();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", withReason(commandTooltip("tools.toggleGlobalLocal") + (global ? "\nNow: Global" : "\nNow: Local"), !spaceEnabled,
                                               multiple ? "Several GameObjects are selected: always Global" : "").c_str());
    };
    items.push_back({Theme::dpi(78.0f), SPACE, Theme::dpi(10.0f),
        [spaceButton, global]() { spaceButton(global ? ICON_FA_GLOBE " Global###ToolSpace" : ICON_FA_CUBE " Local###ToolSpace", Theme::dpi(78.0f)); },
        [this, global, spaceEnabled]() { commandItem("Global Handles", "tools.toggleGlobalLocal", global, spaceEnabled, [this]() { toggleGlobalTransform(); }); }});

    // Centre: Play / Pause / Step, then the recorders and the scripts' state
    const size_t firstCentre = items.size();
    const ImVec2 playSize(Theme::dpi(34.0f), rowHeight);
    items.push_back({playSize.x, PIN, 0.0f, [this, inPlayMode, playSize, &catalog]() {
        ImGui::BeginDisabled(!canTogglePlay());
        if (toolbarButton(ICON_FA_PLAY "##MainPlay", inPlayMode, playSize, &PLAY_ACTIVE, &PLAY_ACTIVE_HOVERED)) togglePlay();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", catalog.tooltip("edit.play", inPlayMode ? "Stop" : "Play").c_str());
    }, nullptr});
    items.push_back({playSize.x, PIN, one, [this, paused, playSize, &catalog]() {
        const bool enabled = canPause();
        ImGui::BeginDisabled(!enabled);
        if (toolbarButton(ICON_FA_PAUSE "##MainPause", paused, playSize, &PLAY_ACTIVE, &PLAY_ACTIVE_HOVERED)) togglePause();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", withReason(catalog.tooltip("edit.pause", paused ? "Resume" : "Pause"), !enabled, "Only while playing").c_str());
    }, nullptr});
    items.push_back({playSize.x, PIN, one, [this, playSize, &catalog]() {
        const bool enabled = canStep();
        ImGui::BeginDisabled(!enabled);
        if (toolbarButton(ICON_FA_FORWARD_STEP "##MainStep", false, playSize)) step();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", withReason(catalog.tooltip("edit.step", "Step one frame"), !enabled, "Only while playing").c_str());
    }, nullptr});
    // the Recorder's record button (S27 R26): starts Play when needed, F10 too
    const bool recording = Backend::getApp().isRecording();
    items.push_back({playSize.x, recording ? PIN : RECORD, one, [recording, playSize, &catalog]() {
        static const ImVec4 RECORD_ACTIVE(0.75f, 0.12f, 0.12f, 1.0f);
        static const ImVec4 RECORD_ACTIVE_HOVERED(0.85f, 0.2f, 0.2f, 1.0f);
        if (toolbarButton(ICON_FA_CIRCLE "##MainRecord", recording, playSize, &RECORD_ACTIVE, &RECORD_ACTIVE_HOVERED)) Backend::getApp().toggleRecording();
        ImGui::SetItemTooltip("%s", catalog.tooltip("recorder.toggle", recording ? "Stop Recording" : "Start Recording").c_str());
    }, [recording]() {
        commandItem(recording ? "Stop Recording" : "Start Recording", "recorder.toggle", recording, true, []() { Backend::getApp().toggleRecording(); });
    }});
    // Record Input: the game's input into a .input.json (input-recorder-and-input-scripts R36)
    const recordinput::RecordInput::Button inputState = recordinput::RecordInput::get().buttonState();
    items.push_back({recordInputWidth(), inputState == recordinput::RecordInput::Button::Recording ? PIN : RECORD - 1, group,
        [this, rowHeight]() { drawRecordInput(rowHeight); },
        [this, inputState]() {
            using Button = recordinput::RecordInput::Button;
            if (ImGui::MenuItem("Record Input", nullptr, inputState == Button::Armed || inputState == Button::Recording, inputState != Button::Disabled)) {
                recordinput::RecordInput::get().toggle();
            }
            if (ImGui::BeginMenu("Record Input Options")) {
                recordInputItems();
                ImGui::EndMenu();
            }
        }});
    // the scripts' compile and reload state (S23 R40)
    items.push_back({scriptBadge.width(rowHeight), BADGE, Theme::dpi(12.0f), [this, rowHeight]() { scriptBadge.draw(rowHeight); },
        [this, rowHeight]() {
            // the badge itself: its state and its popover
            scriptBadge.draw(rowHeight);
            ImGui::SameLine(0.0f, Theme::dpi(6.0f));
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Scripts");
        }});

    // Right: Search, Layout, then the buttons project editor scripts declare (---@toolbar)
    const size_t firstRight = items.size();
    items.push_back({toolSize.x, SEARCH, 0.0f, [toolSize]() {
        if (ImGui::Button(ICON_FA_MAGNIFYING_GLASS "##MainSearch", toolSize)) Backend::getApp().openSearch();
        ImGui::SetItemTooltip("%s", commandTooltip("edit.searchAll").c_str());
    }, []() { commandItem("Search All...", "edit.searchAll", false, true, []() { Backend::getApp().openSearch(); }); }});
    const std::string& active = Backend::getApp().getLayouts().activePreset();
    const std::string layoutName = active.empty() ? std::string("Layout") : active;
    const size_t layoutItem = items.size();
    // the caret keeps its place: a long name is cut before it
    auto layoutLabel = [](const std::string& name) { return name + " " ICON_FA_CARET_DOWN "###MainLayout"; };
    const std::string shownLayout = layoutLabel(textfit::line(layoutName, responsive::em(9.0f)));
    auto layoutWidth = [](const std::string& label) { return ImGui::CalcTextSize(label.c_str(), nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f; };
    items.push_back({layoutWidth(shownLayout), LAYOUT, Theme::dpi(6.0f), [this, shownLayout, layoutName, rowHeight]() { drawLayoutMenu(shownLayout.c_str(), layoutName, rowHeight); },
        []() {
            if (ImGui::BeginMenu("Layout")) {
                Backend::getApp().drawLayoutsMenu();
                ImGui::EndMenu();
            }
        }});
    for (const EditorMenuItem* script : EditorScripts::get().itemsFor("toolbar")) {
        // a Font Awesome icon by name (icon=magnet), else the label
        const std::string id = script->id;
        const std::string label = script->iconGlyph ? std::string(script->iconGlyph) : script->path;
        const std::string name = script->path;
        const std::string tooltip = script->tooltip.empty() ? script->path : script->tooltip;
        const float width = script->iconGlyph ? rowHeight : textfit::buttonWidth(label.c_str());
        items.push_back({width, SCRIPT, Theme::dpi(8.0f),
            [this, id, label, tooltip, width, rowHeight]() {
                ImGui::PushID(id.c_str());
                if (ImGui::Button(label.c_str(), ImVec2(width, rowHeight))) runScriptTool(id);
                ImGui::SetItemTooltip("%s", tooltip.c_str());
                ImGui::PopID();
            },
            [this, id, name, tooltip]() {
                ImGui::PushID(id.c_str());
                if (ImGui::MenuItem(name.c_str())) runScriptTool(id);
                if (tooltip != name) ImGui::SetItemTooltip("%s", tooltip.c_str());
                ImGui::PopID();
            }});
    }

    // Names give way to icons first, then the least needed tools go into the menu
    const float left = ImGui::GetCursorPosX();
    const float right = ImGui::GetWindowContentRegionMax().x;
    const float between = Theme::dpi(12.0f);
    const float moreWidth = textfit::buttonWidth("\xC2\xBB");
    const float roomForAll = right - left - between * 2.0f;
    std::vector<int> priorities;
    for (const BarItem& item : items) priorities.push_back(item.priority);
    auto fit = [&]() {
        std::vector<float> widths;
        for (const BarItem& item : items) widths.push_back(item.width + item.gap);
        return responsive::fitItems(widths, priorities, 0.0f, roomForAll, moreWidth + between);
    };
    std::vector<bool> shown = fit();
    if (std::find(shown.begin(), shown.end(), false) != shown.end()) {
        items[spaceItem].width = toolSize.x;
        items[spaceItem].draw = [spaceButton, global, toolSize]() { spaceButton(global ? ICON_FA_GLOBE "###ToolSpace" : ICON_FA_CUBE "###ToolSpace", toolSize.x); };
        const std::string shorter = layoutLabel(textfit::line(layoutName, responsive::em(4.0f)));
        items[layoutItem].width = layoutWidth(shorter);
        items[layoutItem].draw = [this, shorter, layoutName, rowHeight]() { drawLayoutMenu(shorter.c_str(), layoutName, rowHeight); };
        shown = fit();
    }

    const float y = ImGui::GetCursorPosY();
    auto extent = [&](size_t from, size_t to) {
        float width = 0.0f;
        for (size_t i = from; i < to; i++) {
            if (shown[i]) width += (width > 0.0f ? items[i].gap : 0.0f) + items[i].width;
        }
        return width;
    };
    auto drawRange = [&](size_t from, size_t to, float x) {
        bool first = true;
        for (size_t i = from; i < to; i++) {
            if (!shown[i]) continue;
            if (!first) x += items[i].gap;
            first = false;
            ImGui::SetCursorPos(ImVec2(x, y));
            items[i].draw();
            x += items[i].width;
        }
        return x;
    };
    const bool hidden = std::find(shown.begin(), shown.end(), false) != shown.end();
    const float leftEnd = drawRange(0, firstCentre, left);
    const float rightWidth = extent(firstRight, items.size());
    const float rightStart = right - rightWidth - (hidden ? moreWidth + (rightWidth > 0.0f ? group : 0.0f) : 0.0f);
    // Play stays in the middle of the window while both sides leave it there, then slides (Unity)
    const float playWidth = playSize.x * 3.0f + one * 2.0f;
    const float centred = std::floor((ImGui::GetWindowWidth() - playWidth) * 0.5f);
    const float latest = rightStart - between - extent(firstCentre, firstRight);
    drawRange(firstCentre, firstRight, std::max(leftEnd + (leftEnd > left ? between : 0.0f), std::min(centred, latest)));
    drawRange(firstRight, items.size(), rightStart);

    if (hidden) {
        ImGui::SetCursorPos(ImVec2(right - moreWidth, y));
        if (ImGui::Button("\xC2\xBB##MainMore", ImVec2(moreWidth, rowHeight))) ImGui::OpenPopup("##MainMoreMenu");
        ImGui::SetItemTooltip("More tools: the window is too narrow for all of them");
    }
    ImGui::PopStyleVar();
    if (hidden && ImGui::BeginPopup("##MainMoreMenu")) {
        for (size_t i = 0; i < items.size(); i++) {
            if (shown[i] || !items[i].menu) continue;
            // the groups of the bar, apart
            if ((i == firstCentre || i == firstRight) || (i > firstCentre && i < firstRight && shown[firstCentre] && items[i].priority == BADGE)) ImGui::Separator();
            items[i].menu();
        }
        ImGui::EndPopup();
    }
    // Play mode at a glance, whatever panel is in front
    if (inPlayMode) {
        const ImVec2 at = ImGui::GetWindowPos();
        const float bottom = at.y + ImGui::GetWindowHeight();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x, bottom - Theme::dpi(2.0f)), ImVec2(at.x + ImGui::GetWindowWidth(), bottom),
                                                  ImGui::GetColorU32(paused ? Theme::Colors::WarningText : PLAY_ACTIVE_HOVERED));
    }
    ImGui::End();
}

void editor::MainToolbar::drawLayoutMenu(const char* label, const std::string& name, float rowHeight) {
    if (ImGui::Button(label, ImVec2(0.0f, rowHeight))) {
        ImGui::OpenPopup("MainLayoutPopup");
    }
    ImGui::SetItemTooltip("Window layout: %s", name.c_str());

    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    if (ImGui::BeginPopup("MainLayoutPopup")) {
        // the same items as Window > Layouts: the presets, then Save / Rename / Delete / files / Reset
        Backend::getApp().drawLayoutsMenu();
        ImGui::EndPopup();
    }
}
