// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The private part of class Project: its fields, its private types and its private methods. Only the
// sources that define Project, its friends and their tests include it.

#pragma once

#include "Project.h"
#include "project/ProjectShaders.h"
#include "project/ProjectScripts.h"
#include "project/ProjectCook.h"
#include "project/ProjectSettings.h"
#include "project/ProjectPrefabs.h"
#include "project/ProjectModels.h"
#include "project/PrefabRecords.h"
#include "project/ProjectSettingsTypes.h"
#include "command/CommandHistory.h"
#include "util/Prefab.h"
#include "util/AssetDatabase.h"
#include "asset/AssetIndex.h"
#include "asset/AssetFileWrite.h"
#include "asset/AssetRefSchema.h"
#include "asset/MissingAssetTracker.h"
#include "search/AssetSearchIndex.h"
#include "util/Util.h"
#include "manager/SceneManager.h"
#include "input/InputActions.h"
#include "jobs/JobSystem.h"
#include "device/DeviceSettings.h"
#include "device/PlatformDefaults.h"
#include "texture/TextureImportSettings.h"
#include "model/ModelImportSettings.h"
#include "io/watch/FileWatcher.h"
#include "registry/SortingLayers.h"
#include "shader/ShaderGlobals.h"
#include "preset/DefaultPreset.h"
#include "SaveGameSettings.h"
#include "vfx/VfxQaSettings.h"
#include "procmat/ProcMatQaSettings.h"
#include "window/SpriteNormalsWindowSettings.h"
#include "voxel/VoxelProjectSettings.h"
#include "physics/PlacementSettings.h"
#include "Conector.h"
#include "Generator.h"
#include "ProjectNotices.h"
#include "StreamMigrations.h"
#include "asset/AssetMap.h"
#include "io/ScopedFileLock.h"
#include "shader/ShaderListCache.h"
#include "util/ScopedDefaultEntityPool.h"
#include "util/ScriptParser.h"
#include "subsystem/GamepadCursor.h"
#include "terrain/TerrainQuality.h"
#include "render/shadow/ShadowTiers.h"
#include "window/GameResolutions.h"
#include "organisation/AssetLabels.h"
#include "organisation/Organisation.h"
#include "particles/ParticleQaSettings.h"
#include "navigation/NavigationProjectSettings.h"
#include "titleart/TitleArtSettings.h"
#include "pixelart/PixelArtSettings.h"
#include "texture/TextureFilterMode.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace jasperengine{
    struct VoxelAsset;
}

namespace jasperengine::editor{

    class FbxImportQueue;         // editor/model/FbxImportQueue.h
    class PrefabImportTemplates;  // editor/project/PrefabImportTemplates.h
    struct DocumentFile;          // editor/DocumentFile.h
    struct LocalBuildSettings;
    namespace cook { struct CookedPrefabInfo; }

    struct Project::Impl{
        explicit Impl(Project& project);

        Project& facade() { return project; }
        const Project& facade() const { return project; }

        // first: a field below is made with it
        Project& project;

        ProjectModels models{*this};
        ProjectPrefabs prefabs{*this};
        ProjectSettings settings{*this};
        ProjectCook cook{*this};
        ProjectScripts scripts{*this};
        ProjectShaders shaders{*this};

        Conector conector;
        Generator generator;
        // how Play built the C++ scripts: a reload during Play builds the same way
        CMakeKit playBuildKit;
        unsigned int playBuildJobs = 0;
        struct CppReload {
            bool running = false;
            std::chrono::steady_clock::time_point firstSeen;
            std::chrono::steady_clock::time_point started;
            std::vector<std::filesystem::path> changed;
            // the new DPROPERTYs by class (header parsed when the reload started)
            std::map<std::string, std::vector<ScriptProperty>> properties;
        } cppReload;
        void applyCppReload();
        // Play's startup and stop jobs (process channel): waited for when the project goes
        jobs::Task<void> playStartupTask;
        jobs::Task<void> playStopTask;
        // the scene save writing on the io-write channel
        jobs::Task<void> sceneSaveTask;

        std::string name;

