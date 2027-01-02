// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's settings: what Project Settings, Build Settings and the per-user workspace file hold, with their
// defaults and limits, reached as project->settings(). Apart from Project.h: a new method here rebuilds the
// sources that use them, not every reader of Project.

#pragma once

#include "GeneratorTypes.h"
#include "Project.h"
#include "render/LightingTiers.h"
#include "texture/MaterialPbr.h"
#include "util/CxxStandards.h"
#include "util/ImplPtr.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine{
    struct DeviceSettings;
    struct GamepadCursorSettings;
    struct InputManagerAction;
    struct SortingLayerInfo;
    enum class PlatformDefaultsMode : int;   // engine/core/device/PlatformDefaults.h
    enum class ShadowTier : int;
    enum class TransparencySortMode : uint8_t;
    namespace pixelart { struct TransitionDefaults; }
    namespace terraincore { enum class TerrainQuality : int; }
}

namespace jasperengine::editor{

    struct AudioSettings;       // these six: editor/Generator.h
    struct DrawSubmissionSettings;
    struct HtmlUiRenderSettings;
    struct LoadingSettings;
    struct PlayerSettings;
    struct ThreadingProjectSettings;
    struct DebugSettings;       // editor/DebugSettings.h
    struct DefaultPreset;
    struct GameResolution;      // editor/window/GameResolutions.h
    struct NavigationProjectSettings;
    struct ParticleQaSettings;
    struct PhysicsPlacementSettings;
    struct SaveGameSettings;
    struct SizeBudgetRow;       // editor/export/SizeBudgetRow.h
    struct SpriteNormalsWindowSettings;
    struct TextureProjectSettings;
    struct TitleArtProjectSettings;   // editor/titleart/TitleArtSettings.h
    struct VoxelProjectSettings;
    namespace shadercost { struct TargetGpu; enum class BudgetAction; }   // editor/shadercost/TargetGpu.h
    enum class BuildPlatform;   // editor/ShippingTypes.h
    enum class LinuxTouch;      // editor/project/ProjectSettingsTypes.h
    enum class ModelFamily : uint8_t;
    enum class TextureFilterMode : uint8_t;
    namespace ApplePrivacy { struct Manifest; }
    namespace pixelart { struct PixelArtSettings; }
    namespace procmat { struct ProcMatQaSettings; }
    namespace vfxedit { struct VfxQaSettings; }

    // project/ProjectSettingsTypes.h
    struct AndroidProjectSettings;
    struct ApplicationSettings;
    struct AssetStrippingSettings;
    struct DesktopExportSettings;
    struct DialogueSettings;
    struct IOSProjectSettings;
    struct LinuxProjectSettings;
    struct LocalizationSettings;
    struct MacOSProjectSettings;
    struct Physics2DNewSceneSettings;
    struct Physics3DWorldSettings;
    struct PhysicsQuerySettings;
    struct PlayerCrashSettings;
    struct PlayerLoggingSettings;
    struct PresentationSettings;
    struct SourceCodeExportSettings;
    struct TerrainEditorSettings;
    struct VcsProjectSettings;
    struct WebProjectSettings;
    struct WindowsProjectSettings;

    // What a refresh does to a stored script property value that equals the property's old
    // default when the script declares a new one (Project Settings > Scripting > Changed Property
    // Defaults): Keep leaves every stored value as it is (Unity: a serialized value never follows
    // a code default); Follow moves it to the new default and logs it
    enum class ChangedPropertyDefaults {
        Follow,
        Keep
    };

    class ProjectSettings{
    private:
        ImplRef<Project::Impl> impl;   // it holds no state: Project's private part does
        Project& facade();
        const Project& facade() const;

    public:
        explicit ProjectSettings(Project::Impl& impl): impl(impl) {}
        ProjectSettings(const ProjectSettings&) = delete;
        ProjectSettings& operator=(const ProjectSettings&) = delete;

