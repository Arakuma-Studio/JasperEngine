// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/TerrainQualityPanel.h"
#include "util/CppIdentifier.h"
#include "util/TextFit.h"
#include "util/Responsive.h"
#include "DialogFrame.h"
#include "export/SizeBudget.h"
#include "platform/DeviceRecords.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostSettings.h"
#include "component/TerrainComponent.h"
#include "ProjectSettingsWindow.h"
#include "buildprofile/BuildProfile.h"
#include "bundle/ContentProtection.h"
#include "localization/StringTableDocument.h"
#include "window/ProjectWindow.h"
#include "io/watch/LinkedFolders.h"
#include "window/EditorModal.h"
#include "widget/ColorMath.h"
#include "window/PlayInput.h"
#include "Input.h"
#include "widget/ColorField.h"
#include "shortcuts/CommandCatalog.h"
#include "settings/SettingsRegistry.h"
#include "reflect/Reflect.h"
#include "command/type/ShaderCreationSettingsCmd.h"
#include "command/type/SaveFolderCmd.h"
#include "command/type/SaveGameSettingsCmd.h"
#include "texture/TextureCookReport.h"
#include "util/FileDialogs.h"
#include "util/FileUtils.h"
#include "util/NativePlugins.h"
#include "Backend.h"
#include "asset/AssetTypes.h"
#include "App.h"
#include "util/Util.h"
#include "window/Widgets.h"
#include "Theme.h"
#include "external/IconsFontAwesome6.h"
#include "SettingsCategoryList.h"
#include "asset/AssetMap.h"
#include "window/CanvasScalerFields.h"
#include "audio/LoudnessMonitor.h"
#include "command/type/AudioSettingsCmd.h"
#include "audio/AudioCookSettings.h"
#include "audio/AudioMixer.h"
#include "subsystem/AudioSystem.h"
#include "EditorHost.h"
#include "command/type/DebugSettingsCmd.h"
#include "command/type/PhysicsQuerySettingsCmd.h"
#include "command/type/MaxDecalsSettingsCmd.h"
#include "command/type/SortingLayersCmd.h"
#include "component/SortingGroupComponent.h"
#include "component/MeshComponent.h"
#include "component/ParticleSystemComponent.h"
#include "component/PointsComponent.h"
#include "component/LineRendererComponent.h"
#include "component/TrailRendererComponent.h"
#include "util/UIProbe.h"
#include "window/TargetPlatformsUi.h"
#include "command/type/ApplePrivacySettingsCmd.h"
#include "command/type/NativePluginValuesCmd.h"
#include "util/NativeNeeds.h"
#include "input/InputActions.h"
#include "input/InputControlNames.h"
#include "input/InputManagerFormat.h"
#include "io/UserSettings.h"
#include "organisation/LabelOperations.h"
#include "Out.h"
#include "command/CommandHistory.h"
#include "command/type/InputActionsCmd.h"
#include "command/type/HtmlUiRenderSettingsCmd.h"
#include "command/type/DrawSubmissionSettingsCmd.h"
#include "command/type/TransitionSettingsCmd.h"
#include "command/type/DeviceSettingsCmd.h"
#include "device/Device.h"
#include "device/GpuQuirks.h"
#include "command/type/ThreadingSettingsCmd.h"
#include "command/type/AndroidSettingsCmd.h"
#include "command/type/AssetStrippingSettingsCmd.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "export/AssetStripping.h"
#include "player/PlayerModules.h"
#include "navigation/NavigationSettingsCmd.h"
#include "titleart/TitleArtSettingsCmd.h"
#include "titleart/localisation/TitleLanguageNames.h"
#include "util/TitleArtLanguage.h"
#include "model/ModelCookQueue.h"
#include "model/ModelSettingsCmd.h"
#include "pixelart/BuiltinPalettes.h"
#include "pixelart/PaletteAssets.h"
#include "pixelart/PaletteUse.h"
#include "command/type/ShaderGlobalsCmd.h"
#include "util/Color.h"
#include "imgui_internal.h"
#include "asset/ExcludedFolders.h"
#include "project/PlatformDefaultValues.h"
#include "project/ProjectModels.h"
#include "project/ProjectSettings.h"
#include "project/ProjectCook.h"
#include "project/ProjectShaders.h"
#include "particles/ParticleQaSettings.h"
#include "organisation/AssetLabels.h"

#include <algorithm>
#include <map>
#include <array>
#include <fstream>
#include <iterator>
#include <set>
#include <cmath>
#include <cctype>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace jasperengine::editor {

static const char* scalingModeNames[] = { "Fit Width", "Fit Height", "Expand", "Letterbox", "Crop", "Stretch", "Native", "Integer (Letterbox)", "Integer (Expand)" };
static const Scaling scalingModeValues[] = { Scaling::FITWIDTH, Scaling::FITHEIGHT, Scaling::EXPAND, Scaling::LETTERBOX, Scaling::CROP, Scaling::STRETCH, Scaling::NATIVE,
                                             Scaling::INTEGER, Scaling::INTEGER_EXPAND };
static const int scalingModeCount = sizeof(scalingModeValues) / sizeof(scalingModeValues[0]);

static const char* textureStrategyNames[] = { "Fit", "Resize", "None" };
static const char* htmlUiMsaaNames[] = { "Auto", "Off", "2x", "4x", "8x" };
static const int htmlUiMsaaValues[] = { 0, 1, 2, 4, 8 };
static constexpr int htmlUiMsaaCount = 5;

static int findHtmlUiMsaaIndex(int samples) {
    for (int i = 0; i < htmlUiMsaaCount; i++) {
        if (htmlUiMsaaValues[i] == samples) return i;
    }
    return 0;
}
static const TextureStrategy textureStrategyValues[] = { TextureStrategy::FIT, TextureStrategy::RESIZE, TextureStrategy::NONE };
static const int textureStrategyCount = sizeof(textureStrategyValues) / sizeof(textureStrategyValues[0]);
static const char* mobilePbrTierNames[] = { "Full", "Reduced" };
static const PbrTier mobilePbrTierValues[] = { PbrTier::FULL, PbrTier::REDUCED };
static int findMobilePbrTierIndex(PbrTier tier) { return tier == PbrTier::FULL ? 0 : 1; }
// LightMode's order (its values are the indices)
static const char* lightModeNames[] = { "Automatic", "Per Object", "Tiled" };
static const int lightModeCount = sizeof(lightModeNames) / sizeof(lightModeNames[0]);

static const char* windowModeNames[] = { "Windowed", "Maximized", "Fullscreen" };
static const WindowMode windowModeValues[] = { WindowMode::WINDOWED, WindowMode::MAXIMIZED, WindowMode::FULLSCREEN };
static const int windowModeCount = sizeof(windowModeValues) / sizeof(windowModeValues[0]);

static constexpr int cxxStandardCount = static_cast<int>(std::size(cxxStandards));

// "C++20", "C++23", ...: the combo labels of cxxStandards
static const char* const* cxxStandardNames() {
    static const auto labels = [] {
        std::array<std::string, std::size(cxxStandards)> result;
        for (size_t i = 0; i < result.size(); i++) result[i] = "C++" + std::to_string(cxxStandards[i]);
        return result;
    }();
    static const auto names = [] {
        std::array<const char*, std::size(cxxStandards)> result;
        for (size_t i = 0; i < result.size(); i++) result[i] = labels[i].c_str();
        return result;
    }();
    return names.data();
}

static const char* androidInternetAccessNames[] = { "Auto", "Require" };
static constexpr int androidInternetAccessCount = 2;
// Player > Resolution and Presentation, Unity's names and order
static const char* defaultOrientationNames[] = { "Portrait", "Portrait Upside Down", "Landscape Left", "Landscape Right", "Auto Rotation" };
static const ScreenOrientation defaultOrientationValues[] = {
    ScreenOrientation::Portrait,
    ScreenOrientation::PortraitUpsideDown,
    ScreenOrientation::LandscapeLeft,
    ScreenOrientation::LandscapeRight,
    ScreenOrientation::AutoRotation
};
static const int defaultOrientationCount = sizeof(defaultOrientationValues) / sizeof(defaultOrientationValues[0]);

struct AndroidPermissionInfo {
    const char* key;
    const char* manifestName;
};

static const AndroidPermissionInfo androidPermissionInfos[] = {
    { "internet", "INTERNET" },
    { "access_network_state", "ACCESS_NETWORK_STATE" },
    { "access_local_network", "ACCESS_LOCAL_NETWORK" },
    { "access_wifi_state", "ACCESS_WIFI_STATE" },
    { "change_wifi_multicast_state", "CHANGE_WIFI_MULTICAST_STATE" },
    { "change_network_state", "CHANGE_NETWORK_STATE" },
    { "change_wifi_state", "CHANGE_WIFI_STATE" },
    { "vibrate", "VIBRATE" },
    { "wake_lock", "WAKE_LOCK" },
    { "post_notifications", "POST_NOTIFICATIONS" },
    { "camera", "CAMERA" },
    { "record_audio", "RECORD_AUDIO" },
    { "access_coarse_location", "ACCESS_COARSE_LOCATION" },
    { "access_fine_location", "ACCESS_FINE_LOCATION" },
    { "access_location_extra_commands", "ACCESS_LOCATION_EXTRA_COMMANDS" },
    { "access_media_location", "ACCESS_MEDIA_LOCATION" },
    { "read_external_storage", "READ_EXTERNAL_STORAGE" },
    { "write_external_storage", "WRITE_EXTERNAL_STORAGE" },
    { "manage_external_storage", "MANAGE_EXTERNAL_STORAGE" },
    { "read_media_audio", "READ_MEDIA_AUDIO" },
    { "read_media_images", "READ_MEDIA_IMAGES" },
    { "read_media_video", "READ_MEDIA_VIDEO" },
    { "read_media_visual_user_selected", "READ_MEDIA_VISUAL_USER_SELECTED" },
    { "bluetooth", "BLUETOOTH" },
    { "bluetooth_admin", "BLUETOOTH_ADMIN" },
    { "bluetooth_connect", "BLUETOOTH_CONNECT" },
    { "bluetooth_scan", "BLUETOOTH_SCAN" },
    { "nfc", "NFC" },
    { "transmit_ir", "TRANSMIT_IR" },
    { "use_biometric", "USE_BIOMETRIC" },
    { "use_fingerprint", "USE_FINGERPRINT" },
    { "read_contacts", "READ_CONTACTS" },
    { "write_contacts", "WRITE_CONTACTS" },
    { "get_accounts", "GET_ACCOUNTS" },
    { "read_calendar", "READ_CALENDAR" },
    { "write_calendar", "WRITE_CALENDAR" },
    { "read_call_log", "READ_CALL_LOG" },
    { "write_call_log", "WRITE_CALL_LOG" },
    { "read_phone_state", "READ_PHONE_STATE" },
    { "call_phone", "CALL_PHONE" },
    { "read_sms", "READ_SMS" },
    { "write_sms", "WRITE_SMS" },
    { "send_sms", "SEND_SMS" },
    { "receive_sms", "RECEIVE_SMS" },
    { "receive_mms", "RECEIVE_MMS" },
    { "receive_wap_push", "RECEIVE_WAP_PUSH" },
    { "receive_boot_completed", "RECEIVE_BOOT_COMPLETED" },
    { "kill_background_processes", "KILL_BACKGROUND_PROCESSES" },
    { "modify_audio_settings", "MODIFY_AUDIO_SETTINGS" },
    { "set_wallpaper", "SET_WALLPAPER" },
    { "set_wallpaper_hints", "SET_WALLPAPER_HINTS" },
    { "write_settings", "WRITE_SETTINGS" },
};

static const int androidPermissionCount = sizeof(androidPermissionInfos) / sizeof(androidPermissionInfos[0]);


enum class ProjectCategory {
    Player,
    Graphics,
    Quality,
    Texture,
    Physics,
    Physics2D,
    Input,
    Audio,
    Scripting,
    Debug,
    TagsAndLayers,
    NativePlugins,
    Editor,
    Navigation,
    Mesh,
    TwoD,   // "2D" (S45: Sprite Atlas)
    Animation,
    PixelArt,
    Voxels,    // drawn from its settings rows (no page of its own here)
    TitleArt,
    Localization,
    Dialogue,
    Time,
    PresetManager,   // scene-check-presets-build-content R25 (ProjectSettingsPresets.cpp)
    UI,              // #984: Default Font
    Count
};

// ProjectCategory follows the order of the Project Settings pages in the settings registry
// (settings/SettingsRows.cpp), which lists them and their rows for the search
// (Audio, Debug and Native Plugins are pages there too, in this order)

static constexpr float projectSettingsPanelPadding = 12.0f;
static constexpr float projectSettingsButtonWidth = 120.0f;
static constexpr ImGuiWindowFlags projectNoScrollFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

static int findScalingIndex(Scaling mode) {
    for (int i = 0; i < scalingModeCount; i++) {
        if (scalingModeValues[i] == mode) return i;
    }
    return 0;
}

static int findTextureStrategyIndex(TextureStrategy strategy) {
    for (int i = 0; i < textureStrategyCount; i++) {
        if (textureStrategyValues[i] == strategy) return i;
    }
    return 0;
}

static int findWindowModeIndex(WindowMode mode) {
    for (int i = 0; i < windowModeCount; i++) {
        if (windowModeValues[i] == mode) return i;
    }
    return 0;
}

static int findCxxStandardIndex(int standard) {
    for (int i = 0; i < cxxStandardCount; i++) {
        if (cxxStandards[i] == standard) return i;
    }
    return 0;
}

static int findDefaultOrientationIndex(ScreenOrientation orientation) {
    for (int i = 0; i < defaultOrientationCount; i++) {
        if (defaultOrientationValues[i] == orientation) return i;
    }
    return defaultOrientationCount - 1;
}

// Opening and accepting the dialog must not truncate untouched persisted text.
template <size_t N>
static void applyTextBuffer(std::string& value, const char (&buffer)[N]) {
    if (value.compare(0, N - 1, buffer) != 0) {
        value = buffer;
    }
}

static bool isIdentifierPartValid(const std::string& value, size_t start, size_t end) {
    if (start >= end) return false;
    unsigned char first = static_cast<unsigned char>(value[start]);
    if (!std::isalpha(first) && value[start] != '_') return false;

    for (size_t i = start + 1; i < end; i++) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        if (!std::isalnum(c) && value[i] != '_') return false;
    }
    return true;
}

static bool isAppleIdentifierPartValid(const std::string& value, size_t start, size_t end) {
    if (start >= end || value[start] == '-' || value[end - 1] == '-') return false;

    for (size_t i = start; i < end; i++) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        if (!std::isalnum(c) && value[i] != '-') return false;
    }
    return true;
}

static bool isSharedIdentifierPartValid(const std::string& value, size_t start, size_t end) {
    if (start >= end || !std::isalpha(static_cast<unsigned char>(value[start]))) return false;

    for (size_t i = start; i < end; i++) {
        if (!std::isalnum(static_cast<unsigned char>(value[i]))) return false;
    }
    return true;
}

using IdentifierPartValidator = bool (*)(const std::string&, size_t, size_t);

static bool isDottedIdentifierValid(const std::string& value, IdentifierPartValidator partValid) {
    if (value.empty() || value.back() == '.') return false;
    size_t start = 0;
    int parts = 0;
    while (start < value.size()) {
        size_t dot = value.find('.', start);
        size_t end = dot == std::string::npos ? value.size() : dot;
        if (!partValid(value, start, end)) return false;
        parts++;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return parts >= 2;
}

static bool isJavaPackageNameValid(const std::string& value) {
    return isDottedIdentifierValid(value, isIdentifierPartValid);
}

// Apple allows the hyphens Android rejects, and rejects the underscores it allows.
static bool isAppleBundleIdentifierValid(const std::string& value) {
    return isDottedIdentifierValid(value, isAppleIdentifierPartValid);
}

// The shared id reaches both, so only what Apple and Android accept in common.
static bool isSharedIdentifierValid(const std::string& value) {
    return isDottedIdentifierValid(value, isSharedIdentifierPartValid);
}

// One to maxParts numeric parts, none above maxPart. Windows pads shorter values
// to the four its VERSIONINFO resource needs; Apple takes at most three.
static bool isNumericVersionValid(const std::string& value, int maxParts, unsigned int maxPart) {
    if (value.empty()) return false;

    size_t start = 0;
    int parts = 0;
    bool consumedAll = false;
    while (start <= value.size() && parts < maxParts) {
        size_t dot = value.find('.', start);
        size_t end = dot == std::string::npos ? value.size() : dot;
        if (start >= end) return false;

        unsigned long long part = 0;
        for (size_t i = start; i < end; i++) {
            unsigned char c = static_cast<unsigned char>(value[i]);
            if (!std::isdigit(c)) return false;
            part = part * 10 + static_cast<unsigned>(value[i] - '0');
            if (part > maxPart) return false;
        }

        parts++;
        if (dot == std::string::npos) {
            consumedAll = true;
            break;
        }
        start = dot + 1;
    }

    return parts >= 1 && consumedAll;
}

// The shared version reaches Apple too, so it takes the stricter limit.
static bool isAppleVersionValid(const std::string& value) {
    return isNumericVersionValid(value, 3, 65535);
}

// Build numbers are commonly date stamps, so only the plist part count applies.
static bool isAppleBuildValid(const std::string& value) {
    return isNumericVersionValid(value, 3, 0xFFFFFFFFu);
}

static bool isWindowsVersionValid(const std::string& value) {
    return isNumericVersionValid(value, 4, 65535);
}

// A prefix like "12abc", a zero or an out-of-range value yields 0, read as inherit.
static unsigned int parseAndroidVersionCode(const std::string& value) {
    if (value.empty() || value.size() > 10) return 0;

    unsigned long long parsed = 0;
    for (char c : value) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return 0;
        parsed = parsed * 10 + static_cast<unsigned>(c - '0');
    }

    if (parsed < 1 || parsed > 2100000000ull) return 0;  // Google Play's ceiling
    return static_cast<unsigned int>(parsed);
}

// Debug Package Suffix: a dot and a Java identifier (".debug"), as applicationIdSuffix appends it
static bool isAndroidPackageSuffixValid(const std::string& value) {
    // (a package name of the suffix after any first part: one identifier is enough)
    return value.size() > 1 && value[0] == '.' && isJavaPackageNameValid("x" + value);
}

static bool isAndroidVersionCodeValid(const std::string& value) {
    return parseAndroidVersionCode(value) > 0;
}

// Typing the hint into an inheriting field keeps it inheriting; an override the
// user had already set stays put even when the shared value catches up with it.
template <size_t N>
static void applyOverride(std::string& value, const char (&buffer)[N], const std::string& inherited) {
    const bool wasInheriting = value.empty();
    applyTextBuffer(value, buffer);
    if (wasInheriting && value == inherited) value.clear();
}

template <size_t N>
static void applyOverride(std::string& value, const char (&buffer)[N], const std::string& inherited, bool (*isValid)(const std::string&)) {
    applyOverride(value, buffer, inherited);
    if (!value.empty() && !isValid(value)) value.clear();
}

// Apple caps its plist versions at three parts, so trim instead of dropping.
template <size_t N>
static void applyAppleVersion(std::string& value, const char (&buffer)[N], const std::string& inherited, bool (*isValid)(const std::string&)) {
    applyOverride(value, buffer, inherited);
    if (!value.empty() && !isValid(value)) value = ProjectSettings::toAppleVersion(value);
}

static bool hasAndroidAbiSelection(bool armeabiV7a, bool arm64V8a, bool x86_64) {
    return armeabiV7a || arm64V8a || x86_64;
}

// One scrolling child per tab; sections inside it are a collapsing header
// followed by a table, like the Terrain editor panels.
static bool beginSettingsPanel(const char* panelId) {
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Theme::dpi(ImVec2(projectSettingsPanelPadding, projectSettingsPanelPadding)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(style.CellPadding.x, Theme::dpi(6.0f)));

    // Allow vertical scrolling only when content exceeds the dialog;
    // ImGui hides the scrollbar while everything fits.
    const bool visible = ImGui::BeginChild(panelId, ImVec2(0, 0), ImGuiChildFlags_Borders);
    // values, notes and errors wrap in their column instead of running out of it
    ImGui::PushTextWrapPos(0.0f);
    return visible;
}

static void endSettingsPanel() {
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
}

static bool beginSettingsTable(const char* tableId) {
    return settingsui::beginRowTable(tableId);
}

template <typename DrawContents>
static void projectDrawSettingsPanel(const char* panelId, DrawContents drawContents) {
    if (beginSettingsPanel(panelId) && beginSettingsTable("##SettingsTable")) {
        drawContents();
        ImGui::EndTable();
    }
    endSettingsPanel();
}

// A foldout of the page: hidden while the search matches none of its rows, open while it
// matches some (S25 R30)
static bool settingsFoldout(const char* title, ImGuiTreeNodeFlags flags = 0) {
    if (!settingsui::sectionVisible(title)) return false;
    if (settingsui::searching() || settingsui::revealingSection(title)) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
    return Theme::foldoutHeader(title, flags);
}

// A foldout between two rows of a page's table: the rows after it are its own
static bool settingsSection(const char* title, ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen) {
    if (!settingsui::sectionVisible(title)) return false;
    ImGui::EndTable();
    const bool open = settingsFoldout(title, flags);
    beginSettingsTable((std::string("##Section") + title).c_str());
    return open;
}

// Section text that belongs outside the row table.
static void drawSectionNote(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
    ImGui::Spacing();
}

static void helpMarker(const char* desc) {
    settingsui::helpMark(desc);
}

// Size Budgets (build-size-tools R30): every edit is one step of the project history
static void applySizeBudgetValue(Project* project, const char* key, const mcp::Json& value, const char* step) {
    auto* command = new ProjectSettingsValuesCmd(project, {{key, value}}, step);
    command->setNoMerge();
    project->getProjectCommandHistory()->addCommand(command);
}

static void drawSizeBudgetRows(Project* project) {
    // the limit being typed: applied once, when the field is left
    static int editingRow = -1;
    static double editingLimit = 0.0;
    std::vector<SizeBudgetRow> rows = project->settings().getSizeBudgets();
    const std::vector<std::string>& platforms = sizebudget::platformNames();
    const std::vector<std::string>& categories = sizebudget::categoryNames();
    auto title = [](const std::string& name) {
        if (name == "all") return std::string("All");
        if (name == "macos") return std::string("macOS");
        if (name == "ios") return std::string("iOS");
        std::string text = name;
        text[0] = (char)std::toupper((unsigned char)text[0]);
        return text;
    };
    int removed = -1;
    bool changed = false;
    if (!rows.empty() && ImGui::BeginTable("##SizeBudgets", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Platform");
        ImGui::TableSetupColumn("Category");
        ImGui::TableSetupColumn("Limit (MB)");
        ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < rows.size(); i++) {
            SizeBudgetRow& row = rows[i];
            ImGui::PushID((int)i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (settingsui::beginCombo("##platform", title(row.platform).c_str())) {
                for (const std::string& name : platforms)
                    if (ImGui::Selectable(title(name).c_str(), name == row.platform) && name != row.platform) { row.platform = name; changed = true; }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (settingsui::beginCombo("##category", title(row.category).c_str())) {
                for (const std::string& name : categories)
                    if (ImGui::Selectable(title(name).c_str(), name == row.category) && name != row.category) { row.category = name; changed = true; }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            double limit = editingRow == (int)i ? editingLimit : row.limitMb;
            if (ImGui::InputDouble("##limit", &limit, 0.0, 0.0, "%.1f")) {
                editingRow = (int)i;
                editingLimit = limit;
            }
            UIProbe::item("player.size_budgets.limit." + std::to_string(i));
            if (ImGui::IsItemDeactivatedAfterEdit() && editingRow == (int)i) {
                if (editingLimit > 0.0 && editingLimit != row.limitMb) { row.limitMb = editingLimit; changed = true; }
                editingRow = -1;
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton(ICON_FA_XMARK)) removed = (int)i;
            ImGui::SetItemTooltip("Remove this budget");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::SmallButton(ICON_FA_PLUS " Add Budget")) {
        SizeBudgetRow row;
        row.limitMb = 100.0;
        rows.push_back(row);
        changed = true;
    }
    UIProbe::item("player.size_budgets.add");
    if (removed >= 0) {
        rows.erase(rows.begin() + removed);
        changed = true;
    }
    if (changed) applySizeBudgetValue(project, "player.size_budgets", sizebudget::toJson(rows),
                                      removed >= 0 ? "Remove Size Budget" : "Edit Size Budgets");
}

// the GPU of the last phone a game ran on, from devices.yaml: looked at once a second while the row shows
static const platform::DeviceRecords::LastGpu& lastPhoneGpu(Project* project) {
    static platform::DeviceRecords::LastGpu gpu;
    static std::filesystem::path folder;
    static std::filesystem::file_time_type read;
    static double nextLook = 0.0;
    const std::filesystem::path internal = project->getProjectInternalPath();
    if (internal == folder && ImGui::GetTime() < nextLook) return gpu;
    nextLook = ImGui::GetTime() + 1.0;
    std::error_code ec;
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(platform::DeviceRecords::file(internal), ec);
    if (internal == folder && !ec && written == read) return gpu;
    folder = internal;
    read = written;
    gpu = ec ? platform::DeviceRecords::LastGpu() : platform::DeviceRecords::load(internal).lastGpu;
    return gpu;
}

// Quality > Shader Cost > Target GPUs (S108 R16): every edit is one step of the project history and stores the whole list
static void drawShaderCostGpus(Project* project) {
    namespace sc = shadercost;
    static ImGuiTextFilter filter;
    // the limit being typed: applied once, when the field is left
    static ImGuiID editing = 0;
    static double editingLimit = 0.0;
    const std::vector<sc::TargetGpu>& stored = project->settings().getShaderCostGpus();
    std::vector<sc::TargetGpu> gpus = sc::effectiveTargetGpus(stored);
    sc::ShaderCostService& service = sc::ShaderCostService::get();
    service.look(sc::ShaderCostService::searchFor(project));   // once: its list has the cores newer than this editor
    const std::shared_ptr<const sc::ShaderCostStatus> status = service.status();
    const bool installed = status->state == sc::ShaderCostStatus::State::Ready;
    auto supported = [&](const std::string& core) {
        return !installed || std::find(status->gpus.begin(), status->gpus.end(), core) != status->gpus.end();
    };
    const char* step = nullptr;
    int removed = -1;
    auto limitCell = [&](const char* id, double& limit, const char* tooltip, const std::string& probe) {
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const ImGuiID item = ImGui::GetID(id);
        double shown = editing == item ? editingLimit : limit;
        if (ImGui::InputDouble(id, &shown, 0.0, 0.0, "%.6g")) {
            editing = item;
            editingLimit = shown;
        }
        UIProbe::item(probe);
        ImGui::SetItemTooltip("%s", tooltip);
        if (!ImGui::IsItemDeactivatedAfterEdit() || editing != item) return;
        editing = 0;
        const double typed = std::clamp(editingLimit, 0.0, sc::kMostLimitCycles);
        if (typed == limit) return;
        limit = typed;
        step = "Edit Shader Cost Limits";
    };
    if (ImGui::BeginTable("##ShaderCostGpus", 6, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("GPU", ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableSetupColumn("Generation", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Main", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight() * 1.6f);
        ImGui::TableSetupColumn("Max Shader", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Max Frame", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < gpus.size(); i++) {
            ImGui::PushID((int)i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(gpus[i].core.c_str());
            if (!supported(gpus[i].core)) {
                ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::WarningText);
                ImGui::TextWrapped("not supported by malioc %s", status->detection.install->version.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(sc::coreGeneration(gpus[i].core).c_str());
            ImGui::TableNextColumn();
            if (ImGui::RadioButton("##main", gpus[i].main) && !gpus[i].main) {
                for (size_t j = 0; j < gpus.size(); j++) gpus[j].main = j == i;
                step = "Set Main GPU";
            }
            ImGui::SetItemTooltip("The GPU that sorts lists and decides which shader is cheaper");
            UIProbe::item("quality.shader_cost.gpus.main." + std::to_string(i));
            limitCell("##maxShader", gpus[i].maxShaderCycles, "The most cycles per pixel any one fragment shader may cost on this GPU; 0 is no limit",
                      "quality.shader_cost.gpus.max_shader_cycles." + std::to_string(i));
            limitCell("##maxFrame", gpus[i].maxFrameCycles,
                      "The most cycles a frame may cost per screen pixel, every shader it draws added up; 0 is no limit.\n"
                      "What the GPU has, at best: its clock x its shader cores / (pixels x target FPS). A Mali-G57 MC2 at "
                      "950 MHz drawing 1920 x 1080 at 60 FPS: 950,000,000 x 2 / (2,073,600 x 60) = 15. Stay well under it: "
                      "vertices, memory and heat take their part.",
                      "quality.shader_cost.gpus.max_frame_cycles." + std::to_string(i));
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(gpus.size() == 1);
            if (ImGui::SmallButton(ICON_FA_XMARK)) removed = (int)i;
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", gpus.size() == 1 ? "At least one GPU" : "Remove this GPU");
            UIProbe::item("quality.shader_cost.gpus.remove." + std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::BeginDisabled(gpus.size() >= sc::kMaxTargetGpus);
    if (ImGui::SmallButton(ICON_FA_PLUS " Add GPU")) {
        filter.Clear();
        ImGui::OpenPopup("##AddShaderCostGpu");
    }
    ImGui::EndDisabled();
    if (gpus.size() >= sc::kMaxTargetGpus && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("At most %d GPUs", (int)sc::kMaxTargetGpus);
    UIProbe::item("quality.shader_cost.gpus.add");
    ImGui::SameLine();
    {
        const platform::DeviceRecords::LastGpu& phone = lastPhoneGpu(project);
        const std::string label = phone.device.empty() ? phone.name : phone.device + " has a " + phone.name;
        std::string why = "Build And Run on a phone first: this adds its GPU";
        std::optional<std::vector<sc::TargetGpu>> added;
        if (!phone.name.empty()) {
            added = sc::addPhoneGpu(phone.name, sc::knownCores(status->gpus), gpus, why);
            why = label + (added ? "" : ": " + why);
        }
        ImGui::BeginDisabled(!added);
        if (ImGui::SmallButton(ICON_FA_MOBILE_SCREEN " Add From Device")) {
            gpus = *added;
            step = "Add Shader Cost GPU";
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why.c_str());
        UIProbe::item("quality.shader_cost.gpus.add_from_device");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(stored.empty());
    if (ImGui::SmallButton("Reset to Defaults")) applySizeBudgetValue(project, "quality.shader_cost.gpus", nullptr, "Reset Shader Cost GPUs");
    ImGui::EndDisabled();
    UIProbe::item("quality.shader_cost.gpus.reset");
    if (ImGui::BeginPopup("##AddShaderCostGpu")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        filter.Draw("##search", ImGui::GetFontSize() * 16.0f);
        if (ImGui::BeginChild("##cores", ImVec2(ImGui::GetFontSize() * 16.0f, ImGui::GetFontSize() * 18.0f))) {
            const std::vector<std::string> cores = installed ? status->gpus : sc::knownCores({});
            for (const char* generation : {"Newer", "Arm 5th Generation", "Valhall", "Bifrost"}) {
                bool titled = false;
                for (const std::string& core : cores) {
                    if (sc::coreGeneration(core) != generation || !filter.PassFilter(core.c_str())) continue;
                    if (std::any_of(gpus.begin(), gpus.end(), [&](const sc::TargetGpu& g) { return g.core == core; })) continue;
                    if (!titled) ImGui::SeparatorText(generation);
                    titled = true;
                    if (ImGui::Selectable(core.c_str())) {
                        gpus.push_back({core, false});
                        step = "Add Shader Cost GPU";
                        ImGui::CloseCurrentPopup();
                        break;
                    }
                }
                if (step) break;
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    if (removed >= 0) {
        const bool wasMain = gpus[(size_t)removed].main;
        gpus.erase(gpus.begin() + removed);
        if (wasMain) gpus.front().main = true;
        step = "Remove Shader Cost GPU";
    }
    if (step) applySizeBudgetValue(project, "quality.shader_cost.gpus", sc::toJson(gpus), step);
}

// Always Include Modules: one check per module the export can leave out, an unknown id kept as written
// until it is unchecked; every toggle one step of the project history. Nothing to choose while Strip
// Engine Code is off (every module ships then)
static void drawAlwaysIncludeModules(Project* project, bool stripEngineCode) {
    static const std::map<std::string, const char*> labels = {
        {"htmlui", "HTML UI"}, {"video", "Video"}, {"runtimeshaders", "Runtime Shader Compiler"}, {"physics3d", "3D Physics"},
        {"physics2d", "2D Physics"}, {"navigation", "Navigation"}, {"soundlayer", "Sound Layer"}, {"noise", "Noise Graphs"},
        {"voxel", "Voxel Volumes"}, {"terrainworld", "Terrain Worlds"}, {"terrainedit", "Runtime Terrain Edits"},
        {"titleart", "Title Art"}, {"dialogue", "Dialogue"}, {"inputscripts", "Input Scripts"}, {"vfx", "Visual Effects"},
        {"bundles", "Content Bundles"}};
    const std::vector<std::string> listed = project->settings().getAlwaysIncludeModules();
    std::vector<std::string> rows = player::allModules();
    for (const std::string& id : listed)
        if (std::find(rows.begin(), rows.end(), id) == rows.end()) rows.push_back(id);
    if (!stripEngineCode) ImGui::TextDisabled("Strip Engine Code is off: every module is kept.");
    ImGui::BeginDisabled(!stripEngineCode);
    std::vector<std::string> next = listed;
    bool changed = false;
    std::string step;
    for (const std::string& id : rows) {
        auto label = labels.find(id);
        const std::string text = label != labels.end() ? std::string(label->second) : id + " (unknown module)";
        bool on = std::find(listed.begin(), listed.end(), id) != listed.end();
        if (ImGui::Checkbox((text + "##AlwaysInclude_" + id).c_str(), &on)) {
            if (on) next.push_back(id);
            else next.erase(std::remove(next.begin(), next.end(), id), next.end());
            changed = true;
            step = std::string(on ? "Always Include " : "Stop Always Including ") + text;
        }
        UIProbe::item("player.always_include_modules." + id);
    }
    ImGui::EndDisabled();
    if (changed) applySizeBudgetValue(project, "player.always_include_modules", mcp::Json(next), step.c_str());
}

// Width the value widget gives up so the marker fits beside it.
static float helpMarkerWidth() {
    return settingsui::helpMarkWidth();
}

// Returns true when the reset arrow is clicked, like the property rows in Properties.
static bool projectBeginSettingsRow(const char* label, bool defChanged = false, const char* resetTooltip = "Restore default") {
    return settingsui::settingRow(label, defChanged, resetTooltip);
}

// The fields of one row with a value per platform, each under its platform's name: call before each
// of them. They wrap where the column is narrower
class PlatformFields {
public:
    explicit PlatformFields(const char* const* names, int count) {
        width = ImGui::GetFontSize() * 5.5f;
        for (int i = 0; i < count; i++) width = std::max(width, ImGui::CalcTextSize(names[i]).x);
        width = std::min(width, ImGui::GetContentRegionAvail().x);
    }
    void begin(const char* name) {
        if (!first) settingsui::sameLineFor(width);
        first = false;
        ImGui::BeginGroup();
        // (the first of a line has no line to align with: all take the frame's offset)
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", name);
        ImGui::SetNextItemWidth(width);
    }
    void end() { ImGui::EndGroup(); }

private:
    float width = 0.0f;
    bool first = true;
};

static void endSettingsRow(const char* tooltip) {
    if (!tooltip) return;
    settingsui::sameLineFor(ImGui::CalcTextSize("(?)").x);
    helpMarker(tooltip);
}

// An empty field inherits, and the hint shows the value it inherits.
template <size_t N>
static void drawOverrideSetting(const char* label, const char* id, char (&buffer)[N], const std::string& inherited, const char* tooltip) {
    if (projectBeginSettingsRow(label, buffer[0] != '\0', "Use the shared value")) {
        buffer[0] = '\0';
    }
    ImGui::SetNextItemWidth(tooltip ? -helpMarkerWidth() : -1.0f);
    ImGui::InputTextWithHint(id, inherited.c_str(), buffer, N);
    endSettingsRow(tooltip);
}

// Shows what the resource carries when the typed value is not already padded.
// Invalid text inherits on apply, so it must not report a padded form here.
template <size_t N>
static void drawWindowsVersionResult(const char (&buffer)[N]) {
    if (buffer[0] == '\0' || !isWindowsVersionValid(buffer)) return;
    const std::string padded = ProjectSettings::toFourPartVersion(buffer);
    if (padded == buffer) return;
    ImGui::TextDisabled("Exports as %s", padded.c_str());
}

// Only fires on a typed value; an inherited field is validated where it is entered.
template <size_t N>
static void drawOverrideWarning(const char (&buffer)[N], bool (*isValid)(const std::string&), const char* message) {
    if (buffer[0] == '\0' || isValid(buffer)) return;
    textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), message);
}

static void drawComboSetting(const char* label, const char* id, const char* const* names, int count, int& selectedIndex, int defaultIndex, const char* tooltip = nullptr) {
    if (projectBeginSettingsRow(label, selectedIndex != defaultIndex)) {
        selectedIndex = defaultIndex;
    }
    if (selectedIndex < 0 || selectedIndex >= count) selectedIndex = 0;

    ImGui::SetNextItemWidth(tooltip ? -helpMarkerWidth() : -1.0f);
    if (settingsui::beginCombo(id, names[selectedIndex])) {
        for (int i = 0; i < count; i++) {
            bool selected = selectedIndex == i;
            if (ImGui::Selectable(names[i], selected)) selectedIndex = i;
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    endSettingsRow(tooltip);
}

static void drawIntSetting(const char* label, const char* id, int& value, int defaultValue, int minValue = 1, const char* tooltip = nullptr) {
    if (projectBeginSettingsRow(label, value != defaultValue)) {
        value = defaultValue;
    }
    ImGui::SetNextItemWidth(tooltip ? -helpMarkerWidth() : -1.0f);
    ImGui::InputInt(id, &value);
    value = std::max(value, minValue);
    endSettingsRow(tooltip);
}

// A thread count: Auto (-1) or minValue..maxValue.
static void drawCountSetting(const char* label, const char* id, int& value, int minValue, int maxValue, const char* tooltip) {
    if (projectBeginSettingsRow(label, value != -1)) {
        value = -1;
    }
    ImGui::SetNextItemWidth(tooltip ? -helpMarkerWidth() : -1.0f);
    const std::string current = value < 0 ? std::string("Auto") : std::to_string(value);
    if (settingsui::beginCombo(id, current.c_str())) {
        if (ImGui::Selectable("Auto", value < 0)) value = -1;
        for (int count = minValue; count <= maxValue; count++) {
            const bool selected = value == count;
            if (ImGui::Selectable(std::to_string(count).c_str(), selected)) value = count;
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    endSettingsRow(tooltip);
}

static void drawSecondsSetting(const char* label, const char* id, float& value, float defaultValue, const char* tooltip = nullptr) {
    if (projectBeginSettingsRow(label, value != defaultValue)) {
        value = defaultValue;
    }
    ImGui::SetNextItemWidth(tooltip ? -helpMarkerWidth() : -1.0f);
    ImGui::InputFloat(id, &value, 0.1f, 1.0f, "%.2f s");
    value = std::isfinite(value) ? std::max(value, 0.0f) : defaultValue;
    endSettingsRow(tooltip);
}

static void drawDirectorySetting(
    Project* project,
    const char* label,
    const char* tooltip,
    const char* pathId,
    const char* buttonId,
    fs::path& directory,
    const fs::path& defaultDirectory,
    bool keepAbsolutePathOnError = false
) {
    // An empty directory already means the default root
    if (projectBeginSettingsRow(label, !directory.empty() && directory != defaultDirectory)) {
        directory = defaultDirectory;
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    float browseWidth = ImGui::CalcTextSize("Browse").x + style.FramePadding.x * 2.0f;
    float pathWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - browseWidth - style.ItemSpacing.x - (tooltip ? helpMarkerWidth() : 0.0f));

    fs::path displayPath = directory.empty() ? defaultDirectory : directory;
    if (displayPath == ".") displayPath = "<Project root>";
    Widgets::pathDisplay(pathId, displayPath, Vector2(pathWidth, ImGui::GetFrameHeight()));

    ImGui::SameLine();
    bool browse = false;
    if (project) {
        browse = ImGui::Button(buttonId);
    } else {
        ImGui::BeginDisabled();
        ImGui::Button(buttonId);
        ImGui::EndDisabled();
    }
    endSettingsRow(tooltip);

    if (!browse) return;

    std::string selectedPath = FileDialogs::openFileDialog(project->getProjectPath().string(), FILE_DIALOG_ALL, true);
    if (selectedPath.empty()) return;

    std::error_code ec;
    fs::path relativePath = fs::relative(fs::path(selectedPath), project->getProjectPath(), ec);
    if (!ec && !relativePath.empty()) {
        directory = relativePath;
    } else {
        directory = keepAbsolutePathOnError ? fs::path(selectedPath) : defaultDirectory;
    }
}

static void drawScriptDirsSetting(Project* project, std::vector<fs::path>& directories) {
    if (projectBeginSettingsRow("Script Directories", !directories.empty())) {
        directories.clear();
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    const float removeWidth = ImGui::CalcTextSize(ICON_FA_TRASH_CAN).x + style.FramePadding.x * 2.0f;

    size_t removeIndex = directories.size();
    for (size_t i = 0; i < directories.size(); i++) {
        ImGui::PushID(static_cast<int>(i));

        float pathWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - removeWidth - style.ItemSpacing.x);
        Widgets::pathDisplay("##ScriptDir", directories[i], Vector2(pathWidth, ImGui::GetFrameHeight()));

        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
        if (ImGui::Button(ICON_FA_TRASH_CAN "##RemoveScriptDir", ImVec2(removeWidth, 0))) {
            removeIndex = i;
        }
        ImGui::PopStyleColor(2);

        ImGui::PopID();
    }

    if (removeIndex < directories.size()) {
        directories.erase(directories.begin() + static_cast<std::ptrdiff_t>(removeIndex));
    }

    bool add = false;
    if (project) {
        add = ImGui::Button(ICON_FA_PLUS " Add##AddScriptDir");
    } else {
        ImGui::BeginDisabled();
        ImGui::Button(ICON_FA_PLUS " Add##AddScriptDir");
        ImGui::EndDisabled();
    }
    endSettingsRow("Extra C++ roots. Each one is an include directory, and the sources under it "
        "are compiled without a script component referencing them.");

    if (!add) return;

    std::string selectedPath = FileDialogs::openFileDialog(project->getProjectPath().string(), FILE_DIALOG_ALL, true);
    if (selectedPath.empty()) return;

    // Only a root inside the project survives the export, and fs::relative reaches
    // a sibling through ".."; anything outside is stored whole and builds locally.
    std::error_code ec;
    fs::path relativePath = fs::relative(fs::path(selectedPath), project->getProjectPath(), ec);
    const bool insideProject = !ec && !relativePath.empty() && *relativePath.begin() != "..";
    fs::path directory = insideProject ? relativePath : fs::path(selectedPath);

    if (std::find(directories.begin(), directories.end(), directory) == directories.end()) {
        directories.push_back(std::move(directory));
    }
}

// S30 (docs/shipping.md)
static const char* const buildMethodNames[] = {"auto", "prebuilt", "compile"};
static const char* const buildMethodLabels[] = {"Auto", "Prebuilt Player", "Compile From Source"};
// the default first (AndroidFormat: aab), the universal APK last (an explicit choice)
static const char* const androidPackageFormats[] = {"aab", "apk-per-abi", "apk"};
static const char* const androidPackageFormatLabels[] = {"App Bundle (AAB, Google Play)", "One APK per ABI", "Universal APK (every ABI)"};
// Unity's Debug Symbols words (Android Build Settings), with what Google Play then shows
static const char* const androidDebugSymbols[] = {"full", "symbol_table", "none"};
static const char* const androidDebugSymbolsLabels[] = {"Debugging (full: function names, files and lines)",
                                                        "Public (symbol table: function names)", "Disabled (none)"};
static const char* const iosExportMethods[] = {"development", "ad-hoc", "app-store", "enterprise"};

template<size_t N>
static int indexOfName(const char* const (&names)[N], const std::string& value) {
    for (size_t i = 0; i < N; i++)
        if (value == names[i]) return static_cast<int>(i);
    return 0;
}

static void drawProjectFilePathSetting(
    Project* project,
    const char* label,
    const char* tooltip,
    const char* pathId,
    const char* browseId,
    const char* clearId,
    fs::path& imagePath,
    int filter = FILE_DIALOG_IMAGE
) {
    projectBeginSettingsRow(label);

    const ImGuiStyle& style = ImGui::GetStyle();
    float browseWidth = ImGui::CalcTextSize("Browse").x + style.FramePadding.x * 2.0f;
    float clearWidth = ImGui::CalcTextSize("Clear").x + style.FramePadding.x * 2.0f;
    float pathWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - browseWidth - clearWidth - style.ItemSpacing.x * 2.0f);

    fs::path displayPath = imagePath.empty() ? fs::path("<None>") : imagePath;
    Widgets::pathDisplay(pathId, displayPath, Vector2(pathWidth, ImGui::GetFrameHeight()));

    ImGui::SameLine();
    if (ImGui::Button(browseId)) {
        std::string defaultPath = project ? project->getProjectPath().string() : std::string();
        std::string selectedPath = FileDialogs::openFileDialog(defaultPath, filter, false);
        if (!selectedPath.empty()) {
            std::error_code ec;
            fs::path relPath = project ? fs::relative(fs::path(selectedPath), project->getProjectPath(), ec) : fs::path();
            if (!project || ec || relPath.empty() || relPath.string().rfind("..", 0) == 0) {
                imagePath = fs::path(selectedPath);
            } else {
                imagePath = relPath;
            }
        }
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(imagePath.empty());
    if (ImGui::Button(clearId)) {
        imagePath.clear();
    }
    ImGui::EndDisabled();
    endSettingsRow(tooltip);
}

static void drawScalingPreview(Scaling mode, int canvasWidth, int canvasHeight) {
    if (canvasWidth <= 0 || canvasHeight <= 0) return;

    float canvasAspect = (float)canvasWidth / (float)canvasHeight;
    canvasAspect = std::clamp(canvasAspect, 15.0f / 70.0f, 80.0f / 15.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Base canvas size for preview. The bounded aspect ratio keeps the derived
    // height between 15 and 70 pixels.
    float baseW = std::clamp(50.0f * canvasAspect, 15.0f, 80.0f);
    float baseH = baseW / canvasAspect;

    // Three viewport configurations: reference, wider, taller
    float vpW[3] = { baseW * 1.15f, baseW * 1.8f,  baseW * 0.55f };
    float vpH[3] = { baseH * 1.15f, baseH * 0.7f,  baseH * 1.7f  };

    float spacing = 16.0f;
    float totalW = vpW[0] + vpW[1] + vpW[2] + spacing * 2;
    // the sizes above are for a 1x screen: at the editor's scale, or smaller where the column is
    const float fit = std::min(Theme::dpi(1.0f), std::max(1.0f, ImGui::GetContentRegionAvail().x) / totalW);
    for (int i = 0; i < 3; i++) {
        vpW[i] *= fit;
        vpH[i] *= fit;
    }
    baseW *= fit;
    baseH *= fit;
    spacing *= fit;
    totalW *= fit;
    float maxH = 0;
    for (int i = 0; i < 3; i++) { if (vpH[i] > maxH) maxH = vpH[i]; }

    float availW = ImGui::GetContentRegionAvail().x;
    ImVec2 cursor = ImGui::GetCursorScreenPos();
    float offsetX = (availW - totalW) * 0.5f;
    if (offsetX < 0) offsetX = 0;
    float startX = cursor.x + offsetX;
    float startY = cursor.y;

    ImU32 colVpBg        = IM_COL32(215, 228, 243, 255);
    ImU32 colVpBorder    = IM_COL32(155, 165, 180, 255);
    ImU32 colCanvasFill  = IM_COL32(190, 210, 235, 255);
    ImU32 colCanvasBorder= IM_COL32(35, 50, 75, 255);
    ImU32 colTriangle    = IM_COL32(30, 80, 150, 255);
    ImU32 colBlack       = IM_COL32(15, 15, 20, 255);

    float baseTW = baseW * 0.35f;
    float baseTH = baseH * 0.4f;

    float curX = startX;

    for (int i = 0; i < 3; i++) {
        float vw = vpW[i];
        float vh = vpH[i];
        float vx = curX;
        float vy = startY + (maxH - vh) * 0.5f;

        ImVec2 vpMin(vx, vy);
        ImVec2 vpMax(vx + vw, vy + vh);

        // Compute scale factors based on scaling mode
        float scaleX, scaleY;
        switch (mode) {
        case Scaling::FITWIDTH:
            scaleX = scaleY = vw / baseW;
            break;
        case Scaling::FITHEIGHT:
            scaleX = scaleY = vh / baseH;
            break;
        case Scaling::EXPAND:
        case Scaling::LETTERBOX: {
            float s = (vw / baseW < vh / baseH) ? vw / baseW : vh / baseH;
            scaleX = scaleY = s;
            break;
        }
        case Scaling::CROP: {
            float s = (vw / baseW > vh / baseH) ? vw / baseW : vh / baseH;
            scaleX = scaleY = s;
            break;
        }
        case Scaling::STRETCH:
            scaleX = vw / baseW;
            scaleY = vh / baseH;
            break;
        case Scaling::INTEGER:
        case Scaling::INTEGER_EXPAND: {
            // the preview's whole-number fit (at least 1, as the layout's k)
            float s = std::floor((vw / baseW < vh / baseH) ? vw / baseW : vh / baseH);
            scaleX = scaleY = s < 1.0f ? 1.0f : s;
            break;
        }
        case Scaling::NATIVE:
        default:
            scaleX = scaleY = 1.0f;
            break;
        }

        float dispW = baseW * scaleX;
        float dispH = baseH * scaleY;

        // Canvas centered in viewport
        float cX = vx + (vw - dispW) * 0.5f;
        float cY = vy + (vh - dispH) * 0.5f;
        ImVec2 cMin(cX, cY);
        ImVec2 cMax(cX + dispW, cY + dispH);

        // Clip drawing to viewport bounds
        dl->PushClipRect(vpMin, vpMax, true);

        // Viewport background
        if (mode == Scaling::LETTERBOX) {
            dl->AddRectFilled(vpMin, vpMax, colBlack);
        } else {
            dl->AddRectFilled(vpMin, vpMax, colVpBg);
        }

        // Canvas fill
        dl->AddRectFilled(cMin, cMax, colCanvasFill);

        // Triangle (content indicator)
        float triW = baseTW * scaleX;
        float triH = baseTH * scaleY;
        float triCX = cX + dispW * 0.5f;
        float triCY = cY + dispH * 0.5f;

        ImVec2 triP1(triCX, triCY - triH * 0.5f);
        ImVec2 triP2(triCX - triW * 0.5f, triCY + triH * 0.5f);
        ImVec2 triP3(triCX + triW * 0.5f, triCY + triH * 0.5f);
        dl->AddTriangleFilled(triP1, triP2, triP3, colTriangle);
        dl->AddTriangle(triP1, triP2, triP3, colCanvasBorder, Theme::dpi(1.0f));

        // Canvas border
        dl->AddRect(cMin, cMax, colCanvasBorder, 0, 0, Theme::dpi(1.5f));

        // Viewport border
        dl->AddRect(vpMin, vpMax, colVpBorder);

        dl->PopClipRect();

        curX += vw + spacing;
    }

    ImGui::Dummy(ImVec2(totalW, maxH));
}

// Same thumbnail flow as InspectorWindow::findThumbnail: load the ProjectWindow-
// generated thumbnail from the pool, requesting async generation when missing.
Texture* ProjectSettingsWindow::findThumbnail(const std::string& path) {
    if (path.empty()) return nullptr;

    std::filesystem::path texPath = path;
    const std::filesystem::path projectPath = m_project->getProjectPath();

    if (texPath.is_relative() && !projectPath.empty()) {
        texPath = projectPath / texPath;
    }
    texPath = texPath.lexically_normal();

    if (!texPath.is_absolute()) return nullptr;

    std::error_code ec;
    if (!std::filesystem::exists(texPath, ec) || ec) {
        return nullptr;
    }

    const std::filesystem::path thumbnailPath = m_project->getThumbnailPath(texPath);
    const std::string thumbPathStr = thumbnailPath.string();

    // Fast path: return from cache if already loaded
    auto thumbIt = m_thumbnailTextures.find(thumbPathStr);
    if (thumbIt != m_thumbnailTextures.end() && !thumbIt->second.empty()) {
        return &thumbIt->second;
    }

    std::error_code thumbEc;
    const bool thumbnailExists = std::filesystem::exists(thumbnailPath, thumbEc) && !thumbEc;

    if (thumbnailExists) {
        TextureData thumbData(thumbnailPath.string().c_str());
        if (thumbData.getData() && thumbData.getSize() > 0) {
            Texture thumbTexture(thumbPathStr, thumbData);
            m_thumbnailTextures[thumbPathStr] = thumbTexture;
            return &m_thumbnailTextures[thumbPathStr];
        }
    }

    // Thumbnail missing or failed to load — request generation
    if (ProjectWindow* projectWindow = Backend::getApp().getProjectWindow()) {
        projectWindow->requestThumbnailGeneration(texPath, thumbnailExists);
    }
    return nullptr;
}

void ProjectSettingsWindow::open(Project* project, const char* category, const char* search) {
    m_isOpen = true;
    if (category) {
        const int index = settingsui::pageIndex(SettingsScope::Project, category);
        if (index >= 0) {
            m_category = index;
            m_categorySearch[0] = '\0';
        }
    }
    if (search) std::snprintf(m_categorySearch, sizeof(m_categorySearch), "%s", search);
    m_project = project;
    m_projectNameOriginal = project->getName();
    snprintf(m_projectNameBuffer, sizeof(m_projectNameBuffer), "%s", m_projectNameOriginal.c_str());
    m_canvasWidth = project->settings().getCanvasWidth();
    m_canvasHeight = project->settings().getCanvasHeight();
    m_scalingModeIndex = findScalingIndex(project->settings().getScalingMode());
    m_pixelsPerUnit = project->settings().getPixelsPerUnit();
    m_bitmapTextCacheMiB = project->settings().getBitmapTextCacheMiB();
    m_uiDefaultFont = project->settings().getUIDefaultFont();
    m_uiKeyboardAvoidance = project->settings().isUIKeyboardAvoidanceSet() ? std::optional<bool>(project->settings().isUIKeyboardAvoidance())
                                                                           : std::nullopt;
    m_uiScale = project->settings().getUIScale();
    m_textureStrategyIndex = findTextureStrategyIndex(project->settings().getTextureStrategy());
    m_vsyncEnabled = project->settings().isVSyncEnabled();
    for (int i = 0; i < 3; i++)
        m_foliageDistanceScale[i] = project->settings().getFoliageDistanceScale()[i];
    m_textureSettings = project->settings().getTextureSettings();
    m_modelSettings = project->models().getModelSettings();
    m_playerLogging = project->settings().getPlayerLogging();
    m_playerCrash = project->settings().getPlayerCrash();
    m_htmlUiMsaaIndex = findHtmlUiMsaaIndex(project->settings().getHtmlUiMsaaSamples());
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++)
        m_shadowMemoryMiB[platform] = project->settings().getShadowMemoryMiB(platform);
    m_shipAllTerrainTiers = project->settings().isShipAllTerrainTiers();
    m_compressTerrainLayers = project->settings().isCompressTerrainLayers();
    m_windowModeIndex = findWindowModeIndex(project->settings().getWindowMode());
    m_windowWidth = (int)project->settings().getWindowWidth();
    m_windowHeight = (int)project->settings().getWindowHeight();
    m_windowResizable = project->settings().isWindowResizable();
    m_windowTitleOriginal = project->settings().getWindowTitle();
    snprintf(m_windowTitleBuffer, sizeof(m_windowTitleBuffer), "%s", m_windowTitleOriginal.c_str());
    m_windowIcon = project->settings().getWindowIcon();
    m_assetsDir = project->settings().getAssetsDir();
    m_luaDir = project->settings().getLuaDir();
    m_scriptDirs = project->settings().getScriptDirs();
    m_cxxStandardIndex = findCxxStandardIndex(project->settings().getCxxStandard());
    m_physics2DEnabled = project->settings().isPhysics2DEnabled();
    m_spriteAtlasMode = project->settings().getSpriteAtlasMode();
    m_physics3DEnabled = project->settings().isPhysics3DEnabled();
    m_inputActionsAsset = project->settings().getInputActionsAsset();
    m_inputDeadzone = project->settings().getInputDeadzone();
    m_simulateTouchFromMouse = project->settings().isSimulateTouchFromMouse();
    m_dragThreshold.reset();
    if (project->settings().isDragThresholdChosen()) m_dragThreshold = project->settings().getDragThreshold();
    m_linuxTouch = project->settings().getLinuxTouch();
    m_rawMouseDelta = project->settings().isRawMouseDelta();
    m_androidMouseEvents = project->settings().isAndroidMouseEventsSet() ? std::optional<bool>(project->settings().isAndroidMouseEvents())
                                                                         : std::nullopt;
    m_fixedTimestep = project->settings().getFixedTimestep();
    m_maximumDeltaTime = project->settings().getMaximumDeltaTime();
    m_smoothStartFrames = project->settings().getSmoothStartFrames();
    m_gamepadCursor = project->settings().getGamepadCursorSettings();
    snprintf(m_gamepadCursorGraphic, sizeof(m_gamepadCursorGraphic), "%s", m_gamepadCursor.graphic.c_str());
    m_inputStatus.clear();
    m_inputActionsFiles.clear();
    {
        std::error_code ec;
        const fs::path assets = project->getAssetsPath();
        for (watch::LinkedDirectoryIterator it(assets, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)){
            if (ExcludedFolders::isExcluded(it->path())) { it.disable_recursion_pending(); continue; }
            if (it->is_regular_file(ec) && it->path().extension() == ".inputactions")
                m_inputActionsFiles.push_back(project->normalizeToProjectRelative(it->path()));
        }
        std::sort(m_inputActionsFiles.begin(), m_inputActionsFiles.end());
    }
    m_defaultPalette = FileUtils::pathToGenericUtf8(project->settings().getDefaultPalette());
    m_pixelArt = project->settings().getPixelArtSettings();
    m_defaultFilterIndex = project->settings().getDefaultFilterMode() == TextureFilterMode::Point ? 1 : 0;
    m_paletteFiles.clear();
    for (const pixelart::ProjectPalette& entry : pixelart::listProjectPalettes(*project))
        m_paletteFiles.push_back({entry.path, entry.palette.name});
    m_physics3DWorld = project->settings().getPhysics3DWorldSettings();
    m_physicsQueries = project->settings().getPhysicsQuerySettings();
    m_physics2DNewScenes = project->settings().getPhysics2DNewSceneSettings();
    m_particleWorldBudget = (int)project->settings().getParticleWorldBudget();
    m_maxDecals = (int)project->settings().getMaxDecals();
    m_particleQa = project->settings().getParticleQaSettings();
    m_procMatQa = project->settings().getProcMatQaSettings();
    m_vfxQa = project->settings().getVfxQaSettings();
    m_vfxReduceFlashing = project->settings().getVfxReduceFlashing();
    m_runtimeShadersEnabled = project->shaders().isRuntimeShadersEnabled();
    m_dynamicBatching = project->settings().isDynamicBatching();
    m_lightModeIndex = static_cast<int>(project->settings().getLightMode());

    const PresentationSettings& presentation = project->settings().getPresentationSettings();
    m_defaultOrientationIndex = findDefaultOrientationIndex(presentation.defaultOrientation);
    m_allowedOrientations = presentation.allowedOrientations;
    m_keepScreenOn = presentation.keepScreenOn;
    m_pauseOnFocusLoss = presentation.pauseOnFocusLoss;
    m_runInBackground = presentation.runInBackground;
    m_targetFrameRate = presentation.targetFrameRate;

    const ApplicationSettings& application = project->settings().getApplicationSettings();
    snprintf(m_applicationNameBuffer, sizeof(m_applicationNameBuffer), "%s", application.name.c_str());
    snprintf(m_applicationIdentifierBuffer, sizeof(m_applicationIdentifierBuffer), "%s", application.identifier.c_str());
    snprintf(m_applicationVersionBuffer, sizeof(m_applicationVersionBuffer), "%s", application.version.c_str());
    m_applicationBuild = static_cast<int>(application.build);
    m_allowInsecureHttp = application.allowInsecureHttp;
    m_microphoneVoiceProcessing = application.isMicrophoneVoiceProcessing();
    m_identifierOnApple = application.identifierOnApple;
    snprintf(m_microphoneUsageBuffer, sizeof(m_microphoneUsageBuffer), "%s", application.microphoneUsageDescription.c_str());

    const WebProjectSettings& web = project->settings().getWebProjectSettings();
    snprintf(m_webApplicationNameBuffer, sizeof(m_webApplicationNameBuffer), "%s", web.applicationName.c_str());
    m_webFavicon = web.favicon;
    m_webCustomHtmlShell = web.customHtmlShell;
    snprintf(m_webHeadIncludeBuffer, sizeof(m_webHeadIncludeBuffer), "%s", web.headInclude.c_str());
    m_webResizeCanvasToWindow = web.resizeCanvasToWindow;
    m_webHideEmscriptenUI = web.hideEmscriptenUI;
    m_webViewportFitCover = web.viewportFitCover;
    m_webTransparentCanvas = web.transparentCanvas.value_or(false);
    m_webOneStepPerWheelNotch = web.oneStepPerWheelNotch.value_or(false);
    m_webMaxPixelRatio = web.maxPixelRatio.value_or(1.0f);
    m_webCanvasAntialiasing = web.canvasAntialiasing.value_or(true);
    m_webMemoryBudgetMB = static_cast<int>(web.memoryBudgetMB);

    const LinuxProjectSettings& linuxSettings = project->settings().getLinuxProjectSettings();
    snprintf(m_linuxApplicationNameBuffer, sizeof(m_linuxApplicationNameBuffer), "%s", linuxSettings.applicationName.c_str());
    snprintf(m_linuxCommentBuffer, sizeof(m_linuxCommentBuffer), "%s", linuxSettings.comment.c_str());
    snprintf(m_linuxCategoriesBuffer, sizeof(m_linuxCategoriesBuffer), "%s", linuxSettings.categories.c_str());

    const WindowsProjectSettings& windows = project->settings().getWindowsProjectSettings();
    snprintf(m_windowsProductNameBuffer, sizeof(m_windowsProductNameBuffer), "%s", windows.productName.c_str());
    snprintf(m_windowsCompanyNameBuffer, sizeof(m_windowsCompanyNameBuffer), "%s", windows.companyName.c_str());
    snprintf(m_windowsFileVersionBuffer, sizeof(m_windowsFileVersionBuffer), "%s", windows.fileVersion.c_str());
    snprintf(m_windowsProductVersionBuffer, sizeof(m_windowsProductVersionBuffer), "%s", windows.productVersion.c_str());

    const MacOSProjectSettings& macOS = project->settings().getMacOSProjectSettings();
    snprintf(m_macOSApplicationNameBuffer, sizeof(m_macOSApplicationNameBuffer), "%s", macOS.applicationName.c_str());
    snprintf(m_macOSBundleIdentifierBuffer, sizeof(m_macOSBundleIdentifierBuffer), "%s", macOS.bundleIdentifier.c_str());
    snprintf(m_macOSVersionNameBuffer, sizeof(m_macOSVersionNameBuffer), "%s", macOS.versionName.c_str());
    snprintf(m_macOSBuildNumberBuffer, sizeof(m_macOSBuildNumberBuffer), "%s", macOS.buildNumber.c_str());
    m_macOSIcon = macOS.icon;
    m_macOSHighDpi = macOS.highDpi;

    const IOSProjectSettings& ios = project->settings().getIOSProjectSettings();
    snprintf(m_iosApplicationNameBuffer, sizeof(m_iosApplicationNameBuffer), "%s", ios.applicationName.c_str());
    snprintf(m_iosBundleIdentifierBuffer, sizeof(m_iosBundleIdentifierBuffer), "%s", ios.bundleIdentifier.c_str());
    snprintf(m_iosVersionNameBuffer, sizeof(m_iosVersionNameBuffer), "%s", ios.versionName.c_str());
    snprintf(m_iosBuildNumberBuffer, sizeof(m_iosBuildNumberBuffer), "%s", ios.buildNumber.c_str());
    m_iosIcon = ios.icon;
    m_applePrivacy = m_project->settings().getApplePrivacy();
    m_iosHideStatusBar = ios.hideStatusBar;
    m_iosHideHomeIndicator = ios.hideHomeIndicator;
    m_iosSupportsHighRefreshRate = ios.supportsHighRefreshRate;
    snprintf(m_iosTeamIdBuffer, sizeof(m_iosTeamIdBuffer), "%s", ios.teamId.c_str());
    m_iosExportMethodIndex = indexOfName(iosExportMethods, ios.exportMethod);

    const AndroidProjectSettings& android = project->settings().getAndroidProjectSettings();
    snprintf(m_androidApplicationNameBuffer, sizeof(m_androidApplicationNameBuffer), "%s", android.applicationName.c_str());
    snprintf(m_androidPackageNameBuffer, sizeof(m_androidPackageNameBuffer), "%s", android.packageName.c_str());
    snprintf(m_androidVersionNameBuffer, sizeof(m_androidVersionNameBuffer), "%s", android.versionName.c_str());
    m_androidLauncherIcon = android.launcherIcon;
    m_androidAdaptiveIconForeground = android.adaptiveIconForeground;
    m_androidAdaptiveIconBackground = android.adaptiveIconBackground;
    if (android.versionCode > 0) {
        snprintf(m_androidVersionCodeBuffer, sizeof(m_androidVersionCodeBuffer), "%u", android.versionCode);
    } else {
        m_androidVersionCodeBuffer[0] = '\0';
    }
    m_androidMinSdk = static_cast<int>(android.minSdk);
    m_androidTargetSdk = static_cast<int>(android.targetSdk);
    m_androidAbiArmeabiV7a = android.abiArmeabiV7a;
    m_androidAbiArm64V8a = android.abiArm64V8a;
    m_androidAbiX86_64 = android.abiX86_64;
    m_androidPermissions = android.permissions;
    m_androidInternetAccessIndex = android.internetAccess == AndroidInternetAccess::Require ? 1 : 0;
    m_androidAllowBackup = android.allowBackup;
    m_androidFullscreen = android.fullscreen;
    m_androidEndProcessOnQuit = android.endProcessOnQuit;
    m_androidPackageFormatIndex = indexOfName(androidPackageFormats, android.packageFormat);
    m_androidDebugSymbolsIndex = indexOfName(androidDebugSymbols, android.debugSymbols);
    m_androidKeystorePath = android.keystorePath;
    snprintf(m_androidKeystoreAliasBuffer, sizeof(m_androidKeystoreAliasBuffer), "%s", android.keystoreAlias.c_str());
    snprintf(m_androidDebugPackageSuffixBuffer, sizeof(m_androidDebugPackageSuffixBuffer), "%s", android.debugPackageSuffix.c_str());

    m_startSceneId = project->getStartSceneId();
    const SceneProject* startScene = project->getScene(m_startSceneId);
    if (!startScene || startScene->filepath.empty()) {
        m_startSceneId = NULL_PROJECT_SCENE;
        for (const auto& scene : project->getScenes()) {
            if (!scene.filepath.empty()) {
                m_startSceneId = scene.id;
                break;
            }
        }
    }

    m_loadingSettings = project->settings().getLoadingSettings();
    m_threading = project->settings().getThreadingSettings();
    m_shaderCreation = project->shaders().getShaderCreationSettings();
    m_saveGame = project->settings().getSaveGameSettings();
    m_saveFolderShown = project->settings().getSaveFolderId();
    m_keepSaveFolder = false;
    snprintf(m_saveFolderBuffer, sizeof(m_saveFolderBuffer), "%s", m_saveFolderShown.c_str());
    m_htmlUiRender = project->settings().getHtmlUiRenderSettings();
    m_drawSubmission = project->settings().getDrawSubmissionSettings();
    m_transitions = project->settings().getTransitionDefaults();
    snprintf(m_transitionRampBuffer, sizeof(m_transitionRampBuffer), "%s", m_transitions.ramp.c_str());
    m_deviceSettings = project->settings().getDeviceSettings();
    m_navigation = project->settings().getNavigationSettings();
    m_titleArt = project->settings().getTitleArtSettings();
    m_platformValues.reset();
    syncPlatformDefaults();
    m_localization = project->settings().getLocalizationSettings();
    m_dialogue = project->settings().getDialogueSettings();
    m_localizationInput[0] = '\0';
    m_audioSettings = project->settings().getAudioSettings();
    snprintf(m_audioMixerBuffer, sizeof(m_audioMixerBuffer), "%s", m_audioSettings.mixer.c_str());
    snprintf(m_audioDefaultGroupBuffer, sizeof(m_audioDefaultGroupBuffer), "%s", m_audioSettings.defaultOutputGroup.c_str());
    snprintf(m_audioMusicGroupBuffer, sizeof(m_audioMusicGroupBuffer), "%s", m_audioSettings.musicGroup.c_str());
    m_debugSettings = project->settings().getDebugSettings();

    m_packNativeResources = project->settings().shouldPackNativeResources();
    m_versionControlMetadata = project->settings().hasVersionControlMetadata();
    m_buildMethodIndex = indexOfName(buildMethodNames, project->settings().getBuildMethod());
    m_packContent = project->settings().isPackContent();
    m_stripEngineCode = project->settings().isStripEngineCode();
    for (size_t f = 0; f < kModelFamilyCount; f++) m_downloadBudgetMB[f] = project->settings().getDownloadBudgetMB((ModelFamily)f);
    m_assetStripping = project->settings().getAssetStripping();
    m_alwaysIncludeInput[0] = '\0';
    m_excludeInput[0] = '\0';
    m_excludedFolders = project->settings().getExcludedFolders();
    m_excludedFolderInput[0] = '\0';
    m_vcs = project->settings().getVcsProjectSettings();

    m_tags = project->settings().getTags();
    m_layerNames = project->settings().getLayerNames();
    m_layerNames.resize(MAX_LAYERS);
    m_newTagBuffer[0] = '\0';

    m_layerCollision3D = project->settings().getLayerCollisionMatrix3D();
    m_layerCollision2D = project->settings().getLayerCollisionMatrix2D();

    const AndroidProjectSettings& nativeAndroid = project->settings().getAndroidProjectSettings();
    m_gradleDependencies = nativeAndroid.gradleDependencies;
    m_gradleRepositories = nativeAndroid.gradleRepositories;
    m_gradleProperties = nativeAndroid.gradleProperties;
    m_gradlePlugins = nativeAndroid.gradlePlugins;
    m_extraPermissions = nativeAndroid.extraPermissions;
    m_manifestXml = nativeAndroid.manifestXml;
    m_manifestApplicationXml = nativeAndroid.manifestApplicationXml;
    const IOSProjectSettings& nativeIOS = project->settings().getIOSProjectSettings();
    m_iosPlistEntries.assign(nativeIOS.plistEntries.begin(), nativeIOS.plistEntries.end());
    m_iosPlistXml = nativeIOS.plistXml;
    m_iosFrameworks = nativeIOS.frameworks;
    m_iosCocoapods = nativeIOS.cocoapods;
    m_iosSwiftPackages = nativeIOS.swiftPackages;
    m_iosEntitlementsXml = nativeIOS.entitlementsXml;
    m_iosDeploymentTarget = nativeIOS.deploymentTarget;
    const MacOSProjectSettings& nativeMacOS = project->settings().getMacOSProjectSettings();
    m_macosPlistEntries.assign(nativeMacOS.plistEntries.begin(), nativeMacOS.plistEntries.end());
    m_macosFrameworks = nativeMacOS.frameworks;
    m_webScriptUrls = project->settings().getWebProjectSettings().scriptUrls;
    m_nativeSummary.clear();

    loadInputManagerActions();
    m_inputSearch[0] = '\0';

    m_rowEdits.clear();
    m_shippedTerrainTiers.clear();
    m_globalsEdit.begin(project);
    m_shaderGlobalUsesScanned = false;
    m_shaderGlobalRemove = -1;
}

bool ProjectSettingsWindow::showPage(const std::string& name, const char* search) {
    const int index = settingsui::pageIndex(SettingsScope::Project, name);
    if (index < 0) return false;
    m_category = index;
    std::snprintf(m_categorySearch, sizeof(m_categorySearch), "%s", search);
    return true;
}

void ProjectSettingsWindow::show() {
    if (!m_isOpen) return;

    ImGui::OpenPopup("Project Settings##ProjectSettingsModal");

    // resizable; its size is kept with the project's working layout
    responsive::dialogSize(ImVec2(64.0f, 44.0f), ImVec2(26.0f, 14.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_Modal | projectNoScrollFlags;

    // OK applies only what the page changed, over the project's settings as they are then, so an
    // agent's concurrent set_project_settings survives it (phase 2 M4): no refusal of edits meanwhile
    bool popupOpen = EditorModal::begin("Project Settings##ProjectSettingsModal", &m_isOpen, flags, EditorModal::Role::MergesEdits);

    if (popupOpen) {
        if (!m_isOpen) {
            ImGui::CloseCurrentPopup();
        } else {
            drawSettings();
        }
        ImGui::EndPopup();
    }

    // closed without OK: the engine declares the project's shader globals again
    if (!m_isOpen && m_globalsEdit.isPreviewed())
        m_globalsEdit.cancel();
}

// Reads the rows Platform Defaults moves again. One edited here and not applied yet keeps its edit, as OK writes it
void ProjectSettingsWindow::syncPlatformDefaults() {
    const auto now = std::make_shared<const PlatformDefaultValues>(PlatformDefaultValues::of(*m_project));
    const std::shared_ptr<const PlatformDefaultValues> was = m_platformValues;
    const auto read = [&was](auto& row, const auto& before, const auto& value) {
        if (!was || row == before) row = value;
    };
    const PlatformDefaultValues& before = was ? *was : *now;
    for (int i = 0; i < 3; i++) {
        read(m_atmosphereQuality[i], (int)before.atmosphereQuality[i], (int)now->atmosphereQuality[i]);
        read(m_foliageQuality[i], (int)before.foliageQuality[i], (int)now->foliageQuality[i]);
    }
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) {
        read(m_shadowTiers[platform], (int)before.shadowTiers[platform], (int)now->shadowTiers[platform]);
    }
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        read(m_terrainTiers[platform], (int)before.terrainQuality[platform], (int)now->terrainQuality[platform]);
    }
    read(m_mobilePbrTierIndex, findMobilePbrTierIndex(before.mobilePbrTier), findMobilePbrTierIndex(now->mobilePbrTier));
    for (const char* platform : {"windows", "linux", "macos", "ios", "android", "web"}) {
        if (std::string* tier = m_titleArt.realtime3DQuality.find(platform)) read(*tier, before.realtime3DQuality.of(platform), now->realtime3DQuality.of(platform));
    }
    for (const char* group : {"desktop", "mobile", "web"}) {
        if (bool* full = m_titleArt.effectsQuality.find(group)) read(*full, before.titleEffects.of(group), now->titleEffects.of(group));
    }
    m_platformValues = now;
}

void ProjectSettingsWindow::drawSettings() {
    // undone, or set by an agent, while the dialog is open: OK must not write the old values back
    if (m_project->settings().getPlatformDefaults() != m_platformValues->mode) syncPlatformDefaults();
    // the Input page's Listen takes Escape: it must not close the dialog in the frame it ends
    const bool listening = m_inputListen.action >= 0;
    const ImGuiStyle& style = ImGui::GetStyle();
    settingsui::drawPages("##ProjectSettingsCategories", SettingsScope::Project, m_category, m_categorySearch, sizeof(m_categorySearch),
                          responsive::dialogFooterHeight(), [this]() { drawPage(); });

    ImGui::Separator();
    // Unity-style footer: buttons on the right, primary first.
    const float buttonWidth = std::min(Theme::dpi(projectSettingsButtonWidth), (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x) * 0.5f);
    const float buttonsWidth = buttonWidth * 2.0f + style.ItemSpacing.x;
    const float footerY = ImGui::GetCursorPosY();
    const bool hasAbi = hasAndroidAbiSelection(m_androidAbiArmeabiV7a, m_androidAbiArm64V8a, m_androidAbiX86_64);
    const std::string tagsAndLayersProblem = tagsAndLayersError();
    const std::string inputProblem = inputError();
    const std::string shaderGlobalsProblem = m_globalsEdit.error();
    const std::string privacyProblem = applePrivacyError();
    // the first of them: what OK waits for, and the page to fix it on
    std::string problem;
    if (!hasAbi) problem = "Select at least one Android architecture (Player > Android).";
    else if (!tagsAndLayersProblem.empty()) problem = tagsAndLayersProblem + " (Tags and Layers).";
    else if (!inputProblem.empty()) problem = inputProblem + " (Input).";
    else if (!shaderGlobalsProblem.empty()) problem = shaderGlobalsProblem + " (Graphics > Shader Globals).";
    else if (!privacyProblem.empty()) problem = "Privacy manifest: " + privacyProblem + " (Player > iOS or macOS > Privacy Manifest).";
    else problem = rowEditsError();
    const bool canSave = problem.empty();

    // other asset roots move the referenced files: a confirmation says what moves first
    const std::string said = !problem.empty() ? problem : !m_rootsError.empty() ? "Asset directories not changed: " + m_rootsError : std::string();
    if (!said.empty()) {
        const float room = ImGui::GetContentRegionAvail().x - buttonsWidth - style.ItemSpacing.x * 2.0f;
        if (room > ImGui::GetFontSize() * 6.0f) {
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::ErrorText);
            textfit::text(said.c_str(), room);
            ImGui::PopStyleColor();
        }
    }
    ImGui::SetCursorPos(ImVec2(std::max(style.WindowPadding.x, ImGui::GetWindowContentRegionMax().x - buttonsWidth), footerY));
    ImGui::BeginDisabled(!canSave);
    if (EditorModal::button("OK", "ok", ImVec2(buttonWidth, 0))) {
        if (m_assetsDir != m_project->settings().getAssetsDir() || m_luaDir != m_project->settings().getLuaDir()) {
            m_rootsPlan = m_project->planAssetRootChange(m_assetsDir, m_luaDir, false);
            m_rootsConfirmRequested = true;
        } else if (applySettings()) {
            m_isOpen = false;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndDisabled();
    if (!canSave && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", problem.c_str());
    drawRootsConfirmation();
    if (m_rootsCloseWindow) {
        m_rootsCloseWindow = false;
        m_isOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    // Escape cancels a Listen of the Input page first
    if (EditorModal::button("Cancel", "cancel", ImVec2(buttonWidth, 0)) ||
        (!listening && !ImGui::GetIO().WantTextInput && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
         ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        m_isOpen = false;
        ImGui::CloseCurrentPopup();
    }

    // Per-frame lifecycle, matching Properties: the pool keeps the underlying
    // thumbnail textures cached, so re-creating the wrappers next frame is cheap.
    m_thumbnailTextures.clear();
}

void ProjectSettingsWindow::drawPage() {
    // Build Profiles R20: the rows the active profile changes in builds are marked
    if (const auto& profiles = buildprofiles::view(m_project->getProjectPath()); profiles.active)
        settingsui::setBuildProfileOverrides(profiles.active->name, buildprofiles::overriddenKeys(*profiles.active));
    switch (static_cast<ProjectCategory>(m_category)) {
        case ProjectCategory::Player: drawPlayerSettings(); break;
        case ProjectCategory::Graphics: drawGraphicsSettings(); break;
        case ProjectCategory::Quality: drawQualitySettings(); break;
        case ProjectCategory::Texture: drawTextureSettings(); break;
        case ProjectCategory::Physics: drawPhysicsSettings(); break;
        case ProjectCategory::Physics2D: drawPhysics2DSettings(); break;
        case ProjectCategory::Input: drawInputSettings(); break;
        case ProjectCategory::Audio: drawAudioSettings(); break;
        case ProjectCategory::Scripting: drawScriptingSettings(); break;
        case ProjectCategory::Debug: drawDebugSettings(); break;
        case ProjectCategory::TagsAndLayers: drawTagsAndLayersSettings(); break;
        case ProjectCategory::NativePlugins: drawNativePluginsSettings(); break;
        case ProjectCategory::Editor: drawEditorSettings(); break;
        case ProjectCategory::Navigation: drawNavigationSettings(); break;
        case ProjectCategory::Mesh: drawMeshSettings(); break;
        case ProjectCategory::TwoD: draw2DSettings(); break;
        case ProjectCategory::Animation: drawAnimationSettings(); break;
        case ProjectCategory::PixelArt: drawPixelArtSettings(); break;
        case ProjectCategory::Voxels: drawVoxelSettings(); break;
        case ProjectCategory::TitleArt: drawTitleArtSettings(); break;
        case ProjectCategory::Localization: drawLocalizationSettings(); break;
        case ProjectCategory::Time: drawTimeSettings(); break;
        case ProjectCategory::Dialogue: drawDialogueSettings(); break;
        case ProjectCategory::PresetManager: drawPresetManagerSettings(); break;
        case ProjectCategory::UI: drawUISettings(); break;
        default: break;
    }
}

void ProjectSettingsWindow::drawRootsConfirmation() {
    constexpr const char* POPUP = "Change Asset Directories";
    if (m_rootsConfirmRequested) {
        ImGui::OpenPopup(POPUP);
        m_rootsConfirmRequested = false;
    }
    if (!EditorModal::begin(POPUP, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    auto rel = [this](const fs::path& path) { return FileUtils::pathToGenericUtf8(m_project->normalizeToProjectRelative(path)); };
    const AssetRootChange& plan = m_rootsPlan;
    dialogui::beginBody(32.0f);
    if (!plan.blocker.empty()) {
        ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.4f, 1.0f), "Can't change the asset directories: %s.", plan.blocker.c_str());
        ImGui::TextUnformatted("Nothing was changed.");
        EditorModal::message("Can't change the asset directories: " + plan.blocker + ". Nothing was changed.");
    } else {
        size_t files = 0;
        for (const AssetRootChange::Move& move : plan.moves) {
            if (!AssetTypes::isMetaFile(move.from)) files++;
        }
        ImGui::Text("%zu referenced file(s) or folder(s) move into the new directories:", files);
        if (!plan.moves.empty() && ImGui::BeginChild("##RootMoves", ImVec2(0.0f, Theme::dpi(120.0f)), ImGuiChildFlags_Borders)) {
            for (const AssetRootChange::Move& move : plan.moves) {
                if (AssetTypes::isMetaFile(move.from)) continue;
                ImGui::BulletText("%s  ->  %s", rel(move.from).c_str(), rel(move.to).c_str());
            }
        }
        if (!plan.moves.empty()) ImGui::EndChild();
        ImGui::Text("%zu file(s) are rewritten (scenes, prefabs, materials, project.yaml). Files nothing references stay where they are.",
                    plan.rewritten.size());
        if (!plan.alreadyThere.empty()) {
            ImGui::Text("%zu identical file(s) already at the destination are used as they are.", plan.alreadyThere.size());
        }
        if (!plan.keptOutside.empty()) {
            ImGui::Text("%zu reference(s) outside both directories keep their paths.", plan.keptOutside.size());
        }
        if (!plan.savedScenesWithEdits.empty()) {
            ImGui::Text("Open scenes with unsaved changes are saved: %zu.", plan.savedScenesWithEdits.size());
        }
        if (!plan.unsavedBuffers.empty()) {
            ImGui::Text("Unsaved script edits are saved first: %zu file(s).", plan.unsavedBuffers.size());
        }
        if (!plan.textReferencesBroken.empty()) {
            ImGui::Text("%zu text reference(s) (require, HTML, CSS, #include) will still name the old paths.", plan.textReferencesBroken.size());
        }
        textfit::wrappedDisabled("This cannot be undone; changing the directories back moves the files back.");
        EditorModal::message(std::to_string(files) + " referenced file(s) or folder(s) move into the new directories; " +
                             std::to_string(plan.rewritten.size()) + " file(s) are rewritten. This cannot be undone.");
    }
    dialogui::endBody();
    const bool blocked = !plan.blocker.empty();
    const int pressed = blocked ? dialogui::footer({{"Cancel", "cancel"}}) : dialogui::footer({{"Move and Apply", "yes"}, {"Cancel", "cancel"}});
    if (!blocked) {
        if (pressed == 0) {
            const AssetRootChange done = m_project->changeAssetRoots(m_assetsDir, m_luaDir, false);
            ImGui::CloseCurrentPopup();
            if (!done.ok()) {
                // the window stays open, nothing else is applied
                m_rootsError = done.refusal();
            } else {
                m_rootsError.clear();
                if (!done.failedSaves.empty()) {
                    std::string files;
                    for (const fs::path& path : done.failedSaves) files += "\n" + rel(path);
                    Backend::getApp().registerAlert("Change Asset Directories",
                        "The directories changed, but these files could not be saved and still hold the old paths on disk "
                        "(the editor keeps the new ones; save them again):" + files);
                }
                // the window closes after this popup ended (CloseCurrentPopup there closes it)
                m_rootsCloseWindow = applySettings();
            }
        }
    }
    if (pressed == (blocked ? 0 : 1)) {
        if (!plan.blocker.empty()) m_rootsError = plan.blocker;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

std::string ProjectSettingsWindow::inheritedApplicationName() const {
    if (m_applicationNameBuffer[0]) return m_applicationNameBuffer;
    if (m_projectNameBuffer[0]) return m_projectNameBuffer;
    return "JasperEngine";
}

std::string ProjectSettingsWindow::inheritedApplicationIdentifier() const {
    return m_applicationIdentifierBuffer[0] ? m_applicationIdentifierBuffer : ApplicationSettings{}.identifier;
}

std::string ProjectSettingsWindow::prebuiltAppleIdentifier() const {
    const std::string shared = inheritedApplicationIdentifier();
    if (m_identifierOnApple && shared != ApplicationSettings{}.identifier) return shared;
    return "com.jasperengine." + (m_projectNameBuffer[0] ? toIdentifier(m_projectNameBuffer) : std::string("jasperengine-project"));
}

std::string ProjectSettingsWindow::inheritedApplicationVersion() const {
    return m_applicationVersionBuffer[0] ? m_applicationVersionBuffer : ApplicationSettings{}.version;
}

std::string ProjectSettingsWindow::inheritedApplicationBuild() const {
    return std::to_string(std::max(1, m_applicationBuild));
}

void ProjectSettingsWindow::drawPlayerSettings() {
    if (beginSettingsPanel("##PlayerSettingsPanel")) {
        if (beginSettingsTable("##PlayerProductTable")) {
            if (settingsui::beginRow("player.product_name")) {
                projectBeginSettingsRow("Project Name");
                ImGui::SetNextItemWidth(-1);
                ImGui::InputText("##ProjectName", m_projectNameBuffer, sizeof(m_projectNameBuffer));
            }


            const ApplicationSettings defaults;

            if (settingsui::beginRow("player.application_name")) {
                projectBeginSettingsRow("Product Name");
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                std::string nameHint = m_projectNameBuffer[0] ? m_projectNameBuffer : "JasperEngine";
                ImGui::InputTextWithHint("##ApplicationName", nameHint.c_str(), m_applicationNameBuffer, sizeof(m_applicationNameBuffer));
                endSettingsRow("Name every platform shows to the player. Empty means the project name.");
            }

            if (settingsui::beginRow("player.identifier")) {
                if (projectBeginSettingsRow("Application Identifier", strcmp(m_applicationIdentifierBuffer, defaults.identifier.c_str()) != 0)) {
                    snprintf(m_applicationIdentifierBuffer, sizeof(m_applicationIdentifierBuffer), "%s", defaults.identifier.c_str());
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputText("##ApplicationIdentifier", m_applicationIdentifierBuffer, sizeof(m_applicationIdentifierBuffer));
                endSettingsRow("Reverse-DNS id behind the Apple bundle identifiers and the Android package name.");
                if (!isSharedIdentifierValid(m_applicationIdentifierBuffer)) {
                    textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Use letters and digits only, for example com.company.game.");
                }
            }

            if (settingsui::beginRow("player.identifier_on_apple")) {
                projectBeginSettingsRow("Use Identifier on iOS and macOS");
                ImGui::Checkbox("##IdentifierOnApple", &m_identifierOnApple);
                endSettingsRow("Prebuilt iOS and macOS builds without a Bundle Identifier of their own use it, as an exported source project does. "
                    "A published app must keep its identifier, since another one is a new app to phones and stores: leave this off for a game that has shipped without it.");
                if (!m_identifierOnApple) {
                    textfit::wrappedDisabled(("Prebuilt iOS and macOS builds stay " + prebuiltAppleIdentifier() + ", the identifier they had so far.").c_str());
                }
            }

            if (settingsui::beginRow("player.version")) {
                if (projectBeginSettingsRow("Version", strcmp(m_applicationVersionBuffer, defaults.version.c_str()) != 0)) {
                    snprintf(m_applicationVersionBuffer, sizeof(m_applicationVersionBuffer), "%s", defaults.version.c_str());
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputText("##ApplicationVersion", m_applicationVersionBuffer, sizeof(m_applicationVersionBuffer));
                endSettingsRow("Version shown to the player. Apple takes at most three parts, Windows pads to four.");
                if (!isAppleVersionValid(m_applicationVersionBuffer)) {
                    textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Use up to three numbers from 0 to 65535, for example 1.0.");
                }
            }

            if (settingsui::beginRow("player.build")) {
                drawIntSetting("Build", "##ApplicationBuild", m_applicationBuild, static_cast<int>(defaults.build), 1,
                    "Apple build number and Android version code. Increase it for every release.");
            }

            ImGui::EndTable();
        }

        if (settingsFoldout("Icon", ImGuiTreeNodeFlags_DefaultOpen) && beginSettingsTable("##PlayerIconTable")) {
            if (settingsui::beginRow("player.window_icon")) {
                projectBeginSettingsRow("Default Icon");
                {
                    const ImGuiStyle& style = ImGui::GetStyle();
                    float browseWidth = ImGui::CalcTextSize("Browse").x + style.FramePadding.x * 2.0f;
                    float clearWidth = ImGui::CalcTextSize("Clear").x + style.FramePadding.x * 2.0f;
                    float pathWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - browseWidth - clearWidth - style.ItemSpacing.x * 2.0f - helpMarkerWidth());

                    fs::path iconDisplay = m_windowIcon.empty() ? fs::path("<None>") : m_windowIcon;
                    Widgets::pathDisplay("##WindowIconPath", iconDisplay, Vector2(pathWidth, ImGui::GetFrameHeight()));

                    ImGui::SameLine();
                    if (ImGui::Button("Browse##windowicon")) {
                        std::string defaultPath = m_project->getProjectPath().string();
                        std::string selectedPath = FileDialogs::openFileDialog(defaultPath, FILE_DIALOG_IMAGE, false);
                        if (!selectedPath.empty()) {
                            // Store project-relative when the file is inside the project
                            // so the setting survives moving the project folder.
                            std::error_code ec;
                            fs::path relPath = fs::relative(fs::path(selectedPath), m_project->getProjectPath(), ec);
                            if (ec || relPath.empty() || relPath.string().rfind("..", 0) == 0) {
                                m_windowIcon = fs::path(selectedPath);
                            } else {
                                m_windowIcon = relPath;
                            }
                        }
                    }

                    ImGui::SameLine();
                    ImGui::BeginDisabled(m_windowIcon.empty());
                    if (ImGui::Button("Clear##windowicon")) {
                        m_windowIcon.clear();
                    }
                    ImGui::EndDisabled();
                    endSettingsRow("Application icon for desktop builds: embedded into the Windows executable and used as the window/taskbar icon. Square PNG recommended (256x256 or larger).");

                    if (!m_windowIcon.empty()) {
                        if (Texture* thumb = findThumbnail(m_windowIcon.string())) {
                            ImGui::Spacing();

                            const float previewSize = Theme::dpi(64.0f);
                            float thumbWidth = (float)thumb->getWidth();
                            float thumbHeight = (float)thumb->getHeight();
                            float scale = previewSize / std::max(1.0f, std::max(thumbWidth, thumbHeight));
                            ImVec2 imageSize(std::max(1.0f, thumbWidth * scale), std::max(1.0f, thumbHeight * scale));

                            ImVec2 imagePos = ImGui::GetCursorScreenPos();
                            Widgets::image(Backend::getImGuiTexture(thumb->getRender()), imageSize);
                            ImGui::GetWindowDrawList()->AddRect(
                                imagePos, ImVec2(imagePos.x + imageSize.x, imagePos.y + imageSize.y),
                                ImGui::GetColorU32(ImGuiCol_Border));
                        }
                    }
                }
            }

            ImGui::EndTable();
        }

        if (settingsFoldout("Resolution and Presentation", ImGuiTreeNodeFlags_DefaultOpen) && beginSettingsTable("##PlayerResolutionTable")) {
            if (settingsui::beginRow("player.window_mode")) {
                drawComboSetting("Fullscreen Mode", "##WindowMode", windowModeNames, windowModeCount, m_windowModeIndex,
                    findWindowModeIndex(ProjectSettings::defaultWindowMode),
                    "Initial window state of desktop builds. Web and mobile ignore window settings.");
            }

            if (settingsui::beginRow("player.window_width")) {
                drawIntSetting("Default Screen Width", "##WindowWidth", m_windowWidth, (int)ProjectSettings::defaultWindowWidth, 1,
                               "The window at 100% display scaling. A player's 150% or 200% enlarges it, on Windows, macOS and Linux.");
            }
            if (settingsui::beginRow("player.window_height")) {
                drawIntSetting("Default Screen Height", "##WindowHeight", m_windowHeight, (int)ProjectSettings::defaultWindowHeight, 1,
                               "The window at 100% display scaling. A player's 150% or 200% enlarges it, on Windows, macOS and Linux.");
            }

            if (settingsui::beginRow("player.window_resizable")) {
                if (projectBeginSettingsRow("Resizable Window", m_windowResizable != ProjectSettings::defaultWindowResizable)) {
                    m_windowResizable = ProjectSettings::defaultWindowResizable;
                }
                ImGui::Checkbox("##WindowResizable", &m_windowResizable);
                endSettingsRow("Applies to desktop builds. Exported Windows and macOS builds are always resizable.");
            }

            if (settingsui::beginRow("player.window_title")) {
                if (projectBeginSettingsRow("Window Title", strcmp(m_windowTitleBuffer, ProjectSettings::defaultWindowTitle) != 0)) {
                    snprintf(m_windowTitleBuffer, sizeof(m_windowTitleBuffer), "%s", ProjectSettings::defaultWindowTitle);
                }
                std::string titleHint = m_project->getName().empty() ? "JasperEngine" : m_project->getName();
                ImGui::SetNextItemWidth(-1);
                ImGui::InputTextWithHint("##WindowTitle", titleHint.c_str(), m_windowTitleBuffer, sizeof(m_windowTitleBuffer));
            }

            drawPresentationSettings();

            ImGui::EndTable();
        }

        if (settingsFoldout("Splash and Loading", ImGuiTreeNodeFlags_DefaultOpen) && beginSettingsTable("##PlayerLoadingTable")) {
            if (settingsui::beginRow("player.start_scene")) {
                projectBeginSettingsRow("Start Scene");

                const auto& scenes = m_project->getScenes();
                const SceneProject* selectedScene = m_project->getScene(m_startSceneId);
                if (!selectedScene || selectedScene->filepath.empty()) {
                    selectedScene = nullptr;
                    m_startSceneId = NULL_PROJECT_SCENE;
                    for (const auto& scene : scenes) {
                        if (!scene.filepath.empty()) {
                            selectedScene = &scene;
                            m_startSceneId = scene.id;
                            break;
                        }
                    }
                }

                if (!selectedScene) {
                    ImGui::TextDisabled("No saved scenes");
                } else {
                    ImGui::SetNextItemWidth(-1);
                    if (settingsui::beginCombo("##StartScene", selectedScene->name.c_str())) {
                        for (const auto& scene : scenes) {
                            if (scene.filepath.empty()) continue;

                            bool selected = m_startSceneId == scene.id;
                            if (ImGui::Selectable(scene.name.c_str(), selected)) m_startSceneId = scene.id;
                            if (selected) ImGui::SetItemDefaultFocus();
                        }
                        ImGui::EndCombo();
                    }
                }
            }


            const LoadingSettings defaults;
            LoadingSettings& loading = m_loadingSettings;

            if (settingsui::beginRow("player.loading_scene")) {
                if (projectBeginSettingsRow("Loading Scene", loading.sceneId != defaults.sceneId)) {
                    loading.sceneId = defaults.sceneId;
                }
                const SceneProject* loadingScene = m_project->getScene(loading.sceneId);
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (settingsui::beginCombo("##LoadingScene", loadingScene ? loadingScene->name.c_str() : "None")) {
                    if (ImGui::Selectable("None", !loadingScene)) loading.sceneId = NULL_PROJECT_SCENE;
                    for (const auto& scene : m_project->getScenes()) {
                        if (scene.filepath.empty()) continue;

                        bool selected = loading.sceneId == scene.id;
                        if (ImGui::Selectable(scene.name.c_str(), selected)) loading.sceneId = scene.id;
                        if (selected) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("Shown over scene changes until the new scene has loaded.");
            }

            if (settingsui::beginRow("player.loading_delay")) {
                drawSecondsSetting("Loading Delay", "##LoadingDelay", loading.delay, defaults.delay,
                    "Time the loading scene covers the old scene before replacing it.");
            }
            if (settingsui::beginRow("player.loading_timeout")) {
                drawSecondsSetting("Loading Timeout", "##LoadingTimeout", loading.timeout, defaults.timeout,
                    "Time a load waits without progress before giving up.");
            }

            if (settingsui::beginRow("player.async_loading")) {
                // on in new projects; a project without the key has it off
                if (projectBeginSettingsRow("Async Loading", !loading.asyncLoading)) {
                    loading.asyncLoading = true;
                }
                ImGui::Checkbox("##AsyncLoading", &loading.asyncLoading);
                endSettingsRow("Load scenes, models, textures and sounds in the background, in Play and in exported games: objects appear once loaded. "
                               "Off, the game pauses for each load.");
            }

            if (settingsui::beginRow("player.shader_loading_bar")) {
                if (projectBeginSettingsRow("Shader Loading Bar", loading.shaderBar != defaults.shaderBar)) {
                    loading.shaderBar = defaults.shaderBar;
                }
                ImGui::Checkbox("##ShaderLoadingBar", &loading.shaderBar);
                endSettingsRow("Windows games: a plain progress bar when a scene load has compiled shaders for 2 seconds (the first start). Never over a loading scene.");
            }

            ImGui::EndTable();
        }

        if (settingsFoldout("Logging") && beginSettingsTable("##PlayerLoggingTable")) {
            const PlayerLoggingSettings defaults;
            if (settingsui::beginRow("player.logging.level")) {
                if (projectBeginSettingsRow("Log Level", m_playerLogging.level != defaults.level)) {
                    m_playerLogging.level = defaults.level;
                }
                static const char* const levelNames[] = {"trace", "debug", "info", "warn", "error", "off"};
                static const char* const levelLabels[] = {"Trace", "Debug", "Info", "Warning", "Error", "Off"};
                int levelIndex = 2;
                for (int i = 0; i < IM_ARRAYSIZE(levelNames); i++) {
                    if (m_playerLogging.level == levelNames[i]) levelIndex = i;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (textfit::combo("##PlayerLogLevel", &levelIndex, levelLabels, IM_ARRAYSIZE(levelLabels))) {
                    m_playerLogging.level = levelNames[levelIndex];
                }
                endSettingsRow("The lowest level the built game logs (the console, logcat, the browser console). "
                    "JASPER_LOG_LEVEL and --log-level override it when the game starts.");
            }

            if (settingsui::beginRow("player.logging.file")) {
                if (projectBeginSettingsRow("Log File", m_playerLogging.fileLog != defaults.fileLog)) {
                    m_playerLogging.fileLog = defaults.fileLog;
                }
                ImGui::Checkbox("##PlayerLogFile", &m_playerLogging.fileLog);
                endSettingsRow("Desktop games also write logs/player.log in their user data folder (1 MB, the previous one kept).");
            }

            if (settingsui::beginRow("player.logging.backtrace")) {
                if (projectBeginSettingsRow("Capture Backtrace on Errors", m_playerLogging.backtrace != defaults.backtrace)) {
                    m_playerLogging.backtrace = defaults.backtrace;
                }
                ImGui::Checkbox("##PlayerLogBacktrace", &m_playerLogging.backtrace);
                endSettingsRow("Errors record their call stack (written to the log file). Debug builds always do.");
            }

            ImGui::EndTable();
        }

        if (settingsFoldout("Crash Handling") && beginSettingsTable("##PlayerCrashTable")) {
            const PlayerCrashSettings defaults;
            if (settingsui::beginRow("player.crash.enabled")) {
                if (projectBeginSettingsRow("Enabled", m_playerCrash.enabled != defaults.enabled)) {
                    m_playerCrash.enabled = defaults.enabled;
                }
                ImGui::Checkbox("##PlayerCrashEnabled", &m_playerCrash.enabled);
                endSettingsRow("A crash writes a report folder in the game's user data (crash/reports). Nothing is sent "
                    "anywhere: Lua Crash.setReportHook gets the pending reports at the next start. On Android 11 and later "
                    "also the system's record of an ANR (not responding).");
            }

            ImGui::BeginDisabled(!m_playerCrash.enabled);
            if (settingsui::beginRow("player.crash.log_tail")) {
                if (projectBeginSettingsRow("Include Log Tail", m_playerCrash.includeLogTail != defaults.includeLogTail)) {
                    m_playerCrash.includeLogTail = defaults.includeLogTail;
                }
                ImGui::Checkbox("##PlayerCrashLogTail", &m_playerCrash.includeLogTail);
                endSettingsRow("The report keeps the last log lines (log-tail.txt). They may hold player data.");
            }

            if (settingsui::beginRow("player.crash.dump_with_heap")) {
                if (projectBeginSettingsRow("Windows Dump Type", m_playerCrash.dumpWithHeap != defaults.dumpWithHeap)) {
                    m_playerCrash.dumpWithHeap = defaults.dumpWithHeap;
                }
                static const char* const dumpLabels[] = {"Small", "With Heap"};
                int dumpIndex = m_playerCrash.dumpWithHeap ? 1 : 0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (textfit::combo("##PlayerCrashDump", &dumpIndex, dumpLabels, IM_ARRAYSIZE(dumpLabels))) {
                    m_playerCrash.dumpWithHeap = dumpIndex == 1;
                }
                endSettingsRow("What a Windows minidump holds: threads, stacks and modules (Small), or also the memory the "
                    "stacks point to (With Heap, larger, more player data).");
            }
            ImGui::EndDisabled();

            if (settingsui::beginRow("player.crash.hang_watchdog")) {
                if (projectBeginSettingsRow("Hang Watchdog In Development Builds", m_playerCrash.hangWatchdog != defaults.hangWatchdog)) {
                    m_playerCrash.hangWatchdog = defaults.hangWatchdog;
                }
                ImGui::Checkbox("##PlayerHangWatchdog", &m_playerCrash.hangWatchdog);
                endSettingsRow("A Development Build reports when its main thread stops responding (hang-NNN.txt). "
                    "Release builds never run it.");
            }

            ImGui::BeginDisabled(!m_playerCrash.hangWatchdog);
            if (settingsui::beginRow("player.crash.hang_seconds")) {
                if (projectBeginSettingsRow("Hang Threshold (s)", m_playerCrash.hangSeconds != defaults.hangSeconds)) {
                    m_playerCrash.hangSeconds = defaults.hangSeconds;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##PlayerHangSeconds", &m_playerCrash.hangSeconds, 0.2f, PlayerCrashSettings::minHangSeconds,
                               PlayerCrashSettings::maxHangSeconds, "%d", ImGuiSliderFlags_AlwaysClamp);
                endSettingsRow("How long the main thread may not respond before a report.");
            }
            ImGui::EndDisabled();

            if (settingsui::beginRow("player.crash.web_overlay")) {
                if (projectBeginSettingsRow("Web > Show Crash Overlay", m_playerCrash.webCrashOverlay != defaults.webCrashOverlay)) {
                    m_playerCrash.webCrashOverlay = defaults.webCrashOverlay;
                }
                ImGui::Checkbox("##PlayerCrashWebOverlay", &m_playerCrash.webCrashOverlay);
                endSettingsRow("A web game that crashes shows \"The game stopped working. [Reload]\" over the page "
                    "(window.jasperengine.onCrash gets the report either way).");
            }

            if (settingsui::beginRow("player.crash.journal_kib")) {
                if (projectBeginSettingsRow("Gameplay Journal (KiB)", m_playerCrash.journalKiB != defaults.journalKiB)) {
                    m_playerCrash.journalKiB = defaults.journalKiB;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##PlayerCrashJournalKiB", &m_playerCrash.journalKiB, 0.5f, 0, PlayerCrashSettings::maxJournalKiB, "%d",
                               ImGuiSliderFlags_AlwaysClamp);
                endSettingsRow("Recent game events (Journal.log) kept in memory and saved with crash, hang and user reports. "
                    "0 turns the journal off.");
            }

            ImGui::BeginDisabled(m_playerCrash.journalKiB == 0);
            if (settingsui::beginRow("player.crash.journal_engine_events")) {
                if (projectBeginSettingsRow("Journal Engine Events", m_playerCrash.journalEngineEvents != defaults.journalEngineEvents)) {
                    m_playerCrash.journalEngineEvents = defaults.journalEngineEvents;
                }
                ImGui::Checkbox("##PlayerCrashJournalEngineEvents", &m_playerCrash.journalEngineEvents);
                endSettingsRow("The journal also records the engine's own events: start, scene loads, pause and resume, "
                    "focus, low memory, thermal state, device tier, Play in the editor.");
            }
            ImGui::EndDisabled();

            ImGui::EndTable();
        }

        if (settingsFoldout("Threading") && beginSettingsTable("##PlayerThreadingTable")) {
            const ThreadingProjectSettings defaults;
            ThreadingProjectSettings& threading = m_threading;
            if (settingsui::beginRow("player.threading.workers")) {
                drawCountSetting("Worker Threads", "##WorkerThreads", threading.workers, 1, 15,
                    "Job system workers. Auto: one per logical core minus one (at most 15; 4 on mobile and web). "
                    "Applies on the next launch.");
            }
            if (settingsui::beginRow("player.threading.reserved_frame_workers")) {
                drawCountSetting("Reserved Frame Workers", "##ReservedFrameWorkers", threading.reservedFrameWorkers, 0, 4,
                    "Workers Background work (asset decoding, cooks) never takes, so the frame always has them. "
                    "Auto: 2 on desktop, 1 on mobile and web. Applies immediately.");
            }
            if (settingsui::beginRow("player.threading.io_threads")) {
                drawCountSetting("Asset I/O Threads", "##AssetIOThreads", threading.ioThreads, 0, 4,
                    "Threads that read asset files. Auto: 2 on desktop, 1 on mobile, none on web (the decode job reads). "
                    "Applies on the next launch.");
            }

            if (settingsui::beginRow("player.threading.web_pump_budget_ms")) {
                if (projectBeginSettingsRow("Web Pump Budget", threading.webPumpBudgetMs != defaults.webPumpBudgetMs)) {
                    threading.webPumpBudgetMs = defaults.webPumpBudgetMs;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputFloat("##WebPumpBudget", &threading.webPumpBudgetMs, 0.5f, 1.0f, "%.1f ms");
                threading.webPumpBudgetMs = std::isfinite(threading.webPumpBudgetMs)
                    ? std::min(std::max(threading.webPumpBudgetMs, 0.5f), 50.0f) : defaults.webPumpBudgetMs;
                endSettingsRow("Web builds without threads run Background jobs for this long each frame.");
            }

            if (settingsui::beginRow("player.threading.web_multithreaded")) {
                if (projectBeginSettingsRow("Web: Multithreaded", threading.webMultithreaded != defaults.webMultithreaded)) {
                    threading.webMultithreaded = defaults.webMultithreaded;
                }
                ImGui::Checkbox("##WebMultithreaded", &threading.webMultithreaded);
                endSettingsRow("Also builds the web player with threads (requires cross-origin isolation): the page "
                               "picks it when the browser allows SharedArrayBuffer, else the single-thread build.");
            }

            ImGui::EndTable();
        }

        // SaveGame's slots (docs/saved-data.md): the rows of its reflection table
        if (settingsFoldout("Saved Data") && beginSettingsTable("##PlayerSavedDataTable")) {
            const SaveGameSettings defaults;
            for (const reflect::FieldDesc& field : reflect::saveGameSettingsStruct().fields) {
                if (!settingsui::beginRow(saveGameSettingKey(field.name).c_str())) continue;
                if (field.enumDesc) {
                    std::vector<const char*> labels;
                    for (const reflect::EnumItem& item : field.enumDesc->items) labels.push_back(item.label);
                    int index = reflect::readEnum(field, field.ref(&m_saveGame));
                    drawComboSetting(field.label, "##SaveLocation", labels.data(), static_cast<int>(labels.size()), index,
                                     reflect::readEnum(field, field.ref(const_cast<SaveGameSettings*>(&defaults))), field.tooltip);
                    reflect::writeEnum(field, field.ref(&m_saveGame), std::clamp(index, 0, static_cast<int>(labels.size()) - 1));
                    continue;
                }
                int& value = *static_cast<int*>(field.ref(&m_saveGame));
                const int base = *static_cast<const int*>(field.ref(const_cast<SaveGameSettings*>(&defaults)));
                if (projectBeginSettingsRow(field.label, value != base)) value = base;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputInt((std::string("##") + field.name).c_str(), &value);
                value = std::clamp(value, static_cast<int>(field.min), static_cast<int>(field.max));
                endSettingsRow(field.tooltip ? field.tooltip : "");
            }
            if (settingsui::beginRow("player.saved_data.save_folder")) {
                projectBeginSettingsRow("Save Folder");
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputTextWithHint("##SaveFolder", Exporter::desktopDataIdentifier(*m_project, m_project->getName()).c_str(),
                                         m_saveFolderBuffer, sizeof(m_saveFolderBuffer));
                endSettingsRow("Name of the folder in each player's user data where compiled desktop builds save, and prebuilt ones with Save Location: User Folder. The first desktop build stores it, and it stays when the "
                               "identifier or the name changes. A change after a release leaves the players' saves in the old folder. Web games do not use it: their first web build stores a "
                               "name of its own, webSaveFolder in project.yaml. Only a compiled web build of a Build Profile that overrides Save Folder saves there.");
                if (m_saveFolderBuffer[0] && !isSaveFolderId(m_saveFolderBuffer)) {
                    textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Use letters, digits, . - and _ only.");
                } else if (m_saveFolderShown == m_saveFolderBuffer && !m_keepSaveFolder) {
                    if (const std::string notice = Exporter::saveFolderNotice(*m_project); !notice.empty()) {
                        textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), notice.c_str());
                        if (ImGui::Button("Keep This Folder")) m_keepSaveFolder = true;
                    }
                }
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("Other Settings") && beginSettingsTable("##PlayerOtherTable")) {
            if (settingsui::beginRow("player.allow_insecure_http")) {
                const bool defaultInsecureHttp = ApplicationSettings{}.allowInsecureHttp;
                if (projectBeginSettingsRow("Allow Insecure HTTP", m_allowInsecureHttp != defaultInsecureHttp)) {
                    m_allowInsecureHttp = defaultInsecureHttp;
                }
                ImGui::Checkbox("##AllowInsecureHttp", &m_allowInsecureHttp);
                endSettingsRow("Plain http:// URLs other than localhost. Off: they fail with insecure_http on every platform; "
                    "exports set Android cleartext and iOS ATS to match.");
            }
            if (settingsui::beginRow("player.microphone_usage_description")) {
                if (projectBeginSettingsRow("Microphone Usage Description", m_microphoneUsageBuffer[0] != 0)) {
                    m_microphoneUsageBuffer[0] = 0;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputTextWithHint("##MicrophoneUsageDescription", "Empty: no microphone", m_microphoneUsageBuffer, sizeof(m_microphoneUsageBuffer));
                endSettingsRow("Why the game records the player (iOS and macOS show it in their prompt). Set, it also turns the "
                    "microphone on for Android, Windows, Linux and the Web, which show no text: exports add RECORD_AUDIO and "
                    "the Apple usage string. Empty: no microphone anywhere, editor Play included (Microphone answers not_declared).");
            }
            if (settingsui::beginRow("player.microphone_voice_processing")) {
                const bool defaultProcessing = ApplicationSettings{}.isMicrophoneVoiceProcessing();
                if (projectBeginSettingsRow("Voice Processing", m_microphoneVoiceProcessing != defaultProcessing)) {
                    m_microphoneVoiceProcessing = defaultProcessing;
                }
                // without a microphone there is nothing to process
                ImGui::BeginDisabled(m_microphoneUsageBuffer[0] == 0);
                ImGui::Checkbox("##MicrophoneVoiceProcessing", &m_microphoneVoiceProcessing);
                ImGui::EndDisabled();
                endSettingsRow("Web: the browser cancels echo, removes noise and evens the volume of the microphone, so Microphone.level "
                    "reads differently from the other platforms, which never do this. Off: the same unprocessed sound everywhere. "
                    "On for projects that used the microphone before this setting, as their web games sounded.");
            }

            ImGui::EndTable();
        }

        if (settingsFoldout("Publishing Settings") && beginSettingsTable("##PlayerPublishingTable")) {
            // Target Platforms: applied at once, each change one undo step of the project (Build Settings'
            // Target column edits the same set)
            if (settingsui::beginRow("player.target_platforms")) {
                const uint8_t targets = m_project->settings().getTargetPlatforms();
                if (projectBeginSettingsRow("Target Platforms", targets != ProjectSettings::allTargetPlatforms, "Target every platform")) {
                    setTargetPlatformsUndoable(m_project, ProjectSettings::allTargetPlatforms);
                }
                const ImGuiStyle& style = ImGui::GetStyle();
                const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - helpMarkerWidth();
                bool first = true;
                for (BuildPlatform platform : {BuildPlatform::Windows, BuildPlatform::Linux, BuildPlatform::MacOS, BuildPlatform::Android,
                                               BuildPlatform::IOS, BuildPlatform::Web}) {
                    const std::string label = std::string(targetPlatformIcon(platform)) + " " + targetPlatformTitle(platform) +
                                              "##Target" + buildPlatformName(platform);
                    const float width = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(label.c_str(), nullptr, true).x;
                    // one line while it fits, wrapped in a narrow window
                    if (!first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) ImGui::SameLine();
                    first = false;
                    const uint8_t bit = ProjectSettings::targetPlatformBit(platform);
                    bool on = (targets & bit) != 0;
                    const bool last = targets == bit;
                    ImGui::BeginDisabled(last);
                    if (ImGui::Checkbox(label.c_str(), &on)) {
                        setTargetPlatformsUndoable(m_project, on ? (uint8_t)(targets | bit) : (uint8_t)(targets & ~bit));
                    }
                    ImGui::EndDisabled();
                    UIProbe::item(std::string("player.target_platforms.") + buildPlatformName(platform));
                    if (last && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("A game needs at least one target platform.");
                    }
                }
                endSettingsRow("The platforms this game ships on. Build Settings and the MCP tools default to them; you can still "
                               "build any platform.");
            }
            {
                SettingsContext ctx = rowContext();
                // Build Settings > Development Build and Include Tests: the same values
                settingsui::registryRow("player.development_build", ctx, m_rowEdits, false);
                settingsui::registryRow("player.include_tests", ctx, m_rowEdits, false);
            }
            if (settingsui::beginRow("player.pack_native_resources")) {
                if (projectBeginSettingsRow("Native Resource Pack", m_packNativeResources != ProjectSettings::defaultPackNativeResources)) {
                    m_packNativeResources = ProjectSettings::defaultPackNativeResources;
                }
                ImGui::Checkbox("##PackNativeResources", &m_packNativeResources);
                endSettingsRow("Experimental. Packs exported assets and Lua files into resources.pak for Desktop and Android source exports. "
                    "Packed resources are read through Data; direct File handles cannot open them.");
            }
            if (settingsui::beginRow("player.build_method")) {
                if (projectBeginSettingsRow("Build Method", m_buildMethodIndex != 0)) m_buildMethodIndex = 0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                textfit::combo("##BuildMethod", &m_buildMethodIndex, buildMethodLabels, IM_ARRAYSIZE(buildMethodLabels));
                endSettingsRow("How Build makes the game. Auto: a prebuilt player (no compiler needed) unless the project needs native code "
                               "(C++ scripts, ProjectBuild.cmake, capacities above the player's, native plugins it cannot carry), then compiled from source.");
            }
            if (settingsui::beginRow("player.engine_library")) {
                // applied at once, one project undo step (the Build Settings row edits the same value)
                static const char* const engineLibraryLabels[] = {"Auto", "Prebuilt", "Compile Locally"};
                static const char* const engineLibraryNames[] = {"auto", "prebuilt", "local"};
                int engineLibraryIndex = 0;
                for (int i = 0; i < 3; i++)
                    if (m_project->settings().getEngineLibrary() == engineLibraryNames[i]) engineLibraryIndex = i;
                if (projectBeginSettingsRow("Engine Library", engineLibraryIndex != 0)) engineLibraryIndex = -1;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                int picked = std::max(engineLibraryIndex, 0);
                const bool changed = textfit::combo("##EngineLibrary", &picked, engineLibraryLabels, IM_ARRAYSIZE(engineLibraryLabels));
                if (engineLibraryIndex < 0 || changed)
                    applySizeBudgetValue(m_project, "player.engine_library", engineLibraryNames[engineLibraryIndex < 0 ? 0 : picked], "Set Engine Library");
                endSettingsRow("What a compiled build links. Auto: the prebuilt engine library of this editor's release when it fits (it is "
                               "downloaded once), else the engine compiles, and Build Settings says why. Prebuilt: fail when it cannot be "
                               "used. Compile Locally: always compile the engine.");
            }
            if (settingsui::beginRow("player.pack_content")) {
                if (projectBeginSettingsRow("Content Pack", m_packContent)) m_packContent = false;
                ImGui::Checkbox("##PackContent", &m_packContent);
                endSettingsRow("Prebuilt builds keep their content in one content.jpak next to the player instead of loose files "
                               "(the web always packs it).");
            }
            if (settingsui::beginRow("player.strip_engine_code")) {
                if (projectBeginSettingsRow("Strip Engine Code", !m_stripEngineCode)) m_stripEngineCode = true;
                ImGui::Checkbox("##StripEngineCode", &m_stripEngineCode);
                endSettingsRow("Builds leave out the engine modules nothing in the project uses (HTML UI, video, the runtime shader "
                               "compiler, 3D or 2D physics): a smaller player that behaves the same. Build Settings shows what is kept and "
                               "why. Turn it off for a script that builds engine names at runtime from pieces.");
            }
            if (settingsui::beginRow("player.always_include_modules")) {
                projectBeginSettingsRow("Always Include Modules");
                drawAlwaysIncludeModules(m_project, m_stripEngineCode);
                endSettingsRow("Modules every build keeps though nothing the build ships reaches them: a script that names an "
                               "engine feature in a way the build cannot see. A module its own setting turns off (3D Physics, "
                               "Runtime Shader Compilation ...) stays off, and the build says so.");
            }
            if (settingsui::beginRow("player.size_budgets")) {
                projectBeginSettingsRow("Size Budgets");
                drawSizeBudgetRows(m_project);
                endSettingsRow("Checked by every Player build against its Build Report (source exports are not checked). A row for a "
                               "platform replaces the All row of the same category; 1 MB = 1,048,576 bytes.");
            }
            if (settingsui::beginRow("player.size_budget_action")) {
                projectBeginSettingsRow("When Over Budget");
                int action = m_project->settings().isSizeBudgetFail() ? 1 : 0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::Combo("##SizeBudgetAction", &action, "Warn\0Fail Build\0"))
                    applySizeBudgetValue(m_project, "player.size_budget_action", action == 1 ? "fail" : "warn", "Set When Over Budget");
                endSettingsRow("Warn: the build finishes with W-SIZE-BUDGET. Fail Build: it stops (content budgets before any compile), "
                               "keeping its Build Report.");
            }
            // what a build of each family may weigh (S99 R11): a web build's gzip estimate, else its bytes
            for (size_t f = 0; f < kModelFamilyCount; f++) {
                const ModelFamily family = (ModelFamily)f;
                const std::string label = modelFamilyLabel(family);
                if (!settingsui::beginRow((std::string("player.download_budget_mb.") + modelFamilyName(family)).c_str())) continue;
                if (projectBeginSettingsRow(("Download Budget MB (" + label + ")").c_str(), m_downloadBudgetMB[f] != 0.0)) m_downloadBudgetMB[f] = 0.0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputDouble(("##DownloadBudget" + label).c_str(), &m_downloadBudgetMB[f], 1.0, 16.0, "%.1f");
                m_downloadBudgetMB[f] = std::clamp(m_downloadBudgetMB[f], 0.0, 1e6);
                endSettingsRow(family == ModelFamily::Web
                                   ? "MB a web build may download, estimated as gzip -9 of the files the page loads. A build over it still "
                                     "succeeds, with the warning W-BUILD-OVER-BUDGET; the Build Report shows both. 0 is off."
                                   : "MB a build for this platform group may weigh (Android and iOS are Mobile). A build over it still "
                                     "succeeds, with the warning W-BUILD-OVER-BUDGET; the Build Report shows both. 0 is off.");
            }

            ImGui::EndTable();
        }

        drawAssetStrippingSettings();
        drawBundleSettings();

        ImGui::Spacing();
        drawPlatformsSettings();
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawAssetStrippingSettings() {
    if (!settingsFoldout("Build") || !beginSettingsTable("##PlayerBuildTable")) return;
    if (settingsui::beginRow("player.asset_stripping")) {
        static const char* modeLabels[] = {"Ship All Assets", "Referenced Only"};
        int mode = m_assetStripping.mode == AssetStrippingMode::ReferencedOnly ? 1 : 0;
        if (projectBeginSettingsRow("Asset Stripping", mode != 0)) mode = 0;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        textfit::combo("##AssetStripping", &mode, modeLabels, IM_ARRAYSIZE(modeLabels));
        m_assetStripping.mode = mode == 1 ? AssetStrippingMode::ReferencedOnly : AssetStrippingMode::ShipAll;
        endSettingsRow("What builds ship. Ship All Assets: everything in the assets folder. Referenced Only: what the build's scenes and "
                       "project settings use, what Lua and C++ string literals name, and Always Include; the Build Report lists what was "
                       "left out. Lua scripts always ship whole.");
    }
    // one list of globs: its entries with Remove, and a field that adds one
    auto globList = [&](const char* key, const char* label, std::vector<std::string>& globs, char* input, size_t inputSize,
                        const char* id, const char* tooltip) {
        if (!settingsui::beginRow(key)) return;
        if (projectBeginSettingsRow(label, !globs.empty())) globs.clear();
        int remove = -1;
        for (size_t i = 0; i < globs.size(); i++) {
            ImGui::PushID((std::string(id) + std::to_string(i)).c_str());
            ImGui::TextUnformatted(globs[i].c_str());
            settingsui::sameLineForButton("Remove");
            if (ImGui::SmallButton("Remove")) remove = (int)i;
            ImGui::PopID();
        }
        if (remove >= 0) globs.erase(globs.begin() + remove);
        ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(220.0f), helpMarkerWidth()));
        ImGui::InputTextWithHint((std::string("##") + id).c_str(), "assets/levels/**", input, inputSize);
        ImGui::SameLine();
        std::string error;
        const bool valid = buildglob::isValid(input, error);
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button((std::string("Add##") + id).c_str())) {
            if (std::find(globs.begin(), globs.end(), std::string(input)) == globs.end()) globs.push_back(input);
            input[0] = '\0';
        }
        ImGui::EndDisabled();
        if (!valid && input[0]) ImGui::TextDisabled("%s", error.c_str());
        endSettingsRow(tooltip);
    };
    globList("player.always_include", "Always Include", m_assetStripping.alwaysInclude, m_alwaysIncludeInput, sizeof(m_alwaysIncludeInput),
             "AlwaysInclude", "Project-relative globs (* within a folder, ** across folders) that ship under Referenced Only: the files a "
             "script loads by a path it builds at runtime (\"level\" .. n). Also in the Project window's context menu.");
    globList("player.exclude_from_build", "Exclude From Build", m_assetStripping.exclude, m_excludeInput, sizeof(m_excludeInput),
             "ExcludeFromBuild", "Project-relative globs no build ships, under either mode. Wins over Always Include. Also in the Project "
             "window's context menu.");
    // content-bundles R50, R55, R58, R64: each change is one step of the project history
    if (settingsui::beginRow("player.protect_content")) {
        bool protect = m_project->settings().isProtectContent();
        if (projectBeginSettingsRow("Protect Content", protect)) protect = false;
        ImGui::Checkbox("##ProtectContent", &protect);
        if (protect != m_project->settings().isProtectContent())
            applySizeBudgetValue(m_project, "player.protect_content", protect, protect ? "Turn On Protect Content" : "Turn Off Protect Content");
        // R58's text, the one Build Settings shows beside the level (bundle/ContentProtection.h)
        static const std::string protectHelp = std::string(PROTECT_CONTENT_TEXT) + " Development Builds are never protected. A Build Profile can override it.";
        endSettingsRow(protectHelp.c_str());
    }
    if (settingsui::beginRow("player.strip_lua_line_numbers")) {
        bool strip = m_project->settings().isStripLuaLineNumbers();
        if (projectBeginSettingsRow("Strip Lua Line Numbers", strip)) strip = false;
        ImGui::BeginDisabled(!m_project->settings().isProtectContent());
        ImGui::Checkbox("##StripLuaLineNumbers", &strip);
        ImGui::EndDisabled();
        if (strip != m_project->settings().isStripLuaLineNumbers())
            applySizeBudgetValue(m_project, "player.strip_lua_line_numbers", strip,
                                 strip ? "Turn On Strip Lua Line Numbers" : "Turn Off Strip Lua Line Numbers");
        endSettingsRow("With Protect Content, the Lua bytecode keeps no line numbers either: errors and crash reports no longer "
                       "name the script's line.");
    }
    ImGui::EndTable();

}

void ProjectSettingsWindow::drawBundleSettings() {
    if (!settingsFoldout("Bundles") || !beginSettingsTable("##PlayerBundlesTable")) return;
    if (settingsui::beginRow("player.bundles.apply_updates")) {
        static const char* applyNames[] = {"next_start", "when_mounted"};
        static const char* applyLabels[] = {"At Next Start", "When Mounted"};
        const int current = m_project->settings().getBundleApplyUpdates() == "when_mounted" ? 1 : 0;
        int picked = current;
        if (projectBeginSettingsRow("Apply Updates", current != 0)) picked = 0;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        textfit::combo("##BundleApplyUpdates", &picked, applyLabels, IM_ARRAYSIZE(applyLabels));
        if (picked != current) applySizeBudgetValue(m_project, "player.bundles.apply_updates", applyNames[picked], "Set Apply Updates");
        endSettingsRow("What a bundle mounted while the game runs does to content the game already has. At Next Start: the newer "
                       "copies, a newer build of a mounted bundle and its settings wait for the next start. When Mounted: the game "
                       "is brought to them at once, scripts hot reloaded, assets in use replaced when next loaded. A mount can "
                       "choose for itself (Bundles.mount options.apply).");
    }
    ImGui::EndTable();
}

void ProjectSettingsWindow::drawPresentationSettings() {
    const PresentationSettings defaults;

    if (settingsui::beginRow("player.default_orientation")) {
        drawComboSetting("Default Orientation", "##DefaultOrientation", defaultOrientationNames, defaultOrientationCount,
            m_defaultOrientationIndex, findDefaultOrientationIndex(defaults.defaultOrientation),
            "Orientation the game starts in on phones and tablets (Android and iOS). Auto Rotation follows the device "
            "within the allowed orientations below. Scripts change it with Screen.orientation.");
    }

    const bool autoRotation = defaultOrientationValues[std::clamp(m_defaultOrientationIndex, 0, defaultOrientationCount - 1)] ==
        ScreenOrientation::AutoRotation;
    if (settingsui::beginRow("player.allowed_orientations")) {
        if (projectBeginSettingsRow("Allowed Orientations", m_allowedOrientations != defaults.allowedOrientations)) {
            m_allowedOrientations = defaults.allowedOrientations;
        }
        ImGui::BeginDisabled(!autoRotation);
        const struct { const char* label; ScreenOrientation orientation; } choices[] = {
            {"Portrait##Allowed", ScreenOrientation::Portrait},
            {"Portrait Upside Down##Allowed", ScreenOrientation::PortraitUpsideDown},
            {"Landscape Left##Allowed", ScreenOrientation::LandscapeLeft},
            {"Landscape Right##Allowed", ScreenOrientation::LandscapeRight},
        };
        for (const auto& choice : choices) {
            const uint8_t bit = PlatformRules::orientationBit(choice.orientation);
            bool on = (m_allowedOrientations & bit) != 0;
            if (ImGui::Checkbox(choice.label, &on)) {
                const uint8_t mask = on ? (uint8_t)(m_allowedOrientations | bit) : (uint8_t)(m_allowedOrientations & ~bit);
                // at least one stays (Unity refuses the last one too)
                if (mask & PlatformRules::ALL_ORIENTATIONS) m_allowedOrientations = mask;
            }
        }
        ImGui::EndDisabled();
        endSettingsRow("Allowed Orientations for Auto Rotation (Screen.autorotateTo*): where the device may turn the game. "
            "Landscape Left is the device turned counter-clockwise from portrait.");
        if (autoRotation) {
            bool androidUnsupported = false;
            PlatformRules::androidRequestedOrientation(ScreenOrientation::AutoRotation, m_allowedOrientations, &androidUnsupported);
            if (androidUnsupported) {
                textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Android cannot limit rotation to this set; it allows all four.");
            }
        }
    }

    if (settingsui::beginRow("player.keep_screen_on")) {
        if (projectBeginSettingsRow("Keep Screen On", m_keepScreenOn != defaults.keepScreenOn)) {
            m_keepScreenOn = defaults.keepScreenOn;
        }
        ImGui::Checkbox("##KeepScreenOn", &m_keepScreenOn);
        endSettingsRow("Android and iOS: the screen never dims or locks while the game runs (Screen.sleepTimeout = "
            "SleepTimeout.NeverSleep). Off: the device's own setting. Desktops and the web follow the system unless a "
            "script sets NeverSleep (as Unity).");
    }

    if (settingsui::beginRow("player.pause_on_focus_loss")) {
        if (projectBeginSettingsRow("Pause On Focus Loss", m_pauseOnFocusLoss != defaults.pauseOnFocusLoss)) {
            m_pauseOnFocusLoss = defaults.pauseOnFocusLoss;
        }
        ImGui::Checkbox("##PauseOnFocusLoss", &m_pauseOnFocusLoss);
        endSettingsRow("Engine.onPauseRequested(reason) fires when the app loses focus, is paused, or the gamepad in use "
            "disconnects, unless an Is Menu document is showing. The game opens its pause menu there; the engine "
            "changes no time scale.");
    }

    if (settingsui::beginRow("player.run_in_background")) {
        if (projectBeginSettingsRow("Run In Background", m_runInBackground != defaults.runInBackground)) {
            m_runInBackground = defaults.runInBackground;
        }
        ImGui::Checkbox("##RunInBackground", &m_runInBackground);
        endSettingsRow("Windows, Linux and macOS: the game keeps running while its window is out of focus, minimized or hidden "
            "(Engine.runInBackground). Off: it pauses there, sound included, as games on phones and the web always do. In Play, "
            "try it with the Game view's App State menu: the editor's own focus does not pause the game.");
    }

    if (settingsui::beginRow("player.target_frame_rate")) {
        if (projectBeginSettingsRow("Target Frame Rate", m_targetFrameRate != defaults.targetFrameRate)) {
            m_targetFrameRate = defaults.targetFrameRate;
        }
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        const int before = m_targetFrameRate;
        ImGui::InputInt("##TargetFrameRate", &m_targetFrameRate);
        // 0 is no rate: the step buttons go from -1 to 1 and back
        if (m_targetFrameRate == 0) m_targetFrameRate = before < 0 ? 1 : -1;
        if (m_targetFrameRate < 0) m_targetFrameRate = -1;
        m_targetFrameRate = std::min(m_targetFrameRate, 1000);
        endSettingsRow("Initial Engine.targetFrameRate. -1 = the platform's rate: 60 on mobile, every browser frame on the web, "
            "as fast as vsync allows on desktops (which ignore it while VSync is on, as Unity).");
    }
}

void ProjectSettingsWindow::drawGraphicsSettings() {
    projectDrawSettingsPanel("##GraphicsSettingsPanel", [this]() {
        if (settingsui::beginRow("graphics.canvas_width")) {
            drawIntSetting("Canvas Width", "##CanvasWidth", m_canvasWidth, (int)ProjectSettings::defaultCanvasWidth);
        }
        if (settingsui::beginRow("graphics.canvas_height")) {
            drawIntSetting("Canvas Height", "##CanvasHeight", m_canvasHeight, (int)ProjectSettings::defaultCanvasHeight);
        }

        if (settingsui::beginRow("graphics.scaling_mode")) {
            drawComboSetting("Scaling Mode", "##ScalingMode", scalingModeNames, scalingModeCount, m_scalingModeIndex, findScalingIndex(ProjectSettings::defaultScalingMode),
                             "The part of the canvas a screen of another shape shows. Fit Width and Fit Height keep one side: a wider screen cuts a Fit "
                             "Width canvas. Expand keeps all of it and adds room on the longer side: anchor a button to the "
                             "screen's edge to keep it there. Letterbox keeps all of it with bars.");
            ImGui::Spacing();
            drawScalingPreview(scalingModeValues[m_scalingModeIndex], m_canvasWidth, m_canvasHeight);
        }

        if (settingsui::beginRow("graphics.pixels_per_unit")) {
            drawIntSetting("Pixels Per Unit", "##PixelsPerUnit", m_pixelsPerUnit, ProjectSettings::defaultPixelsPerUnit, ProjectSettings::minPixelsPerUnit,
                           "Texels per world unit of sprites and tilemaps whose own Pixels Per Unit is 0 (1: a world unit is a pixel). "
                           "1 to 256.");
            m_pixelsPerUnit = std::min(m_pixelsPerUnit, ProjectSettings::maxPixelsPerUnit);
        }

        // S42 R3: what runtime-made textures and new references start with
        if (settingsui::beginRow("graphics.default_filter_mode")) {
            static const char* const filterNames[] = {"Bilinear", "Point (no filter)"};
            drawComboSetting("Default Filter Mode", "##DefaultFilterMode", filterNames, 2, m_defaultFilterIndex, 0,
                             "What every texture a game makes at runtime (Lua Sprite:setTexture) and every new reference to a texture "
                             "without its own Filter Mode starts with. Point keeps pixel art crisp. Saved references keep their own filters.");
        }

        if (settingsui::beginRow("graphics.texture_strategy")) {
            drawComboSetting("Texture Strategy", "##TextureStrategy", textureStrategyNames, textureStrategyCount, m_textureStrategyIndex, findTextureStrategyIndex(ProjectSettings::defaultTextureStrategy),
                "Only very old GPUs need power-of-two textures. Resize blurs the edges of atlas tiles. The editor applies a change when the project is reopened.");
        }

        if (settingsSection("UI")) {
            // the Canvas Scaler's project default: the UI's own space, apart from the game canvas
            if (settingsui::beginRow("graphics.ui_scale")) {
                if (projectBeginSettingsRow("UI Scale", m_uiScale != CanvasScalerSettings(), "Restore default (Follow Game Canvas)"))
                    m_uiScale = CanvasScalerSettings();
                textfit::wrappedDisabled("Canvas Scaler of the UI scenes and HTML UI documents (a scene can override it)");
                drawCanvasScalerFields("##UIScale", m_uiScale);
                if (m_uiScale.mode != UIScaleMode::FollowGameCanvas && m_canvasWidth > 0 && m_canvasHeight > 0) {
                    float viewWidth = 0.0f, viewHeight = 0.0f, dpi = 0.0f;
                    m_project->getEditViewSize(viewWidth, viewHeight, dpi);
                    int gameCanvasWidth = m_canvasWidth, gameCanvasHeight = m_canvasHeight;
                    Rect viewRect;
                    Engine::computeViewLayout((int)viewWidth, (int)viewHeight, m_canvasWidth, m_canvasHeight, scalingModeValues[m_scalingModeIndex],
                                              gameCanvasWidth, gameCanvasHeight, viewRect);
                    textfit::wrappedDisabled(canvasScalerPreview(m_uiScale, viewRect.getWidth(), viewRect.getHeight(),
                                                                  (float)gameCanvasWidth, (float)gameCanvasHeight, dpi).c_str());
                    ImGui::SetItemTooltip("For the Game view's current resolution; pick another in its resolution menu.");
                }
            }

            if (settingsui::beginRow("graphics.bitmap_text_cache_mib")) {
                drawIntSetting("Bitmap Text Cache (MiB)", "##BitmapTextCacheMiB", m_bitmapTextCacheMiB, 0, 0,
                               "Memory for pixel-font outlines and shadows. 0: 2 MiB on Android, iOS and HTML5, 8 MiB on desktop.");
                m_bitmapTextCacheMiB = std::min(m_bitmapTextCacheMiB, ProjectSettings::maxBitmapTextCacheMiB);
            }

            if (settingsui::beginRow("graphics.html_ui_msaa_samples")) {
                drawComboSetting("HTML UI MSAA", "##HtmlUiMsaa", htmlUiMsaaNames, htmlUiMsaaCount, m_htmlUiMsaaIndex, findHtmlUiMsaaIndex(ProjectSettings::defaultHtmlUiMsaaSamples),
                    "Multisampling of the HTML/CSS UI documents: smoother rounded corners, thin borders and rotated edges. "
                    "Auto: 1 sample; with Platform Defaults (Quality) Per Platform, 4 on desktop. A scene's Anti-aliasing (MSAA) replaces it for its documents. "
                    "Devices without MSAA draw them without it.");
            }
            {
                // the renderer's cost and text options (S16)
                const HtmlUiRenderSettings defaults;
                if (settingsui::beginRow("graphics.html_ui_glyph_atlas_mib")) {
                    if (projectBeginSettingsRow("HTML UI Glyph Atlas (MiB)", m_htmlUiRender.glyphAtlasMiB != defaults.glyphAtlasMiB)) {
                        m_htmlUiRender.glyphAtlasMiB = defaults.glyphAtlasMiB;
                    }
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::InputInt("##HtmlUiGlyphAtlas", &m_htmlUiRender.glyphAtlasMiB);
                    if (m_htmlUiRender.glyphAtlasMiB != 0)
                        m_htmlUiRender.glyphAtlasMiB = std::clamp(m_htmlUiRender.glyphAtlasMiB, ProjectSettings::minHtmlUiGlyphAtlasMiB, ProjectSettings::maxHtmlUiGlyphAtlasMiB);
                    endSettingsRow("GPU memory of the HTML UI's glyph atlas: two thirds bitmap glyphs, one third distance-field glyphs. "
                                   "0 is the platform's default (24 MiB on desktop, 12 on Android, iOS and the web). When text needs "
                                   "more, pages not drawn lately are cleared and their glyphs made again.");
                }
                if (settingsui::beginRow("graphics.html_ui_image_cache_mib")) {
                    if (projectBeginSettingsRow("HTML UI Image Cache (MiB)", m_htmlUiRender.imageCacheMiB != defaults.imageCacheMiB)) {
                        m_htmlUiRender.imageCacheMiB = defaults.imageCacheMiB;
                    }
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::InputInt("##HtmlUiImageCache", &m_htmlUiRender.imageCacheMiB);
                    m_htmlUiRender.imageCacheMiB = std::clamp(m_htmlUiRender.imageCacheMiB, -1, ProjectSettings::maxHtmlUiImageCacheMiB);
                    endSettingsRow("GPU memory of HTML UI images kept after no document draws them, so the next scene that shows "
                                   "them neither decodes nor uploads them. -1 is the platform's default (64 MiB on desktop, 32 on "
                                   "Android, iOS and the web); 0 keeps none.");
                }
                if (settingsui::beginRow("graphics.html_ui_sdf_primitives")) {
                    if (projectBeginSettingsRow("HTML UI SDF Primitives", m_htmlUiRender.sdfPrimitives != defaults.sdfPrimitives)) {
                        m_htmlUiRender.sdfPrimitives = defaults.sdfPrimitives;
                    }
                    ImGui::Checkbox("##HtmlUiSdfPrimitives", &m_htmlUiRender.sdfPrimitives);
                    endSettingsRow("Draws solid backgrounds, borders, outlines and box shadows as antialiased shapes in batched draws, "
                                   "without shadow textures or layers. Off draws them as meshes, as before.");
                }
                if (settingsui::beginRow("graphics.html_ui_transform_aware_text")) {
                    if (projectBeginSettingsRow("HTML UI Transform-Aware Text", m_htmlUiRender.transformAwareText != defaults.transformAwareText)) {
                        m_htmlUiRender.transformAwareText = defaults.transformAwareText;
                    }
                    ImGui::Checkbox("##HtmlUiTransformAwareText", &m_htmlUiRender.transformAwareText);
                    endSettingsRow("Rasterizes text at its on-screen size under scale transforms and odd pixel ratios, and draws it "
                                   "from distance fields while that size animates. Off keeps text a bitmap at the document's scale.");
                }
            }
        }

        if (settingsSection("Rendering")) {
            if (settingsui::beginRow("graphics.mobile_pbr_tier")) {
                drawComboSetting("Mobile PBR Tier", "##MobilePbrTier", mobilePbrTierNames, 2, m_mobilePbrTierIndex, findMobilePbrTierIndex(PlatformDefaultValues::defaults(m_project->settings().getPlatformDefaults()).mobilePbrTier),
                    "Android, iOS and HTML5 exports with Reduced leave out iridescence, anisotropy direction maps and clear coat normal maps "
                    "of the built-in Lit's extended lobes (fewer and lighter shader variants). Desktop exports and the editor draw everything.");
            }

            if (settingsui::beginRow("graphics.light_mode")) {
                drawComboSetting("Light Mode", "##LightMode", lightModeNames, lightModeCount, m_lightModeIndex, static_cast<int>(ProjectSettings::defaultLightMode),
                    "How lit meshes find their point and spot lights:\n"
                    "- Tiled lights every point and spot light per pixel from screen tiles (Forward+, up to 32 a tile; a per-frame CPU job "
                    "and one data texture)\n"
                    "- Per Object caps each object's lights at Max Lights Per Object (the rest fold into its ambient)\n"
                    "- Automatic is Tiled on Medium tiers and above, Per Object on Low");
            }

            if (settingsui::beginRow("particles.world_budget")) {
                drawIntSetting("World Particle Budget", "##ParticleWorldBudget", m_particleWorldBudget, 0, 0,
                    "The most particles alive at once in a scene, sub-emitter children included: past it, effects of lower priority "
                    "and smaller on screen emit less. 0 keeps the default: 65,536; with Platform Defaults (Quality) Per Platform 262,144 on desktop and 131,072 on the web.");
            }

            // automatic GPU instancing (S55)
            if (settingsui::beginRow("graphics.gpu_instancing")) {
                const DrawSubmissionSettings defaults;
                if (projectBeginSettingsRow("GPU Instancing", m_drawSubmission.gpuInstancing != defaults.gpuInstancing)) {
                    m_drawSubmission.gpuInstancing = defaults.gpuInstancing;
                }
                ImGui::Checkbox("##GpuInstancing", &m_drawSubmission.gpuInstancing);
                endSettingsRow("Draws opaque Meshes of the same mesh, material and shader as one instanced draw (the image stays "
                               "the same), applies constant uniforms once and sorts each pass's draws by state: fewer draw calls, "
                               "the largest CPU cost on WebGL2 and mobile. A Mesh opts out with Allow GPU Instancing. Off draws "
                               "every Mesh alone.");
            }

            if (settingsui::beginRow("graphics.dynamic_batching")) {
                if (projectBeginSettingsRow("Dynamic Batching", m_dynamicBatching != ProjectSettings::defaultDynamicBatching)) {
                    m_dynamicBatching = ProjectSettings::defaultDynamicBatching;
                }
                ImGui::Checkbox("##DynamicBatching", &m_dynamicBatching);
                endSettingsRow("Consecutive Sprites, small meshes (64 vertices at most) and UI elements that share a material, textures "
                    "and render state draw as one draw call: their vertices are placed on the CPU and drawn together. The image is the same; "
                    "turn it off to compare. The Game view's Stats show Batches and Saved by batching, the Frame Debugger why a draw "
                    "was not batched with the previous one.");
            }

            // 2D sorting (S52 R4): applied at once, each change one undo step of the project
            {
                const SortingSettings current = SortingSettings::current();
                auto applySorting = [this](const SortingSettings& changed) {
                    if (changed == SortingSettings::current()) return;
                    auto* command = new SortingLayersCmd(m_project, changed, "Change Transparency Sort");
                    command->setNoMerge();
                    m_project->getProjectCommandHistory()->addCommand(command);
                };
                if (settingsui::beginRow("graphics.transparency_sort_mode")) {
                    SortingSettings changed = current;
                    if (projectBeginSettingsRow("Transparency Sort Mode", current.mode != TransparencySortMode::DEFAULT))
                        changed.mode = TransparencySortMode::DEFAULT;
                    // Unity's order of the modes
                    static const TransparencySortMode order[] = {TransparencySortMode::DEFAULT, TransparencySortMode::PERSPECTIVE,
                                                                 TransparencySortMode::ORTHOGRAPHIC, TransparencySortMode::CUSTOM_AXIS};
                    const char* modes[] = {"Default", "Perspective", "Orthographic", "Custom Axis"};
                    int mode = 0;
                    for (int m = 0; m < 4; m++) {
                        if (order[m] == current.mode) mode = m;
                    }
                    ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(160.0f), helpMarkerWidth()));
                    if (textfit::combo("##TransparencySortMode", &mode, modes, 4))
                        changed.mode = order[mode];
                    UIProbe::item("graphics.transparency_sort_mode");
                    endSettingsRow("How transparent objects sort, far first. Perspective: by the distance to the camera. Orthographic: by "
                                   "depth along the camera's view. Default: Orthographic for orthographic cameras, else Perspective. "
                                   "Custom Axis: in 2D cameras, renderers of one Sorting Layer and Order in Layer draw along the "
                                   "Transparency Sort Axis, a larger dot(axis, position) first.");
                    applySorting(changed);
                }
                if (settingsui::beginRow("graphics.transparency_sort_axis")) {
                    SortingSettings changed = current;
                    if (projectBeginSettingsRow("Transparency Sort Axis", current.axis != Vector3(0.0f, 1.0f, 0.0f)))
                        changed.axis = Vector3(0.0f, 1.0f, 0.0f);
                    float axis[3] = {current.axis.x, current.axis.y, current.axis.z};
                    ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(220.0f), helpMarkerWidth()));
                    ImGui::InputFloat3("##TransparencySortAxis", axis);
                    if (ImGui::IsItemDeactivatedAfterEdit())
                        changed.axis = Vector3(axis[0], axis[1], axis[2]);
                    endSettingsRow("The Custom Axis. (0, 1, 0): a higher y draws first, so lower sprites cover higher ones (top-down).");
                    applySorting(changed);
                }
            }

            if (settingsui::beginRow("graphics.runtime_shaders")) {
                if (projectBeginSettingsRow("Runtime Shader Compilation", m_runtimeShadersEnabled != ProjectShaders::defaultRuntimeShadersEnabled)) {
                    m_runtimeShadersEnabled = ProjectShaders::defaultRuntimeShadersEnabled;
                }
                ImGui::Checkbox("##RuntimeShaders", &m_runtimeShadersEnabled);
                endSettingsRow("Exported builds compile the shader variants they do not ship precompiled, such as those of meshes and materials "
                    "that scripts build or change, in the background and cache them on disk. When off, the build carries only the "
                    "variants in Build Settings > Shaders and leaves out what draws with any other. Play always compiles.");
            }
        }

        // Screen Transitions (S48 R41): what Lua's Transition and the Game view's Transition button take
        if (settingsSection("Screen Transitions")) {
            const jasperengine::pixelart::TransitionDefaults defaults;
            if (settingsui::beginRow("graphics.screen_transitions.kind")) {
                static const char* const kindNames[] = {"Iris", "Blinds", "Slash", "Pixel Dissolve", "CRT Off", "Burn Away", "Fade"};
                int index = static_cast<int>(m_transitions.kind);
                drawComboSetting("Default Kind", "##TransitionKind", kindNames, 7, index, static_cast<int>(defaults.kind),
                    "The transition Transition.play (and the Game view's Transition button) uses when none is named.");
                m_transitions.kind = static_cast<jasperengine::pixelart::TransitionKind>(index);
            }
            if (settingsui::beginRow("graphics.screen_transitions.duration")) {
                if (projectBeginSettingsRow("Duration", m_transitions.duration != defaults.duration))
                    m_transitions.duration = defaults.duration;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragFloat("##TransitionDuration", &m_transitions.duration, 0.01f, 0.0f, 30.0f, "%.2f s");
                endSettingsRow("Seconds of a whole transition: cover (45 %), hold (10 %) and reveal (45 %).");
            }
            if (settingsui::beginRow("graphics.screen_transitions.color")) {
                if (projectBeginSettingsRow("Colour", m_transitions.color != defaults.color))
                    m_transitions.color = defaults.color;
                // the Color window; undoable with the other transition settings (TransitionSettingsCmd)
                ui::ColorFieldOptions colorOptions;
                colorOptions.alpha = false;
                colorOptions.linearStorage = false;   // the ink is sRGB as picked
                colorOptions.label = "Transition Colour";
                colorOptions.width = ImGui::GetContentRegionAvail().x - helpMarkerWidth();
                Vector4 ink = m_transitions.color;
                const ui::EditPhase phase = ui::colorField("##TransitionColor", ink, colorOptions);
                if (phase == ui::EditPhase::Changing || phase == ui::EditPhase::Cancelled || phase == ui::EditPhase::Applied)
                    m_transitions.color = Vector4(ink.x, ink.y, ink.z, m_transitions.color.w);
                endSettingsRow("The ink the screen is covered in (sRGB, as picked).");
            }
            if (settingsui::beginRow("graphics.screen_transitions.ramp")) {
                if (projectBeginSettingsRow("Ramp", m_transitions.ramp != defaults.ramp)) {
                    m_transitions.ramp = defaults.ramp;
                    m_transitionRampBuffer[0] = 0;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::InputTextWithHint("##TransitionRamp", "built-in ember ramp", m_transitionRampBuffer, sizeof(m_transitionRampBuffer)))
                    m_transitions.ramp = m_transitionRampBuffer;
                endSettingsRow("The rims' colours: a palette ramp, \"<palette>.palette#ramp:<name>\" (empty: the built-in ember ramp).");
            }
            if (settingsui::beginRow("graphics.screen_transitions.rim")) {
                if (projectBeginSettingsRow("Rim", m_transitions.rim != defaults.rim))
                    m_transitions.rim = defaults.rim;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::SliderInt("##TransitionRim", &m_transitions.rim, 0, 8, "%d art px");
                endSettingsRow("The rim band's width in art pixels, the same along the whole edge.");
            }
            if (settingsui::beginRow("graphics.screen_transitions.pixel_size")) {
                if (projectBeginSettingsRow("Pixel Size", m_transitions.pixelSize != defaults.pixelSize))
                    m_transitions.pixelSize = defaults.pixelSize;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##TransitionPixelSize", &m_transitions.pixelSize, 0.1f, 0, 64, m_transitions.pixelSize == 0 ? "Pixel Perfect Camera grid" : "%d px");
                endSettingsRow("Screen pixels per art pixel; 0 follows the Pixel Perfect Camera's grid (1 without one).");
            }
            if (settingsui::beginRow("graphics.screen_transitions.cover_ui")) {
                if (projectBeginSettingsRow("Cover UI", m_transitions.coverUI != defaults.coverUI))
                    m_transitions.coverUI = defaults.coverUI;
                ImGui::Checkbox("##TransitionCoverUI", &m_transitions.coverUI);
                endSettingsRow("On: transitions cover every scene, the HUD and the loading scene too. Off: they draw right after the "
                               "main scene, under its layer scenes (a HUD-driven loader stays visible).");
            }
        }

        // the runtime decals' pool (Decals.spawn, docs/specs/scene-rendering-controls.md R36, R46)
        if (settingsSection("Decals")) {
            if (settingsui::beginRow("decals.max_decals")) {
                if (projectBeginSettingsRow("Max Decals", m_maxDecals != (int)ProjectSettings::defaultMaxDecals))
                    m_maxDecals = (int)ProjectSettings::defaultMaxDecals;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##MaxDecals", &m_maxDecals, 1.0f, (int)ProjectSettings::minMaxDecals, (int)ProjectSettings::maxMaxDecals);
                m_maxDecals = std::clamp(m_maxDecals, (int)ProjectSettings::minMaxDecals, (int)ProjectSettings::maxMaxDecals);
                endSettingsRow("The most runtime decals (Decals.spawn) alive at once in a scene, 1 to 4096: a spawn into a full pool "
                               "recycles the oldest one that is not permanent. A Device Tier's Max Decals caps it.");
            }
        }

        // the thresholds of the particle checks (Particle Effect window, preview_particle_effect)
        if (settingsSection("Particle Checks", 0)) {
            const ParticleQaSettings defaults;
            for (const ParticleQaField& field : particleQaFields()) {
                if (!settingsui::beginRow(field.key)) continue;
                const bool changed = field.real ? m_particleQa.*field.real != defaults.*field.real : m_particleQa.*field.whole != defaults.*field.whole;
                if (projectBeginSettingsRow(field.label, changed)) {
                    if (field.real) m_particleQa.*field.real = defaults.*field.real;
                    else m_particleQa.*field.whole = defaults.*field.whole;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::PushID(field.key);
                if (field.real) {
                    ImGui::DragFloat("##value", &(m_particleQa.*field.real), 0.1f, (float)field.minimum, (float)field.maximum);
                    m_particleQa.*field.real = std::clamp(m_particleQa.*field.real, (float)field.minimum, (float)field.maximum);
                } else {
                    ImGui::DragInt("##value", &(m_particleQa.*field.whole), 1.0f, (int)field.minimum, (int)field.maximum);
                    m_particleQa.*field.whole = std::clamp(m_particleQa.*field.whole, (int)field.minimum, (int)field.maximum);
                }
                ImGui::PopID();
                endSettingsRow((std::string(field.help) + " Changing these does not fix an effect; checks report changed thresholds.").c_str());
            }
        }

        // the thresholds of the material checks (preview_procedural_material, check --materials)
        if (settingsSection("Material Checks", 0)) {
            const procmat::ProcMatQaSettings defaults;
            for (const procmat::ProcMatQaField& field : procmat::procMatQaFields()) {
                if (!settingsui::beginRow(field.key)) continue;
                const bool changed = field.real ? m_procMatQa.*field.real != defaults.*field.real : m_procMatQa.*field.whole != defaults.*field.whole;
                if (projectBeginSettingsRow(field.label, changed)) {
                    if (field.real) m_procMatQa.*field.real = defaults.*field.real;
                    else m_procMatQa.*field.whole = defaults.*field.whole;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::PushID(field.key);
                if (field.real) {
                    // (the Validate Albedo range is in sRGB steps of 0 to 255)
                    ImGui::DragFloat("##value", &(m_procMatQa.*field.real), field.maximum >= 255 ? 1.0f : 0.01f, (float)field.minimum, (float)field.maximum);
                    m_procMatQa.*field.real = std::clamp(m_procMatQa.*field.real, (float)field.minimum, (float)field.maximum);
                } else {
                    ImGui::DragInt("##value", &(m_procMatQa.*field.whole), 1.0f, (int)field.minimum, (int)field.maximum);
                    m_procMatQa.*field.whole = std::clamp(m_procMatQa.*field.whole, (int)field.minimum, (int)field.maximum);
                }
                ImGui::PopID();
                endSettingsRow((std::string(field.help) + " Changing these does not fix a material; checks report changed thresholds.").c_str());
            }
        }

        // what a game's Visual Effects start with (VFX R35): an accessibility setting players see the effect of
        if (settingsSection("Visual Effects")) {
            if (settingsui::beginRow("vfx.reduce_flashing")) {
                if (projectBeginSettingsRow("Reduce Flashing", m_vfxReduceFlashing != ProjectSettings::defaultVfxReduceFlashing)) {
                    m_vfxReduceFlashing = ProjectSettings::defaultVfxReduceFlashing;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::SliderFloat("##VfxReduceFlashing", &m_vfxReduceFlashing, 0.0f, 1.0f, "%.2f");
                m_vfxReduceFlashing = std::clamp(m_vfxReduceFlashing, 0.0f, 1.0f);
                endSettingsRow("Scales every Flash and Impact Frame of the Visual Effects in Play and in builds: 0 removes them, 1 plays them as "
                               "authored. A script's VisualEffect.reduceFlashing overrides it at run time.");
            }
        }

        // the thresholds of the Visual Effect checks (preview_vfx, the Designer's and the Inspector's Checks, check --vfx)
        if (settingsSection("Visual Effect Checks", 0)) {
            const vfxedit::VfxQaSettings defaults;
            for (const vfxedit::VfxQaField& field : vfxedit::vfxQaFields()) {
                if (!settingsui::beginRow(field.key)) continue;
                const bool changed = field.real ? m_vfxQa.*field.real != defaults.*field.real : m_vfxQa.*field.whole != defaults.*field.whole;
                if (projectBeginSettingsRow(field.label, changed)) {
                    if (field.real) m_vfxQa.*field.real = defaults.*field.real;
                    else m_vfxQa.*field.whole = defaults.*field.whole;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::PushID(field.key);
                if (field.real) {
                    ImGui::DragFloat("##value", &(m_vfxQa.*field.real), 0.01f, (float)field.minimum, (float)field.maximum);
                    m_vfxQa.*field.real = std::clamp(m_vfxQa.*field.real, (float)field.minimum, (float)field.maximum);
                } else {
                    ImGui::DragInt("##value", &(m_vfxQa.*field.whole), 1.0f, (int)field.minimum, (int)field.maximum);
                    m_vfxQa.*field.whole = std::clamp(m_vfxQa.*field.whole, (int)field.minimum, (int)field.maximum);
                }
                ImGui::PopID();
                endSettingsRow((std::string(field.help) + " Changing these does not fix an effect; checks report changed thresholds.").c_str());
            }
        }

        // Shadows: the quality tier a scene of Quality Auto renders with, per platform
        if (settingsSection("Shadows")) {
            static const char* const tierNames[] = {"Low", "Medium", "High", "Ultra"};
            static const char* const platformLabels[] = {"macOS", "iOS", "Web", "Android", "Linux", "Windows"};
            static const int platformOrder[] = {5, 4, 0, 2, 3, 1};   // Windows, Linux, macOS, Web, Android, iOS
            for (int platform : platformOrder) {
                const std::string key = std::string("graphics.shadow_tier.") + ProjectSettings::getShadowTierPlatformName(platform);
                if (!settingsui::beginRow(key.c_str())) continue;
                const std::string label = std::string(platformLabels[platform]) + " Shadow Tier";
                const std::string id = std::string("##ShadowTier") + platformLabels[platform];
                drawComboSetting(label.c_str(), id.c_str(), tierNames, 4, m_shadowTiers[platform],
                    static_cast<int>(ShadowTiers::defaultTier(platform)),
                    "The shadow quality tier of this platform's builds (and of the editor running on it) for scenes whose shadow "
                    "Quality is Auto: cascades, resolution, distance, filter and the memory budget (docs/rendering/shadows.md). "
                    "Ultra adds PCSS contact hardening: two to three times the High filter's shadow lookups per pixel, heavy for phones "
                    "and the web (where a variant with every texture slot used keeps the High filter).");
            }
            for (int platform : platformOrder) {
                const std::string key = std::string("graphics.shadow_memory.") + ProjectSettings::getShadowTierPlatformName(platform);
                if (!settingsui::beginRow(key.c_str())) continue;
                const std::string label = std::string(platformLabels[platform]) + " Shadow Memory (MiB)";
                const std::string id = std::string("##ShadowMemory") + platformLabels[platform];
                drawIntSetting(label.c_str(), id.c_str(), m_shadowMemoryMiB[platform], 0, 0,
                    "The graphics memory the shadow maps of this platform's builds may take. 0 takes the shadow tier's: Low 16, "
                    "Medium 48, High 192, Ultra 576. When a scene's lights need more, the least important ones get smaller maps "
                    "(blockier shadows), then none: the scene's Shadows settings in the Inspector name the platforms where that happens.");
                m_shadowMemoryMiB[platform] = std::min(m_shadowMemoryMiB[platform], ShadowTiers::MAX_MEMORY_MIB);
            }
        }

        drawShaderCreationSettings();
        drawTerrainQualitySettings();

        drawUploadBudgetSettings();

        if (settingsui::sectionVisible("Shader Globals")) {
            // a table of its own, as wide as the page
            ImGui::EndTable();
            if (settingsFoldout("Shader Globals", ImGuiTreeNodeFlags_DefaultOpen)) drawShaderGlobals();
            beginSettingsTable("##AfterShaderGlobals");
        }
    });
}

// "mainThreadBudgetMs" -> "main_thread_budget_ms": the field's settings key
static std::string shaderCreationKey(const char* name) {
    std::string out;
    for (const char* c = name; *c; c++) {
        if (std::isupper(static_cast<unsigned char>(*c))) {
            if (!out.empty()) out += '_';
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
        } else {
            out += *c;
        }
    }
    return out;
}

// Graphics > Shader Creation and Shader Warm-up (spec S32): the rows of the reflection table
// (labels, tooltips and the budget's range are its), and the warm-up list's count with Clear
void ProjectSettingsWindow::drawShaderCreationSettings() {
    const ShaderCreationProjectSettings defaults;
    for (const char* section : {"Shader Creation", "Shader Warm-up"}) {
        if (!settingsSection(section)) continue;
        for (const reflect::FieldDesc& field : reflect::shaderCreationStruct().fields) {
            const std::string key = std::string("shader_creation.") + shaderCreationKey(field.name);
            const SettingRow* row = SettingsRegistry::get().find(key);
            if (!row || row->section != section || !settingsui::beginRow(key.c_str())) continue;
            void* value = field.ref(&m_shaderCreation);
            const void* base = field.ref(const_cast<ShaderCreationProjectSettings*>(&defaults));
            const std::string id = std::string("##") + field.name;
            if (field.kind == reflect::Kind::Bool) {
                bool& b = *static_cast<bool*>(value);
                if (projectBeginSettingsRow(field.label, b != *static_cast<const bool*>(base))) b = *static_cast<const bool*>(base);
                ImGui::Checkbox(id.c_str(), &b);
                // the editor's own cache directory (a game's: ShaderPool.clearShaderCache)
                if (std::string(field.name) == "cacheCompiledShaders") {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Clear##CompiledShaderCache")) {
                        const CommandDef* clear = CommandCatalog::editor().find("assets.clearCompiledShaderCache");
                        if (clear && clear->run) clear->run(CommandArgs{});
                    }
                }
            } else {
                float& f = *static_cast<float*>(value);
                if (projectBeginSettingsRow(field.label, f != *static_cast<const float*>(base))) f = *static_cast<const float*>(base);
                ImGui::SliderFloat(id.c_str(), &f, field.min, field.max, field.format ? field.format : "%.1f");
                f = std::clamp(f, field.min, field.max);
            }
            endSettingsRow(field.tooltip ? field.tooltip : "");
        }
        if (std::string(section) == "Shader Warm-up" && settingsui::beginRow("shader_creation.warmup_entries")) {
            const SettingRow* row = SettingsRegistry::get().find("shader_creation.warmup_entries");
            SettingsContext ctx;
            ctx.projectPtr = m_project;
            const mcp::Json counts = row && row->get ? row->get(ctx) : mcp::Json();
            projectBeginSettingsRow("Warm-up List");
            ImGui::Text("%d shaders, %d pipelines", counts.value("shaders", 0), counts.value("pipelines", 0));
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##ShaderWarmup")) {
                const CommandDef* clear = CommandCatalog::editor().find("assets.clearShaderWarmup");
                if (clear && clear->run) clear->run(CommandArgs{});
            }
            endSettingsRow(row ? row->tooltip.c_str() : "");
        }
    }
}

void ProjectSettingsWindow::drawQualitySettings() {
    projectDrawSettingsPanel("##QualitySettingsPanel", [this]() {
        if (settingsui::beginRow("quality.vsync")) {
            if (projectBeginSettingsRow("VSync", m_vsyncEnabled != ProjectSettings::defaultVSyncEnabled)) {
                m_vsyncEnabled = ProjectSettings::defaultVSyncEnabled;
            }
            ImGui::Checkbox("##VSync", &m_vsyncEnabled);
            endSettingsRow("Synchronize Play mode and supported desktop builds to the display refresh rate. "
                "The editor window follows Preferences > General > Editor VSync. "
                "macOS Metal exports remain synchronized.");
        }

        // applied at once, one undo step of the project: it moves the values of the rows below
        if (settingsui::beginRow("quality.platform_defaults")) {
            static const char* const modes[] = {"Per Platform", "Equal"};
            const int current = static_cast<int>(m_project->settings().getPlatformDefaults());
            int selected = current;
            drawComboSetting("Platform Defaults", "##PlatformDefaults", modes, 2, selected, static_cast<int>(PlatformDefaultsMode::EQUAL),
                "What a quality setting nobody set is worth. Equal: the same value on every platform, chosen with phones in mind, so the game "
                "looks on a phone as it does here. It asks more of phones and browsers than Per Platform (three shadow cascades instead of "
                "two on a phone, every material effect) and less of computers. Per Platform: phones and the web draw less, as in projects from before this setting. "
                "A value you set yourself stays in both. Memory limits stay per platform: Window > General > Device Preview lists them. No phone was measured: try the game on the weakest one it has to run on.");
            if (selected != current) {
                auto* command = new PlatformDefaultsCmd(m_project, static_cast<PlatformDefaultsMode>(selected));
                command->setNoMerge();
                m_project->getProjectCommandHistory()->addCommand(command);
                syncPlatformDefaults();
            }
        }

        settingsui::platformTabs(m_deviceTierGroup);
        const PlatformDefaultValues unset = PlatformDefaultValues::defaults(m_project->settings().getPlatformDefaults());
        // the tiers of volumetric fog and clouds (docs/mcp/guide/atmosphere.md)
        static const char* const qualityNames[] = {"Off", "Low", "Medium", "High"};
        static const char* const rows[3] = {"Atmosphere Quality (Desktop)", "Atmosphere Quality (Mobile)", "Atmosphere Quality (Web)"};
        static const char* const ids[3] = {"##AtmosphereDesktop", "##AtmosphereMobile", "##AtmosphereWeb"};
        static const char* const tooltips[3] = {
            ("Volumetric fog and volumetric clouds on Windows, macOS and Linux (and the editor's views). Off: neither; "
             "Low, Medium, High: their resolution, steps, light and volume counts. Height fog and the sky fill are never tiered."),
            "Volumetric fog and volumetric clouds on Android and iOS.",
            "Volumetric fog and volumetric clouds in HTML5 builds."};
        static const char* const keys[3] = {"quality.atmosphere_quality_desktop", "quality.atmosphere_quality_mobile", "quality.atmosphere_quality_web"};
        for (int i = 0; i < 3; i++) {
            if (!settingsui::beginRow(keys[i])) continue;
            drawComboSetting(rows[i], ids[i], qualityNames, 4, m_atmosphereQuality[i], (int)unset.atmosphereQuality[i], tooltips[i]);
        }

        // what foliage scales and caps (docs/mcp/guide/terrain.md); never written to a Terrain
        static const char* const foliageNames[] = {"Low", "Medium", "High"};
        static const char* const qualityRows[3] = {"Foliage Quality (Desktop)", "Foliage Quality (Mobile)", "Foliage Quality (Web)"};
        static const char* const qualityIds[3] = {"##FoliageDesktop", "##FoliageMobile", "##FoliageWeb"};
        static const char* const qualityKeys[3] = {"quality.foliage_quality_desktop", "quality.foliage_quality_mobile", "quality.foliage_quality_web"};
        const char* const qualityTooltip = "Detail density and fade scales, caps on visible details, trees and draws, detail shadows and impostor blending, per platform group.";
        for (int i = 0; i < 3; i++) {
            if (!settingsui::beginRow(qualityKeys[i])) continue;
            drawComboSetting(qualityRows[i], qualityIds[i], foliageNames, 3, m_foliageQuality[i], (int)unset.foliageQuality[i], qualityTooltip);
        }
        // the scale of every terrain foliage layer's draw distances (Unity's
        // QualitySettings.terrainDetailDistanceFactor; docs/rendering/instancing.md)
        static const char* const foliageRows[3] = {"Foliage Distance (Desktop)", "Foliage Distance (Mobile)", "Foliage Distance (Web)"};
        static const char* const foliageIds[3] = {"##FoliageDistanceDesktop", "##FoliageDistanceMobile", "##FoliageDistanceWeb"};
        static const char* const foliageKeys[3] = {"quality.foliage_distance_desktop", "quality.foliage_distance_mobile", "quality.foliage_distance_web"};
        static const char* const foliageTooltip =
            "Multiplies the Draw Distance and Min Draw Distance of every terrain foliage layer, and Tree Distance and Billboard Start, on this platform group; "
            "0 draws no foliage. Lower it for phones and the web. A script can change it at runtime: Engine.foliageDistanceScale.";
        for (int i = 0; i < 3; i++) {
            if (!settingsui::beginRow(foliageKeys[i])) continue;
            if (projectBeginSettingsRow(foliageRows[i], m_foliageDistanceScale[i] != ProjectSettings::defaultFoliageDistanceScale[i]))
                m_foliageDistanceScale[i] = ProjectSettings::defaultFoliageDistanceScale[i];
            ImGui::SetNextItemWidth(-helpMarkerWidth());
            ImGui::DragFloat(foliageIds[i], &m_foliageDistanceScale[i], 0.01f, 0.0f, 10.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            endSettingsRow(foliageTooltip);
        }
        // the render budgets check_render_budgets holds a scene to (S53 R25): 0 is no limit
        for (size_t f = 0; f < kModelFamilyCount; f++) {
            RenderBudget& budget = m_modelSettings.renderBudgets[f];
            const std::string family = modelFamilyLabel((ModelFamily)f);
            const std::string key = std::string("quality.render_budgets.") + modelFamilyName((ModelFamily)f);
            if (settingsui::beginRow((key + ".triangles").c_str())) {
                if (projectBeginSettingsRow(("Triangle Budget (" + family + ")").c_str(), budget.triangles != 0)) budget.triangles = 0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputScalar(("##BudgetTriangles" + family).c_str(), ImGuiDataType_S64, &budget.triangles);
                budget.triangles = std::max<long long>(0, budget.triangles);
                endSettingsRow("Triangles a scene may draw at LOD 0 with every object in view; 0 is no limit (check_render_budgets).");
            }
            if (settingsui::beginRow((key + ".draw_calls").c_str())) {
                if (projectBeginSettingsRow(("Draw Call Budget (" + family + ")").c_str(), budget.drawCalls != 0)) budget.drawCalls = 0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputScalar(("##BudgetDraws" + family).c_str(), ImGuiDataType_S64, &budget.drawCalls);
                budget.drawCalls = std::max<long long>(0, budget.drawCalls);
                endSettingsRow("Draw calls (one per submesh) a scene may make; 0 is no limit.");
            }
            if (settingsui::beginRow((key + ".mesh_memory_mb").c_str())) {
                if (projectBeginSettingsRow(("Mesh Memory Budget MB (" + family + ")").c_str(), budget.meshMemoryMB != 0.0)) budget.meshMemoryMB = 0.0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputDouble(("##BudgetMemory" + family).c_str(), &budget.meshMemoryMB, 1.0, 16.0, "%.1f");
                budget.meshMemoryMB = std::max(0.0, budget.meshMemoryMB);
                endSettingsRow("MB of vertex and index data the scene's cooked models hold on the GPU; 0 is no limit.");
            }
            if (settingsui::beginRow((key + ".download_mb").c_str())) {
                if (projectBeginSettingsRow(("Download Budget MB (" + family + ")").c_str(), budget.downloadMB != 0.0)) budget.downloadMB = 0.0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputDouble(("##BudgetDownload" + family).c_str(), &budget.downloadMB, 1.0, 16.0, "%.1f");
                budget.downloadMB = std::max(0.0, budget.downloadMB);
                endSettingsRow("MB of cooked model files the scene downloads; 0 is no limit.");
            }
        }
        drawDeviceTierSettings();
        if (settingsSection("Shader Cost")) {
            if (settingsui::beginRow("quality.shader_cost.gpus")) {
                projectBeginSettingsRow("Target GPUs");
                drawShaderCostGpus(m_project);
                endSettingsRow("The phone GPUs shader costs are measured for, with Arm's Mali Offline Compiler (Preferences > External Tools). "
                               "The defaults were chosen by counting phone models: with your players' devices from Play Console, use those. "
                               "Max Shader and Max Frame are limits in cycles per pixel, checked by check_render_budgets, by "
                               "check --shader-cost and by builds.");
            }
            if (settingsui::beginRow("quality.shader_cost.build_action")) {
                const shadercost::BudgetAction stored = m_project->settings().getShaderCostBuildAction();
                int action = static_cast<int>(stored);
                if (projectBeginSettingsRow("When Over Budget", stored != shadercost::BudgetAction::Off))
                    applySizeBudgetValue(m_project, "quality.shader_cost.build_action", "off", "Reset When Over Budget");
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::Combo("##ShaderCostAction", &action, "Off\0Warn\0Fail Build\0"))
                    applySizeBudgetValue(m_project, "quality.shader_cost.build_action", shadercost::budgetActionName(static_cast<shadercost::BudgetAction>(action)),
                                         "Set When Over Budget");
                UIProbe::item("quality.shader_cost.build_action");
                endSettingsRow("What an Android or web build does with the limits of the Target GPUs. Off: nothing is measured. Warn: the build "
                               "finishes with W-SHADER-BUDGET. Fail Build: it stops before its long steps. Limits that cannot be checked, "
                               "without the Mali Offline Compiler for one, count as over.");
            }
        }
    });
}

void ProjectSettingsWindow::drawMeshSettings() {
    projectDrawSettingsPanel("##MeshSettingsPanel", [this]() {
        ModelProjectSettings& m = m_modelSettings;
        // each platform's defaults for every model that does not set a value of its own
        settingsui::platformTabs(m_deviceTierGroup);
        for (size_t f = 0; f < kModelFamilyCount; f++) {
            ModelSettingValues& d = m.defaults[f];
            const ModelFamily family = (ModelFamily)f;
            const std::string label = modelFamilyLabel(family);
            const std::string key = std::string("mesh.defaults.") + modelFamilyName(family) + ".";
            // a combo whose first item is the built-in default (no value stored)
            auto optionCombo = [&](const char* row, const char* snake, const std::vector<std::string>& names, int current, const char* tooltip) {
                if (!settingsui::beginRow((key + snake).c_str())) return current;
                std::vector<const char*> labels;
                for (const std::string& name : names) labels.push_back(name.c_str());
                int index = current + 1;
                const std::string rowLabel = std::string(row) + " (" + label + ")";
                drawComboSetting(rowLabel.c_str(), ("##Mesh" + label + snake).c_str(), labels.data(), (int)labels.size(), index, 0, tooltip);
                return index - 1;
            };
            {
                std::vector<std::string> names = {"Built-in (Everything)"};
                for (OptimizeMesh o : {OptimizeMesh::Everything, OptimizeMesh::PolygonOrder, OptimizeMesh::VertexOrder, OptimizeMesh::Nothing}) names.push_back(optimizeMeshLabel(o));
                const int value = optionCombo("Optimize Mesh", "optimize_mesh", names, d.optimizeMesh ? (int)*d.optimizeMesh : -1,
                                              "The vertex cache, overdraw and fetch orders and the welding of exact duplicates.");
                d.optimizeMesh = value < 0 ? std::optional<OptimizeMesh>() : std::optional<OptimizeMesh>((OptimizeMesh)value);
            }
            {
                std::vector<std::string> names = {"Built-in (Lossless)"};
                for (MeshCompression c : {MeshCompression::Off, MeshCompression::Lossless, MeshCompression::Low, MeshCompression::Medium, MeshCompression::High})
                    names.push_back(meshCompressionLabel(c));
                const int value = optionCombo("Mesh Compression", "mesh_compression", names, d.meshCompression ? (int)*d.meshCompression : -1,
                                              "Lossless stores the same values in less space; Low, Medium and High store fewer bits (smaller, a little error).");
                d.meshCompression = value < 0 ? std::optional<MeshCompression>() : std::optional<MeshCompression>((MeshCompression)value);
            }
            {
                const std::vector<std::string> names = {"Built-in (Automatic)", "Automatic", "On", "Off"};
                const int value = optionCombo("Generate LODs", "generate_lods", names, d.generateLods ? (int)*d.generateLods : -1,
                                              "Automatic bakes the levels the runtime would build; On bakes LOD Count levels of Reduction; Off bakes none.");
                d.generateLods = value < 0 ? std::optional<GenerateLods>() : std::optional<GenerateLods>((GenerateLods)value);
            }
            {
                const std::vector<std::string> names = {"Built-in (3)", "1", "2", "3"};
                const int value = optionCombo("LOD Count", "lod_count", names, d.lodCount ? *d.lodCount - 1 : -1, "Levels after LOD 0 when Generate LODs is On.");
                d.lodCount = value < 0 ? std::optional<int>() : std::optional<int>(value + 1);
            }
            {
                std::vector<std::string> names = {"Built-in (Balanced)"};
                for (LodReduction r : {LodReduction::PreserveDetail, LodReduction::Balanced, LodReduction::Smallest}) names.push_back(lodReductionLabel(r));
                const int value = optionCombo("Reduction", "lod_reduction", names, d.lodReduction ? (int)*d.lodReduction : -1,
                                              "How much each level keeps: Preserve Detail 60%, Balanced 50%, Smallest 35%.");
                d.lodReduction = value < 0 ? std::optional<LodReduction>() : std::optional<LodReduction>((LodReduction)value);
            }
            {
                std::vector<std::string> names = {"Built-in (Auto)"};
                for (IndexFormat i : {IndexFormat::Auto, IndexFormat::Bits16, IndexFormat::Bits32}) names.push_back(indexFormatLabel(i));
                const int value = optionCombo("Index Format", "index_format", names, d.indexFormat ? (int)*d.indexFormat : -1,
                                              "Auto takes 16 bits when a mesh's vertices fit.");
                d.indexFormat = value < 0 ? std::optional<IndexFormat>() : std::optional<IndexFormat>((IndexFormat)value);
            }
            {
                const std::vector<std::string> names = {"Built-in (Automatic)", "Automatic", "On"};
                const int value = optionCombo("Read/Write", "read_write", names, d.readWrite ? (int)*d.readWrite : -1,
                                              "Automatic keeps the CPU copy only when something at runtime reads it (colliders, navigation, scripts...).");
                d.readWrite = value < 0 ? std::optional<ModelReadWrite>() : std::optional<ModelReadWrite>((ModelReadWrite)value);
            }
            {
                const std::vector<std::string> names = {"Built-in (On)", "Off", "On"};
                const int value = optionCombo("Weld Vertices", "weld_vertices", names, d.weldVertices ? (*d.weldVertices ? 1 : 0) : -1,
                                              "Merges exact duplicate vertices (Optimize Mesh Everything).");
                d.weldVertices = value < 0 ? std::optional<bool>() : std::optional<bool>(value == 1);
            }
            {
                const std::vector<std::string> names = {"Built-in (Import)", "Import", "Calculate", "None"};
                const int value = optionCombo("Normals", "normals", names, d.normals ? (int)*d.normals : -1,
                                              "Calculate makes normals that crease at the Smoothing Angle; None writes none (faces shade flat).");
                d.normals = value < 0 ? std::optional<ModelNormals>() : std::optional<ModelNormals>((ModelNormals)value);
            }
            if (settingsui::beginRow((key + "smoothing_angle").c_str())) {
                if (projectBeginSettingsRow(("Smoothing Angle (" + label + ")").c_str(), d.smoothingAngle.has_value(), "Use the built-in value")) d.smoothingAngle.reset();
                float angle = d.smoothingAngle.value_or(60.0f);
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::SliderFloat(("##Mesh" + label + "smoothing_angle").c_str(), &angle, 0.0f, 180.0f, d.smoothingAngle ? "%.0f\xC2\xB0" : "Built-in (%.0f\xC2\xB0)"))
                    d.smoothingAngle = angle;
                endSettingsRow("Calculated normals crease where two faces meet at more than this.");
            }
            {
                std::vector<std::string> names = {"Built-in (Area And Angle)"};
                for (NormalsWeighting w : {NormalsWeighting::AreaAndAngle, NormalsWeighting::Area}) names.push_back(normalsWeightingLabel(w));
                const int value = optionCombo("Normals Weighting", "normals_weighting", names, d.normalsWeighting ? (int)*d.normalsWeighting : -1,
                                              "How Calculate weighs the faces at a corner: by their area and their angle there, or by area.");
                d.normalsWeighting = value < 0 ? std::optional<NormalsWeighting>() : std::optional<NormalsWeighting>((NormalsWeighting)value);
            }
            {
                std::vector<std::string> names = {"Built-in (Import)"};
                for (ModelTangents t : {ModelTangents::Import, ModelTangents::Calculate, ModelTangents::None}) names.push_back(modelTangentsLabel(t));
                const int value = optionCombo("Tangents", "tangents", names, d.tangents ? (int)*d.tangents : -1,
                                              "Calculate Mikktspace makes tangents from the normals and the first UV set; None writes none.");
                d.tangents = value < 0 ? std::optional<ModelTangents>() : std::optional<ModelTangents>((ModelTangents)value);
            }
            {
                const std::vector<std::string> names = {"Built-in (Off)", "Off", "On"};
                const int value = optionCombo("Ship Source Files", "ship_source", names, d.shipSource ? (*d.shipSource ? 1 : 0) : -1,
                                              "Exports keep the source model next to its cook (code that reads the file itself).");
                d.shipSource = value < 0 ? std::optional<bool>() : std::optional<bool>(value == 1);
            }
        }
        if (settingsui::beginRow("mesh.preserve_hierarchy_for_new_models")) {
            const ModelProjectSettings defaults;
            if (projectBeginSettingsRow("Preserve Hierarchy for New Models", m.preserveHierarchyForNewModels != defaults.preserveHierarchyForNewModels))
                m.preserveHierarchyForNewModels = defaults.preserveHierarchyForNewModels;
            ImGui::Checkbox("##MeshPreserveHierarchy", &m.preserveHierarchyForNewModels);
            endSettingsRow("A Model made in the editor starts with Preserve Hierarchy on: every node of its file gets a GameObject, "
                           "and a lone mesh is never merged into the Model's own. New projects start with it on; models already "
                           "placed keep theirs.");
        }
        if (settingsui::beginRow("mesh.collapse_single_root")) {
            const ModelProjectSettings defaults;
            if (projectBeginSettingsRow("Collapse Single Root", m.collapseSingleRoot != defaults.collapseSingleRoot))
                m.collapseSingleRoot = defaults.collapseSingleRoot;
            ImGui::Checkbox("##MeshCollapseSingleRoot", &m.collapseSingleRoot);
            endSettingsRow("FBX models that do not set their own (Model Importer > Scene). Unity's Preserve Hierarchy off: a file "
                           "with one top node imports it as the model's own GameObject, so the model's Transform replaces the "
                           "node's. New projects start with it on. A change reimports those FBX.");
        }
        if (settingsui::beginRow("mesh.generate_lightmap_uvs")) {
            const ModelProjectSettings defaults;
            if (projectBeginSettingsRow("Generate Lightmap UVs", m.generateLightmapUVs != defaults.generateLightmapUVs))
                m.generateLightmapUVs = defaults.generateLightmapUVs;
            ImGui::Checkbox("##MeshGenerateLightmapUvs", &m.generateLightmapUVs);
            endSettingsRow("Models that do not set their own (Model Importer > Meshes): the cook unwraps each mesh into its "
                           "second UV set, which baked lighting reads. A model whose material samples the second UV set "
                           "refuses it.");
        }
        if (settingsui::beginRow("mesh.fbx_submesh_order")) {
            static const char* const orderLabels[] = {"Material Slots", "Used Materials"};
            int value = (int)m.fbxSubmeshOrder;
            drawComboSetting("FBX Submesh Order", "##MeshFbxSubmeshOrder", orderLabels, 2, value, 0,
                             "Material Slots: an FBX mesh's submesh i is its node's material slot i, as in Unity. Used Materials: "
                             "the used slots in order, so an empty slot moves the next ones up (projects made before Material Slots "
                             "keep it, so their per-submesh materials stay where they are). A change reimports every FBX.");
            m.fbxSubmeshOrder = (FbxSubmeshOrder)value;
        }
        if (settingsui::beginRow("mesh.material_creation_mode")) {
            static const char* const materialLabels[] = {"Import", "None"};
            int value = (int)m.materialCreationMode;
            drawComboSetting("Material Creation Mode", "##MeshMaterialCreation", materialLabels, 2, value, 0,
                             "FBX models that do not set their own (Model Importer > Materials). Import makes the FBX's materials and looks "
                             "for their textures. None makes no material, so nothing is looked for or warned about.");
            m.materialCreationMode = (MaterialCreationMode)value;
        }
        if (settingsui::beginRow("mesh.keep_cpu_data_for_scripts")) {
            static const char* const scriptLabels[] = {"Automatic", "Keep", "Release"};
            int value = (int)m.scriptMeshData;
            drawComboSetting("Keep CPU Data for Scripts", "##MeshScripts", scriptLabels, 3, value, 0,
                             "Automatic: models keep their CPU mesh data when a script calls a mesh-reading API (createMeshCollider, "
                             "createConvexHullCollider, a navigation bake). Keep: always. Release: scripts never count.");
            m.scriptMeshData = (ScriptMeshData)value;
        }
        if (settingsui::beginRow("mesh.cache_size_mb")) {
            const ModelProjectSettings defaults;
            if (projectBeginSettingsRow("Cache Size", m.cacheSizeMB != defaults.cacheSizeMB)) m.cacheSizeMB = defaults.cacheSizeMB;
            ImGui::SetNextItemWidth(-helpMarkerWidth());
            ImGui::InputInt("##MeshCacheSize", &m.cacheSizeMB, 256, 1024);
            m.cacheSizeMB = std::clamp(m.cacheSizeMB, 64, 1 << 20);
            endSettingsRow("MB the cooked model cache keeps (least recently used files go first).");
        }
        if (!settingsui::beginRow("mesh.clear_cache")) return;
        projectBeginSettingsRow("Mesh Cache");
        ModelCookQueue& cooks = ModelCookQueue::get();
        const bool attached = cooks.getProject() == m_project;
        ImGui::BeginDisabled(!attached);
        if (ImGui::Button("Clear Mesh Cache")) {
            cooks.cancelAll();
            cooks.getCache().clear();
            cooks.invalidateAll();
        }
        ImGui::EndDisabled();
        if (attached) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", TextureCookReport::formatBytes(cooks.getCache().totalBytes()).c_str());
        }
        settingsui::sameLineForButton("Open Mesh Optimization Audit");
        if (ImGui::Button("Open Mesh Optimization Audit")) editor::getEditorHost().openMeshAudit();
    });
}

namespace {

    // the value a cell starts from when a person overrides an inherited one
    float suggestedDeviceOverride(DeviceOverride field) {
        switch (field) {
            case DeviceOverride::RenderScale: return 0.75f;
            case DeviceOverride::MsaaSamples: return 1.0f;
            case DeviceOverride::ShadowQuality: return 0.0f;
            case DeviceOverride::ShadowDistance: return 50.0f;
            case DeviceOverride::LodBias: return 0.75f;
            case DeviceOverride::ShadowLodBias: return 0.75f;
            case DeviceOverride::LitQuality: return 0.0f;
            case DeviceOverride::SSAOQuality: return 1.0f;
            case DeviceOverride::TextureQuality: return 1.0f;
            case DeviceOverride::TargetFrameRate: return 30.0f;
            case DeviceOverride::MaxPixelLights: return 4.0f;
            case DeviceOverride::ParticleBudget: return 16384.0f;
            case DeviceOverride::Cavity: return 8.0f;
            case DeviceOverride::SimulationDistance: return 0.8f;
            case DeviceOverride::MaxDecals: return 64.0f;
            default: return 0.0f;
        }
    }

    // One cell of the Device Tiers table: "-" inherits (click to override), else its widget;
    // right-click inherits again
    void drawDeviceTierCell(DeviceOverride field, const char* tier, std::optional<float>& cell) {
        const DeviceOverrideInfo& info = DeviceOverrides::info(field);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (!cell) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
            if (ImGui::Selectable("-##Inherit")) cell = suggestedDeviceOverride(field);
            ImGui::PopStyleColor();
            ImGui::SetItemTooltip("%s tier: inherits the project's (or the scene's) value. Click to override it.", tier);
            return;
        }
        float value = *cell;
        switch (field) {
            case DeviceOverride::RenderScale:
                ImGui::SliderFloat("##Cell", &value, info.min, info.max, "%.2f");
                break;
            case DeviceOverride::ShadowDistance:
                ImGui::DragFloat("##Cell", &value, 1.0f, info.min, info.max, "%.0f m");
                break;
            case DeviceOverride::LodBias:
            case DeviceOverride::ShadowLodBias:
                ImGui::DragFloat("##Cell", &value, 0.01f, info.min, info.max, "%.2f");
                break;
            case DeviceOverride::MsaaSamples: {
                static const char* const samples[] = {"Off", "2x", "4x"};
                int index = value >= 4.0f ? 2 : (value >= 2.0f ? 1 : 0);
                if (textfit::combo("##Cell", &index, samples, 3)) value = index == 2 ? 4.0f : (index == 1 ? 2.0f : 1.0f);
                break;
            }
            case DeviceOverride::Cavity: {
                static const char* const samples[] = {"4", "8", "16"};
                int index = value >= 16.0f ? 2 : (value >= 8.0f ? 1 : 0);
                if (textfit::combo("##Cell", &index, samples, 3)) value = index == 2 ? 16.0f : (index == 1 ? 8.0f : 4.0f);
                break;
            }
            case DeviceOverride::TextureQuality: {
                static const char* const mips[] = {"Full (0)", "Half (1)", "Quarter (2)", "Eighth (3)"};
                int index = std::clamp((int)value, 0, 3);
                if (textfit::combo("##Cell", &index, mips, 4)) value = (float)index;
                break;
            }
            case DeviceOverride::ShadowQuality:
            case DeviceOverride::SSAOQuality:
            case DeviceOverride::LitQuality: {
                int index = std::clamp((int)value, 0, info.nameCount - 1);
                if (textfit::combo("##Cell", &index, info.names, info.nameCount)) value = (float)index;
                break;
            }
            case DeviceOverride::Bloom:
            case DeviceOverride::SSAO:
            case DeviceOverride::Volumetrics:
                ImGui::Selectable("Off##Cell");
                break;
            default: {
                int number = (int)value;
                if (ImGui::InputInt("##Cell", &number, 0, 0)) value = (float)std::clamp(number, (int)info.min, (int)info.max);
                break;
            }
        }
        if (ImGui::BeginPopupContextItem("##CellMenu")) {
            if (ImGui::MenuItem("Inherit")) cell.reset();
            ImGui::EndPopup();
        }
        if (cell) {
            cell = value;
            ImGui::SetItemTooltip("%s tier: %s Right-click: Inherit.", tier, info.tooltip);
        }
    }

}

namespace {

    // A text field over a std::string (grows with the text)
    int growString(ImGuiInputTextCallbackData* data) {
        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            auto* text = static_cast<std::string*>(data->UserData);
            text->resize(static_cast<size_t>(data->BufTextLen));
            data->Buf = text->data();
        }
        return 0;
    }

    bool inputString(const char* id, std::string& text, const char* hint = nullptr) {
        if (hint) return ImGui::InputTextWithHint(id, hint, text.data(), text.capacity() + 1, ImGuiInputTextFlags_CallbackResize, growString, &text);
        return ImGui::InputText(id, text.data(), text.capacity() + 1, ImGuiInputTextFlags_CallbackResize, growString, &text);
    }

}

// Quality > Device Detection: which devices get which tier
void ProjectSettingsWindow::drawDeviceDetectionSettings() {
    if (!settingsSection("Device Detection")) return;
    const char* const rulesKey = "quality.device_detection.rules";
    DeviceDetectionSettings& detection = m_deviceSettings.detection;
    const DeviceDetectionSettings defaults;
    const DeviceDetection& machine = Device::getDetection();
    static const char* const tierLabels[] = {"Low", "Medium", "High", "Ultra"};
    static const char* const platformLabels[] = {"Any", "Android", "Apple", "PC", "Web"};
    const auto range = [](const char* id, int& from, int& to, int most) {
        const float dash = ImGui::CalcTextSize("to").x + ImGui::GetStyle().ItemSpacing.x * 2.0f;
        const float width = std::max(ImGui::GetFontSize() * 2.0f, (ImGui::GetContentRegionAvail().x - dash) * 0.5f);
        ImGui::PushID(id);
        ImGui::SetNextItemWidth(width);
        ImGui::InputInt("##From", &from, 0, 0);
        ImGui::SameLine();
        ImGui::TextUnformatted("to");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputInt("##To", &to, 0, 0);
        ImGui::PopID();
        from = std::clamp(from, 0, most);
        to = std::clamp(to, 0, most);
    };
    const char* const memoryHelp =
        "Memory as the device reports it to the game, less than its box says: a phone sold with 4 GB reports about 3600 MB. "
        "Firefox and Safari report none, and a range holds for no device that does not say.";

    if (settingsui::beginRow(rulesKey)) {
        if (projectBeginSettingsRow("Rules", detection.rules != defaults.rules, "Remove every rule")) detection.rules.clear();
        if (ImGui::Button(ICON_FA_PLUS " Add Rule")) detection.rules.emplace_back();
        UIProbe::item("quality.device_detection.add_rule");
        endSettingsRow("The first rule that holds for a device picks its tier, before the engine's own list of GPUs. Forced Tier and "
                       "Device.setTier still win.");
        settingsui::subRow("");
        if (m_deviceSettings.sameQualityCuts(DeviceSettings())) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("A tier changes nothing until its cells are filled:");
            ImGui::PopTextWrapPos();
            settingsui::sameLineForButton("Device Tiers");
        } else {
            ImGui::TextDisabled("What a tier changes:");
            settingsui::sameLineForButton("Device Tiers");
        }
        if (ImGui::SmallButton("Device Tiers##ShowTiers")) settingsui::requestReveal("quality.device_preset");
    }

    int remove = -1, duplicate = -1, up = -1, down = -1;
    for (int i = 0; i < (int)detection.rules.size(); i++) {
        if (!settingsui::beginRow(rulesKey)) break;
        DeviceTierRule& rule = detection.rules[(size_t)i];
        ImGui::PushID(i);
        projectBeginSettingsRow(("Rule " + std::to_string(i + 1)).c_str());
        const float button = ImGui::GetFrameHeight();
        const auto tool = [button](const char* icon, const char* tip, bool enabled) {
            ImGui::BeginDisabled(!enabled);
            const bool pressed = ImGui::Button(icon, ImVec2(button, 0));
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s", tip);
            ImGui::SameLine();
            return pressed;
        };
        if (tool(ICON_FA_ARROW_UP, "Move up", i > 0)) up = i;
        if (tool(ICON_FA_ARROW_DOWN, "Move down", i + 1 < (int)detection.rules.size())) down = i;
        if (tool(ICON_FA_CLONE, "Duplicate", true)) duplicate = i;
        if (tool(ICON_FA_TRASH, "Remove", true)) remove = i;
        ImGui::NewLine();
        std::string error;
        const bool valid = rule.validate(error);
        const int shadow = detection.shadowedBy((size_t)i);
        ImGui::PushTextWrapPos(0.0f);
        if (!valid)
            ImGui::TextColored(Theme::Colors::ErrorText, "Skipped: %s", error.c_str());
        else if (shadow >= 0)
            ImGui::TextColored(Theme::Colors::WarningText, "Never used: rule %d already takes every device of it", shadow + 1);
        else
            ImGui::TextDisabled("%s: %s", rule.describe().c_str(), DeviceNames::tierLabel(rule.tier));
        ImGui::PopTextWrapPos();
        if (rule.unreadable.empty()) {
            settingsui::subRow("Platform");
            ImGui::SetNextItemWidth(-FLT_MIN);
            int platform = (int)rule.platform;
            if (textfit::combo("##Platform", &platform, platformLabels, IM_ARRAYSIZE(platformLabels))) rule.platform = (DeviceRulePlatform)platform;
            ImGui::SetItemTooltip("Apple is iOS and macOS, PC is Windows and Linux.");
            settingsui::subRow("GPU");
            ImGui::SetNextItemWidth(-FLT_MIN);
            inputString("##Gpu", rule.gpu, "any, or: adreno 6[0-3]\\d, mali g57");
            ImGui::SetItemTooltip("Names, separated by commas, as whole words of the GPU's name. \\d is any digit, [0-3] one from 0 to 3, "
                                  ". any character. Upper case, (TM) and dashes do not matter.");
            settingsui::subRow("Vendor");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##Vendor", rule.vendor.empty() ? "Any" : rule.vendor.c_str())) {
                if (ImGui::Selectable("Any", rule.vendor.empty())) rule.vendor.clear();
                for (const std::string& vendor : GpuTierDatabase::builtIn().getVendorNames())
                    if (ImGui::Selectable(vendor.c_str(), rule.vendor == vendor)) rule.vendor = vendor;
                ImGui::EndCombo();
            }
            settingsui::subRow("Memory (MB)");
            range("Memory", rule.memoryFromMB, rule.memoryToMB, DeviceRules::MAX_MEMORY_MB);
            ImGui::SetItemTooltip("Both included; 0 is no limit. %s This machine: %d MB.", memoryHelp, machine.profile.memoryMB);
            settingsui::subRow("CPU Cores");
            range("Cores", rule.coresFrom, rule.coresTo, DeviceRules::MAX_CORES);
            ImGui::SetItemTooltip("Both included; 0 is no limit. This machine: %d.", machine.profile.cores);
            settingsui::subRow("Tier");
            ImGui::SetNextItemWidth(-FLT_MIN);
            int tier = (int)rule.tier;
            if (textfit::combo("##Tier", &tier, tierLabels, DEVICE_TIER_COUNT)) rule.tier = (DeviceTier)tier;
        }
        ImGui::PopID();
    }
    if (remove >= 0) {
        detection.rules.erase(detection.rules.begin() + remove);
    } else if (duplicate >= 0) {
        const DeviceTierRule copy = detection.rules[(size_t)duplicate];
        detection.rules.insert(detection.rules.begin() + duplicate + 1, copy);
    } else if (up > 0) {
        std::swap(detection.rules[(size_t)up], detection.rules[(size_t)up - 1]);
    } else if (down >= 0) {
        std::swap(detection.rules[(size_t)down], detection.rules[(size_t)down + 1]);
    }

    // a device tried on the rules above, as they are now
    if (settingsui::beginRow(rulesKey)) {
        DetectionTest& test = m_detectionTest;
        if (!test.typed) {
            const std::string own = Device::databasePlatform(machine.profile.platform);
            DeviceRulePlatform platform = DeviceRulePlatform::PC;
            DeviceRules::platformFromName(own, platform);
            test = {false, machine.profile.gpuName, (int)platform, machine.profile.memoryMB, machine.profile.cores};
        }
        if (projectBeginSettingsRow("Test", test.typed, "This machine")) test.typed = false;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        bool typed = inputString("##TestGpu", test.gpu, "GPU name");
        endSettingsRow("The tier a device gets from the rules above, before OK. It starts with what this machine reports.");
        settingsui::subRow("Test Platform");
        ImGui::SetNextItemWidth(-FLT_MIN);
        int platform = test.platform - 1;
        if (textfit::combo("##TestPlatform", &platform, platformLabels + 1, IM_ARRAYSIZE(platformLabels) - 1)) {
            test.platform = platform + 1;
            typed = true;
        }
        settingsui::subRow("Test Memory (MB)");
        ImGui::SetNextItemWidth(-FLT_MIN);
        typed = ImGui::InputInt("##TestMemory", &test.memoryMB, 0, 0) || typed;
        test.memoryMB = std::clamp(test.memoryMB, 0, DeviceRules::MAX_MEMORY_MB);
        ImGui::SetItemTooltip("%s 0: it reports none.", memoryHelp);
        settingsui::subRow("Test CPU Cores");
        ImGui::SetNextItemWidth(-FLT_MIN);
        typed = ImGui::InputInt("##TestCores", &test.cores, 0, 0) || typed;
        test.cores = std::clamp(test.cores, 0, DeviceRules::MAX_CORES);
        test.typed = test.typed || typed;
        settingsui::subRow("Test Result");
        const DeviceDetection result = Device::detectTier(Device::specsOf(test.gpu, (DeviceRulePlatform)test.platform, test.memoryMB, test.cores),
                                                          GpuTierDatabase::builtIn(), detection);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(result.reason.c_str());
        ImGui::PopTextWrapPos();
    }

    // the GPUs neither the rules nor the engine's list know
    const struct { const char* key; const char* label; int DeviceTierThresholds::* field; int most; const char* help; } numbers[] = {
        {"mobile_low_mb", "Unknown Phone: Low Under (MB)", &DeviceTierThresholds::mobileLowMB, DeviceRules::MAX_MEMORY_MB,
         "A phone or tablet whose GPU nothing above knows is Low with less memory than this."},
        {"mobile_medium_mb", "Unknown Phone: Medium Under (MB)", &DeviceTierThresholds::mobileMediumMB, DeviceRules::MAX_MEMORY_MB,
         "Medium with less memory than this, High from it on."},
        {"web_low_mb", "Unknown Web GPU: Low Under (MB)", &DeviceTierThresholds::webLowMB, DeviceRules::MAX_MEMORY_MB,
         "In a browser that reports the memory (it rounds it, and never says more than 8192), Low with less than this; else Medium."},
        {"desktop_medium_cores", "Unknown PC: Medium Up To (Cores)", &DeviceTierThresholds::desktopMediumCores, DeviceRules::MAX_CORES,
         "A computer whose GPU nothing above knows is Medium with this many cores or fewer, High with more."}};
    DeviceTierThresholds& at = detection.thresholds;
    for (const auto& number : numbers) {
        if (!settingsui::beginRow((std::string("quality.device_detection.thresholds.") + number.key).c_str())) continue;
        int& value = at.*number.field;
        if (projectBeginSettingsRow(number.label, value != defaults.thresholds.*number.field)) value = defaults.thresholds.*number.field;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputInt((std::string("##") + number.key).c_str(), &value, 0, 0);
        value = std::clamp(value, 0, number.most);
        endSettingsRow(number.most == DeviceRules::MAX_CORES ? number.help : (std::string(number.help) + " " + memoryHelp).c_str());
    }
    if (settingsui::beginRow("quality.device_detection.thresholds.mobile_unknown")) {
        if (projectBeginSettingsRow("Unknown Phone: No Memory Reported", at.mobileUnknown != defaults.thresholds.mobileUnknown))
            at.mobileUnknown = defaults.thresholds.mobileUnknown;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        int tier = (int)at.mobileUnknown;
        if (textfit::combo("##MobileUnknown", &tier, tierLabels, DEVICE_TIER_COUNT)) at.mobileUnknown = (DeviceTier)tier;
        endSettingsRow("The tier of a phone whose GPU nothing above knows and that does not say how much memory it has.");
    }
}

void ProjectSettingsWindow::drawDeviceTierSettings() {
    const DeviceSettings defaults;
    DeviceSettings& d = m_deviceSettings;

    if (settingsui::beginRow("quality.lod_bias")) {
        if (projectBeginSettingsRow("LOD Bias", d.lodBias != defaults.lodBias)) d.lodBias = defaults.lodBias;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::DragFloat("##QualityLodBias", &d.lodBias, 0.01f, 0.05f, 8.0f, "%.2f");
        d.lodBias = std::clamp(d.lodBias, 0.05f, 8.0f);
        endSettingsRow("Multiplies every mesh's LOD Bias: below 1 switches to coarser LODs nearer (Unity's QualitySettings.lodBias). "
                       "A Device Tier's LOD Bias multiplies it again.");
    }
    if (settingsui::beginRow("quality.shadow_lod_bias")) {
        if (projectBeginSettingsRow("Shadow LOD Bias", d.shadowLodBias != defaults.shadowLodBias)) d.shadowLodBias = defaults.shadowLodBias;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::DragFloat("##QualityShadowLodBias", &d.shadowLodBias, 0.01f, 0.05f, 8.0f, "%.2f");
        d.shadowLodBias = std::clamp(d.shadowLodBias, 0.05f, 8.0f);
        endSettingsRow("Multiplies the LOD bias of what shadow maps draw.");
    }
    if (settingsui::beginRow({"quality.fixed_resolution.height", "quality.fixed_resolution.width"})) {
        FixedResolution& fixed = d.fixedResolution;
        if (projectBeginSettingsRow("Fixed Resolution", fixed.height != defaults.fixedResolution.height)) fixed = defaults.fixedResolution;
        int mode = fixed.height == 0 ? 0 : fixed.width == 0 ? 1 : 2;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float number = ImGui::GetFontSize() * 4.0f;
        const float whole = ImGui::GetContentRegionAvail().x - helpMarkerWidth();
        ImGui::SetNextItemWidth(mode == 0 ? whole : std::max(number, whole - (float)mode * (number + gap)));
        if (ImGui::Combo("##FixedResolutionMode", &mode, "Off\0Height\0Width x Height\0")) {
            if (mode == 0) fixed.width = fixed.height = 0;
            if (mode != 0 && fixed.height == 0) fixed.height = 1080;
            if (mode == 1) fixed.width = 0;
            if (mode == 2 && fixed.width == 0) fixed.width = 1920;
        }
        if (mode == 2) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(number);
            ImGui::DragInt("##FixedResolutionWidth", &fixed.width, 1.0f, 1, DeviceSettings::MAX_FIXED_RESOLUTION);
            fixed.width = std::clamp(fixed.width, 1, DeviceSettings::MAX_FIXED_RESOLUTION);
        }
        if (mode != 0) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(number);
            ImGui::DragInt("##FixedResolutionHeight", &fixed.height, 1.0f, 1, DeviceSettings::MAX_FIXED_RESOLUTION);
            fixed.height = std::clamp(fixed.height, 1, DeviceSettings::MAX_FIXED_RESOLUTION);
        }
        endSettingsRow("Off (the default): a scene draws at the screen's own resolution. Height: every device draws this many pixels high, as "
                       "wide as its screen's shape asks for. Width x Height: this exact size. The picture is stretched to the screen, and "
                       "the main camera's UI is drawn at that size too. It wins over every Render Scale, a Device Tier's and heat's "
                       "included; a scene's own Fixed Resolution wins over it.");
    }
    if (settingsui::beginRow("quality.fixed_resolution.filter")) {
        bool& nearest = d.fixedResolution.nearest;
        if (projectBeginSettingsRow("Fixed Resolution Filter", nearest != defaults.fixedResolution.nearest)) nearest = defaults.fixedResolution.nearest;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        int filter = nearest ? 1 : 0;
        ImGui::BeginDisabled(d.fixedResolution.height == 0);
        ImGui::Combo("##FixedResolutionFilter", &filter, "Linear\0Nearest\0");
        ImGui::EndDisabled();
        nearest = filter == 1;
        endSettingsRow("How the picture is stretched to the screen. Linear: smooth. Nearest: crisp pixels.");
    }
    if (settingsui::beginRow("quality.low_memory_mips")) {
        if (projectBeginSettingsRow("Lower Textures on Low Memory", d.lowMemoryMips != defaults.lowMemoryMips)) d.lowMemoryMips = defaults.lowMemoryMips;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::Combo("##LowMemoryMips", &d.lowMemoryMips, "Off\0Half Size\0Quarter Size\0");
        endSettingsRow("What streamed textures drop to when the system warns that memory is low. Off (the default): nothing changes, only "
                       "unused resources are freed and Device.onLowMemory runs. Half Size: the first warning halves their width and "
                       "height; Quarter Size: a second one halves them again. They look softer, and freeing memory helps the system not "
                       "close the game. They sharpen again, step by step, after each Recovery Time without another warning. "
                       "If a warning comes after they did, that size stays for the rest of the run.");
    }

    if (settingsSection("Thermal Response")) {
        for (int g = 0; g < DEVICE_PLATFORM_GROUP_COUNT; g++) {
            const DevicePlatformGroup group = (DevicePlatformGroup)g;
            const std::string key = std::string("quality.thermal_response.") + DeviceNames::group(group);
            if (!settingsui::beginRow(key.c_str())) continue;
            const std::string label = std::string("Thermal Response (") + DeviceNames::groupLabel(group) + ")";
            if (projectBeginSettingsRow(label.c_str(), d.thermalResponse[g] != defaults.thermalResponse[g]))
                d.thermalResponse[g] = defaults.thermalResponse[g];
            bool on = d.thermalResponse[g];
            ImGui::Checkbox(("##ThermalResponse" + std::to_string(g)).c_str(), &on);
            d.thermalResponse[g] = on;
            endSettingsRow("Off (the default): a hot device changes nothing. On: at a Serious and at a Critical thermal state the values "
                           "below apply. Android and iOS report thermal states, macOS too; Windows, Linux and the web stay Nominal.");
        }
        const struct { const char* name; const char* label; DeviceThermalStep& step; const DeviceThermalStep& usual; } steps[] = {
            {"serious", "Serious", d.thermalSerious, defaults.thermalSerious},
            {"critical", "Critical", d.thermalCritical, defaults.thermalCritical}};
        for (const auto& item : steps) {
            ImGui::PushID(item.name);
            const std::string key = std::string("quality.thermal_") + item.name + ".";
            const std::string suffix = std::string(" (") + item.label + ")";
            if (settingsui::beginRow((key + "render_scale").c_str())) {
                int& percent = item.step.renderScale;
                if (projectBeginSettingsRow(("Render Scale %" + suffix).c_str(), percent != item.usual.renderScale)) percent = item.usual.renderScale;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputInt("##ThermalRenderScale", &percent, 5, 10);
                percent = std::clamp(percent, 0, 100);
                if (percent > 0) percent = std::max(percent, DeviceSettings::MIN_THERMAL_RENDER_SCALE);
                endSettingsRow("How much of its render scale a hot device keeps. 0 leaves the resolution as it is.");
            }
            if (settingsui::beginRow((key + "max_frame_rate").c_str())) {
                int& fps = item.step.maxFrameRate;
                if (projectBeginSettingsRow(("Max Frame Rate" + suffix).c_str(), fps != item.usual.maxFrameRate)) fps = item.usual.maxFrameRate;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputInt("##ThermalMaxFrameRate", &fps, 5, 30);
                fps = std::clamp(fps, 0, DeviceSettings::MAX_THERMAL_FRAME_RATE);
                endSettingsRow("Frames per second at most on a hot device. 0 caps nothing.");
            }
            if (settingsui::beginRow((key + "lower_tier").c_str())) {
                bool& on = item.step.lowerTier;
                if (projectBeginSettingsRow(("Lower Tier Effects" + suffix).c_str(), on != item.usual.lowerTier)) on = item.usual.lowerTier;
                ImGui::Checkbox("##ThermalLowerTier", &on);
                endSettingsRow("The shadow and post-processing cells of the tier below, from the Device Tiers table, apply on a hot device.");
            }
            ImGui::PopID();
        }
        if (settingsui::beginRow("quality.thermal_min_render_scale")) {
            int& percent = d.thermalMinRenderScale;
            if (projectBeginSettingsRow("Lowest Render Scale %", percent != defaults.thermalMinRenderScale)) percent = defaults.thermalMinRenderScale;
            ImGui::SetNextItemWidth(-helpMarkerWidth());
            ImGui::InputInt("##ThermalMinRenderScale", &percent, 5, 10);
            percent = std::clamp(percent, DeviceSettings::MIN_THERMAL_RENDER_SCALE, 100);
            endSettingsRow("Heat lowers no render scale under this; one a scene or a device tier already has lower stays.");
        }
        if (settingsui::beginRow("quality.recovery_seconds")) {
            if (projectBeginSettingsRow("Recovery Time (s)", d.recoverySeconds != defaults.recoverySeconds)) d.recoverySeconds = defaults.recoverySeconds;
            ImGui::SetNextItemWidth(-helpMarkerWidth());
            ImGui::DragFloat("##RecoverySeconds", &d.recoverySeconds, 1.0f, 0.0f, DeviceSettings::MAX_RECOVERY_SECONDS, "%.0f");
            d.recoverySeconds = std::clamp(d.recoverySeconds, 0.0f, DeviceSettings::MAX_RECOVERY_SECONDS);
            endSettingsRow("How long a device has to stay cooler before one state is undone, and how long after the last memory warning the "
                           "textures of Lower Textures on Low Memory get a mip back.");
        }
    }

    drawDeviceDetectionSettings();

    if (!settingsSection("Device Tiers")) return;
    if (settingsui::beginRow("quality.device_preset")) {
        DeviceSettings recommended = d;
        recommended.applyRecommended();
        projectBeginSettingsRow("Preset");
        ImGui::BeginDisabled(recommended == d);
        if (ImGui::Button("Recommended##DevicePreset")) d = recommended;
        ImGui::EndDisabled();
        UIProbe::item("quality.device_preset.recommended");
        settingsui::sameLineFor(ImGui::CalcTextSize("Off").x + ImGui::GetStyle().FramePadding.x * 2.0f);
        ImGui::BeginDisabled(d.sameQualityCuts(defaults));
        if (ImGui::Button("Off##DevicePreset")) d.clearQualityCuts();
        ImGui::EndDisabled();
        UIProbe::item("quality.device_preset.off");
        endSettingsRow("Off (the default): the table and the heat of a device lower nothing. Recommended writes the usual cuts for weak "
                       "devices: Low halves the render scale and has Low shadows, coarser LODs, no SSAO and no volumetrics; Medium "
                       "renders at 0.85. Thermal Response goes on for Mobile, and Lower Textures on Low Memory "
                       "to Half Size, which helps the system not close the game. It fills empty cells only, on every platform.");
    }
    // one platform's table at a time: a search that only another's rows match turns to it
    for (int turn = 0; settingsui::searching() && turn < DEVICE_PLATFORM_GROUP_COUNT; turn++) {
        const std::string name = DeviceNames::group((DevicePlatformGroup)m_deviceTierGroup);
        bool matches = settingsui::rowShown(("quality.forced_tier." + name).c_str());
        for (int t = 0; t < DEVICE_TIER_COUNT; t++)
            matches = matches || settingsui::rowShown(("quality.device_tiers." + name + "." + DeviceNames::tier((DeviceTier)t)).c_str());
        if (matches) break;
        m_deviceTierGroup = (m_deviceTierGroup + 1) % DEVICE_PLATFORM_GROUP_COUNT;
    }
    const int g = std::clamp(m_deviceTierGroup, 0, DEVICE_PLATFORM_GROUP_COUNT - 1);
    const DevicePlatformGroup group = (DevicePlatformGroup)g;
    std::string keys[DEVICE_TIER_COUNT];
    for (int t = 0; t < DEVICE_TIER_COUNT; t++)
        keys[t] = std::string("quality.device_tiers.") + DeviceNames::group(group) + "." + DeviceNames::tier((DeviceTier)t);
    auto beginTierRow = [&keys]() { return settingsui::beginRow({keys[0].c_str(), keys[1].c_str(), keys[2].c_str(), keys[3].c_str()}); };

    // the platform group the table edits, and what this machine detects
    if (beginTierRow()) {
        bool groupChanged = false;
        for (int t = 0; t < DEVICE_TIER_COUNT; t++)
            groupChanged = groupChanged || d.tiers[g][t] != defaults.tiers[g][t];
        if (projectBeginSettingsRow("Platform", groupChanged, "Restore this platform's default tiers"))
            d.tiers[g] = defaults.tiers[g];
        static const char* const groupLabels[] = {"Desktop", "Mobile", "Web"};
        ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(120.0f), helpMarkerWidth()));
        textfit::combo("##DeviceTierGroup", &m_deviceTierGroup, groupLabels, DEVICE_PLATFORM_GROUP_COUNT);
        const DeviceDetection& detection = Device::getDetection();
        if (detection.detected) {
            settingsui::sameLineFor(ImGui::GetFontSize() * 9.0f);
            ImGui::TextDisabled("This machine: %s", DeviceNames::tierLabel(detection.tier));
            ImGui::SetItemTooltip("%s", detection.reason.c_str());
        }
        // the driver workarounds this machine runs with (read-only: they change how a frame is
        // made, never what it shows), each with its reason; on a line of their own, which the
        // names would overflow beside the tier
        const std::vector<std::string> quirks = GpuQuirks::activeNames();
        ImGui::TextDisabled("GPU Quirks:%s", quirks.empty() ? " none" : "");
        for (GpuQuirk quirk : GpuQuirks::known()) {
            const GpuQuirkState& state = GpuQuirks::state(quirk);
            if (!state.active)
                continue;
            settingsui::sameLineFor(ImGui::CalcTextSize(GpuQuirks::name(quirk)).x);
            ImGui::TextDisabled("%s", GpuQuirks::name(quirk));
            ImGui::SetItemTooltip("%s%s", state.source == "forced_on" ? "Forced on. " : "",
                                  state.reason.empty() ? GpuQuirks::description(quirk) : state.reason.c_str());
        }
        endSettingsRow("Each tier caps the project's (and the scene's) values on the devices that get it: a tier never raises "
                       "quality, and an empty table changes nothing. Players pick the tier from the GPU (docs/device-tiers.md); --device-tier and Device.setTier "
                       "choose one, and the Game view's Device menu simulates one in Play. An empty cell (-) inherits.");
    }

    // a game that ships one tier: its players skip what detection picks (#603)
    if (settingsui::beginRow((std::string("quality.forced_tier.") + DeviceNames::group(group)).c_str())) {
        if (projectBeginSettingsRow("Forced Tier", d.forcedTier[g] != defaults.forcedTier[g])) d.forcedTier[g] = defaults.forcedTier[g];
        static const char* const forcedLabels[] = {"Detect", "Low", "Medium", "High", "Ultra"};
        int forcedIndex = d.forcedTier[g] ? (int)*d.forcedTier[g] + 1 : 0;
        ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(120.0f), helpMarkerWidth()));
        if (textfit::combo("##ForcedTier", &forcedIndex, forcedLabels, DEVICE_TIER_COUNT + 1)) {
            if (forcedIndex == 0) d.forcedTier[g].reset();
            else d.forcedTier[g] = (DeviceTier)(forcedIndex - 1);
        }
        endSettingsRow("Every player of this platform uses this tier whatever its GPU (detection still runs and is logged). "
                       "Device.setTier and --device-tier still choose another; the Game view's Device menu simulates a tier in Play.");
    }

    // a header of the tiers, then one row per setting
    auto tierTable = [](const char* id) {
        return ImGui::BeginTable(id, DEVICE_TIER_COUNT, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX);
    };
    auto tierHeader = [&]() {
        if (!beginTierRow()) return;
        projectBeginSettingsRow("");
        if (tierTable("##DeviceTierHeader")) {
            for (int t = 0; t < DEVICE_TIER_COUNT; t++) {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(DeviceNames::tierLabel((DeviceTier)t));
            }
            ImGui::EndTable();
        }
    };
    int tierRows = 0;
    auto drawTierRow = [&](DeviceOverride field) {
        // the tiers' names again every few rows: the list is longer than a window
        if (tierRows++ % 8 == 0) tierHeader();
        if (!beginTierRow()) return;
        bool changed = false;
        for (int t = 0; t < DEVICE_TIER_COUNT; t++)
            changed = changed || d.tiers[g][t].get(field) != defaults.tiers[g][t].get(field);
        const DeviceOverrideInfo& info = DeviceOverrides::info(field);
        if (projectBeginSettingsRow(info.label, changed)) {
            for (int t = 0; t < DEVICE_TIER_COUNT; t++)
                d.tiers[g][t].set(field, defaults.tiers[g][t].get(field));
        }
        ImGui::PushID((int)field);
        if (tierTable("##DeviceTierRow")) {
            for (int t = 0; t < DEVICE_TIER_COUNT; t++) {
                ImGui::TableNextColumn();
                ImGui::PushID(t);
                std::optional<float> cell = d.tiers[g][t].get(field);
                drawDeviceTierCell(field, DeviceNames::tierLabel((DeviceTier)t), cell);
                d.tiers[g][t].set(field, cell);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::PopID();
    };
    // Keep the cap next to its switch without changing the saved field numbers.
    for (int f = 0; f < DEVICE_OVERRIDE_COUNT; f++) {
        const DeviceOverride field = (DeviceOverride)f;
        if (field == DeviceOverride::SSAOQuality) continue;
        drawTierRow(field);
        if (field == DeviceOverride::SSAO) drawTierRow(DeviceOverride::SSAOQuality);
    }
}

void ProjectSettingsWindow::drawUploadBudgetSettings() {
    if (!settingsSection("Upload Budget")) return;
    const DeviceSettings defaults;
    for (int g = 0; g < DEVICE_PLATFORM_GROUP_COUNT; g++) {
        const DevicePlatformGroup group = (DevicePlatformGroup)g;
        const std::string key = std::string("graphics.upload_budget_mb.") + DeviceNames::group(group);
        if (!settingsui::beginRow(key.c_str())) continue;
        const std::string label = std::string("Upload Budget MB (") + DeviceNames::groupLabel(group) + ")";
        int& mb = m_deviceSettings.uploadBudgetMB[g];
        if (projectBeginSettingsRow(label.c_str(), mb != defaults.uploadBudgetMB[g])) mb = defaults.uploadBudgetMB[g];
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputInt(("##UploadBudget" + std::to_string(g)).c_str(), &mb, 1, 8);
        mb = std::clamp(mb, DeviceSettings::MIN_UPLOAD_BUDGET_MB, DeviceSettings::MAX_UPLOAD_BUDGET_MB);
        endSettingsRow("Megabytes of texture and buffer data a frame uploads at most from loading threads; the rest waits for the "
                       "next frames, so streaming does not hitch. A single larger upload goes alone in its frame.");
    }
}

void ProjectSettingsWindow::drawTextureSettings() {
    projectDrawSettingsPanel("##TextureSettingsPanel", [this]() {
        const TextureProjectSettings defaults;
        TextureProjectSettings& t = m_textureSettings;
        settingsui::platformTabs(m_deviceTierGroup);
        // the cook defaults of each family (a texture's own settings win)
        static const char* const qualityLabels[] = {"None (uncompressed)", "Low", "Normal", "High"};
        static const char* const sizeLabels[] = {"32", "64", "128", "256", "512", "1024", "2048", "4096", "8192", "16384"};
        for (size_t f = 0; f < kTextureFamilyCount; f++) {
            const std::string family = textureFamilyLabel((TextureFamily)f);
            const std::string familyKey = textureFamilyName((TextureFamily)f);
            if (settingsui::beginRow(("texture.default_quality." + familyKey).c_str())) {
            const std::string qualityRow = "Default Quality (" + family + ")";
            const std::string qualityId = "##TextureQuality" + family;
            int quality = (int)t.defaultQuality[f];
            drawComboSetting(qualityRow.c_str(), qualityId.c_str(), qualityLabels, 4, quality, (int)defaults.defaultQuality[f],
                "The compression of this family's textures without an override: None keeps them uncompressed; Low, "
                "Normal, High pick the formats of the spec's table (docs/textures.md).");
            t.defaultQuality[f] = (TextureCookQuality)quality;
            }
            if (!settingsui::beginRow(("texture.default_max_size." + familyKey).c_str())) continue;
            const std::string sizeRow = "Default Max Size (" + family + ")";
            const std::string sizeId = "##TextureMaxSize" + family;
            int sizeIndex = 0, defaultIndex = 0;
            for (int i = 0; i < 10; i++) {
                if ((32 << i) == t.defaultMaxSize[f]) sizeIndex = i;
                if ((32 << i) == defaults.defaultMaxSize[f]) defaultIndex = i;
            }
            drawComboSetting(sizeRow.c_str(), sizeId.c_str(), sizeLabels, 10, sizeIndex, defaultIndex,
                             "A larger source is shrunk to this on its longest side at cook time.");
            t.defaultMaxSize[f] = 32 << sizeIndex;
        }

        if (settingsui::beginRow("texture.android_etc2_fallback")) {
            if (projectBeginSettingsRow("Android ETC2 Fallback", t.androidEtc2Fallback != defaults.androidEtc2Fallback)) {
                t.androidEtc2Fallback = defaults.androidEtc2Fallback;
            }
            ImGui::Checkbox("##AndroidEtc2Fallback", &t.androidEtc2Fallback);
            endSettingsRow("Android exports also carry an ETC2 / EAC cook, loaded by devices without ASTC, and the manifest no "
                           "longer asks the store for ASTC.");
        }

        // the runtime per platform group: Engine::setTextureQuality / setTextureMemoryBudget
        static const char* const groups[3] = {"Desktop", "Mobile", "Web"};
        static const char* const mipLabels[] = {"Full (0)", "Half (1)", "Quarter (2)", "Eighth (3)"};
        for (int g = 0; g < 3; g++) {
            const std::string groupKey = texturePlatformGroupName((size_t)g);
            if (settingsui::beginRow(("texture.texture_quality." + groupKey).c_str())) {
            const std::string qualityRow = std::string("Texture Quality (") + groups[g] + ")";
            const std::string qualityId = std::string("##TextureRuntimeQuality") + groups[g];
            drawComboSetting(qualityRow.c_str(), qualityId.c_str(), mipLabels, 4, t.textureQuality[g], defaults.textureQuality[g],
                "Top mips of streamable textures dropped at load (Unity's Global Mipmap Limit); Lua: Engine.setTextureQuality.");
            }
            if (settingsui::beginRow(("texture.memory_budget_mb." + groupKey).c_str())) {
            const std::string budgetRow = std::string("Texture Memory Budget (") + groups[g] + ")";
            const std::string budgetId = std::string("##TextureBudget") + groups[g];
            if (projectBeginSettingsRow(budgetRow.c_str(), t.memoryBudgetMB[g] != defaults.memoryBudgetMB[g])) {
                t.memoryBudgetMB[g] = defaults.memoryBudgetMB[g];
            }
            ImGui::SetNextItemWidth(-helpMarkerWidth());
            ImGui::InputInt(budgetId.c_str(), &t.memoryBudgetMB[g], 32, 256);
            t.memoryBudgetMB[g] = std::clamp(t.memoryBudgetMB[g], 0, 1 << 20);
            endSettingsRow("MB of resident textures; 0 = unlimited. Over it, the largest streamable textures drop mips "
                           "(a texture keeps at least 64 px).");
            }
            if (!settingsui::beginRow(("texture.low_memory_fallback." + groupKey).c_str())) continue;
            const std::string lowRow = std::string("Low-Memory Fallback (") + groups[g] + ")";
            const std::string lowId = std::string("##TextureLowMemory") + groups[g];
            if (projectBeginSettingsRow(lowRow.c_str(), t.lowMemoryFallback[g] != defaults.lowMemoryFallback[g])) {
                t.lowMemoryFallback[g] = defaults.lowMemoryFallback[g];
            }
            bool low = t.lowMemoryFallback[g];
            ImGui::Checkbox(lowId.c_str(), &low);
            t.lowMemoryFallback[g] = low;
            endSettingsRow("For a device that supports none of a texture's compressed formats. On: 16-bit colour (RGB565, RGBA4444), "
                           "with visible bands in gradients. Off: full colour (RGBA8), at twice the memory. OpenGL and WebGL only.");
        }

        // the cook cache
        if (settingsui::beginRow("texture.cache_size_mb")) {
        if (projectBeginSettingsRow("Cache Size", t.cacheSizeMB != defaults.cacheSizeMB)) {
            t.cacheSizeMB = defaults.cacheSizeMB;
        }
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputInt("##TextureCacheSize", &t.cacheSizeMB, 256, 1024);
        t.cacheSizeMB = std::clamp(t.cacheSizeMB, 64, 1 << 20);
        endSettingsRow("MB the cooked texture cache keeps (least recently used files go first).");
        }
        if (settingsui::beginRow("texture.global_cache_dir")) {
        if (projectBeginSettingsRow("Global Cache Directory", !t.globalCacheDir.empty())) {
            t.globalCacheDir.clear();
        }
        char buffer[1024];
        snprintf(buffer, sizeof(buffer), "%s", t.globalCacheDir.c_str());
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        if (ImGui::InputTextWithHint("##TextureGlobalCache", ".jasperengine/cache/textures (this project)", buffer, sizeof(buffer))) {
            t.globalCacheDir = buffer;
        }
        endSettingsRow("A directory every project shares (the keys are content addresses, so sharing is safe).");
        }
        if (!settingsui::beginRow("texture.clear_cache")) return;
        projectBeginSettingsRow("Texture Cache");
        TextureCookQueue& cooks = TextureCookQueue::get();
        const bool attached = cooks.getProject() == m_project;
        ImGui::BeginDisabled(!attached);
        if (ImGui::Button("Clear Texture Cache")) {
            cooks.cancelAll();
            cooks.getCache().clear();
            cooks.invalidateAll();
        }
        ImGui::EndDisabled();
        if (attached) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", TextureCookReport::formatBytes(cooks.getCache().totalBytes()).c_str());
        }
    });
}

void ProjectSettingsWindow::drawPhysicsSettings() {
    if (beginSettingsPanel("##PhysicsSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("physics.enabled")) {
                if (projectBeginSettingsRow("3D Physics", m_physics3DEnabled != ProjectSettings::defaultPhysics3DEnabled)) {
                    m_physics3DEnabled = ProjectSettings::defaultPhysics3DEnabled;
                }
                ImGui::Checkbox("##Physics3D", &m_physics3DEnabled);
                endSettingsRow("Jolt-based 3D physics. When off, Compile and source builds leave Jolt out, along with any Rigidbodies and joints the scenes still use, and the build warns of them. Play and Prebuilt builds always simulate what the scenes use.");
            }
            if (settingsui::beginRow("physics.queries_hit_triggers")) {
                if (projectBeginSettingsRow("Queries Hit Triggers", !m_physicsQueries.hitTriggers3D)) {
                    m_physicsQueries.hitTriggers3D = true;
                }
                ImGui::Checkbox("##QueriesHitTriggers3D", &m_physicsQueries.hitTriggers3D);
                endSettingsRow("Whether raycasts, overlaps and shape casts report trigger colliders when their QueryTriggerInteraction is USE_GLOBAL "
                               "(Physics.queriesHitTriggers). A query passing IGNORE or COLLIDE decides for itself. Applies to Physics.raycast too.");
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("3D World Capacity", ImGuiTreeNodeFlags_DefaultOpen)) {
            drawSectionNote("Limits of each scene's 3D physics world, reserved when the scene starts playing. "
                "Past Max Bodies no more Rigidbodies are made (the console names the setting); "
                "past the pairs or contact constraints some contacts are dropped for that step.");
            if (beginSettingsTable("##WorldCapacityTable")) {
                const Physics3DWorldSettings defaults;
                const int maxIndex = 8388607;
                auto capacityRow = [&](const char* key, const char* label, const char* id, unsigned int& field, unsigned int defaultValue, const char* tooltip) {
                    // a registry row (physics.max_*: MCP and the settings search)
                    if (!settingsui::beginRow(key)) return;
                    int value = (int)std::min<unsigned int>(field, (unsigned int)maxIndex);
                    drawIntSetting(label, id, value, (int)defaultValue, 16, tooltip);
                    field = (unsigned int)std::min(value, maxIndex);
                };
                capacityRow("physics.max_bodies", "Max Bodies", "##Physics3DMaxBodies", m_physics3DWorld.maxBodies, defaults.maxBodies,
                    "The most Rigidbodies a scene can have at once (Jolt's maxBodies).");
                capacityRow("physics.max_body_pairs", "Max Body Pairs", "##Physics3DMaxBodyPairs", m_physics3DWorld.maxBodyPairs, defaults.maxBodyPairs,
                    "The most pairs of bodies whose bounds overlap in one step (Jolt's maxBodyPairs).");
                capacityRow("physics.max_contact_constraints", "Max Contact Constraints", "##Physics3DMaxContacts", m_physics3DWorld.maxContactConstraints, defaults.maxContactConstraints,
                    "The most touching body pairs solved in one step (Jolt's maxContactConstraints).");
                ImGui::EndTable();
            }
        }

        if (settingsFoldout("Layer Collision Matrix", ImGuiTreeNodeFlags_DefaultOpen)) {
            drawSectionNote("Rigidbodies on layers whose box is cleared pass through each other and report no contacts. "
                "Scripts change it with Physics.ignoreLayerCollision; collider category and mask bits still apply to the checked pairs.");
            if (settingsui::beginRow("physics.layer_collision_matrix")) drawLayerCollisionMatrix("##LayerCollisionMatrix3D", m_layerCollision3D);
        }
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawAudioSettings() {
    if (beginSettingsPanel("##AudioSettingsPanel")) {
        if (beginSettingsTable("##AudioSettingsTable")) {
            const AudioSettings defaults;
            AudioSettings& audio = m_audioSettings;

            if (settingsui::beginRow("audio.mixer")) {
                if (projectBeginSettingsRow("Audio Mixer", m_audioMixerBuffer[0] != '\0')) {
                    m_audioMixerBuffer[0] = '\0';
                }
                const float buttonWidth = ImGui::CalcTextSize(ICON_FA_FOLDER_OPEN).x + ImGui::GetStyle().FramePadding.x * 2.0f;
                ImGui::SetNextItemWidth(-helpMarkerWidth() - buttonWidth - ImGui::GetStyle().ItemSpacing.x);
                ImGui::InputTextWithHint("##AudioMixer", "None (an implicit Master)", m_audioMixerBuffer, sizeof(m_audioMixerBuffer));
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("resource_files")) {
                        std::vector<std::string> files = Util::getStringsFromPayload(payload);
                        if (!files.empty()) {
                            const fs::path relative = m_project->normalizeToAssetsRelative(m_project->resolveAssetPath(FileUtils::pathFromUtf8(files[0])));
                            if (relative.extension() == ".mixer") {
                                snprintf(m_audioMixerBuffer, sizeof(m_audioMixerBuffer), "%s", FileUtils::pathToGenericUtf8(relative).c_str());
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::SameLine();
                if (ImGui::Button(ICON_FA_FOLDER_OPEN "##AudioMixerPick")) {
                    const std::string picked = FileDialogs::openFileDialog(m_project->getAssetsPath().string(), FILE_DIALOG_AUDIO_MIXER);
                    if (!picked.empty()) {
                        const fs::path relative = m_project->normalizeToAssetsRelative(FileUtils::pathFromUtf8(picked));
                        snprintf(m_audioMixerBuffer, sizeof(m_audioMixerBuffer), "%s", FileUtils::pathToGenericUtf8(relative).c_str());
                    }
                }
                endSettingsRow("The .mixer the game plays through (assets-relative). Window > Audio > Audio Mixer edits it and "
                               "makes audio/Main.mixer when none is set. Empty: every sound plays through an implicit Master at 0 dB.");
            }

            if (settingsui::beginRow("audio.default_output_group")) {
                if (projectBeginSettingsRow("Default Output Group", m_audioDefaultGroupBuffer[0] != '\0')) {
                    m_audioDefaultGroupBuffer[0] = '\0';
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                const std::vector<std::string> groups = AudioMixer::getGroupNames();
                if (settingsui::beginCombo("##AudioDefaultGroup", m_audioDefaultGroupBuffer[0] ? m_audioDefaultGroupBuffer : (groups.empty() ? "Master" : groups[0].c_str()))) {
                    for (size_t i = 0; i < groups.size(); i++) {
                        const char* value = i == 0 ? "" : groups[i].c_str();
                        if (ImGui::Selectable(groups[i].c_str(), strcmp(value, m_audioDefaultGroupBuffer) == 0)) {
                            snprintf(m_audioDefaultGroupBuffer, sizeof(m_audioDefaultGroupBuffer), "%s", value);
                        }
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("The mixer group new Audio Sources play through.");
            }

            if (settingsui::beginRow("audio.music_group")) {
                if (projectBeginSettingsRow("Music Group", m_audioMusicGroupBuffer[0] != '\0')) {
                    m_audioMusicGroupBuffer[0] = '\0';
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                const std::vector<std::string> groups = AudioMixer::getGroupNames();
                if (settingsui::beginCombo("##AudioMusicGroup", m_audioMusicGroupBuffer[0] ? m_audioMusicGroupBuffer : (groups.empty() ? "Master" : groups[0].c_str()))) {
                    for (size_t i = 0; i < groups.size(); i++) {
                        const char* value = i == 0 ? "" : groups[i].c_str();
                        if (ImGui::Selectable(groups[i].c_str(), strcmp(value, m_audioMusicGroupBuffer) == 0)) {
                            snprintf(m_audioMusicGroupBuffer, sizeof(m_audioMusicGroupBuffer), "%s", value);
                        }
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("The mixer group music plays through when neither Audio.playMusic nor its Sound Event names one.");
            }

            if (settingsui::beginRow("audio.credits_file")) {
                if (projectBeginSettingsRow("Audio Credits File", audio.creditsFile != defaults.creditsFile)) {
                    audio.creditsFile = defaults.creditsFile;
                }
                ImGui::Checkbox("##AudioCreditsFile", &audio.creditsFile);
                endSettingsRow("Exports write licenses/THIRD-PARTY-AUDIO.txt, the licences of the shipped clips with a provenance.");
            }

            if (settingsui::beginRow("audio.max_real_voices")) {
                if (projectBeginSettingsRow("Max Real Voices", audio.maxRealVoices != defaults.maxRealVoices)) {
                    audio.maxRealVoices = defaults.maxRealVoices;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                // SoLoud mixes at most 255 voices at once, the mixer's group buses among them
                const int realVoicesLimit = std::max(1, (int)AudioMixer::maxActiveVoices - (int)AudioMixer::getGroupNames().size());
                ImGui::DragInt("##AudioMaxRealVoices", &audio.maxRealVoices, 1.0f, 1, realVoicesLimit);
                audio.maxRealVoices = std::clamp(audio.maxRealVoices, 1, realVoicesLimit);
                endSettingsRow("Voices mixed at once. Past it the quietest are virtualised (silent until they are loud enough again). "
                               "At most 255 minus the mixer's groups (each group is a voice too).");
            }

            if (settingsui::beginRow("audio.max_voices")) {
                if (projectBeginSettingsRow("Max Voices", audio.maxVoices != defaults.maxVoices)) {
                    audio.maxVoices = defaults.maxVoices;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##AudioMaxVoices", &audio.maxVoices, 1.0f, 1, 1000);
                audio.maxVoices = std::clamp(audio.maxVoices, 1, 1000);
                endSettingsRow("Voices playing at all. Past it the least important (the highest Audio Source Priority, the oldest first) "
                               "is stopped, or the new one does not start when it is the least important.");
            }

            if (settingsui::beginRow("audio.unused_clip_cache")) {
                if (projectBeginSettingsRow("Unused Clip Cache (MiB)", audio.unusedClipCacheMb != defaults.unusedClipCacheMb)) {
                    audio.unusedClipCacheMb = defaults.unusedClipCacheMb;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##AudioUnusedClipCache", &audio.unusedClipCacheMb, 1.0f, 0, 4096);
                audio.unusedClipCacheMb = std::clamp(audio.unusedClipCacheMb, 0, 4096);
                endSettingsRow("Clips no source or voice plays stay loaded up to this many MiB, so switching back to one decodes "
                               "nothing; the least recently used go first. Streamed clips count nothing. 0 drops a clip when "
                               "its last source or voice lets it go. AudioSource.destroySound and AudioSystem.unload free one at once.");
            }

            if (settingsui::beginRow("audio.seed")) {
                if (projectBeginSettingsRow("Random Seed", audio.seed != defaults.seed)) {
                    audio.seed = defaults.seed;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::DragInt("##AudioSeed", &audio.seed, 1.0f, 0, 2147483647);
                audio.seed = std::max(audio.seed, 0);
                endSettingsRow("The seed of Sound Event picks and clip variation in a run without a device, so it repeats. "
                               "A run with a device draws its own at each start.");
            }

            if (settingsui::beginRow("audio.sample_rate")) {
                if (projectBeginSettingsRow("Sample Rate", audio.sampleRate != defaults.sampleRate)) {
                    audio.sampleRate = defaults.sampleRate;
                }
                static const int rates[] = {0, 22050, 44100, 48000};
                static const char* rateNames[] = {"Auto (the device's)", "22050 Hz", "44100 Hz", "48000 Hz"};
                int rateIndex = 0;
                for (int i = 0; i < 4; i++) if (rates[i] == audio.sampleRate) rateIndex = i;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (textfit::combo("##AudioSampleRate", &rateIndex, rateNames, 4)) audio.sampleRate = rates[rateIndex];
                endSettingsRow("The output's sample rate. It applies the next time the audio opens (exports: at start).");
            }

            if (settingsSection("Loudness and Output")) {
                const float loudnessHelpWidth = -helpMarkerWidth();
                auto measurement = [&](const char* key, const char* label, const char* id, float& value, float reset, float minimum, float maximum,
                                       const char* format, const char* help) {
                    if (!settingsui::beginRow(key)) return;
                    if (projectBeginSettingsRow(label, value != reset)) value = reset;
                    ImGui::SetNextItemWidth(loudnessHelpWidth);
                    ImGui::DragFloat(id, &value, 0.1f, minimum, maximum, format);
                    value = std::clamp(value, minimum, maximum);
                    endSettingsRow(help);
                };
                measurement("audio.loudness_target_lufs", "Loudness Target", "##AudioLoudnessTarget", audio.loudnessTargetLufs, defaults.loudnessTargetLufs,
                            -40.0f, -6.0f, "%.1f LUFS", "Measurement only: changing the target changes no sound. The Audio Mixer and the agents read against it.");
                measurement("audio.loudness_tolerance_lu", "Loudness Tolerance", "##AudioLoudnessTolerance", audio.loudnessToleranceLu, defaults.loudnessToleranceLu,
                            0.5f, 10.0f, "%.1f LU", "Measurement only: how far from the target still passes.");
                measurement("audio.true_peak_ceiling_dbtp", "True Peak Ceiling", "##AudioTruePeakCeiling", audio.truePeakCeilingDbtp, defaults.truePeakCeilingDbtp,
                            -12.0f, 0.0f, "%.1f dBTP", "Measurement only: a limiter's Threshold on the Master is what holds it.");

                if (settingsui::beginRow("audio.output_stage")) {
                    if (projectBeginSettingsRow("Output Stage", audio.outputStage != defaults.outputStage)) audio.outputStage = defaults.outputStage;
                    int stage = audio.outputStage == "linear" ? 1 : 0;
                    static const char* stageNames[] = {"Round-off (soft clip, -1.66 dB)", "Linear (hard clip at 0 dBFS)"};
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    if (textfit::combo("##AudioOutputStage", &stage, stageNames, 2)) audio.outputStage = stage == 1 ? "linear" : "roundoff";
                    endSettingsRow("What the output does to the mix. Linear lets a Master limiter's ceiling hold at the device; "
                                   "without a limiter it clips when Master goes over 0 dBFS.");
                }

                if (settingsui::beginRow("audio.ios_session_category")) {
                    if (projectBeginSettingsRow("iOS Audio Session", audio.iosSessionCategory != defaults.iosSessionCategory)) audio.iosSessionCategory = defaults.iosSessionCategory;
                    static const char* sessionValues[] = {"default", "ambient", "solo_ambient", "playback"};
                    static const char* sessionNames[] = {"Default (miniaudio's)", "Ambient", "Solo Ambient", "Playback"};
                    int session = 0;
                    for (int i = 0; i < 4; i++) if (audio.iosSessionCategory == sessionValues[i]) session = i;
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    if (textfit::combo("##AudioIosSession", &session, sessionNames, 4)) audio.iosSessionCategory = sessionValues[session];
                    endSettingsRow("iOS only. Ambient respects the silent switch and mixes with the player's music. "
                                   "Default ignores the switch and interrupts the music.");
                }

                if (settingsui::beginRow("audio.other_apps")) {
                    if (projectBeginSettingsRow("Audio With Other Apps", audio.otherApps != defaults.otherApps)) audio.otherApps = defaults.otherApps;
                    static const char* otherValues[] = {"platform", "mix", "take_over", "lower_others"};
                    static const char* otherNames[] = {"Platform Default", "Mix", "Take Over", "Lower the Others"};
                    int other = 0;
                    for (int i = 0; i < 4; i++) if (audio.otherApps == otherValues[i]) other = i;
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    if (textfit::combo("##AudioOtherApps", &other, otherNames, 4)) audio.otherApps = otherValues[other];
                    endSettingsRow("Android and iOS. Mix: the player's music plays along. Take Over: it stops, and the game is silent while another "
                                   "app has the sound (a call). Lower the Others: it plays quieter while the game is on the screen; on iOS this ignores "
                                   "the silent switch. Platform Default, for projects from before this setting: Android mixes, iOS does what "
                                   "iOS Audio Session says.");
                }
            }

            if (settingsSection("Capture and QA", 0)) {
                for (const AudioQaField& field : audioQaFields()) {
                    if (!settingsui::beginRow(field.key)) continue;
                    const bool changed = field.real ? audio.qa.*field.real != defaults.qa.*field.real : audio.qa.*field.whole != defaults.qa.*field.whole;
                    if (projectBeginSettingsRow(field.label, changed)) {
                        if (field.real) audio.qa.*field.real = defaults.qa.*field.real;
                        else audio.qa.*field.whole = defaults.qa.*field.whole;
                    }
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::PushID(field.key);
                    if (field.real) {
                        ImGui::DragFloat("##value", &(audio.qa.*field.real), 0.1f, (float)field.minimum, (float)field.maximum);
                        audio.qa.*field.real = std::clamp(audio.qa.*field.real, (float)field.minimum, (float)field.maximum);
                    } else {
                        ImGui::DragInt("##value", &(audio.qa.*field.whole), 1.0f, (int)field.minimum, (int)field.maximum);
                        audio.qa.*field.whole = std::clamp(audio.qa.*field.whole, (int)field.minimum, (int)field.maximum);
                    }
                    ImGui::PopID();
                    endSettingsRow((std::string(field.help) + " Changing these does not fix audio; checks report changed thresholds.").c_str());
                }

                if (settingsui::beginRow("audio.qa.music_group")) {
                    if (projectBeginSettingsRow("Music Group", audio.qa.musicGroup != defaults.qa.musicGroup)) {
                        audio.qa.musicGroup = defaults.qa.musicGroup;
                    }
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    char musicGroup[128];
                    std::snprintf(musicGroup, sizeof(musicGroup), "%s", audio.qa.musicGroup.c_str());
                    if (ImGui::InputText("##AudioMusicGroup", musicGroup, sizeof(musicGroup))) audio.qa.musicGroup = musicGroup;
                    endSettingsRow("The mixer group of the game's music, for the silence check. Changing these does not fix audio; checks report changed thresholds.");
                }

                if (settingsui::beginRow("audio.capture_max_seconds")) {
                    if (projectBeginSettingsRow("Capture Max Seconds", audio.captureMaxSeconds != defaults.captureMaxSeconds)) {
                        audio.captureMaxSeconds = defaults.captureMaxSeconds;
                    }
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::DragInt("##AudioCaptureMax", &audio.captureMaxSeconds, 1.0f, 1, 3600);
                    audio.captureMaxSeconds = std::clamp(audio.captureMaxSeconds, 1, 3600);
                    endSettingsRow("Seconds of audio a Play's capture keeps; its events go on being logged after them.");
                }

                if (settingsui::beginRow("audio.capture_keep")) {
                    if (projectBeginSettingsRow("Capture Keep", audio.captureKeep != defaults.captureKeep)) {
                        audio.captureKeep = defaults.captureKeep;
                    }
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::DragInt("##AudioCaptureKeep", &audio.captureKeep, 1.0f, 1, 20);
                    audio.captureKeep = std::clamp(audio.captureKeep, 1, 20);
                    endSettingsRow("Capture sessions kept in the project; the oldest goes first.");
                }

                if (settingsui::beginRow("audio.capture_stems")) {
                    if (projectBeginSettingsRow("Capture Stems", audio.captureStems != defaults.captureStems)) {
                        audio.captureStems = defaults.captureStems;
                    }
                    ImGui::Checkbox("##AudioCaptureStems", &audio.captureStems);
                    endSettingsRow("A capture also writes each mixer group's audio to its own WAV file.");
                }
            }
            ImGui::EndTable();
        }

        // how each platform's exports cook the clips that do not say (a clip's Inspector overrides it)
        if (settingsFoldout("Import Defaults", ImGuiTreeNodeFlags_DefaultOpen)) {
            drawSectionNote("How exports for each platform ship the clips whose import settings do not say. Original ships the file "
                            "as it is; Vorbis re-encodes it as Ogg Vorbis at the same path, and ships the original when that is not "
                            "smaller. Play always plays the source.");
            if (beginSettingsTable("##AudioImportDefaultsTable")) {
                settingsui::platformTabs(m_deviceTierGroup);
                for (size_t p = 0; p < kAudioPlatformCount; p++) {
                    AudioCookValues& values = m_audioSettings.importDefaults[p];
                    const std::string platform = audioPlatformName((AudioPlatform)p);
                    const std::string label = audioPlatformLabel((AudioPlatform)p);
                    const std::string key = "audio.defaults." + platform + ".";
                    if (settingsui::beginRow((key + "compression_format").c_str())) {
                        const char* names[] = {"Built-in (Original)", "Original", "Vorbis"};
                        int index = values.compression ? (int)*values.compression + 1 : 0;
                        drawComboSetting(("Compression Format (" + label + ")").c_str(), ("##AudioCompression" + platform).c_str(), names, 3, index, 0,
                                         "Original ships the file as it is; Vorbis re-encodes it (never bigger).");
                        values.compression = index == 0 ? std::optional<AudioCompression>() : std::optional<AudioCompression>((AudioCompression)(index - 1));
                    }
                    if (settingsui::beginRow((key + "quality").c_str())) {
                        if (projectBeginSettingsRow(("Quality (" + label + ")").c_str(), values.quality.has_value())) values.quality.reset();
                        int quality = values.quality.value_or(AUDIO_QUALITY_DEFAULT);
                        ImGui::SetNextItemWidth(-helpMarkerWidth());
                        if (ImGui::SliderInt(("##AudioQuality" + platform).c_str(), &quality, 0, 100)) values.quality = quality;
                        endSettingsRow("Vorbis quality: libvorbis's quality x 100 (not Unity's scale). Built-in 40; a typical source Ogg is about 50.");
                    }
                    if (settingsui::beginRow((key + "sample_rate_setting").c_str())) {
                        const char* names[] = {"Built-in (Preserve Sample Rate)", "Preserve Sample Rate", "Optimize Sample Rate", "Override Sample Rate"};
                        int index = values.sampleRateSetting ? (int)*values.sampleRateSetting + 1 : 0;
                        drawComboSetting(("Sample Rate Setting (" + label + ")").c_str(), ("##AudioRateSetting" + platform).c_str(), names, 4, index, 0,
                                         "Optimize takes the lowest rate whose lost content stays 60 dB under the clip's strongest band "
                                         "(music: 22050 Hz at least); Override takes Sample Rate. Never raises a rate.");
                        values.sampleRateSetting =
                            index == 0 ? std::optional<SampleRateSetting>() : std::optional<SampleRateSetting>((SampleRateSetting)(index - 1));
                    }
                    if (settingsui::beginRow((key + "sample_rate").c_str())) {
                        const std::vector<unsigned int>& rates = audioSampleRates();
                        std::vector<std::string> texts = {"Built-in (" + std::to_string(AUDIO_SAMPLE_RATE_DEFAULT) + " Hz)"};
                        for (unsigned int rate : rates) texts.push_back(std::to_string(rate) + " Hz");
                        std::vector<const char*> names;
                        for (const std::string& text : texts) names.push_back(text.c_str());
                        int index = 0;
                        if (values.sampleRate) index = (int)(std::find(rates.begin(), rates.end(), *values.sampleRate) - rates.begin()) + 1;
                        // only Override Sample Rate takes it (Unity shows it only then)
                        ImGui::BeginDisabled(values.sampleRateSetting != SampleRateSetting::Override);
                        drawComboSetting(("Sample Rate (" + label + ")").c_str(), ("##AudioSampleRate" + platform).c_str(), names.data(), (int)names.size(),
                                         index, 0, "The rate Override Sample Rate takes; unused by Preserve and Optimize.");
                        ImGui::EndDisabled();
                        values.sampleRate = index == 0 ? std::optional<unsigned int>() : std::optional<unsigned int>(rates[(size_t)index - 1]);
                    }
                }
                ImGui::EndTable();
            }
        }

        ImGui::Spacing();
        if (ImGui::Button(ICON_FA_SLIDERS " Open Audio Mixer")) {
            editor::getEditorHost().openAudioMixerWindow(m_audioMixerBuffer[0] ? m_project->resolveAssetPath(FileUtils::pathFromUtf8(m_audioMixerBuffer)) : fs::path());
        }
        if (m_project && m_project->isAnyScenePlaying()) {
            LoudnessMonitor::get().markVisible();
            const LoudnessMonitor::Reading reading = LoudnessMonitor::get().reading();
            if (reading.momentary) {
                ImGui::Text("Master: %.1f LUFS (target %.1f)", *reading.momentary, m_audioSettings.loudnessTargetLufs);
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", AudioSystem::isInited() ? (std::string("Output: ") + (AudioSystem::isOutputAvailable() ? AudioSystem::getBackendName() : "none (" + AudioSystem::getBackendName() + ")")).c_str() : "");
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawPhysics2DSettings() {
    if (beginSettingsPanel("##Physics2DSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("physics2d.enabled")) {
                if (projectBeginSettingsRow("2D Physics", m_physics2DEnabled != ProjectSettings::defaultPhysics2DEnabled)) {
                    m_physics2DEnabled = ProjectSettings::defaultPhysics2DEnabled;
                }
                ImGui::Checkbox("##Physics2D", &m_physics2DEnabled);
                endSettingsRow("Box2D-based 2D physics. When off, Compile and source builds leave Box2D out, along with any Rigidbody 2D and joints the scenes still use, and the build warns of them. Play and Prebuilt builds always simulate what the scenes use.");
            }
            if (settingsui::beginRow("physics2d.queries_hit_triggers")) {
                if (projectBeginSettingsRow("Queries Hit Triggers", !m_physicsQueries.hitTriggers2D)) {
                    m_physicsQueries.hitTriggers2D = true;
                }
                ImGui::Checkbox("##QueriesHitTriggers2D", &m_physicsQueries.hitTriggers2D);
                endSettingsRow("Whether 2D raycasts, overlaps and shape casts report trigger colliders when their QueryTriggerInteraction is USE_GLOBAL "
                               "(Physics2D.queriesHitTriggers). A query passing IGNORE or COLLIDE decides for itself. Applies to Physics2D.raycast too.");
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("Layer Collision Matrix", ImGuiTreeNodeFlags_DefaultOpen)) {
            drawSectionNote("Rigidbody 2D colliders on layers whose box is cleared pass through each other and report no contacts or triggers. "
                "Scripts change it with Physics2D.ignoreLayerCollision; collider category, mask and group still apply to the checked pairs.");
            if (settingsui::beginRow("physics2d.layer_collision_matrix")) drawLayerCollisionMatrix("##LayerCollisionMatrix2D", m_layerCollision2D);
        }

        if (settingsFoldout("New Scenes", ImGuiTreeNodeFlags_DefaultOpen)) {
            drawSectionNote("The 2D world settings a scene created in this project starts with, in the editor or by a script at runtime. Existing scenes keep their own "
                "(Inspector > Scene > Physics 2D > World).");
            if (beginSettingsTable("##NewScenesTable")) {
                if (settingsui::beginRow("physics2d.new_scene_continuous_chains")) {
                    if (projectBeginSettingsRow("Continuous Chains", m_physics2DNewScenes.continuousChains)) {
                        m_physics2DNewScenes.continuousChains = false;
                    }
                    ImGui::Checkbox("##NewSceneContinuousChains", &m_physics2DNewScenes.continuousChains);
                    endSettingsRow("New scenes start with Continuous Chains on: fast bodies landing on an Edge, Chain or Tilemap Collider 2D "
                                   "outline stop at its surface instead of sinking in for a step. On in new projects; off in projects "
                                   "made before the setting, so their new scenes play as their existing ones.");
                }
                if (settingsui::beginRow("physics2d.new_scene_continuous_pairs")) {
                    if (projectBeginSettingsRow("Continuous Pairs", m_physics2DNewScenes.continuousPairs)) {
                        m_physics2DNewScenes.continuousPairs = false;
                    }
                    ImGui::Checkbox("##NewSceneContinuousPairs", &m_physics2DNewScenes.continuousPairs);
                    endSettingsRow("New scenes start with Continuous Pairs on: two Continuous bodies are swept against each other. On in new "
                                   "projects; off in projects made before the setting, so their new scenes play as their existing ones.");
                }
                ImGui::EndTable();
            }
        }
    }
    endSettingsPanel();
}

// S45 R18: Project Settings > 2D > Sprite Atlas > Mode
void ProjectSettingsWindow::draw2DSettings() {
    if (beginSettingsPanel("##TwoDSettingsPanel")) {
        if (settingsFoldout("Sprite Atlas", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (beginSettingsTable("##SpriteAtlasTable")) {
                if (settingsui::beginRow("sprite_atlas.mode")) {
                    static const char* modes[] = {"Enabled", "Enabled for Builds", "Disabled"};
                    static const char* tokens[] = {"enabled", "enabled_for_builds", "disabled"};
                    int index = 0;
                    for (int i = 0; i < 3; i++) {
                        if (m_spriteAtlasMode == tokens[i]) index = i;
                    }
                    if (projectBeginSettingsRow("Mode", index != 0)) m_spriteAtlasMode = "enabled";
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    if (textfit::combo("##SpriteAtlasMode", &index, modes, 3)) m_spriteAtlasMode = tokens[index];
                    endSettingsRow("Enabled: the editor, Play and builds draw packed sprites from their atlases. Enabled for Builds: the editor "
                                   "and Play draw the sources, builds the atlases. Disabled: no atlas is built or used.");
                }
                ImGui::EndTable();
            }
        }
    }
    endSettingsPanel();
}

// Text turned a quarter left, read bottom to top, from bottomLeft upwards
static void addVerticalText(ImDrawList* drawList, const ImVec2& bottomLeft, ImU32 color, const char* text) {
    const int firstVertex = drawList->VtxBuffer.Size;
    // laid out unclipped, as the clip test would run on the unrotated glyphs; the
    // draw command still clips to the window
    const ImVec4 noClip(-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX);
    drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), bottomLeft, color, text, nullptr, 0.0f, &noClip);
    for (int i = firstVertex; i < drawList->VtxBuffer.Size; i++) {
        ImDrawVert& vertex = drawList->VtxBuffer[i];
        const float dx = vertex.pos.x - bottomLeft.x;
        const float dy = vertex.pos.y - bottomLeft.y;
        vertex.pos = ImVec2(bottomLeft.x + dy, bottomLeft.y - dx);
    }
}

void ProjectSettingsWindow::drawInputSettings() {
    if (beginSettingsPanel("##InputSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("input.actions")) {
                if (projectBeginSettingsRow("Default Actions Asset", !m_inputActionsAsset.empty())) {
                    m_inputActionsAsset.clear();
                }
                const std::string current = m_inputActionsAsset.empty() ? std::string("None") : m_inputActionsAsset.generic_string();
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (settingsui::beginCombo("##InputActionsAsset", current.c_str())) {
                    if (ImGui::Selectable("None", m_inputActionsAsset.empty())) m_inputActionsAsset.clear();
                    for (const fs::path& file : m_inputActionsFiles) {
                        if (ImGui::Selectable(file.generic_string().c_str(), file == m_inputActionsAsset)) m_inputActionsAsset = file;
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("The Input Actions asset Play and the built game load at start (InputActions.loadDefault). "
                    "Window > Input Actions makes and edits one.");
            }

            if (settingsui::beginRow("input.deadzone")) {
                if (projectBeginSettingsRow("Default Deadzone", m_inputDeadzone != ProjectSettings::defaultInputDeadzone)) {
                    m_inputDeadzone = ProjectSettings::defaultInputDeadzone;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::SliderFloat("##InputDeadzone", &m_inputDeadzone, 0.0f, 0.95f, "%.2f");
                endSettingsRow("The radial deadzone of stick and axis bindings of AXIS and VECTOR2 actions that set none of their own.");
            }

            if (settingsui::beginRow("input.simulate_touch_from_mouse")) {
                if (projectBeginSettingsRow("Simulate Touch From Mouse", m_simulateTouchFromMouse)) m_simulateTouchFromMouse = false;
                ImGui::Checkbox("##SimulateTouchFromMouse", &m_simulateTouchFromMouse);
                endSettingsRow("The mouse also acts as finger 0 (onTouchStart, onTouchMove, onTouchEnd beside the mouse events) "
                    "in Play and in desktop and web builds: a touch game plays with a mouse. The Game view's Simulate Touch "
                    "is a per-user preference for testing.");
            }

            if (settingsui::beginRow("input.drag_threshold")) {
                if (projectBeginSettingsRow("Drag Threshold", m_dragThreshold.has_value())) m_dragThreshold.reset();
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                float millimetres = m_dragThreshold.value_or(0.0f);
                if (ImGui::DragFloat("##DragThreshold", &millimetres, 0.05f, 0.0f, Input::maxDragThreshold,
                                     millimetres > 0.0f ? "%.1f mm" : "Off", ImGuiSliderFlags_AlwaysClamp))
                    m_dragThreshold = millimetres;
                endSettingsRow("How far a finger moves on the glass before the UI drags or scrolls instead of clicking, from the "
                    "screen's dpi: the same distance on a phone and on a tablet. Off: 4 UI units (3 dp in HTML UI), which on a "
                    "phone is a fraction of a millimetre. New projects use 1.3 mm. The mouse is not affected.");
            }

            if (settingsui::beginRow("input.linux_touch")) {
                if (projectBeginSettingsRow("Touch Screens on Linux", m_linuxTouch != LinuxTouch::NotChosen)) m_linuxTouch = LinuxTouch::NotChosen;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                int touch = (int)m_linuxTouch;
                if (ImGui::Combo("##LinuxTouch", &touch, "Not Chosen (Mouse Click)\0Mouse Click\0Touches\0")) m_linuxTouch = (LinuxTouch)touch;
                endSettingsRow("What a Linux build gets from a touch screen. Touches: every finger, as on Windows and phones. "
                    "Mouse Click: the first finger is the mouse, for a game that only listens to the mouse. A project that "
                    "chose neither keeps the mouse click, and its Linux export says so.");
            }

            if (settingsui::beginRow("input.mouse_delta")) {
                if (projectBeginSettingsRow("Mouse Delta", !m_rawMouseDelta)) m_rawMouseDelta = true;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (settingsui::beginCombo("##MouseDelta", m_rawMouseDelta ? "Raw" : "Canvas Units")) {
                    if (ImGui::Selectable("Raw", m_rawMouseDelta)) m_rawMouseDelta = true;
                    if (ImGui::Selectable("Canvas Units", !m_rawMouseDelta)) m_rawMouseDelta = false;
                    ImGui::EndCombo();
                }
                endSettingsRow("What Input.getMouseDelta() gives while the mouse is captured. Raw: its own movement, without the "
                    "window's size or the system's acceleration. Canvas Units: a larger window turns slower; projects "
                    "made before this setting keep it. A free pointer always moves in canvas units.");
            }

            if (settingsui::beginRow("input.android_mouse_events")) {
                // (the default is a new project's)
                if (projectBeginSettingsRow("Android Mouse Events", !m_androidMouseEvents.value_or(false))) m_androidMouseEvents = true;
                bool events = m_androidMouseEvents.value_or(false);
                if (ImGui::Checkbox("##AndroidMouseEvents", &events)) m_androidMouseEvents = events;
                endSettingsRow("On Android (phones, tablets, Chromebooks, desktop mode) a mouse or touchpad sends mouse events with "
                    "every button, and no touches: a game that only listens to touches does not hear it. MouseMode.CAPTURED locks its pointer "
                    "(Android 8 and later). Off, a pressed button arrives as a finger's touch and the pointer is never locked. On in new projects; a project from before this setting keeps it off.");
            }

            if (settingsui::beginRow("input.rebinding_overrides")) {
                projectBeginSettingsRow("Rebinding Overrides");
                ImGui::BeginDisabled(m_inputActionsAsset.empty());
                if (ImGui::Button("Reset rebinding overrides")) {
                    // the key the game keeps them under (InputActions::getOverridesKey), in the editor's settings
                    std::error_code ec;
                    const fs::path relative = fs::relative(m_project->getProjectPath() / m_inputActionsAsset, m_project->getAssetsPath(), ec);
                    const std::string path = relative.generic_string();
                    const Guid guid = AssetMap::findGuid(path);
                    const std::string key = "jasperengine.input." + (guid.isNull() ? path : guid.str());
                    UserSettings::removeKey(key.c_str());
                    if (InputActions::isLoaded() && InputActions::getAssetPath() == path)
                        InputActions::resetOverrides();
                    m_inputStatus = "The rebinding saved for " + m_inputActionsAsset.generic_string() + " in this editor is cleared.";
                }
                ImGui::EndDisabled();
                endSettingsRow("Players' rebinding (InputActions.saveOverrides) is kept per asset in the user settings; "
                    "this clears the editor's copy, which Play uses.");
            }

            // Gamepad Cursor: what a UI Document with Gamepad Cursor on gives a pad player (GamepadCursor)
            if (settingsSection("Gamepad Cursor")) {
                const GamepadCursorSettings defaults;
                auto number = [&](const char* key, const char* label, const char* id, float& value, float defaultValue, float minimum,
                                  float maximum, const char* format, const char* help) {
                    if (!settingsui::beginRow(key)) return;
                    if (projectBeginSettingsRow(label, value != defaultValue)) value = defaultValue;
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::DragFloat(id, &value, (maximum - minimum) / 500.0f, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
                    endSettingsRow(help);
                };
                number("input.gamepad_cursor.speed", "Cursor Speed", "##CursorSpeed", m_gamepadCursor.speed, defaults.speed, 0.0f, 5000.0f, "%.0f px/s",
                       "Canvas pixels per second at full stick on a 1080 px tall canvas (scaled by the canvas height). GamepadCursor.speed changes it while the game runs.");
                number("input.gamepad_cursor.acceleration_time", "Acceleration Time", "##CursorAcceleration", m_gamepadCursor.accelerationTime,
                       defaults.accelerationTime, 0.0f, 2.0f, "%.2f s", "Seconds from rest to full speed while the stick stays pushed.");
                number("input.gamepad_cursor.slow_over_controls", "Slow Over Controls", "##CursorSlow", m_gamepadCursor.slowOverControls,
                       defaults.slowOverControls, 0.0f, 1.0f, "%.2f", "Speed factor over buttons, links, form controls and component UI Buttons, for easier aim.");
                number("input.gamepad_cursor.scroll_speed", "Scroll Speed", "##CursorScroll", m_gamepadCursor.scrollSpeed, defaults.scrollSpeed,
                       0.0f, 200.0f, "%.0f lines/s", "Wheel lines per second at full right stick, at the cursor.");
                number("input.gamepad_cursor.deadzone", "Deadzone", "##CursorDeadzone", m_gamepadCursor.deadzone, defaults.deadzone, 0.0f, 0.95f, "%.2f",
                       "The radial deadzone of both sticks for the cursor.");
                if (settingsui::beginRow("input.gamepad_cursor.graphic")) {
                    if (projectBeginSettingsRow("Cursor Graphic", m_gamepadCursorGraphic[0] != '\0')) m_gamepadCursorGraphic[0] = '\0';
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    ImGui::InputTextWithHint("##CursorGraphic", "Built-in arrow", m_gamepadCursorGraphic, sizeof(m_gamepadCursorGraphic));
                    endSettingsRow("A texture (path in the assets folder) drawn as the cursor; empty: the built-in arrow.");
                }
                number("input.gamepad_cursor.size", "Cursor Size", "##CursorSize", m_gamepadCursor.size, defaults.size, 1.0f, 256.0f, "%.0f px",
                       "The cursor's width and height in CSS pixels.");
                if (settingsui::beginRow("input.gamepad_cursor.hot_spot")) {
                    if (projectBeginSettingsRow("Cursor Hot Spot", m_gamepadCursor.hotSpot != defaults.hotSpot)) m_gamepadCursor.hotSpot = defaults.hotSpot;
                    ImGui::SetNextItemWidth(-helpMarkerWidth());
                    float hot[2] = {m_gamepadCursor.hotSpot.x, m_gamepadCursor.hotSpot.y};
                    if (ImGui::DragFloat2("##CursorHotSpot", hot, 0.5f, 0.0f, 256.0f, "%.0f px"))
                        m_gamepadCursor.hotSpot = Vector2(hot[0], hot[1]);
                    endSettingsRow("The point of the graphic that clicks, in CSS pixels from its top-left.");
                }
            }
            ImGui::EndTable();
        }
        if (!m_inputStatus.empty()) drawSectionNote(m_inputStatus.c_str());
        drawInputManagerSection();
    }
    endSettingsPanel();
}

// Project Settings > Animation (S77 R38): stored with the model settings, one undo step on Apply
void ProjectSettingsWindow::drawAnimationSettings() {
    projectDrawSettingsPanel("##AnimationSettingsPanel", [this]() {
        if (settingsui::beginRow("animation.animation_entities")) {
            static const char* const labels[] = {"Always", "Auto"};
            int value = (int)m_modelSettings.animationEntities;
            drawComboSetting("Animation Entities", "##AnimationEntities", labels, 2, value, 0,
                             "When a model is placed in a scene. Always: an Animation entity per clip. Auto: none for a model "
                             "of 5 or more clips, whose clips play through an Animation Player or an Animator. New projects "
                             "start with Auto; a model already placed keeps its setting.");
            m_modelSettings.animationEntities = (AnimationEntitiesMode)value;
        }
    });
}

void ProjectSettingsWindow::drawNavigationSettings() {
    const nav::NavigationSettings defaults;
    nav::NavigationSettings& settings = m_navigation.settings;
    if (beginSettingsPanel("##NavigationSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("navigation.include_in_builds")) {
                if (projectBeginSettingsRow("Include in Builds", !m_navigation.includeInBuilds)) {
                    m_navigation.includeInBuilds = true;
                }
                ImGui::Checkbox("##NavIncludeInBuilds", &m_navigation.includeInBuilds);
                endSettingsRow("Recast/Detour in Compile and source builds. Off strips the library: navmesh bakes, queries and agents "
                    "on navmeshes fail (logged once), and the build warns of the scenes with one; NavGrids keep working. "
                    "Prebuilt builds always have it.");
            }
            if (settingsui::beginRow("navigation.crowd_max_agents")) {
                if (projectBeginSettingsRow("Crowd Max Agents", settings.crowdMaxAgents != defaults.crowdMaxAgents)) {
                    settings.crowdMaxAgents = defaults.crowdMaxAgents;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::InputInt("##NavCrowdMaxAgents", &settings.crowdMaxAgents)) {
                    settings.crowdMaxAgents = std::clamp(settings.crowdMaxAgents, 1, 4096);
                }
                endSettingsRow("Agents of one crowd (one surface and agent type). A crowd grows past it, with a warning.");
            }
            if (settingsui::beginRow("navigation.max_grid_solves_per_tick")) {
                if (projectBeginSettingsRow("Grid Solves per Tick", settings.maxGridSolvesPerTick != defaults.maxGridSolvesPerTick)) {
                    settings.maxGridSolvesPerTick = defaults.maxGridSolvesPerTick;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::InputInt("##NavGridSolves", &settings.maxGridSolvesPerTick)) {
                    settings.maxGridSolvesPerTick = std::clamp(settings.maxGridSolvesPerTick, 1, 4096);
                }
                endSettingsRow("NavGrid path requests solved per fixed tick (in parallel); the rest wait for the next tick.");
            }
            if (settingsui::beginRow("navigation.carve_tiles_per_tick")) {
                if (projectBeginSettingsRow("Carve Tiles Per Tick", settings.carveTilesPerTick != defaults.carveTilesPerTick)) {
                    settings.carveTilesPerTick = defaults.carveTilesPerTick;
                }
                // 0 is Auto: 2, or 4 on desktop with Platform Defaults Per Platform
                bool automatic = settings.carveTilesPerTick == 0;
                if (ImGui::Checkbox("Auto##NavCarveAuto", &automatic)) {
                    settings.carveTilesPerTick = automatic ? 0 : settings.effectiveCarveTilesPerTick();
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(automatic);
                int tiles = settings.effectiveCarveTilesPerTick();
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (ImGui::InputInt("##NavCarveTiles", &tiles) && !automatic) settings.carveTilesPerTick = std::clamp(tiles, 1, 64);
                ImGui::EndDisabled();
                endSettingsRow("Carved tiles each NavMesh Surface rebuilds per fixed tick, the same on every machine. Auto: 4 on "
                    "desktop, 2 on Android, iOS and web.");
            }
            if (settingsui::beginRow("navigation.web_bake_budget_ms")) {
                if (projectBeginSettingsRow("Web Bake Budget", settings.webBakeBudgetMs != defaults.webBakeBudgetMs)) {
                    settings.webBakeBudgetMs = defaults.webBakeBudgetMs;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::SliderFloat("##NavWebBakeBudget", &settings.webBakeBudgetMs, 0.5f, 50.0f, "%.1f ms");
                endSettingsRow("Without worker threads (single-threaded web), a runtime bake runs on the main thread this long per frame.");
            }
            ImGui::EndTable();
        }
        drawSectionNote("Agent types and areas: Window > AI > Navigation (Agents and Areas tabs).");
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawVoxelSettings() {
    if (beginSettingsPanel("##VoxelSettingsPanel")) {
        drawSectionNote("Limits of every Voxel Volume. They lower the limits of the platform a build is for, never raise them; 0 keeps the platform's.");
        if (beginSettingsTable("##SettingsTable")) {
            SettingsContext ctx = rowContext();
            settingsui::registryRow("voxel.max_dimension", ctx, m_rowEdits, 0);
            settingsui::registryRow("voxel.cpu_budget_mb", ctx, m_rowEdits, 0);
            settingsui::registryRow("voxel.mesh_budget_mb", ctx, m_rowEdits, 0);
            settingsui::registryRow("voxel.ignore_dimension_limits", ctx, m_rowEdits, false);
            ImGui::EndTable();
        }
    }
    endSettingsPanel();
}

std::string ProjectSettingsWindow::rowEditsError() const {
    SettingsContext ctx = rowContext();
    for (const auto& [key, value] : m_rowEdits) {
        const SettingRow* row = SettingsRegistry::get().find(key);
        std::string error;
        if (row && row->set && !row->set(ctx, value, false, error)) return row->label + " " + error + " (" + row->page + ").";
    }
    return {};
}

SettingsContext ProjectSettingsWindow::rowContext() const {
    SettingsContext ctx;
    ctx.projectPtr = m_project;
    ctx.playing = m_project && m_project->isAnyScenePlaying();
    return ctx;
}

void ProjectSettingsWindow::drawTitleArtSettings() {
    const TitleArtProjectSettings defaults;
    if (beginSettingsPanel("##TitleArtSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("title_art.auto_bake")) {
                if (projectBeginSettingsRow("Auto Bake", m_titleArt.autoBake != defaults.autoBake)) m_titleArt.autoBake = defaults.autoBake;
                ImGui::Checkbox("##TitleArtAutoBake", &m_titleArt.autoBake);
                endSettingsRow("A Title Art document whose outputs exist rebakes them 500 ms after its last edit (and after an outside "
                               "edit or a change of a font or image it uses). Bakes are not undo steps.");
            }
            if (settingsui::beginRow("title_art.stale_bakes_on_export")) {
                if (projectBeginSettingsRow("Stale Bakes On Export", m_titleArt.staleBakesOnExport != defaults.staleBakesOnExport)) {
                    m_titleArt.staleBakesOnExport = defaults.staleBakesOnExport;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (settingsui::beginCombo("##TitleArtStaleBakes", titleStaleBakesPolicyLabel(m_titleArt.staleBakesOnExport))) {
                    for (TitleStaleBakesPolicy policy : {TitleStaleBakesPolicy::Rebake, TitleStaleBakesPolicy::Warn, TitleStaleBakesPolicy::Fail}) {
                        if (ImGui::Selectable(titleStaleBakesPolicyLabel(policy), policy == m_titleArt.staleBakesOnExport)) m_titleArt.staleBakesOnExport = policy;
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("Outputs that are stale or were never baked when an export starts: Rebake bakes them first, Warn lists "
                               "them in the Console, Fail stops the export naming them.");
            }
            // S81 R58: Realtime and Glyph Atlas titles, per S56 platform group
            auto groupRow = [&](const char* key, const char* label, TitleArtGroupValues& values, const TitleArtGroupValues& defaultValues,
                                float lo, float hi, const char* format, const char* help, double* editor, double editorDefault) {
                if (!settingsui::beginRow(key)) return;
                const bool changed = values != defaultValues || (editor && *editor != editorDefault);
                if (projectBeginSettingsRow(label, changed)) {
                    values = defaultValues;
                    if (editor) *editor = editorDefault;
                }
                const int count = editor ? 4 : 3;
                const char* names[4] = {"Desktop", "Mobile", "Web", "Edit Mode"};
                PlatformFields row(names, count);
                double* fields[4] = {&values.desktop, &values.mobile, &values.web, editor};
                for (int i = 0; i < count; i++) {
                    row.begin(names[i]);
                    float v = (float)*fields[i];
                    if (ImGui::DragFloat((std::string("##") + key + names[i]).c_str(), &v, 0.05f, lo, hi, format)) *fields[i] = std::clamp((double)v, (double)lo, (double)hi);
                    row.end();
                }
                endSettingsRow(help);
            };
            groupRow("title_art.frame_budget_ms", "Frame Budget", m_titleArt.frameBudgetMs, defaults.frameBudgetMs, 0.25f, 16.0f, "%.2f ms",
                     "Estimated GPU and main-thread work a frame may spend on Realtime and Glyph Atlas titles: Desktop, Mobile and Web "
                     "games, and the editor's Edit mode. A render spreads over frames within it; the old image stays meanwhile.",
                     &m_titleArt.editorFrameBudgetMs, defaults.editorFrameBudgetMs);
            groupRow("title_art.release_delay_s", "Release Delay", m_titleArt.releaseDelaySeconds, defaults.releaseDelaySeconds, 0.0f, 600.0f,
                     "%.1f s", "Seconds without a render after which the titles' render targets are freed.", nullptr, 0.0);
            groupRow("title_art.cache_budget_mib", "Cache Budget", m_titleArt.cacheBudgetMiB, defaults.cacheBudgetMiB, 1.0f, 4096.0f,
                     "%.0f MiB", "Memory for images shown before (toggling back to a text renders nothing) and the render caches.", nullptr, 0.0);
            if (settingsui::beginRow("title_art.animation.flipbook_budget_mib")) {
                const bool budgetChanged = m_titleArt.flipbookBudgetMiB != defaults.flipbookBudgetMiB || m_titleArt.flipbookBudgetAndroidEtc2MiB != defaults.flipbookBudgetAndroidEtc2MiB;
                if (projectBeginSettingsRow("Flipbook Budget", budgetChanged)) {
                    m_titleArt.flipbookBudgetMiB = defaults.flipbookBudgetMiB;
                    m_titleArt.flipbookBudgetAndroidEtc2MiB = defaults.flipbookBudgetAndroidEtc2MiB;
                }
                const char* const names[] = {"Desktop", "Mobile", "Android ETC2", "Web"};
                double* values[] = {&m_titleArt.flipbookBudgetMiB.desktop, &m_titleArt.flipbookBudgetMiB.mobile, &m_titleArt.flipbookBudgetAndroidEtc2MiB,
                                    &m_titleArt.flipbookBudgetMiB.web};
                PlatformFields row(names, 4);
                for (int i = 0; i < 4; i++) {
                    row.begin(names[i]);
                    float v = (float)*values[i];
                    if (ImGui::DragFloat((std::string("##flipbudget") + names[i]).c_str(), &v, 0.5f, 1.0f, 4096.0f, "%.0f MiB")) *values[i] = v;
                    row.end();
                }
                endSettingsRow("Baked flipbook pages against these budgets per family: a flipbook over one fails its check.");
            }
            if (settingsui::beginRow("title_art.animation.default_fps")) {
                if (projectBeginSettingsRow("Default Fps", m_titleArt.animationDefaultFps != defaults.animationDefaultFps)) m_titleArt.animationDefaultFps = defaults.animationDefaultFps;
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - helpMarkerWidth());
                ImGui::DragInt("##animfps", &m_titleArt.animationDefaultFps, 0.5f, 1, 120);
                endSettingsRow("The animation fps of new documents.");
            }
            if (settingsui::beginRow("title_art.reference_height")) {
                if (projectBeginSettingsRow("Reference Height", m_titleArt.referenceHeight != defaults.referenceHeight)) {
                    m_titleArt.referenceHeight = defaults.referenceHeight;
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputInt("##TitleArtReferenceHeight", &m_titleArt.referenceHeight);
                m_titleArt.referenceHeight = m_titleArt.referenceHeight <= 0 ? 0 : std::clamp(m_titleArt.referenceHeight, 120, 8192);
                endSettingsRow("The display height Realtime UI titles and their prebaked first images render for. 0: the canvas height.");
            }
            if (settingsui::beginRow("title_art.simulate_export_characters")) {
                if (projectBeginSettingsRow("Simulate Export Characters in Play", m_titleArt.simulateExportCharacters != defaults.simulateExportCharacters)) {
                    m_titleArt.simulateExportCharacters = defaults.simulateExportCharacters;
                }
                ImGui::Checkbox("##TitleArtSimulateCharacters", &m_titleArt.simulateExportCharacters);
                endSettingsRow("In Play, characters outside a Realtime or Glyph Atlas title's Characters set draw as nothing, as in a build.");
            }
            if (settingsui::beginRow("title_art.effects_quality")) {
                const TitleArtEffectsQuality unset = PlatformDefaultValues::defaults(m_project->settings().getPlatformDefaults()).titleEffects;
                if (projectBeginSettingsRow("Effects Quality", m_titleArt.effectsQuality != unset)) m_titleArt.effectsQuality = unset;
                static const char* const groups[3] = {"desktop", "mobile", "web"};
                static const char* const labels[3] = {"Desktop", "Mobile", "Web"};
                PlatformFields row(labels, 3);
                for (int i = 0; i < 3; i++) {
                    bool* full = m_titleArt.effectsQuality.find(groups[i]);
                    row.begin(labels[i]);
                    if (settingsui::beginCombo((std::string("##TitleArtEffects") + groups[i]).c_str(), *full ? "Full" : "Mobile")) {
                        if (ImGui::Selectable("Full", *full)) *full = true;
                        if (ImGui::Selectable("Mobile", !*full)) *full = false;
                        ImGui::EndCombo();
                    }
                    row.end();
                }
                endSettingsRow("The effects of Realtime and Glyph Atlas titles: Full, or Mobile, cheaper versions with fewer steps and "
                               "particles. Full gives finer flames and smoke; it costs a phone's GPU more on each change of a title. Device Tier Low draws Mobile.");
            }
            // S86 R37: the tier of Realtime 3D titles whose Quality Tier is Auto, per platform
            if (settingsui::beginRow("title_art.realtime_3d_quality")) {
                const TitleArtPlatformTiers unset = PlatformDefaultValues::defaults(m_project->settings().getPlatformDefaults()).realtime3DQuality;
                if (projectBeginSettingsRow("Realtime 3D Quality", m_titleArt.realtime3DQuality != unset)) {
                    m_titleArt.realtime3DQuality = unset;
                }
                static const char* const platforms[6] = {"windows", "linux", "macos", "ios", "android", "web"};
                static const char* const labels[6] = {"Windows", "Linux", "macOS", "iOS", "Android", "HTML5"};
                static const char* const tiers[3] = {"high", "medium", "low"};
                static const char* const tierLabels[3] = {"High", "Medium", "Low"};
                PlatformFields row(labels, 6);
                for (int i = 0; i < 6; i++) {
                    std::string* tier = m_titleArt.realtime3DQuality.find(platforms[i]);
                    int current = 0;
                    for (int t = 0; t < 3; t++) if (*tier == tiers[t]) current = t;
                    row.begin(labels[i]);
                    if (settingsui::beginCombo((std::string("##TitleArt3DQuality") + platforms[i]).c_str(), tierLabels[current])) {
                        for (int t = 0; t < 3; t++) {
                            if (ImGui::Selectable(tierLabels[t], t == current)) *tier = tiers[t];
                        }
                        ImGui::EndCombo();
                    }
                    row.end();
                }
                endSettingsRow("The quality tier of Realtime 3D titles whose Quality Tier is Auto, per platform (Windows, Linux, macOS, iOS, "
                               "Android, HTML5). A device tier wins where one applies; GLES3 and WebGL2 draw High as Medium.");
            }
            ImGui::EndTable();
        }
        drawSectionNote("Baked PNGs ship as ordinary textures; a .titleart ships only when a Realtime or Glyph Atlas title reads it.");
    }
    endSettingsPanel();
}

// Project Settings > Time (Unity's): applied before init in builds and at Play start
void ProjectSettingsWindow::drawTimeSettings() {
    if (beginSettingsPanel("##TimeSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("time.fixed_timestep")) {
                if (projectBeginSettingsRow("Fixed Timestep", m_fixedTimestep != ProjectSettings::defaultFixedTimestep))
                    m_fixedTimestep = ProjectSettings::defaultFixedTimestep;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputDouble("##FixedTimestep", &m_fixedTimestep, 0.001, 0.01, "%.6f s");
                m_fixedTimestep = std::clamp(m_fixedTimestep, ProjectSettings::minFixedTimestep, ProjectSettings::maxFixedTimestep);
                endSettingsRow("Seconds per fixed step: onFixedUpdate and physics run at 1 / this rate (Time.fixedDeltaTime; "
                    "default 1/60). A scene's Fixed Timestep (Inspector > Scene > Time) overrides it while it is the main scene.");
            }
            if (settingsui::beginRow("time.maximum_delta_time")) {
                if (projectBeginSettingsRow("Maximum Allowed Timestep", m_maximumDeltaTime != ProjectSettings::defaultMaximumDeltaTime))
                    m_maximumDeltaTime = ProjectSettings::defaultMaximumDeltaTime;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputDouble("##MaximumDeltaTime", &m_maximumDeltaTime, 0.01, 0.1, "%.4f s");
                m_maximumDeltaTime = std::clamp(m_maximumDeltaTime, ProjectSettings::minFixedTimestep, ProjectSettings::maxFixedTimestep);
                endSettingsRow("The longest frame the game is given (Time.maximumDeltaTime; default 0.25 s): a hitch is "
                    "clamped, so physics and scripts never take a huge step.");
            }
            if (settingsui::beginRow("time.smooth_start_frames")) {
                if (projectBeginSettingsRow("Smooth Start Frames", m_smoothStartFrames != 0))
                    m_smoothStartFrames = 0;
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::InputInt("##SmoothStartFrames", &m_smoothStartFrames);
                m_smoothStartFrames = std::clamp(m_smoothStartFrames, 0, ProjectSettings::maxSmoothStartFrames);
                endSettingsRow("Frames after each scene load whose delta is capped at the Fixed Timestep "
                    "(Time.smoothStartFrames; default 0, off): a slow frame then (shaders being made, first draws) is "
                    "slow motion instead of a jump. A load's own time is never game time either way.");
            }
            ImGui::EndTable();
        }
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawUISettings() {
    if (beginSettingsPanel("##UISettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("ui.default_font")) {
                if (projectBeginSettingsRow("Default Font", !m_uiDefaultFont.empty()))
                    m_uiDefaultFont.clear();
                const ImGuiStyle& style = ImGui::GetStyle();
                const float browseWidth = ImGui::CalcTextSize("Browse").x + style.FramePadding.x * 2.0f;
                const float clearWidth = ImGui::CalcTextSize("Clear").x + style.FramePadding.x * 2.0f;
                const float pathWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x - browseWidth - clearWidth - style.ItemSpacing.x * 2.0f - helpMarkerWidth());
                Widgets::pathDisplay("##UIDefaultFontPath", m_uiDefaultFont.empty() ? fs::path("<Engine font>") : fs::path(m_uiDefaultFont),
                                     Vector2(pathWidth, ImGui::GetFrameHeight()));
                ImGui::SameLine();
                if (ImGui::Button("Browse##uidefaultfont")) {
                    const std::string selected = FileDialogs::openFileDialog(m_project->getAssetsPath().string(), FILE_DIALOG_FONT, false);
                    if (!selected.empty()) {
                        std::string path, error;
                        if (m_project->settings().normalizeUIDefaultFont(selected, path, error)) m_uiDefaultFont = path;
                        else Out::error("Default Font: %s", error.c_str());
                    }
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(m_uiDefaultFont.empty());
                if (ImGui::Button("Clear##uidefaultfont")) m_uiDefaultFont.clear();
                ImGui::EndDisabled();
                endSettingsRow("The font of every Text that names none (TextMesh Pro's Default Font Asset): a Text's own font comes first, "
                    "then the game language's font (Localization), then this, then the engine font. Every open scene follows a change; "
                    "builds ship it. TrueType or OpenType only.");
            }
            if (settingsui::beginRow("ui.keyboard_avoidance")) {
                // (the default is a new project's)
                if (projectBeginSettingsRow("Keyboard Avoidance", !m_uiKeyboardAvoidance.value_or(false))) m_uiKeyboardAvoidance = true;
                bool avoid = m_uiKeyboardAvoidance.value_or(false);
                if (ImGui::Checkbox("##UIKeyboardAvoidance", &avoid)) m_uiKeyboardAvoidance = avoid;
                endSettingsRow("While the on-screen keyboard of a phone, a tablet or a mobile browser covers the text field being typed in "
                    "(an Input Field or an HTML UI field), the whole image moves up until the field shows. Layouts do not change. "
                    "Off, the game places its fields itself: Screen.keyboardArea and Engine.onKeyboardAreaChanged say what is covered. "
                    "On in new projects; a project from before this setting keeps it off.");
            }
            ImGui::EndTable();
        }
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawLocalizationSettings() {
    if (beginSettingsPanel("##LocalizationSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("localization.languages")) {
                if (projectBeginSettingsRow("Languages", !m_localization.languages.empty())) m_localization.languages.clear();
                int remove = -1, up = -1;
                for (size_t i = 0; i < m_localization.languages.size(); i++) {
                    ImGui::PushID((int)i);
                    ImGui::TextUnformatted(titleLanguageLabel(m_localization.languages[i]).c_str());
                    if (i > 0) {
                        settingsui::sameLineForButton("Up");
                        if (ImGui::SmallButton("Up")) up = (int)i;
                    }
                    settingsui::sameLineForButton("Remove");
                    if (ImGui::SmallButton("Remove")) remove = (int)i;
                    ImGui::PopID();
                }
                if (remove >= 0) m_localization.languages.erase(m_localization.languages.begin() + remove);
                if (up > 0) std::swap(m_localization.languages[(size_t)up], m_localization.languages[(size_t)up - 1]);
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(160.0f), helpMarkerWidth()));
                ImGui::InputTextWithHint("##LocalizationAdd", "de, pt-BR, zh-Hant", m_localizationInput, sizeof(m_localizationInput));
                settingsui::sameLineForButton("Add");
                std::string error;
                const bool valid = TitleArtLanguage::isValid(m_localizationInput, &error);
                ImGui::BeginDisabled(!valid);
                if (ImGui::Button("Add")) {
                    const std::string code = TitleArtLanguage::canonicalize(m_localizationInput);
                    if (std::find(m_localization.languages.begin(), m_localization.languages.end(), code) == m_localization.languages.end()) {
                        m_localization.languages.push_back(code);
                    }
                    m_localizationInput[0] = '\0';
                }
                ImGui::EndDisabled();
                if (!valid && m_localizationInput[0]) ImGui::TextDisabled("%s", error.c_str());
                endSettingsRow("The languages the game ships, in order. String Table translations, Title Art bakes and fonts of other "
                               "languages are left out of builds with a warning. Empty ships every language of every table and title.");
            }
            if (settingsui::beginRow("localization.default_language")) {
                if (projectBeginSettingsRow("Default Language", !m_localization.defaultLanguage.empty())) m_localization.defaultLanguage.clear();
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                const std::string shown = m_localization.defaultLanguage.empty() ? "Auto (" + m_localization.effectiveDefault() + ")"
                                                                                 : titleLanguageLabel(m_localization.defaultLanguage);
                if (settingsui::beginCombo("##LocalizationDefault", shown.c_str())) {
                    if (ImGui::Selectable("Auto (the first language, else en)", m_localization.defaultLanguage.empty())) m_localization.defaultLanguage.clear();
                    for (const std::string& code : m_localization.languages) {
                        if (ImGui::Selectable(titleLanguageLabel(code).c_str(), code == m_localization.defaultLanguage)) m_localization.defaultLanguage = code;
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("The language shown when none of the device's languages matches a title's, before its source language. "
                               "TitleArt.setLanguage and the device's languages come first.");
            }
            if (settingsui::beginRow("localization.remember_language")) {
                if (projectBeginSettingsRow("Remember Language Choice", !m_localization.rememberLanguage)) m_localization.rememberLanguage = true;
                ImGui::Checkbox("##LocalizationRemember", &m_localization.rememberLanguage);
                endSettingsRow("The language the game sets (Localization.setLanguage, a language menu) is remembered and comes before the "
                               "device's languages at the next start.");
            }
            if (settingsui::beginRow("localization.default_table")) {
                // D-15: the String Table a key without a namespace reads
                if (projectBeginSettingsRow("Default Table", !m_localization.defaultTable.empty())) m_localization.defaultTable.clear();
                const std::string shown = m_localization.defaultTable.empty() ? std::string("Auto (the only String Table)") : m_localization.defaultTable;
                if (settingsui::beginCombo("##LocalizationDefaultTable", shown.c_str())) {
                    if (ImGui::IsWindowAppearing()) {
                        // the tables are read when the list opens, not every frame
                        m_localizationTables.clear();
                        for (const fs::path& owner : l10n::findTables(m_project->getProjectPath())) {
                            l10n::StringTableSet set;
                            std::string ignored;
                            if (l10n::loadSet(m_project->getProjectPath(), owner, set, ignored)) m_localizationTables.push_back(set.table.ns);
                        }
                    }
                    if (ImGui::Selectable("Auto (the only String Table)", m_localization.defaultTable.empty())) m_localization.defaultTable.clear();
                    for (const std::string& ns : m_localizationTables) {
                        if (ImGui::Selectable(ns.c_str(), ns == m_localization.defaultTable)) m_localization.defaultTable = ns;
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("The String Table a key without a namespace reads: Localization.get(\"play\") instead of \"ui.play\".");
            }
            if (settingsui::beginRow("localization.fonts")) {
                if (projectBeginSettingsRow("Language Fonts", !m_localization.fonts.empty())) m_localization.fonts.clear();
                std::string removeLanguage;
                for (const auto& [code, list] : m_localization.fonts) {
                    ImGui::PushID(code.c_str());
                    std::string paths;
                    for (const std::string& path : list) paths += (paths.empty() ? "" : ", ") + path;
                    ImGui::Text("%s: %s", titleLanguageLabel(code).c_str(), paths.c_str());
                    settingsui::sameLineForButton("Remove");
                    if (ImGui::SmallButton("Remove")) removeLanguage = code;
                    ImGui::PopID();
                }
                if (!removeLanguage.empty()) m_localization.fonts.erase(removeLanguage);
                ImGui::SetNextItemWidth(Theme::dpi(80.0f));
                ImGui::InputTextWithHint("##LocalizationFontLanguage", "ja", m_localizationFontLanguage, sizeof(m_localizationFontLanguage));
                settingsui::sameLineFor(Theme::dpi(200.0f));
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(200.0f)));
                ImGui::InputTextWithHint("##LocalizationFontPath", "fonts/NotoSansJP.ttf", m_localizationFontPath, sizeof(m_localizationFontPath));
                settingsui::sameLineForButton("Add Font");
                const bool fontValid = TitleArtLanguage::isValid(m_localizationFontLanguage) && m_localizationFontPath[0];
                ImGui::BeginDisabled(!fontValid);
                if (ImGui::Button("Add Font")) {
                    m_localization.fonts[TitleArtLanguage::canonicalize(m_localizationFontLanguage)].push_back(m_localizationFontPath);
                    m_localizationFontPath[0] = '\0';
                }
                ImGui::EndDisabled();
                endSettingsRow("Fonts per language: an HTML text in that language gets them before the other fallback fonts (Japanese and "
                               "Chinese pages get their own Han glyphs), and a Text whose Font is empty uses the first.");
            }
            ImGui::EndTable();
        }
        drawSectionNote("Titles keep their translations inside the .titleart (Title Designer > Language). Play simulates a device "
                        "language with the Game view's Device > Language.");
    }
    endSettingsPanel();
}

namespace {

    // a text field over a std::string (no imgui_stdlib here)
    // `sameLine`: beside the last field while it fits
    bool dialogueTextField(const char* id, std::string& value, float width, const char* hint = "", bool sameLine = false) {
        width = Theme::dpi(width);
        if (sameLine) settingsui::sameLineFor(width);
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
        ImGui::SetNextItemWidth(settingsui::valueWidth(width));
        if (!ImGui::InputTextWithHint(id, hint, buffer, sizeof(buffer))) return false;
        value = buffer;
        return true;
    }

    // a list of prefixes: name, description, argument hint; Add and Remove
    void dialoguePrefixRows(const char* id, std::vector<DialogueSettings::Prefix>& list) {
        ImGui::PushID(id);
        int remove = -1;
        for (size_t i = 0; i < list.size(); i++) {
            ImGui::PushID(static_cast<int>(i));
            dialogueTextField("##name", list[i].name, 90.0f, "quest");
            dialogueTextField("##description", list[i].description, 170.0f, "description", true);
            dialogueTextField("##hint", list[i].hint, 110.0f, "arguments", true);
            settingsui::sameLineForButton("Remove");
            if (ImGui::SmallButton("Remove")) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) list.erase(list.begin() + remove);
        if (ImGui::SmallButton("Add Prefix")) list.push_back({});
        ImGui::PopID();
    }

}

void ProjectSettingsWindow::drawDialogueSettings() {
    if (beginSettingsPanel("##DialogueSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("dialogue.action_prefixes")) {
                if (projectBeginSettingsRow("Action Prefixes", !m_dialogue.actionPrefixes.empty())) m_dialogue.actionPrefixes.clear();
                dialoguePrefixRows("actions", m_dialogue.actionPrefixes);
                endSettingsRow("The prefixes of the actions game code handles (Dialogue.onAction(\"quest\", ...)): the Dialogue window "
                               "completes them, and the lint warns on a prefix not listed. Empty checks nothing.");
            }
            if (settingsui::beginRow("dialogue.condition_prefixes")) {
                if (projectBeginSettingsRow("Condition Prefixes", !m_dialogue.conditionPrefixes.empty())) m_dialogue.conditionPrefixes.clear();
                dialoguePrefixRows("conditions", m_dialogue.conditionPrefixes);
                endSettingsRow("The prefixes of the conditions game code answers (Dialogue.onCondition), as Action Prefixes.");
            }
            if (settingsui::beginRow("dialogue.variables")) {
                if (projectBeginSettingsRow("Variables", !m_dialogue.variables.empty())) m_dialogue.variables.clear();
                int remove = -1;
                static const char* types[] = {"number", "bool", "string"};
                for (size_t i = 0; i < m_dialogue.variables.size(); i++) {
                    DialogueSettings::Variable& variable = m_dialogue.variables[i];
                    ImGui::PushID(static_cast<int>(i));
                    dialogueTextField("##name", variable.name, 90.0f, "gold");
                    settingsui::sameLineFor(Theme::dpi(80.0f));
                    ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(80.0f)));
                    if (settingsui::beginCombo("##type", variable.type.c_str())) {
                        for (const char* type : types) {
                            if (ImGui::Selectable(type, variable.type == type)) variable.type = type;
                        }
                        ImGui::EndCombo();
                    }
                    dialogueTextField("##default", variable.defaultValue, 80.0f, "default", true);
                    dialogueTextField("##description", variable.description, 130.0f, "description", true);
                    settingsui::sameLineForButton("Remove");
                    if (ImGui::SmallButton("Remove")) remove = static_cast<int>(i);
                    ImGui::PopID();
                }
                if (remove >= 0) m_dialogue.variables.erase(m_dialogue.variables.begin() + remove);
                if (ImGui::SmallButton("Add Variable")) m_dialogue.variables.push_back({});
                endSettingsRow("Game-wide variables ($gold): their default is what a dialogue reads first in Play and in games; the "
                               "lint warns on a variable no dialogue or this list declares.");
            }
            if (settingsui::beginRow("dialogue.speakers")) {
                if (projectBeginSettingsRow("Speakers", !m_dialogue.speakers.empty())) m_dialogue.speakers.clear();
                int remove = -1;
                for (size_t i = 0; i < m_dialogue.speakers.size(); i++) {
                    ImGui::PushID(static_cast<int>(i));
                    dialogueTextField("##id", m_dialogue.speakers[i].id, 110.0f, "guard");
                    dialogueTextField("##key", m_dialogue.speakers[i].displayKey, 170.0f, ("speakers." + m_dialogue.speakers[i].id).c_str(), true);
                    settingsui::sameLineForButton("Remove");
                    if (ImGui::SmallButton("Remove")) remove = static_cast<int>(i);
                    ImGui::PopID();
                }
                if (remove >= 0) m_dialogue.speakers.erase(m_dialogue.speakers.begin() + remove);
                if (ImGui::SmallButton("Add Speaker")) m_dialogue.speakers.push_back({});
                endSettingsRow("The speakers lines name, for the Dialogue window's Speaker field. A line shows the text of "
                               "speakers.<id> when a String Table has it, else the id.");
            }
            ImGui::EndTable();
        }
        drawSectionNote("Dialogues are .dialogue graphs (Create > Dialogue, Window > Dialogue); these lists are for completion "
                        "and the lint, and the variables' defaults.");
    }
    endSettingsPanel();
}

void ProjectSettingsWindow::drawPixelArtSettings() {
    if (beginSettingsPanel("##PixelArtSettingsPanel")) {
        if (beginSettingsTable("##SettingsTable")) {
            if (settingsui::beginRow("pixel_art.enabled")) {
                if (projectBeginSettingsRow("Pixel Art Mode", m_pixelArt.enabled)) m_pixelArt.enabled = false;
                ImGui::Checkbox("##PixelArtMode", &m_pixelArt.enabled);
                endSettingsRow("Sprite images added while on import as pixel art (Point, no mipmaps, lossless), new 2D scenes get a Pixel Perfect "
                    "Camera, the Scene view uses Pixel Zoom, and the Pixel Art Check runs on import and at Play. Changes no other "
                    "setting: Apply Pixel Art Preset converts the project.");
            }
            if (settingsui::beginRow({"graphics.canvas_width", "graphics.canvas_height"})) {
                const std::vector<pixelart::PixelArtScreen>& sizes = pixelart::presetBaseResolutions();
                if (projectBeginSettingsRow("Base Resolution", false)) {}
                std::string current = std::to_string(m_canvasWidth) + "x" + std::to_string(m_canvasHeight);
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(110.0f)));
                if (settingsui::beginCombo("##PixelArtBase", current.c_str())) {
                    for (const pixelart::PixelArtScreen& size : sizes) {
                        const std::string label = std::to_string(size.width) + "x" + std::to_string(size.height);
                        if (ImGui::Selectable(label.c_str(), (int)size.width == m_canvasWidth && (int)size.height == m_canvasHeight)) {
                            m_canvasWidth = size.width;
                            m_canvasHeight = size.height;
                        }
                    }
                    ImGui::EndCombo();
                }
                settingsui::sameLineFor(Theme::dpi(70.0f));
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(70.0f)));
                ImGui::InputInt("##PixelArtBaseW", &m_canvasWidth, 0);
                settingsui::sameLineFor(Theme::dpi(70.0f));
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(70.0f)));
                ImGui::InputInt("##PixelArtBaseH", &m_canvasHeight, 0);
                m_canvasWidth = std::max(m_canvasWidth, 1);
                m_canvasHeight = std::max(m_canvasHeight, 1);
                endSettingsRow("The project canvas (Graphics > Canvas Width and Height): the resolution the art is drawn at. "
                    "320x180 divides every common 16:9 screen exactly.");
            }
            if (settingsui::beginRow("pixel_art.upscale_mode")) {
                static const char* const modes[] = {"Integer (Letterbox)", "Integer (Expand)", "Stretch Fill"};
                int index = (int)m_pixelArt.upscaleMode;
                drawComboSetting("Upscale Mode", "##PixelArtUpscale", modes, 3, index, 0,
                                 "The Upscale Mode a new Pixel Perfect Camera gets (Pixel Art Mode's new 2D scenes and the preset).");
                m_pixelArt.upscaleMode = (PixelUpscaleMode)index;
            }
            if (settingsui::beginRow("graphics.pixels_per_unit")) {
                drawIntSetting("Pixels Per Unit", "##PixelArtPPU", m_pixelsPerUnit, ProjectSettings::defaultPixelsPerUnit, ProjectSettings::minPixelsPerUnit,
                               "Graphics > Pixels Per Unit: texels per world unit of the sprites and tilemaps that take the project's. "
                               "Keep 1 unless the game uses tile units.");
                m_pixelsPerUnit = std::min(m_pixelsPerUnit, ProjectSettings::maxPixelsPerUnit);
            }
            if (settingsui::beginRow("graphics.default_filter_mode")) {
                static const char* const filterNames[] = {"Bilinear", "Point (no filter)"};
                drawComboSetting("Default Filter Mode", "##PixelArtDefaultFilter", filterNames, 2, m_defaultFilterIndex, 0,
                                 "Graphics > Default Filter Mode: what runtime-made textures and new references start with.");
            }
            if (settingsui::beginRow("pixel_art.backdrops")) {
                if (projectBeginSettingsRow("Backdrops", m_pixelArt.backdrops != pixelart::PixelArtSettings::defaultBackdrops()))
                    m_pixelArt.backdrops = pixelart::PixelArtSettings::defaultBackdrops();
                for (size_t i = 0; i < m_pixelArt.backdrops.size() && i < 2; i++) {
                    char buffer[16];
                    snprintf(buffer, sizeof(buffer), "%s", m_pixelArt.backdrops[i].c_str());
                    if (i > 0) settingsui::sameLineFor(Theme::dpi(90.0f));
                    ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(90.0f)));
                    if (ImGui::InputText(i == 0 ? "##BackdropDark" : "##BackdropLight", buffer, sizeof(buffer)) && pixelart::isPixelArtBackdrop(buffer))
                        m_pixelArt.backdrops[i] = buffer;
                }
                endSettingsRow("The project's pixel-art backdrops (#rrggbb): the first dark, the second light. Contact sheets and "
                    "contrast checks draw art on them.");
            }
            if (settingsui::beginRow("palettes.default")) {
                if (projectBeginSettingsRow("Default Palette", !m_defaultPalette.empty())) {
                    m_defaultPalette.clear();
                }
                std::string current = m_defaultPalette.empty() ? std::string("None") : m_defaultPalette;
                for (const auto& [path, name] : m_paletteFiles) {
                    if (path == m_defaultPalette && !name.empty()) current = name + "  (" + path + ")";
                }
                if (const pixelart::BuiltinPalette* builtin = pixelart::findBuiltinPalette(m_defaultPalette)) {
                    if (m_defaultPalette.rfind(pixelart::kBuiltinPrefix, 0) == 0) current = builtin->palette.name + "  (built-in)";
                }
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                if (settingsui::beginCombo("##DefaultPalette", current.c_str(), ImGuiComboFlags_HeightLarge)) {
                    if (ImGui::Selectable("None", m_defaultPalette.empty())) m_defaultPalette.clear();
                    ImGui::SeparatorText("Project");
                    if (m_paletteFiles.empty()) ImGui::TextDisabled("No .palette in the project yet");
                    for (const auto& [path, name] : m_paletteFiles) {
                        const std::string label = (name.empty() ? path : name + "  (" + path + ")") + "##" + path;
                        if (ImGui::Selectable(label.c_str(), path == m_defaultPalette)) m_defaultPalette = path;
                    }
                    ImGui::SeparatorText("Built-in");
                    for (const pixelart::BuiltinPalette& builtin : pixelart::builtinPalettes()) {
                        const std::string alias = pixelart::kBuiltinPrefix + builtin.id;
                        const std::string label = (builtin.palette.name.empty() ? builtin.id : builtin.palette.name) + "##" + alias;
                        if (ImGui::Selectable(label.c_str(), alias == m_defaultPalette)) m_defaultPalette = alias;
                        ImGui::SetItemTooltip("%s: copied to the project's Palettes folder on OK", alias.c_str());
                    }
                    ImGui::EndCombo();
                }
                endSettingsRow("The palette used where none is named: Apply Palette without a palette, the colour picker's "
                    "Snap to Palette, the Palette window's first open and new pixel art. A built-in is copied into the "
                    "project when you press OK.");
            }
            if (settingsui::beginRow("pixel_art.check_on_import")) {
                if (projectBeginSettingsRow("Check on Import", !m_pixelArt.checkOnImport)) m_pixelArt.checkOnImport = true;
                ImGui::Checkbox("##PixelArtCheckImport", &m_pixelArt.checkOnImport);
                endSettingsRow("With Pixel Art Mode on, the Pixel Art Check runs after textures import and logs one Console line.");
            }
            if (settingsui::beginRow("pixel_art.check_on_play")) {
                if (projectBeginSettingsRow("Check on Play", !m_pixelArt.checkOnPlay)) m_pixelArt.checkOnPlay = true;
                ImGui::Checkbox("##PixelArtCheckPlay", &m_pixelArt.checkOnPlay);
                endSettingsRow("With Pixel Art Mode on, the Pixel Art Check runs at Play start and logs one Console line.");
            }
            if (settingsui::beginRow("pixel_art.check_screens")) {
                if (projectBeginSettingsRow("Check Screens", m_pixelArt.checkScreens != pixelart::PixelArtSettings::defaultCheckScreens()))
                    m_pixelArt.checkScreens = pixelart::PixelArtSettings::defaultCheckScreens();
                int removed = -1;
                for (size_t i = 0; i < m_pixelArt.checkScreens.size(); i++) {
                    ImGui::TextUnformatted(m_pixelArt.checkScreens[i].c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton(("x##screen" + std::to_string(i)).c_str())) removed = (int)i;
                }
                if (removed >= 0) m_pixelArt.checkScreens.erase(m_pixelArt.checkScreens.begin() + removed);
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(100.0f), helpMarkerWidth()));
                ImGui::InputTextWithHint("##NewCheckScreen", "1920x1080", m_newCheckScreen, sizeof(m_newCheckScreen));
                settingsui::sameLineForButton("Add##CheckScreen");
                pixelart::PixelArtScreen parsed;
                const bool valid = pixelart::parsePixelArtScreen(m_newCheckScreen, parsed);
                ImGui::BeginDisabled(!valid);
                if (ImGui::SmallButton("Add##CheckScreen")) {
                    m_pixelArt.checkScreens.push_back(m_newCheckScreen);
                    m_newCheckScreen[0] = '\0';
                }
                ImGui::EndDisabled();
                endSettingsRow("The screen sizes the Pixel Art Check lays each scene out on (integer_scale).");
            }
            if (settingsui::beginRow("pixel_art.apply_preset")) {
                projectBeginSettingsRow("Pixel Art Preset", false);
                if (ImGui::Button("Apply Pixel Art Preset...")) {
                    if (!m_presetDialog) {
                        m_presetDialog = std::make_unique<PixelArtPresetDialog>(m_project);
                    }
                    m_presetDialog->open();
                }
                endSettingsRow("Previews every change that converts the project (base resolution, integer scaling, Point filtering, "
                    "Pixel Perfect Cameras, lossless textures) and applies them as one undo step.");
            }
            ImGui::EndTable();
        }
    }
    endSettingsPanel();
    if (m_presetDialog) {
        m_presetDialog->draw();
        // the preset changed the project: the page shows its values again
        if (m_presetDialog->takeApplied()) open(m_project, nullptr);
    }
}

void ProjectSettingsWindow::drawLayerCollisionMatrix(const char* id, LayerCollisionRows& rows) {
    // named layers only, lowest first, as Unity lists them
    std::vector<int> layers;
    std::vector<std::string> names;
    for (int layer = 0; layer < MAX_LAYERS; layer++) {
        const std::string name = TagManager::isBuiltinLayer(layer)
            ? std::string(TagManager::getBuiltinLayerName(layer))
            : TagManager::trimName(m_layerNames[layer]);
        if (!name.empty()) {
            layers.push_back(layer);
            names.push_back(name);
        }
    }
    const int count = static_cast<int>(layers.size());

    ImGui::PushID(id);

    // every layer, named or not, like Unity's buttons
    if (ImGui::Button("Disable All")) {
        rows.fill(LAYER_MASK_NOTHING);
    }
    ImGui::SameLine();
    if (ImGui::Button("Enable All")) {
        rows.fill(LAYER_MASK_EVERYTHING);
    }
    ImGui::Spacing();

    const ImGuiStyle& style = ImGui::GetStyle();
    float labelWidth = 0.0f;
    for (const std::string& name : names) {
        labelWidth = std::max(labelWidth, ImGui::CalcTextSize(name.c_str()).x);
    }
    const float cell = ImGui::GetFrameHeight() + Theme::dpi(2.0f);
    const float headerHeight = labelWidth + style.ItemInnerSpacing.y * 2.0f;
    const float labelColumn = labelWidth + style.ItemSpacing.x * 2.0f;
    const ImVec2 contentSize(labelColumn + count * cell, headerHeight + count * cell);

    // scrolls sideways when 32 named layers do not fit the page
    const float childHeight = contentSize.y + style.ScrollbarSize + style.WindowPadding.y;
    if (ImGui::BeginChild("##Matrix", ImVec2(0, childHeight), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float gridX = origin.x + labelColumn;
        const float gridY = origin.y + headerHeight;
        const ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 highlightColor = ImGui::GetColorU32(ImGuiCol_CheckMark);

        // Row and column of the box under the mouse, highlighted like Unity
        int hoveredRow = -1;
        int hoveredColumn = -1;
        if (ImGui::IsWindowHovered()) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const int column = static_cast<int>(std::floor((mouse.x - gridX) / cell));
            const int row = static_cast<int>(std::floor((mouse.y - gridY) / cell));
            if (mouse.x >= gridX && mouse.y >= gridY && row < count && column >= 0 && column <= count - 1 - row) {
                hoveredRow = row;
                hoveredColumn = column;
            }
        }
        if (hoveredRow >= 0) {
            const ImU32 bandColor = ImGui::GetColorU32(ImGuiCol_HeaderHovered, 0.5f);
            drawList->AddRectFilled(ImVec2(origin.x, gridY + hoveredRow * cell),
                                    ImVec2(gridX + (count - hoveredRow) * cell, gridY + (hoveredRow + 1) * cell), bandColor);
            drawList->AddRectFilled(ImVec2(gridX + hoveredColumn * cell, origin.y),
                                    ImVec2(gridX + (hoveredColumn + 1) * cell, gridY + (count - hoveredColumn) * cell), bandColor);
        }

        // Columns run from the highest layer on the left down to the lowest
        for (int column = 0; column < count; column++) {
            const int index = count - 1 - column;
            const float x = gridX + column * cell + (cell - ImGui::GetFontSize()) * 0.5f;
            addVerticalText(drawList, ImVec2(x, gridY - style.ItemInnerSpacing.y), column == hoveredColumn ? highlightColor : textColor, names[index].c_str());
        }

        for (int row = 0; row < count; row++) {
            const float y = gridY + row * cell;
            const ImVec2 labelSize = ImGui::CalcTextSize(names[row].c_str());
            drawList->AddText(ImVec2(gridX - style.ItemSpacing.x - labelSize.x, y + (cell - labelSize.y) * 0.5f),
                              row == hoveredRow ? highlightColor : textColor, names[row].c_str());

            // row 'row' pairs its layer with itself and every higher layer
            for (int column = 0; column <= count - 1 - row; column++) {
                const int layerA = layers[row];
                const int layerB = layers[count - 1 - column];

                ImGui::SetCursorScreenPos(ImVec2(gridX + column * cell, y + (cell - ImGui::GetFrameHeight()) * 0.5f));
                ImGui::PushID(row * MAX_LAYERS + column);
                bool collide = ((rows[layerA] >> layerB) & 1u) != 0;
                if (ImGui::Checkbox("##Pair", &collide)) {
                    if (collide) {
                        rows[layerA] |= 1u << layerB;
                        rows[layerB] |= 1u << layerA;
                    } else {
                        rows[layerA] &= ~(1u << layerB);
                        rows[layerB] &= ~(1u << layerA);
                    }
                }
                ImGui::SetItemTooltip("%s / %s", names[row].c_str(), names[count - 1 - column].c_str());
                ImGui::PopID();
            }
        }

        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(contentSize);
    }
    ImGui::EndChild();

    ImGui::PopID();
}

void ProjectSettingsWindow::drawScriptingSettings() {
    projectDrawSettingsPanel("##ScriptingSettingsPanel", [this]() {
        if (settingsui::beginRow("scripting.lua_dir")) {
            drawDirectorySetting(
                m_project, "Lua Directory", nullptr, "##LuaPath", "Browse##lua",
                m_luaDir, fs::path(ProjectSettings::defaultLuaDir), true
            );
        }
        if (settingsui::beginRow("scripting.script_dirs")) {
            drawScriptDirsSetting(m_project, m_scriptDirs);
        }

        if (settingsui::beginRow("scripting.cxx_standard")) {
            drawComboSetting("C++ Standard", "##CxxStandard", cxxStandardNames(), cxxStandardCount, m_cxxStandardIndex,
                findCxxStandardIndex(ProjectSettings::defaultCxxStandard),
                "Language standard for C++ scripts in Play and exported games. Saved with the project. "
                "Exports also compile the engine with this standard. "
                "Choose a compatible compiler in Preferences > External Tools: GCC " JASPERENGINE_CXX_FLOOR_GNU
                ", Clang " JASPERENGINE_CXX_FLOOR_CLANG ", Apple Clang " JASPERENGINE_CXX_FLOOR_APPLECLANG
                " or MSVC " JASPERENGINE_CXX_FLOOR_MSVC
                " (Visual Studio 2022) or newer. C++23 exports to Xcode need Xcode 16 or newer.");
        }

        // applied at once, one undo step of the project (it decides what the next refresh writes)
        if (settingsui::beginRow("scripting.changed_property_defaults")) {
            static const char* const modes[] = {"Keep Stored Values", "Follow New Default"};
            const int current = m_project->settings().followsPropertyDefaults() ? 1 : 0;
            int selected = current;
            drawComboSetting("Changed Property Defaults", "##ChangedPropertyDefaults", modes, 2, selected,
                ProjectSettings::newProjectChangedPropertyDefaults == ChangedPropertyDefaults::Keep ? 0 : 1,
                "When a script's code changes a property's default: Keep Stored Values leaves every value the scenes "
                "and prefabs store (as Unity does); Follow New Default moves the values equal to the old default to the "
                "new one (written with the next save) and lists them in the Console. Projects made before this setting follow.");
            if (selected != current) {
                auto* command = new ProjectSettingsValuesCmd(m_project, {{"scripting.changed_property_defaults", selected == 0 ? "keep" : "follow"}},
                                                             "Change Changed Property Defaults");
                command->setNoMerge();
                m_project->getProjectCommandHistory()->addCommand(command);
            }
        }

        // one undo step of the project; a Play started after it runs with it
        if (settingsui::beginRow("scripting.shared_script_modules")) {
            bool shared = m_project->settings().isSharedScriptModules();
            if (projectBeginSettingsRow("Shared Script Modules", shared)) {
                shared = false;
            }
            ImGui::Checkbox("##SharedScriptModules", &shared);
            endSettingsRow(ProjectSettings::sharedScriptModulesText);
            if (shared != m_project->settings().isSharedScriptModules()) {
                auto* command = new ProjectSettingsValuesCmd(m_project, {{"scripting.shared_script_modules", shared}},
                                                             "Change Shared Script Modules");
                command->setNoMerge();
                m_project->getProjectCommandHistory()->addCommand(command);
            }
        }
    });
}

// a key of the debug overlay: none or a key name (InputControlNames)
static void drawDebugKeySetting(const char* label, const char* id, std::string& key, const std::string& defaultKey, const char* tooltip) {
    if (projectBeginSettingsRow(label, key != defaultKey)) {
        key = defaultKey;
    }
    const int code = key.empty() ? D_KEY_UNKNOWN : InputControlNames::parseKey(key);
    const std::string shown = key.empty() ? std::string("None") : (code != D_KEY_UNKNOWN ? InputControlNames::keyName(code) : key);
    ImGui::SetNextItemWidth(-helpMarkerWidth());
    if (settingsui::beginCombo(id, shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("None", key.empty())) key.clear();
        for (const std::string& name : InputControlNames::keyNames()) {
            const bool selected = code != D_KEY_UNKNOWN && InputControlNames::parseKey(name) == code;
            if (ImGui::Selectable(name.c_str(), selected)) key = name;
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    endSettingsRow(tooltip);
}

// Project Settings > Debug: the rows of its reflection table (editor/reflect/DebugReflect.cpp:
// labels, tooltips, the choices of the enums, the buffer size's range), in its groups
void ProjectSettingsWindow::drawDebugSettings() {
    if (beginSettingsPanel("##DebugSettingsPanel")) {
        drawSectionNote("The on-device debug overlay: a log console (filters, search, collapse, stack traces, copy, save, "
            "commands) and an FPS / stats panel, in the editor's Play and in exported games. Scripts turn it on in any "
            "build with DebugOverlay.enabled = true (a remote switch for one tester).");

        DebugSettings defaults;
        DebugSettings& debug = m_debugSettings;

        // Scripts: Debug Draw (docs/specs/script-debugging.md R35)
        for (const char* group : {"Overlay", "Log", "Scripts"}) {
            const std::string tableId = std::string("##Debug") + group + "Table";
            if (!settingsFoldout(group, ImGuiTreeNodeFlags_DefaultOpen) || !beginSettingsTable(tableId.c_str())) continue;
            for (const DebugSettingsNames::SettingKey& entry : DebugSettingsNames::settingKeys()) {
                const reflect::FieldDesc* field = reflect::debugSettingsField(entry.field);
                if (!field || !field->group || std::string(field->group) != group || !settingsui::beginRow(entry.key)) continue;
                const std::string id = std::string("##Debug_") + field->name;
                const char* tooltip = field->tooltip ? field->tooltip : "";
                void* value = field->ref(&debug);
                void* base = field->ref(&defaults);
                if (field->enumDesc) {
                    std::vector<const char*> labels;
                    for (const reflect::EnumItem& item : field->enumDesc->items) labels.push_back(item.label);
                    int index = reflect::readEnum(*field, value);
                    drawComboSetting(field->label, id.c_str(), labels.data(), static_cast<int>(labels.size()), index,
                                     reflect::readEnum(*field, base), tooltip);
                    reflect::writeEnum(*field, value, std::clamp(index, 0, static_cast<int>(labels.size()) - 1));
                } else if (field->drawer && std::string(field->drawer) == "key") {
                    drawDebugKeySetting(field->label, id.c_str(), *static_cast<std::string*>(value), *static_cast<std::string*>(base), tooltip);
                } else if (field->kind == reflect::Kind::Bool) {
                    bool& b = *static_cast<bool*>(value);
                    if (projectBeginSettingsRow(field->label, b != *static_cast<bool*>(base))) b = *static_cast<bool*>(base);
                    ImGui::Checkbox(id.c_str(), &b);
                    endSettingsRow(tooltip);
                } else {
                    unsigned int& u = *static_cast<unsigned int*>(value);
                    int number = static_cast<int>(u);
                    drawIntSetting(field->label, id.c_str(), number, static_cast<int>(*static_cast<unsigned int*>(base)),
                                   static_cast<int>(field->min), tooltip);
                    u = static_cast<unsigned int>(std::clamp(number, static_cast<int>(field->min), static_cast<int>(field->max)));
                }
            }
            ImGui::EndTable();
        }
    }
    endSettingsPanel();
}

std::string ProjectSettingsWindow::newTagError() const {
    const std::string tag = TagManager::trimName(m_newTagBuffer);
    if (tag.empty()) return "Type a tag name";
    if (TagManager::isBuiltinTag(tag) || std::find(m_tags.begin(), m_tags.end(), tag) != m_tags.end()) {
        return "Tag \"" + tag + "\" is already defined";
    }
    return "";
}

int ProjectSettingsWindow::findLayerNameClash(int layer, const std::string& name) const {
    if (name.empty()) return -1;
    for (int other = 0; other < MAX_LAYERS; other++) {
        if (other == layer) continue;
        const std::string otherName = TagManager::isBuiltinLayer(other)
            ? std::string(TagManager::getBuiltinLayerName(other))
            : TagManager::trimName(m_layerNames[other]);
        if (otherName == name) return other;
    }
    return -1;
}

std::string ProjectSettingsWindow::tagsAndLayersError() const {
    for (int layer = 0; layer < MAX_LAYERS; layer++) {
        if (TagManager::isBuiltinLayer(layer)) continue;
        const int clash = findLayerNameClash(layer, TagManager::trimName(m_layerNames[layer]));
        if (clash >= 0) {
            return "User Layer " + std::to_string(layer) + " repeats the name of layer " + std::to_string(clash);
        }
    }
    return "";
}

void ProjectSettingsWindow::drawTagsAndLayersSettings() {
    if (beginSettingsPanel("##TagsAndLayersSettingsPanel")) {
        drawSectionNote("Saved with the project. A GameObject keeps a tag that is removed here, but scripts "
            "can no longer set or compare it. Scripts read layer names through LayerMask.");

        const ImVec4 errorColor(1.0f, 0.45f, 0.35f, 1.0f);
        const float buttonWidth = ImGui::GetFrameHeight();

        if (settingsFoldout("Tags", ImGuiTreeNodeFlags_DefaultOpen) && settingsui::beginRow("tags_and_layers.tags") && beginSettingsTable("##TagsTable")) {
            {
                std::string builtin;
                for (const std::string& tag : TagManager::getBuiltinTags()) builtin += (builtin.empty() ? "" : ", ") + tag;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted("Built-in Tags");
                settingsui::valueColumn();
                textfit::wrappedDisabled(builtin.c_str());
            }

            // Unity's list: user tags by index, - removes one, + adds the name typed below
            int removeIndex = -1;
            for (size_t i = 0; i < m_tags.size(); i++) {
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::Text("Tag %zu", i);
                settingsui::valueColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(m_tags[i].c_str());
                // right-aligned in the cell, like the + below
                ImGui::SameLine();
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - buttonWidth));
                if (ImGui::Button(ICON_FA_MINUS, ImVec2(buttonWidth, 0))) {
                    removeIndex = static_cast<int>(i);
                }
                ImGui::SetItemTooltip("Remove tag \"%s\"", m_tags[i].c_str());
                ImGui::PopID();
            }
            if (removeIndex >= 0) {
                m_tags.erase(m_tags.begin() + removeIndex);
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("New Tag Name");
            settingsui::valueColumn();
            const std::string addError = newTagError();
            ImGui::SetNextItemWidth(-(buttonWidth + ImGui::GetStyle().ItemSpacing.x));
            bool add = ImGui::InputTextWithHint("##NewTagName", "Tag name", m_newTagBuffer, sizeof(m_newTagBuffer),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
            if (add) {
                // keep typing tags one after another
                ImGui::SetKeyboardFocusHere(-1);
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!addError.empty());
            add = ImGui::Button(ICON_FA_PLUS "##AddTag", ImVec2(buttonWidth, 0)) || add;
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s", addError.empty() ? "Add the tag" : addError.c_str());
            if (add && addError.empty()) {
                m_tags.push_back(TagManager::trimName(m_newTagBuffer));
                m_newTagBuffer[0] = '\0';
            }
            if (m_newTagBuffer[0] != '\0' && !addError.empty()) {
                textfit::wrappedColored(errorColor, addError.c_str());
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("Layers", ImGuiTreeNodeFlags_DefaultOpen) && settingsui::beginRow("tags_and_layers.layers") && beginSettingsTable("##LayersTable")) {
            for (int layer = 0; layer < MAX_LAYERS; layer++) {
                ImGui::PushID(layer);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                const bool builtin = TagManager::isBuiltinLayer(layer);
                ImGui::Text(builtin ? "Builtin Layer %d" : "User Layer %d", layer);
                settingsui::valueColumn();
                if (builtin) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextDisabled("%s", TagManager::getBuiltinLayerName(layer));
                } else {
                    char buffer[128];
                    snprintf(buffer, sizeof(buffer), "%s", m_layerNames[layer].c_str());
                    ImGui::SetNextItemWidth(-1);
                    if (ImGui::InputText("##LayerName", buffer, sizeof(buffer))) {
                        m_layerNames[layer] = buffer;
                    }
                    const int clash = findLayerNameClash(layer, TagManager::trimName(m_layerNames[layer]));
                    if (clash >= 0) {
                        ImGui::TextColored(errorColor, "Layer %d already has this name", clash);
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        drawSortingLayersSettings();
    }
    endSettingsPanel();
}

size_t ProjectSettingsWindow::countSortingLayerUses(int32_t id) const {
    size_t uses = 0;
    for (const SceneProject& sceneProject : m_project->getScenes()) {
        Scene* scene = sceneProject.scene;
        if (!scene) continue;
        auto count = [&](auto array) {
            for (size_t i = 0; i < array->size(); i++) {
                if (array->getComponentFromIndex(i).sortingLayer == id) uses++;
            }
        };
        count(scene->getComponentArray<MeshComponent>());
        count(scene->getComponentArray<ParticleSystemComponent>());
        count(scene->getComponentArray<PointsComponent>());
        count(scene->getComponentArray<LineRendererComponent>());
        count(scene->getComponentArray<TrailRendererComponent>());
        count(scene->getComponentArray<SortingGroupComponent>());
    }
    return uses;
}

// Unity's Sorting Layers list: the draw order (first drawn first), Default locked (its name stays,
// it cannot be removed), + adds, - removes (a layer in use asks first), rename inline, drag (or the
// arrows) to reorder. Every edit is one undo step of the project (SortingLayersCmd).
void ProjectSettingsWindow::drawSortingLayersSettings() {
    if (!settingsFoldout("Sorting Layers", ImGuiTreeNodeFlags_DefaultOpen) || !settingsui::beginRow("tags_and_layers.sorting_layers") ||
        !beginSettingsTable("##SortingLayersTable"))
        return;
    const float buttonWidth = ImGui::GetFrameHeight();
    const ImVec4 errorColor(1.0f, 0.45f, 0.35f, 1.0f);
    const std::vector<SortingLayerInfo> layers = SortingLayers::getLayers();
    auto applyLayers = [this](const std::vector<SortingLayerInfo>& changed, const char* description) {
        SortingSettings settings = SortingSettings::current();
        settings.layers = changed;
        if (settings == SortingSettings::current()) return;
        auto* command = new SortingLayersCmd(m_project, settings, description);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    };
    int moveFrom = -1, moveTo = -1;
    int removeIndex = -1;
    for (size_t i = 0; i < layers.size(); i++) {
        const SortingLayerInfo& layer = layers[i];
        const bool isDefault = layer.id == DEFAULT_SORTING_LAYER_ID;
        ImGui::PushID(layer.id);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        // the handle: drag a row onto another to move it there
        ImGui::Selectable((ICON_FA_GRIP_VERTICAL " Layer " + std::to_string(i)).c_str(), false, ImGuiSelectableFlags_None);
        {
            // (a Selectable's rect reaches past its cell by half the item spacing: the probe takes
            // its inside, which the cell's clip contains)
            const ImVec2 half(ImGui::GetStyle().ItemSpacing.x * 0.5f, ImGui::GetStyle().ItemSpacing.y * 0.5f);
            const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
            UIProbe::rect("sorting_layers.row." + std::to_string(i), min.x + half.x, min.y + half.y, max.x - half.x, max.y - half.y);
        }
        if (ImGui::BeginDragDropSource()) {
            const int from = (int)i;
            ImGui::SetDragDropPayload("JE_SORTING_LAYER", &from, sizeof(from));
            ImGui::TextUnformatted(layer.name.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("JE_SORTING_LAYER")) {
                moveFrom = *static_cast<const int*>(payload->Data);
                moveTo = (int)i;
            }
            ImGui::EndDragDropTarget();
        }
        settingsui::valueColumn();
        const float buttons = 3.0f * buttonWidth + 2.0f * ImGui::GetStyle().ItemSpacing.x;
        if (isDefault) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", layer.name.c_str());
            ImGui::SetItemTooltip("Default always exists and keeps its name; move it to change where it draws.");
        } else {
            if (m_sortingLayerRenaming != layer.id)
                snprintf(m_sortingLayerRenameBuffer, sizeof(m_sortingLayerRenameBuffer), "%s", layer.name.c_str());
            char buffer[128];
            snprintf(buffer, sizeof(buffer), "%s", m_sortingLayerRenaming == layer.id ? m_sortingLayerRenameBuffer : layer.name.c_str());
            ImGui::SetNextItemWidth(-buttons - ImGui::GetStyle().ItemSpacing.x);
            if (ImGui::InputText("##SortingLayerName", buffer, sizeof(buffer))) {
                m_sortingLayerRenaming = layer.id;
                snprintf(m_sortingLayerRenameBuffer, sizeof(m_sortingLayerRenameBuffer), "%s", buffer);
            }
            UIProbe::item("sorting_layers.name." + std::to_string(i));
            if (ImGui::IsItemDeactivatedAfterEdit() && m_sortingLayerRenaming == layer.id) {
                // the id stays: renaming rewrites no scene
                const std::string name = TagManager::trimName(m_sortingLayerRenameBuffer);
                const int32_t clash = SortingLayers::nameToId(name);
                if (!name.empty() && name != "Default" && (clash < 0 || clash == layer.id)) {
                    std::vector<SortingLayerInfo> changed = layers;
                    changed[i].name = name;
                    applyLayers(changed, "Rename Sorting Layer");
                }
                m_sortingLayerRenaming = -1;
            }
        }
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - buttons));
        ImGui::BeginDisabled(i == 0);
        if (ImGui::Button(ICON_FA_ARROW_UP, ImVec2(buttonWidth, 0))) { moveFrom = (int)i; moveTo = (int)i - 1; }
        ImGui::EndDisabled();
        UIProbe::item("sorting_layers.up." + std::to_string(i));
        ImGui::SameLine();
        ImGui::BeginDisabled(i + 1 == layers.size());
        if (ImGui::Button(ICON_FA_ARROW_DOWN, ImVec2(buttonWidth, 0))) { moveFrom = (int)i; moveTo = (int)i + 1; }
        ImGui::EndDisabled();
        UIProbe::item("sorting_layers.down." + std::to_string(i));
        ImGui::SameLine();
        ImGui::BeginDisabled(isDefault);
        if (ImGui::Button(ICON_FA_MINUS, ImVec2(buttonWidth, 0))) removeIndex = (int)i;
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", isDefault ? "Default cannot be removed" : "Remove this Sorting Layer");
        UIProbe::item("sorting_layers.remove." + std::to_string(i));
        // a layer still used in the open scenes asks first: its renderers then draw on Default
        if (m_sortingLayerRemoving == layer.id) {
            ImGui::TextColored(errorColor, "%zu renderer(s) in open scenes use \"%s\"; they will draw on Default.", m_sortingLayerRemovingUses,
                               layer.name.c_str());
            if (ImGui::Button("Remove")) {
                std::vector<SortingLayerInfo> changed = layers;
                changed.erase(changed.begin() + (long)i);
                applyLayers(changed, "Remove Sorting Layer");
                m_sortingLayerRemoving = -1;
            }
            UIProbe::item("sorting_layers.confirm_remove");
            settingsui::sameLineForButton("Cancel");
            if (ImGui::Button("Cancel")) m_sortingLayerRemoving = -1;
        }
        ImGui::PopID();
    }
    if (removeIndex >= 0) {
        const SortingLayerInfo& layer = layers[(size_t)removeIndex];
        const size_t uses = countSortingLayerUses(layer.id);
        if (uses > 0) {
            m_sortingLayerRemoving = layer.id;
            m_sortingLayerRemovingUses = uses;
        } else {
            std::vector<SortingLayerInfo> changed = layers;
            changed.erase(changed.begin() + removeIndex);
            applyLayers(changed, "Remove Sorting Layer");
        }
    }
    if (moveFrom >= 0 && moveTo >= 0 && moveFrom != moveTo && moveTo < (int)layers.size()) {
        std::vector<SortingLayerInfo> changed = layers;
        const SortingLayerInfo moved = changed[(size_t)moveFrom];
        changed.erase(changed.begin() + moveFrom);
        changed.insert(changed.begin() + moveTo, moved);
        applyLayers(changed, "Reorder Sorting Layers");
    }

    // + adds the name typed here at the end (drawn last)
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("New Sorting Layer");
    settingsui::valueColumn();
    const std::string name = TagManager::trimName(m_newSortingLayerBuffer);
    const std::string addError = name.empty() ? "Type a name" : (SortingLayers::nameToId(name) >= 0 ? "A Sorting Layer has this name" : "");
    ImGui::SetNextItemWidth(-(buttonWidth + ImGui::GetStyle().ItemSpacing.x));
    bool add = ImGui::InputTextWithHint("##NewSortingLayerName", "Sorting Layer name", m_newSortingLayerBuffer, sizeof(m_newSortingLayerBuffer),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    UIProbe::item("sorting_layers.new_name");
    ImGui::SameLine();
    ImGui::BeginDisabled(!addError.empty());
    add = ImGui::Button(ICON_FA_PLUS "##AddSortingLayer", ImVec2(buttonWidth, 0)) || add;
    ImGui::EndDisabled();
    UIProbe::item("sorting_layers.add");
    ImGui::SetItemTooltip("%s", addError.empty() ? "Add the Sorting Layer (drawn after the others)" : addError.c_str());
    if (add && addError.empty()) {
        std::vector<std::string> names;
        for (const SortingLayerInfo& layer : layers) names.push_back(layer.name);
        names.push_back(name);
        applyLayers(SortingLayers::fromNames(names), "Add Sorting Layer");
        m_newSortingLayerBuffer[0] = '\0';
    }
    ImGui::EndTable();
}

void ProjectSettingsWindow::drawEditorSettings() {
    projectDrawSettingsPanel("##EditorSettingsPanel", [this]() {
        if (settingsui::beginRow("editor.version_control_files")) {
            if (projectBeginSettingsRow("Version Control Files", m_versionControlMetadata != ProjectSettings::defaultVersionControlMetadata)) {
                m_versionControlMetadata = ProjectSettings::defaultVersionControlMetadata;
            }
            ImGui::Checkbox("##VersionControlMetadata", &m_versionControlMetadata);
            endSettingsRow("Keep .gitignore and .gitattributes in the project up to date, so the editor's "
                "working directory, this machine's build settings and each developer's own layout stay out "
                "of the repository. A file the editor did not generate is never replaced, and the lines you "
                "add below the editor's block are kept.");
        }
        // S29: the project's version control (project.yaml versionControl)
        const VcsProjectSettings vcsDefaults;
        if (settingsui::beginRow("editor.vcs.provider")) {
            if (projectBeginSettingsRow("Version Control", m_vcs.provider != vcsDefaults.provider)) m_vcs.provider = vcsDefaults.provider;
            int provider = static_cast<int>(m_vcs.provider);
            const char* providers[] = {"Auto", "Git", "Subversion", "None"};
            ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(160.0f), helpMarkerWidth()));
            if (textfit::combo("##VcsProvider", &provider, providers, 4)) m_vcs.provider = static_cast<vcs::ProviderChoice>(provider);
            endSettingsRow("Auto finds the nearest .git or .svn above the project. None turns the editor's version control off.");
        }
        if (settingsui::beginRow("editor.vcs.lfs")) {
            if (projectBeginSettingsRow("Git LFS", m_vcs.lfs != vcsDefaults.lfs)) m_vcs.lfs = vcsDefaults.lfs;
            ImGui::Checkbox("##VcsLfs", &m_vcs.lfs);
            endSettingsRow("The generated .gitattributes stores images, models, audio and fonts in Git LFS and makes them "
                "lockable, so two people never edit the same binary. Scenes, prefabs and .meta files stay text.");
        }
        if (settingsui::beginRow("editor.vcs.lock_scenes")) {
            if (projectBeginSettingsRow("Lockable Scenes", m_vcs.lockScenes != vcsDefaults.lockScenes)) m_vcs.lockScenes = vcsDefaults.lockScenes;
            ImGui::Checkbox("##VcsLockScenes", &m_vcs.lockScenes);
            endSettingsRow("Scenes and prefabs lockable too. They are no LFS objects: whether a lock on them works depends on "
                "the server (Smart Merge usually makes locks on scenes unnecessary).");
        }


        if (settingsui::beginRow("editor.assets_dir")) {
            drawDirectorySetting(
                m_project, "Assets Directory", nullptr, "##AssetsPath", "Browse##assets",
                m_assetsDir, fs::path(ProjectSettings::defaultAssetsDir)
            );
        }
        // docs/specs/excluded-folders.md: the entries with Remove, and a field that adds one
        if (settingsui::beginRow("editor.excluded_folders")) {
            if (projectBeginSettingsRow("Excluded Folders", !m_excludedFolders.empty())) m_excludedFolders.clear();
            int remove = -1;
            for (size_t i = 0; i < m_excludedFolders.size(); i++) {
                ImGui::PushID(("ExcludedFolder" + std::to_string(i)).c_str());
                ImGui::TextUnformatted(m_excludedFolders[i].c_str());
                settingsui::sameLineForButton("Remove");
                if (ImGui::SmallButton("Remove")) remove = (int)i;
                ImGui::PopID();
            }
            if (remove >= 0) m_excludedFolders.erase(m_excludedFolders.begin() + remove);
            ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(220.0f), helpMarkerWidth()));
            ImGui::InputTextWithHint("##ExcludedFolderInput", "docs", m_excludedFolderInput, sizeof(m_excludedFolderInput));
            settingsui::sameLineForButton("Add##ExcludedFolder");
            std::string error;
            const bool valid = buildglob::isValid(m_excludedFolderInput, error);
            ImGui::BeginDisabled(!valid);
            if (ImGui::Button("Add##ExcludedFolder")) {
                const std::string entry = m_excludedFolderInput;
                if (std::find(m_excludedFolders.begin(), m_excludedFolders.end(), entry) == m_excludedFolders.end()) m_excludedFolders.push_back(entry);
                m_excludedFolderInput[0] = '\0';
            }
            ImGui::EndDisabled();
            if (!valid && m_excludedFolderInput[0]) ImGui::TextDisabled("%s", error.c_str());
            endSettingsRow("Project-relative folders or globs (* within a folder, ** across folders) the editor never scans, watches, "
                "indexes or exports: notes, screenshots, tools. Their files get no asset identity (no .meta). Builds never ship them; "
                "Exclude From Build stays the build-only list.");
        }
    });
    drawAssetLabelsSettings();
}

// Asset Labels (S25 R23): each label's colour, rename and delete. These apply at once, each one
// undo step of the project history (they rewrite the assets' metas and in-file keys), not with OK.
void ProjectSettingsWindow::drawAssetLabelsSettings() {
    if (!settingsFoldout("Asset Labels", ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (!settingsui::beginRow("editor.asset_labels")) return;
    drawSectionNote("Colours, names and removal apply at once and are undoable (Edit > Undo). Label assets with "
                    "the Project window's Labels menu; find them with l:Name in its search.");
    const std::vector<AssetLabels::LabelInfo> labels = m_project->getAssetLabels().labels();
    if (labels.empty()) {
        ImGui::TextDisabled("No labels yet.");
        return;
    }
    if (!beginSettingsTable("##AssetLabelsTable")) return;
    for (const AssetLabels::LabelInfo& label : labels) {
        ImGui::PushID(label.name.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        Vector3 color(0.5f, 0.5f, 0.5f);
        if (AssetLabels::isColor(label.color)) {
            const unsigned int value = static_cast<unsigned int>(std::strtoul(label.color.c_str() + 1, nullptr, 16));
            color = Vector3(((value >> 16) & 0xFF) / 255.0f, ((value >> 8) & 0xFF) / 255.0f, (value & 0xFF) / 255.0f);
        }
        const auto preview = m_labelColorPreview.find(label.name);
        if (preview != m_labelColorPreview.end()) color = preview->second;
        ui::ColorFieldOptions colorOptions;
        colorOptions.alpha = false;
        colorOptions.linearStorage = false;
        colorOptions.label = "Label Color";
        colorOptions.width = ImGui::GetFrameHeight() * 1.5f;
        const ui::EditPhase colorPhase = ui::colorField("##LabelColor", color, colorOptions);
        if (colorPhase == ui::EditPhase::Changing) {
            m_labelColorPreview[label.name] = color;
        } else if (colorPhase == ui::EditPhase::Cancelled) {
            m_labelColorPreview.erase(label.name);
        } else if (colorPhase == ui::EditPhase::Committed && preview != m_labelColorPreview.end()) {
            // the label file is written once, with the colour the window closed on
            const std::string hex = "#" + colormath::toHex(Vector4(preview->second, 1.0f), false);
            m_labelColorPreview.erase(preview);
            const LabelOperations::Result result = LabelOperations::setColor(m_project, label.name, hex);
            if (!result.ok) Out::warning("Asset Labels: %s", result.error.c_str());
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s  (%zu)", label.name.c_str(), label.assets);
        ImGui::SetItemTooltip("%zu asset(s) have this label", label.assets);
        settingsui::valueColumn();
        const bool editing = m_renamingLabel == label.name;
        if (editing) {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
            const bool enter = ImGui::InputText("##LabelName", m_labelNameBuffer, sizeof(m_labelNameBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (ImGui::Button("Rename") || enter) {
                const LabelOperations::Result result = LabelOperations::rename(m_project, label.name, m_labelNameBuffer);
                if (!result.ok) Out::warning("Asset Labels: %s", result.error.c_str());
                m_renamingLabel.clear();
            }
            settingsui::sameLineForButton("Cancel");
            if (ImGui::Button("Cancel")) m_renamingLabel.clear();
        } else {
            if (ImGui::Button("Rename...")) {
                m_renamingLabel = label.name;
                std::snprintf(m_labelNameBuffer, sizeof(m_labelNameBuffer), "%s", label.name.c_str());
            }
            ImGui::SetItemTooltip("Rename it on every asset");
            settingsui::sameLineForButton("Delete");
            if (ImGui::Button("Delete")) {
                const LabelOperations::Result result = LabelOperations::remove(m_project, label.name);
                if (!result.ok) Out::warning("Asset Labels: %s", result.error.c_str());
            }
            ImGui::SetItemTooltip("Take it off every asset (undoable)");
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void ProjectSettingsWindow::drawPlatformsSettings() {
    // Unity's per-platform Player tabs: each adds what its platform needs on top
    // of the shared product settings above.
    // while searching, only the platforms with a matching row
    static const char* const platforms[] = {"Windows", "macOS", "Linux", "iOS", "Android", "Web"};
    if (std::none_of(std::begin(platforms), std::end(platforms), [](const char* name) { return settingsui::sectionVisible(name); })) return;
    settingsui::boldText("Settings for Platform");
    ImGui::Spacing();
    // icons alone where the six names do not fit
    float named = 0.0f;
    for (const char* name : platforms)
        named += ImGui::CalcTextSize(name).x + ImGui::GetFontSize() * 1.6f + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemInnerSpacing.x;
    const bool names = named <= ImGui::GetContentRegionAvail().x;
    if (!ImGui::BeginTabBar("##PlayerPlatformTabs", ImGuiTabBarFlags_FittingPolicyShrink)) return;
    auto platformTab = [names](const char* icon, const char* name) {
        const ImGuiTabItemFlags flags = settingsui::revealingSection(name) ? ImGuiTabItemFlags_SetSelected : 0;
        const bool open = ImGui::BeginTabItem((std::string(icon) + (names ? std::string(" ") + name : std::string()) + "###PlayerTab" + name).c_str(), nullptr, flags);
        if (!names) ImGui::SetItemTooltip("%s", name);
        return open;
    };

    if (settingsui::sectionVisible("Windows") && platformTab(ICON_FA_WINDOW_MAXIMIZE, "Windows")) {
        drawSectionNote("The Default Icon above is embedded into Windows players.");
        if (beginSettingsTable("##WindowsSettingsTable")) {
            drawWindowsSettings();
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    if (settingsui::sectionVisible("macOS") && platformTab(ICON_FA_LAPTOP, "macOS")) {
        drawSectionNote("Bundle settings apply to Apple projects exported as source code. "
            "An Executable Player is a standalone executable, not an .app bundle.");
        if (beginSettingsTable("##MacOSSettingsTable")) {
            drawMacOSSettings();
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    if (settingsui::sectionVisible("Linux") && platformTab(ICON_FA_TERMINAL, "Linux")) {
        if (beginSettingsTable("##LinuxSettingsTable")) {
            drawLinuxSettings();
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    if (settingsui::sectionVisible("iOS") && platformTab(ICON_FA_MOBILE_BUTTON, "iOS")) {
        if (beginSettingsTable("##IOSSettingsTable")) {
            drawIOSSettings();
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    if (settingsui::sectionVisible("Android") && platformTab(ICON_FA_MOBILE_SCREEN_BUTTON, "Android")) {
        if (beginSettingsTable("##AndroidSettingsTable")) {
            drawAndroidSettings();
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    if (settingsui::sectionVisible("Web") && platformTab(ICON_FA_GLOBE, "Web")) {
        if (beginSettingsTable("##WebSettingsTable")) {
            drawWebSettings();
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }

    ImGui::EndTabBar();
}

void ProjectSettingsWindow::drawWebSettings() {
    if (settingsui::beginRow("web.application_name")) {
        drawOverrideSetting("App Name", "##WebAppName", m_webApplicationNameBuffer, inheritedApplicationName(),
            "Title used by the exported web page. Empty means the shared application name.");
    }

    if (settingsui::beginRow("web.favicon")) {
        drawProjectFilePathSetting(m_project, "Favicon", "Browser tab icon for web export.", "##WebFaviconPath",
            "Browse##webfavicon", "Clear##webfavicon", m_webFavicon);
    }
    if (settingsui::beginRow("web.custom_html_shell")) {
        drawProjectFilePathSetting(m_project, "Custom HTML Shell", "Optional web HTML wrapper. The file must contain {{JASPERENGINE_DEFAULT_HTML}} marker.", "##WebHtmlShellPath",
            "Browse##webhtmlshell", "Clear##webhtmlshell", m_webCustomHtmlShell, FILE_DIALOG_ALL);
    }

    if (settingsui::beginRow("web.head_include")) {
        projectBeginSettingsRow("Head Include");
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputTextMultiline("##WebHeadInclude", m_webHeadIncludeBuffer, sizeof(m_webHeadIncludeBuffer), ImVec2(-1, Theme::dpi(80.0f)));
        endSettingsRow("HTML inserted into the <head> section by web export when supported.");
    }

    if (settingsui::beginRow("web.resize_canvas_to_window")) {
        if (projectBeginSettingsRow("Resize Canvas To Window", !m_webResizeCanvasToWindow)) {
            m_webResizeCanvasToWindow = true;
        }
        ImGui::Checkbox("##WebResizeCanvasToWindow", &m_webResizeCanvasToWindow);
        endSettingsRow("Resize the rendering surface to the browser window. Canvas Scaling Mode controls aspect ratio and stretching.");
    }

    if (settingsui::beginRow("web.hide_emscripten_ui")) {
        if (projectBeginSettingsRow("Hide Emscripten UI", m_webHideEmscriptenUI)) {
            m_webHideEmscriptenUI = false;
        }
        ImGui::Checkbox("##WebHideEmscriptenUI", &m_webHideEmscriptenUI);
        endSettingsRow("Hide the standard logo, status, controls and output console. Runtime scripts remain active. Custom HTML elements are not removed.");
    }

    if (settingsui::beginRow("web.viewport_fit_cover")) {
        if (projectBeginSettingsRow("Viewport Fit Cover", !m_webViewportFitCover)) {
            m_webViewportFitCover = true;
        }
        ImGui::Checkbox("##WebViewportFitCover", &m_webViewportFitCover);
        endSettingsRow("Adds viewport-fit=cover to the page's viewport: on phones the page reaches under the notch and the "
                       "safe area comes from env(safe-area-inset-*) (Screen.safeArea, the Safe Area component).");
    }

    if (settingsui::beginRow("web.transparent_canvas")) {
        if (projectBeginSettingsRow("Transparent Canvas", m_webTransparentCanvas)) {
            m_webTransparentCanvas = false;
        }
        ImGui::Checkbox("##WebTransparentCanvas", &m_webTransparentCanvas);
        endSettingsRow("The web page shows through where the scene's background colour has an alpha below 1. Off: the game is "
                       "solid, as in the editor and on every other platform.");
    }

    if (settingsui::beginRow("web.one_step_per_wheel_notch")) {
        if (projectBeginSettingsRow("One Step Per Wheel Notch", !m_webOneStepPerWheelNotch)) {
            m_webOneStepPerWheelNotch = true;
        }
        ImGui::Checkbox("##WebOneStepPerWheelNotch", &m_webOneStepPerWheelNotch);
        endSettingsRow("One notch of the mouse wheel scrolls and zooms as far as on desktop and in Play. Off: four times as far, "
                       "what web builds of older projects did. HTML UI scrolls the same either way.");
    }

    if (settingsui::beginRow("web.max_pixel_ratio")) {
        if (projectBeginSettingsRow("Max Pixel Ratio", m_webMaxPixelRatio != WebProjectSettings::NEW_PROJECT_MAX_PIXEL_RATIO)) {
            m_webMaxPixelRatio = WebProjectSettings::NEW_PROJECT_MAX_PIXEL_RATIO;
        }
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::SliderFloat("##WebMaxPixelRatio", &m_webMaxPixelRatio, 1.0f, WebProjectSettings::PIXEL_RATIO_LIMIT, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        endSettingsRow("The game draws at the screen's own pixels, up to this many a side for one of the page's: phones have 2 to 3.5, "
                       "Retina Macs 2. Each step is sharper and costs the GPU: 2 is up to four times the pixels of 1. At 1, what web builds of older "
                       "projects did, the browser enlarges the picture. Pixel art always draws at the screen's pixels. The Game view shows it on a "
                       "device whose platform is Web.");
    }

    if (settingsui::beginRow("web.canvas_antialiasing")) {
        if (projectBeginSettingsRow("Canvas Antialiasing", m_webCanvasAntialiasing)) {
            m_webCanvasAntialiasing = false;
        }
        ImGui::Checkbox("##WebCanvasAntialiasing", &m_webCanvasAntialiasing);
        endSettingsRow("The browser smooths the edges of a scene without post-processing, which Play and the other platforms do not. "
                       "Off: the scene's MSAA setting decides everywhere. On, what web builds of older projects did, costs memory and "
                       "GPU time, also in scenes that do not show it.");
    }

    if (settingsui::beginRow("web.memory_budget_mb")) {
        if (projectBeginSettingsRow("Memory Budget (MB)", m_webMemoryBudgetMB != 0)) {
            m_webMemoryBudgetMB = 0;
        }
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::DragInt("##WebMemoryBudget", &m_webMemoryBudgetMB, 4.0f, 0, static_cast<int>(WebProjectSettings::maxMemoryBudgetMB),
                       m_webMemoryBudgetMB == 0 ? "Automatic" : "%d", ImGuiSliderFlags_AlwaysClamp);
        endSettingsRow("At 90 % of it the engine clears its caches and calls Device.onLowMemory. A phone's browser reloads a page "
                       "that uses too much, without a warning of its own. Automatic: 768 on phones and tablets, elsewhere all a page may have.");
    }
}

void ProjectSettingsWindow::drawLinuxSettings() {
    if (settingsui::beginRow("linux.application_name")) {
        drawOverrideSetting("App Name", "##LinuxAppName", m_linuxApplicationNameBuffer, inheritedApplicationName(),
            "Linux desktop launcher name. Empty means the shared application name.");
    }

    if (settingsui::beginRow("linux.comment")) {
        projectBeginSettingsRow("Comment");
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputText("##LinuxComment", m_linuxCommentBuffer, sizeof(m_linuxCommentBuffer));
        endSettingsRow("Short description written to the .desktop launcher file.");
    }

    if (settingsui::beginRow("linux.categories")) {
        if (projectBeginSettingsRow("Categories", strcmp(m_linuxCategoriesBuffer, LinuxProjectSettings{}.categories.c_str()) != 0)) {
            snprintf(m_linuxCategoriesBuffer, sizeof(m_linuxCategoriesBuffer), "%s", LinuxProjectSettings{}.categories.c_str());
        }
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputText("##LinuxCategories", m_linuxCategoriesBuffer, sizeof(m_linuxCategoriesBuffer));
        endSettingsRow("Desktop Entry categories. Example: Game;ArcadeGame;");
    }
}

void ProjectSettingsWindow::drawWindowsSettings() {
    if (settingsui::beginRow("windows.product_name")) {
        drawOverrideSetting("Product Name", "##WindowsProductName", m_windowsProductNameBuffer, inheritedApplicationName(),
            "Windows executable metadata. Empty means the shared application name.");
    }

    if (settingsui::beginRow("windows.company_name")) {
        projectBeginSettingsRow("Company Name");
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputText("##WindowsCompanyName", m_windowsCompanyNameBuffer, sizeof(m_windowsCompanyNameBuffer));
        endSettingsRow("Windows executable metadata company name.");
    }

    const std::string inheritedWindowsVersion = ProjectSettings::toFourPartVersion(inheritedApplicationVersion());

    if (settingsui::beginRow("windows.file_version")) {
        drawOverrideSetting("File Version", "##WindowsFileVersion", m_windowsFileVersionBuffer, inheritedWindowsVersion,
            "Windows numeric file version. Empty means the shared version, padded to four parts.");
        drawOverrideWarning(m_windowsFileVersionBuffer, isWindowsVersionValid,
            "Use up to four numbers from 0 to 65535, for example 1.0.0.0.");
        drawWindowsVersionResult(m_windowsFileVersionBuffer);
    }

    if (settingsui::beginRow("windows.product_version")) {
        drawOverrideSetting("Product Version", "##WindowsProductVersion", m_windowsProductVersionBuffer, inheritedWindowsVersion,
            "Windows product version. Empty means the shared version, padded to four parts.");
        drawOverrideWarning(m_windowsProductVersionBuffer, isWindowsVersionValid,
            "Use up to four numbers from 0 to 65535, for example 1.0.0.0.");
        drawWindowsVersionResult(m_windowsProductVersionBuffer);
    }

    // Code Signing (Build Settings > Windows > Code Signing edits the same values, with its checks)
    SettingsContext ctx = rowContext();
    settingsui::registryRow("windows.signing.enabled", ctx, m_rowEdits, false);
    settingsui::registryRow("windows.signing.method", ctx, m_rowEdits, "pfx", {"Certificate file (.pfx)", "Azure Artifact Signing"});
    settingsui::registryRow("windows.signing.certificate", ctx, m_rowEdits, "");
    settingsui::registryRow("windows.signing.password_env", ctx, m_rowEdits, WindowsCodeSigning::kDefaultPasswordEnv);
    settingsui::registryRow("windows.signing.endpoint", ctx, m_rowEdits, "");
    settingsui::registryRow("windows.signing.account_name", ctx, m_rowEdits, "");
    settingsui::registryRow("windows.signing.certificate_profile", ctx, m_rowEdits, "");
    settingsui::registryRow("windows.signing.timestamp_url", ctx, m_rowEdits, "");
    settingsui::registryRow("windows.signing.description", ctx, m_rowEdits, "");
    settingsui::registryRow("windows.signing.description_url", ctx, m_rowEdits, "");
}

void ProjectSettingsWindow::drawMacOSSettings() {
    if (settingsui::beginRow("macos.application_name")) {
        drawOverrideSetting("App Name", "##MacOSAppName", m_macOSApplicationNameBuffer, inheritedApplicationName(),
            "macOS bundle display name. Empty means the shared application name.");
    }

    if (settingsui::beginRow("macos.bundle_identifier")) {
        drawOverrideSetting("Bundle Identifier", "##MacOSBundleIdentifier", m_macOSBundleIdentifierBuffer, prebuiltAppleIdentifier(),
            "CFBundleIdentifier. Empty: a prebuilt build has the one shown, a source export Player's Application Identifier.");
        drawOverrideWarning(m_macOSBundleIdentifierBuffer, isAppleBundleIdentifierValid,
            "Use letters, digits and hyphens, for example com.company.my-game.");
    }

    if (settingsui::beginRow("macos.version_name")) {
        drawOverrideSetting("Version Name", "##MacOSVersionName", m_macOSVersionNameBuffer, inheritedApplicationVersion(),
            "CFBundleShortVersionString. Empty means the shared version.");
        drawOverrideWarning(m_macOSVersionNameBuffer, isAppleVersionValid,
            "Apple accepts at most three numbers, for example 1.0.2.");
    }
    if (settingsui::beginRow("macos.build_number")) {
        drawOverrideSetting("Build Number", "##MacOSBuildNumber", m_macOSBuildNumberBuffer, inheritedApplicationBuild(),
            "CFBundleVersion. Empty means the shared build.");
        drawOverrideWarning(m_macOSBuildNumberBuffer, isAppleBuildValid,
            "Apple accepts at most three numbers, for example 42.");
    }

    if (settingsui::beginRow("macos.icon")) {
        drawProjectFilePathSetting(m_project, "Icon", "macOS application icon source image. Export support depends on the generated Xcode project.", "##MacOSIconPath",
            "Browse##macosicon", "Clear##macosicon", m_macOSIcon);
    }

    if (settingsui::beginRow("macos.high_dpi")) {
        if (projectBeginSettingsRow("High DPI", !m_macOSHighDpi)) {
            m_macOSHighDpi = true;
        }
        ImGui::Checkbox("##MacOSHighDpi", &m_macOSHighDpi);
        endSettingsRow("Allow high-DPI rendering on macOS.");
    }

    drawApplePrivacySection("macos");
}

void ProjectSettingsWindow::drawIOSSettings() {
    settingsui::subRow("Orientation");
    ImGui::TextDisabled("From Player > Resolution and Presentation");
    endSettingsRow("Default Orientation and Allowed Orientations for Auto Rotation are shared by Android and iOS.");

    if (settingsui::beginRow("ios.application_name")) {
        drawOverrideSetting("App Name", "##IOSAppName", m_iosApplicationNameBuffer, inheritedApplicationName(),
            "iOS bundle display name. Empty means the shared application name.");
    }

    if (settingsui::beginRow("ios.bundle_identifier")) {
        drawOverrideSetting("Bundle Identifier", "##IOSBundleIdentifier", m_iosBundleIdentifierBuffer, prebuiltAppleIdentifier(),
            "CFBundleIdentifier. Empty: a prebuilt build has the one shown, a source export Player's Application Identifier.");
        drawOverrideWarning(m_iosBundleIdentifierBuffer, isAppleBundleIdentifierValid,
            "Use letters, digits and hyphens, for example com.company.my-game.");
    }

    if (settingsui::beginRow("ios.version_name")) {
        drawOverrideSetting("Version Name", "##IOSVersionName", m_iosVersionNameBuffer, inheritedApplicationVersion(),
            "CFBundleShortVersionString. Empty means the shared version.");
        drawOverrideWarning(m_iosVersionNameBuffer, isAppleVersionValid,
            "Apple accepts at most three numbers, for example 1.0.2.");
    }
    if (settingsui::beginRow("ios.build_number")) {
        drawOverrideSetting("Build Number", "##IOSBuildNumber", m_iosBuildNumberBuffer, inheritedApplicationBuild(),
            "CFBundleVersion. Empty means the shared build.");
        drawOverrideWarning(m_iosBuildNumberBuffer, isAppleBuildValid,
            "Apple accepts at most three numbers, for example 42.");
    }

    if (settingsui::beginRow("ios.icon")) {
        drawProjectFilePathSetting(m_project, "Icon", "iOS application icon source image. Export support depends on the generated Xcode project.", "##IOSIconPath",
            "Browse##iosicon", "Clear##iosicon", m_iosIcon);
    }

    if (settingsui::beginRow("ios.hide_status_bar")) {
        if (projectBeginSettingsRow("Hide Status Bar", !m_iosHideStatusBar)) {
            m_iosHideStatusBar = true;
        }
        ImGui::Checkbox("##IOSHideStatusBar", &m_iosHideStatusBar);
        endSettingsRow("Hide the iOS status bar while the app runs.");
    }

    if (settingsui::beginRow("ios.team_id")) {
        projectBeginSettingsRow("Team ID");
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputTextWithHint("##IOSTeamId", "ABCDE12345", m_iosTeamIdBuffer, sizeof(m_iosTeamIdBuffer));
        endSettingsRow("The Apple Developer team that signs device builds (Xcode's DEVELOPMENT_TEAM). The simulator needs none.");
    }

    if (settingsui::beginRow("ios.export_method")) {
        if (projectBeginSettingsRow("Export Method", m_iosExportMethodIndex != 0)) m_iosExportMethodIndex = 0;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        textfit::combo("##IOSExportMethod", &m_iosExportMethodIndex, iosExportMethods, IM_ARRAYSIZE(iosExportMethods));
        endSettingsRow("How xcodebuild -exportArchive makes the .ipa on a Mac (development, ad-hoc, app-store, enterprise).");
    }

    if (settingsui::beginRow("ios.hide_home_indicator")) {
        if (projectBeginSettingsRow("Hide Home Indicator", !m_iosHideHomeIndicator)) {
            m_iosHideHomeIndicator = true;
        }
        ImGui::Checkbox("##IOSHideHomeIndicator", &m_iosHideHomeIndicator);
        endSettingsRow("Request hiding the iOS home indicator.");
    }

    if (settingsui::beginRow("ios.supports_high_refresh_rate")) {
        if (projectBeginSettingsRow("High Refresh Rate", !m_iosSupportsHighRefreshRate)) {
            m_iosSupportsHighRefreshRate = true;
        }
        ImGui::Checkbox("##IOSHighRefreshRate", &m_iosSupportsHighRefreshRate);
        endSettingsRow("Allow 120 Hz displays when supported.");
    }

    drawApplePrivacySection("ios");
}

void ProjectSettingsWindow::drawAndroidSettings() {
    AndroidProjectSettings defaults;

    if (settingsui::beginRow("android.application_name")) {
        drawOverrideSetting("App Name", "##AndroidAppName", m_androidApplicationNameBuffer, inheritedApplicationName(),
            "Android launcher label. Empty means the shared application name.");
    }

    if (settingsui::beginRow("android.package_name")) {
        drawOverrideSetting("Package Name", "##AndroidPackageName", m_androidPackageNameBuffer, inheritedApplicationIdentifier(),
            "Android applicationId. Empty means the shared identifier.");
        drawOverrideWarning(m_androidPackageNameBuffer, isJavaPackageNameValid,
            "Use a Java package name, for example com.company.game.");
    }

    if (settingsui::beginRow("android.version_code")) {
        drawOverrideSetting("Version Code", "##AndroidVersionCode", m_androidVersionCodeBuffer, inheritedApplicationBuild(),
            "Integer version used by Android and stores. Empty means the shared build.");
        drawOverrideWarning(m_androidVersionCodeBuffer, isAndroidVersionCodeValid,
            "Use a whole number from 1 to 2100000000.");
    }

    if (settingsui::beginRow("android.version_name")) {
        drawOverrideSetting("Version Name", "##AndroidVersionName", m_androidVersionNameBuffer, inheritedApplicationVersion(),
            "Visible version string. Empty means the shared version.");
    }

    if (settingsui::beginRow({"android.launcher_icon", "android.adaptive_icon_foreground", "android.adaptive_icon_background"})) {
        projectBeginSettingsRow("Launcher Icons");
        ImGui::TextWrapped("PNG recommended. Adaptive icon requires foreground and background images.");
        endSettingsRow("Android launcher icon resources. If adaptive foreground and background are set, the export creates an adaptive icon. Otherwise Launcher Icon is used.");
    }

    if (settingsui::beginRow("android.launcher_icon")) {
        drawProjectFilePathSetting(m_project, "Launcher Icon", "Fallback launcher icon. Square PNG recommended.", "##AndroidLauncherIconPath",
            "Browse##androidlaunchericon", "Clear##androidlaunchericon", m_androidLauncherIcon);
    }
    if (settingsui::beginRow("android.adaptive_icon_foreground")) {
        drawProjectFilePathSetting(m_project, "Adaptive Foreground", "Adaptive icon foreground image.", "##AndroidAdaptiveIconForegroundPath",
            "Browse##androidadaptiveforeground", "Clear##androidadaptiveforeground", m_androidAdaptiveIconForeground);
    }
    if (settingsui::beginRow("android.adaptive_icon_background")) {
        drawProjectFilePathSetting(m_project, "Adaptive Background", "Adaptive icon background image.", "##AndroidAdaptiveIconBackgroundPath",
            "Browse##androidadaptivebackground", "Clear##androidadaptivebackground", m_androidAdaptiveIconBackground);
    }

    if (settingsui::beginRow("android.min_sdk")) {
        drawIntSetting("Min SDK", "##AndroidMinSdk", m_androidMinSdk, static_cast<int>(defaults.minSdk), static_cast<int>(AndroidProjectSettings::MIN_SDK_FLOOR),
            "Lowest Android API level the exported project supports (24 or higher).");
    }
    if (settingsui::beginRow("android.target_sdk")) {
        drawIntSetting("Target SDK", "##AndroidTargetSdk", m_androidTargetSdk, static_cast<int>(defaults.targetSdk), 1,
            "Android API level the app declares as its target.");
        m_androidTargetSdk = std::max(m_androidTargetSdk, m_androidMinSdk);
    }

    settingsui::subRow("Orientation");
    ImGui::TextDisabled("From Player > Resolution and Presentation");
    endSettingsRow("Default Orientation and Allowed Orientations for Auto Rotation are shared by Android and iOS.");

    if (settingsui::beginRow("android.internet_access")) {
        drawComboSetting("Internet Access", "##AndroidInternetAccess", androidInternetAccessNames, androidInternetAccessCount,
            m_androidInternetAccessIndex, defaults.internetAccess == AndroidInternetAccess::Require ? 1 : 0,
            "Auto adds INTERNET for HTTP or sockets in Lua or C++ at export. Require always adds it.");
    }

    if (settingsui::beginRow("android.abis")) {
        projectBeginSettingsRow("Architectures");
        ImGui::Checkbox("armeabi-v7a", &m_androidAbiArmeabiV7a);
        ImGui::Checkbox("arm64-v8a", &m_androidAbiArm64V8a);
        ImGui::Checkbox("x86_64", &m_androidAbiX86_64);
        endSettingsRow("Native CPU architectures included in the APK.");
        if (!hasAndroidAbiSelection(m_androidAbiArmeabiV7a, m_androidAbiArm64V8a, m_androidAbiX86_64)) {
            textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Select at least one architecture.");
        }
    }

    if (settingsui::beginRow("android.permissions")) {
        projectBeginSettingsRow("Permissions");
        if (ImGui::SmallButton("None##AndroidPermissionsNone")) {
            m_androidPermissions.clear();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Game Defaults##AndroidPermissionsGameDefaults")) {
            m_androidPermissions.clear();
            m_androidPermissions.insert("internet");
            m_androidPermissions.insert("access_network_state");
            m_androidPermissions.insert("vibrate");
        }

        ImGui::BeginChild("##AndroidPermissionsList", ImVec2(0, Theme::dpi(170.0f)), ImGuiChildFlags_Borders);
        for (int i = 0; i < androidPermissionCount; i++) {
            const AndroidPermissionInfo& permission = androidPermissionInfos[i];
            bool enabled = m_androidPermissions.count(permission.key) > 0;
            std::string label = std::string(permission.manifestName) + "##AndroidPermission_" + permission.key;
            if (ImGui::Checkbox(label.c_str(), &enabled)) {
                if (enabled) {
                    m_androidPermissions.insert(permission.key);
                } else {
                    m_androidPermissions.erase(permission.key);
                }
            }
        }
        ImGui::EndChild();
        endSettingsRow("Android permissions written to AndroidManifest.xml. For LAN games targeting API 37 or later, select "
            "ACCESS_LOCAL_NETWORK and call Network.requestLocalNetworkPermission() in Lua. Select CHANGE_WIFI_MULTICAST_STATE "
            "to receive UDP multicast over Wi-Fi. Other permissions may also require runtime approval.");
    }

    if (settingsui::beginRow("android.allow_backup")) {
        if (projectBeginSettingsRow("Application Options", m_androidAllowBackup != defaults.allowBackup)) {
            m_androidAllowBackup = defaults.allowBackup;
        }

        ImGui::Checkbox("Allow Backup", &m_androidAllowBackup);
        ImGui::SetItemTooltip("Maps to android:allowBackup.");
        endSettingsRow("Android application/activity behavior. Keep Screen On is in Player > Resolution and Presentation.");
    }

    if (settingsui::beginRow("android.fullscreen")) {
        if (projectBeginSettingsRow("Screen Options", m_androidFullscreen != defaults.fullscreen)) {
            m_androidFullscreen = defaults.fullscreen;
        }

        ImGui::Checkbox("Fullscreen", &m_androidFullscreen);
        ImGui::SetItemTooltip("Uses the fullscreen Android theme and hides system bars in MainActivity.");
        endSettingsRow("Android screen/window behavior.");
    }

    if (settingsui::beginRow("android.end_process_on_quit")) {
        if (projectBeginSettingsRow("End Process On Quit", m_androidEndProcessOnQuit != defaults.endProcessOnQuit)) {
            m_androidEndProcessOnQuit = defaults.endProcessOnQuit;
        }

        ImGui::Checkbox("##EndProcessOnQuit", &m_androidEndProcessOnQuit);
        ImGui::SetItemTooltip("On: once the game quits (Application.Quit), its process ends, so every launch starts fresh (init runs once a "
                              "process). Background work of SDKs and any Service of the app end with it: turn it off if an SDK needs the "
                              "process to stay. Home, the task switcher and a system kill never end it.");
        endSettingsRow("What happens to the Android process after the game quits.");
    }

    if (settingsui::beginRow("android.package_format")) {
        if (projectBeginSettingsRow("Package Format", m_androidPackageFormatIndex != 0)) m_androidPackageFormatIndex = 0;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        textfit::combo("##AndroidPackageFormat", &m_androidPackageFormatIndex, androidPackageFormatLabels, IM_ARRAYSIZE(androidPackageFormatLabels));
        endSettingsRow("What Build makes. App Bundle: for Google Play, which serves each device only its ABI's libraries "
                       "(bundletool is downloaded once). One APK per ABI: installable files, each with one ABI's libraries. "
                       "Universal APK: one installable file with every selected ABI's libraries (several times the download).");
    }

    if (settingsui::beginRow("android.debug_symbols")) {
        if (projectBeginSettingsRow("Debug Symbols", m_androidDebugSymbolsIndex != 0)) m_androidDebugSymbolsIndex = 0;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        textfit::combo("##AndroidDebugSymbols", &m_androidDebugSymbolsIndex, androidDebugSymbolsLabels, IM_ARRAYSIZE(androidDebugSymbolsLabels));
        endSettingsRow("What a release App Bundle carries for Google Play's crash reports. Debugging: function names, files and lines "
                       "(the largest upload). Public: function names. Disabled: addresses only. Every build keeps the full symbols "
                       "in .jasperengine/symbols, which Publish copies. No effect on a prebuilt player's build: its bundle carries no "
                       "symbols (the player's are a download of their own), nor on APKs and Development Builds.");
    }

    if (settingsui::beginRow("android.keystore_path")) {
        drawProjectFilePathSetting(m_project, "Keystore", "The keystore that signs release builds. Its passwords are asked when you build "
            "(or JASPER_ANDROID_KS_PASS / JASPER_ANDROID_KEY_PASS) and never saved. None: the debug keystore signs it.",
            "##AndroidKeystorePath", "Browse##androidkeystore", "Clear##androidkeystore", m_androidKeystorePath, FILE_DIALOG_ALL);
    }

    if (settingsui::beginRow("android.keystore_alias")) {
        ImGui::BeginDisabled(m_androidKeystorePath.empty());
        projectBeginSettingsRow("Key Alias");
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputTextWithHint("##AndroidKeystoreAlias", "upload", m_androidKeystoreAliasBuffer, sizeof(m_androidKeystoreAliasBuffer));
        endSettingsRow("The key of the keystore that signs the build.");
        ImGui::EndDisabled();
    }

    if (settingsui::beginRow("android.allowed_signing_certificates")) {
        // the digest being typed; added once it is one
        static char certificateInput[96] = "";
        std::vector<std::string> certificates = m_project->settings().getAndroidProjectSettings().allowedSigningCertificates;
        if (projectBeginSettingsRow("Allowed Signing Certificates", !certificates.empty())) certificates.clear();
        int remove = -1;
        for (size_t i = 0; i < certificates.size(); i++) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TextUnformatted(certificates[i].c_str());
            settingsui::sameLineForButton("Remove");
            if (ImGui::SmallButton("Remove")) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) certificates.erase(certificates.begin() + remove);
        ImGui::SetNextItemWidth(-helpMarkerWidth() - ImGui::CalcTextSize("Add").x - ImGui::GetStyle().FramePadding.x * 2.0f -
                                ImGui::GetStyle().ItemSpacing.x);
        ImGui::InputTextWithHint("##AllowedCertificate", "SHA-256 digest (64 hex characters)", certificateInput, sizeof(certificateInput));
        ImGui::SameLine();
        std::string digest;
        for (char c : std::string(certificateInput))
            if (c != ':' && c != ' ') digest.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        const bool valid = digest.size() == 64 && std::all_of(digest.begin(), digest.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Add##AllowedCertificate")) {
            if (std::find(certificates.begin(), certificates.end(), digest) == certificates.end()) certificates.push_back(digest);
            certificateInput[0] = '\0';
        }
        ImGui::EndDisabled();
        if (certificates != m_project->settings().getAndroidProjectSettings().allowedSigningCertificates)
            applySizeBudgetValue(m_project, "android.allowed_signing_certificates", mcp::Json(certificates), "Change Allowed Signing Certificates");
        endSettingsRow("With Protect Content, an Android build runs only when installed with one of these certificates, so a "
                       "repackaged APK cannot read its content. The keystore the build signs with is added for you. With Play App "
                       "Signing, add Google's app signing certificate too (Play Console > Test and release > App integrity), or no "
                       "player can start the game. Paste the SHA-256 digest; keytool's colons are removed.");
    }

    if (settingsui::beginRow("android.debug_package_suffix")) {
        if (projectBeginSettingsRow("Debug Package Suffix", m_androidDebugPackageSuffixBuffer[0] != '\0')) m_androidDebugPackageSuffixBuffer[0] = '\0';
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::InputTextWithHint("##AndroidDebugPackageSuffix", ".debug", m_androidDebugPackageSuffixBuffer, sizeof(m_androidDebugPackageSuffixBuffer));
        endSettingsRow("Appended to the package name of debug builds, so a debug build installs beside the release one. "
                       "Empty: debug and release share the package.");
        drawOverrideWarning(m_androidDebugPackageSuffixBuffer, isAndroidPackageSuffixValid, "Use a dot and a Java identifier, for example .debug.");
    }
}

// ---- Native Plugins

namespace {

    bool inputMultiline(const char* id, std::string& text, float height) {
        return ImGui::InputTextMultiline(id, text.data(), text.capacity() + 1, ImVec2(-helpMarkerWidth(), Theme::dpi(height)),
                                         ImGuiInputTextFlags_CallbackResize, growString, &text);
    }

    std::string trimmed(const std::string& text) {
        const size_t start = text.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) return std::string();
        return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
    }

    std::vector<std::string> splitList(const std::string& text) {
        std::vector<std::string> items;
        size_t start = 0;
        while (start <= text.size()) {
            const size_t comma = text.find(',', start);
            const std::string item = trimmed(text.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
            if (!item.empty()) items.push_back(item);
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        return items;
    }

    std::string joinList(const std::vector<std::string>& items) {
        std::string text;
        for (const std::string& item : items) text += (text.empty() ? "" : ", ") + item;
        return text;
    }

    void xmlWarning(const std::string& xml) {
        const std::string error = NativePlugins::xmlFragmentError(xml);
        if (!error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s (the export stops on it)", error.c_str());
    }

    // one text row per entry, - removes, + adds
    void drawStringList(const char* label, const char* id, std::vector<std::string>& items, const char* hint, const char* tooltip) {
        projectBeginSettingsRow(label);
        ImGui::PushID(id);
        int remove = -1;
        for (size_t i = 0; i < items.size(); i++) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
            inputString("##item", items[i], hint);
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_MINUS, ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) items.erase(items.begin() + remove);
        if (ImGui::SmallButton(ICON_FA_PLUS)) items.emplace_back();
        ImGui::PopID();
        endSettingsRow(tooltip);
    }

    const char* const plistKinds[] = {"String", "Boolean", "Integer", "Real", "String list"};

    void drawPlistEntries(const char* id, std::vector<std::pair<std::string, NativePlistValue>>& entries, const char* tooltip) {
        projectBeginSettingsRow("Info.plist Entries");
        ImGui::PushID(id);
        int remove = -1;
        std::set<std::string> keys;
        bool duplicate = false;
        for (size_t i = 0; i < entries.size(); i++) {
            auto& [key, value] = entries[i];
            ImGui::PushID(static_cast<int>(i));
            const float keyWidth = ImGui::GetContentRegionAvail().x * 0.4f;
            ImGui::SetNextItemWidth(keyWidth);
            inputString("##key", key, "NSUserTrackingUsageDescription");
            if (!trimmed(key).empty() && !keys.insert(trimmed(key)).second) duplicate = true;
            ImGui::SameLine();
            int kind = static_cast<int>(value.kind);
            ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(100.0f), helpMarkerWidth()));
            if (textfit::combo("##kind", &kind, plistKinds, 5)) value.kind = static_cast<NativePlistValue::Kind>(kind);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
            switch (value.kind) {
                case NativePlistValue::Kind::String: inputString("##value", value.text); break;
                case NativePlistValue::Kind::Bool: ImGui::Checkbox("##value", &value.flag); break;
                case NativePlistValue::Kind::Integer: {
                    ImS64 v = static_cast<ImS64>(value.integer);
                    if (ImGui::InputScalar("##value", ImGuiDataType_S64, &v)) value.integer = static_cast<long long>(v);
                    break;
                }
                case NativePlistValue::Kind::Real: ImGui::InputDouble("##value", &value.real); break;
                case NativePlistValue::Kind::StringArray: {
                    std::string text = joinList(value.items);
                    if (inputString("##value", text, "fetch, remote-notification")) value.items = splitList(text);
                    break;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_MINUS, ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) entries.erase(entries.begin() + remove);
        if (ImGui::SmallButton(ICON_FA_PLUS)) entries.emplace_back();
        if (duplicate) textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "A key is listed twice: the last one wins.");
        ImGui::PopID();
        endSettingsRow(tooltip);
    }

    void drawXmlSetting(const char* label, const char* id, std::string& xml, float height, const char* tooltip) {
        projectBeginSettingsRow(label);
        ImGui::PushID(id);
        inputMultiline("##xml", xml, height);
        xmlWarning(xml);
        ImGui::PopID();
        endSettingsRow(tooltip);
    }

    std::map<std::string, NativePlistValue> plistMap(const std::vector<std::pair<std::string, NativePlistValue>>& entries) {
        std::map<std::string, NativePlistValue> map;
        for (const auto& [key, value] : entries) {
            if (!trimmed(key).empty()) map[trimmed(key)] = value;
        }
        return map;
    }

    std::vector<std::string> nonEmpty(const std::vector<std::string>& items) {
        std::vector<std::string> out;
        for (const std::string& item : items) {
            if (!trimmed(item).empty()) out.push_back(trimmed(item));
        }
        return out;
    }

}

// ---- Input (Project Settings > Input): the Input Manager's actions (the asset's "Input Manager" map)

namespace {

    const char* inputKindLabels[] = { "Key or Mouse Button", "Gamepad Axis", "Mouse Movement", "Input Actions Binding" };
    const char* mouseAxisLabels[] = { "X (right)", "Y (up)", "Wheel (up)" };

    std::string inputUniqueName(const std::vector<InputManagerAction>& actions, const std::string& base) {
        auto taken = [&actions](const std::string& name) {
            return std::any_of(actions.begin(), actions.end(), [&name](const InputManagerAction& a) { return a.name == name; });
        };
        if (!taken(base)) return base;
        for (int n = 1;; n++) {
            const std::string name = base + " (" + std::to_string(n) + ")";
            if (!taken(name)) return name;
        }
    }

    std::string inputControlsText(const std::vector<InputControl>& controls) {
        std::string text;
        for (const InputControl& control : controls) text += (text.empty() ? "" : ", ") + InputControlNames::name(control);
        return text.empty() ? std::string("none") : text;
    }

    // "Key or Mouse Button: right, d / left, a"
    std::string inputBindingSummary(const InputManagerAction& action, const InputManagerBinding& binding) {
        switch (binding.kind) {
            case InputManagerBindingKind::Buttons: {
                std::string text = std::string(inputKindLabels[0]) + ": " + inputControlsText(binding.positive);
                if (action.type != InputManagerActionType::Button && !binding.negative.empty())
                    text += " / " + inputControlsText(binding.negative);
                return text;
            }
            case InputManagerBindingKind::GamepadAxis:
                return std::string(inputKindLabels[1]) + ": " + InputControlNames::gamepadAxisName(binding.axis) +
                       (binding.invert ? " (inverted)" : "");
            case InputManagerBindingKind::MouseDelta:
                return std::string(inputKindLabels[2]) + ": " + InputManagerFormat::mouseAxisName(binding.mouseAxis);
            case InputManagerBindingKind::Binding:
                return std::string(inputKindLabels[3]) + ": " + binding.binding;
        }
        return "";
    }

    bool inputPlaying(Project* project) {
        return project && project->getPlaySessionSceneId() != NULL_PROJECT_SCENE;
    }

    // a non-negative number field with Unity's label
    bool inputNumberRow(const char* label, const char* id, float& value, float defaultValue, float speed, float maximum,
                        const char* tooltip) {
        if (settingsui::subRow(label, value != defaultValue)) value = defaultValue;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        const bool changed = ImGui::DragFloat(id, &value, speed, 0.0f, maximum, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        endSettingsRow(tooltip);
        return changed;
    }

}

void ProjectSettingsWindow::refreshNativeSummary() {
    // what plugins/native holds
    const NativePlugins::Scan scan = NativePlugins::scan(m_project->getProjectPath());
    m_nativeMerge = std::make_shared<NativePluginMerge::Effective>(NativePluginMerge::compute(*m_project));
    m_nativeValueEdits.clear();
    std::string summary;
    static const char* const labels[] = {"Android", "Apple", "iOS", "macOS", "Web", "C++"};
    const auto& platforms = NativePlugins::platformNames();
    for (size_t i = 0; i < platforms.size(); i++) {
        const size_t count = scan.allFiles(platforms[i]).size();
        if (count) summary += (summary.empty() ? "" : ", ") + std::string(labels[i]) + " " + std::to_string(count);
    }
    const size_t plugins = NativePlugins::listPlugins(scan).size();
    const size_t mocks = NativePlugins::listMocks(m_project->getLuaPath()).size();
    m_nativeSummary = scan.exists
        ? "plugins/native: " + std::to_string(plugins) + " plugin(s) in " + std::to_string(scan.folders.size()) + " plugin folder(s) and the flat folders (" +
          (summary.empty() ? std::string("no files") : summary + " files") +
          "), " + std::to_string(mocks) + " Lua mock(s). Lua calls them with Native.call / callAsync."
        : "No plugins/native folder yet. Create Plugin writes one plugin for the chosen platforms and its Lua mock; "
          "Lua calls it with Native.call / callAsync (jasper://docs/native-bridge).";
    // what a prebuilt player's build of each platform does with them
    std::vector<BuildPlatform> buildPlatforms = {BuildPlatform::Android, BuildPlatform::IOS, BuildPlatform::MacOS, BuildPlatform::Web};
    if (hostBuildPlatform() != BuildPlatform::MacOS) buildPlatforms.push_back(hostBuildPlatform());
    for (BuildPlatform platform : buildPlatforms) {
        const NativeNeeds needs = nativeNeedsFor(*m_project, platform, nullptr);
        if (needs.compileReasons.empty() && needs.carried.empty()) continue;
        m_nativeSummary += std::string("\n") + buildPlatformName(platform) + ": " +
            (needs.compileReasons.empty() ? "the prebuilt build carries them" : "compiles from source (" + needs.compileReasons.front() + ")");
    }
}

namespace {

    // "DeviceID" -> "Device ID", "ThirdPartyAdvertising" -> "Third Party Advertising"
    std::string spacedName(const std::string& name) {
        std::string out;
        for (size_t i = 0; i < name.size(); i++) {
            const bool upper = std::isupper(static_cast<unsigned char>(name[i])) != 0;
            const bool nextLower = i + 1 < name.size() && std::islower(static_cast<unsigned char>(name[i + 1])) != 0;
            const bool prevLower = i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) != 0;
            if (i > 0 && upper && (prevLower || nextLower)) out += ' ';
            out += name[i];
        }
        return out;
    }

    // A combo with a check box per choice; true when the set changed
    bool multiSelect(const char* id, std::vector<std::string>& selected, const std::vector<std::string>& choices,
                     const std::function<std::string(const std::string&)>& label) {
        std::string preview;
        for (const std::string& item : selected) preview += (preview.empty() ? "" : ", ") + item;
        if (preview.empty()) preview = "(none)";
        bool changed = false;
        if (settingsui::beginCombo(id, preview.c_str())) {
            for (const std::string& choice : choices) {
                bool on = std::find(selected.begin(), selected.end(), choice) != selected.end();
                if (ImGui::Checkbox(label(choice).c_str(), &on)) {
                    if (on) selected.push_back(choice);
                    else selected.erase(std::remove(selected.begin(), selected.end(), choice), selected.end());
                    std::sort(selected.begin(), selected.end());
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    // A combo of names; the current one kept when it is not in the list
    void nameCombo(const char* id, std::string& value, const std::vector<std::string>& names) {
        if (settingsui::beginCombo(id, value.empty() ? "(choose)" : spacedName(value).c_str())) {
            for (const std::string& name : names) {
                if (ImGui::Selectable(spacedName(name).c_str(), name == value)) value = name;
            }
            ImGui::EndCombo();
        }
    }

}

ApplePrivacy::Manifest ProjectSettingsWindow::editedApplePrivacy() const {
    ApplePrivacy::Manifest privacy = m_applePrivacy;
    privacy.trackingDomains.clear();
    for (const std::string& domain : m_applePrivacy.trackingDomains) {
        if (!trimmed(domain).empty()) privacy.trackingDomains.push_back(trimmed(domain));
    }
    std::erase_if(privacy.collectedData, [](const ApplePrivacy::CollectedData& data) { return data.type.empty(); });
    std::erase_if(privacy.accessedApis, [](const ApplePrivacy::AccessedApi& api) { return api.type.empty(); });
    return ApplePrivacy::normalized(privacy);
}

std::string ProjectSettingsWindow::applePrivacyError() const {
    return ApplePrivacy::validate(editedApplePrivacy());
}

void ProjectSettingsWindow::drawApplePrivacySection(const char* platform) {
    ImGui::PushID(platform);
    const bool ios = std::string(platform) == "ios";
    // the search rows: apple.privacy_* on iOS, their macos.privacy_* copies on macOS
    auto rowKey = [ios](const char* name) { return std::string(ios ? "apple." : "macos.") + name; };

    settingsui::subRow("Privacy Manifest");
    ImGui::TextDisabled("iOS and macOS");
    endSettingsRow("PrivacyInfo.xcprivacy of every iOS and macOS build: the engine's entries (always), what you add here, and the "
                   "PrivacyInfo.xcprivacy files of static plugins in plugins/native. App Store Connect refuses apps that use "
                   "required-reason APIs without declaring them.");

    settingsui::subRow("Engine");
    for (const ApplePrivacy::AccessedApi& api : ApplePrivacy::engineManifest().accessedApis) {
        for (const std::string& reason : api.reasons) {
            ImGui::TextDisabled("%s: %s (%s)", spacedName(api.type).c_str(), reason.c_str(), ApplePrivacy::reasonText(reason).c_str());
        }
    }
    endSettingsRow("What the engine itself uses: UserSettings (UserDefaults), the timestamps of the game's own files, and timers. "
                   "Always included; no tracking, no collected data.");

    if (settingsui::beginRow(rowKey("privacy_tracking").c_str())) {
        if (projectBeginSettingsRow("Tracking", m_applePrivacy.tracking)) m_applePrivacy.tracking = false;
        ImGui::Checkbox("##PrivacyTracking", &m_applePrivacy.tracking);
        endSettingsRow("NSPrivacyTracking: the game or one of its SDKs tracks users (most ads SDKs do). iOS also needs "
                       "NSUserTrackingUsageDescription in Native Plugins > iOS > Info.plist Entries.");
    }
    if (settingsui::beginRow(rowKey("privacy_tracking_domains").c_str())) {
        drawStringList("Tracking Domains", "##PrivacyDomains", m_applePrivacy.trackingDomains, "ads.example.com",
                       "NSPrivacyTrackingDomains: host names the SDKs use for tracking; iOS blocks them until the user allows tracking.");
        for (const std::string& domain : m_applePrivacy.trackingDomains) {
            if (!trimmed(domain).empty() && !ApplePrivacy::isDomain(trimmed(domain))) {
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "\"%s\" is not a host name like ads.example.com", domain.c_str());
            }
        }
    }
    if (settingsui::beginRow(rowKey("privacy_collected_data").c_str())) {
        projectBeginSettingsRow("Collected Data");
        int remove = -1;
        for (size_t i = 0; i < m_applePrivacy.collectedData.size(); i++) {
            ApplePrivacy::CollectedData& data = m_applePrivacy.collectedData[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.35f);
            nameCombo("##type", data.type, ApplePrivacy::dataTypes());
            ImGui::SameLine();
            ImGui::Checkbox("Linked", &data.linked);
            ImGui::SetItemTooltip("Linked to the user's identity");
            ImGui::SameLine();
            ImGui::Checkbox("Tracking", &data.tracking);
            ImGui::SetItemTooltip("Used to track the user");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
            multiSelect("##purposes", data.purposes, ApplePrivacy::purposes(), spacedName);
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_MINUS, ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) m_applePrivacy.collectedData.erase(m_applePrivacy.collectedData.begin() + remove);
        if (ImGui::SmallButton(ICON_FA_PLUS "##AddCollectedData")) m_applePrivacy.collectedData.push_back({});
        endSettingsRow("NSPrivacyCollectedDataTypes: what the game or its SDKs collect, whether it is linked to the user, used for "
                       "tracking, and why. Match what you declare in App Store Connect's App Privacy.");
    }
    if (settingsui::beginRow(rowKey("privacy_accessed_apis").c_str())) {
        projectBeginSettingsRow("Required Reason APIs");
        int remove = -1;
        for (size_t i = 0; i < m_applePrivacy.accessedApis.size(); i++) {
            ApplePrivacy::AccessedApi& api = m_applePrivacy.accessedApis[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.35f);
            nameCombo("##type", api.type, ApplePrivacy::apiTypes());
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
            multiSelect("##reasons", api.reasons, ApplePrivacy::reasonsOf(api.type),
                        [](const std::string& reason) { return reason + ": " + ApplePrivacy::reasonText(reason); });
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_MINUS, ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        if (remove >= 0) m_applePrivacy.accessedApis.erase(m_applePrivacy.accessedApis.begin() + remove);
        if (ImGui::SmallButton(ICON_FA_PLUS "##AddAccessedApi")) m_applePrivacy.accessedApis.push_back({});
        endSettingsRow("NSPrivacyAccessedAPITypes your own native code adds (C++ scripts, plugins without a manifest of their own), "
                       "with Apple's reason codes. The engine's are already included.");
    }

    // what is wrong, and what the export will warn about
    const ApplePrivacy::Manifest edited = editedApplePrivacy();
    const std::string problem = applePrivacyError();
    std::vector<std::string> plistKeys;
    for (const auto& [key, value] : m_iosPlistEntries) plistKeys.push_back(trimmed(key));
    const bool trackingUsage = ApplePrivacy::declaresTrackingUsage(plistKeys, m_iosPlistXml);

    settingsui::subRow("Composed");
    if (!problem.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "%s (fix it to save)", problem.c_str());
    }
    if (ImGui::Button(ios ? ICON_FA_EYE " Preview iOS##PrivacyPreview" : ICON_FA_EYE " Preview macOS##PrivacyPreview")) {
        const ApplePrivacy::Composed composed = ApplePrivacy::compose(m_project->getProjectPath(), problem.empty() ? edited : m_project->settings().getApplePrivacy(),
                                                                      platform, trackingUsage);
        m_privacyPreview = ApplePrivacy::toXml(composed.manifest);
        std::string notes;
        for (const std::string& manifest : composed.pluginManifests) notes += "plugin manifest: " + manifest + "\n";
        for (const std::string& warning : composed.warnings) notes += "warning: " + warning + "\n";
        if (!notes.empty()) m_privacyPreview = notes + "\n" + m_privacyPreview;
        m_privacyPreviewTitle = ios ? "iOS PrivacyInfo.xcprivacy" : "macOS PrivacyInfo.xcprivacy";
        m_openPrivacyPreview = true;
    }
    if (m_applePrivacy.tracking && edited.trackingDomains.empty()) {
        textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Tracking is on with no tracking domain.");
    }
    if (ios && m_applePrivacy.tracking && !trackingUsage) {
        textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Tracking needs NSUserTrackingUsageDescription (Native Plugins > iOS).");
    }
    endSettingsRow("The manifest the next build ships: the engine's entries, these additions and the plugin manifests.");

    if (m_openPrivacyPreview) {
        ImGui::OpenPopup("Privacy Manifest Preview");
        m_openPrivacyPreview = false;
    }
    ImGui::SetNextWindowSize(ImVec2(Theme::dpi(620.0f), Theme::dpi(460.0f)), ImGuiCond_Appearing);
    if (EditorModal::begin("Privacy Manifest Preview", nullptr)) {
        EditorModal::message(m_privacyPreviewTitle + "\n" + m_privacyPreview);
        ImGui::TextUnformatted(m_privacyPreviewTitle.c_str());
        ImGui::InputTextMultiline("##PrivacyXml", m_privacyPreview.data(), m_privacyPreview.size() + 1,
                                  ImVec2(-1.0f, -ImGui::GetFrameHeightWithSpacing()), ImGuiInputTextFlags_ReadOnly);
        if (ImGui::Button(ICON_FA_COPY " Copy")) ImGui::SetClipboardText(m_privacyPreview.c_str());
        ImGui::SameLine();
        if (EditorModal::button("Close", "ok")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

void ProjectSettingsWindow::setNativePluginValue(const std::string& plugin, const std::string& value, const std::string& text) {
    NativePluginValuesCmd::Values values = m_project->settings().getNativePluginValues();
    if (text.empty()) {
        auto it = values.find(plugin);
        if (it != values.end()) {
            it->second.erase(value);
            if (it->second.empty()) values.erase(it);
        }
    } else {
        values[plugin][value] = text;
    }
    if (values == m_project->settings().getNativePluginValues()) return;
    auto* command = new NativePluginValuesCmd(m_project, values);
    command->setNoMerge();
    m_project->getProjectCommandHistory()->addCommand(command);
    refreshNativeSummary();
}

void ProjectSettingsWindow::drawNativePluginFolders() {
    // S103 R24: the "project" plugin and each plugin folder, what it contributes and its values;
    // the merged result each build reads, with its sources; conflicts and missing values
    if (!m_nativeMerge) refreshNativeSummary();
    const NativePluginMerge::Effective& merged = *m_nativeMerge;
    const ImVec4 red(0.95f, 0.35f, 0.35f, 1.0f);
    if (!settingsFoldout("Plugin Folders", ImGuiTreeNodeFlags_DefaultOpen)) return;

    if (ImGui::Button(ICON_FA_FOLDER_PLUS " New Plugin Folder...")) {
        m_newPluginFolderOpen = true;
        m_newPluginFolderName.clear();
        m_newPluginFolderPlatforms = {"android", "ios"};
        m_newPluginFolderError.clear();
        ImGui::OpenPopup("New Plugin Folder");
    }
    // through EditorModal, so agents see and answer it (S69)
    if (EditorModal::begin("New Plugin Folder", &m_newPluginFolderOpen, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* const about = "Creates plugins/native/<Name>/ with a commented plugin.yaml and the platform folders. Share the "
                                         "folder to share the plugin; delete it to remove everything it adds.";
        EditorModal::message(about);
        dialogui::beginBody(30.0f);
        ImGui::TextWrapped("%s", about);
        ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(260.0f)));
        EditorModal::field("name", m_newPluginFolderName);
        inputString("Name", m_newPluginFolderName, "AdsKit");
        responsive::Flow platformRow;
        for (const std::string& platform : NativePlugins::platformNames()) {
            platformRow.nextCheckbox(platform.c_str());
            bool on = std::find(m_newPluginFolderPlatforms.begin(), m_newPluginFolderPlatforms.end(), platform) != m_newPluginFolderPlatforms.end();
            const bool was = on;
            EditorModal::field(platform.c_str(), on);
            if (ImGui::Checkbox(platform.c_str(), &on) || on != was) {
                if (on) m_newPluginFolderPlatforms.push_back(platform);
                else m_newPluginFolderPlatforms.erase(std::remove(m_newPluginFolderPlatforms.begin(), m_newPluginFolderPlatforms.end(), platform),
                                                      m_newPluginFolderPlatforms.end());
            }
        }
        EditorModal::error(m_newPluginFolderError);
        if (!m_newPluginFolderError.empty()) ImGui::TextColored(red, "%s", m_newPluginFolderError.c_str());
        dialogui::endBody();
        const int pressed = dialogui::footer({{"Create", "ok"}, {"Cancel", "cancel"}});
        if (pressed == 0) {
            std::vector<NativePlugins::CreatedFile> written;
            std::vector<std::string> platforms;
            for (const std::string& platform : NativePlugins::platformNames()) {
                if (std::find(m_newPluginFolderPlatforms.begin(), m_newPluginFolderPlatforms.end(), platform) != m_newPluginFolderPlatforms.end())
                    platforms.push_back(platform);
            }
            if (NativePlugins::createFolder(m_project->getProjectPath(), trimmed(m_newPluginFolderName), platforms, written, m_newPluginFolderError)) {
                m_newPluginFolderOpen = false;
                refreshNativeSummary();
                ImGui::CloseCurrentPopup();
            }
        }
        if (pressed == 1) {
            m_newPluginFolderOpen = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    for (const std::string& warning : merged.warnings) drawSectionNote(warning.c_str());
    for (const NativePluginMerge::Conflict& conflict : merged.conflicts) ImGui::TextColored(red, ICON_FA_TRIANGLE_EXCLAMATION " %s", conflict.message.c_str());
    for (const std::string& note : merged.notes) drawSectionNote(note.c_str());

    auto contributions = [&merged](const std::string& from) {
        std::vector<const NativePluginMerge::Item*> out;
        for (const NativePluginMerge::Item& item : merged.items) {
            if (std::find(item.from.begin(), item.from.end(), from) != item.from.end()) out.push_back(&item);
        }
        return out;
    };
    auto drawContributions = [&](const std::string& from) {
        for (const NativePluginMerge::Item* item : contributions(from)) {
            ImGui::BulletText("%s: %s", item->key.c_str(), item->value.c_str());
        }
    };

    ImGui::PushID("##NativePluginFolders");
    if (ImGui::TreeNodeEx("project", ImGuiTreeNodeFlags_SpanAvailWidth, "project (the settings below and the flat folders)")) {
        const auto items = contributions(NativePluginMerge::PROJECT);
        if (items.empty()) drawSectionNote("No project-wide native settings.");
        drawContributions(NativePluginMerge::PROJECT);
        ImGui::TreePop();
    }
    const auto& stored = m_project->settings().getNativePluginValues();
    for (const NativePluginMerge::Plugin& plugin : merged.plugins) {
        ImGui::PushID(plugin.name.c_str());
        std::string platforms;
        for (const std::string& platform : plugin.platforms) platforms += (platforms.empty() ? "" : ", ") + platform;
        const bool missing = std::any_of(merged.missing.begin(), merged.missing.end(), [&](const NativePluginMerge::MissingValue& m) { return m.plugin == plugin.name; });
        const std::string title = plugin.name + (plugin.manifest.version.empty() ? "" : " " + plugin.manifest.version) +
                                  (platforms.empty() ? "" : "  (" + platforms + ")");
        if (!plugin.error.empty() || missing) ImGui::PushStyleColor(ImGuiCol_Text, red);
        const bool open = ImGui::TreeNodeEx("##plugin", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen, "%s", title.c_str());
        if (!plugin.error.empty() || missing) ImGui::PopStyleColor();
        if (open) {
            if (!plugin.manifest.description.empty()) drawSectionNote(plugin.manifest.description.c_str());
            if (!plugin.error.empty()) ImGui::TextColored(red, "%s", plugin.error.c_str());
            for (const NativePluginMerge::ValueSpec& spec : plugin.manifest.values) {
                ImGui::PushID(spec.name.c_str());
                auto edits = m_nativeValueEdits[plugin.name].find(spec.name);
                if (edits == m_nativeValueEdits[plugin.name].end()) {
                    auto p = stored.find(plugin.name);
                    const std::string current = p != stored.end() && p->second.count(spec.name) ? p->second.at(spec.name) : std::string();
                    edits = m_nativeValueEdits[plugin.name].emplace(spec.name, current).first;
                }
                const bool isMissing = spec.required && edits->second.empty() && !spec.hasDefault;
                const std::string label = spec.name + (spec.required ? " *" : "");
                if (isMissing) ImGui::PushStyleColor(ImGuiCol_Text, red);
                ImGui::TextUnformatted(label.c_str());
                if (isMissing) ImGui::PopStyleColor();
                if (!spec.description.empty() && ImGui::BeginItemTooltip()) {
                    ImGui::TextUnformatted(spec.description.c_str());
                    ImGui::EndTooltip();
                }
                if (ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 26.0f) ImGui::SameLine(Theme::dpi(220.0f));
                ImGui::SetNextItemWidth(-1.0f);
                inputString("##value", edits->second, spec.hasDefault ? spec.defaultValue.c_str() : (spec.required ? "required" : ""));
                // one undoable step per field edit, when the field is left
                if (ImGui::IsItemDeactivatedAfterEdit()) setNativePluginValue(plugin.name, spec.name, trimmed(edits->second));
                ImGui::PopID();
            }
            drawContributions(plugin.name);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    // the values of plugins that are gone: kept, never applied
    for (const auto& [plugin, values] : merged.orphanValues) {
        for (const auto& [name, value] : values) {
            ImGui::PushID((plugin + "." + name).c_str());
            ImGui::TextDisabled("%s.%s = %s (no plugins/native/%s: not applied)", plugin.c_str(), name.c_str(), value.c_str(), plugin.c_str());
            settingsui::sameLineForButton("Remove");
            if (ImGui::SmallButton("Remove")) setNativePluginValue(plugin, name, std::string());
            ImGui::PopID();
        }
    }
    if (ImGui::TreeNodeEx("##merged", ImGuiTreeNodeFlags_SpanAvailWidth, "Merged Result (what each build reads)")) {
        if (ImGui::BeginTable("##MergedTable", 3, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Setting");
            ImGui::TableSetupColumn("Entry");
            ImGui::TableSetupColumn("From");
            ImGui::TableHeadersRow();
            for (const NativePluginMerge::Item& item : merged.items) {
                std::string from;
                for (const std::string& source : item.from) from += (from.empty() ? "" : ", ") + source;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(item.key.c_str());
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", item.value.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(from.c_str());
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
    ImGui::Spacing();
}

void ProjectSettingsWindow::drawNativePluginsSettings() {
    if (beginSettingsPanel("##NativePluginsPanel")) {
        if (m_nativeSummary.empty()) refreshNativeSummary();
        drawSectionNote(m_nativeSummary.c_str());
        if (ImGui::Button(ICON_FA_FOLDER_OPEN " Open Folder")) {
            const fs::path root = NativePlugins::root(m_project->getProjectPath());
            std::error_code ec;
            fs::create_directories(root, ec);
            auto openInShell = ImGui::GetPlatformIO().Platform_OpenInShellFn;
            const std::string rootUtf8 = FileUtils::pathToUtf8(root);
            if (!openInShell || !openInShell(ImGui::GetCurrentContext(), rootUtf8.c_str())) {
                Backend::getApp().registerAlert("Open in File Manager", "Could not open " + rootUtf8);
            }
        }
        settingsui::sameLineForButton(ICON_FA_PLUS " Create Plugin...");
        if (ImGui::Button(ICON_FA_PLUS " Create Plugin...")) m_nativePluginDialog.open(m_project);
        settingsui::sameLineForButton(ICON_FA_ROTATE " Refresh");
        if (ImGui::Button(ICON_FA_ROTATE " Refresh")) refreshNativeSummary();
        const bool wasOpen = m_nativePluginDialog.isOpen();
        m_nativePluginDialog.show();
        if (wasOpen && !m_nativePluginDialog.isOpen()) refreshNativeSummary();
        ImGui::Spacing();
        drawNativePluginFolders();

        if (settingsFoldout("Android", ImGuiTreeNodeFlags_DefaultOpen) && beginSettingsTable("##NativeAndroidTable")) {
            if (settingsui::beginRow("android.gradle_dependencies")) {
                drawStringList("Gradle Dependencies", "##GradleDependencies", m_gradleDependencies, "com.example:sdk:1.2.3",
                    "group:name:version becomes api \"...\" in the nativeplugins module; other text is a dependencies line as is "
                    "(implementation platform('...bom:33.0.0')).");
            }
            if (settingsui::beginRow("android.gradle_repositories")) {
                drawStringList("Maven Repositories", "##GradleRepositories", m_gradleRepositories, "https://maven.example.com/releases",
                    "maven { url \"...\" } in allprojects.repositories.");
            }
            if (settingsui::beginRow("android.gradle_properties")) {
                drawStringList("Gradle Properties", "##GradleProperties", m_gradleProperties, "android.enableJetifier=true",
                    "key=value lines of gradle.properties (replacing a key already there).");
            }
            if (settingsui::beginRow("android.gradle_plugins")) {
                drawStringList("Gradle Plugins", "##GradlePlugins", m_gradlePlugins, "com.google.gms.google-services:4.4.2",
                    "plugin.id:version: declared at the root, applied to the app module. Its config file (google-services.json) goes at "
                    "the top of plugins/native/android or of a plugin folder's android/.");
            }
            if (settingsui::beginRow("android.extra_permissions")) {
                drawStringList("Extra Permissions", "##ExtraPermissions", m_extraPermissions, "com.google.android.gms.permission.AD_ID",
                    "<uses-permission> by full name (the Player permissions list takes the common ones).");
            }
            if (settingsui::beginRow("android.manifest_xml")) {
                drawXmlSetting("Manifest XML", "##ManifestXml", m_manifestXml, 70.0f,
                    "Raw XML inside <manifest>, before <application> (<queries>, <uses-feature>, tools:node=\"remove\" entries).");
            }
            if (settingsui::beginRow("android.manifest_application_xml")) {
                drawXmlSetting("Application XML", "##ManifestApplicationXml", m_manifestApplicationXml, 70.0f,
                    "Raw XML inside <application> (an SDK's <meta-data>, <activity>, <provider>).");
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("iOS", ImGuiTreeNodeFlags_DefaultOpen) && beginSettingsTable("##NativeIOSTable")) {
            if (settingsui::beginRow("ios.plist_entries")) {
                drawPlistEntries("##IOSPlist", m_iosPlistEntries, "Info.plist keys, replacing the export's (NSUserTrackingUsageDescription, NSCameraUsageDescription...).");
            }
            if (settingsui::beginRow("ios.plist_xml")) {
                drawXmlSetting("Info.plist XML", "##IOSPlistXml", m_iosPlistXml, 70.0f,
                    "Raw <key>..</key><value> pairs appended to the top dictionary (dictionaries, SKAdNetworkItems).");
            }
            if (settingsui::beginRow("ios.frameworks")) {
                drawStringList("Frameworks", "##IOSFrameworks", m_iosFrameworks, "StoreKit", "System frameworks linked; Name? links it weakly.");
            }

            if (settingsui::beginRow("ios.cocoapods")) {
                projectBeginSettingsRow("CocoaPods");
                {
                    ImGui::PushID("##Pods");
                    int remove = -1;
                    for (size_t i = 0; i < m_iosCocoapods.size(); i++) {
                        ImGui::PushID(static_cast<int>(i));
                        const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight()) / 3.0f - ImGui::GetStyle().ItemSpacing.x;
                        ImGui::SetNextItemWidth(width);
                        inputString("##name", m_iosCocoapods[i].name, "Pod name");
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(width);
                        inputString("##version", m_iosCocoapods[i].version, "~> 1.0");
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(width);
                        inputString("##source", m_iosCocoapods[i].source, "spec repository (optional)");
                        ImGui::SameLine();
                        if (ImGui::Button(ICON_FA_MINUS, ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = static_cast<int>(i);
                        ImGui::PopID();
                    }
                    if (remove >= 0) m_iosCocoapods.erase(m_iosCocoapods.begin() + remove);
                    if (ImGui::SmallButton(ICON_FA_PLUS)) m_iosCocoapods.emplace_back();
                    ImGui::PopID();
                }
                endSettingsRow("workspaces/xcode/Podfile: run pod install there and open JasperEngine.xcworkspace.");
            }

            if (settingsui::beginRow("ios.swift_packages")) {
                projectBeginSettingsRow("Swift Packages");
                {
                    ImGui::PushID("##Packages");
                    int remove = -1;
                    for (size_t i = 0; i < m_iosSwiftPackages.size(); i++) {
                        NativeSwiftPackage& package = m_iosSwiftPackages[i];
                        ImGui::PushID(static_cast<int>(i));
                        const float avail = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x * 3.0f;
                        ImGui::SetNextItemWidth(avail * 0.5f);
                        inputString("##url", package.url, "https://github.com/...");
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(avail * 0.2f);
                        inputString("##version", package.version, "1.0.0");
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(avail * 0.3f);
                        std::string products = joinList(package.products);
                        if (inputString("##products", products, "Product, Other")) package.products = splitList(products);
                        ImGui::SameLine();
                        if (ImGui::Button(ICON_FA_MINUS, ImVec2(ImGui::GetFrameHeight(), 0.0f))) remove = static_cast<int>(i);
                        ImGui::PopID();
                    }
                    if (remove >= 0) m_iosSwiftPackages.erase(m_iosSwiftPackages.begin() + remove);
                    if (ImGui::SmallButton(ICON_FA_PLUS)) m_iosSwiftPackages.emplace_back();
                    ImGui::PopID();
                }
                endSettingsRow("Repository URL, minimum version (up to the next major), the products linked (comma-separated).");
            }

            if (settingsui::beginRow("ios.entitlements_xml")) {
                drawXmlSetting("Entitlements", "##IOSEntitlements", m_iosEntitlementsXml, 60.0f,
                    "The <key>..</key><value> pairs of ios/JasperEngine.entitlements (CODE_SIGN_ENTITLEMENTS).");
            }
            const IOSProjectSettings iosDefaults;
            if (settingsui::beginRow("ios.deployment_target")) {
                if (projectBeginSettingsRow("Deployment Target", m_iosDeploymentTarget != iosDefaults.deploymentTarget)) {
                    m_iosDeploymentTarget = iosDefaults.deploymentTarget;
                }
                ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(100.0f), helpMarkerWidth()));
                inputString("##IOSDeploymentTarget", m_iosDeploymentTarget);
                endSettingsRow("IPHONEOS_DEPLOYMENT_TARGET of every target: 15.0 or later.");
                const bool validTarget = m_iosDeploymentTarget.find_first_not_of("0123456789.") == std::string::npos &&
                                         std::count(m_iosDeploymentTarget.begin(), m_iosDeploymentTarget.end(), '.') == 1 &&
                                         m_iosDeploymentTarget.front() != '.' && m_iosDeploymentTarget.back() != '.' &&
                                         std::atof(m_iosDeploymentTarget.c_str()) >= 15.0;
                if (!validTarget) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TableNextColumn();
                    textfit::wrappedColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "Use a version like 15.0 or 16.4 (at least 15.0); the export uses 15.0.");
                }
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("macOS") && beginSettingsTable("##NativeMacOSTable")) {
            if (settingsui::beginRow("macos.plist_entries")) {
                drawPlistEntries("##MacOSPlist", m_macosPlistEntries, "Info.plist keys of the macOS app, replacing the export's.");
            }
            if (settingsui::beginRow("macos.frameworks")) {
                drawStringList("Frameworks", "##MacOSFrameworks", m_macosFrameworks, "GameKit", "System frameworks linked; Name? links it weakly.");
            }
            ImGui::EndTable();
        }

        if (settingsFoldout("Web") && beginSettingsTable("##NativeWebTable")) {
            if (settingsui::beginRow("web.script_urls")) {
                drawStringList("Script URLs", "##WebScriptUrls", m_webScriptUrls, "https://sdk.example.com/sdk.js",
                    "Each a <script src> in the page <head>, before plugins/native/web/*.js.");
            }
            ImGui::EndTable();
        }
    }
    endSettingsPanel();
}

std::string ProjectSettingsWindow::inputError() const {
    // names are trimmed when their field is left (and on OK): no error while one is typed
    std::vector<InputManagerAction> actions = m_inputActions;
    for (InputManagerAction& action : actions) action.name = TagManager::trimName(action.name);
    return InputManagerFormat::validate(actions);
}

void ProjectSettingsWindow::commitInputEdit() {
    // a drag or a text edit is one step, taken when it ends
    if (ImGui::IsAnyItemActive()) return;
    const std::string json = InputManagerFormat::actionsToJson(m_inputActions);
    if (json == m_inputCommittedJson) return;
    m_inputUndo.push_back(m_inputCommitted);
    if (m_inputUndo.size() > 200) m_inputUndo.erase(m_inputUndo.begin());
    m_inputRedo.clear();
    m_inputCommitted = m_inputActions;
    m_inputCommittedJson = json;
}

void ProjectSettingsWindow::undoInputEdit() {
    commitInputEdit();
    if (m_inputUndo.empty()) return;
    m_inputRedo.push_back(m_inputActions);
    m_inputActions = m_inputUndo.back();
    m_inputUndo.pop_back();
    m_inputCommitted = m_inputActions;
    m_inputCommittedJson = InputManagerFormat::actionsToJson(m_inputActions);
    m_inputListen = InputListen();
}

void ProjectSettingsWindow::redoInputEdit() {
    if (m_inputRedo.empty()) return;
    m_inputUndo.push_back(m_inputActions);
    m_inputActions = m_inputRedo.back();
    m_inputRedo.pop_back();
    m_inputCommitted = m_inputActions;
    m_inputCommittedJson = InputManagerFormat::actionsToJson(m_inputActions);
    m_inputListen = InputListen();
}

void ProjectSettingsWindow::pollInputListen() {
    if (m_inputListen.action < 0) return;
    if (m_inputListen.action >= static_cast<int>(m_inputActions.size()) ||
        m_inputListen.binding >= static_cast<int>(m_inputActions[m_inputListen.action].bindings.size())) {
        m_inputListen = InputListen();
        return;
    }
    // the click that started it is not the control
    if (++m_inputListen.frames < 3) return;

    InputManagerBinding& binding = m_inputActions[m_inputListen.action].bindings[m_inputListen.binding];
    auto finish = [this]() { m_inputListen = InputListen(); };
    auto addControl = [&binding, this, &finish](InputControl control) {
        std::vector<InputControl>& list = m_inputListen.list == 1 ? binding.negative : binding.positive;
        if (std::find(list.begin(), list.end(), control) == list.end()) list.push_back(control);
        finish();
    };

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        finish();
        return;
    }

    // a gamepad axis binding takes an axis: the stick or trigger moved past half way
    if (m_inputListen.list == 2) {
        struct AxisKey { ImGuiKey key; int axis; };
        const AxisKey axisKeys[] = {
            {ImGuiKey_GamepadLStickLeft, D_GAMEPAD_AXIS_LEFT_X}, {ImGuiKey_GamepadLStickRight, D_GAMEPAD_AXIS_LEFT_X},
            {ImGuiKey_GamepadLStickUp, D_GAMEPAD_AXIS_LEFT_Y}, {ImGuiKey_GamepadLStickDown, D_GAMEPAD_AXIS_LEFT_Y},
            {ImGuiKey_GamepadRStickLeft, D_GAMEPAD_AXIS_RIGHT_X}, {ImGuiKey_GamepadRStickRight, D_GAMEPAD_AXIS_RIGHT_X},
            {ImGuiKey_GamepadRStickUp, D_GAMEPAD_AXIS_RIGHT_Y}, {ImGuiKey_GamepadRStickDown, D_GAMEPAD_AXIS_RIGHT_Y},
            {ImGuiKey_GamepadL2, D_GAMEPAD_AXIS_LEFT_TRIGGER}, {ImGuiKey_GamepadR2, D_GAMEPAD_AXIS_RIGHT_TRIGGER},
        };
        for (const AxisKey& entry : axisKeys) {
            if (ImGui::GetKeyData(entry.key)->AnalogValue >= 0.5f) {
                binding.axis = entry.axis;
                finish();
                return;
            }
        }
        // a pad the running game reads (Input.getPressedControl names axes "left_x+")
        std::string pressed = Input::getPressedControl();
        if (!pressed.empty() && (pressed.back() == '+' || pressed.back() == '-')) pressed.pop_back();
        const int axis = InputControlNames::parseGamepadAxis(pressed);
        if (axis >= 0) {
            binding.axis = axis;
            finish();
        }
        return;
    }

    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; key++) {
        if (!ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), false)) continue;   // shortcut-lint: allow Listen in this modal captures any key for a game binding
        const int engineKey = PlayInput::engineKey(static_cast<ImGuiKey>(key));
        if (engineKey != D_KEY_UNKNOWN) {
            addControl({InputDevice::Key, engineKey});
            return;
        }
        const int button = PlayInput::engineGamepadButton(static_cast<ImGuiKey>(key));
        if (button >= 0) {
            addControl({InputDevice::GamepadButton, button});
            return;
        }
    }
    // a click on the dialog (Listen again, another field) is not a binding: click empty space
    for (int button = 0; button < 5 && !ImGui::IsAnyItemHovered(); button++) {
        if (ImGui::IsMouseClicked(button)) {
            addControl({InputDevice::Mouse, button});
            return;
        }
    }
    // a pad the running game reads
    InputControl control;
    if (InputControlNames::parseButton(Input::getPressedControl(), control) && control.device == InputDevice::GamepadButton)
        addControl(control);
}

void ProjectSettingsWindow::loadInputManagerActions() {
    m_inputActionsSource = m_inputActionsAsset;
    m_inputManagerReadable = true;
    std::vector<InputManagerAction> actions;
    if (m_inputActionsAsset.empty()) {
        // no asset: the game has Unity's defaults
        actions = InputManagerFormat::defaults();
    } else {
        std::string text;
        const InputActionsMigration& migration = m_project->getInputActionsMigration();
        if (migration.pending && migration.asset == m_inputActionsAsset) {
            text = migration.text;
        } else {
            std::ifstream file(m_project->getProjectPath() / m_inputActionsAsset, std::ios::binary);
            m_inputManagerReadable = file.good();
            text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        InputActionAssetDesc asset;
        std::string error;
        if (m_inputManagerReadable && InputActionAssetDesc::parse(text, asset, error)) {
            if (const InputActionMapDesc* map = asset.findMap(InputManagerFormat::MAP_NAME))
                actions = InputManagerFormat::fromMap(*map);
        } else {
            m_inputManagerReadable = false;
        }
    }
    m_inputOriginal = actions;
    m_inputActions = actions;
    m_inputCommitted = actions;
    m_inputCommittedJson = InputManagerFormat::actionsToJson(actions);
    m_inputUndo.clear();
    m_inputRedo.clear();
    m_inputSelected = std::clamp(m_inputSelected, 0, std::max(0, static_cast<int>(m_inputActions.size()) - 1));
    m_inputListen = InputListen();
}

void ProjectSettingsWindow::drawInputManagerSection() {
    // another Default Actions Asset picked above: its Input Manager map
    if (m_inputActionsAsset != m_inputActionsSource) loadInputManagerActions();

    ImGuiIO& io = ImGui::GetIO();
    // the section's own undo: the modal dialog keeps the editor's shortcuts off while it is open
    if (m_inputListen.action < 0 && !io.WantTextInput && io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Y, false) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false))) {  // shortcut-lint: allow the modal Project Settings dialog's own Input undo (the dispatcher is off while a popup is open)
            redoInputEdit();
        } else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {  // shortcut-lint: allow the modal Project Settings dialog's own Input undo (the dispatcher is off while a popup is open)
            undoInputEdit();
        }
    }

    if (!settingsui::beginRow("input.manager_actions")) return;
    ImGui::Spacing();
    if (settingsui::searching()) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
    if (!Theme::foldoutHeader("Input Manager", ImGuiTreeNodeFlags_DefaultOpen)) {
        m_inputListen = InputListen();
        return;
    }
    if (m_inputActionsAsset.empty()) {
        drawSectionNote("Unity's virtual axes and buttons: scripts read Input.getAxis(\"Horizontal\") and "
            "Input.getButtonDown(\"Jump\"), and the keyboard, gamepad and on-screen controls bound to an action add up. "
            "Without an actions asset the game has Unity's eleven defaults; OK with an edit here makes "
            "InputManager.inputactions (its \"Input Manager\" map) the Default Actions Asset. A game can rebind them at "
            "run time (Input.setBindings).");
    } else if (!m_inputManagerReadable) {
        drawSectionNote((m_inputActionsAsset.generic_string() + " cannot be read as an actions asset: fix it in Window > Input "
            "Actions (or pick another asset) to edit its Input Manager map here.").c_str());
        return;
    } else {
        drawSectionNote(("The \"Input Manager\" map of " + m_inputActionsAsset.generic_string() + ": Unity's virtual axes and "
            "buttons, read by Input.getAxis(\"Horizontal\") and Input.getButtonDown(\"Jump\") (names the map does not have "
            "are looked up in the asset's other maps). Window > Input Actions edits the same map with every Input Actions "
            "feature; a game can rebind them at run time (Input.setBindings).").c_str());
    }

    ImGui::BeginDisabled(m_inputUndo.empty() && InputManagerFormat::actionsToJson(m_inputActions) == m_inputCommittedJson);
    if (ImGui::Button(ICON_FA_ROTATE_LEFT " Undo")) undoInputEdit();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Undo the last Input Manager change (Ctrl+Z)");
    settingsui::sameLineForButton(ICON_FA_ROTATE_RIGHT " Redo");
    ImGui::BeginDisabled(m_inputRedo.empty());
    if (ImGui::Button(ICON_FA_ROTATE_RIGHT " Redo")) redoInputEdit();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Redo (Ctrl+Y)");
    settingsui::sameLineForButton("Reset to Unity Defaults");
    if (ImGui::Button("Reset to Unity Defaults")) {
        m_inputActions = InputManagerFormat::defaults();
        m_inputSelected = 0;
        m_inputListen = InputListen();
    }
    ImGui::SetItemTooltip("Horizontal, Vertical, Fire1-3, Jump, Mouse X/Y, Mouse ScrollWheel, Submit and Cancel "
                          "as Unity's Input Manager has them");

    const std::string problem = inputError();
    if (!problem.empty()) {
        textfit::wrappedColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), problem.c_str());
    }

    // beside each other where both have room; the details grow with their content, so the page scrolls
    // rather than a second area inside it
    const float em = ImGui::GetFontSize();
    const float room = ImGui::GetContentRegionAvail().x;
    const bool beside = responsive::paneMode(ImVec2(room, FLT_MAX), ImVec2(em * 11.0f, 0.0f), ImVec2(em * 24.0f, 0.0f), ImGui::GetStyle().ItemSpacing.x) ==
                        responsive::Panes::SideBySide;
    const float listWidth = beside ? std::max(em * 11.0f, std::min(em * 15.0f, room * 0.35f)) : 0.0f;
    ImGui::BeginChild("##InputActionList", ImVec2(listWidth, em * (beside ? 21.0f : 10.0f)), ImGuiChildFlags_Borders);
    drawInputActionList();
    ImGui::EndChild();
    if (beside) ImGui::SameLine();
    ImGui::BeginChild("##InputActionDetails", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY);
    if (m_inputSelected >= 0 && m_inputSelected < static_cast<int>(m_inputActions.size())) {
        drawInputActionDetails(m_inputActions[m_inputSelected], m_inputSelected);
    } else {
        ImGui::TextDisabled("No action selected. Add one with +.");
    }
    ImGui::EndChild();

    pollInputListen();
    commitInputEdit();
}

void ProjectSettingsWindow::drawInputActionList() {
    const float buttonWidth = ImGui::GetFrameHeight();
    if (ImGui::Button(ICON_FA_PLUS "##AddInputAction", ImVec2(buttonWidth, 0))) {
        InputManagerAction action;
        action.name = inputUniqueName(m_inputActions, "New Action");
        action.bindings.push_back(InputManagerFormat::makeBinding(InputManagerBindingKind::Buttons));
        const int at = std::clamp(m_inputSelected + 1, 0, static_cast<int>(m_inputActions.size()));
        m_inputActions.insert(m_inputActions.begin() + at, action);
        m_inputSelected = at;
        m_inputSearch[0] = '\0';
    }
    ImGui::SetItemTooltip("Add an action");
    ImGui::SameLine();
    const bool hasSelection = m_inputSelected >= 0 && m_inputSelected < static_cast<int>(m_inputActions.size());
    ImGui::BeginDisabled(!hasSelection);
    if (ImGui::Button(ICON_FA_COPY "##DuplicateInputAction", ImVec2(buttonWidth, 0)) && hasSelection) {
        InputManagerAction copy = m_inputActions[m_inputSelected];
        copy.name = inputUniqueName(m_inputActions, copy.name);
        m_inputActions.insert(m_inputActions.begin() + m_inputSelected + 1, copy);
        m_inputSelected++;
    }
    ImGui::SetItemTooltip("Duplicate the action");
    ImGui::SameLine();
    if (ImGui::Button(ICON_FA_TRASH "##DeleteInputAction", ImVec2(buttonWidth, 0)) && hasSelection) {
        m_inputActions.erase(m_inputActions.begin() + m_inputSelected);
        m_inputSelected = std::min(m_inputSelected, static_cast<int>(m_inputActions.size()) - 1);
        m_inputListen = InputListen();
    }
    ImGui::SetItemTooltip("Delete the action (scripts reading it then log an error and read 0)");
    ImGui::EndDisabled();

    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##InputActionSearch", ICON_FA_MAGNIFYING_GLASS " Search", m_inputSearch, sizeof(m_inputSearch));
    std::string search = m_inputSearch;
    std::transform(search.begin(), search.end(), search.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    const bool playing = inputPlaying(m_project);
    int moveFrom = -1, moveTo = -1;
    for (int i = 0; i < static_cast<int>(m_inputActions.size()); i++) {
        const InputManagerAction& action = m_inputActions[i];
        std::string lower = action.name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!search.empty() && lower.find(search) == std::string::npos) continue;

        ImGui::PushID(i);
        // a live dot while the game plays: pressed (green) or moved off rest (dim)
        std::string label = action.name.empty() ? std::string("(no name)") : action.name;
        if (playing) {
            InputActions::State state;
            if (InputActions::getState(action.name, state)) {
                ImVec4 color = state.pressed ? ImVec4(0.35f, 0.85f, 0.4f, 1.0f)
                             : (std::fabs(state.value) > 0.0005f ? ImVec4(0.9f, 0.75f, 0.3f, 1.0f) : ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
                ImGui::TextColored(color, ICON_FA_CIRCLE);
                ImGui::SameLine();
            }
        }
        if (ImGui::Selectable(label.c_str(), i == m_inputSelected)) {
            m_inputSelected = i;
        }
        // drag to reorder (the order is the one getActionNames lists)
        if (search.empty() && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("INPUT_ACTION_INDEX", &i, sizeof(int));
            ImGui::TextUnformatted(label.c_str());
            ImGui::EndDragDropSource();
        }
        if (search.empty() && ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("INPUT_ACTION_INDEX")) {
                moveFrom = *static_cast<const int*>(payload->Data);
                moveTo = i;
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
    }
    if (moveFrom >= 0 && moveTo >= 0 && moveFrom != moveTo) {
        InputManagerAction moved = m_inputActions[moveFrom];
        m_inputActions.erase(m_inputActions.begin() + moveFrom);
        m_inputActions.insert(m_inputActions.begin() + moveTo, moved);
        m_inputSelected = moveTo;
        m_inputListen = InputListen();
    }
}

void ProjectSettingsWindow::drawInputActionDetails(InputManagerAction& action, int actionIndex) {
    ImGui::PushID(actionIndex);
    if (beginSettingsTable("##InputActionTable")) {
        // the first line is the row's own (a jump to it flashes there); the others are fields of its value
        projectBeginSettingsRow("Name");
        char name[128];
        snprintf(name, sizeof(name), "%s", action.name.c_str());
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        if (ImGui::InputText("##InputActionName", name, sizeof(name))) action.name = name;
        if (ImGui::IsItemDeactivatedAfterEdit()) action.name = TagManager::trimName(action.name);
        endSettingsRow("What scripts pass to Input.getAxis / getButton. Unique, case-sensitive.");

        if (settingsui::subRow("Type", action.type != InputManagerActionType::Axis)) action.type = InputManagerActionType::Axis;
        int type = static_cast<int>(action.type);
        const char* typeLabels[] = { "Axis", "Button", "Vector2" };
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        if (textfit::combo("##InputActionType", &type, typeLabels, 3)) action.type = static_cast<InputManagerActionType>(type);
        endSettingsRow("Axis: -1..1 from a positive and a negative side. Button: 0..1, negative buttons are not read. "
            "Vector2: an Input Actions VECTOR2 (a stick, a 2D composite; Window > Input Actions edits its bindings).");

        settingsui::subRow("Description");
        char description[256];
        snprintf(description, sizeof(description), "%s", action.description.c_str());
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        if (ImGui::InputText("##InputActionDescription", description, sizeof(description))) action.description = description;
        endSettingsRow("For you and settings screens; the game does not read it.");

        if (settingsui::subRow("Press Point", action.pressPoint != 0.5f)) action.pressPoint = 0.5f;
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        ImGui::DragFloat("##InputActionPressPoint", &action.pressPoint, 0.01f, 0.01f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        endSettingsRow("How far a gamepad axis or an on-screen stick goes before getButton is true.");

        if (inputPlaying(m_project)) {
            settingsui::subRow("Live");
            InputActions::State state;
            if (InputActions::getState(action.name, state)) {
                const float low = action.type == InputManagerActionType::Axis ? -1.0f : 0.0f;
                const float fraction = std::clamp((state.value - low) / (1.0f - low), 0.0f, 1.0f);
                char overlay[32];
                snprintf(overlay, sizeof(overlay), "%.3f", state.value);
                ImGui::TextColored(state.pressed ? ImVec4(0.35f, 0.85f, 0.4f, 1.0f) : ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], ICON_FA_CIRCLE);
                ImGui::SetItemTooltip(state.pressed ? "Pressed (getButton)" : "Not pressed");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-helpMarkerWidth());
                ImGui::ProgressBar(fraction, ImVec2(-helpMarkerWidth(), 0), overlay);
                endSettingsRow("Input.getAxis of the running game (its definition: what OK last applied).");
            } else {
                ImGui::TextDisabled("Not in the running game yet: OK applies it");
            }
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    int removeBinding = -1, moveUp = -1, moveDown = -1;
    for (int b = 0; b < static_cast<int>(action.bindings.size()); b++) {
        ImGui::PushID(b);
        const std::string header = "Binding " + std::to_string(b + 1) + ": " + inputBindingSummary(action, action.bindings[b]) +
                                   "###InputBinding";
        const bool open = Theme::foldoutHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (open) {
            const float buttonWidth = ImGui::GetFrameHeight();
            ImGui::BeginDisabled(b == 0);
            if (ImGui::Button(ICON_FA_ARROW_UP, ImVec2(buttonWidth, 0))) moveUp = b;
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Move up");
            ImGui::SameLine();
            ImGui::BeginDisabled(b + 1 >= static_cast<int>(action.bindings.size()));
            if (ImGui::Button(ICON_FA_ARROW_DOWN, ImVec2(buttonWidth, 0))) moveDown = b;
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Move down");
            ImGui::SameLine();
            if (ImGui::Button(ICON_FA_TRASH " Remove")) removeBinding = b;
            drawInputBinding(action, actionIndex, b);
        }
        ImGui::PopID();
    }
    if (removeBinding >= 0) {
        action.bindings.erase(action.bindings.begin() + removeBinding);
        m_inputListen = InputListen();
    } else if (moveUp > 0) {
        std::swap(action.bindings[moveUp], action.bindings[moveUp - 1]);
        m_inputListen = InputListen();
    } else if (moveDown >= 0) {
        std::swap(action.bindings[moveDown], action.bindings[moveDown + 1]);
        m_inputListen = InputListen();
    }

    if (ImGui::Button(ICON_FA_PLUS " Add Binding")) ImGui::OpenPopup("##AddInputBinding");
    // the Input Manager's three kinds (other bindings: Window > Input Actions)
    if (ImGui::BeginPopup("##AddInputBinding")) {
        for (int kind = 0; kind < 3; kind++) {
            if (ImGui::MenuItem(inputKindLabels[kind])) {
                action.bindings.push_back(InputManagerFormat::makeBinding(static_cast<InputManagerBindingKind>(kind)));
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

void ProjectSettingsWindow::drawInputControls(const char* id, std::vector<InputControl>& controls, int actionIndex, int bindingIndex, int list) {
    ImGui::PushID(id);
    int remove = -1;
    for (size_t c = 0; c < controls.size(); c++) {
        ImGui::PushID(static_cast<int>(c));
        const std::string label = InputControlNames::name(controls[c]) + " " ICON_FA_XMARK;
        if (c) settingsui::sameLineForButton(label.c_str());
        if (ImGui::SmallButton(label.c_str())) remove = static_cast<int>(c);
        ImGui::SetItemTooltip("Remove");
        ImGui::PopID();
    }
    if (!controls.empty()) settingsui::sameLineForButton(ICON_FA_PLUS);
    if (remove >= 0) controls.erase(controls.begin() + remove);

    if (ImGui::SmallButton(ICON_FA_PLUS)) {
        m_inputControlFilter[0] = '\0';
        ImGui::OpenPopup("##PickControl");
    }
    ImGui::SetItemTooltip("Add a key, mouse button or gamepad button");
    if (ImGui::BeginPopup("##PickControl")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(Theme::dpi(200.0f));
        ImGui::InputTextWithHint("##ControlFilter", "Filter (space, mouse, gamepad...)", m_inputControlFilter, sizeof(m_inputControlFilter));
        const std::string filter = m_inputControlFilter;
        ImGui::BeginChild("##ControlNames", ImVec2(Theme::dpi(220.0f), Theme::dpi(260.0f)));
        auto group = [&](const char* title, const std::vector<std::string>& names) {
            bool shownTitle = false;
            for (const std::string& name : names) {
                if (!filter.empty() && name.find(filter) == std::string::npos) continue;
                if (!shownTitle) {
                    ImGui::TextDisabled("%s", title);
                    shownTitle = true;
                }
                if (ImGui::Selectable(name.c_str())) {
                    InputControl control;
                    if (InputControlNames::parseButton(name, control) &&
                            std::find(controls.begin(), controls.end(), control) == controls.end())
                        controls.push_back(control);
                    ImGui::CloseCurrentPopup();
                }
            }
        };
        group("Keys", InputControlNames::keyNames());
        group("Mouse", InputControlNames::mouseButtonControlNames());
        group("Gamepad", InputControlNames::gamepadButtonControlNames());
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    const bool listening = m_inputListen.action == actionIndex && m_inputListen.binding == bindingIndex && m_inputListen.list == list;
    settingsui::sameLineForButton(listening ? "Press a key or button... (Esc)" : ICON_FA_EAR_LISTEN " Listen");
    if (listening) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_ButtonActive]);
    if (ImGui::SmallButton(listening ? "Press a key or button... (Esc)" : ICON_FA_EAR_LISTEN " Listen")) {
        if (listening) {
            m_inputListen = InputListen();
        } else {
            m_inputListen = InputListen();
            m_inputListen.action = actionIndex;
            m_inputListen.binding = bindingIndex;
            m_inputListen.list = list;
        }
    }
    if (listening) ImGui::PopStyleColor();
    ImGui::SetItemTooltip("Adds the next key or gamepad button you press, or a mouse button clicked on empty space "
                          "(a pad the playing game reads too). Esc or Listen again cancels.");
    ImGui::PopID();
}

void ProjectSettingsWindow::drawInputBinding(InputManagerAction& action, int actionIndex, int bindingIndex) {
    InputManagerBinding& binding = action.bindings[bindingIndex];
    if (!beginSettingsTable("##InputBindingTable")) return;

    // another Input Actions binding (a path, a 2D composite, modifiers...): Window > Input Actions edits it
    if (binding.kind == InputManagerBindingKind::Binding) {
        settingsui::subRow("Binding");
        ImGui::TextWrapped("%s", binding.binding.c_str());
        endSettingsRow("An Input Actions binding the Input Manager's kinds cannot show: Window > Input Actions edits it.");
        ImGui::EndTable();
        return;
    }

    settingsui::subRow("Kind");
    int kind = static_cast<int>(binding.kind);
    ImGui::SetNextItemWidth(-helpMarkerWidth());
    if (textfit::combo("##BindingKind", &kind, inputKindLabels, 3) && kind != static_cast<int>(binding.kind)) {
        binding = InputManagerFormat::makeBinding(static_cast<InputManagerBindingKind>(kind));
        m_inputListen = InputListen();
    }
    endSettingsRow("Unity's Input Manager types: Key or Mouse Button, Joystick Axis, Mouse Movement.");

    const InputManagerBinding defaults = InputManagerFormat::makeBinding(binding.kind);
    auto gamepadRow = [&binding]() {
        if (settingsui::subRow("Gamepad", binding.gamepad != -1)) binding.gamepad = -1;
        std::string preview = binding.gamepad < 0 ? std::string("Any") : "Gamepad " + std::to_string(binding.gamepad);
        ImGui::SetNextItemWidth(-helpMarkerWidth());
        if (settingsui::beginCombo("##BindingGamepad", preview.c_str())) {
            if (ImGui::Selectable("Any", binding.gamepad < 0)) binding.gamepad = -1;
            for (int pad = 0; pad < 16; pad++) {
                if (ImGui::Selectable(("Gamepad " + std::to_string(pad)).c_str(), binding.gamepad == pad)) binding.gamepad = pad;
            }
            ImGui::EndCombo();
        }
        endSettingsRow("The gamepad id (0-15) whose buttons and axes this binding reads; Any reads every connected pad.");
    };

    switch (binding.kind) {
        case InputManagerBindingKind::Buttons: {
            settingsui::subRow(action.type != InputManagerActionType::Button ? "Positive Buttons" : "Buttons");
            drawInputControls("##Positive", binding.positive, actionIndex, bindingIndex, 0);
            if (action.type != InputManagerActionType::Button) {
                settingsui::subRow("Negative Buttons");
                drawInputControls("##Negative", binding.negative, actionIndex, bindingIndex, 1);
            }
            gamepadRow();
            inputNumberRow("Gravity", "##Gravity", binding.gravity, defaults.gravity, 0.1f, 1000.0f,
                "Speed in units per second that the value falls back to 0 when no button is pressed (0: at once).");
            inputNumberRow("Dead", "##Dead", binding.dead, defaults.dead, 0.001f, 0.999f,
                "Values smaller than this read 0.");
            inputNumberRow("Sensitivity", "##Sensitivity", binding.sensitivity, defaults.sensitivity, 0.1f, 1000.0f,
                "Speed in units per second that the value moves to the target (0: at once).");
            if (settingsui::subRow("Snap", binding.snap)) binding.snap = false;
            ImGui::Checkbox("##Snap", &binding.snap);
            endSettingsRow("Pressing the opposite side jumps to 0 first instead of sliding through it.");
            break;
        }
        case InputManagerBindingKind::GamepadAxis: {
            settingsui::subRow("Axis");
            int axis = binding.axis;
            const std::vector<std::string>& axes = InputControlNames::gamepadAxisNames();
            ImGui::SetNextItemWidth(settingsui::valueWidth(Theme::dpi(160.0f), helpMarkerWidth()));
            if (settingsui::beginCombo("##BindingAxis", InputControlNames::gamepadAxisName(axis).c_str())) {
                for (int a = 0; a < static_cast<int>(axes.size()); a++) {
                    if (ImGui::Selectable(axes[a].c_str(), a == axis)) binding.axis = a;
                }
                ImGui::EndCombo();
            }
            const bool listening = m_inputListen.action == actionIndex && m_inputListen.binding == bindingIndex && m_inputListen.list == 2;
            settingsui::sameLineForButton(listening ? "Move a stick or trigger... (Esc)" : ICON_FA_EAR_LISTEN " Listen##Axis");
            if (ImGui::SmallButton(listening ? "Move a stick or trigger... (Esc)" : ICON_FA_EAR_LISTEN " Listen##Axis")) {
                m_inputListen = InputListen();
                if (!listening) {
                    m_inputListen.action = actionIndex;
                    m_inputListen.binding = bindingIndex;
                    m_inputListen.list = 2;
                }
            }
            endSettingsRow("Sticks read -1..1 (up is -1 on the Y axes: Invert makes it positive), triggers 0..1.");
            gamepadRow();
            inputNumberRow("Dead", "##Dead", binding.dead, defaults.dead, 0.01f, 0.999f,
                "The dead zone: below it the axis reads 0, above it the value is rescaled to start at 0.");
            inputNumberRow("Sensitivity", "##Sensitivity", binding.sensitivity, defaults.sensitivity, 0.01f, 100.0f,
                "Multiplies the value.");
            break;
        }
        case InputManagerBindingKind::MouseDelta: {
            settingsui::subRow("Axis");
            int axis = static_cast<int>(binding.mouseAxis);
            ImGui::SetNextItemWidth(-helpMarkerWidth());
            if (textfit::combo("##BindingMouseAxis", &axis, mouseAxisLabels, 3)) binding.mouseAxis = static_cast<MouseDeltaAxis>(axis);
            endSettingsRow("Mouse movement this frame in canvas px (wheel: steps); not clamped to -1..1.");
            inputNumberRow("Sensitivity", "##Sensitivity", binding.sensitivity, defaults.sensitivity, 0.01f, 100.0f,
                "Multiplies the movement (Unity's default 0.1).");
            break;
        }
        case InputManagerBindingKind::Binding:
            // shown read-only above
            break;
    }
    if (settingsui::subRow("Invert", binding.invert)) binding.invert = false;
    ImGui::Checkbox("##Invert", &binding.invert);
    endSettingsRow("Flips the sign.");
    ImGui::EndTable();
}

bool ProjectSettingsWindow::applySettings() {
    if (!hasAndroidAbiSelection(m_androidAbiArmeabiV7a, m_androidAbiArm64V8a, m_androidAbiX86_64)) {
        return false;
    }
    if (!tagsAndLayersError().empty()) {
        return false;
    }
    if (!inputError().empty()) {
        return false;
    }
    if (!m_globalsEdit.error().empty()) {
        return false;
    }
    // The edit buffer truncates long names. Only write back when the value
    // changed, since setName also rebuilds libName and the window title.
    std::string projectName = m_projectNameBuffer;
    if (!projectName.empty() && projectName != m_projectNameOriginal.substr(0, sizeof(m_projectNameBuffer) - 1)) {
        m_project->setName(projectName);
    }

    m_project->settings().setCanvasSize(m_canvasWidth, m_canvasHeight);
    m_project->settings().setScalingMode(scalingModeValues[m_scalingModeIndex]);
    m_project->settings().setPixelsPerUnit(m_pixelsPerUnit);
    m_project->settings().setBitmapTextCacheMiB(m_bitmapTextCacheMiB);
    if (m_project->settings().getUIDefaultFont() != m_uiDefaultFont)
        m_project->settings().setUIDefaultFont(m_uiDefaultFont);
    m_project->settings().setUIKeyboardAvoidance(m_uiKeyboardAvoidance);
    if (m_project->settings().getUIScale() != m_uiScale)
        m_project->settings().setUIScale(m_uiScale);
    m_project->settings().setTextureStrategy(textureStrategyValues[m_textureStrategyIndex]);
    m_project->settings().setVSyncEnabled(m_vsyncEnabled);
    m_project->settings().setAtmosphereQuality({(AtmosphereQuality)m_atmosphereQuality[0], (AtmosphereQuality)m_atmosphereQuality[1],
                                     (AtmosphereQuality)m_atmosphereQuality[2]});
    // Apply says what the project wants: an old project stops being uncapped only if a row changed
    const std::array<FoliageQuality, 3> foliageChosen = {(FoliageQuality)m_foliageQuality[0], (FoliageQuality)m_foliageQuality[1], (FoliageQuality)m_foliageQuality[2]};
    m_project->settings().setFoliageQuality(foliageChosen, m_project->settings().isFoliageQualityDeclared() || foliageChosen != m_project->settings().getFoliageQuality());
    m_project->settings().setFoliageDistanceScale({m_foliageDistanceScale[0], m_foliageDistanceScale[1], m_foliageDistanceScale[2]});
    m_project->settings().setTextureSettings(m_textureSettings);
    m_project->settings().setPlayerLogging(m_playerLogging);
    m_project->settings().setPlayerCrash(m_playerCrash);
    m_project->settings().setHtmlUiMsaaSamples(htmlUiMsaaValues[m_htmlUiMsaaIndex]);
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) {
        m_project->settings().setShadowTier(platform, static_cast<ShadowTier>(m_shadowTiers[platform]));
        m_project->settings().setShadowMemoryMiB(platform, m_shadowMemoryMiB[platform]);
    }
    // an old project writes no key until a tier moves from High (T3 R51)
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        const terraincore::TerrainQuality tier = static_cast<terraincore::TerrainQuality>(m_terrainTiers[platform]);
        if (tier != m_project->settings().getTerrainQualityTier(platform)) {
            m_project->settings().setTerrainQualityTier(platform, tier);
            m_project->settings().setTerrainQualityWritten(true);
        }
    }
    m_project->settings().setShipAllTerrainTiers(m_shipAllTerrainTiers);
    m_project->settings().setCompressTerrainLayers(m_compressTerrainLayers);
    m_project->settings().setWindowMode(windowModeValues[m_windowModeIndex]);
    m_project->settings().setWindowSize(m_windowWidth, m_windowHeight);
    m_project->settings().setWindowResizable(m_windowResizable);

    // The edit buffer truncates long titles. Preserve an untouched title that
    // is longer than the buffer instead of writing back the truncated value.
    if (m_windowTitleBuffer != m_windowTitleOriginal.substr(0, sizeof(m_windowTitleBuffer) - 1)) {
        m_project->settings().setWindowTitle(m_windowTitleBuffer);
    }
    m_project->settings().setWindowIcon(m_windowIcon);

    m_project->settings().getLocalizationSettings() = m_localization;
    m_project->settings().getDialogueSettings() = m_dialogue;

    PresentationSettings& presentation = m_project->settings().getPresentationSettings();
    presentation.defaultOrientation = defaultOrientationValues[std::clamp(m_defaultOrientationIndex, 0, defaultOrientationCount - 1)];
    presentation.allowedOrientations = m_allowedOrientations ? m_allowedOrientations : PresentationSettings{}.allowedOrientations;
    presentation.keepScreenOn = m_keepScreenOn;
    presentation.pauseOnFocusLoss = m_pauseOnFocusLoss;
    presentation.runInBackground = m_runInBackground;
    presentation.targetFrameRate = m_targetFrameRate <= 0 ? -1 : std::min(m_targetFrameRate, 1000);

    ApplicationSettings& application = m_project->settings().getApplicationSettings();
    applyTextBuffer(application.name, m_applicationNameBuffer);
    applyTextBuffer(application.identifier, m_applicationIdentifierBuffer);
    if (!isSharedIdentifierValid(application.identifier)) {
        application.identifier = ApplicationSettings{}.identifier;
    }
    applyTextBuffer(application.version, m_applicationVersionBuffer);
    if (!isAppleVersionValid(application.version)) {
        application.version = ProjectSettings::toAppleVersion(application.version);  // trim, do not discard
    }
    application.build = static_cast<unsigned int>(std::max(1, m_applicationBuild));
    application.allowInsecureHttp = m_allowInsecureHttp;
    // unchanged, it stays never chosen in a project from before the setting
    if (m_microphoneVoiceProcessing != application.isMicrophoneVoiceProcessing()) application.microphoneVoiceProcessing = m_microphoneVoiceProcessing;
    // one undoable step of its own: it decides which app a phone and a store see
    if (m_identifierOnApple != application.identifierOnApple) {
        auto* command = new ProjectSettingsValuesCmd(m_project, {{"player.identifier_on_apple", mcp::Json(m_identifierOnApple)}},
                                                     "Change Use Identifier on iOS and macOS");
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }
    // Microphone Usage Description: one undoable step of the project history (it decides what exports declare)
    {
        std::string usage = application.microphoneUsageDescription;
        applyTextBuffer(usage, m_microphoneUsageBuffer);
        if (usage != application.microphoneUsageDescription) {
            auto* command = new ProjectSettingsValuesCmd(m_project, {{"player.microphone_usage_description", mcp::Json(usage)}},
                                                         "Change Microphone Usage Description");
            command->setNoMerge();
            m_project->getProjectCommandHistory()->addCommand(command);
        }
    }

    m_project->settings().setScriptDirs(m_scriptDirs);
    if (m_cxxStandardIndex < 0 || m_cxxStandardIndex >= cxxStandardCount) {
        m_cxxStandardIndex = 0;
    }
    m_project->settings().setCxxStandard(cxxStandards[m_cxxStandardIndex]);
    m_project->settings().setPhysics2DEnabled(m_physics2DEnabled);
    m_project->settings().setSpriteAtlasMode(m_spriteAtlasMode);
    m_project->settings().setPhysics3DEnabled(m_physics3DEnabled);
    m_project->settings().setInputActionsAsset(m_inputActionsAsset);
    m_project->settings().setInputDeadzone(m_inputDeadzone);
    m_project->settings().setSimulateTouchFromMouse(m_simulateTouchFromMouse);
    m_project->settings().setDragThreshold(m_dragThreshold);
    m_project->settings().setLinuxTouch(m_linuxTouch);
    // (an older project's file gets the field only when the row changed)
    if (m_project->settings().isRawMouseDelta() != m_rawMouseDelta)
        m_project->getProjectCommandHistory()->addCommand(new MouseDeltaCmd(m_project, m_rawMouseDelta));
    m_project->settings().setAndroidMouseEvents(m_androidMouseEvents);
    m_project->settings().setFixedTimestep(m_fixedTimestep);
    m_project->settings().setMaximumDeltaTime(m_maximumDeltaTime);
    m_project->settings().setSmoothStartFrames(m_smoothStartFrames);
    m_gamepadCursor.graphic = m_gamepadCursorGraphic;
    m_project->settings().setGamepadCursorSettings(m_gamepadCursor);
    m_project->settings().setPixelArtSettings(m_pixelArt);
    m_project->settings().setDefaultFilterMode(m_defaultFilterIndex == 1 ? TextureFilterMode::Point : TextureFilterMode::Bilinear);
    // a built-in Default Palette is the project's copy of it (S43 R7), made now
    if (m_defaultPalette.rfind(pixelart::kBuiltinPrefix, 0) == 0) {
        pixelart::ResolvedPalette resolved;
        bool wroteCopy = false;
        std::string error;
        if (pixelart::usePalette(*m_project, m_defaultPalette, resolved, wroteCopy, error))
            m_defaultPalette = resolved.path;
        else
            Out::warning("Default Palette: %s", error.c_str());
    }
    if (m_defaultPalette.rfind(pixelart::kBuiltinPrefix, 0) != 0)
        m_project->settings().setDefaultPalette(FileUtils::pathFromUtf8(m_defaultPalette));
    m_project->settings().setPhysics3DWorldSettings(m_physics3DWorld);
    m_project->settings().setParticleWorldBudget((uint32_t)std::clamp(m_particleWorldBudget, 0, (int)ProjectSettings::maxParticleWorldBudget));
    // undoable: the pool size applies to the running game at once
    if (const uint32_t maxDecals = (uint32_t)std::clamp(m_maxDecals, (int)ProjectSettings::minMaxDecals, (int)ProjectSettings::maxMaxDecals);
            maxDecals != m_project->settings().getMaxDecals()) {
        auto* command = new MaxDecalsSettingsCmd(m_project, m_project->settings().getMaxDecals(), maxDecals);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }
    m_project->settings().setParticleQaSettings(m_particleQa);
    // (the Validate Albedo range keeps its minimum under its maximum: dragged past, they swap)
    if (m_procMatQa.validateAlbedoMin > m_procMatQa.validateAlbedoMax)
        std::swap(m_procMatQa.validateAlbedoMin, m_procMatQa.validateAlbedoMax);
    m_project->settings().setProcMatQaSettings(m_procMatQa);
    m_project->settings().setVfxQaSettings(m_vfxQa);
    m_project->settings().setVfxReduceFlashing(m_vfxReduceFlashing);
    m_project->shaders().setRuntimeShadersEnabled(m_runtimeShadersEnabled);
    m_project->settings().setDynamicBatching(m_dynamicBatching);
    m_project->settings().setMobilePbrTier(mobilePbrTierValues[m_mobilePbrTierIndex]);
    m_project->settings().setLightMode(static_cast<LightMode>(std::clamp(m_lightModeIndex, 0, lightModeCount - 1)));

    // The project already carries the values applied above
    const std::string inheritedName = m_project->settings().getApplicationName();
    const std::string inheritedIdentifier = m_project->settings().getApplicationIdentifier();
    const std::string inheritedVersion = m_project->settings().getApplicationVersion();
    const std::string inheritedBuild = m_project->settings().getApplicationBuild();

    WebProjectSettings& web = m_project->settings().getWebProjectSettings();
    applyOverride(web.applicationName, m_webApplicationNameBuffer, inheritedName);
    web.favicon = m_webFavicon;
    web.customHtmlShell = m_webCustomHtmlShell;
    applyTextBuffer(web.headInclude, m_webHeadIncludeBuffer);
    web.resizeCanvasToWindow = m_webResizeCanvasToWindow;
    web.hideEmscriptenUI = m_webHideEmscriptenUI;
    web.scriptUrls = nonEmpty(m_webScriptUrls);
    web.viewportFitCover = m_webViewportFitCover;
    if (m_webTransparentCanvas != web.transparentCanvas.value_or(false)) web.transparentCanvas = m_webTransparentCanvas;
    if (m_webOneStepPerWheelNotch != web.oneStepPerWheelNotch.value_or(false)) web.oneStepPerWheelNotch = m_webOneStepPerWheelNotch;
    if (m_webMaxPixelRatio != web.maxPixelRatio.value_or(1.0f)) web.maxPixelRatio = m_webMaxPixelRatio;
    if (m_webCanvasAntialiasing != web.canvasAntialiasing.value_or(true)) web.canvasAntialiasing = m_webCanvasAntialiasing;
    web.memoryBudgetMB = static_cast<unsigned int>(m_webMemoryBudgetMB);

    LinuxProjectSettings& linuxSettings = m_project->settings().getLinuxProjectSettings();
    applyOverride(linuxSettings.applicationName, m_linuxApplicationNameBuffer, inheritedName);
    applyTextBuffer(linuxSettings.comment, m_linuxCommentBuffer);
    applyTextBuffer(linuxSettings.categories, m_linuxCategoriesBuffer);
    if (linuxSettings.categories.empty()) {
        linuxSettings.categories = LinuxProjectSettings{}.categories;
    }

    WindowsProjectSettings& windows = m_project->settings().getWindowsProjectSettings();
    applyOverride(windows.productName, m_windowsProductNameBuffer, inheritedName);
    applyTextBuffer(windows.companyName, m_windowsCompanyNameBuffer);
    // Compared through the padding export applies, so "2.5" and "2.5.0.0" both read as shared
    const std::string inheritedWindowsVersion = m_project->settings().getApplicationFileVersion();
    auto applyWindowsVersion = [&inheritedWindowsVersion](std::string& value, const auto& buffer) {
        const bool wasInheriting = value.empty();
        applyTextBuffer(value, buffer);
        if (value.empty()) return;
        if (!isWindowsVersionValid(value)
                || (wasInheriting && ProjectSettings::toFourPartVersion(value) == inheritedWindowsVersion)) {
            value.clear();
        }
    };

    applyWindowsVersion(windows.fileVersion, m_windowsFileVersionBuffer);
    applyWindowsVersion(windows.productVersion, m_windowsProductVersionBuffer);

    MacOSProjectSettings& macOS = m_project->settings().getMacOSProjectSettings();
    applyOverride(macOS.applicationName, m_macOSApplicationNameBuffer, inheritedName);
    applyOverride(macOS.bundleIdentifier, m_macOSBundleIdentifierBuffer, inheritedIdentifier, isAppleBundleIdentifierValid);
    applyAppleVersion(macOS.versionName, m_macOSVersionNameBuffer, inheritedVersion, isAppleVersionValid);
    applyAppleVersion(macOS.buildNumber, m_macOSBuildNumberBuffer, inheritedBuild, isAppleBuildValid);
    macOS.icon = m_macOSIcon;
    macOS.highDpi = m_macOSHighDpi;
    macOS.plistEntries = plistMap(m_macosPlistEntries);
    macOS.frameworks = nonEmpty(m_macosFrameworks);

    IOSProjectSettings& ios = m_project->settings().getIOSProjectSettings();
    applyOverride(ios.applicationName, m_iosApplicationNameBuffer, inheritedName);
    applyOverride(ios.bundleIdentifier, m_iosBundleIdentifierBuffer, inheritedIdentifier, isAppleBundleIdentifierValid);
    applyAppleVersion(ios.versionName, m_iosVersionNameBuffer, inheritedVersion, isAppleVersionValid);
    applyAppleVersion(ios.buildNumber, m_iosBuildNumberBuffer, inheritedBuild, isAppleBuildValid);
    ios.icon = m_iosIcon;
    ios.plistEntries = plistMap(m_iosPlistEntries);
    ios.plistXml = m_iosPlistXml;
    ios.frameworks = nonEmpty(m_iosFrameworks);
    ios.cocoapods.clear();
    for (NativeCocoaPod pod : m_iosCocoapods) {
        pod.name = trimmed(pod.name);
        pod.version = trimmed(pod.version);
        pod.source = trimmed(pod.source);
        if (!pod.name.empty()) ios.cocoapods.push_back(pod);
    }
    ios.swiftPackages.clear();
    for (NativeSwiftPackage package : m_iosSwiftPackages) {
        package.url = trimmed(package.url);
        package.version = trimmed(package.version);
        if (!package.url.empty()) ios.swiftPackages.push_back(package);
    }
    ios.entitlementsXml = m_iosEntitlementsXml;
    ios.deploymentTarget = trimmed(m_iosDeploymentTarget).empty() ? IOSProjectSettings().deploymentTarget : trimmed(m_iosDeploymentTarget);
    ios.hideStatusBar = m_iosHideStatusBar;
    ios.hideHomeIndicator = m_iosHideHomeIndicator;
    ios.supportsHighRefreshRate = m_iosSupportsHighRefreshRate;
    applyTextBuffer(ios.teamId, m_iosTeamIdBuffer);
    ios.exportMethod = iosExportMethods[std::clamp(m_iosExportMethodIndex, 0, static_cast<int>(IM_ARRAYSIZE(iosExportMethods)) - 1)];

    // one undoable step: the edits go into a copy that the command applies
    AndroidProjectSettings android = m_project->settings().getAndroidProjectSettings();
    applyOverride(android.applicationName, m_androidApplicationNameBuffer, inheritedName);
    applyOverride(android.packageName, m_androidPackageNameBuffer, inheritedIdentifier, isJavaPackageNameValid);
    // Anything but a positive integer goes back to inheriting the shared build.
    const bool versionCodeWasInheriting = android.versionCode == 0;
    android.versionCode = parseAndroidVersionCode(m_androidVersionCodeBuffer);
    if (versionCodeWasInheriting && android.versionCode == m_project->settings().getApplicationVersionCode()) {
        android.versionCode = 0;
    }
    applyOverride(android.versionName, m_androidVersionNameBuffer, inheritedVersion);
    android.launcherIcon = m_androidLauncherIcon;
    android.adaptiveIconForeground = m_androidAdaptiveIconForeground;
    android.adaptiveIconBackground = m_androidAdaptiveIconBackground;
    android.minSdk = static_cast<unsigned int>(std::max(static_cast<int>(AndroidProjectSettings::MIN_SDK_FLOOR), m_androidMinSdk));
    android.targetSdk = static_cast<unsigned int>(std::max(m_androidMinSdk, m_androidTargetSdk));
    android.abiArmeabiV7a = m_androidAbiArmeabiV7a;
    android.abiArm64V8a = m_androidAbiArm64V8a;
    android.abiX86_64 = m_androidAbiX86_64;
    android.permissions = m_androidPermissions;
    android.internetAccess = m_androidInternetAccessIndex == 1 ? AndroidInternetAccess::Require : AndroidInternetAccess::Auto;
    android.gradleDependencies = nonEmpty(m_gradleDependencies);
    android.gradleRepositories = nonEmpty(m_gradleRepositories);
    android.gradleProperties = nonEmpty(m_gradleProperties);
    android.gradlePlugins = nonEmpty(m_gradlePlugins);
    android.extraPermissions = nonEmpty(m_extraPermissions);
    android.manifestXml = m_manifestXml;
    android.manifestApplicationXml = m_manifestApplicationXml;
    android.allowBackup = m_androidAllowBackup;
    android.fullscreen = m_androidFullscreen;
    android.endProcessOnQuit = m_androidEndProcessOnQuit;
    android.packageFormat = androidPackageFormats[std::clamp(m_androidPackageFormatIndex, 0, static_cast<int>(IM_ARRAYSIZE(androidPackageFormats)) - 1)];
    android.debugSymbols = androidDebugSymbols[std::clamp(m_androidDebugSymbolsIndex, 0, static_cast<int>(IM_ARRAYSIZE(androidDebugSymbols)) - 1)];
    android.keystorePath = m_androidKeystorePath;
    applyTextBuffer(android.keystoreAlias, m_androidKeystoreAliasBuffer);
    if (isAndroidPackageSuffixValid(m_androidDebugPackageSuffixBuffer) || m_androidDebugPackageSuffixBuffer[0] == '\0')
        applyTextBuffer(android.debugPackageSuffix, m_androidDebugPackageSuffixBuffer);
    if (!(android == m_project->settings().getAndroidProjectSettings())) {
        auto* command = new AndroidSettingsCmd(m_project, android);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }

    const SceneProject* startScene = m_project->getScene(m_startSceneId);
    if (startScene && !startScene->filepath.empty()) {
        m_project->setStartSceneId(startScene->id);
    } else {
        m_project->setStartSceneId(NULL_PROJECT_SCENE);
    }

    m_project->settings().getLoadingSettings() = m_loadingSettings;
    // undoable: the next Apple export composes its privacy manifest from them
    {
        // OK stays disabled while the manifest is invalid (applePrivacyError)
        const ApplePrivacy::Manifest privacy = editedApplePrivacy();
        if (privacy != m_project->settings().getApplePrivacy() && ApplePrivacy::validate(privacy).empty()) {
            ApplePrivacySettingsCmd* command = new ApplePrivacySettingsCmd(m_project, privacy);
            command->setNoMerge();
            m_project->getProjectCommandHistory()->addCommand(command);
        }
    }
    // undoable: the reserve applies to the editor's job system at once
    if (m_threading != m_project->settings().getThreadingSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new ThreadingSettingsCmd(m_project, m_threading));
    }
    // undoable: the budget and warm draws apply to the editor at once
    if (m_saveGame != m_project->settings().getSaveGameSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new SaveGameSettingsCmd(m_project, m_saveGame));
    }
    // (no row edited: one a build stored since the window opened stays)
    if ((m_keepSaveFolder || m_saveFolderShown != m_saveFolderBuffer) && (!m_saveFolderBuffer[0] || isSaveFolderId(m_saveFolderBuffer))) {
        m_project->getProjectCommandHistory()->addCommand(new SaveFolderCmd(m_project, m_saveFolderBuffer));
        m_saveFolderShown = m_saveFolderBuffer;
        m_keepSaveFolder = false;
    }
    if (m_shaderCreation != m_project->shaders().getShaderCreationSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new ShaderCreationSettingsCmd(m_project, m_shaderCreation));
    }
    // undoable: the editor's documents follow at once
    if (m_htmlUiRender != m_project->settings().getHtmlUiRenderSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new HtmlUiRenderSettingsCmd(m_project, m_htmlUiRender));
    }
    // undoable: the editor's scenes draw with them at once
    if (m_drawSubmission != m_project->settings().getDrawSubmissionSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new DrawSubmissionSettingsCmd(m_project, m_drawSubmission));
    }
    // undoable: Lua's defaults and the Game view's preview take them at once
    if (m_transitions != m_project->settings().getTransitionDefaults()) {
        auto* command = new TransitionSettingsCmd(m_project, m_transitions);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }
    // undoable: the Device Tier table and the rest (the Game view simulates a tier with it)
    if (m_deviceSettings != m_project->settings().getDeviceSettings()) {
        auto* command = new DeviceSettingsCmd(m_project, m_deviceSettings);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }
    // undoable: every scene's crowds and grids read them at their next fixed tick
    if (m_modelSettings != m_project->models().getModelSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new ModelSettingsCmd(m_project, m_modelSettings));
    }
    if (m_navigation != m_project->settings().getNavigationSettings()) {
        m_project->getProjectCommandHistory()->addCommand(new NavigationSettingsCmd(m_project, m_navigation));
    }

    // Title Art: one undoable step of the project history
    if (m_titleArt != m_project->settings().getTitleArtSettings()) {
        auto* command = new TitleArtSettingsCmd(m_project, m_project->settings().getTitleArtSettings(), m_titleArt);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }

    // Queries Hit Triggers: one undoable step per row changed
    for (const bool is2D : {false, true}) {
        PhysicsQuerySettings changed = m_project->settings().getPhysicsQuerySettings();
        (is2D ? changed.hitTriggers2D : changed.hitTriggers3D) = is2D ? m_physicsQueries.hitTriggers2D : m_physicsQueries.hitTriggers3D;
        if (changed != m_project->settings().getPhysicsQuerySettings()) {
            auto* command = new PhysicsQuerySettingsCmd(m_project, m_project->settings().getPhysicsQuerySettings(), changed);
            command->setNoMerge();
            m_project->getProjectCommandHistory()->addCommand(command);
        }
    }

    // Physics 2D > New Scenes: one undoable step per row changed
    {
        const Physics2DNewSceneSettings& current = m_project->settings().getPhysics2DNewSceneSettings();
        const std::pair<const char*, bool> rows[] = {
            {"physics2d.new_scene_continuous_chains", m_physics2DNewScenes.continuousChains != current.continuousChains},
            {"physics2d.new_scene_continuous_pairs", m_physics2DNewScenes.continuousPairs != current.continuousPairs}};
        const bool values[] = {m_physics2DNewScenes.continuousChains, m_physics2DNewScenes.continuousPairs};
        for (size_t i = 0; i < 2; i++) {
            if (!rows[i].second) continue;
            auto* command = new ProjectSettingsValuesCmd(m_project, {{rows[i].first, mcp::Json(values[i])}},
                                                         i == 0 ? "Change New Scene Continuous Chains" : "Change New Scene Continuous Pairs");
            command->setNoMerge();
            m_project->getProjectCommandHistory()->addCommand(command);
        }
    }

    // Debug: one undoable step of the project history
    if (m_debugSettings != m_project->settings().getDebugSettings()) {
        auto* command = new DebugSettingsCmd(m_project, m_project->settings().getDebugSettings(), m_debugSettings);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }

    m_project->settings().setPackNativeResources(m_packNativeResources);
    m_project->settings().setVersionControlMetadata(m_versionControlMetadata);
    m_project->settings().setBuildMethod(buildMethodNames[std::clamp(m_buildMethodIndex, 0, 2)]);
    m_project->settings().setPackContent(m_packContent);
    m_project->settings().setStripEngineCode(m_stripEngineCode);
    // Download Budget: one undoable step of the project history
    {
        std::vector<std::pair<std::string, mcp::Json>> budgets;
        for (size_t f = 0; f < kModelFamilyCount; f++) {
            if (m_downloadBudgetMB[f] != m_project->settings().getDownloadBudgetMB((ModelFamily)f))
                budgets.push_back({std::string("player.download_budget_mb.") + modelFamilyName((ModelFamily)f), m_downloadBudgetMB[f]});
        }
        if (!budgets.empty()) {
            auto* command = new ProjectSettingsValuesCmd(m_project, std::move(budgets), "Change Download Budget");
            command->setNoMerge();
            m_project->getProjectCommandHistory()->addCommand(command);
        }
    }
    // Excluded Folders: one undo step, applied through its settings row (and rescanned there)
    if (m_excludedFolders != m_project->settings().getExcludedFolders()) {
        auto* command = new ProjectSettingsValuesCmd(m_project, {{"editor.excluded_folders", mcp::Json(m_excludedFolders)}}, "Change Excluded Folders");
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }
    // S98 REQ-44: one undo step
    if (m_assetStripping != m_project->settings().getAssetStripping()) {
        auto* command = new AssetStrippingSettingsCmd(m_project, m_assetStripping);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }
    m_project->settings().setVcsProjectSettings(m_vcs);

    // a name typed into New Tag Name but not added yet is kept rather than lost
    std::vector<std::string> tags = m_tags;
    if (m_newTagBuffer[0] != '\0' && newTagError().empty()) {
        tags.push_back(TagManager::trimName(m_newTagBuffer));
    }
    // GameObjects keep a removed tag, as in Unity; scripts then see it as not defined
    m_project->settings().setTagsAndLayers(tags, m_layerNames);
    m_project->settings().setLayerCollisionMatrices(m_layerCollision3D, m_layerCollision2D);

    // Audio: one undoable step too
    {
        AudioSettings audio = m_audioSettings;
        audio.mixer = FileUtils::pathToGenericUtf8(FileUtils::pathFromUtf8(m_audioMixerBuffer));
        while (!audio.mixer.empty() && audio.mixer.back() == ' ') audio.mixer.pop_back();
        // "assets/audio/Main.mixer" typed as the Project window shows it
        if (audio.mixer.rfind("assets/", 0) == 0 && !std::filesystem::exists(m_project->resolveAssetPath(FileUtils::pathFromUtf8(audio.mixer)))) {
            audio.mixer = audio.mixer.substr(7);
        }
        audio.defaultOutputGroup = m_audioDefaultGroupBuffer;
        audio.musicGroup = m_audioMusicGroupBuffer;
        if (audio != m_project->settings().getAudioSettings()) {
            auto* command = new AudioSettingsCmd(m_project, m_project->settings().getAudioSettings(), audio);
            command->setNoMerge();
            m_project->getProjectCommandHistory()->addCommand(command);
        }
    }

    // Input Manager: one undoable step of the project history (Edit > Undo with the Project
    // window focused, MCP undo scope project), into the asset just set (made when there is none)
    for (InputManagerAction& action : m_inputActions) action.name = TagManager::trimName(action.name);
    if (m_inputManagerReadable && InputManagerFormat::actionsToJson(m_inputActions) != InputManagerFormat::actionsToJson(m_inputOriginal)) {
        auto* command = new InputActionsCmd(m_project, m_inputActions);
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
    }

    // the rows drawn from their registry entry: one undoable step
    if (!m_rowEdits.empty()) {
        std::vector<std::pair<std::string, mcp::Json>> values(m_rowEdits.begin(), m_rowEdits.end());
        auto* command = new ProjectSettingsValuesCmd(m_project, std::move(values), "Change Project Settings");
        command->setNoMerge();
        m_project->getProjectCommandHistory()->addCommand(command);
        m_rowEdits.clear();
    }

    // Shader Globals: one undoable step too; a renamed global's bindings follow it
    m_globalsEdit.commit();

    // the standalone build's main.cpp bakes these settings in
    m_project->cook().markGeneratedSourcesDirty();

    return m_project->saveProjectFile();
}


// ---------------------------------------------------------------------------- Shader Globals

void ProjectSettingsWindow::refreshShaderGlobalUses() {
    m_shaderGlobalUses = m_project ? ShaderGlobalsUsage::find(m_project) : std::vector<ShaderGlobalsUsage::Use>();
    m_shaderGlobalUsesScanned = true;
}

static const ShaderGlobalType shaderGlobalTypes[] = {
    ShaderGlobalType::Float, ShaderGlobalType::Vector2, ShaderGlobalType::Vector3, ShaderGlobalType::Vector4,
    ShaderGlobalType::Color, ShaderGlobalType::Matrix4, ShaderGlobalType::FloatArray, ShaderGlobalType::Vector4Array,
    ShaderGlobalType::Texture2D, ShaderGlobalType::TextureCube};
static const char* const shaderGlobalTypeLabels[] = {
    "Float", "Vector2", "Vector3", "Vector4", "Color", "Matrix4", "Float Array", "Vector4 Array", "Texture 2D", "Texture Cube"};

bool ProjectSettingsWindow::drawShaderGlobalValue(const char* id, ShaderGlobalType type, unsigned int arraySize, std::vector<Vector4>& values) {
    const unsigned int slots = ShaderGlobals::getSlotCount(type, arraySize);
    if (values.size() < slots) values.resize(slots, Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    bool changed = false;
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(-1);
    switch (type) {
        case ShaderGlobalType::Float:
            changed = ImGui::DragFloat("##value", &values[0].x, 0.01f);
            break;
        case ShaderGlobalType::Vector2:
        case ShaderGlobalType::Vector3:
        case ShaderGlobalType::Vector4: {
            float fields[4] = {values[0].x, values[0].y, values[0].z, values[0].w};
            if (ImGui::DragScalarN("##value", ImGuiDataType_Float, fields, ShaderGlobals::getComponentCount(type), 0.01f)) {
                values[0] = Vector4(fields[0], fields[1], fields[2], fields[3]);
                changed = true;
            }
            break;
        }
        case ShaderGlobalType::Color: {
            // edited as sRGB, stored linear (alpha as is): the Color window (ui::colorField)
            ui::ColorFieldOptions colorOptions;
            colorOptions.label = "Shader Global Color";
            Vector4 color = values[0];
            const ui::EditPhase phase = ui::colorField("##value", color, colorOptions);
            if (phase == ui::EditPhase::Changing || phase == ui::EditPhase::Cancelled || phase == ui::EditPhase::Applied) {
                values[0] = color;
                changed = true;
            }
            break;
        }
        case ShaderGlobalType::Matrix4:
        case ShaderGlobalType::FloatArray:
        case ShaderGlobalType::Vector4Array: {
            // a summary that opens the grid / element list
            std::string summary;
            if (type == ShaderGlobalType::Matrix4) {
                const bool identity = values[0] == Vector4(1, 0, 0, 0) && values[1] == Vector4(0, 1, 0, 0) &&
                                      values[2] == Vector4(0, 0, 1, 0) && values[3] == Vector4(0, 0, 0, 1);
                summary = identity ? "Identity" : "Matrix";
            } else {
                summary = std::to_string(slots) + (type == ShaderGlobalType::FloatArray ? " floats" : " vectors");
            }
            if (ImGui::Button((summary + "  " ICON_FA_PEN "##edit").c_str(), ImVec2(-1, 0)))
                ImGui::OpenPopup("##values_popup");
            if (ImGui::BeginPopup("##values_popup")) {
                if (type == ShaderGlobalType::Matrix4) {
                    // rows on screen, stored column-major (values[c] is column c)
                    ImGui::TextDisabled("Rows of the matrix (stored by column)");
                    auto at = [&values](int column, int row) -> float& {
                        Vector4& v = values[column];
                        return row == 0 ? v.x : row == 1 ? v.y : row == 2 ? v.z : v.w;
                    };
                    for (int r = 0; r < 4; r++) {
                        float row[4] = {at(0, r), at(1, r), at(2, r), at(3, r)};
                        ImGui::SetNextItemWidth(Theme::dpi(320.0f));
                        if (ImGui::DragFloat4(("##row" + std::to_string(r)).c_str(), row, 0.01f)) {
                            for (int c = 0; c < 4; c++) at(c, r) = row[c];
                            changed = true;
                        }
                    }
                    if (ImGui::Button("Identity")) {
                        values = {Vector4(1, 0, 0, 0), Vector4(0, 1, 0, 0), Vector4(0, 0, 1, 0), Vector4(0, 0, 0, 1)};
                        changed = true;
                    }
                } else {
                    ImGui::BeginChild("##elements", ImVec2(Theme::dpi(360.0f), std::min(Theme::dpi(300.0f), ImGui::GetFrameHeightWithSpacing() * slots + 4)));
                    for (unsigned int e = 0; e < slots; e++) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("[%u]", e);
                        ImGui::SameLine(Theme::dpi(40.0f));
                        ImGui::SetNextItemWidth(-1);
                        if (type == ShaderGlobalType::FloatArray) {
                            changed |= ImGui::DragFloat(("##e" + std::to_string(e)).c_str(), &values[e].x, 0.01f);
                        } else {
                            float fields[4] = {values[e].x, values[e].y, values[e].z, values[e].w};
                            if (ImGui::DragFloat4(("##e" + std::to_string(e)).c_str(), fields, 0.01f)) {
                                values[e] = Vector4(fields[0], fields[1], fields[2], fields[3]);
                                changed = true;
                            }
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::EndPopup();
            }
            break;
        }
        default:
            break;
    }
    ImGui::PopID();
    return changed;
}

bool ProjectSettingsWindow::drawShaderGlobalTexture(const char* id, ShaderGlobalType type, std::string& path) {
    bool changed = false;
    ImGui::PushID(id);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float buttonWidth = ImGui::CalcTextSize(ICON_FA_FOLDER_OPEN).x + style.FramePadding.x * 2.0f;
    const std::string shown = path.empty() ? (type == ShaderGlobalType::TextureCube ? "Black" : "White") : fs::path(path).filename().string();
    ImGui::PushStyleColor(ImGuiCol_Text, path.empty() ? style.Colors[ImGuiCol_TextDisabled] : style.Colors[ImGuiCol_Text]);
    ImGui::Button((shown + "##slot").c_str(), ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x - (buttonWidth + style.ItemSpacing.x) * 2.0f), 0));
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\nDrop an image here%s", path.empty() ? "No texture: the shader reads the fallback" : path.c_str(),
                          type == ShaderGlobalType::TextureCube ? " (a cube map: one image with the six faces)" : "");
    auto assign = [&](const std::string& absolutePath) {
        if (!m_project->isInsideAssetsPath(absolutePath)) {
            Backend::getApp().registerOutsideAssetsAlert(absolutePath);
            return;
        }
        path = m_project->normalizeToAssetsRelative(absolutePath).generic_string();
        changed = true;
    };
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("resource_files")) {
            std::vector<std::string> received = Util::getStringsFromPayload(payload);
            if (!received.empty() && Util::isImageFile(received[0])) assign(received[0]);
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::SameLine();
    if (ImGui::Button(ICON_FA_FOLDER_OPEN "##pick")) {
        const std::string selected = FileDialogs::openFileDialog(m_project->getAssetsPath().string(), FILE_DIALOG_IMAGE);
        if (!selected.empty()) assign(selected);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(path.empty());
    if (ImGui::Button(ICON_FA_XMARK "##clear")) {
        path.clear();
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    return changed;
}

void ProjectSettingsWindow::drawShaderGlobals() {
    if (!settingsui::beginRow("graphics.shader_globals")) return;
    if (!m_shaderGlobalUsesScanned) refreshShaderGlobalUses();
    const bool playing = m_project && m_project->isAnyScenePlaying();
    const ImGuiStyle& style = ImGui::GetStyle();

    drawSectionNote("Values every shader can read: a member of the same name in a u_vs_globals / u_fs_globals block (or a texture "
                    "uniform of the name), or a library shader parameter bound to it with the link button in the Inspector. Scripts set "
                    "them with Shader.setGlobal*; Play starts and stops with these defaults.");

    bool edited = false;
    std::vector<ShaderGlobalsEdit::Row>& shaderGlobalRows = m_globalsEdit.rows();
    if (ImGui::Button(ICON_FA_PLUS " Add")) {
        m_globalsEdit.add();
        edited = true;
    }
    settingsui::sameLineForButton(ICON_FA_COPY " Copy GLSL: Vertex");
    // the declarations to paste into a shader: the selected rows, else all
    std::vector<std::string> selected;
    for (const ShaderGlobalsEdit::Row& row : shaderGlobalRows) {
        if (row.selected) selected.push_back(row.decl.name);
    }
    const std::vector<ShaderGlobalDecl> decls = m_globalsEdit.decls();
    ImGui::BeginDisabled(decls.empty());
    if (ImGui::Button(ICON_FA_COPY " Copy GLSL: Vertex")) ImGui::SetClipboardText(ShaderGlobals::getGlslBlock(decls, ShaderStageType::VERTEX, selected).c_str());
    ImGui::SetItemTooltip("The u_vs_globals block of %s, for a .vert", selected.empty() ? "every global" : "the checked globals");
    settingsui::sameLineForButton(ICON_FA_COPY " Fragment");
    if (ImGui::Button(ICON_FA_COPY " Fragment")) ImGui::SetClipboardText(ShaderGlobals::getGlslBlock(decls, ShaderStageType::FRAGMENT, selected).c_str());
    ImGui::SetItemTooltip("The u_fs_globals block and texture uniforms of %s, for a .frag", selected.empty() ? "every global" : "the checked globals");
    ImGui::EndDisabled();
    settingsui::sameLineForButton(ICON_FA_ROTATE);
    if (ImGui::Button(ICON_FA_ROTATE "##refresh_uses")) refreshShaderGlobalUses();
    ImGui::SetItemTooltip("Scan the open scenes again for what uses the globals (Used by)");
    if (playing) {
        settingsui::sameLineForButton("Copy Live Values to Defaults");
        if (ImGui::Button("Copy Live Values to Defaults")) {
            for (ShaderGlobalsEdit::Row& row : shaderGlobalRows) {
                ShaderGlobalValue live;
                if (ShaderGlobals::isTexture(row.decl.type) || !ShaderGlobals::get(ShaderGlobals::findID(row.decl.name), live)) continue;
                if (live.type == row.decl.type && live.values.size() == row.decl.defaultValue.size()) row.decl.defaultValue = live.values;
            }
            edited = true;
        }
        ImGui::SetItemTooltip("The values scripts or the Live column set now become the defaults (saved with OK)");
    }

    const int columns = playing ? 7 : 6;
    const ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_SizingStretchProp;
    if (!shaderGlobalRows.empty() && ImGui::BeginTable("##ShaderGlobalsTable", columns, flags)) {
        ImGui::TableSetupColumn("##select", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        ImGui::TableSetupColumn("Default", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        if (playing) ImGui::TableSetupColumn("Live", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("Used by", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Used by").x + style.CellPadding.x * 2.0f);
        ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
        ImGui::TableHeadersRow();

        int removeRow = -1;
        for (int i = 0; i < (int)shaderGlobalRows.size(); i++) {
            ShaderGlobalsEdit::Row& row = shaderGlobalRows[i];
            ImGui::PushID(i);
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            ImGui::Checkbox("##selected", &row.selected);
            ImGui::SetItemTooltip("In Copy GLSL (none checked: every global)");

            // the name, checked as typed (a GLSL identifier, not u_ / gl_, no duplicates)
            ImGui::TableNextColumn();
            std::string nameError;
            ShaderGlobals::isValidName(row.nameBuffer, &nameError);
            for (int j = 0; j < (int)shaderGlobalRows.size() && nameError.empty(); j++) {
                if (j != i && shaderGlobalRows[j].decl.name == row.nameBuffer) nameError = "another global is named '" + std::string(row.nameBuffer) + "'";
            }
            if (!nameError.empty()) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.4f, 0.35f, 1.0f));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##name", row.nameBuffer, sizeof(row.nameBuffer), ImGuiInputTextFlags_CharsNoBlank)) {
                row.decl.name = row.nameBuffer;
                edited = true;
            }
            if (!nameError.empty()) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) {
                if (!nameError.empty())
                    ImGui::SetTooltip("%s", nameError.c_str());
                else if (!row.originalName.empty() && row.originalName != row.decl.name)
                    ImGui::SetTooltip("Renamed from %s: bindings follow it on OK. Shaders keep their member names: rename them in the GLSL too.",
                                      row.originalName.c_str());
                else
                    ImGui::SetTooltip("The GLSL member (or texture uniform) name shaders declare; Unity's leading _ is fine");
            }

            ImGui::TableNextColumn();
            int typeIndex = 0;
            for (int t = 0; t < (int)std::size(shaderGlobalTypes); t++) {
                if (shaderGlobalTypes[t] == row.decl.type) typeIndex = t;
            }
            ImGui::SetNextItemWidth(-1);
            if (textfit::combo("##type", &typeIndex, shaderGlobalTypeLabels, (int)std::size(shaderGlobalTypeLabels)) &&
                    shaderGlobalTypes[typeIndex] != row.decl.type) {
                // another type starts from its own default
                row.decl = ShaderGlobals::makeDecl(row.decl.name, shaderGlobalTypes[typeIndex], 4);
                edited = true;
            }
            if (ShaderGlobals::isArray(row.decl.type)) {
                int size = (int)row.decl.arraySize;
                ImGui::SetNextItemWidth(-1);
                if (ImGui::InputInt("##size", &size)) {
                    size = std::clamp(size, 1, (int)ShaderGlobals::MAX_ARRAY_SIZE);
                    if (size != (int)row.decl.arraySize) {
                        row.decl.arraySize = (unsigned int)size;
                        row.decl.defaultValue.resize(size, Vector4(0.0f, 0.0f, 0.0f, 0.0f));
                        edited = true;
                    }
                }
                ImGui::SetItemTooltip("Elements (1 to %u)", ShaderGlobals::MAX_ARRAY_SIZE);
            }

            ImGui::TableNextColumn();
            if (ShaderGlobals::isTexture(row.decl.type))
                edited |= drawShaderGlobalTexture("##default", row.decl.type, row.decl.defaultTexture);
            else
                edited |= drawShaderGlobalValue("##default", row.decl.type, row.decl.arraySize, row.decl.defaultValue);

            if (playing) {
                // what scripts set now; an edit here lasts until Play stops
                ImGui::TableNextColumn();
                const int id = ShaderGlobals::findID(row.decl.name);
                ShaderGlobalValue live;
                if (!ShaderGlobals::get(id, live)) {
                    ImGui::TextDisabled("(not declared yet)");
                } else if (ShaderGlobals::isTexture(live.type)) {
                    const std::string path = live.texture.isFramebuffer() ? std::string("render target") : live.texture.getPath(0);
                    ImGui::TextDisabled("%s", path.empty() ? "(default)" : path.c_str());
                } else if (live.type == row.decl.type) {
                    std::vector<Vector4> values = live.values;
                    if (drawShaderGlobalValue("##live", live.type, live.arraySize, values)) ShaderGlobals::setValues(id, values);
                } else {
                    ImGui::TextDisabled("(set as %s)", ShaderGlobals::getTypeName(live.type));
                }
            }

            // what uses it: bindings and loaded shaders
            ImGui::TableNextColumn();
            int bindings = 0;
            int shaders = 0;
            std::string uses;
            for (const ShaderGlobalsUsage::Use& use : m_shaderGlobalUses) {
                if (use.global != row.decl.name && !(use.global == row.originalName && use.binding)) continue;
                (use.binding ? bindings : shaders)++;
                if (uses.size() < 2000) uses += "\n" + ShaderGlobalsUsage::describe(use);
            }
            if (bindings + shaders == 0) {
                ImGui::TextDisabled("-");
            } else {
                ImGui::Text("%d", bindings + shaders);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", (bindings + shaders == 0) ? "No binding or loaded shader of the open scenes uses it"
                                         : (std::to_string(bindings) + " binding(s), " + std::to_string(shaders) + " shader(s):" + uses).c_str());

            ImGui::TableNextColumn();
            if (ImGui::Button(ICON_FA_TRASH "##remove")) {
                if (bindings > 0) {
                    m_shaderGlobalRemove = i;
                    ImGui::OpenPopup("##remove_global");
                } else {
                    removeRow = i;
                }
            }
            ImGui::SetItemTooltip("Remove");
            if (ImGui::BeginPopup("##remove_global")) {
                ImGui::Text("%d binding(s) use %s:", bindings, row.decl.name.c_str());
                for (const ShaderGlobalsUsage::Use& use : m_shaderGlobalUses) {
                    if (use.binding && (use.global == row.decl.name || use.global == row.originalName))
                        ImGui::BulletText("%s", ShaderGlobalsUsage::describe(use).c_str());
                }
                textfit::wrappedDisabled("They stay, reading 0 until a script sets the global (check_shader reports them).");
                if (ImGui::Button("Remove")) {
                    removeRow = m_shaderGlobalRemove;
                    ImGui::CloseCurrentPopup();
                }
                settingsui::sameLineForButton("Cancel");
                if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (removeRow >= 0 && removeRow < (int)shaderGlobalRows.size()) {
            shaderGlobalRows.erase(shaderGlobalRows.begin() + removeRow);
            m_shaderGlobalRemove = -1;
            edited = true;
        }
    } else if (shaderGlobalRows.empty()) {
        ImGui::TextDisabled("No shader globals. Add one, or let scripts make them (Shader.setGlobalColor(\"_Tint\", c)).");
    }

    const std::string problem = m_globalsEdit.error();
    if (!problem.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.4f, 0.35f, 1.0f));
        ImGui::TextWrapped("%s", problem.c_str());
        ImGui::PopStyleColor();
    }
    bool renamed = false;
    for (const ShaderGlobalsEdit::Row& row : shaderGlobalRows) renamed |= !row.originalName.empty() && row.originalName != row.decl.name;
    if (renamed) {
        drawSectionNote("Renamed globals take their Inspector bindings along on OK; shaders are not rewritten: rename the "
                        "u_vs_globals / u_fs_globals members (and texture uniforms) too.");
    }
    if (edited) m_globalsEdit.preview();
}


// T3 R40, R51: Graphics > Terrain: Quality per platform, what an export ships, and the cost of the open scene's terrains
void ProjectSettingsWindow::drawTerrainQualitySettings() {
    if (!settingsSection("Terrain")) {
        return;
    }
    static const char* const tierNames[] = {"High", "Medium", "Low"};
    static const char* const platformLabels[] = {"macOS", "iOS", "Web", "Android", "Linux", "Windows"};
    static const int platformOrder[] = {5, 4, 0, 2, 3, 1};   // Windows, Linux, macOS, Web, Android, iOS
    const PlatformDefaultValues unset = PlatformDefaultValues::defaults(m_project->settings().getPlatformDefaults());
    for (int platform : platformOrder) {
        const std::string key = std::string("graphics.terrainQuality.") + ProjectSettings::getShadowTierPlatformName(platform);
        if (!settingsui::beginRow(key.c_str())) continue;
        const std::string label = std::string(platformLabels[platform]) + " Terrain Quality";
        const std::string id = std::string("##TerrainQuality") + platformLabels[platform];
        drawComboSetting(label.c_str(), id.c_str(), tierNames, 3, m_terrainTiers[platform], static_cast<int>(unset.terrainQuality[platform]),
            "The terrain material's tier on this platform for terrains whose Quality is Auto: how many layers a pixel keeps, and what each reads.");
    }
    if (m_project && !m_project->settings().isTerrainQualityWritten()) {
        textfit::wrappedDisabled("This project has no terrain tiers yet: every platform draws at High. New projects start at Medium everywhere.");
    }
    if (settingsui::beginRow("graphics.ship_all_terrain_tiers")) {
        if (projectBeginSettingsRow("Ship All Terrain Tiers", m_shipAllTerrainTiers)) {
            m_shipAllTerrainTiers = false;
        }
        ImGui::Checkbox("##ShipAllTerrainTiers", &m_shipAllTerrainTiers);
        endSettingsRow("Export the variants of all three tiers, for a game that changes them at runtime.");
    }
    if (settingsui::beginRow("graphics.shipped_terrain_tiers")) {
        projectBeginSettingsRow("Shipped Terrain Tiers");
        // follows from the rows above as they are saved; the scripts are read for it, so not every frame
        if (m_shippedTerrainTiers.empty() && m_project) {
            SettingsContext ctx = rowContext();
            const SettingRow* row = SettingsRegistry::get().find("graphics.shipped_terrain_tiers");
            const mcp::Json value = row ? row->get(ctx) : mcp::Json();
            m_shippedTerrainTiers = value.is_string() && !value.get<std::string>().empty() ? value.get<std::string>() : "none";
        }
        ImGui::TextDisabled("%s", m_shippedTerrainTiers.c_str());
        endSettingsRow("What an export ships: the platforms' tiers above, any terrain's own, and all three when a script names them or Ship All Terrain Tiers is on.");
    }
    if (settingsui::beginRow("graphics.compress_terrain_layers")) {
        if (projectBeginSettingsRow("Compress Terrain Layers", m_compressTerrainLayers)) {
            m_compressTerrainLayers = false;
        }
        ImGui::Checkbox("##CompressTerrainLayers", &m_compressTerrainLayers);
        endSettingsRow("Exports cook each terrain layer map as a compressed array slice; the sources no longer ship. Hint: a raw array of a big terrain takes the heap on the web.");
    }
    if (m_project) {
        if (SceneProject* sceneProject = m_project->getSelectedScene(); sceneProject && sceneProject->scene) {
            auto terrains = sceneProject->scene->getComponentArray<TerrainComponent>();
            for (size_t i = 0; i < terrains->size(); i++) {
                ImGui::PushID(static_cast<int>(i));
                ImGui::TextUnformatted(sceneProject->scene->getEntityName(terrains->getEntity(i)).c_str());
                int shown = -1;
                drawTerrainCostStrip(terrains->getComponentFromIndex(i), shown);
                ImGui::PopID();
            }
        }
    }
}

} // namespace jasperengine::editor