        unsigned int canvasWidth;
        unsigned int canvasHeight;
        Scaling scalingMode;
        // Project Settings > Graphics > UI Scale (the Canvas Scaler's project default)
        CanvasScalerSettings uiScale;
        // the Game view's image (setEditViewSize); 0 = the canvas
        float editViewWidth = 0.0f;
        float editViewHeight = 0.0f;
        float editViewDpi = 0.0f;
        TextureStrategy textureStrategy;
        bool vsyncEnabled;
        bool dynamicBatching = true;
        // Quality > Atmosphere Quality: desktop, mobile, web
        std::array<AtmosphereQuality, 3> atmosphereQuality;
        // Quality > Foliage Quality and Foliage Distance: desktop, mobile, web (T5 R21, R66). Without
        // the field an old project is High and uncapped everywhere, so it looks the same (F12).
        std::array<FoliageQuality, 3> foliageQuality;
        bool foliageQualityDeclared = false;
        std::array<float, 3> foliageDistanceScale = ProjectSettings::defaultFoliageDistanceScale;
        PlayerLoggingSettings playerLogging;
        // Input: the actions asset Play and the game start with (project-relative, empty for
        // none) and the deadzone of AXIS and VECTOR2 actions without their own
        std::filesystem::path inputActionsAsset;
        GamepadCursorSettings gamepadCursorSettings;
        float inputDeadzone = 0.15f;
        // Input > Simulate Touch From Mouse: Engine::callTouchInMouseEvent at the game's start and Play's
        bool simulateTouchFromMouse = false;
        std::optional<float> dragThreshold;
        LinuxTouch linuxTouch = LinuxTouch::NotChosen;
        // Input > Mouse Delta: Raw, else Canvas Units, which a project without the field keeps
        bool rawMouseDelta = false;
        bool mouseDeltaDeclared = false;
        // Time: the fixed step and the frame delta cap, set before init in games and at Play start
        double fixedTimestep = 1.0 / 60.0;
        double maximumDeltaTime = 0.25;
        // Smooth Start Frames: the frames after a scene load capped at the fixed step (0 off)
        int smoothStartFrames = 0;
        // Pixel Art: the palette used where none is named (S43 R4b), project-relative, empty for none
        std::filesystem::path defaultPalette;
        PlayerCrashSettings playerCrash;
        int htmlUiMsaaSamples;
        // graphics.pixelsPerUnit (S41): texels per world unit of the sprites and tilemaps that take it
        int pixelsPerUnit = 1;
        // Project Settings > Pixel Art (S42) and graphics.defaultFilterMode (bilinear or point)
        pixelart::PixelArtSettings pixelArtSettings;
        TextureFilterMode defaultFilterMode = TextureFilterMode::Bilinear;
        // graphics.bitmapTextCacheMiB (S51 R12): the styled glyph cache's budget, 0 = the platform's
        int bitmapTextCacheMiB = 0;
        // uiDefaultFont (#984): Project Settings > UI > Default Font, assets-relative, "" none
        std::string uiDefaultFont;
        // uiKeyboardAvoidance: Project Settings > UI > Keyboard Avoidance; empty in a project from before
        // it, which plays as it did (off) and is told of it at an Android or iOS export
        std::optional<bool> uiKeyboardAvoidance;
        HtmlUiRenderSettings htmlUiRender;
        // graphics.gpu_instancing, quality.shadow_lod_bias (spec S55)
        DrawSubmissionSettings drawSubmission;
        // graphics.screen_transitions.* (S48): the defaults Lua's Transition and the Game view take
        jasperengine::pixelart::TransitionDefaults transitionDefaults;
        // Project Settings > Quality > Device Tiers, LOD biases, Thermal Response and Graphics >
        // Upload Budget (spec S56): project.yaml's device block
        DeviceSettings deviceSettings;
        // graphics.shadowTier.<platform>: the shadow quality tier a scene of Quality Auto uses
        ShadowTier shadowTiers[ShadowTiers::PLATFORM_COUNT];
        // graphics.shadowMemoryMiB.<platform>: 0 the tier's
        int shadowMemoryMiB[ShadowTiers::PLATFORM_COUNT] = {};
        // graphics.light_mode: how lit meshes find their pixel lights (S57 R1)
        LightMode lightMode = ProjectSettings::defaultLightMode;
        // graphics.terrainQuality.<platform> (T3 R51): absent means High on every platform, so an old
        // project keeps its look; new projects write the recommended tiers
        terraincore::TerrainQuality terrainQualityTiers[terraincore::TerrainQualitySettings::PLATFORM_COUNT] = {
            terraincore::TerrainQuality::HIGH, terraincore::TerrainQuality::HIGH, terraincore::TerrainQuality::HIGH,
            terraincore::TerrainQuality::HIGH, terraincore::TerrainQuality::HIGH, terraincore::TerrainQuality::HIGH};
        PlatformDefaultsMode platformDefaults = PlatformDefaultsMode::PER_PLATFORM;
        bool terrainQualityWritten = false;     // the project says: an old one has no key
        bool shipAllTerrainTiers = false;
        bool compressTerrainLayers = false;
        // the tiers the running export's settings and prefabs ask for (none: no export runs), read on
        // the main thread and the export's (beginTerrainExport)
        std::optional<uint32_t> terrainExportTiers;
        mutable std::mutex terrainExportMutex;
        WindowMode windowMode;
        unsigned int windowWidth;
        unsigned int windowHeight;
        bool windowResizable;
        std::string windowTitle;  // empty = use the project name
        std::filesystem::path windowIcon;  // project-relative image path; empty = no icon
        std::filesystem::path assetsDir;
        // the trusted roots, resolved on the main thread when the project loads or a root setting
        // changes (refreshTrustedRoots) and published whole: workers read the snapshot, never
        // resolve or change it (std::atomic_load / std::atomic_store)
        std::shared_ptr<const std::vector<std::filesystem::path>> trustedRoots;
        std::filesystem::path luaDir;
        std::vector<std::filesystem::path> scriptDirs;  // extra C++ include and source roots
        int cxxStandard;  // C++ standard for Play and exported builds
        ChangedPropertyDefaults changedPropertyDefaults = ChangedPropertyDefaults::Follow;
        bool sharedScriptModules = false;  // Shared Script Modules (#565): off in every project unless set
        bool physics2DEnabled;  // Box2D in exported builds; Play always has it
        bool physics3DEnabled;  // Jolt in exported builds; Play always has it
        bool runtimeShadersEnabled;  // exported builds compile the shader variants they lack
        PbrTier mobilePbrTier;       // the lobes Android, iOS and HTML5 exports draw
        // Tags and Layers: user tags, and user layer names indexed by layer (MAX_LAYERS
        // entries, empty for built-in and unnamed layers)
        std::vector<std::string> tags;
        std::vector<std::string> layerNames;
        // Layer Collision Matrices of Physics (3D) and Physics 2D, all layers collide by default
        LayerCollisionRows layerCollisionMatrix3D = allLayersCollide();
        LayerCollisionRows layerCollisionMatrix2D = allLayersCollide();
        Physics3DWorldSettings physics3DWorld;
        PhysicsQuerySettings physicsQueries;
        Physics2DNewSceneSettings physics2DNewScenes;
        // an input node of project.yaml that could not be read (an older editor's Input Manager
        // actions with a typo made by hand): written back as it was until an actions asset is
        // set, so nothing is lost
        std::string unreadableInputNode;
        InputActionsMigration inputMigration;
        // Project Settings > Graphics > Shader Globals: the global shader values the project
        // declares (name, type, default), applied to the engine's ShaderGlobals
        std::vector<ShaderGlobalDecl> shaderGlobals;
        bool packNativeResources;
        bool versionControlMetadata;
        VcsProjectSettings vcsProjectSettings;
        std::unique_ptr<vcs::VcsService> vcsService;
        std::unique_ptr<vcs::SceneDiffTracker> sceneDiffs;
        ShaderOverrides shaderOverrides;
        SourceCodeExportSettings sourceCodeExportSettings;
        DesktopExportSettings desktopExportSettings;
        // Build Settings > Development Build (S15 R39): a Release game with the profiler and its
        // --profile options (export: developmentBuild, default off)
        bool developmentBuild = false;
        // Build Settings > Include Tests (project-test-runner R40, R50): a Development build carries the
        // test root as tests/ (export: includeTests, default off; release builds leave it out)
        bool includeTests = false;
        std::string buildMethod = "auto";
        // Build Settings > Engine Library (docs/specs/S102-prebuilt-engine-library.md R11, R15): auto, prebuilt or local
        // (build.engineLibrary, default auto)
        std::string engineLibrary = "auto";
        bool packContent = false;
        // Project Settings > Player > Strip Engine Code (docs/specs/S34-player-size.md R7): builds leave
        // out the engine modules the project cannot reach (export: stripEngineCode, default on)
        bool stripEngineCode = true;
        // Project Settings > Player > Always Include Modules: modules every build keeps whatever the
        // scan finds (export.alwaysIncludeModules, default none); an unknown id is kept as written
        std::vector<std::string> alwaysIncludeModules;
        // content-bundles R50, R55, R19 (export: protectContent, stripLuaLineNumbers, bundles.applyUpdates;
        // each written only away from its default)
        bool protectContent = false;
        bool stripLuaLineNumbers = false;
        std::string bundleApplyUpdates = "next_start";
        std::vector<SizeBudgetRow> sizeBudgets;
        bool sizeBudgetFail = false;
        std::vector<shadercost::TargetGpu> shaderCostGpus;    // empty: the defaults
        shadercost::BudgetAction shaderCostBuildAction = shadercost::BudgetAction::Off;
        AssetStrippingSettings assetStripping;
        // Project Settings > Preset Manager (scene-check-presets-build-content R10)
        std::vector<DefaultPreset> presetManager;
        // Project Settings > Player > Publishing Settings > Target Platforms: a bit per BuildPlatform
        // (export: targetPlatforms, written when not all six), never empty
        uint8_t targetPlatforms = ProjectSettings::allTargetPlatforms;
        // Project Settings > Player > Publishing Settings > Download Budget (MB) (S99 R11), per
        // ModelFamily: a build over its family's warns W-BUILD-OVER-BUDGET; 0 is off
        // (export: downloadBudgetMB, only the families set)
        std::array<double, kModelFamilyCount> downloadBudgetMB = {};
        // S45 R18: "enabled" | "enabled_for_builds" | "disabled"
        std::string spriteAtlasMode = "enabled";
        ApplicationSettings applicationSettings;
        PresentationSettings presentationSettings;
        LocalizationSettings localizationSettings;
        DialogueSettings dialogueSettings;
        WebProjectSettings webProjectSettings;
        LinuxProjectSettings linuxProjectSettings;
        WindowsProjectSettings windowsProjectSettings;
        MacOSProjectSettings macOSProjectSettings;
        IOSProjectSettings iosProjectSettings;
        // the project's additions to the Apple privacy manifest (iOS and macOS): apple.privacy
        ApplePrivacy::Manifest applePrivacy;
        AndroidProjectSettings androidProjectSettings;
        // the per-project values of the drop-in native plugins (S103 R21): plugin -> value -> text
        std::map<std::string, std::map<std::string, std::string>> nativePluginValues;
        CommandHistory projectHistory;
        uint64_t selectionGesture = 1;
        bool selectionGestureHeld = false;
        void installUndoHooks();

        uint32_t startSceneId;
        LoadingSettings loadingSettings;
        ThreadingProjectSettings threadingSettings;
        uint32_t particleWorldBudget = 0;
        uint32_t maxDecals = ProjectSettings::defaultMaxDecals;
        ParticleQaSettings particleQa;
        procmat::ProcMatQaSettings procMatQa;
        vfxedit::VfxQaSettings vfxQa;
        float vfxReduceFlashing = 1.0f;
        ShaderCreationProjectSettings shaderCreationSettings;
        SaveGameSettings saveGameSettings;
        std::string saveFolderId;
        bool saveFolderFromName = false;
        std::string webSaveFolder;
        std::string webSaveFolderBefore;
        bool compiledGameBuilt = false;
        AudioSettings audioSettings;
        DebugSettings debugSettings;
        std::unique_ptr<ScriptBreakpoints> scriptBreakpoints;
        TitleArtProjectSettings titleArtSettings;
        // applyDebugSettingsForPlay ran for the running Play (until it stops): changes apply live
        mutable bool debugSettingsInPlay = false;
        // Log Events turned the events category on at this Play's start (the stop turns it back off)
        mutable bool eventsTurnedOnForPlay = false;
        TerrainEditorSettings terrainEditorSettings;
        uint64_t terrainEditorSettingsGeneration = 1;
        TextureProjectSettings textureSettings;
        ModelProjectSettings modelSettings;
        std::vector<std::filesystem::path> inspectedAssets;
        PhysicsPlacementSettings physicsPlacementSettings;
        NavigationProjectSettings navigationSettings;
        VoxelProjectSettings voxelSettings;
        SpriteNormalsWindowSettings spriteNormalsSettings;
        bool simulateTouch;
        std::string inputSchemeOverride = "auto";
        std::vector<GameResolution> customResolutions;

        // True while project.yaml holds the only copy of this user's editor state
        bool workspaceMigrationPending = false;
        bool skipWorkspaceTabs = false;
        // What project.yaml's load could not read: dropped issues gate its saves
        LoadReport projectLoadReport;
        // What the developer is told once about a project of an older format (App::showProjectNotice)
        ProjectNotices notices;
        // SHA-1 of project.yaml's text, with \n line endings, as this session last read or wrote it
        // (empty: neither yet)
        std::string projectFileSha1;
        // The folder this session put in the recent projects: a save lists a project the first time
        // only, never again one the user took off the list while it is open
        std::filesystem::path recentProjectPath;
        uint64_t refusedProjectFileSaves = 0;
        // Scenes whose last saveScene the save gate refused (Save All goes on past them)
        std::unordered_set<uint32_t> refusedSaves;
        int prefabSaveScopeDepth = 0;
        DegradedSavePolicy prefabSaveScopePolicy = DegradedSavePolicy::Refuse;
        std::vector<std::filesystem::path> refusedPrefabSaves;
        std::set<std::filesystem::path> replacedPrefabs;
        uint64_t refusedPrefabFileSaves = 0;
        uint64_t refusedChangedSaves = 0;