        // Factory defaults, also used by the settings dialog to restore a value
        static constexpr unsigned int defaultCanvasWidth = 1280;
        static constexpr unsigned int defaultCanvasHeight = 720;
        static constexpr Scaling defaultScalingMode = Scaling::FITWIDTH;
        // what a project made now starts with; one without the key keeps the default above
        static constexpr Scaling newProjectScalingMode = Scaling::EXPAND;
        static constexpr TextureStrategy defaultTextureStrategy = TextureStrategy::NONE;
        static constexpr bool defaultVSyncEnabled = true;
        static constexpr bool defaultDynamicBatching = true;
        static constexpr std::array<AtmosphereQuality, 3> defaultAtmosphereQuality = {AtmosphereQuality::HIGH, AtmosphereQuality::LOW, AtmosphereQuality::LOW};
        // a project without the field
        static constexpr std::array<FoliageQuality, 3> defaultFoliageQuality = {FoliageQuality::HIGH, FoliageQuality::HIGH, FoliageQuality::HIGH};
        static constexpr std::array<float, 3> defaultFoliageDistanceScale = {1.0f, 1.0f, 1.0f};
        // S92 R16: new projects are Auto (0: 1 sample, 4 on desktop with Platform Defaults Per Platform); a
        // project.yaml without the key had 4
        static constexpr int defaultHtmlUiMsaaSamples = 0;
        static constexpr int legacyHtmlUiMsaaSamples = 4;
        static constexpr int defaultPixelsPerUnit = 1;
        static constexpr int minPixelsPerUnit = 1;
        static constexpr int maxPixelsPerUnit = 256;
        static constexpr int maxBitmapTextCacheMiB = 64;
        // htmlUiGlyphAtlasMiB: 0 (the platform's default) or this range
        static constexpr int minHtmlUiGlyphAtlasMiB = 4;
        static constexpr int maxHtmlUiGlyphAtlasMiB = 256;
        // htmlUiImageCacheMiB: -1 (the platform's default) or 0-this
        static constexpr int maxHtmlUiImageCacheMiB = 1024;
        static constexpr WindowMode defaultWindowMode = WindowMode::WINDOWED;
        static constexpr unsigned int defaultWindowWidth = defaultCanvasWidth;
        static constexpr unsigned int defaultWindowHeight = defaultCanvasHeight;
        static constexpr bool defaultWindowResizable = true;
        static constexpr const char* defaultWindowTitle = "";
        static constexpr const char* defaultAssetsDir = ".";
        static constexpr const char* defaultLuaDir = ".";
        // what a project created now gets (S98 REQ-36); the defaults above are an absent key's
        static constexpr const char* newProjectAssetsDir = "assets";
        static constexpr const char* newProjectLuaDir = "scripts";
        static constexpr bool defaultPackNativeResources = false;
        static constexpr bool defaultVersionControlMetadata = true;
        static constexpr bool defaultPhysics2DEnabled = true;
        static constexpr bool defaultPhysics3DEnabled = true;

        static constexpr PbrTier defaultMobilePbrTier = PbrTier::REDUCED;
        static constexpr LightMode defaultLightMode = LightMode::AUTOMATIC;
        static constexpr int defaultCxxStandard = cxxStandards[0];
        // a project file without the key is older and keeps following defaults; a project made now keeps stored values
        static constexpr ChangedPropertyDefaults defaultChangedPropertyDefaults = ChangedPropertyDefaults::Follow;
        static constexpr ChangedPropertyDefaults newProjectChangedPropertyDefaults = ChangedPropertyDefaults::Keep;

        void setCanvasSize(unsigned int width, unsigned int height);
        unsigned int getCanvasWidth() const;
        unsigned int getCanvasHeight() const;

        void setScalingMode(Scaling scalingMode);
        Scaling getScalingMode() const;

        // the Canvas Scaler every scene uses unless it overrides it; applied to the Engine at
        // Play and by the generated main of exports. A change relays the edit-mode UI scenes out.
        void setUIScale(const CanvasScalerSettings& uiScale);
        const CanvasScalerSettings& getUIScale() const;

        void setTextureStrategy(TextureStrategy textureStrategy);
        TextureStrategy getTextureStrategy() const;

        void setVSyncEnabled(bool enabled);
        bool isVSyncEnabled() const;

        // Graphics > Dynamic Batching (on by default): consecutive Sprites, small meshes and UI
        // elements that share a material draw as one draw call; applied to the editor at once
        // (the game's Engine.dynamicBatching starts from it) and written into exports
        void setDynamicBatching(bool enabled);
        bool isDynamicBatching() const;

        // Quality > Atmosphere Quality (volumetric fog and clouds) of desktop, mobile and web
        // games; the editor's views run the desktop one (Engine::setAtmosphereQualityDefaults)
        void setAtmosphereQuality(const std::array<AtmosphereQuality, 3>& quality);
        const std::array<AtmosphereQuality, 3>& getAtmosphereQuality() const;
        void setFoliageQuality(const std::array<FoliageQuality, 3>& quality, bool declared = true);
        const std::array<FoliageQuality, 3>& getFoliageQuality() const;
        bool isFoliageQualityDeclared() const;

        // Quality > Foliage Distance of desktop, mobile and web games: scales every terrain foliage
        // layer's draw distances (Engine::setFoliageDistanceScaleDefaults; the editor's views run
        // the desktop one); clamped to [0, 10]
        void setFoliageDistanceScale(const std::array<float, 3>& scale);
        const std::array<float, 3>& getFoliageDistanceScale() const;

        // Player > Logging: what an exported game logs (JASPERENGINE_LOG_* in its CMake)
        void setPlayerLogging(const PlayerLoggingSettings& settings);
        const PlayerLoggingSettings& getPlayerLogging() const;
        void setPlayerCrash(const PlayerCrashSettings& settings);
        const PlayerCrashSettings& getPlayerCrash() const;

