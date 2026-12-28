// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "subsystem/GamepadCursor.h"
#include "terrain/TerrainQuality.h"
#include "window/GameResolutions.h"
#include "Scene.h"
#include "render/SceneDisplaySettings.h"
#include "sceneview/SceneViewState.h"
#include "GeneratorTypes.h"
#include "Configs.h"
#include "util/ModifiedFlag.h"
#include "LoadReport.h"
#include "SceneBackup.h"
#include "project/SceneProject.h"
#include <optional>
#include "organisation/AssetLabels.h"
#include "organisation/Organisation.h"
#include "util/CxxStandards.h"
#include "util/ImplPtr.h"
#include "particles/ParticleQaSettings.h"
#include "navigation/NavigationProjectSettings.h"
#include "render/shadow/ShadowTiers.h"
#include "render/LightingTiers.h"
#include "titleart/TitleArtSettings.h"
#include "pixelart/PixelArtSettings.h"
#include "export/SizeBudgetRow.h"
#include "util/PlatformRules.h"
#include "util/PrefabInstance.h"
#include "asset/ReadStamp.h"
#include "shader/ShaderBuildTypes.h"

#include "yaml-cpp/yaml.h"

#include <array>
#include <filesystem>
#include <optional>
#include <chrono>
#include <future>
#include <map>
#include <cstdint>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <span>
#include <tuple>
#include <atomic>
#include <memory>
#include <future>
#include <mutex>
#include "render/RenderUtil.h"
#include "texture/MaterialPbr.h"
#include "texture/TextureFilterMode.h"
#include "input/InputManagerFormat.h"
#include "ShippingTypes.h"
#include "asset/AssetTypes.h"

namespace jasperengine{
    struct AnimationPlayerClip;
    struct Material;
    struct ScriptEntry;
    struct PrefabComponent;
    struct DeviceSettings;
    struct FileChange;
    struct Guid;
    struct SceneResources;
    struct ShaderGlobalDecl;
    struct SortingLayerInfo;
    enum class AssetType : uint8_t;
    enum class TransparencySortMode : uint8_t;
}

namespace jasperengine {
    struct VoxelAsset;
    namespace pixelart { struct TransitionDefaults; }
}

namespace jasperengine::editor{

    class SceneRender;
    namespace prefabinternal { struct ScratchEntity; }
    class ScriptPropertyCache;  // editor/util/ScriptPropertyCache.h
    class ScriptAttach;         // editor/util/ScriptAttach.h
    class FbxImportQueue;       // editor/model/FbxImportQueue.h
    class PrefabImportTemplates;  // editor/project/PrefabImportTemplates.h
    class ProjectFileList;      // editor/project/ProjectFileList.h
    class ScriptBreakpoints;    // editor/util/ScriptBreakpoints.h
    class AssetDatabase;
    class AssetIndex;
    class AssetSearchIndex;
    class CommandHistory;
    class MissingAssetTracker;
    class Prefab;
    struct AssetChange;         // editor/util/AssetDatabase.h
    struct AssetResolution;     // editor/util/AssetDatabase.h
    struct AssetRoots;          // editor/asset/AssetIndex.h
    struct CustomShaderPaths;   // editor/util/Util.h
    struct AudioSettings;       // these seven: editor/Generator.h
    struct DrawSubmissionSettings;
    struct HtmlUiRenderSettings;
    struct LoadingSettings;
    struct PlayerSettings;
    struct ShaderCreationProjectSettings;
    struct ThreadingProjectSettings;
    struct DebugSettings;       // editor/DebugSettings.h
    enum class ComponentType : int;   // Catalog.h
    struct DefaultPreset;
    struct DepEdge;
    struct ModelProjectSettings;
    struct PhysicsPlacementSettings;
    struct SaveGameSettings;
    struct SelectionState;      // editor/command/CommandHistory.h
    struct SpriteNormalsWindowSettings;
    struct TextureProjectSettings;
    struct VoxelProjectSettings;
    enum class DepEdgeKind : uint16_t;
    enum class ModelFamily : uint8_t;
    namespace ApplePrivacy { struct Manifest; }
    namespace procmat { struct ProcMatQaSettings; }
    namespace vfxedit { struct VfxQaSettings; }
    struct BakedPrefab;
    struct DocumentFile;        // editor/DocumentFile.h
    namespace vcs {
        class VcsService;
        class SceneDiffTracker;
        struct VcsSettings;
    }

    namespace cook {
        class SceneCooker;
        struct CookedPrefabInfo;
    }

    struct LocalBuildSettings;

    // project/ProjectSettingsTypes.h and project/PrefabRecords.h
    struct NodeRecoveryEntry;
    struct AndroidProjectSettings;
    struct ApplicationSettings;
    struct AssetStrippingSettings;
    struct DesktopExportSettings;
    struct DialogueSettings;
    struct IOSProjectSettings;
    struct InputActionsMigration;
    struct LinuxProjectSettings;
    struct LocalizationSettings;
    struct MacOSProjectSettings;
    struct NestedInstanceLevel;
    struct Physics2DNewSceneSettings;
    struct Physics3DWorldSettings;
    struct PhysicsQuerySettings;
    struct PlayerCrashSettings;
    struct PlayerLoggingSettings;
    struct PrefabBranchRecovery;
    struct PrefabHolderLink;
    struct PrefabInstanceLevel;
    struct PrefabNestedState;
    struct PrefabObjectRef;
    struct PrefabOverrideEntry;
    struct PrefabRemovalApply;
    struct PrefabRemovalInfo;
    struct PrefabRemovalRevert;
    struct PrefabReplaceReport;
    struct PrefabReplaceSettings;
    struct PrefabSourceValue;
    struct PrefabUndoState;
    struct PrefabUsage;
    struct PresentationSettings;
    struct ShaderOverrides;
    struct SourceCodeExportSettings;
    struct TerrainEditorSettings;
    struct VcsProjectSettings;
    struct WebProjectSettings;
    struct WindowsProjectSettings;
    using NodeRecovery = std::map<std::string, NodeRecoveryEntry>;

    // What closing a scene with unsaved changes does, the Unsaved Changes dialog's answer
    // given up front (Project's non-interactive APIs): Cancel fails and closes nothing
    // What a refresh does to a stored script property value that equals the property's old
    // default when the script declares a new one (Project Settings > Scripting > Changed Property
    // Defaults): Keep leaves every stored value as it is (Unity: a serialized value never follows
    // a code default); Follow moves it to the new default and logs it
    enum class ChangedPropertyDefaults {
        Follow,
        Keep
    };

    enum class UnsavedChoice {
        Cancel,
        Save,
        Discard
    };

    enum class InsertionType{
        BEFORE,
        AFTER,
        INTO
    };

    // Where a selection change comes from (Project::setSelection): the user (a standalone
    // change is an undo step), an undo/redo putting a stored selection back, or forced
    // (GameObjects destroyed, a scene reloaded). Only User changes are recorded.
    enum class SelectionCause{
        User,
        Restore,
        Forced
    };

    enum class TabType{
        SCENE,
        CODE_EDITOR,
        IMAGE_VIEWER
    };

    struct TabEntry{
        TabType type;
        std::string filepath;
    };

    // Unity's Prefab Mode, Context: how the scene an In Context prefab stage was opened from
    // shows behind it
    enum class PrefabContextVisibility {
        Normal,
        Gray,
        Hidden
    };

    struct PrefabUnpackRecord;   // project/PrefabUnpackRecord.h

    // A scene of the project whose file cannot be read: the shader list holds what it last knew of it
    struct UnreadableScene {
        std::string name;
        std::string path;   // project-relative
        std::string error;
    };

    // How much Project::refreshClosedSceneShaderKeys may read before it stops and says what is left
    struct ShaderListLimit {
        size_t maxScenes = SIZE_MAX;
        std::int64_t maxMillis = -1;  // -1: no limit
        std::uintmax_t maxFileBytes = UINTMAX_MAX;
    };

    struct ShaderListStatus {
        std::vector<std::string> pendingScenes;   // not read yet (their names): their keys are the last known
        std::vector<UnreadableScene> unreadableScenes;
        size_t scenesRead = 0;
        size_t filesHashed = 0;                   // closed scene files hashed to tell whether they changed
        bool complete() const { return pendingScenes.empty(); }
    };

    struct ComponentRecoveryEntry {
        Entity entity;
        YAML::Node node;
    };

    using ComponentRecovery = std::map<std::string, ComponentRecoveryEntry>;

    // editor/tests/PlayStartupScenesTest.cpp: builds a play session around a scenes vector
    struct PlaySessionTestAccess;
    // editor/tests/project/ProjectPrefabMaterialsTest.cpp: Play's prefab templates
    struct PrefabMaterialsTestAccess;
    // editor/tests/project/SceneShaderKeysTest.cpp: the previews kept between saves
    struct ShaderKeyPreviewsTestAccess;
    // What a Play start saved of the open modified scenes, and what it played unsaved (#598)
    struct PlaySaveReport {
        struct Unsaved {
            std::string scene;
            // others_changes: another client (or the editor's user) changed it too; untracked: it
            // was changed outside the undo history (a load's upgrade), so no client is known;
            // changed_on_disk: another program changed its file, whoever asked for Play
            std::string why;
            std::vector<std::string> changedBy;
        };
        std::vector<std::string> saved;
        std::vector<Unsaved> notSaved;
    };
    // What an asset-root change does or would do (Project::planAssetRootChange, changeAssetRoots);
    // absolute paths
    struct AssetRootChange {
        struct Move {
            std::filesystem::path from;
            std::filesystem::path to;
            bool folder = false;
        };
        std::vector<Move> moves;                              // planned, then done (companions included)
        std::vector<std::filesystem::path> alreadyThere;      // identical file at the destination: used, source kept
        std::vector<std::filesystem::path> keptOutside;       // outside both old roots: references kept as they are
        std::vector<std::filesystem::path> rewritten;         // scenes, prefabs, materials, project.yaml
        std::vector<std::filesystem::path> savedScenesWithEdits;  // open scenes that had unsaved changes
        std::vector<std::filesystem::path> unsavedBuffers;    // Code Editor buffers of files that move
        std::vector<std::filesystem::path> failedSaves;       // rewritten in memory, not on disk
        std::vector<std::filesystem::path> removedFolders;    // emptied by the moves
        std::vector<std::string> textReferencesBroken;        // "referrer:line (target)", project-relative
        std::string blocker;    // preflight refusal: nothing changed
        std::string error;      // failed while moving: what moved was put back, the roots are unchanged
        bool changed = false;   // the roots changed (also with failedSaves)

        bool ok() const { return blocker.empty() && error.empty(); }
        // the reason it did not change anything ("" when it did)
        const std::string& refusal() const { return blocker.empty() ? error : blocker; }
    };

    class Project{
        friend struct PlaySessionTestAccess;
        friend struct PrefabMaterialsTestAccess;
        friend struct ShaderKeyPreviewsTestAccess;
        friend struct ModelReloadTestAccess;
        // the Scene view's picking (editor/picking) reads the pickable GameObjects and their bounds
        friend class ScenePicker;
        friend class SceneViewController;
        // the cooked scenes and prefabs of a prebuilt build read what the generated sources do (S30)
        friend class cook::SceneCooker;
        // and the modules a build needs, what the build ships (S34)
        friend class ModuleUsageDetector;
        friend class ScriptAttach;
        friend class ModelUsageIndex;
    private:
        // Everything private is in here: a new private field, type or method goes to project/ProjectImpl.h,
        // which only the sources that define Project read. In this header it would rebuild every reader.
        struct Impl;
        ImplPtr<Impl> impl;
        // the build's prefabs as the shader keys read them (Project.cpp)
        struct ShaderKeyPrefabs;
        struct SettingsSnapshotTag {};
        explicit Project(SettingsSnapshotTag);

    public:
        // The files a registry's components reference, for SceneManager::preloadScene() (the
        // generated scene's resources; public for the tests of what a scene preloads)
        static SceneResources collectResourcesInRegistry(EntityRegistry* registry);
        // Unity's activeObject (animation clips spec 9.R30): the asset the Inspector shows, set by
        // the Project window when a single asset is clicked (T2b), cleared by any scene selection
        // change (T2c); empty = the Inspector shows the scene selection. Absolute path.
        void setInspectedAsset(const std::filesystem::path& absolutePath);
        void clearInspectedAsset();
        const std::filesystem::path& getInspectedAsset() const;
        // the inspected asset follows a rename or move of it (or of a folder holding it), and is
        // cleared when it (or its folder) is deleted; the file commands call these (T2b)
        void remapInspectedAsset(const std::filesystem::path& oldPath, const std::filesystem::path& newPath);
        void cleanupInspectedAsset(const std::filesystem::path& deletedPath);

        // The C++ scripts the build compiles: every scene's and the build prefabs'
        std::vector<SceneScriptSource> getBuildCppScripts() const;
        // the C++ scripts a loaded scene's Script components name, into its list
        void updateSceneCppScripts(SceneProject* sceneProject);
        // Writes what a C++ build of the scripts needs (scene and prefab sources, the generated
        // CMakeLists.txt), as Play does before it builds, without playing: the C++ script lists
        // of the loaded scenes are collected again first. An open scene is cooked again only when
        // something its cook reads changed. Returns the scripts the build compiles.
        // Main thread, not while playing (MCP compile_scripts).
        std::vector<SceneScriptSource> prepareScriptBuild();

        // Factory defaults, also used by the settings dialog to restore a value
        static constexpr unsigned int defaultCanvasWidth = 1280;
        static constexpr unsigned int defaultCanvasHeight = 720;
        static constexpr Scaling defaultScalingMode = Scaling::FITWIDTH;
        static constexpr TextureStrategy defaultTextureStrategy = TextureStrategy::NONE;
        static constexpr bool defaultVSyncEnabled = true;
        static constexpr bool defaultDynamicBatching = true;
        static constexpr std::array<AtmosphereQuality, 3> defaultAtmosphereQuality = {AtmosphereQuality::HIGH, AtmosphereQuality::LOW, AtmosphereQuality::LOW};
        // a project without the field; a new project writes High, Low, Low
        static constexpr std::array<FoliageQuality, 3> defaultFoliageQuality = {FoliageQuality::HIGH, FoliageQuality::HIGH, FoliageQuality::HIGH};
        static constexpr std::array<FoliageQuality, 3> newProjectFoliageQuality = {FoliageQuality::HIGH, FoliageQuality::LOW, FoliageQuality::LOW};
        static constexpr std::array<float, 3> defaultFoliageDistanceScale = {1.0f, 1.0f, 1.0f};
        // S92 R16: new projects are Auto (0: 1 sample on phones and the web, 4 on desktop); a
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
        static constexpr bool defaultRuntimeShadersEnabled = true;
        static constexpr PbrTier defaultMobilePbrTier = PbrTier::REDUCED;
        static constexpr LightMode defaultLightMode = LightMode::AUTOMATIC;
        static constexpr int defaultCxxStandard = cxxStandards[0];
        // a project file without the key is older and keeps following defaults; a project made now keeps stored values
        static constexpr ChangedPropertyDefaults defaultChangedPropertyDefaults = ChangedPropertyDefaults::Follow;
        static constexpr ChangedPropertyDefaults newProjectChangedPropertyDefaults = ChangedPropertyDefaults::Keep;

        Project();
        ~Project();
        Project(const Project&) = delete;
        Project& operator=(const Project&) = delete;

        // The settings of `source` as project.yaml holds them, in a Project of its own (Build
        // Profiles R14): decoded from Stream::encodeProject without its scenes, so no scene opens,
        // no asset is scanned and nothing is watched. Its setters change only it: a build applies a
        // profile's overrides here, and the open project, its file and the engine stay as they are.
        static std::shared_ptr<Project> makeSettingsSnapshot(Project& source);
        bool isSettingsSnapshot() const;
        // Stream::decodeProject, after the settings and before the first scene: sprite sheets
        // resolve through this project's import cache from the first scene on (#1015)
        void provideImportedSheets();