        // Data safety state (ProjectDataSafety.cpp)
        std::unique_ptr<io::ScopedFileLock> projectLock;
        bool ignoreProjectLock = false;
        bool skipProjectLock = false;
        bool readOnlyAssets = false;
        bool projectLockedFailure = false;
        std::string projectLockMessage;
        struct AutosaveScene {
            float lastWrite = 0.0f;
            float interval = 0.0f;
            // the last backup's bytes, as its worker thread wrote them
            struct Written {
                std::mutex mutex;
                std::string sha1;
                bool writing = false;
                // the last write that ended left the scene as it was then in its backup
                bool stored = false;
            };
            std::shared_ptr<Written> written = std::make_shared<Written>();
            // the store version of each Voxel Volume's last copy (T6 R77)
            std::map<std::string, uint64_t> voxelVersions;
        };
        std::unordered_map<uint32_t, AutosaveScene> autosaveScenes;
        float autosaveClock = 0.0f;
        float autosaveNextCheck = 0.0f;
        // when tickAutosave last ran (the editor renders on demand: isAutosaveDue adds the time
        // since, which the next frame's delta brings in)
        std::chrono::steady_clock::time_point autosaveLastTick = std::chrono::steady_clock::now();
        std::shared_ptr<std::atomic<int>> autosaveWritesInFlight = std::make_shared<std::atomic<int>>(0);
        std::optional<RecoveryChoice> nextRecoveryChoice;
        RecoveryOutcome lastRecovery;
        // what resolveSceneRecovery restored, until the scene it belongs to holds it (T6 R77)
        std::vector<std::shared_ptr<VoxelAsset>> restoredVoxelAssets;

        // loadProject: false when another live editor holds the project and the host says no.
        // `left` gets the lock of the project this one had open, for what is still to write there
        // (without it that lock ends here)
        bool takeProjectLock(const std::filesystem::path& path, std::unique_ptr<io::ScopedFileLock>* left = nullptr);
        // A scene was saved in this session: terrain maps nothing names any more may be left (finishProjectSession)
        bool terrainMapsToCollect = false;
        // endProjectSession up to the lock: the files the open project is still owed
        void finishProjectSession(bool keepBackups, bool quick);
        // R12: the temps of dead processes into .jasperengine/backup/orphans
        void sweepOrphanedTemporaryFiles();
        // loadScene: the bytes to load instead of the file's (Restore), false to load the file
        bool resolveSceneRecovery(const std::filesystem::path& relativePath, std::string& restoredBytes);
        // R17: untitled backups of dead sessions, offered once when the project opens
        void offerUntitledBackups();
        // After an explicit save or a Discard: the scene's backup has nothing left to protect
        void deleteSceneBackup(const SceneProject& sceneProject, const std::filesystem::path& previousPath);
        // The backup of one scene or prefab stage. Due: an interval after the last one. Now: due or
        // not. PlayStart: as Now, for a scene Play has taken and not started yet, still as it was
        // edited. False when it was not handed to the writer
        enum class AutosaveWhen { Due, Now, PlayStart };
        bool autosaveDocument(SceneProject& sceneProject, BackupKind kind, const std::filesystem::path& source, float interval,
                              AutosaveWhen when = AutosaveWhen::Due);

        // True while the model describes what is on disk at projectPath.
        // createTempProject() resets it and then points projectPath at the project it
        // is about to open, so a non-empty projectPath alone does not imply it.
        bool modelLoaded = false;

        // True when the standalone build sources need an update on the main thread
        std::atomic<bool> generatedSourcesDirty{false};
        // the prefabs writeCookedPrefabs cooked last, which the cache's game.json names
        std::vector<cook::CookedPrefabInfo> cookedCachePrefabs;
        // An export and updateGeneratedSources never write .jasperengine/generated at once: the
        // exports running (beginGeneratedExport), and the lock the regeneration writes under
        mutable std::mutex generatedMutex;
        int generatedExports = 0;

        ShaderListCache shaderListCache;
        std::filesystem::path shaderListCacheProject;  // whose file it holds
        jobs::Task<bool> shaderListWrite;              // its file being written (ioWriteChannel)
        // A scene file that did not read as a scene, not read again until its stamp changes
        struct ShaderListFailure { std::int64_t writeTime = 0; std::uintmax_t size = 0; std::string error; };
        std::map<std::string, ShaderListFailure> shaderListFailures;
        // A closed scene file's hash at a stamp, kept until its read stores it in the cache: a list
        // that reads a scene at a time (Play's start) would otherwise hash every unread file each time
        struct ShaderListHash { std::int64_t writeTime = 0; std::uintmax_t size = 0; std::string sha1; };
        std::map<std::string, ShaderListHash> shaderListHashes;

        std::vector<SceneProject> scenes;

        // Prefab Mode: the open prefab stages, bottom first (editor/PrefabStage.cpp)
        std::vector<std::unique_ptr<PrefabStage>> prefabStages;
        bool prefabAutoSave = true;
        PrefabContextVisibility prefabContextVisibility = PrefabContextVisibility::Gray;
        // Saved from a stage while a scene played: the scene restored by Stop follows them then
        std::set<std::filesystem::path> prefabsSavedWhilePlaying;
        SceneProject* findPrefabStageScene(uint32_t sceneId) const;
        bool pushPrefabStage(const std::filesystem::path& path, uint32_t contextSceneId, Entity contextRoot, bool inContext);
        bool loadPrefabStageContent(PrefabStage& stage);
        void destroyPrefabStageContent(PrefabStage& stage);
        void popPrefabStage();
        YAML::Node encodePrefabStage(PrefabStage& stage);
        void fixPrefabStageRoots(PrefabStage& stage);
        void releasePrefabStageContext(PrefabStage& stage);

        // Scenes project.yaml lists that could not be loaded, the position they held
        // in that list and the view state kept for them. They never become a
        // SceneProject, so a save would otherwise drop them from the shared file.
        std::vector<std::pair<size_t, std::filesystem::path>> unresolvedScenes;
        std::map<std::string, YAML::Node> unresolvedSceneStates;
        std::vector<TabEntry> tabs;

        struct PlayRuntimeScene {
            uint32_t sourceSceneId = NULL_PROJECT_SCENE;
            // The Play copy (ownedRuntime), on the heap; null for the played scene itself, an
            // element of `scenes` that a scene added or removed meanwhile moves: runtimeOf()
            SceneProject* copy = nullptr;
            bool ownedRuntime = false;       // true when the scene used is a copy, deleted with the session
            bool initialized = false;        // true when scripts and library are initialized
            bool initializing = false;       // true while its scripts run, to stop re-entrant init
            bool scriptsRan = false;         // its scripts were started once (a load replacing it retires it)
            // the DontDestroyOnLoad scene (SceneManager's persistent scene): no load replaces it,
            // Stop deletes it with the session
            bool persistent = false;
        };

        // The scene a runtime entry plays (the Engine's while playing): its copy, or the played
        // scene found by id now (null if it is gone)
        SceneProject* runtimeOf(const PlayRuntimeScene& entry);
        Scene* runtimeSceneOf(const PlayRuntimeScene& entry);

        struct PlaySession {
            uint32_t mainSceneId = NULL_PROJECT_SCENE;
            std::vector<PlayRuntimeScene> runtimeScenes;
            // scenes a scene load replaced (script-lifecycle 9.4): out of the game, their scripts
            // released; a Play copy is deleted and the played scene restored at Stop
            std::vector<PlayRuntimeScene> retiredRuntimeScenes;
            // the variants the session's objects used, by source scene id: collected when a load
            // retires a scene and at Stop, before the scripts go (they own what they created)
            std::map<uint32_t, ProjectShaders::PlayedShaderKeys> playShaderKeys;
            std::atomic<bool> cancelled{false};
            std::atomic<bool> startupThreadDone{false};  // Set when connect thread exits
            std::atomic<bool> startupSucceeded{false};   // True only if finalizeStart was called
            // Stop's main-thread CPU so far: its call and its teardown task (main thread only)
            double stopCpuMs = 0.0;
            // whose modified scenes Play start saves (start's saveFor): empty, all of them
            std::string saveFor;
        };

        mutable std::mutex playSessionMutex;
        std::shared_ptr<PlaySession> activePlaySession;
        int busyFrames = 0;
        std::string busyFramesLabel;
        static constexpr int kBusyFramesAfterLoad = 5;
        double lastStopCpuMs = 0.0;
        size_t closedSceneScriptReads = 0;

        // Single-frame advance while paused (see step())
        uint32_t stepSceneId = NULL_PROJECT_SCENE;
        bool stepPending = false;
        float stepSavedMaxDeltatime = 0.0f;

        SceneProject* createRuntimeCloneFromSource(const SceneProject* source);
        // A Play copy: of the scene in memory while it has changes its file lacks (another
        // client's, which Play start did not save), else of its file
        SceneProject* createPlayRuntimeClone(const SceneProject* source);
        PlaySaveReport playSaveReport;
        // ...from a scene node (the file's, or the played scene's Play-start snapshot). A snapshot holds
        // each prefab instance's members already, overrides applied: it is decoded as Stop restores it,
        // without importing the instances' prefabs again (#1048)
        SceneProject* createRuntimeCloneFromNode(const SceneProject* source, const YAML::Node& sceneNode, bool playSnapshot = false);
        // createRuntimeCloneFromNode before and after the scene's GameObjects (the cook pass's
        // slices decode those a few a step between the two)
        SceneProject* startRuntimeClone(const SceneProject* source, const YAML::Node& sceneNode);
        void finishRuntimeClone(SceneProject* runtime);
        // A load factory's first step: the session's scenes that load replaced (their scripts
        // unloaded) leave the game, so the stack is built anew as an exported build does
        void retireReplacedRuntimeScenes();
        // SceneManager's persistent scene factory while the session plays: a runtime scene of
        // the session named "DontDestroyOnLoad" (null when nothing plays)
        Scene* createPersistentRuntimeScene();
        // What DontDestroyOnLoad / MoveGameObjectToScene moved: the lists the editor shows
        // (authored GameObjects, the selection) follow
        void onPlayObjectsMoved(Scene* from, Scene* to, const std::unordered_map<Entity, Entity>& moved);

