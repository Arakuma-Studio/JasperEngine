// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "GameConfig.h"
#include <algorithm>

#include "DebugSettings.h"
#include "Exporter.h"
#include "Project.h"
#include "render/shadow/ShadowTiers.h"
#include "terrain/TerrainQuality.h"
#include "util/CppIdentifier.h"
#include "util/NativeNeeds.h"
#include "util/NativePlugins.h"
#include "voxel/VoxelProjectSettings.h"
#include "texture/TextureImportSettings.h"
#include "SaveGameSettings.h"
#include "Generator.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectSettings.h"
#include "project/ProjectCook.h"
#include "project/ProjectShaders.h"
#include "navigation/NavigationProjectSettings.h"

using namespace jasperengine;
using namespace jasperengine::editor;

player::PlayerConfig editor::cook::makeGameConfig(Project& project, const GameConfigTarget& target) {
    // the settings of a Build Profile's snapshot, else the project's; the scenes are the project's
    Project& settings = target.settings ? *target.settings : project;
    player::PlayerConfig game;
    const WindowSettings window = settings.settings().getWindowSettings();
    game.name = settings.getName().empty() ? target.fallbackName : settings.getName();
    if (target.platform) {
        const BuildPlatform platform = *target.platform;
        game.appId = platform == BuildPlatform::Android ? settings.settings().getAndroidProjectSettings().packageName
                   : platform == BuildPlatform::MacOS ? settings.settings().getMacOSProjectSettings().bundleIdentifier
                   : platform == BuildPlatform::IOS ? settings.settings().getIOSProjectSettings().bundleIdentifier
                   : target.fallbackName;
    }
    if (game.appId.empty()) game.appId = target.fallbackName;
    game.version = settings.settings().getAndroidProjectSettings().versionName;
    // the native plugins the build's platform has no code of
    const std::vector<NativePlugins::PluginInfo> plugins = NativePlugins::listPlugins(NativePlugins::scan(project.getProjectPath()));
    if (target.platform) {
        game.nativePlatformOnly = NativePlugins::platformOnlyPlugins(plugins, nativeRunningName(*target.platform));
    } else {
        for (const char* running : {"android", "ios", "macos", "macos-cmake", "web", "desktop"}) {
            std::map<std::string, std::string> only = NativePlugins::platformOnlyPlugins(plugins, running);
            if (!only.empty()) game.nativePlatformOnlyByTarget[running] = std::move(only);
        }
    }
    game.startScene = target.startScene != 0 ? target.startScene : project.getStartSceneId();
    for (const SceneProject& scene : project.getScenes()) {
        if (!scene.inBuild) continue;   // opened without being listed (S98 REQ-28)
        if (target.scenes && !target.scenes->count(scene.id)) continue;
        player::GameScene item;
        item.id = scene.id;
        item.name = scene.name;
        item.file = "scenes/" + std::to_string(scene.id) + ".jscn";
        project.cook().collectInvolvedScenesForExport(scene.id, item.involved);
        project.cook().collectStartActiveScenesForExport(scene.id, item.active);
        // (a scene the build leaves out because it cannot be read is no child of one it ships)
        if (target.scenes) {
            auto leftOut = [&target](uint32_t id) { return !target.scenes->count(id); };
            item.involved.erase(std::remove_if(item.involved.begin(), item.involved.end(), leftOut), item.involved.end());
            item.active.erase(std::remove_if(item.active.begin(), item.active.end(), leftOut), item.active.end());
        }
        game.scenes.push_back(std::move(item));
    }
    if (!game.findScene(game.startScene) && !game.scenes.empty()) game.startScene = game.scenes.front().id;
    for (const CookedPrefabInfo& prefab : target.prefabs) game.prefabs.push_back({prefab.guid, prefab.name, prefab.file});
    game.windowMode = static_cast<int>(window.mode);
    game.windowWidth = static_cast<int>(window.width);
    game.windowHeight = static_cast<int>(window.height);
    game.resizable = window.resizable;
    game.title = window.title.empty() ? game.name : window.title;
    game.vsync = settings.settings().isVSyncEnabled();
    const Exporter::WebSaveNames webNames = Exporter::webSaveNames(project, settings, false);
    // a project without a name is saved under the target's, as before
    game.storageId = project.getName().empty() && project.settings().getWebSaveFolder().empty() ? toIdentifier(game.name) : webNames.id;
    if (!target.platform || *target.platform == BuildPlatform::Web) game.olderStorageIds = webNames.older;
    game.userDataId = Exporter::desktopDataIdentifier(settings, project.getName());
    game.saveLocation = settings.settings().getSaveGameSettings().locationName();
    game.canvasWidth = settings.settings().getCanvasWidth();
    game.canvasHeight = settings.settings().getCanvasHeight();
    game.scaling = settings.settings().getScalingMode();
    game.pixelsPerUnit = settings.settings().getPixelsPerUnit();
    game.defaultFilterPoint = settings.settings().getDefaultFilterMode() == TextureFilterMode::Point;
    game.bitmapTextCacheMiB = settings.settings().getBitmapTextCacheMiB();
    game.uiDefaultFont = settings.settings().getUIDefaultFont();
    game.uiKeyboardAvoidance = settings.settings().isUIKeyboardAvoidance();
    game.textureStrategy = settings.settings().getTextureStrategy();
    game.canvasScaler = settings.settings().getUIScale();
    const LoadingSettings& loading = settings.settings().getLoadingSettings();
    game.loadingScene = loading.sceneId;
    game.loadingDelay = loading.delay;
    game.loadingTimeout = loading.timeout;
    game.asyncLoading = loading.asyncLoading;
    game.shaderLoadingBar = loading.shaderBar;
    game.particleWorldBudget = settings.settings().getParticleWorldBudget();
    game.maxDecals = settings.settings().getMaxDecals();
    const ThreadingProjectSettings& threading = settings.settings().getThreadingSettings();
    game.threading.workers = threading.workers;
    game.threading.reservedFrameWorkers = threading.reservedFrameWorkers;
    game.threading.ioThreads = threading.ioThreads;
    game.threading.webPumpBudgetMs = threading.webPumpBudgetMs;
    game.shaderCreation = settings.shaders().getShaderCreationSettings().engineSettings();
    game.atmosphereQuality = settings.settings().getAtmosphereQuality();
    game.foliageQuality = settings.settings().getFoliageQuality();
    game.foliageQualityUncapped = !settings.settings().isFoliageQualityDeclared();
    game.foliageDistanceScale = settings.settings().getFoliageDistanceScale();
    game.inputDeadzone = settings.settings().getInputDeadzone();
    game.vfxReduceFlashing = settings.settings().getVfxReduceFlashing();
    game.gamepadCursor = settings.settings().getGamepadCursorSettings();
    game.simulateTouchFromMouse = settings.settings().isSimulateTouchFromMouse();
    game.dragThreshold = settings.settings().getDragThreshold();
    game.linuxTouch = settings.settings().getLinuxTouch() == LinuxTouch::Touches;
    game.rawMouseDelta = settings.settings().isRawMouseDelta();
    game.androidMouseEvents = settings.settings().isAndroidMouseEvents();
    game.fixedTimestep = settings.settings().getFixedTimestep();
    game.maximumDeltaTime = settings.settings().getMaximumDeltaTime();
    game.smoothStartFrames = settings.settings().getSmoothStartFrames();
    game.sharedScriptModules = settings.settings().isSharedScriptModules();
    game.inputActions = settings.settings().getInputActionsEnginePath();
    game.navigation = settings.settings().getNavigationSettings().settings;
    game.voxelMaxDimension = settings.settings().getVoxelSettings().maxDimension;
    game.voxelCpuBudgetMB = settings.settings().getVoxelSettings().cpuBudgetMB;
    game.voxelMeshBudgetMB = settings.settings().getVoxelSettings().meshBudgetMB;
    const TextureProjectSettings& textures = settings.settings().getTextureSettings();
    for (size_t g = 0; g < 3; g++)
        game.textureDefaults[g] = {textures.textureQuality[g], textures.memoryBudgetMB[g], textures.lowMemoryFallback[g]};
    game.htmlUiMsaa = settings.settings().getHtmlUiMsaaSamples();
    game.glyphAtlasMiB = settings.settings().getHtmlUiRenderSettings().glyphAtlasMiB;
    game.sdfPrimitives = settings.settings().getHtmlUiRenderSettings().sdfPrimitives;
    game.transformAwareText = settings.settings().getHtmlUiRenderSettings().transformAwareText;
    game.imageCacheMiB = settings.settings().getHtmlUiRenderSettings().imageCacheMiB;
    game.mobilePbrTier = settings.settings().getMobilePbrTier();
    game.platformDefaults = settings.settings().getPlatformDefaults();
    game.dynamicBatching = settings.settings().isDynamicBatching();
    game.gpuInstancing = settings.settings().getDrawSubmissionSettings().gpuInstancing;
    game.lightMode = settings.settings().getLightMode();
    game.transitions = settings.settings().getTransitionDefaults();
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) game.shadowTiers[platform] = settings.settings().getShadowTier(platform);
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) game.shadowMemoryMiB[platform] = settings.settings().getShadowMemoryMiB(platform);
    game.device = settings.settings().getDeviceSettings();
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++)
        game.terrainQualityTiers[platform] = static_cast<int>(settings.settings().getTerrainQualityTier(platform));
    // the running export's (ProjectCook::beginTerrainExport), else all of them
    game.terrainShippedTiers = project.cook().getGeneratedTerrainTiers();
    game.tags = settings.settings().getTags();
    game.layerNames = settings.settings().getLayerNames();
    if (settings.settings().getSortingLayers().size() > 1) game.sortingLayers = settings.settings().getSortingLayers();
    game.transparencySortMode = settings.settings().getTransparencySortMode();
    game.transparencySortAxis = settings.settings().getTransparencySortAxis();
    for (int layer = 0; layer < MAX_LAYERS; layer++) {
        game.collision3D[layer] = settings.settings().getLayerCollisionMatrix3D()[layer];
        game.collision2D[layer] = settings.settings().getLayerCollisionMatrix2D()[layer];
    }
    game.queriesHitTriggers3D = settings.settings().getPhysicsQuerySettings().hitTriggers3D;
    game.queriesHitTriggers2D = settings.settings().getPhysicsQuerySettings().hitTriggers2D;
    game.newSceneContinuousChains = settings.settings().getPhysics2DNewSceneSettings().continuousChains;
    game.newSceneContinuousPairs = settings.settings().getPhysics2DNewSceneSettings().continuousPairs;
    const Physics3DWorldSettings& world = settings.settings().getPhysics3DWorldSettings();
    game.hasPhysics3DCapacity = true;
    game.maxBodies3D = world.maxBodies;
    game.maxBodyPairs3D = world.maxBodyPairs;
    game.maxContactConstraints3D = world.maxContactConstraints;
    game.shaderGlobals = settings.shaders().getShaderGlobals();

    const PlayerSettings player = settings.settings().getPlayerSettings();
    game.hasPlayerSettings = true;
    game.targetFrameRate = player.targetFrameRate;
    game.defaultLanguage = player.defaultLanguage;
    game.defaultOrientation = player.defaultOrientation;
    game.allowedOrientations = player.allowedOrientations;
    game.keepScreenOn = player.keepScreenOn;
    game.pauseOnFocusLoss = player.pauseOnFocusLoss;
    game.runInBackground = player.runInBackground;
    // the project has String Tables (an export names what it shipped instead)
    if (player.localization) game.localization = "l10n/manifest.json";
    game.allowInsecureHttp = settings.settings().getApplicationSettings().allowInsecureHttp;
    game.linuxApp = player.linuxApp;
    game.windowsApp = player.windowsApp;
    game.macosApp = player.macosApp;
    game.webApp = player.webApp;

    const PlayerLoggingSettings& logging = settings.settings().getPlayerLogging();
    game.logLevel = logging.level;
    game.logFile = logging.fileLog;
    game.logBacktrace = logging.backtrace;
    const PlayerCrashSettings& crash = settings.settings().getPlayerCrash();
    game.crashHandler = crash.enabled;
    game.crashLogTail = crash.includeLogTail;
    game.crashDumpWithHeap = crash.dumpWithHeap;
    game.hangWatchdog = crash.hangWatchdog;
    game.hangMs = crash.hangSeconds * 1000;
    game.crashWebOverlay = crash.webCrashOverlay;
    game.crashJournalBytes = crash.journalKiB * 1024;
    game.crashJournalEngineEvents = crash.journalEngineEvents;

    const DebugSettings& debug = settings.settings().getDebugSettings();
    game.hasDebugSettings = true;
    game.debugOverlayMode = debug.overlay == DebugSettings::Mode::AllBuilds ? player::PlayerConfig::BuildMode::Always
                          : debug.overlay == DebugSettings::Mode::Development ? player::PlayerConfig::BuildMode::Development
                          : player::PlayerConfig::BuildMode::Never;
    game.debugAllowLuaMode = debug.allowLua == DebugSettings::AllowLua::AllBuilds ? player::PlayerConfig::BuildMode::Always
                           : debug.allowLua == DebugSettings::AllowLua::Development ? player::PlayerConfig::BuildMode::Development
                           : player::PlayerConfig::BuildMode::Never;
    game.debugOverlay = debug.toOverlaySettings(false);
    game.debugDrawMode = debug.draw == DebugSettings::Mode::AllBuilds ? player::PlayerConfig::BuildMode::Always
                       : debug.draw == DebugSettings::Mode::Development ? player::PlayerConfig::BuildMode::Development
                       : player::PlayerConfig::BuildMode::Never;
    game.logEvents = debug.logEvents;
    game.logBufferSize = debug.logBufferSize;
    game.logStackTraces = debug.logStackTraces;
    game.consoleCommands = DebugSettingsNames::name(debug.consoleCommands);
    // Player > Saved Data
    game.saveGame = settings.settings().getSaveGameSettings().engineSettings();
    // Player > Bundles > Apply Updates (content-bundles R19)
    game.applyUpdates = settings.settings().getBundleApplyUpdates() == "when_mounted" ? player::PlayerConfig::ApplyUpdates::WhenMounted
                                                                          : player::PlayerConfig::ApplyUpdates::NextStart;

    // Project Settings > Audio, as Play applies them (ProjectSettings::setAudioSettings): the mixer by its
    // asset-relative path, which ships
    const AudioSettings& audio = settings.settings().getAudioSettings();
    game.audioMixer = audio.mixer;
    game.audioMaxRealVoices = audio.maxRealVoices;
    game.audioMaxVoices = audio.maxVoices;
    game.audioSeed = audio.seed;
    game.audioUnusedClipCacheMb = audio.unusedClipCacheMb;
    game.audioMusicGroup = audio.musicGroup;
    game.audioSampleRate = audio.sampleRate;
    game.audioOutputStage = audio.outputStage;
    game.audioIosSession = audio.iosSessionCategory;
    game.audioOtherApps = audio.otherApps;
    // Player > Microphone Usage Description: set, the game may use the microphone on every platform
    game.audioMicrophone = !settings.settings().getApplicationSettings().microphoneUsageDescription.empty();
    game.audioMicrophoneProcessing = settings.settings().getApplicationSettings().isMicrophoneVoiceProcessing();
    return game;
}