        // ---- The project's shader list (docs/specs/S64-shader-lists.md). One source for an export,
        // generate_shaders, get_build_info, Play's startup and the Build Settings window:
        // refreshClosedSceneShaderKeys (not needed right after an export's saves), then
        // collectBuildShaderKeys, then finishBuildShaderKeys.
        //
        // Makes each closed scene's shaderKeys what an export would find: its file's keys and what
        // its content needs, computed from its file as an export's load and save do, without
        // drawing or any GPU work. Cached by the file's hash (ShaderListCache): an unchanged
        // project reads no scene. Main thread; a scene read is a load's stall, so what can take long
        // goes through `limit` and comes again for what is pending. Unreadable scenes are named.
        ShaderListStatus refreshClosedSceneShaderKeys(const ShaderListLimit& limit = {});
        // What the scenes need, normalized: each one's keys, and what an open one has loaded and
        // needs now. Any thread an export runs on. Keys of project forks whose sources are gone
        // are left out (the build could only fail on them), their names added to deadForks.
        // `onlyScenes`: those scenes alone (a content bundle's, content-bundles.md R4)
        void collectBuildShaderKeys(std::set<ShaderKey>& keys, std::set<std::string>* deadForks = nullptr,
                                    const std::set<uint32_t>* onlyScenes = nullptr) const;
        // The list of a build from what the scenes need: what every build ships, the additions and
        // the warm-up list in (a deleted fork's left out, named in deadForks), the exclusions out
        std::set<ShaderKey> finishBuildShaderKeys(const std::set<ShaderKey>& sceneKeys, const std::set<ShaderKey>& additions,
                                                  const std::set<ShaderKey>& exclusions,
                                                  std::set<std::string>* deadForks = nullptr) const;

        // The standalone build reads shaders from the editor cache (JASPERENGINE_SHADER_PATH)
        // and cannot compile, so a variant the editor never draws with is missing there. The
        // keys are read from the scenes (main thread), the build runs anywhere. The same list as
        // an export's, whichever scenes are open (S64).
        std::set<ShaderKey> collectStandaloneShaderKeys();