        // Play copies (the child scenes of the played scene run as copies, see PlaySession)
        // answer to ids of their own while the session lasts, so getScene(), selection,
        // the Hierarchy, the Inspector and commands reach them like any scene. Guarded by
        // its own mutex: getScene() runs under playSessionMutex in places.
        mutable std::mutex playRuntimeIdMutex;
        std::unordered_map<uint32_t, SceneProject*> playRuntimeIds;
        std::atomic<bool> hasPlayRuntimeIds{false};
        SceneProject* findPlayRuntimeScene(uint32_t sceneId) const;
        // Gives a Play copy its id (any thread)
        void assignPlayRuntimeId(SceneProject* runtime);
        // Takes it back before the copy goes: the copy has its source's id again (any thread)
        void releasePlayRuntimeId(SceneProject* runtime, uint32_t sourceSceneId);
        // What the editor kept for a Play copy id: selection, prefab instances, history
        void discardPlayRuntimeState(uint32_t runtimeId, uint32_t sourceSceneId, uint32_t mainSceneId);
        std::vector<SceneProject*> getPlayRuntimeScenesOf(uint32_t sceneId);
        // A selection change redraws the scene and the scenes it is an inline child of
        void markSelectionChanged(SceneProject* sceneProject);
        // The GameObjects a click and the box select from in a scene the Scene view draws:
        // the authored ones, and while it runs what the game made in it
        std::vector<Entity> getPickableEntities(const SceneProject* sceneProject) const;
        // The game's main camera, before the scene's scripts init (they read scene.camera)
        void setRuntimeCamera(const PlayRuntimeScene& entry);
        void prepareRuntimeScene(PlayRuntimeScene& entry);
        std::shared_ptr<PlaySession> buildRuntimeSceneStack(uint32_t sceneId, std::vector<size_t>& stackIndices);
        Entity getSceneCamera(const SceneProject* sceneProject) const;
        void cleanupPlaySession(const std::shared_ptr<PlaySession>& session);

        SceneRender* createSceneRender(SceneType type, Scene* scene) const;
        Entity createDefaultCamera(SceneType type, Scene* scene) const;
        AABB getEntityWorldAABB(Scene* scene, Entity entity, Scene* mainScene) const;
        AABB getEntityLocalAABB(Scene* scene, Entity entity) const;
        // sizeScene sizes the handles of points and lines; iconsDrawn: lights, cameras and
        // audio sources show icons in this view (only the view's own scene draws them)
        Entity findBestEntityByRay(const std::vector<Entity>& entities, Scene* scene, const Ray& ray, Scene* sizeScene, SceneType sceneType, float& distance, size_t& index, bool iconsDrawn = true) const;
        // the box select (R15): the BVH's frustum of the box, then every corner inside it; the
        // view's own scene (viewScene) takes its Layers filter
        bool selectEntitiesInRect(uint32_t sceneId, const std::vector<Entity>& entities, Scene* scene, const Matrix4& vpMatrix, Vector2 start, Vector2 end,
                                  const SceneProject* viewScene = nullptr);
        uint32_t selectedScene;
        uint32_t selectedSceneForProperties;

        using MaterialLinkKey = std::tuple<uint32_t, Entity, unsigned int>;
        struct MaterialLinkEntry {
            std::string filePath;
            std::string fileSha1;   // the version of the file the submesh shows, "" no file
            static constexpr const char* NOT_THE_FILES = "-";   // what it shows is not what the file has
        };