        // Project Settings > Input (docs/mcp/guide/input.md): the default Input Actions asset
        // (InputActions::loadDefault at Play and at game start) and the default deadzone
        static constexpr float defaultInputDeadzone = 0.15f;
        // the Default Palette (Project Settings, palettes.default; S43 R4b)
        void setDefaultPalette(const std::filesystem::path& palette);
        std::filesystem::path& getDefaultPalette();
        const std::filesystem::path& getDefaultPalette() const;
        void setInputActionsAsset(const std::filesystem::path& asset);
        std::filesystem::path& getInputActionsAsset();
        const std::filesystem::path& getInputActionsAsset() const;
        // the asset as the engine loads it: relative to the assets directory ("" when there is
        // none or it is outside it, which a build would not ship)
        std::string getInputActionsEnginePath() const;
        void setInputDeadzone(float deadzone);
        float getInputDeadzone() const;
        void setSimulateTouchFromMouse(bool simulate);
        bool isSimulateTouchFromMouse() const;
        // Input > Drag Threshold, mm: how far a finger moves before the UI starts a drag or a
        // scroll; 0: the UI's own units. New projects start with newProjectDragThreshold, 8 dp as
        // Android's own touch slop. Nothing: nobody chose (a project without the key), which acts as 0
        static constexpr float newProjectDragThreshold = 1.3f;
        void setDragThreshold(std::optional<float> millimetres);
        float getDragThreshold() const;
        bool isDragThresholdChosen() const;
        // Input > Touch Screens on Linux: every finger a touch, or the first one the mouse. New
        // projects start with Touches; a project without the key keeps the mouse, and its Linux
        // export says so (NotChosen)
        void setLinuxTouch(LinuxTouch touch);
        LinuxTouch getLinuxTouch() const;
        // Input > Mouse Delta: Raw (Input::setRawMouseDelta) or Canvas Units. declared: the project
        // file says which; one that does not is older than the setting and keeps Canvas Units
        void setRawMouseDelta(bool raw, bool declared = true);
        bool isRawMouseDelta() const;
        bool isMouseDeltaDeclared() const;
        // Android Mouse Events: Engine::setAndroidMouseEvents in builds; on in new projects
        void setAndroidMouseEvents(std::optional<bool> enabled);
        bool isAndroidMouseEvents() const;
        // false: the project never chose (one from before the setting)
        bool isAndroidMouseEventsSet() const;

        // Project Settings > Time (Unity's Fixed Timestep, Maximum Allowed Timestep), seconds; the
        // defaults are the engine's (Engine::updateTime, maxDeltatime). Play stop gives the editor
        // the defaults back
        static constexpr double defaultFixedTimestep = 1.0 / 60.0;
        static constexpr double defaultMaximumDeltaTime = 0.25;
        static constexpr double minFixedTimestep = 0.0001;
        static constexpr double maxFixedTimestep = 10.0;
        void setFixedTimestep(double seconds);
        double getFixedTimestep() const;
        void setMaximumDeltaTime(double seconds);
        double getMaximumDeltaTime() const;
        static constexpr int maxSmoothStartFrames = 1000;
        void setSmoothStartFrames(int frames);
        int getSmoothStartFrames() const;

        // Project Settings > Input > Gamepad Cursor (GamepadCursor's defaults at Play and in the game)
        void setGamepadCursorSettings(const GamepadCursorSettings& settings);
        const GamepadCursorSettings& getGamepadCursorSettings() const;

        // MSAA samples of the HTML UI targets (0 = Auto, else 1, 2, 4 or 8; others round down to
        // one of them), applied to the editor's documents at once and written into exports
        void setHtmlUiMsaaSamples(int samples);
        int getHtmlUiMsaaSamples() const;
        // Pixels Per Unit (S41, 1-256, clamped): applied to the editor's scenes at once and written into exports
        void setPixelsPerUnit(int pixelsPerUnit);
        int getPixelsPerUnit() const;
        // Project Settings > Pixel Art (S42 R1, R18): turning Pixel Art Mode on or off changes
        // nothing else; it registers or removes the mode's import and Play hooks
        void setPixelArtSettings(const pixelart::PixelArtSettings& settings);
        const pixelart::PixelArtSettings& getPixelArtSettings() const;
        // Graphics > Default Filter Mode (S42 R3: Bilinear or Point): what references start with
        // when assigned without import settings, and what the game's runtime-made Textures use
        void setDefaultFilterMode(TextureFilterMode mode);
        TextureFilterMode getDefaultFilterMode() const;
        // Bitmap Text Cache (S51 R12): MiB of styled bitmap glyphs, 0 = 2 MiB on Android, iOS and
        // HTML5 and 8 MiB on desktop; applied at once and written into exports
        void setBitmapTextCacheMiB(int mib);
        int getBitmapTextCacheMiB() const;
        // Default Font (#984): the TrueType/OpenType font of every Text that names none, assets-
        // relative ("" the engine font); applied at once to the open scenes and written into exports
        void setUIDefaultFont(const std::string& path);
        const std::string& getUIDefaultFont() const;
        // Keyboard Avoidance: Screen::setKeyboardAvoidance in Play and in builds; on in new projects
        void setUIKeyboardAvoidance(std::optional<bool> enabled);
        bool isUIKeyboardAvoidance() const;
        // false: the project never chose (one from before the setting)
        bool isUIKeyboardAvoidanceSet() const;

