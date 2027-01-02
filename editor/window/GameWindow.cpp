// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "GameWindow.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "buildprofile/BuildProfile.h"
#include "test/GameTests.h"
#include "test/PlayData.h"
#include "Out.h"
#include "util/FileUtils.h"
#include "localization/Localization.h"
#include "window/LocalizationTablesWindow.h"
#include "window/ContactSheetWindow.h"
#include "window/GameStats.h"
#include "window/ViewOverlays.h"
#include "audio/AudioCapture.h"
#include "render/SystemRender.h"
#include "util/UIProbe.h"
#include "recorder/RecordInput.h"
#include "recorder/RecorderSession.h"
#include "widget/ColorField.h"
#include "widget/CanvasNavigation.h"
#include "widget/ColorPickerWindow.h"
#include "Theme.h"
#include "texture/TextureCookQueue.h"
#include "profiler/FrameTimes.h"
#include "profiler/PerfSampler.h"

#include "command/CommandHandle.h"
#include "command/type/CreateEntityCmd.h"
#include "util/Angle.h"
#include "math/Quaternion.h"

#include "imgui_internal.h"
#include "Engine.h"
#include "device/Device.h"
#include "device/QualityResolver.h"
#include "Platform.h"
#include "Input.h"
#include "Screen.h"
#include "util/PlatformRules.h"
#include "window/DeviceProfiles.h"
#include "window/DevicePreviewWindow.h"
#include "Backend.h"
#include "App.h"
#include "Theme.h"
#include "subsystem/CullingSystem.h"
#include "debug/DebugDraw.h"
#include "debug/EventTrace.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/CameraControlSystem.h"
#include "registry/PhysicsLayers.h"
#include "object/physics/Collision2D.h"
#include "physics/PhysicsQueries2D.h"
#include "physics/PhysicsSurfaces.h"
#include "object/Camera.h"
#include "component/CameraComponent.h"
#include "component/TerrainComponent.h"
#include "component/Rigidbody2DComponent.h"
#include "component/RigidbodyComponent.h"
#include "Widgets.h"
#include "external/IconsFontAwesome6.h"
#include "net/Http.h"
#include "net/Network.h"
#include "input/InputScheme.h"
#include "input/TextEntry.h"
#include "shortcuts/CommandCatalog.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/RenderSystem.h"
#include "render/SystemRender.h"
#include "render/RenderStats.h"
#include "pixelart/HitStop.h"
#include "render/SceneDrawModes.h"
#include "render/RenderUtil.h"
#include "window/EditorModal.h"
#include "pixelart/ScreenTransition.h"
#include "project/ProjectPrefabs.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>

using namespace jasperengine;

namespace {

    // the keyboard chip (text-entry R29): what the focused field asks of a phone's soft keyboard
    std::string keyboardChipText(const TextEntryTraits& traits){
        static const char* const keyboards[] = {"Text", "Number", "Decimal", "Phone", "Email", "URL", "Search", "None"};
        static const char* const keys[] = {"Default key", "Enter", "Done", "Go", "Next", "Previous", "Search", "Send"};
        static const char* const capitals[] = {"", "Sentences", "Words", "Characters"};
        std::string text = std::string("Keyboard: ") + keyboards[(int)traits.keyboard] + " \xC2\xB7 " + keys[(int)traits.enterKey];
        if (traits.maxLength >= 0) text += " \xC2\xB7 max " + std::to_string(traits.maxLength);
        if (traits.capitalize != AutoCapitalize::Off) text += std::string(" \xC2\xB7 ") + capitals[(int)traits.capitalize];
        if (traits.autocorrect) text += " \xC2\xB7 Autocorrect";
        if (traits.secure) text += " \xC2\xB7 Secure";
        if (traits.multiline) text += " \xC2\xB7 Multiline";
        return text;
    }

    // the same traits as inspect_ui's focus reports them
    std::string keyboardChipJson(const TextEntryTraits& traits){
        return std::string("{\"keyboard\": \"") + keyboardTypeName(traits.keyboard) + "\", \"enter_key\": \"" +
               (traits.enterKey == EnterKey::Default ? "default" : enterKeyName(traits.enterKey)) + "\", \"autocapitalize\": \"" +
               autoCapitalizeName(traits.capitalize) + "\", \"autocorrect\": " + (traits.autocorrect ? "true" : "false") +
               ", \"secure\": " + (traits.secure ? "true" : "false") + ", \"multiline\": " + (traits.multiline ? "true" : "false") +
               ", \"max_length\": " + (traits.maxLength < 0 ? std::string("null") : std::to_string(traits.maxLength)) + "}";
    }

    struct AspectPreset {
        const char* label;
        float width;
        float height;
    };

    // Index 1 is the project's canvas resolution, filled in at runtime. The settings save the
    // index: a new shape goes at the end, and ASPECT_ORDER says where the menu shows it
    const AspectPreset ASPECT_PRESETS[] = {
        { "Free Aspect", 0.0f, 0.0f },
        { nullptr, 0.0f, 0.0f },
        { "16:9", 16.0f, 9.0f },
        { "16:10", 16.0f, 10.0f },
        { "4:3", 4.0f, 3.0f },
        { "9:16 Portrait", 9.0f, 16.0f },
        { "20:9", 20.0f, 9.0f },
        { "21:9", 21.0f, 9.0f },
        { "9:20 Portrait", 9.0f, 20.0f },
    };
    constexpr int ASPECT_COUNT = IM_ARRAYSIZE(ASPECT_PRESETS);
    constexpr int ASPECT_ORDER[] = {0, 1, 7, 6, 2, 3, 4, 5, 8};
    static_assert(IM_ARRAYSIZE(ASPECT_ORDER) == ASPECT_COUNT);
    constexpr int ASPECT_PROJECT = 1;

    constexpr float MIN_SCALE = 1.0f;
    constexpr float MAX_SCALE = 5.0f;
    // the Pixel Scale choices (S41 R20): Auto, 1x .. 8x
    constexpr int MAX_PIXEL_SCALE = 8;

    // A place of the game's image that no floating panel covers: ImGui's pointer stays there while the game has
    // the mouse (call it in the canvas's window)
    ImVec2 placeInCanvas(const ImVec2& min, const ImVec2& max) {
        const ImGuiWindow* canvas = ImGui::GetCurrentWindow();
        constexpr float places[] = {0.5f, 0.25f, 0.75f, 0.1f, 0.9f};
        for (const float y : places) {
            for (const float x : places) {
                const ImVec2 at(min.x + (max.x - min.x) * x, min.y + (max.y - min.y) * y);
                ImGuiWindow* under = nullptr;
                ImGuiWindow* underMoving = nullptr;
                ImGui::FindHoveredWindowEx(at, true, &under, &underMoving);
                if (under == canvas) return at;
            }
        }
        return ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
    }

    bool isRunning(editor::ScenePlayState state) {
        return state == editor::ScenePlayState::PLAYING || state == editor::ScenePlayState::PAUSED;
    }

    // Unity-style toggle: flat button, highlighted while on
    bool toggleButton(const char* label, bool on, const char* tooltip) {
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, editor::Theme::Colors::ButtonActivated);
        const bool pressed = ImGui::Button(label);
        if (on) ImGui::PopStyleColor();
        if (tooltip) ImGui::SetItemTooltip("%s", tooltip);
        return pressed;
    }

}

editor::GameWindow::~GameWindow() = default;

editor::GameWindow::GameWindow(Project* project, PlayInput* playInput)
    : project(project), playInput(playInput) {
}

// Settings load after the windows are built, so read them on first use
void editor::GameWindow::loadSettings() {
    if (settingsLoaded) return;
    settingsLoaded = true;
    settings = AppSettings::getGameViewSettings();
    settings.aspect = std::clamp(settings.aspect, 0, ASPECT_COUNT - 1);
    settings.scale = std::clamp(settings.scale, MIN_SCALE, MAX_SCALE);
    settings.pixelScale = std::clamp(settings.pixelScale, 0, MAX_PIXEL_SCALE);
    Engine::setPixelPerfectForcedScale(settings.pixelScale);
    Physics::setDebugDrawQueries(settings.physicsQueries);
    CullingSystem::setDebugDraw(settings.cullingDebug);
    DebugDraw::setVisible(settings.debugDraw);
    EventTrace::setDrawLines(settings.eventLines);
    applySimulation();
}

void editor::GameWindow::applySimulation() {
    // the Custom device is the toolbar's own screen
    setCustomDevice(settings.custom);
    const DeviceProfile* device = settings.device.empty() ? nullptr : findDeviceProfile(settings.device);
    if (!device) settings.device.clear();
    ScreenOrientation orientation = PlatformRules::isOrientation(settings.orientation)
        ? (ScreenOrientation)settings.orientation : ScreenOrientation::Portrait;
    if (!PlatformRules::isFixedOrientation(orientation) ||
        (device && !(profileOrientationMask(*device) & PlatformRules::orientationBit(orientation)))) {
        orientation = ScreenOrientation::Portrait;
    }
    settings.orientation = (int)orientation;
    // a playing game keeps where its requests turned the device, unless the device changed
    const PlatformSimulation& current = Platform::getSimulation();
    const bool playing = project->getPlaySessionSceneId() != NULL_PROJECT_SCENE;
    if (playing && device && current.device == device) {
        // the toolbar's orientation stays what Play stop goes back to
        const ScreenOrientation turned = current.orientation;
        Platform::setSimulatedDevice(device, orientation);
        Platform::setSimulatedOrientation(turned);
    } else {
        Platform::setSimulatedDevice(device, orientation);
    }
    Platform::setSimulatedLanguage(settings.language);
    // a resolution preset's dpi (Screen.dpi, Constant Physical Size); a device has its own
    Platform::setSimulatedDpi(device ? 0.0f : (settings.resolution.empty() ? 0.0f : settings.resolutionDpi));
    editPassDirty = true;
    syncWebPixelRatio();
    applyFixedSize();
}

void editor::GameWindow::syncWebPixelRatio() {
    const DeviceProfile* device = Platform::getSimulation().device;
    float ratio = 0.0f;
    if (device && getDeviceSimulation().platform == jasperengine::Platform::Web) {
        // (as JasperEngineWeb::fitCanvas: pixel art draws at all of the screen's)
        const Scaling scaling = project->settings().getScalingMode();
        const bool pixelArt = Engine::getPixelPerfectView().active || scaling == Scaling::INTEGER || scaling == Scaling::INTEGER_EXPAND;
        const float most = pixelArt ? device->scale : project->settings().getWebProjectSettings().maxPixelRatio.value_or(1.0f);
        ratio = std::max(1.0f, std::min(device->scale, most));
    }
    if (ratio == Platform::getSimulation().webPixelRatio) return;
    Platform::setSimulatedWebPixelRatio(ratio);
    applyFixedSize();
}

bool editor::GameWindow::setViewSize(int newWidth, int newHeight) {
    bool resized = false;
    if (newWidth != width || newHeight != height) {
        width = newWidth;
        height = newHeight;
        editPassDirty = true;
        resized = true;
    }
    // the layout above is the simulated device's orientation now
    const ScreenOrientation simulatedOrientation = Platform::getSimulation().orientation;
    if (simulatedOrientation != layoutOrientation) {
        layoutOrientation = simulatedOrientation;
        editPassDirty = true;
        resized = true;
    }
    // stopped, Screen.orientation (eval_lua in edit mode) is the layout; while playing App
    // hands it to the engine with the size it goes with
    if (project->getPlaySessionSceneId() == NULL_PROJECT_SCENE) {
        Platform::setShownOrientation(layoutOrientation);
    }
    // the Scene view lays UI out for what this view shows (Canvas Scaler)
    if (width > 0 && height > 0) {
        // Screen.dpi as Play reads it (the device's, a resolution preset's, else the host's)
        project->setEditViewSize((float)width, (float)height, Screen::getDpi());
    }
    // the simulated insets go with this size, before App hands it to the engine
    if (resized) syncSafeArea();
    return resized;
}

void editor::GameWindow::applyFixedSize() {
    // the Recorder's size wins over a fixed resolution, as when the tab draws
    if (overrideWidth > 0) return;
    int fixedWidth = 0, fixedHeight = 0;
    float dpi = 0.0f;
    if (!getFixedResolution(fixedWidth, fixedHeight, dpi) || !setViewSize(fixedWidth, fixedHeight)) return;
    // a paused game redraws only on demand: at this size now, not when the tab next draws
    if (SceneProject* playing = project->getScene(project->getPlaySessionSceneId())) playing->needUpdateRender = true;
}

bool editor::GameWindow::getFixedResolution(int& fixedWidth, int& fixedHeight, float& dpi) const {
    // a simulated device renders at its screen's pixels, turned as it is now
    if (const DeviceProfile* device = Platform::getSimulation().device) {
        profileSize(*device, Platform::getSimulation().orientation, fixedWidth, fixedHeight);
        dpi = device->dpi;
        // a web game's canvas: the page's pixels times the ratio it draws at
        const float ratio = Platform::getSimulation().webPixelRatio;
        if (ratio > 0.0f && device->scale > 0.0f) {
            fixedWidth = (int)std::round((float)fixedWidth / device->scale * ratio);
            fixedHeight = (int)std::round((float)fixedHeight / device->scale * ratio);
            dpi = ratio * 96.0f;
        }
        return fixedWidth > 0 && fixedHeight > 0;
    }
    if (!settings.resolution.empty() && isValidGameResolution(settings.resolutionWidth, settings.resolutionHeight, settings.resolutionDpi)) {
        fixedWidth = settings.resolutionWidth;
        fixedHeight = settings.resolutionHeight;
        dpi = settings.resolutionDpi;
        return true;
    }
    return false;
}

bool editor::GameWindow::setResolution(const std::string& name, std::string* error) {
    loadSettings();
    if (name.empty() || name == "free") {
        settings.resolution.clear();
        settings.resolutionWidth = 0;
        settings.resolutionHeight = 0;
        settings.resolutionDpi = 0.0f;
    } else {
        GameResolution resolution;
        std::string why;
        if (!findGameResolution(name, project->settings().getCustomResolutions(), resolution, why)) {
            if (error) *error = why;
            return false;
        }
        settings.resolution = resolution.name;
        settings.resolutionWidth = resolution.width;
        settings.resolutionHeight = resolution.height;
        settings.resolutionDpi = resolution.dpi;
    }
    applySimulation();
    saveSettings();
    return true;
}

bool editor::GameWindow::addCustomResolution(const GameResolution& resolution, std::string* error) {
    if (resolution.name.empty() || !isValidGameResolution(resolution.width, resolution.height, resolution.dpi)) {
        if (error) *error = "a custom resolution needs a name, 16..16384 pixels a side and a dpi of 0..2000";
        return false;
    }
    for (const GameResolution& builtIn : builtInGameResolutions()) {
        if (builtIn.name == resolution.name) {
            if (error) *error = "\"" + resolution.name + "\" is a built-in resolution";
            return false;
        }
    }
    std::vector<GameResolution> custom = project->settings().getCustomResolutions();
    custom.erase(std::remove_if(custom.begin(), custom.end(), [&](const GameResolution& r) { return r.name == resolution.name; }), custom.end());
    custom.push_back(resolution);
    project->settings().setCustomResolutions(custom);
    project->saveWorkspaceFile();
    return true;
}

void editor::GameWindow::removeCustomResolution(const std::string& name) {
    std::vector<GameResolution> custom = project->settings().getCustomResolutions();
    custom.erase(std::remove_if(custom.begin(), custom.end(), [&](const GameResolution& r) { return r.name == name; }), custom.end());
    project->settings().setCustomResolutions(custom);
    project->saveWorkspaceFile();
    if (settings.resolution == name) setResolution("");
}

ScreenOrientation editor::GameWindow::getLayoutOrientation() const {
    return layoutOrientation;
}

ScreenOrientation editor::GameWindow::renderOrientation() const {
    // laid out: the orientation of that size; never shown: the device's
    return (width > 0 && height > 0) ? layoutOrientation : Platform::getSimulation().orientation;
}