        std::filesystem::path projectPath;
        // isTempProject() cache
        mutable std::filesystem::path tempCheckPath;
        mutable bool tempCheckResult = false;
        // (a submesh of an open scene that names a .material file is linked to it: a copy, a paste, a prefab
        // instance or an undone delete gets its entry when findMaterialLink is first asked)
        mutable std::map<MaterialLinkKey, MaterialLinkEntry> materialFileLinks;
        const MaterialLinkEntry* findMaterialLink(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const;
        std::string shownMaterialVersion(EntityRegistry* registry, Entity entity, const Material& shown, const std::string& filePath) const;
        bool watchFiles = false;

        std::map<std::filesystem::path, Prefab> prefabAssets;

        // Parsed prefab files, reused while the file on disk keeps its time and size:
        // pasting a hundred instances parses the file once instead of per instance
        struct PrefabFileCache {
            std::filesystem::file_time_type writeTime{};
            std::uintmax_t size = 0;
            YAML::Node node;
            std::string sha1;
            MigrationResult migration;
        };
        std::map<std::filesystem::path, PrefabFileCache> prefabFileCache;
        // The file as loadPrefabFile keeps it. Reads the file alone, on any thread; throws as DocumentFiles::read
        static PrefabFileCache parsePrefabFile(const std::filesystem::path& fullPath);
        // What loadPrefabFile kept of the file is still what the disk has
        bool isPrefabFileCached(const std::filesystem::path& fullPath) const;
        // The parsed and migrated file (its migrations and a newer format go into the installed
        // load report each time); sha1, when given, receives the bytes' SHA-1
        // migrated: set when the file's version was older than this editor's (the returned node
        // is already in the current format: the file is written again on its next save)
        YAML::Node loadPrefabFile(const std::filesystem::path& fullPath, std::string* sha1 = nullptr, bool* migrated = nullptr);
        // getPrefabFileBase: the base each .prefab file names (empty: an original), by the
        // file's time and size, looked at again at most once a second
        struct PrefabBaseCache {
            std::filesystem::file_time_type writeTime{};
            std::uintmax_t size = 0;
            std::string baseGuid;
            std::filesystem::path basePath;
            std::chrono::steady_clock::time_point checked{};
        };
        std::map<std::filesystem::path, PrefabBaseCache> prefabBaseCache;
        std::vector<std::filesystem::path> standalonePrefabs;  // built without a scene instance

        // GUID <-> path of the prefab files (and later other asset types)
        AssetDatabase assetDatabase;
        // the walk of the disk refresh(scan) compares, an S06 Background job (R23) started when
        // the file watcher reports a change (S05: no poll); applied on the main thread
        jobs::Task<AssetDatabase::DiskScan> assetScan;
        // a watcher batch arrived: walk again (after the walk in flight, if any)
        bool assetScanRequested = false;
        void waitForAssetScan();
        // the scenes whose file does not hold their fresh id yet (giveSceneFileItsOwnId)
        std::map<uint32_t, AssetDatabase::Stillness> sceneIdsWaiting;
        // Found while resolving references (in the middle of an import), applied on refresh
        std::vector<AssetDatabase::Change> pendingAssetChanges;
        // what the last open found new since the session before; the first `openAssetChangesDone` applied
        std::vector<AssetDatabase::Change> openAssetChanges;
        size_t openAssetChangesDone = 0;
        // A tracked prefab file a read found gone before the database's walk did: the database
        // forgets it now (the file put back is then new to it, an Added that relinks the Missing
        // instances the read made), its removal waits for the next refresh
        void forgetGonePrefabFile(const std::filesystem::path& filepath);
        // Who references what (S04): closed files from disk, documents with unsaved edits from memory
        AssetIndex assetIndex;
        MissingAssetTracker missingAssets;
        // references whose path names another asset than their GUID, already logged (#348)
        std::set<std::string> assetRefConflictsLogged;
        // #998: references resolveRegistryAssetRefs took without a doubled assets folder (a count
        // the scene load reports)
        size_t doubledAssetPathsCorrected = 0;
        // S25: asset labels (in metas and in-file keys), this user's bookmarks, saved searches
        // and palette recents, and the index the asset search evaluates
        AssetLabels assetLabels;
        Organisation organisation;
        AssetSearchIndex assetSearchIndex;
        // Lua's Asset module (AssetMap) in the editor and its Play: answered by the database
        class EditorAssetResolver : public AssetMap::Resolver {
        public:
            explicit EditorAssetResolver(const Project* project) : project(project) {}
            ~EditorAssetResolver() override;
            bool findPath(const Guid& guid, std::string& path, AssetType& type) const override;
            Guid findGuid(const std::string& path) const override;
        private:
            const Project* project;
        };
        EditorAssetResolver assetResolver{&project};

        // What the database reports changed: moved prefabs get their new path everywhere in
        // memory, removed ones leave Missing Prefab instances behind, added ones relink them;
        // the .anim changes go to applyClipAssetChanges
        void applyAssetChanges(const std::vector<AssetDatabase::Change>& changes);
        // .anim files moved, added (copies, a delete undone), removed or edited outside the
        // editor: the references in memory follow the GUIDs, documents and players reload; a
        // moved model: the sub-clip entries taken from it name it again
        void applyClipAssetChanges(const std::vector<AssetDatabase::Change>& changes);
        // the clips, masks and models renamed while the project was closed: the controllers and montages naming
        // them get the new path, as when it happens with the project open. An Animator's override finds the clip
        // it replaces by the controller's text, so both have to say the same
        void relinkAnimatorFiles(const std::vector<AssetDatabase::Change>& moves);
        // The in-memory part of a prefab rename or move (a file or a directory): prefab assets,
        // scene and prefab PrefabComponents, scene prefab lists and the standalone list
        void remapPrefabPathsInMemory(const fs::path& oldRelative, const fs::path& newRelative);
        // Every instance of the prefab in the loaded scenes becomes a Missing Prefab
        // instance (its root and what the scene stored for it stay), then the asset is dropped
        void convertPrefabInstancesToMissing(const std::filesystem::path& filepath);
        void collectPrefabMemberIds(uint32_t sceneId, const PrefabInstance& instance, PrefabMemberIds& ids, size_t depth = 0) const;
        // A listed standalone prefab not loaded yet (its file came back)
        void loadStandalonePrefab(const std::filesystem::path& filepath);
        // The registry of a prefab file, read and upgraded (Prefab::loadRegistry), its scripts'
        // properties as the scripts declare them now
        bool readPrefabFile(const std::filesystem::path& filepath, Prefab& prefab);
        // updateScriptProperties' merge of one GameObject's scripts; owner names the scene or prefab in the log
        bool refreshScriptEntries(const std::string& owner, std::vector<ScriptEntry>& scripts, const std::string& inMemoryContent,
                                  const std::string& inMemoryPath, ScriptPropertyCache* cache);
        // Outer layers of the instance nested at registryRoot of `prefab`: its asset-level data
        // there, converted first when read from a file written before the real-root model
        PrefabInstanceData* nestedAssetLayer(Prefab& prefab, const std::filesystem::path& prefabPath, Entity registryRoot, Entity localRoot,
            SceneProject* sceneProject);
        // Prefab lists and the nested prefab references of a loaded prefab registry follow
        // their GUIDs (in memory only: the files keep the old path as a hint until saved)
        void resolveScenePrefabInfos(SceneProject& sceneProject);
        void resolveRegistryPrefabRefs(EntityRegistry* registry);
        // The generated source of a closed scene calls its prefabs by path-derived names:
        // one whose prefab moved, went or came back is written again (from its file)
        void invalidateClosedSceneSources(const std::function<bool(const PrefabSceneInfo&)>& affected);

        // FBX imports run on any thread but the main one (S98 D10: FbxImportQueue); their models
        // reload on the main one
        std::mutex fbxImportMutex;
        std::atomic<bool> fbxImportsPaused{false};
        std::set<std::filesystem::path> exportedImports; // FBX an export's scenes use, kept as they are
        std::set<std::filesystem::path> modelReloads; // FBX whose loaded models may be out of date
        std::set<std::filesystem::path> modelLoadRetries; // FBX whose import failed: their waiting loads run
        std::vector<std::string> modelReloadWarnings;   // noteModelReloadWarning's, not taken yet
        // what waits on the main thread for an FBX's import to end (whenModelImported)
        std::vector<std::pair<std::filesystem::path, std::function<void()>>> modelImportWaiters;
        std::chrono::steady_clock::time_point lastFbxImportCheck;
        static constexpr double fbxImportCheckIntervalSec = 1.0;
        // its job captures the project: ~Project waits for it before the members it uses go
        std::unique_ptr<FbxImportQueue> fbxImports;

        // Converts an FBX on the calling thread (FbxImportQueue's hook); true when its .glb is current
        bool convertFbxModel(const std::filesystem::path& fbxPath, bool force);
        // The engine's question for a model about to load (MeshSystem::setModelImportGate)
        bool isModelLoadWaiting(const std::string& filename);
        void queueModelReload(const std::filesystem::path& fbxPath);
        // Reloads the models loaded from an older import; false while one of them is still loading
        bool reloadModelFile(const std::filesystem::path& fbxPath, bool synchronous = false);
        // Applies the queued reloads and returns an FBX left waiting for a model still loading
        std::filesystem::path applyModelReloads(bool synchronous);
        // FBX files the loaded scenes use, with the scenes where a model of one is not loaded
        std::map<std::filesystem::path, std::vector<const SceneProject*>> collectSceneModelFiles() const;
        void updateSceneImports(SceneProject* sceneProject);

        std::string libName;

        template<typename T>
        T* findScene(uint32_t sceneId) const;

        void resetEngineConfigs(bool executeViewChanged);
        // Play: the project's texture and voxel settings of the platform whose quality is in effect
        void applyPlatformSettings();
        void beginPlayLoading();
        void endPlayLoading();
        void resetConfigs();
        // The Prefab Mode stages and the scenes, each with its Scene and SceneRender
        void deleteScenes();

        void updateScenePrefabs(SceneProject* sceneProject);
        void removePrefabInstanceTracking(uint32_t sceneId, Entity rootEntity);

        // removeEntityFromPrefab and addEntityToPrefab(recovery) on a registry entity: the
        // source instance is the one whose own copy destroyItself/createItself applies to
        NodeRecovery removeRegistryEntityFromPrefab(const std::filesystem::path& filepath, Entity registryEntity,
            uint32_t sourceSceneId, uint32_t sourceInstanceId, bool destroyItself);
        bool restoreRegistryEntityToPrefab(const std::filesystem::path& filepath, Entity registryParent, const NodeRecovery& recoveryData,
            uint32_t sceneId, uint32_t sourceInstanceId, bool createItself, std::unordered_map<Entity, Entity>* entityRemap,
            std::vector<Entity>* restoredEntities);
        // Creates in an instance the registry branch at registryEntity, less what the instance
        // removed, under its registry parent's GameObject and in Prefab order; preferredIds
        // (registry -> local pairs) are taken where free. Returns the members made, the top
        // first (nested instances not included); empty when its parent is absent.
        std::vector<PrefabEntityMember> instantiatePrefabBranch(SceneProject* sceneProject, const std::filesystem::path& filepath, uint32_t instanceId,
            Entity registryEntity, const std::vector<PrefabEntityMember>& preferredIds);
        // Puts a GameObject of an instance at its Prefab place among the siblings it holds
        void placeInPrefabOrder(SceneProject* sceneProject, const Prefab& prefab, const PrefabInstance& instance,
            Entity registryEntity, Entity localEntity, Entity localParent, bool keepWorldTransform);
        // Several instances of a scene reimported in a row (editor/project/PrefabReimportBatch.h)
        class PrefabReimportBatch;
        PrefabReimportBatch* reimportBatch = nullptr;
        // After a reimport: the list in Transform order, what has none where `order` had it
        static void placeReimported(SceneProject* sceneProject, const std::vector<Entity>& order);

        std::vector<SceneScriptSource> collectAllSceneCppScripts() const;
        // The prefabs of the build, sorted by path (PrefabManager ids are their positions +
        // 1, in Play and in the export alike): every prefab a scene instantiates or a script
        // property references, the standalone ones, and the prefabs those nest or reference
        // leaveUnread, when given, is asked before the file of a prefab that is not loaded is read:
        // true leaves it unread, so what only it nests or references may be missing
        std::vector<PrefabSceneInfo> collectAllPrefabs(const std::function<bool(const std::filesystem::path&)>& leaveUnread = {}) const;
        // Loads every prefab of the build, so their sources are generated
        void loadBuildPrefabs();
        // The prefabs the Prefab script properties of a registry reference (resolved paths)
        std::vector<std::filesystem::path> findScriptPrefabReferences(EntityRegistry* registry) const;
        // Lists them in the scene's prefabs (written in its file, read by the build)
        void addScriptPrefabReferences(SceneProject* sceneProject);
        // The C++ scripts of the build's prefabs, which no scene may hold an instance of
        void appendPrefabCppScripts(std::vector<SceneScriptSource>& scripts, std::unordered_set<std::string>& uniquePaths) const;

        // Play: a prefab instantiated by a script is copied from a template, imported once
        // per Play into a scene nobody sees (no YAML read per instance)
        struct PlayPrefabTemplate {
            std::vector<Entity> entities; // the root first, hierarchy order
        };
        std::unique_ptr<SceneProject> playTemplateProject;
        std::map<std::filesystem::path, PlayPrefabTemplate> playPrefabTemplates;
        const PlayPrefabTemplate* getPlayPrefabTemplate(const std::filesystem::path& prefabPath);
        void clearPlayPrefabTemplates();

        // edit mode (pause) or Play (!pause); playHold: a running Play's pause, which keeps the Text
        // Effects' pose instead of showing the plain text and leaves the Splines, Voxel Volumes and
        // Visual Effects in Play (Engine::setGameTimeHeld holds them)
        void pauseEngineScene(Scene* scene, bool pause, bool playHold = false) const;
        // a running Play's pause, resume and step: pauseEngineScene and the Animators
        void holdPlayScene(Scene* scene, bool hold) const;
        // Edit mode: every Vertex Animator previewing in an open scene or prefab stage goes back
        // to its start with Preview off (play, saves: vertex animation spec 3.6)
        void stopVertexAnimatorPreviews();

        void copyEngineApiToProject();
        void syncEngineApi(const std::function<void()>& progress);
        // whether the project's C++ or CMake names an engine library its scripts have no include
        // directory for (util/EngineApiSync.h)
        bool namesOtherEngineLibrary() const;
        // the snapshot holds every vendored library, not only those (the last sync)
        bool engineApiHasEveryLibrary = false;
        // Play starts its build on a worker, the other C++ builds start on the main thread
        std::mutex engineApiMutex;

        void registerSceneManager();
        // one scene of the project, as Play's SceneManager knows it (registerSceneManager)
        void registerPlayScene(SceneProject& sceneProject);
        SceneResources collectPlaySceneResources(uint32_t sceneId);
        void registerPrefabManager();

        SceneProject* findSceneProjectByScene(Scene* scene);

        static bool matchesRelativePath(const fs::path& relativeBase, const fs::path& currentPath);
        static bool matchesRelativeString(const fs::path& relativeBase, const std::string& currentPath);
        static std::vector<ChildSceneRef>::iterator findChildScene(std::vector<ChildSceneRef>& childScenes, uint32_t childSceneId);
        static std::vector<ChildSceneRef>::const_iterator findChildScene(const std::vector<ChildSceneRef>& childScenes, uint32_t childSceneId);
        static bool eraseChildSceneReference(std::vector<ChildSceneRef>& childScenes, uint32_t childSceneId);
        static bool remapRelativePath(const fs::path& oldRelative, const fs::path& newRelative,
                          const fs::path& currentPath, fs::path& updatedPath);
        static bool remapRelativeString(const fs::path& oldRelative, const fs::path& newRelative,
                        const std::string& currentPath, std::string& updatedPath);
        // Runs transform over every stored asset reference (component textures and cubemap
        // faces, model and sound filenames, text fonts), rewriting the value in place.
        static bool visitAssetPathsInRegistry(EntityRegistry* registry, const std::function<bool(std::string&)>& transform);
        // The Animation Player clips of visitAssetPathsInRegistry (their path and GUID are not an AssetRef)
        static bool visitClipPathsInRegistry(EntityRegistry* registry, const std::function<bool(std::string&)>& transform);
        // Same for Lua script entries; C++ ones are build inputs kept project-relative.
        static bool visitLuaPathsInRegistry(EntityRegistry* registry, const std::function<bool(std::string&)>& transform);
        bool visitAssetPathsInMaterialFiles(const std::function<bool(std::string&)>& transform,
                                            std::vector<std::filesystem::path>* changedFiles = nullptr,
                                            std::vector<std::filesystem::path>* failedFiles = nullptr, bool dryRun = false);
        // Reads every .material file of the project, calls visit on it and writes back the
        // ones visit changed (returns true for); `changedFiles` gets them, `failedFiles` the ones
        // that could not be written; dryRun writes nothing (changedFiles: what would be written)
        bool visitMaterialFiles(const std::function<bool(Material&)>& visit,
                                std::vector<std::filesystem::path>* changedFiles = nullptr,
                                std::vector<std::filesystem::path>* failedFiles = nullptr, bool dryRun = false);
        // planAssetRootChange and changeAssetRoots: one pass, applied or not
        AssetRootChange runAssetRootChange(const std::filesystem::path& newAssetsDir, const std::filesystem::path& newLuaDir,
                                           bool apply, bool refuseUnsavedBuffers);
        // writeProbe for the asset-root preflight (tests replace it)
        std::function<bool(const std::filesystem::path&)> assetRootWriteProbe;
        bool removeMissingChildSceneReferences(SceneProject& sceneProject);
        bool detachChildSceneFromParents(uint32_t childSceneId, const std::set<uint32_t>& skippedSceneIds);

        void destroyPlayCreatedEntities(SceneProject* sceneProject);
        void finalizeStart(SceneProject* mainSceneProject, std::vector<PlayRuntimeScene>& runtimeScenes);
        void finalizeStop(SceneProject* mainSceneProject, std::vector<PlayRuntimeScene> runtimeScenes,
                          const std::map<uint32_t, ProjectShaders::PlayedShaderKeys>& playShaderKeys);
        // the variants `entries` drew with, objects made during Play included, into
        // session.playShaderKeys (the DontDestroyOnLoad scene's under the played scene). At Stop those
        // they can draw with on another device too; not while the game runs, where that costs a frame
        void collectPlayShaderKeys(PlaySession& session, const std::vector<PlayRuntimeScene>& entries, bool atStop);
        void runPlayStartup(const std::shared_ptr<PlaySession>& session, uint32_t sceneId, const LocalBuildSettings& buildSettings);
        // What Play's startup reads of the scenes, taken on the main thread (preparePlayStartup)
        // for its worker thread, which then only compiles shaders and C++ scripts
        struct PlayStartupPrepared {
            enum class Status { Ready, Cancelled, Failed };
            Status status = Status::Failed;
            std::string message;      // Failed: for the console
            std::string alertTitle;   // Failed: an alert besides the console's message (none when empty)
            std::string alertMessage;
            YAML::Node snapshot;      // the played scene as Stop puts it back
            PlayPrefabState prefabState;
            std::set<Entity> entities; // alive before Play: anything else is the game's
            std::set<ShaderKey> shaderKeys;
            bool hasCppScripts = false;
        };
        // On the main thread: the scenes' script properties, saves and generated sources, the
        // runtime copies, the Play snapshot and the shader keys, all at one moment the editor
        // does not change them (MCP edits, other scenes' views, a scene opened or created)
        PlayStartupPrepared preparePlayStartup(const std::shared_ptr<PlaySession>& session, uint32_t sceneId);
        void failPlayStartup(const std::shared_ptr<PlaySession>& session, uint32_t sceneId, const std::string& message,
                     const std::string& alertTitle = "", const std::string& alertMessage = "");
        bool saveSceneFile(SceneProject* sceneProject, const std::filesystem::path& path, bool stopTransientPreviews = true,
                DegradedSavePolicy policy = DegradedSavePolicy::Refuse, SaveResult* outcome = nullptr);
        // A scene save in three steps (#1426): the file's text made on the main thread (everything
        // that reads or changes the editor: the prefab registry, the scene, the asset database),
        // its write (DocumentFiles::write alone: any thread), then what the written file means,
        // on the main thread again
        struct PreparedSceneSave;
        // The file holds what was read or written with that SHA-1, but for its line endings and for the
        // lines the editor writes in it on its own (assetio::rewriteOwnLines): a save keeps both
        bool isFileAsRead(const std::filesystem::path& path, const std::string& read) const;
        // (an absolute path; any thread). A file another program holds cannot be read for a while
        enum class FileSinceRead { AsRead, Changed, Unreadable };
        static FileSinceRead fileSinceRead(const std::filesystem::path& file, const std::string& read);
        // The scene's file is there and another program changed it since this session read or wrote it
        bool isSceneFileReplaced(const SceneProject& sceneProject) const;
        // Whether a save to `path` would write over such a file: then the Scene view's bar asks, and
        // the save is refused
        bool refuseReplacedSceneFile(SceneProject& sceneProject, const std::filesystem::path& path);
        // The same as a save starts, without reading a file that has the size and time it had (100 ms for
        // one of 5000 cubes, #1630): the write reads the file right before it replaces it
        // (PreparedSceneSave::writesOver), so a change those two do not show, or a later one, is refused then
        bool refuseSceneFileThatLooksReplaced(SceneProject& sceneProject, const std::filesystem::path& path);
        void refuseSceneSave(SceneProject& sceneProject);
        // The files beside the scene with unsaved edits in it (EditedAssetFiles): whether the save has to
        // wait for an answer about one. SaveAnyway answers Keep Mine for them
        bool refuseChangedAssetFiles(SceneProject& sceneProject, DegradedSavePolicy policy);
        // The files a Save Anyway writes over without a question (the scene's, those above and its prefabs
        // with changes): whether another program changed one. Each is asked about in the bar
        bool refuseFilesSaveAnywayWritesOver(SceneProject& sceneProject);
        // project.yaml on disk is another program's: the bar asks about it
        bool refuseReplacedProjectFile();
        // Adds these lines to project.yaml, nothing else of the project's; `what` names them in the log. False: the file stays as it was
        bool storeRootKeys(const std::vector<std::pair<std::string, std::string>>& added, const std::string& what);
        // The same for the file of an open prefab stage
        bool refuseReplacedPrefabStage(uint32_t sceneId);
        // A prefab with unsaved changes whose file another program wrote: the bar asks about it
        bool refuseReplacedPrefabFile(const std::filesystem::path& filepath);
        // `path` is the scene's own file (Save As writes another)
        bool savesOverItsFile(const SceneProject& sceneProject, const std::filesystem::path& path) const;
        bool prepareSceneSave(SceneProject* sceneProject, const std::filesystem::path& path, bool stopTransientPreviews,
                DegradedSavePolicy policy, SaveResult* outcome, PreparedSceneSave& prepared);
        static void writePreparedScene(PreparedSceneSave& prepared);
        bool finishSceneSave(SceneProject* sceneProject, const PreparedSceneSave& prepared, SaveResult* outcome);
        // After a scene's file is written: its tab, its cook for the project's build and the build's
        // files. A failure there is reported, the file stays written. `cookNow` false (a background
        // save's end, one frame): its cooked file goes and the cook pass makes it again (#1431)
        void afterSceneFileWritten(SceneProject* sceneProject, const std::string& oldFilepath, const std::filesystem::path& fullPath,
                                   bool cookNow);
        // Its file holds it now: not modified, stamped (savedAt), and its history learns it
        // (CommandHistory::markSaved, on the main thread): an undo of a step in the file leaves it
        // modified
        // savedAt: the save's stamp, taken when it was encoded (0: now)
        void markSceneSaved(SceneProject* sceneProject, uint64_t savedAt = 0);
        bool saveSceneForPlayStartup(SceneProject* sceneProject);
        bool writeSceneToPath(uint32_t sceneId, const std::filesystem::path& path, bool stopTransientPreviews = true,
                DegradedSavePolicy policy = DegradedSavePolicy::Refuse, SaveResult* outcome = nullptr);
        void applyFirstDrawSettings(SceneProject* sceneProject) const;
        // The project's own CMake build's content (<internal>/cooked): the scene (as `sceneId` when
        // not 0: a Play copy of it) and the build's prefabs, cooked as a build cooks them
        // `withPrefabs` false: the scene alone (a pass over many scenes cooks the prefabs once, after them)
        void writeCookedScene(SceneProject* sceneProject, uint32_t sceneId = 0, bool withPrefabs = true);
        // `body` with the scene as its file would hold it now (unsaved edits included), decoded into
        // a scratch scene: what a build cooks, nothing the editor's drawing or loading made in it.
        // False (with why) when it cannot be written: a save that would lose a GameObject.
        bool withAuthoredScene(SceneProject* source, const std::function<void(SceneProject& authored)>& body, std::string& error);
        // `written`: those the cook pass wrote already, a few a frame (their paths and GUIDs); the rest are
        // baked, cooked and written now
        void writeCookedPrefabs(const std::map<std::filesystem::path, std::string>* written = nullptr);
        // One of the build's: loaded, baked, cooked and written (false: it could not be read)
        bool writeCookedPrefab(const PrefabSceneInfo& prefab);
        // the cooked file of `sceneId`; no background save's cook is left for it then
        void writeCookedSceneFile(uint32_t sceneId, const std::vector<uint8_t>& bytes);
        void clearCookedScene(uint32_t sceneId);
        bool hasCookedScene(uint32_t sceneId) const;
        bool hasMissingCookedScenes() const;
        // Every scene without its cooked file, now (the script build's need); the pass a frame runs
        // (updateGeneratedSources) ends here first
        void writeMissingCookedScenes();
        // One scene cooked now (it could not be cooked: false), from its file when it has one
        bool cookMissingScene(SceneProject& sceneProject);
        // The scene as its file holds it, now, open or not (it could not be read or cooked: false)
        bool cookSceneFromItsFile(const SceneProject& sceneProject);
        // The pass's templates of these prefabs and of what they nest, until `spent`: false while
        // some are left for the next step
        bool prepareCookTemplates(std::vector<std::filesystem::path> prefabs, const std::function<bool()>& spent);
        // The pass's read of a prefab that is not loaded, started when there was none: false until it
        // ends. loadPrefabAsset then finds the file parsed
        bool readCookPrefab(const std::filesystem::path& path);
        // the prefabs the instances in a scene's GameObject node name
        void collectNodePrefabs(const YAML::Node& entityNode, std::vector<std::filesystem::path>& prefabs);
        // A scene's decode across steps, from its file (cooksFromItsFile) or from its text (one never
        // saved): its probe kept between frames under
        // a scene id of its own, so no lookup by a scene's id finds its prefab instances, and the
        // document it decodes (the decode writes the document's styles: it is the probe's alone)
        struct CookSlice {
            uint32_t sceneId = 0;                 // the scene cooked
            std::filesystem::path file;
            // from its file: the file as the pass's job read it; from its text (`authored`): the scene
            // as a save would write it, its text made when the slice began (withAuthoredScene's copy)
            jobs::Task<DocumentFile> read;
            bool authored = false;
            YAML::Node authoredRoot;
            std::unique_ptr<SceneProject> probe;
            size_t nextNode = 0;
            size_t nodes = 0;
            // set by clearCookedScene: what the decode reads changed (a prefab saved, its scene removed)
            bool invalidated = false;
            // the prefabs its instances hold, as the last step left them: one changed by anything
            // else before the next step (an edit, an undo, a reload) makes a scene that is half
            // before it and half after, so the decode starts again
            struct PrefabStamp {
                std::filesystem::path path;
                const Prefab* prefab = nullptr;
                const EntityRegistry* registry = nullptr;
                uint64_t modifiedSets = 0;
                uint64_t contentVersion = 0;
                bool operator==(const PrefabStamp& other) const {
                    return path == other.path && prefab == other.prefab && registry == other.registry &&
                           modifiedSets == other.modifiedSets && contentVersion == other.contentVersion;
                }
            };
            std::vector<PrefabStamp> prefabs;
        };
        // The cook pass updateGeneratedSources runs a step a frame, a few top-level GameObjects of a
        // scene a step (#515: one frame cooked every scene and, after each, every prefab; #1397), the
        // open and selected scenes first, then the build's
        struct CookPass {
            uint64_t id = 0;
            std::vector<uint32_t> queue;
            size_t next = 0;
            bool cookedAny = false;
            bool active = false;
            // the next scene cooked from its file: read, parsed and migrated on a Background job (it reads
            // nothing of the editor), then decoded and cooked here: what `readScene` was at `readFile`
            jobs::Task<DocumentFile> read;
            uint32_t readScene = 0;
            std::filesystem::path readFile;
            std::vector<PrefabSceneInfo> prefabs;         // the build's, written one a frame or more
            size_t nextPrefab = 0;
            bool prefabsListed = false;
            // those not loaded the last listing left to read, and those whose file was read for what it references
            std::vector<std::filesystem::path> unread;
            std::set<std::filesystem::path> refsRead;
            std::map<std::filesystem::path, std::string> written;   // so far, and the GUID each file is named after
            // cookedPrefabWrites when the first was written: a cook of the prefabs since (a prefab saved)
            // was of what they were then, and they are written again
            uint64_t writtenSince = 0;
            bool prefabsDone = false;   // game.json's list too: only the build files are left
            // the prefabs that went with a cooked scene, freed a few a step (#1602)
            std::vector<std::map<std::filesystem::path, Prefab>::node_type> unloaded;
            // the scene being decoded, closed or loaded, a few top-level GameObjects a step (#1397)
            std::unique_ptr<CookSlice> slice;
            // the prefabs' GameObjects as the scenes' decodes and the bakes take them, made before
            // them a few a step (#1443: one top-level instance of a large prefab was one long step)
            std::shared_ptr<PrefabImportTemplates> templates;
            // the files of the prefabs not loaded yet, read and parsed on Background jobs as the scenes'
            // are (#1578: a large one was one long step). An empty task: the file could not be read
            std::map<std::filesystem::path, jobs::Task<PrefabFileCache>> prefabReads;
            // its steps so far (getCookProgress): running values, so a pass that goes on (a scene
            // held) costs nothing more each frame. Each step's time is kept only for the test report
            // (JASPER_TEST_REPORT_COOK_STEPS when the pass started: its p99)
            size_t steps = 0;
            double longestStepMs = 0;
            double longestLoadedMs = 0;
            double longestClosedMs = 0;
            double longestBakeMs = 0;
            double lastStepMs = 0;
            size_t mostNodesInAStep = 0;
            size_t stepsSharingAFrame = 0;
            int lastFrame = -1;
            bool keepStepTimes = false;
            std::vector<double> stepMs;
            size_t nodesThisStep = 0;
            uint8_t workThisStep = 0;
            unsigned restarts = 0;
            // A slice dropped because what it read changed starts again only once the prefabs it
            // held have stayed as they are for COOK_QUIET_STEPS steps: a change made every frame (an
            // Inspector drag on a prefab, a script) holds that scene, at the back of the queue (the
            // others cook meanwhile), instead of decoding it again and again. By scene id
            struct Held {
                std::vector<std::filesystem::path> prefabs;
                std::vector<CookSlice::PrefabStamp> stamps;
                unsigned quietSteps = 0;
            };
            std::map<uint32_t, Held> held;
        };
        static constexpr unsigned COOK_QUIET_STEPS = 30;
        // what a step did (CookPass::workThisStep): CookLoaded, a loaded scene's text and its decode
        enum CookWork : uint8_t { CookLoaded = 1, CookClosed = 2, CookBake = 4, CookFinal = 8 };
        // the scene id of the cook pass's probe: no project scene has it, nor withAuthoredScene's,
        // instantiatePrefabPreview's or a Play copy's
        static constexpr uint32_t COOK_SLICE_SCENE_ID = 0xFFFFFF04u;
        // what a step of the pass spends beyond its first piece of work (a scene's node, a bake):
        // 10 ms, or JASPER_TEST_COOK_STEP_BUDGET_MS when a pass starts (a test's 0: a node a step)
        double cookStepBudgetMs = 10.0;
        CookPass cookPass;
        uint64_t cookPassCounter = 0;
        // writeCookedPrefabs calls so far
        uint64_t cookedPrefabWrites = 0;
        // the read of the queue's next scene cooked from its file, started when none is in flight for it
        void readNextCookScene();
        // A scene with a file: its unsaved edits are never in the cooked copy
        bool cooksFromItsFile(const SceneProject& sceneProject) const;
        // The scenes background saves left to the pass (#1431), until one is cooked: each cooks from
        // its file, what the save wrote, and never edits the person may still discard. A quit or a
        // project switch before that cooks them then (cookWhatSavesLeft): the project's own build
        // reads them
        std::set<uint32_t> cooksLeftBySaves;
        void cookWhatSavesLeft(bool discardPrefabs);
        // What a cook of a scene from its file reads, as one number: equal numbers, equal cooked files.
        // 0 when that cannot be told (the file list not vouched for, Excluded Folders, an assets or Lua
        // folder outside the project). Main thread
        uint64_t cookInputs() const;
        // The part of it that is no prefab's state in memory: the project's files but those `leftOut`
        // takes, `database` (a version of the asset database) and the Project Settings, saved or not
        uint64_t projectInputs(const std::function<bool(const std::string&)>& leftOut, uint64_t database) const;
        // cookInputs() when prepareScriptBuild last cooked each open scene (by scene id) and the build's
        // prefabs: equal now, their cooked files are current (#1489). A write of such a file by anything
        // else drops its entry. Of this session alone: the first script build cooks every open scene
        std::map<uint32_t, uint64_t> scriptBuildCooks;
        uint64_t scriptBuildPrefabs = 0;
        // The prefabs a cook read with changes their files did not have (their own cooked files and those
        // of the scenes that use them hold them): until the prefab is saved, whether the changes stay
        // or are undone. The session's end reads what their files hold and adds the scenes to cook
        // again: the project's own build keeps no discarded change. False when there are none
        std::set<std::filesystem::path> prefabsCookedUnsaved;
        void notePrefabsCookedUnsaved();
        bool discardPrefabsCookedUnsaved(std::set<uint32_t>& users);
        // One step of the slice of cookPass.queue[cookPass.next] (a closed or a loaded scene): started
        // from the pass's read or the loaded scene's text, a few nodes decoded, or the last ones and
        // the cook. True when the scene is done (`cooked`: and written); false when it goes on next
        // step or waits for its read
        bool stepCookSlice(SceneProject& sceneProject, const std::function<bool()>& spent, bool& cooked);
        // The slice's probe deleted and its prefab instances forgotten (a pass reset, Play, the
        // project closing, the script build's own cook). `inSteps`, the pass's own once a scene is
        // cooked: its document goes on a job and the prefabs no scene uses any more a few a step
        void dropCookSlice(bool inSteps = false);
        std::vector<CookSlice::PrefabStamp> stampCookSlicePrefabs() const;
        // the stamps of these prefabs as they are now (one gone: a stamp with no prefab)
        std::vector<CookSlice::PrefabStamp> stampPrefabs(const std::vector<std::filesystem::path>& paths) const;
        // A decoded closed scene cooked into the cache as `source`: what cookMissingScene and the
        // pass's slices do with their probe
        void cookDecodedScene(const SceneProject& source, SceneProject& probe);
        // A loaded scene's copy made as withAuthoredScene makes it (its text, decoded), cooked as
        // writeCookedScene cooks it: the pass's slices of a loaded scene
        void cookAuthoredScene(const SceneProject& source, SceneProject& authored);
        void startCookPass();
        void stepCookPass(double budgetMs);
        // main.cpp, CMakeLists.txt, scene_scripts.cpp and the cache's game.json
        void configureGenerator();
        void saveModifiedChildScenes(uint32_t sceneId, std::function<void(bool)> callback = nullptr);
        bool hasSceneUnsavedChangesImpl(uint32_t sceneId, std::unordered_set<uint32_t>& visited) const;
        void saveSceneListSequentially(std::vector<uint32_t> sceneIds, std::function<bool(uint32_t)> needsSave, std::function<void(bool)> callback);

        void collectInvolvedScenes(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds);
        void collectStartActiveScenes(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds);

        // forcedId: the id of the scene a file kept (create_scene overwrite), free in the project
        uint32_t createNewSceneInternal(std::string sceneName, SceneType type, uint32_t previousSceneId,
                                        uint32_t forcedId = NULL_PROJECT_SCENE);
        // removeScene; allowLast lets the project's only scene go while another takes its place
        void removeSceneInternal(uint32_t sceneId, bool allowLast);
        bool createProjectInDirectory(const std::filesystem::path& path, const std::string& projectName, bool deleteIfExists);

        // Above zero while a non-interactive API runs: alertUser() only logs
        int nonInteractiveDepth = 0;
        void alertUser(const std::string& title, const std::string& message);
        // a scene save that failed: logged, and alerted once with the reason (from the main thread)
        void reportSceneSaveFailure(const std::string& message);
        // A scene path given to a non-interactive API: absolute, normalized, inside the
        // project, ".scene" added when withExtension; empty (and `error` set) when invalid
        std::filesystem::path resolveScenePath(const std::filesystem::path& path, bool withExtension, std::string& error) const;
        // A scene about to close with unsaved changes, as `unsaved` says
        bool settleUnsavedScene(uint32_t sceneId, UnsavedChoice unsaved, std::string& error);

        // Restore the view state kept while a file was unreadable, put the scene back
        // at its listed position, and roll back what a failed load built. Reordering
        // invalidates pointers into scenes.
        void applyRetainedSceneState(SceneProject& sceneProject);
        void restoreUnresolvedScenePosition(const std::filesystem::path& filepath);
        void discardHalfLoadedScene(SceneProject* sceneProject, bool appended);

        void markReferencedSceneIdsPersisted(EntityRegistry* registry);
        bool clearEntityReferencesInScene(SceneProject& sceneProject, uint32_t sceneId);
        void purgeReferencesToScene(uint32_t sceneId);
        std::vector<std::filesystem::path> findProjectFiles(const std::function<bool(const std::string&)>& matches) const;
        // The project's files as findProjectFiles walks them, kept from the file watcher's journal
        // (main thread; another thread walks)
        std::unique_ptr<ProjectFileList> projectFileList;
        void startProjectFileList();
        // The project scripts' text, read again only when the journal says a file changed
        struct ScriptTexts {
            uint64_t listVersion = 0;
            bool valid = false;
            std::map<std::string, std::pair<uint64_t, std::string>> texts;   // relative -> {serial, text}
            std::map<std::string, bool> mentions;                            // scriptsMention's answers
        };
        mutable ScriptTexts scriptTexts;
        // What collectAllPrefabs reads of a prefab file it has not loaded (its nested prefabs and its
        // scripts' prefab properties, {guid, path} as written), by the file's size and time
        struct PrefabRefs {
            uint64_t size = 0;
            int64_t mtime = 0;
            std::vector<std::pair<std::string, std::string>> refs;
            // its C++ scripts {path, header, class} (appendPrefabCppScripts)
            std::vector<std::array<std::string, 3>> cppScripts;
        };
        mutable std::map<std::string, PrefabRefs> prefabRefsCache;
        // What was kept of the file, null when it changed since or nothing was (main thread)
        const PrefabRefs* findPrefabRefs(const std::filesystem::path& path) const;
        // Reads it (parsed already when loadPrefabFile has it) into `read`, or keeps it (main thread).
        // Null, and reported, when the file cannot be read
        const PrefabRefs* readPrefabRefs(const std::filesystem::path& path, PrefabRefs& read) const;
        // A prefab file as the shader keys read it (its linked .material files applied), kept while
        // the file and every .material file are unchanged (the file list's serials)
        struct ShaderKeyPrefabFile {
            uint64_t serial = 0;
            uint64_t materials = 0;
            Prefab prefab;
        };
        mutable std::map<std::string, std::shared_ptr<ShaderKeyPrefabFile>> shaderKeyPrefabFiles;
        uint64_t materialFilesKey() const;
        // The instances the shader keys read of the build's Prefab Variants and prefabs holding others
        // (gatherShaderKeyPrefabs), kept between saves: making them again was a third of a large scene's
        // save call (#1456). All go when anything they were made from may have changed: a wrong shader
        // list is worse than a slow save. Main thread
        struct ShaderKeyPreviews {
            // A prefab that was loaded when they were made
            struct LoadedPrefab {
                std::string sha1;
                // which load of it, when it held more than its file (0: as its file)
                uint64_t changedLoad = 0;
                uint64_t modifiedSets = 0;
                uint64_t contentVersion = 0;
                // loaded before the previews were (else they loaded it, from its file as it was then)
                bool before = false;
            };
            uint64_t inputs = 0;   // shaderKeyPreviewInputs()
            std::map<std::filesystem::path, LoadedPrefab> prefabs;
            // (shared: who gathered them reads them on after a later gathering drops them)
            std::map<std::filesystem::path, std::shared_ptr<Scene>> scenes;
        };
        mutable ShaderKeyPreviews shaderKeyPreviews;
        uint64_t shaderKeyPreviewInputs() const;
        bool shaderKeyPreviewsCurrent(uint64_t inputs) const;
        static ShaderKeyPreviews::LoadedPrefab stampShaderKeyPrefab(const Prefab& prefab);
        const std::map<std::string, std::pair<uint64_t, std::string>>& projectScriptTexts() const;
        // the list answers on the main thread; another thread (an export's) walks and reads
        bool usesProjectFileList() const;
        std::vector<std::string> readProjectScripts() const;
        void openSceneInternal(fs::path filepath, uint32_t sceneToClose);

        // The standalone build reads shaders from the editor cache (JASPERENGINE_SHADER_PATH)
        // and cannot compile: it runs anywhere, over the keys collectStandaloneShaderKeys read.
        void buildStandaloneShaderCache(const std::set<ShaderKey>& shaderKeys);

        // ---- S64: the cache of closed scenes' keys
        // What a closed scene's keys read besides its file: the prefabs every scene lists, the
        // files they and the collector read, the editor that computed them
        std::string shaderListContext() const;
        void loadShaderListCache();
        // Off the main thread, one at a time: what changes meanwhile goes with the next list
        void writeShaderListCache();
        std::filesystem::path shaderListCachePath() const;
        // What a closed scene needs, computed from its file: its keys (the file's, what its content
        // needs), the prefabs it lists and the terrain tiers it asks for, which become sceneProject's.
        // False with error when the file cannot be read as a scene.
        bool readClosedSceneShaderKeys(SceneProject& sceneProject, ShaderListCache::Entry& entry, bool& prefabsChanged, bool& tiersChanged, std::string& error,
                                       const ShaderKeyPrefabs* prefabs = nullptr);
        // After a save: the file holds these keys, so closing it reads nothing
        void rememberSavedShaderKeys(const SceneProject& sceneProject, const std::string& sha1);
        // Forgets the prefab assets a read brought in, which no scene has an instance of
        void forgetPrefabsLoadedSince(const std::set<std::filesystem::path>& loadedBefore);
        void setClosedScenePrefabs(SceneProject& sceneProject, const std::vector<std::string>& prefabs) const;

        // see getInspectedAsset()
        std::filesystem::path inspectedAsset;
        SceneProject* materialAssetScene = nullptr;
        // A build's settings snapshot (makeSettingsSnapshot): its setters keep their values and
        // apply nothing to the engine, the editor or the files of the project it was made from
        bool settingsSnapshot = false;
        std::vector<std::string> excludedFolders;
        // the predicate (ExcludedFolders, the watcher's) set from excludedFolders; rescan: what
        // already walked the project (asset database, watcher, auto-sync, search) starts again
        void applyExcludedFolders(bool rescan);
        // what the engine's SortingLayers holds for the open project, a snapshot's own (a Build
        // Profile's graphics.transparency_sort_* override)
        std::vector<SortingLayerInfo> snapshotSortingLayers;
        TransparencySortMode snapshotSortMode = TransparencySortMode::DEFAULT;
        Vector3 snapshotSortAxis = Vector3(0.0f, 1.0f, 0.0f);
    };

}