        // Live-derive the shader keys a scene needs from its current components
        // (used at scene save and by the Export window's pre-populated list). With
        // includeRuntimeEntities, also every GameObject made during Play (scripts, prefab spawns)
        void collectSceneShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys,
                                    bool includeRuntimeEntities = false) const;
        // Removes the keys of project forks whose sources no longer resolve (deleted forks: what
        // the export's shader build would fail on), adding their names to deadForks
        void dropDeadForkKeys(std::set<ShaderKey>& shaderKeys, std::set<std::string>* deadForks = nullptr) const;
        // a project script sets the scene's maxLightsPerObject (the export then ships the lit
        // variants of every light capacity tier, see ShaderVariantCollector)
        bool scriptsSetLightCapacity() const;
        // a script sets the 2D ambient or the Light Steps (S78: variants of the 2D-lit meshes)
        bool scriptsSetLight2D() const;
        // a project script sets the scene's post-processing (both states of its colour variant bit ship)
        bool scriptsSetShadowQuality() const;
        bool scriptsSetPostProcessing() const;
        // the PostProcessingSettings switches project scripts name (ShaderVariantCollector::
        // getScriptableEffectFields, getScriptableCavityFields), for the uber and Cavity variants
        // an export ships
        std::vector<std::string> scriptsPostProcessingFields() const;
        // a project script contains text
        bool scriptsMention(const char* text) const;
        // The shader keys a loaded scene needs, derived from content without drawing anything:
        // its GameObjects and every prefab of the build (one a script spawns into it), in every
        // lighting setup they can make (see ShaderVariantCollector)
        void collectRequiredShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys) const;
        // The build's prefabs as those keys read them (every scene's the same): gathered once for a
        // pass over many scenes, and what the gathering loaded goes with it
        std::unique_ptr<ShaderKeyPrefabs, void (*)(ShaderKeyPrefabs*)> gatherShaderKeyPrefabs() const;
        void collectRequiredShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys, const ShaderKeyPrefabs& prefabs) const;
        // The shader keys a save writes into the scene file (shaderKeys): what the content needs
        // (collectRequiredShaderKeys) and the keys it had (its file's), never what
        // has drawn, so the same scene saves the same list whatever rendered before
        void collectSavedShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& shaderKeys, const ShaderKeyPrefabs* prefabs = nullptr) const;

        // <internal>/cooked: the project's own CMake build's game.json, scenes and prefabs
        std::filesystem::path getCookedCacheDir() const;
        // Deletes the generated scene_*/prefab_* C++ an editor before S98 left in <internal>/generated
        void removeGeneratedSceneSources();

        std::string getName() const;
        // The C++ scripts library's name (the project name as an identifier)
        const std::string& getLibName() const;
        void setName(std::string name);

        void setCanvasSize(unsigned int width, unsigned int height);
        unsigned int getCanvasWidth() const;
        unsigned int getCanvasHeight() const;

        void setScalingMode(Scaling scalingMode);
        Scaling getScalingMode() const;

        // the Canvas Scaler every scene uses unless it overrides it; applied to the Engine at
        // Play and by the generated main of exports. A change relays the edit-mode UI scenes out.
        void setUIScale(const CanvasScalerSettings& uiScale);
        const CanvasScalerSettings& getUIScale() const;
        // The UI size an edit-mode scene lays out at: its Canvas Scaler for the Game view's
        // resolution (getEditViewSize), so the Scene view shows what the Game view will
        void applyEditCanvasScale(Scene* scene, SceneType type, SceneRender* sceneRender) const;
        void applyEditCanvasScaleToAll();
        // The view the Scene view lays UI out for: what the Game view shows (its fixed
        // resolution, else its size; GameWindow sets it), the canvas before; dpi 0 = unknown
        void setEditViewSize(float width, float height, float dpi);
        void getEditViewSize(float& width, float& height, float& dpi) const;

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
        // the Default Font follows its file's move (true when it changed; project.yaml is saved)
        bool moveUIDefaultFontHint(const std::filesystem::path& oldPath, const std::filesystem::path& newPath);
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
        // T3 R51: graphics.terrainQuality.<platform> and the export's terrain switches
        void setTerrainQualityTier(int platform, terraincore::TerrainQuality tier);
        terraincore::TerrainQuality getTerrainQualityTier(int platform) const;
        bool isTerrainQualityWritten() const;
        void setTerrainQualityWritten(bool written);
        void setShipAllTerrainTiers(bool ship);
        bool isShipAllTerrainTiers() const;
        void setCompressTerrainLayers(bool compress);
        bool isCompressTerrainLayers() const;
        // the recommended tiers a new project starts with: Windows, Linux, macOS High, Web Medium,
        // Android and iOS Low, and Compress Terrain Layers on
        void applyNewProjectTerrainDefaults();
        // T3 R34: the tiers an export ships: the project's of its target platforms, any component's own,
        // all three when a script names them or Ship All Terrain Tiers is on. The Exporter names its
        // platforms before its scenes save and main.cpp is written, for that export only: a save or a
        // main.cpp written after it does not follow the last export's target
        void beginTerrainExport(const std::vector<int>& platforms);
        void endTerrainExport();
        uint32_t getShippedTerrainTiers() const;
        // the tiers the generated main.cpp ships: the running export's, else all (Play draws them all)
        uint32_t getGeneratedTerrainTiers() const;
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
        // Scans the project's assets (S04): every asset gets its GUID before anything references it
        void openAssetDatabase();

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
        // What the Play library and the exports compile: getScriptDirs() plus plugins/native/cpp
        // (the C++ native plugins) when that folder exists
        std::vector<std::filesystem::path> getBuildScriptDirs() const;
        // plugins/native/cpp has C++ sources (the Play library is built for them)
        bool hasNativeCppPlugins() const;
        // The engine API sync leaves out SDK bundles (.framework, .xcframework, .bundle): their
        // headers are no engine API
        static bool isEngineApiSkippedDir(const std::filesystem::path& dir);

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

        // Project Settings > Build > Runtime Shader Compilation: an exported build carries
        // the shader compiler and builds the variants it does not ship precompiled
        // (scripted meshes and materials) instead of leaving out what draws with them.
        // The editor always compiles.
        void setRuntimeShadersEnabled(bool enabled);
        bool isRuntimeShadersEnabled() const;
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
        // an older editor's Input Manager node (Stream::decodeProject), and its asset written
        // (Project::load): false + a Console error when the file cannot be written
        void setInputActionsMigration(const InputActionsMigration& migration);
        const InputActionsMigration& getInputActionsMigration() const;
        bool writeInputActionsMigration();
        void setUnreadableInputNode(const std::string& yaml);
        const std::string& getUnreadableInputNode() const;
        // Play starts and stops with clean input: no held keys, touches, rebinding overrides,
        // disabled actions or simulated sources of the last Play
        void resetPlayInput() const;

        // Project Settings > Graphics > Shader Globals. Setting them validates nothing (callers
        // do: ShaderGlobals::validate) and declares them to the engine's ShaderGlobals (the
        // Scene and Game views and a running Play read them at once)
        void setShaderGlobals(const std::vector<ShaderGlobalDecl>& decls);
        const std::vector<ShaderGlobalDecl>& getShaderGlobals() const;
        void applyShaderGlobals() const;
        // a Play starts and stops with the declared defaults (the values scripts set are gone)
        void resetPlayShaderGlobals() const;

        // Absolute roots stored references are relative to: assets for textures, models,
        // sounds and fonts ("asset://"), Lua for script entries ("lua://").
        std::filesystem::path getAssetsPath() const;
        std::filesystem::path getLuaPath() const;
        // The project's trusted roots (its directory, its configured assets and Lua directories),
        // resolved when the project loaded or a root setting changed, and kept: moving a folder
        // and putting a link in its place doesn't re-point them (util/SafeWrite.h pins them)
        std::vector<std::filesystem::path> getTrustedRoots() const;
        // Resolves the trusted roots of the current configuration and publishes them (main thread)
        void refreshTrustedRoots();

        std::filesystem::path normalizeToProjectRelative(const std::filesystem::path& path) const;
        std::filesystem::path resolveAssetPath(const std::filesystem::path& assetRelative) const;
        std::filesystem::path normalizeToAssetsRelative(const std::filesystem::path& path) const;
        // False for files the assets root only reaches with "..", which the runtime cannot resolve.
        bool isInsideAssetsPath(const std::filesystem::path& path) const;
        std::filesystem::path resolveLuaPath(const std::filesystem::path& luaRelative) const;
        std::filesystem::path normalizeToLuaRelative(const std::filesystem::path& path) const;

        // Shader fork files. A fork path (customShader, a material's shader, an include) is
        // project-relative; one the project root does not have is looked up in the assets
        // directory, the assets-relative spelling ("shaders/x" for "assets/shaders/x"). The
        // game resolves both alike: its asset root holds the assets directory and, at their
        // project-relative paths, every shader source (Exporter::copyCustomShaderSources,
        // which wins on a clash, as the project root wins here). The one place of the rule:
        // the absolute file, or empty when neither root has it.
        static std::filesystem::path findShaderFile(const std::filesystem::path& projectRoot, const std::filesystem::path& assetsRoot,
                                                    const std::string& relative);
        // the project-relative path of the file a fork path resolves to (as given when none has
        // it), to show, open and match it
        std::string resolveShaderFile(const std::string& relative) const;
        // Util::resolveCustomShaderPaths with each entry point through resolveShaderFile
        CustomShaderPaths resolveCustomShaderFiles(const std::string& customShader) const;
        // reads a fork file as the shader compilers and manifests see it
        bool readShaderFile(const std::string& relative, std::string& content) const;

        // What changing the assets / Lua directories would do (project-window spec 6.9); nothing
        // changes (closed scenes are loaded and unloaded to read their references).
        // refuseUnsavedBuffers: an unsaved Code Editor buffer of a file that would move is a
        // blocker (agents) instead of being saved first (the Project Settings window)
        AssetRootChange planAssetRootChange(const std::filesystem::path& newAssetsDir, const std::filesystem::path& newLuaDir,
                                            bool refuseUnsavedBuffers);
        // Applies new roots: referenced files outside them are moved in keeping their layout
        // (with their .meta, .humanoid and Vertex Animation pair), then every stored reference is
        // rewritten and saved, and folders the moves emptied are removed. A blocker (the
        // preflight) or a failed move changes nothing; failed saves are listed. Reports nothing
        // itself: the caller says what happened.
        AssetRootChange changeAssetRoots(const std::filesystem::path& newAssetsDir, const std::filesystem::path& newLuaDir,
                                         bool refuseUnsavedBuffers = false);
        // The asset-root preflight's writability check (default: append-open the file and create a
        // probe folder beside it); tests replace it
        void setAssetRootWriteProbe(std::function<bool(const std::filesystem::path&)> probe);

        void setPackNativeResources(bool enabled);
        bool shouldPackNativeResources() const;

        void setVersionControlMetadata(bool enabled);

        bool hasVersionControlMetadata() const;

        // Version control (docs/specs/S29-version-control.md): the project's choice, saved in
        // project.yaml (versionControl), and the service that runs it. A new project uses Git
        // LFS for its binaries; one saved before without the key does not (R21).
        const VcsProjectSettings& getVcsProjectSettings() const;
        // apply: a new provider restarts the service, LFS and lockable scenes rewrite the
        // generated .gitattributes (false while project.yaml is read)
        void setVcsProjectSettings(const VcsProjectSettings& settings, bool apply = true);
        vcs::VcsService& getVcs();
        const vcs::VcsService& getVcs() const;
        // The open documents' diffs against their baseline (Scene Diff, Hierarchy, Inspector)
        vcs::SceneDiffTracker& getSceneDiffs();
        // Starts the service with these settings and the user's (Preferences > Version Control);
        // the editor does, at every project open (watchFiles); the CLI never
        void startVersionControl();
        // What the service runs with: the project's provider, the user's tools and cadences
        vcs::VcsSettings versionControlServiceSettings() const;
        // Undoable reverts keep the files they replaced here, per command (R11)
        std::filesystem::path getVcsBackupDir() const;
        // at project close: what the reverts in the history kept
        void removeVcsBackups();
        // S29 R19, R12: refuses to open a document (a scene or prefab in conflict) with why; and
        // what a save refused as read only (an unlocked lockable file) offers instead. Set by
        // the editor's version control UI; unset, nothing is refused and the save just fails.
        static std::function<bool(const std::filesystem::path& file, std::string& why)> documentOpenGuard;
        static std::function<void(const std::filesystem::path& file, std::function<void()> retrySave)> readOnlySaveHandler;
        // What saving an open scene or prefab stage would write (its unsaved edits included): a
        // scene's encodeSceneProject, a stage's prefab document; undefined for no such document,
        // or one whose encode would leave a GameObject out (Stream::SavedEntitiesCheck)
        YAML::Node encodeDocument(uint32_t sceneId);

        ShaderOverrides& getShaderOverrides();
        const ShaderOverrides& getShaderOverrides() const;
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
        // S30: what the generated main.cpp gives SceneManager::registerScene, for game.json
        void collectInvolvedScenesForExport(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds);
        void collectStartActiveScenesForExport(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds);
        ApplicationSettings& getApplicationSettings();
        const ApplicationSettings& getApplicationSettings() const;
        PresentationSettings& getPresentationSettings();
        const PresentationSettings& getPresentationSettings() const;
        LocalizationSettings& getLocalizationSettings();
        const LocalizationSettings& getLocalizationSettings() const;
        DialogueSettings& getDialogueSettings();
        const DialogueSettings& getDialogueSettings() const;
        // Play start: Engine.targetFrameRate / vSyncCount, Screen and the application info from
        // these settings, before any script runs (the generated main of an export does the same)
        void applyPresentationSettings();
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

        uint32_t getStartSceneId() const;
        void setStartSceneId(uint32_t sceneId);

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
        // Project Settings > Graphics > Shader Creation (spec S32): the budget and warm draws apply
        // to the editor at once, asynchronous creation on its next start; exports bake them in
        const ShaderCreationProjectSettings& getShaderCreationSettings() const;
        void setShaderCreationSettings(const ShaderCreationProjectSettings& settings);
        // Project Settings > Player > Saved Data: Play's SaveGame store takes them at its next
        // write (savegame::configure), exports bake them in
        const SaveGameSettings& getSaveGameSettings() const;
        void setSaveGameSettings(const SaveGameSettings& settings);
        // the project's shader warm-up list (ShaderWarmup), next to project.yaml
        std::filesystem::path getShaderWarmupPath() const;
        // Stop of a Play that recorded: the run's entries merged into the list file
        void finishShaderWarmupRecording();
        // Stop: the variants a Play session drew with that the played scenes' own lists lack go
        // to the warm-up list (S98 REQ-27), never into a scene file. `discovered`: by the editor
        // scene each ran for
        void addPlayShaderKeysToWarmup(const std::map<uint32_t, std::set<ShaderKey>>& discovered);
        // `recorded` (a list's text, or empty) and `variants` merged into the list file, which is
        // written (sorted, atomically) only when it gains an entry; true when it was written
        bool mergeIntoShaderWarmup(const std::string& recorded, const std::set<ShaderKey>& variants);
        // empties the list file (and a recording in progress)
        bool clearShaderWarmup();
        const LoadingSettings& getLoadingSettings() const;

        // Project Settings > Audio (audio-mixer spec 9): the mixer asset, the voices, the sample
        // rate, the group new Audio Sources get. Setting them loads the mixer into the engine.
        const AudioSettings& getAudioSettings() const;

        // what the next Play does about its audio capture (audio_session arm); it is used once
        struct AudioCaptureArm {
            bool armed = false;
            bool capture = true;
            // 0: audio.capture_max_seconds
            int maxSeconds = 0;
            // -1: audio.capture_stems
            int stems = -1;
        };
        void armAudioCapture(const AudioCaptureArm& arm);
        const AudioCaptureArm& getAudioCaptureArm() const;
        // why this Play is not captured though it should be; "" when it is or need not be
        const std::string& getAudioCaptureError() const;
        // the session of the Play that just stopped, once ("" when it did not capture)
        std::string takeAudioCaptureSession();
        void setAudioSettings(const AudioSettings& settings);
        // the project mixer's file (absolute; empty when none is set)
        std::filesystem::path getAudioMixerFile() const;
        // where a new project mixer goes (audio/Main.mixer, assets-relative)
        static constexpr const char* defaultAudioMixerPath = "audio/Main.mixer";
        // Loads the project mixer into the engine's AudioMixer with the asset's values (Edit mode
        // and live edits keep their runtime; Play starts it over); a missing or broken file leaves
        // the implicit Master (logged). False + error when it does not read.
        bool applyAudioMixer(std::string* error = nullptr);
        // a file changed on disk (an editor write, its undo / redo, an external edit): the project
        // mixer reloads when it is that file
        void audioFilesChanged(const std::vector<std::filesystem::path>& changed);
        // Play starts from the start snapshot and the remembered values; Play stops back to the
        // asset's values (no script overrides, the listener unpaused, the global volume at 1)
        void resetPlayAudio(bool starting) const;
        // Play's audio capture (docs/specs/S35-agent-audio.md R4, R10): whether this Play captures and
        // the driver it needs, before anything of it loads; the session, around its game frames
        AudioCaptureArm audioCaptureArm;
        AudioCaptureArm playAudioCapture;
        bool playAudioCaptureWanted = false;
        bool playHoldsAudioDriver = false;
        std::string audioCaptureError;
        std::string playAudioCaptureSession;
        void preparePlayAudioCapture();
        void beginPlayAudioCapture(const SceneProject* mainSceneProject);
        void endPlayAudioCapture();
        void releasePlayAudioDriver();

        // The user's Lua breakpoints (docs/specs/script-debugging.md R27): per user, kept in the
        // workspace file, handed to the engine on every change (ScriptBreakpoints::apply)
        ScriptBreakpoints& getScriptBreakpoints();
        const ScriptBreakpoints& getScriptBreakpoints() const;

        // Project Settings > Debug (project.yaml `debug:`). Changed through DebugSettingsCmd
        // (undoable), read by Generator and Play start; a running Play takes a change at once
        // (DebugOverlay::updateSettings: the console open, the stats picked stay)
        const DebugSettings& getDebugSettings() const;
        void setDebugSettings(const DebugSettings& settings);
        // the engine as Play starts: the log buffer and stack traces, the development build
        // flag, DebugOverlay::configure (development mode: on in the editor's Play)
        void applyDebugSettingsForPlay() const;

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
        // Project Settings > Mesh (S53 R19) and Quality's render budgets (R25): per-platform
        // model import defaults, the cook cache, scripts' mesh data
        const ModelProjectSettings& getModelSettings() const;
        // stores them; the model cook queue re-keys every model
        void setModelSettings(const ModelProjectSettings& settings);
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

        CommandHistory* getProjectCommandHistory();

        // the editor's own temporary project, in a folder of the temp directory no other editor uses
        bool createTempProject(std::string projectName, bool deleteIfExists = false);
        // `<tempRoot>/<name>`, else `<name> 2`, `<name> 3`... the first `isBusy` says is free
        static std::filesystem::path chooseTempProjectDir(const std::filesystem::path& tempRoot, const std::string& name,
                                                          const std::function<bool(const std::filesystem::path&)>& isBusy);
        // Save (path = the project's) or Save Project As (another, empty or new, folder): the
        // project is copied there (the temporary project moved) and the editor continues in the
        // copy. Refused before anything is copied when the folder is inside the project, holds it,
        // or is not empty; any failure removes what was copied and leaves the project where it was.
        bool saveProjectToPath(const std::filesystem::path& path);
        // why Save Project As can't go to `path` ("" when it can)
        std::string saveAsRefusal(const std::filesystem::path& path) const;
        void clearTrash();

        // Keeps .gitignore and .gitattributes written, skipping either if it exists
        // and was not generated here
        bool writeVersionControlMetadata();
        void deleteSceneProject(SceneProject* sceneProject);
        // ~Project: the scenes go without keeping their editor state (nothing reads it after)
        bool destroying = false;
        // A closed scene read from its file into a scene of its own, neither opened nor drawn (the
        // pixel-art validator's view of the build list, S42 D3); release it with
        // releaseSceneProbe. Null when the scene is open, unknown or unreadable.
        SceneProject* loadSceneProbe(uint32_t sceneId);
        // the same for a scene file the project does not list (the Pixel Art Check's Project scope)
        SceneProject* loadSceneFileProbe(const std::filesystem::path& file);
        void releaseSceneProbe(SceneProject* probe);
        void loadSceneProjectData(SceneProject* sceneProject, const YAML::Node& sceneNode);
        bool saveProject(bool userCalled = false, std::function<void()> callback = nullptr);
        // project.yaml; refused (RefusedDegraded) while its load report has dropped issues,
        // and (Failed) while the file on disk is another program's (keepProjectFile accepts it)
        bool saveProjectFile(DegradedSavePolicy policy = DegradedSavePolicy::Refuse, SaveResult* outcome = nullptr);
        // Another program changed project.yaml since this session read or wrote it: saves leave it alone
        bool isProjectFileReplaced() const;
        // the saves of project.yaml that left it alone for that, so far (an MCP call says that one of its did)
        uint64_t getRefusedProjectFileSaves() const;
        // Asks about every file a save of all unsaved documents and project.yaml would write over, for a
        // refusal whose way out (save_project allow_data_loss) accepts them together
        void refuseFilesSaveAllWritesOver();
        // Keep Mine: the next save writes over project.yaml as it is on disk now
        void keepProjectFile();
        // Per-user editor state (.jasperengine/user/workspace.yaml), never project.yaml
        bool saveWorkspaceFile();
        // The next load opens the project without the scenes its workspace had open (the
        // Project Hub's Open Without Last Scene); takeSkipWorkspaceTabs reads and clears it
        void setSkipWorkspaceTabs(bool skip);
        bool takeSkipWorkspaceTabs();

        bool loadProject(const std::filesystem::path path, bool updateLastOpened = true);

        // ---- data safety (editor/project/ProjectDataSafety.cpp, docs/data-safety.md) ----

        // One editor per project: loadProject takes .jasperengine/user/editor.lock. With the
        // lock ignored (--ignore-lock) a busy lock only warns.
        void setIgnoreProjectLock(bool ignore);
        // A session that never writes the project (CLI checks and exports): no lock at all
        void setSkipProjectLock(bool skip);
        // A session that only reads (the CLI's check, a scene dump that saves nothing), next to
        // an editor that may be upgrading the same files: the asset database writes no
        // identities (metas, in-file GUIDs) and no cache (AssetDatabase::setReadOnly). Before
        // loadProject.
        void setReadOnlyAssets(bool readOnly);
        // The last loadProject failed because another live editor holds the project
        bool wasProjectLocked() const;
        const std::string& getProjectLockMessage() const;
        // The lock's file, and whether this editor holds it (false on a file system without locks)
        std::filesystem::path getProjectLockPath() const;
        bool holdsProjectLock() const;

        // Scene Auto Save (R13-R15), from the editor loop every frame; userInteracting while an
        // ImGui item or a gizmo drag is active (the backup waits for the next frame)
        void tickAutosave(float deltaSeconds, bool userInteracting);
        // A scene's Auto Save backup is due (or a changed scene's first interval starts): the
        // editor renders a frame for it even when idle, as frames are what run tickAutosave
        bool isAutosaveDue() const;
        // The autosave interval in effect for a scene (it doubles when encoding it is slow)
        float getAutosaveInterval(uint32_t sceneId) const;

        // The editor frames after a scene opened or the game started: their first draws load its
        // documents and make its pipelines, known long work the editor loop tells the hang
        // watchdog of (a busy scope per frame). takeBusyFrame: this frame's label, or empty
        void holdBusyFrames(int frames, const std::string& label);
        std::string takeBusyFrame();

        // What the next scene load does with a usable crash backup, instead of asking the host
        // (MCP open_scene recovery=...); cleared by that load
        void setNextRecoveryChoice(RecoveryChoice choice);
        const RecoveryOutcome& getLastRecovery() const;
        // Every backup of the project (scenes, untitled scenes, prefabs) with its status
        std::vector<SceneBackupInfo> listSceneBackups() const;
        // Deletes the backup of an open scene (or of a project-relative scene path)
        bool discardSceneBackup(uint32_t sceneId);
        bool discardSceneBackup(const std::filesystem::path& scenePath);
        // The recovery modal's Restore: the open scene takes the backup's content, keeps its
        // path, is modified, starts with an empty undo history
        bool restoreSceneFromBackup(uint32_t sceneId);
        // An untitled scene's backup back as an untitled, modified scene
        bool restoreUntitledBackup(const SceneBackupInfo& backup);
        // What project.yaml's load could not read
        const LoadReport& getProjectLoadReport() const;
        // R30: Play and Export build from the live scene, without the components only its file
        // holds; one warning names how many (false when there are none)
        bool warnPreservedNotInBuild(const SceneProject& sceneProject) const;
        // A clean end of the session (a new project, quit; loadProject does the same for the project
        // it leaves): this process's backups are deleted (R16) unless keepBackups (a stop by signal
        // with unsaved changes: the next open offers them), the lock released
        // (quick, for a stop by signal: whoever sent it waits, so what was cooked with a prefab's unsaved
        // changes stays until the next cook)
        void endProjectSession(bool keepBackups = false, bool quick = false);

        // Once a frame: starts the queued FBX imports, reimports the scenes' changed FBX files and
        // reloads their models
        void refreshFbxImports();
        enum class ModelImport { Ready, Pending, Failed };
        enum class ModelImportRequest { Load, Reimport, Preview };
        // Queues an FBX's import and never waits (S98 REQ-32): Ready when its .glb loads (an old one
        // is reimported in the background and reloads), Pending while it is queued or converting,
        // Failed when there is nothing to load. Any thread.
        ModelImport requestModelImport(const std::filesystem::path& fbxPath, ModelImportRequest request = ModelImportRequest::Load);
        // Queued or converting
        bool isModelImportPending(const std::filesystem::path& fbxPath) const;
        // A model file whose GameObjects are not the file as it is yet: its FBX import is queued or
        // converting, or the reload of the scenes' models from a new import has not run (the reload
        // runs on a later frame, refreshFbxImports). get_model_info says loading until it is over.
        bool isModelReloadPending(const std::string& filename);
        // Imports an FBX into its .glb when that is missing or stale, or always when forced, on the
        // calling thread; false when there is nothing to load. Never waits on the main thread, where
        // it only queues (requestModelImport). An older import still loads: `failed` says that this one
        // did not land.
        bool importFbxModel(const std::filesystem::path& fbxPath, bool force = false, bool* failed = nullptr);
        // Imports every FBX in the assets a build would ship (S98 REQ-12: Asset Stripping), since
        // scripts can load any of them by path. Not on the main thread (Play startup, an export).
        void importFbxModels();
        // requestModelImport for a model path; Ready for a file that needs no import
        ModelImport prepareModelFile(const std::string& modelPath);
        // Runs `then` on the main thread once the FBX is no longer queued or converting (at once
        // if it is not). Any thread.
        void whenModelImported(const std::filesystem::path& fbxPath, std::function<void()> then);
        // The import batch: conversions done and to do (editor_status, the MCP import job)
        struct ModelImportProgress {
            uint64_t batch = 0;
            size_t done = 0;
            size_t total = 0;
            size_t failed = 0;
            bool active = false;
        };
        ModelImportProgress getModelImportProgress() const;
        // The .glb an FBX is imported into
        std::filesystem::path getImportedModelPath(const std::filesystem::path& fbxPath) const;
        // Stops the reimports while an export reads the scenes
        void setFbxImportsPaused(bool paused);
        // reimports whose reload waits for the model's cook (#1138): an export waits for them first. Any thread
        int countModelReloadsWaitingForCook();
        // For exports: applies the reloads of imports done before, fails while one of their models loads
        bool flushFbxReloads(std::string& error);
        // What a reimport's reload of a placed model dropped (parts no longer in the file, values the
        // scene set that a rebuild could not keep): said in the Console, and taken by an export for its report
        void noteModelReloadWarning(const std::string& line);
        std::vector<std::string> takeModelReloadWarnings();
        // For exports, with all scenes loaded: makes the imports of their FBX models current or fails
        bool prepareFbxModelsForExport(std::string& error);
        // The .material files submeshes are linked to (project-relative). Their changes on
        // disk reach the links through the hot reload (editor/reload, S05).
        std::vector<std::string> getLinkedMaterialFiles() const;
        // Each linked .material as its file says now (Stop: the Play snapshot holds their values from
        // before an edit made while playing)
        void reapplyLinkedMaterialFiles();
        // `relativePath` was read again: every submesh linked to it takes `material`, in the open
        // scenes, the loaded prefab assets and their Prefab Mode stages (S98 REQ-29).
        // `inFile` false: an edit shown before the file has it
        void applyLinkedMaterialFile(const std::string& relativePath, const Material& material, bool inFile = true);
        // Each submesh of `registry` that names a .material file (Material::name, S04 deviation 1)
        // takes the file's current values, as a scene's do when it opens: a prefab follows its
        // linked materials wherever it is read (Prefab Mode, instances, Play's templates, the cook
        // and the export; S98 REQ-29). The prefab file is written only when the prefab is saved.
        // updateRender: the registry draws (its meshes reload what changed). document: names the
        // scene or prefab in one warning when values saved in it were replaced. True when one changed.
        bool applyLinkedMaterialFiles(EntityRegistry* registry, bool updateRender = false, const std::string& document = {}) const;
        // the GUIDs of a material's references by path alone, as a load resolves them
        void resolveMaterialRefGuids(Material& material) const;
        // a linked submesh's copy holds the .material file's values, its references compared once both
        // have their GUIDs (a file names textures by path alone)
        bool sameLinkedMaterial(const Material& copy, const Material& fileMaterial) const;

        //=== HTML UI hot reload ===
        // The scenes whose HTML UI documents hot reload (editor/reload): the loaded scenes, Prefab Mode
        // stages and the playing copies of child scenes
        std::vector<SceneProject*> getHtmlUIScenes();

        // editorFrame: the editor's frame number (its steps' frames, CookProgress); -1: not known (tests)
        void updateGeneratedSources(int editorFrame = -1);
        void markGeneratedSourcesDirty();
        // The cook pass of the scenes without their cooked file (the editor_status job "cook_scenes")
        struct CookProgress {
            uint64_t pass = 0;
            size_t done = 0;
            size_t total = 0;
            bool active = false;
            // the pass's steps (its frames) so far, or the last pass's: how many, the longest; the step
            // times kept for the test report (0 without it)
            size_t steps = 0;
            double longestStepMs = 0;
            size_t stepTimesKept = 0;
            // closed scenes whose decode started again (a prefab changed between two steps)
            unsigned restarts = 0;
            // the most top-level GameObjects a step decoded, and the steps that ran in the same
            // engine frame as the step before them (0: the frames go on between steps)
            size_t mostNodesInAStep = 0;
            size_t stepsSharingAFrame = 0;
            // the longest step of each kind of work (0: none): a loaded scene's cook from its text, a
            // scene's decode and cook from its file, a prefab's bake, the build's prefabs and files at
            // the end
            double longestLoadedMs = 0;
            double longestClosedMs = 0;
            double longestBakeMs = 0;
            double lastStepMs = 0;
            // a job reads the file of the queue's next scene, queued or running (false without a pass)
            bool reading = false;
            // prefabs only a cooked scene used, unloaded and still to free, a few a step
            size_t prefabsToFree = 0;
        };
        CookProgress getCookProgress() const;
        bool isCookPassActive() const;
        // cancel_job: the pass stops; what it left is cooked by the next one, or when a script build needs it
        void cancelCookPass();
        // Exporter::runExport, around its whole run (any thread): updateGeneratedSources waits until
        // the export has finished, keeping the dirty flag, so what changed meanwhile is regenerated
        // after it. Waits for a regeneration in progress.
        void beginGeneratedExport();
        // An export is running: its worker reads the project, so what changes it (reading a closed
        // scene's prefabs) waits
        bool isGeneratedExportRunning() const;
        void endGeneratedExport();

        //=== Linked Material part ===

        // `version`: the sha1 of the file the submesh's material was read from, "" as the file is now
        void linkMaterialFile(uint32_t sceneId, Entity entity, unsigned int submeshIndex, const std::string& filePath,
                              const std::string& version = {});
        bool isMaterialFileLinked(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const;
        std::string getMaterialFilePath(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const;
        // The sha1 of the version of `filePath` the submesh was last read from or written to: an edit
        // of it writes over no other. Of no version for a submesh that came with other values than the
        // file's (an undone delete, say). A submesh not linked to it: the file as it is now
        std::string getMaterialFileVersion(uint32_t sceneId, Entity entity, unsigned int submeshIndex, const std::string& filePath) const;
        void unlinkMaterialFile(uint32_t sceneId, Entity entity, unsigned int submeshIndex);
        void unlinkAllMaterialFiles(uint32_t sceneId, Entity entity);
        void unlinkAllMaterialFiles(uint32_t sceneId);

        //=== end Linked Material part ===

        // While Play runs (or starts or stops) no scene leaves the project: the session finds the
        // played scene by id and runs it in place. True when that refuses it now: the reason is
        // logged, put in *reason and, with alert (and not inside a non-interactive call), shown.
        // (Deleting a scene's file never takes its scene out: the reference stays, Missing, S04 R15.)
        bool refuseSceneRemovalWhilePlaying(const std::string& what, std::string* reason = nullptr, bool alert = true);

        void checkUnsavedAndExecute(uint32_t sceneId, std::function<void()> action);

        void saveScene(uint32_t sceneId, std::function<void(bool)> callback = nullptr);
        // A scene save that would drop what its file's load could not read is refused
        // (SaveResult::RefusedDegraded, nothing written) unless policy is SaveAnyway; Save As to
        // another file is not (docs/data-safety.md)
        bool saveSceneToPath(uint32_t sceneId, const std::filesystem::path& path, bool stopTransientPreviews = true,
                DegradedSavePolicy policy = DegradedSavePolicy::Refuse, SaveResult* outcome = nullptr);
        void saveSceneToPathAsync(uint32_t sceneId, const std::filesystem::path& path, std::function<void(bool)> callback = nullptr,
                DegradedSavePolicy policy = DegradedSavePolicy::Refuse);
        // True when saving the scene to path (its own file when empty) would drop data its load
        // report holds
        bool isSceneSaveGated(const SceneProject* sceneProject, const std::filesystem::path& path = {}) const;
        // The first scene to get a file becomes the start scene when none is set (or it names a scene
        // no longer listed)
        void ensureStartScene();
        // project.yaml after a scene's save. One another program changed stays as it is (saveProjectFile tells
        // the user) and does not make the scene's save, which is done, a failed one
        bool saveProjectAfterScene();
        // includeUntitled (File > Save All): the scenes never saved come after the modified ones,
        // each through the Save Scene dialog; the save before a quit or a project switch leaves them
        void saveAllScenes(std::function<void(bool)> callback = nullptr, bool includeUntitled = false);
        // unsaved changes, or loaded and never saved (not a Play copy or a prefab stage)
        bool sceneNeedsSave(uint32_t sceneId) const;
        void saveLastSelectedScene(std::function<void(bool)> callback = nullptr);

        // mainCamera: the menu's New Scene, which gets a "Main Camera" as Unity's does
        uint32_t createNewScene(std::string sceneName, SceneType type, bool mainCamera = false);
        void addNewSceneMainCamera(uint32_t sceneId, bool wanted);
        // False when the scene could not be read, which does not mean it is gone:
        // the file may be unreadable only in this checkout
        // allowOutside: a scene the project lists already (project.yaml, an undo) may be outside the
        // project folder (an old project's); a scene new to it may not
        bool loadScene(fs::path filepath, bool opened, bool isNewScene = true, bool loadSceneData = true, bool allowOutside = false);
        // An untitled scene from a document's text (a crash backup of one): modified, no path
        uint32_t loadUntitledScene(const std::string& text, const std::string& displayName);
        void openScene(fs::path filepath, bool closePrevious = true);
        void closeScene(uint32_t sceneId, bool systemClose = false);
        // Frees every scene, its render and the project state, as a project switch does. ~Project
        // frees the scenes only while the engine runs: a Project that outlives the engine's
        // shutdown (a test file's static) calls this first
        void releaseScenes();
        // The open scene (or prefab stage) is read again from its file, its unsaved changes
        // dropped (the hot reload's Reload, S05 R11; not an undo step). False (and `error`)
        // while a scene plays or when the file cannot be read (the open copy stays).
        bool reloadSceneFromDisk(uint32_t sceneId, std::string* error = nullptr);
        // The editor (and its MCP server) watch the open project's files; the CLI commands do
        // not (no watcher thread for a one-shot export or check). Off by default.
        void setWatchFiles(bool watch);
        void removeScene(uint32_t sceneId);

        //=== Non-interactive scene and project APIs (MCP server, CLI) ===
        // They never open a dialog or an alert: what goes wrong is logged through Out and
        // returned in `error` when given. Main thread, between frames (a main-thread task);
        // they fail while a scene plays. Paths are project-relative or absolute inside the
        // project.

        // File > New Scene without the prompts: a scene named after `name` (made unique;
        // empty: saveAs's file name, else "New Scene"), 3D scenes with a sun and a sky,
        // selected and docked. saveAs saves it there at once (".scene" added when missing).
        // closePrevious closes the scene selected before, `unsaved` deciding its changes.
        // Returns its id, NULL_PROJECT_SCENE when nothing was created; a saveAs that fails
        // after creating it returns the id of the (untitled) scene with `error` set.
        // inBuild false keeps it out of the build (project.yaml does not list it, as a file opened
        // without being listed, S98 REQ-28).
        uint32_t createSceneNow(const std::string& name, SceneType type, const std::filesystem::path& saveAs = {},
                                bool closePrevious = false, UnsavedChoice unsaved = UnsavedChoice::Cancel,
                                std::string* error = nullptr, bool inBuild = true);
        // createSceneNow over an existing .scene file (Unity's new scene saved over a scene asset):
        // the new scene of `type` is written there at once and keeps the file's GUID and scene id
        // (child-scene references stay valid). A project scene on that file is replaced where it
        // stands: its place in the build list, start scene and inBuild (unless `inBuild` is given);
        // a file the project does not list joins it as createSceneNow's (inBuild default true).
        // `name` empty: the replaced scene's name. Refused while a scene plays and for a scene with
        // unsaved changes. Returns the scene's id, NULL_PROJECT_SCENE (and `error`) on failure.
        uint32_t overwriteSceneNow(const std::string& name, SceneType type, const std::filesystem::path& path,
                                   std::optional<bool> inBuild = std::nullopt, std::string* error = nullptr);
        // Opens a .scene file and selects it; one project.yaml does not list opens out of the
        // build (inBuild false, S98 REQ-28) and writes only the workspace. An open one is only
        // selected. closePrevious closes the scene selected before
        // (once the new one loaded), `unsaved` deciding its changes. Returns the scene's id,
        // NULL_PROJECT_SCENE on failure.
        uint32_t openSceneNow(const std::filesystem::path& path, bool closePrevious = false,
                              UnsavedChoice unsaved = UnsavedChoice::Cancel, std::string* error = nullptr);
        // Closes an open scene (its tab; a scene never saved leaves the project). Another
        // open scene is selected first when it is the selected one; the last open scene
        // cannot close. Save fails for a scene never saved (saveSceneNow it with a path).
        bool closeSceneNow(uint32_t sceneId, UnsavedChoice unsaved = UnsavedChoice::Cancel, std::string* error = nullptr);
        // Saves a scene now (and its modified child scenes, as Save does), synchronously.
        // pathIfUntitled is where a scene never saved goes (".scene" added when missing,
        // folders created); a saved scene stays in its own file (a different path is an
        // error: there is no Save As). A prefab stage's id saves its prefab asset.
        bool saveSceneNow(uint32_t sceneId, const std::filesystem::path& pathIfUntitled = {}, std::string* error = nullptr,
                DegradedSavePolicy policy = DegradedSavePolicy::Refuse, SaveResult* outcome = nullptr);
        // New Project, then Save Project into dir: the project `name` (empty: dir's name) in
        // dir (created when missing; one holding a project.yaml is an error), with one
        // untitled 3D scene, becomes the current project. Does not ask about the current
        // project's unsaved changes (check hasScenesUnsavedChanges() first). Switching
        // projects tears the editor's windows down: from a tool call run it through
        // EditorHost::requestProjectChange, then wait for getProjectPath() to change.
        bool createProjectAt(const std::filesystem::path& dir, const std::string& name, std::string* error = nullptr);
        // Opens the project in dir (or the one a project.yaml path names) as Open Project
        // does, without the prompts; same notes as createProjectAt
        bool openProjectNow(const std::filesystem::path& path, std::string* error = nullptr);

        std::vector<std::filesystem::path> findSceneFiles() const;
        uint32_t findSceneByPath(const std::filesystem::path& filepath) const;
        // An open scene project.yaml does not list joins the build (Build Settings' Add Open
        // Scenes, edit_build_scenes add), its child scenes with it; project.yaml is written. False
        // when nothing changed (unknown, untitled, or listed already)
        bool addSceneToBuild(uint32_t sceneId);
        // Takes a scene out of the build (Build Settings unchecked, edit_build_scenes remove):
        // project.yaml stops listing it, its file stays. An open one stays open with its unsaved
        // changes, as a file opened without being listed (S98 REQ-28); a closed one holds nothing
        // in memory and leaves the editor (opening its file brings it back). project.yaml is
        // written. Refused, with the reason in `error`, during Play, for an untitled scene, one
        // not in the build, the build's last scene and a child scene of a scene in the build.
        bool removeSceneFromBuild(uint32_t sceneId, std::string* error = nullptr);
        // The open scenes of a file project.yaml does not list, in tab order
        std::vector<uint32_t> getOpenScenesNotInBuild() const;
        // One file per scene (docs/data-safety.md, "Scene files and identity"). The key two spellings of
        // one project file share: project-relative, lexically normal, generic, lower case on a
        // case-insensitive project volume
        static std::string sceneFileKeyOf(const std::filesystem::path& relative, bool caseInsensitive);
        // A scene whose file claims an id another (earlier) scene has gets a fresh one (Unity regenerates a
        // duplicate GUID the same way), written into its file once that keeps still: another program may
        // still be writing it, and a replacement of what is there so far would take the rest (#1714)
        void giveSceneFileItsOwnId(SceneProject& sceneProject, const std::filesystem::path& fullPath);
        void writeSceneFileId(SceneProject& sceneProject, const std::filesystem::path& fullPath);
        // Every editor loop iteration: writes the ids whose files kept still. Not while a scene plays
        void writeWaitingSceneIds();
        std::string sceneFileKey(const std::filesystem::path& path) const;
        // The scene (not `exceptSceneId`, not a Play copy) saved at `path`: by key, or the same file
        // through fs::equivalent when both exist. NULL_PROJECT_SCENE when none
        uint32_t findOtherSceneUsingFile(const std::filesystem::path& path, uint32_t exceptSceneId) const;
        // "" when `path` may become the file of `sceneId`, else why not (outside the project unless it
        // is the scene's own file, not a .scene, another scene's file, a folder)
        std::string sceneSavePathProblem(uint32_t sceneId, const std::filesystem::path& path) const;

        bool loadChildSceneInline(uint32_t childSceneId);
        void unloadChildSceneInline(uint32_t childSceneId);
        // An inline child scene is drawn as a layer (its own camera): loaded once, so its update
        // never runs without a camera (beside a running game nothing activates it)
        static void prepareInlineChildForView(Scene* scene);

        bool addChildScene(uint32_t sceneId, uint32_t childSceneId, bool startActive = true);
        void removeChildScene(uint32_t sceneId, uint32_t childSceneId);
        // Dirties parents of a child scene and forces the Engine layers to rebuild.
        void markParentScenesNeedUpdate(uint32_t childSceneId);
        bool hasChildScene(uint32_t sceneId, uint32_t childSceneId) const;
        // True when sceneId is childSceneId or one of its descendants: adding it would make a cycle
        bool wouldCreateChildSceneCycle(uint32_t sceneId, uint32_t childSceneId) const;
        bool isChildSceneStartActive(uint32_t sceneId, uint32_t childSceneId) const;
        void setChildSceneStartActive(uint32_t sceneId, uint32_t childSceneId, bool startActive);
        std::vector<uint32_t> getChildScenes(uint32_t sceneId) const;
        // The scenes that load together with `sceneId` through child-scene links: itself, its
        // ancestors (nearest first), then every descendant of those. Cross-scene GameObject
        // references are offered and accepted among them only.
        std::vector<uint32_t> getRelatedScenes(uint32_t sceneId) const;

        // A scene as the Scene view of another draws it, see getSceneViewLayers()
        struct SceneViewLayer{
            uint32_t sceneId = NULL_PROJECT_SCENE;   // a scene, or a Play copy (getScene() takes both)
            SceneProject* sceneProject = nullptr;
            bool base = false;      // the view's own scene, through its editor camera
            bool running = false;   // a scene of the running game
            LayerView view;         // the others: their camera as the view draws them
        };
        // The scenes the Scene view of sceneId draws, bottom first: the scene itself, then
        // its inline child scenes while it is stopped, or the running game's layer scenes
        // (child scenes nested at any depth, and those scripts added) while it plays
        std::vector<SceneViewLayer> getSceneViewLayers(uint32_t sceneId);
        // A scene whose GameObjects the Scene view of viewSceneId shows as a layer
        bool isSceneViewLayer(uint32_t viewSceneId, uint32_t sceneId);

        // The topmost GameObject drawn at (x, y) of the Scene view of sceneId: layers over
        // the scene first, as drawn. Without outSceneId only the scene itself is tested.
        Entity findObjectByRay(uint32_t sceneId, float x, float y, uint32_t* outSceneId = nullptr);
        // A viewport click only lands on entities with a Transform and bounds of their own
        bool isEntityPickable(uint32_t sceneId, Entity entity) const;

        bool selectObjectByRay(uint32_t sceneId, float x, float y, bool shiftPressed);
        bool selectObjectsByRect(uint32_t sceneId, Vector2 start, Vector2 end);

        // The scene the transform tools of sceneId's Scene view work on: a layer whose
        // GameObjects are selected (the properties scene), else sceneId. Sets the edit
        // layer of its SceneRender to match and returns that scene's id.
        uint32_t syncSceneRenderEditLayer(uint32_t sceneId);
        // syncSceneRenderEditLayer(), then the SceneRender's update with the scene's selection
        void updateSceneRender(uint32_t sceneId);

        // The Play copy of sourceSceneId in the active session, NULL_PROJECT_SCENE if none
        uint32_t getPlayRuntimeSceneId(uint32_t sourceSceneId) const;
        // The scene a Play copy id is a copy of; any other id is returned as is
        uint32_t getPlaySourceSceneId(uint32_t sceneId) const;
        bool isPlayRuntimeScene(uint32_t sceneId) const;
        // The Play copies of sceneId's running game layers, as the Scene view draws them (in the
        // Engine's layer order: the persistent scene above the game's, the loading scene last)
        std::vector<SceneProject*> getRunningRuntimeLayerScenes(uint32_t sceneId);
        // The DontDestroyOnLoad scene of the session (Play id), NULL_PROJECT_SCENE without one
        uint32_t getPersistentPlaySceneId() const;
        bool isPersistentPlayScene(uint32_t sceneId) const;
        // SceneManager's persistent scene factory outside Play: refuses (DontDestroyOnLoad moves
        // nothing in edit mode); Play installs the session's (createPersistentRuntimeScene)
        static void refusePersistentScenes();
        // Once a frame: a Play copy no longer running, or its GameObjects destroyed, are
        // no longer selected
        void syncPlayRuntimeSelections();

        std::vector<SceneProject>& getScenes();
        const std::vector<SceneProject>& getScenes() const;
        // The scenes, then the prefab stages' scenes (Prefab Mode): for what applies to every
        // GameObject being edited (script refreshes, asset path changes, tools)
        std::vector<SceneProject*> getScenesAndPrefabStages();
        // Closes the holes destroyed entities left in the component arrays of every open scene,
        // prefab stage and loaded prefab (EntityRegistry::compactComponents): between editor
        // steps (MCP calls) and before a thread reads them
        void compactAllComponents();

        // Flushes compiled forked-shader caches and flags meshes that use a custom
        // shader for reload, so editing a shader source file updates the viewport.
        void invalidateCustomShaders();
        // Only the forks `which` names (their custom shader name): the hot reload of some shader
        // files keeps every other fork bound (S05 R11)
        void invalidateCustomShaders(const std::function<bool(const std::string& fork)>& which);

        SceneProject* getScene(uint32_t sceneId);
        const SceneProject* getScene(uint32_t sceneId) const;
        // the open or playing scene whose engine Scene this is, by address alone (a profiler
        // record's key may outlive its scene: it is never dereferenced); null when none
        SceneProject* findSceneProjectOfAddress(const void* scene);
        SceneProject* getSelectedScene();
        const SceneProject* getSelectedScene() const;

        std::vector<TabEntry>& getTabs();
        const std::vector<TabEntry>& getTabs() const;
        void addTab(TabType type, const std::string& filepath);
        void removeTab(TabType type, const std::string& filepath);
        bool hasTab(TabType type, const std::string& filepath) const;

        // Ids reach other developers through .scene files, startSceneId and
        // childScenes, so they are drawn at random rather than from a counter two
        // branches would advance to the same value
        uint32_t allocateSceneId() const;

        void setSelectedSceneId(uint32_t selectedScene);
        uint32_t getSelectedSceneId() const;

        void setSelectedSceneForProperties(uint32_t selectedScene);
        uint32_t getSelectedSceneForProperties() const;

        bool isTempProject() const;
        // The top-level folders of a project that hold no assets (S27 R31): hidden ones ('.'),
        // build, the Recorder's Recordings and EditorSettings (swatch and curve libraries). The
        // exports, the asset scans and the generated .gitignore follow it.
        static bool isNonAssetTopLevelDir(const std::string& name);
        // a folder no scan enters: hidden or build anywhere, the top-level ones above at the
        // project's top
        bool isNonAssetDir(const std::filesystem::path& dir) const;
        bool isEditorTempProject() const;
        bool isTempUnsavedProject() const;
        std::filesystem::path getProjectPath() const;
        std::filesystem::path getProjectInternalPath() const;
        // Where imported models (FBX converted to .glb) are kept, out of the assets and version control
        std::filesystem::path getImportPath() const;

        // Where Play mode sends the engine's data:// writes, created on demand, so a
        // playtest does not dirty the working tree
        std::filesystem::path getUserDataPath() const;

        // A scene listed in project.yaml that this checkout could not load. Kept so
        // saving does not remove a scene just because its file is absent here.
        void addUnresolvedScene(size_t listPosition, const std::filesystem::path& filepath);
        bool clearUnresolvedScene(const std::filesystem::path& filepath);
        const std::vector<std::pair<size_t, std::filesystem::path>>& getUnresolvedScenes() const;

        void setUnresolvedSceneStates(std::map<std::string, YAML::Node> states);
        const std::map<std::string, YAML::Node>& getUnresolvedSceneStates() const;

        fs::path getTerrainMapsDir() const;
        fs::path getThumbsDir() const;
        fs::path getThumbnailPath(const fs::path& originalPath) const;

        // What the running scene made for itself: listed while playing, destroyed by Stop,
        // and never part of the authored entities a file keeps
        std::vector<Entity> getPlayCreatedEntities(const SceneProject* sceneProject) const;

        // Every write to a scene's selection: the GameObjects in order, the active one last.
        // A User change outside a command is an undo step ("Select Player", R15) unless the
        // timeline has a redo tail or Record Selection in Undo is off; changes made while a
        // command runs belong to that command's step.
        void setSelection(uint32_t sceneId, const SelectionState& state, SelectionCause cause = SelectionCause::User);
        SelectionState getSelection(uint32_t sceneId) const;
        // Selection changes until the end are one undo step (a box select drag); otherwise the
        // changes of one frame are (nextSelectionFrame, called once per editor frame)
        void beginSelectionGesture();
        void endSelectionGesture();
        void nextSelectionFrame();
        // Editor Settings > Undo > Record Selection in Undo
        static bool recordSelectionInUndo;

        // The Project window's selected files the Inspector shows (texture import settings),
        // project-relative; selecting a GameObject clears them
        void setInspectedAssets(std::vector<std::filesystem::path> assets);
        const std::vector<std::filesystem::path>& getInspectedAssets() const;

        void replaceSelectedEntities(uint32_t sceneId, std::vector<Entity> selectedEntities);
        // A running scene and its Stop destroy entities the Hierarchy lets the user select
        void deselectDestroyedEntities(SceneProject* sceneProject);
        void setSelectedEntity(uint32_t sceneId, Entity selectedEntity);
        void addSelectedEntity(uint32_t sceneId, Entity selectedEntity);
        bool isSelectedEntity(uint32_t sceneId, Entity selectedEntity);
        void clearSelectedEntities(uint32_t sceneId);
        void clearAllSelections(uint32_t sceneId);
        std::vector<Entity> getSelectedEntities(uint32_t sceneId) const;
        bool hasSelectedEntities(uint32_t sceneId) const;

        bool hasSelectedSceneUnsavedChanges() const;
        bool hasLocalUnsavedChanges(uint32_t sceneId) const;
        bool hasSceneUnsavedChanges(uint32_t sceneId) const;
        bool hasUnsavedPrefabs(uint32_t sceneId) const;
        bool hasScenesUnsavedChanges() const;
        bool hasUnsavedPrefabs() const;

        // the declared properties of every script in the scene, from the saved files (one cache
        // for the pass when none is given)
        void updateAllScriptsProperties(uint32_t sceneId, ScriptPropertyCache* cache = nullptr, bool markModified = true);
        // Returns true when a script property definition changed. inMemoryContent: the code being
        // edited of the file at inMemoryPath. cache: shared by the calls of one pass. markModified
        // false: the lists only follow the script files (written with the next save, as a load does)
        // A value that held its property's old default takes the new one (logged: by the cache's
        // pass when one is given, else at once)
        bool updateScriptProperties(SceneProject* sceneProject, Entity entity, std::vector<ScriptEntry>& scripts, const std::string& inMemoryContent = "",
                                    const std::string& inMemoryPath = "", ScriptPropertyCache* cache = nullptr, bool markModified = true);
        // Every script of a registry (a prefab asset's) refreshed the same way; owner names it in the log
        bool updateRegistryScriptProperties(EntityRegistry* registry, const std::string& owner, ScriptPropertyCache* cache);
        // updateScriptProperties of the prefab assets loaded (their instances are made from them),
        // not an edit of the prefabs: true when one changed
        bool updatePrefabAssetScriptProperties(ScriptPropertyCache* cache);
        // Where a script entry's properties come from (absolute, normalised): the Lua file, or the
        // C++ header; empty when it names none
        std::filesystem::path scriptPropertyFile(const ScriptEntry& entry) const;
        // the C++ source of an entry (the Lua file of a Lua one), absolute and normalised
        std::filesystem::path scriptSourceFile(const ScriptEntry& entry) const;
        // entry reads its properties from, or runs, the file at `absolute`
        bool scriptEntryUsesFile(const ScriptEntry& entry, const std::filesystem::path& absolute) const;

        static std::vector<Entity> getTopLevelEntities(const EntityRegistry* registry, const std::vector<Entity>& orderedEntities);
        // Remaps every entity reference across a set of entities. References to a mapped
        // member are translated. By default references outside the map are cleared so raw
        // IDs cannot leak across a prefab boundary; recovery paths pass clearUnmapped=false
        // to preserve external references while repairing replacement IDs.
        static void remapEntityProperties(EntityRegistry* registry, const std::vector<Entity>& entities, const std::unordered_map<Entity, Entity>& entityMap, bool clearUnmapped = true);
        // Same rule as remapEntityProperties, scoped to one component. When `properties`
        // is non-empty only those are remapped; a request for an aggregate property (e.g.
        // "scripts") also covers the indexed references expanded from it.
        static void remapEntityPropertiesInComponent(EntityRegistry* registry, Entity entity, ComponentType componentType, const std::vector<std::string>& properties, const std::unordered_map<Entity, Entity>& entityMap);
        // Promotes to a per-instance override every member component holding an entity
        // reference that points outside the prefab (cross-scene, or a non-member local
        // entity). Such references cannot be shared, so overriding keeps and persists them.
        static void overrideExternalRefComponents(EntityRegistry* scene, PrefabInstance& instance);

        //=== Asset identity (S04, editor/project/ProjectAssets.cpp) ===

        AssetIndex& getAssetIndex();
        const AssetIndex& getAssetIndex() const;
        // S25 (editor/organisation, editor/search)
        AssetLabels& getAssetLabels();
        const AssetLabels& getAssetLabels() const;
        Organisation& getOrganisation();
        const Organisation& getOrganisation() const;
        // Brought up to date first (the database and the labels may have changed)
        AssetSearchIndex& getAssetSearchIndex();
        // The project's file list (findProjectFiles' walk, kept from the watcher's journal); null before a project opens
        ProjectFileList* getProjectFileList() const;
        // The Missing Assets lists, brought up to date with the database and the index
        MissingAssetTracker& getMissingAssets();
        // The roots reference hints are relative to (assets and Lua directories), project-relative
        AssetRoots getAssetRoots() const;
        std::string assetHintToProjectPath(const std::string& hint, AssetPathBase base) const;
        std::string projectPathToAssetHint(const std::string& projectRelative, AssetPathBase base) const;
        // A reference to the asset at a path (relative to base), with its GUID
        AssetRef makeAssetRef(const std::string& hint, AssetPathBase base) const;
        // Resolves every reference of a loaded scene, prefab stage or registry (S04 R10).
        // loading: references read from a file (a reference without a GUID is a legacy one);
        // otherwise references edited in memory (a path without a GUID is the file at the
        // path, a path-fallback binding takes the file's GUID, as it is about to be saved).
        // True when a path hint changed (the owner is then modified).
        bool resolveSceneAssetRefs(SceneProject& sceneProject, bool loading);
        // Before a file moves or goes: the references of the loaded documents that name an
        // asset only by path (assigned since the last save) get its GUID, so they follow it
        void bindLoadedAssetRefs();
        bool resolveRegistryAssetRefs(EntityRegistry* registry, bool loading);
        // A material about to be written to a .material file: its references that name an
        // asset only by path (a tool's or a paste's new values) get the asset's GUID, so the
        // file follows the asset when it moves (R13 rewrites no referrer)
        void bindMaterialAssetRefs(Material& material);
        // What resolve_asset answers: an asset by GUID or project-relative path, as the database has it. A miss
        // only looks at the disk again: a path the database has not seen (written a moment ago) is imported
        // alone, a GUID it does not know takes a refresh. A hit touches nothing.
        AssetResolution resolveAsset(const std::string& asset, const std::string& hint, AssetType expected);
        // A file on disk at `projectRelative` the database has not seen yet is imported now, alone; true when it was
        bool importUnseenAsset(const std::string& projectRelative);
        // The identity keys (guid, formerGuids) a scene, prefab or material file is written
        // with, put at the top of its root; returns the GUID (a new one for a new file)
        Guid prepareDocumentIdentity(YAML::Node& root, const std::filesystem::path& relativePath);
        // Writes a .material file with its identity (and registers it), through S03's material
        // save: a file that did not read completely is refused (RefusedDegraded, why in error)
        // unless the policy accepts the loss
        SaveResult writeMaterialFile(const std::filesystem::path& relativePath, const Material& material,
                                     DegradedSavePolicy policy = DegradedSavePolicy::Refuse, std::string* error = nullptr);
        // The text of a .material with its identity, for an undoable write of it
        std::string materialFileText(const std::filesystem::path& file, const Material& material);
        // The Inspector's scene for a .material's rows: getScene answers to its id, no scene list
        // holds it, so nothing else ever draws, saves or closes it
        void setMaterialAssetScene(SceneProject* sceneProject);
        // The edges of the loaded documents, unsaved edits included (the index overlay)
        void collectMemoryEdges(std::unordered_map<Guid, std::vector<DepEdge>>& edges);
        // The asset reference edges of one registry's GameObjects as it is now (edge.entity is the
        // registry's entity): the overlay's walk, which the Scene Check's missing_asset rule reuses
        void collectRegistryEdges(EntityRegistry* registry, const Guid& referrer, DepEdgeKind componentKind, std::vector<DepEdge>& out);
        // After assets moved: the path hints of the loaded documents follow their GUIDs
        void refreshAssetHints();
        // What a file operation (AssetOps) or the refresh found changed reaches the editor:
        // prefabs in memory, the dependency index, the loaded documents' hints
        void onAssetFilesChanged(const std::vector<AssetChange>& changes);
        // The files that arrived while the editor was closed (AssetDatabase::takeOpenChanges) get
        // what a file arriving with the project open gets (onAssetFilesChanged), a few per call
        // until `budgetMs` passes, after the load (not under its modal) and before anything else
        // runs on the main thread. False while some are left; waits while a scene plays.
        bool applyOpenAssetChanges(double budgetMs);
        size_t getOpenAssetChangesLeft() const;
        size_t getOpenAssetChangesTotal() const;
        // A scene file or a directory holding some moved: the scene list and the open tabs
        // follow (project.yaml is written); false when no scene was there
        bool moveSceneFileHints(const std::filesystem::path& oldPath, const std::filesystem::path& newPath);

        //=== Prefab part ===

        // Asset GUIDs (editor/project/PREFABS.md)
        AssetDatabase& getAssetDatabase();
        const AssetDatabase& getAssetDatabase() const;
        // The GUID of a prefab file: the database's, else the one an upgrade would give it
        std::string getPrefabGuid(const std::filesystem::path& filepath) const;
        // Where a prefab reference points now: by GUID (a GUID no file has is missing, even
        // when a file sits at the path), else, for a reference written before GUIDs, by the
        // GUID its path was upgraded to, else by the path. Empty when missing.
        // A file not in the database yet (made outside the editor a moment ago) is added.
        std::filesystem::path resolvePrefabPath(const std::string& guid, const std::filesystem::path& pathHint);
        // Resolves a PrefabComponent in place (path updated, a missing guid filled in);
        // false when missing. pathChanged reports a path the GUID moved.
        bool resolvePrefabReference(PrefabComponent& component, bool* pathChanged = nullptr);
        // Assets moved, copied, deleted or edited outside the editor (S04 refresh: moves keep
        // their GUIDs and record redirects, orphan metas are adopted). Called every frame: it
        // applies the walk the file watcher's last changes started (applyFileChanges), and
        // starts none of its own (no poll) but the one that writes the GUID into a new file that
        // kept still since (AssetDatabase::identitiesDue). `force` (Assets > Refresh, a tool answering from
        // the database) looks at the disk now. Does nothing while a scene plays.
        void refreshAssetDatabase(bool force = false);
        // Waits, `limit` at most, until every file the database chose a GUID for, or a scene a fresh id, kept
        // still for long enough and holds it (AssetDatabase::SETTLE_TIME). For the moments that hand the files on: the
        // end of a session, a commit. Returns those still being written; does not wait while a scene plays
        std::vector<std::string> settleAssetIdentities(std::chrono::milliseconds limit);
        // Every editor loop iteration: starts or applies the walk the watcher asked for
        void updateAssetScan() {
            refreshAssetDatabase(false);
            writeWaitingSceneIds();
        }
        // Files added, removed, renamed or edited on disk by another program (the file
        // watcher, S05 R14): the database looks at the disk again, on a Background job. False
        // while a scene plays (nothing applied: refreshAssetDatabase after Play).
        bool applyFileChanges(std::span<const FileChange> changes);
        // A prefab file or a directory holding some appeared (a copy, a deleted file put back
        // by an undo): they are registered, and Missing Prefab instances they resolve relinked
        void importPrefabFiles(const std::filesystem::path& path, bool copy = false, std::map<std::string, std::string>* copyGuids = nullptr);

        // ---- Animation clip references (animation clips spec 4.1, 9.R8/R26; ProjectPrefabPaths.cpp) ----
        // Where an Animation Player entry's .anim points now: by GUID (a GUID no file has keeps
        // its path: the Inspector shows it Missing, and undoing the delete relinks it), else by
        // its path (a file not in the database yet is added when `mayImport`). The path hint is
        // repaired (asset-relative) and a missing GUID filled in. Sub-clip entries
        // ("<model>#<clip>") are path-only. True when the entry changed.
        bool resolveClipReference(AnimationPlayerClip& entry, bool mayImport = true);
        // The same for any GUID-tracked asset reference held as (path hint, GUID): a Vertex
        // Animator's .vat. True when the hint or the GUID changed
        bool resolveAssetReference(std::string& path, std::string& guid, bool mayImport = true);
        // Every Animation Player entry and Vertex Animator animation of a registry (a scene, a
        // prefab asset, a play copy); true when one changed (they reload). `mayImport` false
        // reads the database only (the play startup worker)
        bool resolveRegistryClipRefs(EntityRegistry* registry, bool mayImport = true);
        // A file or directory moved through AssetOps (renamed, moved, a move undone): the open
        // clip documents (a clip's, a model's sub-clips), AnimationClipPool and the players learn
        // both paths. The database moved the clips' GUIDs and applyClipAssetChanges relinked the
        // references by them already.
        void remapClipFilePath(const std::filesystem::path& oldPath, const std::filesystem::path& newPath);
        // Every loaded prefab asset (clip users and reference walks)
        void forEachPrefabAsset(const std::function<void(const std::filesystem::path& path, Prefab& prefab)>& visit);

        // Missing Prefab instances (SceneProject::missingPrefabs)
        const MissingPrefabInstance* getMissingPrefab(uint32_t sceneId, Entity entity) const;
        bool isMissingPrefab(uint32_t sceneId, Entity entity) const;
        void setMissingPrefab(SceneProject* sceneProject, Entity root, const YAML::Node& data, const PrefabMemberIds* memberIds = nullptr);
        void clearMissingPrefab(uint32_t sceneId, Entity root);
        // Rebuilds the Missing Prefab instances whose asset resolves again; returns how many
        size_t relinkMissingPrefabs();

        // ---- Replace Prefab, previews, usage (ProjectPrefabReplace.cpp, PREFABS.md 12-14) ----
        // An instance root Replace Prefab can swap: an outermost or added instance root, or a
        // Missing Prefab root not nested in a live instance (a nested one belongs to its
        // prefab), while nothing plays
        bool canReplacePrefab(uint32_t sceneId, Entity entity) const;
        // The root node (Stream::encodeEntity) and member ids an instance root is rebuilt from
        bool capturePrefabInstanceState(uint32_t sceneId, Entity root, YAML::Node& node, PrefabMemberIds& memberIds);
        // The node making the captured instance an instance of newPath: its PrefabComponent
        // swapped, its overrides, removed and added GameObjects and member ids carried over to
        // the new prefab's GameObjects by settings.match, the rest dropped (in the report)
        bool buildReplacedPrefabNode(uint32_t sceneId, Entity root, const YAML::Node& node, const PrefabMemberIds& memberIds,
            const std::filesystem::path& newPath, const PrefabReplaceSettings& settings,
            YAML::Node& outNode, PrefabMemberIds& outMemberIds, PrefabReplaceReport* report = nullptr);
        // Makes the root (a live or Missing instance root) what the node says: its name, state
        // and components, then the instance of the node's prefab with the node's data, the
        // members taking memberIds (ReplacePrefabCmd, both ways)
        bool rebuildPrefabInstance(uint32_t sceneId, Entity root, const YAML::Node& node, const PrefabMemberIds& memberIds);
        // An instance of the prefab built in `scene`, a scene of its own outside the project
        // (thumbnails): returns its root, NULL_ENTITY when it cannot be made. Nothing of it is
        // tracked afterwards.
        Entity instantiatePrefabPreview(Scene* scene, const std::filesystem::path& filepath);
        // The prefab files an instance of the prefab depends on (itself, the nested ones)
        std::vector<std::filesystem::path> getPrefabDependencies(const std::filesystem::path& filepath);
        // Usage of every prefab, by GUID (by "path:<path>" for one without): loaded scenes
        // from their instances, closed ones from their file, and the prefab files nesting it
        std::map<std::string, PrefabUsage> collectPrefabUsage();
        // A raycast in the Scene view of sceneId leaving some GameObjects out (a dragged preview)
        Entity findObjectByRayIgnoring(uint32_t sceneId, float x, float y, const std::unordered_set<Entity>& ignored);
        // The scene's prefab list (SceneProject::prefabs) made again from its instances and
        // Missing Prefabs, after a change made outside the import paths
        void refreshScenePrefabList(uint32_t sceneId);

        // guid: the asset GUID to give the new file (a redo), empty for a new one. registryIds:
        // the registry id each scene GameObject of the node takes (overwritePrefab), else new ones;
        // nextEntity: the lowest id the prefab may hand out next
        bool createPrefab(uint32_t sceneId, fs::path filepath, YAML::Node entityNode, const std::string& guid = std::string(),
            const std::unordered_map<Entity, Entity>* registryIds = nullptr, Entity nextEntity = NULL_ENTITY);
        // Unity's SaveAsPrefabAsset over an existing prefab (create_prefab overwrite): the file
        // takes the GameObject's content and keeps its GUID. A GameObject at the same name path
        // from the root as one of the old content keeps that one's registry id, so the instances'
        // overrides on it stay. The GameObject becomes an instance root, as createPrefab makes
        // it, and every open instance is re-imported. The root must not be part of an instance.
        // knownIds: scene GameObject -> registry id it keeps whatever its name (the members of an
        // instance of this prefab, taken before its unpack)
        bool overwritePrefab(uint32_t sceneId, const std::filesystem::path& filepath, YAML::Node entityNode,
            const std::unordered_map<Entity, Entity>& knownIds = {});
        bool removePrefab(const std::filesystem::path& filepath);

        const std::vector<std::filesystem::path>& getStandalonePrefabs() const;
        void setStandalonePrefabs(std::vector<std::filesystem::path> prefabPaths);
        bool isStandalonePrefab(const std::filesystem::path& filepath) const;
        std::vector<std::filesystem::path> findPrefabFiles() const;

        // Refused (RefusedDegraded, nothing written) while the prefab's load report has dropped
        // issues, unless policy is SaveAnyway. A prefab with unsaved changes whose file another program
        // changed is not written either (Failed): the user chooses, the Scene view's bar
        SaveResult savePrefabToDisk(const std::filesystem::path& filepath, DegradedSavePolicy policy = DegradedSavePolicy::Refuse);
        // Whether a loaded prefab's file holds other bytes than this session read or wrote, or none
        bool prefabFileDiffers(const std::filesystem::path& filepath) const;
        // The same, but for what a save keeps (isFileAsRead)
        bool prefabFileReplaced(const std::filesystem::path& filepath) const;
        // Such a prefab read again, its instances with it: false when it still is not its file's (the
        // file cannot be read, or a scene using the prefab is being saved and cannot follow)
        bool readPrefabIfChanged(const std::filesystem::path& filepath);
        // The file of a prefab was written outside it: a loaded one is read again, or, with unsaved changes,
        // the Scene view's bar asks. While a scene plays, once it stops
        void followPrefabFile(const std::filesystem::path& filepath);
        // The prefabs with unsaved changes whose file another program changed: not saved until
        // reloadPrefabFile (their changes go) or keepPrefabFile (the next save writes over the file)
        const std::set<std::filesystem::path>& getReplacedPrefabs() const;
        std::vector<std::filesystem::path> getReplacedPrefabs(uint32_t sceneId) const;
        bool reloadPrefabFile(const std::filesystem::path& filepath);
        void keepPrefabFile(const std::filesystem::path& filepath);
        // The next save of the scene writes over its file as it is now, whoever wrote it
        void keepSceneFile(uint32_t sceneId);
        // The scene's file is what this session read or wrote last (isFileAsRead)
        bool isSceneFileAsRead(const SceneProject& sceneProject) const;
        // Once a frame: one whose changes were undone follows its file again
        void updateReplacedPrefabs();
        // How many saves left such a file alone (an MCP call reports its own)
        uint64_t getRefusedPrefabFileSaves() const;
        // The same for open scenes and prefab stages (HotReloadService::hasExternalChange)
        uint64_t getRefusedChangedSaves() const;
        // The prefabs a save of the scene writes: with changes, or read in an older format
        std::vector<std::filesystem::path> prefabsSavedWith(uint32_t sceneId) const;
        // While an API call (an MCP tool) edits prefab assets: the policy of the saves it
        // causes, and the assets the gate refused to write (endPrefabSaveScope returns them)
        void beginPrefabSaveScope(DegradedSavePolicy policy);
        std::vector<std::filesystem::path> endPrefabSaveScope();

        Prefab* getPrefab(const std::filesystem::path& filepath);
        const Prefab* getPrefab(const std::filesystem::path& filepath) const;
        std::map<std::filesystem::path, const Prefab*> getPrefabs(uint32_t sceneId) const;
        std::filesystem::path findPrefabPathFor(uint32_t sceneId, Entity entity) const;
        // Bulk lookup for UI passes that inspect every entity in a scene.
        std::unordered_map<Entity, std::filesystem::path> getPrefabPathsForScene(uint32_t sceneId) const;

        YAML::Node encodePrefabNode(const std::filesystem::path& filepath) const;

        // Makes rootEntity an instance of the prefab: the prefab's root GameObject applied to
        // it, its other GameObjects created below it. Values come in layers: the prefab, then
        // assetLayers (what the prefabs holding this instance as a nested one override of it,
        // innermost first), then instanceData (the scene's own overrides, the only ones the
        // instance records; also its removed and added GameObjects and member ids). The
        // root's PrefabComponent, when it has one, says which prefab (by GUID) over filepath;
        // a prefab that cannot be found or read makes the root a Missing Prefab instance
        // holding the given instance data, and nothing is imported. preferredIds: local ids
        // for the members (of this instance and the nested ones), taken where free, over the
        // data's own. See editor/project/PREFABS.md.
        std::vector<Entity> importPrefab(SceneProject* sceneProject, std::vector<Entity>* entities, const std::filesystem::path& filepath, Entity rootEntity, bool needSaveScene = true, const PrefabInstanceData* instanceData = nullptr, std::unordered_map<Entity, Entity>* entityRemap = nullptr, const PrefabMemberIds* preferredIds = nullptr, const std::vector<PrefabInstanceData*>& assetLayers = {});
        // The prefab asset, read from its file when not loaded yet (nullptr when it cannot be)
        Prefab* loadPrefabAsset(const std::filesystem::path& filepath);
        // The path of the prefab asset a path names: one file has one asset, whichever link or hard
        // link it is reached by (the path as it is when no asset is known at it)
        std::filesystem::path getPrefabAssetPath(const std::filesystem::path& filepath) const;
        // reconcileTracked false leaves dropping the destroyed entities from the scene's
        // tracked list to the caller (one pass after unimporting many instances); keepRoot
        // leaves the root entity in the scene (a Missing Prefab conversion)
        bool unimportPrefab(uint32_t sceneId, const std::filesystem::path& filepath, Entity rootEntity, const std::vector<Entity>& memberEntities,
                            bool reconcileTracked = true, bool keepRoot = false);

        // target: the prefab to add it to, the one whose GameObject `parent` is when empty; a
        // prefab holding that instance (one of getPrefabApplyTargets(parent)) gets it as a
        // GameObject it adds to that nested instance (PREFABS.md 17)
        bool addEntityToPrefab(uint32_t sceneId, Entity entity, Entity parent, bool createItself = true, const std::filesystem::path& target = {});
        bool addEntityToOuterPrefab(uint32_t sceneId, Entity entity, Entity parent, const std::filesystem::path& target);
        bool addEntityToPrefab(uint32_t sceneId, const NodeRecovery& recoveryData, Entity parent,
            bool createItself = true, std::unordered_map<Entity, Entity>* entityRemap = nullptr,
            std::vector<Entity>* restoredEntities = nullptr);
        NodeRecovery removeEntityFromPrefab(uint32_t sceneId, Entity entity, bool destroyItself = true);

        bool isEntityInPrefab(uint32_t sceneId, Entity entity) const;

        // ---- Unity's instance edits (editor/project/PREFABS.md, "Editing instances") ----
        // An edit on a GameObject of a prefab instance (its root included) is an override of
        // that instance only; the prefab asset changes through Apply or Prefab Mode. The
        // record* calls below come after the edit (the GameObject has the new value), and
        // return false when it is not an instance's GameObject or the edit is no override
        // (an instance root's default overrides, a component the instance added, Prefab Mode).
        // Commands keep the overrides from before the edit for their undo
        // (getPrefabEditOverrides / setPrefabEditOverrides, command/PrefabEditUndo.h).

        // True when `entity` is a GameObject of a prefab asset being
        // edited in Prefab Mode, whose edits are asset edits, not instance overrides
        bool isEditingPrefabAsset(uint32_t sceneId, Entity entity) const;
        // Property edits ({} or "*": the whole component)
        bool recordPrefabEdit(uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties);
        // A component rewritten whole (reset, pasted values): the properties that now differ
        // from `before` (Stream components YAML holding that component) are recorded
        bool recordPrefabComponentEdit(uint32_t sceneId, Entity entity, ComponentType type, const YAML::Node& before);
        // Name, active, tag or layer (PrefabObjectOverrides::State bits)
        bool recordPrefabStateEdit(uint32_t sceneId, Entity entity, uint8_t stateBits);
        // A component added to / removed from the GameObject (already done in the scene):
        // an added component override, or a removed one (removing an added one only drops it)
        bool recordPrefabComponentAdded(uint32_t sceneId, Entity entity, ComponentType type);
        bool recordPrefabComponentRemoved(uint32_t sceneId, Entity entity, ComponentType type);
        // The overrides of a GameObject at its owning level, for undo; false when it is not a
        // GameObject of an instance
        bool getPrefabEditOverrides(uint32_t sceneId, Entity entity, PrefabObjectOverrides& overrides) const;
        void setPrefabEditOverrides(uint32_t sceneId, Entity entity, const PrefabObjectOverrides& overrides);
        // Apply writes prefab assets, which Play mode must leave alone (Unity's Overrides
        // are not applied while playing either)
        bool canApplyPrefabOverrides(std::string* reason = nullptr) const;
        // Whether an override (a component's properties, "*"/{} the whole; ComponentType
        // PrefabComponent with stateBits for state) can go to `target` (empty: the owning
        // prefab), with why not
        bool canApplyPrefabOverride(uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties,
            const std::filesystem::path& target = {}, std::string* reason = nullptr) const;
        // Every override of the instance rooted at instanceRoot and of the instances nested in
        // it, GameObject by GameObject in hierarchy order (the Overrides dropdown)
        std::vector<PrefabOverrideEntry> getPrefabOverrideEntries(uint32_t sceneId, Entity instanceRoot) const;
        // Play mode: the instances' bookkeeping (overrides, members, removals, Missing Prefab
        // records) of a scene played in place, captured with the play snapshot and put back
        // at Stop with it, so nothing done while playing outlives Play
        PlayPrefabState capturePlayPrefabState(const SceneProject* sceneProject) const;
        void restorePlayPrefabState(SceneProject* sceneProject);
        // Stop's restore of a scene played in place: its snapshot (entities, components,
        // prefab bookkeeping) back, what Play created destroyed; false without a snapshot
        bool restorePlaySnapshot(SceneProject* sceneProject);

        // `unloaded`: takes the prefabs no scene uses any more, for the caller to free (many take a while)
        void cleanupPrefabsForScene(uint32_t sceneId, std::vector<std::map<std::filesystem::path, Prefab>::node_type>* unloaded = nullptr);

        // Root of the outermost prefab instance holding each entity (a nested instance root
        // resolves to the instance above it), NULL_ENTITY outside any instance. The result
        // is aligned with `entities`; the scene's instances are indexed once for all of them.
        std::vector<Entity> getOutermostPrefabRoots(uint32_t sceneId, const std::vector<Entity>& entities) const;
        // Unity's Unpack Prefab: the instances rooted at `roots` become plain GameObjects that
        // keep their current values, overrides included, and their entity IDs. Nested prefab
        // instances stay instances unless `completely`, which unpacks every instance below too.
        // Returns what repackPrefabInstances needs to undo it, in unpack order.
        std::vector<PrefabUnpackRecord> unpackPrefabInstances(uint32_t sceneId, const std::vector<Entity>& roots, bool completely);
        void repackPrefabInstances(uint32_t sceneId, std::vector<PrefabUnpackRecord> records);

        // Unity's removed GameObject overrides. removePrefabBranch takes a Prefab GameObject
        // (a member, a nested instance root included) and everything below it out of its
        // instance only, recording the removal when asked; restorePrefabBranch undoes it with
        // the same ids where they are free (the replacements go to entityRemap; without one,
        // the scene's references are repaired here).
        PrefabBranchRecovery removePrefabBranch(uint32_t sceneId, Entity entity, bool recordRemoval);
        bool restorePrefabBranch(uint32_t sceneId, const PrefabBranchRecovery& recovery,
            std::unordered_map<Entity, Entity>* entityRemap = nullptr, std::vector<Entity>* restoredEntities = nullptr);
        // The removed GameObjects of the instance rooted at instanceRoot and of the instances
        // nested in it, in prefab order
        std::vector<PrefabRemovalInfo> getPrefabRemovals(uint32_t sceneId, Entity instanceRoot) const;
        // The GameObjects added below the Prefab GameObjects of that instance and the ones
        // nested in it (top ones only, with their parent), in hierarchy order
        std::vector<std::pair<Entity, Entity>> getPrefabAddedGameObjects(uint32_t sceneId, Entity instanceRoot) const;
        // Revert: the removed GameObject comes back with the Prefab's current values, in its
        // Prefab place, taking back the ids it had where they are free
        bool revertPrefabRemoval(uint32_t sceneId, const std::filesystem::path& path, Entity instanceRoot, Entity registryEntity, PrefabRemovalRevert& revert);
        void undoRevertPrefabRemoval(uint32_t sceneId, const std::filesystem::path& path, Entity instanceRoot, Entity registryEntity, const PrefabRemovalRevert& revert);
        // Apply: the GameObject is deleted from the Prefab asset, so from all its instances
        bool applyPrefabRemoval(uint32_t sceneId, const std::filesystem::path& path, Entity instanceRoot, Entity registryEntity, PrefabRemovalApply& apply);
        // Apply as Override in `target` (a prefab holding that instance: a variant of its
        // prefab, or one it is nested in, see getPrefabApplyTargets): the GameObject stays out
        // of the instances through that prefab's data (undo: PrefabUndoState)
        bool applyPrefabRemovalTo(uint32_t sceneId, const std::filesystem::path& path, Entity instanceRoot, Entity registryEntity,
            const std::filesystem::path& target);
        void undoApplyPrefabRemoval(uint32_t sceneId, const std::filesystem::path& path, Entity instanceRoot, Entity registryEntity, PrefabRemovalApply& apply);

        // ---- Override model v2 (editor/project/PREFABS.md, "Overrides" and "APIs") ----

        // The level owning a GameObject's overrides (see PrefabObjectRef); false outside
        // any instance
        bool findPrefabObject(uint32_t sceneId, Entity entity, PrefabObjectRef& ref);
        bool findPrefabObject(uint32_t sceneId, Entity entity, PrefabObjectRef& ref) const;
        // Unity's default overrides of an instance root: its name, Transform position and
        // rotation, and RectTransform placement. Per instance always, never listed, never
        // applied, and what an instance root of an older file keeps of its own.
        static bool isPrefabRootDefaultOverride(ComponentType type, const std::string& property);
        // An outermost or nested instance root
        bool isPrefabInstanceRoot(uint32_t sceneId, Entity entity) const;

        // Queries (the owning level's overrides)
        bool isComponentOverridden(uint32_t sceneId, Entity entity, ComponentType type) const;
        // The overridden property names of a component ("*" for the whole of it)
        std::set<std::string> getOverriddenProperties(uint32_t sceneId, Entity entity, ComponentType type) const;
        PrefabObjectOverrides getPrefabObjectOverrides(uint32_t sceneId, Entity entity) const;
        // The value the GameObject's property (or whole component) would have without its
        // owning instance's own override: the prefab's, with what the prefabs holding the
        // instance override of it. False when the prefab GameObject has no such component.
        bool getPrefabSourceValue(uint32_t sceneId, Entity entity, ComponentType type, const std::string& property, PrefabSourceValue& value);
        YAML::Node getPrefabSourceComponent(uint32_t sceneId, Entity entity, ComponentType type);
        // The same for the GameObject's name, active state, tag and layer
        bool getPrefabSourceState(uint32_t sceneId, Entity entity, std::string& name, bool& active, std::string& tag, int& layer);
        // The prefabs an override of the GameObject can be applied to: the one owning it
        // first, then each prefab holding that instance as a nested one, outwards
        std::vector<std::filesystem::path> getPrefabApplyTargets(uint32_t sceneId, Entity entity) const;

        // Primitives on the owning level, without undo (PrefabOverrideCmd wraps them).
        // record*: the bookkeeping only (the value is the GameObject's already);
        // revert*: the GameObject takes the source value back and the override goes;
        // apply*: the value goes into a prefab (target: one of getPrefabApplyTargets, empty
        // for the owning one) and the override goes; every instance follows.
        bool recordPropertyOverride(uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties);
        bool clearPropertyOverride(uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties);
        bool revertPropertyOverride(uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties);
        bool applyPropertyOverride(uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties, const std::filesystem::path& target = {});
        bool recordStateOverride(uint32_t sceneId, Entity entity, uint8_t stateBits);
        bool revertStateOverride(uint32_t sceneId, Entity entity, uint8_t stateBits);
        bool applyStateOverride(uint32_t sceneId, Entity entity, uint8_t stateBits, const std::filesystem::path& target = {});
        // An added component: recorded (the GameObject has it), reverted (removed), applied
        // (added to the prefab GameObject)
        bool recordAddedComponent(uint32_t sceneId, Entity entity, ComponentType type);
        bool revertAddedComponent(uint32_t sceneId, Entity entity, ComponentType type);
        bool applyAddedComponent(uint32_t sceneId, Entity entity, ComponentType type, const std::filesystem::path& target = {});
        // A removed component: recorded (the GameObject lost it), reverted (it comes back
        // with the source values), applied (removed from the prefab GameObject)
        bool recordRemovedComponent(uint32_t sceneId, Entity entity, ComponentType type);
        bool revertRemovedComponent(uint32_t sceneId, Entity entity, ComponentType type);
        bool applyRemovedComponent(uint32_t sceneId, Entity entity, ComponentType type, const std::filesystem::path& target = {});

        // Re-imports every open instance of a prefab (top-level and nested, in every loaded
        // scene) from its current registry, or from its file first (reloadFromDisk): each
        // keeps its overrides, member ids, added and removed GameObjects; the selection and
        // the undo history stay valid. For Prefab Mode saves, variants and external edits.
        void refreshPrefabInstances(const std::filesystem::path& filepath, bool reloadFromDisk = false);
        // Rebuilds an outermost instance from a root node (Stream's encoding of it, the
        // current one when null): the members, nested instances and added GameObjects take
        // their ids back
        bool reimportPrefabInstance(SceneProject* sceneProject, Entity root, const YAML::Node& rootNode);
        // The outermost instance roots, per loaded scene, holding an instance of `filepath`
        // at any depth (itself included)
        std::vector<std::pair<uint32_t, Entity>> findOutermostInstancesOf(const std::filesystem::path& filepath) const;
        // Undo support: what an override operation on `entity` (and, for an apply, on the
        // prefab `target`) changes, captured before it and put back by restore
        PrefabUndoState capturePrefabUndoState(uint32_t sceneId, Entity entity, const std::vector<std::filesystem::path>& targets = {});
        void restorePrefabUndoState(const PrefabUndoState& state);

        // Internals of the override model shared by the prefab translation units
        // The asset-level data of the instance nested at registryRoot of `prefab` (made, and
        // converted when read from an older file)
        PrefabInstanceData* nestedAssetLayerFor(Prefab& prefab, const std::filesystem::path& prefabPath, Entity registryRoot);
        // The asset layers (importPrefab's assetLayers) of the instance rooted at
        // instanceRoot: what the prefabs holding it as a nested one override of it, innermost
        // first; empty for a top-level instance
        std::vector<PrefabInstanceData*> getPrefabAssetLayers(uint32_t sceneId, Entity instanceRoot, const std::filesystem::path& level = {});
        // The prefabs a GameObject roots instances of, outermost first (a variant instance's
        // root: the variant, its base, ...; empty when it roots none)
        std::vector<std::filesystem::path> getInstanceRootLevels(uint32_t sceneId, Entity entity) const;
        // The value of a component of the root GameObject of `path` as an instance rooted at
        // localRoot has it from its prefab: a variant's from its base (down the chain) with
        // what it overrides of it, references in local ids
        bool buildRootSource(SceneProject* sceneProject, Entity localRoot, const std::filesystem::path& path, ComponentType type,
            prefabinternal::ScratchEntity& out, size_t depth = 0);
        // The prefab's value of a component of the GameObject (with the layers of the
        // prefabs holding its instance), references in the instance's local ids
        bool buildPrefabSource(uint32_t sceneId, Entity entity, ComponentType type, prefabinternal::ScratchEntity& scratch, PrefabObjectRef* ref = nullptr);
        // The data `target` (a prefab holding ref's instance as a nested one) keeps for that
        // instance, made where missing
        PrefabInstanceData* applyTargetLayer(uint32_t sceneId, const PrefabObjectRef& ref, const std::filesystem::path& target, Prefab** targetPrefab);
        // A change to a nested root of `prefab` is this prefab's override of the nested
        // prefab's root: recorded in its asset-level data, or it is lost on the next import
        void recordNestedRootAssetOverride(Prefab& prefab, const std::filesystem::path& prefabPath, Entity registryEntity, ComponentType type,
            const std::vector<std::string>& properties);
        // The same for its state (active, tag, layer) and a component removed from it
        void recordNestedRootAssetState(Prefab& prefab, const std::filesystem::path& prefabPath, Entity registryEntity, uint8_t stateBits);
        void recordNestedRootAssetRemoval(Prefab& prefab, const std::filesystem::path& prefabPath, Entity registryEntity, ComponentType type);
        // Whether the root of `path` has the component as its instances have it (a variant's:
        // its base's root with what the variant adds and removes)
        bool buildRootHas(const std::filesystem::path& path, ComponentType type, size_t depth = 0);
        // An override applied to `target`: what the prefabs between it and the instance (the
        // later apply targets: variants over it, prefabs holding it) override of the same
        // property (or state bits) goes from them, so the applied value is what shows (Unity)
        void clearIntermediateOverrides(uint32_t sceneId, const PrefabObjectRef& ref, const std::filesystem::path& target,
            ComponentType type, const std::vector<std::string>& properties, uint8_t stateBits);
        // Apply to the prefab of a nested instance root (`target`, which the owning level, the
        // instance holding that root, sees only as its asset): the values go onto that
        // prefab's root GameObject
        bool isNestedRootApplyTarget(uint32_t sceneId, const PrefabObjectRef& ref, const std::filesystem::path& target) const;
        // Prefab instances (local root, registry entity in `prefab`) that became nested ones
        // of `prefab`, whose instance is rooted at holderRoot: the GameObjects added to them
        // in the scene (at any depth) become the prefab's (added GameObjects of those nested
        // instances, PREFABS.md 17), what their scene data overrides becomes the prefab's
        // asset-level data for them (references in the prefab's ids; what refers outside
        // stays overridden in the scene), out of the scene's
        void moveNestedInstancesToAsset(Prefab& prefab, const std::filesystem::path& prefabPath, SceneProject* sceneProject, Entity holderRoot,
            const std::vector<PrefabEntityMember>& nestedRoots);
        // Components of the instance's GameObjects referring outside it (and the instances
        // nested in it) become whole-component overrides: the prefab cannot hold them
        void overrideOutsideReferences(uint32_t sceneId, Entity instanceRoot, const std::filesystem::path& level = {},
            const std::unordered_set<Entity>* only = nullptr);

        // ---- Nested prefabs in assets, stripped objects (editor/project/PREFABS.md 17) ----

        // A reference held by the prefab of the instance rooted at instanceRoot to the scene
        // GameObject localTarget, in that prefab's ids: the registry entity of a GameObject of
        // the instance (its root included), the stripped id (made when the prefab has none
        // yet: the prefab is then modified) of a GameObject of an instance nested in it at
        // any depth, NULL_ENTITY for anything else (outside: a prefab cannot hold it)
        // (`level`: which instance at that root, for the levels of a variant instance, PREFABS.md
        // 18; empty: the outermost, the one the root's PrefabComponent names)
        Entity makePrefabReference(uint32_t sceneId, Entity instanceRoot, Entity localTarget, const std::filesystem::path& level = {});
        // The references of a component of `registry` (the scene, a prefab registry holding a
        // copy, or a scratch one), local ids of the scene, made the ids of the prefab of the
        // instance rooted at instanceRoot (makePrefabReference), in place. `properties`
        // limits it (empty: all). False when one pointed outside the instance (it is None
        // now). Unchanged ids where `registry` already holds the prefab's are not expected.
        bool remapReferencesToPrefab(uint32_t sceneId, Entity instanceRoot, EntityRegistry* registry, Entity entity, ComponentType type,
            const std::vector<std::string>& properties = {}, const std::filesystem::path& level = {});
        // A component of a scene GameObject as the prefab of the instance rooted at
        // instanceRoot stores it (references in its ids); `outside` reports a reference it
        // could not hold (None in the result)
        YAML::Node encodeComponentForPrefab(uint32_t sceneId, Entity instanceRoot, Entity entity, ComponentType type, bool* outside = nullptr,
            const std::filesystem::path& level = {});
        // Whether a component of a scene GameObject refers to something outside the instance
        // rooted at instanceRoot and the instances nested in it (what no prefab can hold); only
        // in the properties named when some are (a script property by either name, PREFABS.md 7)
        bool componentReferencesOutside(uint32_t sceneId, Entity instanceRoot, Entity entity, ComponentType type,
            const std::filesystem::path& level = {}, const std::vector<std::string>& properties = {});
        // The root of the instance of `target` holding (at any depth) the instance rooted at
        // instanceRoot (itself when it is one of `target`), NULL_ENTITY when none. The
        // variants an instance is the base of hold it too, at the same root.
        Entity findHolderInstanceRoot(uint32_t sceneId, Entity instanceRoot, const std::filesystem::path& target,
            const std::filesystem::path& level = {});
        // Registry entity (and stripped id) -> local entity of the instance rooted at
        // instanceRoot (of `level`, the outermost when empty: see findInstanceAt)
        std::unordered_map<Entity, Entity> getPrefabReferenceMap(uint32_t sceneId, Entity instanceRoot, const std::filesystem::path& level = {});
        // The instance whose root is `root` (of the prefab its PrefabComponent names: for an
        // instance of a variant the outermost level, see findInstanceAt)
        PrefabInstance* findInstanceRootedAt(SceneProject* sceneProject, Entity root, std::filesystem::path* path = nullptr);

        // ---- Prefab Variants (editor/project/ProjectPrefabVariant.cpp, PREFABS.md 19) ----

        // The instance of `path` rooted at `root` (any level of a variant instance's root);
        // the outermost (findInstanceRootedAt) for an empty path
        PrefabInstance* findInstanceAt(SceneProject* sceneProject, Entity root, const std::filesystem::path& path,
            std::filesystem::path* resolved = nullptr);
        const PrefabInstance* findInstanceAt(const SceneProject* sceneProject, Entity root, const std::filesystem::path& path,
            std::filesystem::path* resolved = nullptr) const;
        // Every level rooted at `root`, outermost first (one for an original prefab)
        std::vector<PrefabInstanceLevel> getInstanceLevels(SceneProject* sceneProject, Entity root);
        // The one that keeps the place of a GameObject added below one its prefab does not have now
        // (PrefabInstance::unusedParents), while it is below that instance's root; no instance when none does
        PrefabInstanceLevel findUnusedParentLevel(SceneProject* sceneProject, Entity entity);
        // The instances nested in an instance of `path`: its variant base level first, then
        // its members that are nested roots (a Missing one without instance)
        std::vector<NestedInstanceLevel> getNestedInstanceLevels(SceneProject* sceneProject, const std::filesystem::path& path,
            const PrefabInstance& instance);
        std::vector<NestedInstanceLevel> getNestedInstanceLevels(const SceneProject* sceneProject, const std::filesystem::path& path,
            const PrefabInstance& instance) const;
        // The next level outwards of the instance of `path` rooted at `root`; false for an
        // outermost instance
        bool findPrefabHolder(SceneProject* sceneProject, Entity root, const std::filesystem::path& path, PrefabHolderLink& link);
        // The prefab the instance rooted at a registry entity of `holder` instantiates (a
        // nested root, or the root of a variant: its base), by its PrefabComponent
        std::filesystem::path instancePathAt(const Prefab& holder, Entity registryEntity) const;
        // The base of a variant (resolved, read when not loaded), empty for an original
        // prefab or a base that cannot be found
        std::filesystem::path getVariantBasePath(const Prefab& prefab);
        std::filesystem::path getPrefabBasePath(const std::filesystem::path& filepath);
        bool isPrefabVariant(const std::filesystem::path& filepath);
        // The variant and its bases, the variant first; stops at a base that cannot be found
        // or would make a cycle (cycle set then)
        std::vector<std::filesystem::path> getPrefabVariantChain(const std::filesystem::path& filepath, bool* broken = nullptr);
        // Cheap and cached for the UI (Project window, Hierarchy rows, Prefabs dialog): the
        // base's path of a .prefab file as its file says (empty for an original), read again
        // when the file changes; no asset is loaded
        std::filesystem::path getPrefabFileBase(const std::filesystem::path& filepath);
        // The prefab files whose base is `filepath` (direct variants), from the files
        std::vector<std::filesystem::path> findPrefabVariantsOf(const std::filesystem::path& filepath);
        // The key PrefabMemberIds uses for the base levels of a variant root: depth 0 is the
        // root itself, depth n its n-th base
        static Entity prefabLevelKey(Entity root, size_t depth);
        // Unity's Create Prefab Variant: the instance rooted at `root` (an outermost instance
        // root, or an added one) becomes an instance of a new variant of its prefab saved at
        // `filepath`; its overrides, the GameObjects added to it and the references into it
        // become the variant's (as Create Prefab does for nested instances). guid: a redo's.
        bool createPrefabVariant(uint32_t sceneId, const std::filesystem::path& filepath, Entity root, const std::string& guid = std::string());
        // Undo of createPrefabVariant: the instance is one of its base again, with what it had
        bool removePrefabVariantInstance(uint32_t sceneId, const std::filesystem::path& filepath, Entity root, const YAML::Node& rootNode);
        // Project window, Create > Prefab Variant: a new variant asset of `base` (no instance)
        bool createPrefabVariantAsset(const std::filesystem::path& base, const std::filesystem::path& filepath, const std::string& guid = std::string());
        // Whether an instance root can be made a variant (an outermost or added live instance root)
        bool canCreatePrefabVariant(uint32_t sceneId, Entity root, std::string* reason = nullptr) const;
        // The scene GameObject a stripped object's way down names, from the holding
        // instance's registry-to-local map (holder: the prefab holding the stripped object,
        // whose registry says which prefab each step is in)
        Entity resolveStrippedObject(SceneProject* sceneProject, const std::unordered_map<Entity, Entity>& registryToLocal, const std::vector<Entity>& source,
            const Prefab* holder = nullptr);
        void addStrippedToMap(SceneProject* sceneProject, const Prefab& prefab, std::unordered_map<Entity, Entity>& registryToLocal);
        // The local root of the instance nested in `instance` a nested data entry is for
        Entity findNestedLocalRoot(SceneProject* sceneProject, const Prefab& prefab, const PrefabInstance& instance, const PrefabInstanceData& entry);
        // Import internals: a holding prefab's data for the instance rooted at nestedRoot
        // (values in the holder's ids, made local by holderMap; the root's from the holder's own
        // GameObject for it, holderRoot, when given), and the scene's data and added GameObjects
        // for an instance tree
        // (level: the prefab of the instance at that root, for a variant's base levels)
        struct HolderRoot;
        void applyHolderData(SceneProject* sceneProject, Entity nestedRoot, const PrefabInstanceData& data, const std::unordered_map<Entity, Entity>& holderMap,
            const HolderRoot* holderRoot, bool skipRoot, size_t depth = 0, const std::filesystem::path& level = {});
        void applySceneData(SceneProject* sceneProject, Entity instanceRoot, const PrefabInstanceData& data, size_t depth = 0,
            const std::filesystem::path& level = {});
        // Whether an instance keeps the id for a GameObject its prefab does not have now (PrefabInstance::unused)
        bool isKeptMemberId(const SceneProject& sceneProject, Entity id) const;
        void decodeSceneAddedGameObjects(SceneProject* sceneProject, std::vector<Entity>* entities, Entity instanceRoot, const PrefabInstanceData& data,
            std::unordered_map<Entity, Entity>* entityRemap, std::vector<Entity>& allResult, size_t depth = 0, const std::filesystem::path& level = {});
        // What the prefabs holding the instance rooted at instanceRoot (outwards) override of
        // some of its GameObjects (registry entities) and of some instances nested in it
        void applyLayersAbove(SceneProject* sceneProject, Entity instanceRoot, const std::unordered_set<Entity>& registryEntities,
            const std::vector<PrefabEntityMember>& nestedRoots, const std::filesystem::path& level = {});
        // Unpack of the instance rooted at instanceRoot (of `path`): what its prefab (and the
        // prefabs it nests, down the chain) override of the instances nested in it becomes
        // their own (scene) overrides and removed GameObjects, as Unity does; the GameObjects
        // it added to them become theirs by themselves. `before` gets their previous state
        // (repack puts it back); instances rooted in `skip` (unpacked too) are left alone.
        // includeBase: an instance of a variant unpacked one level becomes an instance of its
        // base, which takes what the variant overrides of it as its own (PREFABS.md 19)
        void promoteNestedAssetData(uint32_t sceneId, const std::filesystem::path& path, Entity instanceRoot,
            std::vector<PrefabNestedState>& before, const std::unordered_set<Entity>& skip, bool includeBase = false);
        // Prefab Mode (PrefabStage): the asset's members as a stage reads them (the GameObjects
        // the prefab adds to its nested instances become those instances' added GameObjects);
        // once decoded, the stage's references to stripped objects made the nested GameObjects'
        void prefabNodeToStage(const Prefab& prefab, YAML::Node members);
        void resolveStageStrippedReferences(SceneProject* stage, const Prefab& prefab);
        // A stage saved: `prefab` was just read from the stage's encoding; the GameObjects
        // added to its nested instances become the prefab's, references its ids (stripped
        // objects into the nested instances, the ones it had kept), anything else None
        void stageToPrefabAsset(SceneProject* stage, Prefab& prefab, const std::map<Entity, std::vector<Entity>>& previousStripped);
        // Moves a GameObject at its place among its parent's children (-1: last)
        static void placeAtChildIndex(Scene* scene, Entity parent, Entity local, int childIndex);
        // The scene GameObjects of the instance rooted at instanceRoot and of every instance
        // nested in it, at any depth (roots and members)
        std::unordered_set<Entity> collectInstanceTreeObjects(uint32_t sceneId, Entity instanceRoot, const std::filesystem::path& level = {});
        // Prefab assets baked for the export: each prefab instantiated in a scratch scene
        // (every layer applied, like the editor's instances), its GameObjects in
        // member order (BakedPrefab, cook/SceneCooker.h)
        std::map<std::filesystem::path, std::shared_ptr<BakedPrefab>> bakePrefabsForExport();
        // one of them (loaded already), as bakePrefabsForExport bakes each
        std::shared_ptr<BakedPrefab> bakePrefabForExport(const std::filesystem::path& path);

        //=== Prefab Mode (editor/PrefabStage.cpp, PREFABS.md section 16) ===

        // Opens the prefab asset in a prefab stage. contextSceneId/contextRoot: the instance
        // it is opened from (none: from the Project window); inContext draws that scene behind
        // the stage (Unity's In Context), else the prefab is alone (In Isolation). Opened from
        // an instance inside a stage, the new stage goes on top of that one (a breadcrumb);
        // otherwise the open stages are closed first, each modified one asking to be saved.
        // False when the asset cannot be opened (or a prompt was cancelled).
        bool openPrefabStage(const std::filesystem::path& path, uint32_t contextSceneId = NULL_PROJECT_SCENE,
            Entity contextRoot = NULL_ENTITY, bool inContext = true);
        // Closes the stages above `depth` (0: leaves Prefab Mode), top first; one with
        // unsaved changes asks Save / Discard / Cancel (choice: 0 ask, 1 save, 2 discard, 3
        // cancel, for scripted callers). done(false) when cancelled or a save failed.
        void closePrefabStages(size_t depth, std::function<void(bool)> done = nullptr, int choice = 0);
        // Writes the stage into its asset (version 3) and refreshes the asset's instances in
        // every loaded scene; scenes not loaded read the file when they load
        // A stage whose asset did not load completely asks the host first (Refuse when headless)
        bool savePrefabStage(uint32_t sceneId, DegradedSavePolicy policy = DegradedSavePolicy::Refuse);
        // The stage's asset has dropped load issues: its saves are gated, Auto Save is paused
        bool isPrefabStageDegraded(uint32_t sceneId) const;
        // That, for a save that is refused for it: a change of another program in the file is asked about too
        bool refuseDegradedPrefabStage(uint32_t sceneId);
        bool isPrefabStage(uint32_t sceneId) const;
        // Inside Prefab Mode every edit is an edit of the asset, not an instance override
        bool isEditingPrefabAsset(const SceneProject* sceneProject) const;
        PrefabStage* getPrefabStage(uint32_t sceneId);
        const PrefabStage* getPrefabStage(uint32_t sceneId) const;
        // The shown stage (the top one), nullptr outside Prefab Mode
        PrefabStage* getActivePrefabStage();
        size_t getPrefabStageCount() const;
        PrefabStage* getPrefabStageAt(size_t index);
        size_t getPrefabStageDepth(uint32_t sceneId) const;  // 1-based, 0 for a scene
        bool hasUnsavedPrefabStage(uint32_t sceneId) const;
        // Runs `body` (an export's cook) with each Prefab Mode stage that has unsaved changes as its
        // asset's content, nothing written; the stages' asset paths
        std::vector<std::filesystem::path> withUnsavedPrefabStages(const std::function<void()>& body);
        bool hasUnsavedPrefabStages() const;
        // A regular scene for what needs one (Play, the build's start scene, the workspace):
        // the scene Prefab Mode was entered from for a stage, sceneId itself otherwise
        uint32_t getSceneBehindPrefabStage(uint32_t sceneId) const;
        bool isPrefabStageRoot(uint32_t sceneId, Entity entity) const;
        // Whether an instance of prefabPath may go into the scene: never into the stage of a
        // prefab it holds (a prefab cannot contain itself)
        bool canInstantiatePrefabIn(uint32_t sceneId, const std::filesystem::path& prefabPath);
        // Whether a GameObject (with its branch) may go into the prefab at target (add_to_prefab,
        // an added GameObject applied): not when an instance in the branch is of target or of a
        // prefab holding it, at any depth (the prefab would contain itself), nor while the GameObject it was
        // added to is not in the prefab
        bool canAddToPrefab(uint32_t sceneId, Entity entity, const std::filesystem::path& target, std::string* reason = nullptr);
        // Once a frame: Auto Save (when the user is not in the middle of an edit), changes the
        // asset got from outside the stage, the stage root kept single, lost contexts
        void updatePrefabStages(bool userEditing);
        // A command changed a scene (CommandHistory::onSceneModified)
        void notePrefabStageChange(uint32_t sceneId);
        bool isPrefabAutoSave() const;
        void setPrefabAutoSave(bool autoSave);
        PrefabContextVisibility getPrefabContextVisibility() const;
        void setPrefabContextVisibility(PrefabContextVisibility visibility);
        // The Scene view of a stage In Context: before its activation (the context scene under
        // it, its camera following the stage's), and around its draw (the instance edited hidden)
        void preparePrefabStageView(uint32_t sceneId, int width, int height);
        void beginPrefabStageDraw(uint32_t sceneId);
        void endPrefabStageDraw(uint32_t sceneId);

        //=== end Prefab part ===

        YAML::Node clearEntitiesNode(YAML::Node node);
        // The entity ids of a node (members, children) replaced by `ids`, the others cleared
        YAML::Node assignEntitiesNode(YAML::Node node, const std::unordered_map<Entity, Entity>& ids);
        YAML::Node changeEntitiesNode(Entity& firstEntity, YAML::Node node);

        // ---- C++ scripts reloaded during Play (S23 R10-R13; ScriptReloadService drives it)
        // Play loaded a C++ script library
        bool hasCppPlayLibrary() const;
        // Starts the rebuild of the scripts (the old library keeps running); false and why
        // when it cannot (no library, the generation cap, a build already running)
        bool startCppReload(const std::vector<std::filesystem::path>& changed, std::chrono::steady_clock::time_point firstSeen, std::string& error);
        // Every frame while it builds, at the frame boundary: the new library is checked,
        // loaded next to the old one and swapped in once the build ends
        void updateCppReload();
        // Cancel Build: the reload's build stops (the old library keeps running)
        void cancelCppReload();

        bool isAnyScenePlaying() const;
        bool isPlaySessionActive() const;
        // The Scenes the active Play session runs (its main scene and the copies of the scenes
        // it plays with), once started; empty without one. Main thread.
        std::vector<Scene*> getPlayingScenes() const;
        // True only while the active play session's main scene is actually running
        // (PLAYING) — false when paused, loading, or no session is active.
        bool isMainScenePlaying() const;
        bool isAnySceneSaving() const;
        // Play mode is starting (its scene LOADING): the startup compiles shaders and C++
        // scripts from the scenes as they were when it read them
        bool isPlayStarting() const;

        // A closed scene's C++ scripts (Play builds them: SceneManager can load the scene while
        // playing), read from its file once per version of it (its write time): a scene without
        // any, as in a Lua-only project, would otherwise be decoded again on every Play. True if
        // it read the file now.
        bool collectClosedSceneCppScripts(SceneProject& sceneProject);
        // The C++ script list the scene file's header has (what it had when saved), as a closed
        // scene gets at project load; forgets collectClosedSceneCppScripts' read of it
        void readSceneFileCppScripts(SceneProject& sceneProject);
        // How many times that read a scene file (tests)
        size_t getClosedSceneScriptReads() const;

        // saveFor: an MCP client's key (McpUndo::callClient): Play saves only the open modified
        // scenes that client alone changed (CommandHistory::changedSinceSave) and plays the others
        // from memory, unsaved (#598). Empty (the toolbar, the editor's user): every modified scene.
        void start(uint32_t sceneId, const std::string& saveFor = {});
        // What the last Play start saved and did not (main thread)
        const PlaySaveReport& getPlaySaveReport() const;
        void pause(uint32_t sceneId);
        // the Gameplay Journal's engine.play entry (start, pause, resume, stop)
        void journalPlay(const char* playState);
        void resume(uint32_t sceneId);
        void stop(uint32_t sceneId);
        void stopActivePlay();
        // The last finished Stop's main-thread CPU in ms (its call and its teardown, not the frames
        // drawn meanwhile): what it costs whatever the host's load (S71)
        double getLastStopCpuMs() const;

        // Advances a paused game by exactly one frame (pausing it first if it plays).
        // The frame runs in the next draw of the scene, bracketed by the two calls below.
        void step(uint32_t sceneId);
        bool isStepPending(uint32_t sceneId) const;
        // True when a step was pending and the scene now runs for one frame
        bool beginStepFrame(uint32_t sceneId);
        void endStepFrame(uint32_t sceneId);

        // Main scene of the active play session, or NULL_PROJECT_SCENE
        uint32_t getPlaySessionSceneId() const;
        // While Play runs: these scenes become loadable by the game (a bundle the game mounted,
        // content bundles R40)
        void registerPlayScenes(const std::vector<uint32_t>& sceneIds);
        // Camera the game draws the display through: the main camera, else a 2D or UI scene's
        // default camera, else the scene's default UI camera (Scene::resolveDisplayCamera)
        Entity getGameCamera(uint32_t sceneId) const;
        // the scene's own camera (what a build writes): none for a 3D scene without one
        Entity getMainCamera(uint32_t sceneId) const;
        // the game draws no world for the display (Unity's "No cameras rendering"): the Game view's notice
        bool isNoCameraRendering(uint32_t sceneId) const;
        // the Camera Shaker Inspector's edit-mode shake preview (CameraControlSystem::stopPreview) of every
        // stopped scene: Play, a save
        void stopCameraShakePreviews();
        void waitForPlaySessionToFinish();

        std::vector<Scene*> getRunningRuntimeLayers(uint32_t sceneId);
        // A scene load replaced the played scene itself (another scene, or a fresh copy of it):
        // the game shows the stack that load built, not the played scene
        bool isPlayedSceneReplaced(uint32_t sceneId);
        // The running scene a game load put in place of the played scene `sceneId` (the one the
        // Game view shows), null when the played scene still runs: the Scene view draws it
        SceneProject* getReplacingMainScene(uint32_t sceneId);
    };

}
