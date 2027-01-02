// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The one-line accessors of Project and of its topic classes (project/ProjectModels.h and the others), out of the
// headers: one that shows no body needs none of the private part they read.

#include "Input.h"
#include "Project.h"
#include "project/ProjectImpl.h"

#include <algorithm>

namespace jasperengine::editor{

    std::vector<SceneScriptSource> ProjectScripts::getBuildCppScripts() const { return impl->collectAllSceneCppScripts(); }
    bool Project::isSettingsSnapshot() const { return impl->settingsSnapshot; }
    const std::string& Project::getLibName() const { return impl->libName; }
    void ProjectSettings::setDefaultPalette(const std::filesystem::path& palette) { impl->defaultPalette = palette; }
    std::filesystem::path& ProjectSettings::getDefaultPalette() { return impl->defaultPalette; }
    const std::filesystem::path& ProjectSettings::getDefaultPalette() const { return impl->defaultPalette; }
    void ProjectSettings::setSimulateTouchFromMouse(bool simulate) { impl->simulateTouchFromMouse = simulate; }
    bool ProjectSettings::isSimulateTouchFromMouse() const { return impl->simulateTouchFromMouse; }
    void ProjectSettings::setDragThreshold(std::optional<float> millimetres) {
        impl->dragThreshold = millimetres;
        if (millimetres) impl->dragThreshold = *millimetres > 0.0f ? std::min(*millimetres, Input::maxDragThreshold) : 0.0f;
    }
    float ProjectSettings::getDragThreshold() const { return impl->dragThreshold.value_or(0.0f); }
    bool ProjectSettings::isDragThresholdChosen() const { return impl->dragThreshold.has_value(); }
    void ProjectSettings::setLinuxTouch(LinuxTouch touch) { impl->linuxTouch = touch; }
    LinuxTouch ProjectSettings::getLinuxTouch() const { return impl->linuxTouch; }
    void ProjectSettings::setRawMouseDelta(bool raw, bool declared) { impl->rawMouseDelta = raw; impl->mouseDeltaDeclared = declared; }
    bool ProjectSettings::isRawMouseDelta() const { return impl->rawMouseDelta; }
    bool ProjectSettings::isMouseDeltaDeclared() const { return impl->mouseDeltaDeclared; }
    void ProjectSettings::setAndroidMouseEvents(std::optional<bool> enabled) { impl->androidMouseEvents = enabled; }
    bool ProjectSettings::isAndroidMouseEvents() const { return impl->androidMouseEvents.value_or(false); }
    bool ProjectSettings::isAndroidMouseEventsSet() const { return impl->androidMouseEvents.has_value(); }
    void ProjectSettings::setFixedTimestep(double seconds) { impl->fixedTimestep = seconds; }
    double ProjectSettings::getFixedTimestep() const { return impl->fixedTimestep; }
    void ProjectSettings::setMaximumDeltaTime(double seconds) { impl->maximumDeltaTime = seconds; }
    double ProjectSettings::getMaximumDeltaTime() const { return impl->maximumDeltaTime; }
    void ProjectSettings::setSmoothStartFrames(int frames) { impl->smoothStartFrames = frames; }
    int ProjectSettings::getSmoothStartFrames() const { return impl->smoothStartFrames; }
    const pixelart::PixelArtSettings& ProjectSettings::getPixelArtSettings() const { return impl->pixelArtSettings; }
    TextureFilterMode ProjectSettings::getDefaultFilterMode() const { return impl->defaultFilterMode; }
    const std::string& ProjectSettings::getUIDefaultFont() const { return impl->uiDefaultFont; }
    void ProjectSettings::setUIKeyboardAvoidance(std::optional<bool> enabled) { impl->uiKeyboardAvoidance = enabled; }
    bool ProjectSettings::isUIKeyboardAvoidance() const { return impl->uiKeyboardAvoidance.value_or(false); }
    bool ProjectSettings::isUIKeyboardAvoidanceSet() const { return impl->uiKeyboardAvoidance.has_value(); }
    bool ProjectSettings::isTerrainQualityWritten() const { return impl->terrainQualityWritten; }
    void ProjectSettings::setTerrainQualityWritten(bool written) { impl->terrainQualityWritten = written; }
    void ProjectSettings::setShipAllTerrainTiers(bool ship) { impl->shipAllTerrainTiers = ship; }
    bool ProjectSettings::isShipAllTerrainTiers() const { return impl->shipAllTerrainTiers; }
    void ProjectSettings::setCompressTerrainLayers(bool compress) { impl->compressTerrainLayers = compress; }
    bool ProjectSettings::isCompressTerrainLayers() const { return impl->compressTerrainLayers; }
    const std::vector<std::string>& ProjectSettings::getExcludedFolders() const { return impl->excludedFolders; }
    void ProjectSettings::setChangedPropertyDefaults(ChangedPropertyDefaults mode) { impl->changedPropertyDefaults = mode; }
    ChangedPropertyDefaults ProjectSettings::getChangedPropertyDefaults() const { return impl->changedPropertyDefaults; }
    bool ProjectSettings::followsPropertyDefaults() const { return impl->changedPropertyDefaults == ChangedPropertyDefaults::Follow; }
    void ProjectSettings::setSharedScriptModules(bool shared) { impl->sharedScriptModules = shared; }
    bool ProjectSettings::isSharedScriptModules() const { return impl->sharedScriptModules; }
    const Physics2DNewSceneSettings& ProjectSettings::getPhysics2DNewSceneSettings() const { return impl->physics2DNewScenes; }
    void Project::setAssetRootWriteProbe(std::function<bool(const std::filesystem::path&)> probe) { impl->assetRootWriteProbe = std::move(probe); }
    const VcsProjectSettings& ProjectSettings::getVcsProjectSettings() const { return impl->vcsProjectSettings; }
    bool ProjectSettings::isDevelopmentBuild() const { return impl->developmentBuild; }
    void ProjectSettings::setDevelopmentBuild(bool enabled) { impl->developmentBuild = enabled; }
    bool ProjectSettings::isIncludeTests() const { return impl->includeTests; }
    void ProjectSettings::setIncludeTests(bool enabled) { impl->includeTests = enabled; }
    const std::string& ProjectSettings::getBuildMethod() const { return impl->buildMethod; }
    void ProjectSettings::setBuildMethod(const std::string& method) { impl->buildMethod = method; }
    const std::string& ProjectSettings::getEngineLibrary() const { return impl->engineLibrary; }
    void ProjectSettings::setEngineLibrary(const std::string& mode) { impl->engineLibrary = mode; }
    bool ProjectSettings::isPackContent() const { return impl->packContent; }
    void ProjectSettings::setPackContent(bool enabled) { impl->packContent = enabled; }
    bool ProjectSettings::isStripEngineCode() const { return impl->stripEngineCode; }
    const std::vector<std::string>& ProjectSettings::getAlwaysIncludeModules() const { return impl->alwaysIncludeModules; }
    void ProjectSettings::setAlwaysIncludeModules(const std::vector<std::string>& modules) { impl->alwaysIncludeModules = modules; }
    void ProjectSettings::setStripEngineCode(bool enabled) { impl->stripEngineCode = enabled; }
    bool ProjectSettings::isProtectContent() const { return impl->protectContent; }
    void ProjectSettings::setProtectContent(bool enabled) { impl->protectContent = enabled; }
    bool ProjectSettings::isStripLuaLineNumbers() const { return impl->stripLuaLineNumbers; }
    void ProjectSettings::setStripLuaLineNumbers(bool enabled) { impl->stripLuaLineNumbers = enabled; }
    const std::string& ProjectSettings::getBundleApplyUpdates() const { return impl->bundleApplyUpdates; }
    void ProjectSettings::setBundleApplyUpdates(const std::string& mode) { impl->bundleApplyUpdates = mode; }
    const std::vector<SizeBudgetRow>& ProjectSettings::getSizeBudgets() const { return impl->sizeBudgets; }
    void ProjectSettings::setSizeBudgets(const std::vector<SizeBudgetRow>& rows) { impl->sizeBudgets = rows; }
    bool ProjectSettings::isSizeBudgetFail() const { return impl->sizeBudgetFail; }
    void ProjectSettings::setSizeBudgetFail(bool fail) { impl->sizeBudgetFail = fail; }
    const std::vector<shadercost::TargetGpu>& ProjectSettings::getShaderCostGpus() const { return impl->shaderCostGpus; }
    void ProjectSettings::setShaderCostGpus(const std::vector<shadercost::TargetGpu>& gpus) { impl->shaderCostGpus = gpus; }
    shadercost::BudgetAction ProjectSettings::getShaderCostBuildAction() const { return impl->shaderCostBuildAction; }
    void ProjectSettings::setShaderCostBuildAction(shadercost::BudgetAction action) { impl->shaderCostBuildAction = action; }
    const AssetStrippingSettings& ProjectSettings::getAssetStripping() const { return impl->assetStripping; }
    void ProjectSettings::setAssetStripping(const AssetStrippingSettings& settings) { impl->assetStripping = settings; }
    const std::vector<DefaultPreset>& ProjectSettings::getPresetManager() const { return impl->presetManager; }
    void ProjectSettings::setPresetManager(const std::vector<DefaultPreset>& rows) { impl->presetManager = rows; }
    double ProjectSettings::getDownloadBudgetMB(ModelFamily family) const { return impl->downloadBudgetMB[(size_t)family]; }
    void ProjectSettings::setDownloadBudgetMB(ModelFamily family, double megabytes) { impl->downloadBudgetMB[(size_t)family] = megabytes; }
    uint8_t ProjectSettings::getTargetPlatforms() const { return impl->targetPlatforms; }
    bool ProjectSettings::isTargetPlatform(BuildPlatform platform) const { return (impl->targetPlatforms & targetPlatformBit(platform)) != 0; }
    const std::string& ProjectSettings::getSpriteAtlasMode() const { return impl->spriteAtlasMode; }
    void ProjectCook::collectInvolvedScenesForExport(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds) {
        impl->collectInvolvedScenes(sceneId, involvedSceneIds);
    }
    void ProjectCook::collectStartActiveScenesForExport(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds) {
        impl->collectStartActiveScenes(sceneId, activeSceneIds);
    }
    LocalizationSettings& ProjectSettings::getLocalizationSettings() { return impl->localizationSettings; }
    const LocalizationSettings& ProjectSettings::getLocalizationSettings() const { return impl->localizationSettings; }
    DialogueSettings& ProjectSettings::getDialogueSettings() { return impl->dialogueSettings; }
    const DialogueSettings& ProjectSettings::getDialogueSettings() const { return impl->dialogueSettings; }
    const ParticleQaSettings& ProjectSettings::getParticleQaSettings() const { return impl->particleQa; }
    void ProjectSettings::setParticleQaSettings(const ParticleQaSettings& settings) { impl->particleQa = settings; }
    const procmat::ProcMatQaSettings& ProjectSettings::getProcMatQaSettings() const { return impl->procMatQa; }
    void ProjectSettings::setProcMatQaSettings(const procmat::ProcMatQaSettings& settings) { impl->procMatQa = settings; }
    const vfxedit::VfxQaSettings& ProjectSettings::getVfxQaSettings() const { return impl->vfxQa; }
    void ProjectSettings::setVfxQaSettings(const vfxedit::VfxQaSettings& settings) { impl->vfxQa = settings; }
    float ProjectSettings::getVfxReduceFlashing() const { return impl->vfxReduceFlashing; }
    ScriptBreakpoints& ProjectScripts::getScriptBreakpoints() { return *impl->scriptBreakpoints; }
    const ScriptBreakpoints& ProjectScripts::getScriptBreakpoints() const { return *impl->scriptBreakpoints; }
    const TitleArtProjectSettings& ProjectSettings::getTitleArtSettings() const { return impl->titleArtSettings; }
    void ProjectSettings::setTitleArtSettings(const TitleArtProjectSettings& settings) { impl->titleArtSettings = settings; }
    uint64_t ProjectSettings::getTerrainEditorSettingsGeneration() const { return impl->terrainEditorSettingsGeneration; }
    const VoxelProjectSettings& ProjectSettings::getVoxelSettings() const { return impl->voxelSettings; }
    uint64_t Project::getRefusedProjectFileSaves() const { return impl->refusedProjectFileSaves; }
    void Project::setSkipWorkspaceTabs(bool skip) { impl->skipWorkspaceTabs = skip; }
    bool Project::takeSkipWorkspaceTabs() { const bool skip = impl->skipWorkspaceTabs; impl->skipWorkspaceTabs = false; return skip; }
    void Project::setReadOnlyAssets(bool readOnly) { impl->readOnlyAssets = readOnly; }
    const LoadReport& Project::getProjectLoadReport() const { return impl->projectLoadReport; }
    ProjectNotices& Project::getNotices() { return impl->notices; }
    bool ProjectCook::isCookPassActive() const { return impl->cookPass.active; }
    void Project::setWatchFiles(bool watch) { impl->watchFiles = watch; }
    AssetIndex& Project::getAssetIndex() { return impl->assetIndex; }
    const AssetIndex& Project::getAssetIndex() const { return impl->assetIndex; }
    AssetLabels& Project::getAssetLabels() { return impl->assetLabels; }
    const AssetLabels& Project::getAssetLabels() const { return impl->assetLabels; }
    Organisation& Project::getOrganisation() { return impl->organisation; }
    const Organisation& Project::getOrganisation() const { return impl->organisation; }
    ProjectFileList* Project::getProjectFileList() const { return impl->projectFileList.get(); }
    void Project::setMaterialAssetScene(SceneProject* sceneProject) { impl->materialAssetScene = sceneProject; }
    size_t Project::getOpenAssetChangesLeft() const { return impl->openAssetChanges.size() - impl->openAssetChangesDone; }
    size_t Project::getOpenAssetChangesTotal() const { return impl->openAssetChanges.size(); }
    AssetDatabase& Project::getAssetDatabase() { return impl->assetDatabase; }
    const AssetDatabase& Project::getAssetDatabase() const { return impl->assetDatabase; }
    const std::set<std::filesystem::path>& ProjectPrefabs::getReplacedPrefabs() const { return impl->replacedPrefabs; }
    uint64_t ProjectPrefabs::getRefusedPrefabFileSaves() const { return impl->refusedPrefabFileSaves; }
    uint64_t Project::getRefusedChangedSaves() const { return impl->refusedChangedSaves; }
    size_t ProjectPrefabs::getPrefabStageCount() const { return impl->prefabStages.size(); }
    PrefabStage* ProjectPrefabs::getPrefabStageAt(size_t index) { return index < impl->prefabStages.size() ? impl->prefabStages[index].get() : nullptr; }
    bool ProjectPrefabs::isPrefabAutoSave() const { return impl->prefabAutoSave; }
    void ProjectPrefabs::setPrefabAutoSave(bool autoSave) { impl->prefabAutoSave = autoSave; }
    PrefabContextVisibility ProjectPrefabs::getPrefabContextVisibility() const { return impl->prefabContextVisibility; }
    bool ProjectScripts::hasCppPlayLibrary() const { return impl->conector.isLibraryConnected(); }
    void ProjectScripts::cancelCppReload() { if (impl->cppReload.running) impl->generator.cancelBuild(); }
    size_t ProjectScripts::getClosedSceneScriptReads() const { return impl->closedSceneScriptReads; }
    const PlaySaveReport& Project::getPlaySaveReport() const { return impl->playSaveReport; }
    ProjectModels& Project::models() { return impl->models; }
    const ProjectModels& Project::models() const { return impl->models; }
    Project& ProjectModels::facade() { return impl->facade(); }
    const Project& ProjectModels::facade() const { return impl->facade(); }
    ProjectPrefabs& Project::prefabs() { return impl->prefabs; }
    const ProjectPrefabs& Project::prefabs() const { return impl->prefabs; }
    Project& ProjectPrefabs::facade() { return impl->facade(); }
    const Project& ProjectPrefabs::facade() const { return impl->facade(); }
    ProjectSettings& Project::settings() { return impl->settings; }
    const ProjectSettings& Project::settings() const { return impl->settings; }
    Project& ProjectSettings::facade() { return impl->facade(); }
    const Project& ProjectSettings::facade() const { return impl->facade(); }
    ProjectCook& Project::cook() { return impl->cook; }
    const ProjectCook& Project::cook() const { return impl->cook; }
    Project& ProjectCook::facade() { return impl->facade(); }
    const Project& ProjectCook::facade() const { return impl->facade(); }
    ProjectScripts& Project::scripts() { return impl->scripts; }
    const ProjectScripts& Project::scripts() const { return impl->scripts; }
    Project& ProjectScripts::facade() { return impl->facade(); }
    const Project& ProjectScripts::facade() const { return impl->facade(); }
    ProjectShaders& Project::shaders() { return impl->shaders; }
    const ProjectShaders& Project::shaders() const { return impl->shaders; }
    Project& ProjectShaders::facade() { return impl->facade(); }
    const Project& ProjectShaders::facade() const { return impl->facade(); }

}