        // a Default Font as stored: "" stays ""; a TrueType/OpenType file inside the assets folder,
        // given assets- or project-relative or absolute, becomes assets-relative. False (error names
        // the fix) for a missing file, one outside the assets folder or a bitmap font
        bool normalizeUIDefaultFont(const std::string& input, std::string& out, std::string& error) const;
        static bool isValidHtmlUiMsaaSamples(int samples);
        // HTML UI rendering (S16): htmlUiGlyphAtlasMiB (clamped into its range, 0 = the
        // platform's default), htmlUiSdfPrimitives, htmlUiTransformAwareText, and S93's
        // htmlUiImageCacheMiB (-1 = the platform's default, clamped to 1024); applied to the
        // editor's documents at once and written into exports
        void setHtmlUiRenderSettings(const HtmlUiRenderSettings& settings);
        const HtmlUiRenderSettings& getHtmlUiRenderSettings() const;
        // the Device Tier table and the rest of the device settings (docs/device-tiers.md): the
        // editor's QualityResolver takes them at once (its Game view simulates a tier in Play),
        // exports bake them in (main.cpp's Device::configure, game.json's device)
        void setDeviceSettings(const DeviceSettings& settings);
        const DeviceSettings& getDeviceSettings() const;
        static bool isValidHtmlUiGlyphAtlasMiB(int mib);

        // GPU Instancing (spec S55): applied to the editor's scenes at once and written into exports
        void setDrawSubmissionSettings(const DrawSubmissionSettings& settings);
        const DrawSubmissionSettings& getDrawSubmissionSettings() const;

        // Screen Transitions (S48 R41): applied to the engine at once (Play, the Game view's
        // preview) and written into exports
        void setTransitionDefaults(const jasperengine::pixelart::TransitionDefaults& defaults);
        const jasperengine::pixelart::TransitionDefaults& getTransitionDefaults() const;

        // the shadow quality tier of a platform (Engine::Platform as an int), applied to the
        // editor's scenes at once and written into exports (docs/rendering/shadows.md)
        void setShadowTier(int platform, ShadowTier tier);
        ShadowTier getShadowTier(int platform) const;
        // the memory its shadow maps may take (MiB, 0: the tier's), applied and written as the tier
        void setShadowMemoryMiB(int platform, int mib);
        int getShadowMemoryMiB(int platform) const;
        // T3 R51: graphics.terrainQuality.<platform> and the export's terrain switches
        void setTerrainQualityTier(int platform, terraincore::TerrainQuality tier);
        terraincore::TerrainQuality getTerrainQualityTier(int platform) const;
        bool isTerrainQualityWritten() const;
        void setTerrainQualityWritten(bool written);
        void setShipAllTerrainTiers(bool ship);
        bool isShipAllTerrainTiers() const;
        void setCompressTerrainLayers(bool compress);
        bool isCompressTerrainLayers() const;
        // Save Location of a project made now, unless its template chose one (SaveGameSettings::newProjectLocation)
        void applyNewProjectSaveLocation();
        // The web game of a project made now gets a place of its own, which no other game of its site has
        // (getWebSaveFolder): the project's name, for who looks into the storage, and eight random digits
        void applyNewProjectWebSaveFolder(const std::string& projectName);

        // lower-case platform names of the setting: macos, ios, web, android, linux, windows
        static const char* getShadowTierPlatformName(int platform);
        static int findShadowTierPlatform(const std::string& name);

        // Light Mode (Project Settings > Graphics): applied to the editor's rendering at once and
        // written into exports when not Automatic
        void setLightMode(LightMode mode);
        LightMode getLightMode() const;

        void setWindowMode(WindowMode windowMode);
        WindowMode getWindowMode() const;

        void setWindowSize(unsigned int width, unsigned int height);
        unsigned int getWindowWidth() const;
        unsigned int getWindowHeight() const;

        void setWindowResizable(bool resizable);
        bool isWindowResizable() const;

        // Stored title; empty means "use the project name"
        void setWindowTitle(const std::string& title);
        std::string getWindowTitle() const;

        void setWindowIcon(const std::filesystem::path& iconPath);
        std::filesystem::path getWindowIcon() const;

        // Window configuration for generated/exported desktop builds,
        // with the title fallback already resolved
        WindowSettings getWindowSettings() const;

        void setAssetsDir(const std::filesystem::path& assetsDir);
        std::filesystem::path getAssetsDir() const;

        // Project Settings > Editor > Excluded Folders (project.yaml excludedFolders,
        // docs/specs/excluded-folders.md): project-relative globs no editor scan enters. A change
        // applies at once: the asset database rescans, the file watcher and the MCP auto-sync
        // start again on the new set.
        const std::vector<std::string>& getExcludedFolders() const;
        void setExcludedFolders(const std::vector<std::string>& globs);

        void setLuaDir(const std::filesystem::path& luaDir);
        std::filesystem::path getLuaDir() const;

