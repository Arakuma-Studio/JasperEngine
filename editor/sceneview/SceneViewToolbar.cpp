// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// The ImGui side of SceneViewController: the Scene view toolbar items of S26 (R32), the panes'
// headers, the overlays (pill, rulers, measures, "N hidden") and the view's own shortcuts.
// Behaviour and constants of OpenEngine's CameraBookmarksWidget, SceneCameraSettingsPopup and
// SceneViewRulerOverlay (Copyright (c) 2026 Gamecrafters Guild Limited and contributors, MIT
// License, NOTICE.md); the widgets are ours.

#include "SceneViewController.h"
#include "util/Responsive.h"
#include "util/TextFit.h"

#include "AppSettings.h"
#include "Backend.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "component/NavGridComponent.h"
#include "component/NavMeshSurfaceComponent.h"
#include "navigation/NavPathTester.h"
#include "object/Camera.h"
#include "render/SceneRender.h"
#include "sceneview/SceneViewVisibility.h"
#include "widget/CanvasNavigation.h"
#include "window/ViewOverlays.h"
#include "window/Widgets.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    const char* axisLabel(SceneViewAxis axis){
        switch (axis){
            case SceneViewAxis::FREE: return "Persp";
            case SceneViewAxis::TOP: return "Top";
            case SceneViewAxis::BOTTOM: return "Bottom";
            case SceneViewAxis::FRONT: return "Front";
            case SceneViewAxis::BACK: return "Back";
            case SceneViewAxis::LEFT: return "Left";
            case SceneViewAxis::RIGHT: return "Right";
        }
        return "Persp";
    }

    // a toolbar button drawn pressed while `on`
    bool toggleButton(const char* label, bool on, const char* tooltip){
        ImGui::PushStyleColor(ImGuiCol_Button, on ? Theme::Colors::ButtonActivated : ImGui::GetStyle().Colors[ImGuiCol_Button]);
        const bool pressed = ImGui::Button(label);
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s", tooltip);
        return pressed;
    }

    float buttonWidth(const char* label){
        return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    ImU32 measureColor(bool selected){
        return selected ? IM_COL32(255, 200, 40, 255) : IM_COL32(80, 200, 255, 255);
    }

    // a point of the world in the view (logical pixels from viewMin); false behind the camera
    bool projectToView(const Matrix4& viewProjection, const Vector3& world, ImVec2 viewMin, ImVec2 viewSize, ImVec2& out){
        const Vector4 clip = viewProjection * Vector4(world.x, world.y, world.z, 1.0f);
        if (clip.w <= 1e-6f){
            return false;
        }
        out = ImVec2(viewMin.x + (clip.x / clip.w * 0.5f + 0.5f) * viewSize.x, viewMin.y + (1.0f - (clip.y / clip.w * 0.5f + 0.5f)) * viewSize.y);
        return true;
    }

    void drawPill(ImDrawList* drawList, ImVec2 at, const std::string& text){
        const ImVec2 size = ImGui::CalcTextSize(text.c_str());
        const ImVec2 pad = Theme::dpi(ImVec2(6.0f, 3.0f));
        drawList->AddRectFilled(at, ImVec2(at.x + size.x + pad.x * 2.0f, at.y + size.y + pad.y * 2.0f), IM_COL32(20, 20, 24, 220), Theme::dpi(8.0f));
        drawList->AddText(ImVec2(at.x + pad.x, at.y + pad.y), IM_COL32(240, 240, 240, 255), text.c_str());
    }

}

// ---- toolbar

void SceneViewController::openCameraSettings(uint32_t sceneId){
    cameraPopupScene = sceneId;
    cameraPopupAt = ImVec2(0.0f, 0.0f);
}

void SceneViewController::drawCameraSettings(SceneProject& sceneProject){
    SceneCameraSettings settings = sceneProject.viewState.camera;
    bool changed = false;
    bool finished = false;
    auto edited = [&changed, &finished](bool now){
        changed |= now;
        finished |= ImGui::IsItemDeactivatedAfterEdit();
    };
    ImGui::TextUnformatted("Scene Camera");
    ImGui::Separator();
    responsive::Form form(11.0f, 7.0f);
    // the one people come for first, as a slider between the two limits below
    form.row("Camera Speed", "Fly speed (right mouse + WASD); the wheel changes it while flying");
    edited(ImGui::SliderFloat("##speed", &settings.speed, settings.speedMin, std::max(settings.speedMax, settings.speedMin), "%.2f",
                              ImGuiSliderFlags_Logarithmic));
    form.row("Speed Min");
    edited(ImGui::DragFloat("##speedMin", &settings.speedMin, 0.01f, SceneCameraSettings::MIN_SPEED, SceneCameraSettings::MAX_SPEED, "%.2f",
                            ImGuiSliderFlags_Logarithmic));
    form.row("Speed Max");
    edited(ImGui::DragFloat("##speedMax", &settings.speedMax, 1.0f, SceneCameraSettings::MIN_SPEED, SceneCameraSettings::MAX_SPEED, "%.1f",
                            ImGuiSliderFlags_Logarithmic));
    form.row("Shift Multiplier", "How much faster the fly goes with Shift held");
    edited(ImGui::DragFloat("##shift", &settings.shiftMultiplier, 0.05f, 1.0f, 20.0f, "%.2f"));
    form.row("Camera Acceleration", "The fly ramps from 25% to full speed over 0.6 s");
    edited(ImGui::Checkbox("##acceleration", &settings.acceleration));
    form.row("Camera Easing", "Frame, axis views and bookmarks move over 0.25 s");
    edited(ImGui::Checkbox("##easing", &settings.easing));
    ImGui::Separator();
    form.row("Field of View");
    edited(ImGui::SliderFloat("##fov", &settings.fieldOfView, SceneCameraSettings::MIN_FOV, SceneCameraSettings::MAX_FOV, "%.0f\xC2\xB0"));
    form.row("Dynamic Clipping", "Near and Far follow the distance to the target");
    edited(ImGui::Checkbox("##dynamicClipping", &settings.dynamicClipping));
    ImGui::BeginDisabled(settings.dynamicClipping);
    form.row("Near", settings.dynamicClipping ? "Set by Dynamic Clipping" : nullptr);
    edited(ImGui::DragFloat("##near", &settings.nearClip, 0.01f, 0.001f, 1000.0f, "%.3f"));
    form.row("Far", settings.dynamicClipping ? "Set by Dynamic Clipping" : nullptr);
    edited(ImGui::DragFloat("##far", &settings.farClip, 1.0f, 1.0f, 1000000.0f, "%.0f"));
    ImGui::EndDisabled();
    if (ImGui::Button("Reset")){
        settings = SceneCameraSettings();
        changed = true;
        finished = true;
    }
    if (changed){
        applyCameraSettings(sceneProject, settings);
    }
    if (finished){
        saveWorkspace();
    }
}