void editor::GameWindow::syncSafeArea() {
    const DeviceProfile* device = Platform::getSimulation().device;
    const ScreenOrientation orientation = renderOrientation();
    const int renderWidth = getRenderWidth();
    const int renderHeight = getRenderHeight();
    const bool custom = device && std::string(device->id) == "custom";

    const bool changed = device != safeAreaPushed.device || renderWidth != safeAreaPushed.width ||
                         renderHeight != safeAreaPushed.height || (device && orientation != safeAreaPushed.orientation) ||
                         (custom && settings.custom != safeAreaPushed.custom);
    if (changed) {
        safeAreaPushed.device = device;
        safeAreaPushed.orientation = orientation;
        safeAreaPushed.width = renderWidth;
        safeAreaPushed.height = renderHeight;
        safeAreaPushed.custom = settings.custom;
        if (!device) {
            // no device: no insets, as a desktop build
            Screen::setPlatformSafeArea(EdgeInsets());
        } else {
            // the device's pixels to the render's (the image has the device's aspect when shown)
            int deviceWidth = 0, deviceHeight = 0;
            profileSize(*device, orientation, deviceWidth, deviceHeight);
            const float sx = (float)renderWidth / (float)std::max(1, deviceWidth);
            const float sy = (float)renderHeight / (float)std::max(1, deviceHeight);
            const EdgeInsets insets = profileInsets(*device, orientation);
            const EdgeInsets scaled(std::round(insets.left * sx), std::round(insets.top * sy),
                                    std::round(insets.right * sx), std::round(insets.bottom * sy));
            std::vector<Rect> cutouts;
            const Rect cutout = profileCutout(*device, orientation);
            if (cutout.getWidth() > 0.0f && cutout.getHeight() > 0.0f) {
                cutouts.push_back(Rect(std::round(cutout.getX() * sx), std::round(cutout.getY() * sy),
                                       std::round(cutout.getWidth() * sx), std::round(cutout.getHeight() * sy)));
            }
            Screen::setPlatformSafeArea(scaled, cutouts);
        }
    }

    // the device's on-screen keyboard, while a text field of the running game has the focus
    const bool playing = project->getPlaySessionSceneId() != NULL_PROJECT_SCENE;
    Screen::setSimulatedKeyboardHeight(playing && device && settings.onScreenKeyboard
        ? (int)std::lround((float)renderHeight * profileKeyboardHeight(orientation)) : 0);

    // edit mode: the editor scenes lay UI out for the canvas a Play at this size has
    if (project->getPlaySessionSceneId() == NULL_PROJECT_SCENE) {
        Screen::setEditorReference((int)project->settings().getCanvasWidth(), (int)project->settings().getCanvasHeight(), renderWidth, renderHeight,
                                   project->settings().getScalingMode());
        const uint64_t revision = Screen::getSafeAreaRevision();
        if (revision != editSafeAreaRevision) {
            editSafeAreaRevision = revision;
            // Safe Area panels move: the Scene views and the edit pass draw again
            for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
                if (sceneProject) safeAreaRedrawPending.insert(sceneProject->id);
            }
            editPassDirty = true;
        }
    }
    // a Scene view draws only when shown: one behind another tab redraws when it comes forward
    if (!safeAreaRedrawPending.empty()) {
        for (SceneProject* sceneProject : project->getScenesAndPrefabStages()) {
            if (sceneProject && sceneProject->isVisible && safeAreaRedrawPending.erase(sceneProject->id)) {
                sceneProject->needUpdateRender = true;
            }
        }
    }
}

Rect editor::GameWindow::safeAreaInImage(float w, float h) const {
    const DeviceProfile* device = Platform::getSimulation().device;
    if (project->getPlaySessionSceneId() != NULL_PROJECT_SCENE) {
        // what the game sees: Screen.safeAreaPixels (extras included) over the rendered pixels
        const Rect pixels = Screen::getSafeAreaPixels();
        const float sx = w / (float)std::max(1, getRenderWidth());
        const float sy = h / (float)std::max(1, getRenderHeight());
        return Rect(pixels.getX() * sx, pixels.getY() * sy, pixels.getWidth() * sx, pixels.getHeight() * sy);
    }
    if (!device) return Rect(0, 0, w, h);
    const ScreenOrientation orientation = renderOrientation();
    int deviceWidth = 0, deviceHeight = 0;
    profileSize(*device, orientation, deviceWidth, deviceHeight);
    const Rect safe = profileSafeRect(*device, orientation);
    const float sx = w / (float)std::max(1, deviceWidth);
    const float sy = h / (float)std::max(1, deviceHeight);
    return Rect(safe.getX() * sx, safe.getY() * sy, safe.getWidth() * sx, safe.getHeight() * sy);
}

bool editor::GameWindow::getSafeAreaInImage(float w, float h, Rect& rect) const {
    if (!Platform::getSimulation().device) return false;
    rect = safeAreaInImage(w, h);
    return true;
}

uint8_t editor::GameWindow::getRotatableOrientations() const {
    const DeviceProfile* device = Platform::getSimulation().device;
    if (!device) return 0;
    uint8_t mask = profileOrientationMask(*device);
    if (project->getPlaySessionSceneId() != NULL_PROJECT_SCENE) {
        mask &= PlatformRules::effectiveMask(Platform::getRequestedOrientation(), Platform::getAllowedMask());
    }
    return mask;
}

bool editor::GameWindow::rotateDevice(std::string* error) {
    loadSettings();
    const DeviceProfile* device = Platform::getSimulation().device;
    if (!device) {
        if (error) *error = "no device is simulated (pick one in the Game view's Device menu)";
        return false;
    }
    const ScreenOrientation current = Platform::getSimulation().orientation;
    const ScreenOrientation next = nextProfileOrientation(*device, current, getRotatableOrientations());
    if (next == current) {
        if (error) *error = std::string("the game allows only ") + PlatformRules::orientationName(current) +
                            " (Screen.orientation / Screen.autorotateTo*)";
        return false;
    }
    return turnDevice(next);
}

bool editor::GameWindow::turnDevice(ScreenOrientation orientation) {
    loadSettings();
    const DeviceProfile* device = Platform::getSimulation().device;
    if (!device || !(getRotatableOrientations() & PlatformRules::orientationBit(orientation))) return false;
    settings.orientation = (int)orientation;
    Platform::setSimulatedDevice(device, orientation);
    editPassDirty = true;
    applyFixedSize();
    saveSettings();
    return true;
}

const std::vector<std::string>& editor::GameWindow::languagePresets() {
    static const std::vector<std::string> languages = {
        "", "en-US", "es-ES", "es-MX", "pt-BR", "fr-FR", "de-DE", "it-IT", "ja-JP", "ko-KR", "zh-Hans", "zh-Hant",
        "ru-RU", "ar-SA", "hi-IN",
        // game-ui-localization.md R19, R31: the pseudo-locales (accented and longer; right to left)
        "en-XA", "ar-XB"
    };
    return languages;
}

void editor::GameWindow::saveSettings() {
    if (settings != AppSettings::getGameViewSettings()) {
        AppSettings::setGameViewSettings(settings);
    }
}

void editor::GameWindow::setOpen(bool open) {
    windowOpen = open;
    if (!open) {
        visible = false;
        focused = false;
        cursorInView = false;
    }
}

bool editor::GameWindow::isOpen() const {
    return windowOpen;
}

void editor::GameWindow::requestFocus() {
    windowOpen = true;
    focusRequested = true;
}

void editor::GameWindow::createMainCamera(const SceneProject& sceneProject) {
    auto* command = new CreateEntityCmd(project, sceneProject.id, "Main Camera", EntityCreationType::CAMERA);
    if (sceneProject.sceneType == SceneType::SCENE_3D) {
        // Unity's, as a new scene's (Project::addNewSceneMainCamera)
        command->addProperty<Vector3>(ComponentType::Transform, "position", Vector3(0.0f, 1.0f, -10.0f));
        command->addProperty<Quaternion>(ComponentType::Transform, "rotation", Quaternion(Angle::degToDefault(180.0f), Vector3(0.0f, 1.0f, 0.0f)));
        command->addProperty<float>(ComponentType::CameraComponent, "yfov", Angle::degToRad(60.0f));
        command->addProperty<float>(ComponentType::CameraComponent, "nearClip", 0.3f);
        command->addProperty<float>(ComponentType::CameraComponent, "farClip", 1000.0f);
    }
    CommandHandle::get(sceneProject.id)->addCommandNoMerge(command);
}

void editor::GameWindow::openContactSheet() {
    if (!contactSheet) contactSheet = std::make_unique<ContactSheetWindow>(project);
    const uint32_t sceneId = getTargetSceneId();
    const std::vector<Entity> selected = project->getSelectedEntities(sceneId);
    contactSheet->open(sceneId, selected.size() == 1 ? selected.front() : NULL_ENTITY);
    ImGui::SetWindowFocus("Contact Sheet###ContactSheetWindow");
}

uint32_t editor::GameWindow::getTargetSceneId() const {
    const uint32_t playSceneId = project->getPlaySessionSceneId();
    if (playSceneId != NULL_PROJECT_SCENE) {
        return playSceneId;
    }
    return project->getSelectedSceneId();
}

bool editor::GameWindow::hostsScene(uint32_t sceneId) const {
    if (sceneId == NULL_PROJECT_SCENE || sceneId != project->getPlaySessionSceneId()) {
        return false;
    }
    const SceneProject* sceneProject = project->getScene(sceneId);
    return sceneProject && isRunning(sceneProject->playState);
}

bool editor::GameWindow::wantsEditPass(uint32_t sceneId) const {
    if (!visible || width <= 0 || height <= 0) {
        return false;
    }
    if (project->getPlaySessionSceneId() != NULL_PROJECT_SCENE || sceneId != project->getSelectedSceneId()) {
        return false;
    }
    const SceneProject* sceneProject = project->getScene(sceneId);
    return sceneProject && sceneProject->playState == ScenePlayState::STOPPED;
}

bool editor::GameWindow::isEditPassDirty() const {
    return editPassDirty || !editPassRendered || editPassSceneId != project->getSelectedSceneId();
}

void editor::GameWindow::markEditPassRendered(uint32_t sceneId) {
    editPassSceneId = sceneId;
    editPassRendered = true;
    editPassDirty = false;
}

Framebuffer* editor::GameWindow::getFramebuffer() {
    return &framebuffer;
}

bool editor::GameWindow::isVisible() const {
    return visible;
}

int editor::GameWindow::getWidth() const {
    return width;
}

int editor::GameWindow::getHeight() const {
    return height;
}

void editor::GameWindow::setRenderSizeOverride(int w, int h) {
    overrideWidth = w > 0 && h > 0 ? w : 0;
    overrideHeight = w > 0 && h > 0 ? h : 0;
    editPassDirty = true;
}

int editor::GameWindow::getRenderWidth() const {
    if (overrideWidth > 0) {
        return overrideWidth;
    }
    if (width > 0 && height > 0) {
        return width;
    }
    // the tab hidden: a fixed resolution (a device, a preset) still renders at its size
    int fixedWidth = 0, fixedHeight = 0;
    float dpi = 0.0f;
    if (getFixedResolution(fixedWidth, fixedHeight, dpi)) {
        return fixedWidth;
    }
    return std::max(1, (int)project->settings().getCanvasWidth());
}

int editor::GameWindow::getRenderHeight() const {
    if (overrideHeight > 0) {
        return overrideHeight;
    }
    if (width > 0 && height > 0) {
        return height;
    }
    int fixedWidth = 0, fixedHeight = 0;
    float dpi = 0.0f;
    if (getFixedResolution(fixedWidth, fixedHeight, dpi)) {
        return fixedHeight;
    }
    return std::max(1, (int)project->settings().getCanvasHeight());
}

bool editor::GameWindow::isGameCursorInView() const {
    return cursorInView;
}

bool editor::GameWindow::hasKeyboardFocus() const {
    return focused;
}

void editor::GameWindow::resetProjectState() {
    playInput->releaseAll();
    // another project: its own Play Data choice
    playDataChoice.clear();
    visible = false;
    focused = false;
    cursorInView = false;
    editPassSceneId = NULL_PROJECT_SCENE;
    editPassRendered = false;
    editPassDirty = true;
    if (framebuffer.isCreated()) {
        framebuffer.destroy();
    }
}

const editor::GameViewSettings& editor::GameWindow::getSettings() {
    loadSettings();
    return settings;
}

void editor::GameWindow::takeDeviceTouch(Project* project, bool phone) {
    ProjectSettings& s = project->settings();
    const std::optional<bool> before = s.getTouchBeforeDevice();
    if (!phone && !before) return;
    if (phone && !before) s.setTouchBeforeDevice(s.isSimulateTouch());
    if (!phone) s.setTouchBeforeDevice(std::nullopt);
    s.setSimulateTouch(phone || *before);
    project->saveWorkspaceFile();
}

void editor::GameWindow::chooseDevice(const std::string& id) {
    if (settings.device.empty() != id.empty() && project->getPlaySessionSceneId() == NULL_PROJECT_SCENE) takeDeviceTouch(project, !id.empty());
    settings.device = id;
}

void editor::GameWindow::applySettings(const GameViewSettings& newSettings) {
    loadSettings();
    chooseDevice(newSettings.device);
    settings = newSettings;
    settings.aspect = std::clamp(settings.aspect, 0, ASPECT_COUNT - 1);
    settings.scale = std::clamp(settings.scale, MIN_SCALE, MAX_SCALE);
    settings.pixelScale = std::clamp(settings.pixelScale, 0, MAX_PIXEL_SCALE);
    Engine::setPixelPerfectForcedScale(settings.pixelScale);
    CullingSystem::setDebugDraw(settings.cullingDebug);
    DebugDraw::setVisible(settings.debugDraw);
    EventTrace::setDrawLines(settings.eventLines);
    applySimulation();
    editPassDirty = true;
    saveSettings();
}

void editor::GameWindow::toggleMaximizeOnPlay() {
    loadSettings();
    settings.maximizeOnPlay = !settings.maximizeOnPlay;
    saveSettings();
}

bool editor::GameWindow::isMaximizeOnPlay() {
    loadSettings();
    return settings.maximizeOnPlay;
}

void editor::GameWindow::startNewProject() {
    // the MCP harness's created projects keep the panel's own size (as their flat layout, Project.cpp)
    const char* flat = std::getenv("JASPER_TEST_FLAT_NEW_PROJECT");
    if (flat && std::strcmp(flat, "1") == 0) return;
    loadSettings();
    if (settings.aspectChosen || settings.aspect != 0) return;
    settings.aspect = ASPECT_PROJECT;
    editPassDirty = true;
    saveSettings();
}

int editor::GameWindow::getAspectCount() {
    return ASPECT_COUNT;
}

bool editor::GameWindow::computeAspect(float& aspect) const {
    // a simulated device's screen, or a fixed resolution
    int fixedWidth = 0, fixedHeight = 0;
    float dpi = 0.0f;
    if (getFixedResolution(fixedWidth, fixedHeight, dpi)) {
        aspect = (float)fixedWidth / (float)std::max(1, fixedHeight);
        return true;
    }
    if (settings.aspect == ASPECT_PROJECT) {
        const float w = (float)project->settings().getCanvasWidth();
        const float h = (float)project->settings().getCanvasHeight();
        if (w > 0.0f && h > 0.0f) {
            aspect = w / h;
            return true;
        }
        return false;
    }
    const AspectPreset& preset = ASPECT_PRESETS[settings.aspect];
    if (preset.width > 0.0f && preset.height > 0.0f) {
        aspect = preset.width / preset.height;
        return true;
    }
    return false;
}