        // Roots added to the C++ build: each is an include directory, and the
        // sources under it compile without a script component referencing them.
        void setScriptDirs(std::vector<std::filesystem::path> scriptDirs);
        const std::vector<std::filesystem::path>& getScriptDirs() const;

        void setCxxStandard(int standard);
        int getCxxStandard() const;

        void setChangedPropertyDefaults(ChangedPropertyDefaults mode);
        ChangedPropertyDefaults getChangedPropertyDefaults() const;
        bool followsPropertyDefaults() const;

        // what the setting does, where a user decides it (Project Settings, get_project_settings)
        static constexpr const char* sharedScriptModulesText =
            "On: an attached script and require() of the same file run it once, so its file-level locals and its class "
            "table's own fields are shared by every instance and every require() caller; each instance's self fields stay "
            "its own. Off (the default): every attached instance runs the file for itself.";
        void setSharedScriptModules(bool shared);
        bool isSharedScriptModules() const;

        void setPhysics2DEnabled(bool enabled);
        bool isPhysics2DEnabled() const;

        void setPhysics3DEnabled(bool enabled);
        bool isPhysics3DEnabled() const;

        // Project Settings > Quality > Platform Defaults: what the settings nobody set are worth. Only the choice: a change
        // that moves their values too is PlatformDefaultsCmd's (project/PlatformDefaultValues.h)
        void setPlatformDefaults(PlatformDefaultsMode mode);
        PlatformDefaultsMode getPlatformDefaults() const;
        // Project Settings > Graphics > Mobile PBR Tier: the extended lobes the Android, iOS and
        // HTML5 exports draw (Reduced: no iridescence, anisotropy direction maps or clear coat
        // normal maps, MaterialPbr). Desktop exports and the editor draw them all.
        void setMobilePbrTier(PbrTier tier);
        PbrTier getMobilePbrTier() const;

        // Project Settings > Tags and Layers. Also sets the engine's TagManager, which the
        // Inspector and Play read; names are kept as TagManager accepts them (trimmed,
        // no empty or repeated tag, no repeated layer name, built-in layers untouched).
        void setTagsAndLayers(const std::vector<std::string>& tags, const std::vector<std::string>& layerNames);
        const std::vector<std::string>& getTags() const;
        // MAX_LAYERS entries, index = layer; empty for built-in and unnamed layers
        const std::vector<std::string>& getLayerNames() const;

        // Project Settings > Tags and Layers > Sorting Layers and Graphics > Transparency Sort Mode /
        // Axis (spec S52 R1, R4): the engine's SortingLayers holds them (the Inspector, Play and
        // the render systems read it); setSortingLayers keeps what SortingLayers accepts. A settings
        // snapshot holds its own
        void setSortingLayers(const std::vector<SortingLayerInfo>& layers);
        const std::vector<SortingLayerInfo>& getSortingLayers() const;
        void setTransparencySort(TransparencySortMode mode, const Vector3& axis);
        TransparencySortMode getTransparencySortMode() const;
        Vector3 getTransparencySortAxis() const;

        // Project Settings > Physics and Physics 2D > Layer Collision Matrix. Kept symmetric
        // (a pair collides only when both rows say so) and applied to the engine's
        // Physics and Physics2D, which the editor's Play reads.
        void setLayerCollisionMatrices(const LayerCollisionRows& matrix3D, const LayerCollisionRows& matrix2D);
        const LayerCollisionRows& getLayerCollisionMatrix3D() const;
        const LayerCollisionRows& getLayerCollisionMatrix2D() const;
        // Puts the project's matrices back into the engine, undoing what scripts changed
        // with Physics.ignoreLayerCollision during a Play
        void applyLayerCollisionMatrices() const;

        // Project Settings > Physics > 3D World Capacity: the size of every 3D world made from
        // now on (Play scenes and exported builds alike, PhysicsSystem::setWorldCapacity3D).
        // Values are clamped to 16.. (and Jolt's body id range); a running Play keeps its world.
        void setPhysics3DWorldSettings(const Physics3DWorldSettings& settings);
        const Physics3DWorldSettings& getPhysics3DWorldSettings() const;

        // Project Settings > Physics / Physics 2D > Queries Hit Triggers, applied to the engine's
        // Physics / Physics2D.queriesHitTriggers (Play starts from them; exports carry them)
        void setPhysicsQuerySettings(const PhysicsQuerySettings& settings);
        const PhysicsQuerySettings& getPhysicsQuerySettings() const;
        // also what a scene made at runtime in Play starts with (Physics2D::setNewSceneSweeps)
        void setPhysics2DNewSceneSettings(const Physics2DNewSceneSettings& settings);
        const Physics2DNewSceneSettings& getPhysics2DNewSceneSettings() const;
        // Puts the project's values back into the engine, undoing what scripts changed in a Play
        void applyPhysicsQuerySettings() const;