// what a click on a bookmark's button, or its entry of the overflow menu, offers
void SceneViewController::drawBookmarkItems(SceneProject& sceneProject, int slot){
    SceneViewState& state = sceneProject.viewState;
    Runtime& rt = runtime(sceneProject.id);
    const CameraBookmark& bookmark = state.bookmarks[(size_t)slot];
    std::string error;
    if (bookmark.defined && slot > 0 && ImGui::BeginMenu("Rename")){
        if (rt.renameSlot != slot){
            rt.renameSlot = slot;
            std::snprintf(rt.renameBuffer, sizeof(rt.renameBuffer), "%s", bookmark.name.c_str());
        }
        if (ImGui::InputText("##rename", rt.renameBuffer, sizeof(rt.renameBuffer), ImGuiInputTextFlags_EnterReturnsTrue)){
            renameBookmark(sceneProject, slot, rt.renameBuffer, error);
            rt.renameSlot = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Overwrite")){
        storeBookmark(sceneProject, slot, error);
    }
    if (ImGui::MenuItem(slot == 0 ? "Reset" : "Delete", nullptr, false, bookmark.defined)){
        deleteBookmark(sceneProject, slot, error);
    }
}

void SceneViewController::drawLayerItems(SceneProject& sceneProject){
    SceneLayerFilter filter = sceneProject.viewState.layerFilter;
    bool changed = false;
    if (ImGui::Selectable("Everything", filter.visible == LAYER_MASK_EVERYTHING && filter.pickable == LAYER_MASK_EVERYTHING,
                          ImGuiSelectableFlags_DontClosePopups)){
        filter.visible = LAYER_MASK_EVERYTHING;
        filter.pickable = LAYER_MASK_EVERYTHING;
        changed = true;
    }
    if (ImGui::Selectable("Nothing", filter.visible == LAYER_MASK_NOTHING, ImGuiSelectableFlags_DontClosePopups)){
        filter.visible = LAYER_MASK_NOTHING;
        changed = true;
    }
    ImGui::Separator();
    for (int layer = 0; layer < 32; layer++){
        const std::string name = TagManager::layerToName(layer);
        if (name.empty()){
            continue;
        }
        const uint32_t bit = 1u << layer;
        const bool visible = (filter.visible & bit) != 0;
        const bool pickable = (filter.pickable & bit) != 0;
        ImGui::PushID(layer);
        if (ImGui::SmallButton(visible ? ICON_FA_EYE : ICON_FA_EYE_SLASH)){
            filter.visible ^= bit;
            changed = true;
        }
        ImGui::SetItemTooltip(visible ? "Shown in the Scene view (click to hide)" : "Hidden in the Scene view (click to show)");
        ImGui::SameLine();
        if (ImGui::SmallButton(pickable ? ICON_FA_LOCK_OPEN : ICON_FA_LOCK)){
            filter.pickable ^= bit;
            changed = true;
        }
        ImGui::SetItemTooltip(pickable ? "Pickable (click to lock)" : "Locked: drawn, never picked (click to unlock)");
        ImGui::SameLine();
        ImGui::Text("%d  %s", layer, name.c_str());
        ImGui::PopID();
    }
    if (changed){
        setLayerFilter(sceneProject, filter.visible, filter.pickable);
    }
}

void SceneViewController::drawLayoutItems(SceneProject& sceneProject){
    for (SceneViewLayout layout : {SceneViewLayout::SINGLE, SceneViewLayout::SPLIT, SceneViewLayout::QUAD}){
        const char* name = layout == SceneViewLayout::SINGLE ? "Single" : (layout == SceneViewLayout::SPLIT ? "Split (Persp | Top)" : "Quad (Top, Front, Side, Persp)");
        if (ImGui::MenuItem(name, nullptr, sceneProject.viewState.layout == layout)){
            setLayout(sceneProject, layout);
        }
    }
}

// the tools are drawn after this returns (OverflowBar::draw): they keep copies of what they show
void SceneViewController::addTools(SceneProject& sceneProject, responsive::OverflowBar& bar){
    const SceneViewState& state = sceneProject.viewState;
    const bool is3D = sceneProject.sceneType == SceneType::SCENE_3D;
    const std::string sid = std::to_string(sceneProject.id);

    // ---- bookmarks strip: Home, the stored slots, +
    for (int slot = 0; slot < SceneViewState::BOOKMARK_SLOTS; slot++){
        if (slot > 0 && !state.bookmarks[(size_t)slot].defined){
            continue;
        }
        const std::string label = (slot == 0 ? std::string(ICON_FA_HOUSE) : std::to_string(slot)) + "##Bookmark" + std::to_string(slot) + "_" + sid;
        bar.add(buttonWidth(label.c_str()), slot == 0 ? 50 : 49 - slot, [this, &sceneProject, slot, label, sid](){
            const SceneViewState& state = sceneProject.viewState;
            const CameraBookmark& bookmark = state.bookmarks[(size_t)slot];
            const bool pressed = ImGui::Button(label.c_str());
            std::string error;
            if (pressed){
                if (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper){
                    storeBookmark(sceneProject, slot, error);
                }else{
                    recallBookmark(sceneProject, slot, error);
                }
            }
            if (ImGui::BeginItemTooltip()){
                ImGui::TextUnformatted(bookmarkName(state, slot).c_str());
                if (bookmark.defined){
                    ImGui::TextDisabled("%s", bookmark.pose.orthographic ? "Orthographic" : "Perspective");
                    if (Texture* preview = bookmarkPreview(sceneProject, slot)){
                        Widgets::image(Backend::getImGuiTexture(preview->getRender()),
                                       Theme::dpi(ImVec2((float)BOOKMARK_PREVIEW_WIDTH, (float)BOOKMARK_PREVIEW_HEIGHT)));
                    }
                }else{
                    ImGui::TextDisabled("Default view");
                }
                textfit::wrappedDisabled("Click: go there. Ctrl+click: store the view here. Right-click: more.");
                if (slot > 0){
                    const std::string number = std::to_string(slot);
                    const std::string recall = sceneViewShortcut(("sceneView.recallBookmark" + number).c_str());
                    const std::string store = sceneViewShortcut(("sceneView.storeBookmark" + number).c_str());
                    if (!recall.empty() || !store.empty()){
                        ImGui::TextDisabled("%s%s%s", recall.empty() ? "" : (recall + " recalls").c_str(), !recall.empty() && !store.empty() ? ", " : "",
                                            store.empty() ? "" : (store + " stores").c_str());
                    }
                }
                ImGui::EndTooltip();
            }
            const std::string menuId = "BookmarkMenu" + std::to_string(slot) + "_" + sid;
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)){
                ImGui::OpenPopup(menuId.c_str());
            }
            if (ImGui::BeginPopup(menuId.c_str())){
                drawBookmarkItems(sceneProject, slot);
                ImGui::EndPopup();
            }
        }, [this, &sceneProject, slot](){
            const std::string name = "Bookmark: " + bookmarkName(sceneProject.viewState, slot) + "##BookmarkItem" + std::to_string(slot);
            if (ImGui::BeginMenu(name.c_str())){
                const std::string recall = slot > 0 ? sceneViewShortcut(("sceneView.recallBookmark" + std::to_string(slot)).c_str()) : std::string();
                std::string error;
                if (ImGui::MenuItem("Go There", recall.c_str())) recallBookmark(sceneProject, slot, error);
                drawBookmarkItems(sceneProject, slot);
                ImGui::EndMenu();
            }
        });
    }
    {
        int freeSlot = -1;
        for (int slot = 1; slot < SceneViewState::BOOKMARK_SLOTS && freeSlot < 0; slot++){
            if (!state.bookmarks[(size_t)slot].defined) freeSlot = slot;
        }
        const std::string storeKey = freeSlot > 0 ? sceneViewShortcut(("sceneView.storeBookmark" + std::to_string(freeSlot)).c_str()) : std::string();
        const std::string label = std::string(ICON_FA_PLUS) + "##BookmarkAdd" + sid;
        bar.add(buttonWidth(label.c_str()), 38, [this, &sceneProject, freeSlot, storeKey, label](){
            ImGui::BeginDisabled(freeSlot < 0);
            if (ImGui::Button(label.c_str())){
                std::string error;
                storeBookmark(sceneProject, freeSlot, error);
            }
            ImGui::EndDisabled();
            if (freeSlot > 0) ImGui::SetItemTooltip("Store this view as a camera bookmark%s", storeKey.empty() ? "" : (" (" + storeKey + ")").c_str());
            else ImGui::SetItemTooltip("Every bookmark is taken: overwrite or delete one with a right click");
        }, [this, &sceneProject, freeSlot, storeKey](){
            if (ImGui::MenuItem("Store View as Bookmark", storeKey.c_str(), false, freeSlot > 0)){
                std::string error;
                storeBookmark(sceneProject, freeSlot, error);
            }
        });
    }

    if (is3D){
        const std::string layoutLabel = std::string(ICON_FA_TABLE_CELLS_LARGE " ") + ICON_FA_CARET_DOWN + "##Layout" + sid;
        bar.add(buttonWidth(layoutLabel.c_str()), 41, [this, &sceneProject, layoutLabel, sid](){
            const std::string popup = "LayoutPopup" + sid;
            if (ImGui::Button(layoutLabel.c_str())) ImGui::OpenPopup(popup.c_str());
            ImGui::SetItemTooltip("Layout: Single, Split, Quad");
            if (ImGui::BeginPopup(popup.c_str())){
                drawLayoutItems(sceneProject);
                ImGui::EndPopup();
            }
        }, [this, &sceneProject](){
            if (ImGui::BeginMenu("Layout")){
                drawLayoutItems(sceneProject);
                ImGui::EndMenu();
            }
        });
        const std::string projectionLabel = std::string(isOrthographic(sceneProject) ? "Iso" : "Persp") + "##Projection" + sid;
        bar.add(buttonWidth(projectionLabel.c_str()), 42, [this, &sceneProject, projectionLabel](){
            ImGui::BeginDisabled(isAxisLocked(sceneProject));
            if (ImGui::Button(projectionLabel.c_str())) toggleProjection(sceneProject);
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Perspective / Orthographic (also: click the view gizmo's cube)");
        }, [this, &sceneProject](){
            if (ImGui::MenuItem("Orthographic (Iso)", nullptr, isOrthographic(sceneProject), !isAxisLocked(sceneProject))) toggleProjection(sceneProject);
        });
    }
    const std::string layersLabel = std::string("Layers ") + ICON_FA_CARET_DOWN + "##Layers" + sid;
    bar.add(buttonWidth(layersLabel.c_str()), 43, [this, &sceneProject, layersLabel, sid](){
        const std::string popup = "LayersPopup" + sid;
        if (ImGui::Button(layersLabel.c_str())) ImGui::OpenPopup(popup.c_str());
        ImGui::SetItemTooltip("Layers: what the Scene view shows (eye) and picks (lock)");
        if (ImGui::BeginPopup(popup.c_str())){
            drawLayerItems(sceneProject);
            ImGui::EndPopup();
        }
    }, [this, &sceneProject](){
        if (ImGui::BeginMenu("Layers")){
            drawLayerItems(sceneProject);
            ImGui::EndMenu();
        }
    });

    const std::string measureShortcut = sceneViewShortcut("sceneView.measure");
    const bool measuring = runtime(sceneProject.id).measuring;
    auto measureItems = [this, &sceneProject, measureShortcut](){
        const bool on = runtime(sceneProject.id).measuring;
        if (ImGui::MenuItem("Measure", measureShortcut.c_str(), on)) setMeasuring(sceneProject, !on);
        if (ImGui::MenuItem("Clear Measures", nullptr, false, !sceneProject.viewState.measures.empty())) clearMeasures(sceneProject);
    };
    const std::string measureLabel = std::string(ICON_FA_RULER) + "##Measure" + sid;
    // (a tool that takes the clicks stays in sight while it is on)
    bar.add(buttonWidth(measureLabel.c_str()), measuring ? 92 : 46, [this, &sceneProject, measureLabel, measureShortcut, measureItems, sid](){
        const bool on = runtime(sceneProject.id).measuring;
        const std::string tooltip = std::string("Measure: drag from A to B (") + (measureShortcut.empty() ? "" : measureShortcut + "; ") +
                                    "V snaps to vertices, Shift shows the deltas; Esc ends it); right-click: Clear Measures";
        if (toggleButton(measureLabel.c_str(), on, tooltip.c_str())) setMeasuring(sceneProject, !on);
        const std::string menu = "MeasureMenu" + sid;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup(menu.c_str());
        if (ImGui::BeginPopup(menu.c_str())){
            measureItems();
            ImGui::EndPopup();
        }
    }, measureItems);

    // a view option kept in the editor's settings, as a lit button or a checked entry
    auto addSetting = [&bar, &sid](const char* icon, const char* id, const char* name, const char* tooltip, int priority, bool SceneViewSettings::* value){
        const std::string label = std::string(icon) + "##" + id + sid;
        auto flip = [value](){
            SceneViewSettings settings = AppSettings::getSceneViewSettings();
            settings.*value = !(settings.*value);
            AppSettings::setSceneViewSettings(settings);
        };
        bar.add(buttonWidth(label.c_str()), priority, [label, tooltip, value, flip](){
            if (toggleButton(label.c_str(), AppSettings::getSceneViewSettings().*value, tooltip)) flip();
        }, [name, tooltip, value, flip](){
            if (ImGui::MenuItem(name, nullptr, AppSettings::getSceneViewSettings().*value)) flip();
            ImGui::SetItemTooltip("%s", tooltip);
        });
    };
    addSetting(ICON_FA_RULER_COMBINED, "Rulers", "Rulers", "Rulers (2D, UI and orthographic axis views)", 30, &SceneViewSettings::rulers);
    addSetting(ICON_FA_CROSSHAIRS, "ExactPick", "Exact Pick", "Exact Pick: a click selects what is under it, not its prefab or model root", 29,
               &SceneViewSettings::exactPick);
    if (is3D){
        addSetting(ICON_FA_ARROWS_DOWN_TO_LINE, "Align", "Align to Surface",
                   "Align to Surface: drops turn their up axis onto the surface (also Alt while dragging)", 28, &SceneViewSettings::alignToSurface);
    }

    // the Path Tester (S75 R25), in scenes with a NavMesh Surface or a Nav Grid
    if (sceneProject.scene && (sceneProject.scene->getComponentArray<NavMeshSurfaceComponent>()->size() > 0 ||
                               sceneProject.scene->getComponentArray<NavGridComponent>()->size() > 0)){
        const std::string label = std::string(ICON_FA_ROUTE) + "##PathTester" + sid;
        const std::string shortcut = sceneViewShortcut("navigation.pathTester");
        bar.add(buttonWidth(label.c_str()), NavPathTester::get().isActive(sceneProject.id) ? 92 : 45, [&sceneProject, label, shortcut](){
            const std::string tooltip = std::string("Path Tester: Shift+click sets the start, click the end, drag a handle to move it (") +
                                        (shortcut.empty() ? "" : shortcut + "; ") + "Esc ends it)";
            if (toggleButton(label.c_str(), NavPathTester::get().isActive(sceneProject.id), tooltip.c_str())) NavPathTester::get().toggle(sceneProject);
        }, [&sceneProject, shortcut](){
            if (ImGui::MenuItem("Path Tester", shortcut.c_str(), NavPathTester::get().isActive(sceneProject.id))) NavPathTester::get().toggle(sceneProject);
        });
    }

    // ---- Scene Camera (its popup: drawToolPopups, wherever it is opened from)
    if (is3D){
        const std::string label = std::string(ICON_FA_CAMERA) + "##SceneCamera" + sid;
        bar.add(buttonWidth(label.c_str()), 52, [this, &sceneProject, label](){
            if (ImGui::Button(label.c_str())){
                openCameraSettings(sceneProject.id);
                cameraPopupAt = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y);
            }
            ImGui::SetItemTooltip("Scene Camera: Camera Speed %.3g (the wheel changes it while flying), Field of View, clipping, easing",
                                  sceneProject.viewState.camera.speed);
        }, [this, &sceneProject](){
            if (ImGui::MenuItem("Scene Camera\xE2\x80\xA6")) openCameraSettings(sceneProject.id);
        });
    }
}

