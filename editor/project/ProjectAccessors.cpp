// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's one-line accessors, in the header's order. Out of Project.h, which about 800 sources read:
// a header that shows no body needs none of the private part they read.

#include "Project.h"
#include "project/ProjectImpl.h"

namespace jasperengine::editor{

    std::vector<SceneScriptSource> Project::getBuildCppScripts() const { return impl->collectAllSceneCppScripts(); }
    bool Project::isSettingsSnapshot() const { return impl->settingsSnapshot; }
    const std::string& Project::getLibName() const { return impl->libName; }
    void Project::setDefaultPalette(const std::filesystem::path& palette) { impl->defaultPalette = palette; }
    std::filesystem::path& Project::getDefaultPalette() { return impl->defaultPalette; }
    const std::filesystem::path& Project::getDefaultPalette() const { return impl->defaultPalette; }
    void Project::setSimulateTouchFromMouse(bool simulate) { impl->simulateTouchFromMouse = simulate; }
    bool Project::isSimulateTouchFromMouse() const { return impl->simulateTouchFromMouse; }
    void Project::setFixedTimestep(double seconds) { impl->fixedTimestep = seconds; }
    double Project::getFixedTimestep() const { return impl->fixedTimestep; }
    void Project::setMaximumDeltaTime(double seconds) { impl->maximumDeltaTime = seconds; }
    double Project::getMaximumDeltaTime() const { return impl->maximumDeltaTime; }
    void Project::setSmoothStartFrames(int frames) { impl->smoothStartFrames = frames; }
    int Project::getSmoothStartFrames() const { return impl->smoothStartFrames; }
    const pixelart::PixelArtSettings& Project::getPixelArtSettings() const { return impl->pixelArtSettings; }
    TextureFilterMode Project::getDefaultFilterMode() const { return impl->defaultFilterMode; }
    const std::string& Project::getUIDefaultFont() const { return impl->uiDefaultFont; }
    bool Project::isTerrainQualityWritten() const { return impl->terrainQualityWritten; }
    void Project::setTerrainQualityWritten(bool written) { impl->terrainQualityWritten = written; }
    void Project::setShipAllTerrainTiers(bool ship) { impl->shipAllTerrainTiers = ship; }
    bool Project::isShipAllTerrainTiers() const { return impl->shipAllTerrainTiers; }
    void Project::setCompressTerrainLayers(bool compress) { impl->compressTerrainLayers = compress; }
    bool Project::isCompressTerrainLayers() const { return impl->compressTerrainLayers; }
    const std::vector<std::string>& Project::getExcludedFolders() const { return impl->excludedFolders; }
    void Project::setChangedPropertyDefaults(ChangedPropertyDefaults mode) { impl->changedPropertyDefaults = mode; }
    ChangedPropertyDefaults Project::getChangedPropertyDefaults() const { return impl->changedPropertyDefaults; }
    bool Project::followsPropertyDefaults() const { return impl->changedPropertyDefaults == ChangedPropertyDefaults::Follow; }
    void Project::setSharedScriptModules(bool shared) { impl->sharedScriptModules = shared; }
    bool Project::isSharedScriptModules() const { return impl->sharedScriptModules; }
    const Physics2DNewSceneSettings& Project::getPhysics2DNewSceneSettings() const { return impl->physics2DNewScenes; }
    void Project::setAssetRootWriteProbe(std::function<bool(const std::filesystem::path&)> probe) { impl->assetRootWriteProbe = std::move(probe); }
    const VcsProjectSettings& Project::getVcsProjectSettings() const { return impl->vcsProjectSettings; }
    bool Project::isDevelopmentBuild() const { return impl->developmentBuild; }
    void Project::setDevelopmentBuild(bool enabled) { impl->developmentBuild = enabled; }
    bool Project::isIncludeTests() const { return impl->includeTests; }
    void Project::setIncludeTests(bool enabled) { impl->includeTests = enabled; }
    const std::string& Project::getBuildMethod() const { return impl->buildMethod; }
    void Project::setBuildMethod(const std::string& method) { impl->buildMethod = method; }
    const std::string& Project::getEngineLibrary() const { return impl->engineLibrary; }
    void Project::setEngineLibrary(const std::string& mode) { impl->engineLibrary = mode; }
    bool Project::isPackContent() const { return impl->packContent; }
    void Project::setPackContent(bool enabled) { impl->packContent = enabled; }
    bool Project::isStripEngineCode() const { return impl->stripEngineCode; }
    const std::vector<std::string>& Project::getAlwaysIncludeModules() const { return impl->alwaysIncludeModules; }
    void Project::setAlwaysIncludeModules(const std::vector<std::string>& modules) { impl->alwaysIncludeModules = modules; }
    void Project::setStripEngineCode(bool enabled) { impl->stripEngineCode = enabled; }
    bool Project::isProtectContent() const { return impl->protectContent; }
    void Project::setProtectContent(bool enabled) { impl->protectContent = enabled; }
    bool Project::isStripLuaLineNumbers() const { return impl->stripLuaLineNumbers; }
    void Project::setStripLuaLineNumbers(bool enabled) { impl->stripLuaLineNumbers = enabled; }
    const std::string& Project::getBundleApplyUpdates() const { return impl->bundleApplyUpdates; }
    void Project::setBundleApplyUpdates(const std::string& mode) { impl->bundleApplyUpdates = mode; }
    const std::vector<SizeBudgetRow>& Project::getSizeBudgets() const { return impl->sizeBudgets; }
    void Project::setSizeBudgets(const std::vector<SizeBudgetRow>& rows) { impl->sizeBudgets = rows; }
    bool Project::isSizeBudgetFail() const { return impl->sizeBudgetFail; }
    void Project::setSizeBudgetFail(bool fail) { impl->sizeBudgetFail = fail; }
    const AssetStrippingSettings& Project::getAssetStripping() const { return impl->assetStripping; }
    void Project::setAssetStripping(const AssetStrippingSettings& settings) { impl->assetStripping = settings; }
    const std::vector<DefaultPreset>& Project::getPresetManager() const { return impl->presetManager; }
    void Project::setPresetManager(const std::vector<DefaultPreset>& rows) { impl->presetManager = rows; }
    double Project::getDownloadBudgetMB(ModelFamily family) const { return impl->downloadBudgetMB[(size_t)family]; }
    void Project::setDownloadBudgetMB(ModelFamily family, double megabytes) { impl->downloadBudgetMB[(size_t)family] = megabytes; }
    uint8_t Project::getTargetPlatforms() const { return impl->targetPlatforms; }
    bool Project::isTargetPlatform(BuildPlatform platform) const { return (impl->targetPlatforms & targetPlatformBit(platform)) != 0; }
    const std::string& Project::getSpriteAtlasMode() const { return impl->spriteAtlasMode; }
    void Project::collectInvolvedScenesForExport(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds) {
            impl->collectInvolvedScenes(sceneId, involvedSceneIds);
        }
    void Project::collectStartActiveScenesForExport(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds) {
            impl->collectStartActiveScenes(sceneId, activeSceneIds);
        }
    LocalizationSettings& Project::getLocalizationSettings() { return impl->localizationSettings; }
    const LocalizationSettings& Project::getLocalizationSettings() const { return impl->localizationSettings; }
    DialogueSettings& Project::getDialogueSettings() { return impl->dialogueSettings; }
    const DialogueSettings& Project::getDialogueSettings() const { return impl->dialogueSettings; }
    const ParticleQaSettings& Project::getParticleQaSettings() const { return impl->particleQa; }
    void Project::setParticleQaSettings(const ParticleQaSettings& settings) { impl->particleQa = settings; }
    const procmat::ProcMatQaSettings& Project::getProcMatQaSettings() const { return impl->procMatQa; }
    void Project::setProcMatQaSettings(const procmat::ProcMatQaSettings& settings) { impl->procMatQa = settings; }
    const vfxedit::VfxQaSettings& Project::getVfxQaSettings() const { return impl->vfxQa; }
    void Project::setVfxQaSettings(const vfxedit::VfxQaSettings& settings) { impl->vfxQa = settings; }
    float Project::getVfxReduceFlashing() const { return impl->vfxReduceFlashing; }
    ScriptBreakpoints& Project::getScriptBreakpoints() { return *impl->scriptBreakpoints; }
    const ScriptBreakpoints& Project::getScriptBreakpoints() const { return *impl->scriptBreakpoints; }
    const TitleArtProjectSettings& Project::getTitleArtSettings() const { return impl->titleArtSettings; }
    void Project::setTitleArtSettings(const TitleArtProjectSettings& settings) { impl->titleArtSettings = settings; }
    uint64_t Project::getTerrainEditorSettingsGeneration() const { return impl->terrainEditorSettingsGeneration; }
    const VoxelProjectSettings& Project::getVoxelSettings() const { return impl->voxelSettings; }
    uint64_t Project::getRefusedProjectFileSaves() const { return impl->refusedProjectFileSaves; }
    void Project::setSkipWorkspaceTabs(bool skip) { impl->skipWorkspaceTabs = skip; }
    bool Project::takeSkipWorkspaceTabs() { const bool skip = impl->skipWorkspaceTabs; impl->skipWorkspaceTabs = false; return skip; }
    void Project::setReadOnlyAssets(bool readOnly) { impl->readOnlyAssets = readOnly; }
    const LoadReport& Project::getProjectLoadReport() const { return impl->projectLoadReport; }
    bool Project::isCookPassActive() const { return impl->cookPass.active; }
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
    bool Project::hasCppPlayLibrary() const { return impl->conector.isLibraryConnected(); }
    void Project::cancelCppReload() { if (impl->cppReload.running) impl->generator.cancelBuild(); }
    size_t Project::getClosedSceneScriptReads() const { return impl->closedSceneScriptReads; }
    const PlaySaveReport& Project::getPlaySaveReport() const { return impl->playSaveReport; }
    ProjectModels& Project::models() { return impl->models; }
    const ProjectModels& Project::models() const { return impl->models; }
    Project& ProjectModels::facade() { return impl->facade(); }
    const Project& ProjectModels::facade() const { return impl->facade(); }
    ProjectPrefabs& Project::prefabs() { return impl->prefabs; }
    const ProjectPrefabs& Project::prefabs() const { return impl->prefabs; }
    Project& ProjectPrefabs::facade() { return impl->facade(); }
    const Project& ProjectPrefabs::facade() const { return impl->facade(); }

}