        // Project Settings > Input, Unity's Input Manager (docs/specs/S22-gameplay.md "Upstream
        // absorption"): the actions Input.getAxis / getButton read by their flat names, the
        // actions asset's "Input Manager" map, else (no asset) Unity's eleven defaults
        std::vector<InputManagerAction> getInputManagerActions() const;
        // the actions asset's text (the converted one while its migration is pending); false
        // when the project has none or it cannot be read
        bool readInputActionsAsset(std::string& text) const;

        void setPackNativeResources(bool enabled);
        bool shouldPackNativeResources() const;

        void setVersionControlMetadata(bool enabled);

        bool hasVersionControlMetadata() const;

        // Version control (docs/specs/S29-version-control.md): the project's choice, saved in
        // project.yaml (versionControl); Project::getVcs is the service. A new project uses Git
        // LFS for its binaries; one saved before without the key does not (R21).
        const VcsProjectSettings& getVcsProjectSettings() const;
        // apply: a new provider restarts the service, LFS and lockable scenes rewrite the
        // generated .gitattributes (false while project.yaml is read)
        void setVcsProjectSettings(const VcsProjectSettings& settings, bool apply = true);

        SourceCodeExportSettings& getSourceCodeExportSettings();
        const SourceCodeExportSettings& getSourceCodeExportSettings() const;
        DesktopExportSettings& getDesktopExportSettings();
        const DesktopExportSettings& getDesktopExportSettings() const;
        bool isDevelopmentBuild() const;
        void setDevelopmentBuild(bool enabled);
        bool isIncludeTests() const;
        void setIncludeTests(bool enabled);
        // Build Settings > Build Method (S30 R29): auto, prebuilt or compile; Pack Content
        const std::string& getBuildMethod() const;
        void setBuildMethod(const std::string& method);
        const std::string& getEngineLibrary() const;
        void setEngineLibrary(const std::string& mode);
        bool isPackContent() const;
        void setPackContent(bool enabled);
        bool isStripEngineCode() const;
        const std::vector<std::string>& getAlwaysIncludeModules() const;
        void setAlwaysIncludeModules(const std::vector<std::string>& modules);
        void setStripEngineCode(bool enabled);
        // Player > Build > Protect Content and Strip Lua Line Numbers (content-bundles R50, R55), off
        // by default; a Build Profile may override them (player.* overrides)
        bool isProtectContent() const;
        void setProtectContent(bool enabled);
        bool isStripLuaLineNumbers() const;
        void setStripLuaLineNumbers(bool enabled);
        // Player > Bundles > Apply Updates (content-bundles R19): "next_start" (the default) or
        // "when_mounted", what a mounted bundle does to the content a running game already has
        const std::string& getBundleApplyUpdates() const;
        void setBundleApplyUpdates(const std::string& mode);
        // Publishing Settings > Size Budgets (build-size-tools R12): the rows, and When Over Budget (false: warn)
        const std::vector<SizeBudgetRow>& getSizeBudgets() const;
        void setSizeBudgets(const std::vector<SizeBudgetRow>& rows);
        bool isSizeBudgetFail() const;
        void setSizeBudgetFail(bool fail);
        // Quality > Shader Cost (S108 R15): empty follows the defaults (shadercost::effectiveTargetGpus)
        const std::vector<shadercost::TargetGpu>& getShaderCostGpus() const;
        void setShaderCostGpus(const std::vector<shadercost::TargetGpu>& gpus);
        // When Over Budget of Android and web builds (R45), Off by default
        shadercost::BudgetAction getShaderCostBuildAction() const;
        void setShaderCostBuildAction(shadercost::BudgetAction action);
        const AssetStrippingSettings& getAssetStripping() const;
        void setAssetStripping(const AssetStrippingSettings& settings);
        const std::vector<DefaultPreset>& getPresetManager() const;
        void setPresetManager(const std::vector<DefaultPreset>& rows);
        double getDownloadBudgetMB(ModelFamily family) const;
        void setDownloadBudgetMB(ModelFamily family, double megabytes);
        // Target Platforms: where the game ships. Build Settings, build_project and get_build_info default
        // to them; any platform still builds. 0 sets all six (a game has a target)
        static constexpr uint8_t allTargetPlatforms = 0x3F;
        static uint8_t targetPlatformBit(BuildPlatform platform) { return static_cast<uint8_t>(1u << static_cast<unsigned>(platform)); }
        uint8_t getTargetPlatforms() const;
        bool isTargetPlatform(BuildPlatform platform) const;
        void setTargetPlatforms(uint8_t platforms);
        // what a build without a platform makes: this computer's platform if it is a target, else the
        // first target in the Build Settings window's order (Windows, macOS, Linux, Android, iOS, Web)
        BuildPlatform defaultBuildPlatform() const;
        // Project Settings > 2D > Sprite Atlas > Mode (S45 R18); a change re-resolves which atlases
        // the editor draws from
        const std::string& getSpriteAtlasMode() const;
        void setSpriteAtlasMode(const std::string& mode);