void SceneViewController::drawToolPopups(SceneProject& sceneProject){
    if (sceneProject.sceneType != SceneType::SCENE_3D) return;
    const std::string popup = "SceneCameraPopup" + std::to_string(sceneProject.id);
    if (cameraPopupScene == sceneProject.id){
        cameraPopupScene = NULL_PROJECT_SCENE;
        ImGui::OpenPopup(popup.c_str());
    }
    popupUnder(cameraPopupAt, responsive::em(21.0f));
    if (ImGui::BeginPopup(popup.c_str())){
        drawCameraSettings(sceneProject);
        ImGui::EndPopup();
    }
}

// ---- panes

bool SceneViewController::drawPaneHeader(SceneProject& sceneProject, int pane){
    SceneViewState& state = sceneProject.viewState;
    const SceneViewPane& paneState = state.panes[(size_t)pane];
    const std::string sid = std::to_string(sceneProject.id) + "_" + std::to_string(pane);
    const bool active = pane == state.activePane;
    const char* shading = paneState.shading == PaneShading::SHADED_SHADOWS ? "Shaded + Shadows" : "Shaded";
    const std::string label = std::string(axisLabel(paneState.axis)) + " " + ICON_FA_CARET_DOWN + "##PaneHeader" + sid;
    ImGui::PushStyleColor(ImGuiCol_Button, active ? Theme::Colors::ButtonActivated : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 0.0f));
    const bool pressed = ImGui::Button(label.c_str());
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s pane (%s). Click: view and shading; double-click the header: maximize", axisLabel(paneState.axis),
                          active ? "Shaded" : shading);
    const std::string popup = "PaneMenu" + sid;
    if (pressed){
        ImGui::OpenPopup(popup.c_str());
    }
    bool used = pressed;
    if (ImGui::BeginPopup(popup.c_str())){
        used = true;
        for (SceneViewAxis axis : {SceneViewAxis::FREE, SceneViewAxis::TOP, SceneViewAxis::BOTTOM, SceneViewAxis::FRONT, SceneViewAxis::BACK,
                                   SceneViewAxis::LEFT, SceneViewAxis::RIGHT}){
            if (ImGui::MenuItem(axisLabel(axis), nullptr, paneState.axis == axis)){
                setPaneAxis(sceneProject, pane, axis);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Shaded", nullptr, paneState.shading == PaneShading::SHADED)){
            setPaneShading(sceneProject, pane, PaneShading::SHADED);
        }
        if (ImGui::MenuItem("Shaded + Shadows", nullptr, paneState.shading == PaneShading::SHADED_SHADOWS)){
            setPaneShading(sceneProject, pane, PaneShading::SHADED_SHADOWS);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Maximize", nullptr, state.maximizedPane == pane)){
            toggleMaximized(sceneProject, pane);
        }
        ImGui::EndPopup();
    }
    // a double click on the header strip (not its button) maximizes the pane
    if (ImGui::IsWindowHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()){
        toggleMaximized(sceneProject, pane);
        used = true;
    }
    return used;
}