void editor::GameWindow::show() {
    loadSettings();
    // also while the view is closed: the engine renders at the render size whatever is shown
    syncWebPixelRatio();
    syncSafeArea();

    const bool wasVisible = visible;
    visible = false;
    focused = false;
    cursorInView = false;

    const uint32_t sceneId = getTargetSceneId();
    const bool sessionActive = project->getPlaySessionSceneId() != NULL_PROJECT_SCENE;

    if (contactSheet) contactSheet->show();

    if (!windowOpen) {
        if (wasVisible) playInput->release(sceneId);
        maximizedShown = false;
        hostedLastFrame = false;
        return;
    }

    // First launch without a saved dock slot: join the scene tabs, as Unity does.
    // Scene windows are drawn after this one, so wait until they exist.
    ImGuiWindow* dockedNextToScene = nullptr;
    if (!ImGui::FindWindowByName(WINDOW_NAME) && !ImGui::FindWindowSettingsByID(ImHashStr(WINDOW_NAME))) {
        ImGuiWindow* sceneWindow = ImGui::FindWindowByName(("###Scene" + std::to_string(project->getSelectedSceneId())).c_str());
        if (sceneWindow && sceneWindow->DockId != 0) {
            ImGui::SetNextWindowDockID(sceneWindow->DockId, ImGuiCond_FirstUseEver);
            dockedNextToScene = sceneWindow;
        } else if (++dockWaitFrames < 10) {
            return;
        }
    }

    const bool maximize = settings.maximizeOnPlay && sessionActive;

    if (focusRequested && !maximize) {
        ImGui::SetNextWindowFocus();
    }

    ImGui::SetNextWindowSizeConstraints(ImVec2(200, 150), ImVec2(FLT_MAX, FLT_MAX));
    if (ImGui::Begin(WINDOW_NAME, &windowOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (maximize) {
            ImGui::TextDisabled("Maximized while playing");
        } else {
            drawContent(sceneId);
        }
    }
    ImGui::End();

    // Joining the tab bar selects the new tab; keep the Scene view in front
    if (dockedNextToScene && !focusRequested) {
        ImGui::FocusWindow(dockedNextToScene);
    }

    if (maximize && windowOpen) {
        if (!maximizedShown) {
            maximizeHintUntil = ImGui::GetTime() + 3.0;
        }
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        if (!maximizedShown || focusRequested) {
            ImGui::SetNextWindowFocus();
        }
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        if (ImGui::Begin("Game##Maximized", nullptr, flags)) {
            drawContent(sceneId);
        }
        ImGui::End();
        maximizedShown = true;
    } else {
        maximizedShown = false;
        maximizeHintUntil = 0.0;
    }

    focusRequested = false;

    if (!visible) {
        hostedLastFrame = false;
        if (wasVisible) playInput->release(sceneId);
    } else if (!wasVisible) {
        // The scene may have changed while this view was hidden
        editPassDirty = true;
    }
}

bool editor::GameWindow::shownPixelPerfect(PixelPerfectViewRequest& request) const {
    const uint32_t sceneId = getTargetSceneId();
    SceneProject* sceneProject = project->getScene(sceneId);
    if (!sceneProject || !sceneProject->scene) return false;
    return Engine::getPixelPerfectRequest(sceneProject->scene, project->getGameCamera(sceneId), request);
}

namespace {

    // The Transition pop-up's preview colour (a preview setting, not saved: no undo step), under one ID wherever it
    // is drawn. Picking in the Color window closes the pop-up, and a field not drawn for a frame ends the Color
    // window's session, so while that window edits it the field is drawn on the toolbar instead.
    constexpr const char* kTransitionPreviewColourId = "GameTransitionPreviewColour";

    bool transitionPreviewColourEditing() {
        ImGui::PushOverrideID(ImHashStr(kTransitionPreviewColourId));
        ImGui::PushID("##value");
        const ImGuiID id = ImGui::GetID("##colorField");
        ImGui::PopID();
        ImGui::PopID();
        return editor::ui::ColorPickerWindow::get().targets(id);
    }

    void transitionPreviewColourField(Vector4& colour) {
        ImGui::PushOverrideID(ImHashStr(kTransitionPreviewColourId));
        editor::ui::ColorFieldOptions options;
        options.alpha = false;
        options.linearStorage = false;   // the ink is sRGB as picked (TransitionOptions::ink)
        options.label = "Transition Preview Colour";
        options.width = editor::Theme::dpi(160.0f);
        Vector4 value = colour;
        const editor::ui::EditPhase phase = editor::ui::colorField("##value", value, options);
        if (phase == editor::ui::EditPhase::Changing || phase == editor::ui::EditPhase::Cancelled || phase == editor::ui::EditPhase::Applied)
            colour = Vector4(value.x, value.y, value.z, 1.0f);
        ImGui::PopID();
    }

}

// what the system does to a running game: the same states as send_input {type: "app"}
void editor::GameWindow::drawAppStateItems() {
    const bool inBackground = Engine::isPausedByApp();
    if (ImGui::MenuItem("Lose Focus", nullptr, !Engine::isFocused() && !inBackground, !inBackground)) Platform::simulateFocus(!Engine::isFocused());
    ImGui::SetItemTooltip("Another window or a system dialog has the focus: onFocus(false). With Project Settings > Player > Run In "
                          "Background off, a desktop game pauses until it is back");
    if (ImGui::MenuItem("Send to Background", nullptr, inBackground, !Platform::isViewLostSimulated())) {
        if (inBackground) {
            Engine::systemResume();
            Platform::simulateFocus(true);
        } else {
            Engine::systemPause();
        }
    }
    ImGui::SetItemTooltip("The player switches to another app or tab, as on phones and the web: onFocus(false), onPause, and the game "
                          "stands still. Choose it again to come back: onResume, onFocus(true)");
    if (ImGui::MenuItem("Hide Window", nullptr, Platform::isGameHiddenSimulated())) Platform::setGameHiddenSimulated(!Platform::isGameHiddenSimulated());
    ImGui::SetItemTooltip("A minimized desktop window: onVisibilityChanged(false), the game updates without drawing (with Run In Background "
                          "off it pauses)");
    ImGui::Separator();
    if (ImGui::MenuItem("Low Memory Warning")) Engine::systemLowMemory();
    ImGui::SetItemTooltip("Engine.onLowMemory, then Device.onLowMemory after the engine cleared its caches");
}

void editor::GameWindow::drawTransitionItems() {
    using namespace jasperengine::pixelart;
    const TransitionDefaults& defaults = ScreenTransition::getDefaults();
    if (!transitionPreviewSet) {
        transitionPreviewDuration = defaults.duration;
        transitionPreviewColor = defaults.color;
        std::snprintf(transitionPreviewRamp, sizeof(transitionPreviewRamp), "%s", defaults.ramp.c_str());
        transitionPreviewSet = true;
    }
    static const char* const labels[kTransitionKindCount] = {"Iris", "Blinds", "Slash", "Pixel Dissolve", "CRT Off", "Burn Away", "Fade"};
    for (int k = 0; k < kTransitionKindCount; k++) {
        if (ImGui::MenuItem(labels[k], nullptr, ScreenTransition::isActive() && ScreenTransition::getKind() == (TransitionKind)k)) {
            TransitionOptions options = TransitionOptions::fromDefaults();
            options.ink = transitionPreviewColor;
            options.ramp = transitionPreviewRamp;
            ScreenTransition::play((TransitionKind)k, transitionPreviewDuration, options);
            editPassDirty = true;
        }
    }
    ImGui::Separator();
    ImGui::SetNextItemWidth(Theme::dpi(160.0f));
    ImGui::DragFloat("Duration", &transitionPreviewDuration, 0.01f, 0.05f, 10.0f, "%.2f s");
    ImGui::TextUnformatted("Colour");
    ImGui::SameLine();
    transitionPreviewColourField(transitionPreviewColor);
    ImGui::SetNextItemWidth(Theme::dpi(160.0f));
    ImGui::InputTextWithHint("Ramp", "built-in ember ramp", transitionPreviewRamp, sizeof(transitionPreviewRamp));
    ImGui::SetItemTooltip("A palette ramp, \"<palette>.palette#ramp:<name>\"");
    textfit::wrappedDisabled("Kind, rim and pixel size: Project Settings > Graphics > Screen Transitions");
}

// ---- the toolbar's menus: what a button's popup and the overflow menu both show

void editor::GameWindow::drawDeviceItems() {
    const DeviceProfile* device = Platform::getSimulation().device;
    ImGui::TextDisabled("Device");
    if (ImGui::Selectable("No Device", device == nullptr)) {
        chooseDevice("");
        applySimulation();
        saveSettings();
    }
    for (const DeviceProfile& profile : deviceProfiles()) {
        const std::string itemLabel = std::string(profile.name) + "##device_" + profile.id;
        if (ImGui::Selectable(itemLabel.c_str(), device == &profile)) {
            chooseDevice(profile.id);
            applySimulation();
            saveSettings();
        }
    }
    if (ImGui::Selectable("Custom...##device_custom", device == &customDeviceProfile())) {
        customDeviceEdit = settings.custom;
        customDeviceOpen = true;
    }
    ImGui::Separator();
    if (ImGui::BeginMenu("Language")) {
        for (const std::string& language : languagePresets()) {
            const char* name = language.empty() ? "System" : language == "en-XA" ? "Pseudo (en-XA)"
                             : language == "ar-XB" ? "Pseudo RTL (ar-XB)" : language.c_str();
            if (ImGui::MenuItem(name, nullptr, settings.language == language)) {
                settings.language = language;
                applySimulation();
                saveSettings();
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Custom...")) {
            snprintf(customLanguage, sizeof(customLanguage), "%s", settings.language.c_str());
            customLanguageOpen = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Tilt...", nullptr, false, device != nullptr))
        tiltOpen = true;
    ImGui::SetItemTooltip("The simulated device's accelerometer (Input.acceleration); pick a device first");
}

void editor::GameWindow::simulationItem(const char* name, int& field, int value) {
    if (ImGui::Selectable(name, field == value)) {
        field = value;
        saveSettings();
    }
}

void editor::GameWindow::drawDeviceTierChoices() {
    GameViewSettings automatic = settings;
    automatic.deviceTier = -1;
    const DeviceSimulation resolved = gameViewSimulation(automatic, Platform::getSimulation().device, project->settings().getDeviceSettings());
    simulationItem((std::string("Auto (") + (resolved.tier ? DeviceNames::tierLabel(*resolved.tier) : "None") + ")##tier").c_str(), settings.deviceTier, -1);
    if (const std::string note = gameViewTierNote(automatic, Platform::getSimulation().device, project->settings().getDeviceSettings()); !note.empty())
        ImGui::SetItemTooltip("%s", note.c_str());
    for (int t = 0; t < DEVICE_TIER_COUNT; t++)
        simulationItem((std::string(DeviceNames::tierLabel((DeviceTier)t)) + "##tier").c_str(), settings.deviceTier, t);
}

void editor::GameWindow::drawDevicePlatformItems() {
    const DeviceProfile* device = Platform::getSimulation().device;
    const std::string automatic = std::string("Auto (") + (device ? DeviceNames::platformLabel(profilePlatform(*device)) : "This Computer") + ")##platform";
    simulationItem(automatic.c_str(), settings.devicePlatform, -1);
    using Target = jasperengine::Platform;
    for (Target platform : {Target::Windows, Target::MacOS, Target::Linux, Target::Android, Target::iOS, Target::Web})
        simulationItem((std::string(DeviceNames::platformLabel(platform)) + "##platform").c_str(), settings.devicePlatform, (int)platform);
}

static constexpr const char* BASIC_GRAPHICS_TOOLTIP =
    "Play without the graphics features that a browser or an old phone may not have: drawing into float textures, MSAA on "
    "float targets, and targets over 4096 pixels. Fog, clouds, titles, fluids, effects and Order Independent "
    "transparency then draw as they do there.\nIt doesn't imitate a driver: speed, precision and driver faults are this computer's. "
    "Textures keep their size and smoothing here: there, those over 4096 pixels are drawn smaller, and 32-bit float ones may not be smooth.";

void editor::GameWindow::drawDeviceTierItems() {
    ImGui::TextDisabled("Device Tier");
    drawDeviceTierChoices();
    ImGui::Separator();
    ImGui::TextDisabled("Platform");
    drawDevicePlatformItems();
    ImGui::Separator();
    ImGui::TextDisabled("Thermal State");
    simulationItem("This Machine##thermal", settings.deviceThermal, -1);
    for (int t = 0; t < THERMAL_STATE_COUNT; t++)
        simulationItem((std::string(DeviceNames::thermalLabel((ThermalState)t)) + "##thermal").c_str(), settings.deviceThermal, t);
    ImGui::Separator();
    ImGui::TextDisabled("Frame Rate");
    simulationItem("Auto (the Platform's)##rate", settings.deviceFrameRate, 0);
    for (int rate : {15, 20, 30, 60, 90, 120})
        simulationItem(("At most " + std::to_string(rate) + " fps##rate").c_str(), settings.deviceFrameRate, rate);
    ImGui::Separator();
    ImGui::TextDisabled("Graphics Features");
    int basic = settings.deviceBasicGraphics ? 1 : 0;
    for (int choice : {0, 1}) {
        if (ImGui::Selectable(choice ? "Web / Old Phone##graphics" : "This Computer's##graphics", basic == choice)) {
            settings.deviceBasicGraphics = choice == 1;
            saveSettings();
        }
        if (choice) ImGui::SetItemTooltip("%s", BASIC_GRAPHICS_TOOLTIP);
    }
    ImGui::Separator();
    // Unity's Device Simulator: an event, not a state
    if (ImGui::MenuItem("Send Low Memory Warning", nullptr, false, project->isAnyScenePlaying()))
        Device::reportLowMemory();
    ImGui::SetItemTooltip("In Play: the game gets the system's low memory warning (Device.onLowMemory; Project Settings > Quality > Lower Textures "
                          "on Low Memory)");
}

std::string editor::GameWindow::aspectName(int index) const {
    if (index != ASPECT_PROJECT) return ASPECT_PRESETS[index].label;
    return std::to_string(project->settings().getCanvasWidth()) + "x" + std::to_string(project->settings().getCanvasHeight()) + " (Project)";
}

void editor::GameWindow::drawAspectItems() {
    ImGui::SeparatorText("Aspect");
    for (const int i : ASPECT_ORDER) {
        if (ImGui::Selectable(aspectName(i).c_str(), settings.resolution.empty() && settings.aspect == i)) {
            settings.aspect = i;
            settings.aspectChosen = true;
            setResolution("");
            editPassDirty = true;
            saveSettings();
        }
    }
    // fixed sizes: the game renders at them and the image is fitted to the view (Scale zooms)
    ImGui::SeparatorText("Resolutions");
    for (const GameResolution& resolution : builtInGameResolutions()) {
        if (ImGui::Selectable(gameResolutionLabel(resolution).c_str(), settings.resolution == resolution.name)) {
            setResolution(resolution.name);
        }
    }
    std::string removeName;
    for (const GameResolution& resolution : project->settings().getCustomResolutions()) {
        ImGui::PushID(resolution.name.c_str());
        if (ImGui::Selectable(gameResolutionLabel(resolution).c_str(), settings.resolution == resolution.name)) {
            setResolution(resolution.name);
        }
        if (ImGui::BeginPopupContextItem()) {
            if (ImGui::MenuItem("Remove")) removeName = resolution.name;
            ImGui::EndPopup();
        }
        ImGui::SetItemTooltip("Right-click to remove");
        ImGui::PopID();
    }
    if (!removeName.empty()) removeCustomResolution(removeName);
    if (ImGui::Selectable(ICON_FA_PLUS " Add custom...", false)) {
        customPopupRequested = true;
    }
}

void editor::GameWindow::drawPixelScaleItems(const PixelPerfectViewRequest& request) {
    // the largest k the view fits, at the view's own size (Auto's)
    PixelPerfectViewRequest autoRequest = request;
    const jasperengine::pixelart::PixelPerfectLayout fit = Engine::computePixelPerfectView(autoRequest, width, height, 0);
    if (ImGui::Selectable("Auto", settings.pixelScale == 0)) {
        settings.pixelScale = 0;
        applySettings(settings);
    }
    for (int scale = 1; scale <= MAX_PIXEL_SCALE; scale++) {
        char label[16];
        std::snprintf(label, sizeof(label), "%dx", scale);
        ImGui::BeginDisabled(scale > fit.scale);
        if (ImGui::Selectable(label, settings.pixelScale == scale)) {
            settings.pixelScale = scale;
            applySettings(settings);
        }
        ImGui::EndDisabled();
    }
}

void editor::GameWindow::drawPlayDataItems() {
    auto pick = [this](const std::string& profile) {
        playDataChoice = profile;
        gametests::PlayData::select(project, profile);
    };
    if (ImGui::MenuItem("Project", nullptr, playDataChoice == "project")) pick("project");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The project's own Play data (.jasperengine/user/rundata)");
    if (ImGui::MenuItem("Clean", nullptr, playDataChoice == "clean")) pick("clean");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("An empty folder each Play, deleted when Play stops");
    const std::vector<std::string> snapshots = gametests::listSnapshots(project->getProjectPath());
    if (ImGui::BeginMenu("Snapshot", !snapshots.empty())) {
        for (const std::string& name : snapshots)
            if (ImGui::MenuItem(name.c_str(), nullptr, playDataChoice == name)) pick(name);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    const bool hasRoot = !gametests::findRoot(project->getProjectPath()).empty();
    if (ImGui::MenuItem("Save Snapshot...", nullptr, false, hasRoot)) {
        snapshotPopupRequested = true;
        snapshotName[0] = '\0';
        snapshotError.clear();
    }
    if (!hasRoot && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Snapshots go into the test folder: Window > General > Test Runner > Create > Test Folder");
    if (ImGui::MenuItem("Open Data Folder")) {
        std::string error;
        if (!Platform::openWithSystemDefault(FileUtils::pathToUtf8(project->getUserDataPath()), &error)) Out::error("Open Data Folder: %s", error.c_str());
    }
}

void editor::GameWindow::drawScaleSlider(const char* label, bool pixelPerfect) {
    if (ImGui::SliderFloat(label, &settings.scale, MIN_SCALE, MAX_SCALE, pixelPerfect ? "%.0fx" : "%.1fx") && pixelPerfect) settings.scale = std::round(settings.scale);
    if (ImGui::IsItemDeactivatedAfterEdit()) saveSettings();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        settings.scale = 1.0f;
        zoomPan = ImVec2(0.0f, 0.0f);
        saveSettings();
    }
    ImGui::SetItemTooltip("Zoom into the game image (double-click resets). Over the image: the wheel zooms at the pointer (Ctrl+wheel while the "
                          "game plays), a middle or Alt+left drag moves it while the game does not play");
}

// ---- the toolbar

void editor::GameWindow::drawToolbar() {
    const float toolbarRowY = ImGui::GetCursorPosY();
    ImGui::SetCursorPosY(toolbarRowY - (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f);

    // The played scene's HTML UI documents (the RmlUi debugger inspects and draws in them)
    UIDocumentSystem* playedDocuments = nullptr;
    const uint32_t playedSceneId = project->getPlaySessionSceneId();
    if (playedSceneId != NULL_PROJECT_SCENE) {
        SceneProject* played = project->getScene(playedSceneId);
        if (played && played->scene && played->playState == ScenePlayState::PLAYING) {
            playedDocuments = played->scene->getSystem<UIDocumentSystem>().get();
        }
    }
    if (!playedDocuments && htmlUiDebuggerSceneId != NULL_PROJECT_SCENE) {
        // play stopped: the debugger was the game's
        SceneProject* shown = project->getScene(htmlUiDebuggerSceneId);
        if (shown && shown->scene) {
            if (UIDocumentSystem* documents = shown->scene->getSystem<UIDocumentSystem>().get()) documents->setDebuggerVisible(false);
        }
        htmlUiDebuggerSceneId = NULL_PROJECT_SCENE;
    }

    if (playDataChoice.empty()) playDataChoice = gametests::PlayData::selected(project);

    // Stats and Gizmos, what a running game is looked at with, keep the right end. The rest has names
    // while the row has room, then icons, then the bar's menu takes what is needed least
    const float room = ImGui::GetContentRegionAvail().x;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    bool named = true;
    float pinned = 0.0f;
    std::unique_ptr<responsive::OverflowBar> bar;
    for (;;) {
        const char* statsLabel = named ? "Stats##GameStats" : ICON_FA_CHART_SIMPLE "##GameStats";
        const char* gizmosLabel = named ? "Gizmos##GameGizmos" : ICON_FA_DRAW_POLYGON "##GameGizmos";
        pinned = textfit::buttonWidth(statsLabel) + spacing + textfit::buttonWidth(gizmosLabel) + textfit::buttonWidth(ICON_FA_CARET_DOWN);
        bar = std::make_unique<responsive::OverflowBar>("GameToolbar");
        const float wanted = addTools(*bar, named, playedDocuments, playedSceneId, room - pinned - spacing);
        if (!named || wanted + spacing + pinned <= room) break;
        named = false;
    }
    const float rightX = ImGui::GetCursorPosX() + room - pinned;
    if (bar->draw(pinned + spacing) > 0.0f) ImGui::SameLine();
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), rightX));

    if (toggleButton(named ? "Stats##GameStats" : ICON_FA_CHART_SIMPLE "##GameStats", settings.showStats, "Stats: show rendering statistics")) {
        settings.showStats = !settings.showStats;
        saveSettings();
    }
    ImGui::SameLine();
    // Gizmos (Unity's Game view button): the shapes scripts draw with Debug.draw*, and the menu of
    // what the button shows (docs/specs/script-debugging.md R8, R15, R34)
    if (toggleButton(named ? "Gizmos##GameGizmos" : ICON_FA_DRAW_POLYGON "##GameGizmos", settings.debugDraw,
                     "Gizmos: show the lines, boxes, spheres and text scripts draw with Debug.draw* "
                     "while playing (Project Settings > Debug > Debug Draw); the arrow picks what shows")) {
        settings.debugDraw = !settings.debugDraw;
        DebugDraw::setVisible(settings.debugDraw);
        saveSettings();
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (toggleButton(ICON_FA_CARET_DOWN "##GameGizmosMenu", settings.eventLines, "Gizmos menu: Debug Draw, Event Lines")) {
        ImGui::OpenPopup("##GameGizmosPopup");
    }
    if (ImGui::BeginPopup("##GameGizmosPopup")) {
        if (ImGui::MenuItem("Debug Draw", nullptr, settings.debugDraw)) {
            settings.debugDraw = !settings.debugDraw;
            DebugDraw::setVisible(settings.debugDraw);
            saveSettings();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The shapes of Debug.drawLine, drawRay, drawWireBox, drawWireSphere and drawText");
        if (ImGui::MenuItem("Event Lines", nullptr, settings.eventLines)) {
            settings.eventLines = !settings.eventLines;
            EventTrace::setDrawLines(settings.eventLines);
            saveSettings();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A line from the sender to each listener of the events traced in the Console (Events), for 1 s");
        ImGui::EndPopup();
    }

    // what the menus above ask for, whichever of their two places they were opened from
    drawDevicePopups();
    drawCustomResolutionPopup();
    drawSnapshotPopup();

    ImGui::SetCursorPosY(toolbarRowY + ImGui::GetTextLineHeightWithSpacing());
}

// Adds every tool but Stats and Gizmos to `bar`; returns the width they all want. They are drawn
// after this returns (OverflowBar::draw), so they keep copies of what they show.
float editor::GameWindow::addTools(responsive::OverflowBar& bar, bool named, UIDocumentSystem* playedDocuments, uint32_t playedSceneId, float room) {
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float comboFrame = ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f;
    float total = -spacing;
    auto add = [&](float width, int priority, std::function<void()> draw, std::function<void()> menu) {
        total += width + spacing;
        bar.add(width, priority, std::move(draw), std::move(menu));
    };
    // a combo no wider than its text needs, nor than `most`; the overflow menu has the same list
    // (`mark`: the icon or word that tells it from its neighbours; the menu has its name instead)
    auto addCombo = [&](const char* id, const char* name, const char* mark, const std::string& value, float most, int priority, bool enabled,
                        const std::string& tooltip, std::function<void()> items) {
        const std::string shown = mark + value;
        const float width = std::min(ImGui::CalcTextSize(shown.c_str()).x + comboFrame, most);
        add(width, priority, [id, shown, width, comboFrame, enabled, tooltip, items] {
            ImGui::SetNextItemWidth(width);
            ImGui::BeginDisabled(!enabled);
            if (ImGui::BeginCombo(id, textfit::line(shown, width - comboFrame).c_str(), ImGuiComboFlags_HeightLargest)) {
                items();
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            if (ImGui::BeginItemTooltip()) {
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
                ImGui::TextUnformatted((shown + "\n" + tooltip).c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }, [name, value, enabled, items] {
            if (ImGui::BeginMenu((std::string(name) + ": " + value + "###" + name).c_str(), enabled)) {
                items();
                ImGui::EndMenu();
            }
        });
    };
    // a lit button, or a checked menu entry
    auto addToggle = [&](const std::string& label, const char* name, bool on, const char* tooltip, int priority, bool enabled, std::function<void()> flip,
                         std::function<void()> after = nullptr) {
        add(textfit::buttonWidth(label.c_str()), priority, [label, on, tooltip, enabled, flip, after] {
            ImGui::BeginDisabled(!enabled);
            if (toggleButton(label.c_str(), on, tooltip)) flip();
            ImGui::EndDisabled();
            if (after) after();
        }, [name, on, tooltip, enabled, flip] {
            if (ImGui::MenuItem(name, nullptr, on, enabled)) flip();
            ImGui::SetItemTooltip("%s", tooltip);
        });
    };
    // a button that opens a menu, or the same menu inside the overflow one
    auto addMenu = [&](const std::string& label, const char* popup, const char* name, bool lit, const char* tooltip, int priority, bool enabled,
                       std::function<void()> items) {
        add(textfit::buttonWidth(label.c_str()), priority, [label, popup, lit, tooltip, enabled, items] {
            ImGui::BeginDisabled(!enabled);
            if (toggleButton(label.c_str(), lit, tooltip)) ImGui::OpenPopup(popup);
            ImGui::EndDisabled();
            if (ImGui::BeginPopup(popup)) {
                items();
                ImGui::EndPopup();
            }
        }, [name, enabled, items] {
            if (ImGui::BeginMenu(name, enabled)) {
                items();
                ImGui::EndMenu();
            }
        });
    };

    const float displayWidth = ImGui::CalcTextSize("Display 1").x + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f;
    add(displayWidth, 5, [displayWidth] {
        ImGui::SetNextItemWidth(displayWidth);
        if (ImGui::BeginCombo("##GameDisplay", "Display 1")) {
            ImGui::Selectable("Display 1", true);
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Target display");
    }, nullptr);

    // Build Profiles R9: the active profile, whose identity, defines and Scene List Play uses
    if (const auto& profiles = buildprofiles::view(project->getProjectPath()); profiles.active) {
        const std::string profile = profiles.active->name;
        // what it changes in a build and not here: the settings it overrides
        const std::map<std::string, mcp::Json>& overrides = profiles.active->overrides;
        const std::string shown = textfit::line("Profile: " + profile, Theme::dpi(160.0f)) + (overrides.empty() ? "" : " " ICON_FA_TRIANGLE_EXCLAMATION);
        std::string ignored;
        for (const auto& [key, value] : overrides) ignored += "\n- " + key;
        if (!ignored.empty()) ignored = "\nNot in Play:" + ignored;
        add(ImGui::CalcTextSize(shown.c_str()).x, 40, [profile, shown, ignored] {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", shown.c_str());
            ImGui::SetItemTooltip("Play uses Build Profile '%s''s Product Name, Identifier, Version Suffix, Scripting Define Symbols and Scene "
                                  "List; the settings it overrides apply to builds only (File > Build Settings)%s", profile.c_str(), ignored.c_str());
        }, [profile] { ImGui::MenuItem(("Build Profile: " + profile).c_str(), nullptr, false, false); });
    }

    // ---- the simulated device
    const PlatformSimulation& simulation = Platform::getSimulation();
    const DeviceProfile* device = simulation.device;
    std::string deviceLabel = device ? device->name : "No Device";
    if (!settings.language.empty()) deviceLabel += " | " + settings.language;
    // R31: the language the game resolved, when the String Tables made it another ("ja-JP -> ja")
    const std::string& resolved = Localization::getLanguage();
    if (!settings.language.empty() && !resolved.empty() && resolved != settings.language) deviceLabel += " \xE2\x86\x92 " + resolved;
    addCombo("##GameDeviceCombo", "Device", ICON_FA_MOBILE_SCREEN_BUTTON " ", deviceLabel, Theme::dpi(named ? 240.0f : 150.0f), device ? 72 : 60, true,
             "Device simulation: the phone or tablet the game sees (System.getDeviceModel, Engine.platform, Screen.dpi, "
             "Screen.orientation, touch) and the language (System.getSystemLanguage). Editor only.", [this] { drawDeviceItems(); });

    const bool canRotate = device && nextProfileOrientation(*device, simulation.orientation, getRotatableOrientations()) != simulation.orientation;
    const char* orientation = PlatformRules::orientationName(simulation.orientation);
    add(textfit::buttonWidth(ICON_FA_ROTATE), device ? 70 : 16, [this, canRotate, orientation] {
        const bool simulated = Platform::getSimulation().device != nullptr;
        ImGui::BeginDisabled(!canRotate);
        if (ImGui::Button(ICON_FA_ROTATE "##GameRotate")) rotateDevice();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (!simulated) ImGui::SetTooltip("Rotate the simulated device (pick a device first)");
            else if (!canRotate) ImGui::SetTooltip("The game allows only %s (Screen.orientation)", orientation);
            else ImGui::SetTooltip("Rotate the simulated device (now %s)", orientation);
        }
    }, [this, canRotate] {
        if (ImGui::MenuItem("Rotate Device", nullptr, false, canRotate)) rotateDevice();
    });
    // the device's screen drawn over the game, and its safe area outlined
    addToggle(ICON_FA_MOBILE "##GameDeviceOverlay", "Device Overlay", settings.deviceOverlay,
              device ? "Device Overlay: the simulated device's rounded corners, cutout and home indicator over the game"
                     : "Device Overlay: a simulated device's rounded corners, cutout and home indicator (pick a device first)",
              device ? 64 : 15, device != nullptr, [this] {
        settings.deviceOverlay = !settings.deviceOverlay;
        saveSettings();
    });
    addToggle(ICON_FA_VECTOR_SQUARE "##GameSafeAreaOutline", "Safe Area", settings.safeAreaOutline,
              device ? "Safe Area: outline Screen.safeArea (the part of the screen the game's UI should keep to)"
                     : "Safe Area: outline the part of a simulated device's screen the game's UI should keep to (pick a device first)",
              device ? 63 : 14, device != nullptr, [this] {
        settings.safeAreaOutline = !settings.safeAreaOutline;
        saveSettings();
    });

    addToggle(ICON_FA_KEYBOARD "##GameOnScreenKeyboard", "On-screen Keyboard", settings.onScreenKeyboard,
              device ? "On-screen Keyboard: opens over the game while one of its text fields has the focus (Screen.keyboardArea)"
                     : "On-screen Keyboard: a simulated device's, while a text field of the game has the focus (pick a device first)",
              device ? 62 : 13, device != nullptr, [this] {
        settings.onScreenKeyboard = !settings.onScreenKeyboard;
        saveSettings();
    });

    // ---- the aspect or the fixed resolution
    std::string sizeLabel = aspectName(settings.aspect);
    if (device) {
        int deviceWidth = 0, deviceHeight = 0;
        float deviceDpi = 0.0f;
        getFixedResolution(deviceWidth, deviceHeight, deviceDpi);
        sizeLabel = std::to_string(deviceWidth) + "x" + std::to_string(deviceHeight);
    } else if (!settings.resolution.empty()) {
        sizeLabel = std::to_string(settings.resolutionWidth) + "x" + std::to_string(settings.resolutionHeight);
    }
    // (cut rather than gone in the narrowest view)
    addCombo("##GameAspect", "Aspect", "", sizeLabel, std::min(Theme::dpi(170.0f), std::max(room - textfit::buttonWidth("\xC2\xBB") - spacing, comboFrame)), 100,
             device == nullptr, device ? (simulation.webPixelRatio > 0.0f ? "What the web game draws at on this device: its screen, up to Project Settings > Web > Max Pixel Ratio"
                                                                       : "The simulated device's screen sets the resolution")
                                       : "Aspect ratio, or a fixed resolution the game renders at (fitted to the view)", [this] { drawAspectItems(); });

    // S41 R20: a shown scene drawn through a Pixel Perfect Camera gets the Pixel Scale, and its image
    // is magnified by whole numbers only
    PixelPerfectViewRequest pixelRequest;
    const bool pixelPerfect = shownPixelPerfect(pixelRequest);
    if (pixelPerfect) {
        const jasperengine::pixelart::PixelPerfectLayout shown = Engine::computePixelPerfectView(pixelRequest, width, height, settings.pixelScale);
        std::string label = settings.pixelScale == 0 ? std::string("Auto") : std::to_string(settings.pixelScale) + "x";
        std::string tooltip = "Pixel Scale: screen pixels per base pixel of the Pixel Perfect Camera (Auto: the largest that fits). 1x shows "
                              "the base resolution at one physical pixel per pixel: check pixel art at 1x.";
        if (shown.baseWidth > 0) {
            tooltip += "\nNow " + std::to_string(shown.baseWidth) + "x" + std::to_string(shown.baseHeight) + " at " + std::to_string(shown.scale) + "x";
            if (settings.pixelScale == 0) label += " (" + std::to_string(shown.scale) + "x)";
        }
        addCombo("##GamePixelScale", "Pixel Scale", "Pixels: ", label, Theme::dpi(140.0f), 82, true, tooltip, [this, pixelRequest] { drawPixelScaleItems(pixelRequest); });
    }

    // ---- Scale, with how much the image of a fixed resolution is shrunk to fit
    const float sliderWidth = Theme::dpi(90.0f);
    std::string fitText;
    if (fixed && std::fabs(fitScale - 1.0f) > 0.005f) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.0f%%", fitScale * 100.0f);
        fitText = text;
    }
    const float scaleNameWidth = named ? ImGui::CalcTextSize("Scale").x + spacing : 0.0f;
    add(scaleNameWidth + sliderWidth + (fitText.empty() ? 0.0f : spacing + ImGui::CalcTextSize(fitText.c_str()).x), 80, [this, named, sliderWidth, fitText, pixelPerfect] {
        if (named) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Scale");
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(sliderWidth);
        drawScaleSlider("##GameScale", pixelPerfect);
        if (!fitText.empty()) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", fitText.c_str());
            ImGui::SetItemTooltip("At Scale 1x the image is shown at %s of its size, to fit the view", fitText.c_str());
        }
    }, [this, sliderWidth, pixelPerfect] {
        ImGui::SetNextItemWidth(sliderWidth);
        drawScaleSlider("Scale", pixelPerfect);
    });

    // Preview Atmosphere Quality: the tier of volumetric fog and clouds this view shows
    static const char* const atmosphereLabels[] = {"Project", "Off", "Low", "Medium", "High"};
    const int atmosphereIndex = std::clamp(settings.atmosphereQuality + 1, 0, 4);
    addCombo("##GameAtmosphere", "Fog & Clouds", ICON_FA_SMOG " ", atmosphereLabels[atmosphereIndex], Theme::dpi(120.0f), atmosphereIndex ? 58 : 32, true,
             "Preview Atmosphere Quality: the volumetric fog and clouds tier of this view (Project: the project's "
             "Atmosphere Quality, in Play the simulated platform's). A script's Engine.setAtmosphereQuality still wins.", [this, atmosphereIndex] {
        for (int i = 0; i < 5; i++) {
            if (ImGui::Selectable(atmosphereLabels[i], atmosphereIndex == i)) {
                settings.atmosphereQuality = i - 1;
                editPassDirty = true;
                saveSettings();
            }
        }
    });

    // the Device Tier, its platform and the thermal state the game sees (S56)
    const DeviceSimulation tierSimulation = getDeviceSimulation();
    std::string tierLabel = settings.deviceTier >= 0 ? DeviceNames::tierLabel(*tierSimulation.tier)
                          : tierSimulation.tier ? std::string("Auto (") + DeviceNames::tierLabel(*tierSimulation.tier) + ")" : std::string("Auto");
    if (settings.devicePlatform >= 0) tierLabel += std::string(" | ") + DeviceNames::platformLabel(*tierSimulation.platform);
    if (tierSimulation.thermal) tierLabel += std::string(" | ") + DeviceNames::thermalLabel(*tierSimulation.thermal);
    if (tierSimulation.frameRate > 0) tierLabel += " | " + std::to_string(tierSimulation.frameRate) + " fps";
    if (tierSimulation.basicGraphics) tierLabel += " | Old Graphics";
    const DeviceDetection& detection = Device::getDetection();
    const std::string tierNote = getDeviceTierNote();
    addCombo("##GameDeviceTierCombo", "Device Tier", "Tier: ", tierLabel, Theme::dpi(named ? 260.0f : 130.0f), tierSimulation.tier || tierSimulation.thermal ? 59 : 31, true,
             "Device simulation in Play: the Device Tier whose overrides apply (Project Settings > Quality > Device "
             "Tiers), the platform whose quality the game takes (shadows, lights, fog, foliage, terrain, materials, HTML UI "
             "edges and its tier table) and the thermal state the game sees. Play also runs no faster than the game does on that platform. Auto applies the project's Forced Tier of the "
             "platform, else the simulated phone's, else none; this machine detects " + (detection.detected ? detection.reason : std::string("nothing yet")) + "." +
             (tierNote.empty() ? "" : "\n" + tierNote),
             [this] { drawDeviceTierItems(); });

    // what that changes in the game, counted, before the menu is ever opened; it opens Device Preview
    const DeviceTarget previewTarget = DevicePreviewWindow::targetOf(*this);
    const std::string previewLabel = DevicePreviewWindow::summary(
        previewTarget, previewTarget.isThisComputer() ? 0 : latestDeviceDifferences(*project, previewTarget)->different);
    add(textfit::buttonWidth(previewLabel.c_str()), previewTarget.isThisComputer() ? 28 : 89, [previewLabel, previewTarget] {
        if (toggleButton((previewLabel + "##GameDevicePreview").c_str(), !previewTarget.isThisComputer(),
                         "What the game does differently on another platform or Device Tier (Window > General > Device Preview)"))
            Backend::getApp().getDevicePreviewWindow()->open();
        if (UIProbe::enabled()) UIProbe::item("game.devicePreview");
    }, [previewLabel] {
        if (ImGui::MenuItem((previewLabel + "...##GameDevicePreview").c_str())) Backend::getApp().getDevicePreviewWindow()->open();
    });

    // the game's window without the focus, in the background or hidden
    {
        const bool playing = project->isPlaySessionActive();
        const bool away = playing && (!Engine::isFocused() || Engine::isPaused() || Platform::isGameHiddenSimulated());
        addMenu(ICON_FA_WINDOW_RESTORE "##GameAppState", "##GameAppStateMenu", "App State", away,
                playing ? "App State: take the focus from the running game, send it to the background or hide its window"
                        : "App State: take the focus from the running game, send it to the background or hide its window (in Play)",
                away ? 62 : 29, playing, [this] { drawAppStateItems(); });
    }

    // S48 R40: a screen transition played over the view
    addMenu(ICON_FA_CIRCLE_HALF_STROKE "##GameTransition", "##GameTransitionMenu", "Transition", jasperengine::pixelart::ScreenTransition::isActive(),
            "Transition: play a screen transition (cover, hold, reveal) over the Game view, in edit mode or Play", 30, true, [this] { drawTransitionItems(); });
    if (transitionPreviewColourEditing()) {
        // the menu is closed while the Color window picks: its field has to be drawn somewhere
        const float fieldWidth = Theme::dpi(160.0f);
        add(ImGui::CalcTextSize("Preview Colour").x + spacing + fieldWidth, 99, [this] {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Preview Colour");
            ImGui::SameLine();
            transitionPreviewColourField(transitionPreviewColor);
        }, [this] { transitionPreviewColourField(transitionPreviewColor); });
    }

    // S48 R40: the shown scene's one selected GameObject drawn at N times on backdrops, with checks
    {
        const bool one = project->getSelectedEntities(getTargetSceneId()).size() == 1;
        const char* tooltip = one ? "capture the selected GameObject at fixed times into a labelled contact sheet, with effect checks"
                                  : "select one GameObject of the shown scene to capture it";
        const char* label = named ? "Contact Sheet...##GameContactSheet" : ICON_FA_TABLE_CELLS "##GameContactSheet";
        add(textfit::buttonWidth(label), 25, [this, one, tooltip, label] {
            ImGui::BeginDisabled(!one);
            if (ImGui::Button(label)) openContactSheet();
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Contact Sheet: %s", tooltip);
        }, [this, one, tooltip] {
            if (ImGui::MenuItem("Contact Sheet...##GameContactSheet", nullptr, false, one)) openContactSheet();
            ImGui::SetItemTooltip("%s", tooltip);
        });
    }

    // ---- what Play and the view simulate
    // Simulate platform textures (S14 R26): the family the views render cooked textures with
    TextureCookQueue& cooks = TextureCookQueue::get();
    const TextureFamily viewFamily = cooks.getViewFamily();
    addMenu(named ? std::string(ICON_FA_IMAGE " ") + textureFamilyLabel(viewFamily) + "##GameTextures" : std::string(ICON_FA_IMAGE "##GameTextures"),
            "##GameTexturesPopup", "Platform Textures", viewFamily != TextureFamily::Desktop,
            "Simulate platform textures: render with the Desktop, Mobile or Web cook of every texture (decoded "
            "on the CPU when this GPU cannot sample it), to see their artefacts before an export",
            viewFamily != TextureFamily::Desktop ? 77 : 33, cooks.getProject() == project, [this] {
        TextureCookQueue& queue = TextureCookQueue::get();
        for (TextureFamily family : {TextureFamily::Desktop, TextureFamily::Mobile, TextureFamily::AndroidEtc2, TextureFamily::Web}) {
            if (family == TextureFamily::AndroidEtc2 && !project->settings().getTextureSettings().androidEtc2Fallback) continue;
            if (ImGui::MenuItem(textureFamilyLabel(family), nullptr, family == queue.getViewFamily())) queue.setViewFamily(family);
        }
    });

    const bool debuggerShown = playedDocuments && playedDocuments->isDebuggerVisible();
    addToggle(named ? "HTML UI Debugger##GameHtmlUiDebugger" : ICON_FA_BUG "##GameHtmlUiDebugger", "HTML UI Debugger", debuggerShown,
              playedDocuments ? "HTML UI Debugger: RmlUi's element inspector over the playing scene's documents"
                              : "HTML UI Debugger: RmlUi's element inspector over the playing scene's documents (play a scene that has one)",
              24, playedDocuments != nullptr, [this, playedDocuments, playedSceneId, debuggerShown] {
        if (playedDocuments->setDebuggerVisible(!debuggerShown)) htmlUiDebuggerSceneId = debuggerShown ? NULL_PROJECT_SCENE : playedSceneId;
    });

    // Both the toolbar and the overflow menu show the live counters while open.
    const bool offline = Http::isOfflineSimulated();
    addMenu(ICON_FA_WIFI "##GameNetwork", "##GameNetworkMenu", "Network", offline, offline
            ? "Network: Offline (simulated). HTTP requests and sockets outside localhost fail with errorCode \"offline\"."
            : "Network: Online. Simulate a device without a connection (HTTP requests and sockets fail with \"offline\")", offline ? 88 : 45, true, [offline] {
        if (ImGui::MenuItem("Online", nullptr, !offline)) Http::setOfflineSimulated(false);
        if (ImGui::MenuItem("Offline (simulated)", nullptr, offline)) Http::setOfflineSimulated(true);
        ImGui::Separator();
        const auto http = Http::getStats();
        const auto sockets = Network::getStats();
        ImGui::Text("HTTP   %u active   %u queued   %u failed", http.active, http.queued, http.failed);
        ImGui::Text("Sockets   %u active   %u reconnects   %u failed", sockets.active, sockets.reconnects, sockets.failed);
        ImGui::Text("Socket data   %llu B sent   %llu B received",
                    (unsigned long long)sockets.bytesSent, (unsigned long long)sockets.bytesReceived);
        ImGui::Separator();
        textfit::wrappedDisabled("Localhost stays online. Simulation only applies in Play.");
    });

    // Play Data (project-test-runner R21, R41): picked before Play, as Simulate Touch; its name in
    // full while it is not Project, even as icons
    const bool customPlayData = playDataChoice != "project";
    const std::string playDataLabel = customPlayData ? textfit::line(std::string(ICON_FA_DATABASE " ") + (playDataChoice == "clean" ? std::string("Clean") : playDataChoice), Theme::dpi(130.0f)) + "##GamePlayData"
                                                     : std::string(named ? "Play Data##GamePlayData" : ICON_FA_DATABASE "##GamePlayData");
    const bool stopped = !project->isAnyScenePlaying();
    add(textfit::buttonWidth(playDataLabel.c_str()), customPlayData ? 87 : 47, [this, customPlayData, playDataLabel, stopped] {
        ImGui::BeginDisabled(!stopped);
        if (customPlayData) ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::PrefabText);
        const bool pressed = toggleButton(playDataLabel.c_str(), customPlayData,
                     "Play Data: the folder data:// and PlayerPrefs are in Play. Project (the project's own), Clean (an empty folder each "
                     "Play) or a snapshot of Tests/Data (a fresh copy each Play). Picked before Play");
        if (customPlayData) ImGui::PopStyleColor();
        ImGui::EndDisabled();
        if (pressed) ImGui::OpenPopup("##GamePlayDataMenu");
        if (ImGui::BeginPopup("##GamePlayDataMenu")) {
            drawPlayDataItems();
            ImGui::EndPopup();
        }
    }, [this, stopped] {
        if (ImGui::BeginMenu("Play Data", stopped)) {
            drawPlayDataItems();
            ImGui::EndMenu();
        }
    });

    const bool simulateTouch = project->settings().isSimulateTouch();
    addToggle(ICON_FA_MOBILE_SCREEN "##GameTouch", "Simulate Touch", simulateTouch,
              "Simulate touch: play as a touch device (the mouse acts as one finger). Release the left button with Alt held to keep that finger down: "
              "the next drag is a second finger (release Alt to lift the first). Picked before Play", simulateTouch ? 86 : 49, stopped, [this, simulateTouch] {
        project->settings().setSimulateTouch(!simulateTouch);
        project->saveWorkspaceFile();
    });

    // Input Scheme: Auto follows the last device used; a forced one applies at Play start and at
    // once during Play (Simulate Touch stays the device's capability). Its icon: the scheme the game
    // treats as the device in use (during Play), else the forced one
    const std::string forcedScheme = project->settings().getInputSchemeOverride();
    InputScheme shownScheme = InputScheme::KeyboardMouse;
    if (!stopped) shownScheme = InputSchemeTracker::getCurrent();
    else if (forcedScheme != "auto") InputSchemeTracker::parseScheme(forcedScheme, shownScheme);
    addMenu(shownScheme == InputScheme::Gamepad ? ICON_FA_GAMEPAD "##GameInputScheme"
            : shownScheme == InputScheme::Touch ? ICON_FA_HAND "##GameInputScheme"
                                                : ICON_FA_KEYBOARD "##GameInputScheme",
            "##GameInputSchemeMenu", "Input Scheme", forcedScheme != "auto",
            "Input Scheme: what the game treats as the device in use (Auto follows the last device used)", forcedScheme != "auto" ? 85 : 48, true, [this, forcedScheme] {
        static const char* const choices[][2] = {
            {"Auto", "auto"}, {"Keyboard & Mouse", "keyboard_mouse"}, {"Gamepad", "gamepad"}, {"Touch", "touch"}};
        for (const auto& choice : choices) {
            if (ImGui::MenuItem(choice[0], nullptr, forcedScheme == choice[1])) chooseInputScheme(project, choice[1]);
        }
        ImGui::Separator();
        const InputScheme current = InputSchemeTracker::getCurrent();
        std::string line = std::string("Current: ") +
            (current == InputScheme::KeyboardMouse ? "Keyboard & Mouse" : InputSchemeTracker::groupName(current));
        if (current == InputScheme::Gamepad)
            line += std::string(" (") + InputSchemeTracker::familyName(InputSchemeTracker::getGamepadFamily()) + ")";
        ImGui::MenuItem(line.c_str(), nullptr, false, false);
    });

    // ---- what is drawn over the game
    // the runtime collider / joint / contact lines (Physics.debugDraw), for every playing scene, and
    // what their colours tell (docs/specs/physics-gameplay-volumes.md R26)
    auto colorByItems = [] {
        ImGui::TextDisabled("Color By");
        const PhysicsDebugColor color = Physics::getDebugDrawColor();
        if (ImGui::MenuItem("Body Type", nullptr, color == PhysicsDebugColor::BODY_TYPE)) Physics::setDebugDrawColor(PhysicsDebugColor::BODY_TYPE);
        if (ImGui::MenuItem("Physics Material", nullptr, color == PhysicsDebugColor::PHYSICS_MATERIAL)) {
            Physics::setDebugDrawColor(PhysicsDebugColor::PHYSICS_MATERIAL);
            Physics::setDebugDraw(true);
        }
    };
    const char* physicsLabel = named ? "Physics##GamePhysicsDebug" : ICON_FA_CUBES "##GamePhysicsDebug";
    add(textfit::buttonWidth(physicsLabel), 46, [physicsLabel, colorByItems] {
        const bool on = Physics::isDebugDraw();
        if (toggleButton(physicsLabel, on, "Physics: draw colliders, joints and contacts while playing (right-click: Color By)")) Physics::setDebugDraw(!on);
        if (ImGui::BeginPopupContextItem("##PhysicsColorBy")) {
            colorByItems();
            ImGui::EndPopup();
        }
    }, [colorByItems] {
        if (ImGui::BeginMenu("Physics")) {
            const bool on = Physics::isDebugDraw();
            if (ImGui::MenuItem("Colliders, Joints and Contacts", nullptr, on)) Physics::setDebugDraw(!on);
            ImGui::Separator();
            colorByItems();
            ImGui::EndMenu();
        }
    });
    // Simulation Culling and Culling Group spheres while playing (saved with the Game view)
    addToggle(named ? "Culling##GameCullingDebug" : ICON_FA_EYE_SLASH "##GameCullingDebug", "Culling", settings.cullingDebug,
              "Culling: draw Simulation Culling spheres (green Full, yellow Reduced, red culled by "
              "distance, grey by unloaded ground), Culling Group spheres (cyan visible, dark blue not) and the focuses while playing", 26, true, [this] {
        settings.cullingDebug = !settings.cullingDebug;
        CullingSystem::setDebugDraw(settings.cullingDebug);
        saveSettings();
    });
    // the spatial queries scripts run (Physics.debugDrawQueries): shape, sweep and hits for 1 s
    addToggle(named ? "Queries##GamePhysicsQueries" : ICON_FA_MAGNIFYING_GLASS_LOCATION "##GamePhysicsQueries", "Physics Queries", Physics::isDebugDrawQueries(),
              "Physics Queries: draw the overlaps, casts and raycasts scripts run while playing "
              "(green with hits, red without), in the Game and Scene views", 27, true, [this] {
        settings.physicsQueries = !Physics::isDebugDrawQueries();
        Physics::setDebugDrawQueries(settings.physicsQueries);
        saveSettings();
    });

    addToggle(settings.playAsRelease || named ? "Release##GameAsRelease" : ICON_FA_BOX_ARCHIVE "##GameAsRelease", "Play as Release", settings.playAsRelease,
              "Play as Release: the next Play is no development build, as the game players get. Engine.isDevelopmentBuild is false; the debug "
              "overlay, console commands and Debug Draw are off unless Project Settings > Debug turns them on for all builds. Breakpoints still pause.",
              settings.playAsRelease ? 90 : 28, true, [this] {
        settings.playAsRelease = !settings.playAsRelease;
        saveSettings();
    });

    addToggle(named ? "Maximize On Play##GameMaximize" : ICON_FA_MAXIMIZE "##GameMaximize", "Maximize On Play", settings.maximizeOnPlay,
              "Maximize On Play: fill the editor with the Game view while playing", maximizedShown ? 98 : 75, true, [this] {
        settings.maximizeOnPlay = !settings.maximizeOnPlay;
        saveSettings();
    });
    return total;
}

bool editor::GameWindow::chooseInputScheme(Project* project, const std::string& scheme) {
    if (!project->settings().setInputSchemeOverride(scheme))
        return false;
    project->saveWorkspaceFile();
    return true;
}

void editor::GameWindow::drawSnapshotPopup() {
    if (snapshotPopupRequested) {
        ImGui::OpenPopup("Save Snapshot##GamePlayDataSnapshot");
        snapshotPopupRequested = false;
    }
    if (EditorModal::begin("Save Snapshot##GamePlayDataSnapshot", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        textfit::wrappedColored(ImGui::GetStyleColorVec4(ImGuiCol_Text), "Copies the Play data into Tests/Data/<name>/ (one undo step).");
        EditorModal::message("Copies the Play data into Tests/Data/<name>/ (one undo step).");
        EditorModal::inputText("Name", "name", snapshotName, sizeof(snapshotName));
        const std::string name = snapshotName;
        const std::vector<std::string> snapshots = gametests::listSnapshots(project->getProjectPath());
        const bool exists = std::find(snapshots.begin(), snapshots.end(), name) != snapshots.end();
        if (exists) ImGui::TextColored(Theme::Colors::WarningText, "A snapshot named %s exists: Save replaces its files.", name.c_str());
        if (!snapshotError.empty()) {
            ImGui::TextColored(Theme::Colors::ErrorText, "%s", snapshotError.c_str());
            EditorModal::error(snapshotError);
        }
        if (EditorModal::button(exists ? "Replace" : "Save", "ok")) {
            std::string error, warning;
            if (gametests::PlayData::get().saveSnapshot(project, name, error, warning)) {
                if (!warning.empty()) Out::warning("%s", warning.c_str());
                Out::info("Saved the Play data snapshot %s", name.c_str());
                ImGui::CloseCurrentPopup();
            } else {
                snapshotError = error;
            }
        }
        ImGui::SameLine();
        if (EditorModal::button("Cancel", "cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// "Add custom...": a named size and dpi, kept in this project's editor workspace
void editor::GameWindow::drawCustomResolutionPopup() {
    if (customPopupRequested) {
        customPopupRequested = false;
        std::snprintf(customName, sizeof(customName), "Custom %zu", project->settings().getCustomResolutions().size() + 1);
        ImGui::OpenPopup("Add Game View Resolution");
    }
    if (!EditorModal::begin("Add Game View Resolution", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    EditorModal::message("A custom resolution for the Game view.");

    ImGui::SetNextItemWidth(Theme::dpi(200.0f));
    EditorModal::inputText("Name", "name", customName, sizeof(customName));
    ImGui::SetNextItemWidth(Theme::dpi(200.0f));
    EditorModal::inputInt("Width", "width", &customWidth);
    ImGui::SetNextItemWidth(Theme::dpi(200.0f));
    EditorModal::inputInt("Height", "height", &customHeight);
    ImGui::SetNextItemWidth(Theme::dpi(200.0f));
    EditorModal::inputFloat("DPI", "dpi", &customDpi, 1.0f, 10.0f, "%.0f");
    ImGui::SetItemTooltip("Screen.dpi while this resolution is chosen (0: the computer's); Constant Physical Size uses it");
    customWidth = std::clamp(customWidth, 16, 16384);
    customHeight = std::clamp(customHeight, 16, 16384);
    customDpi = std::clamp(customDpi, 0.0f, 2000.0f);

    GameResolution resolution;
    resolution.name = customName;
    resolution.width = customWidth;
    resolution.height = customHeight;
    resolution.dpi = customDpi;
    std::string error;
    ImGui::BeginDisabled(resolution.name.empty());
    if (EditorModal::button("Add", "ok")) {
        if (addCustomResolution(resolution, &error)) {
            setResolution(resolution.name);
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (EditorModal::button("Cancel", "cancel")) ImGui::CloseCurrentPopup();
    EditorModal::error(error);
    if (!error.empty()) ImGui::TextColored(Theme::Colors::WarningText, "%s", error.c_str());
    ImGui::EndPopup();
}

// Device simulation (Unity's Device Simulator): a phone or tablet, how it is turned and the
// language the game sees. Editor only: builds never see any of it.
DeviceSimulation editor::GameWindow::getDeviceSimulation() const {
    return gameViewSimulation(settings, Platform::getSimulation().device, project->settings().getDeviceSettings());
}

std::string editor::GameWindow::getDeviceTierNote() const {
    return gameViewTierNote(settings, Platform::getSimulation().device, project->settings().getDeviceSettings());
}

void editor::GameWindow::drawDevicePopups() {
    if (customDeviceOpen) {
        ImGui::OpenPopup("Custom Device##GameCustomDevice");
        customDeviceOpen = false;
    }
    if (ImGui::BeginPopup("Custom Device##GameCustomDevice")) {
        ImGui::TextUnformatted("Portrait screen and safe-area insets, in pixels:");
        CustomDeviceSettings& edit = customDeviceEdit;
        const float fieldWidth = Theme::dpi(90.0f);
        auto intField = [&](const char* label, int& value) {
            ImGui::SetNextItemWidth(fieldWidth);
            ImGui::InputInt(label, &value, 0);
        };
        auto floatField = [&](const char* label, float& value) {
            ImGui::SetNextItemWidth(fieldWidth);
            ImGui::InputFloat(label, &value, 0.0f, 0.0f, "%.0f");
        };
        intField("Width##CustomDevice", edit.width);
        ImGui::SameLine();
        intField("Height##CustomDevice", edit.height);
        floatField("Top##CustomDevice", edit.top);
        ImGui::SameLine();
        floatField("Bottom##CustomDevice", edit.bottom);
        floatField("Left##CustomDevice", edit.left);
        ImGui::SameLine();
        floatField("Right##CustomDevice", edit.right);
        floatField("Corner Radius##CustomDevice", edit.cornerRadius);
        floatField("DPI##CustomDevice", edit.dpi);
        ImGui::SetItemTooltip("Screen.dpi on this screen (0: the computer's); Constant Physical Size uses it");
        edit.width = std::clamp(edit.width, 16, 16384);
        edit.height = std::clamp(edit.height, 16, 16384);
        edit.dpi = std::min(edit.dpi, 2000.0f);
        for (float* value : {&edit.top, &edit.bottom, &edit.left, &edit.right, &edit.cornerRadius, &edit.dpi}) {
            if (!std::isfinite(*value) || *value < 0.0f) *value = 0.0f;
        }
        if (ImGui::Button("Apply##CustomDevice")) {
            settings.custom = edit;
            chooseDevice("custom");
            applySimulation();
            saveSettings();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##CustomDevice")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (customLanguageOpen) {
        ImGui::OpenPopup("Simulated Language##GameLanguage");
        customLanguageOpen = false;
    }
    if (ImGui::BeginPopup("Simulated Language##GameLanguage")) {
        ImGui::TextUnformatted("Language tag (BCP 47), e.g. es-MX, pt-BR, zh-Hant-TW:");
        ImGui::SetNextItemWidth(Theme::dpi(160.0f));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool entered = ImGui::InputText("##CustomLanguage", customLanguage, sizeof(customLanguage),
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Apply") || entered) {
            settings.language = LocaleRules::normalize(customLanguage);
            applySimulation();
            saveSettings();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (tiltOpen) {
        ImGui::OpenPopup("Simulated Tilt##GameTilt");
        tiltOpen = false;
    }
    if (ImGui::BeginPopup("Simulated Tilt##GameTilt")) {
        // the device's own frame in g, as Input.acceleration reads it with compensateSensors off
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + Theme::dpi(240.0f));
        ImGui::TextUnformatted("Accelerometer in g, the device's frame (x right, y up, z toward you):");
        ImGui::PopTextWrapPos();
        Vector3 acceleration = Platform::getSimulation().acceleration;
        bool changed = false;
        ImGui::SetNextItemWidth(Theme::dpi(220.0f));
        changed |= ImGui::SliderFloat("X##GameTilt", &acceleration.x, -1.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(Theme::dpi(220.0f));
        changed |= ImGui::SliderFloat("Y##GameTilt", &acceleration.y, -1.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(Theme::dpi(220.0f));
        changed |= ImGui::SliderFloat("Z##GameTilt", &acceleration.z, -1.0f, 1.0f, "%.2f");
        if (ImGui::Button("Face Up##GameTilt")) {
            acceleration = Vector3(0.0f, 0.0f, -1.0f);
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Upright##GameTilt")) {
            acceleration = Vector3(0.0f, -1.0f, 0.0f);
            changed = true;
        }
        if (changed)
            Platform::setSimulatedAcceleration(acceleration);
        ImGui::TextDisabled("%s", Input::isAccelerometerActive() ? "The game reads it now." : "The game reads it once Play reads Input.acceleration.");
        ImGui::EndPopup();
    }

}

ImVec2 editor::GameWindow::zoomedPan(const ImVec2& pan, const ImVec2& pointer, float from, float to) {
    // the image point under the pointer stays there
    const float ratio = from > 0.0f ? to / from : 1.0f;
    return ImVec2(pointer.x - (pointer.x - pan.x) * ratio, pointer.y - (pointer.y - pan.y) * ratio);
}

ImVec2 editor::GameWindow::limitedPan(const ImVec2& pan, const ImVec2& areaSize, float scale) {
    const float x = std::max(0.0f, areaSize.x * (scale - 1.0f) * 0.5f);
    const float y = std::max(0.0f, areaSize.y * (scale - 1.0f) * 0.5f);
    return ImVec2(std::clamp(pan.x, -x, x), std::clamp(pan.y, -y, y));
}

// The wheel zooms at the pointer and a middle or Alt+left drag moves the zoomed image, while the game
// takes no input (stopped, paused). While it plays both are the game's: only Ctrl+wheel zooms, and the
// game still gets it
void editor::GameWindow::navigateImage(ImVec2 areaMin, ImVec2 areaSize, bool pixelPerfect, bool gameTakesInput) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsWindowHovered();
    float notches = 0.0f;
    ImVec2 moved(0.0f, 0.0f);
    if (gameTakesInput) {
        if (hovered && (io.KeyCtrl || io.KeySuper)) notches = canvasMouseWheel();
        draggingImage = false;
    } else {
        CanvasNavOptions options;
        options.stepped = pixelPerfect;
        const CanvasNav nav = canvasNavigation(ImGui::GetID("##GameImage"), hovered, options);
        if (hovered) notches = nav.zoomNotches();
        moved = ImVec2(nav.panX, nav.panY);
        if (hovered && settings.scale > MIN_SCALE && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)))) {
            draggingImage = true;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) draggingImage = false;
        if (draggingImage) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            moved = ImVec2(moved.x + io.MouseDelta.x, moved.y + io.MouseDelta.y);
        }
    }
    if (notches != 0.0f) {
        const float from = std::clamp(settings.scale, MIN_SCALE, MAX_SCALE);
        const float to = std::clamp(pixelPerfect ? std::round(from) + (notches > 0.0f ? 1.0f : -1.0f) : from * std::pow(1.15f, notches), MIN_SCALE, MAX_SCALE);
        const ImVec2 pointer(io.MousePos.x - areaMin.x - areaSize.x * 0.5f, io.MousePos.y - areaMin.y - areaSize.y * 0.5f);
        zoomPan = zoomedPan(zoomPan, pointer, from, to);
        settings.scale = to;
        saveScaleAt = ImGui::GetTime() + 0.5;
    }
    zoomPan = limitedPan(ImVec2(zoomPan.x + moved.x, zoomPan.y + moved.y), areaSize, std::clamp(settings.scale, MIN_SCALE, MAX_SCALE));
    if (saveScaleAt > 0.0 && ImGui::GetTime() >= saveScaleAt) {
        saveScaleAt = 0.0;
        saveSettings();
    }
}

void editor::GameWindow::drawContent(uint32_t sceneId) {
    drawToolbar();

    const bool focusCanvas = focusRequested;
    ImGui::BeginChild("GameCanvas", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        if (focusCanvas) {
            ImGui::SetWindowFocus();
        }

        visible = true;
        focused = ImGui::IsWindowFocused();

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
        const ImVec2 canvasMax(canvasMin.x + avail.x, canvasMin.y + avail.y);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(canvasMin, canvasMax, IM_COL32(0, 0, 0, 255));

        // Game area: the whole view, or the largest rect of the chosen aspect
        ImVec2 areaSize = avail;
        float aspect = 0.0f;
        const bool overridden = overrideWidth > 0 && overrideHeight > 0;
        if (overridden) aspect = (float)overrideWidth / (float)overrideHeight;
        if ((overridden || computeAspect(aspect)) && avail.x > 0.0f && avail.y > 0.0f) {
            if (avail.x / avail.y > aspect) {
                areaSize = ImVec2(std::floor(avail.y * aspect), avail.y);
            } else {
                areaSize = ImVec2(avail.x, std::floor(avail.x / aspect));
            }
        }
        const ImVec2 areaMin(std::floor(canvasMin.x + (avail.x - areaSize.x) * 0.5f),
                             std::floor(canvasMin.y + (avail.y - areaSize.y) * 0.5f));

        // Engine pixels per ImGui pixel, as the Scene view computes it
        ImGuiViewport* canvasViewport = ImGui::GetWindowViewport();
        ImVec2 fbScale = (canvasViewport && canvasViewport->FramebufferScale.x > 0.0f && canvasViewport->FramebufferScale.y > 0.0f)
            ? canvasViewport->FramebufferScale
            : ImGui::GetIO().DisplayFramebufferScale;
        float dpiScale = (canvasViewport && canvasViewport->DpiScale > 0.0f) ? canvasViewport->DpiScale : 1.0f;
        if (dpiScale < 0.5f || dpiScale > 8.0f) dpiScale = 1.0f;
        engineScale = Backend::sceneRenderScale(fbScale, dpiScale);
        // a Pixel Perfect Camera's view is laid out over physical pixels (R20): the framebuffer
        // gets one pixel per physical display pixel even where the backend renders the scene at
        // the DPI scale over a 1:1 framebuffer (Linux HiDPI), which would resample it
        PixelPerfectViewRequest pixelRequest;
        const bool pixelPerfect = shownPixelPerfect(pixelRequest);
        if (pixelPerfect) {
            engineScale = ImVec2(fbScale.x > 0.0f ? fbScale.x : 1.0f, fbScale.y > 0.0f ? fbScale.y : 1.0f);
        }

        // the Recorder's size: the image is that many engine pixels over the area
        if (overridden && areaSize.x > 0.0f && areaSize.y > 0.0f) {
            engineScale = ImVec2((float)overrideWidth / areaSize.x, (float)overrideHeight / areaSize.y);
        }
        int newWidth = overridden ? overrideWidth : (areaSize.x > 0.0f ? std::max(1, (int)std::lround(areaSize.x * engineScale.x)) : 0);
        int newHeight = overridden ? overrideHeight : (areaSize.y > 0.0f ? std::max(1, (int)std::lround(areaSize.y * engineScale.y)) : 0);
        // a fixed resolution renders at its own size, the image fitted to the area (the
        // Recorder's size wins over it)
        int fixedWidth = 0, fixedHeight = 0;
        float fixedDpi = 0.0f;
        fixed = !overridden && getFixedResolution(fixedWidth, fixedHeight, fixedDpi) && areaSize.x > 0.0f && areaSize.y > 0.0f;
        if (fixed) {
            newWidth = fixedWidth;
            newHeight = fixedHeight;
            // the image's screen pixels per game pixel (the toolbar's "(0.48x)"), then engine
            // pixels per ImGui pixel of the fitted image
            fitScale = areaSize.x * engineScale.x / (float)fixedWidth;
            engineScale = ImVec2((float)fixedWidth / areaSize.x, (float)fixedHeight / areaSize.y);
        } else {
            fitScale = 1.0f;
        }
        const bool resized = setViewSize(newWidth, newHeight);

        // Scale zooms into the image, moved by zoomPan; the child clips the rest
        const SceneProject* played = project->getScene(project->getPlaySessionSceneId());
        navigateImage(areaMin, areaSize, pixelPerfect, played && played->playState == ScenePlayState::PLAYING);
        float zoom = std::clamp(settings.scale, MIN_SCALE, MAX_SCALE);
        ImVec2 imageSize(areaSize.x * zoom, areaSize.y * zoom);
        ImVec2 imageMin(areaMin.x + (areaSize.x - imageSize.x) * 0.5f + zoomPan.x,
                        areaMin.y + (areaSize.y - imageSize.y) * 0.5f + zoomPan.y);
        if (pixelPerfect && engineScale.x > 0.0f && engineScale.y > 0.0f && width > 0 && height > 0) {
            // one framebuffer pixel per physical pixel (times a whole zoom): the image's size from
            // the framebuffer's, its corner on a physical pixel, no resampling (R20)
            zoom = std::round(zoom);
            imageSize = ImVec2((float)width / engineScale.x * zoom, (float)height / engineScale.y * zoom);
            imageMin = ImVec2(std::round((areaMin.x + (areaSize.x - imageSize.x) * 0.5f + zoomPan.x) * engineScale.x) / engineScale.x,
                              std::round((areaMin.y + (areaSize.y - imageSize.y) * 0.5f + zoomPan.y) * engineScale.y) / engineScale.y);
        }
        const ImVec2 imageMax(imageMin.x + imageSize.x, imageMin.y + imageSize.y);

        SceneProject* sceneProject = project->getScene(sceneId);
        const bool running = sceneProject && isRunning(sceneProject->playState)
            && sceneId == project->getPlaySessionSceneId();

        if (running) {
            // A paused game only redraws on demand: resizing or coming back into view
            // has to redraw it at this size
            if (resized || !hostedLastFrame) {
                sceneProject->needUpdateRender = true;
            }
            // Play changes the scene: redraw the edit view once it stops
            editPassDirty = true;
        }
        hostedLastFrame = running;

        ImTextureID texture{};
        const char* message = nullptr;
        if (!sceneProject || !sceneProject->scene || !sceneProject->sceneRender) {
            message = "No scene open";
        } else if (running) {
            if (framebuffer.isCreated()) {
                texture = Backend::getImGuiTexture(&framebuffer.getRender().getColorTexture());
            }
        } else if (sceneProject->playState == ScenePlayState::LOADING || sceneProject->playState == ScenePlayState::SAVING) {
            message = "Starting...";
        } else if (sceneProject->playState == ScenePlayState::CANCELLING) {
            message = "Stopping...";
        } else if (project->getPlaySessionSceneId() != NULL_PROJECT_SCENE) {
            message = "Starting...";
        } else if (editPassRendered && editPassSceneId == sceneId && framebuffer.isCreated()) {
            texture = Backend::getImGuiTexture(&framebuffer.getRender().getColorTexture());
        }

        if (texture != ImTextureID{}) {
            drawList->PushClipRect(canvasMin, canvasMax, true);
            // pixel art magnifies with nearest sampling (the backend's standard callbacks, where it has them)
            const ImGuiPlatformIO& platformIO = ImGui::GetPlatformIO();
            const bool nearest = pixelPerfect && platformIO.DrawCallback_SetSamplerNearest && platformIO.DrawCallback_SetSamplerLinear;
            if (nearest) drawList->AddCallback(platformIO.DrawCallback_SetSamplerNearest, nullptr);
            // Keyboard Avoidance draws the game higher, as its window does in a build
            const float shiftY = running && height > 0 ? Screen::getKeyboardShift() * imageSize.y / (float)height : 0.0f;
            drawList->PushClipRect(imageMin, imageMax, true);
            drawList->AddImage(texture, ImVec2(imageMin.x, imageMin.y - shiftY), ImVec2(imageMax.x, imageMax.y - shiftY));
            if (nearest) drawList->AddCallback(platformIO.DrawCallback_SetSamplerLinear, nullptr);
            if (const Rect keyboard = Screen::getKeyboardAreaPixels(); running && height > 0 && keyboard.getHeight() > 0.0f)
                drawKeyboard(drawList, ImVec2(imageMin.x, imageMin.y + keyboard.getY() * imageSize.y / (float)height), imageMax);
            drawList->PopClipRect();
            // the simulated device's screen over it (input is unaffected)
            const DeviceProfile* device = Platform::getSimulation().device;
            if (device && (settings.deviceOverlay || settings.safeAreaOutline)) {
                const Rect safe = safeAreaInImage(imageSize.x, imageSize.y);
                drawDeviceOverlay(drawList, imageMin, imageMax, *device, layoutOrientation, settings.safeAreaOutline, &safe,
                                  settings.deviceOverlay);
            }
            drawList->PopClipRect();
            // the eyedropper reads this image's texels (S27 R4)
            ui::registerViewImage(ImGui::GetWindowViewport()->ID, imageMin, imageMax, &framebuffer);
        }
        // every notice keeps off the others, in the view rather than the image: a phone's is narrow
        ViewOverlays overlays = viewOverlays(canvasMin, canvasMax);
        const float replayBarTop = reserveReplayBar(overlays);
        // maximized: how to get the editor back, fading out over the last second of 3
        if (const double left = maximizeHintUntil - ImGui::GetTime(); left > 0.0) {
            // the key is the game's while it has the keyboard: the menu item always answers
            const std::string keys = CommandCatalog::editor().menuShortcutText("playmode.maximizeOnPlay");
            const float alpha = static_cast<float>(std::min(1.0, left));
            drawOverlayText(drawList, overlays, OverlayAnchor::TopCentre, "Maximize On Play: Edit > Maximize On Play shows the editor" +
                            (keys.empty() ? std::string() : " (" + keys + " outside the game)"), IM_COL32(235, 235, 235, (int)(255 * alpha)),
                            IM_COL32(20, 20, 20, (int)(200 * alpha)));
        }
        // the Recorder's overlay: drawn over the view, never into the recorded image (S27 R26)
        const std::string recording = recorder::RecorderSession::get().overlayText();
        if (!recording.empty())
            drawOverlayText(drawList, overlays, OverlayAnchor::TopLeft, ICON_FA_CIRCLE "  " + recording, IM_COL32(255, 70, 70, 255));

        // Replay Input (input-recorder-and-input-scripts R40): what replays and where it is, and the
        // divergence once a checkpoint differs; the game ignores the editor's input meanwhile
        const std::string replaying = recordinput::RecordInput::get().bannerText();
        if (!replaying.empty()) {
            const std::string diverged = recordinput::RecordInput::get().divergenceText();
            const std::string text = replaying + (diverged.empty() ? std::string() : "\n" + diverged) + "\nEditor input to the game is ignored";
            if (const auto rect = drawOverlayText(drawList, overlays, OverlayAnchor::TopCentre, text, diverged.empty() ? IM_COL32(255, 200, 80, 255) : IM_COL32(255, 110, 90, 255)))
                UIProbe::rect("game.replayBanner", rect->min.x, rect->min.y, rect->max.x, rect->max.y);
        }

        // a capture mutes the device: say why the game is silent (S35 R31)
        if (AudioCapture::isActive()) {
            if (const auto rect = drawOverlayText(drawList, overlays, OverlayAnchor::BottomLeft, "Capturing audio: output muted", IM_COL32(255, 255, 255, 255)))
                UIProbe::rect("game.capturingAudio", rect->min.x, rect->min.y, rect->max.x, rect->max.y);
        }

        // the Transition menu's edit-mode preview: the scene redraws every frame while it runs
        // (not the edit pass's dirty flag: a screenshot waits for that to settle)
        if (!running && sceneProject && sceneProject->playState == ScenePlayState::STOPPED && jasperengine::pixelart::ScreenTransition::isActive())
            sceneProject->needUpdateRender = true;

        // the Camera Shaker Inspector's edit-mode preview: redrawn every frame while it shakes
        if (!running && sceneProject && sceneProject->scene && sceneProject->playState == ScenePlayState::STOPPED) {
            std::shared_ptr<CameraControlSystem> cameras = sceneProject->scene->findSystem<CameraControlSystem>();
            if (cameras && cameras->isPreviewing()) {
                sceneProject->needUpdateRender = true;
                editPassDirty = true;
                drawOverlayText(drawList, overlays, OverlayAnchor::TopLeft, ICON_FA_BURST "  Shake preview", IM_COL32(255, 200, 80, 255));
            }
        }

        // Unity's notice: the game draws no world (no camera of its own), only the scene's
        // Background Color and its UI, drawn under it as an export draws them
        if (!message && sceneProject && sceneProject->scene && project->isNoCameraRendering(sceneId)) {
            static const char* const notice = "Display 1\nNo cameras rendering";
            const ImVec2 size = ImGui::CalcTextSize(notice);
            const ImVec2 at(canvasMin.x + (avail.x - size.x) * 0.5f, canvasMin.y + (avail.y - size.y) * 0.5f);
            const ImVec2 pad = Theme::dpi(ImVec2(10.0f, 6.0f));
            // stopped, the way out of it: the camera a new scene gets, as one undo step
            const char* createLabel = "Create Main Camera##GameCreateCamera";
            const ImVec2 button(textfit::buttonWidth(createLabel), ImGui::GetFrameHeight());
            const float gap = ImGui::GetStyle().ItemSpacing.y + pad.y;
            // (a scene with a main camera that draws nothing, disabled or into a texture, needs no second one;
            // a prefab's stage would save it into the prefab)
            const bool offer = !running && sceneProject->playState == ScenePlayState::STOPPED && sceneProject->mainCamera == NULL_ENTITY &&
                               !project->prefabs().isPrefabStage(sceneId) && avail.x > button.x + pad.x * 2.0f &&
                               avail.y > size.y + pad.y * 2.0f + (gap + button.y) * 2.0f;
            drawList->AddRectFilled(ImVec2(at.x - pad.x, at.y - pad.y), ImVec2(at.x + size.x + pad.x, at.y + size.y + pad.y),
                                    IM_COL32(20, 20, 20, 200), Theme::dpi(3.0f));
            drawList->AddText(at, IM_COL32(235, 235, 235, 255), notice);
            UIProbe::rect("game.noCameraNotice", at.x, at.y, at.x + size.x, at.y + size.y);
            overlays.reserve(ImVec2(std::min(at.x - pad.x, at.x + (size.x - button.x) * 0.5f), at.y - pad.y),
                             ImVec2(std::max(at.x + size.x + pad.x, at.x + (size.x + button.x) * 0.5f), at.y + size.y + pad.y + (offer ? gap + button.y : 0.0f)));
            if (offer) {
                ImGui::SetCursorScreenPos(ImVec2(std::floor(canvasMin.x + (avail.x - button.x) * 0.5f), at.y + size.y + gap));
                if (ImGui::Button(createLabel)) createMainCamera(*sceneProject);
            }
        }

        if (message) {
            const ImVec2 textSize = ImGui::CalcTextSize(message);
            drawList->AddText(ImVec2(canvasMin.x + (avail.x - textSize.x) * 0.5f, canvasMin.y + (avail.y - textSize.y) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_TextDisabled), message);
        }

        // the keyboard chip: while a field of the game is focused, the soft keyboard a phone would show;
        // a click copies its traits (and does not reach the game)
        bool overKeyboardChip = false;
        TextEntryTraits chipTraits;
        bool chipKeyboardOpen = false;
        if (running && sceneProject->playState == ScenePlayState::PLAYING && Engine::getTextEntryFocus(chipTraits, chipKeyboardOpen)) {
            if (const auto rect = drawOverlayText(drawList, overlays, OverlayAnchor::BottomCentre, keyboardChipText(chipTraits), IM_COL32(235, 235, 235, 255))) {
                overKeyboardChip = ImGui::IsWindowHovered() && rect->contains(ImGui::GetMousePos());
                if (overKeyboardChip) drawList->AddRect(rect->min, rect->max, IM_COL32(235, 235, 235, 160), Theme::dpi(4.0f));
                UIProbe::rect("game.keyboardChip", rect->min.x, rect->min.y, rect->max.x, rect->max.y);
            }
            if (overKeyboardChip) {
                ImGui::SetTooltip("Click to copy the keyboard's traits as JSON");
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    ImGui::SetClipboardText(keyboardChipJson(chipTraits).c_str());
            }
        }

        bool hovered = ImGui::IsWindowHovered() && !overKeyboardChip;
        if (running && sceneProject && sceneProject->scene) {
            // a Ctrl+click on the material colours reads the collider there, and is not the game's
            if (drawPhysicsMaterialOverlay(sceneProject, overlays, imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y),
                                           ImVec2(engineScale.x / zoom, engineScale.y / zoom), hovered)) {
                hovered = false;
            }
        }

        if (running && sceneProject->playState == ScenePlayState::PLAYING) {
            // Escape is the game's while it plays here (Unity): ImGui's keyboard navigation
            // would take it to leave this child window (its focus lost before PlayInput saw the
            // key). The claim applies from the next frame on and locks nothing, so every editor
            // reader of the key with the default owner test still sees the press (a captured
            // cursor's release among them)
            if (focused) {
                ImGui::SetKeyOwner(ImGuiKey_Escape, ImGui::GetID("##GameCanvasKeys"));
            }
            const ImVec2 inputScale(engineScale.x / zoom, engineScale.y / zoom);
            ImVec2 look = ImGui::GetIO().MouseDelta;
            Backend::holdGamePointer(hovered ? ImGui::GetMousePos() : placeInCanvas(canvasMin, canvasMax), look);
            if (inputBlockedReason.empty()) {
                playInput->forward(sceneId, imageMin, inputScale, hovered, focused, Backend::hasFocus(), look);
                cursorInView = hovered;
            } else {
                playInput->release(sceneId);
            }
        } else {
            playInput->release(sceneId);
        }
        // (a replay's bar sits there, and its banner says the same)
        if (!inputBlockedReason.empty() && running && !recordinput::RecordInput::get().transportShown())
            drawOverlayText(drawList, overlays, OverlayAnchor::BottomLeft, inputBlockedReason, IM_COL32(255, 200, 80, 255), IM_COL32(20, 20, 20, 220));

        // Play, unmistakable: a frame round the view, and a word while the game stands still. Only
        // here: the game's image (screenshots, recordings) has none of it
        if (running) {
            const bool paused = sceneProject->playState == ScenePlayState::PAUSED;
            drawPlayFrame(drawList, canvasMin, canvasMax, paused);
            if (paused) drawOverlayText(drawList, overlays, OverlayAnchor::TopCentre, ICON_FA_PAUSE "  Paused", IM_COL32(255, 200, 80, 255));
        }

        // the replay bar after every overlay of the canvas: a child window's background goes into
        // the canvas's draw list when it begins, so an overlay drawn later (the audio capture's
        // notice at the same corner) would show through the gaps between its widgets
        drawReplayBar(replayBarTop);

        if (settings.showStats) {
            drawStats(overlays, sceneProject);
        }
    }
    ImGui::EndChild();
}

float editor::GameWindow::reserveReplayBar(ViewOverlays& overlays) const {
    if (!recordinput::RecordInput::get().transportShown()) return 0.0f;
    const float top = overlays.max().y - std::max(replayBarHeight, ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f);
    overlays.reserve(ImVec2(overlays.min().x, top), overlays.max());
    return top;
}

void editor::GameWindow::drawReplayBar(float top) {
    recordinput::RecordInput& replay = recordinput::RecordInput::get();
    if (!replay.transportShown()) {
        replayBarMessage.clear();
        replayBarHeight = 0.0f;
        return;
    }
    const input::ParsedScript* script = replay.replayScript();
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMin().x, top));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(20, 20, 20, 255));
    if (ImGui::BeginChild("##ReplayBar", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        responsive::Flow row;
        const bool paused = replay.replayPaused();
        const char* pauseLabel = paused ? ICON_FA_PLAY " Resume##ReplayBar" : ICON_FA_PAUSE " Pause##ReplayBar";
        row.nextButton(pauseLabel);
        if (ImGui::Button(pauseLabel)) {
            if (paused) replay.resumeReplay();
            else replay.pauseReplay();
        }
        row.nextButton(ICON_FA_FORWARD_STEP " Step");
        ImGui::BeginDisabled(!paused);
        if (ImGui::Button(ICON_FA_FORWARD_STEP " Step##ReplayBar")) replay.stepReplay();
        ImGui::EndDisabled();
        row.next(Theme::dpi(110.0f) + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Speed").x);
        ImGui::SetNextItemWidth(Theme::dpi(110.0f));
        const bool speedOpen = ImGui::BeginCombo("Speed##ReplayBar", recordinput::speedName(replay.speed()));
        // BeginCombo reports no item to the test engine: find_ui_item finds Speed through this
        {
            ImGuiContext& g = *GImGui;   // (IMGUI_TEST_ENGINE_ITEM_INFO reads it)
            (void)g;
            IMGUI_TEST_ENGINE_ITEM_INFO(ImGui::GetItemID(), "Speed##ReplayBar", ImGuiItemStatusFlags_None);
        }
        if (speedOpen) {
            using Speed = recordinput::ReplaySpeed;
            for (const Speed speed : {Speed::Quarter, Speed::Half, Speed::Normal, Speed::Double, Speed::Quadruple, Speed::FastForward}) {
                if (ImGui::Selectable(recordinput::speedName(speed), replay.speed() == speed)) replay.setSpeed(speed);
            }
            ImGui::EndCombo();
        }
        const bool hasMarkers = script && !script->header.markers.empty();
        row.next(Theme::dpi(130.0f) + (hasMarkers ? textfit::buttonWidth(ICON_FA_BOOKMARK) : 0.0f));
        ImGui::SetNextItemWidth(Theme::dpi(130.0f));
        const bool entered = ImGui::InputTextWithHint("##ReplayRunToField", "frame or marker", replayRunTo, sizeof(replayRunTo),
                                                      ImGuiInputTextFlags_EnterReturnsTrue);
        if (hasMarkers) {
            ImGui::SameLine(0.0f, 0.0f);
            if (ImGui::Button(ICON_FA_BOOKMARK "##ReplayMarkers")) ImGui::OpenPopup("##ReplayMarkerList");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Markers");
            if (ImGui::BeginPopup("##ReplayMarkerList")) {
                for (size_t i = 0; i < script->header.markers.size() && i < recordinput::MAX_LISTED_MARKERS; i++) {
                    const input::Marker& m = script->header.markers[i];
                    const std::string label = m.name + "  (frame " + std::to_string(m.frame) + ")##marker" + std::to_string(i);
                    if (ImGui::Selectable(label.c_str())) std::snprintf(replayRunTo, sizeof(replayRunTo), "%s", m.name.c_str());
                }
                ImGui::EndPopup();
            }
        }
        row.nextButton("Run To Frame");
        if (ImGui::Button("Run To Frame##ReplayBar") || entered) {
            std::string error;
            replayBarMessage = replay.runTo(replayRunTo, error) ? std::string() : error;
        }
        row.nextCheckbox("Pause At Divergence");
        bool pauseAtDivergence = replay.pauseOnDivergence();
        if (ImGui::Checkbox("Pause At Divergence##ReplayBar", &pauseAtDivergence)) replay.setPauseOnDivergence(pauseAtDivergence);
        std::string where = "frame " + std::to_string(std::max<int64_t>(replay.replayFrame(), 0)) + "/" +
                            std::to_string(script ? script->lastFrame() : 0);
        if (replay.pausedAtLastPause()) {
            const recordinput::PauseReport& pause = *replay.lastPause();
            where += "  \xc2\xb7  paused: " + pause.reason + (pause.marker.empty() ? std::string() : " " + pause.marker);
        }
        row.nextText(where.c_str());
        ImGui::AlignTextToFramePadding();
        textfit::wrappedDisabled(where.c_str());
        if (!replayBarMessage.empty()) textfit::wrappedColored(Theme::Colors::WarningText, replayBarMessage.c_str());
    }
    ImGui::EndChild();
    replayBarHeight = ImGui::GetItemRectSize().y;
    ImGui::PopStyleColor();
}

bool editor::GameWindow::drawPhysicsMaterialOverlay(SceneProject* sceneProject, ViewOverlays& overlays, ImVec2 imageMin, ImVec2 imageMax, ImVec2 inputScale, bool hovered) {
    if (!Physics::isDebugDraw() || Physics::getDebugDrawColor() != PhysicsDebugColor::PHYSICS_MATERIAL) {
        physicsReadout.clear();
        return false;
    }
    Scene* scene = sceneProject->scene;
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    // the legend: every material the scene's colliders and terrain layers name
    std::vector<std::pair<std::string, Vector4>> legend;
    auto addLegend = [&](const std::string& path) {
        for (const auto& entry : legend) if (entry.first == path) return;
        legend.push_back({path, Physics::debugMaterialColor(path, false)});
    };
    addLegend("");
    auto bodies = scene->getComponentArray<RigidbodyComponent>();
    for (size_t i = 0; i < bodies->size() && legend.size() < 16; i++) {
        const RigidbodyComponent& body = bodies->getComponentFromIndex(i);
        if (!body.material.empty()) addLegend(body.material);
        for (const Collider3D& collider : body.colliders) {
            if (!collider.material.empty()) addLegend(collider.material);
            for (const std::string& path : collider.physicsMaterials) if (!path.empty()) addLegend(path);
        }
    }
    auto bodies2D = scene->getComponentArray<Rigidbody2DComponent>();
    for (size_t i = 0; i < bodies2D->size() && legend.size() < 16; i++) {
        const Rigidbody2DComponent& body = bodies2D->getComponentFromIndex(i);
        if (!body.material.empty()) addLegend(body.material);
        for (const Collider2D& collider : body.colliders) if (!collider.material.empty()) addLegend(collider.material);
    }
    auto terrains = scene->getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < terrains->size() && legend.size() < 16; i++) {
        for (const TerrainSurfaceLayer& layer : terrains->getComponentFromIndex(i).surfaceLayers) {
            if (!layer.physicsMaterial.empty()) addLegend(layer.physicsMaterial);
        }
    }
    const ImVec2 pad = Theme::dpi(ImVec2(8.0f, 4.0f));
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float room = overlays.maxWidth() - pad.x * 2.0f;
    std::vector<std::string> names;
    const std::string title = textfit::line("Physics Materials (Ctrl+click: read)", room);
    float widest = ImGui::CalcTextSize(title.c_str()).x;
    for (const auto& entry : legend) {
        // the file name when the path does not fit
        names.push_back(entry.first.empty() ? std::string("(none)") : responsive::middle(entry.first, room - line));
        widest = std::max(widest, ImGui::CalcTextSize(names.back().c_str()).x + line);
    }
    const ImVec2 boxSize(widest + pad.x * 2.0f, line * (float)(legend.size() + 1) + pad.y * 2.0f);
    if (const auto at = overlays.place(OverlayAnchor::TopLeft, boxSize)) {
        const ImVec2 boxMin = *at;
        const ImVec2 boxMax(boxMin.x + boxSize.x, boxMin.y + boxSize.y);
        drawList->AddRectFilled(boxMin, boxMax, IM_COL32(20, 20, 20, 210), Theme::dpi(3.0f));
        drawList->AddText(ImVec2(boxMin.x + pad.x, boxMin.y + pad.y), IM_COL32(235, 235, 235, 255), title.c_str());
        for (size_t i = 0; i < legend.size(); i++) {
            const ImVec2 row(boxMin.x + pad.x, boxMin.y + pad.y + line * (float)(i + 1));
            const Vector4& c = legend[i].second;
            drawList->AddRectFilled(ImVec2(row.x, row.y + line * 0.2f), ImVec2(row.x + line * 0.6f, row.y + line * 0.8f),
                                    ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, 1.0f)));
            drawList->AddText(ImVec2(row.x + line, row.y), IM_COL32(220, 220, 220, 255), names[i].c_str());
        }
        UIProbe::rect("game.physicsMaterialLegend", boxMin.x, boxMin.y, boxMax.x, boxMax.y);
    }

    bool consumed = false;
    const ImVec2 mouse = ImGui::GetMousePos();
    if (hovered && ImGui::GetIO().KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            mouse.x >= imageMin.x && mouse.y >= imageMin.y && mouse.x < imageMax.x && mouse.y < imageMax.y) {
        consumed = true;
        physicsReadout.clear();
        const Entity cameraEntity = scene->getCamera();
        if (cameraEntity != NULL_ENTITY && scene->findComponent<CameraComponent>(cameraEntity)) {
            Camera camera(scene, cameraEntity);
            const float x = (mouse.x - imageMin.x) * inputScale.x;
            const float y = (mouse.y - imageMin.y) * inputScale.y;
            const Ray ray = camera.screenToRay(x, y);
            RayReturn hit = Ray::NO_HIT;
#ifdef JASPERENGINE_PHYSICS_3D
            if (scene->getComponentArray<RigidbodyComponent>()->size() > 0) hit = Physics::raycast(scene, ray);
#endif
#ifdef JASPERENGINE_PHYSICS_2D
            if (!hit.hit && bodies2D->size() > 0) {
                const Vector3 origin = ray.getOrigin();
                ColliderRef2D collider;
                if (PhysicsQueries2D::overlapPoint(scene, Vector2(origin.x, origin.y), collider)) {
                    hit = Ray::NO_HIT;
                    hit.hit = true;
                    hit.body = collider.entity;
                    hit.colliderIndex = (size_t)std::max(0, collider.index);
                    hit.scene = scene;
                    hit.body2D = true;
                }
            }
#endif
            if (hit.hit) {
                const PhysicsMaterial material = hit.body2D ? PhysicsSurfaces::materialOf2D(scene, hit.body, (int)hit.colliderIndex)
                                                            : PhysicsSurfaces::materialOf3D(scene, hit.body, (int)hit.colliderIndex, hit.part);
                const std::string described = PhysicsSurfaces::describe(material);
                physicsReadout = scene->getEntityName(hit.body) + "  collider " + std::to_string(hit.colliderIndex);
                if (hit.part >= 0) physicsReadout += "  part " + std::to_string(hit.part);
                physicsReadout += "\n" + (described.empty() ? std::string("no physics material (the body's friction and bounciness)") : described);
                if (material.valid()) {
                    char values[96];
                    std::snprintf(values, sizeof(values), "\nfriction %.2f  bounciness %.2f", material.getFriction(), material.getBounciness());
                    physicsReadout += values;
                }
            } else {
                physicsReadout = "No collider there";
            }
            physicsReadoutAt = mouse;
        }
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        physicsReadout.clear();
    }
    if (!physicsReadout.empty()) {
        const ImVec2 size = ImGui::CalcTextSize(physicsReadout.c_str());
        const ImVec2 at = responsive::keepInside(ImVec2(physicsReadoutAt.x + Theme::dpi(12.0f), physicsReadoutAt.y + Theme::dpi(12.0f)),
                                                 ImVec2(size.x + pad.x, size.y + pad.y), ImVec2(overlays.min().x + pad.x, overlays.min().y + pad.y), overlays.max());
        drawList->AddRectFilled(ImVec2(at.x - pad.x, at.y - pad.y), ImVec2(at.x + size.x + pad.x, at.y + size.y + pad.y), IM_COL32(20, 20, 20, 230),
                                Theme::dpi(3.0f));
        drawList->AddText(at, IM_COL32(235, 235, 235, 255), physicsReadout.c_str());
        UIProbe::rect("game.physicsMaterialReadout", at.x - pad.x, at.y - pad.y, at.x + size.x + pad.x, at.y + size.y + pad.y);
    }
    return consumed;
}

float editor::GameWindow::statsFrameRate(bool playing, bool paused, float editorFps, float& played) {
    if (!playing) return editorFps;
    if (paused) return played;
    played = editorFps;
    return editorFps;
}

void editor::GameWindow::drawStats(ViewOverlays& overlays, const SceneProject* sceneProject) {
    // the view's vertices and detail levels (spec S54 R12): the frame while playing, else the Game view's own
    const bool playing = project && project->isPlaySessionActive();
    Scene* scene = sceneProject ? sceneProject->scene : nullptr;
    RenderSystem* render = scene ? scene->getSystem<RenderSystem>().get() : nullptr;

    GameStatsInput in;
    in.paused = playing && sceneProject && sceneProject->playState == ScenePlayState::PAUSED;
    in.fps = statsFrameRate(playing, in.paused, ImGui::GetIO().Framerate, playedFrameRate);
    in.frame = Engine::getFrameStats();
    in.render = SystemRender::getRenderStats(SystemRender::FRAME_STATS_FRAME);
    const LodFrameStats lod = !render ? LodFrameStats() : (playing ? render->getLodStats() : render->getViewLodStats(GAME_VIEW_ID));
    appendMeshStatsLines(in.meshLines, playing ? in.frame.vertices : SystemRender::getRenderStats(GAME_VIEW_ID).vertices, lod,
                         scene && scene->isMeshLodEnabled());
    in.width = width;
    in.height = height;
    if (render) {
        in.msaaRequested = render->getMsaaStats().requested;
        in.msaaUsed = render->getMsaaStats().used;
    }
    in.targetFps = Engine::getTargetFrameRate();
    in.vSyncCount = Engine::getVSyncCount();
    const FrameTimeSample frameTime = FrameTimes::latest();
    if (frameTime.frame > 0) {
        in.cpuMs = frameTime.cpuMs;
        for (size_t i = FrameTimes::size(); i-- > 0 && FrameTimes::size() - i <= 8;) {
            if (FrameTimes::at(i).gpuMs >= 0.0f) {
                in.gpuMs = FrameTimes::at(i).gpuMs;
                break;
            }
        }
    }
    PerfSampler::watchThreadCpu();
    in.mainThreadCpuMs = PerfSampler::mainThreadCpuMsLastSecond();
    if (PerfSampler::isSampling()) in.sampling = PerfSampler::summary();
    if (const DeviceProfile* device = Platform::getSimulation().device)
        in.device = std::string(device->name) + ", " + PlatformRules::orientationName(Platform::getSimulation().orientation);
    in.deviceTier = std::string(Device::isTierApplied() ? DeviceNames::tierLabel(Device::getTier()) : "Auto (none applied)") + " (" +
                    DeviceNames::platformLabel(Device::getQualityPlatform()) + ")  Thermal: " + DeviceNames::thermalLabel(Device::getThermalState()) +
                    (QualityResolver::getThermalResponse() >= ThermalState::Serious ? ", responding" : "");
    const Rect safe = Screen::getSafeArea();
    in.safeArea[0] = std::round(safe.getX());
    in.safeArea[1] = std::round(safe.getY());
    in.safeArea[2] = std::round(safe.getWidth());
    in.safeArea[3] = std::round(safe.getHeight());
    // (the game's own frame while it plays, else the Game view's)
    if (const RenderSystem::BatchFrame* batching = render ? render->getBatchFrame(playing ? SystemRender::FRAME_STATS_FRAME : GAME_VIEW_ID) : nullptr) {
        if (batching->stats.enabled) in.batching = batching->stats;
    }
    if (scene) {
        if (auto culling = scene->findSystem<CullingSystem>()) in.culling = culling->getStats();
        UIDocumentSystem* documents = scene->getSystem<UIDocumentSystem>().get();
        if (documents && documents->hasDocuments()) in.htmlUi = documents->getRenderStats();
    }
    const uint64_t queryTotal = Physics::getQueryCount();
    const uint64_t queryHitTotal = Physics::getQueryHitCount();
    in.physicsQueries = queryTotal - statsQueryTotal;
    in.physicsQueryHits = queryHitTotal - statsQueryHitTotal;
    statsQueryTotal = queryTotal;
    statsQueryHitTotal = queryHitTotal;
    if (playing && ::jasperengine::pixelart::HitStop::isActive()) in.hitStop = ::jasperengine::pixelart::HitStop::getRemaining();

    std::vector<std::string> all = gameStatsLines(in);
    // game-ui-localization.md R31: this Play's localisation misses; a click opens the window on them
    size_t missLine = all.size();
    if (playing && Localization::isActive()) {
        uint32_t misses = 0;
        for (const Localization::Miss& miss : Localization::getMisses()) misses += miss.count;
        all.push_back("Localization: " + std::to_string(misses) + " misses (click: Localization Tables)");
    }
    const std::vector<ImVec2> starts = drawStatsBox(ImGui::GetWindowDrawList(), overlays, all, GAME_STATS_SUMMARY);
    // the Main Thread CPU and Sampling rows as items find_ui_item reports (drawn text is no item;
    // these take no input)
    ImGuiContext& g = *GImGui;   // (IMGUI_TEST_ENGINE_ITEM_INFO reads it)
    (void)g;
    for (size_t i = 0; i < starts.size(); i++) {
        const char* label = all[i].rfind("Main Thread CPU", 0) == 0 ? "Main Thread CPU##stats"
                            : all[i].rfind("Sampling", 0) == 0     ? "Sampling##stats"
                                                                   : nullptr;
        if (!label)
            continue;
        const ImVec2 min = starts[i];
        const ImRect rect(min, ImVec2(min.x + ImGui::CalcTextSize(all[i].c_str()).x, min.y + ImGui::GetTextLineHeight()));
        const ImGuiID id = ImGui::GetID(label);
        if (ImGui::ItemAdd(rect, id, nullptr, ImGuiItemFlags_NoNav))
            IMGUI_TEST_ENGINE_ITEM_INFO(id, label, 0);
    }
    if (missLine < starts.size() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImVec2 min = starts[missLine];
        const ImVec2 mouse = ImGui::GetMousePos();
        if (mouse.x >= min.x && mouse.x <= min.x + ImGui::CalcTextSize(all[missLine].c_str()).x &&
            mouse.y >= min.y && mouse.y < min.y + ImGui::GetTextLineHeightWithSpacing()) {
            Backend::getApp().getLocalizationTablesWindow()->openMisses();
        }
    }
}
