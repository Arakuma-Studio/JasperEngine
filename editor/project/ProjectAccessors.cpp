// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's one-line accessors, in the header's order. Out of Project.h, which about 800 sources read:
// a header that shows no body needs none of the private part they read.

#include "Project.h"

namespace jasperengine::editor{

    std::vector<SceneScriptSource> Project::getBuildCppScripts() const { return collectAllSceneCppScripts(); }
    bool Project::isSettingsSnapshot() const { return settingsSnapshot; }
    const std::string& Project::getLibName() const { return libName; }
    void Project::setDefaultPalette(const std::filesystem::path& palette) { defaultPalette = palette; }
    std::filesystem::path& Project::getDefaultPalette() { return defaultPalette; }
    const std::filesystem::path& Project::getDefaultPalette() const { return defaultPalette; }
    void Project::setSimulateTouchFromMouse(bool simulate) { simulateTouchFromMouse = simulate; }
    bool Project::isSimulateTouchFromMouse() const { return simulateTouchFromMouse; }
    void Project::setFixedTimestep(double seconds) { fixedTimestep = seconds; }
    double Project::getFixedTimestep() const { return fixedTimestep; }
    void Project::setMaximumDeltaTime(double seconds) { maximumDeltaTime = seconds; }
    double Project::getMaximumDeltaTime() const { return maximumDeltaTime; }
    void Project::setSmoothStartFrames(int frames) { smoothStartFrames = frames; }
    int Project::getSmoothStartFrames() const { return smoothStartFrames; }
    const pixelart::PixelArtSettings& Project::getPixelArtSettings() const { return pixelArtSettings; }
    TextureFilterMode Project::getDefaultFilterMode() const { return defaultFilterMode; }
    const std::string& Project::getUIDefaultFont() const { return uiDefaultFont; }
    bool Project::isTerrainQualityWritten() const { return terrainQualityWritten; }
    void Project::setTerrainQualityWritten(bool written) { terrainQualityWritten = written; }
    void Project::setShipAllTerrainTiers(bool ship) { shipAllTerrainTiers = ship; }
    bool Project::isShipAllTerrainTiers() const { return shipAllTerrainTiers; }
    void Project::setCompressTerrainLayers(bool compress) { compressTerrainLayers = compress; }
    bool Project::isCompressTerrainLayers() const { return compressTerrainLayers; }
    const std::vector<std::string>& Project::getExcludedFolders() const { return excludedFolders; }
    void Project::setChangedPropertyDefaults(ChangedPropertyDefaults mode) { changedPropertyDefaults = mode; }
    ChangedPropertyDefaults Project::getChangedPropertyDefaults() const { return changedPropertyDefaults; }
    bool Project::followsPropertyDefaults() const { return changedPropertyDefaults == ChangedPropertyDefaults::Follow; }
    void Project::setSharedScriptModules(bool shared) { sharedScriptModules = shared; }
    bool Project::isSharedScriptModules() const { return sharedScriptModules; }
    const Physics2DNewSceneSettings& Project::getPhysics2DNewSceneSettings() const { return physics2DNewScenes; }
    void Project::setAssetRootWriteProbe(std::function<bool(const std::filesystem::path&)> probe) { assetRootWriteProbe = std::move(probe); }
    const VcsProjectSettings& Project::getVcsProjectSettings() const { return vcsProjectSettings; }
    bool Project::isDevelopmentBuild() const { return developmentBuild; }
    void Project::setDevelopmentBuild(bool enabled) { developmentBuild = enabled; }
    bool Project::isIncludeTests() const { return includeTests; }
    void Project::setIncludeTests(bool enabled) { includeTests = enabled; }
    const std::string& Project::getBuildMethod() const { return buildMethod; }
    void Project::setBuildMethod(const std::string& method) { buildMethod = method; }
    const std::string& Project::getEngineLibrary() const { return engineLibrary; }
    void Project::setEngineLibrary(const std::string& mode) { engineLibrary = mode; }
    bool Project::isPackContent() const { return packContent; }
    void Project::setPackContent(bool enabled) { packContent = enabled; }
    bool Project::isStripEngineCode() const { return stripEngineCode; }
    const std::vector<std::string>& Project::getAlwaysIncludeModules() const { return alwaysIncludeModules; }
    void Project::setAlwaysIncludeModules(const std::vector<std::string>& modules) { alwaysIncludeModules = modules; }
    void Project::setStripEngineCode(bool enabled) { stripEngineCode = enabled; }
    bool Project::isProtectContent() const { return protectContent; }
    void Project::setProtectContent(bool enabled) { protectContent = enabled; }
    bool Project::isStripLuaLineNumbers() const { return stripLuaLineNumbers; }
    void Project::setStripLuaLineNumbers(bool enabled) { stripLuaLineNumbers = enabled; }
    const std::string& Project::getBundleApplyUpdates() const { return bundleApplyUpdates; }
    void Project::setBundleApplyUpdates(const std::string& mode) { bundleApplyUpdates = mode; }
    const std::vector<SizeBudgetRow>& Project::getSizeBudgets() const { return sizeBudgets; }
    void Project::setSizeBudgets(const std::vector<SizeBudgetRow>& rows) { sizeBudgets = rows; }
    bool Project::isSizeBudgetFail() const { return sizeBudgetFail; }
    void Project::setSizeBudgetFail(bool fail) { sizeBudgetFail = fail; }
    const AssetStrippingSettings& Project::getAssetStripping() const { return assetStripping; }
    void Project::setAssetStripping(const AssetStrippingSettings& settings) { assetStripping = settings; }
    const std::vector<DefaultPreset>& Project::getPresetManager() const { return presetManager; }
    void Project::setPresetManager(const std::vector<DefaultPreset>& rows) { presetManager = rows; }
    double Project::getDownloadBudgetMB(ModelFamily family) const { return downloadBudgetMB[(size_t)family]; }
    void Project::setDownloadBudgetMB(ModelFamily family, double megabytes) { downloadBudgetMB[(size_t)family] = megabytes; }
    uint8_t Project::getTargetPlatforms() const { return targetPlatforms; }
    bool Project::isTargetPlatform(BuildPlatform platform) const { return (targetPlatforms & targetPlatformBit(platform)) != 0; }
    const std::string& Project::getSpriteAtlasMode() const { return spriteAtlasMode; }
    void Project::collectInvolvedScenesForExport(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds) {
            collectInvolvedScenes(sceneId, involvedSceneIds);
        }
    void Project::collectStartActiveScenesForExport(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds) {
            collectStartActiveScenes(sceneId, activeSceneIds);
        }
    LocalizationSettings& Project::getLocalizationSettings() { return localizationSettings; }
    const LocalizationSettings& Project::getLocalizationSettings() const { return localizationSettings; }
    DialogueSettings& Project::getDialogueSettings() { return dialogueSettings; }
    const DialogueSettings& Project::getDialogueSettings() const { return dialogueSettings; }
    const ParticleQaSettings& Project::getParticleQaSettings() const { return particleQa; }
    void Project::setParticleQaSettings(const ParticleQaSettings& settings) { particleQa = settings; }
    const procmat::ProcMatQaSettings& Project::getProcMatQaSettings() const { return procMatQa; }
    void Project::setProcMatQaSettings(const procmat::ProcMatQaSettings& settings) { procMatQa = settings; }
    const vfxedit::VfxQaSettings& Project::getVfxQaSettings() const { return vfxQa; }
    void Project::setVfxQaSettings(const vfxedit::VfxQaSettings& settings) { vfxQa = settings; }
    float Project::getVfxReduceFlashing() const { return vfxReduceFlashing; }
    ScriptBreakpoints& Project::getScriptBreakpoints() { return *scriptBreakpoints; }
    const ScriptBreakpoints& Project::getScriptBreakpoints() const { return *scriptBreakpoints; }
    const TitleArtProjectSettings& Project::getTitleArtSettings() const { return titleArtSettings; }
    void Project::setTitleArtSettings(const TitleArtProjectSettings& settings) { titleArtSettings = settings; }
    uint64_t Project::getTerrainEditorSettingsGeneration() const { return terrainEditorSettingsGeneration; }
    const VoxelProjectSettings& Project::getVoxelSettings() const { return voxelSettings; }
    uint64_t Project::getRefusedProjectFileSaves() const { return refusedProjectFileSaves; }
    void Project::setSkipWorkspaceTabs(bool skip) { skipWorkspaceTabs = skip; }
    bool Project::takeSkipWorkspaceTabs() { const bool skip = skipWorkspaceTabs; skipWorkspaceTabs = false; return skip; }
    void Project::setReadOnlyAssets(bool readOnly) { readOnlyAssets = readOnly; }
    const LoadReport& Project::getProjectLoadReport() const { return projectLoadReport; }
    bool Project::isCookPassActive() const { return cookPass.active; }
    void Project::setWatchFiles(bool watch) { watchFiles = watch; }
    AssetIndex& Project::getAssetIndex() { return assetIndex; }
    const AssetIndex& Project::getAssetIndex() const { return assetIndex; }
    AssetLabels& Project::getAssetLabels() { return assetLabels; }
    const AssetLabels& Project::getAssetLabels() const { return assetLabels; }
    Organisation& Project::getOrganisation() { return organisation; }
    const Organisation& Project::getOrganisation() const { return organisation; }
    ProjectFileList* Project::getProjectFileList() const { return projectFileList.get(); }
    void Project::setMaterialAssetScene(SceneProject* sceneProject) { materialAssetScene = sceneProject; }
    size_t Project::getOpenAssetChangesLeft() const { return openAssetChanges.size() - openAssetChangesDone; }
    size_t Project::getOpenAssetChangesTotal() const { return openAssetChanges.size(); }
    AssetDatabase& Project::getAssetDatabase() { return assetDatabase; }
    const AssetDatabase& Project::getAssetDatabase() const { return assetDatabase; }
    const std::set<std::filesystem::path>& Project::getReplacedPrefabs() const { return replacedPrefabs; }
    uint64_t Project::getRefusedPrefabFileSaves() const { return refusedPrefabFileSaves; }
    uint64_t Project::getRefusedChangedSaves() const { return refusedChangedSaves; }
    size_t Project::getPrefabStageCount() const { return prefabStages.size(); }
    PrefabStage* Project::getPrefabStageAt(size_t index) { return index < prefabStages.size() ? prefabStages[index].get() : nullptr; }
    bool Project::isPrefabAutoSave() const { return prefabAutoSave; }
    void Project::setPrefabAutoSave(bool autoSave) { prefabAutoSave = autoSave; }
    PrefabContextVisibility Project::getPrefabContextVisibility() const { return prefabContextVisibility; }
    bool Project::hasCppPlayLibrary() const { return conector.isLibraryConnected(); }
    void Project::cancelCppReload() { if (cppReload.running) generator.cancelBuild(); }
    size_t Project::getClosedSceneScriptReads() const { return closedSceneScriptReads; }
    const PlaySaveReport& Project::getPlaySaveReport() const { return playSaveReport; }

}