void SceneViewController::drawInactivePane(SceneProject& sceneProject, int pane){
    Runtime& rt = runtime(sceneProject.id);
    Pane& p = rt.panes[(size_t)pane];
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImGuiViewport* viewport = ImGui::GetWindowViewport();
    const ImVec2 scale = (viewport && viewport->FramebufferScale.x > 0.0f) ? viewport->FramebufferScale : ImGui::GetIO().DisplayFramebufferScale;
    const int width = std::max(0, (int)(size.x * std::max(scale.x, 1.0f)));
    const int height = std::max(0, (int)(size.y * std::max(scale.y, 1.0f)));
    if (width != p.width || height != p.height){
        p.width = width;
        p.height = height;
        p.dirty = true;
        sceneProject.needUpdateRender = true;
    }
    p.imageMin = ImGui::GetCursorScreenPos();
    p.imageSize = size;
    ImTextureID texture{};
    if (p.framebuffer.isCreated()){
        texture = Backend::getImGuiTexture(&p.framebuffer.getRender().getColorTexture());
    }
    Widgets::image(texture, size, IM_COL32(0, 0, 0, 255));
    // the pane the pointer moves onto (or clicks) takes the input; not while a drag of the active
    // one goes on, and not a pointer resting there (an agent's pick_at or layout chose another)
    const ImGuiIO& io = ImGui::GetIO();
    const bool anyDown = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
                         ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
    const bool moved = io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f;
    if (ImGui::IsWindowHovered() && (clicked || (moved && !anyDown))){
        requestActivePane(sceneProject, pane);
    }
}