        ApplicationSettings& getApplicationSettings();
        const ApplicationSettings& getApplicationSettings() const;
        PresentationSettings& getPresentationSettings();
        const PresentationSettings& getPresentationSettings() const;
        LocalizationSettings& getLocalizationSettings();
        const LocalizationSettings& getLocalizationSettings() const;
        DialogueSettings& getDialogueSettings();
        const DialogueSettings& getDialogueSettings() const;

        // what the generated init() of a build sets (Generator::configure)
        PlayerSettings getPlayerSettings() const;

        // The platform override when set, otherwise the shared block.
        std::string getApplicationName(const std::string& platformOverride = {}) const;
        std::string getApplicationIdentifier(const std::string& platformOverride = {}) const;
        std::string getApplicationVersion(const std::string& platformOverride = {}) const;
        std::string getApplicationBuild(const std::string& platformOverride = {}) const;
        unsigned int getApplicationVersionCode(unsigned int platformOverride = 0) const;
        std::string getApplicationFileVersion(const std::string& platformOverride = {}) const;

        // Version shapes each platform requires, also used by the settings UI.
        static std::string toFourPartVersion(const std::string& version);
        static std::string toAppleVersion(const std::string& version);

        WebProjectSettings& getWebProjectSettings();
        const WebProjectSettings& getWebProjectSettings() const;
        LinuxProjectSettings& getLinuxProjectSettings();
        const LinuxProjectSettings& getLinuxProjectSettings() const;
        WindowsProjectSettings& getWindowsProjectSettings();
        const WindowsProjectSettings& getWindowsProjectSettings() const;
        MacOSProjectSettings& getMacOSProjectSettings();
        const MacOSProjectSettings& getMacOSProjectSettings() const;
        IOSProjectSettings& getIOSProjectSettings();
        const IOSProjectSettings& getIOSProjectSettings() const;
        // Project Settings > Player > iOS / macOS > Privacy Manifest: what the game adds to the
        // engine's PrivacyInfo.xcprivacy (ApplePrivacy::compose); edit with ApplePrivacySettingsCmd
        const ApplePrivacy::Manifest& getApplePrivacy() const;
        void setApplePrivacy(const ApplePrivacy::Manifest& privacy);
        AndroidProjectSettings& getAndroidProjectSettings();
        const AndroidProjectSettings& getAndroidProjectSettings() const;
        // Project Settings > Native Plugins > <plugin>: the values its plugin.yaml declares
        // (project.yaml nativePlugins); edit with NativePluginValuesCmd
        const std::map<std::string, std::map<std::string, std::string>>& getNativePluginValues() const;
        void setNativePluginValues(const std::map<std::string, std::map<std::string, std::string>>& values);

        LoadingSettings& getLoadingSettings();
        // Project Settings > Graphics > World Particle Budget (0: the platform's default)
        static constexpr unsigned int maxParticleWorldBudget = 1u << 24;
        uint32_t getParticleWorldBudget() const;
        void setParticleWorldBudget(uint32_t budget);
        // Project Settings > Graphics > Decals > Max Decals: the runtime decals' pool (RuntimeDecals),
        // under the Device Tier's max_decals
        static constexpr unsigned int defaultMaxDecals = 256;
        static constexpr unsigned int minMaxDecals = 1;
        static constexpr unsigned int maxMaxDecals = 4096;
        uint32_t getMaxDecals() const;
        void setMaxDecals(uint32_t max);
        // Project Settings > Graphics > Particle Checks (S91 R28)
        const ParticleQaSettings& getParticleQaSettings() const;
        void setParticleQaSettings(const ParticleQaSettings& settings);
        // Project Settings > Graphics > Material Checks (S90 R36)
        const procmat::ProcMatQaSettings& getProcMatQaSettings() const;
        void setProcMatQaSettings(const procmat::ProcMatQaSettings& settings);
        // Project Settings > Graphics > Visual Effect Checks (VFX R96)
        const vfxedit::VfxQaSettings& getVfxQaSettings() const;
        void setVfxQaSettings(const vfxedit::VfxQaSettings& settings);
        // Project Settings > Graphics > Visual Effects > Reduce Flashing (VFX R35): what a game's
        // VisualEffect.reduceFlashing starts from (0 to 1, scales every Flash and Impact Frame);
        // Play starts from it, a script's value is the run-time override
        static constexpr float defaultVfxReduceFlashing = 1.0f;
        float getVfxReduceFlashing() const;
        void setVfxReduceFlashing(float scale);

        const ThreadingProjectSettings& getThreadingSettings() const;
        // Stores them and applies what applies live (the reserve, the web pump budget) to
        // the editor's job system; the worker and reader counts apply on the next launch
        void setThreadingSettings(const ThreadingProjectSettings& settings);
        // the runtime form (Engine::setThreadingSettings)
        static ThreadingSettings toEngineThreading(const ThreadingProjectSettings& settings);