bool SceneViewController::beginPane(SceneProject& sceneProject, int slot){
    const SceneViewState& state = sceneProject.viewState;
    if (state.layout == SceneViewLayout::SINGLE || sceneProject.sceneType != SceneType::SCENE_3D){
        return true;
    }
    const int pane = paneOfSlot(sceneProject, slot);
    // the slot's rectangle in the canvas
    ImGuiWindow* canvas = ImGui::GetCurrentWindow();
    // the canvas content in its own coordinates (no scrolling: the panes fill it exactly)
    const ImVec2 origin(canvas->ContentRegionRect.Min.x - canvas->Pos.x, canvas->ContentRegionRect.Min.y - canvas->Pos.y);
    const ImVec2 full = canvas->ContentRegionRect.GetSize();
    const float gap = Theme::dpi(2.0f);
    ImVec2 min(0.0f, 0.0f), size = full;
    if (state.maximizedPane < 0){
        if (state.layout == SceneViewLayout::SPLIT){
            size = ImVec2((full.x - gap) * 0.5f, full.y);
            min = ImVec2(slot == 0 ? 0.0f : size.x + gap, 0.0f);
        }else{
            size = ImVec2((full.x - gap) * 0.5f, (full.y - gap) * 0.5f);
            min = ImVec2((slot % 2) ? size.x + gap : 0.0f, (slot / 2) ? size.y + gap : 0.0f);
        }
    }
    size.x = std::max(size.x, 1.0f);
    size.y = std::max(size.y, 1.0f);
    ImGui::SetCursorPos(ImVec2(origin.x + min.x, origin.y + min.y));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::BeginChild(("Pane" + std::to_string(pane)).c_str(), size, ImGuiChildFlags_None, flags);
    ImGui::BeginChild("Header", ImVec2(0.0f, ImGui::GetTextLineHeight()), ImGuiChildFlags_None, flags);
    drawPaneHeader(sceneProject, pane);
    ImGui::EndChild();
    // the view right under it
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
    ImGui::BeginChild("View", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, flags);
    if (pane == state.activePane){
        return true;
    }
    drawInactivePane(sceneProject, pane);
    return false;
}

void SceneViewController::endPane(SceneProject& sceneProject, int slot){
    (void)slot;
    const SceneViewState& state = sceneProject.viewState;
    if (state.layout == SceneViewLayout::SINGLE || sceneProject.sceneType != SceneType::SCENE_3D){
        return;
    }
    ImGui::EndChild();   // View
    ImGui::EndChild();   // Pane
}

// ---- overlays

bool SceneViewController::rulersShown(SceneProject& sceneProject) const{
    const bool orthoAxis = sceneProject.sceneType == SceneType::SCENE_3D && isOrthographic(sceneProject) && viewAxis(sceneProject) != SceneViewAxis::FREE;
    return AppSettings::getSceneViewSettings().rulers && rulersApply(sceneProject, orthoAxis);
}

float SceneViewController::rulerThickness(){
    return Theme::dpi(18.0f);
}

void SceneViewController::drawOverlays(SceneProject& sceneProject, ViewOverlays& overlays, ImVec2 viewMin, ImVec2 viewSize, float engineScaleX, float engineScaleY){
    if (!sceneProject.sceneRender || viewSize.x <= 0.0f || viewSize.y <= 0.0f){
        return;
    }
    Runtime& rt = runtime(sceneProject.id);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    Camera* camera = sceneProject.sceneRender->getCamera();
    const Matrix4 viewProjection = camera->getViewProjectionMatrix();
    const bool is3D = sceneProject.sceneType == SceneType::SCENE_3D;
    const float sx = engineScaleX > 0.0f ? engineScaleX : 1.0f;
    const float sy = engineScaleY > 0.0f ? engineScaleY : 1.0f;

    // ---- measures (committed, then the one being dragged)
    auto drawMeasure = [&](const Vector3& from, const Vector3& to, bool selected){
        ImVec2 a, b;
        if (!projectToView(viewProjection, from, viewMin, viewSize, a) || !projectToView(viewProjection, to, viewMin, viewSize, b)){
            return;
        }
        const ImU32 color = measureColor(selected);
        drawList->AddLine(a, b, color, Theme::dpi(2.0f));
        drawList->AddCircleFilled(a, Theme::dpi(3.5f), color);
        drawList->AddCircleFilled(b, Theme::dpi(3.5f), color);
        const Vector3 delta = to - from;
        std::string text = sceneview::formatLength(delta.length(), is3D);
        if (io.KeyShift){
            char deltas[160];
            std::snprintf(deltas, sizeof(deltas), "  \xCE\x94X %.3f  \xCE\x94Y %.3f%s", delta.x, delta.y, is3D ? "" : "");
            text += deltas;
            if (is3D){
                char dz[48];
                std::snprintf(dz, sizeof(dz), "  \xCE\x94Z %.3f", delta.z);
                text += dz;
            }
        }
        drawPill(drawList, ImVec2((a.x + b.x) * 0.5f + Theme::dpi(6.0f), (a.y + b.y) * 0.5f - Theme::dpi(10.0f)), text);
    };
    for (const SceneMeasure& measure : sceneProject.viewState.measures){
        drawMeasure(measure.from, measure.to, measure.id == rt.selectedMeasure);
    }
    if (rt.measuring && rt.measureDragging && rt.measureValid){
        drawMeasure(rt.measureFrom, rt.measureTo, true);
    }

    // ---- rulers
    if (rulersShown(sceneProject)){
        const float thickness = rulerThickness();
        const ImU32 background = IM_COL32(30, 30, 34, 210);
        const ImU32 tick = IM_COL32(200, 200, 200, 255);
        const ImU32 cursor = IM_COL32(255, 200, 40, 255);
        // the world under a view pixel (engine pixels): the ray's origin
        auto worldAt = [&](float x, float y){ return sceneProject.sceneRender->screenToRay(x * sx, y * sy).getOrigin(); };
        auto dominant = [](const Vector3& v){
            const float ax = std::fabs(v.x), ay = std::fabs(v.y), az = std::fabs(v.z);
            return (ax >= ay && ax >= az) ? 0 : (ay >= az ? 1 : 2);
        };
        // horizontal ruler along the top, vertical along the left
        for (int horizontal = 1; horizontal >= 0; horizontal--){
            const float length = horizontal ? viewSize.x : viewSize.y;
            const Vector3 a = horizontal ? worldAt(0.0f, viewSize.y * 0.5f) : worldAt(viewSize.x * 0.5f, 0.0f);
            const Vector3 b = horizontal ? worldAt(viewSize.x, viewSize.y * 0.5f) : worldAt(viewSize.x * 0.5f, viewSize.y);
            const int axis = dominant(b - a);
            const double va = a[(unsigned)axis];
            const double vb = b[(unsigned)axis];
            if (!(std::fabs(vb - va) > 0.0) || length <= 0.0f){
                continue;
            }
            const double unitsPerPixel = std::fabs(vb - va) / length;
            const double step = sceneview::rulerMajorStep(unitsPerPixel / Theme::dpiScale());
            const double minor = step / (sceneview::RULER_MINOR_TICKS + 1);
            const ImVec2 rmin = horizontal ? ImVec2(viewMin.x + thickness, viewMin.y) : ImVec2(viewMin.x, viewMin.y + thickness);
            const ImVec2 rmax = horizontal ? ImVec2(viewMin.x + viewSize.x, viewMin.y + thickness) : ImVec2(viewMin.x + thickness, viewMin.y + viewSize.y);
            drawList->AddRectFilled(rmin, rmax, background);
            const double lo = std::min(va, vb), hi = std::max(va, vb);
            for (double v = std::floor(lo / minor) * minor; v <= hi; v += minor){
                const float t = (float)((v - va) / (vb - va));
                const float px = t * length;
                if (px < thickness){
                    continue;
                }
                const bool major = std::fabs(v / step - std::round(v / step)) < 1e-6;
                const float tickLength = major ? thickness * 0.6f : thickness * 0.25f;
                if (horizontal){
                    drawList->AddLine(ImVec2(viewMin.x + px, viewMin.y + thickness - tickLength), ImVec2(viewMin.x + px, viewMin.y + thickness), tick);
                    if (major){
                        drawList->AddText(ImVec2(viewMin.x + px + Theme::dpi(2.0f), viewMin.y), tick, sceneview::rulerLabel(v, step).c_str());
                    }
                }else{
                    drawList->AddLine(ImVec2(viewMin.x + thickness - tickLength, viewMin.y + px), ImVec2(viewMin.x + thickness, viewMin.y + px), tick);
                    if (major){
                        drawList->AddText(ImVec2(viewMin.x + Theme::dpi(1.0f), viewMin.y + px + Theme::dpi(1.0f)), tick,
                                          sceneview::rulerLabel(v, step).c_str());
                    }
                }
            }
            // the cursor tick
            const ImVec2 mouse = io.MousePos;
            if (mouse.x >= viewMin.x && mouse.x <= viewMin.x + viewSize.x && mouse.y >= viewMin.y && mouse.y <= viewMin.y + viewSize.y){
                if (horizontal){
                    drawList->AddLine(ImVec2(mouse.x, viewMin.y), ImVec2(mouse.x, viewMin.y + thickness), cursor, Theme::dpi(1.5f));
                }else{
                    drawList->AddLine(ImVec2(viewMin.x, mouse.y), ImVec2(viewMin.x + thickness, mouse.y), cursor, Theme::dpi(1.5f));
                }
            }
        }
    }

    // ---- the "name n/m" pill near the pointer of the click
    if (!rt.pillText.empty() && ImGui::GetTime() <= rt.pillUntil){
        drawPill(drawList, ImVec2(viewMin.x + rt.pillPosition.x / sx + Theme::dpi(14.0f), viewMin.y + rt.pillPosition.y / sy + Theme::dpi(14.0f)), rt.pillText);
    }

    // ---- "N hidden": a click shows them all
    const size_t hidden = sceneview::hiddenCount(sceneProject);
    const bool layersHidden = sceneProject.viewState.layerFilter.visible != LAYER_MASK_EVERYTHING;
    if (hidden > 0 || layersHidden){
        std::string text = hidden > 0 ? std::to_string(hidden) + " hidden" : std::string("Layers hidden");
        if (hidden > 0 && layersHidden) text += ", layers hidden";
        text += "  (click: show all)";
        if (const auto rect = drawOverlayText(drawList, overlays, OverlayAnchor::TopCentre, text, IM_COL32(255, 230, 160, 255), IM_COL32(90, 70, 20, 220))){
            if (rect->contains(io.MousePos) && ImGui::IsWindowHovered()){
                drawList->AddRect(rect->min, rect->max, IM_COL32(255, 230, 160, 200), Theme::dpi(4.0f));
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) showAll(sceneProject);
            }
        }
    }

    // ---- a click waiting for a BVH: the busy cursor
    if (rt.pending.active && ImGui::IsWindowHovered()){
        ImGui::SetMouseCursor(ImGuiMouseCursor_Progress);
    }
}