        // Project Settings > Player > Saved Data: Play's SaveGame store takes them at its next
        // write (savegame::configure), exports bake them in
        const SaveGameSettings& getSaveGameSettings() const;
        void setSaveGameSettings(const SaveGameSettings& settings);
        // The name of the game's per-user data folder, kept from its first desktop build on
        // (Exporter::desktopDataIdentifier): a later change of the identifier or the name does not leave the
        // players' saves behind. "" until then, and in the settings of a Build Profile with an Identifier of its
        // own, whose game keeps a folder of its own. No part of SaveGameSettings: an undo of those must not lose it
        const std::string& getSaveFolderId() const;
        // A build took it from the project's name, as there was no identifier, and nobody chose it since: another
        // game of that name has the same folder (Exporter::saveFolderNotice)
        bool isSaveFolderFromName() const;
        void setSaveFolderId(const std::string& id, bool fromName = false);
        // The name the game's web builds save under, and the names earlier ones may have had, with commas
        // (Exporter::webSaveNames). A project made now has its name from the start (applyNewProjectWebSaveFolder), an
        // older one from its first web build on. "": none yet
        const std::string& getWebSaveFolder() const;
        const std::string& getWebSaveFolderBefore() const;
        void setWebSaveFolder(const std::string& id, const std::string& before = std::string());
        // A compiled desktop build was made while Save Location was not chosen: players may have saves in the user
        // folder, which a prebuilt build does not show (Exporter::saveLocationNotice)
        bool isCompiledGameBuilt() const;
        void setCompiledGameBuilt(bool built);

        const LoadingSettings& getLoadingSettings() const;

        // Project Settings > Audio (audio-mixer spec 9): the mixer asset, the voices, the sample
        // rate, the group new Audio Sources get. Setting them loads the mixer into the engine.
        const AudioSettings& getAudioSettings() const;

        void setAudioSettings(const AudioSettings& settings);
        // the project mixer's file (absolute; empty when none is set)
        std::filesystem::path getAudioMixerFile() const;
        // where a new project mixer goes (audio/Main.mixer, assets-relative)
        static constexpr const char* defaultAudioMixerPath = "audio/Main.mixer";

        // Project Settings > Debug (project.yaml `debug:`). Changed through DebugSettingsCmd
        // (undoable), read by Generator and Play start; a running Play takes a change at once
        // (DebugOverlay::updateSettings: the console open, the stats picked stay)
        const DebugSettings& getDebugSettings() const;
        void setDebugSettings(const DebugSettings& settings);

        // Project Settings > Title Art (project.yaml `titleArt:`), changed through
        // TitleArtSettingsCmd (undoable); read by Auto Bake and the export
        const TitleArtProjectSettings& getTitleArtSettings() const;
        void setTitleArtSettings(const TitleArtProjectSettings& settings);

        TerrainEditorSettings& getTerrainEditorSettings();
        const TerrainEditorSettings& getTerrainEditorSettings() const;
        // Replaces them as a whole (a project's workspace loaded, the project closed): the Terrain
        // window reads them again, by the generation, before it writes its own values back
        void setTerrainEditorSettings(const TerrainEditorSettings& settings);
        uint64_t getTerrainEditorSettingsGeneration() const;

        // Project Settings > Texture (S14 R24): per-family cook defaults, the Android ETC2 and
        // low-memory fallbacks, the runtime quality and budget per platform, the cook cache
        const TextureProjectSettings& getTextureSettings() const;
        // stores them; the cook queue re-keys what they change
        void setTextureSettings(const TextureProjectSettings& settings);
        // The Physics Placement panel's settings, per user (workspace.yaml)
        PhysicsPlacementSettings& getPhysicsPlacementSettings();
        const PhysicsPlacementSettings& getPhysicsPlacementSettings() const;
        // Project Settings > Navigation (project.yaml `navigation:`): sets the engine's
        // navigation settings too (every scene's systems refresh their filters)
        const NavigationProjectSettings& getNavigationSettings() const;
        void setNavigationSettings(const NavigationProjectSettings& settings);
        // Project Settings > Voxels (T6 R7)
        const VoxelProjectSettings& getVoxelSettings() const;
        void setVoxelSettings(const VoxelProjectSettings& settings);

        // The Sprite Normal Map window's last settings, view and light, and the auto-regenerate
        // opt-in, per user (workspace.yaml)
        SpriteNormalsWindowSettings& getSpriteNormalsSettings();
        const SpriteNormalsWindowSettings& getSpriteNormalsSettings() const;

        // Play acts as a touch device: the mouse is one finger and isTouchDevice() is true
        bool isSimulateTouch() const;
        void setSimulateTouch(bool simulateTouch);
        // the Game view's Input Scheme: "auto" (what the player last used) or a forced
        // "keyboard_mouse", "gamepad" or "touch": set at Play start, at once during Play, cleared at
        // Play stop (InputSchemeTracker::setOverride). Workspace state, never in builds. False
        // for another name
        const std::string& getInputSchemeOverride() const;
        bool setInputSchemeOverride(const std::string& scheme);
        // the override above into the running game (Play start)
        void applyInputSchemeOverride() const;
        // the Game view's custom resolutions (editor workspace, this user's)
        const std::vector<GameResolution>& getCustomResolutions() const;
        void setCustomResolutions(const std::vector<GameResolution>& resolutions);
    };

}