// ---- input

bool SceneViewController::handleInput(SceneProject& sceneProject, float x, float y, bool hovered, bool focused){
    Runtime& rt = runtime(sceneProject.id);
    ImGuiIO& io = ImGui::GetIO();
    bool used = false;
    // its keys are command catalog entries (shortcuts/DefaultCommands.cpp, Scene View: Alt+F, H,
    // Alt+H, L, M, Delete, Shift/Ctrl+Shift+1..9, run by AppCommands.cpp); Esc stays here, it
    // ends what runs in the view
    if (focused && rt.measuring && !io.WantTextInput && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)){
        setMeasuring(sceneProject, false);
    }

    // Ctrl/Cmd+wheel: step through what overlaps under the pointer (the zoom ignores it)
    // (a trackpad's Ctrl/Cmd + two-finger drag zooms instead: widget/CanvasNavigation.h)
    const float wheel = canvasMouseWheel();
    if (hovered && (io.KeyCtrl || io.KeySuper) && wheel != 0.0f && !ImGui::IsMouseDown(ImGuiMouseButton_Right)){
        cycleCandidates(sceneProject.id, x, y, wheel < 0.0f ? 1 : -1);
        io.MouseWheel = 0.0f;
        used = true;
    }

    // the measure tool takes the left button
    if (rt.measuring && hovered && !io.KeyAlt){
        // held V: the catalog's gesture row sceneView.measureVertexSnap
        const MeasureSnap snap = ImGui::IsKeyDown(ImGuiKey_V) ? MeasureSnap::VERTEX
                               : (sceneProject.displaySettings.snapToGrid ? MeasureSnap::GRID : MeasureSnap::SURFACE);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)){
            // a click on a committed measure selects it
            rt.selectedMeasure = 0;
            const Matrix4 viewProjection = sceneProject.sceneRender->getCamera()->getViewProjectionMatrix();
            const float w = (float)std::max(sceneProject.sceneRender->getViewWidth(), 1);
            const float h = (float)std::max(sceneProject.sceneRender->getViewHeight(), 1);
            const float pick = Theme::dpi(6.0f) * sceneProject.sceneRender->getOverlayScale() / std::max(Theme::dpiScale(), 0.01f);
            for (const SceneMeasure& measure : sceneProject.viewState.measures){
                ImVec2 a, b;
                if (!projectToView(viewProjection, measure.from, ImVec2(0, 0), ImVec2(w, h), a) || !projectToView(viewProjection, measure.to, ImVec2(0, 0), ImVec2(w, h), b)){
                    continue;
                }
                const ImVec2 ab(b.x - a.x, b.y - a.y);
                const float len2 = ab.x * ab.x + ab.y * ab.y;
                const float t = len2 > 0.0f ? std::clamp(((x - a.x) * ab.x + (y - a.y) * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
                const float dx = a.x + ab.x * t - x, dy = a.y + ab.y * t - y;
                if (std::sqrt(dx * dx + dy * dy) <= pick){
                    rt.selectedMeasure = measure.id;
                }
            }
            rt.measureDragging = rt.selectedMeasure == 0 && measurePoint(sceneProject, x, y, snap, rt.measureFrom);
            rt.measureTo = rt.measureFrom;
            rt.measureValid = rt.measureDragging;
            sceneProject.needUpdateRender = true;
            used = true;
        }else if (rt.measureDragging && ImGui::IsMouseDown(ImGuiMouseButton_Left)){
            Vector3 point;
            if (measurePoint(sceneProject, x, y, snap, point)){
                rt.measureTo = point;
            }
            used = true;
        }
        if (rt.measureDragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)){
            if ((rt.measureTo - rt.measureFrom).length() > 1e-6f){
                rt.selectedMeasure = addMeasure(sceneProject, rt.measureFrom, rt.measureTo);
            }
            rt.measureDragging = false;
            rt.measureValid = false;
            used = true;
        }
    }
    return used;
}
