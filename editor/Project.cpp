// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "tilemap/import/LevelImportApply.h"
#include "util/CppIdentifier.h"
#include "window/TerrainQualityPanel.h"
#include "pixelart/PixelArtMode.h"
#include "pixelart/BitmapTextCache.h"
#include "Project.h"
#include "project/ProjectImpl.h"
#include "project/PrefabImportTemplates.h"
#include "util/Angle.h"
#include "dataasset/DataAssets.h"
#include "script/DataAsset.h"
#include "util/TitleArtLanguage.h"
#include "test/GameTests.h"
#include "test/PlayData.h"
#include "bundle/BundlePlaySession.h"
#include "localization/StringTableCook.h"
#include "dialogue/DialogueEditor.h"
#include "foliage/TreeDataFile.h"
#include "pixelart/Glitch.h"
#include "pixelart/ScreenTransition.h"
#include "util/ScriptPropertyCache.h"
#include "util/ProjectChecks.h"
#include "asset/EditedAssetFiles.h"
#include "asset/AssetTypes.h"
#include "asset/PathOnlyGuids.h"
#include "asset/ModelSubAssets.h"
#include "memory/HeapTrim.h"
#include "render/LayerViewCamera.h"
#include "render/FogResolve.h"
#include "render/PostProcessingResolve.h"
#include "render/RuntimeDecals.h"
#include "object/TerrainEdit.h"
#include "object/VisualEffect.h"
#include "component/TerrainComponent.h"
#include "component/MirrorComponent.h"
#include "script/LuaBinding.h"
#include "subsystem/CullingSystem.h"
#include "subsystem/ActionSystem.h"
#include "camera/CameraShake.h"
#include "subsystem/TitleArtSystem.h"
#include "subsystem/TilemapSystem.h"
#include "subsystem/LevelWorldSystem.h"
#include "subsystem/VfxSystem.h"
#include "subsystem/AudioSystem.h"
#include "subsystem/RenderSystem.h"
#include "component/ButtonComponent.h"
#include "component/RectTransformComponent.h"
#include "component/TextComponent.h"
#include "pixelart/BitmapFont.h"
#include "component/MeshPolygonComponent.h"
#include "component/PrefabComponent.h"
#include "io/watch/LinkedFolders.h"
#include "io/watch/FileWatcher.h"
#include "io/watch/SharedFileReader.h"
#include "diag/HangWatchdog.h"
#include "diag/Journal.h"
#include "util/ProjectChecks.h"
#include "util/EditorDiagnostics.h"
#include "util/ThreadCpuTime.h"
#include "util/ScriptReloadService.h"
#include "util/ScriptStatus.h"
#include "util/EditorScripts.h"
#include "script/ScriptBase.h"
#include "reload/HotReloadService.h"
#include "asset/AssetRefSchema.h"
#include "asset/AssetOps.h"
#include "vat/VatAssetFiles.h"
#include "asset/AssetFileWrite.h"
#include "navigation/NavigationEditor.h"
#include "util/CrashHook.h"
#include "util/Scheduler.h"
#include "io/AtomicFile.h"
#include "profiler/LoadTiming.h"
#include "profiler/Profile.h"
#include "subsystem/PhysicsSystem.h"
#include "animation/AnimationClipDocument.h"
#include "animation/CompiledController.h"
#include "component/AnimatorComponent.h"
#include "pool/AnimatorAssetPool.h"
#include "vat/VatDocument.h"
#include "titleart/TitleArtBaker.h"
#include "titleart/TitleArtDocument.h"
#include "vfx/VfxBake.h"
#include "vfx/VisualEffectDocument.h"
#include "animation/ModelSubClips.h"
#include "pose/PoseAnimationDocument.h"
#include "pose/PoseRigProvider.h"
#include "pose/PoseSheetRenderer.h"
#include "picking/PickCache.h"
#include "picking/ScenePicker.h"
#include "sceneview/SceneViewController.h"
#include "sceneview/SceneViewVisibility.h"
#include "picking/SceneBvh.h"
#include "Workspace.h"
#include "buildprofile/BuildProfile.h"
#include "io/ScopedFileLock.h"
#include "registry/PhysicsLayers.h"

#include "EditorHost.h"
#include "Platform.h"
#include "Screen.h"
#include "util/FileUtils.h"
#include "util/EngineApiSync.h"
#include "util/NativePluginMerge.h"
#include "vcs/VcsService.h"
#include "vcs/SceneDiffTracker.h"
#include <cstdlib>
#include <cstring>
#include "util/SafeWrite.h"
#include "cook/GameConfig.h"
#include "cook/SceneCooker.h"
#include "serialization/CookedScene.h"
#include "util/VersionControlFiles.h"
#include "util/FbxImporter.h"
#include "model/ModelAudit.h"
#include "export/AssetNameSpelling.h"
#include "export/AssetStripping.h"
#include "window/CodeEditor.h"
#include "window/ImageViewerWindow.h"
#include "window/TerrainEditWindow.h"
#include "terrain/TerrainMapPersistence.h"
#include "util/TerrainMapFileWriter.h"
#include "util/TerrainMapUtils.h"

#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <system_error>
#include <chrono>
#include <unordered_set>
#include <algorithm>
#include <unordered_map>
#include <utility>
#include <limits>
#include <random>
#include <thread>
#include <mutex>
#include <set>

#include "render/SceneRender2D.h"
#include "render/SceneRender3D.h"

#include "lua.hpp"
#include "export/PlayContentCheck.h"
#include "io/StrippedAssets.h"
#include "LuaBridge.h"
#include "LuaBridgeAddon.h"

#include "AppSettings.h"
#include "Out.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/ParticleSubsystem.h"
#include "subsystem/LatticeSystem.h"
#include "subsystem/SplineSystem.h"
#include "subsystem/UISystem.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/FluidSystem.h"
#include "subsystem/VoxelSystem.h"
#include "voxel/VoxelWorkQueue.h"
#include "voxel/VoxelAssetFile.h"
#include "asset/MeshAssetFiles.h"
#include "vertexcolor/VertexColorProject.h"
#include "voxel/VoxelGeneration.h"
#include "fluid/FluidSimulator.h"
#include "subsystem/AnimatorSystem.h"
#include "subsystem/PoseAnimatorSystem.h"
#include "subsystem/VertexAnimatorSystem.h"
#include "pool/SoundPool.h"
#include "audio/AudioCapture.h"
#include "audio/AudioMixer.h"
#include "audio/AudioMixerDocument.h"
#include "audio/Microphone.h"
#include "audio/MusicPlayer.h"
#include "audio/SoundEventLibrary.h"
#include "audio/AudioImportRegistry.h"
#include "subsystem/VideoPlayerSystem.h"
#include "subsystem/SpringBonesSystem.h"
#include "subsystem/TrailSystem.h"
#include "subsystem/WaterInteractionSystem.h"
#include "subsystem/NavigationSystem.h"
#include "subsystem/CameraControlSystem.h"
#include "pose/ModelRig.h"
#include "pose/PoseAnimatorRuntime.h"
#include "animation/ModelSubClips.h"
#include "htmlui/anim/AnimEngine.h"
#include "native/NativeBridge.h"
#include "script/ScriptScheduler.h"
#include "net/Http.h"
#include "net/Network.h"
#include "media/MediaCache.h"
#include "util/NativePlugins.h"
#include "thread/GameCallbacks.h"
#include "thread/MainThreadQueue.h"
#include "command/CommandHandle.h"
#include "command/PlayChangeReview.h"
#include "command/UndoTimeline.h"
#include "command/type/RevertFilesCmd.h"
#include "command/type/SelectionCmd.h"
#include "command/type/CreateEntityCmd.h"
#include "command/type/MoveEntityOrderCmd.h"
#include "command/type/ModelLoadCmd.h"
#include "Stream.h"
#include "util/WorldTransforms.h"
#include "StreamPreserved.h"
#include "StreamMigrations.h"
#include "DocumentFile.h"
#include "StreamSchema.h"
#include "util/FileDialogs.h"
#include "util/SHA1.h"
#include "util/GraphicUtils.h"
#include "util/CameraTextureLink.h"
#include "util/ProjectUtils.h"
#include "util/Util.h"
#include "json.hpp"

#include "texture/Texture.h"
#include "texture/TextureCookQueue.h"
#include "model/ModelCookQueue.h"
#include "model/FbxImportQueue.h"
#include "pixelart/aseprite/AsepriteImporter.h"
#include "pixelart/HitStop.h"
#include "pixelart/PixelFxPlayer.h"
#include "pixelart/particles/PixelParticlePresets.h"
#include "particles/ParticleEffectCodec.h"
#include "vfx/VfxCodec.h"
#include "sprite/SpriteAtlasBuilder.h"
#include "component/UIDocumentComponent.h"
#include "component/VideoPlayerComponent.h"
#include "component/VoxelVolumeComponent.h"
#include "Engine.h"
#include "debug/DebugDraw.h"
#include "debug/EventTrace.h"
#include "debug/PlayBreak.h"
#include "log/Logger.h"
#include "util/ScriptBreakpoints.h"
#include "script/LuaBreakpoints.h"
#include "project/PlatformDefaultValues.h"
#include "project/SceneFileIdentity.h"
#include "component/CameraComponent.h"
#include "component/Transform.h"
#include "component/AudioSourceComponent.h"
#include "object/sound/AudioSourceSlots.h"
#include "device/Device.h"
#include "shader/ShaderWarmup.h"
#include "Input.h"
#include "input/InputActions.h"
#include "input/InputScheme.h"
#include "io/UserSettings.h"
#include "io/UserSettingsStore.h"
#include "players/ModuleUsage.h"
#include "pool/MeshLodPool.h"
#include "pool/ShaderPool.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderVariantCollector.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "SceneManager.h"
#include "PrefabManager.h"
#include "ObjectManager.h"
#include "script/ScriptRuntime.h"
#include "asset/ExcludedFolders.h"
#include "project/ProjectFileList.h"
#include "io/watch/FileWatchService.h"
#include "mcp/McpAutoSync.h"

using namespace jasperengine;

std::vector<Entity> editor::Project::getTopLevelEntities(const EntityRegistry* registry, const std::vector<Entity>& orderedEntities) {
    std::unordered_set<Entity> entitySet(orderedEntities.begin(), orderedEntities.end());
    std::vector<Entity> topLevelEntities;
    topLevelEntities.reserve(orderedEntities.size());

    for (Entity entity : orderedEntities) {
        if (registry->getSignature(entity).test(registry->getComponentId<Transform>())) {
            const Transform& transform = registry->getComponent<Transform>(entity);
            if (entitySet.find(transform.parent) != entitySet.end()) {
                continue;
            }
        }
        topLevelEntities.push_back(entity);
    }

    return topLevelEntities;
}

static bool scriptPropertyFloatEqual(float lhs, float rhs, bool useTolerance) {
    if (lhs == rhs) return true;
    if (std::isnan(lhs) || std::isnan(rhs)) return std::isnan(lhs) && std::isnan(rhs);
    return useTolerance && std::fabs(lhs - rhs) <= 1e-4f;
}

// A matching index only means both sides hold the same alternative, not that it is the
// one type asks for, so a leftover pair compares unequal instead of throwing
static bool scriptPropertyValuesEqual(ScriptPropertyType type, const ScriptPropertyValue& lhs, const ScriptPropertyValue& rhs, bool useTolerance = false) {
    if (lhs.index() != rhs.index()) {
        return false;
    }

    switch (type) {
        case ScriptPropertyType::Bool: {
            const bool* a = std::get_if<bool>(&lhs);
            const bool* b = std::get_if<bool>(&rhs);
            return a && b && *a == *b;
        }
        case ScriptPropertyType::Int: {
            const int* a = std::get_if<int>(&lhs);
            const int* b = std::get_if<int>(&rhs);
            return a && b && *a == *b;
        }
        case ScriptPropertyType::Float: {
            const float* a = std::get_if<float>(&lhs);
            const float* b = std::get_if<float>(&rhs);
            return a && b && scriptPropertyFloatEqual(*a, *b, false);
        }
        case ScriptPropertyType::String:
        case ScriptPropertyType::Enum: {
            const std::string* a = std::get_if<std::string>(&lhs);
            const std::string* b = std::get_if<std::string>(&rhs);
            return a && b && *a == *b;
        }
        case ScriptPropertyType::Vector2: {
            const Vector2* a = std::get_if<Vector2>(&lhs);
            const Vector2* b = std::get_if<Vector2>(&rhs);
            return a && b &&
                scriptPropertyFloatEqual(a->x, b->x, useTolerance) &&
                scriptPropertyFloatEqual(a->y, b->y, useTolerance);
        }
        case ScriptPropertyType::Vector3:
        case ScriptPropertyType::Color3: {
            const Vector3* a = std::get_if<Vector3>(&lhs);
            const Vector3* b = std::get_if<Vector3>(&rhs);
            return a && b &&
                scriptPropertyFloatEqual(a->x, b->x, useTolerance) &&
                scriptPropertyFloatEqual(a->y, b->y, useTolerance) &&
                scriptPropertyFloatEqual(a->z, b->z, useTolerance);
        }
        case ScriptPropertyType::Vector4:
        case ScriptPropertyType::Color4: {
            const Vector4* a = std::get_if<Vector4>(&lhs);
            const Vector4* b = std::get_if<Vector4>(&rhs);
            return a && b &&
                scriptPropertyFloatEqual(a->x, b->x, useTolerance) &&
                scriptPropertyFloatEqual(a->y, b->y, useTolerance) &&
                scriptPropertyFloatEqual(a->z, b->z, useTolerance) &&
                scriptPropertyFloatEqual(a->w, b->w, useTolerance);
        }
        case ScriptPropertyType::EntityReference: {
            const EntityReference* a = std::get_if<EntityReference>(&lhs);
            const EntityReference* b = std::get_if<EntityReference>(&rhs);
            return a && b && a->entity == b->entity;
        }
        case ScriptPropertyType::Prefab: {
            const PrefabAsset* a = std::get_if<PrefabAsset>(&lhs);
            const PrefabAsset* b = std::get_if<PrefabAsset>(&rhs);
            return a && b && a->getGuid() == b->getGuid() && a->getPath() == b->getPath();
        }
        case ScriptPropertyType::Asset: {
            const AssetRef* a = std::get_if<AssetRef>(&lhs);
            const AssetRef* b = std::get_if<AssetRef>(&rhs);
            return a && b && *a == *b;
        }
        case ScriptPropertyType::List: {
            const ScriptPropertyList* a = std::get_if<ScriptPropertyList>(&lhs);
            const ScriptPropertyList* b = std::get_if<ScriptPropertyList>(&rhs);
            return a && b && *a == *b;
        }
    }

    return false;
}

// followed: the values that took a changed default because they held the old one (property, from, to)
// followDefaults: a value equal to the old default takes the new one (Changed Property Defaults: Follow)
static bool mergeScriptProperties(std::vector<ScriptProperty>& properties, const std::vector<ScriptProperty>& parsedProperties,
                                  bool followDefaults, std::vector<editor::FollowedDefault>* followed = nullptr) {
    bool hasChanges = properties.size() != parsedProperties.size();
    std::vector<ScriptProperty> mergedProperties;
    mergedProperties.reserve(parsedProperties.size());

    for (size_t parsedIndex = 0; parsedIndex < parsedProperties.size(); ++parsedIndex) {
        const ScriptProperty& parsedProp = parsedProperties[parsedIndex];
        auto currentIt = std::find_if(properties.begin(), properties.end(),
            [&](const ScriptProperty& current) { return current.name == parsedProp.name; });

        if (currentIt == properties.end()) {
            hasChanges = true;
            mergedProperties.push_back(parsedProp);
            continue;
        }

        const size_t currentIndex = static_cast<size_t>(currentIt - properties.begin());
        // a list of another element type, or a reference to another kind of asset, is another type
        const bool sameType = currentIt->type == parsedProp.type && currentIt->assetType == parsedProp.assetType &&
            (parsedProp.type != ScriptPropertyType::List || currentIt->elementType == parsedProp.elementType);
        const bool defaultChanged = sameType &&
            !scriptPropertyValuesEqual(currentIt->type, currentIt->defaultValue, parsedProp.defaultValue);
        const bool updateValue = !sameType || (followDefaults && defaultChanged &&
            scriptPropertyValuesEqual(currentIt->type, currentIt->value, currentIt->defaultValue, true));

        if (currentIndex != parsedIndex ||
            currentIt->displayName != parsedProp.displayName ||
            !sameType ||
            currentIt->ptrTypeName != parsedProp.ptrTypeName ||
            defaultChanged) {
            hasChanges = true;
        }

        ScriptProperty merged = *currentIt;
        merged.displayName = parsedProp.displayName;
        merged.type = parsedProp.type;
        merged.ptrTypeName = parsedProp.ptrTypeName;
        merged.assetType = parsedProp.assetType;
        merged.elementType = parsedProp.elementType;
        merged.defaultValue = parsedProp.defaultValue;
        // read from the script each time, never stored (S106 R137): no change of the scene; an enum
        // whose names changed keeps the stored one (R44), flagged when the list lost it
        merged.attributes = parsedProp.attributes;

        if (updateValue) {
            merged.value = parsedProp.defaultValue;
            // GameObject references (alone or in a list) have no default to follow
            const bool references = parsedProp.type == ScriptPropertyType::EntityReference ||
                (parsedProp.type == ScriptPropertyType::List && parsedProp.elementType == ScriptPropertyType::EntityReference);
            if (sameType && followed && !references) {
                editor::FollowedDefault item;
                item.property = parsedProp.name;
                item.from = editor::DataAssets::toJson(nullptr, *currentIt, currentIt->defaultValue).dump();
                item.to = editor::DataAssets::toJson(nullptr, parsedProp, parsedProp.defaultValue).dump();
                followed->push_back(std::move(item));
            }
        }

        mergedProperties.push_back(std::move(merged));
    }

    properties = std::move(mergedProperties);
    return hasChanges;
}

static std::vector<editor::ScriptPropertyInfo> toScriptPropertyInfos(const std::vector<ScriptProperty>& properties) {
    std::vector<editor::ScriptPropertyInfo> infos;
    infos.reserve(properties.size());

    for (const auto& prop : properties) {
        editor::ScriptPropertyInfo info;
        info.name = prop.name;
        info.isPtr = (prop.type == ScriptPropertyType::EntityReference) || !prop.ptrTypeName.empty();
        info.ptrTypeName = prop.ptrTypeName;
        infos.push_back(std::move(info));
    }

    return infos;
}

// The project ShaderManifests reads fork files through: its reader captures it, so the project
// takes the reader back when it goes (a later read would call into a freed Project)
static const editor::Project* shaderForkReaderProject = nullptr;

static void installShaderForkReader(const editor::Project* project){
    shaderForkReaderProject = project;
    ShaderManifests::setForkReader([project](const std::string& relativePath, std::string& content) {
        return project->shaders().readShaderFile(relativePath, content);
    });
}

bool editor::Project::recordSelectionInUndo = true;

// The project MeshSystem asks about pending FBX imports (the last one made): it takes the gate
// back when it goes
static const editor::Project* modelImportGateProject = nullptr;

editor::Project::Impl::Impl(Project& project): project(project), vcsService(std::make_unique<vcs::VcsService>()), sceneDiffs(std::make_unique<vcs::SceneDiffTracker>()){}

editor::Project::Project(): impl(new Impl(*this)){
    impl->scriptBreakpoints = std::make_unique<ScriptBreakpoints>();
    impl->resetConfigs();
    impl->installUndoHooks();
    // a volume's file holds its base's description: presets and Noise Graphs are rebuilt from it (T6 R33)
    VoxelAssets::setBaseResolver(&resolveVoxelBase);
    // S98 D10: one queue converts the FBX models; the main thread only queues and asks
    FbxImportQueue::Hooks importHooks;
    importHooks.need = [this](const fs::path& fbxPath) {
        switch (FbxImporter::getState(fbxPath, models().getImportedModelPath(fbxPath), getAssetsPath())) {
            case FbxImporter::State::UpToDate: return FbxImportQueue::Need::None;
            case FbxImporter::State::Missing: return FbxImportQueue::Need::Create;
            default: return FbxImportQueue::Need::Update;
        }
    };
    importHooks.convert = [this](const fs::path& fbxPath, bool force) { return impl->convertFbxModel(fbxPath, force); };
    // the idle editor loop wakes to reload the models and report the batch
    importHooks.changed = []() { getEditorHost().enqueueMainThreadTask([]() {}); };
    impl->fbxImports = std::make_unique<FbxImportQueue>(std::move(importHooks));
    // a model whose import is queued or converting waits for it, without an error (REQ-33)
    MeshSystem::setModelImportGate([this](const std::string& filename) { return impl->isModelLoadWaiting(filename); });
    // and one whose cook changes its geometry waits for that cook, not drawn at its source's size (#1138)
    MeshSystem::setModelCookGate([this](const std::string& filename) {
        ModelCookQueue& cooks = ModelCookQueue::get();
        return cooks.getProject() == this && cooks.waitsForCook(filename);
    });
    modelImportGateProject = this;
    // a mesh job's result waits for the system's next update, which an idle editor would not run
    voxel::WorkQueue::setFinishedNotifier([]() { getEditorHost().enqueueMainThreadTask([]() {}); });
    // ~Project flushes the terrain maps through these function-local statics: made here, they are
    // destroyed after it. The editor's Project lives in a static App, destroyed at exit; made on
    // first use, they would be gone by then (macOS aborts on the writer's destroyed mutex)
    TerrainMapPersistence::get();
    TerrainMapFileWriter::get();
}

editor::Project::Project(SettingsSnapshotTag): impl(new Impl(*this)){
    impl->settingsSnapshot = true;
    impl->scriptBreakpoints = std::make_unique<ScriptBreakpoints>();
    impl->resetConfigs();
}

void editor::Project::provideImportedSheets(){
    if (impl->settingsSnapshot) return;
    sprite::SpriteAtlasBuilder::get().provideSheets(this);
}

std::shared_ptr<editor::Project> editor::Project::makeSettingsSnapshot(Project& source){
    std::shared_ptr<Project> snapshot(new Project(SettingsSnapshotTag{}));
    // the validators of path settings (an icon) resolve against the project's folders
    snapshot->impl->projectPath = source.impl->projectPath;
    YAML::Node node = Stream::encodeProject(&source);
    // no scene opens in a snapshot: the build reads them from the open project
    node.remove("scenes");
    const Workspace none;
    Stream::decodeProject(snapshot.get(), node, none);
    snapshot->impl->name = source.impl->name;
    snapshot->impl->startSceneId = source.impl->startSceneId;
    // what the engine holds for the open project (no profile overrides these categories)
    snapshot->impl->tags = source.impl->tags;
    snapshot->impl->layerNames = source.impl->layerNames;
    // the Sorting Layers as the engine resolved them, and the Transparency Sort a profile's
    // graphics.transparency_sort_* may override
    snapshot->impl->snapshotSortingLayers = source.settings().getSortingLayers();
    snapshot->impl->snapshotSortMode = source.settings().getTransparencySortMode();
    snapshot->impl->snapshotSortAxis = source.settings().getTransparencySortAxis();
    snapshot->impl->physics3DWorld = source.impl->physics3DWorld;
    return snapshot;
}

editor::Project::~Project(){
    if (impl->settingsSnapshot) return;
    // the importer's process-wide FBX Submesh Order is the open project's: a closed one leaves the default
    FbxImporter::setDefaultUsedMaterialsOrder(false);
    // and its Collapse Single Root
    FbxImporter::setDefaultCollapsesSingleRoot(false);
    // and its New Scenes physics: a scene made with no project open starts off
    Physics2D::setNewSceneSweeps(false, false);
    // closing the project: a map waiting for its debounce reaches its file (T1 R30), while the engine
    // runs. One destroyed after Engine::systemShutdown (the editor's, a static App's, at exit) writes
    // nothing: the write path reads statics and thread_locals destroyed by then. endProjectSession
    // wrote the maps before; what is left is named on stderr
    const bool engineRunning = jobs::hasSystem() && !jobs::system().isShuttingDown();
    if (engineRunning) TerrainMapPersistence::get().flushAll();
    else TerrainMapPersistence::get().abandonAll();
    // the GUIDs of its paths are no other project's (at exit their map may be gone already)
    if (engineRunning && AssetMap::getResolver() == &impl->assetResolver) PathOnlyGuids::clear();
    // the poller and the worker read nothing of the project, but its backups go with it
    impl->vcsService->close();
    removeVcsBackups();
    // the jobs capture the project (the asset walk its database)
    if (modelImportGateProject == this) {
        MeshSystem::setModelImportGate(nullptr);
        MeshSystem::setModelCookGate(nullptr);
        modelImportGateProject = nullptr;
    }
    impl->fbxImports->wait();
    impl->waitForAssetScan();
    impl->playStartupTask.wait();
    impl->playStopTask.wait();
    impl->sceneSaveTask.wait();
    impl->shaderListWrite.wait();
    // the cook pass's prefab bakes and the scene it decodes hold scenes: they go while the engine
    // runs, with the others
    if (engineRunning) {
        impl->dropCookSlice();
    } else if (impl->cookPass.slice && impl->cookPass.slice->probe) {
        // left to the exit, as the scenes below
        static auto* const sliceLeftToExit = new std::vector<std::unique_ptr<SceneProject>>();
        sliceLeftToExit->push_back(std::move(impl->cookPass.slice->probe));
    }
    impl->cookPass = Impl::CookPass();
    // its scenes and their renders are its own: they go with it while the engine runs (the unit
    // tests' Projects). One destroyed after Engine::systemShutdown, the editor's (a static App's,
    // after the engine's own statics), leaves them to the process exit; a CLI command releases
    // them before its engine guard shuts the engine down
    if (engineRunning){
        destroying = true;
        impl->deleteScenes();
    } else {
        // left to the exit, still owned: a leak check at exit (LeakSanitizer) reads an unowned
        // scene render as a leak
        static auto* const leftToExit = new std::vector<SceneProject>();
        leftToExit->insert(leftToExit->end(), std::make_move_iterator(impl->scenes.begin()), std::make_move_iterator(impl->scenes.end()));
        impl->scenes.clear();
        static auto* const previewsLeftToExit = new std::vector<Impl::ShaderKeyPreviews>();
        previewsLeftToExit->push_back(std::move(impl->shaderKeyPreviews));
    }
    if (shaderForkReaderProject == this){
        shaderForkReaderProject = nullptr;
        ShaderManifests::setForkReader(nullptr);
    }
    // (after the engine's shutdown the listeners it would remove are gone: nothing resolves then)
    if (engineRunning) sprite::SpriteAtlasBuilder::get().releaseSheets(this);
    // the hooks point here: an editor or tool with a later Project installs its own
    if (UndoTimeline::getProjectHistory() == &impl->projectHistory){
        UndoTimeline::setProjectHistory(nullptr);
        UndoTimeline::selectedScene = nullptr;
        UndoTimeline::historyName = nullptr;
        CommandHistory::fileName = nullptr;
        CommandHistory::selectionHooks = CommandHistory::SelectionHooks();
        CommandHistory::beforeMutation = nullptr;
    }
    // a command-line tool's project ends here: its writes are done, its lock file goes (#594)
    if (impl->projectLock) impl->projectLock->releaseAndRemove();
}

void editor::Project::Impl::installUndoHooks(){
    UndoTimeline::setProjectHistory(&projectHistory);
    UndoTimeline::selectedScene = [this]() { return facade().getSelectedSceneId(); };
    UndoTimeline::historyName = [this](uint32_t sceneId) -> std::string {
        if (sceneId == NULL_PROJECT_SCENE){
            return "Project";
        }
        const SceneProject* sceneProject = facade().getScene(sceneId);
        return "Scene '" + (sceneProject ? sceneProject->name : std::to_string(sceneId)) + "'";
    };
    CommandHistory::fileName = [this](const std::filesystem::path& file) {
        const std::filesystem::path name = file.lexically_normal().lexically_relative(facade().getProjectPath().lexically_normal());
        return FileUtils::pathToGenericUtf8(name.empty() || *name.begin() == ".." ? file : name);
    };
    CommandHistory::selectionHooks.read = [this](size_t sceneId, SelectionState& state) {
        const uint32_t id = (uint32_t)sceneId;
        if (id == NULL_PROJECT_SCENE || !facade().getScene(id) || facade().isPlayRuntimeScene(id)){
            return false;
        }
        state = facade().getSelection(id);
        return true;
    };
    CommandHistory::selectionHooks.restore = [this](size_t sceneId, const SelectionState& state) {
        SceneProject* sceneProject = facade().getScene((uint32_t)sceneId);
        if (!sceneProject || !sceneProject->scene){
            return;
        }
        // the GameObjects that exist again
        SelectionState existing;
        for (Entity entity : state.entities){
            if (sceneProject->scene->isEntityCreated(entity)){
                existing.entities.push_back(entity);
            }
        }
        existing.active = existing.entities.empty() ? NULL_ENTITY : existing.entities.back();
        facade().setSelection((uint32_t)sceneId, existing, SelectionCause::Restore);
    };
    // Play start/stop swaps the scene for its snapshot: no edit may land meanwhile
    CommandHistory::beforeMutation = [this](std::string& whyNot) {
        for (const SceneProject& sceneProject : scenes){
            switch (sceneProject.playState){
                case ScenePlayState::SAVING: whyNot = "a scene is being saved"; return false;
                case ScenePlayState::LOADING: whyNot = "Play mode is starting"; return false;
                case ScenePlayState::CANCELLING: whyNot = "Play mode is stopping"; return false;
                default: break;
            }
        }
        return true;
    };
}

fs::path editor::Project::normalizeToProjectRelative(const fs::path& path) const {
    if (path.empty()) {
        return {};
    }

    fs::path normalizedPath = path.lexically_normal();
    std::error_code ec;

    if (normalizedPath.is_absolute()) {
        fs::path relativePath = fs::relative(normalizedPath, impl->projectPath, ec);
        if (!ec) {
            relativePath = relativePath.lexically_normal();
            // a link out of the project is a folder of the project: its files keep the path
            // they are reached by, not "../.." (S68 R7). The spelling first: the database is
            // closed while it opens, and the assets root it is given may be such a link.
            if (!relativePath.empty() && *relativePath.begin() == "..") {
                const fs::path spelled = normalizedPath.lexically_relative(impl->projectPath.lexically_normal());
                if (!spelled.empty() && *spelled.begin() != "..") return spelled;
                const fs::path known = impl->assetDatabase.toRelative(normalizedPath);
                if (!known.empty() && !known.is_absolute() && *known.begin() != "..") return known;
            }
            return relativePath;
        }
    }

    return normalizedPath;
}

bool editor::Project::Impl::matchesRelativePath(const fs::path& relativeBase, const fs::path& currentPath) {
    if (relativeBase.empty() || currentPath.empty()) {
        return false;
    }

    const std::string relativeBaseStr = relativeBase.lexically_normal().generic_string();
    const std::string currentPathStr = currentPath.lexically_normal().generic_string();
    const std::string relativePrefix = relativeBaseStr + "/";

    return currentPathStr == relativeBaseStr ||
           (!relativeBaseStr.empty() && currentPathStr.rfind(relativePrefix, 0) == 0);
}

bool editor::Project::Impl::matchesRelativeString(const fs::path& relativeBase, const std::string& currentPath) {
    if (relativeBase.empty() || currentPath.empty()) {
        return false;
    }

    return matchesRelativePath(relativeBase, fs::path(currentPath));
}

std::vector<editor::ChildSceneRef>::iterator editor::Project::Impl::findChildScene(std::vector<ChildSceneRef>& childScenes, uint32_t childSceneId) {
    return std::find_if(childScenes.begin(), childScenes.end(),
        [childSceneId](const ChildSceneRef& childScene) {
            return childScene.id == childSceneId;
        });
}

std::vector<editor::ChildSceneRef>::const_iterator editor::Project::Impl::findChildScene(const std::vector<ChildSceneRef>& childScenes, uint32_t childSceneId) {
    return std::find_if(childScenes.begin(), childScenes.end(),
        [childSceneId](const ChildSceneRef& childScene) {
            return childScene.id == childSceneId;
        });
}

bool editor::Project::Impl::eraseChildSceneReference(std::vector<ChildSceneRef>& childScenes, uint32_t childSceneId) {
    auto it = std::remove_if(childScenes.begin(), childScenes.end(),
        [childSceneId](const ChildSceneRef& childScene) {
            return childScene.id == childSceneId;
        });
    if (it == childScenes.end()) {
        return false;
    }

    childScenes.erase(it, childScenes.end());
    return true;
}

bool editor::Project::Impl::remapRelativePath(const fs::path& oldRelative, const fs::path& newRelative,
                                        const fs::path& currentPath, fs::path& updatedPath) {
    if (oldRelative.empty() || newRelative.empty() || currentPath.empty()) {
        return false;
    }

    const std::string oldRelativeStr = oldRelative.lexically_normal().generic_string();
    const std::string currentPathStr = currentPath.lexically_normal().generic_string();
    const bool isExactMatch = (currentPathStr == oldRelativeStr);
    const bool isChildMatch = matchesRelativePath(oldRelative, currentPath) && !isExactMatch;

    if (!isExactMatch && !isChildMatch) {
        return false;
    }

    std::string updated = newRelative.generic_string();
    if (isChildMatch) {
        updated += currentPathStr.substr(oldRelativeStr.size());
    }

    updatedPath = fs::path(updated).lexically_normal();
    return true;
}

bool editor::Project::Impl::remapRelativeString(const fs::path& oldRelative, const fs::path& newRelative,
                                          const std::string& currentPath, std::string& updatedPath) {
    fs::path updated;
    if (!remapRelativePath(oldRelative, newRelative, fs::path(currentPath), updated)) {
        return false;
    }

    updatedPath = updated.generic_string();
    return true;
}

bool editor::Project::Impl::visitAssetPathsInRegistry(EntityRegistry* registry, const std::function<bool(std::string&)>& transform) {
    if (!registry) {
        return false;
    }
    // the fields relative to the assets directory (textures, models, audio, fonts, documents)
    const bool refs = AssetRefSchema::forEachAssetRef(*registry, [&](AssetRef& ref, const AssetRefSite& site) {
        if (site.base != AssetPathBase::Assets || ref.path.empty()) {
            return;
        }
        std::string path = ref.path;
        if (transform(path)) {
            ref.path = path;
        }
    });
    const bool clips = visitClipPathsInRegistry(registry, transform);
    return refs || clips;
}

// The Animation Player clips are paths relative to the assets directory too: the .anim path
// (its GUID stays), or the model part of "<model>#<clip>" (R26). A reference the transform
// empties (its file deleted) is kept: the Inspector shows it missing, and undoing the delete
// relinks it (R8). (The Vertex Animators' .vat is a GuidSibling row of AssetRefSchema.)
bool editor::Project::Impl::visitClipPathsInRegistry(EntityRegistry* registry, const std::function<bool(std::string&)>& transform) {
    bool changed = false;
    auto players = registry->getComponentArray<AnimationPlayerComponent>();
    for (size_t i = 0; i < players->size(); i++) {
        AnimationPlayerComponent& player = players->getComponentFromIndex(i);
        bool playerChanged = false;
        for (AnimationPlayerClip& entry : player.clips) {
            if (entry.clip.empty()) {
                continue;
            }
            anim::SubClipReference reference;
            if (anim::parseSubClipReference(entry.clip, reference)) {
                std::string model = reference.model;
                if (transform(model) && !model.empty() && model != reference.model) {
                    entry.clip = anim::formatSubClipReference(model, reference.clip);
                    playerChanged = true;
                }
                continue;
            }
            std::string path = entry.clip;
            if (transform(path) && !path.empty() && path != entry.clip) {
                entry.clip = path;
                playerChanged = true;
            }
        }
        // layer masks: the path hint (the GUID stays); a deleted file keeps it
        auto follow = [&](std::string& reference) {
            std::string path = reference;
            if (!reference.empty() && transform(path) && !path.empty() && path != reference) {
                reference = path;
                playerChanged = true;
            }
        };
        for (AnimationPlayerLayer& layer : player.layers) {
            follow(layer.mask);
        }
        if (playerChanged) {
            player.needsLoad = true;
            changed = true;
        }
    }

    return changed;
}

SceneResources editor::Project::collectResourcesInRegistry(EntityRegistry* registry) {
    SceneResources resources;
    if (!registry) {
        return resources;
    }

    // alphaBorderAuto is part of the pool id, so it is set like the system drawing it does
    auto addTexture = [&resources](const Texture& texture, bool alphaBorderAuto) {
        if (texture.getPath(0).empty() || texture.isFramebuffer()) {
            return;
        }

        Texture file(texture);
        if (alphaBorderAuto) {
            file.setAlphaBorderAuto(true);
        }

        auto sameRender = [&file](const Texture& other) { return other.getRenderId() == file.getRenderId(); };
        if (std::none_of(resources.textures.begin(), resources.textures.end(), sameRender)) {
            resources.textures.push_back(file);
        }
    };

    auto addFile = [](std::vector<std::string>& files, const std::string& file) {
        if (!file.empty() && std::find(files.begin(), files.end(), file) == files.end()) {
            files.push_back(file);
        }
    };

    auto visitComponents = [&](auto* componentArray, auto&& visitComponent) {
        for (size_t i = 0; i < componentArray->size(); i++) {
            visitComponent(componentArray->getComponentFromIndex(i));
        }
    };

    auto meshes = registry->getComponentArray<MeshComponent>();
    for (size_t i = 0; i < meshes->size(); i++) {
        MeshComponent& mesh = meshes->getComponentFromIndex(i);
        Signature signature = registry->getSignature(meshes->getEntity(i));
        // see RenderSystem::loadMesh
        bool bordered = signature.test(registry->getComponentId<SpriteComponent>()) ||
                        signature.test(registry->getComponentId<TilemapComponent>()) ||
                        signature.test(registry->getComponentId<MeshPolygonComponent>());

        for (unsigned int s = 0; s < mesh.numSubmeshes; s++) {
            Material& material = mesh.submeshes[s].material;
            addTexture(material.baseColorTexture, bordered);
            addTexture(material.emissiveTexture, false);
            addTexture(material.metallicRoughnessTexture, false);
            addTexture(material.occlusionTexture, false);
            addTexture(material.normalTexture, false);
            for (const auto& shaderTexture : material.shaderTextures) {
                addTexture(shaderTexture.second, false);
            }
            for (const auto& shaderTexture : material.extraPass->shaderTextures) {
                addTexture(shaderTexture.second, false);
            }
        }
    }

    // shader library textures of the components without a material
    visitComponents(registry->getComponentArray<UIComponent>(), [&](UIComponent& ui) {
        for (const auto& shaderTexture : ui.shaderTextures) addTexture(shaderTexture.second, false);
    });
    visitComponents(registry->getComponentArray<PointsComponent>(), [&](PointsComponent& points) {
        for (const auto& shaderTexture : points.shaderTextures) addTexture(shaderTexture.second, false);
    });
    visitComponents(registry->getComponentArray<LineRendererComponent>(), [&](LineRendererComponent& lines) {
        for (const auto& shaderTexture : lines.shaderTextures) addTexture(shaderTexture.second, false);
    });
    visitComponents(registry->getComponentArray<TrailRendererComponent>(), [&](TrailRendererComponent& trail) {
        for (const auto& shaderTexture : trail.shaderTextures) addTexture(shaderTexture.second, false);
    });
    visitComponents(registry->getComponentArray<SkyboxComponent>(), [&](SkyboxComponent& sky) {
        for (const auto& shaderTexture : sky.shaderTextures) addTexture(shaderTexture.second, false);
    });

    visitComponents(registry->getComponentArray<UIComponent>(), [&](UIComponent& ui) {
        addTexture(ui.texture, true);
    });

    visitComponents(registry->getComponentArray<ButtonComponent>(), [&](ButtonComponent& button) {
        addTexture(button.textureNormal, true);
        addTexture(button.textureHovered, true);
        addTexture(button.texturePressed, true);
        addTexture(button.textureDisabled, true);
    });

    visitComponents(registry->getComponentArray<SkyboxComponent>(), [&](SkyboxComponent& sky) {
        addTexture(sky.texture, false);
    });

    visitComponents(registry->getComponentArray<TerrainComponent>(), [&](TerrainComponent& terrain) {
        addTexture(terrain.heightMap, false);
        addTexture(terrain.holeMap, false);
        for (Texture& blendMap : terrain.blendMaps) {
            addTexture(blendMap, false);
        }
        for (TerrainSurfaceLayer& layer : terrain.surfaceLayers) {
            forEachTerrainLayerTexture(layer, [&](Texture& texture) {
                addTexture(texture, false);
            });
        }
        for (TerrainFoliageLayer& layer : terrain.foliageLayers) {
            addTexture(layer.densityMap, false);
            addFile(resources.models, layer.meshPath);
        }
    });

    visitComponents(registry->getComponentArray<LightComponent>(), [&](LightComponent& light) {
        addTexture(light.spotMask, false);
    });

    visitComponents(registry->getComponentArray<PointsComponent>(), [&](PointsComponent& points) {
        addTexture(points.texture, true);
    });

    visitComponents(registry->getComponentArray<ReflectionProbeComponent>(), [&](ReflectionProbeComponent& probe) {
        addTexture(probe.texture, false);
        // docs/specs/baked-probes-and-indirect.md R61: a Baked probe's cube ships with its scene
        addTexture(probe.bakedTexture, false);
    });

    visitComponents(registry->getComponentArray<ModelComponent>(), [&](ModelComponent& model) {
        addFile(resources.models, model.filename);
    });

    visitComponents(registry->getComponentArray<AudioSourceComponent>(), [&](AudioSourceComponent& sound) {
        // the source's Load Type rides along (SoundPool::parseClipRef): Auto is the plain file
        if (sound.filename.empty() || sound.loadType == AudioLoadType::Auto) {
            addFile(resources.sounds, sound.filename);
        } else {
            addFile(resources.sounds, sound.filename + "#" + SoundPool::loadTypeName(sound.loadType));
        }
    });

    // Animation Player clips (AnimationClipPool); a model sub-clip is built once its model is
    // loaded, so the model is preloaded too
    visitComponents(registry->getComponentArray<AnimationPlayerComponent>(), [&](AnimationPlayerComponent& player) {
        auto addClip = [&](const std::string& clip) {
            anim::SubClipReference reference;
            if (anim::parseSubClipReference(clip, reference)) {
                addFile(resources.models, reference.model);
            }
            addFile(resources.clips, clip);
        };
        for (const AnimationPlayerClip& entry : player.clips) {
            addClip(entry.clip);
        }
        for (const AnimationPlayerLayer& layer : player.layers) {
            addFile(resources.masks, layer.mask);
        }
    });

    // Animator Controllers (AnimatorAssetPool): the controller, its clips and its layers' masks
    // (read through the engine's file API, as the build will: the pool caches it)
    // bitmap fonts a Text draws (S51 R19): its font and the bitmap fonts among its fallbacks
    visitComponents(registry->getComponentArray<TextComponent>(), [&](TextComponent& text) {
        for (const AssetRef& ref : text.font) {
            const std::string& font = ref.path;
            if (!font.empty() && font != ::jasperengine::pixelart::kBuiltinPixelFont && ::jasperengine::pixelart::isBitmapFontPath(font))
                addFile(resources.bitmapFonts, font);
        }
    });
    visitComponents(registry->getComponentArray<AnimatorComponent>(), [&](AnimatorComponent& animator) {
        if (animator.controller.path.empty()) return;
        addFile(resources.controllers, animator.controller.path);
        std::shared_ptr<const anim::CompiledController> controller = AnimatorAssetPool::controller(animator.controller.path);
        if (!controller) return;
        for (const anim::CompiledLayer& layer : controller->layers) {
            addFile(resources.masks, layer.mask.path);
        }
        for (const anim::AnimatorAssetRef& clip : controller->clips) {
            anim::SubClipReference reference;
            if (anim::parseSubClipReference(clip.path, reference)) {
                addFile(resources.models, reference.model);
            }
            addFile(resources.clips, clip.path);
        }
    });

    // Vertex Animations (VertexAnimationPool); the .vat.glb is the Model's, in `models`
    visitComponents(registry->getComponentArray<VertexAnimatorComponent>(), [&](VertexAnimatorComponent& animator) {
        addFile(resources.vats, animator.animation);
    });

    // UIDocumentComponent: nothing to preload. RmlUi reads a document and its stylesheets when
    // it loads it, and its images through RmlRenderer::LoadTexture, not the texture pool

    return resources;
}

bool editor::Project::Impl::visitLuaPathsInRegistry(EntityRegistry* registry, const std::function<bool(std::string&)>& transform) {
    if (!registry) {
        return false;
    }
    return AssetRefSchema::forEachAssetRef(*registry, [&](AssetRef& ref, const AssetRefSite& site) {
        if (site.base != AssetPathBase::Lua || ref.path.empty()) {
            return;
        }
        std::string path = ref.path;
        if (transform(path)) {
            ref.path = path;
        }
    });
}

bool editor::Project::Impl::detachChildSceneFromParents(uint32_t childSceneId, const std::set<uint32_t>& skippedSceneIds) {
    bool changed = false;

    for (auto& sceneProject : scenes) {
        if (sceneProject.id == childSceneId || skippedSceneIds.find(sceneProject.id) != skippedSceneIds.end()) {
            continue;
        }

        if (!eraseChildSceneReference(sceneProject.childScenes, childSceneId)) {
            continue;
        }

        if (sceneProject.scene) {
            sceneProject.needUpdateRender = true;
            sceneProject.isModified = true;
        }

        changed = true;
    }

    if (changed) {
        // Dropped an inline child, so the Engine layers need rebuilding.
        editor::getEditorHost().resetLastActivatedScene();
    }

    return changed;
}

bool editor::Project::Impl::removeMissingChildSceneReferences(SceneProject& sceneProject) {
    bool changed = false;

    for (auto it = sceneProject.childScenes.begin(); it != sceneProject.childScenes.end();) {
        uint32_t childSceneId = it->id;
        if (facade().getScene(childSceneId)) {
            ++it;
            continue;
        }

        Out::warning("Scene '%s' references missing child scene ID %u. Removing child scene reference.",
            sceneProject.name.c_str(), childSceneId);
        it = sceneProject.childScenes.erase(it);
        changed = true;
    }

    if (changed && sceneProject.scene) {
        sceneProject.needUpdateRender = true;
        sceneProject.isModified = true;
    }

    return changed;
}

void editor::ProjectModels::linkMaterialFile(uint32_t sceneId, Entity entity, unsigned int submeshIndex, const std::string& filePath,
                                             const std::string& version) {
    Project::Impl::MaterialLinkKey key{sceneId, entity, submeshIndex};
    Project::Impl::MaterialLinkEntry entry;
    entry.filePath = fs::path(filePath).lexically_normal().generic_string();
    entry.fileSha1 = version.empty() ? DocumentFiles::fileSha1(impl->projectPath / entry.filePath) : version;
    impl->materialFileLinks[key] = entry;
}

// Which version of the file the submesh of a link made now shows: the one of a link that shows the same
// (its source, for a copy), or the file's when it shows what the file has
std::string editor::Project::Impl::shownMaterialVersion(EntityRegistry* registry, Entity entity, const Material& shown, const std::string& filePath) const {
    const auto same = [&](Material other) {
        other.name = shown.name;
        MeshSystem::keepRendererTexture(registry, entity, shown, other);
        return facade().models().sameLinkedMaterial(shown, other);
    };
    for (const auto& [key, link] : materialFileLinks) {
        if (link.filePath != filePath) continue;
        const auto& [otherScene, otherEntity, otherSubmesh] = key;
        const SceneProject* sceneProject = facade().getScene(otherScene);
        const MeshComponent* mesh = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<MeshComponent>(otherEntity) : nullptr;
        if (mesh && otherSubmesh < mesh->numSubmeshes && same(mesh->submeshes[otherSubmesh].material)) return link.fileSha1;
    }
    const fs::path file = projectPath / filePath;
    try {
        const std::string version = DocumentFiles::fileSha1(file);
        if (version.empty() || same(Stream::decodeMaterial(DocumentFiles::read(file, DocumentKind::Material).root))) return version;
    } catch (const std::exception&) {
        // (does not read: it is not what the submesh shows)
    }
    return MaterialLinkEntry::NOT_THE_FILES;
}

const editor::Project::Impl::MaterialLinkEntry* editor::Project::Impl::findMaterialLink(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const {
    const MaterialLinkKey key{sceneId, entity, submeshIndex};
    const auto it = materialFileLinks.find(key);
    const MaterialLinkEntry* link = it != materialFileLinks.end() ? &it->second : nullptr;
    const SceneProject* sceneProject = findScene<const SceneProject>(sceneId);
    const MeshComponent* mesh = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<MeshComponent>(entity) : nullptr;
    if (!mesh || submeshIndex >= mesh->numSubmeshes) return link;
    const Material& material = mesh->submeshes[submeshIndex].material;
    if (link && link->filePath == material.name.path) return link;
    const std::string filePath = fs::path(material.name.path).lexically_normal().generic_string();
    if (link && link->filePath == filePath) return link;
    if (!Util::isMaterialFile(filePath)) return nullptr;
    // (made before the entry is there: it is not its own source)
    materialFileLinks.erase(key);
    MaterialLinkEntry made{filePath, shownMaterialVersion(sceneProject->scene, entity, material, filePath)};
    return &(materialFileLinks[key] = std::move(made));
}

bool editor::ProjectModels::isMaterialFileLinked(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const {
    return impl->findMaterialLink(sceneId, entity, submeshIndex) != nullptr;
}

std::string editor::ProjectModels::getMaterialFilePath(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const {
    const Project::Impl::MaterialLinkEntry* link = impl->findMaterialLink(sceneId, entity, submeshIndex);
    return link ? link->filePath : std::string();
}

std::string editor::ProjectModels::getMaterialFileVersion(uint32_t sceneId, Entity entity, unsigned int submeshIndex,
                                                          const std::string& filePath) const {
    const std::string file = fs::path(filePath).lexically_normal().generic_string();
    const Project::Impl::MaterialLinkEntry* link = impl->findMaterialLink(sceneId, entity, submeshIndex);
    return link && link->filePath == file ? link->fileSha1 : DocumentFiles::fileSha1(impl->projectPath / file);
}

void editor::ProjectModels::unlinkMaterialFile(uint32_t sceneId, Entity entity, unsigned int submeshIndex) {
    impl->materialFileLinks.erase(Project::Impl::MaterialLinkKey{sceneId, entity, submeshIndex});
}

void editor::ProjectModels::unlinkAllMaterialFiles(uint32_t sceneId, Entity entity) {
    for (auto it = impl->materialFileLinks.begin(); it != impl->materialFileLinks.end();) {
        if (std::get<0>(it->first) == sceneId && std::get<1>(it->first) == entity) {
            it = impl->materialFileLinks.erase(it);
        } else {
            ++it;
        }
    }
}

void editor::ProjectModels::unlinkAllMaterialFiles(uint32_t sceneId) {
    for (auto it = impl->materialFileLinks.begin(); it != impl->materialFileLinks.end();) {
        if (std::get<0>(it->first) == sceneId) {
            it = impl->materialFileLinks.erase(it);
        } else {
            ++it;
        }
    }
}

void editor::Project::Impl::markReferencedSceneIdsPersisted(EntityRegistry* registry) {
    if (!registry) {
        return;
    }

    auto scriptsArray = registry->getComponentArray<ScriptComponent>();
    for (size_t i = 0; i < scriptsArray->size(); i++) {
        ScriptComponent& scriptComponent = scriptsArray->getComponentFromIndex(i);
        for (const auto& scriptEntry : scriptComponent.scripts) {
            for (const auto& property : scriptEntry.properties) {
                const EntityReference* ref = std::get_if<EntityReference>(&property.value);
                if (!ref || ref->sceneId == NULL_PROJECT_SCENE) {
                    continue;
                }
                if (SceneProject* referenced = facade().getScene(ref->sceneId)) {
                    referenced->transientId = false;
                }
            }
        }
    }
}

bool editor::Project::Impl::clearEntityReferencesInScene(SceneProject& sceneProject, uint32_t sceneId) {
    if (!sceneProject.scene) {
        return false;
    }

    bool changed = false;
    auto scriptsArray = sceneProject.scene->getComponentArray<ScriptComponent>();
    for (size_t i = 0; i < scriptsArray->size(); i++) {
        ScriptComponent& scriptComponent = scriptsArray->getComponentFromIndex(i);
        for (auto& scriptEntry : scriptComponent.scripts) {
            for (auto& property : scriptEntry.properties) {
                EntityReference* ref = std::get_if<EntityReference>(&property.value);
                if (!ref || ref->sceneId != sceneId) {
                    continue;
                }
                *ref = EntityReference{NULL_ENTITY, 0};
                changed = true;
            }
        }
    }

    return changed;
}

void editor::Project::Impl::purgeReferencesToScene(uint32_t sceneId) {
    bool detached = false;

    for (auto& sceneProject : scenes) {
        if (sceneProject.id == sceneId) {
            continue;
        }

        bool unlinkedChild = eraseChildSceneReference(sceneProject.childScenes, sceneId);
        bool changed = clearEntityReferencesInScene(sceneProject, sceneId) || unlinkedChild;
        detached = detached || unlinkedChild;

        if (!changed) {
            continue;
        }

        sceneProject.isModified = true;
        if (sceneProject.scene) {
            sceneProject.needUpdateRender = true;
        }

        // A redo would otherwise reconnect whatever scene inherits the id
        CommandHandle::remove(sceneProject.id);

        Out::warning("Scene '%s' referenced the discarded scene, references and history cleared", sceneProject.name.c_str());
    }

    if (detached) {
        // Dropped an inline child, so the Engine layers need rebuilding.
        editor::getEditorHost().resetLastActivatedScene();
    }
}

bool editor::Project::moveSceneFileHints(const std::filesystem::path& oldPath, const std::filesystem::path& newPath) {
    if (impl->projectPath.empty()) {
        return false;
    }

    fs::path oldRelative = normalizeToProjectRelative(oldPath);
    fs::path newRelative = normalizeToProjectRelative(newPath);

    if (oldRelative.empty() || newRelative.empty()) {
        return false;
    }

    bool changed = false;

    for (auto& sceneProject : impl->scenes) {
        if (sceneProject.filepath.empty()) {
            continue;
        }

        fs::path updatedPath;
        if (Impl::remapRelativePath(oldRelative, newRelative, sceneProject.filepath, updatedPath)) {
            const std::string oldStr = FileUtils::portablePath(sceneProject.filepath.string());
            sceneProject.filepath = updatedPath;
            // Update corresponding tab entry
            for (auto& tab : impl->tabs) {
                if (tab.type == TabType::SCENE && tab.filepath == oldStr) {
                    tab.filepath = FileUtils::portablePath(updatedPath.string());
                }
            }
            changed = true;
        }
    }

    if (changed) {
        saveProject();
    }
    return changed;
}

std::vector<editor::SceneProject*> editor::Project::getHtmlUIScenes() {
    std::vector<SceneProject*> result;
    for (SceneProject& sceneProject : impl->scenes) {
        if (sceneProject.scene) {
            result.push_back(&sceneProject);
        }
    }
    for (const std::unique_ptr<PrefabStage>& stage : impl->prefabStages) {
        if (stage && stage->sceneProject.scene) {
            result.push_back(&stage->sceneProject);
        }
    }

    // the played scene runs in place; its child scenes run as copies
    std::scoped_lock lock(impl->playSessionMutex);
    if (impl->activePlaySession && !impl->activePlaySession->cancelled.load(std::memory_order_acquire) &&
        impl->activePlaySession->startupSucceeded.load(std::memory_order_acquire)) {
        for (const Impl::PlayRuntimeScene& entry : impl->activePlaySession->runtimeScenes) {
            if (entry.ownedRuntime && entry.copy && entry.copy->scene &&
                std::find(result.begin(), result.end(), entry.copy) == result.end()) {
                result.push_back(entry.copy);
            }
        }
    }
    return result;
}

namespace {

    // The .material files a registry's submeshes name (Material::name)
    void collectRegistryMaterialFiles(jasperengine::EntityRegistry* registry, std::set<std::string>& files) {
        if (!registry) return;
        auto meshes = registry->getComponentArray<jasperengine::MeshComponent>();
        for (size_t i = 0; i < meshes->size(); i++) {
            const jasperengine::MeshComponent& mesh = meshes->getComponentFromIndex(i);
            for (unsigned int s = 0; s < mesh.numSubmeshes; s++) {
                if (jasperengine::editor::Util::isMaterialFile(mesh.submeshes[s].material.name.path)) {
                    files.insert(std::filesystem::path(mesh.submeshes[s].material.name).lexically_normal().generic_string());
                }
            }
        }
    }

    // Every submesh of `registry` naming `filePath` takes `fileMaterial` (its own GUID kept); true
    // when one changed
    bool applyMaterialFileToRegistry(jasperengine::EntityRegistry* registry, const std::string& filePath,
                                     const jasperengine::Material& fileMaterial, bool updateRender) {
        if (!registry) return false;
        bool changed = false;
        auto meshes = registry->getComponentArray<jasperengine::MeshComponent>();
        for (size_t i = 0; i < meshes->size(); i++) {
            jasperengine::MeshComponent& mesh = meshes->getComponentFromIndex(i);
            uint64_t updateFlags = 0;
            for (unsigned int s = 0; s < mesh.numSubmeshes; s++) {
                jasperengine::Material& material = mesh.submeshes[s].material;
                if (material.name.empty() || std::filesystem::path(material.name).lexically_normal().generic_string() != filePath) continue;
                jasperengine::Material updated = fileMaterial;
                updated.name = jasperengine::AssetRef(filePath, material.name.guid);
                // a Sprite or Tilemap keeps its own texture (#978)
                jasperengine::MeshSystem::keepRendererTexture(registry, meshes->getEntity(i), material, updated);
                if (material == updated) continue;
                updateFlags |= jasperengine::editor::Catalog::getMaterialUpdateFlags(material, updated);
                material = updated;
                mesh.submeshes[s].needUpdateTexture = true;
                changed = true;
            }
            if (updateFlags && updateRender) {
                jasperengine::editor::Catalog::updateEntity(registry, meshes->getEntity(i), updateFlags);
            }
        }
        return changed;
    }

}

std::vector<std::string> editor::ProjectModels::getLinkedMaterialFiles() const {
    std::set<std::string> files;
    for (const auto& [key, entry] : impl->materialFileLinks) {
        files.insert(entry.filePath);
    }
    for (const SceneProject& sceneProject : impl->scenes) collectRegistryMaterialFiles(sceneProject.scene, files);
    // what the loaded prefab assets and their Prefab Mode stages name follows the files too (S98 REQ-29)
    for (const auto& [path, prefab] : impl->prefabAssets) {
        if (prefab.followMaterialFiles) collectRegistryMaterialFiles(prefab.registry.get(), files);
    }
    for (const auto& stage : impl->prefabStages) {
        const Prefab* asset = facade().prefabs().getPrefab(stage->assetPath);
        if (!asset || asset->followMaterialFiles) collectRegistryMaterialFiles(stage->sceneProject.scene, files);
    }
    return std::vector<std::string>(files.begin(), files.end());
}

void editor::ProjectModels::reapplyLinkedMaterialFiles() {
    for (const std::string& linked : getLinkedMaterialFiles()) {
        try {
            applyLinkedMaterialFile(linked, Stream::decodeMaterial(DocumentFiles::read(impl->projectPath / linked, DocumentKind::Material).root));
        } catch (const std::exception& e) {
            Out::warning("Could not read material %s: %s", linked.c_str(), e.what());
        }
    }
}

bool editor::ProjectModels::sameLinkedMaterial(const Material& copy, const Material& fileMaterial) const {
    // as a load compares them (applyLinkedMaterialFiles of a registry): a reference by path alone (what a
    // .material file holds) and one with the GUID its load resolved name the same asset, and the
    // copy's name keeps the GUID of the link
    Material resolvedCopy = copy;
    Material resolvedFile = fileMaterial;
    resolvedFile.name = AssetRef(resolvedFile.name.path, copy.name.guid);
    resolveMaterialRefGuids(resolvedCopy);
    resolveMaterialRefGuids(resolvedFile);
    return resolvedCopy == resolvedFile;
}

void editor::ProjectModels::applyLinkedMaterialFile(const std::string& relativePath, const Material& fileMaterial, bool inFile) {
    const std::string filePath = fs::path(relativePath).lexically_normal().generic_string();
    const std::string version = inFile ? DocumentFiles::fileSha1(impl->projectPath / filePath) : std::string();
    Material updatedMaterial = fileMaterial;
    updatedMaterial.name = filePath;

    // the submeshes that name the file and have no entry yet
    for (const SceneProject& sceneProject : impl->scenes) {
        if (!sceneProject.scene) continue;
        auto meshes = sceneProject.scene->getComponentArray<MeshComponent>();
        for (size_t i = 0; i < meshes->size(); i++) {
            const MeshComponent& mesh = meshes->getComponentFromIndex(i);
            for (unsigned int s = 0; s < mesh.numSubmeshes; s++) {
                const std::string& name = mesh.submeshes[s].material.name.path;
                if (name == filePath || (Util::isMaterialFile(name) && fs::path(name).lexically_normal().generic_string() == filePath))
                    impl->findMaterialLink(sceneProject.id, meshes->getEntity(i), s);
            }
        }
    }

    for (auto it = impl->materialFileLinks.begin(); it != impl->materialFileLinks.end();) {
        const auto [keySceneId, keyEntity, keySubmeshIndex] = it->first;
        SceneProject* sceneProject = facade().getScene(keySceneId);
        MeshComponent* mesh = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<MeshComponent>(keyEntity) : nullptr;
        if (!mesh || keySubmeshIndex >= mesh->numSubmeshes) {
            it = impl->materialFileLinks.erase(it);
            continue;
        }
        // the material no longer names the linked file (an undo, say): the link is gone
        const std::string currentName = fs::path(mesh->submeshes[keySubmeshIndex].material.name).lexically_normal().generic_string();
        if (currentName != it->second.filePath) {
            it = impl->materialFileLinks.erase(it);
            continue;
        }
        if (it->second.filePath != filePath) {
            ++it;
            continue;
        }
        if (inFile) {
            const std::string shown = std::exchange(it->second.fileSha1, version);
            // only the editor's own lines are new (its GUID): the submesh shows the file already, or an
            // edit made on it that is not written yet
            if (shown != version && assetio::madeByOwnWrites(version, shown)) {
                ++it;
                continue;
            }
        }
        // a Sprite or Tilemap keeps its own texture (#978)
        Material applied = updatedMaterial;
        MeshSystem::keepRendererTexture(sceneProject->scene, keyEntity, mesh->submeshes[keySubmeshIndex].material, applied);
        if (!sameLinkedMaterial(mesh->submeshes[keySubmeshIndex].material, applied)) {
            // a new shader, features or render state reload the mesh, parameters its uniforms
            const uint64_t updateFlags = Catalog::getMaterialUpdateFlags(mesh->submeshes[keySubmeshIndex].material, applied);
            mesh->submeshes[keySubmeshIndex].material = applied;
            mesh->submeshes[keySubmeshIndex].needUpdateTexture = true;
            Catalog::updateEntity(sceneProject->scene, keyEntity, updateFlags);
            sceneProject->needUpdateRender = true;
            sceneProject->isModified = true;
        }
        ++it;
    }

    // The prefab assets follow (S98 REQ-29), unmodified: their files are written only when they
    // are saved, and what the instances read from them now matches what the instances show. A
    // Prefab Mode stage of one shows the file too; one that matched its asset still does.
    for (auto& [prefabPath, prefab] : impl->prefabAssets) {
        // a file from before REQ-29 keeps its embedded copies, in its stages too
        if (!prefab.followMaterialFiles) continue;
        std::vector<std::pair<PrefabStage*, bool>> stages;
        for (const auto& stage : impl->prefabStages) {
            if (stage->assetPath.lexically_normal() == prefabPath.lexically_normal()) {
                stages.emplace_back(stage.get(), false);
            }
        }
        if (!stages.empty()) {
            const std::string before = YAML::Dump(facade().prefabs().encodePrefabNode(prefabPath));
            for (auto& [stage, synced] : stages) synced = stage->syncedAsset == before;
        }
        if (!applyMaterialFileToRegistry(prefab.registry.get(), filePath, fileMaterial, false)) {
            continue;
        }
        prefab.contentVersion++;
        for (auto& [stage, synced] : stages) {
            if (applyMaterialFileToRegistry(stage->sceneProject.scene, filePath, fileMaterial, true)) {
                stage->sceneProject.needUpdateRender = true;
            }
            if (synced) {
                stage->syncedAsset = YAML::Dump(facade().prefabs().encodePrefabNode(prefabPath));
            }
        }
    }
}

// Imports an FBX when its .glb is missing or stale, or always when forced; without canReplace only
// a missing one is created. False when there is no .glb to load.
static bool importFbx(const fs::path& fbxPath, const fs::path& glbPath, const fs::path& assetsRoot, bool force, bool canReplace, bool& written) {
    written = false;
    const std::string fbxName = editor::FileUtils::pathToUtf8(fbxPath.filename());

    const editor::FbxImporter::State state = editor::FbxImporter::getState(fbxPath, glbPath, assetsRoot);
    if (state == editor::FbxImporter::State::UpToDate && !force) {
        return true;
    }
    if (!canReplace && state != editor::FbxImporter::State::Missing) {
        if (force) {
            editor::Out::warning("Cannot reimport %s while a project export is running", fbxName.c_str());
        }
        return true;
    }

    editor::Out::info("Importing %s", fbxName.c_str());
    // the converted glTF goes to the editor's import cache (.jasperengine/imported), which an MCP
    // call's deny-by-default guard refuses: the editor names the one file it writes (util/SafeWrite.h)
    jasperengine::editor::safewrite::EditorInternal ownImport(glbPath);
    const editor::FbxImporter::Result result = editor::FbxImporter::import(fbxPath, glbPath, assetsRoot, force);
    // one line per model (S98 REQ-34): the list is the model's import report
    if (!result.warnings.empty()) {
        editor::Out::warning("%s", editor::FbxImporter::summarizeWarnings(fbxName, result.warnings).c_str());
    }
    for (const std::string& note : result.notes) {
        editor::Out::info("%s: %s", fbxName.c_str(), note.c_str());
    }
    if (!result.success) {
        editor::Out::error("Cannot import %s: %s", fbxName.c_str(), result.error.c_str());
        // A stale import still loads
        return state != editor::FbxImporter::State::Missing;
    }
    written = true;
    // (the database sees the FBX, which has no contents of its own: the model is this file)
    editor::ModelContents contents;
    if (editor::scanModelFile(glbPath, contents)) {
        editor::reportModelLimits(fbxName, contents);
    }
    return true;
}

fs::path editor::ProjectModels::getImportedModelPath(const fs::path& fbxPath) const {
    return FileUtils::pathFromUtf8(MeshSystem::getFbxImportPath(FileUtils::pathToUtf8(fbxPath)));
}

bool editor::Project::Impl::convertFbxModel(const fs::path& fbxPath, bool force) {
    bool exported;
    {
        std::lock_guard<std::mutex> lock(fbxImportMutex);
        exported = exportedImports.count(fbxPath.lexically_normal()) > 0;
    }
    const fs::path glbPath = facade().models().getImportedModelPath(fbxPath);
    bool written = false;
    importFbx(fbxPath, glbPath, facade().getAssetsPath(), force, !exported, written);
    if (written) {
        queueModelReload(fbxPath);
        return true;
    }
    // kept as it is while an export reads it: no failure, the next check after it reimports it
    std::error_code ec;
    if (exported && fs::exists(glbPath, ec)) {
        return true;
    }
    const bool current = FbxImporter::getState(fbxPath, glbPath, facade().getAssetsPath()) == FbxImporter::State::UpToDate;
    if (!current) {
        // the loads that waited for it run now, and say why they fail
        std::lock_guard<std::mutex> lock(fbxImportMutex);
        modelLoadRetries.insert(fbxPath.lexically_normal());
    }
    return current;
}

editor::ProjectModels::ModelImport editor::ProjectModels::requestModelImport(const fs::path& fbxPath, ModelImportRequest request) {
    const bool force = request == ModelImportRequest::Reimport;
    // The import mirrors the assets directory
    if (!facade().isInsideAssetsPath(fbxPath)) {
        Out::error("Cannot import %s: it is outside the project assets", FileUtils::pathToUtf8(fbxPath.filename()).c_str());
        return ModelImport::Failed;
    }
    std::error_code ec;
    if (!fs::is_regular_file(fbxPath, ec)) {
        Out::error("Cannot import %s: the file does not exist", FileUtils::pathToUtf8(fbxPath.filename()).c_str());
        return ModelImport::Failed;
    }
    const bool imported = fs::exists(getImportedModelPath(fbxPath), ec);
    if (!force && !imported && impl->fbxImports->hasFailed(fbxPath)) {
        return ModelImport::Failed;
    }
    if (force || !impl->fbxImports->isPending(fbxPath)) {
        // A thumbnail can draw the existing import immediately. Its freshness check
        // must not turn a loaded scene model back into a pending one.
        const bool check = imported && request == ModelImportRequest::Preview;
        impl->fbxImports->request(fbxPath, force, check ? FbxImportQueue::Cause::Check : FbxImportQueue::Cause::Request);
    }
    return imported && !force ? ModelImport::Ready : ModelImport::Pending;
}

bool editor::ProjectModels::isModelImportPending(const fs::path& fbxPath) const {
    return impl->fbxImports->isPending(fbxPath);
}

bool editor::ProjectModels::isModelReloadPending(const std::string& filename) {
    if (!FbxImporter::isFbxFile(filename)) {
        return false;
    }
    const fs::path fbxPath = facade().resolveAssetPath(FileUtils::pathFromUtf8(filename)).lexically_normal();
    if (impl->fbxImports->isPending(fbxPath)) {
        return true;
    }
    std::lock_guard<std::mutex> lock(impl->fbxImportMutex);
    return impl->modelReloads.count(fbxPath) > 0;
}

bool editor::ProjectModels::importFbxModel(const fs::path& fbxPath, bool force, bool* failed) {
    if (failed) *failed = false;
    // REQ-32: the main thread never converts a model (nor waits for one)
    if (getEditorHost().isMainThread()) {
        return requestModelImport(fbxPath, force ? ModelImportRequest::Reimport : ModelImportRequest::Load) != ModelImport::Failed;
    }
    if (!facade().isInsideAssetsPath(fbxPath)) {
        Out::error("Cannot import %s: it is outside the project assets", FileUtils::pathToUtf8(fbxPath.filename()).c_str());
        return false;
    }
    if (impl->fbxImports->convertNow(fbxPath, force)) return true;
    if (failed) *failed = true;
    std::error_code ec;
    // A stale import still loads
    return fs::exists(getImportedModelPath(fbxPath), ec);
}

editor::ProjectModels::ModelImport editor::ProjectModels::prepareModelFile(const std::string& modelPath) {
    if (!FbxImporter::isFbxFile(modelPath)) {
        return ModelImport::Ready;
    }
    return requestModelImport(facade().resolveAssetPath(FileUtils::pathFromUtf8(modelPath)));
}

bool editor::Project::Impl::isModelLoadWaiting(const std::string& filename) {
    const fs::path fbxPath = facade().resolveAssetPath(FileUtils::pathFromUtf8(filename)).lexically_normal();
    std::error_code ec;
    // an old import loads and reloads when the new one lands; a missing FBX fails as before
    if (fs::exists(facade().models().getImportedModelPath(fbxPath), ec) || !facade().isInsideAssetsPath(fbxPath) || !fs::is_regular_file(fbxPath, ec)) {
        return false;
    }
    return facade().models().requestModelImport(fbxPath) == ProjectModels::ModelImport::Pending;
}

void editor::ProjectModels::whenModelImported(const fs::path& fbxPath, std::function<void()> then) {
    std::lock_guard<std::mutex> lock(impl->fbxImportMutex);
    impl->modelImportWaiters.emplace_back(fbxPath.lexically_normal(), std::move(then));
}

editor::ProjectModels::ModelImportProgress editor::ProjectModels::getModelImportProgress() const {
    const FbxImportQueue::Progress progress = impl->fbxImports->progress();
    ModelImportProgress result;
    result.batch = progress.batch;
    result.done = progress.done;
    result.total = progress.total;
    result.failed = progress.failed;
    result.active = progress.active;
    return result;
}

void editor::Project::Impl::queueModelReload(const fs::path& fbxPath) {
    std::lock_guard<std::mutex> lock(fbxImportMutex);
    modelReloads.insert(fbxPath.lexically_normal());
}

bool editor::Project::Impl::reloadModelFile(const fs::path& fbxPath, bool synchronous) {
    const std::string filename = FileUtils::pathToUtf8(fbxPath);
    const std::string key = MeshSystem::getModelFilenameKey(filename);
    const fs::path glbPath = facade().models().getImportedModelPath(fbxPath);

    // A model whose cook changes its geometry (Scale Factor) reloads from that cook, not from the new
    // import at another size (#1138): its placed copies keep the previous cook, and the reload is
    // queued again (loading meanwhile) until the cook lands, fails or is cancelled. An export or a
    // Play start that needs it now is told it is still loading (an export waits for those cooks first).
    ModelCookQueue& cooks = ModelCookQueue::get();
    if (cooks.getProject() == &facade() && facade().isInsideAssetsPath(fbxPath) &&
            cooks.waitsForCook(facade().normalizeToAssetsRelative(fbxPath.lexically_normal()).generic_string())) {
        return false;
    }

    // A parsed model of another import reloads to keep its part arrangement, unloaded ones read the
    // new file anyway. A load in flight would put the old file back in the pool, so the reload waits.
    std::vector<std::pair<SceneProject*, std::vector<Entity>>> reloads;
    for (SceneProject& sceneProject : scenes) {
        if (!sceneProject.scene) {
            continue;
        }
        std::shared_ptr<MeshSystem> meshSystem = sceneProject.scene->getSystem<MeshSystem>();
        const std::unordered_set<Entity> sceneEntities(sceneProject.entities.begin(), sceneProject.entities.end());
        std::vector<Entity> users;
        auto models = sceneProject.scene->getComponentArray<ModelComponent>();
        for (size_t i = 0; i < models->size(); i++) {
            const ModelComponent& model = models->getComponentFromIndex(i);
            const Entity entity = models->getEntity(i);
            if (model.filename.empty() || MeshSystem::getModelFilenameKey(model.filename) != key) {
                continue;
            }
            if (meshSystem->isAsyncModelLoadPending(entity, model.filename)) {
                return false;
            }
            if (model.gltfModel && sceneEntities.count(entity) && !FbxImporter::isCurrentImport(*model.gltfModel, glbPath)) {
                users.push_back(entity);
            }
        }
        reloads.emplace_back(&sceneProject, users);
    }

    MeshSystem::invalidateModelFile(filename);
    // its sub-clips (AnimationClipPool "<model>#*"), their documents and the players using them
    AnimationClipDocument::filesChanged({fbxPath.lexically_normal()}, &facade());
    std::optional<Engine::LoadInCallScope> inCall;
    if (synchronous) inCall.emplace();
    std::shared_ptr<ModelImportNodes> importNodes = std::make_shared<ModelImportNodes>();
    if (!FbxImporter::readNodes(glbPath, *importNodes)) {
        importNodes.reset();
    }
    for (const auto& [sceneProject, users] : reloads) {
        std::shared_ptr<MeshSystem> meshSystem = sceneProject->scene->getSystem<MeshSystem>();
        meshSystem->reloadFoliageMesh(filename);
        meshSystem->retryFailedModelLoads(filename);
        sceneProject->needUpdateRender = true;

        for (Entity entity : users) {
            const ModelComponent& model = sceneProject->scene->getComponent<ModelComponent>(entity);
            // Not a user edit: the redo steps stay (undoing it puts the parts of the old import back)
            ModelLoadCmd* load = new ModelLoadCmd(&facade(), sceneProject->id, entity, model.filename, model.mergeStaticMeshes);
            // the parts of the nodes the new import still has keep their GameObjects and what the
            // scene set on them, as reopening the scene does
            if (importNodes) {
                load->keepParts(importNodes);
            }
            CommandHandle::get(sceneProject->id)->insertCommand(load);
        }
    }
    inCall.reset();
    // a reimport that moved the nodes (Collapse Single Root, spec S94 F51) says once what that
    // means for the project: what stands elsewhere now and which paths no longer resolve
    FbxImporter::Result::Relayout relayout;
    bool firstReport = false;
    if (FbxImporter::getRelayout(fbxPath, relayout, &firstReport) && firstReport && facade().isInsideAssetsPath(fbxPath)) {
        std::string text;
        ModelAudit::relayoutJson(facade(), facade().normalizeToAssetsRelative(fbxPath.lexically_normal()).generic_string(), relayout, text);
        Out::warning("%s", text.c_str());
    }
    return true;
}

void editor::ProjectModels::noteModelReloadWarning(const std::string& line) {
    impl->modelReloadWarnings.push_back(line);
}

std::vector<std::string> editor::ProjectModels::takeModelReloadWarnings() {
    std::vector<std::string> lines;
    lines.swap(impl->modelReloadWarnings);
    return lines;
}

fs::path editor::Project::Impl::applyModelReloads(bool synchronous) {
    std::set<fs::path> reloads;
    {
        std::lock_guard<std::mutex> lock(fbxImportMutex);
        reloads.swap(modelReloads);
    }
    fs::path waiting;
    for (const fs::path& fbxPath : reloads) {
        if (!reloadModelFile(fbxPath, synchronous)) {
            queueModelReload(fbxPath);
            waiting = fbxPath;
        }
    }
    return waiting;
}

void editor::ProjectModels::importFbxModels() {
    // S98 REQ-12: only the FBX files a build would ship (every one under Ship All Assets without
    // exclusions, which plans nothing); the plan reads the dependency index on the main thread
    std::shared_ptr<AssetStrippingPlan> plan;
    const AssetStrippingSettings stripping = facade().settings().getAssetStripping();
    if (stripping.mode == AssetStrippingMode::ReferencedOnly || !stripping.exclude.empty()) {
        auto planned = std::make_shared<std::promise<std::shared_ptr<AssetStrippingPlan>>>();
        std::future<std::shared_ptr<AssetStrippingPlan>> plannedFuture = planned->get_future();
        editor::getEditorHost().enqueueMainThreadTask([this, planned]() {
            planned->set_value(std::make_shared<AssetStrippingPlan>(AssetStrippingPlan::make(facade())));
        });
        plan = plannedFuture.get();
    }
    std::error_code ec;
    for (watch::LinkedDirectoryIterator it(facade().getAssetsPath(), fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        // Hidden, build, Recordings and EditorSettings directories hold no assets (S27 R31)
        if (it->is_directory(ec) && facade().isNonAssetDir(it->path())) {
            it.disable_recursion_pending();
            continue;
        }
        if (FbxImporter::isFbxFile(it->path()) && it->is_regular_file(ec)) {
            if (plan && !plan->leftOutReason(FileUtils::pathToGenericUtf8(facade().normalizeToProjectRelative(it->path()))).empty()) continue;
            impl->fbxImports->request(it->path());
        }
    }
    // with the imports already running: their reloads are queued once this returns
    impl->fbxImports->drain();
}

void editor::ProjectModels::setFbxImportsPaused(bool paused) {
    impl->fbxImportsPaused = paused;
    if (!paused) {
        std::lock_guard<std::mutex> lock(impl->fbxImportMutex);
        impl->exportedImports.clear();
    }
}

int editor::ProjectModels::countModelReloadsWaitingForCook() {
    ModelCookQueue& cooks = ModelCookQueue::get();
    if (cooks.getProject() != &facade()) {
        return 0;
    }
    std::set<fs::path> reloads;
    {
        std::lock_guard<std::mutex> lock(impl->fbxImportMutex);
        reloads = impl->modelReloads;
    }
    int waiting = 0;
    for (const fs::path& fbxPath : reloads) {
        if (facade().isInsideAssetsPath(fbxPath) &&
                cooks.isPending(facade().normalizeToAssetsRelative(fbxPath.lexically_normal()).generic_string(), ModelFamily::Desktop)) {
            waiting++;
        }
    }
    return waiting;
}

bool editor::ProjectModels::flushFbxReloads(std::string& error) {
    // The export's thread imported every FBX before (importFbxModels), so none is left to wait for
    const fs::path waiting = impl->applyModelReloads(true);
    if (!waiting.empty()) {
        error = "Cannot export: " + FileUtils::pathToUtf8(waiting.filename()) + " is still loading. Export again once it finishes.";
        return false;
    }
    return true;
}

std::map<fs::path, std::vector<const editor::SceneProject*>> editor::Project::Impl::collectSceneModelFiles() const {
    auto fbxPathOf = [this](const std::string& filename) -> fs::path {
        return FbxImporter::isFbxFile(filename) ? facade().resolveAssetPath(FileUtils::pathFromUtf8(filename)).lexically_normal() : fs::path();
    };

    std::map<fs::path, std::vector<const SceneProject*>> files;
    for (const SceneProject& sceneProject : scenes) {
        if (!sceneProject.scene) {
            continue;
        }
        const std::unordered_set<Entity> sceneEntities(sceneProject.entities.begin(), sceneProject.entities.end());
        auto models = sceneProject.scene->getComponentArray<ModelComponent>();
        for (size_t i = 0; i < models->size(); i++) {
            const ModelComponent& model = models->getComponentFromIndex(i);
            const fs::path fbxPath = fbxPathOf(model.filename);
            if (fbxPath.empty() || !sceneEntities.count(models->getEntity(i))) {
                continue;
            }
            std::vector<const SceneProject*>& unloadedScenes = files[fbxPath];
            if (!model.gltfModel && (unloadedScenes.empty() || unloadedScenes.back() != &sceneProject)) {
                unloadedScenes.push_back(&sceneProject);
            }
        }
        // Foliage saves no model parts, so it never needs a reload
        auto terrains = sceneProject.scene->getComponentArray<TerrainComponent>();
        for (size_t i = 0; i < terrains->size(); i++) {
            for (const TerrainFoliageLayer& layer : terrains->getComponentFromIndex(i).foliageLayers) {
                const fs::path fbxPath = fbxPathOf(layer.meshPath);
                if (!fbxPath.empty()) {
                    files[fbxPath];
                }
            }
        }
    }
    return files;
}

// Records which import the saved parts of each FBX model come from, so an export can check
// a scene it cannot reload against the current FBX
void editor::Project::Impl::updateSceneImports(SceneProject* sceneProject) {
    if (!sceneProject->scene) {
        return;
    }
    const std::unordered_set<Entity> sceneEntities(sceneProject->entities.begin(), sceneProject->entities.end());
    // FBX -> the import its models were loaded from, empty when one is not loaded or they differ
    std::map<std::string, std::string> loaded;
    auto models = sceneProject->scene->getComponentArray<ModelComponent>();
    for (size_t i = 0; i < models->size(); i++) {
        const ModelComponent& model = models->getComponentFromIndex(i);
        if (!FbxImporter::isFbxFile(model.filename) || !sceneEntities.count(models->getEntity(i))) {
            continue;
        }
        const std::string key = facade().normalizeToAssetsRelative(facade().resolveAssetPath(FileUtils::pathFromUtf8(model.filename.path))).generic_string();
        const std::string id = model.gltfModel ? FbxImporter::getImportId(*model.gltfModel) : std::string();
        auto it = loaded.emplace(key, id).first;
        if (it->second != id) {
            it->second.clear();
        }
    }

    std::map<std::string, std::string> imports;
    for (const auto& [key, id] : loaded) {
        auto saved = sceneProject->imports.find(key);
        if (!id.empty()) {
            imports[key] = id;
        } else if (saved != sceneProject->imports.end()) {
            imports[key] = saved->second;
        }
    }
    sceneProject->imports = std::move(imports);
}

bool editor::ProjectModels::prepareFbxModelsForExport(std::string& error) {
    const fs::path assetsRoot = facade().getAssetsPath();
    const auto files = impl->collectSceneModelFiles();
    {
        std::lock_guard<std::mutex> lock(impl->fbxImportMutex);
        for (const auto& entry : files) {
            impl->exportedImports.insert(entry.first);
        }
    }

    for (const auto& [fbxPath, unloadedScenes] : files) {
        const std::string key = facade().normalizeToAssetsRelative(fbxPath).generic_string();
        const std::string fbxName = FileUtils::pathToUtf8(fbxPath.filename());
        std::error_code ec;
        if (!fs::is_regular_file(fbxPath, ec)) {
            error = "Cannot export: " + key + " is missing";
            return false;
        }

        // A scene that cannot reload keeps the model parts saved with it, which must come from this FBX
        const std::string sourceId = FbxImporter::getSourceId(fbxPath);
        std::string outdatedScenes;
        for (const SceneProject* sceneProject : unloadedScenes) {
            auto saved = sceneProject->imports.find(key);
            if (saved == sceneProject->imports.end() || saved->second != sourceId) {
                outdatedScenes += (outdatedScenes.empty() ? "" : ", ") + sceneProject->name;
            }
        }
        if (!outdatedScenes.empty()) {
            error = "Cannot export: " + fbxName + " changed after these scenes were saved: " + outdatedScenes +
                ". Open them in the editor so their models reload, save them, then export again.";
            return false;
        }

        // the export's thread imported it (importFbxModels): this thread converts nothing (S98 REQ-32)
        const fs::path glbPath = getImportedModelPath(fbxPath);
        if (FbxImporter::getState(fbxPath, glbPath, assetsRoot) != FbxImporter::State::UpToDate) {
            error = "Cannot export: " + fbxName + " could not be imported";
            return false;
        }
        for (const fs::path& missing : FbxImporter::findMissingLinkedFiles(fbxPath, glbPath)) {
            Out::warning("%s uses %s, which is missing, so it is exported without that texture",
                fbxName.c_str(), FileUtils::pathToUtf8(missing.filename()).c_str());
        }
    }
    return true;
}

void editor::ProjectModels::refreshFbxImports() {
    // the requests of a frame (a scene's models) make one batch
    impl->fbxImports->start();

    // A playing scene would restore its snapshot over the reload on Stop
    if (impl->fbxImportsPaused || facade().isAnyScenePlaying()) {
        return;
    }

    impl->applyModelReloads(false);

    std::set<fs::path> retries;
    std::vector<std::function<void()>> landed;
    {
        std::lock_guard<std::mutex> lock(impl->fbxImportMutex);
        retries.swap(impl->modelLoadRetries);
        for (auto it = impl->modelImportWaiters.begin(); it != impl->modelImportWaiters.end();) {
            if (impl->fbxImports->isPending(it->first)) {
                ++it;
                continue;
            }
            landed.push_back(std::move(it->second));
            it = impl->modelImportWaiters.erase(it);
        }
    }
    for (const fs::path& fbxPath : retries) {
        for (SceneProject& sceneProject : impl->scenes) {
            if (sceneProject.scene) {
                sceneProject.scene->getSystem<MeshSystem>()->retryFailedModelLoads(FileUtils::pathToUtf8(fbxPath));
            }
        }
    }
    for (const std::function<void()>& then : landed) {
        then();
    }

    const auto now = std::chrono::steady_clock::now();
    if (impl->fbxImports->progress().active || impl->projectPath.empty() ||
        std::chrono::duration<double>(now - impl->lastFbxImportCheck).count() < Project::Impl::fbxImportCheckIntervalSec) {
        return;
    }
    impl->lastFbxImportCheck = now;

    // The scenes' FBX files that changed (hashing them is the queue's job); a failed one is tried
    // again once it changes
    for (const auto& entry : impl->collectSceneModelFiles()) {
        // only checked: no import is pending while the check finds the file current (#1138's follow-up:
        // get_model_info.loading said true for a frame every second)
        impl->fbxImports->request(entry.first, false, FbxImportQueue::Cause::Check);
    }
}

editor::SceneRender* editor::Project::Impl::createSceneRender(SceneType type, Scene* scene) const {
    if (!scene) {
        return nullptr;
    }

    pauseEngineScene(scene, true);
    // its bodies exist only in Play (S96 REQ-17): showing it in the Scene view makes none
    scene->getSystem<PhysicsSystem>()->setEditTime(true);
    // a scene being edited holds its light effects at time 0 (S105 R4) until Play
    scene->setLightEffectsEditMode(true);
    // an edited scene's Rule layers re-solve on every change of what they read (S106 R33); a Play
    // copy is a game's
    if (auto tilemaps = scene->findSystem<TilemapSystem>()) tilemaps->setEditMode(true);

    SceneRender* sceneRender = nullptr;
    switch (type) {
        case SceneType::SCENE_2D:
            sceneRender = new SceneRender2D(scene, canvasWidth, canvasHeight, false);
            break;
        case SceneType::SCENE_UI:
            sceneRender = new SceneRender2D(scene, canvasWidth, canvasHeight, true);
            break;
        case SceneType::SCENE_3D:
        default:
            sceneRender = new SceneRender3D(scene);
            break;
    }

    // the UI size of the scene's Canvas Scaler for the Game view (the canvas when it follows it)
    facade().applyEditCanvasScale(scene, type, sceneRender);

    return sceneRender;
}

Entity editor::Project::Impl::createDefaultCamera(SceneType type, Scene* scene) const {
    if (!scene) {
        return NULL_ENTITY;
    }
    // a 2D or 3D scene draws through a Camera GameObject of its own, else the world draws nowhere
    // (Unity's "No cameras rendering"; an older 2D scene got its "Main Camera" by migration). A UI
    // scene draws through this UI camera, as an overlay canvas needs none
    if (type != SceneType::SCENE_UI){
        return NULL_ENTITY;
    }

    Entity defaultCamera = scene->createSystemEntity();
    scene->addComponent<CameraComponent>(defaultCamera, {});
    scene->addComponent<Transform>(defaultCamera, {});

    CameraComponent& camera = scene->getComponent<CameraComponent>(defaultCamera);
    camera.transparentSort = false;
    camera.depthTest = false;

    camera.type = CameraType::CAMERA_UI;

    Transform& cameratransform = scene->getComponent<Transform>(defaultCamera);
    cameratransform.position = Vector3(0.0, 0.0, 1.0);

    return defaultCamera;
}

void editor::Project::checkUnsavedAndExecute(uint32_t sceneId, std::function<void()> action) {
    SceneProject* sceneProject = getScene(sceneId);

    if (sceneProject && hasSceneUnsavedChanges(sceneId)) {
        editor::getEditorHost().registerThreeButtonAlert(
            "Unsaved Changes",
            "There are unsaved changes. Do you want to save first?",
            [this, sceneId, action]() {
                saveScene(sceneId, [action](bool success) {
                    if (success && action) action();
                });
            },
            [action]() {
                // No callback - execute action without saving
                if (action) action();
            },
            nullptr // Cancel: do nothing, keep scene open
        );
    } else {
        // No unsaved changes, execute action directly
        if (action) action();
    }
}

std::string editor::Project::getName() const {
    return impl->name; 
}

void editor::Project::setName(std::string name){
    this->impl->name = name;
    this->impl->libName = toIdentifier(name);
    if (!impl->settingsSnapshot) editor::getEditorHost().updateWindowTitle(name);
}

void editor::ProjectSettings::setCanvasSize(unsigned int width, unsigned int height){
    this->impl->canvasWidth = width;
    this->impl->canvasHeight = height;

    for (SceneProject* sceneProjectPtr : facade().getScenesAndPrefabStages()) {
        SceneProject& sceneProject = *sceneProjectPtr;
        if (!sceneProject.scene) {
            continue;
        }

        if (sceneProject.playState == ScenePlayState::STOPPED) {
            facade().applyEditCanvasScale(sceneProject.scene, sceneProject.sceneType, sceneProject.sceneRender);
        } else if (sceneProject.sceneRender && sceneProject.sceneType != SceneType::SCENE_3D) {
            static_cast<SceneRender2D*>(sceneProject.sceneRender)->setCanvasFrameSize(width, height);
        }

        sceneProject.needUpdateRender = true;
    }
}

unsigned int editor::ProjectSettings::getCanvasWidth() const{
    return impl->canvasWidth;
}

unsigned int editor::ProjectSettings::getCanvasHeight() const{
    return impl->canvasHeight;
}

void editor::ProjectSettings::setScalingMode(Scaling scalingMode){
    this->impl->scalingMode = scalingMode;
}

Scaling editor::ProjectSettings::getScalingMode() const{
    return impl->scalingMode;
}

void editor::ProjectSettings::setUIScale(const CanvasScalerSettings& uiScale){
    this->impl->uiScale = uiScale;
    if (impl->settingsSnapshot) return;
    // the Engine's default is what edit-mode scenes on the project default resolve to as well
    Engine::setDefaultCanvasScaler(uiScale);
    facade().applyEditCanvasScaleToAll();
}

const CanvasScalerSettings& editor::ProjectSettings::getUIScale() const{
    return impl->uiScale;
}

void editor::Project::setEditViewSize(float width, float height, float dpi){
    if (width == impl->editViewWidth && height == impl->editViewHeight && dpi == impl->editViewDpi)
        return;
    impl->editViewWidth = width;
    impl->editViewHeight = height;
    impl->editViewDpi = dpi;
    applyEditCanvasScaleToAll();
}

void editor::Project::getEditViewSize(float& width, float& height, float& dpi) const{
    width = (impl->editViewWidth > 0.0f) ? impl->editViewWidth : (float)impl->canvasWidth;
    height = (impl->editViewHeight > 0.0f) ? impl->editViewHeight : (float)impl->canvasHeight;
    dpi = impl->editViewDpi;
}

void editor::Project::applyEditCanvasScale(Scene* scene, SceneType type, SceneRender* sceneRender) const{
    if (!scene)
        return;

    // the Canvas Scaler as the Game view's game would compute it: its view and the game
    // canvas the scaling mode gives that view. Unscaled, edit mode lays out that game canvas too:
    // a simulated device's (1280x590 under Fit Width), as Play does, not the project canvas (#610)
    float viewWidth, viewHeight, dpi;
    getEditViewSize(viewWidth, viewHeight, dpi);
    int gameCanvasWidth = (int)impl->canvasWidth, gameCanvasHeight = (int)impl->canvasHeight;
    Rect viewRect;
    Engine::computeViewLayout((int)std::lround(viewWidth), (int)std::lround(viewHeight), (int)impl->canvasWidth, (int)impl->canvasHeight, impl->scalingMode,
                              gameCanvasWidth, gameCanvasHeight, viewRect);
    scene->updateCanvasScale(viewRect.getWidth(), viewRect.getHeight(), (float)gameCanvasWidth, (float)gameCanvasHeight, dpi);

    const CanvasScalerResult& scale = scene->getCanvasScale();
    const bool uiScaled = scale.scaled && type == SceneType::SCENE_UI;
    const float frameWidth = uiScaled ? scale.uiWidth : (float)gameCanvasWidth;
    const float frameHeight = uiScaled ? scale.uiHeight : (float)gameCanvasHeight;

    UISystem* ui = scene->getSystem<UISystem>().get();
    ui->setAnchorReferenceSize(frameWidth, frameHeight);
    // what a save, a copy or a read of the scene's values gets: the layout at the project canvas,
    // whatever the Game view is (the view only shows it at its own). A scaled UI's is the Canvas
    // Scaler's UI size for the project canvas, not for the view: a save under a portrait view wrote a
    // landscape scene's stretched root 6187 high and its Safe Area anchors at 0.99995, and a Text sized
    // to its content measured at the view's raster size (#1139)
    float storedWidth = (float)impl->canvasWidth, storedHeight = (float)impl->canvasHeight, storedTextScale = 0.0f;
    if (uiScaled) {
        const CanvasScalerResult stored = CanvasScaler::compute(scene->getEffectiveCanvasScaler(), (float)impl->canvasWidth, (float)impl->canvasHeight,
                                                                (float)impl->canvasWidth, (float)impl->canvasHeight, 0.0f, scale);
        storedWidth = stored.uiWidth;
        storedHeight = stored.uiHeight;
        storedTextScale = stored.scaleFactor;
    }
    ui->setStoredReferenceSize(storedWidth, storedHeight, storedTextScale);

    UIDocumentSystem* documents = scene->getSystem<UIDocumentSystem>().get();
    if (scale.scaled){
        documents->setReferenceSize(std::max(1, (int)std::lround(scale.uiWidth)), std::max(1, (int)std::lround(scale.uiHeight)));
        documents->setFrameSize(frameWidth, frameHeight);
    }else{
        documents->setReferenceSize(gameCanvasWidth, gameCanvasHeight);
        documents->setFrameSize(0.0f, 0.0f);
    }

    if (sceneRender && type != SceneType::SCENE_3D){
        static_cast<SceneRender2D*>(sceneRender)->setCanvasFrameSize((unsigned int)std::lround(frameWidth), (unsigned int)std::lround(frameHeight));
    }
}

void editor::Project::applyEditCanvasScaleToAll(){
    for (SceneProject* sceneProjectPtr : getScenesAndPrefabStages()) {
        SceneProject& sceneProject = *sceneProjectPtr;
        // a playing scene lays out in the Engine's view
        if (!sceneProject.scene || sceneProject.playState != ScenePlayState::STOPPED) {
            continue;
        }
        applyEditCanvasScale(sceneProject.scene, sceneProject.sceneType, sceneProject.sceneRender);
        sceneProject.needUpdateRender = true;
    }
}

void editor::ProjectSettings::setTextureStrategy(TextureStrategy textureStrategy){
    const bool changed = this->impl->textureStrategy != textureStrategy;
    this->impl->textureStrategy = textureStrategy;
    // FIT / RESIZE apply at cook time (S14 R31): a key input
    if (changed && TextureCookQueue::get().getProject() == &facade()){
        TextureCookQueue::get().projectSettingsChanged();
    }
}

TextureStrategy editor::ProjectSettings::getTextureStrategy() const{
    return impl->textureStrategy;
}

void editor::ProjectSettings::setVSyncEnabled(bool enabled){
    this->impl->vsyncEnabled = enabled;
}

bool editor::ProjectSettings::isVSyncEnabled() const{
    return impl->vsyncEnabled;
}

void editor::ProjectSettings::setDynamicBatching(bool enabled){
    impl->dynamicBatching = enabled;
    if (!impl->settingsSnapshot) Engine::setDynamicBatchingDefault(enabled);
}

bool editor::ProjectSettings::isDynamicBatching() const{
    return impl->dynamicBatching;
}

void editor::ProjectSettings::setAtmosphereQuality(const std::array<AtmosphereQuality, 3>& quality){
    impl->atmosphereQuality = quality;
    if (!impl->settingsSnapshot) Engine::setAtmosphereQualityDefaults(quality[0], quality[1], quality[2]);
}

const std::array<AtmosphereQuality, 3>& editor::ProjectSettings::getAtmosphereQuality() const{
    return impl->atmosphereQuality;
}

void editor::ProjectSettings::setFoliageQuality(const std::array<FoliageQuality, 3>& quality, bool declared){
    impl->foliageQuality = quality;
    impl->foliageQualityDeclared = declared;
    if (!impl->settingsSnapshot) Engine::setFoliageQualityDefaults(quality[0], quality[1], quality[2], !declared);
}

const std::array<FoliageQuality, 3>& editor::ProjectSettings::getFoliageQuality() const{
    return impl->foliageQuality;
}

bool editor::ProjectSettings::isFoliageQualityDeclared() const{
    return impl->foliageQualityDeclared;
}

void editor::ProjectSettings::setFoliageDistanceScale(const std::array<float, 3>& scale){
    for (size_t i = 0; i < scale.size(); i++)
        impl->foliageDistanceScale[i] = std::isfinite(scale[i]) ? std::clamp(scale[i], 0.0f, 10.0f) : defaultFoliageDistanceScale[i];
    if (!impl->settingsSnapshot) Engine::setFoliageDistanceScaleDefaults(impl->foliageDistanceScale[0], impl->foliageDistanceScale[1], impl->foliageDistanceScale[2]);
}

const std::array<float, 3>& editor::ProjectSettings::getFoliageDistanceScale() const{
    return impl->foliageDistanceScale;
}

void editor::ProjectSettings::setPlayerLogging(const PlayerLoggingSettings& settings){
    impl->playerLogging = settings;
}

const editor::PlayerLoggingSettings& editor::ProjectSettings::getPlayerLogging() const{
    return impl->playerLogging;
}

void editor::ProjectSettings::setInputActionsAsset(const std::filesystem::path& asset){
    impl->inputActionsAsset = asset;
}

std::filesystem::path& editor::ProjectSettings::getInputActionsAsset(){
    return impl->inputActionsAsset;
}

const std::filesystem::path& editor::ProjectSettings::getInputActionsAsset() const{
    return impl->inputActionsAsset;
}

std::string editor::ProjectSettings::getInputActionsEnginePath() const{
    if (impl->inputActionsAsset.empty())
        return std::string();
    const std::filesystem::path absolute = (facade().getProjectPath() / impl->inputActionsAsset).lexically_normal();
    const std::filesystem::path relative = absolute.lexically_relative(facade().getAssetsPath().lexically_normal());
    if (relative.empty() || *relative.begin() == "..")
        return std::string();
    return relative.generic_string();
}

void editor::ProjectSettings::setInputDeadzone(float deadzone){
    impl->inputDeadzone = std::clamp(deadzone, 0.0f, 0.95f);
    if (!impl->settingsSnapshot) InputActions::setDefaultDeadzone(impl->inputDeadzone);
}

float editor::ProjectSettings::getInputDeadzone() const{
    return impl->inputDeadzone;
}

void editor::ProjectSettings::setVfxReduceFlashing(float scale){
    impl->vfxReduceFlashing = std::isfinite(scale) ? std::clamp(scale, 0.0f, 1.0f) : defaultVfxReduceFlashing;
}

void editor::ProjectSettings::setGamepadCursorSettings(const GamepadCursorSettings& settings){
    GamepadCursor::setDefaults(settings);
    // as the engine keeps them (finite, within their ranges)
    impl->gamepadCursorSettings = GamepadCursor::getDefaults();
}

const GamepadCursorSettings& editor::ProjectSettings::getGamepadCursorSettings() const{
    return impl->gamepadCursorSettings;
}

void editor::ProjectSettings::setPlayerCrash(const PlayerCrashSettings& settings){
    impl->playerCrash = settings;
    impl->playerCrash.hangSeconds = std::clamp(settings.hangSeconds, PlayerCrashSettings::minHangSeconds, PlayerCrashSettings::maxHangSeconds);
}

const editor::PlayerCrashSettings& editor::ProjectSettings::getPlayerCrash() const{
    return impl->playerCrash;
}

bool editor::ProjectSettings::isValidHtmlUiMsaaSamples(int samples){
    return samples == 0 || samples == 1 || samples == 2 || samples == 4 || samples == 8;
}

void editor::ProjectSettings::setHtmlUiMsaaSamples(int samples){
    // 0 (Auto) stays; a count rounds down to 1, 2, 4 or 8
    int valid = samples <= 0 ? 0 : 1;
    while (valid > 0 && valid * 2 <= samples && valid < 8){
        valid *= 2;
    }
    this->impl->htmlUiMsaaSamples = valid;
    // documents already drawn pick it up when their target is created again
    if (!impl->settingsSnapshot) UIDocumentSystem::setPreferredSampleCount(valid);
}

void editor::ProjectSettings::setSpriteAtlasMode(const std::string& mode){
    if (impl->spriteAtlasMode == mode) return;
    impl->spriteAtlasMode = mode;
    if (sprite::SpriteAtlasBuilder::get().getProject() == &facade()) sprite::SpriteAtlasBuilder::get().modeChanged();
}

int editor::ProjectSettings::getHtmlUiMsaaSamples() const{
    return impl->htmlUiMsaaSamples;
}

void editor::ProjectSettings::setPixelsPerUnit(int pixelsPerUnit){
    const int previous = this->impl->pixelsPerUnit;
    this->impl->pixelsPerUnit = std::clamp(pixelsPerUnit, minPixelsPerUnit, maxPixelsPerUnit);
    if (impl->settingsSnapshot) return;
    // the edited scenes' sprites and tilemaps of PPU 0 build again (MeshSystem)
    Engine::setPixelsPerUnit(this->impl->pixelsPerUnit);
    // .aseprite sheets of pixelsPerUnit "project" bake it: their imports' keys change with it
    if (previous != this->impl->pixelsPerUnit && pixelart::aseprite::AsepriteImporter::get().getProject() == &facade()){
        pixelart::aseprite::AsepriteImporter::get().requestAll();
    }
}

int editor::ProjectSettings::getPixelsPerUnit() const{
    return impl->pixelsPerUnit;
}

void editor::ProjectSettings::setPixelArtSettings(const pixelart::PixelArtSettings& settings){
    impl->pixelArtSettings = settings;
    if (!impl->settingsSnapshot) pixelart::PixelArtMode::get().projectSettingsChanged(&facade());
}

void editor::ProjectSettings::setDefaultFilterMode(TextureFilterMode mode){
    impl->defaultFilterMode = mode == TextureFilterMode::Point ? TextureFilterMode::Point : TextureFilterMode::Bilinear;
}

void editor::ProjectSettings::setBitmapTextCacheMiB(int mib){
    impl->bitmapTextCacheMiB = std::clamp(mib, 0, maxBitmapTextCacheMiB);
    if (!impl->settingsSnapshot) ::jasperengine::pixelart::BitmapTextCache::get().setBudgetMiB(impl->bitmapTextCacheMiB);
}

int editor::ProjectSettings::getBitmapTextCacheMiB() const{
    return impl->bitmapTextCacheMiB;
}

void editor::ProjectSettings::setUIDefaultFont(const std::string& path){
    impl->uiDefaultFont = path;
    if (!impl->settingsSnapshot) UISystem::setDefaultFont(impl->uiDefaultFont);
}

bool editor::ProjectSettings::normalizeUIDefaultFont(const std::string& input, std::string& out, std::string& error) const{
    out.clear();
    if (input.empty()) {
        return true;
    }
    const fs::path assets = facade().getAssetsPath().lexically_normal();
    const fs::path given = FileUtils::pathFromUtf8(input);
    std::error_code ec;
    fs::path file;
    for (const fs::path& candidate : {given.is_absolute() ? given : assets / given, impl->projectPath / given}) {
        if (fs::is_regular_file(candidate, ec)) {
            file = candidate.lexically_normal();
            break;
        }
    }
    if (file.empty()) {
        error = "\"" + input + "\" is no file of the project: give a .ttf or .otf path relative to the assets folder (e.g. fonts/Title.ttf).";
        return false;
    }
    const fs::path relative = file.lexically_relative(assets);
    if (relative.empty() || *relative.begin() == "..") {
        error = "\"" + input + "\" is outside the assets folder: import the font into it first.";
        return false;
    }
    std::string extension = FileUtils::pathToUtf8(file.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension != ".ttf" && extension != ".otf") {
        error = "\"" + input + "\" is not a TrueType or OpenType font (.ttf, .otf); a bitmap font is named on each Text instead.";
        return false;
    }
    out = FileUtils::pathToGenericUtf8(relative);
    return true;
}

bool editor::Project::moveUIDefaultFontHint(const std::filesystem::path& oldPath, const std::filesystem::path& newPath){
    if (impl->projectPath.empty() || impl->uiDefaultFont.empty()) {
        return false;
    }
    const fs::path oldRelative = normalizeToProjectRelative(oldPath);
    const fs::path newRelative = normalizeToProjectRelative(newPath);
    if (oldRelative.empty() || newRelative.empty()) {
        return false;
    }
    // the setting is assets-relative, the move project-relative
    const fs::path current = normalizeToProjectRelative(getAssetsPath() / FileUtils::pathFromUtf8(impl->uiDefaultFont));
    fs::path moved;
    if (current.empty() || !Impl::remapRelativePath(oldRelative, newRelative, current, moved)) {
        return false;
    }
    settings().setUIDefaultFont(FileUtils::pathToGenericUtf8((impl->projectPath / moved).lexically_normal().lexically_relative(getAssetsPath().lexically_normal())));
    saveProject();
    return true;
}

bool editor::ProjectSettings::isValidHtmlUiGlyphAtlasMiB(int mib){
    return mib == 0 || (mib >= minHtmlUiGlyphAtlasMiB && mib <= maxHtmlUiGlyphAtlasMiB);
}

void editor::ProjectSettings::setHtmlUiRenderSettings(const HtmlUiRenderSettings& settings){
    impl->htmlUiRender = settings;
    if (!isValidHtmlUiGlyphAtlasMiB(impl->htmlUiRender.glyphAtlasMiB))
        impl->htmlUiRender.glyphAtlasMiB = std::clamp(impl->htmlUiRender.glyphAtlasMiB, minHtmlUiGlyphAtlasMiB, maxHtmlUiGlyphAtlasMiB);
    // the editor's documents follow at once
    impl->htmlUiRender.imageCacheMiB = std::clamp(impl->htmlUiRender.imageCacheMiB, -1, maxHtmlUiImageCacheMiB);
    if (!impl->settingsSnapshot) {
        UIDocumentSystem::setHtmlUiRenderOptions(impl->htmlUiRender.glyphAtlasMiB, impl->htmlUiRender.sdfPrimitives, impl->htmlUiRender.transformAwareText);
        UIDocumentSystem::setHtmlUiImageCacheMiB(impl->htmlUiRender.imageCacheMiB);
    }
}

const editor::HtmlUiRenderSettings& editor::ProjectSettings::getHtmlUiRenderSettings() const{
    return impl->htmlUiRender;
}

void editor::ProjectSettings::setDrawSubmissionSettings(const DrawSubmissionSettings& settings){
    impl->drawSubmission = settings;
    // the editor's scenes draw with it at once (RenderSystem reads it every update)
    if (!impl->settingsSnapshot) Engine::setGpuInstancingEnabled(impl->drawSubmission.gpuInstancing);
}

const editor::DrawSubmissionSettings& editor::ProjectSettings::getDrawSubmissionSettings() const{
    return impl->drawSubmission;
}

void editor::ProjectSettings::setTransitionDefaults(const jasperengine::pixelart::TransitionDefaults& defaults){
    if (impl->settingsSnapshot){
        impl->transitionDefaults = defaults;
        return;
    }
    jasperengine::pixelart::ScreenTransition::setDefaults(defaults);
    impl->transitionDefaults = jasperengine::pixelart::ScreenTransition::getDefaults();
}

const jasperengine::pixelart::TransitionDefaults& editor::ProjectSettings::getTransitionDefaults() const{
    return impl->transitionDefaults;
}

void editor::ProjectSettings::setDeviceSettings(const DeviceSettings& settings){
    impl->deviceSettings = settings;
    if (!impl->settingsSnapshot) Device::setProjectSettings(impl->deviceSettings);
}

const DeviceSettings& editor::ProjectSettings::getDeviceSettings() const{
    return impl->deviceSettings;
}

void editor::ProjectSettings::setShadowTier(int platform, ShadowTier tier){
    if (platform < 0 || platform >= ShadowTiers::PLATFORM_COUNT)
        return;
    impl->shadowTiers[platform] = tier;
    // the editor renders with the tiers at once (RenderSystem resolves them every update)
    if (!impl->settingsSnapshot) ShadowTiers::setPlatformTier(platform, tier);
}

ShadowTier editor::ProjectSettings::getShadowTier(int platform) const{
    if (platform < 0 || platform >= ShadowTiers::PLATFORM_COUNT)
        return ShadowTier::HIGH;
    return impl->shadowTiers[platform];
}

void editor::ProjectSettings::setShadowMemoryMiB(int platform, int mib){
    if (platform < 0 || platform >= ShadowTiers::PLATFORM_COUNT)
        return;
    impl->shadowMemoryMiB[platform] = std::clamp(mib, 0, ShadowTiers::MAX_MEMORY_MIB);
    if (!impl->settingsSnapshot) ShadowTiers::setPlatformMemoryMiB(platform, impl->shadowMemoryMiB[platform]);
}

int editor::ProjectSettings::getShadowMemoryMiB(int platform) const{
    return platform >= 0 && platform < ShadowTiers::PLATFORM_COUNT ? impl->shadowMemoryMiB[platform] : 0;
}

void editor::ProjectSettings::setLightMode(LightMode mode){
    impl->lightMode = mode;
    // the editor's renderer reads it every frame (LightingTiers::usesTiledLights)
    if (!impl->settingsSnapshot) LightingTiers::setLightMode(mode);
}

LightMode editor::ProjectSettings::getLightMode() const{
    return impl->lightMode;
}

void editor::ProjectSettings::setTerrainQualityTier(int platform, terraincore::TerrainQuality tier){
    if (platform < 0 || platform >= terraincore::TerrainQualitySettings::PLATFORM_COUNT)
        return;
    impl->terrainQualityTiers[platform] = tier;
    // the editor renders with the tiers at once, as the shadow tiers
    if (!impl->settingsSnapshot) terraincore::TerrainQualitySettings::setPlatformTier(platform, tier);
}

terraincore::TerrainQuality editor::ProjectSettings::getTerrainQualityTier(int platform) const{
    if (platform < 0 || platform >= terraincore::TerrainQualitySettings::PLATFORM_COUNT)
        return terraincore::TerrainQuality::HIGH;
    return impl->terrainQualityTiers[platform];
}

namespace {
    // the terrain tiers a build of these settings ships for the platforms (empty: all of them)
    uint32_t settingsTerrainTiers(const editor::ProjectSettings& settings, const std::vector<int>& platforms){
        if (settings.isShipAllTerrainTiers()) return terraincore::TERRAIN_ALL_TIERS;
        uint32_t mask = 0;
        for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++){
            if (platforms.empty() || std::find(platforms.begin(), platforms.end(), platform) != platforms.end())
                mask |= terraincore::terrainQualityBit(settings.getTerrainQualityTier(platform));
        }
        return mask;
    }
}

void editor::ProjectCook::beginTerrainExport(const std::vector<int>& platforms, uint32_t prefabTiers, const Project* build){
    const ProjectSettings& settings = (build ? *build : facade()).settings();
    const uint32_t tiers = prefabTiers | settingsTerrainTiers(settings, platforms);
    std::lock_guard<std::mutex> lock(impl->terrainExportMutex);
    impl->terrainExportTiers = tiers;
}

void editor::ProjectCook::endTerrainExport(){
    std::lock_guard<std::mutex> lock(impl->terrainExportMutex);
    impl->terrainExportTiers.reset();
}

uint32_t editor::ProjectCook::getGeneratedTerrainTiers() const{
    {
        std::lock_guard<std::mutex> lock(impl->terrainExportMutex);
        if (!impl->terrainExportTiers) return terraincore::TERRAIN_ALL_TIERS;
    }
    return getShippedTerrainTiers();
}

uint32_t editor::ProjectCook::getTerrainTiersOf(const EntityRegistry& registry){
    uint32_t mask = 0;
    auto terrains = registry.getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < terrains->size(); i++){
        switch (terrains->getComponentFromIndex(i).quality){
            case TerrainQualitySetting::HIGH: mask |= terraincore::terrainQualityBit(terraincore::TerrainQuality::HIGH); break;
            case TerrainQualitySetting::MEDIUM: mask |= terraincore::terrainQualityBit(terraincore::TerrainQuality::MEDIUM); break;
            case TerrainQualitySetting::LOW: mask |= terraincore::terrainQualityBit(terraincore::TerrainQuality::LOW); break;
            default: break;
        }
    }
    return mask;
}

uint32_t editor::ProjectCook::getShippedTerrainTiers() const{
    if (facade().shaders().scriptsMention("setTerrainQuality") || facade().shaders().scriptsMention("terrainQuality")){
        return terraincore::TERRAIN_ALL_TIERS;
    }
    std::optional<uint32_t> running;
    {
        std::lock_guard<std::mutex> lock(impl->terrainExportMutex);
        running = impl->terrainExportTiers;
    }
    uint32_t mask = running ? *running : settingsTerrainTiers(facade().settings(), {});
    for (const SceneProject& sceneProject : impl->scenes){
        mask |= sceneProject.scene ? getTerrainTiersOf(*sceneProject.scene) : sceneProject.terrainTiers;
    }
    return mask;
}

const char* editor::ProjectSettings::getShadowTierPlatformName(int platform){
    // Engine::Platform order
    static const char* const names[ShadowTiers::PLATFORM_COUNT] = {"macos", "ios", "web", "android", "linux", "windows"};
    return (platform >= 0 && platform < ShadowTiers::PLATFORM_COUNT) ? names[platform] : "";
}

int editor::ProjectSettings::findShadowTierPlatform(const std::string& name){
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++){
        if (name == getShadowTierPlatformName(platform))
            return platform;
    }
    return -1;
}

void editor::ProjectSettings::setWindowMode(WindowMode windowMode){
    this->impl->windowMode = windowMode;
}

editor::WindowMode editor::ProjectSettings::getWindowMode() const{
    return impl->windowMode;
}

void editor::ProjectSettings::setWindowSize(unsigned int width, unsigned int height){
    this->impl->windowWidth = width;
    this->impl->windowHeight = height;
}

unsigned int editor::ProjectSettings::getWindowWidth() const{
    return impl->windowWidth;
}

unsigned int editor::ProjectSettings::getWindowHeight() const{
    return impl->windowHeight;
}

void editor::ProjectSettings::setWindowResizable(bool resizable){
    this->impl->windowResizable = resizable;
}

bool editor::ProjectSettings::isWindowResizable() const{
    return impl->windowResizable;
}

void editor::ProjectSettings::setWindowTitle(const std::string& title){
    this->impl->windowTitle = title;
}

std::string editor::ProjectSettings::getWindowTitle() const{
    return impl->windowTitle;
}

void editor::ProjectSettings::setWindowIcon(const std::filesystem::path& iconPath){
    this->impl->windowIcon = iconPath;
}

std::filesystem::path editor::ProjectSettings::getWindowIcon() const{
    return impl->windowIcon;
}

editor::WindowSettings editor::ProjectSettings::getWindowSettings() const{
    WindowSettings settings;
    settings.mode = impl->windowMode;
    settings.width = impl->windowWidth;
    settings.height = impl->windowHeight;
    settings.resizable = impl->windowResizable;
    if (!impl->windowTitle.empty()) {
        settings.title = impl->windowTitle;
    } else if (!impl->name.empty()) {
        settings.title = impl->name;
    }
    // The title is embedded in generated C++ and CMake string literals whose
    // escaping only covers quotes/backslashes; a control character (e.g. a
    // newline from a hand-edited project.yaml) would still break the literal.
    // Unsigned compare so UTF-8 continuation bytes are left untouched.
    for (char& c : settings.title) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (uc < 0x20 || uc == 0x7F) c = ' ';
    }
    return settings;
}

void editor::ProjectSettings::setExcludedFolders(const std::vector<std::string>& globs) {
    std::vector<std::string> normal;
    for (const std::string& glob : globs) {
        if (std::find(normal.begin(), normal.end(), glob) == normal.end()) normal.push_back(glob);
    }
    if (normal == impl->excludedFolders) return;
    impl->excludedFolders = std::move(normal);
    impl->applyExcludedFolders(true);
}

void editor::Project::Impl::applyExcludedFolders(bool rescan) {
    // a build's settings snapshot is the open project's: the predicate stays the editor's
    if (settingsSnapshot) return;
    ExcludedFolders::set(projectPath, excludedFolders);
    if (excludedFolders.empty()) {
        watch::setExcludedPredicate({});
    } else {
        watch::setExcludedPredicate([](const std::string& relative) { return ExcludedFolders::isExcludedRelative(relative); });
    }
    if (!rescan || projectPath.empty() || !assetDatabase.isOpen()) return;
    // what left the set gets identity and what joined it leaves the database (its .meta files
    // stay on disk, untouched): the next poll's walk applies it
    assetScanRequested = true;
    // the watcher registers again without (or with) those folders
    if (FileWatchService::get().isAttached()) HotReloadService::get().startWatching(facade());
    mcp::McpAutoSync::get().rebaseline();
    assetSearchIndex.rewalkFolders();
    // the idle editor loop wakes to apply it (the Project window lists again: ExcludedFolders::version)
    editor::getEditorHost().enqueueMainThreadTask([]() {});
}

void editor::ProjectSettings::setAssetsDir(const std::filesystem::path& assetsDir){
    this->impl->assetsDir = assetsDir;
    facade().refreshTrustedRoots();   // resolved now, when the setting is applied
}

std::vector<std::filesystem::path> editor::Project::getTrustedRoots() const{
    const std::shared_ptr<const std::vector<std::filesystem::path>> snapshot = std::atomic_load(&impl->trustedRoots);
    return snapshot ? *snapshot : std::vector<std::filesystem::path>();
}

void editor::Project::refreshTrustedRoots(){
    auto resolvedRoots = std::make_shared<std::vector<std::filesystem::path>>();
    std::vector<AssetDatabase::PinnedRoot> pinned;
    if (!impl->projectPath.empty()){
        for (const std::filesystem::path& root : {impl->projectPath, getAssetsPath(), getLuaPath()}){
            const std::filesystem::path resolved = safewrite::resolvedPath(root);
            if (resolved.empty()) continue;
            pinned.push_back({root.lexically_normal(), resolved});
            if (std::find(resolvedRoots->begin(), resolvedRoots->end(), resolved) != resolvedRoots->end()) continue;
            resolvedRoots->push_back(resolved);
            safewrite::pinTrustedRoot(resolved);
        }
    }
    impl->assetDatabase.setPinnedRoots(std::move(pinned), impl->projectPath.empty() ? std::filesystem::path() : getLuaPath().lexically_normal());
    std::atomic_store(&impl->trustedRoots, std::shared_ptr<const std::vector<std::filesystem::path>>(std::move(resolvedRoots)));
}

std::filesystem::path editor::ProjectSettings::getAssetsDir() const{
    return impl->assetsDir;
}

void editor::ProjectSettings::setLuaDir(const std::filesystem::path& luaDir){
    this->impl->luaDir = luaDir;
    facade().refreshTrustedRoots();   // resolved now, when the setting is applied
}

std::filesystem::path editor::ProjectSettings::getLuaDir() const{
    return impl->luaDir;
}

void editor::ProjectSettings::setScriptDirs(std::vector<std::filesystem::path> scriptDirs){
    this->impl->scriptDirs = std::move(scriptDirs);
}

const std::vector<std::filesystem::path>& editor::ProjectSettings::getScriptDirs() const{
    return impl->scriptDirs;
}

std::vector<std::filesystem::path> editor::ProjectScripts::getBuildScriptDirs() const{
    std::vector<std::filesystem::path> dirs = impl->scriptDirs;
    // plugins/native/cpp, then each drop-in plugin folder's cpp/ (S103 R22): each a source root
    std::vector<std::filesystem::path> nativeRoots = {NativePlugins::relativeRoot() / "cpp"};
    std::error_code ec;
    if (std::filesystem::is_directory(NativePlugins::root(facade().getProjectPath()), ec)) {
        for (const NativePlugins::Scan::Folder& folder : NativePlugins::scan(facade().getProjectPath()).folders)
            nativeRoots.push_back(NativePlugins::relativeRoot() / FileUtils::pathFromUtf8(folder.name) / "cpp");
    }
    const std::vector<std::filesystem::path> userDirs = dirs;
    for (const std::filesystem::path& nativeCpp : nativeRoots) {
        if (!std::filesystem::is_directory(facade().getProjectPath() / nativeCpp, ec)) continue;
        const std::filesystem::path nativeAbsolute = (facade().getProjectPath() / nativeCpp).lexically_normal();
        bool covered = false;
        for (const std::filesystem::path& dir : userDirs) {
            const std::filesystem::path absolute = (dir.is_absolute() ? dir : facade().getProjectPath() / dir).lexically_normal();
            // a user root that is (or holds) the folder compiles it already
            const std::filesystem::path inside = nativeAbsolute.lexically_relative(absolute);
            if (!inside.empty() && *inside.begin() != "..") covered = true;
        }
        if (!covered) dirs.push_back(nativeCpp);
    }
    return dirs;
}

bool editor::Project::isEngineApiSkippedDir(const std::filesystem::path& dir){
    std::string ext = dir.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".framework" || ext == ".xcframework" || ext == ".bundle";
}

bool editor::ProjectScripts::hasNativeCppPlugins() const{
    return !NativePlugins::scan(facade().getProjectPath()).allFiles("cpp", {".cpp", ".cc", ".cxx", ".c"}).empty();
}

void editor::ProjectSettings::setCxxStandard(int standard){
    this->impl->cxxStandard = sanitizeCxxStandard(standard);
}

int editor::ProjectSettings::getCxxStandard() const{
    return impl->cxxStandard;
}

void editor::ProjectSettings::setPhysics2DEnabled(bool enabled){
    this->impl->physics2DEnabled = enabled;
}

bool editor::ProjectSettings::isPhysics2DEnabled() const{
    return impl->physics2DEnabled;
}

void editor::ProjectSettings::setPhysics3DEnabled(bool enabled){
    this->impl->physics3DEnabled = enabled;
}

bool editor::ProjectSettings::isPhysics3DEnabled() const{
    return impl->physics3DEnabled;
}

void editor::ProjectShaders::setRuntimeShadersEnabled(bool enabled){
    this->impl->runtimeShadersEnabled = enabled;
}

bool editor::ProjectShaders::isRuntimeShadersEnabled() const{
    return impl->runtimeShadersEnabled;
}

void editor::ProjectSettings::setPlatformDefaults(PlatformDefaultsMode mode){
    impl->platformDefaults = mode;
    if (!impl->settingsSnapshot) PlatformDefaults::setMode(mode);
}

PlatformDefaultsMode editor::ProjectSettings::getPlatformDefaults() const{
    return impl->platformDefaults;
}

void editor::ProjectSettings::setMobilePbrTier(PbrTier tier){
    this->impl->mobilePbrTier = tier;
    // a phone or browser simulated in Play draws its materials with it (Device::getQualityPlatform)
    if (!impl->settingsSnapshot) MaterialPbr::setMobileTier(tier);
}

PbrTier editor::ProjectSettings::getMobilePbrTier() const{
    return impl->mobilePbrTier;
}

void editor::ProjectSettings::setTagsAndLayers(const std::vector<std::string>& tags, const std::vector<std::string>& layerNames){
    // (a snapshot takes its source's, makeSettingsSnapshot)
    if (impl->settingsSnapshot) return;
    TagManager::setTags(tags);
    TagManager::setLayerNames(layerNames);

    this->impl->tags = TagManager::getTags();
    this->impl->layerNames.assign(MAX_LAYERS, std::string());
    for (int layer = 0; layer < MAX_LAYERS; layer++){
        if (!TagManager::isBuiltinLayer(layer)){
            this->impl->layerNames[layer] = TagManager::layerToName(layer);
        }
    }
}

void editor::ProjectSettings::setSortingLayers(const std::vector<SortingLayerInfo>& layers){
    if (impl->settingsSnapshot){
        impl->snapshotSortingLayers = layers;
        return;
    }
    SortingLayers::setLayers(layers);
}

const std::vector<SortingLayerInfo>& editor::ProjectSettings::getSortingLayers() const{
    return impl->settingsSnapshot ? impl->snapshotSortingLayers : SortingLayers::getLayers();
}

void editor::ProjectSettings::setTransparencySort(TransparencySortMode mode, const Vector3& axis){
    if (impl->settingsSnapshot){
        impl->snapshotSortMode = mode;
        impl->snapshotSortAxis = axis;
        return;
    }
    SortingLayers::setTransparencySortMode(mode);
    SortingLayers::setTransparencySortAxis(axis);
}

TransparencySortMode editor::ProjectSettings::getTransparencySortMode() const{
    if (impl->settingsSnapshot) return impl->snapshotSortMode;
    return SortingLayers::getTransparencySortMode();
}

Vector3 editor::ProjectSettings::getTransparencySortAxis() const{
    if (impl->settingsSnapshot) return impl->snapshotSortAxis;
    return SortingLayers::getTransparencySortAxis();
}

const std::vector<std::string>& editor::ProjectSettings::getTags() const{
    return impl->tags;
}

const std::vector<std::string>& editor::ProjectSettings::getLayerNames() const{
    return impl->layerNames;
}

static editor::LayerCollisionRows symmetricLayerCollisions(const editor::LayerCollisionRows& rows){
    editor::LayerCollisionRows result;
    for (int layer = 0; layer < MAX_LAYERS; layer++){
        uint32_t row = 0;
        for (int other = 0; other < MAX_LAYERS; other++){
            if (((rows[layer] >> other) & 1u) && ((rows[other] >> layer) & 1u)){
                row |= 1u << other;
            }
        }
        result[layer] = row;
    }
    return result;
}

void editor::ProjectSettings::setLayerCollisionMatrices(const LayerCollisionRows& matrix3D, const LayerCollisionRows& matrix2D){
    impl->layerCollisionMatrix3D = symmetricLayerCollisions(matrix3D);
    impl->layerCollisionMatrix2D = symmetricLayerCollisions(matrix2D);
    if (!impl->settingsSnapshot) applyLayerCollisionMatrices();
}

const editor::LayerCollisionRows& editor::ProjectSettings::getLayerCollisionMatrix3D() const{
    return impl->layerCollisionMatrix3D;
}

const editor::LayerCollisionRows& editor::ProjectSettings::getLayerCollisionMatrix2D() const{
    return impl->layerCollisionMatrix2D;
}

void editor::ProjectSettings::applyLayerCollisionMatrices() const{
    Physics::getLayerCollisionMatrix().setRows(impl->layerCollisionMatrix3D.data());
    Physics2D::getLayerCollisionMatrix().setRows(impl->layerCollisionMatrix2D.data());
}

void editor::ProjectSettings::setPhysics3DWorldSettings(const Physics3DWorldSettings& settings){
    impl->physics3DWorld = settings;
    if (impl->settingsSnapshot) return;
    PhysicsSystem::setWorldCapacity3D(settings.maxBodies, settings.maxBodyPairs, settings.maxContactConstraints);
    // what the engine kept (clamped)
    impl->physics3DWorld.maxBodies = PhysicsSystem::getDefaultMaxBodies3D();
    impl->physics3DWorld.maxBodyPairs = PhysicsSystem::getDefaultMaxBodyPairs3D();
    impl->physics3DWorld.maxContactConstraints = PhysicsSystem::getDefaultMaxContactConstraints3D();
}

void editor::ProjectSettings::setPhysicsQuerySettings(const PhysicsQuerySettings& settings){
    impl->physicsQueries = settings;
    applyPhysicsQuerySettings();
}

const editor::PhysicsQuerySettings& editor::ProjectSettings::getPhysicsQuerySettings() const{
    return impl->physicsQueries;
}

void editor::ProjectSettings::setPhysics2DNewSceneSettings(const Physics2DNewSceneSettings& settings){
    impl->physics2DNewScenes = settings;
    // a Build Profile's settings snapshot leaves the engine to the open project
    if (!impl->settingsSnapshot) Physics2D::setNewSceneSweeps(settings.continuousChains, settings.continuousPairs);
}

void editor::ProjectSettings::applyPhysicsQuerySettings() const{
    // a Build Profile's settings snapshot leaves the engine to the open project
    if (impl->settingsSnapshot) return;
    Physics::setQueriesHitTriggers(impl->physicsQueries.hitTriggers3D);
    Physics2D::setQueriesHitTriggers(impl->physicsQueries.hitTriggers2D);
}

const editor::Physics3DWorldSettings& editor::ProjectSettings::getPhysics3DWorldSettings() const{
    return impl->physics3DWorld;
}

std::vector<jasperengine::InputManagerAction> editor::ProjectSettings::getInputManagerActions() const{
    if (impl->inputActionsAsset.empty())
        return InputManagerFormat::defaults();
    std::string text;
    InputActionAssetDesc asset;
    std::string error;
    if (!readInputActionsAsset(text) || !InputActionAssetDesc::parse(text, asset, error))
        return {};
    const InputActionMapDesc* map = asset.findMap(InputManagerFormat::MAP_NAME);
    return map ? InputManagerFormat::fromMap(*map) : std::vector<InputManagerAction>();
}

bool editor::ProjectSettings::readInputActionsAsset(std::string& text) const{
    text.clear();
    if (impl->inputActionsAsset.empty())
        return false;
    if (impl->inputMigration.pending && impl->inputMigration.asset == impl->inputActionsAsset){
        text = impl->inputMigration.text;
        return true;
    }
    std::ifstream file(facade().getProjectPath() / impl->inputActionsAsset, std::ios::binary);
    if (!file)
        return false;
    text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

void editor::Project::setInputActionsMigration(const InputActionsMigration& migration){
    impl->inputMigration = migration;
}

const editor::InputActionsMigration& editor::Project::getInputActionsMigration() const{
    return impl->inputMigration;
}

bool editor::Project::writeInputActionsMigration(){
    if (!impl->inputMigration.pending)
        return true;
    if (getProjectPath().empty())
        return false;
    const std::filesystem::path file = getProjectPath() / impl->inputMigration.asset;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    const io::WriteResult result = io::writeFileAtomic(file, impl->inputMigration.text);
    if (!result.ok()){
        Out::error("Project Settings > Input: the Input Manager actions of project.yaml could not be written to %s (%s); "
                   "Play uses them from memory until they can", impl->inputMigration.asset.generic_string().c_str(), result.message.c_str());
        return false;
    }
    impl->inputMigration.pending = false;
    Out::info("Project Settings > Input: the %zu Input Manager actions of project.yaml are the \"%s\" map of %s now "
              "(project.yaml points to it once the project is saved)",
              impl->inputMigration.actions, InputManagerFormat::MAP_NAME, impl->inputMigration.asset.generic_string().c_str());
    return true;
}

void editor::Project::setUnreadableInputNode(const std::string& yaml){
    impl->unreadableInputNode = yaml;
}

const std::string& editor::Project::getUnreadableInputNode() const{
    return impl->unreadableInputNode;
}

void editor::Project::resetPlayInput() const{
    // no held key, touch, tap or text of the last Play (or of the editor's own use), and none of
    // its Input Manager rebinding, disabled actions or simulated sources
    Input::reset();
    InputActions::resetRuntimeState();
    // and the input scheme starts from the device (the Game view's Simulate Touch), or forced
    InputSchemeTracker::reset(System::instance().isTouchDevice());
}

void editor::ProjectShaders::setShaderGlobals(const std::vector<ShaderGlobalDecl>& decls){
    impl->shaderGlobals = decls;
    if (!impl->settingsSnapshot) applyShaderGlobals();
}

const std::vector<ShaderGlobalDecl>& editor::ProjectShaders::getShaderGlobals() const{
    return impl->shaderGlobals;
}

void editor::ProjectShaders::applyShaderGlobals() const{
    ShaderGlobals::declare(impl->shaderGlobals);
}

void editor::ProjectShaders::resetPlayShaderGlobals() const{
    ShaderGlobals::resetToDefaults();
}

// `path` as spelled, when it is under `root`: below a folder linked in from out of the project,
// where std::filesystem::relative (which resolves links) leaves the root (S68 R7)
static std::filesystem::path spelledBelowRoot(const std::filesystem::path& path, const std::filesystem::path& root){
    const std::filesystem::path spelled = path.lexically_normal().lexically_relative(root.lexically_normal());
    return spelled.empty() || *spelled.begin() == ".." ? std::filesystem::path() : spelled;
}

static bool isInsideRoot(const std::filesystem::path& path, const std::filesystem::path& root){
    std::error_code ec;
    std::filesystem::path relativePath = std::filesystem::relative(path, root, ec);
    if (ec || relativePath.empty()){
        return false;
    }

    return *relativePath.begin() != ".." || !spelledBelowRoot(path, root).empty();
}

static std::filesystem::path resolveRootDir(const std::filesystem::path& projectPath, const std::filesystem::path& dir){
    if (dir.empty() || dir == "."){
        return projectPath;
    }
    if (dir.is_absolute()){
        return dir.lexically_normal();
    }
    return (projectPath / dir).lexically_normal();
}

static std::filesystem::path resolveAgainstRoot(const std::filesystem::path& root, const std::filesystem::path& relative){
    if (relative.empty()){
        return {};
    }
    if (relative.is_absolute()){
        return relative.lexically_normal();
    }
    return (root / relative).lexically_normal();
}

static std::filesystem::path normalizeAgainstRoot(const std::filesystem::path& root, const std::filesystem::path& path){
    if (path.empty()){
        return {};
    }

    std::filesystem::path normalizedPath = path.lexically_normal();
    if (!normalizedPath.is_absolute()){
        return normalizedPath;
    }

    std::error_code ec;
    std::filesystem::path relativePath = std::filesystem::relative(normalizedPath, root, ec);
    if (ec || relativePath.empty()){
        return normalizedPath;
    }
    if (*relativePath.begin() == ".."){
        if (std::filesystem::path spelled = spelledBelowRoot(normalizedPath, root); !spelled.empty()) return spelled;
    }

    return relativePath.lexically_normal();
}

void editor::Project::openAssetDatabase() {
    impl->waitForAssetScan();
    impl->assetIndex.close();
    fs::path relativeAssets = normalizeToProjectRelative(getAssetsPath());
    if (relativeAssets == ".") {
        relativeAssets.clear();
    }
    impl->assetDatabase.setReadOnly(impl->readOnlyAssets);
    impl->assetDatabase.open(impl->projectPath, relativeAssets);
    assetnames::watch(impl->projectPath);
    impl->openAssetChanges = impl->assetDatabase.takeOpenChanges();
    impl->openAssetChangesDone = 0;
    impl->relinkAnimatorFiles(impl->assetDatabase.takeOpenMoves());
    // the dependency index builds in the background; documents with unsaved edits answer from memory
    impl->assetIndex.setOverlayProvider([this](std::unordered_map<Guid, std::vector<DepEdge>>& edges) {
        collectMemoryEdges(edges);
    });
    impl->assetIndex.open(&impl->assetDatabase, impl->projectPath, getAssetRoots());
    AssetMap::setResolver(&impl->assetResolver);
    // S95: Play's data classes and their assets, as the project has them when a run first asks
    DataAsset::setIndexProvider([this]() { return DataAssets::buildIndex(this); });
    // S48: a PixelFX dissolve's embers may name a Pixel Particles preset ("ember"): its effect,
    // built for this project's Pixels Per Unit and passed inline (S49's presets live in the editor)
    jasperengine::pixelart::PixelFxPlayer::setEmberResolver([](const std::string& name) -> std::string {
        const std::string preset = name.rfind("pixel_", 0) == 0 ? name : "pixel_" + name;
        if (editor::pixelart::pixelParticlePresetLabel(preset).empty())
            return std::string();
        editor::pixelart::PixelPresetBuild build;
        build.pixelsPerUnit = std::max(1, Engine::getPixelsPerUnit());
        particles::ParticleEffectDocument document;
        std::string error;
        if (!editor::pixelart::buildPixelParticlePreset(preset, build, document, error))
            return std::string();
        return particles::ParticleEffectCodec::write(document);
    });
    // S25: the labels are read again (the assets may have moved roots), the search index
    // follows, and this user's organisation file belongs to the project's root
    impl->assetLabels.open(this);
    impl->assetSearchIndex.attach(this);
    if (!impl->organisation.isOpen() || impl->organisation.projectRoot() != impl->projectPath) {
        impl->organisation.open(impl->projectPath);
    }
}

editor::AssetSearchIndex& editor::Project::getAssetSearchIndex() {
    impl->assetLabels.update();
    impl->assetSearchIndex.refresh();
    return impl->assetSearchIndex;
}

std::filesystem::path editor::Project::getAssetsPath() const{
    return resolveRootDir(impl->projectPath, impl->assetsDir);
}

std::filesystem::path editor::Project::getLuaPath() const{
    return resolveRootDir(impl->projectPath, impl->luaDir);
}

std::filesystem::path editor::Project::resolveAssetPath(const std::filesystem::path& assetRelative) const{
    return resolveAgainstRoot(getAssetsPath(), assetRelative);
}

std::filesystem::path editor::Project::normalizeToAssetsRelative(const std::filesystem::path& path) const{
    return normalizeAgainstRoot(getAssetsPath(), path);
}

bool editor::Project::isInsideAssetsPath(const std::filesystem::path& path) const{
    return isInsideRoot(resolveAssetPath(path), getAssetsPath());
}

std::filesystem::path editor::Project::resolveLuaPath(const std::filesystem::path& luaRelative) const{
    return resolveAgainstRoot(getLuaPath(), luaRelative);
}

std::filesystem::path editor::Project::normalizeToLuaRelative(const std::filesystem::path& path) const{
    return normalizeAgainstRoot(getLuaPath(), path);
}

std::filesystem::path editor::ProjectShaders::findShaderFile(const std::filesystem::path& projectRoot, const std::filesystem::path& assetsRoot,
                                                             const std::string& relative){
    if (!ShaderVariantCompiler::isSafeRelativePath(relative)){
        return {};
    }
    std::error_code ec;
    for (const std::filesystem::path& root : {projectRoot, assetsRoot}){
        if (root.empty()){
            continue;
        }
        const std::filesystem::path file = (root / relative).lexically_normal();
        if (std::filesystem::is_regular_file(file, ec)){
            return file;
        }
    }
    return {};
}

std::string editor::ProjectShaders::resolveShaderFile(const std::string& relative) const{
    const std::filesystem::path file = findShaderFile(impl->projectPath, facade().getAssetsPath(), relative);
    if (file.empty()){
        return relative;
    }
    return facade().normalizeToProjectRelative(file).generic_string();
}

editor::Util::CustomShaderPaths editor::ProjectShaders::resolveCustomShaderFiles(const std::string& customShader) const{
    Util::CustomShaderPaths paths = Util::resolveCustomShaderPaths(customShader);
    if (!paths.vert.empty()){
        paths.vert = resolveShaderFile(paths.vert);
    }
    if (!paths.frag.empty()){
        paths.frag = resolveShaderFile(paths.frag);
    }
    return paths;
}

bool editor::ProjectShaders::readShaderFile(const std::string& relative, std::string& content) const{
    const std::filesystem::path file = findShaderFile(impl->projectPath, facade().getAssetsPath(), relative);
    if (file.empty()){
        return false;
    }
    std::ifstream stream(file, std::ios::binary);
    if (!stream){
        return false;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    content = buffer.str();
    return true;
}

// Only a directory without project files can be moved as a whole: those are referenced
// from the project root and would need their own remap.
static bool holdsOnlyAssets(const std::filesystem::path& directory){
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(directory, std::filesystem::directory_options::skip_permission_denied, ec);
         it != std::filesystem::recursive_directory_iterator(); ++it){
        const auto& entry = *it;
        if (!entry.is_regular_file()){
            continue;
        }

        const std::string path = entry.path().string();
        if (editor::Util::isSceneFile(path) || editor::Util::isPrefabFile(path) || editor::Util::isMaterialFile(path) ||
            editor::Util::isScriptFile(path) || editor::Util::isShaderFile(path)){
            return false;
        }
    }

    return !ec;
}

bool editor::Project::Impl::visitAssetPathsInMaterialFiles(const std::function<bool(std::string&)>& transform,
                                                     std::vector<fs::path>* changedFiles, std::vector<fs::path>* failedFiles, bool dryRun){
    return visitMaterialFiles([&](Material& material) {
        // the textures (paths relative to the assets directory)
        return AssetRefSchema::forEachMaterialRef(material, std::string(), [&](AssetRef& ref, const AssetRefSite& site) {
            if (site.base != AssetPathBase::Assets || ref.path.empty()) {
                return;
            }
            std::string path = ref.path;
            if (transform(path)) {
                ref.path = path;
            }
        });
    }, changedFiles, failedFiles, dryRun);
}

bool editor::Project::Impl::visitMaterialFiles(const std::function<bool(Material&)>& visit, std::vector<fs::path>* changedFiles,
                                         std::vector<fs::path>* failedFiles, bool dryRun){
    if (projectPath.empty()){
        return false;
    }

    std::error_code ec;
    bool changed = false;

    for (watch::LinkedDirectoryIterator it(projectPath, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)){
        const auto& entry = *it;

        if (entry.is_directory() && facade().isNonAssetDir(entry.path())){
            it.disable_recursion_pending();
            continue;
        }

        if (!entry.is_regular_file() || !Util::isMaterialFile(entry.path().string())){
            continue;
        }
        // this walk goes through links, and nobody named this file: only where the editor may write
        if (!assetDatabase.allowsWritesAt(entry.path())){
            continue;
        }

        Material material;
        try {
            material = Stream::decodeMaterial(DocumentFiles::read(entry.path(), DocumentKind::Material).root);
        } catch (const std::exception& e) {
            Out::warning("Could not read material %s: %s", entry.path().string().c_str(), e.what());
            continue;
        }

        if (!visit(material)){
            continue;
        }
        if (dryRun){
            if (changedFiles) changedFiles->push_back(entry.path());
            changed = true;
            continue;
        }

        // a material this editor could not read completely is left as it is (the gate)
        if (facade().models().writeMaterialFile(facade().normalizeToProjectRelative(entry.path()), material) != SaveResult::Saved){
            if (failedFiles) failedFiles->push_back(entry.path());
            continue;
        }
        if (changedFiles) changedFiles->push_back(entry.path());
        changed = true;
    }

    return changed;
}

// False when the path or a parent is a file (a new root must be a folder)
static bool canHoldDirectory(const std::filesystem::path& directory){
    std::error_code ec;
    std::filesystem::path existing = directory;
    while (!existing.empty() && !std::filesystem::exists(existing, ec)){
        const std::filesystem::path parent = existing.parent_path();
        if (parent == existing) break;
        existing = parent;
    }
    return !existing.empty() && std::filesystem::is_directory(existing, ec);
}

static bool sameFileContent(const std::filesystem::path& a, const std::filesystem::path& b){
    std::error_code ec;
    if (!std::filesystem::is_regular_file(a, ec) || !std::filesystem::is_regular_file(b, ec) ||
        std::filesystem::file_size(a, ec) != std::filesystem::file_size(b, ec) || ec){
        return false;
    }
    std::ifstream fileA(a, std::ios::binary);
    std::ifstream fileB(b, std::ios::binary);
    if (!fileA || !fileB){
        return false;
    }
    std::vector<char> bufferA(65536), bufferB(65536);
    while (fileA && fileB){
        fileA.read(bufferA.data(), (std::streamsize)bufferA.size());
        fileB.read(bufferB.data(), (std::streamsize)bufferB.size());
        if (fileA.gcount() != fileB.gcount() || !std::equal(bufferA.begin(), bufferA.begin() + fileA.gcount(), bufferB.begin())){
            return false;
        }
    }
    return true;
}

// Files at the destination of a move: the first whose content differs from its source (a clash),
// and the identical ones (used as they are)
static std::filesystem::path findContentClash(const std::filesystem::path& source, const std::filesystem::path& destination,
                                              std::vector<std::filesystem::path>* identical){
    namespace fs = std::filesystem;
    std::error_code ec;
    // a link (a junction too) is one entry: its target is not walked
    if (!fs::is_directory(fs::symlink_status(source, ec)) || watch::isLink(source)){
        if (fs::exists(source, ec) && fs::exists(destination, ec)){
            if (!sameFileContent(source, destination)) return destination;
            if (identical) identical->push_back(destination);
        }
        return {};
    }
    for (auto it = fs::recursive_directory_iterator(source, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)){
        if (!it->is_regular_file(ec)){
            continue;
        }
        const fs::path target = destination / it->path().lexically_relative(source);
        if (fs::exists(target, ec)){
            if (!sameFileContent(it->path(), target)) return target;
            if (identical) identical->push_back(target);
        }
    }
    return {};
}

// Probes without changing anything: append mode, then a new uniquely named folder beside it
static bool isWritableForSave(const std::filesystem::path& file){
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::exists(file, ec)){
        std::ofstream probe(file, std::ios::binary | std::ios::app);
        if (!probe){
            return false;
        }
    }
    std::random_device random;
    for (int attempt = 0; attempt < 4; attempt++){
        const fs::path probe = file.parent_path() / (".jasperengine-probe-" + std::to_string(random()));
        if (fs::create_directory(probe, ec)){
            fs::remove(probe, ec);
            return true;
        }
        if (ec){
            return false;
        }
    }
    return false;
}

editor::AssetRootChange editor::Project::planAssetRootChange(const fs::path& newAssetsDir, const fs::path& newLuaDir, bool refuseUnsavedBuffers){
    return impl->runAssetRootChange(newAssetsDir, newLuaDir, false, refuseUnsavedBuffers);
}

editor::AssetRootChange editor::Project::changeAssetRoots(const fs::path& newAssetsDir, const fs::path& newLuaDir, bool refuseUnsavedBuffers){
    return impl->runAssetRootChange(newAssetsDir, newLuaDir, true, refuseUnsavedBuffers);
}

editor::AssetRootChange editor::Project::Impl::runAssetRootChange(const fs::path& newAssetsDir, const fs::path& newLuaDir, bool apply,
                                                            bool refuseUnsavedBuffers){
    AssetRootChange result;
    const fs::path oldAssetsRoot = facade().getAssetsPath();
    const fs::path oldLuaRoot = facade().getLuaPath();
    const fs::path newAssetsRoot = resolveRootDir(projectPath, newAssetsDir);
    const fs::path newLuaRoot = resolveRootDir(projectPath, newLuaDir);

    if (projectPath.empty() || (oldAssetsRoot == newAssetsRoot && oldLuaRoot == newLuaRoot)){
        if (apply){
            assetsDir = newAssetsDir;
            luaDir = newLuaDir;
            facade().refreshTrustedRoots();
        }
        return result;
    }

    if (!canHoldDirectory(newAssetsRoot) || !canHoldDirectory(newLuaRoot)){
        result.blocker = "a new directory is a file or lies under one: pick a folder path no file blocks";
        return result;
    }

    // Containment as S68 defines it (isInsideRoot): a linked folder is a folder of the project,
    // wherever it leads, so a file below a link out of the project is inside it as spelled
    auto inside = [](const fs::path& path, const fs::path& root) { return isInsideRoot(path, root); };

    const bool assetsChanged = oldAssetsRoot != newAssetsRoot;
    const bool luaChanged = oldLuaRoot != newLuaRoot;

    std::error_code ec;

    // Scenes that are not open still hold references, so they are loaded and unloaded again
    std::vector<uint32_t> temporarilyLoaded;
    for (size_t i = 0; i < scenes.size(); i++){
        if (scenes[i].filepath.empty() || scenes[i].scene){
            continue;
        }
        const uint32_t sceneId = scenes[i].id;
        facade().loadScene(scenes[i].filepath, false, false, true);
        temporarilyLoaded.push_back(sceneId);
    }

    // a scene whose rewrite could not be saved stays loaded (modified): its new paths survive
    std::set<uint32_t> keptLoaded;
    auto unloadTemporaryScenes = [&]() {
        for (uint32_t sceneId : temporarilyLoaded){
            SceneProject* sceneProject = facade().getScene(sceneId);
            if (sceneProject && !keptLoaded.count(sceneId)){
                facade().deleteSceneProject(sceneProject);
            }
        }
    };

    // ---- the references: scenes, prefabs, materials
    std::vector<fs::path> assetSources;
    std::vector<fs::path> luaSources;
    const std::function<bool(std::string&)> assetCollect = [&](std::string& stored) {
        if (!stored.empty()) assetSources.push_back(resolveAgainstRoot(oldAssetsRoot, fs::path(stored)));
        return false;
    };
    const std::function<bool(std::string&)> luaCollect = [&](std::string& stored) {
        if (!stored.empty()) luaSources.push_back(resolveAgainstRoot(oldLuaRoot, fs::path(stored)));
        return false;
    };
    for (auto& sceneProject : scenes){
        if (!sceneProject.scene) continue;
        if (assetsChanged) visitAssetPathsInRegistry(sceneProject.scene, assetCollect);
        if (luaChanged) visitLuaPathsInRegistry(sceneProject.scene, luaCollect);
    }
    for (auto& [prefabPath, prefab] : prefabAssets){
        if (!prefab.registry) continue;
        if (assetsChanged) visitAssetPathsInRegistry(prefab.registry.get(), assetCollect);
        if (luaChanged) visitLuaPathsInRegistry(prefab.registry.get(), luaCollect);
    }
    if (assetsChanged){
        visitAssetPathsInMaterialFiles(assetCollect, nullptr, nullptr, true);
    }

    // ---- the plan: files outside the new root move into it, keeping their layout relative to
    // the old root so references between them (a model and its textures) still match
    struct Relocation {
        fs::path destination;        // where the referenced file lands
        fs::path source;             // the file, or its model folder
        fs::path sourceDestination;
        fs::path newRoot;
    };
    std::vector<Relocation> plans;
    std::map<fs::path, fs::path> relocations;
    auto plan = [&](const fs::path& absolutePath, const fs::path& oldRoot, const fs::path& newRoot) {
        if (inside(absolutePath, newRoot) || relocations.count(absolutePath)){
            return;
        }
        const fs::path relativeToOld = absolutePath.lexically_relative(oldRoot.lexically_normal());
        if (relativeToOld.empty() || *relativeToOld.begin() == ".."){
            relocations[absolutePath] = absolutePath;
            result.keptOutside.push_back(absolutePath);
            return;
        }
        Relocation relocation;
        relocation.destination = (newRoot / relativeToOld).lexically_normal();
        relocation.source = absolutePath;
        relocation.sourceDestination = relocation.destination;
        relocation.newRoot = newRoot;
        // A file reached through a linked folder (S68): the link moves, as one entry, and its
        // target (a shared library elsewhere, say) is left as it is; everything reached through it
        // keeps its layout below the link's new place
        fs::path walked = oldRoot.lexically_normal();
        for (const fs::path& part : relativeToOld.parent_path()){
            walked /= part;
            if (watch::isLink(walked)){
                relocation.source = walked;
                relocation.sourceDestination = (newRoot / walked.lexically_relative(oldRoot.lexically_normal())).lexically_normal();
                break;
            }
        }
        // Models carry sidecar files referenced from inside the model, so their folder
        // moves along when it holds nothing else
        if (relocation.source == absolutePath && Util::isModelFile(absolutePath.string()) && relativeToOld.has_parent_path()){
            const fs::path modelDir = (oldRoot / relativeToOld.parent_path()).lexically_normal();
            if (!inside(newRoot, modelDir) && holdsOnlyAssets(modelDir)){
                relocation.source = modelDir;
                relocation.sourceDestination = (newRoot / relativeToOld.parent_path()).lexically_normal();
            }
        }
        relocations[absolutePath] = relocation.destination;
        plans.push_back(relocation);
        // a Vertex Animation's other file goes with it (its .vat names the mesh beside it)
        const fs::path pair = editor::vat::existingPairOf(absolutePath);
        if (!pair.empty() && relocation.source == absolutePath && !relocations.count(pair.lexically_normal())){
            Relocation other = relocation;
            other.source = pair.lexically_normal();
            other.destination = (relocation.destination.parent_path() / pair.filename()).lexically_normal();
            other.sourceDestination = other.destination;
            relocations[other.source] = other.destination;
            plans.push_back(other);
        }
    };
    for (const fs::path& source : assetSources) plan(source, oldAssetsRoot, newAssetsRoot);
    for (const fs::path& source : luaSources) plan(source, oldLuaRoot, newLuaRoot);

    // the stored path a reference takes under the new roots (after the planned moves)
    auto rebase = [&](std::string& stored, const fs::path& oldRoot, const fs::path& newRoot) {
        if (stored.empty()){
            return false;
        }
        const fs::path source = resolveAgainstRoot(oldRoot, fs::path(stored));
        const auto relocated = relocations.find(source);
        const fs::path absolutePath = relocated != relocations.end() ? relocated->second : source;
        // A file left outside the new root keeps its stored path: re-basing it would
        // only turn it into a "../" reference the runtime cannot resolve
        if (!inside(absolutePath, newRoot)){
            return false;
        }
        const fs::path updated = absolutePath.lexically_normal().lexically_relative(newRoot.lexically_normal());
        if (updated.empty()){
            return false;
        }
        const std::string updatedPath = updated.lexically_normal().generic_string();
        if (updatedPath == stored){
            return false;
        }
        stored = updatedPath;
        return true;
    };
    const std::function<bool(std::string&)> assetTransform = [&](std::string& stored) { return rebase(stored, oldAssetsRoot, newAssetsRoot); };
    const std::function<bool(std::string&)> luaTransform = [&](std::string& stored) { return rebase(stored, oldLuaRoot, newLuaRoot); };

    // what holds a reference that changes: the files the rewrite writes
    std::vector<fs::path> holders;
    bool holds = false;
    const std::function<bool(std::string&)> assetCheck = [&](std::string& stored) {
        std::string copy = stored;
        if (rebase(copy, oldAssetsRoot, newAssetsRoot)) holds = true;
        return false;
    };
    const std::function<bool(std::string&)> luaCheck = [&](std::string& stored) {
        std::string copy = stored;
        if (rebase(copy, oldLuaRoot, newLuaRoot)) holds = true;
        return false;
    };
    for (auto& sceneProject : scenes){
        if (!sceneProject.scene || sceneProject.filepath.empty()) continue;
        holds = false;
        if (assetsChanged) visitAssetPathsInRegistry(sceneProject.scene, assetCheck);
        if (luaChanged) visitLuaPathsInRegistry(sceneProject.scene, luaCheck);
        if (!holds) continue;
        holders.push_back(sceneProject.filepath.is_relative() ? projectPath / sceneProject.filepath : sceneProject.filepath);
        if (sceneProject.isModified && std::find(temporarilyLoaded.begin(), temporarilyLoaded.end(), sceneProject.id) == temporarilyLoaded.end()){
            result.savedScenesWithEdits.push_back(holders.back());
        }
    }
    for (auto& [prefabPath, prefab] : prefabAssets){
        if (!prefab.registry) continue;
        holds = false;
        if (assetsChanged) visitAssetPathsInRegistry(prefab.registry.get(), assetCheck);
        if (luaChanged) visitLuaPathsInRegistry(prefab.registry.get(), luaCheck);
        if (holds) holders.push_back(prefabPath.is_relative() ? projectPath / prefabPath : prefabPath);
    }

    // Generated maps follow the assets root
    const fs::path oldTerrainMaps = oldAssetsRoot / "terrain_maps";
    const bool moveTerrainMaps = assetsChanged && fs::is_directory(oldTerrainMaps, ec) &&
        !inside(oldTerrainMaps, newAssetsRoot) && !inside(newAssetsRoot, oldTerrainMaps);
    if (moveTerrainMaps){
        plans.push_back({newAssetsRoot / "terrain_maps", oldTerrainMaps, newAssetsRoot / "terrain_maps", newAssetsRoot});
    }

    // ---- the preflight: nothing has changed yet
    CodeEditor* codeEditor = editor::getEditorHost().getCodeEditor();
    auto describe = [&](const fs::path& path) { return FileUtils::pathToGenericUtf8(facade().normalizeToProjectRelative(path)); };
    std::set<fs::path> planned;
    for (const Relocation& relocation : plans){
        std::error_code planEc;
        if (!fs::exists(fs::symlink_status(relocation.source, planEc))){
            continue;   // a reference to a missing file: nothing moves
        }
        // two models of one folder move it once
        if (!planned.insert(relocation.source).second){
            continue;
        }
        // the destination (resolved) leaves the new root through a link already there (a moved
        // link is an entry of its own: where it leads is not written)
        const fs::path rootReal = safewrite::resolvedPath(relocation.newRoot);
        const fs::path destinationReal = safewrite::resolvedPath(relocation.sourceDestination.parent_path()) / relocation.sourceDestination.filename();
        if (!rootReal.empty() && (relocation.sourceDestination.parent_path().empty() || !safewrite::isAtOrBelow(destinationReal, rootReal))){
            result.blocker = describe(relocation.sourceDestination) + " would leave " + describe(relocation.newRoot) + " through a link: remove the link or pick another directory";
            break;
        }
        std::vector<fs::path> identical;
        const fs::path clash = findContentClash(relocation.source, relocation.sourceDestination, &identical);
        if (!clash.empty()){
            result.blocker = describe(clash) + " already exists and differs from " + describe(relocation.source) +
                             " the project references; move or rename one of them first";
            break;
        }
        result.alreadyThere.insert(result.alreadyThere.end(), identical.begin(), identical.end());
        const bool folder = fs::is_directory(fs::symlink_status(relocation.source, planEc)) && !watch::isLink(relocation.source);
        result.moves.push_back({relocation.source, relocation.sourceDestination, folder});
        if (!folder){
            // the companions: the .meta, a model's .humanoid
            const std::vector<std::pair<fs::path, fs::path>> companions = AssetOps::withCompanions(relocation.source, relocation.sourceDestination);
            const bool moves = !fs::exists(fs::symlink_status(relocation.sourceDestination, planEc));
            for (size_t i = 1; i < companions.size(); i++){
                // the file moves, its meta or .humanoid could not follow: refused before anything moves
                // (an orphan sidecar file there, whose own file is not, gives way to the moving one's)
                const fs::file_status taken = fs::symlink_status(companions[i].second, planEc);
                if (moves && fs::exists(taken) && !fs::is_regular_file(taken)){
                    result.blocker = describe(companions[i].second) + " is in the way of " + describe(relocation.source) +
                                     "'s " + FileUtils::pathToUtf8(companions[i].second.extension()) + " file; move or remove it first";
                    break;
                }
                result.moves.push_back({companions[i].first, companions[i].second, false});
            }
            if (!result.blocker.empty()) break;
        }
        // a moving file with unsaved edits in the Code Editor
        if (codeEditor){
            auto check = [&](const fs::path& file) {
                if (codeEditor->isFileOpen(file.string()) && codeEditor->isFileModified(file.string())) result.unsavedBuffers.push_back(file);
            };
            if (folder){
                for (auto it = fs::recursive_directory_iterator(relocation.source, fs::directory_options::skip_permission_denied, planEc);
                     !planEc && it != fs::recursive_directory_iterator(); it.increment(planEc)){
                    if (it->is_regular_file(planEc)) check(it->path());
                }
            } else {
                check(relocation.source);
            }
        }
        for (const AssetOps::TextReference& reference : AssetOps::textReferencesInto(facade(), relocation.source)){
            result.textReferencesBroken.push_back(reference.referrer + ":" + std::to_string(reference.line) + " (" + reference.target + ")");
        }
    }
    if (result.blocker.empty() && refuseUnsavedBuffers && !result.unsavedBuffers.empty()){
        result.blocker = describe(result.unsavedBuffers.front()) + " has unsaved changes in the Code Editor: save or revert it first";
    }

    // what the rewrite writes, all writable (a file that can't be saved would keep the old paths)
    std::vector<fs::path> materials;
    if (assetsChanged){
        visitAssetPathsInMaterialFiles(assetTransform, &materials, nullptr, true);
    }
    result.rewritten = holders;
    result.rewritten.insert(result.rewritten.end(), materials.begin(), materials.end());
    result.rewritten.push_back(projectPath / "project.yaml");
    if (result.blocker.empty()){
        const std::function<bool(const fs::path&)> probe = assetRootWriteProbe ? assetRootWriteProbe : isWritableForSave;
        for (const fs::path& file : result.rewritten){
            if (!probe(file)){
                result.blocker = describe(file) + " cannot be written: make it writable (or close what holds it), then change the directory again";
                break;
            }
        }
    }

    if (!apply || !result.blocker.empty()){
        unloadTemporaryScenes();
        if (!apply) return result;
        result.moves.clear();
        return result;
    }

    // ---- apply
    // Buffers must reach disk before their files move, as a play session does
    editor::getEditorHost().saveAllCodeEditors();

    FileUtils::createDirectories(newAssetsRoot, ec);
    FileUtils::createDirectories(newLuaRoot, ec);
    if (!fs::is_directory(newAssetsRoot, ec) || !fs::is_directory(newLuaRoot, ec)){
        unloadTemporaryScenes();
        result.moves.clear();
        result.blocker = "a new directory could not be created: check the permissions of its parent folder";
        return result;
    }

    std::vector<std::pair<fs::path, fs::path>> completedMoves;
    std::vector<std::pair<fs::path, fs::path>> keptExisting;
    bool relocationFailed = false;

    // Merges into an existing destination, so a folder whose files were relocated one
    // by one still ends up whole
    std::function<bool(const fs::path&, const fs::path&)> moveEntry =
        [&](const fs::path& source, const fs::path& destination) {
        std::error_code moveEc;
        if (!fs::exists(fs::symlink_status(source, moveEc))){
            return false;
        }

        // never walk into a linked folder (a junction too): the link itself moves
        if (fs::is_directory(fs::symlink_status(source, moveEc)) && !watch::isLink(source)){
            FileUtils::createDirectories(destination, moveEc);
            bool moved = false;
            for (const auto& entry : fs::directory_iterator(source, moveEc)){
                moved |= moveEntry(entry.path(), destination / entry.path().filename());
                // Reporting a move here would point the reference at what stayed behind
                if (relocationFailed){
                    return false;
                }
            }
            // Only removes the source when everything left it
            FileUtils::removePath(source, moveEc);
            return moved;
        }

        if (fs::exists(destination, moveEc)){
            // identical content (the preflight refused any other)
            keptExisting.emplace_back(source, destination);
            return false;
        }

        // what goes with the file (its meta, a model's .humanoid), known while the file is there
        const std::vector<std::pair<fs::path, fs::path>> companions = AssetOps::withCompanions(source, destination);
        FileUtils::createDirectories(destination.parent_path(), moveEc);
        // beneath an MCP call's write scope the scoped rename; otherwise with the Windows retries
        if (FileUtils::scopedOps()) FileUtils::renamePath(source, destination, moveEc);
        else io::renameWithRetry(source, destination, moveEc);
        if (moveEc){
            // A root on another volume rejects rename, so the file is copied and only then dropped
            std::error_code copyEc;
            FileUtils::copyPath(source, destination, false, copyEc);
            if (copyEc){
                // A partial copy would pass as an already relocated file on the next attempt
                std::error_code cleanupEc;
                FileUtils::removePath(destination, cleanupEc);

                Out::error("Failed to copy %s: %s", source.string().c_str(), copyEc.message().c_str());
                relocationFailed = true;
                return false;
            }
            if (!FileUtils::removePath(source, copyEc)){
                Out::warning("Copied %s but could not remove the original", source.string().c_str());
            }
        }

        completedMoves.emplace_back(source, destination);
        // the companions: the meta keeps the GUID (S04), the .humanoid its model's mapping
        // (a file without its meta would get a new GUID, and its references would break): one that
        // cannot follow, even copied across volumes, undoes the whole change
        for (size_t i = 1; i < companions.size(); i++){
            const auto& [companion, companionDestination] = companions[i];
            if (!fs::is_regular_file(fs::symlink_status(companion, moveEc))) continue;
            std::string companionError = companionDestination.string() + " is in the way";
            // an orphan sidecar there (its file is not): the moving file's own replaces it
            if (fs::is_regular_file(fs::symlink_status(companionDestination, moveEc))){
                std::error_code orphanEc;
                FileUtils::removePath(companionDestination, orphanEc);
            }
            if (!fs::exists(fs::symlink_status(companionDestination, moveEc))){
                if (assetio::renameFile(companion, companionDestination, &companionError)){
                    completedMoves.emplace_back(companion, companionDestination);
                    continue;
                }
                // another volume: copied, then the original removed
                std::error_code copyEc;
                if (FileUtils::copyPath(companion, companionDestination, false, copyEc)){
                    std::error_code removeEc;
                    if (!FileUtils::removePath(companion, removeEc)){
                        Out::warning("Copied %s but could not remove the original", companion.string().c_str());
                    }
                    completedMoves.emplace_back(companion, companionDestination);
                    continue;
                }
                std::error_code cleanupEc;
                FileUtils::removePath(companionDestination, cleanupEc);
                if (copyEc) companionError = copyEc.message();
            }
            Out::error("Failed to move %s: %s", companion.string().c_str(), companionError.c_str());
            relocationFailed = true;
            return false;
        }
        return true;
    };

    // Keeps the project on its previous roots when a relocation could not finish
    auto undoMoves = [&]() {
        for (size_t i = completedMoves.size(); i > 0; i--){
            const auto& [source, destination] = completedMoves[i - 1];
            std::error_code undoEc;

            // A directory emptied by the move is gone by now
            FileUtils::createDirectories(source.parent_path(), undoEc);

            // The copy fallback may have left the original in place
            if (fs::exists(source, undoEc)){
                FileUtils::removePath(destination, undoEc);
                continue;
            }

            if (FileUtils::scopedOps()) FileUtils::renamePath(destination, source, undoEc);
            else io::renameWithRetry(destination, source, undoEc);
            if (!undoEc){
                continue;
            }

            FileUtils::copyPath(destination, source, false, undoEc);
            if (undoEc){
                // References still point here, so a partial copy would pass as the file itself
                std::error_code cleanupEc;
                FileUtils::removePath(source, cleanupEc);

                Out::error("Could not restore %s, the file is at %s: %s", source.string().c_str(),
                           destination.string().c_str(), undoEc.message().c_str());
                continue;
            }
            FileUtils::removePath(destination, undoEc);
        }
    };

    for (const Relocation& relocation : plans){
        if (relocationFailed) break;
        if (moveEntry(relocation.source, relocation.sourceDestination)){
            Out::info("Moved %s to %s", relocation.source.string().c_str(), relocation.sourceDestination.string().c_str());
            continue;
        }
        // Nothing moved: the reference only follows when the file is already there
        std::error_code relocateEc;
        if (!fs::exists(relocation.destination, relocateEc)){
            relocations[relocation.source] = relocation.source;
        }
    }

    if (relocationFailed){
        undoMoves();
        unloadTemporaryScenes();
        result.moves.clear();
        result.error = "a referenced file could not be moved (the console says which and why); every file is back where it was: fix that, then change the directory again";
        return result;
    }

    assetsDir = newAssetsDir;
    luaDir = newLuaDir;
    facade().refreshTrustedRoots();
    result.changed = true;


    // every reference rewritten; what could not be saved is listed (and stays loaded)
    result.rewritten.clear();
    for (auto& sceneProject : scenes){
        if (!sceneProject.scene){
            continue;
        }
        bool sceneChanged = assetsChanged && visitAssetPathsInRegistry(sceneProject.scene, assetTransform);
        sceneChanged |= luaChanged && visitLuaPathsInRegistry(sceneProject.scene, luaTransform);
        if (!sceneChanged){
            continue;
        }
        sceneProject.isModified = true;
        sceneProject.needUpdateRender = true;
        if (!sceneProject.filepath.empty()){
            const fs::path file = sceneProject.filepath.is_relative() ? projectPath / sceneProject.filepath : sceneProject.filepath;
            if (facade().saveSceneToPath(sceneProject.id, sceneProject.filepath)){
                result.rewritten.push_back(file);
            } else {
                result.failedSaves.push_back(file);
                keptLoaded.insert(sceneProject.id);
            }
        }
    }
    for (auto& [prefabPath, prefab] : prefabAssets){
        if (!prefab.registry){
            continue;
        }
        bool prefabChanged = assetsChanged && visitAssetPathsInRegistry(prefab.registry.get(), assetTransform);
        prefabChanged |= luaChanged && visitLuaPathsInRegistry(prefab.registry.get(), luaTransform);
        if (!prefabChanged){
            continue;
        }
        prefab.isModified = true;
        const fs::path file = prefabPath.is_relative() ? projectPath / prefabPath : prefabPath;
        if (facade().prefabs().savePrefabToDisk(prefabPath) == SaveResult::Saved){
            result.rewritten.push_back(file);
        } else {
            result.failedSaves.push_back(file);
        }
    }
    if (assetsChanged){
        visitAssetPathsInMaterialFiles(assetTransform, &result.rewritten, &result.failedSaves);
    }

    // Folders the moves emptied, up to the project and the roots (old and new); never through a link
    {
        const fs::path stops[] = {projectPath.lexically_normal(), oldAssetsRoot.lexically_normal(), oldLuaRoot.lexically_normal(),
                                  newAssetsRoot.lexically_normal(), newLuaRoot.lexically_normal()};
        for (const auto& [source, destination] : completedMoves){
            for (fs::path dir = source.parent_path().lexically_normal(); inside(dir, projectPath); dir = dir.parent_path()){
                if (std::find(std::begin(stops), std::end(stops), dir) != std::end(stops)){
                    break;
                }
                std::error_code removeEc;
                const fs::file_status status = fs::symlink_status(dir, removeEc);
                if (status.type() == fs::file_type::not_found){
                    continue;   // a folder moved whole is already gone
                }
                if (!fs::is_directory(status) || watch::isLink(dir) || !fs::is_empty(dir, removeEc) || removeEc || !FileUtils::removePath(dir, removeEc)){
                    break;
                }
                result.removedFolders.push_back(dir);
            }
        }
    }

    // Open tabs still hold the old path, where a later save would recreate the script
    if (codeEditor){
        for (const auto& [source, destination] : completedMoves){
            codeEditor->handleFileRename(source, destination);
        }
        // Nothing moved here, so the tab is reopened on the file the reference took.
        // One that could not be saved is left alone, its content would be discarded
        for (const auto& [source, destination] : keptExisting){
            if (codeEditor->isFileOpen(source.string()) && !codeEditor->isFileModified(source.string())){
                codeEditor->closeFile(source.string());
                codeEditor->openFile(destination.string());
            }
        }
    }

    if (ImageViewerWindow* imageViewer = editor::getEditorHost().getImageViewerWindow()){
        for (const auto& [source, destination] : completedMoves){
            imageViewer->handleFileRename(source, destination);
        }
    }

    unloadTemporaryScenes();

    // the scan follows the new roots (data files are assets only in the assets directory)
    facade().openAssetDatabase();

    if (facade().saveProjectFile()){
        result.rewritten.push_back(projectPath / "project.yaml");
    } else {
        result.failedSaves.push_back(projectPath / "project.yaml");
    }
    return result;
}

void editor::ProjectSettings::setPackNativeResources(bool enabled){
    impl->packNativeResources = enabled;
}

void editor::ProjectSettings::setVcsProjectSettings(const VcsProjectSettings& settings, bool apply){
    if (settings == impl->vcsProjectSettings) return;
    if (!apply || impl->settingsSnapshot) {
        impl->vcsProjectSettings = settings;
        return;
    }
    const bool providerChanged = settings.provider != impl->vcsProjectSettings.provider;
    const bool attributesChanged = settings.lfs != impl->vcsProjectSettings.lfs || settings.lockScenes != impl->vcsProjectSettings.lockScenes;
    impl->vcsProjectSettings = settings;
    if (attributesChanged && impl->versionControlMetadata && !impl->projectPath.empty()) facade().writeVersionControlMetadata();
    if (providerChanged && impl->vcsService->state() != vcs::VcsState::Off) facade().startVersionControl();
}

editor::vcs::VcsService& editor::Project::getVcs(){
    return *impl->vcsService;
}

editor::vcs::SceneDiffTracker& editor::Project::getSceneDiffs(){
    return *impl->sceneDiffs;
}

const editor::vcs::VcsService& editor::Project::getVcs() const{
    return *impl->vcsService;
}

editor::vcs::VcsSettings editor::Project::versionControlServiceSettings() const{
    const VersionControlSettings user = AppSettings::getVersionControlSettings();
    vcs::VcsSettings settings;
    settings.provider = impl->vcsProjectSettings.provider;
    settings.gitPath = FileUtils::pathFromUtf8(user.gitPath);
    settings.svnPath = FileUtils::pathFromUtf8(user.svnPath);
    settings.pollSeconds = user.pollSeconds;
    settings.lockPollSeconds = user.lockPollSeconds;
    settings.autoFetchMinutes = user.autoFetchMinutes;
    // the svn lock comment: who holds it, as the OS knows them
    for (const char* variable : {"USER", "USERNAME", "LOGNAME"}) {
        if (const char* value = std::getenv(variable); value && *value) {
            settings.userName = value;
            break;
        }
    }
    return settings;
}

void editor::Project::startVersionControl(){
    if (impl->projectPath.empty()) {
        impl->vcsService->close();
        return;
    }
    impl->vcsService->open(impl->projectPath, getProjectInternalPath() / "vcs", versionControlServiceSettings(), impl->watchFiles);
}

std::filesystem::path editor::Project::getVcsBackupDir() const{
    return getProjectInternalPath() / "vcs-backup";
}

void editor::Project::removeVcsBackups(){
    if (impl->projectPath.empty()) return;
    RevertBackup::removeSettled(getVcsBackupDir());
}

void editor::ProjectSettings::setVersionControlMetadata(bool enabled){
    impl->versionControlMetadata = enabled;
}

bool editor::ProjectSettings::hasVersionControlMetadata() const{
    return impl->versionControlMetadata;
}

bool editor::ProjectSettings::shouldPackNativeResources() const{
    return impl->packNativeResources;
}

editor::ShaderOverrides& editor::ProjectShaders::getShaderOverrides(){
    return impl->shaderOverrides;
}

const editor::ShaderOverrides& editor::ProjectShaders::getShaderOverrides() const{
    return impl->shaderOverrides;
}

editor::SourceCodeExportSettings& editor::ProjectSettings::getSourceCodeExportSettings(){
    return impl->sourceCodeExportSettings;
}

const editor::SourceCodeExportSettings& editor::ProjectSettings::getSourceCodeExportSettings() const{
    return impl->sourceCodeExportSettings;
}

void editor::ProjectSettings::setTargetPlatforms(uint8_t platforms){
    platforms &= allTargetPlatforms;
    impl->targetPlatforms = platforms ? platforms : allTargetPlatforms;
}

editor::BuildPlatform editor::ProjectSettings::defaultBuildPlatform() const{
    if (isTargetPlatform(hostBuildPlatform())) return hostBuildPlatform();
    for (BuildPlatform platform : {BuildPlatform::Windows, BuildPlatform::MacOS, BuildPlatform::Linux, BuildPlatform::Android,
                                   BuildPlatform::IOS, BuildPlatform::Web}){
        if (isTargetPlatform(platform)) return platform;
    }
    return hostBuildPlatform();
}

editor::DesktopExportSettings& editor::ProjectSettings::getDesktopExportSettings(){
    return impl->desktopExportSettings;
}

const editor::DesktopExportSettings& editor::ProjectSettings::getDesktopExportSettings() const{
    return impl->desktopExportSettings;
}

// Leading numeric parts of a version, stopping at the first part that is not a
// number. Saturates instead of dropping digits, so date-stamped build numbers
// keep every digit that separates one release from the next.
static std::vector<unsigned int> versionParts(const std::string& source, size_t maxParts) {
    std::vector<unsigned int> parts;
    size_t start = 0;
    while (parts.size() < maxParts && start <= source.size()) {
        const size_t dot = source.find('.', start);
        const size_t end = dot == std::string::npos ? source.size() : dot;

        unsigned long long part = 0;
        size_t digits = 0;
        for (size_t i = start; i < end && std::isdigit(static_cast<unsigned char>(source[i])); i++) {
            part = std::min(part * 10 + static_cast<unsigned>(source[i] - '0'), 0xFFFFFFFFull);
            digits++;
        }
        if (digits == 0) break;

        parts.push_back(static_cast<unsigned int>(part));
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return parts;
}

editor::ApplicationSettings& editor::ProjectSettings::getApplicationSettings(){
    return impl->applicationSettings;
}

uint8_t editor::PresentationSettings::effectiveAllowedOrientations() const{
    uint8_t mask = allowedOrientations & PlatformRules::ALL_ORIENTATIONS;
    if (PlatformRules::isFixedOrientation(defaultOrientation)){
        mask |= PlatformRules::orientationBit(defaultOrientation);
    }
    return mask ? mask : PlatformRules::DEFAULT_ALLOWED_ORIENTATIONS;
}

editor::PresentationSettings& editor::ProjectSettings::getPresentationSettings(){
    return impl->presentationSettings;
}

const editor::PresentationSettings& editor::ProjectSettings::getPresentationSettings() const{
    return impl->presentationSettings;
}

editor::PlayerSettings editor::ProjectSettings::getPlayerSettings() const{
    PlayerSettings settings;
    settings.defaultOrientation = impl->presentationSettings.defaultOrientation;
    settings.allowedOrientations = impl->presentationSettings.effectiveAllowedOrientations();
    settings.keepScreenOn = impl->presentationSettings.keepScreenOn;
    settings.targetFrameRate = impl->presentationSettings.targetFrameRate;
    settings.pauseOnFocusLoss = impl->presentationSettings.pauseOnFocusLoss;
    settings.runInBackground = impl->presentationSettings.runInBackground;
    settings.dynamicBatching = impl->dynamicBatching;
    settings.defaultLanguage = impl->localizationSettings.effectiveDefault();
    settings.localization = !l10n::findOwners(facade().getProjectPath()).empty();
    auto app = [this](const std::string& name, const std::string& identifier, const std::string& version, const std::string& build) {
        ApplicationInfo info;
        info.name = getApplicationName(name);
        info.identifier = getApplicationIdentifier(identifier);
        info.version = getApplicationVersion(version);
        info.build = OsRules::parseBuildNumber(getApplicationBuild(build));
        return info;
    };
    settings.linuxApp = app(impl->linuxProjectSettings.applicationName, "", "", "");
    settings.windowsApp = app(impl->windowsProjectSettings.productName, "", impl->windowsProjectSettings.productVersion, "");
    settings.macosApp = app(impl->macOSProjectSettings.applicationName, impl->macOSProjectSettings.bundleIdentifier,
                            impl->macOSProjectSettings.versionName, impl->macOSProjectSettings.buildNumber);
    settings.webApp = app(impl->webProjectSettings.applicationName, "", "", "");
    return settings;
}

void editor::Project::Impl::applyPlatformSettings(){
    const TextureProjectSettings& t = textureSettings;
    auto row = [&t](size_t g){ return Engine::TexturePlatformDefaults{t.textureQuality[g], t.memoryBudgetMB[g], t.lowMemoryFallback[g]}; };
    Engine::setTextureDefaults(row(0), row(1), row(2));
    applyVoxelProjectSettings(voxelSettings);
}

void editor::Project::applyDeviceSimulation(const DeviceSimulation& simulation){
    const jasperengine::Platform before = Device::getQualityPlatform();
    Device::setSimulation(simulation);
    if (Device::getQualityPlatform() != before) impl->applyPlatformSettings();
}

void editor::Project::applyPresentationSettings(){
    // what an earlier Play changed (focus, pause, frame rate) does not carry over
    Engine::setRunInBackgroundDefault(impl->presentationSettings.runInBackground);
    Engine::resetApplicationState();
    // the simulated device from the first script and asset on, not from the first frame: memory
    // budgets are read while the scene loads
    Device::setSimulation(editor::getEditorHost().getDeviceSimulation());
    impl->applyPlatformSettings();
    editor::Platform::resetPlayRecords();
    Engine::setVSyncCount(impl->vsyncEnabled ? 1 : 0);
    Engine::setDynamicBatchingDefault(impl->dynamicBatching);
    Engine::setTargetFrameRate(impl->presentationSettings.targetFrameRate);
    Engine::setPauseOnFocusLoss(impl->presentationSettings.pauseOnFocusLoss);
    // S87: a Play starts in the device's language with the project's default
    TitleArtLanguage::setGlobal("");
    TitleArtLanguage::setProjectDefault(impl->localizationSettings.effectiveDefault());
    // game-ui-localization.md R13, R20: the String Tables as they are now, this Play's misses only
    l10n::refreshEditorLocalization(this);
    Localization::clearMisses();
    // dialogue-graphs.md R5: Play starts with an empty dialogue store and the project's declared defaults
    dialogues::preparePlay(this);
    Screen::initialize(impl->presentationSettings.defaultOrientation, impl->presentationSettings.effectiveAllowedOrientations(),
                       impl->presentationSettings.keepScreenOn);
    // a simulated phone or tablet keeps the screen on as the device would (Keep Screen On
    // applies on Android and iOS only)
    if (impl->presentationSettings.keepScreenOn && editor::Platform::getSimulation().device) {
        Screen::setSleepTimeout(SleepTimeout::NeverSleep);
    }
    ApplicationInfo info;
    info.name = settings().getApplicationName();
    info.identifier = settings().getApplicationIdentifier();
    info.version = settings().getApplicationVersion();
    info.build = settings().getApplicationVersionCode();
    // Build Profiles R9: Play takes the active profile's identity, defines and Scene List (its
    // other overrides apply to builds only)
    buildprofiles::PlayProfile profile;
    std::vector<uint32_t> profileScenes;
    if (buildprofiles::playProfile(*this, profile)) {
        info.name = profile.appName;
        info.identifier = profile.identifier;
        info.version = profile.version;
        for (const SceneProject& scene : impl->scenes)
            if (!scene.filepath.empty() && profile.sceneGuids.count(impl->assetDatabase.getAssetGuid(scene.filepath).str()))
                impl->collectInvolvedScenes(scene.id, profileScenes);
    }
    System::setApplicationInfo(info);
    System::setBuildInfo(profile.name, profile.defines);
    SceneManager::setBuildProfileScenes(profile.hasScenes ? profile.name : std::string(), profileScenes);
}

const editor::ApplicationSettings& editor::ProjectSettings::getApplicationSettings() const{
    return impl->applicationSettings;
}

std::string editor::ProjectSettings::getApplicationName(const std::string& platformOverride) const{
    if (!platformOverride.empty()) return platformOverride;
    if (!impl->applicationSettings.name.empty()) return impl->applicationSettings.name;
    if (!impl->name.empty()) return impl->name;
    return "JasperEngine";
}

std::string editor::ProjectSettings::getApplicationIdentifier(const std::string& platformOverride) const{
    if (!platformOverride.empty()) return platformOverride;
    if (!impl->applicationSettings.identifier.empty()) return impl->applicationSettings.identifier;
    return ApplicationSettings{}.identifier;
}

std::string editor::ProjectSettings::getApplicationVersion(const std::string& platformOverride) const{
    if (!platformOverride.empty()) return platformOverride;
    if (!impl->applicationSettings.version.empty()) return impl->applicationSettings.version;
    return ApplicationSettings{}.version;
}

std::string editor::ProjectSettings::getApplicationBuild(const std::string& platformOverride) const{
    if (!platformOverride.empty()) return platformOverride;
    return std::to_string(std::max(1u, impl->applicationSettings.build));
}

unsigned int editor::ProjectSettings::getApplicationVersionCode(unsigned int platformOverride) const{
    if (platformOverride > 0) return platformOverride;
    return std::max(1u, impl->applicationSettings.build);
}

std::string editor::ProjectSettings::getApplicationFileVersion(const std::string& platformOverride) const{
    return toFourPartVersion(platformOverride.empty() ? getApplicationVersion() : platformOverride);
}

std::string editor::ProjectSettings::toAppleVersion(const std::string& source){
    const std::vector<unsigned int> parts = versionParts(source, 3);
    if (parts.empty()) return "1";

    std::string result = std::to_string(parts[0]);
    for (size_t i = 1; i < parts.size(); i++) {
        result += "." + std::to_string(parts[i]);
    }
    return result;
}

std::string editor::ProjectSettings::toFourPartVersion(const std::string& source){
    const std::vector<unsigned int> parts = versionParts(source, 4);

    std::string result;
    for (size_t i = 0; i < 4; i++) {
        if (i > 0) result += ".";
        result += std::to_string(i < parts.size() ? std::min(65535u, parts[i]) : 0u);
    }
    return result;
}

const editor::ApplePrivacy::Manifest& editor::ProjectSettings::getApplePrivacy() const{
    return impl->applePrivacy;
}

void editor::ProjectSettings::setApplePrivacy(const ApplePrivacy::Manifest& privacy){
    impl->applePrivacy = ApplePrivacy::normalized(privacy);
}

const std::map<std::string, std::map<std::string, std::string>>& editor::ProjectSettings::getNativePluginValues() const{
    return impl->nativePluginValues;
}

void editor::ProjectSettings::setNativePluginValues(const std::map<std::string, std::map<std::string, std::string>>& values){
    impl->nativePluginValues = values;
}

editor::WebProjectSettings& editor::ProjectSettings::getWebProjectSettings(){
    return impl->webProjectSettings;
}

const editor::WebProjectSettings& editor::ProjectSettings::getWebProjectSettings() const{
    return impl->webProjectSettings;
}

editor::LinuxProjectSettings& editor::ProjectSettings::getLinuxProjectSettings(){
    return impl->linuxProjectSettings;
}

const editor::LinuxProjectSettings& editor::ProjectSettings::getLinuxProjectSettings() const{
    return impl->linuxProjectSettings;
}

editor::WindowsProjectSettings& editor::ProjectSettings::getWindowsProjectSettings(){
    return impl->windowsProjectSettings;
}

const editor::WindowsProjectSettings& editor::ProjectSettings::getWindowsProjectSettings() const{
    return impl->windowsProjectSettings;
}

editor::MacOSProjectSettings& editor::ProjectSettings::getMacOSProjectSettings(){
    return impl->macOSProjectSettings;
}

const editor::MacOSProjectSettings& editor::ProjectSettings::getMacOSProjectSettings() const{
    return impl->macOSProjectSettings;
}

editor::IOSProjectSettings& editor::ProjectSettings::getIOSProjectSettings(){
    return impl->iosProjectSettings;
}

const editor::IOSProjectSettings& editor::ProjectSettings::getIOSProjectSettings() const{
    return impl->iosProjectSettings;
}

editor::AndroidProjectSettings& editor::ProjectSettings::getAndroidProjectSettings(){
    return impl->androidProjectSettings;
}

const editor::AndroidProjectSettings& editor::ProjectSettings::getAndroidProjectSettings() const{
    return impl->androidProjectSettings;
}

uint32_t editor::Project::getStartSceneId() const{
    return impl->startSceneId;
}

void editor::Project::setStartSceneId(uint32_t sceneId){
    impl->startSceneId = sceneId;
}

bool editor::Project::isStartSceneUnresolved() const{
    return impl->startSceneId != NULL_PROJECT_SCENE && !impl->unresolvedScenes.empty() && !getScene(impl->startSceneId);
}

editor::LoadingSettings& editor::ProjectSettings::getLoadingSettings(){
    return impl->loadingSettings;
}

const editor::AudioSettings& editor::ProjectSettings::getAudioSettings() const{
    return impl->audioSettings;
}

void editor::ProjectSettings::setAudioSettings(const AudioSettings& settings){
    const bool mixerChanged = settings.mixer != impl->audioSettings.mixer;
    impl->audioSettings = settings;
    impl->audioSettings.maxRealVoices = std::clamp(impl->audioSettings.maxRealVoices, 1, 255);
    impl->audioSettings.maxVoices = std::clamp(impl->audioSettings.maxVoices, 1, 1000);
    if (impl->audioSettings.sampleRate < 0) impl->audioSettings.sampleRate = 0;
    impl->audioSettings.seed = std::max(impl->audioSettings.seed, 0);
    impl->audioSettings.unusedClipCacheMb = std::clamp(impl->audioSettings.unusedClipCacheMb, 0, 4096);
    if (impl->settingsSnapshot) return;
    SoundPool::setUnusedBudget((uint64_t)impl->audioSettings.unusedClipCacheMb * 1024 * 1024);
    AudioSystem::configure({impl->audioSettings.maxRealVoices, impl->audioSettings.maxVoices, impl->audioSettings.sampleRate,
                            AudioSystem::outputStageFromName(impl->audioSettings.outputStage),
                            AudioSystem::iosSessionFromName(impl->audioSettings.iosSessionCategory), (uint32_t)impl->audioSettings.seed,
                            impl->audioSettings.musicGroup, ::jasperengine::audio::otherAppsFromName(impl->audioSettings.otherApps)});
    AudioMixerDocument::setDefaultOutputGroup(impl->audioSettings.defaultOutputGroup);
    if (mixerChanged || AudioMixer::getPath() != impl->audioSettings.mixer) {
        facade().applyAudioMixer();
    }
}

std::filesystem::path editor::ProjectSettings::getAudioMixerFile() const{
    if (impl->audioSettings.mixer.empty()) return {};
    return facade().resolveAssetPath(FileUtils::pathFromUtf8(impl->audioSettings.mixer)).lexically_normal();
}

bool editor::Project::applyAudioMixer(std::string* error){
    if (impl->audioSettings.mixer.empty()) {
        if (AudioMixer::hasAsset()) AudioMixer::unload();
        return true;
    }
    const fs::path file = settings().getAudioMixerFile();
    std::string text;
    std::error_code ec;
    auto readText = [](const fs::path& path, std::string& out) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return true;
    };
    if (!fs::is_regular_file(file, ec) || !readText(file, text)) {
        // created on first use (the Audio Mixer window, MCP audio_mixer edit)
        if (AudioMixer::hasAsset()) AudioMixer::unload();
        if (error) *error = "'" + impl->audioSettings.mixer + "' does not exist";
        return false;
    }
    AudioMixerDef def;
    std::string parseError;
    std::vector<std::string> warnings;
    if (!AudioMixerIO::parse(text, def, &parseError, &warnings)) {
        Out::error("Audio mixer '%s': %s (the implicit Master plays)", impl->audioSettings.mixer.c_str(), parseError.c_str());
        if (error) *error = parseError;
        return false;
    }
    for (const std::string& warning : warnings) {
        Out::warning("Audio mixer '%s': %s", impl->audioSettings.mixer.c_str(), warning.c_str());
    }
    const bool fresh = AudioMixer::getPath() != impl->audioSettings.mixer;
    AudioMixer::apply(def);
    AudioMixer::setAssetPath(impl->audioSettings.mixer);
    // another mixer: the asset's values, not what the last one moved
    if (fresh && !isAnyScenePlaying()) AudioMixer::resetRuntime(false);
    return true;
}

void editor::Project::audioFilesChanged(const std::vector<std::filesystem::path>& changed){
    // the next play of a changed Sound Event uses its file; voices that play keep playing
    for (const fs::path& path : changed) {
        if (Util::isSoundEventFile(path.string())) {
            SoundEventLibrary::reload(normalizeToAssetsRelative(path).generic_string());
        }
    }
    if (isAnyScenePlaying()) AudioImportRegistry::filesChanged(*this, changed);
    const fs::path mixer = settings().getAudioMixerFile();
    if (mixer.empty()) return;
    for (const fs::path& path : changed) {
        std::error_code ec;
        if (path.lexically_normal() == mixer || fs::equivalent(path, mixer, ec)) {
            applyAudioMixer();
            return;
        }
    }
}

void editor::Project::armAudioCapture(const AudioCaptureArm& arm){
    audioCaptureArm = arm;
    audioCaptureArm.armed = true;
}

const editor::Project::AudioCaptureArm& editor::Project::getAudioCaptureArm() const{
    return audioCaptureArm;
}

const std::string& editor::Project::getAudioCaptureError() const{
    return audioCaptureError;
}

std::string editor::Project::takeAudioCaptureSession(){
    std::string session;
    session.swap(playAudioCaptureSession);
    return session;
}

void editor::Project::preparePlayAudioCapture(){
    playAudioCaptureSession.clear();
    playAudioCapture = audioCaptureArm;
    audioCaptureArm = AudioCaptureArm();
    audioCaptureError.clear();
    playAudioCaptureWanted = false;
    bool capture = playAudioCapture.capture;
    if (!playAudioCapture.armed) {
        // a device hears the game; a chosen NoSound or Null is a test's, left as it is
        const AudioBackend backend = AudioSystem::getSelectedBackend();
        capture = backend == AudioBackend::Deterministic || (backend == AudioBackend::Auto && !AudioSystem::hasDevice());
    }
    if (!capture) return;
    playHoldsAudioDriver = true;
    if (!AudioSystem::beginDeterministic()) {
        audioCaptureError = "the deterministic audio driver did not open";
        Out::error("Audio capture: %s", audioCaptureError.c_str());
        return;
    }
    playAudioCaptureWanted = true;
}

void editor::Project::beginPlayAudioCapture(const SceneProject* mainSceneProject){
    if (!playAudioCaptureWanted) return;
    AudioCaptureOptions options;
    options.root = getProjectInternalPath() / "audio" / "captures";
    options.project = getName();
    options.scene = mainSceneProject ? mainSceneProject->name : std::string();
    options.sceneName = [this](const Scene* scene) {
        const SceneProject* owner = impl->findSceneProjectByScene(const_cast<Scene*>(scene));
        return owner ? owner->name : std::string();
    };
    options.maxSeconds = playAudioCapture.maxSeconds > 0 ? playAudioCapture.maxSeconds : impl->audioSettings.captureMaxSeconds;
    options.keep = impl->audioSettings.captureKeep;
    options.stems = playAudioCapture.stems >= 0 ? playAudioCapture.stems != 0 : impl->audioSettings.captureStems;
    options.seed = (uint32_t)impl->audioSettings.seed;
    std::string error;
    if (!AudioCapture::begin(options, &error)) {
        audioCaptureError = "this Play is not captured: " + error;
        Out::error("Audio capture: %s", audioCaptureError.c_str());
        return;
    }
    playAudioCaptureSession = AudioCapture::sessionId();
}

void editor::Project::endPlayAudioCapture(){
    AudioCapture::end();
    playAudioCaptureWanted = false;
}

void editor::Project::releasePlayAudioDriver(){
    if (!playHoldsAudioDriver) return;
    playHoldsAudioDriver = false;
    AudioSystem::endDeterministic();
}

void editor::Project::resetPlayAudio(bool starting) const{
    AudioSystem::setListenerPaused(false);
    // AudioListener.volume / AudioSystem.globalVolume: SoLoud's global volume, which the editor's
    // preview and the next Play hear too
    AudioSystem::setGlobalVolume(1.0f);
    // and AudioSystem.outputOffset, a player's calibration
    AudioSystem::setOutputOffset(0.0);
    // and AudioSystem.otherApps, back to Project Settings > Audio
    AudioSystem::setOtherApps(::jasperengine::audio::otherAppsFromName(impl->audioSettings.otherApps));
    AudioMixer::setMasterPaused(false);
    AudioMixer::resetRuntime(starting);
    if (starting) AudioMixer::loadRemembered();
    AudioSystem::resetSoundEventRuntime();
    MusicPlayer::reset();
    // what the game's scripts preloaded is not held past its Play: no script is left to unload it
    if (starting) SoundPool::beginPlayPins();
    else SoundPool::endPlayPins();
    if (starting) AudioImportRegistry::registerProject(*this);
    else AudioImportTable::clear();
    // the microphone exists in a Play of a project that declares it, as in its builds; a real
    // device opens only when a script starts a recording
    Microphone::shutdown(Microphone::StopReason::PlayStopped);
    Microphone::setDeclared(starting && !impl->applicationSettings.microphoneUsageDescription.empty());
}

const editor::LoadingSettings& editor::ProjectSettings::getLoadingSettings() const{
    return impl->loadingSettings;
}

uint32_t editor::ProjectSettings::getParticleWorldBudget() const{
    return impl->particleWorldBudget;
}

void editor::ProjectSettings::setParticleWorldBudget(uint32_t budget){
    impl->particleWorldBudget = budget;
    if (!impl->settingsSnapshot) particles::ParticleWorld::setProjectBudget(budget);
}

uint32_t editor::ProjectSettings::getMaxDecals() const{
    return impl->maxDecals;
}

void editor::ProjectSettings::setMaxDecals(uint32_t max){
    impl->maxDecals = std::clamp(max, (uint32_t)minMaxDecals, (uint32_t)maxMaxDecals);
    if (!impl->settingsSnapshot) RuntimeDecals::setProjectMaxDecals(impl->maxDecals);
}

const editor::ThreadingProjectSettings& editor::ProjectSettings::getThreadingSettings() const{
    return impl->threadingSettings;
}

ThreadingSettings editor::ProjectSettings::toEngineThreading(const ThreadingProjectSettings& settings){
    ThreadingSettings engine;
    engine.workers = settings.workers;
    engine.reservedFrameWorkers = settings.reservedFrameWorkers;
    engine.ioThreads = settings.ioThreads;
    engine.webPumpBudgetMs = settings.webPumpBudgetMs;
    return engine;
}

void editor::ProjectSettings::setThreadingSettings(const ThreadingProjectSettings& settings){
    impl->threadingSettings = settings;
    if (impl->settingsSnapshot) return;
    Engine::setThreadingSettings(toEngineThreading(settings));
    // the standalone build's main.cpp bakes them in; loading them (project.yaml, the defaults a
    // load starts from) is not a change: opening a project writes nothing
    if (impl->modelLoaded){
        facade().cook().markGeneratedSourcesDirty();
    }
}

const editor::SaveGameSettings& editor::ProjectSettings::getSaveGameSettings() const{
    return impl->saveGameSettings;
}

void editor::ProjectSettings::setSaveGameSettings(const SaveGameSettings& settings){
    const bool changed = settings != impl->saveGameSettings;
    impl->saveGameSettings = settings;
    // a Build Profile's settings snapshot leaves the editor's store to the open project
    if (!impl->settingsSnapshot) savegame::configure(settings.engineSettings());
    if (changed && impl->modelLoaded){
        facade().cook().markGeneratedSourcesDirty();
    }
}

void editor::ProjectSettings::applyNewProjectSaveLocation(){
    SaveGameSettings settings = impl->saveGameSettings;
    if (settings.location == SaveLocation::NotChosen) settings.location = SaveGameSettings::newProjectLocation;
    setSaveGameSettings(settings);
}

void editor::ProjectSettings::applyNewProjectWebSaveFolder(const std::string& projectName){
    std::random_device random;
    char digits[9];
    std::snprintf(digits, sizeof(digits), "%08x", static_cast<unsigned int>(random()));
    setWebSaveFolder(toIdentifier(projectName) + "-" + digits + WEB_OWN_PLACE_END);
}

const std::string& editor::ProjectSettings::getSaveFolderId() const{
    return impl->saveFolderId;
}

bool editor::ProjectSettings::isSaveFolderFromName() const{
    return impl->saveFolderFromName;
}

void editor::ProjectSettings::setSaveFolderId(const std::string& id, bool fromName){
    impl->saveFolderId = id;
    impl->saveFolderFromName = fromName && !id.empty();
}

const std::string& editor::ProjectSettings::getWebSaveFolder() const{
    return impl->webSaveFolder;
}

const std::string& editor::ProjectSettings::getWebSaveFolderBefore() const{
    return impl->webSaveFolderBefore;
}

void editor::ProjectSettings::setWebSaveFolder(const std::string& id, const std::string& before){
    impl->webSaveFolder = id;
    impl->webSaveFolderBefore = id.empty() ? std::string() : before;
}

bool editor::ProjectSettings::isCompiledGameBuilt() const{
    return impl->compiledGameBuilt;
}

void editor::ProjectSettings::setCompiledGameBuilt(bool built){
    impl->compiledGameBuilt = built;
}

const editor::ShaderCreationProjectSettings& editor::ProjectShaders::getShaderCreationSettings() const{
    return impl->shaderCreationSettings;
}

void editor::ProjectShaders::setShaderCreationSettings(const ShaderCreationProjectSettings& settings){
    const bool changed = settings != impl->shaderCreationSettings;
    impl->shaderCreationSettings = settings;
    if (impl->settingsSnapshot) return;
    Engine::setShaderCreationSettings(settings.engineSettings());
    if (changed && impl->modelLoaded){
        facade().cook().markGeneratedSourcesDirty();
    }
}

std::filesystem::path editor::ProjectShaders::getShaderWarmupPath() const{
    return facade().getProjectPath() / "ShaderWarmup.json";
}

void editor::ProjectShaders::finishShaderWarmupRecording(){
    if (!ShaderWarmup::isRecording())
        return;
    ShaderWarmup::stopRecording();
    // what earlier runs recorded stays: this run's entries are added to the file's
    const std::string recorded = ShaderWarmup::saveToString();
    ShaderWarmup::clear();
    mergeIntoShaderWarmup(recorded, {});
}

bool editor::ProjectShaders::clearShaderWarmup(){
    if (ShaderWarmup::isRecording()) {
        ShaderWarmup::stopRecording();
        ShaderWarmup::startRecording();
    }
    ShaderWarmup::clear();
    std::string error;
    const std::filesystem::path path = getShaderWarmupPath();
    if (!std::filesystem::exists(path))
        return true;
    if (!ShaderWarmup::save(path.string(), &error)) {
        Out::error("Shader warm-up list not cleared: %s", error.c_str());
        return false;
    }
    return true;
}

const editor::DebugSettings& editor::ProjectSettings::getDebugSettings() const{
    return impl->debugSettings;
}

void editor::ProjectSettings::setDebugSettings(const DebugSettings& settings){
    const DebugSettings before = impl->debugSettings;
    impl->debugSettings = settings;
    // a running Play takes what changed at once (what the game set itself, Log.bufferSize, the
    // console open, stays unless that setting changed)
    if (impl->debugSettingsInPlay && settings != before){
        if (settings.logBufferSize != before.logBufferSize)
            Log::setBufferSize(impl->debugSettings.logBufferSize);
        if (settings.logStackTraces != before.logStackTraces)
            Log::setStackTraces(impl->debugSettings.logStackTraces);
        DebugOverlay::updateSettings(impl->debugSettings.toOverlaySettings(Engine::isDevelopmentBuild()));
        if (settings.draw != before.draw)
            DebugDraw::setActive(impl->debugSettings.drawEnabled(Engine::isDevelopmentBuild()));
        if (settings.logEvents != before.logEvents) {
            EventTrace::setLogging(impl->debugSettings.logEvents);
            impl->eventsTurnedOnForPlay = impl->debugSettings.logEvents;
        }
    }
}

void editor::Project::applyDebugSettingsForPlay() const{
    // the editor's Play is a development build, as a Debug-type export, unless the Game view's Play as
    // Release is on: then what Project Settings > Debug leaves to development builds is off, as in the
    // game players get. The editor's own tools (breakpoints, Pause) go on
    Engine::setPlayAsRelease(AppSettings::getGameViewSettings().playAsRelease);
    const bool development = Engine::isDevelopmentBuild();
    Log::setBufferSize(impl->debugSettings.logBufferSize);
    Log::setStackTraces(impl->debugSettings.logStackTraces);
    DebugOverlay::configure(impl->debugSettings.toOverlaySettings(development));
    // script debugging: Debug Draw records, Debug.breakPlay() and breakpoints pause, the events
    // trace from the first frame when Log Events is on (docs/specs/script-debugging.md R7, R16, R21)
    DebugDraw::setActive(impl->debugSettings.drawEnabled(development));
    PlayBreak::setEnabled(true);
    // the hits get_play_state lists are this Play's; breakpoints watch the Lua of the Play only
    LuaBreakpoints::clearHits();
    // the files as saved are what runs: their breakpoints follow their lines there
    const ScriptBreakpoints::Roots roots = ScriptBreakpoints::rootsOf(this);
    if (impl->scriptBreakpoints->followFiles(roots)) impl->scriptBreakpoints->apply(roots);
    LuaBreakpoints::setActive(true);
    // Log Events puts the category at Info for the Play, unless something already did (the
    // Console's Events button, set_log_level): only then does the stop put it back
    impl->eventsTurnedOnForPlay = impl->debugSettings.logEvents && Logger::categoryLevel(logCategoryEvents()) > LogLevel::Info;
    if (impl->eventsTurnedOnForPlay)
        EventTrace::setLogging(true);
    impl->debugSettingsInPlay = true;
}

editor::TerrainEditorSettings& editor::ProjectSettings::getTerrainEditorSettings(){
    return impl->terrainEditorSettings;
}

const editor::TerrainEditorSettings& editor::ProjectSettings::getTerrainEditorSettings() const{
    return impl->terrainEditorSettings;
}

void editor::ProjectSettings::setTerrainEditorSettings(const TerrainEditorSettings& settings){
    impl->terrainEditorSettings = settings;
    impl->terrainEditorSettingsGeneration++;
}

const editor::TextureProjectSettings& editor::ProjectSettings::getTextureSettings() const{
    return impl->textureSettings;
}

void editor::ProjectSettings::setTextureSettings(const TextureProjectSettings& settings){
    if (settings == impl->textureSettings){
        return;
    }
    impl->textureSettings = settings;
    if (TextureCookQueue::get().getProject() == &facade()){
        TextureCookQueue::get().projectSettingsChanged();
    }
    // the standalone build's main.cpp bakes the runtime quality and budgets in
    if (impl->modelLoaded){
        facade().cook().markGeneratedSourcesDirty();
    }
}

const editor::ModelProjectSettings& editor::ProjectModels::getModelSettings() const{
    return impl->modelSettings;
}

void editor::ProjectModels::setModelSettings(const ModelProjectSettings& settings){
    // the importer's process-wide value is the open project's, also when it equals the last one's
    // (a Build Profile's settings snapshot leaves them to the open project)
    if (!impl->settingsSnapshot){
        FbxImporter::setDefaultCreatesMaterials(settings.materialCreationMode == MaterialCreationMode::Import);
        FbxImporter::setDefaultUsedMaterialsOrder(settings.fbxSubmeshOrder == FbxSubmeshOrder::UsedMaterials);
        FbxImporter::setDefaultCollapsesSingleRoot(settings.collapseSingleRoot);
    }
    if (settings == impl->modelSettings){
        return;
    }
    // (a Material Creation Mode or Collapse Single Root change makes the FBX imports without a
    // value of their own stale: their cooks import again)
    const bool cookInputs = settings.defaults != impl->modelSettings.defaults || settings.cacheSizeMB != impl->modelSettings.cacheSizeMB ||
                            settings.materialCreationMode != impl->modelSettings.materialCreationMode ||
                            settings.collapseSingleRoot != impl->modelSettings.collapseSingleRoot;
    impl->modelSettings = settings;
    if (cookInputs && ModelCookQueue::get().getProject() == &facade()){
        ModelCookQueue::get().projectSettingsChanged();
    }
}

editor::PhysicsPlacementSettings& editor::ProjectSettings::getPhysicsPlacementSettings(){
    return impl->physicsPlacementSettings;
}

const editor::PhysicsPlacementSettings& editor::ProjectSettings::getPhysicsPlacementSettings() const{
    return impl->physicsPlacementSettings;
}

const editor::NavigationProjectSettings& editor::ProjectSettings::getNavigationSettings() const{
    return impl->navigationSettings;
}

void editor::ProjectSettings::setVoxelSettings(const VoxelProjectSettings& settings){
    const bool changed = settings != impl->voxelSettings;
    impl->voxelSettings = settings;
    if (impl->settingsSnapshot) return;
    applyVoxelProjectSettings(impl->voxelSettings);
    // the standalone build's main.cpp carries them
    if (impl->modelLoaded && changed){
        facade().cook().markGeneratedSourcesDirty();
    }
}

void editor::ProjectSettings::setNavigationSettings(const NavigationProjectSettings& settings){
    const bool changed = settings != impl->navigationSettings;
    impl->navigationSettings = settings;
    impl->navigationSettings.settings.sanitize();
    if (impl->settingsSnapshot) return;
    nav::setSettings(impl->navigationSettings.settings);
    // the standalone build's main.cpp and CMake settings carry them
    if (impl->modelLoaded && changed){
        facade().cook().markGeneratedSourcesDirty();
    }
}

editor::SpriteNormalsWindowSettings& editor::ProjectSettings::getSpriteNormalsSettings(){
    return impl->spriteNormalsSettings;
}

const editor::SpriteNormalsWindowSettings& editor::ProjectSettings::getSpriteNormalsSettings() const{
    return impl->spriteNormalsSettings;
}

bool editor::ProjectSettings::isSimulateTouch() const{
    return impl->simulateTouch;
}

const std::vector<editor::GameResolution>& editor::ProjectSettings::getCustomResolutions() const{
    return impl->customResolutions;
}

void editor::ProjectSettings::setCustomResolutions(const std::vector<GameResolution>& resolutions){
    impl->customResolutions = resolutions;
}

void editor::ProjectSettings::setSimulateTouch(bool simulateTouch){
    this->impl->simulateTouch = simulateTouch;
}

const std::string& editor::ProjectSettings::getInputSchemeOverride() const{
    return impl->inputSchemeOverride;
}

bool editor::ProjectSettings::setInputSchemeOverride(const std::string& scheme){
    InputScheme parsed = InputScheme::KeyboardMouse;
    if (scheme == "auto"){
        impl->inputSchemeOverride = scheme;
    }else if (InputSchemeTracker::parseScheme(scheme, parsed)){
        impl->inputSchemeOverride = parsed == InputScheme::KeyboardMouse ? "keyboard_mouse" : parsed == InputScheme::Gamepad ? "gamepad" : "touch";
    }else{
        return false;
    }
    // during Play at once; in edit mode at the next Play start
    if (facade().isPlaySessionActive())
        applyInputSchemeOverride();
    return true;
}

void editor::ProjectSettings::applyInputSchemeOverride() const{
    InputScheme parsed = InputScheme::KeyboardMouse;
    if (impl->inputSchemeOverride != "auto" && InputSchemeTracker::parseScheme(impl->inputSchemeOverride, parsed))
        InputSchemeTracker::setOverride(parsed);
    else
        InputSchemeTracker::setOverride(std::nullopt);
}

editor::CommandHistory* editor::Project::getProjectCommandHistory(){
    return &impl->projectHistory;
}

uint32_t editor::Project::createNewScene(std::string sceneName, SceneType type, bool mainCamera){
    if (isAnyScenePlaying()){
        Out::warning("Cannot create a new scene while a scene is playing.");
        return NULL_PROJECT_SCENE;
    }

    uint32_t previousSceneId = getSelectedSceneId();

    checkUnsavedAndExecute(previousSceneId, [this, sceneName, type, previousSceneId, mainCamera]() {
        // answered later (the unsaved changes dialog): Play may have started meanwhile
        if (isAnyScenePlaying()) {
            Out::warning("Cannot create a new scene while a scene is playing.");
            return;
        }
        const uint32_t sceneId = impl->createNewSceneInternal(sceneName, type, previousSceneId);
        addNewSceneMainCamera(sceneId, mainCamera);
    });

    return NULL_PROJECT_SCENE; // Scene may be created asynchronously
}

// Unity's new scene draws through its "Main Camera" (a 3D one at Unity's pose and lens, facing the
// origin; a 2D one spanning the canvas in pixels, as the editor's 2D cameras do). A UI scene, or a
// 2D scene Pixel Art Mode gave its camera, needs none.
void editor::Project::addNewSceneMainCamera(uint32_t sceneId, bool wanted){
    SceneProject* sceneProject = getScene(sceneId);
    if (!wanted || !sceneProject || !sceneProject->scene || sceneProject->sceneType == SceneType::SCENE_UI ||
        impl->getSceneCamera(sceneProject) != NULL_ENTITY) {
        return;
    }
    const bool modified = sceneProject->isModified;
    CreateEntityCmd cameraCreator(this, sceneId, "Main Camera", EntityCreationType::CAMERA);
    if (sceneProject->sceneType == SceneType::SCENE_3D) {
        cameraCreator.addProperty<Vector3>(ComponentType::Transform, "position", Vector3(0.0f, 1.0f, -10.0f));
        cameraCreator.addProperty<Quaternion>(ComponentType::Transform, "rotation", Quaternion(Angle::degToDefault(180.0f), Vector3(0.0f, 1.0f, 0.0f)));
        cameraCreator.addProperty<float>(ComponentType::CameraComponent, "yfov", Angle::degToRad(60.0f));
        cameraCreator.addProperty<float>(ComponentType::CameraComponent, "nearClip", 0.3f);
        cameraCreator.addProperty<float>(ComponentType::CameraComponent, "farClip", 1000.0f);
    }
    cameraCreator.execute();
    clearSelectedEntities(sceneId);
    getScene(sceneId)->isModified = modified;
}

uint32_t editor::Project::Impl::createNewSceneInternal(std::string sceneName, SceneType type, uint32_t previousSceneId, uint32_t forcedId){
    uint32_t reusedSceneId = NULL_PROJECT_SCENE;
    if (previousSceneId != NULL_PROJECT_SCENE) {
        SceneProject* previousScene = facade().getScene(previousSceneId);
        if (previousScene && previousScene->transientId) {
            reusedSceneId = previousSceneId;
            facade().closeScene(previousSceneId, true);
        }
    }

    unsigned int nameCount = 2;
    std::string baseName = sceneName;
    bool foundName = true;
    while (foundName){
        foundName = false;
        for (auto& sceneProject : scenes) {
            std::string usedName = sceneProject.name;
            if (usedName == sceneName){
                sceneName = baseName + " " + std::to_string(nameCount);
                nameCount++;
                foundName = true;
            }
        }
    }

    SceneProject data;
    const bool keepsFileId = forcedId != NULL_PROJECT_SCENE && !facade().getScene(forcedId);
    data.id = keepsFileId ? forcedId : (reusedSceneId != NULL_PROJECT_SCENE) ? reusedSceneId : facade().allocateSceneId();
    data.name = sceneName;
    // a file's id has reached disk already
    data.transientId = !keepsFileId;
    data.scene = new Scene();
    data.sceneType = type;
    // the project's New Scenes 2D settings (a project before them: off, as its other scenes)
    if (physics2DNewScenes != Physics2DNewSceneSettings()) {
        ScenePhysics2DSettings world = data.scene->getPhysics2DWorldSettings();
        world.continuousChains = physics2DNewScenes.continuousChains;
        world.continuousPairs = physics2DNewScenes.continuousPairs;
        data.scene->setPhysics2DWorldSettings(world);
    }
    data.sceneRender = createSceneRender(data.sceneType, data.scene);
    data.defaultCamera = createDefaultCamera(data.sceneType, data.scene);
    data.isVisible = true;

    scenes.push_back(data);

    facade().setSelectedSceneId(data.id);

    if (data.sceneType == SceneType::SCENE_3D){
        // Scene-appearance defaults for newly created 3D scenes. Loaded scenes keep
        // the values decoded from disk (see SceneRender3D constructor note).
        data.scene->setLightState(LightState::ON);
        data.scene->setGlobalIllumination(0.2);
        data.scene->setBackgroundColor(Vector4(0.25, 0.45, 0.65, 1.0));

        CreateEntityCmd sunCreator(&facade(), data.id, "Directional Light", EntityCreationType::DIRECTIONAL_LIGHT);
        sunCreator.addProperty<Vector3>(ComponentType::Transform, "position", Vector3(0.0f, 10.0f, 0.0f));
        sunCreator.addProperty<float>(ComponentType::LightComponent, "intensity", 4.0f);
        sunCreator.addProperty<Vector3>(ComponentType::LightComponent, "direction", Vector3(-0.2f, -0.5f, 0.3f));
        sunCreator.addProperty<bool>(ComponentType::LightComponent, "shadows", true);
        sunCreator.addProperty<float>(ComponentType::LightComponent, "range", 100);
        sunCreator.execute();

        CreateEntityCmd skyCreator(&facade(), data.id, "Skybox", EntityCreationType::SKYBOX);
        Texture defaultSky;
        ProjectUtils::setDefaultSkyTexture(defaultSky);
        skyCreator.addProperty<Texture>(ComponentType::SkyboxComponent, "texture", defaultSky);
        skyCreator.execute();

        facade().clearSelectedEntities(data.id);
        facade().getScene(data.id)->isModified = false; // New scene starts as unmodified
    } else if (data.sceneType == SceneType::SCENE_2D) {
        data.scene->setLightState(LightState::OFF);
        data.scene->setBackgroundColor(Vector4(0.231, 0.298, 0.475, 1.0));
        // Pixel Art Mode (S42 R1): a new 2D scene draws through a Pixel Perfect Camera
        if (pixelArtSettings.enabled) {
            pixelart::PixelArtMode::setupNewScene(facade(), data.id);
            facade().clearSelectedEntities(data.id);
            facade().getScene(data.id)->isModified = false;
        }
    } else if (data.sceneType == SceneType::SCENE_UI) {
        data.scene->setLightState(LightState::OFF);
        data.scene->setBackgroundColor(Vector4(0.525, 0.525, 0.525, 1.0));
    }

    editor::getEditorHost().addNewSceneToDock(data.id);

    // Close the previous scene after the new one is created
    if (previousSceneId != NULL_PROJECT_SCENE && previousSceneId != reusedSceneId) {
        facade().closeScene(previousSceneId, true);
    }

    return data.id;
}

editor::SceneProject* editor::Project::Impl::createRuntimeCloneFromSource(const SceneProject* source) {
    if (!source) {
        return nullptr;
    }

    fs::path fullPath = source->filepath;
    if (fullPath.is_relative()) {
        fullPath = facade().getProjectPath() / fullPath;
    }

    YAML::Node sceneNode = DocumentFiles::read(fullPath, DocumentKind::Scene).root;
    return createRuntimeCloneFromNode(source, sceneNode);
}

editor::SceneProject* editor::Project::Impl::createPlayRuntimeClone(const SceneProject* source) {
    if (!source) {
        return nullptr;
    }
    // Decoded under a scene id no project scene has, its prefab instances dropped right after:
    // under the source's id they were that scene's records, left behind by Stop (an open one's
    // instances twice, #1427). The caller gives the copy its runtime id.
    static constexpr uint32_t playCopySceneId = 0xFFFFFF03u;
    SceneProject identity;
    identity.id = playCopySceneId;
    identity.filepath = source->filepath;
    identity.name = source->name;
    std::unique_ptr<SceneProject> copy;
    try {
        if (!source->scene || !source->isModified) {
            copy.reset(createRuntimeCloneFromSource(&identity));
        } else {
            // as a save would write it, through text as withAuthoredScene does
            const YAML::Node sceneNode = YAML::Load(YAML::Dump(Stream::encodeSceneProject(&facade(), source)));
            copy.reset(createRuntimeCloneFromNode(&identity, sceneNode));
        }
    } catch (...) {
        facade().prefabs().cleanupPrefabsForScene(playCopySceneId);
        throw;
    }
    facade().prefabs().cleanupPrefabsForScene(playCopySceneId);
    if (copy) {
        copy->id = source->id;
    }
    return copy.release();
}

editor::SceneProject* editor::Project::loadSceneProbe(uint32_t sceneId) {
    SceneProject* source = getScene(sceneId);
    if (!source || source->scene || source->filepath.empty()) {
        return nullptr;
    }
    try {
        return impl->createRuntimeCloneFromSource(source);
    } catch (const std::exception& e) {
        Out::warning("Scene '%s' could not be read: %s", source->name.c_str(), e.what());
        // what the decode built before it threw (releaseSceneProbe's cleanup, with no probe to release)
        prefabs().cleanupPrefabsForScene(sceneId);
        return nullptr;
    }
}

editor::SceneProject* editor::Project::loadSceneFileProbe(const fs::path& file) {
    SceneProject source;
    source.filepath = file;
    source.name = file.stem().string();
    source.id = allocateSceneId();
    if (source.id == NULL_PROJECT_SCENE) {
        return nullptr;
    }
    try {
        return impl->createRuntimeCloneFromSource(&source);
    } catch (const std::exception& e) {
        Out::warning("Scene file '%s' could not be read: %s", file.generic_string().c_str(), e.what());
        prefabs().cleanupPrefabsForScene(source.id);
        return nullptr;
    }
}

void editor::Project::releaseSceneProbe(SceneProject* probe) {
    if (!probe) {
        return;
    }
    const uint32_t sceneId = probe->id;
    deleteSceneProject(probe);
    delete probe;
    // forget the prefab instances the probe registered
    prefabs().cleanupPrefabsForScene(sceneId);
}

editor::SceneProject* editor::Project::Impl::createRuntimeCloneFromNode(const SceneProject* source, const YAML::Node& sceneNode, bool playSnapshot) {
    if (!source) {
        return nullptr;
    }
    std::unique_ptr<SceneProject> runtime(startRuntimeClone(source, sceneNode));
    try {
        Stream::decodeSceneProjectEntities(playSnapshot ? nullptr : &facade(), runtime.get(), sceneNode);
        finishRuntimeClone(runtime.get());
    } catch (...) {
        // the SceneProject does not own its Scene: what the decode made goes with it (its prefab
        // instance records stay the caller's, as on a release)
        facade().deleteSceneProject(runtime.get());
        throw;
    }
    return runtime.release();
}

editor::SceneProject* editor::Project::Impl::startRuntimeClone(const SceneProject* source, const YAML::Node& sceneNode) {
    std::unique_ptr<SceneProject> runtime(new SceneProject());
    runtime->opened = false;
    runtime->isModified = false;
    runtime->isVisible = false;
    runtime->needUpdateRender = false;
    runtime->filepath = source->filepath;

    try {
        Stream::decodeSceneProject(runtime.get(), sceneNode, true);
        // the file's id differs if loading replaced a duplicate
        runtime->id = source->id;
        runtime->defaultCamera = createDefaultCamera(runtime->sceneType, runtime->scene);
    } catch (...) {
        // the SceneProject does not own its Scene: what the decode made goes with it
        runtime->id = source->id;
        facade().deleteSceneProject(runtime.get());
        throw;
    }
    return runtime.release();
}

void editor::Project::Impl::finishRuntimeClone(SceneProject* runtime) {
    // clip references written before a rename point at the file by GUID (the database is only
    // read). On the main thread: the decode before builds the prefab instances in the project's
    // prefab registry (importPrefab)
    facade().resolveRegistryClipRefs(runtime->scene, false);
    pauseEngineScene(runtime->scene, true);
}

void editor::ProjectScripts::updateSceneCppScripts(SceneProject* sceneProject) {
    if (!sceneProject || !sceneProject->scene) {
        return;
    }

    sceneProject->cppScripts.clear();

    std::unordered_set<std::string> uniqueScripts;
    auto scriptsArray = sceneProject->scene->getComponentArray<ScriptComponent>();

    for (int i = 0; i < scriptsArray->size(); i++) {
        const ScriptComponent& scriptComponent = scriptsArray->getComponentFromIndex(i);

        // disabled scripts too: they exist at runtime and can be enabled (Unity)
        for (const auto& scriptEntry : scriptComponent.scripts) {
            if (scriptEntry.type == ScriptType::LUA)
                continue;
            if (scriptEntry.path.empty())
                continue;

            fs::path fullPath = scriptEntry.path;
            if (fullPath.is_relative()) {
                fullPath = facade().getProjectPath() / fullPath;
            }

            if (!std::filesystem::exists(fullPath)) {
                Out::error("Script file not found: %s", fullPath.string().c_str());
                continue;
            }

            std::string key = fullPath.lexically_normal().generic_string();
            if (!uniqueScripts.insert(key).second) {
                continue;
            }

            SceneScriptSource sceneScript;
            sceneScript.path = scriptEntry.path;
            sceneScript.headerPath = scriptEntry.headerPath;
            sceneScript.className = scriptEntry.className;
            sceneScript.properties = toScriptPropertyInfos(scriptEntry.properties);
            sceneProject->cppScripts.push_back(std::move(sceneScript));
        }
    }
}

void editor::ProjectShaders::collectSceneShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& keys, bool includeRuntimeEntities) const {
    if (!sceneProject || !sceneProject->scene) {
        return;
    }

    Scene* scene = sceneProject->scene;
    const bool hasReflectionProbes = scene->getComponentArray<ReflectionProbeComponent>()->size() > 0;

    // resolve the effective custom shader (component > scene default > built-in) from the
    // strings rather than the cached customShaderId, which lags a reload frame after a
    // scene-default change and is zeroed by the build-fail fallback
    auto effectiveShaderId = [&](const std::string& customShader, ShaderType type, const std::vector<std::string>& features,
                                 MaterialBlendMode blendMode) -> uint16_t {
        return ShaderPool::registerCustomShader(RenderSystem::getComponentShaderReference(
            customShader.empty() ? scene->getDefaultCustomShader(type) : customShader, features, blendMode));
    };

    // The colour variant of a submesh with the scene's reflection probes: the selection
    // RenderSystem::loadMesh makes (getSubmeshShaderInputs, getSubmeshShaderVariant), in the
    // render system's environment with the probes in it and its lights as its next update
    // counts them (RenderSystem::checkLightsAndShadow: a light added with the probe), from the
    // submesh's attributes of its last load
    MeshShaderEnvironment probeEnvironment;
    if (hasReflectionProbes) {
        if (std::shared_ptr<RenderSystem> renderSystem = scene->getSystem<RenderSystem>())
            probeEnvironment = renderSystem->getMeshShaderEnvironment();
        probeEnvironment.reflectionProbes = true;
        auto lights = scene->getComponentArray<LightComponent>();
        const LightState lightState = scene->getLightState();
        if (lightState == LightState::ON || (lightState == LightState::AUTO && lights->size() > 0))
            probeEnvironment.lights = true;
        probeEnvironment.lightsWithoutLight = probeEnvironment.lights && lights->size() == 0;
        for (size_t i = 0; i < lights->size(); ++i) {
            if (lights->getComponentFromIndex(i).shadows)
                probeEnvironment.shadows = true;
        }
    }
    auto probeMeshProperties = [&](Entity entity, const MeshComponent& mesh, const Submesh& submesh,
                                   const std::string& sceneMeshShader) -> uint64_t {
        const TerrainComponent* terrain = scene->findComponent<TerrainComponent>(entity);
        const InstancedMeshComponent* instmesh = scene->findComponent<InstancedMeshComponent>(entity);
        const bool mirror = scene->findComponent<MirrorComponent>(entity) != nullptr;
        const SubmeshShaderInputs inputs = RenderSystem::getSubmeshShaderInputs(mesh, submesh, terrain, instmesh, mirror, sceneMeshShader);
        return RenderSystem::getSubmeshShaderVariant(probeEnvironment, inputs).properties;
    };

    // the runtime falls back to the built-in variant when a custom shader fails to build,
    // so always collect the customId-0 key alongside a custom one
    auto insertKeys = [&](ShaderType type, uint64_t properties, uint16_t customShaderId) {
        keys.insert(ShaderPool::getShaderKey(type, properties, customShaderId));
        if (customShaderId != 0) {
            keys.insert(ShaderPool::getShaderKey(type, properties, 0));
        }
    };

    // Foliage entities are created at runtime and kept out of sceneProject->entities, so the
    // authored list alone would export the field without its instanced variant.
    std::vector<Entity> shaderEntities = sceneProject->entities;
    auto meshSystem = scene->getSystem<MeshSystem>();
    auto terrains = scene->getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < terrains->size(); ++i) {
        const std::vector<Entity> foliage = meshSystem->getFoliageEntities(terrains->getEntity(i));
        shaderEntities.insert(shaderEntities.end(), foliage.begin(), foliage.end());
    }
    // so are the chunks a spline generates (their materials are their GameObject's Mesh's)
    if (std::shared_ptr<SplineSystem> splines = scene->findSystem<SplineSystem>()) {
        auto splineArray = scene->getComponentArray<SplineComponent>();
        for (size_t i = 0; i < splineArray->size(); ++i) {
            const std::vector<Entity> chunks = splines->getGeneratedEntities(splineArray->getEntity(i));
            shaderEntities.insert(shaderEntities.end(), chunks.begin(), chunks.end());
        }
    }
    // and so are what scripts and prefab spawns make during Play; the Scene view's icons and
    // gizmos are system entities, below the first user entity
    if (includeRuntimeEntities) {
        const std::unordered_set<Entity> listed(shaderEntities.begin(), shaderEntities.end());
        for (Entity entity : scene->getEntityList()) {
            if (entity >= EntityManager::firstUserEntity() && !listed.count(entity)) shaderEntities.push_back(entity);
        }
    }

    for (Entity entity : shaderEntities) {
        Signature signature = scene->getSignature(entity);

        if (signature.test(scene->getComponentId<MeshComponent>())) {
            const MeshComponent& mesh = scene->getComponent<MeshComponent>(entity);
            if (mesh.loaded) {
                const std::string& sceneMeshShader = scene->getDefaultCustomShader(ShaderType::MESH);
                for (unsigned int s = 0; s < mesh.numSubmeshes; ++s) {
                    // each submesh's shader (its material's, the mesh's, the scene's) and features,
                    // with the built-in Lit's defines its variant was loaded with
                    uint16_t customShaderId = ShaderPool::registerCustomShader(
                        RenderSystem::getSubmeshShaderReference(mesh, mesh.submeshes[s], sceneMeshShader,
                                                                MaterialPbr::getDefinesFromBits(mesh.submeshes[s].litDefineBits)));
                    uint16_t customDepthShaderId = ShaderPool::registerCustomShader(
                        RenderSystem::getSubmeshDepthShaderReference(mesh, mesh.submeshes[s], sceneMeshShader));
                    uint64_t meshProperties = mesh.submeshes[s].shaderProperties;
                    // Saving/exporting can happen before RenderSystem has reloaded
                    // meshes after a probe was added. Derive the variant the reload will
                    // pick (the stored one may still be unlit) with the same selection as
                    // RenderSystem::loadMesh (IBL, normals, the normal map and tangents, SSAO,
                    // the UV sets and Stochastic Tiling of maps only a lit variant samples), so
                    // the exported shader set is still complete.
                    if (hasReflectionProbes && mesh.receiveLights && mesh.receiveIBL) {
                        meshProperties = probeMeshProperties(entity, mesh, mesh.submeshes[s], sceneMeshShader);
                    }
                    insertKeys(ShaderType::MESH, meshProperties, customShaderId);
                    // the depth program a pass loaded it with (shadows, SSAO, a depth fork): what a closed
                    // scene's list derives for the same passes (ShaderVariantCollector); none without one
                    if (mesh.submeshes[s].depthShader) {
                        insertKeys(ShaderType::DEPTH, mesh.submeshes[s].depthShaderProperties, customDepthShaderId);
                    }
                    if (mesh.submeshes[s].gbufferShader) {
                        keys.insert(ShaderPool::getShaderKey(ShaderType::GBUFFER, mesh.submeshes[s].gbufferShaderProperties));
                    }
                    // and the instanced ones Play drew batches with. Every mesh that can batch loads them:
                    // one that drew nothing ships alone (collectPlayedShaderKeys)
                    if (includeRuntimeEntities && mesh.submeshes[s].batch) {
                        const SubmeshBatchVariants& batch = *mesh.submeshes[s].batch;
                        if (batch.render.hasDrawnBatch()) {
                            keys.insert(ShaderPool::getShaderKey(ShaderType::MESH, batch.shaderProperties, batch.shaderId));
                        }
                        if (batch.depthRender.hasDrawnBatch()) {
                            keys.insert(ShaderPool::getShaderKey(ShaderType::DEPTH, batch.depthShaderProperties, batch.depthShaderId));
                        }
                    }
                    // the extra pass as loaded: its variant and the reference it was loaded with (the
                    // build-fail state does not matter; the material may name another pass by now
                    // if the mesh has not reloaded yet)
                    if (mesh.submeshes[s].extraPass && mesh.submeshes[s].extraPass->customShaderId != 0 &&
                            RenderSystem::hasExtraPass(mesh.submeshes[s], false)) {
                        keys.insert(ShaderPool::getShaderKey(ShaderType::MESH, mesh.submeshes[s].extraPass->shaderProperties,
                            mesh.submeshes[s].extraPass->customShaderId));
                    }
                }
            }
        }

        if (signature.test(scene->getComponentId<UIComponent>())) {
            const UIComponent& ui = scene->getComponent<UIComponent>(entity);
            if (ui.loaded) {
                insertKeys(ShaderType::UI, ui.shaderProperties, effectiveShaderId(ui.customShader, ShaderType::UI, ui.shaderFeatures, ui.blendMode));
            }
        }

        if (signature.test(scene->getComponentId<PointsComponent>())) {
            const PointsComponent& pts = scene->getComponent<PointsComponent>(entity);
            if (pts.loaded) {
                insertKeys(ShaderType::POINTS, pts.shaderProperties, effectiveShaderId(pts.customShader, ShaderType::POINTS, pts.shaderFeatures, pts.blendMode));
            }
        }

        if (signature.test(scene->getComponentId<LineRendererComponent>())) {
            const LineRendererComponent& ln = scene->getComponent<LineRendererComponent>(entity);
            if (ln.loaded) {
                insertKeys(ShaderType::LINES, ln.shaderProperties, effectiveShaderId(ln.customShader, ShaderType::LINES, ln.shaderFeatures, ln.blendMode));
            }
        }

        if (signature.test(scene->getComponentId<TrailRendererComponent>())) {
            const TrailRendererComponent& trail = scene->getComponent<TrailRendererComponent>(entity);
            if (trail.loaded) {
                insertKeys(ShaderType::LINES, trail.shaderProperties, effectiveShaderId(trail.customShader, ShaderType::LINES, trail.shaderFeatures, trail.blendMode));
            }
        }

        if (signature.test(scene->getComponentId<SkyboxComponent>())) {
            const SkyboxComponent& sky = scene->getComponent<SkyboxComponent>(entity);
            if (sky.loaded) {
                insertKeys(ShaderType::SKYBOX, 0, effectiveShaderId(sky.customShader, ShaderType::SKYBOX, sky.shaderFeatures, MaterialBlendMode::AUTO));
            }
        }
    }

    ShaderVariantCollector::addSSAOKeys(*scene, keys);

    if (scene->isSSREnabled()) {
        keys.insert(ShaderPool::getShaderKey(ShaderType::SSR, 0));
        keys.insert(ShaderPool::getShaderKey(ShaderType::SSR_BLUR, 0));
        keys.insert(ShaderPool::getShaderKey(ShaderType::COMPOSITE, 0));
    }

    // a reflection probe's runtime capture is prefiltered into roughness mips
    if (hasReflectionProbes) {
        keys.insert(ShaderPool::getShaderKey(ShaderType::PROBE_FILTER, 0));
    }

    // disabled passes ship too: the generated scene carries the whole chain
    for (const PostProcessPass& pass : scene->getPostProcessPasses()) {
        insertKeys(ShaderType::POSTPROCESS, 0, ShaderPool::registerCustomShader(pass.shader));
    }

    // fixed resolution upscales with it and a scene stack is presented with it
    keys.insert(ShaderPool::getShaderKey(ShaderType::BLIT, 0));

    // the atmosphere's passes: the scene's first Fog and Volumetric Clouds (RenderSystem's)
    {
        const FogComponent* fog = scene->findComponentFromIndex<FogComponent>(0);
        const bool heightFog = fog && fog->type == FogType::HEIGHT;
        const bool clouds = scene->getComponentArray<VolumetricCloudsComponent>()->size() > 0;
        for (ShaderType type : AtmosphereRenderer::passShaderTypes(heightFog, heightFog && fog->volumetric, clouds))
            keys.insert(ShaderPool::getShaderKey(type, 0));
    }

    // HTML UI documents draw geometry, gradients and layer/filter passes (RmlRenderer)
    if (scene->isComponentRegistered<UIDocumentComponent>() && scene->getComponentArray<UIDocumentComponent>()->size() > 0) {
        for (const auto& variant : ShaderPool::getHtmlUIVariants())
            insertKeys(variant.first, variant.second, 0);
    }
    // Canvas Groups composite their FLATTEN layers with the HTML UI passthrough
    if (scene->isComponentRegistered<CanvasGroupComponent>() && scene->getComponentArray<CanvasGroupComponent>()->size() > 0) {
        insertKeys(ShaderType::HTMLUI_POST, ShaderPool::getHtmlUIPostProperties(HtmlUIPostVariant::PASSTHROUGH), 0);
    }
    // Video Players convert their frames (HTMLUI_POST Yuv) and blit camera planes (Passthrough)
    if (scene->isComponentRegistered<VideoPlayerComponent>() && scene->getComponentArray<VideoPlayerComponent>()->size() > 0) {
        for (const auto& variant : ShaderPool::getVideoPlayerVariants())
            insertKeys(variant.first, variant.second, 0);
    }

    // a light casting 3D shadows copies the static shadow cache back and clears slots with the
    // shadow cache's program (RenderSystem::renderShadowMaps)
    {
        auto lights = scene->getComponentArray<LightComponent>();
        for (int i = 0; i < (int)lights->size(); i++) {
            if (lights->getComponentFromIndex(i).shadows) {
                keys.insert(ShaderPool::getShaderKey(ShaderType::SHADOW_CACHE, 0));
                break;
            }
        }
    }

    // 2D lights with shadows render occluder segments through the shadow2d
    // pass. The runtime additionally gates on an enabled ShadowCaster2D existing
    // (RenderSystem::loadLights2D), but scripts can spawn occluders at runtime,
    // so a shadow-casting light alone is enough to require the shader.
    {
        auto lights2d = scene->getComponentArray<Light2DComponent>();
        for (int i = 0; i < (int)lights2d->size(); i++) {
            if (lights2d->getComponentFromIndex(i).shadows) {
                keys.insert(ShaderPool::getShaderKey(ShaderType::SHADOW2D, 0));
                break;
            }
        }
    }
}

void editor::ProjectShaders::collectSavedShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& keys, const Project::ShaderKeyPrefabs* prefabs) const {
    // What the content needs (derived from it without drawing: ShaderVariantCollector) and the
    // keys the scene had: its file's (an older editor's Stop added what Play loaded; Play's keys go
    // to the warm-up list now, S98 REQ-27). Never the variants its objects were loaded with in the
    // editor: those depend on what has drawn and when (a depth variant only while shadows or SSAO
    // ran), so the same scene would save a different list. An export adds them where they are
    // loaded (Exporter::resolveShaderKeys, collectSceneShaderKeys).
    if (prefabs) {
        collectRequiredShaderKeys(sceneProject, keys, *prefabs);
    } else {
        collectRequiredShaderKeys(sceneProject, keys);
    }
    if (sceneProject)
        keys.insert(sceneProject->shaderKeys.begin(), sceneProject->shaderKeys.end());
}

// The build's prefabs as the shader keys read them: the same for every scene (collectAllPrefabs
// reads every scene's list), so a pass over many scenes gathers them once
struct editor::Project::ShaderKeyPrefabs {
    const Project* project = nullptr;
    std::vector<ShaderVariantContent> prefabContents;
    ScriptedSSAO scriptedSSAO;
    // the tiers their Terrains' own Quality asks for (ProjectCook::getTerrainTiersOf)
    uint32_t terrainTiers = 0;
    std::vector<std::unique_ptr<EntityRegistry>> fileRegistries;
    std::vector<std::shared_ptr<Scene>> previewScenes;
    std::set<fs::path> loadedBefore;
    // the cached files read (kept alive while their registries are read)
    std::vector<std::shared_ptr<Impl::ShaderKeyPrefabFile>> files;

    ShaderKeyPrefabs() = default;
    ShaderKeyPrefabs(const ShaderKeyPrefabs&) = delete;
    ShaderKeyPrefabs& operator=(const ShaderKeyPrefabs&) = delete;
    ~ShaderKeyPrefabs() {
        // what the gathering loaded goes (before the registries and previews it read)
        if (project) const_cast<Project*>(project)->impl->forgetPrefabsLoadedSince(loadedBefore);
    }
};

uint64_t editor::Project::Impl::materialFilesKey() const {
    // (main thread, usesProjectFileList) the serials of every .material file: one changes, the key does
    uint64_t key = 1469598103934665603ull;
    for (const fs::path& file : findProjectFiles([](const std::string& path) { return Util::isMaterialFile(path); })) {
        key = (key ^ projectFileList->serialOf(FileUtils::pathToGenericUtf8(file))) * 1099511628211ull;
        for (const char c : FileUtils::pathToGenericUtf8(file)) key = (key ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    }
    return key;
}

std::unique_ptr<editor::Project::ShaderKeyPrefabs, void (*)(editor::Project::ShaderKeyPrefabs*)> editor::ProjectShaders::gatherShaderKeyPrefabs() const {
    std::unique_ptr<Project::ShaderKeyPrefabs, void (*)(Project::ShaderKeyPrefabs*)> gathered(new Project::ShaderKeyPrefabs(), [](Project::ShaderKeyPrefabs* p) { delete p; });
    gathered->project = &facade();
    std::vector<ShaderVariantContent>& prefabContents = gathered->prefabContents;
    std::vector<std::unique_ptr<EntityRegistry>>& fileRegistries = gathered->fileRegistries;
    std::vector<std::shared_ptr<Scene>>& previewScenes = gathered->previewScenes;
    std::set<fs::path>& loadedBefore = gathered->loadedBefore;
    // The prefabs the build registers (Generator, registerPrefabManager): a script can spawn
    // any of them into this scene. One not loaded here is read from its file.
    for (const auto& [path, asset] : impl->prefabAssets) {
        loadedBefore.insert(path);
    }
    const bool cacheFiles = impl->usesProjectFileList();
    // Like prefabs, a script can affect every scene. Check its Lua properties and C++
    // setters together once per pass over the project, even when no scene starts with AO.
    auto scanSSAO = [&](const std::string& code) {
        if (code.find("ssao") == std::string::npos && code.find("setSSAO") == std::string::npos) return;
        auto names = [&](const char* property, const char* setter) {
            return code.find(property) != std::string::npos || code.find(setter) != std::string::npos;
        };
        ScriptedSSAO& switches = gathered->scriptedSSAO;
        switches.enabled = switches.enabled || names("ssaoEnabled", "setSSAOEnabled");
        switches.method = switches.method || names("ssaoMethod", "setSSAOMethod");
        switches.quality = switches.quality || names("ssaoQuality", "setSSAOQuality");
        switches.bentNormals = switches.bentNormals || names("ssaoBentNormals", "setSSAOBentNormals");
        switches.depthPyramid = switches.depthPyramid || names("ssaoDepthPyramid", "setSSAODepthPyramid");
        switches.temporal = switches.temporal || names("ssaoTemporal", "setSSAOTemporal");
    };
    if (cacheFiles) {
        for (const auto& entry : impl->projectScriptTexts()) scanSSAO(entry.second.second);
    } else {
        for (const std::string& code : impl->readProjectScripts()) scanSSAO(code);
    }
    // Inline scripts and UI event handlers have the same Scene API as a .lua file.
    auto scanFile = [&](const fs::path& file) {
        std::string code;
        if (ProjectChecks::readFile(file, code)) scanSSAO(code);
    };
    for (const fs::path& path : impl->findProjectFiles(ModuleUsageDetector::isScriptDocument))
        scanFile(impl->projectPath / path);
    // Lua can also ship from the external roots tracked by shaderListContext.
    for (const fs::path& root : {facade().getAssetsPath(), facade().getLuaPath()}) {
        if (impl->projectPath.empty() || !spelledBelowRoot(root, impl->projectPath).empty()) continue;
        for (const fs::path& script : ProjectChecks::findProjectFiles(root, {".lua", ".html", ".htm", ".rml", ".xhtml"}))
            scanFile(script);
    }
    // a file read before, unchanged with every .material file, is not read again (the file list's
    // serials say so: main thread, with the watcher's journal)
    const uint64_t materials = cacheFiles ? impl->materialFilesKey() : 0;
    // (another thread, an export's, makes its own and leaves the kept ones alone)
    const uint64_t previewInputs = cacheFiles ? impl->shaderKeyPreviewInputs() : 0;
    if (cacheFiles && (previewInputs == 0 || !impl->shaderKeyPreviewsCurrent(previewInputs))) {
        impl->shaderKeyPreviews = Project::Impl::ShaderKeyPreviews();
    }
    // this build's, all the next gathering finds: the preview of a prefab that left the build goes
    std::map<fs::path, std::shared_ptr<Scene>> previewsOfTheBuild;
    for (const PrefabSceneInfo& info : impl->collectAllPrefabs()) {
        ShaderVariantContent content;
        const Prefab* loadedPrefab = facade().prefabs().getPrefab(info.prefabPath);
        Prefab fromFile;
        if (!loadedPrefab || !loadedPrefab->registry) {
            const std::string key = FileUtils::pathToGenericUtf8(info.prefabPath);
            const uint64_t serial = cacheFiles ? impl->projectFileList->serialOf(key) : 0;
            const auto cached = serial != 0 ? impl->shaderKeyPrefabFiles.find(key) : impl->shaderKeyPrefabFiles.end();
            if (cached != impl->shaderKeyPrefabFiles.end() && cached->second->serial == serial && cached->second->materials == materials) {
                gathered->files.push_back(cached->second);
                loadedPrefab = &cached->second->prefab;
            } else {
                try {
                    fromFile.loadRegistry(DocumentFiles::read(facade().getProjectPath() / info.prefabPath, DocumentKind::Prefab).root);
                    // the variants its linked .material files make, as the build reads it (S98 REQ-29)
                    if (fromFile.followMaterialFiles) facade().models().applyLinkedMaterialFiles(fromFile.registry.get());
                } catch (const std::exception& e) {
                    Out::error("Failed to read prefab %s for its shaders: %s", info.prefabPath.string().c_str(), e.what());
                    continue;
                }
                loadedPrefab = nullptr;
                if (serial != 0) {
                    auto file = std::make_shared<Project::Impl::ShaderKeyPrefabFile>(Project::Impl::ShaderKeyPrefabFile{serial, materials, std::move(fromFile)});
                    impl->shaderKeyPrefabFiles[key] = file;
                    gathered->files.push_back(file);
                    loadedPrefab = &file->prefab;
                }
            }
        }
        // A Prefab Variant, or a prefab holding instances of others: most of what an instance
        // draws is in the other prefabs and in what each level overrides of them, so its
        // content is an instance of it as the editor makes it (PREFABS.md 17, 18), loaded or not:
        // the list is the same whichever scenes are open
        const Prefab& prefab = loadedPrefab ? *loadedPrefab : fromFile;
        bool layered = false;
        for (Entity entity : prefab.registryEntities) {
            if (prefab.isInstanceRoot(entity)) {
                layered = true;
                break;
            }
        }
        if (layered) {
            std::shared_ptr<Scene> previewScene;
            if (previewInputs != 0) {
                const auto kept = impl->shaderKeyPreviews.scenes.find(info.prefabPath);
                if (kept != impl->shaderKeyPreviews.scenes.end()) previewScene = kept->second;
            }
            if (!previewScene) {
                previewScene = std::make_shared<Scene>();
                if (const_cast<Project*>(&facade())->prefabs().instantiatePrefabPreview(previewScene.get(), info.prefabPath) == NULL_ENTITY) {
                    previewScene.reset();
                }
            }
            if (previewScene) {
                if (previewInputs != 0) previewsOfTheBuild[info.prefabPath] = previewScene;
                content.registry = previewScene.get();
                content.entities = previewScene->getEntityList();
                previewScenes.push_back(std::move(previewScene));
                prefabContents.push_back(std::move(content));
                continue;
            }
        }
        if (loadedPrefab) {
            content.registry = loadedPrefab->registry.get();
            content.entities = loadedPrefab->registryEntities;
        } else {
            content.entities = fromFile.registryEntities;
            content.registry = fromFile.registry.get();
            fileRegistries.push_back(std::move(fromFile.registry));
        }
        prefabContents.push_back(std::move(content));
    }
    if (previewInputs != 0) {
        impl->shaderKeyPreviews.inputs = previewInputs;
        impl->shaderKeyPreviews.scenes = std::move(previewsOfTheBuild);
        // every level they were made from is loaded now
        for (const auto& [path, prefab] : impl->prefabAssets) {
            if (impl->projectFileList->serialOf(FileUtils::pathToGenericUtf8(path)) == 0) {
                // its file is not in the list (below a nested project): nothing would tell of its change
                impl->shaderKeyPreviews = Project::Impl::ShaderKeyPreviews();
                break;
            }
            Project::Impl::ShaderKeyPreviews::LoadedPrefab stamp = Project::Impl::stampShaderKeyPrefab(prefab);
            stamp.before = loadedBefore.count(path) != 0;
            impl->shaderKeyPreviews.prefabs.emplace(path, std::move(stamp));
        }
    }
    for (const ShaderVariantContent& content : prefabContents) {
        if (content.registry) gathered->terrainTiers |= ProjectCook::getTerrainTiersOf(*content.registry);
    }
    return gathered;
}

uint32_t editor::ProjectShaders::prefabTerrainTiers() const {
    return gatherShaderKeyPrefabs()->terrainTiers;
}

uint64_t editor::Project::Impl::shaderKeyPreviewInputs() const {
    // What a save itself writes is left out: a preview reads no scene's file and the settings as they
    // are in memory (in the key), and takes of the asset database which file a GUID names. No C++
    // source either, as cookInputs
    return projectInputs([](const std::string& file) { return Util::isSceneFile(file) || file == "project.yaml" || Util::isSourceFile(file); },
                         assetDatabase.getPlacesVersion());
}

editor::Project::Impl::ShaderKeyPreviews::LoadedPrefab editor::Project::Impl::stampShaderKeyPrefab(const Prefab& prefab) {
    ShaderKeyPreviews::LoadedPrefab stamp;
    stamp.sha1 = prefab.diskSha1;
    if (prefab.isModified.setCount() != 0 || prefab.contentVersion > 1) {
        stamp.changedLoad = prefab.loadId;
        stamp.modifiedSets = prefab.isModified.setCount();
        stamp.contentVersion = prefab.contentVersion;
    }
    return stamp;
}

bool editor::Project::Impl::shaderKeyPreviewsCurrent(uint64_t inputs) const {
    if (shaderKeyPreviews.inputs != inputs) {
        return false;
    }
    // The prefabs in memory, by what each held: a file the editor reads again some frames after it
    // changed, an unsaved edit, its undo, a reload that discards it
    for (const auto& [path, then] : shaderKeyPreviews.prefabs) {
        const Prefab* prefab = facade().prefabs().getPrefab(path);
        if (!prefab) {
            // unloaded since: its file is read now, which may not be what was in memory
            if (then.before) return false;
            continue;
        }
        const ShaderKeyPreviews::LoadedPrefab now = stampShaderKeyPrefab(*prefab);
        if (now.sha1 != then.sha1 || now.changedLoad != then.changedLoad || now.modifiedSets != then.modifiedSets ||
            now.contentVersion != then.contentVersion) {
            return false;
        }
    }
    return true;
}

void editor::ProjectShaders::collectRequiredShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& keys) const {
    if (!sceneProject || !sceneProject->scene) {
        return;
    }
    collectRequiredShaderKeys(sceneProject, keys, *gatherShaderKeyPrefabs());
}

void editor::ProjectShaders::collectContentShaderKeys(Scene* scene, const std::vector<Entity>& entities, const Project::ShaderKeyPrefabs& prefabs,
                                                     std::set<ShaderKey>& keys) const {
    ShaderVariantContent sceneContent;
    sceneContent.registry = scene;
    sceneContent.entities = entities;
    const bool scriptsPost = scriptsSetPostProcessing();
    ShaderVariantCollector::collectScene(scene, sceneContent, prefabs.prefabContents, keys, facade().getProjectPath(), scriptsSetLightCapacity(),
                                         scriptsPost, scriptsPost ? scriptsPostProcessingFields() : std::vector<std::string>(),
                                         scriptsSetShadowQuality(), scriptsMention("litQuality"), facade().settings().getMobilePbrTier(),
                                         facade().cook().getShippedTerrainTiers() | prefabs.terrainTiers,
                                         scriptsSetLight2D(), scriptsMention("Outline"), prefabs.scriptedSSAO);
}

void editor::ProjectShaders::collectPlayedShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& keys, const Project::ShaderKeyPrefabs& prefabs) const {
    if (!sceneProject || !sceneProject->scene) {
        return;
    }
    Scene* scene = sceneProject->scene;
    // what terrains and splines generate follows from their components, as in a scene at edit time
    std::unordered_set<Entity> listed(sceneProject->entities.begin(), sceneProject->entities.end());
    auto meshSystem = scene->getSystem<MeshSystem>();
    auto terrains = scene->getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < terrains->size(); ++i) {
        const std::vector<Entity> foliage = meshSystem->getFoliageEntities(terrains->getEntity(i));
        listed.insert(foliage.begin(), foliage.end());
    }
    if (std::shared_ptr<SplineSystem> splines = scene->findSystem<SplineSystem>()) {
        auto splineArray = scene->getComponentArray<SplineComponent>();
        for (size_t i = 0; i < splineArray->size(); ++i) {
            const std::vector<Entity> chunks = splines->getGeneratedEntities(splineArray->getEntity(i));
            listed.insert(chunks.begin(), chunks.end());
        }
    }
    std::vector<Entity> entities;
    for (Entity entity : sceneProject->entities) {
        // (one a script destroyed is listed until Stop puts it back)
        if (scene->isEntityCreated(entity)) entities.push_back(entity);
    }
    for (Entity entity : scene->getEntityList()) {
        if (entity >= EntityManager::firstUserEntity() && !listed.count(entity)) entities.push_back(entity);
    }
    // with the prefabs: the light of one a script spawns for a moment (a muzzle flash) lights these too
    collectContentShaderKeys(scene, entities, prefabs, keys);
}

void editor::ProjectShaders::collectRequiredShaderKeys(const SceneProject* sceneProject, std::set<ShaderKey>& keys, const Project::ShaderKeyPrefabs& prefabs) const {
    if (!sceneProject || !sceneProject->scene) {
        return;
    }

    collectContentShaderKeys(sceneProject->scene, sceneProject->entities, prefabs, keys);
    // a fluid a script makes (FluidSimulation in Lua or C++) needs its programs too
    if (scriptsMention("FluidSimulation"))
        ShaderVariantCollector::addFluidKeys(keys);
    // S48's screen transition: a script playing one (Transition in Lua or ScreenTransition in C++)
    if (scriptsMention("Transition"))
        keys.insert(ShaderPool::getShaderKey(ShaderType::TRANSITION, 0));
    // the Visual Effects' variants (VFX R56): every .vfx of the project, which a scene or a script
    // may play; none in a project without one (R57)
    const std::vector<fs::path> effects = impl->findProjectFiles([](const std::string& path) { return fs::path(path).extension() == ".vfx"; });
    if (!effects.empty()) {
        // (with what the scene's Post-processing Volumes turn on, as the renderer's pass set)
        const PostProcessingSettings settings = PostProcessingScene::passSettings(sceneProject->scene);
        const bool scriptsPost = scriptsSetPostProcessing();
        for (const fs::path& effect : effects) {
            std::ifstream file(facade().getProjectPath() / effect, std::ios::binary);
            if (!file) {
                continue;
            }
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            vfx::VfxDocument document;
            std::vector<vfx::Issue> issues;
            if (!vfx::VfxCodec::read(text, document, issues)) {
                continue;
            }
            // a current bake ships with the effect (R105): Render Mode Baked or Auto may draw its quad (R37)
            const bool currentBake = vfxedit::vfxBakeStatusOnDisk(const_cast<Project*>(&facade()), document, FileUtils::pathToGenericUtf8(effect)) ==
                                     vfxedit::VfxBakeStatus::Current;
            ShaderVariantCollector::addVfxKeys(document, currentBake, settings, scriptsPost, keys);
        }
    }
}

bool editor::ProjectShaders::scriptsMention(const char* text) const {
    if (!impl->usesProjectFileList()) {
        for (const std::string& content : impl->readProjectScripts()) {
            if (content.find(text) != std::string::npos) return true;
        }
        return false;
    }
    const std::map<std::string, std::pair<uint64_t, std::string>>& texts = impl->projectScriptTexts();
    // the same scripts, the same answer (the shader keys ask a dozen of them per scene)
    if (const auto known = impl->scriptTexts.mentions.find(text); known != impl->scriptTexts.mentions.end()) {
        return known->second;
    }
    bool found = false;
    for (const auto& entry : texts) {
        if (entry.second.second.find(text) != std::string::npos) {
            found = true;
            break;
        }
    }
    impl->scriptTexts.mentions.emplace(text, found);
    return found;
}

bool editor::ProjectShaders::scriptsSetLightCapacity() const {
    // Scene.maxLightsPerObject (Lua) or Scene::setMaxLightsPerObject (C++): the one way the
    // light capacity tier of the lit variants changes at runtime
    return scriptsMention("axLightsPerObject");
}

bool editor::ProjectShaders::scriptsSetShadowQuality() const {
    // scene.shadowQuality (Lua) or Scene::setShadowQuality (C++): the shadow tier, and with it
    // the High filters' variant bit, can change at runtime
    return scriptsMention("hadowQuality");
}

bool editor::ProjectShaders::buildAsksForHighShadows() const {
    return (buildShadowQualities() & ((1u << static_cast<int>(ShadowQuality::HIGH)) | (1u << static_cast<int>(ShadowQuality::ULTRA)))) != 0;
}

uint32_t editor::ProjectShaders::buildShadowQualities() const {
    uint32_t qualities = 0;
    const auto add = [&qualities](ShadowQuality quality) { qualities |= 1u << static_cast<int>(quality); };
    if (scriptsSetShadowQuality()) {
        const auto named = [this](const char* level) {
            return scriptsMention((std::string("ShadowQuality.") + level).c_str()) || scriptsMention((std::string("ShadowQuality::") + level).c_str());
        };
        for (ShadowQuality lower : {ShadowQuality::NONE, ShadowQuality::LOW, ShadowQuality::MEDIUM, ShadowQuality::AUTO}) add(lower);
        const bool high = named("HIGH") || named("ULTRA");
        // a level that comes from elsewhere (a settings menu, a saved number) can be any
        if (high || (!named("NONE") && !named("LOW") && !named("MEDIUM") && !named("AUTO"))) {
            add(ShadowQuality::HIGH);
            add(ShadowQuality::ULTRA);
        }
    }
    for (const SceneProject& sceneProject : impl->scenes) {
        if (!sceneProject.inBuild) continue;
        add(sceneProject.scene ? sceneProject.scene->getShadowQuality() : sceneProject.shadowQuality);
    }
    return qualities;
}

bool editor::ProjectShaders::scriptsSetLight2D() const {
    // scene.ambientLight2DColor / ambientLight2DIntensity / ambientLight2DWithoutLights /
    // light2DSteps (Lua) or Scene::setAmbientLight2D / setAmbientLight2DWithoutLights /
    // setLight2DSteps (C++)
    return scriptsMention("mbientLight2D") || scriptsMention("ight2DSteps");
}

bool editor::ProjectShaders::scriptsSetPostProcessing() const {
    // scene.postProcessing (Lua) or Scene::setPostProcessing (C++): the post-processing colour's
    // variant bit can change at runtime
    return scriptsMention("ostProcessing");
}

std::vector<std::string> editor::ProjectShaders::scriptsPostProcessingFields() const {
    std::vector<std::string> named;
    std::vector<const std::string*> contents;
    std::vector<std::string> read;
    if (impl->usesProjectFileList()) {
        for (const auto& entry : impl->projectScriptTexts()) contents.push_back(&entry.second.second);
    } else {
        read = impl->readProjectScripts();
        for (const std::string& content : read) contents.push_back(&content);
    }
    for (const std::vector<std::string>* fields : {&ShaderVariantCollector::getScriptableEffectFields(),
                                                   &ShaderVariantCollector::getScriptableCavityFields()}) {
        for (const std::string& field : *fields) {
            for (const std::string* content : contents) {
                if (content->find(field) != std::string::npos) {
                    named.push_back(field);
                    break;
                }
            }
        }
    }
    return named;
}

void editor::ProjectShaders::dropDeadForkKeys(std::set<ShaderKey>& shaderKeys, std::set<std::string>* deadForks) const {
    // one resolution per fork (a fork has many variants)
    std::map<uint16_t, bool> resolves;
    for (auto it = shaderKeys.begin(); it != shaderKeys.end();) {
        const uint16_t customId = ShaderPool::getCustomIdFromKey(*it);
        auto known = resolves.find(customId);
        if (known == resolves.end()) {
            known = resolves.emplace(customId, ShaderBuilder::customShaderResolves(const_cast<Project*>(&facade()), *it)).first;
            if (!known->second && deadForks) deadForks->insert(ShaderPool::getCustomShaderName(customId));
        }
        it = known->second ? std::next(it) : shaderKeys.erase(it);
    }
}

void editor::Project::Impl::buildStandaloneShaderCache(const std::set<ShaderKey>& shaderKeys) {
    ShaderBuilder builder;
    builder.buildMissingShaders(shaderKeys, &facade());
}

void editor::ProjectShaders::invalidateCustomShaders() {
    invalidateCustomShaders([](const std::string&) { return true; });
}

void editor::ProjectShaders::invalidateCustomShaders(const std::function<bool(const std::string& fork)>& which) {
    // Drop the editor's compiled cache for forked shaders, free their GPU handles, and
    // flag every renderable that uses one so RenderSystem recompiles it on the next draw.
    editor::ShaderBuilder::invalidateCustomShaders(which);
    ShaderPool::destroyCustomShaders(which);
    // fork manifests are read again from the edited files
    ShaderManifests::clearForks(which);

    auto fork = [&which](const std::string& shader) {
        return !shader.empty() && !ShaderReference::isLibrary(shader) && which(shader);
    };
    for (auto& sceneProject : facade().getScenes()) {
        if (!sceneProject.scene)
            continue;
        Scene* scene = sceneProject.scene;
        // a component rides on a fork either via its own customShader or the scene default
        bool sceneMesh = fork(scene->getDefaultMeshShader());
        bool sceneUI = fork(scene->getDefaultUIShader());
        bool scenePoints = fork(scene->getDefaultPointsShader());
        bool sceneLines = fork(scene->getDefaultLinesShader());
        bool sceneSky = fork(scene->getDefaultSkyShader());

        // needReload is only consumed while the scene draws, and the idle loop skips
        // scenes that are not flagged, so the redraw has to be requested here. Saving a
        // shader file is not a command, so nothing else would request it.
        auto flagReload = [&sceneProject](bool& needReload, bool usesFork) {
            if (!usesFork)
                return;
            needReload = true;
            sceneProject.needUpdateRender = true;
        };

        for (Entity entity : sceneProject.entities) {
            if (MeshComponent* mesh = scene->findComponent<MeshComponent>(entity)){
                // a material or its extra pass can name a fork too (library shaders do not change)
                bool materialFork = false;
                for (unsigned int s = 0; s < mesh->numSubmeshes; s++){
                    materialFork = materialFork || fork(mesh->submeshes[s].material.shader);
                    materialFork = materialFork || fork(mesh->submeshes[s].material.extraPass->shader);
                }
                flagReload(mesh->needReload, sceneMesh || materialFork || fork(mesh->customShader) || fork(mesh->customDepthShader));
            }
            if (UIComponent* ui = scene->findComponent<UIComponent>(entity))
                flagReload(ui->needReload, sceneUI || fork(ui->customShader));
            if (PointsComponent* pts = scene->findComponent<PointsComponent>(entity))
                flagReload(pts->needReload, scenePoints || fork(pts->customShader));
            if (LineRendererComponent* ln = scene->findComponent<LineRendererComponent>(entity))
                flagReload(ln->needReload, sceneLines || fork(ln->customShader));
            if (TrailRendererComponent* trail = scene->findComponent<TrailRendererComponent>(entity))
                flagReload(trail->needReload, sceneLines || fork(trail->customShader));
            if (SkyboxComponent* sky = scene->findComponent<SkyboxComponent>(entity))
                flagReload(sky->needReload, sceneSky || fork(sky->customShader));
        }

        // post-process passes hold their shader directly, so the chain is rebuilt whole
        bool postFork = false;
        for (const PostProcessPass& pass : scene->getPostProcessPasses())
            postFork = postFork || fork(pass.shader);
        if (postFork) {
            scene->getSystem<RenderSystem>()->needReloadPostProcess();
            sceneProject.needUpdateRender = true;
        }
    }
}

Entity editor::Project::Impl::getSceneCamera(const SceneProject* sceneProject) const {
    // what a build writes as the scene's camera: its main camera (one whose Camera component was
    // removed is none; undo brings it back), else a UI scene's UI camera. None for a 2D or 3D scene
    // without one: the game draws it through the scene's default camera, which draws the UI only
    // (Scene::resolveDisplayCamera), never through the Scene view's
    if (sceneProject->mainCamera != NULL_ENTITY && sceneProject->scene->isEntityCreated(sceneProject->mainCamera) &&
        sceneProject->scene->findComponent<CameraComponent>(sceneProject->mainCamera)) {
        return sceneProject->mainCamera;
    }
    return sceneProject->defaultCamera;
}

namespace {
    // Play reuses the edit-time Scene and Stop decodes the snapshot over it, both keeping each
    // fluid's simulator: restart them, so the game starts its fluids as an export does (the
    // seed, the start burst; seed 0 a new one each start), not from what an edit-mode preview
    // or eval_lua step() left, and Stop brings back the edit-mode start, not the game's last frame
    void restartFluids(Scene* scene) {
        if (!scene || !scene->isComponentRegistered<FluidSimulationComponent>()) return;
        auto fluids = scene->getComponentArray<FluidSimulationComponent>();
        for (size_t i = 0; i < fluids->size(); ++i) {
            FluidSimulationComponent& fluid = fluids->getComponentFromIndex(i);
            fluid.needReset = true;
            fluid.pendingSplats.clear();
            fluid.pendingBursts.clear();
            fluid.pendingSteps = 0;
            if (fluid.simulator) fluid.simulator->pointerCancelAll();
        }
    }
}

editor::SceneProject* editor::Project::Impl::runtimeOf(const PlayRuntimeScene& entry) {
    return entry.ownedRuntime ? entry.copy : facade().getScene(entry.sourceSceneId);
}

Scene* editor::Project::Impl::runtimeSceneOf(const PlayRuntimeScene& entry) {
    SceneProject* runtime = runtimeOf(entry);
    return runtime ? runtime->scene : nullptr;
}

void editor::Project::Impl::setRuntimeCamera(const PlayRuntimeScene& entry) {
    SceneProject* runtime = runtimeOf(entry);
    if (!runtime || !runtime->scene) return;

    // an export resolves it as it loads the scene; until now the edit-time scene held the Scene
    // view's camera. A 3D scene without one draws through the engine's default camera, in the
    // export too (Unity's "No cameras rendering"): said once
    const Entity camera = getSceneCamera(runtime);
    if (camera == NULL_ENTITY && runtime->sceneType != SceneType::SCENE_UI) {
        Out::warning("Scene \"%s\" has no camera: add a Camera or set its main camera (the game draws it through the default camera)",
                     runtime->name.c_str());
    }
    runtime->scene->setCamera(runtime->scene->resolveDisplayCamera(camera));
}

void editor::Project::Impl::prepareRuntimeScene(PlayRuntimeScene& entry) {
    SceneProject* runtime = runtimeOf(entry);
    if (!runtime || !runtime->scene) return;

    runtime->scene->getSystem<MeshSystem>()->setFoliagePreviewEntity(NULL_ENTITY);

    // play reuses the edit-time Scene without a reload, so re-arm reflection
    // probes: "On Load" (and static capture-once) probes should capture the
    // game's starting state, not keep the edit-mode capture
    auto probes = runtime->scene->getComponentArray<ReflectionProbeComponent>();
    for (size_t i = 0; i < probes->size(); ++i) {
        ReflectionProbeComponent& probe = probes->getComponentFromIndex(i);
        probe.needUpdate = true;
        probe.captureRevision++;
    }

    restartFluids(runtime->scene);

    // S106 R9, R138: the game's rules: a Rule layer re-solves value writes only with its Values
    // layer's Runtime Rules (play reuses the edit-time Scene, whose Tilemap system is in Edit mode)
    if (auto tilemaps = runtime->scene->findSystem<TilemapSystem>()) tilemaps->setEditMode(false);

    // T1 R77, R78: a terrain the game may edit draws from copies of its maps from the start, so
    // the edit scene's terrain and the files keep what was authored
    auto runtimeTerrains = runtime->scene->getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < runtimeTerrains->size(); i++){
        TerrainComponent& terrain = runtimeTerrains->getComponentFromIndex(i);
        if (terrain.allowRuntimeEdits){
            detachTerrainMapsForRuntime(terrain, runtimeTerrains->getEntity(i));
        }
    }

    // the scene clock (the water's waves) starts at 0, as in an exported game: the edit-mode
    // clock ran on while the scene was stopped
    runtime->scene->setSceneTime(0.0);
    // and its light effects run on that clock (S105 R4)
    runtime->scene->setLightEffectsEditMode(false);

    runtime->scene->getSystem<ActionSystem>()->resetRunningActions();
    // no animator reset here: the scripts' init already ran (onFinish, play, setAnimation...);
    // Stop resets them (finalizeStop), so play starts from their beginning

    runtime->scene->getSystem<UISystem>()->clearAnchorReferenceSize();
    runtime->scene->getSystem<UIDocumentSystem>()->clearReferenceSize();
    // a Play copy (a child scene, a scene loaded while playing) is only drawn by the game's
    // frames, which never show editor overlays (SceneRender::activateGame turns them off for
    // the played scene); with them on, its HTML UI documents would be skipped as in the Scene view
    if (entry.ownedRuntime){
        runtime->scene->getSystem<RenderSystem>()->setDrawEditorOverlays(false);
    }
    pauseEngineScene(runtime->scene, false);
    runtime->scene->getSystem<PhysicsSystem>()->setEditTime(false);

    entry.initialized = true;

    // a Play copy runs as the played scene does: what the game makes in it is its own
    if (entry.ownedRuntime){
        runtime->playState = ScenePlayState::PLAYING;
    }

    if (runtime->sceneRender){
        runtime->sceneRender->setPlayMode(true);
    }
}

void editor::Project::Impl::cleanupPlaySession(const std::shared_ptr<PlaySession>& session) {
    if (!session) {
        return;
    }
    if (Engine::isAsyncLoadingOutsideGame()) endPlayLoading();

    std::vector<PlayRuntimeScene> runtimeScenes;
    {
        std::scoped_lock lock(playSessionMutex);
        runtimeScenes.swap(session->runtimeScenes);
        runtimeScenes.insert(runtimeScenes.end(), session->retiredRuntimeScenes.begin(), session->retiredRuntimeScenes.end());
        session->retiredRuntimeScenes.clear();
    }

    // the DontDestroyOnLoad scene is about to go: SceneManager lets it go first
    for (const auto& entry : runtimeScenes) {
        if (entry.persistent && runtimeSceneOf(entry) && SceneManager::getPersistentScene() == runtimeSceneOf(entry)) {
            SceneManager::destroyPersistentScene();
        }
    }

    for (const auto& entry : runtimeScenes) {
        SceneManager::removeScenePtr(entry.sourceSceneId);

        if (entry.ownedRuntime && entry.copy) {
            SceneProject* runtime = entry.copy;
            const uint32_t runtimeId = runtime->id;
            releasePlayRuntimeId(runtime, entry.sourceSceneId);
            discardPlayRuntimeState(runtimeId, entry.sourceSceneId, session->mainSceneId);
            facade().deleteSceneProject(runtime);
            delete runtime;
        }
    }
}

void editor::Project::holdBusyFrames(int frames, const std::string& label) {
    impl->busyFrames = std::max(impl->busyFrames, frames);
    impl->busyFramesLabel = label;
}

std::string editor::Project::takeBusyFrame() {
    if (impl->busyFrames <= 0) return {};
    impl->busyFrames--;
    return impl->busyFramesLabel;
}

bool editor::Project::loadScene(fs::path filepath, bool opened, bool isNewScene, bool loadSceneData, bool allowOutside){
    // a heavy scene takes seconds to read, decode and set up: known work, not a hang
    const diag::BusyScope busy("Loading scene " + filepath.filename().string(), 120'000);
    // Both outside the try so a failure can undo exactly what was built. The file is
    // parsed before anything is appended, so only this call's own entry may be popped.
    SceneProject* targetScene = nullptr;
    bool appendedScene = false;
    try {
        fs::path fullPath = filepath;
        if (fullPath.is_relative()) {
            fullPath = getProjectPath() / fullPath;
        }

        editor::getEditorHost().reportLoadingProgress("Loading scenes...");
        // The report collects what the decode cannot read; it lives on the scene and gates
        // saves that would drop it (docs/data-safety.md)
        LoadReport loadReport;
        const fs::path shownPath = fullPath.lexically_relative(getProjectPath());
        loadReport.documentPath = FileUtils::pathToUtf8(shownPath.empty() ? fullPath : shownPath);
        // a crash backup of this file: restored, discarded or kept (R17-R19)
        std::string restoredBytes;
        const assetio::ReadStamp diskStamp = assetio::stampOf(fullPath);
        const bool restoring = loadSceneData && opened && !shownPath.empty() && impl->resolveSceneRecovery(shownPath.lexically_normal(), restoredBytes);
        std::unique_ptr<ScopedLoadReport> reportScope = std::make_unique<ScopedLoadReport>(loadReport);
        DocumentFile document = restoring ? DocumentFiles::fromBytes(std::move(restoredBytes), loadReport.documentPath, DocumentKind::Scene) :
                DocumentFiles::read(fullPath, DocumentKind::Scene);
        // the file's bytes are what a later backup and save build on, even when restoring
        const std::string diskSha1 = restoring ? impl->lastRecovery.backup.baseSha1 : document.sha1;
        YAML::Node sceneNode = document.root;

        if (isNewScene) {
            impl->scenes.emplace_back();
            appendedScene = true;
            targetScene = &impl->scenes.back();
            std::error_code ec;
            fs::path relPath = fs::relative(fullPath, getProjectPath(), ec);
            if (ec || relPath.empty()) {
                impl->scenes.pop_back();
                appendedScene = false;
                Out::error("Scene filepath must be relative to project path: %s", fullPath.string().c_str());
                return false;
            }
            if (*relPath.begin() == "..") {
                if (!allowOutside) {
                    impl->scenes.pop_back();
                    appendedScene = false;
                    const std::string message = FileUtils::pathToGenericUtf8(fullPath) + " is outside the project folder. Copy it into "
                        "the project (drag it into the Project window) and open the copy.";
                    Out::error(message);
                    impl->alertUser("Scene Outside the Project", message);
                    return false;
                }
                Out::warning("Scene file %s is outside the project folder: it is saved in place; move it into the project to keep "
                             "the project self-contained.", relPath.generic_string().c_str());
            }
            targetScene->filepath = relPath;
        } else {
            auto it = std::find_if(impl->scenes.begin(), impl->scenes.end(),
                [this, &fullPath](const SceneProject& scene) { 
                    fs::path scenePath = scene.filepath;
                    if (scenePath.is_relative()) {
                        scenePath = getProjectPath() / scenePath;
                    }
                    return scenePath == fullPath; 
                });
            targetScene = &(*it);

            if (targetScene->scene != nullptr || targetScene->sceneRender != nullptr) {
                Out::error("Scene is already loaded");
                return false;
            }
        }

        // a listed scene keeps the id the project knows it by, whatever its file says
        const uint32_t knownId = isNewScene ? NULL_PROJECT_SCENE : targetScene->id;
        Stream::decodeSceneProject(targetScene, sceneNode, loadSceneData);
        targetScene->diskSha1 = diskSha1;
        // (a file changed since: another stamp, so the save reads it)
        targetScene->diskStamp = diskStamp;
        // before anything files the scene under its id (selection, dock, linked materials)
        if (knownId != NULL_PROJECT_SCENE) {
            targetScene->id = knownId;
        }
        giveSceneFileItsOwnId(*targetScene, fullPath);
        targetScene->restoredVoxelAssets = std::move(impl->restoredVoxelAssets);
        impl->restoredVoxelAssets.clear();
        // the build's prefab list of a closed scene follows the prefabs' GUIDs too
        impl->resolveScenePrefabInfos(*targetScene);

        // Before the renderer exists, so the camera restore below picks it up
        impl->applyRetainedSceneState(*targetScene);

        if (loadSceneData){
            targetScene->sceneRender = impl->createSceneRender(targetScene->sceneType, targetScene->scene);

            // Null when decoding produced no Scene, as a file that parses as YAML but
            // holds nothing usable does. Everything below assumes both exist.
            if (!targetScene->sceneRender) {
                Out::error("Scene file has no usable scene data: %s", fullPath.string().c_str());
                impl->alertUser("Error", "Failed to open scene file!");
                impl->discardHalfLoadedScene(targetScene, appendedScene);
                return false;
            }

            if (targetScene->editorCameraState.IsDefined()) {
                Camera* editorCam = targetScene->sceneRender->getCamera();
                if (editorCam) {
                    float zoom = 0.0f;
                    float walkSpeedOffset = 0.0f;
                    Stream::decodeEditorCamera(editorCam, targetScene->editorCameraState, zoom, walkSpeedOffset);
                    if (targetScene->sceneType == SceneType::SCENE_2D || targetScene->sceneType == SceneType::SCENE_UI) {
                        static_cast<SceneRender2D*>(targetScene->sceneRender)->restoreView(zoom);
                    }
                    if (targetScene->sceneType == SceneType::SCENE_3D) {
                        static_cast<SceneRender3D*>(targetScene->sceneRender)->setWalkSpeedOffset(walkSpeedOffset);
                    }
                }
            }

            loadSceneProjectData(targetScene, sceneNode);
        }
        reportScope.reset();
        if (loadSceneData) {
            targetScene->loadReport = std::move(loadReport);
            logLoadReport(targetScene->loadReport);
        }

        if (opened){
            // Linked materials take their files' current values (S98 REQ-29 reads prefabs the same way)
            editor::getEditorHost().reportLoadingProgress();
            if (models().applyLinkedMaterialFiles(targetScene->scene, true, "Scene '" + targetScene->name + "'")) {
                targetScene->needUpdateRender = true;
            }

            // the fields its scripts declare now: they may have changed since the scene was saved
            // (written with the next save, the scene is not marked modified for it)
            ScriptPropertyCache scriptCache;
            for (Entity entity : targetScene->entities) {
                if (ScriptComponent* scripts = targetScene->scene->findComponent<ScriptComponent>(entity)) {
                    this->scripts().updateScriptProperties(targetScene, entity, scripts->scripts, "", "", &scriptCache);
                }
            }

            setSelectedSceneId(targetScene->id);

            editor::getEditorHost().addNewSceneToDock(targetScene->id);
        }

        targetScene->needUpdateRender = opened;
        // A prefab its file names by an old path (moved since, found by GUID) is saved
        // with the new one
        targetScene->isModified = loadSceneData && (targetScene->prefabRefsChanged || restoring);
        targetScene->opened = opened;
        if (opened) {
            // its first draws load its documents and make its pipelines
            holdBusyFrames(Impl::kBusyFramesAfterLoad, "Drawing the opened scene " + targetScene->name);
        }

        if (opened) {
            addTab(TabType::SCENE, targetScene->filepath.string());
        }

        for (LoadIssue& issue : targetScene->loadReport.issues) {
            issue.sceneId = targetScene->id;
        }

        if (opened && !isNewScene) {
            impl->removeMissingChildSceneReferences(*targetScene);
        }

        // S106 R80: a linked map that changed while the scene was closed re-imports now; after the
        // load, as one undo step of the scene (none when nothing changed)
        if (opened && !isNewScene) {
            const uint32_t openedId = targetScene->id;
            editor::getEditorHost().enqueueMainThreadTask([this, openedId]() {
                SceneProject* openedScene = getScene(openedId);
                if (openedScene && openedScene->scene && !isAnyScenePlaying()) tilemapimport::reimportLinkedOnOpen(*this, openedId);
            });
        }

        if (loadSceneData) impl->notices.raise(*this, "character-interpolation-none");

        // The path answers again, so it is no longer one the project only knows by
        // name. Reordering invalidates targetScene, which must not be used after.
        const fs::path loadedPath = targetScene->filepath;
        if (appendedScene) {
            impl->restoreUnresolvedScenePosition(loadedPath);
        }
        clearUnresolvedScene(loadedPath);
        return true;

    } catch (const YAML::Exception& e) {
        impl->discardHalfLoadedScene(targetScene, appendedScene);
        Out::error("Failed to open scene: %s", e.what());
        impl->alertUser("Error", "Failed to open scene file!");
    } catch (const std::exception& e) {
        impl->discardHalfLoadedScene(targetScene, appendedScene);
        Out::error("Failed to open scene: %s", e.what());
        impl->alertUser("Error", "Failed to open scene file!");
    }

    return false;
}

uint32_t editor::Project::loadUntitledScene(const std::string& text, const std::string& displayName) {
    SceneProject* targetScene = nullptr;
    try {
        LoadReport loadReport;
        loadReport.documentPath = displayName;
        std::unique_ptr<ScopedLoadReport> reportScope = std::make_unique<ScopedLoadReport>(loadReport);
        DocumentFile document = DocumentFiles::fromBytes(text, displayName, DocumentKind::Scene);

        impl->scenes.emplace_back();
        targetScene = &impl->scenes.back();
        Stream::decodeSceneProject(targetScene, document.root, true);
        targetScene->sceneRender = impl->createSceneRender(targetScene->sceneType, targetScene->scene);
        if (!targetScene->sceneRender) {
            throw std::runtime_error("no usable scene data");
        }
        loadSceneProjectData(targetScene, document.root);
        reportScope.reset();
        targetScene->loadReport = std::move(loadReport);
        logLoadReport(targetScene->loadReport);

        // never written: no path, a transient id unless the backup's is free
        SceneProject* existing = getScene(targetScene->id);
        if (targetScene->id == NULL_PROJECT_SCENE || (existing && existing != targetScene)) {
            targetScene->id = allocateSceneId();
        }
        targetScene->filepath.clear();
        targetScene->transientId = true;
        targetScene->opened = true;
        targetScene->isVisible = true;
        targetScene->needUpdateRender = true;
        targetScene->isModified = true;
        const uint32_t id = targetScene->id;
        setSelectedSceneId(id);
        editor::getEditorHost().addNewSceneToDock(id);
        Out::info("Restored the untitled scene \"%s\" from its auto-saved copy; save it to keep it.", targetScene->name.c_str());
        return id;
    } catch (const std::exception& e) {
        Out::error("Could not restore the untitled scene %s: %s", displayName.c_str(), e.what());
        if (targetScene) {
            impl->discardHalfLoadedScene(targetScene, true);
        }
    }
    return NULL_PROJECT_SCENE;
}

// A scene loadScene() appended goes away; one already in the project is put back the
// way a closed scene looks, since half-initialised pointers leak and fail every retry
// with "Scene is already loaded".
void editor::Project::Impl::discardHalfLoadedScene(SceneProject* sceneProject, bool appended){
    if (!sceneProject) {
        return;
    }

    const uint32_t sceneId = sceneProject->id;
    facade().deleteSceneProject(sceneProject);

    if (sceneId != NULL_PROJECT_SCENE) {
        facade().models().unlinkAllMaterialFiles(sceneId);
        facade().prefabs().cleanupPrefabsForScene(sceneId);
    }

    if (appended && !scenes.empty()) {
        scenes.pop_back();
    } else {
        sceneProject->opened = false;
        sceneProject->expandedInline = false;
        sceneProject->isModified = false;
        sceneProject->needUpdateRender = false;
    }
}

std::function<bool(const std::filesystem::path&, std::string&)> editor::Project::documentOpenGuard;
std::function<void(const std::filesystem::path&, std::function<void()>)> editor::Project::readOnlySaveHandler;

void editor::Project::openScene(fs::path filepath, bool closePrevious){
    if (isAnyScenePlaying()){
        Out::warning("Cannot open a new scene while a scene is playing.");
        return;
    }
    if (documentOpenGuard) {
        std::string why;
        const fs::path absolute = filepath.is_relative() ? impl->projectPath / filepath : filepath;
        if (!documentOpenGuard(absolute, why)) {
            Out::warning("%s", why.c_str());
            editor::getEditorHost().registerAlert("Open Scene", why);
            return;
        }
    }

    uint32_t sceneToClose = NULL_PROJECT_SCENE;
    if (closePrevious) {
        SceneProject* selectedScene = getSelectedScene();
        if (selectedScene) {
            sceneToClose = selectedScene->id;
        }
    }

    checkUnsavedAndExecute(sceneToClose, [this, filepath, sceneToClose]() {
        // answered later (the unsaved changes dialog): Play may have started meanwhile
        if (isAnyScenePlaying()) {
            Out::warning("Cannot open a new scene while a scene is playing.");
            return;
        }
        impl->openSceneInternal(filepath, sceneToClose);
    });
}

void editor::Project::Impl::openSceneInternal(fs::path filepath, uint32_t sceneToClose){
    if (filepath.is_relative()) {
        filepath = facade().getProjectPath() / filepath;
    }

    auto it = std::find_if(scenes.begin(), scenes.end(),
        [this, &filepath](const SceneProject& scene) { 
            fs::path scenePath = scene.filepath;
            if (scenePath.is_relative()) {
                scenePath = facade().getProjectPath() / scenePath;
            }
            return scenePath == filepath; 
        });

    if (it != scenes.end()) {
        if (it->opened) {
            facade().setSelectedSceneId(it->id);
            if (sceneToClose != NULL_PROJECT_SCENE && sceneToClose != it->id) {
                facade().closeScene(sceneToClose, true);
            }
            return;
        }
        // If expanded inline, unload inline data first so loadScene can reload fully
        if (it->expandedInline) {
            facade().unloadChildSceneInline(it->id);
        }
        // Scene exists in project but is closed
        if (sceneToClose != NULL_PROJECT_SCENE && sceneToClose != it->id) {
            facade().closeScene(sceneToClose, true);
        }
        facade().loadScene(filepath, true, false, true);
        // The project already lists this scene; only the open tabs changed.
        facade().saveWorkspaceFile();
        return;
    }

    // A file project.yaml does not list opens out of the build, as Unity's File > Open Scene
    // leaves Build Settings alone (S98 REQ-28): Build Settings offers Add Open Scenes
    if (sceneToClose != NULL_PROJECT_SCENE) {
        facade().closeScene(sceneToClose, true);
    }
    if (facade().loadScene(filepath, true, true, true)) {
        if (SceneProject* opened = facade().getScene(facade().findSceneByPath(filepath))) {
            opened->inBuild = false;
        }
    }
    facade().saveWorkspaceFile();
}

bool editor::Project::reloadSceneFromDisk(uint32_t sceneId, std::string* error) {
    auto fail = [error](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (isAnyScenePlaying()) return fail("A scene is playing: stop it to reload a file from disk.");
    if (const PrefabStage* stage = prefabs().getPrefabStage(sceneId)) {
        // Prefab Mode: the stage is left without saving and opened on the file again, its asset with it
        const fs::path asset = stage->assetPath;
        const uint32_t contextSceneId = stage->contextSceneId;
        const Entity contextRoot = stage->contextRoot;
        if (const Prefab* prefab = prefabs().getPrefab(asset); prefab && (prefab->isModified || prefabs().prefabFileDiffers(asset)) && !prefabs().reloadPrefabFile(asset)) {
            return fail("Cannot reload " + asset.generic_string() + ": its file cannot be read (see the Console).");
        }
        bool opened = false;
        prefabs().closePrefabStages(prefabs().getPrefabStageDepth(sceneId) - 1, [&](bool closed) {
            opened = closed && prefabs().openPrefabStage(asset, contextSceneId, contextRoot);
        }, 2);
        return opened || fail("Cannot reload " + asset.generic_string() + ": Prefab Mode did not open it again (see the Console).");
    }
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || sceneProject->filepath.empty()) return fail("The scene has no file to reload.");
    fs::path fullPath = sceneProject->filepath;
    if (fullPath.is_relative()) fullPath = getProjectPath() / fullPath;

    // read it first: a file that does not parse leaves the open copy as it is
    try {
        if (!DocumentFiles::read(fullPath, DocumentKind::Scene).root.IsMap()) {
            return fail("Cannot reload " + sceneProject->name + ": its file is empty or is not a scene.");
        }
    } catch (const std::exception& e) {
        return fail(std::string("Cannot reload ") + sceneProject->name + ": " + e.what());
    }
    // its prefabs whose file changed under unsaved changes come from their files too
    for (const fs::path& prefab : prefabs().getReplacedPrefabs(sceneId)) {
        if (!prefabs().reloadPrefabFile(prefab)) {
            return fail("Cannot reload " + sceneProject->name + ": its prefab " + prefab.generic_string() + " cannot be read (see the Console).");
        }
    }
    // and the files that hold its edits
    for (const fs::path& file : EditedAssetFiles::get().waiting(*this, *sceneProject)) EditedAssetFiles::get().reload(*this, file);
    const bool selected = impl->selectedScene == sceneId;
    editor::getEditorHost().clearSceneWindowState(sceneId);
    deleteSceneProject(sceneProject);
    // the steps were made on the copy the file replaces (S24 R23, as when a scene closes)
    CommandHandle::remove(sceneId);
    if (!loadScene(fullPath, true, false)) return fail("Cannot reload " + fullPath.filename().string() + ": it did not load (see the Console).");
    sceneProject = getScene(sceneId);
    if (sceneProject) {
        sceneProject->isModified = false;
        sceneProject->needUpdateRender = true;
    }
    if (selected) setSelectedSceneId(sceneId);
    markParentScenesNeedUpdate(sceneId);
    Out::info("Reloaded \"%s\" from disk", fullPath.filename().string().c_str());
    return true;
}

bool editor::Project::refuseSceneRemovalWhilePlaying(const std::string& what, std::string* reason, bool alert) {
    if (!isAnyScenePlaying()) {
        return false;
    }
    const std::string message = "Cannot " + what + " while a scene is playing: stop Play mode first.";
    Out::warning("%s", message.c_str());
    if (reason) {
        *reason = message;
    }
    if (alert) {
        impl->alertUser("Scene is playing", message);
    }
    return true;
}

void editor::Project::closeScene(uint32_t sceneId, bool systemClose) {
    auto it = std::find_if(impl->scenes.begin(), impl->scenes.end(),
        [sceneId](const SceneProject& scene) { return scene.id == sceneId; });

    if (it == impl->scenes.end() || !it->opened) {
        return;
    }

    // Count opened scenes
    int openedCount = 0;
    for (const auto& scene : impl->scenes) {
        if (scene.opened) {
            openedCount++;
        }
    }

    // a never-saved scene (or one out of the build) leaves the editor as it closes, and the played
    // one is in use. A child scene of a scene still in the editor stays with it, closed, so that one
    // plays with it: as a scene of the build does
    const bool usedAsChild = std::any_of(impl->scenes.begin(), impl->scenes.end(), [this, sceneId](const SceneProject& other) {
        return other.id != sceneId && hasChildScene(other.id, sceneId);
    });
    const bool leaves = it->filepath.empty() || (!it->inBuild && !usedAsChild);
    if ((leaves || it->id == getPlaySessionSceneId()) &&
        refuseSceneRemovalWhilePlaying("close scene '" + it->name + "'")) {
        return;
    }

    if (!systemClose){
        if (openedCount == 1) {
            Out::error("Cannot close last scene");
            return;
        }

        if (impl->selectedScene == sceneId) {
            Out::error("Scene is selected, cannot close it");
            return;
        }
    }

    // Debounced writes still need the live scene to encode the material from
    editor::getEditorHost().flushSceneMaterialWrites(sceneId);

    // closed with changes not saved: they were discarded, and so is their backup (R16)
    if (it->isModified) {
        impl->deleteSceneBackup(*it, it->filepath);
    }

    deleteSceneProject(&(*it));

    prefabs().cleanupPrefabsForScene(sceneId);

    removeTab(TabType::SCENE, it->filepath.string());

    // Notify parent scenes so they rebuild their layers without the deleted scene
    markParentScenesNeedUpdate(sceneId);

    // If the scene was never saved, or project.yaml does not list it, remove it entirely
    const bool removedFromProject = leaves;
    const bool untitled = it->filepath.empty();
    if (removedFromProject) {
        // Nothing may stay pointing at an id no scene answers to any more. A file's id stays in
        // the files that name it (an open scene out of the build using it as a child): its file
        // keeps it, so it opens again with the same id
        if (untitled) {
            impl->purgeReferencesToScene(it->id);
        }
        models().unlinkAllMaterialFiles(it->id);
        CommandHandle::remove(it->id);

        // setSelectedSceneId() early-outs on an unchanged id, so drop it here to let
        // the replacement scene run through selection again
        if (impl->selectedScene == it->id) {
            impl->selectedScene = NULL_PROJECT_SCENE;
        }
        if (impl->selectedSceneForProperties == it->id) {
            impl->selectedSceneForProperties = NULL_PROJECT_SCENE;
        }

        impl->scenes.erase(it);
    } else {
        it->opened = false;
        it->expandedInline = false;
        // a closed scene keeps no history (S24 R23)
        CommandHandle::remove(sceneId);
        // closed: its scripts are its file's again, as at project load (an unsaved edit may have
        // changed them), for Play, exports and script builds (collectAllSceneCppScripts)
        scripts().readSceneFileCppScripts(*it);
    }

    editor::getEditorHost().clearSceneWindowState(sceneId);

    if (!systemClose){
        if (untitled) {
            saveProjectFile();
        } else {
            saveWorkspaceFile();
        }
    }
    // the closed scene's memory goes back to the system, its picking trees and mesh levels too
    PickCache::get().clearUnused();
    MeshLodPool::clearUnused();
    memory::requestHeapTrim();
}

void editor::Project::removeScene(uint32_t sceneId) {
    impl->removeSceneInternal(sceneId, false);
}

void editor::Project::Impl::removeSceneInternal(uint32_t sceneId, bool allowLast) {
    auto it = std::find_if(scenes.begin(), scenes.end(),
        [sceneId](const SceneProject& scene) { return scene.id == sceneId; });

    if (it == scenes.end()) {
        return;
    }

    if (scenes.size() <= 1 && !allowLast) {
        Out::error("Cannot remove last scene");
        return;
    }

    if (facade().refuseSceneRemovalWhilePlaying("remove scene '" + it->name + "'")) {
        return;
    }

    // If selected, select another scene
    if (selectedScene == sceneId) {
         // Try to select the first one that is not this one
        for (const auto& scene : scenes) {
            if (scene.id != sceneId) {
                facade().setSelectedSceneId(scene.id);
                break;
            }
        }
    }

    // Cleanup resources
    facade().deleteSceneProject(&(*it));

    // its cooked copy in the editor's cache
    clearCookedScene(it->id);

    // Cleanup Prefabs
    facade().prefabs().cleanupPrefabsForScene(sceneId);

    facade().removeTab(TabType::SCENE, it->filepath.string());
    editor::getEditorHost().clearSceneWindowState(sceneId);
    scenes.erase(it);

    if (startSceneId == sceneId) {
        startSceneId = NULL_PROJECT_SCENE;
    }
    if (loadingSettings.sceneId == sceneId) {
        loadingSettings.sceneId = NULL_PROJECT_SCENE;
    }

    // CMakeLists.txt still lists its source
    generatedSourcesDirty.store(true);
}

std::vector<std::filesystem::path> editor::Project::findSceneFiles() const {
    return impl->findProjectFiles(&Util::isSceneFile);
}

uint32_t editor::Project::findSceneByPath(const std::filesystem::path& filepath) const {
    return findOtherSceneUsingFile(filepath, NULL_PROJECT_SCENE);
}

bool editor::Project::addSceneToBuild(uint32_t sceneId) {
    bool changed = false;
    std::vector<uint32_t> pending = {sceneId};
    std::unordered_set<uint32_t> visited;
    while (!pending.empty()) {
        const uint32_t id = pending.back();
        pending.pop_back();
        if (!visited.insert(id).second) continue;
        SceneProject* sceneProject = impl->findScene<SceneProject>(id);
        if (!sceneProject || sceneProject->filepath.empty()) continue;
        if (!sceneProject->inBuild) {
            sceneProject->inBuild = true;
            changed = true;
        }
        for (const ChildSceneRef& child : sceneProject->childScenes) {
            pending.push_back(child.id);
        }
    }
    if (changed) {
        saveProjectFile();
    }
    return changed;
}

bool editor::Project::removeSceneFromBuild(uint32_t sceneId, std::string* error) {
    auto refuse = [error](const std::string& message) {
        Out::warning("%s", message.c_str());
        if (error) *error = message;
        return false;
    };
    SceneProject* sceneProject = impl->findScene<SceneProject>(sceneId);
    if (!sceneProject) return refuse("No scene with id " + std::to_string(sceneId));
    const std::string name = sceneProject->name;
    if (isAnyScenePlaying()) return refuse("Cannot change the scenes in build while a scene is playing: stop Play mode first.");
    if (sceneProject->filepath.empty()) return refuse("Scene \"" + name + "\" is untitled, so it is not in the build.");
    if (!sceneProject->inBuild) return refuse("Scene \"" + name + "\" is not in the build.");
    size_t listed = 0;
    for (const SceneProject& other : impl->scenes) {
        if (!other.filepath.empty() && other.inBuild) listed++;
        // a scene of the build loads its child scenes: one out of the build would be missing from it
        if (other.id != sceneId && other.inBuild && hasChildScene(other.id, sceneId)) {
            return refuse("Scene \"" + name + "\" is a child scene of \"" + other.name + "\", which is in the build: detach it first.");
        }
    }
    if (listed <= 1) return refuse("Scene \"" + name + "\" is the build's last scene.");

    if (sceneProject->opened) {
        sceneProject->inBuild = false;
    } else {
        removeScene(sceneId);
        if (getScene(sceneId)) return refuse("Scene \"" + name + "\" could not be taken out of the project (see the Console).");
    }
    if (const SceneProject* start = getScene(impl->startSceneId); !start || !start->inBuild || start->filepath.empty()) {
        impl->startSceneId = NULL_PROJECT_SCENE;
        for (const SceneProject& other : impl->scenes) {
            if (!other.filepath.empty() && other.inBuild && !isPlayRuntimeScene(other.id)) {
                impl->startSceneId = other.id;
                break;
            }
        }
    }
    if (!saveProjectFile()) return refuse("Scene \"" + name + "\" is out of the build, but project.yaml could not be written (see the Console).");
    return true;
}

std::vector<uint32_t> editor::Project::getOpenScenesNotInBuild() const {
    std::vector<uint32_t> ids;
    for (const SceneProject& sceneProject : impl->scenes) {
        if (!sceneProject.inBuild && sceneProject.opened && !sceneProject.filepath.empty()) {
            ids.push_back(sceneProject.id);
        }
    }
    return ids;
}

void editor::Project::giveSceneFileItsOwnId(SceneProject& sceneProject, const fs::path& fullPath) {
    const SceneProject* holder = getScene(sceneProject.id);
    if (sceneProject.id != NULL_PROJECT_SCENE && (!holder || holder == &sceneProject)) {
        return;
    }
    // A file copied outside the editor, a merge or an old project can bring two files claiming one
    // id. As Unity regenerates a duplicate GUID, the scene listed first keeps it and this one gets a
    // fresh id, written into its file: a reference made to it from here on survives every load.
    const uint32_t oldId = sceneProject.id;
    sceneProject.id = allocateSceneId();
    const std::string file = FileUtils::pathToGenericUtf8(normalizeToProjectRelative(fullPath));
    if (oldId != NULL_PROJECT_SCENE) {
        Out::warning("Scene file \"%s\" carried id %u, which \"%s\" uses: its id is now %u", file.c_str(), oldId,
                     holder ? holder->filepath.generic_string().c_str() : "", sceneProject.id);
    } else {
        Out::warning("Scene file \"%s\" had no id: its id is now %u", file.c_str(), sceneProject.id);
    }
    AssetDatabase::Stillness& known = impl->sceneIdsWaiting[sceneProject.id];
    if (!AssetDatabase::keptStill(fullPath, known)) {
        return;
    }
    impl->sceneIdsWaiting.erase(sceneProject.id);
    writeSceneFileId(sceneProject, fullPath);
}

void editor::Project::writeSceneFileId(SceneProject& sceneProject, const fs::path& fullPath) {
    std::string error;
    if (!sceneid::rewriteSceneHeader(fullPath, sceneProject.id, std::nullopt, &error)) {
        // read only (a version control lock): the next save writes it
        sceneProject.isModified = sceneProject.scene != nullptr;
        Out::warning("The id of scene file \"%s\" (%u) is not written (%s); save it to keep it",
                     FileUtils::pathToGenericUtf8(normalizeToProjectRelative(fullPath)).c_str(), sceneProject.id, error.c_str());
        return;
    }
    FileUtils::reportWritten(fullPath);
    // only the id's line is new to what was loaded; another program's change since is not taken for loaded
    const std::string written = DocumentFiles::fileSha1(fullPath);
    if (assetio::sameButOwnLines(sceneProject.diskSha1, written)) {
        sceneProject.diskSha1 = written;
    }
}

void editor::Project::writeWaitingSceneIds() {
    if (impl->sceneIdsWaiting.empty() || isAnyScenePlaying()) {
        return;
    }
    for (auto it = impl->sceneIdsWaiting.begin(); it != impl->sceneIdsWaiting.end();) {
        SceneProject* sceneProject = getScene(it->first);
        if (sceneProject && !sceneProject->filepath.empty()) {
            const fs::path fullPath = getProjectPath() / sceneProject->filepath;
            if (!AssetDatabase::keptStill(fullPath, it->second)) {
                ++it;
                continue;
            }
            // (a save since wrote it)
            std::string text, name;
            uint32_t id = NULL_PROJECT_SCENE;
            if (assetio::readFile(fullPath, text) && !(sceneid::readSceneHeader(text, id, name) && id == sceneProject->id)) {
                writeSceneFileId(*sceneProject, fullPath);
            }
        }
        it = impl->sceneIdsWaiting.erase(it);
    }
}

std::string editor::Project::sceneFileKeyOf(const fs::path& relative, bool caseInsensitive) {
    std::string key = relative.lexically_normal().generic_string();
    if (caseInsensitive) {
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }
    return key;
}

std::string editor::Project::sceneFileKey(const fs::path& path) const {
    const fs::path relative = normalizeToProjectRelative(path);
    if (relative.empty()) {
        return {};
    }
    return sceneFileKeyOf(relative, impl->assetDatabase.isCaseInsensitive());
}

uint32_t editor::Project::findOtherSceneUsingFile(const fs::path& path, uint32_t exceptSceneId) const {
    const std::string key = sceneFileKey(path);
    if (key.empty()) {
        return NULL_PROJECT_SCENE;
    }
    const fs::path full = path.is_relative() ? impl->projectPath / path : path;
    std::error_code ec;
    const bool exists = !impl->projectPath.empty() && fs::exists(full, ec);

    for (const SceneProject& sceneProject : impl->scenes) {
        if (sceneProject.id == exceptSceneId || sceneProject.filepath.empty() || isPlayRuntimeScene(sceneProject.id)) {
            continue;
        }
        if (sceneFileKey(sceneProject.filepath) == key) {
            return sceneProject.id;
        }
        // one file under two names (a link, another spelling the volume folds)
        if (exists) {
            const fs::path other = sceneProject.filepath.is_relative() ? impl->projectPath / sceneProject.filepath : sceneProject.filepath;
            if (fs::exists(other, ec) && fs::equivalent(full, other, ec)) {
                return sceneProject.id;
            }
        }
    }

    return NULL_PROJECT_SCENE;
}

std::string editor::Project::sceneSavePathProblem(uint32_t sceneId, const fs::path& path) const {
    if (path.empty()) {
        return "No scene path given";
    }
    const fs::path full = (path.is_relative() ? impl->projectPath / path : path).lexically_normal();
    const fs::path relative = normalizeToProjectRelative(full);
    const SceneProject* sceneProject = getScene(sceneId);
    const bool ownFile = sceneProject && !sceneProject->filepath.empty() && sceneFileKey(sceneProject->filepath) == sceneFileKey(full);

    // a scene an old project lists outside is saved where it is (decision 7)
    if (!ownFile && (relative.empty() || relative.is_absolute() || *relative.begin() == ".." || relative == ".")) {
        return "Scenes are saved inside the project folder: " + FileUtils::pathToGenericUtf8(full) + " is outside it";
    }
    if (!Util::isSceneFile(FileUtils::pathToUtf8(full))) {
        return FileUtils::pathToGenericUtf8(relative) + " is not a .scene file";
    }
    const uint32_t owner = findOtherSceneUsingFile(full, sceneId);
    if (owner != NULL_PROJECT_SCENE) {
        const SceneProject* other = getScene(owner);
        return FileUtils::pathToGenericUtf8(relative) + " is the file of scene \"" + (other ? other->name : std::to_string(owner)) +
               "\": choose another name";
    }
    // a scene project.yaml lists that did not load (a merge conflict in it) still owns its file
    const std::string key = sceneFileKey(full);
    for (const auto& [position, unresolved] : impl->unresolvedScenes) {
        if (sceneFileKey(unresolved) == key) {
            return FileUtils::pathToGenericUtf8(relative) + " is the file of a scene of the project that did not load: choose "
                   "another name";
        }
    }
    std::error_code ec;
    if (fs::is_directory(full, ec)) {
        return FileUtils::pathToGenericUtf8(relative) + " is a folder";
    }
    return {};
}

//=== Non-interactive scene and project APIs ===

namespace {

// Counts a non-interactive API in: Project::alertUser() only logs until it returns
struct NonInteractiveScope {
    int& depth;
    explicit NonInteractiveScope(int& depth) : depth(depth) { ++this->depth; }
    ~NonInteractiveScope() { --depth; }
};

// Logged as a warning: the caller (an agent, a script) gets the message back, and the
// Console's errors stay the project's own
bool failWith(std::string* error, const std::string& message) {
    editor::Out::warning(message);
    if (error) *error = message;
    return false;
}

// A failure of a callee that only logs: the errors it logged since the cursor
// (Out::lastLogId) are the message, else the fallback (logged)
bool failWithLogged(std::string* error, uint64_t logId, const std::string& fallback) {
    std::string text;
    for (const editor::LogEntry& entry : editor::Out::getLogsSince(logId, 0, true)) {
        if (entry.type != editor::LogType::Error) continue;
        if (!text.empty()) text += "\n";
        text += entry.message;
    }
    if (text.empty()) {
        return failWith(error, fallback);
    }
    if (error) *error = text;
    return false;
}

}

void editor::Project::Impl::alertUser(const std::string& title, const std::string& message) {
    if (nonInteractiveDepth > 0) {
        return;  // the caller reports it; the message was logged already
    }
    editor::getEditorHost().registerAlert(title, message);
}

fs::path editor::Project::Impl::resolveScenePath(const fs::path& path, bool withExtension, std::string& error) const {
    if (path.empty()) {
        error = "No scene path given";
        return {};
    }
    fs::path fullPath = path.is_relative() ? facade().getProjectPath() / path : path;
    fullPath = fullPath.lexically_normal();
    if (withExtension && fullPath.extension() != ".scene") {
        fullPath += ".scene";
    }
    std::error_code ec;
    const fs::path relPath = fs::relative(fullPath, facade().getProjectPath(), ec);
    if (ec || relPath.empty() || *relPath.begin() == ".." || relPath == ".") {
        error = "Scene path must be inside the project folder: " + path.generic_string();
        return {};
    }
    return fullPath;
}

bool editor::Project::Impl::settleUnsavedScene(uint32_t sceneId, UnsavedChoice unsaved, std::string& error) {
    const SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject || !facade().hasSceneUnsavedChanges(sceneId)) {
        return true;
    }
    switch (unsaved) {
        case UnsavedChoice::Save:
            return facade().saveSceneNow(sceneId, {}, &error);
        case UnsavedChoice::Discard:
            return true;
        default:
            error = "Scene '" + sceneProject->name + "' has unsaved changes: save or discard them first";
            return false;
    }
}

uint32_t editor::Project::createSceneNow(const std::string& name, SceneType type, const fs::path& saveAs,
                                        bool closePrevious, UnsavedChoice unsaved, std::string* error, bool inBuild) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    std::string message;
    if (isAnyScenePlaying()) {
        failWith(error, "Cannot create a scene while a scene is playing");
        return NULL_PROJECT_SCENE;
    }

    fs::path savePath;
    if (!saveAs.empty()) {
        savePath = impl->resolveScenePath(saveAs, true, message);
        if (savePath.empty()) {
            failWith(error, message);
            return NULL_PROJECT_SCENE;
        }
        if (findSceneByPath(savePath) != NULL_PROJECT_SCENE) {
            failWith(error, "Another scene of the project is saved at " + normalizeToProjectRelative(savePath).generic_string());
            return NULL_PROJECT_SCENE;
        }
    }

    uint32_t previousSceneId = NULL_PROJECT_SCENE;
    if (closePrevious) {
        previousSceneId = prefabs().getSceneBehindPrefabStage(getSelectedSceneId());
        if (!getScene(previousSceneId) || isPlayRuntimeScene(previousSceneId)) {
            previousSceneId = NULL_PROJECT_SCENE;
        }
        if (previousSceneId != NULL_PROJECT_SCENE && !impl->settleUnsavedScene(previousSceneId, unsaved, message)) {
            failWith(error, message);
            return NULL_PROJECT_SCENE;
        }
    }

    std::string sceneName = name;
    if (sceneName.empty()) {
        sceneName = savePath.empty() ? std::string("New Scene") : savePath.stem().string();
    }

    // closes previousSceneId (discarding what settleUnsavedScene left unsaved)
    const uint32_t sceneId = impl->createNewSceneInternal(sceneName, type, previousSceneId);
    if (sceneId == NULL_PROJECT_SCENE || !getScene(sceneId)) {
        failWith(error, "Scene '" + sceneName + "' could not be created");
        return NULL_PROJECT_SCENE;
    }
    if (previousSceneId != NULL_PROJECT_SCENE && previousSceneId != sceneId) {
        if (SceneProject* previous = getScene(previousSceneId)) {
            previous->isModified = false;  // reloads from its file when opened again
        }
    }
    if (!inBuild) {
        getScene(sceneId)->inBuild = false;
    }
    saveWorkspaceFile();

    if (!savePath.empty()) {
        saveSceneNow(sceneId, savePath, error);
    }
    return sceneId;
}

uint32_t editor::Project::overwriteSceneNow(const std::string& name, SceneType type, const fs::path& path,
                                           std::optional<bool> inBuild, std::string* error) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    std::string message;
    if (isAnyScenePlaying()) {
        failWith(error, "Cannot create a scene while a scene is playing");
        return NULL_PROJECT_SCENE;
    }
    const fs::path fullPath = impl->resolveScenePath(path, true, message);
    if (fullPath.empty()) {
        failWith(error, message);
        return NULL_PROJECT_SCENE;
    }
    const fs::path relative = normalizeToProjectRelative(fullPath);
    std::error_code ec;
    std::string text;
    if (!fs::is_regular_file(fullPath, ec) || !assetio::readFile(fullPath, text)) {
        failWith(error, "No scene file to overwrite at " + relative.generic_string());
        return NULL_PROJECT_SCENE;
    }
    // the file's identity: its root id (references to the scene) and its GUID (references to the file)
    uint32_t fileId = NULL_PROJECT_SCENE;
    std::string fileName;
    sceneid::readSceneHeader(text, fileId, fileName);
    if (impl->assetDatabase.getAssetGuid(relative).isNull()) {
        try {
            const YAML::Node root = YAML::Load(text);
            if (root.IsMap() && root["guid"] && Guid::isValidText(root["guid"].as<std::string>())) {
                impl->assetDatabase.registerAsset(relative, root["guid"].as<std::string>());
            }
        } catch (const std::exception&) {
            // not YAML: replaced with a new identity, as a new file gets
        }
    }

    const uint32_t existingId = findSceneByPath(fullPath);
    std::string sceneName = name;
    bool listed = inBuild.value_or(true);
    bool wasStart = false;
    size_t position = impl->scenes.size();
    if (SceneProject* existing = getScene(existingId)) {
        if (hasSceneUnsavedChanges(existingId)) {
            failWith(error, "Scene '" + existing->name + "' has unsaved changes: save or discard them first");
            return NULL_PROJECT_SCENE;
        }
        if (sceneName.empty()) sceneName = existing->name;
        listed = inBuild.value_or(existing->inBuild);
        wasStart = impl->startSceneId == existingId;
        position = static_cast<size_t>(existing - impl->scenes.data());
        fileId = existingId;
        impl->removeSceneInternal(existingId, true);
        if (getScene(existingId)) {
            failWith(error, "Scene '" + sceneName + "' could not be replaced");
            return NULL_PROJECT_SCENE;
        }
        // the replaced scene's steps and selection are not the new one's
        CommandHandle::remove(existingId);
        if (impl->selectedScene == existingId) impl->selectedScene = NULL_PROJECT_SCENE;
        if (impl->selectedSceneForProperties == existingId) impl->selectedSceneForProperties = NULL_PROJECT_SCENE;
    }
    if (sceneName.empty()) {
        sceneName = !fileName.empty() ? fileName : fullPath.stem().string();
    }

    const uint32_t sceneId = impl->createNewSceneInternal(sceneName, type, NULL_PROJECT_SCENE, fileId);
    SceneProject* created = getScene(sceneId);
    if (sceneId == NULL_PROJECT_SCENE || !created) {
        failWith(error, "Scene '" + sceneName + "' could not be created");
        return NULL_PROJECT_SCENE;
    }
    created->inBuild = listed;
    // where the replaced scene stood in the build list
    if (position < impl->scenes.size() - 1) {
        std::rotate(impl->scenes.begin() + static_cast<std::ptrdiff_t>(position), impl->scenes.end() - 1, impl->scenes.end());
    }
    if (wasStart) impl->startSceneId = sceneId;
    saveWorkspaceFile();
    if (!saveSceneNow(sceneId, fullPath, error)) {
        return getScene(sceneId) ? sceneId : NULL_PROJECT_SCENE;
    }
    return sceneId;
}

uint32_t editor::Project::openSceneNow(const fs::path& path, bool closePrevious, UnsavedChoice unsaved, std::string* error) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    std::string message;
    if (isAnyScenePlaying()) {
        failWith(error, "Cannot open a scene while a scene is playing");
        return NULL_PROJECT_SCENE;
    }

    const fs::path fullPath = impl->resolveScenePath(path, false, message);
    if (fullPath.empty()) {
        failWith(error, message);
        return NULL_PROJECT_SCENE;
    }
    if (documentOpenGuard && !documentOpenGuard(fullPath, message)) {
        failWith(error, message);
        return NULL_PROJECT_SCENE;
    }
    std::error_code ec;
    if (!fs::is_regular_file(fullPath, ec)) {
        failWith(error, "Scene file not found: " + normalizeToProjectRelative(fullPath).generic_string());
        return NULL_PROJECT_SCENE;
    }

    uint32_t previousSceneId = NULL_PROJECT_SCENE;
    if (closePrevious) {
        previousSceneId = prefabs().getSceneBehindPrefabStage(getSelectedSceneId());
        if (!getScene(previousSceneId) || isPlayRuntimeScene(previousSceneId)) {
            previousSceneId = NULL_PROJECT_SCENE;
        }
    }

    uint32_t sceneId = findSceneByPath(fullPath);
    if (previousSceneId == sceneId) {
        previousSceneId = NULL_PROJECT_SCENE;
    }
    if (previousSceneId != NULL_PROJECT_SCENE && !impl->settleUnsavedScene(previousSceneId, unsaved, message)) {
        failWith(error, message);
        return NULL_PROJECT_SCENE;
    }

    SceneProject* listed = getScene(sceneId);
    if (listed && listed->opened && listed->scene) {
        setSelectedSceneId(sceneId);
    } else {
        const uint64_t logId = Out::lastLogId();
        bool loaded = false;
        if (listed) {
            // a closed scene of the project: shown inline as a child, it reloads fully
            if (listed->expandedInline) {
                unloadChildSceneInline(sceneId);
            }
            loaded = loadScene(fullPath, true, false, true);
            if (loaded) saveWorkspaceFile();
        } else {
            // out of the build until it is added (S98 REQ-28): only the workspace learns of it
            loaded = loadScene(fullPath, true, true, true);
            if (SceneProject* opened = loaded ? getScene(findSceneByPath(fullPath)) : nullptr) {
                opened->inBuild = false;
                saveWorkspaceFile();
            }
        }
        sceneId = findSceneByPath(fullPath);
        if (!loaded || sceneId == NULL_PROJECT_SCENE) {
            failWithLogged(error, logId, "Failed to open scene " + normalizeToProjectRelative(fullPath).generic_string());
            return NULL_PROJECT_SCENE;
        }
        setSelectedSceneId(sceneId);
    }

    if (previousSceneId != NULL_PROJECT_SCENE && previousSceneId != sceneId) {
        // what it had unsaved was settled above (saved, or Discard)
        closeScene(previousSceneId, true);
        if (SceneProject* previous = getScene(previousSceneId)) {
            previous->isModified = false;  // reloads from its file when opened again
        }
        saveWorkspaceFile();
    }
    return sceneId;
}

bool editor::Project::closeSceneNow(uint32_t sceneId, UnsavedChoice unsaved, std::string* error) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    std::string message;
    if (isAnyScenePlaying()) {
        return failWith(error, "Cannot close a scene while a scene is playing");
    }
    if (prefabs().isPrefabStage(sceneId) || isPlayRuntimeScene(sceneId)) {
        return failWith(error, "Scene " + std::to_string(sceneId) + " is not a project scene (a prefab stage closes with Prefab Mode)");
    }
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return failWith(error, "No scene with id " + std::to_string(sceneId));
    }
    if (!sceneProject->opened) {
        return true;
    }

    uint32_t replacement = NULL_PROJECT_SCENE;
    for (const SceneProject& other : impl->scenes) {
        if (other.opened && other.id != sceneId) {
            replacement = other.id;
            break;
        }
    }
    if (replacement == NULL_PROJECT_SCENE) {
        return failWith(error, "Cannot close the last open scene: open or create another one first");
    }
    if (!impl->settleUnsavedScene(sceneId, unsaved, message)) {
        return failWith(error, message);
    }

    if (prefabs().getSceneBehindPrefabStage(getSelectedSceneId()) == sceneId || getSelectedSceneId() == sceneId) {
        setSelectedSceneId(replacement);
    }
    const bool untitled = sceneProject->filepath.empty();
    closeScene(sceneId, true);
    if (SceneProject* closed = getScene(sceneId)) {
        closed->isModified = false;  // reloads from its file when opened again
    }
    // one out of the build left the editor, which project.yaml never knew of
    if (untitled) {
        saveProjectFile();
    } else {
        saveWorkspaceFile();
    }
    return true;
}

bool editor::Project::saveSceneNow(uint32_t sceneId, const fs::path& pathIfUntitled, std::string* error,
        DegradedSavePolicy policy, SaveResult* outcome) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    std::string message;
    if (prefabs().isPrefabStage(sceneId)) {
        // decided here: an API save never meets the editor's modal
        if (policy == DegradedSavePolicy::Refuse && prefabs().refuseDegradedPrefabStage(sceneId)) {
            if (outcome) *outcome = SaveResult::RefusedDegraded;
            return failWith(error, "The prefab of the stage did not load completely; saving it would permanently remove values "
                                   "this editor could not read");
        }
        const uint64_t logId = Out::lastLogId();
        if (!prefabs().savePrefabStage(sceneId, policy)) {
            return failWithLogged(error, logId, "The prefab of the stage could not be saved");
        }
        if (outcome) *outcome = SaveResult::Saved;
        return true;
    }
    if (isPlayRuntimeScene(sceneId)) {
        return failWith(error, "A Play copy is not saved: Stop puts the scene back");
    }
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return failWith(error, "No scene with id " + std::to_string(sceneId));
    }
    if (sceneProject->playState != ScenePlayState::STOPPED) {
        return failWith(error, "Cannot save scene '" + sceneProject->name + "' while it is playing or busy");
    }
    if (!sceneProject->scene) {
        return true;  // closed: nothing in memory to write
    }

    fs::path target;
    if (!sceneProject->filepath.empty()) {
        target = getProjectPath() / sceneProject->filepath;
        if (!pathIfUntitled.empty()) {
            const fs::path requested = impl->resolveScenePath(pathIfUntitled, true, message);
            if (requested.empty()) {
                return failWith(error, message);
            }
            if (requested.lexically_normal() != target.lexically_normal()) {
                return failWith(error, "Scene '" + sceneProject->name + "' is saved at " + sceneProject->filepath.generic_string() +
                                       " already (there is no Save As)");
            }
        }
    } else {
        if (pathIfUntitled.empty()) {
            return failWith(error, "Scene '" + sceneProject->name + "' was never saved: give the path to save it at");
        }
        target = impl->resolveScenePath(pathIfUntitled, true, message);
        if (target.empty()) {
            return failWith(error, message);
        }
        const uint32_t owner = findSceneByPath(target);
        if (owner != NULL_PROJECT_SCENE && owner != sceneId) {
            return failWith(error, "Another scene of the project is saved at " + normalizeToProjectRelative(target).generic_string());
        }
        std::error_code ec;
        // (in a write scope: beneath its root)
        FileUtils::createDirectories(target.parent_path(), ec);
        if (ec) {
            return failWith(error, "Could not create " + target.parent_path().generic_string() + ": " + ec.message());
        }
    }

    const uint64_t logId = Out::lastLogId();
    SaveResult result = SaveResult::Failed;
    if (!saveSceneToPath(sceneId, target, true, policy, &result)) {
        if (outcome) *outcome = result;
        if (result == SaveResult::RefusedDegraded) {
            return failWith(error, "\"" + normalizeToProjectRelative(target).generic_string() + "\" did not load completely; saving it would "
                                   "permanently remove " + std::to_string(sceneProject->loadReport.dropped()) + " value(s) this editor could not read");
        }
        return failWithLogged(error, logId, "Failed to save scene " + target.generic_string());
    }
    if (outcome) *outcome = SaveResult::Saved;

    // what Save does next: the child scenes with changes of their own
    std::vector<uint32_t> involvedIds;
    impl->collectInvolvedScenes(sceneId, involvedIds);
    for (uint32_t childId : involvedIds) {
        if (childId == sceneId || !hasLocalUnsavedChanges(childId)) continue;
        if (!saveSceneNow(childId, {}, &message)) {
            return failWith(error, "Scene saved, but its child scene failed: " + message);
        }
    }
    return true;
}

bool editor::Project::isNonAssetTopLevelDir(const std::string& name) {
    return watch::isExcludedName(name) || AssetTypes::isNonAssetTopLevelName(name) || ExcludedFolders::isExcludedRelative(name);
}

bool editor::Project::isNonAssetDir(const fs::path& dir) const {
    const std::string name = FileUtils::pathToUtf8(dir.filename());
    if (watch::isExcludedName(name)) return true;
    // Project Settings > Editor > Excluded Folders
    if (dir.is_absolute() && ExcludedFolders::isExcluded(dir)) return true;
    std::error_code ec;
    // another project inside this one (a sample, a test project) holds none of this project's assets
    if (AssetTypes::isNestedProject(dir) && !fs::equivalent(dir, impl->projectPath, ec)) return true;
    const bool testRootName = name == "Tests" || name == "GameTests";
    if (!AssetTypes::isNonAssetTopLevelName(name) && !testRootName) return false;
    if (!fs::equivalent(dir.parent_path(), impl->projectPath, ec)) return false;
    // a Tests folder is an asset folder until it holds tests.yaml (old projects keep their assets)
    return !testRootName || gametests::isTestRoot(impl->projectPath, dir);
}

bool editor::Project::createProjectAt(const fs::path& dir, const std::string& name, std::string* error) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    if (isAnyScenePlaying()) {
        return failWith(error, "Cannot create a project while a scene is playing");
    }
    if (dir.empty()) {
        return failWith(error, "No project directory given");
    }
    std::error_code ec;
    const fs::path projectDir = fs::absolute(dir, ec).lexically_normal();
    if (ec) {
        return failWith(error, "Invalid project directory " + dir.string() + ": " + ec.message());
    }
    if (fs::exists(projectDir / "project.yaml", ec)) {
        return failWith(error, "A project exists in " + projectDir.string() + " already: open it instead");
    }
    if (fs::exists(projectDir, ec) && !fs::is_directory(projectDir, ec)) {
        return failWith(error, projectDir.string() + " is a file, not a directory");
    }

    std::string projectName = name;
    if (projectName.empty()) {
        projectName = projectDir.filename().string();
    }

    const uint64_t logId = Out::lastLogId();
    if (!impl->createProjectInDirectory(projectDir, projectName, false) || getProjectPath() != projectDir) {
        return failWithLogged(error, logId, "Failed to create the project in " + projectDir.string());
    }
    return true;
}

bool editor::Project::openProjectNow(const fs::path& path, std::string* error) {
    NonInteractiveScope scope(impl->nonInteractiveDepth);
    if (isAnyScenePlaying()) {
        return failWith(error, "Cannot open a project while a scene is playing");
    }
    std::error_code ec;
    fs::path projectDir = fs::absolute(path, ec).lexically_normal();
    if (ec || path.empty()) {
        return failWith(error, "Invalid project path " + path.string());
    }
    if (projectDir.filename() == "project.yaml") {
        projectDir = projectDir.parent_path();
    }
    if (!fs::exists(projectDir / "project.yaml", ec)) {
        return failWith(error, "No project.yaml in " + projectDir.string());
    }

    const uint64_t logId = Out::lastLogId();
    if (!loadProject(projectDir)) {
        return failWithLogged(error, logId, "Failed to open the project in " + projectDir.string());
    }
    return true;
}

void editor::Project::markParentScenesNeedUpdate(uint32_t childSceneId) {
    bool foundParent = false;

    for (auto& s : impl->scenes) {
        auto& cs = s.childScenes;
        if (Impl::findChildScene(cs, childSceneId) != cs.end()) {
            s.needUpdateRender = true;
            foundParent = true;
        }
    }

    if (foundParent) {
        // The inline child layers feed SceneRender::activate(), so force a re-activation.
        editor::getEditorHost().resetLastActivatedScene();
    }
}

void editor::Project::loadSceneProjectData(SceneProject* sceneProject, const YAML::Node& sceneNode) {
    sceneProject->defaultCamera = impl->createDefaultCamera(sceneProject->sceneType, sceneProject->scene);

    Stream::decodeSceneProjectEntities(this, sceneProject, sceneNode);
    // references by GUID (S04 R10): a hint that changed is saved with the new path
    const size_t correctedBefore = impl->doubledAssetPathsCorrected;
    if (resolveSceneAssetRefs(*sceneProject, true)) {
        sceneProject->prefabRefsChanged = true;
    }
    if (const size_t corrected = impl->doubledAssetPathsCorrected - correctedBefore; corrected > 0) {
        Out::warning("Scene '%s': %zu asset path(s) written with the assets folder twice were corrected: saved with the scene's next save",
                     sceneProject->name.c_str(), corrected);
    }

    // each file read once: many submeshes share a material
    std::map<std::string, std::string> materialVersions;
    for (Entity entity : sceneProject->entities) {
        MeshComponent* mesh = sceneProject->scene->findComponent<MeshComponent>(entity);
        if (!mesh) continue;
        for (unsigned int submeshIndex = 0; submeshIndex < mesh->numSubmeshes; submeshIndex++) {
            Material& material = mesh->submeshes[submeshIndex].material;
            if (material.name.empty()) continue;
            std::string normalizedPath = fs::path(material.name).lexically_normal().generic_string();
            auto [version, first] = materialVersions.try_emplace(normalizedPath);
            if (first) version->second = DocumentFiles::fileSha1(impl->projectPath / normalizedPath);
            models().linkMaterialFile(sceneProject->id, entity, submeshIndex, normalizedPath, version->second);
        }
    }

    scripts().updateSceneCppScripts(sceneProject);
    impl->updateScenePrefabs(sceneProject);

    // Animation Player clips follow their GUIDs (R8): a hint a rename left stale is repaired (the
    // scene is then modified, as for prefab references)
    if (resolveRegistryClipRefs(sceneProject->scene)) {
        sceneProject->prefabRefsChanged = true;
    }
}

bool editor::Project::loadChildSceneInline(uint32_t childSceneId) {
    SceneProject* childScene = getScene(childSceneId);
    if (!childScene) {
        Out::error("Child scene with ID %u not found", childSceneId);
        return false;
    }

    if (childScene->scene != nullptr) {
        // Already loaded (opened as tab or already expanded inline)
        childScene->expandedInline = true;
        markParentScenesNeedUpdate(childSceneId);
        return true;
    }

    if (childScene->filepath.empty()) {
        Out::error("Child scene has no filepath");
        return false;
    }

    try {
        fs::path fullPath = childScene->filepath;
        if (fullPath.is_relative()) {
            fullPath = getProjectPath() / fullPath;
        }

        LoadReport loadReport;
        loadReport.documentPath = FileUtils::pathToUtf8(childScene->filepath);
        {
            ScopedLoadReport reportScope(loadReport, childScene->id);
            DocumentFile document = DocumentFiles::read(fullPath, DocumentKind::Scene);
            YAML::Node sceneNode = document.root;

            // the id the project knows it by, whatever its file says
            const uint32_t knownId = childScene->id;
            Stream::decodeSceneProject(childScene, sceneNode, true);
            childScene->id = knownId;
            loadSceneProjectData(childScene, sceneNode);
            childScene->diskSha1 = document.sha1;
        }
        childScene->loadReport = std::move(loadReport);
        logLoadReport(childScene->loadReport);

        // Ready to draw now, as SceneRender::activate() makes a layer: beside a running game no
        // activation comes, and an update without its camera would throw (MeshSystem, UISystem)
        prepareInlineChildForView(childScene->scene);

        childScene->expandedInline = true;
        childScene->needUpdateRender = true;
        childScene->isModified = childScene->prefabRefsChanged;

        impl->removeMissingChildSceneReferences(*childScene);

        markParentScenesNeedUpdate(childSceneId);

        Out::info("Loaded child scene '%s' inline", childScene->name.c_str());
        return true;

    } catch (const YAML::Exception& e) {
        Out::error("Failed to load child scene inline: %s", e.what());
        return false;
    } catch (const std::exception& e) {
        Out::error("Failed to load child scene inline: %s", e.what());
        return false;
    }
}

void editor::Project::prepareInlineChildForView(Scene* scene) {
    // an inline child scene is an edit-time scene too: its load makes no bodies
    if (scene) scene->getSystem<PhysicsSystem>()->setEditTime(true);
    if (scene && scene->getCamera() == NULL_ENTITY && Engine::isViewLoaded()) {
        scene->load();
    }
}

void editor::Project::unloadChildSceneInline(uint32_t childSceneId) {
    SceneProject* childScene = getScene(childSceneId);
    if (!childScene) {
        return;
    }

    if (childScene->opened) {
        // Scene is open as a tab, only clear the inline flag
        childScene->expandedInline = false;
        markParentScenesNeedUpdate(childSceneId);
        return;
    }

    deleteSceneProject(childScene);
    prefabs().cleanupPrefabsForScene(childSceneId);
    childScene->expandedInline = false;
    markParentScenesNeedUpdate(childSceneId);

    Out::info("Unloaded child scene '%s' from inline", childScene->name.c_str());
}

bool editor::Project::addChildScene(uint32_t sceneId, uint32_t childSceneId, bool startActive) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Scene with ID %u not found", sceneId);
        return false;
    }

    // Prevent adding self as child
    if (sceneId == childSceneId) {
        Out::error("Cannot add a scene as its own child");
        return false;
    }

    // Check if child scene exists
    const SceneProject* childScene = getScene(childSceneId);
    if (!childScene) {
        Out::error("Child scene with ID %u not found", childSceneId);
        return false;
    }

    // A cycle would have every walk down the child scenes recurse forever
    if (wouldCreateChildSceneCycle(sceneId, childSceneId)) {
        Out::error("Cannot add '%s' to '%s': '%s' already contains '%s'", childScene->name.c_str(), sceneProject->name.c_str(), childScene->name.c_str(), sceneProject->name.c_str());
        return false;
    }

    // Check if already added
    auto& childScenes = sceneProject->childScenes;
    if (Impl::findChildScene(childScenes, childSceneId) != childScenes.end()) {
        Out::warning("Child scene '%s' already exists in scene '%s'", childScene->name.c_str(), sceneProject->name.c_str());
        return false;
    }

    childScenes.push_back({childSceneId, startActive});
    sceneProject->isModified = true;
    Out::info("Added child scene '%s' to scene '%s'", childScene->name.c_str(), sceneProject->name.c_str());
    // a scene of the build loads its child scenes, so they are in the build too
    if (sceneProject->inBuild && !childScene->inBuild) {
        addSceneToBuild(childSceneId);
    }
    return true;
}

void editor::Project::removeChildScene(uint32_t sceneId, uint32_t childSceneId) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Scene with ID %u not found", sceneId);
        return;
    }

    auto& childScenes = sceneProject->childScenes;
    auto it = Impl::findChildScene(childScenes, childSceneId);
    if (it != childScenes.end()) {
        childScenes.erase(it);
        sceneProject->isModified = true;
        sceneProject->needUpdateRender = true;
        // Dropped an inline child, so the Engine layers need rebuilding.
        editor::getEditorHost().resetLastActivatedScene();

        const SceneProject* childScene = getScene(childSceneId);
        if (childScene) {
            Out::info("Removed child scene '%s' from scene '%s'", childScene->name.c_str(), sceneProject->name.c_str());
        }
    }
}

bool editor::Project::hasChildScene(uint32_t sceneId, uint32_t childSceneId) const {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return false;
    }

    const auto& childScenes = sceneProject->childScenes;
    return Impl::findChildScene(childScenes, childSceneId) != childScenes.end();
}

bool editor::Project::wouldCreateChildSceneCycle(uint32_t sceneId, uint32_t childSceneId) const {
    std::unordered_set<uint32_t> visited;
    std::vector<uint32_t> pending = {childSceneId};
    while (!pending.empty()) {
        const uint32_t id = pending.back();
        pending.pop_back();
        if (id == sceneId) {
            return true;
        }
        if (!visited.insert(id).second) {
            continue;
        }
        if (const SceneProject* scene = getScene(id)) {
            for (const ChildSceneRef& childSceneRef : scene->childScenes) {
                pending.push_back(childSceneRef.id);
            }
        }
    }
    return false;
}

bool editor::Project::isChildSceneStartActive(uint32_t sceneId, uint32_t childSceneId) const {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return true;
    }

    auto it = Impl::findChildScene(sceneProject->childScenes, childSceneId);
    return it == sceneProject->childScenes.end() ? true : it->startActive;
}

void editor::Project::setChildSceneStartActive(uint32_t sceneId, uint32_t childSceneId, bool startActive) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Scene with ID %u not found", sceneId);
        return;
    }

    auto it = Impl::findChildScene(sceneProject->childScenes, childSceneId);
    if (it == sceneProject->childScenes.end()) {
        Out::error("Child scene with ID %u not found in scene '%s'", childSceneId, sceneProject->name.c_str());
        return;
    }

    if (it->startActive == startActive) {
        return;
    }

    it->startActive = startActive;
    sceneProject->isModified = true;
}

std::vector<uint32_t> editor::Project::getRelatedScenes(uint32_t sceneId) const {
    if (!getScene(sceneId)) {
        return {};
    }
    // the scene, then its ancestors nearest first (a breadth-first walk up the child-scene links)
    std::vector<uint32_t> ancestors = {sceneId};
    for (size_t i = 0; i < ancestors.size(); i++) {
        for (const SceneProject& candidate : impl->scenes) {
            if (Impl::findChildScene(candidate.childScenes, ancestors[i]) != candidate.childScenes.end() &&
                std::find(ancestors.begin(), ancestors.end(), candidate.id) == ancestors.end()) {
                ancestors.push_back(candidate.id);
            }
        }
    }
    std::vector<uint32_t> related = ancestors;
    // then every descendant of each of them (siblings, cousins), cycle-safe
    for (size_t i = 0; i < related.size(); i++) {
        const SceneProject* sceneProject = getScene(related[i]);
        if (!sceneProject) continue;
        for (const ChildSceneRef& child : sceneProject->childScenes) {
            if (getScene(child.id) && std::find(related.begin(), related.end(), child.id) == related.end()) {
                related.push_back(child.id);
            }
        }
    }
    return related;
}

std::vector<uint32_t> editor::Project::getChildScenes(uint32_t sceneId) const {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return {};
    }
    std::vector<uint32_t> childSceneIds;
    childSceneIds.reserve(sceneProject->childScenes.size());
    for (const ChildSceneRef& childScene : sceneProject->childScenes) {
        childSceneIds.push_back(childScene.id);
    }
    return childSceneIds;
}

void editor::Project::deleteSceneProject(SceneProject* sceneProject){
    if (sceneProject->scene) {
        editor::getEditorHost().sceneDeleting(sceneProject->id);
    }

    if (sceneProject->sceneRender && !destroying) {
        Camera* editorCam = sceneProject->sceneRender->getCamera();
        if (editorCam) {
            float zoom = 0.0f;
            float walkSpeedOffset = 0.0f;
            if (sceneProject->sceneType == SceneType::SCENE_2D || sceneProject->sceneType == SceneType::SCENE_UI) {
                zoom = static_cast<SceneRender2D*>(sceneProject->sceneRender)->getZoom();
            } else if (sceneProject->sceneType == SceneType::SCENE_3D) {
                walkSpeedOffset = static_cast<SceneRender3D*>(sceneProject->sceneRender)->getWalkSpeedOffset();
            }
            sceneProject->editorCameraState = Stream::encodeEditorCamera(editorCam, zoom, walkSpeedOffset);
        }
    }

    if (sceneProject->scene) {
        if (auto meshSystem = sceneProject->scene->getSystem<MeshSystem>())
            meshSystem->cancelAsyncModelLoads();
    }
    // (not a clone, which has the id of the scene it was made of)
    if (sceneProject->scene && !destroying && jobs::isMainThread() && getScene(sceneProject->id) == sceneProject) TreeDataFile::forgetScene(sceneProject->id);
    std::map<fs::path, std::string> terrainMaps;
    // (a clone whose decode failed goes on its worker: it was never edited)
    if (sceneProject->scene && !destroying && jobs::isMainThread()) terrainMaps = terrainMapsOnlyIn(*this, *sceneProject);

    if (sceneProject->sceneRender)
        delete sceneProject->sceneRender;
    if (sceneProject->scene)
        delete sceneProject->scene;

    sceneProject->sceneRender = nullptr;
    sceneProject->scene = nullptr;
    releaseTerrainMaps(terrainMaps);
    // the pose rigs and animation builds of its models, now that their model data is freed
    pose::PoseRigCache::shared().prune();
    pose::PoseBuildCache::shared().prune();

    sceneProject->mainCamera = NULL_ENTITY;
    sceneProject->defaultCamera = NULL_ENTITY;

    sceneProject->entities.clear();
    sceneProject->selectedEntities.clear();
    sceneProject->missingPrefabs.clear();
}

// Project Settings > Player > Async Loading as the exported game starts with it (GameRunner), so a
// load that stalls the game stalls Play too. What the editor loads meanwhile stays in the background
void editor::Project::Impl::beginPlayLoading() {
    // a host that loads in the call (a test) keeps doing so
    if (!Engine::isAsyncLoading()) return;
    Engine::setAsyncLoadingOutsideGame(true);
    Engine::setAsyncLoading(loadingSettings.asyncLoading);
}

void editor::Project::Impl::endPlayLoading() {
    // a game may have turned it off
    Engine::setAsyncLoading(true);
    Engine::setAsyncLoadingOutsideGame(false);
}

void editor::Project::Impl::resetEngineConfigs(bool executeViewChanged) {
    Engine::setScalingMode(Scaling::NATIVE);
    Engine::setDefaultTextureFilter(TextureFilter::LINEAR);
    // edit-mode scenes on the project default resolve it through the Engine
    Engine::setDefaultCanvasScaler(uiScale);
    Engine::setTextureStrategy(textureStrategy);
    Engine::setMouseCursor(CursorType::ARROW);
    Engine::setMouseMode(MouseMode::NORMAL);
    // a game (or the MCP server) may have changed the game clock and the foliage distance
    Engine::setTimeScale(1.0f);
    // and a hit-stop may still be running (S48)
    ::jasperengine::pixelart::HitStop::reset();
    Engine::resetFoliageDistanceScale();
    Engine::setFixedDeltatime(0.0);
    // Project Settings > Time and Input applied at Play start (and what a game's script changed)
    Engine::setProjectUpdateTime(ProjectSettings::defaultFixedTimestep);
    Engine::setMaxDeltatime(static_cast<float>(ProjectSettings::defaultMaximumDeltaTime));
    Engine::setSmoothStartFrames(0);
    Engine::setCallTouchInMouseEvent(false);
    Input::setRawMouseDelta(false);
    // a game's VisualEffect.reduceFlashing lasts as long as its Play
    VisualEffect::setReduceFlashing(ProjectSettings::defaultVfxReduceFlashing);
    Engine::setSimulationHeld(false);
    endPlayLoading();
    // T5 R21, R66: a game's choice lasts as long as its Play
    Engine::resetFoliageQuality();
    Engine::resetFoliageDistanceScale();
    // Input is static: no level, edge or delta of the last Play reaches the next
    Input::resetFrameState();
    InputActions::unload();

    if (executeViewChanged) {
        Engine::systemViewChanged();
    }
}

void editor::Project::releaseScenes() {
    impl->resetConfigs();
}

void editor::Project::Impl::deleteScenes() {
    // Prefab Mode ends with the project (what it had unsaved was offered for saving before)
    while (!prefabStages.empty()) {
        popPrefabStage();
    }
    for (auto& sceneProject : scenes) {
        facade().deleteSceneProject(&sceneProject);
        // no steps stay for a scene of the next project with the same id (S24 R23): after the
        // scene, as closeScene, whose teardown cancels the loads its steps wait for
        CommandHandle::remove(sceneProject.id);
    }
    scenes.clear();
}

void editor::Project::Impl::resetConfigs() {
    projectFileSha1.clear();
    recentProjectPath.clear();
    notices = ProjectNotices();
    if (projectFileList) projectFileList->setProject({}, {}, {});
    scriptTexts = ScriptTexts();
    prefabRefsCache.clear();
    shaderKeyPrefabFiles.clear();
    shaderKeyPreviews = ShaderKeyPreviews();
    dropCookSlice();
    cookPass = CookPass();
    cooksLeftBySaves.clear();
    prefabsCookedUnsaved.clear();
    scriptBuildCooks.clear();
    scriptBuildPrefabs = 0;
    // the next project's Excluded Folders come with it (none until then)
    excludedFolders.clear();
    if (!settingsSnapshot) {
        ExcludedFolders::clear();
        watch::setExcludedPredicate({});
    }
    // an old project has no terrain tiers: High everywhere (T3 R51), set again as it loads
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) {
        facade().settings().setTerrainQualityTier(platform, terraincore::TerrainQuality::HIGH);
    }
    terrainQualityWritten = false;
    shipAllTerrainTiers = false;
    compressTerrainLayers = false;
    // a build's settings snapshot owns no documents, scenes or pools
    if (!settingsSnapshot) {
        facade().cook().endTerrainExport();
        // pose animation and clip documents and rigs belong to the project
        PoseAnimationDocument::closeAll();
        AnimationClipDocument::closeAll();
        VatDocument::closeAll();
        // Title Art documents, their scheduled bakes and the renderer's resolver and caches too
        TitleArtDocument::closeAll();
        TitleArtAutoBake::get().reset();
        TitleArtRenderHost::editor().reset();
        // and Visual Effect documents
        vfxedit::VisualEffectDocuments::closeAll();
        // the Inspector's asset was a file of the old project
        inspectedAsset.clear();
        PoseRigProvider::clear();
        // and the offscreen renderers render_pose_animation keeps of its models
        PoseSheetRenderer::clearShared();

        // Prefab Mode ends with the project (what it had unsaved was offered for saving before)
        while (!prefabStages.empty()) {
            popPrefabStage();
        }

        // vertex colors' queued writes land, and their live values and remap issues go (V1 R8)
        releaseVertexColorFiles();
        // and what is known of the terrain maps' files: the next project reads its own
        TerrainMapPersistence::get().endSession();
        EditedAssetFiles::get().clear();

        deleteScenes();
        unresolvedScenes.clear();
        unresolvedSceneStates.clear();
        prefabAssets.clear();
        standalonePrefabs.clear();
        editor::getEditorHost().resetLastActivatedScene();

        // A project may be closed, edited externally, then reopened in the same editor
        // process. Do not carry its dependency snapshots or compiled custom data across
        // that boundary.
        editor::ShaderBuilder::invalidateCustomShaders();
        // the pose rigs of its models (the next project may have files of the same names)
        pose::PoseRigCache::shared().clear();
        // and the animation builds shared on them
        pose::PoseBuildCache::shared().clear();

        // Scenes are gone: drop unreferenced pool assets from the previous project.
        // Keep entries still held by the editor/engine (fonts, active shaders, etc.).
        Engine::clearUnusedPools();
        // and its custom shaders' ids: the next project's names are its own
        ShaderPool::clearCustomShaders();
    }

    // Reset state
    name = "";
    canvasWidth = ProjectSettings::defaultCanvasWidth;
    canvasHeight = ProjectSettings::defaultCanvasHeight;
    scalingMode = ProjectSettings::defaultScalingMode;
    uiScale = CanvasScalerSettings();
    if (!settingsSnapshot) Engine::setDefaultCanvasScaler(uiScale);
    textureStrategy = ProjectSettings::defaultTextureStrategy;
    vsyncEnabled = ProjectSettings::defaultVSyncEnabled;
    facade().settings().setDynamicBatching(ProjectSettings::defaultDynamicBatching);
    // before the shadow tiers below, whose defaults follow it
    facade().settings().setPlatformDefaults(PlatformDefaultsMode::PER_PLATFORM);
    facade().settings().setAtmosphereQuality(ProjectSettings::defaultAtmosphereQuality);
    facade().settings().setFoliageQuality(ProjectSettings::defaultFoliageQuality, false);
    facade().settings().setFoliageDistanceScale(ProjectSettings::defaultFoliageDistanceScale);
    playerLogging = PlayerLoggingSettings();
    inputActionsAsset.clear();
    facade().settings().setInputDeadzone(ProjectSettings::defaultInputDeadzone);
    simulateTouchFromMouse = false;
    dragThreshold.reset();
    linuxTouch = LinuxTouch::NotChosen;
    rawMouseDelta = false;
    mouseDeltaDeclared = false;
    fixedTimestep = ProjectSettings::defaultFixedTimestep;
    maximumDeltaTime = ProjectSettings::defaultMaximumDeltaTime;
    smoothStartFrames = 0;
    facade().settings().setGamepadCursorSettings(GamepadCursorSettings());
    playerCrash = PlayerCrashSettings();
    buildMethod = "auto";
    engineLibrary = "auto";
    packContent = false;
    includeTests = false;
    stripEngineCode = true;
    alwaysIncludeModules.clear();
    assetStripping = AssetStrippingSettings();
    targetPlatforms = ProjectSettings::allTargetPlatforms;
    downloadBudgetMB = {};
    spriteAtlasMode = "enabled";
    facade().settings().setHtmlUiMsaaSamples(ProjectSettings::defaultHtmlUiMsaaSamples);
    facade().settings().setPixelsPerUnit(ProjectSettings::defaultPixelsPerUnit);
    facade().settings().setBitmapTextCacheMiB(0);
    facade().settings().setUIDefaultFont("");
    uiKeyboardAvoidance.reset();
    facade().settings().setHtmlUiRenderSettings(HtmlUiRenderSettings());
    facade().settings().setDrawSubmissionSettings(DrawSubmissionSettings());
    facade().settings().setTransitionDefaults(jasperengine::pixelart::TransitionDefaults());
    facade().settings().setDeviceSettings(DeviceSettings());
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++){
        facade().settings().setShadowTier(platform, ShadowTiers::defaultTier(platform));
        facade().settings().setShadowMemoryMiB(platform, 0);
    }
    facade().settings().setLightMode(ProjectSettings::defaultLightMode);
    facade().settings().setThreadingSettings(ThreadingProjectSettings());
    facade().settings().setParticleWorldBudget(0);
    facade().settings().setMaxDecals(ProjectSettings::defaultMaxDecals);
    facade().settings().setParticleQaSettings(ParticleQaSettings());
    facade().settings().setProcMatQaSettings(procmat::ProcMatQaSettings());
    facade().settings().setVfxQaSettings(vfxedit::VfxQaSettings());
    facade().settings().setVfxReduceFlashing(ProjectSettings::defaultVfxReduceFlashing);
    facade().shaders().setShaderCreationSettings(ShaderCreationProjectSettings());
    facade().settings().setSaveGameSettings(SaveGameSettings());
    facade().settings().setSaveFolderId("");
    facade().settings().setWebSaveFolder("");
    facade().settings().setCompiledGameBuilt(false);
    windowMode = ProjectSettings::defaultWindowMode;
    windowWidth = ProjectSettings::defaultWindowWidth;
    windowHeight = ProjectSettings::defaultWindowHeight;
    windowResizable = ProjectSettings::defaultWindowResizable;
    windowTitle = ProjectSettings::defaultWindowTitle;
    windowIcon.clear();
    assetsDir = ProjectSettings::defaultAssetsDir;
    luaDir = ProjectSettings::defaultLuaDir;
    facade().refreshTrustedRoots();
    scriptDirs.clear();
    cxxStandard = ProjectSettings::defaultCxxStandard;
    changedPropertyDefaults = ProjectSettings::defaultChangedPropertyDefaults;
    sharedScriptModules = false;
    physics2DEnabled = ProjectSettings::defaultPhysics2DEnabled;
    physics3DEnabled = ProjectSettings::defaultPhysics3DEnabled;
    runtimeShadersEnabled = ProjectShaders::defaultRuntimeShadersEnabled;
    facade().settings().setMobilePbrTier(ProjectSettings::defaultMobilePbrTier);
    facade().settings().setTagsAndLayers({}, {});
    if (!settingsSnapshot) SortingLayers::reset();
    facade().settings().setLayerCollisionMatrices(allLayersCollide(), allLayersCollide());
    facade().settings().setPhysics3DWorldSettings(Physics3DWorldSettings());
    facade().settings().setPhysicsQuerySettings(PhysicsQuerySettings());
    facade().settings().setPhysics2DNewSceneSettings(Physics2DNewSceneSettings());
    unreadableInputNode.clear();
    inputMigration = InputActionsMigration();
    facade().shaders().setShaderGlobals({});
    packNativeResources = ProjectSettings::defaultPackNativeResources;
    versionControlMetadata = ProjectSettings::defaultVersionControlMetadata;
    // the project's version control ends with it (R11: its revert backups too)
    if (vcsService && !settingsSnapshot) {
        vcsService->close();
        facade().removeVcsBackups();
    }
    if (sceneDiffs) sceneDiffs->clear();
    vcsProjectSettings = VcsProjectSettings();
    shaderOverrides = {};
    sourceCodeExportSettings = {};
    desktopExportSettings = {};
    applicationSettings = {};
    presentationSettings = {};
    webProjectSettings = {};
    linuxProjectSettings = {};
    windowsProjectSettings = {};
    macOSProjectSettings = {};
    iosProjectSettings = {};
    androidProjectSettings = {};
    workspaceMigrationPending = false;
    modelLoaded = false;
    generatedSourcesDirty.store(false);
    selectedScene = NULL_PROJECT_SCENE;
    selectedSceneForProperties = NULL_PROJECT_SCENE;
    startSceneId = NULL_PROJECT_SCENE;
    loadingSettings = {};
    debugSettings = {};
    facade().settings().setTerrainEditorSettings({});
    physicsPlacementSettings = {};
    facade().settings().setNavigationSettings(NavigationProjectSettings());
    facade().settings().setVoxelSettings(VoxelProjectSettings());
    spriteNormalsSettings = {};
    simulateTouch = false;
    inputSchemeOverride = "auto";
    // nothing reloads into a project that is going (S05), nothing cooks for it (S14)
    if (!settingsSnapshot) HotReloadService::get().stopWatching();
    if (TextureCookQueue::get().getProject() == &facade()){
        TextureCookQueue::get().attach(nullptr);
    }
    if (ModelCookQueue::get().getProject() == &facade()){
        ModelCookQueue::get().attach(nullptr);
    }
    if (pixelart::aseprite::AsepriteImporter::get().getProject() == &facade()){
        pixelart::aseprite::AsepriteImporter::get().attach(nullptr);
    }
    if (sprite::SpriteAtlasBuilder::get().getProject() == &facade()){
        sprite::SpriteAtlasBuilder::get().attach(nullptr);
    }
    // what the last load provided before the main loop attached (a load that failed halfway too)
    sprite::SpriteAtlasBuilder::get().releaseSheets(&facade());
    textureSettings = {};
    modelSettings = {};
    inspectedAssets.clear();
    customResolutions.clear();
    assetnames::unwatch(projectPath);
    projectPath.clear();
    if (!settingsSnapshot) {
        SoundEventLibrary::clear();
        AssetMap::setResolver(nullptr);
        PathOnlyGuids::clear();
        DataAsset::setIndexProvider(nullptr);
        jasperengine::pixelart::PixelFxPlayer::setEmberResolver(nullptr);
    }
    waitForAssetScan();
    assetSearchIndex.detach();
    assetLabels.close();
    organisation.close();
    assetIndex.close();
    assetDatabase.close();
    pendingAssetChanges.clear();
    sceneIdsWaiting.clear();
    materialFileLinks.clear();
    tabs.clear();
    projectHistory.clear();
    if (settingsSnapshot) return;
    PlayChangeReview::get().discardAll();

    editor::getEditorHost().updateWindowTitle(name);

    resetEngineConfigs(false);
}

std::vector<editor::SceneScriptSource> editor::Project::Impl::collectAllSceneCppScripts() const {
    std::unordered_set<std::string> uniquePaths;
    std::vector<SceneScriptSource> mergedScripts;

    for (const auto& sceneProject : scenes) {
        for (const auto& script : sceneProject.cppScripts) {
            std::string pathKey = script.path.lexically_normal().generic_string();
            if (!uniquePaths.insert(pathKey).second) {
                continue;
            }

            fs::path sourcePath = script.path;
            if (sourcePath.is_relative()) {
                sourcePath = facade().getProjectPath() / sourcePath;
            }
            if (sourcePath.empty() || !fs::exists(sourcePath)) {
                continue;
            }

            SceneScriptSource merged = script;

            // scene data can predate the last header edit, and only one scene contributes each script
            fs::path headerPath = merged.headerPath;
            if (headerPath.is_relative()) {
                headerPath = facade().getProjectPath() / headerPath;
            }
            if (!merged.headerPath.empty()) {
                if (!fs::exists(headerPath)) {
                    continue;
                }
                merged.properties = toScriptPropertyInfos(ScriptParser::parseScriptProperties(headerPath));
            }

            mergedScripts.push_back(std::move(merged));
        }
    }

    // and the ones of prefabs only scripts instantiate
    appendPrefabCppScripts(mergedScripts, uniquePaths);

    return mergedScripts;
}

void editor::Project::Impl::holdPlayScene(Scene* scene, bool hold) const{
    pauseEngineScene(scene, hold, true);
    // the Animators hold with a paused Play: its frames still update the scene, and an Animator
    // went on advancing while every other animation held (#646). Not in edit mode, where the
    // system's update loads the clips the Inspector and get_animator bind with
    scene->getSystem<AnimatorSystem>()->setPaused(hold);
}

void editor::Project::Impl::pauseEngineScene(Scene* scene, bool pause, bool playHold) const{
    // the scene clock (the water's waves) holds with the bodies; a stopped scene's moves by the
    // Scene view's Always Refresh (updateSceneRender)
    scene->setSceneTimePaused(pause);
    scene->getSystem<PhysicsSystem>()->setPaused(pause);
    // Culling Groups and Simulation Culling evaluate in Play only
    scene->getSystem<CullingSystem>()->setPaused(pause);
    scene->getSystem<ActionSystem>()->setPaused(pause);
    scene->getSystem<PoseAnimatorSystem>()->setPaused(pause);
    scene->getSystem<AudioSystem>()->setPaused(pause);
    // Edit mode: only the previewed (selected) Particle Systems simulate, driven by the editor
    scene->getSystem<ParticleSubsystem>()->setPaused(pause);
    // the fluids hold still in edit mode (the Inspector's preview steps one: FluidSystem::setPreview)
    if (auto fluids = scene->findSystem<FluidSystem>()) fluids->setPaused(pause);
    // lattice tweens and jiggle (followers and offsets still show in edit mode)
    scene->getSystem<LatticeSystem>()->setPaused(pause);
    // Edit mode for the Splines (prefab pieces are GameObjects in Play only), the Voxel Volumes (edit
    // mode edits the asset, Play a copy of it: T6 R6) and the Visual Effects (below): not for a
    // paused Play, which keeps its pieces, its copy and its effects' frame, all held by the game
    // delta of 0 (Engine::setGameTimeHeld). Switched, the pieces were made again and the copy was
    // dropped on Pause, Step and Resume, and the effects were not drawn
    if (!playHold){
        // Spline Animate followers hold still; roads and pieces keep regenerating
        if (auto splines = scene->findSystem<SplineSystem>()) splines->setPaused(pause);
        if (auto voxels = scene->findSystem<VoxelSystem>()) voxels->setPaused(pause);
    }
    // Vertex Animators hold still in edit mode unless their Preview is on
    scene->getSystem<VertexAnimatorSystem>()->setPaused(pause);
    // and Text Effects unless the Inspector previews them (the plain text); a paused Play keeps
    // their pose and goes on from it: held, they started again from 0 on Resume, or not at all
    if (playHold) scene->getSystem<UISystem>()->setTextEffectsPaused(pause);
    else scene->getSystem<UISystem>()->setTextEffectsHeld(pause);
    // and no Button gets selected or scaled by its state (Select On Enable waits for Play)
    scene->getSystem<UISystem>()->setEditMode(pause);
    // Video Players play nothing in edit mode (playOnAwake waits for Play)
    if (auto videos = scene->findSystem<VideoPlayerSystem>()) videos->setPaused(pause);
    // Spring Bones swing in Play only: edit mode keeps the bones the scene saves
    if (auto springs = scene->findSystem<SpringBonesSystem>()) springs->setPaused(pause);
    // Title Art's Live Time runs in Play only (S81 R38) and Edit mode takes the editor's frame budget
    if (auto titles = scene->findSystem<TitleArtSystem>()) titles->setPaused(pause);
    // trails keep no point in edit mode but a dragged GameObject's (TrailSystem's preview)
    if (auto trails = scene->findSystem<TrailSystem>()){
        trails->setPaused(pause);
        if (!pause) trails->clearPreviews();
    }
    // Camera Follow and the Camera Shakers hold in edit mode (the Inspector's shake preview runs)
    scene->getSystem<CameraControlSystem>()->setPaused(pause);
    // the wakes hold with the game (a hull dragged in edit mode leaves none)
    if (auto water = scene->findSystem<WaterInteractionSystem>()) water->setPaused(pause);
    // NavMesh Agents walk in Play only; edit-mode bakes, grids and area volumes are the
    // NavigationEditor's, and queries load the navmesh themselves
    if (auto navigation = scene->findSystem<NavigationSystem>()) navigation->setPaused(pause);
    // only the tile animation clock (S50 R73): the layers keep drawing; a stopped scene's moves
    // while the Scene view's Always Refresh is on (updateSceneRender)
    if (auto tilemaps = scene->findSystem<TilemapSystem>()) tilemaps->setPaused(pause);
    // Level Worlds stream in Play only: in edit mode every Level stays as authored (S106 R60)
    if (auto levels = scene->findSystem<LevelWorldSystem>()) levels->setPaused(pause);
    // Visual Effects play in Play only (Play On Awake, the time a component shows); Edit mode plays
    // only the Inspector's test strip and the Designer's In Context, on the editor's clock
    if (!playHold){
        if (auto effects = scene->findSystem<VfxSystem>()) effects->setPaused(pause);
    }
}

void editor::Project::stopCameraShakePreviews() {
    for (SceneProject* sceneProject : getScenesAndPrefabStages()) {
        if (sceneProject && sceneProject->scene && sceneProject->playState == ScenePlayState::STOPPED) {
            sceneProject->scene->getSystem<CameraControlSystem>()->stopPreview();
        }
    }
}

void editor::Project::Impl::stopVertexAnimatorPreviews() {
    for (SceneProject* sceneProject : facade().getScenesAndPrefabStages()) {
        if (sceneProject && sceneProject->scene && sceneProject->playState == ScenePlayState::STOPPED) {
            sceneProject->scene->getSystem<VertexAnimatorSystem>()->stopPreviews();
        }
    }
}

bool editor::Project::Impl::namesOtherEngineLibrary() const {
    const fs::path project = facade().getProjectPath();
    std::vector<fs::path> roots = {project};
    for (const fs::path& dir : facade().scripts().getBuildScriptDirs()) {
        const fs::path root = (dir.is_absolute() ? dir : project / dir).lexically_normal();
        const fs::path inside = root.lexically_relative(project.lexically_normal());
        if (inside.empty() || *inside.begin() == "..") roots.push_back(root);
    }
    return engineapi::projectNamesOtherLibrary(roots, project / "CMakeLists.txt", FileUtils::getEngineDir(),
                                               engineapi::includedLibraries(Generator::engineApiIncludeDirs()));
}

void editor::Project::Impl::syncEngineApi(const std::function<void()>& progress) {
    const fs::path internal = facade().getProjectInternalPath();
    const fs::path engineApiDest = internal / "engine-api";
    const std::set<std::string> libraries = engineapi::includedLibraries(Generator::engineApiIncludeDirs());
    // a vendored SDK bundle: only the Apple exports use it, and they read the engine folder
    const engineapi::SyncStats stats = engineapi::sync(
        FileUtils::getEngineDir(), engineApiDest, internal / "engine-api.sync", isEngineApiSkippedDir,
        [&](const fs::path& relPath) { return engineapi::isApiFile(relPath, engineApiHasEveryLibrary ? nullptr : &libraries); }, progress);
    Out::info("Synced engine API in project: %s (%d files updated, %d read, %d unchanged since the last sync, %d removed)",
              engineApiDest.string().c_str(), stats.updated, stats.read, stats.skipped, stats.removed);
}

void editor::ProjectScripts::ensureEngineLibraryHeaders() {
    std::lock_guard<std::mutex> lock(impl->engineApiMutex);
    if (impl->engineApiHasEveryLibrary || !getEditorHost().shouldSyncEngineApi() || !impl->namesOtherEngineLibrary()) return;
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    impl->engineApiHasEveryLibrary = true;
    try {
        impl->syncEngineApi({});
    } catch (const std::exception& e) {
        impl->engineApiHasEveryLibrary = false;
        Out::error("Failed to copy engine API: %s", e.what());
    }
}

void editor::Project::Impl::copyEngineApiToProject() {
    // the engine API snapshot and tooling live in the editor's internal folder (an MCP call's
    // deny-by-default guard refuses it otherwise: util/SafeWrite.h, EditorInternal)
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    // Lua API stubs and LSP configuration (lua-language-server, clangd) next to the snapshot.
    // Written even when the engine folder is missing or the copy fails: the stubs are built
    // into the editor.
    auto writeTooling = [this]() {
        Generator::writeEditorTooling(facade().getProjectPath(), facade().getProjectInternalPath(), facade().settings().getCxxStandard(), facade().scripts().getBuildScriptDirs());
        Generator::writeLuaScriptStubs(facade().getProjectPath(), facade().getProjectInternalPath());
    };
    try {
        std::filesystem::path engineApiSource = FileUtils::getEngineDir();

        if (!std::filesystem::exists(engineApiSource)) {
            Out::warning("engine folder not found at: %s", engineApiSource.string().c_str());
            writeTooling();
            return;
        }

        // Create internal path if it doesn't exist
        if (!std::filesystem::exists(facade().getProjectInternalPath())) {
            std::error_code internalError;
            FileUtils::createDirectories(facade().getProjectInternalPath(), internalError);
        }

        editor::getEditorHost().reportLoadingProgress("Syncing engine API...");
        // the MCP tests of calls that arrive while a project loads hold the load open here
        static const int testDelayMs = []() {
            const char* value = std::getenv("JASPER_TEST_PROJECT_LOAD_DELAY_MS");
            return value ? std::max(0, std::atoi(value)) : 0;
        }();
        for (const auto heldUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(testDelayMs);
             std::chrono::steady_clock::now() < heldUntil;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            editor::getEditorHost().reportLoadingProgress();
        }

        engineApiHasEveryLibrary = namesOtherEngineLibrary();
        syncEngineApi([]() { editor::getEditorHost().reportLoadingProgress(); });

    } catch (const std::exception& e) {
        Out::error("Failed to copy engine API: %s", e.what());
    }
    writeTooling();
}

void editor::Project::Impl::finalizeStart(SceneProject* mainSceneProject, std::vector<PlayRuntimeScene>& runtimeScenes) {
    std::vector<uint32_t> activeSceneIds;
    if (mainSceneProject) {
        collectStartActiveScenes(mainSceneProject->id, activeSceneIds);
    }

    for (auto& entry : runtimeScenes) {
        SceneProject* sceneProject = runtimeOf(entry);
        if (!sceneProject || !sceneProject->scene) {
            continue;
        }

        if (!entry.initialized) {
            prepareRuntimeScene(entry);
        }

        bool isActiveScene = std::find(activeSceneIds.begin(), activeSceneIds.end(), entry.sourceSceneId) != activeSceneIds.end();
        if (sceneProject != mainSceneProject && isActiveScene) {
            Engine::addSceneLayer(sceneProject->scene);
        }
    }
    // a DontDestroyOnLoad in these scenes' init made the persistent scene before they were
    // layers: it goes back above them, as after an exported game's first load (#1081)
    SceneManager::restackPersistentScene();

    // A GameObject of a child scene selected when Play starts stays selected, now the
    // running copy of it, as Unity keeps the selection into Play mode
    for (const auto& entry : runtimeScenes) {
        SceneProject* runtime = runtimeOf(entry);
        if (!entry.ownedRuntime || !runtime || !runtime->scene || runtime->id == entry.sourceSceneId) {
            continue;
        }
        if (selectedSceneForProperties != entry.sourceSceneId || !Engine::isSceneRunning(runtime->scene)) {
            continue;
        }
        SceneProject* sourceScene = facade().getScene(entry.sourceSceneId);
        if (!sourceScene) {
            continue;
        }
        std::vector<Entity> carried;
        for (Entity entity : sourceScene->selectedEntities) {
            if (std::find(runtime->entities.begin(), runtime->entities.end(), entity) != runtime->entities.end()) {
                carried.push_back(entity);
            }
        }
        if (carried.empty()) {
            continue;
        }
        sourceScene->selectedEntities.clear();
        sourceScene->needUpdateRender = true;
        runtime->selectedEntities = carried;
        runtime->needUpdateRender = true;
        selectedSceneForProperties = runtime->id;
    }

    Engine::pauseGameEvents(false);
    Engine::onViewLoaded.call();
    Engine::systemViewChanged();

    if (mainSceneProject) {
        mainSceneProject->playState = ScenePlayState::PLAYING;
        mainSceneProject->needUpdateRender = true;
        editor::getEditorHost().requestScenePlayFocus(mainSceneProject->id);
        editor::getEditorHost().resetLastActivatedScene();
        Out::success("Scene '%s' started", mainSceneProject->name.c_str());
    }
}

// Authored, alive before Play, or foliage chunks that MeshSystem streams in while playing
static std::set<Entity> getPlayKeptEntities(const editor::SceneProject* sceneProject) {
    Scene* scene = sceneProject->scene;

    std::set<Entity> keep = sceneProject->playStateEntities;
    keep.insert(sceneProject->entities.begin(), sceneProject->entities.end());

    auto meshSystem = scene->getSystem<MeshSystem>();
    auto terrains = scene->getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < terrains->size(); i++) {
        const std::vector<Entity> foliage = meshSystem->getFoliageEntities(terrains->getEntity(i));
        keep.insert(foliage.begin(), foliage.end());
    }
    // what splines generate is SplineSystem's: it creates and destroys it (also in Play)
    if (std::shared_ptr<SplineSystem> splines = scene->findSystem<SplineSystem>()) {
        auto splineArray = scene->getComponentArray<SplineComponent>();
        for (size_t i = 0; i < splineArray->size(); i++) {
            const std::vector<Entity> generated = splines->getGeneratedEntities(splineArray->getEntity(i));
            keep.insert(generated.begin(), generated.end());
        }
    }
    // and a Voxel Volume's chunks are VoxelSystem's, which keeps them across Play (T6 R6)
    if (std::shared_ptr<VoxelSystem> voxels = scene->findSystem<VoxelSystem>()) {
        auto volumes = scene->getComponentArray<VoxelVolumeComponent>();
        for (size_t i = 0; i < volumes->size(); i++) {
            const std::vector<Entity> chunks = voxels->getGeneratedEntities(volumes->getEntity(i));
            keep.insert(chunks.begin(), chunks.end());
        }
    }

    // The Scene view's own gizmos and icons (SceneRender::overlay) are made when first needed,
    // also while the game plays or between the play snapshot and the first frame; they are the
    // editor's, which keeps pointers to them
    auto renderSystem = scene->getSystem<RenderSystem>();
    for (Entity entity : scene->getEntityList()) {
        if (renderSystem->isEditorOverlay(entity)) {
            keep.insert(entity);
        }
    }

    return keep;
}

// Engine cameras live in the system range, so only user entities count as made by the game
std::vector<Entity> editor::Project::getPlayCreatedEntities(const SceneProject* sceneProject) const {
    if (!sceneProject || !sceneProject->scene ||
        (sceneProject->playState != ScenePlayState::PLAYING && sceneProject->playState != ScenePlayState::PAUSED)) {
        return {};
    }

    const std::set<Entity> keep = getPlayKeptEntities(sceneProject);

    // what its documents made for themselves (a <particle-system>'s prefab) is not the game's
    UIDocumentSystem* documents = sceneProject->scene->findSystem<UIDocumentSystem>().get();
    std::vector<Entity> created;
    for (Entity entity : sceneProject->scene->getEntityList()) {
        if (entity > EntityManager::lastSystemEntity() && keep.count(entity) == 0 && !(documents && documents->isRuntimeEntity(entity))) {
            created.push_back(entity);
        }
    }

    return created;
}

// Entities a script spawns while playing are not in the editor list, so without this they
// stay alive after Stop: drawn in the viewport but no longer reachable from the Hierarchy.
void editor::Project::Impl::destroyPlayCreatedEntities(SceneProject* sceneProject) {
    Scene* scene = sceneProject->scene;

    // Stop's restore: only what was alive before Play stays. GameObjects an edit made while
    // playing are tracked, yet go too (their steps go with the play session; Play Mode
    // Changes can make them again)
    std::set<Entity> keep = getPlayKeptEntities(sceneProject);
    if (!sceneProject->playStateEntities.empty()) {
        for (Entity entity : sceneProject->entities) {
            if (!sceneProject->playStateEntities.count(entity)) keep.erase(entity);
        }
    }

    for (Entity entity : scene->getEntityList()) {
        // an owner's removal can destroy other entities in this list
        if (keep.count(entity) == 0 && scene->isEntityCreated(entity)) {
            scene->destroyEntity(entity);
        }
    }
    sceneProject->entities.erase(std::remove_if(sceneProject->entities.begin(), sceneProject->entities.end(),
        [scene](Entity entity) { return !scene->isEntityCreated(entity); }), sceneProject->entities.end());
}

bool editor::Project::restorePlaySnapshot(SceneProject* sceneProject) {
    if (!sceneProject) {
        return false;
    }
    if (!sceneProject->scene || !sceneProject->playStateSnapshot || sceneProject->playStateSnapshot.IsNull()) {
        sceneProject->playPrefabState = PlayPrefabState();
        return false;
    }
    Stream::decodeScene(sceneProject->scene, sceneProject->playStateSnapshot["scene"]);
    sceneProject->scene->setSSAODebug(sceneProject->playStateSnapshot["editSSAODebug"].as<bool>(false));

    // entities are still live, so the decode also removes components added during play
    auto entitiesNode = sceneProject->playStateSnapshot["entities"];
    size_t insertAt = 0;
    for (const auto& entityNode : entitiesNode) {
        // a Mesh Play left as it was, moved or not, is kept: decoding it reloads it at the next frame
        std::vector<Entity> restored = Stream::decodeEntity(entityNode, sceneProject->scene, nullptr, nullptr, sceneProject, NULL_ENTITY, false, true, nullptr, true);

        // A script can destroy entities while playing and the decode recreates them, but
        // only the tracked list makes them visible to the editor again
        for (Entity entity : restored) {
            // Decoding a changed size or position marks it as a manual edit. The snapshot already
            // holds the offsets. Recomputing them from its project-sized rect in the Game view
            // would bake the difference between the two canvases into the next save.
            if (auto* layout = sceneProject->scene->findComponent<RectTransformComponent>(entity)) {
                layout->needUpdateAnchorOffsets = false;
            }
            auto it = std::find(sceneProject->entities.begin(), sceneProject->entities.end(), entity);
            if (it != sceneProject->entities.end()) {
                insertAt = std::distance(sceneProject->entities.begin(), it) + 1;
                continue;
            }

            insertAt = std::min(insertAt, sceneProject->entities.size());
            sceneProject->entities.insert(sceneProject->entities.begin() + insertAt, entity);
            insertAt++;
        }
    }

    // A GameObject a script destroyed (GameObject.destroy) comes back at the end of its
    // parent's branch: siblings go back to the snapshot's order
    Scene* scene = sceneProject->scene;
    std::function<void(const YAML::Node&)> restoreOrder = [&](const YAML::Node& list) {
        if (!list || !list.IsSequence()) {
            return;
        }
        Entity previous = NULL_ENTITY;
        for (const auto& node : list) {
            if (!node.IsMap() || !node["entity"]) {
                continue;
            }
            const Entity entity = node["entity"].as<Entity>();
            if (!scene->isEntityCreated(entity) || !scene->findComponent<Transform>(entity)) {
                continue;
            }
            if (previous != NULL_ENTITY) {
                auto transforms = scene->getComponentArray<Transform>();
                if (transforms->getIndex(entity) < transforms->getIndex(previous)) {
                    scene->moveChildToIndex(entity, scene->findBranchLastIndex(previous) + 1);
                }
            }
            previous = entity;
            restoreOrder(node["children"]);
        }
    };
    restoreOrder(entitiesNode);

    impl->destroyPlayCreatedEntities(sceneProject);

    deselectDestroyedEntities(sceneProject);

    // snapshot decode leaves camera-linked textures unresolved (no framebuffer)
    CameraTextureLink::resolve(sceneProject->scene);

    // Clear the snapshot
    sceneProject->playStateSnapshot = YAML::Node();
    sceneProject->playStateEntities.clear();

    // The prefab instances' bookkeeping goes back with them: an override recorded, a
    // GameObject removed or added while playing does not outlive Play
    prefabs().restorePlayPrefabState(sceneProject);
    return true;
}

void editor::Project::Impl::collectPlayShaderKeys(PlaySession& session, const std::vector<PlayRuntimeScene>& entries, bool atStop) {
    // the build's prefabs, gathered once for every scene
    std::unique_ptr<ShaderKeyPrefabs, void (*)(ShaderKeyPrefabs*)> prefabs(nullptr, [](ShaderKeyPrefabs*) {});
    if (atStop) prefabs = facade().shaders().gatherShaderKeyPrefabs();
    for (const PlayRuntimeScene& entry : entries) {
        const uint32_t owner = entry.persistent ? session.mainSceneId : entry.sourceSceneId;
        if (owner == NULL_PROJECT_SCENE) continue;
        SceneProject* sceneProject = runtimeOf(entry);
        if (!sceneProject || !sceneProject->scene) continue;
        ProjectShaders::PlayedShaderKeys keys;
        facade().shaders().collectSceneShaderKeys(sceneProject, keys.drawn, true);
        if (prefabs) facade().shaders().collectPlayedShaderKeys(sceneProject, keys.reachable, *prefabs);
        std::scoped_lock lock(playSessionMutex);
        ProjectShaders::PlayedShaderKeys& played = session.playShaderKeys[owner];
        played.drawn.insert(keys.drawn.begin(), keys.drawn.end());
        played.reachable.insert(keys.reachable.begin(), keys.reachable.end());
    }
}

void editor::Project::Impl::finalizeStop(SceneProject* mainSceneProject, std::vector<PlayRuntimeScene> runtimeScenes,
                                   const std::map<uint32_t, ProjectShaders::PlayedShaderKeys>& playShaderKeys) {
    // what each played scene drew with, by the editor scene it ran for: the warm-up list's, once
    // every scene is back to its edit-time state
    std::map<uint32_t, ProjectShaders::PlayedShaderKeys> discoveredKeys;
    // before the snapshots are decoded: textures made from here on are edit-mode ones (S42 R3)
    Engine::setDefaultTextureFilter(TextureFilter::LINEAR);

    for (const auto& entry : runtimeScenes) {
        SceneProject* sceneProject = runtimeOf(entry);
        if (!sceneProject || !sceneProject->scene) {
            continue;
        }

        if (entry.ownedRuntime) {
            // What was selected in the copy is selected again in the scene it copied, as
            // far as that scene has it loaded and the GameObject existed before Play (like
            // Unity after Play mode)
            const uint32_t runtimeId = sceneProject->id;
            if (runtimeId != entry.sourceSceneId && selectedSceneForProperties == runtimeId) {
                SceneProject* sourceScene = findScene<SceneProject>(entry.sourceSceneId);
                std::vector<Entity> restored;
                if (sourceScene && sourceScene->scene) {
                    for (Entity entity : sceneProject->selectedEntities) {
                        if (std::find(sourceScene->entities.begin(), sourceScene->entities.end(), entity) != sourceScene->entities.end()) {
                            restored.push_back(entity);
                        }
                    }
                }
                if (!restored.empty()) {
                    sourceScene->selectedEntities = restored;
                    sourceScene->needUpdateRender = true;
                    selectedSceneForProperties = entry.sourceSceneId;
                }
            }
            sceneProject->selectedEntities.clear();
        }

        // What the scene got while playing goes back with the snapshot below, and with it
        // the unsaved mark those edits put on it (as Unity leaves no Play mode change)
        if (!entry.ownedRuntime && sceneProject->playStateSnapshot && !sceneProject->playStateSnapshot.IsNull()) {
            sceneProject->isModified = sceneProject->playStateModified;
        }

        pauseEngineScene(sceneProject->scene, true);
        // back to editing: Rule layers re-solve on every change again (S106 R33)
        if (auto tilemaps = sceneProject->scene->findSystem<TilemapSystem>()) tilemaps->setEditMode(true);
        // the wakes the game left go with it (paused, the system would hold them in edit mode)
        if (auto water = sceneProject->scene->findSystem<WaterInteractionSystem>()) water->clearWakes();
        facade().applyEditCanvasScale(sceneProject->scene, sceneProject->sceneType, sceneProject->sceneRender);

        // GameObject.destroy calls still pending; what the game made goes with the snapshot
        ObjectManager::forgetScene(sceneProject->scene);
        // the runtime decals and their meshes (system entities the snapshot does not hold)
        RuntimeDecals::clear(sceneProject->scene);

        // Stop scene audio before restoring snapshot to prevent stale SoLoud handles on the next play
        sceneProject->scene->getSystem<AudioSystem>()->stopSceneSounds();
        // what the animators played (and the bone poses they remember) goes with Play
        sceneProject->scene->getSystem<PoseAnimatorSystem>()->resetAnimators();
        // and the Animators' runtimes: parameters, layer weights and states start from the
        // controller's at the next Play (the snapshot below decodes over the live components)
        sceneProject->scene->getSystem<AnimatorSystem>()->resetAnimators();
        sceneProject->scene->getSystem<AnimatorSystem>()->setPaused(false);
        // and the Animation Players (animation clips spec 3.3)
        sceneProject->scene->getSystem<ActionSystem>()->resetPlayers();
        // and the Vertex Animators (vertex animation spec 3.4)
        sceneProject->scene->getSystem<VertexAnimatorSystem>()->resetAnimators();
        // and the camera shakes (their view offsets) and the followers' motion
        sceneProject->scene->getSystem<CameraControlSystem>()->resetAll();
        // and the Video Players: their sources close, playOnAwake runs again at the next Play
        if (auto videos = sceneProject->scene->findSystem<VideoPlayerSystem>()) videos->resetPlayers();
        // and the NavMesh Agents: their crowd poses and destinations would walk the restored
        // Transforms back to where Play left them
        if (auto navigation = sceneProject->scene->findSystem<NavigationSystem>()) navigation->resetAgents();
        // and the bodies, joints and contacts the Play made: the edit-time scene has none
        // (S96 REQ-17), so an edit-time query answers the same after any Play. Before the
        // snapshot decodes over the components, while their body handles are still the live ones
        if (!entry.ownedRuntime) {
            PhysicsSystem* physics = sceneProject->scene->getSystem<PhysicsSystem>().get();
            physics->restartWorlds();
            physics->setEditTime(true);
        }

        // The copy goes with Stop, so its id does too: after the prefab instances the game
        // made in it went (their destroyer finds the copy by that id), before the copy is
        // saved or deleted as its source scene
        if (entry.ownedRuntime) {
            const uint32_t runtimeId = sceneProject->id;
            releasePlayRuntimeId(sceneProject, entry.sourceSceneId);
            discardPlayRuntimeState(runtimeId, entry.sourceSceneId, mainSceneProject ? mainSceneProject->id : NULL_PROJECT_SCENE);
        }

        // The shader keys, while the components are still loaded (the snapshot's restore wipes the
        // loaded state). Stop writes no scene file (S98 REQ-27): they go to the warm-up list below.
        if (entry.sourceSceneId != NULL_PROJECT_SCENE) {
            ProjectShaders::PlayedShaderKeys& playKeys = discoveredKeys[entry.sourceSceneId];
            facade().shaders().collectSceneShaderKeys(sceneProject, playKeys.drawn);
            // and what the session's objects drew with, collected before the scripts went
            if (auto collected = playShaderKeys.find(entry.sourceSceneId); collected != playShaderKeys.end()) {
                playKeys.drawn.insert(collected->second.drawn.begin(), collected->second.drawn.end());
                playKeys.reachable.insert(collected->second.reachable.begin(), collected->second.reachable.end());
            }
        }

        // Play Mode Changes: what was edited while playing, read before the snapshot puts the
        // edit-time scene back (runtime copies have no history)
        if (!entry.ownedRuntime) {
            PlayChangeReview::get().capture(&facade(), sceneProject);
        }

        // Restore snapshot if present
        const bool restoredFromSnapshot = facade().restorePlaySnapshot(sceneProject);
        facade().models().reapplyLinkedMaterialFiles();
        // the restored scene's own Canvas Scaler (a script may have changed it while playing)
        facade().applyEditCanvasScale(sceneProject->scene, sceneProject->sceneType, sceneProject->sceneRender);
        // the fluids too: back to the edit-mode start, not the game's last frame
        restartFluids(sceneProject->scene);
        // and the fog: its blends, runtime profile and script writes were the Play's (the
        // snapshot's decode keeps what it does not hold, docs/specs/S101-vapor.md R43)
        FogScene::resetRuntime(sceneProject->scene);

        sceneProject->playState = ScenePlayState::STOPPED;
        // edited again: its light effects back at time 0 (S105 R4)
        sceneProject->scene->setLightEffectsEditMode(true);
        if (!entry.ownedRuntime) {
            // the edit-time scene itself played (runtime copies have no history)
            CommandHandle::get(sceneProject->id)->endPlaySession(restoredFromSnapshot);
            if (restoredFromSnapshot) {
                PlayChangeReview::get().afterRestore(&facade(), sceneProject);
            } else {
                // nothing was rolled back: the play edits stayed
                PlayChangeReview::get().discard(sceneProject->id);
            }
        }

        Entity cameraEntity = sceneProject->scene->getCamera();
        if (cameraEntity != NULL_ENTITY && sceneProject->scene->isEntityCreated(cameraEntity)) {
            if (CameraComponent* cameraComponent = sceneProject->scene->findComponent<CameraComponent>(cameraEntity)) {
                cameraComponent->needUpdate = true;
            }
        }

        if (sceneProject->sceneRender){
            sceneProject->sceneRender->setPlayMode(false);
        }

        if (sceneProject != mainSceneProject) {
            editor::getEditorHost().enqueueMainThreadTask([this, sceneProject, entry]() {
                Engine::removeScene(sceneProject->scene);

                // Delete runtime clones that aren't opened in the editor.
                if (entry.ownedRuntime) {
                    facade().deleteSceneProject(sceneProject);
                    delete sceneProject;
                }
            });
        }
    }

    facade().shaders().addPlayShaderKeysToWarmup(discoveredKeys);

    // every played scene's sounds and the music stopped, so their voice_stop lines are written
    MusicPlayer::reset();
    facade().endPlayAudioCapture();

    editor::getEditorHost().enqueueMainThreadTask([this]() {
        SceneManager::clearAll();
        PrefabManager::clearAll();
        ObjectManager::clearAll();
        clearPlayPrefabTemplates();
        editor::getEditorHost().resetLastActivatedScene();
        // after the tasks above that delete the runtime scenes: what Play used goes back to the system
        memory::requestHeapTrim();
    });

    resetEngineConfigs(true);

    if (mainSceneProject) {
        Out::success("Scene '%s' stopped", mainSceneProject->name.c_str());
    }
}

fs::path editor::Project::chooseTempProjectDir(const fs::path& tempRoot, const std::string& name,
                                               const std::function<bool(const fs::path&)>& isBusy) {
    fs::path candidate = tempRoot / name;
    for (int counter = 2; isBusy && isBusy(candidate) && counter < 1000; counter++) {
        candidate = tempRoot / (name + " " + std::to_string(counter));
    }
    return candidate;
}

bool editor::Project::createTempProject(std::string projectName, bool deleteIfExists) {
    // each editor its own folder (Doriax 41a2ed0d5): two editors in one would mix their work, and
    // the first Save As would delete it under the other. The first one whose lock is free (a link
    // a reset would leave as it is is skipped); the lock is taken quietly and held as the project's
    std::unique_ptr<io::ScopedFileLock> held;
    const fs::path ownLock = impl->projectLock && impl->projectLock->isLocked() ? impl->projectLock->getPath() : fs::path();
    const fs::path directory = chooseTempProjectDir(std::filesystem::temp_directory_path(), projectName, [&](const fs::path& candidate) {
        std::error_code ec;
        if (watch::isLink(candidate)) return true;
        if (impl->skipProjectLock) return false;
        const fs::path lockFile = Workspace::getUserDirectory(candidate) / "editor.lock";
        if (!ownLock.empty() && lockFile == ownLock) return false;   // this editor's already
        auto lock = std::make_unique<io::ScopedFileLock>(lockFile, io::ScopedFileLock::Mode::Exclusive, false);
        if (lock->getStatus() == io::ScopedFileLock::Status::Busy) return true;
        if (lock->isLocked()) held = std::move(lock);
        return false;
    });
    if (deleteIfExists) {
        // what an earlier session left there, but the lock file this editor holds now
        std::error_code ec;
        const fs::path lockFile = Workspace::getUserDirectory(directory) / "editor.lock";
        std::function<void(const fs::path&)> clear = [&](const fs::path& dir) {
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                const fs::path entry = it->path();
                std::error_code entryEc;
                if (Util::isInsidePath(lockFile, entry) && !watch::isLink(entry)) clear(entry);
                else if (entry != lockFile) fs::remove_all(entry, entryEc);
            }
        };
        if (fs::is_directory(directory, ec)) clear(directory);
    }
    const bool created = impl->createProjectInDirectory(directory, projectName, false);
    if (created && held) {
        impl->projectLock = std::move(held);
    }
    return created;
}

// A temporary project (createTempProject, until Save Project moves it) or one at its
// final place (createProjectAt): the same files either way
bool editor::Project::Impl::createProjectInDirectory(const std::filesystem::path& path, const std::string& projectName, bool deleteIfExists) {
    if (facade().isAnyScenePlaying()) {
        Out::warning("Cannot create a new project while a scene is running or stopping.");
        return false;
    }

    try {
        // The workspace is written from the live model, which resetConfigs() is about
        // to drop, so the outgoing project is flushed first
        if (modelLoaded && !projectPath.empty()) {
            facade().saveWorkspaceFile();
        }
        // the outgoing session ended cleanly (R16): its backups and its lock go
        if (modelLoaded) {
            facade().endProjectSession();
        }

        editor::getEditorHost().prepareForProjectSwitch();

        resetConfigs();
        // a project made now is the same game on every platform; one without the key is older
        PlatformDefaultValues::defaults(PlatformDefaultsMode::EQUAL).apply(facade());
        // its prebuilt iOS and macOS games take Player's identifier; one without the key keeps the one it shipped with
        facade().settings().getApplicationSettings().identifierOnApple = true;
        // and keeps its scenes' script property values when a default changes (old files follow)
        changedPropertyDefaults = ProjectSettings::newProjectChangedPropertyDefaults;
        // and how its web build behaves: without the keys the canvas was see-through once, a notch of
        // the wheel is 4, dense screens get a picture the browser enlarges and edges its antialiasing
        webProjectSettings.transparentCanvas = false;
        webProjectSettings.oneStepPerWheelNotch = true;
        webProjectSettings.maxPixelRatio = WebProjectSettings::NEW_PROJECT_MAX_PIXEL_RATIO;
        webProjectSettings.canvasAntialiasing = false;
        // Clear the last project path in settings when creating a new temp project (a
        // project elsewhere becomes it when saved below); a tool's process leaves the user's alone
        if (editor::getEditorHost().recordsRecentProjects()) {
            AppSettings::setLastProjectPath(std::filesystem::path());
        }

        projectPath = path;
        facade().refreshTrustedRoots();
        facade().settings().setCompressTerrainLayers(true);
        facade().settings().applyNewProjectSaveLocation();
        // and draws its textures in full colour on the web: only the project cuts them to 16 bits
        TextureProjectSettings newTextures = facade().settings().getTextureSettings();
        newTextures.lowMemoryFallback = TextureProjectSettings::newProjectLowMemoryFallback;
        facade().settings().setTextureSettings(newTextures);
        // and with a mouse look that is the same in every window (old files keep Canvas Units)
        facade().settings().setRawMouseDelta(true);
        // PlayerPrefs are the project's (.jasperengine/user/rundata): read from the new one
        UserSettingsStore::instance().unload();
        // and the SaveGame slots (rundata/saves): the store flushes and opens the new folder
        if (savegame::SaveGameStore* saves = savegame::SaveGameStore::existing()) saves->reset();
        fs::path projectFile = projectPath / "project.yaml";

        // Set the project name so libName (used for the generated CMake target
        // and project()) is populated. Without this a freshly created temp
        // project has an empty name, producing an invalid CMakeLists.txt.
        facade().setName(projectName);
        facade().settings().applyNewProjectWebSaveFolder(projectName);

        if (deleteIfExists && fs::exists(projectPath)) {
            fs::remove_all(projectPath);
        }

        if (!std::filesystem::exists(projectFile)) {
            // a file in its place is no project folder: nothing could be saved there. Asked after
            // the creation, not before it: create_directories says false for a folder another
            // writer made since a check, and the new project then refused its own folder
            std::error_code folderEc;
            std::filesystem::create_directories(projectPath, folderEc);
            if (!std::filesystem::is_directory(projectPath, folderEc)) {
                throw std::runtime_error(FileUtils::pathToGenericUtf8(projectPath) + " is not a folder");
            }
            Out::info("Created project directory: \"%s\"", projectPath.string().c_str());
            // S98 REQ-36: Unity's layout, the project's assets and its Lua scripts in folders of
            // their own (a project.yaml without the keys still means "."); the MCP test harness
            // keeps the flat layout its tests are written against (JASPER_TEST_FLAT_NEW_PROJECT)
            const char* flat = std::getenv("JASPER_TEST_FLAT_NEW_PROJECT");
            if (!flat || std::strcmp(flat, "1") != 0) {
                assetsDir = ProjectSettings::newProjectAssetsDir;
                luaDir = ProjectSettings::newProjectLuaDir;
                std::error_code dirError;
                FileUtils::createDirectories(projectPath / assetsDir, dirError);
                FileUtils::createDirectories(projectPath / luaDir, dirError);
                // S98 D3: and it ships what its build references (a project.yaml without the key
                // ships every asset)
                assetStripping.mode = AssetStrippingMode::ReferencedOnly;
                // and every finger of a Linux touch screen plays (a project.yaml without the key: the
                // first one is the mouse)
                linuxTouch = LinuxTouch::Touches;
                // and shows the whole canvas on every screen
                facade().settings().setScalingMode(ProjectSettings::newProjectScalingMode);
            }
            // a tap that trembles stays a tap on every screen (a project.yaml without the key measures
            // in UI units, and is asked: ProjectNotices)
            dragThreshold = ProjectSettings::newProjectDragThreshold;
            facade().refreshTrustedRoots();   // the folder exists now

            // a new project is locked like an opened one (R10); the editor's own temporary
            // project is not (each editor remakes it)
            if (!facade().isEditorTempProject() && !takeProjectLock(projectPath)) {
                return false;
            }

            // Inherit the compiler chosen in a previous session so new temp projects
            // don't silently fall back to the Default toolchain every time. Drop a
            // stale compiler path that no longer exists on disk.
            {
                LocalBuildSettings build;
                build.cCompiler = AppSettings::getLastCMakeCCompiler();
                build.cxxCompiler = AppSettings::getLastCMakeCxxCompiler();
                build.generator = AppSettings::getLastCMakeGenerator();
                if (!build.cxxCompiler.empty() && !fs::exists(build.cxxCompiler)) {
                    build = LocalBuildSettings();
                }
                if (!build.cCompiler.empty() || !build.cxxCompiler.empty() || !build.generator.empty()) {
                    AppSettings::setBuildSettings(projectFile, build);
                }
            }

            // Fresh projects resolve fork manifests through the same project-relative
            // reader as opened projects, including after the assets directory changes.
            installShaderForkReader(&facade());

            modelLoaded = true;
            // a project this version creates keeps its binaries in Git LFS (R21)
            vcsProjectSettings.lfs = true;
            // and its scenes sweep fast bodies against chains and against each other (owner decision
            // 2026-12-05): every scene it makes, the first one below included
            facade().settings().setPhysics2DNewSceneSettings({true, true});
            // ... and moves the image so the on-screen keyboard does not cover the field being typed in
            facade().settings().setUIKeyboardAvoidance(true);
            // ... and places a model of many clips without an Animation entity per clip (S77 R38)
            modelSettings.animationEntities = AnimationEntitiesMode::Auto;
            // ... and keeps the node hierarchy of the models placed in it (S94 F44)
            modelSettings.preserveHierarchyForNewModels = true;
            // ... and imports an FBX of one top node as Unity does, that node the model's own
            // GameObject (S94 F51)
            modelSettings.collapseSingleRoot = true;
            FbxImporter::setDefaultCollapsesSingleRoot(true);
            // ... and ships at a sane level (S38 R8): a Master true-peak limiter, the linear output
            // stage that lets its ceiling hold at the device, the ambient iOS session
            {
                std::string audioError;
                if (AudioMixerDocument::writeNewProjectMixer(facade().getAssetsPath(), &audioError)) {
                    facade().settings().setAudioSettings(AudioMixerDocument::newProjectAudioSettings());
                } else {
                    Out::warning("%s", audioError.c_str());
                }
            }
            // ... and loads assets in the background, in Play and exported (off without the key)
            loadingSettings.asyncLoading = loadingSettings.asyncLoadingChosen = true;
            facade().openAssetDatabase();
            if (watchFiles) HotReloadService::get().startWatching(facade());
            startProjectFileList();
        // the project's editor menus (a text scan of its Editor folders: no project code runs)
        EditorScripts::get().scan(&facade());
            facade().saveProject();
            if (watchFiles) facade().startVersionControl();
            facade().createNewScene("New Scene", SceneType::SCENE_3D);
            copyEngineApiToProject();
        } else {
            Out::info("Project directory already exists: \"%s\"", projectPath.string().c_str());
            // the temporary project is one directory for all editors: another may hold its lock
            if (!facade().loadProject(projectPath)) {
                editor::getEditorHost().updateResourcesPath();
                return false;
            }
        }

        editor::getEditorHost().updateResourcesPath();

    } catch (const std::exception& e) {
        Out::error("Failed to create project: %s", e.what());
        // prepareForProjectSwitch() suspends background resource work.
        // Always release that suspension even when project creation fails.
        editor::getEditorHost().updateResourcesPath();
        return false;
    }

    return true;
}

bool editor::Project::saveProject(bool userCalled, std::function<void()> callback) {
    if (isTempProject() && userCalled) {
        editor::getEditorHost().registerProjectSaveDialog([callback](bool saved) {
            if (saved && callback) callback();
        });
        return true;
    }

    bool saveret = saveProjectToPath(impl->projectPath);

    if (callback) {
        callback();
    }

    return saveret;
}

namespace {

    // Line endings aside: another program that changes them alone (git's autocrlf) loses nothing by a
    // save, which keeps them (FileUtils::withLineEndings). Empty when the file cannot be read
    std::string projectYamlSha1(std::string text) {
        for (size_t at = text.find("\r\n"); at != std::string::npos; at = text.find("\r\n", at)) {
            text.erase(at, 1);
        }
        return editor::DocumentFiles::sha1(text);
    }
    std::string projectYamlFileSha1(const fs::path& file) {
        std::string bytes;
        return editor::DocumentFiles::readBytes(file, bytes) ? projectYamlSha1(std::move(bytes)) : std::string();
    }

}

bool editor::Project::isProjectFileReplaced() const {
    if (impl->projectFileSha1.empty()) {
        return false;
    }
    // (one that is gone is written again; one that is there and cannot be read may hold anything)
    const fs::path file = impl->projectPath / "project.yaml";
    std::error_code ec;
    return fs::is_regular_file(file, ec) && projectYamlFileSha1(file) != impl->projectFileSha1;
}

bool editor::Project::saveProjectAfterScene() {
    ensureStartScene();
    return saveProject() || isProjectFileReplaced();
}

void editor::Project::keepProjectFile() {
    if (!impl->projectPath.empty()) {
        impl->projectFileSha1 = projectYamlFileSha1(impl->projectPath / "project.yaml");
    }
}

namespace {

    // project.yaml's text with these lines added at its end, every other byte as it was; empty when the file has a
    // form (a flow map, one of the keys already there) they cannot be added to
    std::string withRootKeys(const std::string& text, const std::vector<std::pair<std::string, std::string>>& added) {
        std::string out = text;
        if (!out.empty() && out.back() != '\n') out += '\n';
        for (const auto& [key, value] : added) out += key + ": " + value + "\n";
        try {
            const YAML::Node before = YAML::Load(text);
            const YAML::Node after = YAML::Load(out);
            bool good = after.IsMap() && after.size() == before.size() + added.size();
            for (const auto& [key, value] : added) good = good && !before[key] && after[key].as<std::string>("") == YAML::Load(value).as<std::string>();
            if (good) return out;
        } catch (const YAML::Exception&) {
        }
        return std::string();
    }

}

bool editor::Project::storeSaveFolder(const std::string& id, bool fromName, bool compiled) {
    std::vector<std::pair<std::string, std::string>> added;
    const bool newFolder = settings().getSaveFolderId().empty();
    if (newFolder) {
        settings().setSaveFolderId(id, fromName);
        added.emplace_back("saveFolder", "\"" + id + "\"");
        if (fromName) added.emplace_back("saveFolderFromName", "true");
    }
    if (compiled && !settings().isCompiledGameBuilt()) {
        settings().setCompiledGameBuilt(true);
        added.emplace_back("compiledGameBuilt", "true");
    }
    // (what a compiled build left is only for a reminder)
    return impl->storeRootKeys(added, newFolder ? "The save folder \"" + id + "\"" : "") && newFolder;
}

bool editor::Project::storeWebSaveFolder(const std::string& id, const std::string& before) {
    settings().setWebSaveFolder(id, before);
    std::vector<std::pair<std::string, std::string>> added = {{"webSaveFolder", "\"" + id + "\""}};
    if (!before.empty()) added.emplace_back("webSaveFolderBefore", "\"" + before + "\"");
    return impl->storeRootKeys(added, "The name \"" + id + "\" of the web game's saves");
}

bool editor::Project::Impl::storeRootKeys(const std::vector<std::pair<std::string, std::string>>& added, const std::string& what) {
    if (added.empty() || projectPath.empty() || settingsSnapshot) return false;
    const fs::path file = projectPath / "project.yaml";
    const auto notStored = [&](const std::string& why) {
        if (!what.empty())
            Out::warning("%s is not in project.yaml yet, so a later change of the identifier or the name would give the game another one: "
                         "save the project (File > Save Project). %s", what.c_str(), why.c_str());
        return false;
    };
    std::string text;
    if (facade().isProjectFileReplaced() || !DocumentFiles::readBytes(file, text)) return notStored("Another program changed the file, or it cannot be read.");
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    text = withRootKeys(text, added);
    if (text.empty()) return notStored("No line can be added to it.");
    // the editor's own project.yaml, as saveProjectFile writes it
    safewrite::EditorInternal ownProjectFile(file);
    const io::WriteResult written = DocumentFiles::write(file, FileUtils::withLineEndings(file, text));
    if (!written.ok()) return notStored(written.message);
    projectFileSha1 = projectYamlSha1(text);
    return true;
}

bool editor::Project::Impl::refuseReplacedProjectFile() {
    if (!facade().isProjectFileReplaced()) {
        return false;
    }
    refusedProjectFileSaves++;
    HotReloadService::get().noteProjectFileChange();
    Out::warning("project.yaml not saved: another program changed it since it was read, or it cannot be read now. Choose Reload or Keep Mine in the "
                 "Scene view (over MCP: open_project reads it again, save_project allow_data_loss writes over it).");
    return true;
}

bool editor::Project::saveProjectFile(DegradedSavePolicy policy, SaveResult* outcome) {
    if (outcome) {
        *outcome = SaveResult::Failed;
    }
    // the GUIDs it records have their metas on disk: a meta deleted alone is written now (no refresh writes it)
    impl->assetDatabase.writeMissingMetas();
    if (impl->projectPath.empty()) {
        return false;
    }
    // A build's settings snapshot keeps the project's path for its validators, and a settings
    // command a Build Profile override runs saves from it: it lives only for that build, so
    // nothing of it reaches the open project's files
    if (impl->settingsSnapshot) {
        if (outcome) {
            *outcome = SaveResult::Saved;
        }
        return true;
    }

    // another program wrote it since this session read or wrote it: the user chooses (the Scene
    // view's bar), this save does not replace what they have not seen. Looked at first: the answer
    // to the lost values below (allow_data_loss) writes over both, so a refusal names both
    const bool replaced = policy == DegradedSavePolicy::Refuse && impl->refuseReplacedProjectFile();

    // project.yaml read with values this editor could not keep (a newer format): not written
    // over unless the loss was accepted
    if (impl->projectLoadReport.dropped() > 0 && policy == DegradedSavePolicy::Refuse) {
        Out::warning("project.yaml not saved: it did not load completely and saving it would remove %zu value(s) "
                     "this editor could not read (save_project allow_data_loss writes it anyway).", impl->projectLoadReport.dropped());
        if (outcome) {
            *outcome = SaveResult::RefusedDegraded;
        }
        return false;
    }

    if (replaced) {
        return false;
    }

    // project.yaml is about to point to the asset an older editor's Input Manager actions became:
    // it exists first
    if (impl->inputMigration.pending && !writeInputActionsMigration()) {
        const std::string message = "Project not saved: the actions asset project.yaml would point to (" +
            FileUtils::pathToGenericUtf8(impl->inputMigration.asset) + ") could not be written.";
        Out::error(message);
        impl->alertUser("Error", message);
        return false;
    }

    if (!saveWorkspaceFile()) {
        // encodeProject() no longer emits the per-user keys, so while project.yaml
        // still holds the only copy of them, writing it now would discard them
        if (impl->workspaceMigrationPending) {
            const std::string message = "Project not saved: its editor state has not reached \"" +
                FileUtils::pathToGenericUtf8(Workspace::getUserDirectory(impl->projectPath)) + "\" yet.";
            Out::error(message);
            impl->alertUser("Error", message);
            return false;
        }
        Out::warning("Editor workspace could not be written, saving the project anyway. This session's tab layout and viewport cameras are lost.");
    }

    if (impl->versionControlMetadata) {
        writeVersionControlMetadata();
    }

    try {
        std::filesystem::path projectFile = impl->projectPath / "project.yaml";
        YAML::Node root = Stream::encodeProject(this);
        // the keys of the file this editor does not know stay (R28)
        DocumentFiles::overlayUnknownRootKeys(root, projectFile, RootKind::Project);
        // a file of a Windows checkout keeps its \r\n
        // the editor writes the project's own project.yaml (an MCP call's deny-by-default guard
        // refuses every other writer: util/SafeWrite.h, EditorInternal)
        safewrite::EditorInternal ownProjectFile(projectFile);
        const std::string text = FileUtils::withLineEndings(projectFile, DocumentFiles::text(root));
        const io::WriteResult written = DocumentFiles::write(projectFile, text);
        if (!written.ok()) {
            const std::string message = DocumentFiles::saveFailureMessage("project.yaml", written);
            Out::error(message);
            impl->alertUser("Error", message);
            return false;
        }
        impl->projectFileSha1 = projectYamlSha1(text);
        if (impl->projectLoadReport.dropped() > 0) {
            Out::warning("Saved project.yaml without %zu value(s) this editor could not read.", impl->projectLoadReport.dropped());
            impl->projectLoadReport.clearDropped();
        }

        if (outcome) {
            *outcome = SaveResult::Saved;
        }
        return true;
    } catch (const std::exception& e) {
        const std::string message = std::string("Couldn't save project.yaml: ") + e.what();
        Out::error(message);
        impl->alertUser("Error", message);
        return false;
    }
}

bool editor::Project::saveWorkspaceFile() {
    if (impl->projectPath.empty()) {
        return false;
    }
    // a build's settings snapshot writes nothing (saveProjectFile)
    if (impl->settingsSnapshot) {
        return true;
    }
    // the editor's own per-user workspace file, .jasperengine/user/workspace.yaml (a hidden folder the
    // guard refuses to agents): the editor names that one file (util/SafeWrite.h); its folder is made
    // first when missing, under a token for that folder alone
    const fs::path userDir = Workspace::getUserDirectory(impl->projectPath);
    {
        std::error_code ec;
        if (!fs::is_directory(userDir, ec)) {
            safewrite::EditorInternal makeUserDir(userDir);
            FileUtils::createDirectories(userDir, ec);
        }
    }
    safewrite::EditorInternal workspaceFile(userDir / "workspace.yaml");
    if (!Workspace::save(this)) {
        return false;
    }
    impl->workspaceMigrationPending = false;
    return true;
}

bool editor::Project::writeVersionControlMetadata() {
    if (impl->projectPath.empty()) {
        return false;
    }
    // a build's settings snapshot writes nothing (saveProjectFile)
    if (impl->settingsSnapshot) {
        return true;
    }

    const std::pair<const char*, std::pair<vcsfiles::FileKind, std::string>> files[] = {
        {".gitignore", {vcsfiles::FileKind::Ignore, vcsfiles::ignoreBlock()}},
        {".gitattributes", {vcsfiles::FileKind::Attributes, vcsfiles::attributesBlock(impl->vcsProjectSettings.lfs, impl->vcsProjectSettings.lockScenes)}},
    };

    bool success = true;
    for (const auto& [name, file] : files) {
        const fs::path target = impl->projectPath / name;

        // Rules the project wrote itself are worth more than the editor's: only a file carrying
        // the marker is refreshed, and only down to its end marker (the lines below it are kept)
        std::optional<std::string> existing;
        std::error_code ec;
        if (fs::exists(target, ec)) {
            if (!SharedFileReader::readAll(target, existing.emplace())) {
                Out::error("Failed to read %s", target.string().c_str());
                success = false;
                continue;
            }
        }
        std::string content;
        if (vcsfiles::refresh(existing, file.second, file.first, content) == vcsfiles::Refresh::LeaveAlone) {
            continue;
        }

        // the editor's own .gitignore / .gitattributes at the project root (dot-files the guard
        // refuses to agents): named so the editor's own refresh goes through
        safewrite::EditorInternal ownMetadata(target);
        if (!FileUtils::writeIfChanged(target, content)) {
            Out::error("Failed to write %s", target.string().c_str());
            success = false;
        }
    }

    return success;
}

void editor::Project::clearTrash() {
    if (impl->projectPath.empty())
        return;

    std::filesystem::path trashPath = impl->projectPath / ".trash";
    if (std::filesystem::exists(trashPath)) {
        // never through a link: a trash folder resolving outside the project is left alone, and
        // the removal goes beneath the project (util/SafeWrite.h)
        if (!safewrite::isInsideResolved(trashPath, impl->projectPath)) {
            Out::warning("Not clearing %s: it resolves outside the project (a symbolic link); remove the link.", FileUtils::pathToGenericUtf8(trashPath).c_str());
            return;
        }
        try {
            std::string error;
            if (!safewrite::removeTreeResolvedBeneath(impl->projectPath, trashPath, error)) throw std::runtime_error(error);
            Out::info("Cleared trash directory: %s", trashPath.string().c_str());
        } catch (const std::exception& e) {
            Out::error("Failed to clear trash directory: %s", e.what());
        }
    }
}

std::string editor::Project::saveAsRefusal(const fs::path& path) const {
    const fs::path target = path.lexically_normal();
    const fs::path current = impl->projectPath.lexically_normal();
    if (target.empty()) {
        return "Choose a folder for the project.";
    }
    const fs::path targetReal = safewrite::resolvedPath(target);
    const fs::path currentReal = safewrite::resolvedPath(current);
    auto below = [](const fs::path& a, const fs::path& b, const fs::path& aReal, const fs::path& bReal) {
        return safewrite::isAtOrBelow(a, b) || (!aReal.empty() && !bReal.empty() && safewrite::isAtOrBelow(aReal, bReal));
    };
    if (below(target, current, targetReal, currentReal)) {
        return "The project can't be saved into itself: choose a folder outside " + FileUtils::pathToUtf8(current) + ".";
    }
    if (below(current, target, currentReal, targetReal)) {
        return "The project can't be saved into a folder that holds it: choose an empty folder elsewhere.";
    }
    std::error_code ec;
    if (fs::exists(target, ec)) {
        if (!fs::is_directory(target, ec)) {
            return FileUtils::pathToUtf8(target) + " is a file: choose an empty folder.";
        }
        if (!fs::is_empty(target, ec)) {
            return FileUtils::pathToUtf8(target) + " is not empty: choose an empty folder for the project.";
        }
    }
    return std::string();
}

bool editor::Project::saveProjectToPath(const std::filesystem::path& requestedPath) {
    // a build's settings snapshot writes nothing (saveProjectFile)
    if (impl->settingsSnapshot) {
        return true;
    }
    const fs::path path = requestedPath.lexically_normal();
    const fs::path oldPath = impl->projectPath;
    const bool saveAs = !oldPath.empty() && oldPath.lexically_normal() != path;
    const bool wasTemp = isTempProject();

    if (saveAs) {
        // ---- checked before anything is copied
        if (const std::string refusal = saveAsRefusal(path); !refusal.empty()) {
            Out::error("Save Project As: %s", refusal.c_str());
            impl->alertUser("Save Project As", refusal);
            return false;
        }
        std::error_code ec;
        const bool existed = fs::exists(path, ec);
        if (!existed && !fs::create_directories(path, ec)) {
            Out::error("Failed to create project directory: %s", ec.message().c_str());
            impl->alertUser("Error", "Failed to create project directory!");
            return false;
        }
        // the copy is this editor's before anything lands in it (R10); the old folder's lock is held
        // until the copy is in place, so a failed Save As never lets another editor take it (the
        // temporary project's folder above all)
        std::unique_ptr<io::ScopedFileLock> previousLock = std::move(impl->projectLock);
        if (!impl->takeProjectLock(path)) {
            impl->projectLock = std::move(previousLock);
            if (!existed) fs::remove_all(path, ec);
            impl->alertUser("Save Project As", impl->projectLockMessage);
            return false;
        }

        // ---- the copy: everything but the build trees, the trash and this editor's lock file
        const fs::path internalBuild = (getProjectInternalPath() / "build").lexically_normal();
        const fs::path trash = (oldPath / ".trash").lexically_normal();
        const fs::path externalBuild = (getProjectInternalPath() / "externalbuild").lexically_normal();
        const fs::path oldLock = (Workspace::getUserDirectory(oldPath) / "editor.lock").lexically_normal();
        const fs::path newLock = (Workspace::getUserDirectory(path) / "editor.lock").lexically_normal();
        std::string failure;
        std::function<bool(const fs::path&, const fs::path&)> copyTree = [&](const fs::path& from, const fs::path& to) {
            std::error_code copyEc;
            for (fs::directory_iterator it(from, copyEc), end; !copyEc && it != end; it.increment(copyEc)) {
                const fs::path entry = it->path().lexically_normal();
                if (entry == internalBuild || entry == externalBuild || entry == trash || entry == oldLock) continue;
                // a save in flight (io/AtomicFile.h) is renamed over its file a moment later
                if (io::isTemporarySiblingName(FileUtils::pathToUtf8(entry.filename()))) continue;
                const fs::path target = to / entry.filename();
                std::error_code entryEc;
                if (fs::is_directory(fs::symlink_status(entry, entryEc)) && !watch::isLink(entry)) {
                    if (!fs::exists(target, entryEc) && !fs::create_directory(target, entryEc)) {
                        failure = "cannot create " + FileUtils::pathToUtf8(target) + ": " + entryEc.message();
                        return false;
                    }
                    if (!copyTree(entry, target)) return false;
                } else if (target.lexically_normal() != newLock) {
                    fs::copy(entry, target, fs::copy_options::copy_symlinks, entryEc);
                    if (entryEc) {
                        failure = "cannot copy " + FileUtils::pathToUtf8(entry) + ": " + entryEc.message();
                        return false;
                    }
                }
            }
            if (copyEc) {
                failure = "cannot read " + FileUtils::pathToUtf8(from) + ": " + copyEc.message();
                return false;
            }
            return true;
        };
        if (!copyTree(oldPath, path)) {
            // what the copy made goes; the project stays where it was, with its lock
            impl->projectLock = std::move(previousLock);
            for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code removeEc;
                fs::remove_all(it->path(), removeEc);
            }
            if (!existed) fs::remove_all(path, ec);
            Out::error("Failed to %s the project to %s: %s", wasTemp ? "move" : "copy", path.string().c_str(), failure.c_str());
            impl->alertUser("Save Project As", "The project could not be saved there, and it stays where it was: " + failure);
            return false;
        }

        impl->projectPath = path;
        settings().setCompiledGameBuilt(false);
        // the copy may become another game, whose players' saves have no place in this one's folder
        if (const std::string folder = settings().getSaveFolderId(); !folder.empty()) {
            settings().setSaveFolderId("");
            Out::info("The copy has no Save Folder yet: its first desktop build names one. If it is still the same game, set Project Settings > "
                      "Player > Saved Data > Save Folder to \"%s\", where its players' saves are.", folder.c_str());
        }
        if (const std::string name = settings().getWebSaveFolder(); !name.empty()) {
            settings().setWebSaveFolder("");
            const bool ownPlace = isWebOwnPlace(name);
            if (ownPlace) settings().applyNewProjectWebSaveFolder(getName());
            if (!wasTemp)
                Out::info("%s. If it is still the same game, %s webSaveFolder: \"%s\" %s its project.yaml.",
                          ownPlace ? "The copy's web builds keep their players' saves in a new place" : "The copy's first web build names the place of its players' saves anew",
                          ownPlace ? "write" : "add the line", name.c_str(), ownPlace ? "in" : "to");
        }
        // the copy's project.yaml, which this session has not read
        impl->projectFileSha1.clear();
        refreshTrustedRoots();
        // PlayerPrefs are the project's (.jasperengine/user/rundata): read from the new one
        UserSettingsStore::instance().unload();
        // and the SaveGame slots (rundata/saves): the store flushes and opens the new folder
        if (savegame::SaveGameStore* saves = savegame::SaveGameStore::existing()) saves->reset();
        // the undo steps name the old folder's files: an undo would write into it, as opening a
        // project drops them
        impl->projectHistory.clear();
        // the open scripts are the copies' now: a save writes the copy, never the original
        if (CodeEditor* codeEditor = editor::getEditorHost().getCodeEditor()) {
            codeEditor->retargetProject(oldPath);
        }
        // the old folder is closed cleanly: its lock file goes (#594)
        if (previousLock) previousLock->releaseAndRemove();
        previousLock.reset();
        // the temporary project moved; a saved one stays as it was last saved
        if (wasTemp) {
            std::error_code removeEc;
            fs::remove_all(oldPath, removeEc);
            if (removeEc) Out::warning("Could not remove the temporary project %s: %s", oldPath.string().c_str(), removeEc.message().c_str());
        }

        // The asset files (and their GUIDs) are under the new root now
        openAssetDatabase();
        if (impl->watchFiles) HotReloadService::get().startWatching(*this);
        impl->startProjectFileList();
        if (impl->watchFiles) startVersionControl();
        // the project's editor menus (a text scan of its Editor folders: no project code runs)
        EditorScripts::get().scan(this);
    }

    if (!saveProjectFile()) {
        return false;
    }

    const bool takenOffRecent = impl->recentProjectPath == path && !hub::recent::contains(AppSettings::getRecentProjectRecords(), path);
    if (!isTempProject() && editor::getEditorHost().recordsRecentProjects() && !takenOffRecent) {
        impl->recentProjectPath = path;
        AppSettings::addToRecentProjects(path, false, getName());
        AppSettings::setLastProjectPath(path);
    }
    editor::getEditorHost().updateResourcesPath();

    return true;
}

bool editor::Project::loadProject(const std::filesystem::path requestedPath, bool updateLastOpened) {
    // the load pumps the loading UI (App::reportLoadingProgress beats); its budget covers the gaps
    const diag::BusyScope busy("Loading project", 120'000);
    if (isAnyScenePlaying()) {
        Out::warning("Cannot load a project while a scene is running or stopping.");
        return false;
    }

    try {
        // Absolute: scene and asset paths are project-relative and a relative path is joined to the
        // project directory, so a relative project directory would be joined twice (the CLI makes its
        // --project absolute already, against the directory it started in)
        const std::filesystem::path path =
            requestedPath.empty() || requestedPath.is_absolute() ? requestedPath : std::filesystem::absolute(requestedPath);
        if (!std::filesystem::exists(path)) {
            Out::error("Project directory does not exist: \"%s\"", path.string().c_str());
            return false;
        }

        std::filesystem::path projectFile = path / "project.yaml";
        if (!std::filesystem::exists(projectFile)) {
            Out::error("Project file does not exist: %s", projectFile.string().c_str());
            return false;
        }

        // Load and parse project file
        editor::getEditorHost().reportLoadingProgress("Loading project...");
        LoadReport projectReport;
        projectReport.documentPath = "project.yaml";
        std::unique_ptr<ScopedLoadReport> projectReportScope = std::make_unique<ScopedLoadReport>(projectReport);
        DocumentFile projectDocument = DocumentFiles::read(projectFile, DocumentKind::Project);
        YAML::Node projectNode = projectDocument.root;
        // An empty file (a program that truncates it, then writes: a git checkout, a copy) is no
        // project: opened as a blank one, its next save would replace what that program writes
        if (!projectNode.IsMap()) {
            throw std::runtime_error(FileUtils::pathToGenericUtf8(projectFile) + " is empty or is not a project file: another program "
                                     "may be writing it. Open the project again, or restore the file from version control or a backup.");
        }

        // One editor per project (R10): another live editor holding it stops the load
        // unless the user (or --ignore-lock) says otherwise
        const std::filesystem::path previousProject = impl->projectPath;
        // (none when the same project opens again: it keeps the lock it holds)
        std::unique_ptr<io::ScopedFileLock> previousLock;
        if (!impl->takeProjectLock(path, &previousLock)) {
            return false;
        }

        // The workspace is written from the live model, which resetConfigs() is about
        // to drop, so the outgoing project is flushed first
        if (impl->modelLoaded && !impl->projectPath.empty()) {
            saveWorkspaceFile();
            // the outgoing session ends as a quit's does (#1491): what it still had to cook for the
            // project's own build is cooked, and its backups go (R16) when another project opens. One
            // whose load failed halfway has no session: it writes nothing and keeps its backups
            impl->finishProjectSession(previousProject == path, false);
        }

        editor::getEditorHost().prepareForProjectSwitch();

        impl->resetConfigs();
        // nothing more is written there (the vertex colors' queue was the last)
        if (previousLock) previousLock->releaseAndRemove();
        impl->projectPath = path;
        impl->projectFileSha1 = projectYamlSha1(projectDocument.bytes);
        refreshTrustedRoots();
        // PlayerPrefs are the project's (.jasperengine/user/rundata): read from the new one
        UserSettingsStore::instance().unload();
        // and the SaveGame slots (rundata/saves): the store flushes and opens the new folder
        if (savegame::SaveGameStore* saves = savegame::SaveGameStore::existing()) saves->reset();

        // shader manifests of forks are read from this project's files
        // (the project root, else the assets directory: findShaderFile, read when asked, so
        // the assets directory loaded with the project and any later change apply)
        installShaderForkReader(this);

        // Before any scene or prefab loads: every prefab file gets its GUID (the one-shot
        // upgrade of files written before them) and references resolve through it
        editor::getEditorHost().reportLoadingProgress("Scanning assets...");
        // the assets directory decides which data files are assets
        if (projectNode["assetsDir"]) {
            settings().setAssetsDir(projectNode["assetsDir"].as<std::string>());
        }
        // the Lua directory is the base of the Lua-relative references the dependency index reads
        // (a scene's Lua script entries): applied before the index opens, as the assets directory
        if (projectNode["luaDir"]) {
            settings().setLuaDir(projectNode["luaDir"].as<std::string>());
        }
        // and Excluded Folders which folders it never enters (before its first walk)
        // (said once, by decodeProject below)
        impl->excludedFolders = Stream::decodeExcludedFolders(projectNode, false);
        impl->applyExcludedFolders(false);
        openAssetDatabase();
        // what changes on disk from now on reloads (S05)
        if (impl->watchFiles) HotReloadService::get().startWatching(*this);
        impl->startProjectFileList();
        // the project's editor menus (a text scan of its Editor folders: no project code runs)
        EditorScripts::get().scan(this);
        // the temps of saves a crash interrupted, found by that walk (R12)
        impl->sweepOrphanedTemporaryFiles();

        // Per-user state comes from .jasperengine/user/, falling back to the copy an older
        // editor left in project.yaml
        Workspace workspace;
        workspace.load(impl->projectPath);
        workspace.adoptLegacyProjectState(projectNode);
        impl->workspaceMigrationPending = workspace.hasAdoptedLegacyState();

        Stream::decodeProject(this, projectNode, workspace);
        // the user's breakpoints (only the editor's project holds them: a build's snapshot has none)
        if (!impl->settingsSnapshot) impl->scriptBreakpoints->load(ScriptBreakpoints::rootsOf(this), workspace.getBreakpoints());
        // an older editor's Input Manager actions became an actions asset: a new file in the
        // assets directory (project.yaml keeps its node until the user saves)
        writeInputActionsMigration();
        projectReportScope.reset();
        impl->projectLoadReport = std::move(projectReport);
        logLoadReport(impl->projectLoadReport);
        impl->notices.load(*this, projectDocument.migration.versionRead, projectNode);
        impl->notices.raise(*this, "character-interpolation-none");
        setUnresolvedSceneStates(workspace.statesForUnresolvedScenes(this));

        // unlike the other settings it applies while editing too, textures are shared with Play
        Engine::setTextureStrategy(impl->textureStrategy);
        editor::getEditorHost().reportLoadingProgress("Finishing project load...");

        // Guarantee a non-empty name: project.yaml files without a "name" field
        // (older or hand-authored projects) would otherwise leave libName empty
        // and generate an invalid CMakeLists.txt. Fall back to the folder name.
        if (getName().empty()) {
            setName(path.filename().string());
        }

        // Create a default scene if no scenes were loaded
        if (impl->scenes.empty()) {
            createNewScene("New Scene", SceneType::SCENE_3D);
        }

        // the repository it is in, polled from now on (S29)
        if (impl->watchFiles) startVersionControl();

        for (auto& sceneProject : impl->scenes) {
            if (sceneProject.opened) {
                impl->removeMissingChildSceneReferences(sceneProject);
            }
        }

        if (editor::getEditorHost().shouldSyncEngineApi()) {
            impl->copyEngineApiToProject();
        }
        // the generated C++ of scenes and prefabs an older editor kept: the build reads cooked scenes now
        cook().removeGeneratedSceneSources();

        editor::getEditorHost().updateResourcesPath();

        // Save this as the last opened project (the Project Hub's record gets its name, S27 R21)
        if (updateLastOpened && !isTempProject() && editor::getEditorHost().recordsRecentProjects()) {
            impl->recentProjectPath = impl->projectPath.lexically_normal();
            AppSettings::addToRecentProjects(impl->projectPath, false, getName());
            AppSettings::setLastProjectPath(impl->projectPath);
        }

        clearTrash();
        impl->modelLoaded = true;

        // The whole migration: project.yaml keeps the keys until the user saves for
        // a reason of their own, so opening a project never rewrites a tracked file
        if (impl->workspaceMigrationPending && !saveWorkspaceFile()) {
            Out::warning("This project's editor state could not be written to \"%s\"; project.yaml still holds the only copy",
                         Workspace::getUserDirectory(impl->projectPath).string().c_str());
        }

        // untitled scenes a crashed session was editing, offered once (R17)
        impl->offerUntitledBackups();

        // the assets added while no editor had the project open: the command line's session imports
        // them now (the editor's frames do, under no modal, App::processMainThreadTasks)
        if (!editor::getEditorHost().appliesOpenAssetChanges()) {
            applyOpenAssetChanges(std::numeric_limits<double>::infinity());
        }

        Out::info("Project loaded successfully: \"%s\"", impl->projectPath.string().c_str());
        return true;

    } catch (const YAML::Exception& e) {
        Out::error("Failed to load project YAML: \"%s\"", e.what());
        impl->alertUser("Error", "Failed to load project file!");
        editor::getEditorHost().updateResourcesPath();
        return false;
    } catch (const std::exception& e) {
        Out::error("Failed to load project: \"%s\"", e.what());
        impl->alertUser("Error", "Failed to load project!");
        editor::getEditorHost().updateResourcesPath();
        return false;
    }
}

void editor::Project::saveScene(uint32_t sceneId, std::function<void(bool)> callback) {
    // Prefab Mode: saving its scene saves the prefab asset
    if (prefabs().isPrefabStage(sceneId)) {
        const bool saved = prefabs().savePrefabStage(sceneId);
        if (callback) callback(saved);
        return;
    }

    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Cannot save scene - invalid scene ID: %u", sceneId);
        if (callback) callback(false);
        return;
    }

    if (sceneProject->playState != ScenePlayState::STOPPED) {
        Out::warning("Cannot save scene '%s' while it is busy.", sceneProject->name.c_str());
        if (callback) callback(false);
        return;
    }

    auto finishWithChildren = [this, sceneId, callback](bool success) {
        if (!success) {
            if (callback) callback(false);
            return;
        }

        impl->saveModifiedChildScenes(sceneId, callback);
    };

    if (!sceneProject->scene) {
        finishWithChildren(true);
        return;
    }

    impl->refusedSaves.erase(sceneId);
    if (!sceneProject->filepath.empty()) {
        // (first: Reload may bring the whole file, and Save Anyway answers for the lost values alone)
        if (isSceneSaveGated(sceneProject) ? impl->refuseFilesSaveAnywayWritesOver(*sceneProject) :
                                             impl->refuseSceneFileThatLooksReplaced(*sceneProject, sceneProject->filepath)) {
            impl->refusedSaves.insert(sceneId);
            if (callback) callback(false);
            return;
        }
        if (isSceneSaveGated(sceneProject)) {
            // never through the default alerts: the host decides (a modal in the editor,
            // Refuse when headless)
            DegradedSaveRequest request;
            request.documentName = sceneProject->filepath.filename().string();
            request.path = sceneProject->filepath;
            for (const LoadIssue& issue : sceneProject->loadReport.issues) {
                if (issue.fate == LoadIssueFate::Dropped) {
                    request.dropped.push_back(issue);
                }
            }
            request.saveAnyway = [this, sceneId, finishWithChildren]() {
                // (again: the dialog may have been open for a while)
                if (SceneProject* scene = getScene(sceneId); scene && !impl->refuseFilesSaveAnywayWritesOver(*scene)) {
                    saveSceneToPathAsync(sceneId, scene->filepath, finishWithChildren, DegradedSavePolicy::SaveAnyway);
                }
            };
            request.saveAs = [sceneId]() {
                editor::getEditorHost().registerSaveSceneDialog(sceneId);
            };
            if (editor::getEditorHost().confirmDegradedSave(request) == DegradedSavePolicy::SaveAnyway) {
                saveSceneToPathAsync(sceneId, sceneProject->filepath, finishWithChildren, DegradedSavePolicy::SaveAnyway);
            } else {
                impl->refusedSaves.insert(sceneId);
                if (callback) callback(false);
            }
            return;
        }
        saveSceneToPathAsync(sceneId, sceneProject->filepath, finishWithChildren);
    } else {
        editor::getEditorHost().registerSaveSceneDialog(sceneId, finishWithChildren);
    }
}

void editor::Project::Impl::saveSceneListSequentially(std::vector<uint32_t> sceneIds, std::function<bool(uint32_t)> needsSave,
        std::function<void(bool)> callback) {
    auto ids = std::make_shared<std::vector<uint32_t>>(std::move(sceneIds));
    auto index = std::make_shared<size_t>(0);
    auto anyRefused = std::make_shared<bool>(false);
    auto saveNext = std::make_shared<std::function<void(bool)>>();
    // (it holds itself weakly: the save in flight holds it, a capture of itself was a cycle
    // that leaked every chain, LeakSanitizer)
    std::weak_ptr<std::function<void(bool)>> weakNext = saveNext;
    *saveNext = [this, ids, index, anyRefused, needsSave, callback, weakNext](bool previousSuccess) {
        if (!previousSuccess) {
            // a document the save gate refused does not stop the others (Save All asks about
            // each degraded one, after saving the clean ones)
            const uint32_t previous = *index > 0 ? (*ids)[*index - 1] : NULL_PROJECT_SCENE;
            if (previous == NULL_PROJECT_SCENE || !refusedSaves.count(previous)) {
                if (callback) callback(false);
                return;
            }
            *anyRefused = true;
        }

        while (*index < ids->size()) {
            uint32_t id = (*ids)[(*index)++];
            if (needsSave(id)) {
                if (auto next = weakNext.lock()) {
                    facade().saveScene(id, [next](bool ok) { (*next)(ok); });
                }
                return;
            }
        }

        if (callback) callback(!*anyRefused);
    };

    (*saveNext)(true);
}

void editor::Project::Impl::saveModifiedChildScenes(uint32_t sceneId, std::function<void(bool)> callback) {
    std::vector<uint32_t> involvedIds;
    collectInvolvedScenes(sceneId, involvedIds);

    std::vector<uint32_t> childIds;
    for (uint32_t id : involvedIds) {
        if (id == sceneId) continue;
        const SceneProject* childScene = facade().getScene(id);
        if (childScene && facade().hasLocalUnsavedChanges(id)) {
            childIds.push_back(id);
        }
    }

    saveSceneListSequentially(std::move(childIds), [this](uint32_t id) { return facade().hasSceneUnsavedChanges(id); }, std::move(callback));
}

bool editor::Project::isSceneSaveGated(const SceneProject* sceneProject, const fs::path& path) const {
    if (!sceneProject || sceneProject->filepath.empty() || sceneProject->loadReport.dropped() == 0) {
        return false;
    }
    // Save As to another file is never gated: the original keeps the data
    fs::path target = path.empty() ? sceneProject->filepath : path;
    if (target.is_relative()) {
        target = getProjectPath() / target;
    }
    return target.lexically_normal() == (getProjectPath() / sceneProject->filepath).lexically_normal();
}

bool editor::Project::Impl::isFileAsRead(const fs::path& path, const std::string& read) const {
    return fileSinceRead(facade().getProjectPath() / path, read) == FileSinceRead::AsRead;
}

editor::Project::Impl::FileSinceRead editor::Project::Impl::fileSinceRead(const fs::path& file, const std::string& read) {
    std::string bytes;
    std::error_code ec;
    if (read.empty() || !fs::is_regular_file(file, ec)) {
        return FileSinceRead::Changed;
    }
    if (!assetio::readFile(file, bytes)) {
        return FileSinceRead::Unreadable;
    }
    const std::string onDisk = DocumentFiles::sha1(bytes);
    if (onDisk == read || assetio::sameButOwnLines(read, onDisk)) {
        return FileSinceRead::AsRead;
    }
    // Other line endings alone (git's, another editor's) are no change: a save keeps those the file has
    std::string lf, crlf;
    for (size_t i = 0; i < bytes.size(); i++) {
        if (bytes[i] == '\r' && i + 1 < bytes.size() && bytes[i + 1] == '\n') continue;
        if (bytes[i] == '\n') crlf += '\r';
        lf += bytes[i];
        crlf += bytes[i];
    }
    return DocumentFiles::sha1(lf) == read || DocumentFiles::sha1(crlf) == read ? FileSinceRead::AsRead : FileSinceRead::Changed;
}

bool editor::Project::isSceneFileAsRead(const SceneProject& sceneProject) const {
    return impl->isFileAsRead(sceneProject.filepath, sceneProject.diskSha1);
}

bool editor::Project::Impl::isSceneFileReplaced(const SceneProject& sceneProject) const {
    std::error_code ec;
    // (one that is gone is written again)
    return !sceneProject.filepath.empty() && !sceneProject.diskSha1.empty() &&
           fs::is_regular_file(facade().getProjectPath() / sceneProject.filepath, ec) && !facade().isSceneFileAsRead(sceneProject);
}

bool editor::Project::Impl::savesOverItsFile(const SceneProject& sceneProject, const fs::path& path) const {
    return (facade().getProjectPath() / path).lexically_normal() == (facade().getProjectPath() / sceneProject.filepath).lexically_normal();
}

bool editor::Project::Impl::refuseReplacedSceneFile(SceneProject& sceneProject, const fs::path& path) {
    // (Save As writes another file)
    if (!savesOverItsFile(sceneProject, path) || !isSceneFileReplaced(sceneProject)) {
        return false;
    }
    refuseSceneSave(sceneProject);
    return true;
}

bool editor::Project::Impl::refuseSceneFileThatLooksReplaced(SceneProject& sceneProject, const fs::path& path) {
    if (!savesOverItsFile(sceneProject, path)) {
        return false;
    }
    const assetio::ReadStamp stamp = assetio::stampOf(facade().getProjectPath() / sceneProject.filepath);
    if (stamp.exists && stamp == sceneProject.diskStamp) {
        return false;
    }
    if (refuseReplacedSceneFile(sceneProject, path)) {
        return true;
    }
    sceneProject.diskStamp = stamp;
    return false;
}

void editor::Project::Impl::refuseSceneSave(SceneProject& sceneProject) {
    sceneProject.diskStamp = {};   // the next save reads the file at once
    HotReloadService::get().noteExternalChange(sceneProject.id);
    refusedChangedSaves++;
    Out::warning("Scene \"%s\" not saved: another program changed its file. Choose Reload or Keep Mine in the Scene view.",
                 sceneProject.filepath.generic_string().c_str());
}

bool editor::Project::Impl::refuseChangedAssetFiles(SceneProject& sceneProject, DegradedSavePolicy policy) {
    EditedAssetFiles& files = EditedAssetFiles::get();
    if (policy == DegradedSavePolicy::Refuse) return files.askForScene(facade(), sceneProject);
    files.keepMine(facade(), sceneProject);
    return false;
}

bool editor::Project::Impl::refuseFilesSaveAnywayWritesOver(SceneProject& sceneProject) {
    bool refused = refuseReplacedSceneFile(sceneProject, sceneProject.filepath);
    refused = refuseChangedAssetFiles(sceneProject, DegradedSavePolicy::Refuse) || refused;
    for (const fs::path& prefab : facade().prefabs().prefabsSavedWith(sceneProject.id)) refused = refuseReplacedPrefabFile(prefab) || refused;
    return refused;
}

void editor::Project::refuseFilesSaveAllWritesOver() {
    for (SceneProject* sceneProject : getScenesAndPrefabStages()) {
        if (!sceneProject->scene) continue;
        if (prefabs().isPrefabStage(sceneProject->id)) {
            if (prefabs().hasUnsavedPrefabStage(sceneProject->id)) impl->refuseReplacedPrefabStage(sceneProject->id);
        } else if (sceneProject->isModified || hasSceneUnsavedChanges(sceneProject->id)) {
            impl->refuseFilesSaveAnywayWritesOver(*sceneProject);
        }
    }
    impl->refuseReplacedProjectFile();
}

void editor::Project::keepSceneFile(uint32_t sceneId) {
    if (SceneProject* sceneProject = getScene(sceneId); sceneProject && !sceneProject->filepath.empty()) {
        sceneProject->diskSha1 = DocumentFiles::fileSha1(getProjectPath() / sceneProject->filepath);
    }
}

struct editor::Project::Impl::PreparedSceneSave {
    fs::path fullPath;
    fs::path relPath;
    fs::path previousPath;
    // the file is the one that did not load completely (its load report's drops go with this write)
    bool ownFile = false;
    // the SHA-1 the file has to have still as it is replaced (SceneProject::diskSha1),
    // empty when it is not asked; `replaced`: another program changed it, and it was left
    std::string writesOver;
    bool replaced = false;
    // the file as this write left it
    assetio::ReadStamp stamp;
    Guid guid;
    // the scene as the file will hold it, encoded on the main thread; it shares no node with the live
    // scene, so a background save's worker makes the text (over half of a large scene's save, #1456)
    YAML::Node root;
    // its GameObjects of plain values, whose nodes the worker makes too, from copies
    Stream::PlainObjects plainObjects;
    std::string text;
    // when `root` was made: the save's stamp, and how often the scene had been marked modified.
    // A change marked since (a bake ending, a sculpt stroke: what does not go through the
    // history) is not in the file, and the scene stays unsaved until its file is written
    uint64_t savedAt = 0;
    uint64_t modifiedSets = 0;
    io::WriteResult written;
    // what a background save's worker read of the file after its write: its hash and its
    // references for the asset index (a large scene's parse was most of the save's end, #1431);
    // the main thread works them out when they were not
    std::string sha1;
    AssetIndex::ReadFile references;
};

bool editor::Project::Impl::saveSceneFile(SceneProject* sceneProject, const std::filesystem::path& path, bool stopTransientPreviews,
        DegradedSavePolicy policy, SaveResult* outcome) {
    PreparedSceneSave prepared;
    if (!prepareSceneSave(sceneProject, path, stopTransientPreviews, policy, outcome, prepared)) {
        return false;
    }
    writePreparedScene(prepared);
    if (prepared.replaced) {
        refuseSceneSave(*sceneProject);
        return false;
    }
    return finishSceneSave(sceneProject, prepared, outcome);
}

bool editor::Project::Impl::prepareSceneSave(SceneProject* sceneProject, const std::filesystem::path& path, bool stopTransientPreviews,
        DegradedSavePolicy policy, SaveResult* outcome, PreparedSceneSave& prepared) {
    if (outcome) {
        *outcome = SaveResult::Failed;
    }
    // the GUIDs it records have their metas on disk: a meta deleted alone is written now (no refresh writes it)
    assetDatabase.writeMissingMetas();
    if (!sceneProject || path.empty()) {
        return false;
    }
    const diag::BusyScope busy("Saving scene " + sceneProject->name, 120'000);

    // A file that did not load completely is not written over unless the loss was accepted, nor is one
    // another program changed since (a background save looked before it became one)
    prepared.ownFile = facade().isSceneSaveGated(sceneProject, path);
    const bool asks = sceneProject->playState != ScenePlayState::SAVING;
    if (policy == DegradedSavePolicy::Refuse) {
        bool changed = false;
        if (asks) {
            changed = prepared.ownFile ? refuseReplacedSceneFile(*sceneProject, path) : refuseSceneFileThatLooksReplaced(*sceneProject, path);
            changed = refuseChangedAssetFiles(*sceneProject, policy) || changed;
            // an agent's next call may accept the loss in all of them at once: it hears of each now
            if (changed || prepared.ownFile) {
                for (const fs::path& prefab : facade().prefabs().prefabsSavedWith(sceneProject->id)) refuseReplacedPrefabFile(prefab);
            }
        }
        if (prepared.ownFile) {
            Out::warning("Not saved: \"%s\" did not load completely and saving it would remove %zu value(s) this editor could not read. "
                         "Save Anyway (allow_data_loss) or Save As keeps the original.",
                         sceneProject->filepath.filename().string().c_str(), sceneProject->loadReport.dropped());
            if (outcome) {
                *outcome = SaveResult::RefusedDegraded;
            }
            return false;
        }
        if (changed) {
            return false;
        }
        if (savesOverItsFile(*sceneProject, path)) prepared.writesOver = sceneProject->diskSha1;
    } else if (asks) {
        refuseChangedAssetFiles(*sceneProject, policy);
    }

    if (stopTransientPreviews) {
        editor::getEditorHost().stopTransientPreviews();
    }

    prepared.fullPath = path;
    if (prepared.fullPath.is_relative()) {
        prepared.fullPath = facade().getProjectPath() / prepared.fullPath;
    }
    const fs::path& fullPath = prepared.fullPath;

    // one file per scene, inside the project: every save route comes through here
    if (const std::string problem = facade().sceneSavePathProblem(sceneProject->id, fullPath); !problem.empty()) {
        reportSceneSaveFailure("Couldn't save scene \"" + sceneProject->name + "\": " + problem + ".");
        return false;
    }
    std::error_code ec;
    prepared.relPath = fs::relative(fullPath, facade().getProjectPath(), ec);
    if (ec || prepared.relPath.empty()) {
        reportSceneSaveFailure("Couldn't save scene \"" + sceneProject->name + "\": " + FileUtils::pathToGenericUtf8(fullPath) +
                               " has no path relative to the project.");
        return false;
    }
    // the folder of a new file (the Save dialog names one inside the project)
    FileUtils::createDirectories(fullPath.parent_path(), ec);
    if (ec) {
        reportSceneSaveFailure("Couldn't save scene \"" + sceneProject->name + "\": cannot create " +
                               FileUtils::pathToGenericUtf8(fullPath.parent_path()) + ": " + ec.message() + ".");
        return false;
    }
    prepared.previousPath = sceneProject->filepath;

    // Its prefabs with changes, and the ones read from a file of an older version (upgraded)
    for (const fs::path& filepath : facade().prefabs().prefabsSavedWith(sceneProject->id)) {
        // (one that is only upgraded starts from its file as it is now)
        if (const Prefab* prefab = facade().prefabs().getPrefab(filepath); prefab && prefab->isModified && policy == DegradedSavePolicy::SaveAnyway) {
            facade().prefabs().keepPrefabFile(filepath);
        }
        facade().prefabs().savePrefabToDisk(filepath);
    }

    applyFirstDrawSettings(sceneProject);

    facade().scripts().updateSceneCppScripts(sceneProject);
    updateScenePrefabs(sceneProject);
    updateSceneImports(sceneProject);

    std::set<ShaderKey> shaderKeys;
    {
        const ProjectFileList::Hold oneAnswer(projectFileList.get());
        facade().shaders().collectSavedShaderKeys(sceneProject, shaderKeys);
    }
    // the variants of a fork whose files are gone: the export could only fail building them
    facade().shaders().dropDeadForkKeys(shaderKeys);
    sceneProject->shaderKeys = std::move(shaderKeys);
    sceneProject->terrainTiers = ProjectCook::getTerrainTiersOf(*sceneProject->scene);

    // paths assigned since the last save get their assets' GUIDs (S04); a background save
    // had it done before it became one (resolving may reload what a moved path feeds)
    if (sceneProject->playState != ScenePlayState::SAVING) {
        // the grids' changed cells go to their .navgrid files first (S19 R35)
        NavigationEditor::get().saveSceneAssets(&facade(), *sceneProject);
        // its dirty Voxel Volumes (T6 R77)
        saveSceneVoxelAssets(facade(), *sceneProject);
        // its paint not on disk yet, with each mesh's snapshot (V1 R8, R9)
        saveSceneVertexColors(facade(), *sceneProject);
        // (one changed since the question above)
        if (!EditedAssetFiles::get().waiting(facade(), *sceneProject).empty()) return false;
        // its large meshes to .mesh assets (S98 F1)
        MeshAssetFiles::extractScene(facade(), *sceneProject, fullPath);
        facade().resolveSceneAssetRefs(*sceneProject, false);
        // a Button edited since the last update writes the image its transition shows (#615)
        sceneProject->scene->getSystem<UISystem>()->applyButtonUpdates();
    }

    try {
        prepared.root = Stream::encodeSceneProject(&facade(), sceneProject, &prepared.plainObjects);
        prepared.guid = facade().prepareDocumentIdentity(prepared.root, prepared.relPath);
    } catch (const Stream::IncompleteSave& e) {
        // the encode would have lost a GameObject: nothing written, the scene stays modified
        reportSceneSaveFailure("Couldn't save \"" + FileUtils::pathToUtf8(prepared.relPath) + "\": " + e.what() +
                               ". Your changes are still in the editor.");
        return false;
    } catch (const std::exception& e) {
        reportSceneSaveFailure("Couldn't save \"" + FileUtils::pathToUtf8(prepared.relPath) + "\": " + e.what() +
                               ". Your changes are still in the editor.");
        return false;
    }
    prepared.savedAt = CommandHistory::stampSave();
    prepared.modifiedSets = sceneProject->isModified.setCount();
    return true;
}

void editor::Project::Impl::writePreparedScene(PreparedSceneSave& prepared) {
    try {
        prepared.plainObjects.encode();
        // a file of a Windows checkout keeps its \r\n (what is hashed is what is on disk)
        prepared.text = FileUtils::withLineEndings(prepared.fullPath, DocumentFiles::text(prepared.root));
        prepared.root.reset();
        // asked as the new file, complete on the disk, takes the old one's place
        FileSinceRead found = FileSinceRead::AsRead;
        prepared.written = DocumentFiles::write(prepared.fullPath, prepared.text, [&prepared, &found]() {
            std::error_code ec;
            // (one that is gone is written again)
            const bool asks = !prepared.writesOver.empty() && fs::is_regular_file(prepared.fullPath, ec);
            found = asks ? fileSinceRead(prepared.fullPath, prepared.writesOver) : FileSinceRead::AsRead;
            if (found == FileSinceRead::Changed) return std::make_error_code(std::errc::operation_canceled);
            // (a virus scanner, an indexer: waited for as when it keeps the file from being replaced)
            if (found == FileSinceRead::Unreadable) return std::make_error_code(std::errc::permission_denied);
            return std::error_code();
        });
        prepared.replaced = found == FileSinceRead::Changed;
        if (!prepared.written.ok()) return;
        prepared.stamp = assetio::stampOf(prepared.fullPath);
    } catch (const std::exception& e) {
        // (finishSceneSave reports it: a scene never stays saving)
        prepared.written.error = io::WriteError::WriteTemp;
        prepared.written.message = e.what();
    }
}

bool editor::Project::Impl::finishSceneSave(SceneProject* sceneProject, const PreparedSceneSave& prepared, SaveResult* outcome) {
    const fs::path& relPath = prepared.relPath;
    // changed since the text was made: the file lacks that change
    const bool changedSince = sceneProject->isModified.setCount() != prepared.modifiedSets;
    if (!prepared.written.ok()) {
        const std::string message = DocumentFiles::saveFailureMessage(relPath, prepared.written);
        Out::error(message);
        // an unlocked lockable file is read only: version control offers to lock it (S29 R12)
        if (prepared.written.error == io::WriteError::ReadOnlyTarget && readOnlySaveHandler) {
            const uint32_t sceneId = sceneProject->id;
            const fs::path file = prepared.fullPath;
            editor::getEditorHost().enqueueMainThreadTask([this, sceneId, file]() {
                readOnlySaveHandler(file, [this, sceneId]() { facade().saveScene(sceneId); });
            });
            return false;
        }
        alertUser("Error", message);
        return false;
    }
    try {
        assetDatabase.registerAsset(relPath, prepared.guid.str());
        if (prepared.references.read) {
            AssetIndex::ReadFile references = prepared.references;
            assetIndex.putReferrer(std::move(references));
        } else {
            assetIndex.updateReferrer(relPath.generic_string());
        }
        sceneProject->diskSha1 = prepared.sha1.empty() ? DocumentFiles::sha1(prepared.text) : prepared.sha1;
        sceneProject->diskStamp = prepared.stamp;
        const size_t lost = sceneProject->loadReport.dropped();
        if (lost > 0) {
            if (prepared.ownFile) {
                std::string list;
                for (const LoadIssue& issue : sceneProject->loadReport.issues) {
                    if (issue.fate == LoadIssueFate::Dropped) {
                        list += "\n  " + issue.describe();
                    }
                }
                Out::warning("Saved \"%s\" without %zu value(s) this editor could not read:%s",
                             relPath.generic_string().c_str(), lost, list.c_str());
            } else if (!prepared.previousPath.empty()) {
                Out::warning("The original %s still holds %zu value(s) this save did not keep.",
                             prepared.previousPath.filename().string().c_str(), lost);
            }
            // the file written no longer has them
            sceneProject->loadReport.clearDropped();
        }
        sceneProject->loadReport.documentPath = FileUtils::pathToUtf8(relPath);
        // the file is in the current format now: nothing left for save_scene migrated to upgrade
        sceneProject->loadReport.versionRead = StreamMigrations::currentVersion(DocumentKind::Scene);
        sceneProject->loadReport.versionCurrent = sceneProject->loadReport.versionRead;
        sceneProject->loadReport.repaired = false;
        // the file has these changes now: the backup protects nothing more (R16), unless the
        // scene changed while it was written
        if (!changedSince) {
            deleteSceneBackup(*sceneProject, prepared.previousPath);
        }

        // Every id this file carries has reached disk and can no longer be reclaimed
        sceneProject->transientId = false;
        for (const ChildSceneRef& childSceneRef : sceneProject->childScenes) {
            if (SceneProject* childScene = facade().getScene(childSceneRef.id)) {
                childScene->transientId = false;
            }
        }
        markReferencedSceneIdsPersisted(sceneProject->scene);

        sceneProject->filepath = relPath;
        // Saving into a path the project only knew as missing resolves it
        facade().clearUnresolvedScene(relPath);
        rememberSavedShaderKeys(*sceneProject, sceneProject->diskSha1);
        // Terrain map writes are asynchronous; when any failed to reach disk the
        // save is incomplete even though the scene YAML is written: keep the
        // scene dirty so quit/open flows still prompt, and report failure so
        // save-and-quit flows don't proceed to close while sculpt data exists
        // only in memory. The next save retries the writes.
        // (without the lock another editor may have the project open, with maps only it names)
        terrainMapsToCollect = facade().holdsProjectLock();
        if (!TerrainEditWindow::flushTerrainMaps(&facade())){
            sceneProject->isModified = true;
            return false;
        }
        markSceneSaved(sceneProject, prepared.savedAt);
        HotReloadService::get().clearExternalChange(sceneProject->id); // (the file is the editor's)
        if (changedSince) {
            sceneProject->isModified = true;
        }
    } catch (const std::exception& e) {
        reportSceneSaveFailure("Saved \"" + FileUtils::pathToUtf8(relPath) + "\", but recording it failed: " + e.what() +
                               ". Save it again.");
        return false;
    }

    if (outcome) {
        *outcome = SaveResult::Saved;
    }
    return true;
}

void editor::Project::Impl::reportSceneSaveFailure(const std::string& message) {
    Out::error(message);
    // the alert is the main thread's (a background save reports from its worker)
    if (editor::getEditorHost().isMainThread()) {
        alertUser("Error", message);
    } else {
        editor::getEditorHost().enqueueMainThreadTask([this, message]() {
            alertUser("Error", message);
        });
    }
}

void editor::Project::Impl::markSceneSaved(SceneProject* sceneProject, uint64_t savedAt) {
    sceneProject->isModified = false;
    sceneProject->savedAt = savedAt != 0 ? savedAt : CommandHistory::stampSave();
    // the history is the main thread's (a background save tells it from there)
    const uint32_t sceneId = sceneProject->id;
    auto tell = [sceneId]() {
        if (CommandHistory* history = CommandHandle::find(sceneId)) {
            history->markSaved();
        }
    };
    if (editor::getEditorHost().isMainThread()) {
        tell();
    } else {
        editor::getEditorHost().enqueueMainThreadTask(tell);
    }
}

bool editor::Project::saveSceneToPath(uint32_t sceneId, const std::filesystem::path& path, bool stopTransientPreviews,
        DegradedSavePolicy policy, SaveResult* outcome) {
    if (!impl->writeSceneToPath(sceneId, path, stopTransientPreviews, policy, outcome)) {
        return false;
    }

    return saveProjectAfterScene();
}

void editor::Project::ensureStartScene() {
    const SceneProject* start = getScene(impl->startSceneId);
    if (start && !start->filepath.empty()) {
        return;
    }
    // the first scene with a file, as Project Settings and the export fall back to
    for (const SceneProject& sceneProject : impl->scenes) {
        if (!sceneProject.filepath.empty() && !isPlayRuntimeScene(sceneProject.id)) {
            impl->startSceneId = sceneProject.id;
            Out::info("Start scene set to \"%s\" (the first saved scene)", sceneProject.name.c_str());
            return;
        }
    }
}

bool editor::Project::Impl::writeSceneToPath(uint32_t sceneId, const std::filesystem::path& path, bool stopTransientPreviews,
        DegradedSavePolicy policy, SaveResult* outcome) {
    SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject) {
        return false;
    }

    fs::path fullPath = path;
    if (fullPath.is_relative()) {
        fullPath = facade().getProjectPath() / fullPath;
    }

    const std::string oldFilepath = sceneProject->filepath.string();
    if (!saveSceneFile(sceneProject, path, stopTransientPreviews, policy, outcome)) {
        return false;
    }
    // its callers (save_scene, the CLI) read the cooked files right after
    afterSceneFileWritten(sceneProject, oldFilepath, fullPath, true);
    return true;
}

void editor::Project::Impl::afterSceneFileWritten(SceneProject* sceneProject, const std::string& oldFilepath, const fs::path& fullPath,
                                            bool cookNow) {
    // Update tabs: if filepath changed, update existing tab entry
    if (sceneProject->opened) {
        if (!oldFilepath.empty() && oldFilepath != sceneProject->filepath.string()) {
            facade().removeTab(TabType::SCENE, oldFilepath);
        }
        facade().addTab(TabType::SCENE, sceneProject->filepath.string());
    }

    Out::info("Scene saved to: \"%s\"", fullPath.string().c_str());

    if (!cookNow) {
        // The cook (the scene decoded again, the build's prefabs) was the background save's end
        // in one frame, 1.3 s for 5000 GameObjects and 200 nested prefab instances (#1431): the
        // pass cooks it a few top-level GameObjects a step. The pass needs the build's files
        clearCookedScene(sceneProject->id);
        cooksLeftBySaves.insert(sceneProject->id);
        generatedSourcesDirty.store(true);
        std::error_code ec;
        if (!fs::exists(facade().getProjectPath() / "CMakeLists.txt", ec)) {
            try {
                configureGenerator();
            } catch (const std::exception& e) {
                reportSceneSaveFailure("Scene \"" + sceneProject->name + "\" was saved, but making the project's build files failed: " +
                                       e.what() + ".");
            }
        }
        return;
    }

    try {
        writeCookedScene(sceneProject);
        configureGenerator();
    } catch (const std::exception& e) {
        // no stale cooked copy: the cook pass makes it again
        clearCookedScene(sceneProject->id);
        reportSceneSaveFailure("Scene \"" + sceneProject->name + "\" was saved, but cooking it for the project's build failed: " +
                               e.what() + ".");
    }

    // Cooked on the main thread, where closed scenes can be read
    if (hasMissingCookedScenes()) {
        generatedSourcesDirty.store(true);
    }
}

// What the first draw would set on the scene's data: a file and the code hold the same whether or
// not it drew
void editor::Project::Impl::applyFirstDrawSettings(SceneProject* sceneProject) const {
    if (!sceneProject->scene) {
        return;
    }
    auto terrains = sceneProject->scene->getComponentArray<TerrainComponent>();
    for (size_t i = 0; i < terrains->size(); ++i) {
        MeshSystem::applyTerrainMapSettings(terrains->getComponentFromIndex(i));
    }
    // a 3D scene without a Camera generates the Scene view's, with the view's projection
    if (sceneProject->sceneRender && sceneProject->sceneRender->getCamera() && getSceneCamera(sceneProject) == NULL_ENTITY &&
        sceneProject->scene->getCamera() == sceneProject->sceneRender->getCamera()->getEntity()) {
        SceneViewController::projectCamera(*sceneProject, sceneProject->sceneRender->getViewWidth(), sceneProject->sceneRender->getViewHeight(), false);
    }
}

fs::path editor::ProjectCook::getCookedCacheDir() const {
    return facade().getProjectInternalPath() / "cooked";
}

// The project's own CMake build reads what a game reads (REQ-2): each scene and the build's
// prefabs cooked into the editor's cache, as a build cooks them from what the editor holds
void editor::Project::Impl::writeCookedScene(SceneProject* sceneProject, uint32_t sceneId, bool withPrefabs) {
    if (!sceneProject || !sceneProject->scene) return;
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    const uint32_t id = sceneId != 0 ? sceneId : sceneProject->id;
    std::vector<uint8_t> bytes;
    std::string error;
    const bool cooked = withAuthoredScene(sceneProject, [&](SceneProject& authored) {
        bytes = cook::SceneCooker::cookScene(authored.scene, id, authored.entities, getSceneCamera(&authored),
                                             collectResourcesInRegistry(authored.scene));
    }, error);
    if (!cooked) {
        Out::warning("Scene '%s' not cooked for the project's CMake build: %s", sceneProject->name.c_str(), error.c_str());
        return;
    }
    writeCookedSceneFile(id, bytes);
    // prefabs only scripts reference or other prefabs nest are cooked too
    if (withPrefabs) writeCookedPrefabs();
}

void editor::Project::Impl::writeCookedSceneFile(uint32_t sceneId, const std::vector<uint8_t>& bytes) {
    const fs::path file = facade().cook().getCookedCacheDir() / "scenes" / (std::to_string(sceneId) + ".jscn");
    FileUtils::writeIfChanged(file, std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    cooksLeftBySaves.erase(sceneId);
    // (prepareScriptBuild notes its own cooks after them)
    scriptBuildCooks.erase(sceneId);
    notePrefabsCookedUnsaved();
}

bool editor::Project::Impl::withAuthoredScene(SceneProject* source, const std::function<void(SceneProject& authored)>& body, std::string& error) {
    // a scene id no project scene has: the copy's prefab instances are dropped right after
    static constexpr uint32_t authoredSceneId = 0xFFFFFF02u;
    if (!source || !source->scene) {
        error = "scene " + (source ? source->name : std::string()) + " is not loaded";
        return false;
    }
    applyFirstDrawSettings(source);
    std::unique_ptr<SceneProject> copy;
    try {
        const YAML::Node node = YAML::Load(YAML::Dump(Stream::encodeSceneProject(&facade(), source)));
        SceneProject identity;
        identity.id = authoredSceneId;
        identity.filepath = source->filepath;
        identity.name = source->name;
        copy.reset(createRuntimeCloneFromNode(&identity, node));
    } catch (const std::exception& e) {
        error = "scene " + source->name + ": " + e.what();
    }
    // its references as a save writes them: a scene loaded before the asset database bound its
    // paths (an open scene as the editor starts) holds them without GUIDs until a later walk binds
    // them, and a build then would depend on which came first
    if (copy) facade().resolveSceneAssetRefs(*copy, false);
    if (copy) body(*copy);
    if (copy) facade().deleteSceneProject(copy.get());
    facade().prefabs().cleanupPrefabsForScene(authoredSceneId);
    return copy != nullptr;
}

bool editor::Project::Impl::writeCookedPrefab(const PrefabSceneInfo& prefab) {
    scriptBuildPrefabs = 0;
    const Prefab* loaded = facade().prefabs().loadPrefabAsset(prefab.prefabPath);
    if (!loaded || !loaded->registry || loaded->root == NULL_ENTITY) {
        return false;
    }
    // (every changed one: its bake holds the unsaved changes of those it nests too)
    notePrefabsCookedUnsaved();
    const std::shared_ptr<BakedPrefab> baked = facade().prefabs().bakePrefabForExport(prefab.prefabPath);
    if (!baked) {
        return false;
    }
    const std::vector<uint8_t> bytes = cook::SceneCooker::cookPrefab(prefab.prefabPath, *baked, prefab.guid);
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    FileUtils::writeIfChanged(facade().cook().getCookedCacheDir() / FileUtils::pathFromUtf8(cook::SceneCooker::cookedPrefabInfo(prefab).file),
                              std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    return true;
}

void editor::Project::Impl::writeCookedPrefabs(const std::map<fs::path, std::string>* written) {
    // what a cook pass wrote before this is stale now
    cookedPrefabWrites++;
    scriptBuildPrefabs = 0;
    notePrefabsCookedUnsaved();
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    const fs::path dir = facade().cook().getCookedCacheDir();
    std::vector<cook::CookedPrefabInfo> prefabs;
    std::vector<cook::CookedFileBytes> files;
    if (written) {
        // each stands alone (baked in a scratch scene of its own): one written some frames ago is the
        // one written now. The build's list can grow as what it names loads (what a prefab nests)
        std::map<fs::path, std::string> done = *written;
        std::vector<PrefabSceneInfo> all;
        for (bool grew = true; grew;) {
            grew = false;
            all = collectAllPrefabs();
            for (const PrefabSceneInfo& info : all) {
                const auto known = done.find(info.prefabPath);
                if (known != done.end() && known->second == info.guid) continue;
                if (!writeCookedPrefab(info)) {
                    // named by what holds it: an empty one, as a build's
                    Out::error("Prefab %s could not be read: it is left out of the build", info.prefabPath.string().c_str());
                    files.push_back({cook::SceneCooker::cookedPrefabInfo(info).file, cook::SceneCooker::cookPrefab(info.prefabPath, BakedPrefab(), info.guid)});
                }
                done[info.prefabPath] = info.guid;
                grew = true;
            }
        }
        for (const PrefabSceneInfo& info : all) prefabs.push_back(cook::SceneCooker::cookedPrefabInfo(info));
    } else {
        cook::SceneCooker::cookPrefabs(&facade(), files, prefabs);
    }
    for (const cook::CookedFileBytes& file : files) {
        FileUtils::writeIfChanged(dir / FileUtils::pathFromUtf8(file.relativePath), std::string(reinterpret_cast<const char*>(file.bytes.data()), file.bytes.size()));
    }
    std::set<fs::path> current;
    for (const cook::CookedPrefabInfo& prefab : prefabs) current.insert(FileUtils::pathFromUtf8(prefab.file).filename());
    // a prefab no longer in the build, and the prefabs/<n>.jpfb an editor before prefabs by GUID wrote
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir / "prefabs", ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (it->path().extension() == ".jpfb" && !current.count(it->path().filename())) {
            std::error_code removeError;
            FileUtils::removePath(it->path(), removeError);
        }
    }
    cookedCachePrefabs = std::move(prefabs);
}

void editor::Project::Impl::clearCookedScene(uint32_t sceneId) {
    // a slice of it is decoding what made the file stale: it starts again, and a read of its file
    // made before a save wrote it is made again
    if (cookPass.slice && cookPass.slice->sceneId == sceneId) cookPass.slice->invalidated = true;
    if (cookPass.read && cookPass.readScene == sceneId) {
        cookPass.read.cancel();
        cookPass.read.reset();
    }
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    const fs::path file = facade().cook().getCookedCacheDir() / "scenes" / (std::to_string(sceneId) + ".jscn");
    std::error_code ec;
    if (fs::exists(file, ec)) {
        FileUtils::removePath(file, ec);
        if (ec) Out::error("Failed to remove the cooked scene '%s': %s", file.string().c_str(), ec.message().c_str());
    }
}

bool editor::Project::Impl::hasCookedScene(uint32_t sceneId) const {
    // one cooked by another format version is cooked again
    std::ifstream file(facade().cook().getCookedCacheDir() / "scenes" / (std::to_string(sceneId) + ".jscn"), std::ios::binary);
    char header[8] = {};
    if (!file.read(header, sizeof(header))) return false;
    const uint16_t major = static_cast<uint16_t>(static_cast<uint8_t>(header[4]) | (static_cast<uint8_t>(header[5]) << 8));
    const uint16_t minor = static_cast<uint16_t>(static_cast<uint8_t>(header[6]) | (static_cast<uint8_t>(header[7]) << 8));
    return std::memcmp(header, ::jasperengine::cook::SCENE_MAGIC, 4) == 0 && major == ::jasperengine::cook::FORMAT_MAJOR &&
           minor == ::jasperengine::cook::FORMAT_MINOR;
}

bool editor::Project::Impl::hasMissingCookedScenes() const {
    return std::any_of(scenes.begin(), scenes.end(), [&](const SceneProject& sceneProject){
        return !hasCookedScene(sceneProject.id);
    });
}

bool editor::Project::Impl::cookMissingScene(SceneProject& sceneProject) {
    if (sceneProject.scene && !cooksFromItsFile(sceneProject)) {
        writeCookedScene(&sceneProject, 0, false);
        return true;
    }
    return cookSceneFromItsFile(sceneProject);
}

bool editor::Project::Impl::cookSceneFromItsFile(const SceneProject& sceneProject) {
    // under the pass's private scene id (no slice holds it now): a loaded scene keeps the records of
    // its own prefab instances
    dropCookSlice();
    SceneProject identity;
    identity.id = COOK_SLICE_SCENE_ID;
    identity.filepath = sceneProject.filepath;
    identity.name = sceneProject.name;
    std::unique_ptr<SceneProject> probe;
    bool cooked = false;
    try {
        probe.reset(createRuntimeCloneFromSource(&identity));
        cookDecodedScene(sceneProject, *probe);
        cooked = true;
    } catch (const std::exception& e) {
        Out::warning("Scene '%s' not cooked for the project's CMake build: %s", sceneProject.name.c_str(), e.what());
    }
    if (probe) {
        facade().deleteSceneProject(probe.get());
    }
    // forget the prefab instances the probe registered
    facade().prefabs().cleanupPrefabsForScene(COOK_SLICE_SCENE_ID);
    return cooked;
}

void editor::Project::Impl::cookDecodedScene(const SceneProject& source, SceneProject& probe) {
    // decoded from its file just now: it is what the file holds, so the round trip through text
    // writeCookedScene makes of a loaded scene (withAuthoredScene) would decode it a second time
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    applyFirstDrawSettings(&probe);
    facade().resolveSceneAssetRefs(probe, false);
    const std::vector<uint8_t> bytes = cook::SceneCooker::cookScene(probe.scene, source.id, probe.entities, getSceneCamera(&probe),
                                                                     collectResourcesInRegistry(probe.scene));
    writeCookedSceneFile(source.id, bytes);
}

void editor::Project::Impl::cookAuthoredScene(const SceneProject& source, SceneProject& authored) {
    // what writeCookedScene does with withAuthoredScene's copy
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    facade().resolveSceneAssetRefs(authored, false);
    const std::vector<uint8_t> bytes = cook::SceneCooker::cookScene(authored.scene, source.id, authored.entities, getSceneCamera(&authored),
                                                                     collectResourcesInRegistry(authored.scene));
    writeCookedSceneFile(source.id, bytes);
}

// Scenes the editor never saved or played, like one created outside it; the build's prefabs once
// after them (each scene cooked them all again before #515: the same files, as many times)
void editor::Project::Impl::writeMissingCookedScenes() {
    bool cookedAny = cookPass.active && cookPass.cookedAny;
    if (cookPass.active && cookPass.next < cookPass.queue.size()) {
        Out::info("Cooking the %zu scene(s) left for the project's CMake build now: the script build needs them",
                  cookPass.queue.size() - cookPass.next);
    }
    cookPass.active = false;
    cookPass.templates.reset();
    // read and decoded again here: the pass's read, slice and bakes may be stale by the time this runs
    cookPass.read.cancel();
    cookPass.read.reset();
    dropCookSlice();
    cookPass.written.clear();
    for (SceneProject& sceneProject : scenes) {
        if (hasCookedScene(sceneProject.id)) {
            continue;
        }
        cookedAny = cookMissingScene(sceneProject) || cookedAny;
    }
    if (cookedAny) writeCookedPrefabs();
}

void editor::Project::Impl::startCookPass() {
    // by need: the selected scene and the open ones (what the editor shows), then the build's in
    // its order, then the rest
    std::vector<uint32_t> queue;
    const auto add = [&](const SceneProject& sceneProject) {
        if (std::find(queue.begin(), queue.end(), sceneProject.id) == queue.end() && !hasCookedScene(sceneProject.id)) {
            queue.push_back(sceneProject.id);
        }
    };
    if (const SceneProject* selected = facade().getScene(facade().prefabs().getSceneBehindPrefabStage(selectedScene))) add(*selected);
    for (const SceneProject& sceneProject : scenes) {
        if (sceneProject.scene) add(sceneProject);
    }
    for (const SceneProject& sceneProject : scenes) {
        if (sceneProject.inBuild) add(sceneProject);
    }
    for (const SceneProject& sceneProject : scenes) add(sceneProject);
    dropCookSlice();
    cookPass = CookPass();
    cookPass.id = ++cookPassCounter;
    cookPass.keepStepTimes = std::getenv("JASPER_TEST_REPORT_COOK_STEPS") != nullptr;
    const char* budget = std::getenv("JASPER_TEST_COOK_STEP_BUDGET_MS");
    cookStepBudgetMs = budget ? std::max(0.0, std::atof(budget)) : 10.0;
    cookPass.queue = std::move(queue);
    cookPass.templates = std::make_shared<PrefabImportTemplates>();
    cookPass.active = true;
}

void editor::Project::Impl::notePrefabsCookedUnsaved() {
    for (const auto& [path, prefab] : prefabAssets) {
        if (prefab.isModified) prefabsCookedUnsaved.insert(path);
    }
}

bool editor::Project::Impl::discardPrefabsCookedUnsaved(std::set<uint32_t>& users) {
    const std::set<fs::path> cookedUnsaved = std::move(prefabsCookedUnsaved);
    prefabsCookedUnsaved.clear();
    if (cookedUnsaved.empty() && users.empty()) return false;   // nothing to cook
    // and the prefabs that nest them, which hold what those changes made of the nested instances
    const auto withNesting = [&](std::set<fs::path> paths) {
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto& [path, prefab] : prefabAssets) {
                if (!prefab.registry || paths.count(path)) continue;
                const auto nested = prefab.registry->getComponentArray<PrefabComponent>();
                for (size_t i = 0; i < nested->size(); i++) {
                    if (!paths.count(fs::path(nested->getComponentFromIndex(i).path))) continue;
                    paths.insert(path);
                    grew = true;
                    break;
                }
            }
        }
        return paths;
    };
    const std::set<fs::path> stale = withNesting(cookedUnsaved);
    // the cooks to come read every prefab from memory: one changed since the last cook goes back too
    std::set<fs::path> changed = stale;
    for (const auto& [path, prefab] : prefabAssets) {
        if (prefab.isModified) changed.insert(path);
    }
    for (const fs::path& path : withNesting(std::move(changed))) {
        std::error_code ec;
        Prefab saved;
        // (one never written has nothing else to cook; one no scene uses may be unloaded)
        const auto it = prefabAssets.find(path);
        if (it == prefabAssets.end() || !fs::exists(facade().getProjectPath() / path, ec) || !readPrefabFile(path, saved)) continue;
        Prefab& prefab = it->second;
        prefab.takeAssetData(std::move(saved));
        prefab.isModified = false;
        for (auto& [sceneId, instances] : prefab.instances) {
            for (Prefab::Instance& instance : instances) instance.rootRegistryEntity = prefab.root;
        }
    }
    if (stale.empty()) return false;
    for (const SceneProject& sceneProject : scenes) {
        // (an open scene's list is of what it holds now: with unsaved changes, its file may use others)
        if ((sceneProject.scene && sceneProject.isModified) ||
            std::any_of(sceneProject.prefabs.begin(), sceneProject.prefabs.end(), [&](const PrefabSceneInfo& info) { return stale.count(info.prefabPath) != 0; })) {
            users.insert(sceneProject.id);
        }
    }
    return true;
}

void editor::Project::Impl::cookWhatSavesLeft(bool discardPrefabs) {
    // what each save wrote, whether its scene is open, changed since or closed: the session's end may
    // discard those changes. (a cook takes its id out of the set)
    std::set<uint32_t> left = std::move(cooksLeftBySaves);
    cooksLeftBySaves.clear();
    // and what was cooked with a prefab's changes its file never got (#1457)
    const bool prefabsDiscarded = discardPrefabs && discardPrefabsCookedUnsaved(left);
    bool cooked = false;
    for (uint32_t id : left) {
        const SceneProject* sceneProject = facade().getScene(id);
        if (sceneProject && !sceneProject->filepath.empty()) {
            cooked = cookSceneFromItsFile(*sceneProject) || cooked;
        }
    }
    if (cooked || prefabsDiscarded) {
        writeCookedPrefabs();
        configureGenerator();
    }
}

bool editor::Project::Impl::cooksFromItsFile(const SceneProject& sceneProject) const {
    // open or not, changed since or not: unsaved edits may still be discarded, and the project's own
    // build would keep them (#1457). (#1431: nor is a large open scene's text made in one step)
    return !sceneProject.filepath.empty();
}

void editor::Project::Impl::readNextCookScene() {
    // the queue's first scene still to cook from its file (cooksFromItsFile; the others cook from memory)
    for (size_t i = cookPass.next; i < cookPass.queue.size(); i++) {
        const SceneProject* sceneProject = facade().getScene(cookPass.queue[i]);
        if (!sceneProject || !cooksFromItsFile(*sceneProject) || hasCookedScene(sceneProject->id)) {
            continue;
        }
        // (the scene a slice decodes has its read already; a held one waits)
        if ((cookPass.slice && cookPass.slice->sceneId == sceneProject->id) || cookPass.held.count(sceneProject->id)) {
            continue;
        }
        fs::path file = sceneProject->filepath;
        if (file.is_relative()) {
            file = facade().getProjectPath() / file;
        }
        if (cookPass.read && cookPass.readScene == sceneProject->id && cookPass.readFile == file) {
            return;
        }
        // a read for a scene that cooked another way meanwhile (a save, an open)
        cookPass.read.cancel();
        // the file alone (DocumentFiles::read: the bytes, the parse, the migrations): nothing of the
        // editor, so the project may close under it
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "cook-read-scene";
        cookPass.read = jobs::system().submit([file]() { return DocumentFiles::read(file, DocumentKind::Scene); }, options);
        cookPass.readScene = sceneProject->id;
        cookPass.readFile = file;
        return;
    }
}

void editor::Project::Impl::stepCookPass(double budgetMs) {
    const auto start = std::chrono::steady_clock::now();
    const std::function<bool()> spent = [&]() {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() >= budgetMs;
    };
    // the held scenes' prefabs: a step more without a change, or changed again
    for (auto& [heldId, held] : cookPass.held) {
        std::vector<CookSlice::PrefabStamp> now = stampPrefabs(held.prefabs);
        if (now != held.stamps) {
            held.stamps = std::move(now);
            held.quietSteps = 0;
        } else {
            held.quietSteps++;
        }
    }
    while (!cookPass.unloaded.empty()) {
        cookPass.workThisStep |= CookClosed;
        cookPass.unloaded.pop_back();
        if (spent()) {
            return;
        }
    }
    // a scene a few of its top-level GameObjects a step, a closed one once a job has read its file
    // (#1371), the frame going on without it until then (#1397: a scene of many prefab instances was
    // one frame of 400 ms). More while the frame's budget lasts
    size_t rotated = 0;
    while (cookPass.next < cookPass.queue.size()) {
        const uint32_t id = cookPass.queue[cookPass.next];
        auto held = cookPass.held.find(id);
        if (held != cookPass.held.end() && held->second.quietSteps < COOK_QUIET_STEPS) {
            // to the back: the scenes after it cook meanwhile (all that is left held: none this step)
            if (++rotated >= cookPass.queue.size() - cookPass.next) {
                return;
            }
            cookPass.queue.erase(cookPass.queue.begin() + static_cast<std::ptrdiff_t>(cookPass.next));
            cookPass.queue.push_back(id);
            continue;
        }
        if (held != cookPass.held.end()) {
            cookPass.held.erase(held);
        }
        SceneProject* sceneProject = facade().getScene(id);
        // (gone since, or cooked by a save meanwhile)
        if (sceneProject && !hasCookedScene(id)) {
            if (sceneProject->scene || !sceneProject->filepath.empty()) {
                bool cooked = false;
                if (!stepCookSlice(*sceneProject, spent, cooked)) {
                    return;
                }
                cookPass.cookedAny = cooked || cookPass.cookedAny;
            } else {
                // (a closed scene with no file: not cooked, said why)
                dropCookSlice();
                cookPass.cookedAny = cookMissingScene(*sceneProject) || cookPass.cookedAny;
            }
        } else {
            dropCookSlice();
        }
        cookPass.next++;
        // the next one is read while this frame ends
        readNextCookScene();
        if (spent()) {
            return;
        }
    }
    cookPass.read.reset();
    // every scene done: the build's prefabs, each loaded (when it is not any more) and baked on
    // this thread (importPrefab builds them in the project's prefab registry), one a step or more
    // while the budget lasts, and its cooked file written; a cook of the prefabs since (a prefab saved)
    // writes them again. Then their list, then game.json and the build files (#1602: with many prefabs
    // the cooks and writes at the end were one long step)
    if (cookPass.cookedAny) {
        if (!cookPass.prefabsListed) {
            // the files of those not loaded, which name more of them, on jobs too; then, all of them read,
            // listed again (a listing asks the disk about each one not loaded)
            std::vector<PrefabSceneInfo> listed;
            if (cookPass.unread.empty()) {
                listed = collectAllPrefabs([&](const fs::path& path) {
                    if (cookPass.refsRead.count(path)) return false;   // could not be read, or changed since
                    cookPass.unread.push_back(path);
                    return true;
                });
                for (const fs::path& path : cookPass.unread) {
                    readCookPrefab(path);
                }
            }
            if (!cookPass.unread.empty()) {
                cookPass.workThisStep |= CookBake;
                do {
                    const fs::path path = cookPass.unread.back();
                    if (!readCookPrefab(path)) {
                        return;
                    }
                    PrefabRefs read;
                    readPrefabRefs(path, read);
                    cookPass.refsRead.insert(path);
                    cookPass.unread.pop_back();
                } while (!cookPass.unread.empty() && !spent());
                return;
            }
            cookPass.prefabs = std::move(listed);
            cookPass.prefabsListed = true;
            cookPass.writtenSince = cookedPrefabWrites;
        }
        if (!cookPass.prefabsDone && cookPass.writtenSince != cookedPrefabWrites) {
            cookPass.written.clear();
            cookPass.nextPrefab = 0;
            cookPass.writtenSince = cookedPrefabWrites;
        }
        while (cookPass.nextPrefab < cookPass.prefabs.size()) {
            const PrefabSceneInfo prefab = cookPass.prefabs[cookPass.nextPrefab];
            cookPass.workThisStep |= CookBake;
            if (!prepareCookTemplates({prefab.prefabPath}, spent)) {
                return;
            }
            cookPass.nextPrefab++;
            const PrefabImportTemplates::Use templates(*cookPass.templates);
            if (writeCookedPrefab(prefab)) {
                cookPass.written[prefab.prefabPath] = prefab.guid;
            }
            if (spent()) {
                return;
            }
        }
        // what they were made from goes a few a step too
        while (cookPass.templates && cookPass.templates->dropOne()) {
            cookPass.workThisStep |= CookBake;
            if (spent()) {
                return;
            }
        }
    }
    // the prefabs' list and the build files in a step each of their own
    if (cookPass.workThisStep & (CookLoaded | CookClosed | CookBake)) {
        return;
    }
    cookPass.workThisStep |= CookFinal;
    if (cookPass.cookedAny && !cookPass.prefabsDone) {
        writeCookedPrefabs(&cookPass.written);
        cookPass.prefabsDone = true;
        return;
    }
    cookPass.active = false;
    cookPass.templates.reset();
    cookPass.written.clear();
    configureGenerator();
}

bool editor::Project::Impl::stepCookSlice(SceneProject& sceneProject, const std::function<bool()>& spent, bool& cooked) {
    cooked = false;
    // a scene never saved is cooked as a save would write it (writeCookedScene's withAuthoredScene),
    // from its text; any other from its file
    const bool loaded = sceneProject.scene != nullptr;
    const bool authored = !cooksFromItsFile(sceneProject);
    cookPass.workThisStep |= authored ? CookLoaded : CookClosed;
    fs::path file = sceneProject.filepath;
    if (file.is_relative()) {
        file = facade().getProjectPath() / file;
    }
    // (another scene's, or this one's since it opened or closed)
    if (cookPass.slice && (cookPass.slice->sceneId != sceneProject.id || cookPass.slice->authored != authored)) {
        dropCookSlice();
    }
    // what its decode read changed since its last step: a decode now would give a scene half before
    // the change and half after
    if (cookPass.slice && (cookPass.slice->file != file || cookPass.slice->invalidated || stampCookSlicePrefabs() != cookPass.slice->prefabs)) {
        // held until those prefabs are quiet (stepCookPass)
        CookPass::Held& held = cookPass.held[sceneProject.id];
        held.prefabs.clear();
        for (const CookSlice::PrefabStamp& stamp : cookPass.slice->prefabs) held.prefabs.push_back(stamp.path);
        held.stamps = stampPrefabs(held.prefabs);
        held.quietSteps = 0;
        dropCookSlice();
        cookPass.restarts++;
        return false;
    }
    if (!cookPass.slice) {
        auto slice = std::make_unique<CookSlice>();
        slice->sceneId = sceneProject.id;
        slice->file = file;
        slice->authored = authored;
        if (!authored) {
            readNextCookScene();
            if (!cookPass.read || cookPass.readScene != sceneProject.id || !cookPass.read.isReady()) {
                return false;
            }
            slice->read = std::move(cookPass.read);
            cookPass.read.reset();
        }
        cookPass.slice = std::move(slice);
        try {
            if (authored) {
                // as withAuthoredScene makes its copy: its unsaved edits included, through text
                applyFirstDrawSettings(&sceneProject);
                cookPass.slice->authoredRoot = YAML::Load(YAML::Dump(Stream::encodeSceneProject(&facade(), &sceneProject)));
            }
            // (a read that failed throws its error here)
            const YAML::Node& root = authored ? cookPass.slice->authoredRoot : cookPass.slice->read.get().root;
            SceneProject identity;
            identity.id = COOK_SLICE_SCENE_ID;
            identity.filepath = sceneProject.filepath;
            identity.name = sceneProject.name;
            cookPass.slice->probe.reset(startRuntimeClone(&identity, root));
            Stream::beginSceneProjectEntities(cookPass.slice->probe.get(), root);
            const YAML::Node entities = root["entities"];
            cookPass.slice->nodes = entities.IsSequence() ? entities.size() : 0;
        } catch (const std::exception& e) {
            Out::warning("Scene '%s' not cooked for the project's CMake build: %s", sceneProject.name.c_str(), e.what());
            dropCookSlice();
            cooked = loaded;
            return true;
        }
        // a loaded scene's text is a step's work of its own
        if (spent()) {
            cookPass.slice->prefabs = stampCookSlicePrefabs();
            return false;
        }
    }
    CookSlice& slice = *cookPass.slice;
    bool decoded = false;
    try {
        // the world values once a step (WorldTransformScope is the thread's: one open across frames
        // would hold back those of whatever else the main thread decodes meanwhile)
        WorldTransformScope worldTransforms(slice.probe->scene);
        const YAML::Node entities = (slice.authored ? slice.authoredRoot : slice.read.get().root)["entities"];
        const PrefabImportTemplates::Use templates(*cookPass.templates);
        while (slice.nextNode < slice.nodes) {
            std::vector<fs::path> instanced;
            collectNodePrefabs(entities[slice.nextNode], instanced);
            if (!instanced.empty() && !prepareCookTemplates(std::move(instanced), spent)) {
                slice.prefabs = stampCookSlicePrefabs();
                return false;
            }
            Stream::decodeSceneProjectEntity(&facade(), slice.probe.get(), entities[slice.nextNode++]);
            decoded = true;
            cookPass.nodesThisStep++;
            if (spent()) {
                break;
            }
        }
    } catch (const std::exception& e) {
        slice.probe->reservedEntityIds.clear();
        Out::warning("Scene '%s' not cooked for the project's CMake build: %s", sceneProject.name.c_str(), e.what());
        dropCookSlice();
        cooked = loaded;
        return true;
    }
    // the end and the cook in a step of their own once the last nodes spent this one's budget
    if (slice.nextNode < slice.nodes || (decoded && spent())) {
        slice.prefabs = stampCookSlicePrefabs();
        return false;
    }
    try {
        {
            WorldTransformScope worldTransforms(slice.probe->scene);
            Stream::endSceneProjectEntities(slice.probe.get());
        }
        finishRuntimeClone(slice.probe.get());
        if (slice.authored) {
            cookAuthoredScene(sceneProject, *slice.probe);
        } else {
            cookDecodedScene(sceneProject, *slice.probe);
        }
        cooked = true;
    } catch (const std::exception& e) {
        Out::warning("Scene '%s' not cooked for the project's CMake build: %s", sceneProject.name.c_str(), e.what());
    }
    // (a loaded scene counts as cooked, as writeCookedScene's did: the build's prefabs follow)
    cooked = cooked || loaded;
    dropCookSlice(true);
    return true;
}

void editor::Project::Impl::collectNodePrefabs(const YAML::Node& entityNode, std::vector<fs::path>& prefabs) {
    if (!entityNode.IsMap()) {
        return;
    }
    if (const YAML::Node components = entityNode["components"]; components && components.IsMap()) {
        if (const YAML::Node prefab = components["prefab"]; prefab && prefab.IsMap()) {
            const auto text = [&prefab](const char* key) {
                const YAML::Node value = prefab[key];
                return value && value.IsScalar() ? value.Scalar() : std::string();
            };
            if (const fs::path path = facade().prefabs().resolvePrefabPath(text("guid"), text("path")); !path.empty()) {
                prefabs.push_back(path);
            }
        }
    }
    const auto each = [&](const YAML::Node& nodes) {
        if (!nodes || !nodes.IsSequence()) return;
        for (const YAML::Node& node : nodes) collectNodePrefabs(node, prefabs);
    };
    each(entityNode["children"]);
    // (the ones a scene adds to an instance; any left out here are made as the import needs them)
    if (const YAML::Node instance = entityNode["prefabInstance"]; instance && instance.IsMap()) {
        each(instance["addedGameObjects"]);
    }
}

bool editor::Project::Impl::readCookPrefab(const fs::path& path) {
    const Prefab* loaded = facade().prefabs().getPrefab(path);
    if (loaded && loaded->registry) {
        return true;
    }
    const fs::path file = facade().getProjectPath() / path;
    const auto known = cookPass.prefabReads.find(path);
    if (known == cookPass.prefabReads.end()) {
        if (isPrefabFileCached(file)) {
            return true;
        }
        // the file alone, as a scene's (readNextCookScene): the project may close under it
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "cook-read-prefab";
        cookPass.prefabReads[path] = jobs::system().submit([file]() { return parsePrefabFile(file); }, options);
        return false;
    }
    if (!known->second) {
        return true;   // could not be read
    }
    if (!known->second.isReady()) {
        return false;
    }
    try {
        PrefabFileCache& read = known->second.get();
        prefabFileCache.erase(file);
        prefabFileCache.emplace(file, std::move(read));
        // (a file that changes later in the pass is read again, here too)
        cookPass.prefabReads.erase(known);
    } catch (const std::exception&) {
        // a missing or broken file: its load reads it again and says so
        known->second.reset();
    }
    return true;
}

bool editor::Project::Impl::prepareCookTemplates(std::vector<fs::path> prefabs, const std::function<bool()>& spent) {
    // a prefab that changes again and again would never be ready: its import makes what it needs
    static constexpr unsigned mostRestarts = 16;
    if (PrefabImportTemplates::isOff()) {
        return true;
    }
    // (every read at once: the next steps find them made)
    for (const fs::path& path : prefabs) {
        readCookPrefab(path);
    }
    std::set<fs::path> seen;
    bool made = false;
    for (size_t i = 0; i < prefabs.size(); i++) {
        const fs::path path = prefabs[i];
        if (!readCookPrefab(path)) {
            return false;
        }
        const Prefab* prefab = seen.insert(path).second ? facade().prefabs().loadPrefabAsset(path) : nullptr;
        if (!prefab || !prefab->registry) {
            continue;
        }
        const std::shared_ptr<PrefabImportTemplates::Asset> templates = cookPass.templates->forAsset(path, *prefab, assetDatabase.getVersion());
        const bool settles = cookPass.templates->getRestarts(path) <= mostRestarts;
        for (const Entity entity : prefab->registryEntities) {
            if (!settles || templates->has(entity)) {
                continue;
            }
            templates->object(entity);
            made = true;
            if (spent()) {
                return false;
            }
        }
        const auto nested = prefab->registry->getComponentArray<PrefabComponent>();
        for (size_t n = 0; n < nested->size(); n++) {
            const PrefabComponent& component = nested->getComponentFromIndex(n);
            if (const fs::path nestedPath = facade().prefabs().resolvePrefabPath(component.guid, component.path); !nestedPath.empty()) {
                prefabs.push_back(nestedPath);
            }
        }
    }
    return !made || !spent();
}

std::vector<editor::Project::Impl::CookSlice::PrefabStamp> editor::Project::Impl::stampCookSlicePrefabs() const {
    std::vector<CookSlice::PrefabStamp> stamps;
    for (const auto& [path, prefab] : prefabAssets) {
        if (prefab.instances.count(COOK_SLICE_SCENE_ID)) {
            stamps.push_back({path, &prefab, prefab.registry.get(), prefab.isModified.setCount(), prefab.contentVersion});
        }
    }
    return stamps;
}

std::vector<editor::Project::Impl::CookSlice::PrefabStamp> editor::Project::Impl::stampPrefabs(const std::vector<fs::path>& paths) const {
    std::vector<CookSlice::PrefabStamp> stamps;
    for (const fs::path& path : paths) {
        CookSlice::PrefabStamp stamp;
        stamp.path = path;
        if (const Prefab* prefab = facade().prefabs().getPrefab(path)) {
            stamp.prefab = prefab;
            stamp.registry = prefab->registry.get();
            stamp.modifiedSets = prefab->isModified.setCount();
            stamp.contentVersion = prefab->contentVersion;
        }
        stamps.push_back(stamp);
    }
    return stamps;
}

void editor::Project::Impl::dropCookSlice(bool inSteps) {
    if (!inSteps) {
        cookPass.unloaded.clear();
    }
    if (!cookPass.slice) {
        return;
    }
    std::shared_ptr<CookSlice> slice = std::move(cookPass.slice);
    if (slice->probe) {
        facade().deleteSceneProject(slice->probe.get());
        slice->probe.reset();
    }
    // forget the prefab instances the probe registered
    facade().prefabs().cleanupPrefabsForScene(COOK_SLICE_SCENE_ID, inSteps ? &cookPass.unloaded : nullptr);
    if (inSteps) {
        // only its document is left, which nothing else holds: freeing that of a large scene takes
        // longer than its cook
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "cook-free-scene";
        jobs::system().submit([slice = std::move(slice)]() mutable { slice.reset(); }, options);
    }
}

editor::ProjectCook::CookProgress editor::ProjectCook::getCookProgress() const {
    CookProgress progress;
    progress.pass = impl->cookPass.id;
    progress.active = impl->cookPass.active;
    progress.total = impl->cookPass.queue.size();
    progress.done = std::min(impl->cookPass.next, impl->cookPass.queue.size());
    progress.steps = impl->cookPass.steps;
    progress.restarts = impl->cookPass.restarts;
    progress.longestStepMs = impl->cookPass.longestStepMs;
    progress.stepTimesKept = impl->cookPass.stepMs.size();
    progress.mostNodesInAStep = impl->cookPass.mostNodesInAStep;
    progress.stepsSharingAFrame = impl->cookPass.stepsSharingAFrame;
    progress.longestLoadedMs = impl->cookPass.longestLoadedMs;
    progress.longestClosedMs = impl->cookPass.longestClosedMs;
    progress.longestBakeMs = impl->cookPass.longestBakeMs;
    progress.lastStepMs = impl->cookPass.lastStepMs;
    progress.reading = impl->cookPass.active && impl->cookPass.read && !impl->cookPass.read.isReady();
    progress.prefabsToFree = impl->cookPass.unloaded.size();
    return progress;
}

void editor::ProjectCook::cancelCookPass() {
    if (!impl->cookPass.active) return;
    // what it cooked stays, the rest waits for the next pass (or a script build), the scene half
    // decoded too
    impl->cookPass.queue.resize(impl->cookPass.next);
    impl->cookPass.held.clear();
    impl->dropCookSlice();
}

// The editor's cache held one generated C++ file per scene and prefab before S98: a build
// compiles every source under the project, so they go
void editor::ProjectCook::removeGeneratedSceneSources() {
    safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
    const fs::path generated = facade().getProjectInternalPath() / "generated";
    std::error_code ec;
    std::vector<fs::path> stale;
    for (auto it = fs::directory_iterator(generated, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = FileUtils::pathToUtf8(it->path().filename());
        const std::string ext = FileUtils::pathToUtf8(it->path().extension());
        if ((name.rfind("scene_", 0) == 0 || name.rfind("prefab_", 0) == 0) && (ext == ".cpp" || ext == ".h")) stale.push_back(it->path());
    }
    for (const fs::path& file : stale) {
        std::error_code removeError;
        FileUtils::removePath(file, removeError);
    }
    // the default sky's embedded faces the scene sources included
    std::error_code removeError;
    FileUtils::removePath(generated / "sky", removeError);
}

void editor::Project::Impl::configureGenerator() {
    // the project's own CMake build starts the selected scene (in Prefab Mode, the scene behind it)
    const uint32_t selectedRegular = facade().prefabs().getSceneBehindPrefabStage(selectedScene);
    cook::GameConfigTarget target;
    const SceneProject* selectedProject = facade().getScene(selectedRegular);
    // (a scene opened without being listed is in no build, S98 REQ-28)
    target.startScene = selectedProject && selectedProject->inBuild ? selectedRegular : startSceneId;
    target.fallbackName = libName;
    target.prefabs = cookedCachePrefabs;
    const player::PlayerConfig game = cook::makeGameConfig(facade(), target);
    {
        safewrite::EditorInternal ownInternal(facade().getProjectInternalPath());
        FileUtils::writeIfChanged(facade().cook().getCookedCacheDir() / "game.json", game.toJson().dump(2) + "\n");
    }

    // the Play library links the frameworks the drop-in plugin folders add too (S103 R22)
    generator.setMacOSFrameworks(NativePlugins::scan(facade().getProjectPath()).folders.empty() ? macOSProjectSettings.frameworks
                                                                                       : NativePluginMerge::compute(facade()).macos.frameworks);
    generator.configure(libName, collectAllSceneCppScripts(), facade().getProjectPath(), facade().getProjectInternalPath(), facade().getAssetsPath(), facade().getLuaPath(),
                        facade().scripts().getBuildScriptDirs(), facade().settings().getCxxStandard(), vsyncEnabled, facade().settings().getWindowSettings());
}

uint64_t editor::Project::Impl::projectInputs(const std::function<bool(const std::string&)>& leftOut, uint64_t database) const {
    // the files under an Excluded Folder and outside the project are in no list, and a scene may name one
    const auto outside = [this](const fs::path& folder) {
        const fs::path relative = facade().normalizeToProjectRelative(folder);
        return relative.is_absolute() || (!relative.empty() && *relative.begin() == "..");
    };
    if (!usesProjectFileList() || !assetDatabase.isOpen() || !excludedFolders.empty() || outside(facade().getAssetsPath()) || outside(facade().getLuaPath())) {
        return 0;
    }
    const std::vector<std::string>& files = projectFileList->files();
    if (!projectFileList->vouched()) {
        return 0;
    }
    uint64_t key = 1469598103934665603ull;
    const auto addNumber = [&key](uint64_t value) { key = (key ^ value) * 1099511628211ull; };
    const auto addText = [&](const std::string& text) {
        for (const char c : text) addNumber(static_cast<unsigned char>(c));
        addNumber(text.size());
    };
    for (const std::string& file : files) {
        if (leftOut(file)) continue;
        addText(file);
        addNumber(projectFileList->serialOf(file));
    }
    addNumber(database);
    // the Project Settings as they are, saved or not
    addText(YAML::Dump(Stream::encodeProject(const_cast<Project*>(&facade()))));
    return key != 0 ? key : 1;
}

uint64_t editor::Project::Impl::cookInputs() const {
    // (a C++ source is compiled, never read by a decode: a Script's properties come from its header)
    uint64_t key = projectInputs([](const std::string& file) { return Util::isSourceFile(file); }, assetDatabase.getVersion());
    if (key == 0) {
        return 0;
    }
    // the prefabs' changes in memory, saved or not. One as its file was loaded adds nothing: the
    // file's serial is in already, and the cook itself loads and unloads prefabs
    const auto addNumber = [&key](uint64_t value) { key = (key ^ value) * 1099511628211ull; };
    for (const auto& [path, prefab] : prefabAssets) {
        if (prefab.isModified.setCount() == 0 && prefab.contentVersion <= 1) continue;
        for (const char c : path.generic_string()) addNumber(static_cast<unsigned char>(c));
        addNumber(prefab.isModified.setCount());
        addNumber(prefab.contentVersion);
    }
    return key != 0 ? key : 1;
}

std::vector<editor::SceneScriptSource> editor::ProjectScripts::prepareScriptBuild() {
    // taken before the cooks: what changes while they run is a change since
    const uint64_t inputs = impl->cookInputs();
    bool cookedAny = false;
    bool current = false;
    for (SceneProject& sceneProject : impl->scenes) {
        if (!sceneProject.scene) continue;
        // (the scripts to build are those of the scene as it is, its cook what its file holds)
        updateSceneCppScripts(&sceneProject);
        // (a file outside the project has no serial)
        const bool known = inputs != 0 && impl->cooksFromItsFile(sceneProject) &&
                           impl->projectFileList->serialOf(FileUtils::pathToGenericUtf8(facade().normalizeToProjectRelative(sceneProject.filepath))) != 0;
        const auto last = impl->scriptBuildCooks.find(sceneProject.id);
        if (known && last != impl->scriptBuildCooks.end() && last->second == inputs && impl->hasCookedScene(sceneProject.id)) {
            current = true;
            continue;
        }
        if (impl->cookMissingScene(sceneProject)) {
            cookedAny = true;
            if (known) impl->scriptBuildCooks[sceneProject.id] = inputs;
        }
    }
    if (cookedAny || (current && impl->scriptBuildPrefabs != inputs)) impl->writeCookedPrefabs();
    impl->writeMissingCookedScenes();
    // (whichever of the two wrote them, from what `inputs` says)
    if (cookedAny || current) impl->scriptBuildPrefabs = inputs;
    impl->configureGenerator();
    impl->generatedSourcesDirty.store(false);
    return impl->collectAllSceneCppScripts();
}

void editor::ProjectCook::updateGeneratedSources(int editorFrame) {
    if ((!impl->generatedSourcesDirty.load() && !impl->cookPass.active) || facade().isAnyScenePlaying()) {
        return;
    }
    // An export clears, rewrites and copies the folder from its own thread: the flag stays set
    // until it has finished, so the change is regenerated after the build
    std::lock_guard<std::mutex> lock(impl->generatedMutex);
    if (impl->generatedExports > 0) {
        return;
    }
    if (!impl->cookPass.active) {
        impl->generatedSourcesDirty.store(false);

        // nothing to update until a save or play creates the build
        std::error_code ec;
        if (!fs::exists(facade().getProjectPath() / "CMakeLists.txt", ec)) {
            return;
        }
        impl->startCookPass();
    }

    // a few top-level GameObjects of a scene a step (the editor stays responsive while a big
    // project's scenes cook), a closed one's file read ahead on a job; one top-level instance of a
    // large prefab is still one step, of copies: its GameObjects were made ready before (#1443). A
    // stall is named (hang reports, get_editor_health), not "unknown"
    const diag::PhaseScope phase("Cooking scenes for the project's build");
    const auto stepStart = std::chrono::steady_clock::now();
    impl->cookPass.nodesThisStep = 0;
    impl->cookPass.workThisStep = 0;
    try {
        impl->stepCookPass(impl->cookStepBudgetMs);
    } catch (const std::exception& e) {
        impl->cookPass.active = false;
        impl->cookPass.templates.reset();
        impl->dropCookSlice();
        Out::error("Failed to update generated sources: %s", e.what());
    }
    const double stepMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stepStart).count();
    const uint8_t work = impl->cookPass.workThisStep;
    impl->cookPass.steps++;
    impl->cookPass.longestStepMs = std::max(impl->cookPass.longestStepMs, stepMs);
    impl->cookPass.mostNodesInAStep = std::max(impl->cookPass.mostNodesInAStep, impl->cookPass.nodesThisStep);
    if (editorFrame >= 0 && editorFrame == impl->cookPass.lastFrame) impl->cookPass.stepsSharingAFrame++;
    impl->cookPass.lastFrame = editorFrame;
    if (work & Project::Impl::CookLoaded) impl->cookPass.longestLoadedMs = std::max(impl->cookPass.longestLoadedMs, stepMs);
    else if (work & Project::Impl::CookBake) impl->cookPass.longestBakeMs = std::max(impl->cookPass.longestBakeMs, stepMs);
    else if ((work & Project::Impl::CookClosed) && !(work & Project::Impl::CookFinal)) impl->cookPass.longestClosedMs = std::max(impl->cookPass.longestClosedMs, stepMs);
    if (work & Project::Impl::CookFinal) impl->cookPass.lastStepMs = std::max(impl->cookPass.lastStepMs, stepMs);
    if (impl->cookPass.keepStepTimes) impl->cookPass.stepMs.push_back(stepMs);
    // the pass's frames, for the MCP tests' budgets (a stall sampled from outside cannot tell them)
    if (impl->cookPass.keepStepTimes && !impl->cookPass.active) {
        const CookProgress progress = getCookProgress();
        std::vector<double> sorted = impl->cookPass.stepMs;
        std::sort(sorted.begin(), sorted.end());
        const double p99 = sorted[std::min(sorted.size() - 1, static_cast<size_t>(0.99 * static_cast<double>(sorted.size())))];
        std::fprintf(stderr, "JASPER_TEST_EDITOR: cook pass %llu: %zu of %zu scenes, %zu steps, longest %.1f ms, p99 %.1f ms, %u restarts, "
                     "at most %zu top-level GameObjects a step, %zu steps sharing a frame; longest step of a loaded scene %.1f ms, "
                     "of a closed scene %.1f ms, of a bake %.1f ms, the last %.1f ms\n",
                     static_cast<unsigned long long>(progress.pass), progress.done, progress.total, progress.steps, progress.longestStepMs,
                     p99, progress.restarts, progress.mostNodesInAStep, progress.stepsSharingAFrame, progress.longestLoadedMs,
                     progress.longestClosedMs, progress.longestBakeMs, progress.lastStepMs);
        std::fflush(stderr);
    }
}

void editor::ProjectCook::markGeneratedSourcesDirty() {
    impl->generatedSourcesDirty.store(true);
}

void editor::ProjectCook::beginGeneratedExport() {
    std::lock_guard<std::mutex> lock(impl->generatedMutex);
    impl->generatedExports++;
}

bool editor::ProjectCook::isGeneratedExportRunning() const {
    std::lock_guard<std::mutex> lock(impl->generatedMutex);
    return impl->generatedExports > 0;
}

void editor::ProjectCook::endGeneratedExport() {
    std::lock_guard<std::mutex> lock(impl->generatedMutex);
    if (impl->generatedExports > 0) impl->generatedExports--;
}

void editor::Project::saveSceneToPathAsync(uint32_t sceneId, const std::filesystem::path& path, std::function<void(bool)> callback,
        DegradedSavePolicy policy) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        if (callback) callback(false);
        return;
    }

    if (sceneProject->playState != ScenePlayState::STOPPED) {
        impl->reportSceneSaveFailure("Couldn't save scene \"" + sceneProject->name + "\" now: it is saving or Play is starting. Save it again when that is done.");
        if (callback) callback(false);
        return;
    }
    // refused here, before the worker, so a dialog hears of it at once
    if (const std::string problem = sceneSavePathProblem(sceneId, path); !problem.empty()) {
        impl->reportSceneSaveFailure("Couldn't save scene \"" + sceneProject->name + "\": " + problem + ".");
        if (callback) callback(false);
        return;
    }

    if (policy == DegradedSavePolicy::Refuse && impl->refuseSceneFileThatLooksReplaced(*sceneProject, path)) {
        if (callback) callback(false);
        return;
    }
    if (impl->refuseChangedAssetFiles(*sceneProject, policy)) {
        impl->refusedSaves.insert(sceneId);
        if (callback) callback(false);
        return;
    }

    editor::getEditorHost().stopTransientPreviews();
    impl->stopVertexAnimatorPreviews();
    // the prefabs this save upgrades, as their files are now: its instances follow only while it is
    // not saving yet
    for (const fs::path& filepath : prefabs().prefabsSavedWith(sceneId)) {
        const Prefab* prefab = prefabs().getPrefab(filepath);
        if (prefab && !prefab->isModified) prefabs().readPrefabIfChanged(filepath);
    }
    NavigationEditor::get().saveSceneAssets(this, *sceneProject);
    // its dirty Voxel Volumes (T6 R77): the store's tables belong to this thread
    saveSceneVoxelAssets(*this, *sceneProject);
    // its paint not on disk yet (V1 R8): the live values belong to this thread too
    saveSceneVertexColors(*this, *sceneProject);
    // (one changed since the question above)
    if (!EditedAssetFiles::get().waiting(*this, *sceneProject).empty()) {
        impl->refusedSaves.insert(sceneId);
        if (callback) callback(false);
        return;
    }
    // its large meshes to .mesh assets (S98 F1), here: they edit the scene's components
    MeshAssetFiles::extractScene(*this, *sceneProject, path.is_relative() ? getProjectPath() / path : path);
    resolveSceneAssetRefs(*sceneProject, false);
    // a Button edited since the last update writes the image its transition shows (#615)
    sceneProject->scene->getSystem<UISystem>()->applyButtonUpdates();
    stopCameraShakePreviews();

    sceneProject->playState = ScenePlayState::SAVING;
    // The scene is encoded here, on this thread: the encode, its shader keys and its prefabs'
    // saves read and change the prefab registry, the scene and the asset database, which the
    // frames, the Inspector, Prefab Mode and MCP calls go on using while the worker runs (#1426).
    // The worker makes the text of that and writes it: an edit made meanwhile is the next save's
    const std::string oldFilepath = sceneProject->filepath.string();
    auto prepared = std::make_shared<Impl::PreparedSceneSave>();
    bool ready = false;
    try {
        ready = impl->prepareSceneSave(sceneProject, path, false, policy, nullptr, *prepared);
    } catch (const std::exception& e) {
        // never left saving: every edit, Play and the exit wait for that to end
        impl->reportSceneSaveFailure("Couldn't save scene \"" + sceneProject->name + "\": " + e.what() +
                               ". Your changes are still in the editor.");
    }
    if (!ready) {
        sceneProject->playState = ScenePlayState::STOPPED;
        if (callback) callback(false);
        return;
    }

    // a long disk write: the io-write channel (one write at a time, in order)
    // the worker writes in the write scope of the thread that started it (an MCP call's project)
    const std::vector<fs::path> writeRoot = safewrite::Scope::currentRoots();
    const bool writeStrict = safewrite::Scope::currentStrict();
    jobs::SubmitOptions saveOptions;
    saveOptions.name = "scene-save";
    impl->sceneSaveTask = jobs::system().ioWriteChannel().submit([this, sceneId, prepared, oldFilepath, writeRoot, writeStrict,
                                                            callback = std::move(callback)]() mutable {
        {
            safewrite::Scope scope(writeRoot, writeStrict);
            // the MCP tests of calls that arrive during a save (a large scene's) hold the save open
            static const int testDelayMs = []() {
                const char* value = std::getenv("JASPER_TEST_SCENE_SAVE_DELAY_MS");
                if (value && std::strcmp(value, "until-unlock") == 0) return -1;
                return value ? std::max(0, std::atoi(value)) : 0;
            }();
            if (testDelayMs < 0 && !jobs::isMainThread()) {
                // The test owns this lock in the editor's scratch working directory until
                // the edit has queued behind the save. Process exit releases it too.
                io::ScopedFileLock held("scene-save.lock");
            }
            if (testDelayMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(testDelayMs));
            Impl::writePreparedScene(*prepared);
            if (prepared->written.ok()) {
                prepared->sha1 = DocumentFiles::sha1(prepared->text);
                try {
                    prepared->references = impl->assetIndex.readFile(prepared->relPath.generic_string(), AssetType::Scene, prepared->guid);
                } catch (const std::exception&) {
                    // (read again on the main thread)
                    prepared->references = AssetIndex::ReadFile();
                }
            }
        }

        editor::getEditorHost().enqueueMainThreadTask([this, sceneId, prepared, oldFilepath, callback = std::move(callback)]() mutable {
            // (the worker may let go of `prepared` last)
            prepared->plainObjects.clear();
            bool success = false;
            try {
                if (SceneProject* sceneProject = getScene(sceneId); sceneProject && prepared->replaced) {
                    impl->refusedSaves.insert(sceneId);
                    impl->refuseSceneSave(*sceneProject);
                } else if (sceneProject) {
                    success = impl->finishSceneSave(sceneProject, *prepared, nullptr);
                    if (success) {
                        impl->afterSceneFileWritten(sceneProject, oldFilepath, prepared->fullPath, false);
                    }
                } else {
                    impl->reportSceneSaveFailure("The scene saving to \"" + FileUtils::pathToUtf8(prepared->relPath) + "\" was closed before its save ended" +
                                           (prepared->written.ok() ? std::string(": the file was written.") : std::string(".")));
                }
                if (success) {
                    success = saveProjectAfterScene();
                }
            } catch (const std::exception& e) {
                success = false;
                impl->reportSceneSaveFailure("Saving \"" + FileUtils::pathToUtf8(prepared->relPath) + "\" failed after its write: " + e.what() + ".");
            }

            if (SceneProject* sceneProject = getScene(sceneId)) {
                if (sceneProject->playState == ScenePlayState::SAVING) {
                    sceneProject->playState = ScenePlayState::STOPPED;
                }
            }

            if (callback) callback(success);
        });
    }, saveOptions);
}

bool editor::Project::sceneNeedsSave(uint32_t sceneId) const {
    if (hasSceneUnsavedChanges(sceneId)) {
        return true;
    }
    const SceneProject* sceneProject = getScene(sceneId);
    return sceneProject && sceneProject->scene && sceneProject->filepath.empty() && !isPlayRuntimeScene(sceneId) &&
           !prefabs().isPrefabStage(sceneId);
}

void editor::Project::saveAllScenes(std::function<void(bool)> callback, bool includeUntitled) {
    // first: a physics gesture that settles now commits, and its scene counts as changed below
    editor::getEditorHost().stopTransientPreviews();
    impl->stopVertexAnimatorPreviews();
    stopCameraShakePreviews();

    std::vector<uint32_t> sceneIds;
    // the prefab stages first: the scenes saved after them hold their assets' new state
    for (const auto& stage : impl->prefabStages) {
        if (prefabs().hasUnsavedPrefabStage(stage->sceneProject.id)) {
            sceneIds.push_back(stage->sceneProject.id);
        }
    }
    for (auto& sceneProject : impl->scenes) {
        if (hasSceneUnsavedChanges(sceneProject.id)) {
            sceneIds.push_back(sceneProject.id);
        }
    }
    // then the scenes never saved, unchanged ones too: each asks for its file (Unity's Save on an
    // Untitled scene), or nothing would ever keep them
    if (includeUntitled) {
        for (auto& sceneProject : impl->scenes) {
            if (sceneNeedsSave(sceneProject.id) && std::find(sceneIds.begin(), sceneIds.end(), sceneProject.id) == sceneIds.end()) {
                sceneIds.push_back(sceneProject.id);
            }
        }
    }

    if (includeUntitled) {
        impl->saveSceneListSequentially(std::move(sceneIds), [this](uint32_t id) { return sceneNeedsSave(id); }, std::move(callback));
    } else {
        impl->saveSceneListSequentially(std::move(sceneIds), [this](uint32_t id) { return hasSceneUnsavedChanges(id); }, std::move(callback));
    }
}

void editor::Project::saveLastSelectedScene(std::function<void(bool)> callback){
    saveScene(impl->selectedScene, callback);
}

AABB editor::Project::Impl::getEntityWorldAABB(Scene* scene, Entity entity, Scene* mainScene) const{
    AABB aabb;
    Signature signature = scene->getSignature(entity);

    if (signature.test(scene->getComponentId<SplineComponent>())){
        // what the spline generated (the road picks and frames as its GameObject), and its knots
        if (std::shared_ptr<SplineSystem> splines = scene->findSystem<SplineSystem>()){
            aabb = splines->getGeneratedBounds(entity);
        }
        const Transform* transform = scene->findComponent<Transform>(entity);
        if (transform){
            for (const spline::SplineKnot& knot : scene->getComponent<SplineComponent>(entity).spline.knots()){
                aabb.merge(transform->modelMatrix * knot.position);
            }
        }
        if (!aabb.isNull()){
            return aabb;
        }
    }

    if (signature.test(scene->getComponentId<MeshComponent>())){
        aabb = scene->getComponent<MeshComponent>(entity).worldAABB;
    }else if (signature.test(scene->getComponentId<UIComponent>())){
        aabb = scene->getComponent<UIComponent>(entity).worldAABB;
        if (!signature.test(scene->getComponentId<PolygonComponent>()) && signature.test(scene->getComponentId<RectTransformComponent>())){
            RectTransformComponent& layout = scene->getComponent<RectTransformComponent>(entity);
            if (layout.width > 0 && layout.height > 0){
                Vector2 center = GraphicUtils::getRectTransformCenter(scene, entity, layout);
                Transform& transform = scene->getComponent<Transform>(entity);
                aabb = transform.modelMatrix * AABB(-center.x, -center.y, 0, layout.width-center.x, layout.height-center.y, 0);
            }
        }
    }else if (signature.test(scene->getComponentId<LightComponent>()) ||
              signature.test(scene->getComponentId<Light2DComponent>()) ||
              signature.test(scene->getComponentId<CameraComponent>()) ||
              signature.test(scene->getComponentId<AudioSourceComponent>())){
        Transform& transform = scene->getComponent<Transform>(entity);
        float size = 16.0f;
        SceneRender* editorRender = nullptr;
        for (SceneProject* sceneProject : const_cast<Project*>(&facade())->getScenesAndPrefabStages()){
            if (sceneProject->scene == mainScene){
                editorRender = sceneProject->sceneRender;
                break;
            }
        }
        if (editorRender){
            size = editorRender->billboardScreenScale(transform.worldPosition, 16.0f);
        }else{
            Transform& camtransform = mainScene->getComponent<Transform>(mainScene->getCamera());
            CameraComponent& camera = mainScene->getComponent<CameraComponent>(mainScene->getCamera());
            if (camera.type == CameraType::CAMERA_ORTHO){
                float zoom = (camera.topClip - camera.bottomClip) / std::max(1.0f, (float)Engine::getCanvasHeight());
                size = 16.0f * zoom;
            }else{
                float dist = (transform.worldPosition - camtransform.worldPosition).length();
                size = dist * tan(camera.yfov) * 0.01f;
            }
        }
        aabb = transform.modelMatrix * AABB(-size, -size, -size, size, size, size);
    }else if (signature.test(scene->getComponentId<ShadowCaster2DComponent>())){
        const ShadowCaster2DComponent& occluder = scene->getComponent<ShadowCaster2DComponent>(entity);
        Transform& transform = scene->getComponent<Transform>(entity);

        // hug the polygon points; the entity origin is only the fallback when
        // there is nothing else to bound
        AABB localAABB(Vector3(0, 0, -1), Vector3(0, 0, 1));
        if (occluder.shape == ShadowCaster2DShape::POLYGON && occluder.points.size() > 0){
            localAABB.setNull();
            for (const Vector2& point : occluder.points){
                localAABB.merge(Vector3(point.x, point.y, 0.0f));
            }
            Vector3 mn = localAABB.getMinimum(); mn.z = -1.0f;
            Vector3 mx = localAABB.getMaximum(); mx.z = 1.0f;
            localAABB.setExtents(mn, mx);
        }
        aabb = transform.modelMatrix * localAABB;
    }else if (signature.test(scene->getComponentId<PointsComponent>()) || signature.test(scene->getComponentId<LineRendererComponent>())){
        if (signature.test(scene->getComponentId<Transform>())) {
            const Transform& transform = scene->getComponent<Transform>(entity);
            const Transform& camtransform = mainScene->getComponent<Transform>(mainScene->getCamera());
            const CameraComponent& camera = mainScene->getComponent<CameraComponent>(mainScene->getCamera());

            auto mergeWorldPoint = [&](const Vector3& worldPos) {
                float size;
                if (camera.type == CameraType::CAMERA_PERSPECTIVE) {
                    float dist = (worldPos - camtransform.worldPosition).length();
                    size = dist * std::tan(camera.yfov) * 0.01f;
                } else {
                    size = (camera.topClip - camera.bottomClip) * 0.02f;
                }
                if (size < 0.001f) size = 0.001f;
                aabb.merge(AABB(worldPos.x - size, worldPos.y - size, worldPos.z - size,
                                worldPos.x + size, worldPos.y + size, worldPos.z + size));
            };

            // Always include the entity origin
            mergeWorldPoint(transform.worldPosition);

            if (signature.test(scene->getComponentId<PointsComponent>())){
                const PointsComponent& pts = scene->getComponent<PointsComponent>(entity);
                for (const PointData& pt : pts.points) {
                    if (!pt.visible) continue;
                    mergeWorldPoint(transform.modelMatrix * pt.position);
                }
            }

            if (signature.test(scene->getComponentId<LineRendererComponent>())){
                // either mode, world or local space points; a ribbon of world widths around them
                const LineRendererComponent& lines = scene->getComponent<LineRendererComponent>(entity);
                const float half = (lines.loadedRibbon && lines.widthUnit == LineWidthUnit::World)
                    ? lines.ribbon.maxHalfWidth * LineRibbonBuilder::boundsGrowth(lines.numCornerVertices) : 0.0f;
                for (const Vector3& point : SceneRender::getLinePointWorldPositions(lines, transform)) {
                    mergeWorldPoint(point);
                    if (half > 0.0f) aabb.merge(AABB(point.x - half, point.y - half, point.z - half, point.x + half, point.y + half, point.z + half));
                }
            }
        }
    }

    return aabb;
}

AABB editor::Project::Impl::getEntityLocalAABB(Scene* scene, Entity entity) const{
    AABB aabb;
    Signature signature = scene->getSignature(entity);

    if (signature.test(scene->getComponentId<SplineComponent>())){
        for (const spline::SplineKnot& knot : scene->getComponent<SplineComponent>(entity).spline.knots()){
            aabb.merge(knot.position);
        }
        const Transform* transform = scene->findComponent<Transform>(entity);
        std::shared_ptr<SplineSystem> splines = scene->findSystem<SplineSystem>();
        if (transform && splines){
            const AABB generated = splines->getGeneratedBounds(entity);
            if (!generated.isNull()){
                aabb.merge(transform->modelMatrix.inverse() * generated);
            }
        }
        if (!aabb.isNull()){
            return aabb;
        }
    }

    if (signature.test(scene->getComponentId<MeshComponent>())){
        aabb = SceneRender::getMeshLocalAABB(scene->getComponent<MeshComponent>(entity));
    }else if (signature.test(scene->getComponentId<UIComponent>())){
        aabb = scene->getComponent<UIComponent>(entity).aabb;
        if (!signature.test(scene->getComponentId<PolygonComponent>()) && signature.test(scene->getComponentId<RectTransformComponent>())){
            RectTransformComponent& layout = scene->getComponent<RectTransformComponent>(entity);
            if (layout.width > 0 && layout.height > 0){
                Vector2 center = GraphicUtils::getRectTransformCenter(scene, entity, layout);
                aabb = AABB(-center.x, -center.y, 0, layout.width-center.x, layout.height-center.y, 0);
            }
        }
    }else if (signature.test(scene->getComponentId<LightComponent>()) ||
              signature.test(scene->getComponentId<Light2DComponent>()) ||
              signature.test(scene->getComponentId<CameraComponent>()) ||
              signature.test(scene->getComponentId<AudioSourceComponent>())){
        aabb = AABB::ZERO;
    }else if (signature.test(scene->getComponentId<ShadowCaster2DComponent>())){
        const ShadowCaster2DComponent& occluder = scene->getComponent<ShadowCaster2DComponent>(entity);
        aabb.setNull();
        if (occluder.shape == ShadowCaster2DShape::POLYGON && occluder.points.size() > 0){
            // hug the polygon points only
            for (const Vector2& point : occluder.points){
                aabb.merge(Vector3(point.x, point.y, 0.0f));
            }
        }else{
            aabb.merge(Vector3::ZERO); // fallback: the entity origin
        }
    }else if (signature.test(scene->getComponentId<PointsComponent>()) || signature.test(scene->getComponentId<LineRendererComponent>())){
        aabb.setNull();
        // Always include the entity origin (local space zero)
        aabb.merge(Vector3::ZERO);
        if (signature.test(scene->getComponentId<PointsComponent>())){
            const PointsComponent& pts = scene->getComponent<PointsComponent>(entity);
            for (const PointData& pt : pts.points) {
                if (!pt.visible) continue;
                aabb.merge(pt.position);
            }
        }
        if (signature.test(scene->getComponentId<LineRendererComponent>()) && signature.test(scene->getComponentId<Transform>())){
            SceneRender::mergeLineLocalPoints(aabb, scene->getComponent<LineRendererComponent>(entity), scene->getComponent<Transform>(entity));
        }
    }

    return aabb;
}

Entity editor::Project::Impl::findBestEntityByRay(const std::vector<Entity>& entities, Scene* scene, const Ray& ray, Scene* sizeScene, SceneType sceneType, float& distance, size_t& index, bool iconsDrawn) const{
    // triangle-exact through the scene's picking BVH (editor/picking/ScenePicker.h)
    return ScenePicker(const_cast<Project*>(&facade())).bestOnRay(entities, scene, ray, sizeScene, sceneType, distance, index, iconsDrawn);
}

bool editor::Project::Impl::selectEntitiesInRect(uint32_t sceneId, const std::vector<Entity>& entities, Scene* scene, const Matrix4& vpMatrix, Vector2 start, Vector2 end, const SceneProject* viewScene){
    Vector2 minRect = Vector2(std::min(start.x, end.x), std::min(start.y, end.y));
    Vector2 maxRect = Vector2(std::max(start.x, end.x), std::max(start.y, end.y));

    // the BVH's frustum of the rectangle finds what may be inside (R15), the corner rule decides
    const SceneProject* sceneProject = facade().getScene(sceneId);
    ScenePicker picker(&facade());
    PickFilter filter = picker.makeFilter(sceneProject, viewScene, true);
    auto listed = std::make_shared<std::unordered_set<Entity>>(entities.begin(), entities.end());
    filter.accept = [listed](Entity entity){ return listed->count(entity) > 0; };
    Plane planes[6];
    ScenePicker::rectPlanes(vpMatrix, minRect, maxRect, planes);
    std::vector<Entity> candidates;
    scene->getPickBvh().frustum(planes, filter, candidates);
    // icons and handles have no leaf of their own (only bounds the view sizes)
    for (Entity entity : entities){
        if (!scene->isEntityCreated(entity)) continue;
        const Signature signature = scene->getSignature(entity);
        if (signature.test(scene->getComponentId<MeshComponent>()) || signature.test(scene->getComponentId<UIComponent>())) continue;
        if (scene->getEntityEditorFlags(entity) & filter.excludeEditorFlags) continue;
        if (!(filter.layerMask & (1u << (scene->getEntityLayer(entity) & 31)))) continue;
        if (std::find(candidates.begin(), candidates.end(), entity) == candidates.end()){
            candidates.push_back(entity);
        }
    }
    // in the order of the list, as before
    std::unordered_set<Entity> inFrustum(candidates.begin(), candidates.end());

    bool found = false;
    for (auto& entity : entities) {
        if (!inFrustum.count(entity)) continue;
        if (!scene->isEntityCreated(entity)) continue;
        if (!scene->getSignature(entity).test(scene->getComponentId<Transform>())) continue;
        const Transform* drawnTransform = scene->findComponent<Transform>(entity);
        if (!drawnTransform || !drawnTransform->visible) continue;
        if (scene->hasInactiveEntities() && !scene->isEntityActiveInHierarchy(entity)) continue;

        AABB aabb = getEntityLocalAABB(scene, entity);

        if (!aabb.isNull() && !aabb.isInfinite()){
            Transform& transform = scene->getComponent<Transform>(entity);
            const Vector3* corners = aabb.getCorners();

            bool inside = true;
            for (int c = 0; c < 8; c++){
                Vector4 clipCorner = vpMatrix * transform.modelMatrix * Vector4(corners[c], 1.0);
                Vector3 ndcCorner = Vector3(clipCorner) / clipCorner.w;

                if (!(ndcCorner.x >= minRect.x && ndcCorner.x <= maxRect.x && ndcCorner.y >= minRect.y && ndcCorner.y <= maxRect.y)){
                    inside = false;
                    break;
                }
            }

            if (inside){
                facade().addSelectedEntity(sceneId, entity);
                found = true;
            }
        }
    }
    return found;
}

std::vector<Entity> editor::Project::Impl::getPickableEntities(const SceneProject* sceneProject) const{
    std::vector<Entity> entities = sceneProject->entities;
    // what a running scene made for itself is drawn too (and selectable, read-only)
    const std::vector<Entity> playCreated = facade().getPlayCreatedEntities(sceneProject);
    entities.insert(entities.end(), playCreated.begin(), playCreated.end());
    // an Audio Source slot is picked as its GameObject (ScenePicker::pickedEntity, S97 REQ-25)
    if (sceneProject->scene && sceneProject->scene->getComponentArray<AudioSourceComponent>()->size() > 0) {
        entities.erase(std::remove_if(entities.begin(), entities.end(), [sceneProject](Entity entity) {
            return AudioSourceSlots::isSlot(sceneProject->scene, entity);
        }), entities.end());
    }
    return entities;
}

std::vector<editor::Project::SceneViewLayer> editor::Project::getSceneViewLayers(uint32_t sceneId){
    std::vector<SceneViewLayer> layers;

    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || !sceneProject->scene || !sceneProject->sceneRender){
        return layers;
    }

    // after a game load replaced the played scene, the view draws the loaded scene in its place
    // (App::renderRunningScene), through the editor camera's mirror there
    SceneProject* replacing = getPlaySessionSceneId() == sceneId ? getReplacingMainScene(sceneId) : nullptr;
    if (replacing && (!replacing->scene || replacing->sceneViewMirror == NULL_ENTITY ||
                      !replacing->scene->findComponent<CameraComponent>(replacing->sceneViewMirror))){
        replacing = nullptr;
    }

    if (!replacing){
        SceneViewLayer base;
        base.sceneId = sceneId;
        base.sceneProject = sceneProject;
        base.base = true;
        base.running = sceneProject->playState == ScenePlayState::PLAYING || sceneProject->playState == ScenePlayState::PAUSED;
        layers.push_back(base);
    }

    const float width = (float)sceneProject->sceneRender->getViewWidth();
    const float height = (float)sceneProject->sceneRender->getViewHeight();
    if (width <= 0.0f || height <= 0.0f){
        return layers;
    }

    if (replacing){
        SceneViewLayer loaded;
        loaded.sceneId = replacing->id;
        loaded.sceneProject = replacing;
        loaded.running = true;
        loaded.view = makeLayerView(replacing->scene->getComponent<CameraComponent>(replacing->sceneViewMirror),
                                    replacing->scene->getComponent<Transform>(replacing->sceneViewMirror),
                                    Rect(0.0f, 0.0f, width, height), width, height, width, height);
        layers.push_back(loaded);
    }

    // as SceneRender draws them: through the layer scene's camera, over rect
    auto addLayer = [&](uint32_t layerId, SceneProject* layerScene, const Rect& rect, float canvasWidth, float canvasHeight, bool running){
        if (!layerScene || !layerScene->scene){
            return;
        }
        const Entity cameraEntity = layerScene->scene->getCamera();
        const CameraComponent* camera = layerScene->scene->findComponent<CameraComponent>(cameraEntity);
        const Transform* cameraTransform = layerScene->scene->findComponent<Transform>(cameraEntity);
        if (cameraEntity == NULL_ENTITY || !camera || !cameraTransform){
            return;
        }

        SceneViewLayer layer;
        layer.sceneId = layerId;
        layer.sceneProject = layerScene;
        layer.running = running;
        layer.view = makeLayerView(*camera, *cameraTransform, rect, width, height, canvasWidth, canvasHeight);
        layers.push_back(layer);
    };

    if (sceneProject->playState == ScenePlayState::STOPPED){
        // inline child scenes cover the view, their auto-resize cameras sized to it
        const Rect full(0.0f, 0.0f, width, height);
        for (const ChildSceneRef& childSceneRef : sceneProject->childScenes){
            SceneProject* childScene = getScene(childSceneRef.id);
            if (childScene && childScene->expandedInline && childScene->scene){
                addLayer(childSceneRef.id, childScene, full, width, height, false);
            }
        }
    }else if (getPlaySessionSceneId() == sceneId){
        // the running game's layer scenes over its canvas, their cameras as the game has them
        const Rect gameRect = sceneProject->sceneRender->getGameLayerRect((int)width, (int)height);
        for (SceneProject* runtime : getRunningRuntimeLayerScenes(sceneId)){
            if (runtime != replacing){
                addLayer(runtime->id, runtime, gameRect, 0.0f, 0.0f, true);
            }
        }
    }

    return layers;
}

bool editor::Project::isSceneViewLayer(uint32_t viewSceneId, uint32_t sceneId){
    if (sceneId == NULL_PROJECT_SCENE || sceneId == viewSceneId){
        return false;
    }
    const SceneProject* viewScene = getScene(viewSceneId);
    if (!viewScene){
        return false;
    }

    if (viewScene->playState == ScenePlayState::STOPPED){
        if (!hasChildScene(viewSceneId, sceneId)){
            return false;
        }
        const SceneProject* childScene = getScene(sceneId);
        return childScene && childScene->expandedInline && childScene->scene;
    }

    for (SceneProject* runtime : getRunningRuntimeLayerScenes(viewSceneId)){
        if (runtime->id == sceneId){
            return true;
        }
    }
    return false;
}

Entity editor::Project::findObjectByRay(uint32_t sceneId, float x, float y, uint32_t* outSceneId){
    if (outSceneId) *outSceneId = sceneId;

    SceneProject* scenedata = getScene(sceneId);
    if (!scenedata || !scenedata->scene || !scenedata->sceneRender){
        return NULL_ENTITY;
    }

    if (!outSceneId){
        Ray ray = scenedata->sceneRender->screenToRay(x, y);
        float distance = FLT_MAX;
        size_t index = 0;
        return impl->findBestEntityByRay(impl->getPickableEntities(scenedata), scenedata->scene, ray, scenedata->scene, scenedata->sceneType, distance, index);
    }

    // What is drawn on top is picked first: the layers in reverse drawing order, the
    // scene itself last. Inside a layer, the nearest (3D) or the last drawn (2D) wins.
    const std::vector<SceneViewLayer> layers = getSceneViewLayers(sceneId);
    for (size_t i = layers.size(); i-- > 0;){
        const SceneViewLayer& layer = layers[i];

        Ray ray;
        if (layer.base){
            ray = scenedata->sceneRender->screenToRay(x, y);
        }else{
            // outside its rect a layer draws nothing
            if (!layer.view.contains(x, y)) continue;
            ray = layer.view.ray(x, y);
        }

        Scene* layerScene = layer.sceneProject->scene;
        float distance = FLT_MAX;
        size_t index = 0;
        Entity hit = impl->findBestEntityByRay(impl->getPickableEntities(layer.sceneProject), layerScene, ray,
            layer.base ? scenedata->scene : layerScene, layer.sceneProject->sceneType, distance, index, layer.base);
        if (hit != NULL_ENTITY){
            *outSceneId = layer.sceneId;
            return hit;
        }
    }

    return NULL_ENTITY;
}

bool editor::Project::isEntityPickable(uint32_t sceneId, Entity entity) const{
    const SceneProject* scenedata = getScene(sceneId);
    if (!scenedata || !scenedata->scene) return false;

    Scene* scene = scenedata->scene;
    if (!scene->isEntityCreated(entity)) return false;
    if (!scene->getSignature(entity).test(scene->getComponentId<Transform>())) return false;

    AABB aabb = impl->getEntityLocalAABB(scene, entity);
    return !aabb.isNull() && !aabb.isInfinite();
}

bool editor::Project::selectObjectByRay(uint32_t sceneId, float x, float y, bool shiftPressed){
    SceneProject* scenedata = getScene(sceneId);
    if (!scenedata || !scenedata->sceneRender){
        return false;
    }

    uint32_t hitSceneId = sceneId;
    Entity selEntity = findObjectByRay(sceneId, x, y, &hitSceneId);

    if (!scenedata->sceneRender->isAnyGizmoSideSelected()){
        if (selEntity != NULL_ENTITY){
            // a selection is of one scene: Shift adds to it only within that scene
            if (!shiftPressed || getSelectedSceneForProperties() != hitSceneId){
                clearAllSelections(sceneId);
            }
            addSelectedEntity(hitSceneId, selEntity);
            setSelectedSceneForProperties(hitSceneId);
            return true;
        }

        clearAllSelections(sceneId);
        setSelectedSceneForProperties(sceneId);
    }

    return false;
}

bool editor::Project::selectObjectsByRect(uint32_t sceneId, Vector2 start, Vector2 end){
    SceneProject* scenedata = getScene(sceneId);
    if (!scenedata || !scenedata->sceneRender){
        return false;
    }

    clearAllSelections(sceneId);

    // The topmost scene with GameObjects inside the box takes the selection, as a click
    // would: a selection is of one scene
    const std::vector<SceneViewLayer> layers = getSceneViewLayers(sceneId);
    for (size_t i = layers.size(); i-- > 0;){
        const SceneViewLayer& layer = layers[i];
        const Matrix4 vpMatrix = layer.base
            ? scenedata->sceneRender->getCamera()->getViewProjectionMatrix()
            : layer.view.viewProjectionMatrix;

        if (impl->selectEntitiesInRect(layer.sceneId, impl->getPickableEntities(layer.sceneProject), layer.sceneProject->scene, vpMatrix, start, end,
                                 layer.base ? scenedata : nullptr)){
            setSelectedSceneForProperties(layer.sceneId);
            return true;
        }
    }

    setSelectedSceneForProperties(sceneId);
    return false;
}

uint32_t editor::Project::syncSceneRenderEditLayer(uint32_t sceneId){
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || !sceneProject->sceneRender){
        return sceneId;
    }

    const uint32_t propertiesSceneId = impl->selectedSceneForProperties;
    if (propertiesSceneId != sceneId && isSceneViewLayer(sceneId, propertiesSceneId)){
        SceneProject* layerScene = getScene(propertiesSceneId);
        if (layerScene && layerScene->scene && !layerScene->selectedEntities.empty()){
            for (const SceneViewLayer& layer : getSceneViewLayers(sceneId)){
                if (!layer.base && layer.sceneId == propertiesSceneId){
                    sceneProject->sceneRender->setEditLayer(propertiesSceneId, layerScene->scene, layer.view,
                        layerScene->selectedEntities, layerScene->entities, layer.running);
                    return propertiesSceneId;
                }
            }
        }
    }

    sceneProject->sceneRender->clearEditLayer();
    return sceneId;
}

void editor::Project::updateSceneRender(uint32_t sceneId){
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || !sceneProject->sceneRender){
        return;
    }

    syncSceneRenderEditLayer(sceneId);
    // a stopped scene's clock (its paused one: Engine::runFrame leaves it) moves with the editor's
    // frames while Always Refresh is on, once a frame, with its inline child scenes
    {
        const auto now = std::chrono::steady_clock::now();
        const double delta = sceneProject->editClockValid
            ? std::clamp(std::chrono::duration<double>(now - sceneProject->editClockLast).count(), 0.0, 0.25) : 0.0;
        sceneProject->editClockLast = now;
        sceneProject->editClockValid = true;
        // tile animations follow the same switch (R73): the scene clock is the option, not water alone
        if (sceneProject->scene && sceneProject->playState == ScenePlayState::STOPPED) {
            if (auto tilemaps = sceneProject->scene->findSystem<TilemapSystem>()) tilemaps->setPaused(!sceneProject->displaySettings.animateWater);
        }
        if (sceneProject->playState == ScenePlayState::STOPPED && sceneProject->displaySettings.animateWater && delta > 0.0){
            if (sceneProject->scene)
                sceneProject->scene->advanceSceneTime(delta, true);
            for (const ChildSceneRef& child : sceneProject->childScenes){
                SceneProject* childScene = getScene(child.id);
                if (childScene && childScene->expandedInline && childScene->scene && childScene->playState == ScenePlayState::STOPPED)
                    childScene->scene->advanceSceneTime(delta, true);
            }
        }
        // the Lighting window's Preview Effects (S105 R66) has its own clock, whatever Always Refresh says
        if (sceneProject->playState == ScenePlayState::STOPPED && sceneProject->scene && delta > 0.0)
            sceneProject->scene->advanceLightEffectsPreview(delta);
    }
    // the Validate Albedo Draw Mode's range (Project Settings > Graphics > Material Checks), read at the draw
    if (sceneProject->scene){
        if (RenderSystem* render = sceneProject->scene->getSystem<RenderSystem>().get())
            render->setValidateAlbedoRange(impl->procMatQa.validateAlbedoMin / 255.0f, impl->procMatQa.validateAlbedoMax / 255.0f);
    }
    // what the Scene view hides (R22, R23) has no icon or gizmo there either
    JE_PROFILE_SCOPE("Scene View Gizmos");
    sceneProject->sceneRender->update(sceneProject->selectedEntities, sceneview::visibleEntities(*sceneProject, sceneProject->entities),
                                      sceneProject->mainCamera, sceneProject->displaySettings);
}

std::vector<editor::SceneProject>& editor::Project::getScenes(){
    return impl->scenes;
}

const std::vector<editor::SceneProject>& editor::Project::getScenes() const{
    return impl->scenes;
}

std::vector<editor::TabEntry>& editor::Project::getTabs(){
    return impl->tabs;
}

const std::vector<editor::TabEntry>& editor::Project::getTabs() const{
    return impl->tabs;
}

// a scene or code tab holds its project path with '/' on every system (the workspace file keeps it so)
static std::string projectTabPath(editor::TabType type, const std::string& filepath){
    return type == editor::TabType::IMAGE_VIEWER ? filepath : editor::FileUtils::portablePath(filepath);
}

void editor::Project::addTab(TabType type, const std::string& filepath){
    if (!hasTab(type, filepath)){
        impl->tabs.push_back({type, projectTabPath(type, filepath)});
    }
}

void editor::Project::removeTab(TabType type, const std::string& filepath){
    const std::string key = projectTabPath(type, filepath);
    impl->tabs.erase(
        std::remove_if(impl->tabs.begin(), impl->tabs.end(), [&](const TabEntry& t){
            return t.type == type && t.filepath == key;
        }),
        impl->tabs.end()
    );
}

bool editor::Project::hasTab(TabType type, const std::string& filepath) const{
    const std::string key = projectTabPath(type, filepath);
    return std::any_of(impl->tabs.begin(), impl->tabs.end(), [&](const TabEntry& t){
        return t.type == type && t.filepath == key;
    });
}

template<typename T>
T* editor::Project::Impl::findScene(uint32_t sceneId) const {
    for (int i = 0; i < scenes.size(); i++) {
        if (scenes[i].id == sceneId) {
            return const_cast<T*>(&scenes[i]);
        }
    }
    return nullptr;
}

// Non-const version
editor::SceneProject* editor::Project::getScene(uint32_t sceneId) {
    if (SceneProject* sceneProject = impl->findScene<editor::SceneProject>(sceneId)) {
        return sceneProject;
    }
    // a prefab stage's scene (Prefab Mode) answers to its id like any scene
    if (SceneProject* stageScene = impl->findPrefabStageScene(sceneId)) {
        return stageScene;
    }
    if (impl->materialAssetScene && impl->materialAssetScene->id == sceneId) {
        return impl->materialAssetScene;
    }
    return impl->findPlayRuntimeScene(sceneId);
}

// Const version
const editor::SceneProject* editor::Project::getScene(uint32_t sceneId) const {
    if (const SceneProject* sceneProject = impl->findScene<const editor::SceneProject>(sceneId)) {
        return sceneProject;
    }
    if (const SceneProject* stageScene = impl->findPrefabStageScene(sceneId)) {
        return stageScene;
    }
    if (impl->materialAssetScene && impl->materialAssetScene->id == sceneId) {
        return impl->materialAssetScene;
    }
    return impl->findPlayRuntimeScene(sceneId);
}

editor::SceneProject* editor::Project::Impl::findPlayRuntimeScene(uint32_t sceneId) const {
    if (sceneId == NULL_PROJECT_SCENE || !hasPlayRuntimeIds.load(std::memory_order_acquire)) {
        return nullptr;
    }
    std::scoped_lock lock(playRuntimeIdMutex);
    auto it = playRuntimeIds.find(sceneId);
    return it != playRuntimeIds.end() ? it->second : nullptr;
}

void editor::Project::Impl::assignPlayRuntimeId(SceneProject* runtime) {
    if (!runtime) {
        return;
    }

    // What the copy holds before it runs is its own, as for the played scene at Play:
    // anything else is what the running game made (getPlayCreatedEntities)
    if (runtime->scene) {
        const std::vector<Entity> alive = runtime->scene->getEntityList();
        runtime->playStateEntities = std::set<Entity>(alive.begin(), alive.end());
    }

    static std::mutex generatorMutex;
    static std::mt19937 generator{std::random_device{}()};
    std::uniform_int_distribution<uint32_t> distribution(1, std::numeric_limits<uint32_t>::max());

    for (int attempt = 0; attempt < 1000; attempt++) {
        uint32_t candidate;
        {
            std::scoped_lock generatorLock(generatorMutex);
            candidate = distribution(generator);
        }
        if (findScene<SceneProject>(candidate)) {
            continue;
        }

        std::scoped_lock lock(playRuntimeIdMutex);
        if (playRuntimeIds.count(candidate)) {
            continue;
        }
        playRuntimeIds[candidate] = runtime;
        runtime->id = candidate;
        hasPlayRuntimeIds.store(true, std::memory_order_release);
        return;
    }

    Out::error("Could not allocate an id for the Play copy of scene '%s'", runtime->name.c_str());
}

void editor::Project::Impl::releasePlayRuntimeId(SceneProject* runtime, uint32_t sourceSceneId) {
    if (!runtime) {
        return;
    }

    std::scoped_lock lock(playRuntimeIdMutex);
    auto it = playRuntimeIds.find(runtime->id);
    if (it != playRuntimeIds.end() && it->second == runtime) {
        playRuntimeIds.erase(it);
    }
    runtime->id = sourceSceneId;
    hasPlayRuntimeIds.store(!playRuntimeIds.empty(), std::memory_order_release);
}

void editor::Project::Impl::discardPlayRuntimeState(uint32_t runtimeId, uint32_t sourceSceneId, uint32_t mainSceneId) {
    if (runtimeId == NULL_PROJECT_SCENE || runtimeId == sourceSceneId) {
        return;
    }

    // prefab instances the running game made in the copy, commands kept for it and
    // what the windows remember of it
    facade().prefabs().cleanupPrefabsForScene(runtimeId);
    CommandHandle::remove(runtimeId);
    editor::getEditorHost().clearSceneWindowState(runtimeId);

    if (selectedSceneForProperties == runtimeId) {
        selectedSceneForProperties = facade().getScene(mainSceneId) ? mainSceneId : selectedScene;
    }
}

std::vector<editor::SceneProject*> editor::Project::Impl::getPlayRuntimeScenesOf(uint32_t sceneId) {
    std::vector<SceneProject*> runtimes;

    std::scoped_lock lock(playSessionMutex);
    if (!activePlaySession || activePlaySession->mainSceneId != sceneId) {
        return runtimes;
    }
    for (const PlayRuntimeScene& entry : activePlaySession->runtimeScenes) {
        if (entry.ownedRuntime && entry.copy && entry.copy->id != entry.sourceSceneId) {
            runtimes.push_back(entry.copy);
        }
    }
    return runtimes;
}


// ------------------------------------------------------------------ C++ reload during Play (S23)

namespace {

    // what a script's generated binding depends on: its class and DPROPERTYs
    std::string scriptSourceSignature(const std::vector<editor::SceneScriptSource>& scripts) {
        std::vector<std::string> lines;
        for (const editor::SceneScriptSource& script : scripts) {
            std::string line = script.className + "|" + script.headerPath.generic_string();
            for (const editor::ScriptPropertyInfo& property : script.properties) {
                line += "|" + property.name + (property.isPtr ? "*" + property.ptrTypeName : std::string());
            }
            lines.push_back(line);
        }
        std::sort(lines.begin(), lines.end());
        std::string signature;
        for (const std::string& line : lines) signature += line + "\n";
        return signature;
    }

}

bool editor::ProjectScripts::startCppReload(const std::vector<fs::path>& changed, std::chrono::steady_clock::time_point firstSeen, std::string& error) {
    if (!impl->conector.isLibraryConnected()) {
        error = "this Play loaded no C++ script library (no C++ script is attached): the change is built at the next Play";
        return false;
    }
    if (impl->cppReload.running || impl->generator.isBuildInProgress()) {
        error = "a C++ build is running";
        return false;
    }
    if (impl->conector.generationCount() >= Conector::MAX_GENERATIONS) {
        error = "this Play has reloaded the C++ scripts " + std::to_string(Conector::MAX_GENERATIONS - 1) + " times: stop Play to reload again";
        getEditorHost().registerConfirmAlert("Stop Play?", "The C++ scripts were reloaded " + std::to_string(Conector::MAX_GENERATIONS - 1) +
            " times in this Play, the most one Play keeps loaded. Stop Play now to load the latest code?", [this]() { facade().stopActivePlay(); });
        return false;
    }

    // the DPROPERTYs as the headers declare them now; the generated binding is written again
    // only when a class or a property changed (Play reuses the edit-time scene: the scene
    // factories are never regenerated mid-Play)
    std::vector<SceneScriptSource> scripts = impl->generator.lastScriptSources();
    impl->cppReload.properties.clear();
    for (SceneScriptSource& script : scripts) {
        if (script.headerPath.empty()) continue;
        fs::path header = script.headerPath;
        if (header.is_relative()) header = facade().getProjectPath() / header;
        std::error_code ec;
        if (!fs::is_regular_file(header, ec)) continue;
        std::vector<ScriptProperty> parsed = ScriptParser::parseScriptProperties(header);
        script.properties = toScriptPropertyInfos(parsed);
        impl->cppReload.properties[script.className] = std::move(parsed);
    }
    if (scriptSourceSignature(scripts) != scriptSourceSignature(impl->generator.lastScriptSources())) {
        if (!impl->generator.rewriteScriptSources(scripts)) {
            error = "the script sources of this Play are not known";
            return false;
        }
        Out::info("C++ reload: the script bindings changed (a class or DPROPERTY), their sources are written again");
    }

    impl->cppReload.running = true;
    impl->cppReload.firstSeen = firstSeen;
    impl->cppReload.started = std::chrono::steady_clock::now();
    impl->cppReload.changed = changed;
    const fs::path buildPath = facade().getProjectInternalPath() / "build";
    FileUtils::writeIfChanged(facade().getProjectInternalPath() / "PluginGeneration.cmake", Generator::pluginGenerationCMake(impl->conector.generationCount()));
    ensureEngineLibraryHeaders();
    impl->generator.build(facade().getProjectPath(), buildPath, impl->playBuildKit.cCompiler, impl->playBuildKit.cxxCompiler, impl->playBuildKit.generator, impl->playBuildJobs);
    Out::info("C++ reload: building the scripts (the running code stays until the build is done)");
    return true;
}

void editor::ProjectScripts::updateCppReload() {
    if (!impl->cppReload.running || impl->generator.isBuildInProgress()) return;
    impl->cppReload.running = false;
    // the build's own events (diagnostics) first
    ScriptStatus::get().update();

    ScriptReloadService::Record record;
    record.language = "cpp";
    if (!impl->cppReload.changed.empty()) {
        const fs::path rel = impl->cppReload.changed.front().lexically_normal().lexically_relative(facade().getProjectPath().lexically_normal());
        record.path = rel.empty() || *rel.begin() == ".." ? impl->cppReload.changed.front().generic_string() : rel.generic_string();
    }
    if (!facade().isAnyScenePlaying()) return;

    if (!impl->generator.didLastBuildSucceed()) {
        record.ok = false;
        record.findings = ScriptStatus::get().state().cppRow.findings;
        record.cppState = "failed";
        Out::error("C++ reload: the build failed \xE2\x80\x94 the last good build keeps running");
        ScriptReloadService::get().cppReloadFinished(record);
        return;
    }

    const fs::path buildPath = facade().getProjectInternalPath() / "build";
    if (!impl->conector.connectNext(buildPath, impl->libName)) {
        record.ok = false;
        const Conector::LoadCheck& check = impl->conector.lastLoadCheck();
        record.findings.push_back({record.path, 0, 0, check.message});
        if (check.refused) {
            ScriptStatus::get().setCpp(CppScriptState::Refused, {}, check.message);
            record.cppState = "refused";
        } else {
            ScriptStatus::get().setCpp(CppScriptState::Failed, record.findings, "C++ library not loaded \xE2\x80\x94 using last good build");
            record.cppState = "failed";
        }
        ScriptReloadService::get().cppReloadFinished(record);
        return;
    }
    impl->applyCppReload();
}

void editor::Project::Impl::applyCppReload() {
    const auto swapStart = std::chrono::steady_clock::now();
    ScriptReloadService::Record record;
    record.language = "cpp";
    if (!cppReload.changed.empty()) {
        const fs::path rel = cppReload.changed.front().lexically_normal().lexically_relative(facade().getProjectPath().lexically_normal());
        record.path = rel.empty() || *rel.begin() == ".." ? cppReload.changed.front().generic_string() : rel.generic_string();
    }

    using ScriptBaseFn = ScriptBase* (*)(const char*, void*);
    const size_t oldGeneration = conector.currentGeneration();
    const size_t newGeneration = conector.generationCount() - 1;
    auto oldBase = reinterpret_cast<ScriptBaseFn>(conector.symbol(oldGeneration, "jasper_scriptBase"));
    auto newBase = reinterpret_cast<ScriptBaseFn>(conector.symbol(newGeneration, "jasper_scriptBase"));
    auto oldCleanup = reinterpret_cast<ObjectManager::ScriptHook>(conector.symbol(oldGeneration, "cleanupEntityScripts"));
    auto newInit = reinterpret_cast<ObjectManager::ScriptHook>(conector.symbol(newGeneration, "initEntityScripts"));
    if (!oldCleanup || !newInit) {
        record.ok = false;
        record.findings.push_back({record.path, 0, 0, "the script library has no initEntityScripts/cleanupEntityScripts"});
        record.cppState = "failed";
        ScriptStatus::get().setCpp(CppScriptState::Failed, record.findings, "C++ reload failed \xE2\x80\x94 using last good build");
        ScriptReloadService::get().cppReloadFinished(record);
        return;
    }

    int instances = 0;
    for (Scene* scene : facade().getPlayingScenes()) {
        // 1. the C++ instances' state: their DPROPERTYs, then their own hook
        struct Saved {
            Entity entity;
            size_t index;
            ScriptReloadState state;
        };
        std::vector<Saved> saved;
        std::vector<Entity> entities;
        auto scripts = scene->getComponentArray<ScriptComponent>();
        for (size_t i = 0; i < scripts->size(); i++) {
            const Entity entity = scripts->getEntity(i);
            ScriptComponent& component = scripts->getComponentFromIndex(i);
            bool any = false;
            for (size_t s = 0; s < component.scripts.size(); s++) {
                ScriptEntry& entry = component.scripts[s];
                if (entry.type != ScriptType::CPP || !entry.instance) continue;
                any = true;
                Saved item{entity, s, {}};
                for (ScriptProperty& property : entry.properties) {
                    property.syncFromMember();
                    item.state.values[property.name] = property.value;
                }
                if (ScriptBase* base = oldBase ? oldBase(entry.className.c_str(), entry.instance) : nullptr) {
                    try {
                        base->saveReloadState(item.state);
                    } catch (const std::exception& e) {
                        Out::error("%s::saveReloadState threw: %s", entry.className.c_str(), e.what());
                    }
                }
                saved.push_back(std::move(item));
            }
            if (any) entities.push_back(entity);
        }
        if (entities.empty()) continue;

        // 2. the old library's destructors (and the owner release of their subscriptions)
        oldCleanup(scene, entities.data(), entities.size());

        // the members the properties pointed at are gone; the new DPROPERTYs by name
        for (Entity entity : entities) {
            ScriptComponent* component = scene->findComponent<ScriptComponent>(entity);
            if (!component) continue;
            for (ScriptEntry& entry : component->scripts) {
                if (entry.type != ScriptType::CPP) continue;
                for (ScriptProperty& property : entry.properties) {
                    property.memberPtr = nullptr;
                    property.ownedInstance = nullptr;
                }
                auto parsed = cppReload.properties.find(entry.className);
                if (parsed != cppReload.properties.end()) mergeScriptProperties(entry.properties, parsed->second, facade().settings().followsPropertyDefaults());
            }
        }

        // 3. the new library's constructors (isReloading), bound to the carried-over values
        ScriptBase::setReloading(true);
        try {
            newInit(scene, entities.data(), entities.size());
        } catch (const std::exception& e) {
            Out::error("A C++ script constructor threw during the reload: %s", e.what());
        } catch (...) {
            Out::error("A C++ script constructor threw during the reload");
        }
        ScriptBase::setReloading(false);

        // 4. their own state back
        for (Saved& item : saved) {
            ScriptComponent* component = scene->findComponent<ScriptComponent>(item.entity);
            if (!component || item.index >= component->scripts.size()) continue;
            ScriptEntry& entry = component->scripts[item.index];
            if (!entry.instance) continue;
            instances++;
            if (ScriptBase* base = newBase ? newBase(entry.className.c_str(), entry.instance) : nullptr) {
                try {
                    base->loadReloadState(item.state);
                } catch (const std::exception& e) {
                    Out::error("%s::loadReloadState threw: %s", entry.className.c_str(), e.what());
                }
            }
        }
    }

    // 5. what instantiates or destroys from now on uses the new library
    conector.makeLatestCurrent();

    record.ok = true;
    record.instances = instances;
    record.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - swapStart).count();
    record.sinceSaveMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cppReload.firstSeen).count();
    record.cppState = "up_to_date";
    for (const SceneScriptSource& script : generator.lastScriptSources()) record.classes.push_back(script.className);
    ScriptStatus::get().setCpp(CppScriptState::UpToDate);
    Out::success("[Script Reload] Reloaded the C++ scripts (%d instance%s, library generation %zu of this Play; %.1f ms, %.0f ms after the save)",
                 instances, instances == 1 ? "" : "s", conector.generationCount(), record.ms, record.sinceSaveMs);
    ScriptReloadService::get().cppReloadFinished(record);
}

std::vector<Scene*> editor::Project::getPlayingScenes() const {
    std::vector<Scene*> scenes;
    std::scoped_lock lock(impl->playSessionMutex);
    if (!impl->activePlaySession || impl->activePlaySession->cancelled.load(std::memory_order_acquire) ||
        !impl->activePlaySession->startupSucceeded.load(std::memory_order_acquire)) {
        return scenes;
    }
    for (const Impl::PlayRuntimeScene& entry : impl->activePlaySession->runtimeScenes) {
        // the played scene by its id (runtimeOf): the scenes vector may have moved it
        const SceneProject* runtime = entry.ownedRuntime ? entry.copy : getScene(entry.sourceSceneId);
        if (runtime && runtime->scene && entry.initialized &&
            std::find(scenes.begin(), scenes.end(), runtime->scene) == scenes.end()) {
            scenes.push_back(runtime->scene);
        }
    }
    return scenes;
}

uint32_t editor::Project::getPlayRuntimeSceneId(uint32_t sourceSceneId) const {
    std::scoped_lock lock(impl->playSessionMutex);
    if (!impl->activePlaySession || impl->activePlaySession->cancelled.load(std::memory_order_acquire) ||
        !impl->activePlaySession->startupSucceeded.load(std::memory_order_acquire)) {
        return NULL_PROJECT_SCENE;
    }
    for (const Impl::PlayRuntimeScene& entry : impl->activePlaySession->runtimeScenes) {
        if (entry.ownedRuntime && entry.sourceSceneId == sourceSceneId && entry.copy && entry.copy->id != sourceSceneId) {
            return entry.copy->id;
        }
    }
    return NULL_PROJECT_SCENE;
}

uint32_t editor::Project::getPlaySourceSceneId(uint32_t sceneId) const {
    if (!impl->findPlayRuntimeScene(sceneId)) {
        return sceneId;
    }
    std::scoped_lock lock(impl->playSessionMutex);
    if (impl->activePlaySession) {
        for (const Impl::PlayRuntimeScene& entry : impl->activePlaySession->runtimeScenes) {
            if (entry.ownedRuntime && entry.copy && entry.copy->id == sceneId) {
                return entry.sourceSceneId;
            }
        }
    }
    return sceneId;
}

bool editor::Project::isPlayRuntimeScene(uint32_t sceneId) const {
    return impl->findPlayRuntimeScene(sceneId) != nullptr;
}

void editor::Project::syncPlayRuntimeSelections() {
    if (!impl->hasPlayRuntimeIds.load(std::memory_order_acquire)) {
        return;
    }

    std::vector<std::pair<SceneProject*, bool>> runtimes;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        // before startup nothing shows the copies, and Stop hands their selection back itself
        if (!impl->activePlaySession || !impl->activePlaySession->startupSucceeded.load(std::memory_order_acquire) ||
            impl->activePlaySession->cancelled.load(std::memory_order_acquire)) {
            return;
        }
        for (const Impl::PlayRuntimeScene& entry : impl->activePlaySession->runtimeScenes) {
            if (entry.ownedRuntime && entry.copy && entry.copy->scene && entry.copy->id != entry.sourceSceneId) {
                runtimes.push_back({entry.copy, Engine::isSceneRunning(entry.copy->scene)});
            }
        }
    }

    for (const auto& [runtime, running] : runtimes) {
        if (running) {
            deselectDestroyedEntities(runtime);
            continue;
        }
        // a scene the game took off is gone, as in Unity, and so is its selection
        if (!runtime->selectedEntities.empty()) {
            runtime->selectedEntities.clear();
            runtime->needUpdateRender = true;
        }
        if (impl->selectedSceneForProperties == runtime->id) {
            impl->selectedSceneForProperties = impl->selectedScene;
        }
    }
}

editor::SceneProject* editor::Project::getSelectedScene(){
    return getScene(impl->selectedScene);
}

const editor::SceneProject* editor::Project::getSelectedScene() const{
    return getScene(impl->selectedScene);
}

uint32_t editor::Project::allocateSceneId() const{
    static std::mt19937 generator{std::random_device{}()};
    std::uniform_int_distribution<uint32_t> distribution(1, std::numeric_limits<uint32_t>::max());

    // The loop covers collisions inside this project, the size of the space those
    // against a branch not merged yet
    for (int attempt = 0; attempt < 1000; attempt++){
        const uint32_t candidate = distribution(generator);
        if (!getScene(candidate)){
            return candidate;
        }
    }

    Out::error("Could not allocate a free scene id");
    return NULL_PROJECT_SCENE;
}

void editor::Project::setSelectedSceneId(uint32_t selectedScene){
    if (this->impl->selectedScene != selectedScene){
        if (SceneProject* previousScene = getScene(this->impl->selectedScene)){
            if (previousScene->sceneRender){
                previousScene->sceneRender->getUILayer()->setCameraGaugeVisible(false);
            }
        }

        this->impl->selectedScene = selectedScene;
        this->impl->selectedSceneForProperties = selectedScene;

        // The standalone build starts the selected scene, but opening a project writes nothing.
        if (impl->modelLoaded){
            impl->generatedSourcesDirty.store(true);
        }

        // A newly selected scene must draw at least once.
        if (SceneProject* sceneProject = getScene(selectedScene)){
            sceneProject->needUpdateRender = true;
        }
    }
}

uint32_t editor::Project::getSelectedSceneId() const{
    return impl->selectedScene;
}

void editor::Project::setSelectedSceneForProperties(uint32_t selectedScene){
    this->impl->selectedSceneForProperties = selectedScene;
}

uint32_t editor::Project::getSelectedSceneForProperties() const{
    return impl->selectedSceneForProperties;
}

bool editor::Project::isTempProject() const{
    // The menu asks every frame, and relative() opens both paths
    if (impl->projectPath == impl->tempCheckPath) {
        return impl->tempCheckResult;
    }
    impl->tempCheckPath = impl->projectPath;

    std::error_code ec;
    auto relPath = std::filesystem::relative(impl->projectPath, std::filesystem::temp_directory_path(), ec);

    // relative() returns empty across different roots, like a project on D: while temp is on C:
    impl->tempCheckResult = !ec && !relPath.empty() && *relPath.begin() != "..";
    return impl->tempCheckResult;
}

bool editor::Project::isTempUnsavedProject() const{
    bool isTemp = isTempProject();

    if (isTemp){
        for (auto& scene : impl->scenes){
            if (!scene.filepath.empty() || scene.isModified){
                return true;
            }
        }
    }

    return false;
}

std::filesystem::path editor::Project::getProjectPath() const{
    return impl->projectPath;
}

std::filesystem::path editor::Project::getProjectInternalPath() const{
    return impl->projectPath / ".jasperengine";
}

std::filesystem::path editor::Project::getImportPath() const{
    return getProjectInternalPath() / "imported";
}

fs::path editor::Project::getUserDataPath() const{
    // One player's progress, not project content. At the assets root, as a standalone
    // build has it, every playtest would leave a modified file in the working tree.
    // a Play Data session folder (Clean, a snapshot's copy) while one is in use (project-test-runner R21)
    const fs::path& session = gametests::PlayData::get().folder();
    const fs::path path = session.empty() ? getProjectInternalPath() / "user" / "rundata" : session;
    std::error_code ec;
    safewrite::EditorInternal ownRunData(path);   // Play's data folder, under .jasperengine (util/SafeWrite.h)
    FileUtils::createDirectories(path, ec);
    if (ec) {
        Out::error("Failed to create the Play mode data directory: %s", ec.message().c_str());
        return getAssetsPath();
    }
    return path;
}

void editor::Project::addUnresolvedScene(size_t listPosition, const fs::path& filepath){
    const fs::path normalized = filepath.lexically_normal();
    auto it = std::find_if(impl->unresolvedScenes.begin(), impl->unresolvedScenes.end(),
        [&normalized](const std::pair<size_t, fs::path>& entry) { return entry.second == normalized; });
    if (it == impl->unresolvedScenes.end()) {
        impl->unresolvedScenes.emplace_back(listPosition, normalized);
    }
}

// Without this, restoring a file mid-session opens the scene with defaults and the
// next save writes those over what was kept for it.
void editor::Project::Impl::applyRetainedSceneState(SceneProject& sceneProject){
    if (sceneProject.filepath.empty()) {
        return;
    }

    auto it = unresolvedSceneStates.find(sceneProject.filepath.lexically_normal().generic_string());
    if (it == unresolvedSceneStates.end()) {
        return;
    }

    Stream::decodeSceneDisplaySettings(it->second, sceneProject.displaySettings);
    if (it->second["editorCamera"]) {
        sceneProject.editorCameraState = YAML::Clone(it->second["editorCamera"]);
    }
}

// project.yaml lists scenes in model order, so one left at the end where loadScene()
// appended it would reorder the shared file
void editor::Project::Impl::restoreUnresolvedScenePosition(const fs::path& filepath){
    const fs::path normalized = filepath.lexically_normal();
    if (scenes.size() < 2 || scenes.back().filepath.lexically_normal() != normalized) {
        return;
    }

    size_t listPosition = 0;
    bool wasUnresolved = false;
    for (const auto& [position, path] : unresolvedScenes) {
        if (path == normalized) {
            listPosition = position;
            wasUnresolved = true;
        }
    }
    if (!wasUnresolved) {
        return;
    }

    // Its recorded position counts entries still missing ahead of it, which hold no
    // place in scenes
    size_t missingAhead = 0;
    for (const auto& [position, path] : unresolvedScenes) {
        if (path != normalized && position < listPosition) {
            missingAhead++;
        }
    }

    const size_t target = std::min(listPosition - std::min(listPosition, missingAhead), scenes.size() - 1);
    std::rotate(scenes.begin() + target, scenes.end() - 1, scenes.end());
}

bool editor::Project::clearUnresolvedScene(const fs::path& filepath){
    const fs::path normalized = filepath.lexically_normal();
    impl->unresolvedSceneStates.erase(normalized.generic_string());

    const size_t before = impl->unresolvedScenes.size();
    impl->unresolvedScenes.erase(
        std::remove_if(impl->unresolvedScenes.begin(), impl->unresolvedScenes.end(),
            [&normalized](const std::pair<size_t, fs::path>& entry) { return entry.second == normalized; }),
        impl->unresolvedScenes.end());
    return impl->unresolvedScenes.size() != before;
}

const std::vector<std::pair<size_t, fs::path>>& editor::Project::getUnresolvedScenes() const{
    return impl->unresolvedScenes;
}

void editor::Project::setUnresolvedSceneStates(std::map<std::string, YAML::Node> states){
    impl->unresolvedSceneStates = std::move(states);
}

const std::map<std::string, YAML::Node>& editor::Project::getUnresolvedSceneStates() const{
    return impl->unresolvedSceneStates;
}

fs::path editor::Project::getTerrainMapsDir() const{
    // Painted maps are referenced like any other texture, so they live under the
    // assets root and ship with it.
    return getAssetsPath() / "terrain_maps";
}

fs::path editor::Project::getThumbsDir() const{
    return getProjectInternalPath() / "thumbs";
}

fs::path editor::Project::getThumbnailPath(const fs::path& originalPath) const {
    fs::path thumbsDir = getThumbsDir();
    fs::path resolvedPath = originalPath;

    if (resolvedPath.is_relative() && !impl->projectPath.empty()) {
        resolvedPath = impl->projectPath / resolvedPath;
    }

    resolvedPath = resolvedPath.lexically_normal();

    fs::path relativePath;
    if (!impl->projectPath.empty()) {
        relativePath = resolvedPath.lexically_relative(impl->projectPath.lexically_normal());
    }

    // keyed by the asset's GUID and its content fingerprint (S04 R18): a rename or a move keeps
    // the thumbnail, an edit makes a new one; a file without a GUID by its path
    const Guid guid = relativePath.empty() ? Guid() : impl->assetDatabase.getAssetGuid(relativePath);
    std::string hashInput = !guid.isNull() ? "guid:" + guid.str()
                          : relativePath.empty() ? resolvedPath.generic_string() : relativePath.generic_string();

    std::error_code ec;
    const auto fileSize = fs::file_size(resolvedPath, ec);
    if (!ec) {
        hashInput += "_" + std::to_string(static_cast<uint64_t>(fileSize));
    }

    ec.clear();
    const auto modTime = fs::last_write_time(resolvedPath, ec);
    if (!ec) {
        hashInput += "_" + std::to_string(static_cast<int64_t>(modTime.time_since_epoch().count()));
    }

    // Hash the combined string
    std::string hash = SHA1::hash(hashInput);

    std::string thumbFilename = hash + ".thumb.png";
    return thumbsDir / thumbFilename;
}

// The selection outline and gizmo are drawn, so a selection change needs a redraw: of the
// scene, and of the scenes that show it as an inline child scene (their tools edit it)
void editor::Project::Impl::markSelectionChanged(SceneProject* sceneProject){
    sceneProject->needUpdateRender = true;
    for (SceneProject& other : scenes){
        if (findChildScene(other.childScenes, sceneProject->id) != other.childScenes.end()){
            other.needUpdateRender = true;
        }
    }
}

void editor::Project::setSelection(uint32_t sceneId, const SelectionState& state, SelectionCause cause){
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject){
        return;
    }
    // a GameObject takes the Inspector back from the Project window's files
    if (!state.entities.empty()){
        impl->inspectedAssets.clear();
    }
    // the active GameObject last; no copy when the state already is that way, and none at
    // all when nothing changes (a click on what is selected)
    const bool ordered = state.active == NULL_ENTITY || (!state.entities.empty() && state.entities.back() == state.active) ||
        std::find(state.entities.begin(), state.entities.end(), state.active) == state.entities.end();
    if (ordered && sceneProject->selectedEntities == state.entities){
        return;
    }
    std::vector<Entity> entities = state.entities;
    if (!ordered){
        entities.erase(std::find(entities.begin(), entities.end(), state.active));
        entities.push_back(state.active);
        if (sceneProject->selectedEntities == entities){
            return;
        }
    }

    const bool record = cause == SelectionCause::User && recordSelectionInUndo && !CommandHistory::isApplying() &&
        !isPlayRuntimeScene(sceneId) && !UndoTimeline::canRedo(sceneId);
    if (record){
        SelectionState after;
        after.entities = std::move(entities);
        after.active = after.entities.empty() ? NULL_ENTITY : after.entities.back();
        // its execute writes the selection; a refused push still selects
        if (CommandHandle::get(sceneId)->addCommand(new SelectionCmd(this, sceneId, getSelection(sceneId), after, impl->selectionGesture))){
            return;
        }
        entities = after.entities;
    }

    impl->markSelectionChanged(sceneProject);
    sceneProject->selectedEntities = std::move(entities);
}

editor::SelectionState editor::Project::getSelection(uint32_t sceneId) const{
    SelectionState state;
    if (const SceneProject* sceneProject = getScene(sceneId)){
        state.entities = sceneProject->selectedEntities;
        state.active = state.entities.empty() ? NULL_ENTITY : state.entities.back();
    }
    return state;
}

void editor::Project::beginSelectionGesture(){
    impl->selectionGesture++;
    impl->selectionGestureHeld = true;
}

void editor::Project::endSelectionGesture(){
    impl->selectionGestureHeld = false;
    impl->selectionGesture++;
}

void editor::Project::nextSelectionFrame(){
    if (!impl->selectionGestureHeld){
        impl->selectionGesture++;
    }
}

void editor::Project::setInspectedAssets(std::vector<std::filesystem::path> assets){
    impl->inspectedAssets = std::move(assets);
}

const std::vector<std::filesystem::path>& editor::Project::getInspectedAssets() const{
    return impl->inspectedAssets;
}

void editor::Project::replaceSelectedEntities(uint32_t sceneId, std::vector<Entity> selectedEntities){
    // Ctrl-click deselect reaches the selection only through here.
    SelectionState state;
    state.entities = std::move(selectedEntities);
    setSelection(sceneId, state);
}

void editor::Project::setSelectedEntity(uint32_t sceneId, Entity selectedEntity){
    SelectionState state;
    if (selectedEntity != NULL_ENTITY){
        state.entities.push_back(selectedEntity);
    }
    setSelection(sceneId, state);
}

void editor::Project::addSelectedEntity(uint32_t sceneId, Entity selectedEntity){
    SceneProject* sceneProject = getScene(sceneId);
    std::vector<Entity> entities = sceneProject->selectedEntities;
    Scene* scene = sceneProject->scene;
    auto transforms = scene->getComponentArray<Transform>();

    if (selectedEntity != NULL_ENTITY){
        if (std::find(entities.begin(), entities.end(), selectedEntity) == entities.end()) {
            entities.push_back(selectedEntity);
        }
    }

    // removing childs of selected entities
    std::vector<Entity> removeChilds;
    for (auto& entity: entities){
        if (scene->getSignature(entity).test(scene->getComponentId<Transform>())){
            size_t firstIndex = transforms->getIndex(entity);
            size_t branchIndex = scene->findBranchLastIndex(entity);
            for (int t = (firstIndex+1); t <= branchIndex; t++){
                Entity childEntity = transforms->getEntity(t);
                if (std::find(entities.begin(), entities.end(), childEntity) != entities.end()) {
                    removeChilds.push_back(childEntity);
                    #ifdef _DEBUG
                    printf("DEBUG: Removed entity %u from selection\n", childEntity);
                    #endif
                }
            }
        }
    }
    entities.erase(
        std::remove_if(entities.begin(), entities.end(), [&removeChilds](Entity value) {
            return std::find(removeChilds.begin(), removeChilds.end(), value) != removeChilds.end();
        }),
        entities.end()
    );

    SelectionState state;
    state.entities = std::move(entities);
    setSelection(sceneId, state);
}

bool editor::Project::isSelectedEntity(uint32_t sceneId, Entity selectedEntity){
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return false;
    }
    const std::vector<Entity>& entities = sceneProject->selectedEntities;

    if (std::find(entities.begin(), entities.end(), selectedEntity) != entities.end()) {
        return true;
    }

    return false;
}

void editor::Project::deselectDestroyedEntities(SceneProject* sceneProject){
    const std::vector<Entity>& selected = sceneProject->selectedEntities;
    auto destroyed = std::find_if(selected.begin(), selected.end(), [sceneProject](Entity entity) {
        return !sceneProject->scene->isEntityCreated(entity);
    });
    if (destroyed == selected.end()){
        return;
    }
    SelectionState state;
    for (Entity entity : selected){
        if (sceneProject->scene->isEntityCreated(entity)){
            state.entities.push_back(entity);
        }
    }
    // not a step of its own: what destroyed them is
    setSelection(sceneProject->id, state, SelectionCause::Forced);
}

void editor::Project::clearSelectedEntities(uint32_t sceneId){
    setSelection(sceneId, SelectionState());
}

void editor::Project::clearAllSelections(uint32_t sceneId){
    clearSelectedEntities(sceneId);
    for (uint32_t cId : getChildScenes(sceneId)) {
        clearSelectedEntities(cId);
    }
    // while it plays, its game's layer scenes are what its Scene view and Hierarchy select
    for (SceneProject* runtime : impl->getPlayRuntimeScenesOf(sceneId)) {
        if (!runtime->selectedEntities.empty()) {
            runtime->selectedEntities.clear();
            runtime->needUpdateRender = true;
        }
    }
}

// sceneId may name no scene: an editor whose project did not open has none, and still draws
std::vector<Entity> editor::Project::getSelectedEntities(uint32_t sceneId) const{
    const SceneProject* sceneProject = getScene(sceneId);
    return sceneProject ? sceneProject->selectedEntities : std::vector<Entity>();
}

bool editor::Project::hasSelectedEntities(uint32_t sceneId) const{
    const SceneProject* sceneProject = getScene(sceneId);
    return sceneProject && !sceneProject->selectedEntities.empty();
}

bool editor::Project::hasSelectedSceneUnsavedChanges() const{
    return hasSceneUnsavedChanges(impl->selectedScene);
}

bool editor::Project::hasLocalUnsavedChanges(uint32_t sceneId) const{
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject){
        return false;
    }

    if (sceneProject->isModified){
        return true;
    }

    if (prefabs().hasUnsavedPrefabs(sceneId)){
        return true;
    }

    return false;
}

bool editor::Project::Impl::hasSceneUnsavedChangesImpl(uint32_t sceneId, std::unordered_set<uint32_t>& visited) const{
    if (!visited.insert(sceneId).second){
        return false;
    }

    const SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject){
        return false;
    }

    if (facade().hasLocalUnsavedChanges(sceneId)){
        return true;
    }

    for (const ChildSceneRef& childSceneRef : sceneProject->childScenes) {
        if (hasSceneUnsavedChangesImpl(childSceneRef.id, visited)) {
            return true;
        }
    }

    return false;
}

bool editor::Project::hasSceneUnsavedChanges(uint32_t sceneId) const{
    std::unordered_set<uint32_t> visited;
    return impl->hasSceneUnsavedChangesImpl(sceneId, visited);
}

bool editor::ProjectPrefabs::hasUnsavedPrefabs(uint32_t sceneId) const{
    for (const auto& [filepath, prefab] : impl->prefabAssets) {
        if (prefab.isModified && prefab.hasInstances(sceneId)) {
            return true;
        }
    }

    return false;
}

bool editor::Project::hasScenesUnsavedChanges() const{
    for (auto& scene: impl->scenes){
        if (scene.isModified){
            return true;
        }
    }

    // Prefab Mode with Auto Save off
    if (prefabs().hasUnsavedPrefabStages()){
        return true;
    }

    if (prefabs().hasUnsavedPrefabs()){
         return true;
    }

    return false;
}

bool editor::ProjectPrefabs::hasUnsavedPrefabs() const{
    for (const auto& [filepath, prefab] : impl->prefabAssets) {
        if (prefab.isModified) {
            return true;
        }
    }

    return false;
}


void editor::ProjectScripts::updateAllScriptsProperties(uint32_t sceneId, ScriptPropertyCache* cache, bool markModified){
    SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject) return;

    ScriptPropertyCache passCache;
    if (!cache) cache = &passCache;
    for (Entity entity : sceneProject->entities) {
        Signature signature = sceneProject->scene->getSignature(entity);
        if (signature.test(sceneProject->scene->getComponentId<ScriptComponent>())) {
            ScriptComponent& scriptComponent = sceneProject->scene->getComponent<ScriptComponent>(entity);
            updateScriptProperties(sceneProject, entity, scriptComponent.scripts, "", "", cache, markModified);
        }
    }
}

fs::path editor::ProjectScripts::scriptPropertyFile(const ScriptEntry& entry) const {
    if (entry.type == ScriptType::LUA) {
        return entry.path.empty() ? fs::path() : facade().resolveLuaPath(entry.path).lexically_normal();
    }
    if (entry.headerPath.empty()) return {};
    fs::path header = entry.headerPath;
    if (header.is_relative()) header = facade().getProjectPath() / header;
    return header.lexically_normal();
}

fs::path editor::ProjectScripts::scriptSourceFile(const ScriptEntry& entry) const {
    if (entry.type == ScriptType::LUA) return scriptPropertyFile(entry);
    if (entry.path.empty()) return {};
    fs::path source = entry.path;
    if (source.is_relative()) source = facade().getProjectPath() / source;
    return source.lexically_normal();
}

bool editor::ProjectScripts::scriptEntryUsesFile(const ScriptEntry& entry, const fs::path& absolute) const {
    const fs::path file = absolute.lexically_normal();
    if (file.empty()) return false;
    return scriptPropertyFile(entry) == file || scriptSourceFile(entry) == file;
}

bool editor::ProjectScripts::updateScriptProperties(SceneProject* sceneProject, Entity entity, std::vector<ScriptEntry>& scripts, const std::string& inMemoryContent,
                                                    const std::string& inMemoryPath, ScriptPropertyCache* cache, bool markModified) {
    const bool hasChanges = impl->refreshScriptEntries(sceneProject ? "Scene \"" + sceneProject->name + "\"" : std::string("Scene"), scripts,
                                                 inMemoryContent, inMemoryPath, cache);
    if (hasChanges && sceneProject && markModified) {
        sceneProject->isModified = true;
    }

    return hasChanges;
}

bool editor::ProjectScripts::updateRegistryScriptProperties(EntityRegistry* registry, const std::string& owner, ScriptPropertyCache* cache) {
    if (!registry) return false;
    bool hasChanges = false;
    auto components = registry->getComponentArray<ScriptComponent>();
    for (size_t i = 0; i < components->size(); i++) {
        hasChanges |= impl->refreshScriptEntries(owner, components->getComponentFromIndex(i).scripts, "", "", cache);
    }
    return hasChanges;
}

bool editor::ProjectPrefabs::updatePrefabAssetScriptProperties(ScriptPropertyCache* cache) {
    bool hasChanges = false;
    for (auto& [filepath, prefab] : impl->prefabAssets) {
        if (facade().scripts().updateRegistryScriptProperties(prefab.registry.get(), "Prefab \"" + filepath.generic_string() + "\"", cache)) {
            prefab.contentVersion++;
            hasChanges = true;
        }
    }
    return hasChanges;
}

bool editor::Project::Impl::refreshScriptEntries(const std::string& owner, std::vector<ScriptEntry>& scripts, const std::string& inMemoryContent,
                                           const std::string& inMemoryPath, ScriptPropertyCache* cache) {
    bool hasChanges = false;
    const fs::path inMemoryFile = inMemoryContent.empty() ? fs::path() : fs::path(inMemoryPath).lexically_normal();
    std::vector<FollowedDefault> followed;

    for (auto& scriptEntry : scripts) {
        const fs::path fullPath = facade().scripts().scriptPropertyFile(scriptEntry);
        if (fullPath.empty()) continue;
        const bool edited = !inMemoryFile.empty() && fullPath == inMemoryFile;
        const size_t followedBefore = followed.size();

        if (scriptEntry.type == ScriptType::CPP) {
            std::vector<ScriptProperty> parsedProperties;
            if (edited) {
                parsedProperties = ScriptParser::parseScriptPropertiesFromString(inMemoryContent, fullPath.string());
            } else if (cache) {
                const std::optional<std::vector<ScriptProperty>> cached = cache->cppProperties(fullPath);
                // a header gone or unreadable says nothing about its fields: they stay
                if (!cached) continue;
                parsedProperties = *cached;
            } else {
                std::string code;
                if (!ProjectChecks::readFile(fullPath, code)) continue;
                parsedProperties = ScriptParser::parseScriptPropertiesFromString(code, fullPath.string());
            }
            hasChanges |= mergeScriptProperties(scriptEntry.properties, parsedProperties, facade().settings().followsPropertyDefaults(), &followed);
        } else if (scriptEntry.type == ScriptType::LUA) {
            ScriptEntry parsedEntry = scriptEntry;
            if (edited) {
                ProjectUtils::loadLuaScriptPropertiesFromString(parsedEntry, inMemoryContent, fullPath.string());
            } else if (cache) {
                cache->loadLua(parsedEntry, fullPath);
            } else {
                ProjectUtils::loadLuaScriptProperties(parsedEntry, fullPath.string());
            }
            hasChanges |= mergeScriptProperties(scriptEntry.properties, parsedEntry.properties, facade().settings().followsPropertyDefaults(), &followed);
        }
        const std::string script = scriptEntry.type == ScriptType::CPP && !scriptEntry.headerPath.empty() ? scriptEntry.headerPath.str()
                                                                                                : scriptEntry.path.str();
        for (size_t i = followedBefore; i < followed.size(); i++) {
            followed[i].owner = owner;
            followed[i].script = script;
        }
    }

    if (cache) {
        for (const FollowedDefault& item : followed) cache->addFollowedDefault(item);
    } else {
        ScriptPropertyCache::logFollowedDefaults(followed);
    }
    return hasChanges;
}

namespace {

    // The project walk findProjectFiles makes, of `folder` ("" = the project): every regular file it
    // keeps, project-relative. It leaves out what the file watcher does (watch::isExcludedName), so
    // the journal follows all of it; a link met is said (its events come under another path)
    editor::ProjectFileList::Walked projectWalk(const editor::Project& project, const fs::path& projectPath, const std::string& folder) {
        editor::ProjectFileList::Walked walked;
        std::error_code ec;
        const fs::path start = folder.empty() ? projectPath : projectPath / editor::FileUtils::pathFromUtf8(folder);
        for (watch::LinkedDirectoryIterator it(start, fs::directory_options::skip_permission_denied, ec), end;
             it != end && !ec; it.increment(ec)) {
            const fs::directory_entry& entry = *it;

            // '.jasperengine' holds the engine copy and the generated resources, 'build' the artifacts,
            // Recordings and EditorSettings no assets either (S27 R31)
            const std::string filename = entry.path().filename().string();
            const bool directory = entry.is_directory(ec);
            if (watch::isExcludedName(filename) || (directory && project.isNonAssetDir(entry.path()))) {
                if (directory) it.disable_recursion_pending();
                // (ProjectChecks' walk leaves out only watch::isExcludedName's and Excluded folders)
                if (directory && !watch::isExcludedName(filename) && !editor::ExcludedFolders::isExcluded(entry.path())) {
                    walked.checksOnlyFolders.push_back(editor::FileUtils::pathToGenericUtf8(entry.path().lexically_relative(projectPath)));
                }
                continue;
            }
            std::error_code linkEc;
            if (entry.is_symlink(linkEc)) walked.linked = true;
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const fs::path relativePath = project.normalizeToProjectRelative(entry.path());
            if (!relativePath.empty() && !relativePath.is_absolute()) {
                walked.files.push_back(editor::FileUtils::pathToGenericUtf8(relativePath));
            }
        }
        return walked;
    }

    void projectWalkSorted(std::vector<fs::path>& files) {
        std::sort(files.begin(), files.end());
        // a file link to a project file is that file (normalizeToProjectRelative resolves it)
        files.erase(std::unique(files.begin(), files.end()), files.end());
    }

}

void editor::Project::Impl::startProjectFileList() {
    if (settingsSnapshot) return;
    if (!projectFileList) projectFileList = std::make_unique<ProjectFileList>();
    const fs::path root = projectPath;
    projectFileList->setProject(root,
        [this, root](const std::string& folder) { return projectWalk(facade(), root, folder); },
        [this, root](const std::string& relative) {
            // the walk's rules, for one path the journal names
            // (MSVC's path iterator is not bidirectional: the parts in a vector)
            const fs::path rel = FileUtils::pathFromUtf8(relative);
            const std::vector<fs::path> parts(rel.begin(), rel.end());
            fs::path dir = root;
            for (size_t i = 0; i < parts.size(); i++) {
                const std::string name = FileUtils::pathToUtf8(parts[i]);
                if (watch::isExcludedName(name)) return false;
                if (i + 1 == parts.size()) break;
                dir /= parts[i];
                if (facade().isNonAssetDir(dir)) return false;
            }
            return true;
        });
    projectFileList->prime();
}

bool editor::Project::Impl::usesProjectFileList() const {
    return projectFileList && jobs::isMainThread();
}

std::vector<std::string> editor::Project::Impl::readProjectScripts() const {
    std::vector<std::string> contents;
    for (const fs::path& script : findProjectFiles([](const std::string& path) { return Util::isScriptFile(path); })) {
        std::ifstream file(facade().getProjectPath() / script, std::ios::binary);
        if (file) contents.emplace_back((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }
    return contents;
}

const std::map<std::string, std::pair<uint64_t, std::string>>& editor::Project::Impl::projectScriptTexts() const {
    // (main thread, usesProjectFileList)
    const std::vector<fs::path> scripts = findProjectFiles([](const std::string& path) { return Util::isScriptFile(path); });
    const uint64_t listVersion = projectFileList->version();
    if (scriptTexts.valid && listVersion == scriptTexts.listVersion) {
        return scriptTexts.texts;
    }
    // a file whose serial is the one it was read at is unchanged (the journal says so)
    std::map<std::string, std::pair<uint64_t, std::string>> texts;
    for (const fs::path& script : scripts) {
        const std::string key = FileUtils::pathToGenericUtf8(script);
        const uint64_t serial = projectFileList->serialOf(key);
        auto known = scriptTexts.texts.find(key);
        if (serial != 0 && known != scriptTexts.texts.end() && known->second.first == serial) {
            texts.emplace(key, std::move(known->second));
            continue;
        }
        std::ifstream file(facade().getProjectPath() / script, std::ios::binary);
        if (!file) {
            continue;
        }
        texts.emplace(key, std::make_pair(serial, std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>())));
    }
    scriptTexts.texts = std::move(texts);
    scriptTexts.mentions.clear();
    scriptTexts.valid = true;
    scriptTexts.listVersion = listVersion;
    return scriptTexts.texts;
}

std::vector<std::filesystem::path> editor::Project::Impl::findProjectFiles(const std::function<bool(const std::string&)>& matches) const {
    std::vector<fs::path> files;
    if (projectPath.empty()) {
        return files;
    }
    if (projectFileList && jobs::isMainThread()) {
        for (const std::string& file : projectFileList->files()) {
            if (matches((projectPath / FileUtils::pathFromUtf8(file)).string())) files.push_back(FileUtils::pathFromUtf8(file));
        }
        // the order the walk gives (paths compare by component, not as text)
        projectWalkSorted(files);
        return files;
    }
    // another thread, or no project list: the walk itself
    ProjectFileList::Walked walked = projectWalk(facade(), projectPath, "");
    for (const std::string& file : walked.files) {
        if (matches((projectPath / FileUtils::pathFromUtf8(file)).string())) files.push_back(FileUtils::pathFromUtf8(file));
    }
    projectWalkSorted(files);
    return files;
}

void editor::Project::Impl::collectInvolvedScenes(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds) {
    SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject) return;

    // Skip if already visited - also guards against cycles in the child-scene graph
    if (std::find(involvedSceneIds.begin(), involvedSceneIds.end(), sceneId) != involvedSceneIds.end()) {
        return;
    }
    involvedSceneIds.push_back(sceneId);

    for (const ChildSceneRef& childSceneRef : sceneProject->childScenes) {
        collectInvolvedScenes(childSceneRef.id, involvedSceneIds);
    }
}

void editor::Project::Impl::collectStartActiveScenes(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds) {
    SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject) return;

    // Skip if already visited - also guards against cycles in the child-scene graph
    if (std::find(activeSceneIds.begin(), activeSceneIds.end(), sceneId) != activeSceneIds.end()) {
        return;
    }
    activeSceneIds.push_back(sceneId);

    for (const ChildSceneRef& childSceneRef : sceneProject->childScenes) {
        if (childSceneRef.startActive) {
            collectStartActiveScenes(childSceneRef.id, activeSceneIds);
        }
    }
}

bool editor::Project::isAnyScenePlaying() const{
    if (isPlaySessionActive()) {
        return true;
    }

    for (const auto& sceneProject : impl->scenes) {
        if (sceneProject.playState != ScenePlayState::STOPPED) {
            return true;
        }
    }
    return false;
}

bool editor::Project::isPlaySessionActive() const{
    std::scoped_lock lock(impl->playSessionMutex);
    return impl->activePlaySession != nullptr;
}

bool editor::Project::isMainScenePlaying() const{
    uint32_t mainSceneId;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        if (!impl->activePlaySession) {
            return false;
        }
        mainSceneId = impl->activePlaySession->mainSceneId;
    }
    for (const auto& sceneProject : impl->scenes) {
        if (sceneProject.id == mainSceneId) {
            return sceneProject.playState == ScenePlayState::PLAYING;
        }
    }
    return false;
}

bool editor::Project::isPlayStarting() const{
    for (const auto& sceneProject : impl->scenes) {
        if (sceneProject.playState == ScenePlayState::LOADING) {
            return true;
        }
    }
    return false;
}

void editor::ProjectScripts::readSceneFileCppScripts(SceneProject& sceneProject) {
    sceneProject.cppScripts.clear();
    sceneProject.cppScriptsRead = false;
    if (sceneProject.filepath.empty()) {
        return;
    }
    fs::path fullPath = sceneProject.filepath;
    if (fullPath.is_relative()) {
        fullPath = facade().getProjectPath() / fullPath;
    }
    try {
        Stream::decodeSceneCppScripts(&sceneProject, YAML::LoadFile(fullPath.string()));
    } catch (const std::exception& e) {
        Out::warning("Scripts of scene '%s' not read from its file: %s", sceneProject.name.c_str(), e.what());
    }
}

bool editor::ProjectScripts::collectClosedSceneCppScripts(SceneProject& sceneProject) {
    if (sceneProject.scene || sceneProject.filepath.empty()) {
        return false;
    }
    fs::path fullPath = sceneProject.filepath;
    if (fullPath.is_relative()) {
        fullPath = facade().getProjectPath() / fullPath;
    }
    // the size too: a copy that keeps the time, or two writes within the clock's tick
    std::error_code ec;
    const fs::file_time_type stamp = fs::last_write_time(fullPath, ec);
    const std::uintmax_t size = ec ? 0 : fs::file_size(fullPath, ec);
    if (ec || (sceneProject.cppScriptsRead && stamp == sceneProject.cppScriptsReadStamp && size == sceneProject.cppScriptsReadSize)) {
        return false;
    }

    impl->closedSceneScriptReads++;
    // a file that does not decode warns once per version too
    sceneProject.cppScriptsRead = true;
    sceneProject.cppScriptsReadStamp = stamp;
    sceneProject.cppScriptsReadSize = size;
    std::unique_ptr<SceneProject> probe;
    try {
        probe.reset(impl->createRuntimeCloneFromSource(&sceneProject));
        updateSceneCppScripts(probe.get());
        sceneProject.cppScripts = probe->cppScripts;
    } catch (const std::exception& e) {
        Out::warning("Scripts of scene '%s' not collected: %s", sceneProject.name.c_str(), e.what());
    }
    if (probe) {
        facade().deleteSceneProject(probe.get());
    }
    // forget the prefab instances the probe registered under the scene's id, a decode that threw
    // too: opened later, the scene would have each instance twice (#1427)
    facade().prefabs().cleanupPrefabsForScene(sceneProject.id);
    return true;
}

bool editor::Project::isAnySceneSaving() const{
    for (const auto& sceneProject : impl->scenes) {
        if (sceneProject.playState == ScenePlayState::SAVING) {
            return true;
        }
    }
    return false;
}

void editor::Project::Impl::failPlayStartup(const std::shared_ptr<PlaySession>& session, uint32_t sceneId, const std::string& message,
                                      const std::string& alertTitle, const std::string& alertMessage) {
    editor::getEditorHost().enqueueMainThreadTask([this, session, sceneId, message, alertTitle, alertMessage]() {
        if (session->cancelled.load(std::memory_order_acquire)) {
            session->startupThreadDone.store(true, std::memory_order_release);
            return;
        }

        if (!message.empty()) {
            Out::error("%s", message.c_str());
        }

        cleanupPlaySession(session);
        bundleplay::end(facade());
        // what the scripts that ran started (Coroutine.start, Timer.after)
        ScriptScheduler::clear();
        // the PixelFX effects of the play and their callbacks (they may hold Lua)
        jasperengine::pixelart::PixelFxPlayer::reset();
        jasperengine::pixelart::ScreenTransition::reset();
        jasperengine::pixelart::Glitch::stop();
        SceneManager::clearAll();
        PrefabManager::clearAll();
        ObjectManager::clearAll();
        clearPlayPrefabTemplates();
        Scheduler::game().clear();
        jasperengine::CrashHook::set(nullptr);

        PlayContentCheck::get().end();
        if (SceneProject* sceneProject = facade().getScene(sceneId)) {
            sceneProject->playState = ScenePlayState::STOPPED;
            CommandHandle::get(sceneId)->endPlaySession(false);
        }

        {
            std::scoped_lock lock(playSessionMutex);
            if (activePlaySession == session) {
                activePlaySession.reset();
            }
        }

        session->startupThreadDone.store(true, std::memory_order_release);

        if (!alertTitle.empty()) {
            editor::getEditorHost().registerAlert(alertTitle, alertMessage);
        }
    });
}

bool editor::Project::Impl::saveSceneForPlayStartup(SceneProject* sceneProject) {
    if (!sceneProject || sceneProject->filepath.empty()) {
        return false;
    }

    return saveSceneFile(sceneProject, sceneProject->filepath, false);
}

// The scenes as Play starts from them, read and written on the main thread at one moment
editor::Project::Impl::PlayStartupPrepared editor::Project::Impl::preparePlayStartup(const std::shared_ptr<PlaySession>& session, uint32_t sceneId) {
    PlayStartupPrepared result;
    // Stop runs on this thread too: stopped before this ran, or not at all while it runs
    if (session->cancelled.load(std::memory_order_acquire)) {
        result.status = PlayStartupPrepared::Status::Cancelled;
        return result;
    }
    // the cook pass waits for Stop; the scene it was decoding starts again then
    dropCookSlice();

    SceneProject* mainSceneProject = facade().getScene(sceneId);
    if (!mainSceneProject || !mainSceneProject->scene) {
        result.message = "Failed to find scene to start";
        return result;
    }

    std::vector<uint32_t> involvedMainSceneIds;
    collectInvolvedScenes(sceneId, involvedMainSceneIds);

    // Each scene's scripts and saves first, so the prefab bake and the runtime copies below see
    // every scene as saved
    for (SceneProject& currentSceneProject : scenes) {
        bool isInvolvedScene = std::find(involvedMainSceneIds.begin(), involvedMainSceneIds.end(), currentSceneProject.id) != involvedMainSceneIds.end();

        if (currentSceneProject.opened || (isInvolvedScene && currentSceneProject.scene)) {
            // the lists follow the scripts as at a load: not an edit, so no save of an unedited scene
            facade().scripts().updateAllScriptsProperties(currentSceneProject.id, nullptr, false);

            if (isInvolvedScene) {
                facade().warnPreservedNotInBuild(currentSceneProject);
            }
            // an MCP client's Play saves what that client alone changed; the rest plays from
            // memory and stays modified (#598)
            bool saveIt = currentSceneProject.isModified && !currentSceneProject.filepath.empty();
            if (saveIt && !session->saveFor.empty()) {
                PlaySaveReport::Unsaved unsaved;
                unsaved.scene = currentSceneProject.name;
                const CommandHistory* history = CommandHandle::find(currentSceneProject.id);
                unsaved.why = history ? history->notChangedOnlyBy(session->saveFor, &unsaved.changedBy) : std::string("untracked");
                if (!unsaved.why.empty()) {
                    saveIt = false;
                    playSaveReport.notSaved.push_back(std::move(unsaved));
                }
            }
            // Nor is one whose file another program changed written over: its question stays open (#1599)
            // (or a file beside it that holds its edits)
            const bool sceneReplaced = saveIt && isSceneFileReplaced(currentSceneProject);
            if (sceneReplaced || (saveIt && refuseChangedAssetFiles(currentSceneProject, DegradedSavePolicy::Refuse))) {
                saveIt = false;
                if (sceneReplaced) HotReloadService::get().noteExternalChange(currentSceneProject.id);
                playSaveReport.notSaved.push_back({currentSceneProject.name, "changed_on_disk", {}});
                Out::warning("Scene \"%s\" plays unsaved: another program changed its file. Choose Reload or Keep Mine in the Scene view.",
                             currentSceneProject.filepath.generic_string().c_str());
            }
            if (saveIt) {
                if (facade().isSceneSaveGated(&currentSceneProject)) {
                    // Play saves modified scenes first: never by dropping what a file holds
                    const std::string file = currentSceneProject.filepath.filename().string();
                    result.message = "\"" + file + "\" did not load completely and Play would save it without " +
                        std::to_string(currentSceneProject.loadReport.dropped()) + " value(s). Save it first (Save Anyway or Save As).";
                    result.alertTitle = "Cannot Play";
                    result.alertMessage = "\"" + file + "\" did not load completely. "
                        "Save it first: Save Anyway drops what this editor could not read, Save As keeps the original.";
                    return result;
                }
                if (!saveSceneForPlayStartup(&currentSceneProject)) {
                    result.message = "Failed to save modified scene before play startup";
                    return result;
                }
                playSaveReport.saved.push_back(currentSceneProject.name);
                writeCookedScene(&currentSceneProject);
            } else {
                facade().scripts().updateSceneCppScripts(&currentSceneProject);
                updateScenePrefabs(&currentSceneProject);
            }
        } else if (!currentSceneProject.scene && !currentSceneProject.filepath.empty() &&
                   (currentSceneProject.cppScripts.empty() || currentSceneProject.cppScriptsRead)) {
            // SceneManager can load a closed scene while playing, so its scripts must be built too;
            // a scene never saved by the editor has no script list yet, read it from the entities
            // (once per version of its file)
            facade().scripts().collectClosedSceneCppScripts(currentSceneProject);
        }
    }

    // Auto Save does not run in Play: what Play leaves unsaved is backed up as it was edited, for an
    // editor that ends before Stop (whatever ends it)
    if (!facade().isEditorTempProject()) {
        for (SceneProject& unsaved : scenes) {
            if (!unsaved.opened || !unsaved.scene || !unsaved.isModified) continue;
            // an older backup does not count for what could not be backed up now (backUpUnsavedWork);
            // a new record, so that one still being written does not count either
            if (!autosaveDocument(unsaved, unsaved.filepath.empty() ? BackupKind::Untitled : BackupKind::Scene, unsaved.filepath,
                                  facade().getAutosaveInterval(unsaved.id), AutosaveWhen::PlayStart))
                autosaveScenes[unsaved.id].written = std::make_shared<AutosaveScene::Written>();
        }
    }

    // in the exported game's order (game.json's involved list, GameRunner's setupStack): the played
    // scene first, then its child scenes depth-first, whatever the project's scene list order
    for (uint32_t involvedId : involvedMainSceneIds) {
        SceneProject* involvedScene = facade().getScene(involvedId);
        if (involvedScene) {
            SceneProject& currentSceneProject = *involvedScene;
            PlayRuntimeScene entry;
            entry.sourceSceneId = currentSceneProject.id;

            if (currentSceneProject.id == sceneId) {
                // found by its id at each use (runtimeOf): the scenes vector may move it
                entry.ownedRuntime = false;
            } else {
                entry.copy = createPlayRuntimeClone(&currentSceneProject);
                entry.ownedRuntime = true;
                assignPlayRuntimeId(entry.copy);
            }

            SceneProject* runtime = runtimeOf(entry);
            if (!runtime) {
                result.message = "Failed to create runtime scene for play startup";
                return result;
            }

            {
                std::scoped_lock lock(playSessionMutex);
                session->runtimeScenes.push_back(entry);
            }
        }

    }

    // the game's bundles in Play (content bundles R40, R41), before the scenes register
    bundleplay::begin(facade(), sceneId);
    registerSceneManager();
    registerPrefabManager();

    result.snapshot = Stream::encodePlaySnapshot(nullptr, mainSceneProject);
    // with what describes its prefab instances, which Stop puts back with it
    result.prefabState = facade().prefabs().capturePlayPrefabState(mainSceneProject);

    // Play reuses the edit-time Scene, so anything alive now is authored or engine
    // owned. Whatever appears later belongs to the play session.
    const std::vector<Entity> aliveBeforePlay = mainSceneProject->scene->getEntityList();
    result.entities = std::set<Entity>(aliveBeforePlay.begin(), aliveBeforePlay.end());

    // scene_scripts.cpp and CMakeLists.txt of the Play library
    configureGenerator();
    std::vector<SceneScriptSource> mergedCppScripts = collectAllSceneCppScripts();
    if (hasMissingCookedScenes()) {
        generatedSourcesDirty.store(true);
    }

    result.shaderKeys = facade().shaders().collectStandaloneShaderKeys();
    // the C++ native plugins (plugins/native/cpp) live in the Play library too
    result.hasCppScripts = !mergedCppScripts.empty() || facade().scripts().hasNativeCppPlugins();
    result.status = PlayStartupPrepared::Status::Ready;
    return result;
}

void editor::Project::Impl::runPlayStartup(const std::shared_ptr<PlaySession>& session, uint32_t sceneId, const LocalBuildSettings& buildSettings) {
    // the game's loads from here on are checked against the build's content (PlayContentCheck)
    const StrippedAssets::GameScope gameScope;
    auto isCancelled = [session]() {
        return session->cancelled.load(std::memory_order_acquire);
    };

    auto markStartupDone = [session]() {
        session->startupThreadDone.store(true, std::memory_order_release);
    };

    try {
        // Scripts can load any FBX by path. Its reloads land before the scenes are captured for Play,
        // once the loads in flight end, since those would bring the old file back.
        facade().models().importFbxModels();
        const auto reloadDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        fs::path stillLoading;
        do {
            auto reloaded = std::make_shared<std::promise<fs::path>>();
            std::future<fs::path> reloadedFuture = reloaded->get_future();
            editor::getEditorHost().enqueueMainThreadTask([this, reloaded]() {
                reloaded->set_value(applyModelReloads(true));
            });
            while (reloadedFuture.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {
                if (isCancelled()) {
                    markStartupDone();
                    return;
                }
            }
            stillLoading = reloadedFuture.get();
        } while (!stillLoading.empty() && std::chrono::steady_clock::now() < reloadDeadline);
        if (!stillLoading.empty()) {
            failPlayStartup(session, sceneId, "Cannot play: " + FileUtils::pathToUtf8(stillLoading.filename()) +
                " is still loading. Play again once it finishes.");
            return;
        }

        // The closed scenes' shader keys that changed, a scene a task so the editor keeps drawing
        // (the prepared task below reads what is left, normally nothing)
        for (bool complete = false; !complete;) {
            auto refreshed = std::make_shared<std::promise<bool>>();
            std::future<bool> refreshedFuture = refreshed->get_future();
            editor::getEditorHost().enqueueMainThreadTask([this, refreshed]() {
                bool done = true;
                try {
                    ShaderListLimit oneScene;
                    oneScene.maxScenes = 1;
                    done = facade().shaders().refreshClosedSceneShaderKeys(oneScene).complete();
                } catch (const std::exception& e) {
                    Out::error("Reading the closed scenes' shaders: %s", e.what());
                }
                refreshed->set_value(done);
            });
            while (refreshedFuture.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {
                if (isCancelled()) {
                    markStartupDone();
                    return;
                }
            }
            complete = refreshedFuture.get();
        }

        // What reads or changes the scenes runs on the main thread, as one task: there MCP calls,
        // the other scenes' views (their gizmos) and opening or creating a scene change them,
        // and the scenes vector may grow under a reader on this thread
        auto prepared = std::make_shared<std::promise<PlayStartupPrepared>>();
        std::future<PlayStartupPrepared> preparedFuture = prepared->get_future();
        editor::getEditorHost().enqueueMainThreadTask([this, session, sceneId, prepared]() {
            const diag::BusyScope busy("Preparing Play", 120'000);
            PlayStartupPrepared result;
            try {
                result = preparePlayStartup(session, sceneId);
            } catch (const std::exception& e) {
                result = PlayStartupPrepared();
                result.message = std::string("Failed to start scene: ") + e.what();
            } catch (...) {
                result = PlayStartupPrepared();
                result.message = "Failed to start scene: unknown error";
            }
            prepared->set_value(std::move(result));
        });
        // Stopped meanwhile: the task does nothing if it has not run yet, and what it made
        // for the session (runtime copies) goes with the session's cleanup
        while (preparedFuture.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {
            if (isCancelled()) {
                markStartupDone();
                return;
            }
        }
        PlayStartupPrepared ready = preparedFuture.get();
        if (ready.status == PlayStartupPrepared::Status::Cancelled || isCancelled()) {
            markStartupDone();
            return;
        }
        if (ready.status == PlayStartupPrepared::Status::Failed) {
            failPlayStartup(session, sceneId, ready.message, ready.alertTitle, ready.alertMessage);
            return;
        }
        YAML::Node playSnapshot = std::move(ready.snapshot);
        PlayPrefabState playPrefabState = std::move(ready.prefabState);
        std::set<Entity> playEntities = std::move(ready.entities);

        // play regenerates the standalone project, so its shaders are ensured here too
        buildStandaloneShaderCache(ready.shaderKeys);

        if (isCancelled()) { markStartupDone(); return; }

        const bool hasCppScripts = ready.hasCppScripts;

        if (hasCppScripts) {
            CMakeKit playKit;
            std::string missingTools = ProjectChecks::checkCppToolchain(buildSettings, playKit);
            if (!missingTools.empty()) {
                failPlayStartup(session, sceneId, "Cannot build C++ scripts: missing build tools", "Missing Build Tools",
                    "C++ scripts require build tools that were not found on your system:\n\n" + missingTools +
                    "\nPlease install the missing tools and try again.");
                return;
            }

            fs::path buildPath = facade().getProjectInternalPath() / "build";
            // a C++ reload during this Play builds the same way
            playBuildKit = playKit;
            playBuildJobs = buildSettings.buildJobs;
            facade().scripts().ensureEngineLibraryHeaders();
            generator.build(facade().getProjectPath(), buildPath, playKit.cCompiler, playKit.cxxCompiler, playKit.generator, buildSettings.buildJobs);
            generator.waitForBuildToComplete();

            if (isCancelled()) { markStartupDone(); return; }

            if (!generator.didLastBuildSucceed()) {
                failPlayStartup(session, sceneId, "C++ script build failed");
                return;
            }

            if (!conector.connect(buildPath, libName, facade().getProjectPath())) {
                failPlayStartup(session, sceneId, "Failed to connect to library");
                return;
            }
        }

        if (isCancelled()) { markStartupDone(); return; }

        // Final initialization runs on the main/GL thread so that script
        // constructors observing a current GL context behave correctly,
        // and so that finalizeStart is invoked from the UI thread.
        editor::getEditorHost().enqueueMainThreadTask(
            [this, session, sceneId, hasCppScripts, playSnapshot = std::move(playSnapshot), playEntities = std::move(playEntities),
             playPrefabState = std::move(playPrefabState)]() mutable {
                // the scripts' init and the scenes' setup of a heavy game take seconds
                const diag::BusyScope busy("Starting the game's scenes", 120'000);
                // what the game opens from here is its own (the Play trace, content bundles R41), and
                // the scripts' init is the game's: its loads are checked against the build's content
                const bundleplay::GameScope game;
                const StrippedAssets::GameScope gameScope;
                if (session->cancelled.load(std::memory_order_acquire)) {
                    session->startupThreadDone.store(true, std::memory_order_release);
                    return;
                }

                SceneProject* sceneProject = facade().getScene(sceneId);
                if (!sceneProject) {
                    cleanupPlaySession(session);
                    {
                        std::scoped_lock lock(playSessionMutex);
                        if (activePlaySession == session) activePlaySession.reset();
                    }
                    session->startupThreadDone.store(true, std::memory_order_release);
                    return;
                }

                sceneProject->playStateSnapshot = std::move(playSnapshot);
                sceneProject->playStateEntities = std::move(playEntities);
                sceneProject->playPrefabState = std::move(playPrefabState);
                sceneProject->playStateModified = sceneProject->isModified;

                std::vector<PlayRuntimeScene> runtimeScenesToInitialize;
                {
                    std::scoped_lock lock(playSessionMutex);
                    runtimeScenesToInitialize = session->runtimeScenes;
                }

                for (const auto& entry : runtimeScenesToInitialize) {
                    if (runtimeSceneOf(entry)) {
                        SceneManager::setScenePtr(entry.sourceSceneId, runtimeSceneOf(entry));
                    }
                }
                // C++ projects run Lua scripts too, through the plugin's initScripts
                LuaBinding::clearLoadedProjectModules();
                // Project Settings > Scripting > Shared Script Modules, for this whole Play
                LuaBinding::setSharedScriptModules(sharedScriptModules);
                // and the globals the last Play left
                LuaBinding::beginPlaySession();
                if (gametests::PlayData::get().beforeScripts) gametests::PlayData::get().beforeScripts();

                // Frame pacing, orientation, screen sleep and application info, before any
                // script runs (an exported game's generated main sets them before its scripts too)
                facade().applyPresentationSettings();
                // the plain-HTTP policy of the exported game (its generated main sets it before
                // any scene), before the first script's init can send a request
                Http::setInsecureHttpAllowed(applicationSettings.allowInsecureHttp);
                // native plugins of other platforms fail with "unavailable" here (the generated
                // main sets the same per platform)
                const NativePlugins::Scan nativeScan = NativePlugins::scan(facade().getProjectPath());
                NativeBridge::setPlatformOnlyPlugins(NativePlugins::platformOnlyPlugins(NativePlugins::listPlugins(nativeScan), NativePlugins::editorPlatform()));
                // the drop-in plugin folders' mocks/*.lua answer as lua/native_mocks ones do (S103 R19)
                {
                    std::map<std::string, std::string> mockFiles;
                    for (const auto& [name, file] : NativePlugins::listFolderMocks(nativeScan))
                        mockFiles[name] = FileUtils::pathToUtf8(nativeScan.root / FileUtils::pathFromUtf8(file));
                    NativeBridge::setMockFiles(std::move(mockFiles));
                }
                // the init hooks of native plugin code the Play library brought (Objective-C on a Mac)
                NativeBridge::initPlugins();
                NativePlugins::warnStaleObjectiveC(facade().getProjectPath());

                // Apply project display settings before scripts read the canvas size, in the Game
                // view's size (#997)
                editor::getEditorHost().applyPlayViewSize();
                Engine::setCanvasSize(canvasWidth, canvasHeight);
                Engine::setScalingMode(scalingMode);
                Engine::setPixelsPerUnit(pixelsPerUnit);
                // Project Settings > Time and Input > Simulate Touch From Mouse, as a game's main
                // sets them before its init (the Game view's Simulate Touch is PlayInput's own)
                Engine::setProjectUpdateTime(fixedTimestep);
                Engine::setMaxDeltatime(static_cast<float>(maximumDeltaTime));
                Engine::setSmoothStartFrames(smoothStartFrames);
                Engine::setCallTouchInMouseEvent(simulateTouchFromMouse);
                Screen::setKeyboardAvoidance(uiKeyboardAvoidance.value_or(false));
                Input::dragThreshold = dragThreshold.value_or(0.0f);
                Input::setRawMouseDelta(rawMouseDelta);
                // Visual Effects > Reduce Flashing, as a game's start sets it (VFX R35)
                VisualEffect::setReduceFlashing(vfxReduceFlashing);
                // runtime-made textures of the game start with the Default Filter Mode (S42 R3);
                // edit mode keeps Bilinear: assignments copy their filters explicitly (R7)
                Engine::setDefaultTextureFilter(textureFilterModeEngineFilter(defaultFilterMode));
                Engine::setDefaultCanvasScaler(uiScale);
                Engine::setTextureStrategy(textureStrategy);
                Engine::systemViewChanged();

                beginPlayLoading();
                if (facade().getScene(loadingSettings.sceneId)) {
                    SceneManager::setLoadingScene(loadingSettings.sceneId);
                }
                SceneManager::setLoadingDelay(loadingSettings.delay);
                SceneManager::setLoadingTimeout(loadingSettings.timeout);
                // Project Settings > Debug: the overlay of a development build, before the scripts start
                // T5 R62: a clone's store comes from the file, so the file holds what the Terrain has now
                TreeDataFile::flushAll(&facade());
                facade().applyDebugSettingsForPlay();
                // the game's clocks start with Play, as an exported game's start with its process:
                // Time.time, Time.frameCount and the rest carry nothing of edit time into it, and
                // neither do the played scenes' clocks (the water's, which edit time may run) nor
                // their physics worlds (the played scene plays in place: its worlds ran the last
                // Play), whose bodies are made again in new worlds before the scripts start
                Engine::restartGameClocks();
                for (const auto& entry : runtimeScenesToInitialize) {
                    Scene* scene = runtimeSceneOf(entry);
                    if (!scene) continue;
                    scene->setSceneTime(0.0);
                    PhysicsSystem* physics = scene->getSystem<PhysicsSystem>().get();
                    physics->setEditTime(false);
                    physics->restartWorlds();
                    // in hierarchy order, as scene:rebuildPhysics makes them: a level a script rebuilds
                    // in place runs as it does at a Play's start
                    physics->loadBodies(true);
                }
                // so Engine::onSceneLoaded fires, as for the exported start scene
                SceneManager::setCurrentScene(sceneId);
                loadtiming::phase("Start Scripts");

                // By index, and guarded: a script here can call addChildScene(), which
                // initializes another entry and appends to runtimeScenes. Initializing from
                // the snapshot above would then run a scene's scripts a second time.
                // sample 0: no game frame has run, and what the scripts' init starts is in the capture
                facade().beginPlayAudioCapture(sceneProject);

                // Each scene's start ends at a safe point for DontDestroyOnLoad (before its
                // documents start), as in the exported game's first load.
                SceneManager::beginStartingScenes();
                for (size_t i = 0; i < session->runtimeScenes.size(); i++) {
                    PlayRuntimeScene& entry = session->runtimeScenes[i];
                    if (entry.initialized || entry.initializing) continue;
                    if (!runtimeSceneOf(entry)) continue;

                    entry.initializing = true;
                    entry.scriptsRan = true;

                    Scene* scene = runtimeSceneOf(entry);
                    // the edit-time scene plays in place: its Particle Systems start as loaded
                    // ones (the Scene view's preview stopped or played some), before any script
                    scene->getSystem<ParticleSubsystem>()->resetForPlay();
                    // and its UI Documents start as loaded ones: a one-shot CSS animation run in edit mode plays again (#65)
                    scene->getSystem<UIDocumentSystem>()->reloadDocumentsForPlay();
                    setRuntimeCamera(entry);
                    if (hasCppScripts) {
                        conector.init(scene);
                    } else {
                        LuaBinding::initializeLuaScripts(scene);
                    }

                    session->runtimeScenes[i].initializing = false;
                }
                SceneManager::endStartingScenes();
                loadtiming::phase("Load Assets", false);

                finalizeStart(sceneProject, session->runtimeScenes);
                // the game's first frames: its scripts' start, its documents and pipelines
                facade().holdBusyFrames(kBusyFramesAfterLoad, "The game's first frames");
                session->startupSucceeded.store(true, std::memory_order_release);
                session->startupThreadDone.store(true, std::memory_order_release);
            });
    } catch (const std::exception& e) {
        failPlayStartup(session, sceneId, std::string("Failed to start scene: ") + e.what());
    }
}

std::shared_ptr<editor::Project::Impl::PlaySession> editor::Project::Impl::buildRuntimeSceneStack(uint32_t sceneId, std::vector<size_t>& stackIndices) {
    std::shared_ptr<PlaySession> session;
    {
        std::scoped_lock lock(playSessionMutex);
        session = activePlaySession;
    }
    if (!session || session->cancelled.load(std::memory_order_acquire)) return nullptr;

    std::vector<uint32_t> involvedSceneIds;
    collectInvolvedScenes(sceneId, involvedSceneIds);

    for (uint32_t invSceneId : involvedSceneIds) {
        size_t entryIndex = (size_t)-1;
        {
            std::scoped_lock lock(playSessionMutex);
            auto it = std::find_if(session->runtimeScenes.begin(), session->runtimeScenes.end(),
                [invSceneId](const PlayRuntimeScene& entry) {
                    return entry.sourceSceneId == invSceneId;
                });

            if (it != session->runtimeScenes.end()) {
                entryIndex = std::distance(session->runtimeScenes.begin(), it);
            } else {
                SceneProject* sourceScene = facade().getScene(invSceneId);
                if (sourceScene) {
                    PlayRuntimeScene newEntry;
                    newEntry.sourceSceneId = invSceneId;
                    // the played scene loaded again (it was retired): from its state at Play
                    // start, which an unsaved scene has no file for
                    const bool played = invSceneId == session->mainSceneId && sourceScene->playStateSnapshot &&
                                        !sourceScene->playStateSnapshot.IsNull();
                    newEntry.copy = played ? createRuntimeCloneFromNode(sourceScene, sourceScene->playStateSnapshot, true)
                                           : createPlayRuntimeClone(sourceScene);
                    newEntry.ownedRuntime = true;

                    if (newEntry.copy) {
                        assignPlayRuntimeId(newEntry.copy);
                        session->runtimeScenes.push_back(newEntry);
                        entryIndex = session->runtimeScenes.size() - 1;
                    }
                }
            }
        }

        if (entryIndex != (size_t)-1) {
            stackIndices.push_back(entryIndex);
        }
    }

    // Register all runtime scenes so cross-scene entity references can resolve
    for (size_t entryIndex : stackIndices) {
        PlayRuntimeScene& entry = session->runtimeScenes[entryIndex];
        if (runtimeSceneOf(entry)) {
            SceneManager::setScenePtr(entry.sourceSceneId, runtimeSceneOf(entry));
        }
    }

    for (size_t entryIndex : stackIndices) {
        PlayRuntimeScene& entry = session->runtimeScenes[entryIndex];
        if (entry.initialized || entry.initializing || !runtimeSceneOf(entry)) {
            continue;
        }

        // Scripts can add another stack, which re-enters this function and pushes into
        // runtimeScenes. The flag stops it initializing this scene a second time, and the
        // entry is read again by index because the push invalidates references into it.
        entry.initializing = true;
        entry.scriptsRan = true;

        Scene* scene = runtimeSceneOf(entry);
        setRuntimeCamera(entry);
        if (conector.isLibraryConnected()) {
            conector.init(scene);
        }else{
            LuaBinding::initializeLuaScripts(scene);
        }

        session->runtimeScenes[entryIndex].initializing = false;
        prepareRuntimeScene(session->runtimeScenes[entryIndex]);
    }

    return session;
}

void editor::Project::Impl::retireReplacedRuntimeScenes() {
    std::shared_ptr<PlaySession> session;
    {
        std::scoped_lock lock(playSessionMutex);
        session = activePlaySession;
    }
    if (!session || session->cancelled.load(std::memory_order_acquire)) return;

    const std::vector<Scene*>& unloading = SceneManager::getUnloadingScenes();
    std::vector<PlayRuntimeScene> retired;
    {
        std::scoped_lock lock(playSessionMutex);
        // a scene's scripts are starting (a load requested from inside them runs later, but
        // never take the entries from under that loop)
        for (const PlayRuntimeScene& entry : session->runtimeScenes) {
            if (entry.initializing) return;
        }
        for (size_t i = 0; i < session->runtimeScenes.size();) {
            const PlayRuntimeScene& entry = session->runtimeScenes[i];
            Scene* scene = runtimeSceneOf(entry);
            // unloaded by this load, or by an earlier one that left it out of its stack (never
            // the persistent scene)
            const bool replaced = scene && !entry.persistent && entry.scriptsRan && !Engine::isSceneRunning(scene) &&
                (std::find(unloading.begin(), unloading.end(), scene) != unloading.end() || !entry.initialized);
            if (replaced) {
                retired.push_back(entry);
                session->runtimeScenes.erase(session->runtimeScenes.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                i++;
            }
        }
    }

    // the variants of what the scenes' scripts made, before the scripts go
    collectPlayShaderKeys(*session, retired, false);

    // outside the lock: a C++ script destructor can call back into the editor
    for (PlayRuntimeScene& entry : retired) {
        Scene* scene = runtimeSceneOf(entry);
        if (scene) {
            // as the exported load function deletes it: no pointer, no sounds, no scripts
            if (SceneManager::getScenePtr(entry.sourceSceneId) == scene) {
                SceneManager::removeScenePtr(entry.sourceSceneId);
            }
            scene->getSystem<AudioSystem>()->stopSceneSounds();
            ObjectManager::forgetScene(scene);
            // R39: an unloaded scene's runtime decals go now, as a player's deleted scene takes them
            RuntimeDecals::clear(scene);
            // the unload ran their onDisable and onDestroy: this releases the instances
            if (conector.isLibraryConnected()) {
                conector.cleanup(scene);
            } else {
                LuaBinding::cleanupLuaScripts(scene);
            }
            Engine::clearComponentSubscriptions(scene);
        }
        entry.initialized = false;
        std::scoped_lock lock(playSessionMutex);
        session->retiredRuntimeScenes.push_back(entry);
    }
}

void editor::Project::Impl::registerSceneManager() {
    SceneManager::clearAll();
    // DontDestroyOnLoad: the persistent scene is a runtime scene of the session, which deletes
    // it at Stop (SceneManager only lets it go)
    SceneManager::setPersistentSceneFactory([this]() { return createPersistentRuntimeScene(); }, [](Scene*) {});
    for (SceneProject& sceneProject : scenes) {
        // a scene of a bundle Simulate Not Installed marks is unknown to the game until it mounts
        // that bundle, as in a player without it (content bundles R40)
        if (bundleplay::registers(sceneProject.id)) registerPlayScene(sceneProject);
    }
}

void editor::Project::registerPlayScenes(const std::vector<uint32_t>& sceneIds) {
    for (uint32_t sceneId : sceneIds) {
        if (SceneProject* sceneProject = getScene(sceneId)) impl->registerPlayScene(*sceneProject);
    }
}

void editor::Project::Impl::registerPlayScene(SceneProject& sceneProject) {
    std::vector<uint32_t> stackSceneIds;
    collectStartActiveScenes(sceneProject.id, stackSceneIds);

    SceneManager::registerScene(sceneProject.id, sceneProject.name, [this, sceneId = sceneProject.id]() {
        // what the game opens from here on is this stack's bundle's (the Play trace, content bundles R41)
        bundleplay::sceneLoading(facade(), sceneId);
        // what this load replaced goes, so a scene loaded again starts anew (as exported)
        retireReplacedRuntimeScenes();

        std::vector<size_t> currentStackIndices;
        std::shared_ptr<PlaySession> session = buildRuntimeSceneStack(sceneId, currentStackIndices);
        if (!session) return;

        std::vector<uint32_t> activeSceneIds;
        collectStartActiveScenes(sceneId, activeSceneIds);

        std::vector<size_t> activeStackIndices;
        for (uint32_t activeSceneId : activeSceneIds) {
            auto it = std::find_if(session->runtimeScenes.begin(), session->runtimeScenes.end(),
                [activeSceneId](const PlayRuntimeScene& entry) {
                    return entry.sourceSceneId == activeSceneId;
                });

            if (it != session->runtimeScenes.end()) {
                activeStackIndices.push_back(std::distance(session->runtimeScenes.begin(), it));
            }
        }

        for (size_t entryIndex : activeStackIndices) {
            PlayRuntimeScene& entry = session->runtimeScenes[entryIndex];
            if (!runtimeSceneOf(entry)) {
                continue;
            }

            if (entry.sourceSceneId == sceneId) {
                Engine::setScene(runtimeSceneOf(entry));
            } else {
                Engine::addSceneLayer(runtimeSceneOf(entry));
            }
        }

        // Scenes no longer in the current stack
        std::vector<uint32_t> preservedSceneIds;
        std::vector<size_t> staleIndices;
        {
            std::scoped_lock lock(playSessionMutex);
            for (const PlayRuntimeScene& entry : session->runtimeScenes) {
                if (runtimeSceneOf(entry) && Engine::isSceneRunning(runtimeSceneOf(entry))) {
                    collectInvolvedScenes(entry.sourceSceneId, preservedSceneIds);
                }
            }

            for (size_t i = 0; i < session->runtimeScenes.size(); i++) {
                PlayRuntimeScene& entry = session->runtimeScenes[i];
                // the persistent scene outlives every load
                if (!entry.initialized || entry.persistent || !runtimeSceneOf(entry)) continue;
                if (std::find(currentStackIndices.begin(), currentStackIndices.end(), i) != currentStackIndices.end()) continue;

                // a script added this scene's stack while this one was loading, so it
                // stays - along with the involved scenes that stack did not display
                if (std::find(preservedSceneIds.begin(), preservedSceneIds.end(), entry.sourceSceneId) != preservedSceneIds.end()) continue;

                entry.initialized = false;
                staleIndices.push_back(i);
            }
        }

        // Outside the lock: a C++ script destructor can call back into the editor and
        // would deadlock on it. Nothing is held across the call for the same reason
        // runtimeScenes is re-read by index above.
        for (size_t entryIndex : staleIndices) {
            // a destructor in an earlier pass may have added this stack back
            if (session->runtimeScenes[entryIndex].initialized) continue;

            uint32_t sourceSceneId = session->runtimeScenes[entryIndex].sourceSceneId;
            Scene* scene = runtimeSceneOf(session->runtimeScenes[entryIndex]);

            // The exported load function deletes these scenes and drops their pointers,
            // so getScenePtr() must not resolve them here either, and their sounds stop
            SceneManager::removeScenePtr(sourceSceneId);
            scene->getSystem<AudioSystem>()->stopSceneSounds();

            if (conector.isLibraryConnected()) {
                conector.cleanup(scene);
            } else {
                LuaBinding::cleanupLuaScripts(scene);
            }
        }
    }, [this, sceneId = sceneProject.id]() {
        // SceneManager::addChildScene() puts the scenes on screen
        std::vector<size_t> stackIndices;
        buildRuntimeSceneStack(sceneId, stackIndices);
    }, stackSceneIds, [this, sceneId = sceneProject.id]() {
        return collectPlaySceneResources(sceneId);
    });
}

// The Play copy when the session built one, else the open scene, else a probe of its file
SceneResources editor::Project::Impl::collectPlaySceneResources(uint32_t sceneId) {
    Scene* runtimeScene = nullptr;
    {
        std::scoped_lock lock(playSessionMutex);
        if (activePlaySession) {
            for (const PlayRuntimeScene& entry : activePlaySession->runtimeScenes) {
                if (entry.sourceSceneId == sceneId && runtimeSceneOf(entry)) {
                    runtimeScene = runtimeSceneOf(entry);
                    break;
                }
            }
        }
    }
    if (runtimeScene) {
        return collectResourcesInRegistry(runtimeScene);
    }

    SceneProject* sceneProject = facade().getScene(sceneId);
    if (!sceneProject) {
        return {};
    }
    if (sceneProject->scene) {
        return collectResourcesInRegistry(sceneProject->scene);
    }

    SceneResources resources;
    std::unique_ptr<SceneProject> probe;
    try {
        probe.reset(createRuntimeCloneFromSource(sceneProject));
        resources = collectResourcesInRegistry(probe->scene);
    } catch (const std::exception& e) {
        Out::warning("Files of scene '%s' not preloaded: %s", sceneProject->name.c_str(), e.what());
    }
    if (probe) {
        facade().deleteSceneProject(probe.get());
    }
    // forget the prefab instances the probe registered
    facade().prefabs().cleanupPrefabsForScene(sceneId);

    return resources;
}

editor::SceneProject* editor::Project::findSceneProjectOfAddress(const void* scene) {
    return scene ? impl->findSceneProjectByScene(static_cast<Scene*>(const_cast<void*>(scene))) : nullptr;
}

editor::SceneProject* editor::Project::Impl::findSceneProjectByScene(Scene* scene) {
    for (auto& sp : scenes) {
        if (sp.scene == scene) return &sp;
    }
    std::scoped_lock lock(playSessionMutex);
    if (activePlaySession) {
        for (auto& entry : activePlaySession->runtimeScenes) {
            if (runtimeSceneOf(entry) == scene) {
                return runtimeOf(entry);
            }
        }
    }
    return nullptr;
}

void editor::Project::start(uint32_t sceneId, const std::string& saveFor) {
    impl->playSaveReport = PlaySaveReport();
    // T3 R42: a Scene view preview ends at Play
    clearTerrainPreview();
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Failed to find scene %u to start", sceneId);
        return;
    }
    editor::getEditorHost().playStarting(sceneId);
    // T1 R30: a game reads its maps from their files
    TerrainMapPersistence::get().flushAll();
    // Play's main-thread startup steps (saving, the script build hand-off, scene copies)
    const diag::BusyScope busy("Starting Play", 120'000);

    {
        std::scoped_lock lock(impl->playSessionMutex);
        if (impl->activePlaySession) {
            Out::warning("Cannot start: a play session is already active");
            return;
        }
    }
    // Record During Play (spec S32 R10): every pipeline Play uses joins the warm-up list at Stop
    if (impl->shaderCreationSettings.recordDuringPlay && !ShaderWarmup::isRecording()) {
        ShaderWarmup::clear();
        ShaderWarmup::startRecording();
    }

    // An MCP agent's export or C++ script build would race Play's own script build
    const std::string busyReason = editor::getEditorHost().backgroundWorkConflict("play");
    if (!busyReason.empty()) {
        Out::warning("Cannot start Play: %s", busyReason.c_str());
        editor::getEditorHost().registerAlert("Cannot Play", busyReason);
        return;
    }

    // the editor's startup (the Load Profiler, docs/specs/profiler-attribution.md R13): from here to
    // the first frame after the played scene loaded; from now on loads can be late
    loadtiming::setGameplay(true);
    // (a load an earlier Play left open is closed first: this start is timed from now)
    loadtiming::abandonLoad();
    loadtiming::beginLoad(loadtiming::Kind::Startup, sceneProject->name);
    loadtiming::phase("Play Start");

    // Play's Lua may now be interrupted when it runs away (Preferences > Diagnostics)
    EditorDiagnostics::setPlaying(true, sceneProject->name);
    // the Gameplay Journal's engine entries as the built game would write them (Project Settings >
    // Player > Crash Handling > Journal Engine Events)
    diag::journal::setEngineEvents(impl->playerCrash.journalEngineEvents);
    journalPlay("start");
    jasperengine::CrashHook::set(
        [this, sceneId](const std::string& tag, const std::string& errorInfo) {
            // Log the scene and entity context
            SceneProject* sceneProject = getScene(sceneId);
            std::string sceneName = sceneProject ? sceneProject->name : "Unknown";

            Out::error("Script crash in scene '%s' (ID: %u)\nLocation: %s\nError: %s", sceneName.c_str(), sceneId, tag.c_str(), errorInfo.c_str());

            // 1. Pause immediately.
            // This sets a flag to prevent the Engine from starting the NEXT frame update.
            pause(sceneId);

            // 2. Stop asynchronously, on the main thread once the CURRENT frame is done and its
            // stack unwound: destroying the scene (via stop) while the main thread still runs
            // code inside it would crash. Not from another thread: stop runs the scripts'
            // onShutdown and releases their callbacks, all in the one Lua state, which is not
            // thread-safe.
            std::weak_ptr<Impl::PlaySession> crashedSession;
            {
                std::scoped_lock lock(impl->playSessionMutex);
                crashedSession = impl->activePlaySession;
            }
            editor::getEditorHost().enqueueMainThreadTask([this, sceneId, crashedSession]() {
                std::shared_ptr<Impl::PlaySession> session = crashedSession.lock();
                {
                    std::scoped_lock lock(impl->playSessionMutex);
                    // stopped meanwhile (or another session started)
                    if (!session || impl->activePlaySession != session) return;
                }
                if (!session->cancelled.load(std::memory_order_acquire)) {
                    stop(sceneId);
                }
            });
        });

    auto session = std::make_shared<Impl::PlaySession>();
    session->mainSceneId = sceneId;
    session->saveFor = saveFor;

    {
        std::scoped_lock lock(impl->playSessionMutex);
        impl->activePlaySession = session;
    }

    editor::getEditorHost().stopTransientPreviews();
    // a previewing Vertex Animator plays from its start
    impl->stopVertexAnimatorPreviews();
    // a shake previewed in the Game view does not carry into the game
    stopCameraShakePreviews();

    // the edges and deltas since the last Play (or of the editor's own use) are not the game's
    Input::resetFrameState();
    // Project Settings > Input: the default actions asset, its maps as the asset has them
    InputActions::unload();
    InputActions::setDefaultDeadzone(impl->inputDeadzone);
    GamepadCursor::setDefaults(impl->gamepadCursorSettings);
    if (const std::string actions = settings().getInputActionsEnginePath(); !actions.empty()) {
        // an older editor's Input Manager actions not written yet: from memory
        if (impl->inputMigration.pending && impl->inputMigration.asset == impl->inputActionsAsset)
            InputActions::loadFromText(actions, impl->inputMigration.text);
        else
            InputActions::loadDefault(actions);
    } else if (!impl->inputActionsAsset.empty()) {
        Out::warning("Project Settings > Input: %s is not in the assets directory, Play starts without it",
                     impl->inputActionsAsset.generic_string().c_str());
    }

    // Exit any editor camera preview before starting: covers the owned-runtime path
    // where the source scene's render never enters play mode, so stopping wouldn't
    // otherwise drop the user back out of the preview view.
    if (sceneProject->sceneRender){
        sceneProject->sceneRender->clearPreviewCamera();
    }

    sceneProject->playState = ScenePlayState::LOADING;
    // Play starts from the project's layer collision matrices, whatever an earlier Play's
    // scripts did to them
    settings().applyLayerCollisionMatrices();
    settings().applyPhysicsQuerySettings();
    // a review left from the last Play of this scene goes with the new one
    PlayChangeReview::get().discard(sceneId);
    // and from clean input (Project Settings > Input, no runtime rebinding), in the Game view's Input Scheme
    settings().applyInputSchemeOverride();
    resetPlayInput();
    // and audio: no music of edit mode (eval_lua) in it, the driver this Play mixes on, the mixer's
    // start snapshot and remembered values, the listener unpaused
    MusicPlayer::reset();
    preparePlayAudioCapture();
    resetPlayAudio(true);
    // and from the declared global shader values (Project Settings > Graphics > Shader Globals)
    shaders().resetPlayShaderGlobals();
    // and CameraShake's one-time warnings (a missing Camera Shaker) say it again in this Play
    CameraShake::resetWarnings();
    // and a Text's characters its font lacks
    STBText::resetWarnings();
    CommandHandle::get(sceneId)->beginPlaySession();
    editor::getEditorHost().saveAllCodeEditors();
    editor::getEditorHost().requestScenePlayFocus(sceneId);

    // Read on the UI thread: the startup thread must not race the settings dialog
    const LocalBuildSettings buildSettings = AppSettings::getBuildSettings(getProjectPath() / "project.yaml");

    // Check Build Content in Play (scene-check-presets-build-content R12, R13): the exporter's plan,
    // cached, when the project strips anything
    PlayContentCheck::get().begin(*this, sceneProject->name);
    assetnames::recheck();

    // the startup writes generated sources in the write scope of the thread that started Play
    const std::vector<fs::path> writeRoot = safewrite::Scope::currentRoots();
    const bool writeStrict = safewrite::Scope::currentStrict();
    // waits on the C++ build and the library load: the process channel; the project holds
    // the task, so closing it waits for the startup instead of leaving it on a freed project
    jobs::SubmitOptions startupOptions;
    startupOptions.name = "play-startup";
    impl->playStartupTask = jobs::system().processChannel().submit([this, session, sceneId, buildSettings, writeRoot, writeStrict]() {
        safewrite::Scope scope(writeRoot, writeStrict);
        impl->runPlayStartup(session, sceneId, buildSettings);
    }, startupOptions);
}

void editor::Project::journalPlay(const char* playState) {
    const diag::journal::Field fields[] = {{"state", std::string_view(playState)}};
    diag::journal::logEngine("engine.play", fields);
}

void editor::Project::pause(uint32_t sceneId) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Failed to find scene %u to pause", sceneId);
        return;
    }

    std::shared_ptr<Impl::PlaySession> session;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        session = impl->activePlaySession;
    }

    if (session && session->mainSceneId == sceneId) {
        // the editor's pause is not the application's: Engine.onPause, onApplicationPause and
        // the rest of the lifecycle stay for the OS (send_input's app events simulate it)
        if (sceneProject->playState == ScenePlayState::PLAYING) {
            std::vector<Impl::PlayRuntimeScene> runtimeScenesCopy;
            {
                std::scoped_lock lock(impl->playSessionMutex);
                runtimeScenesCopy = session->runtimeScenes;
            }

            for (const auto& entry : runtimeScenesCopy) {
                if (!impl->runtimeSceneOf(entry)) continue;
                impl->holdPlayScene(impl->runtimeSceneOf(entry), true);
            }
            Engine::pauseGameEvents(true);
            // its frames go on at a game delta of 0: no game clock moves (Time.time, the fixed
            // steps), however long the pause, and no system that counts the game delta
            Engine::setGameTimeHeld(true);
            sceneProject->playState = ScenePlayState::PAUSED;
            journalPlay("pause");
        }
    }
}

void editor::Project::resume(uint32_t sceneId) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Failed to find scene %u to resume", sceneId);
        return;
    }

    std::shared_ptr<Impl::PlaySession> session;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        session = impl->activePlaySession;
    }

    if (session && session->mainSceneId == sceneId) {
        if (sceneProject->playState == ScenePlayState::PAUSED) {
            std::vector<Impl::PlayRuntimeScene> runtimeScenesCopy;
            {
                std::scoped_lock lock(impl->playSessionMutex);
                runtimeScenesCopy = session->runtimeScenes;
            }

            for (const auto& entry : runtimeScenesCopy) {
                if (!impl->runtimeSceneOf(entry)) continue;
                impl->holdPlayScene(impl->runtimeSceneOf(entry), false);
            }
            Engine::pauseGameEvents(false);
            sceneProject->playState = ScenePlayState::PLAYING;
            journalPlay("resume");
            editor::getEditorHost().requestScenePlayFocus(sceneId);
        }
    }
}

void editor::Project::stop(uint32_t sceneId) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        Out::error("Failed to find scene %u to stop", sceneId);
        return;
    }
    const diag::BusyScope busy("Stopping Play", 120'000);
    loadtiming::setGameplay(false);
    // a load Stop cut short ends here, and recording with it (the Edit mode records nothing)
    loadtiming::abandonLoad();
    EditorDiagnostics::setPlaying(false, sceneProject->name);
    if (sceneProject->playState != ScenePlayState::STOPPED) journalPlay("stop");
    shaders().finishShaderWarmupRecording();
    // the particle instance limit's counts and warnings were this Play's
    ParticleSubsystem::resetInstanceCounters();

    if (sceneProject->playState == ScenePlayState::STOPPED) {
        Out::warning("Scene %u is not currently playing", sceneId);
        return;
    }

    if (sceneProject->playState == ScenePlayState::CANCELLING) {
        return;
    }

    std::shared_ptr<Impl::PlaySession> session;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        session = impl->activePlaySession;
    }

    if (!session) {
        Out::warning("No active play session for scene %u", sceneId);
        return;
    }

    if (session->mainSceneId != sceneId) {
        Out::warning("Scene %u is not the main scene of the active play session", sceneId);
        return;
    }

    const double stopCpuStart = threadCpuMs();
    session->cancelled.store(true, std::memory_order_release);
    sceneProject->playState = ScenePlayState::CANCELLING;
    // Check Build Content in Play: the session's list stays for the stop result (R17)
    PlayContentCheck::get().end();

    const bool startupSucceededAtStop = session->startupSucceeded.load(std::memory_order_acquire);
    if (startupSucceededAtStop) {
        // the variants of what Play made (scripts, prefab spawns), before the scripts quit
        std::vector<Impl::PlayRuntimeScene> playing;
        {
            std::scoped_lock lock(impl->playSessionMutex);
            playing = session->runtimeScenes;
        }
        impl->collectPlayShaderKeys(*session, playing, true);
        // Notify scripts/engine before tearing the runtime down so that
        // shutdown handlers still see a valid engine state.
        Engine::onViewDestroyed.call();
        // Play stop is the application quit (Unity): onApplicationQuit, onDisable, onDestroy
        ScriptRuntime::quitAll();
        Engine::onShutdown.call();
        Engine::pauseGameEvents(true);
        // the actions' script callbacks go while the Lua state is there
        InputActions::unload();
        Engine::clearAllSubscriptions(true);
        // the play's timers and coroutines (Lua's Timer): none runs after Stop
        Scheduler::game().clear();
        // nor a save's, a report's or a posted callback
        jasperengine::GameCallbacks::endAll();
        jasperengine::jobs::dropGamePosts();
    }

    // Clear crash handler when stopping
    jasperengine::CrashHook::set(nullptr);

    // Request cancellation without blocking; the stop job waits for the build to end
    impl->generator.cancelBuild();

    const std::vector<fs::path> stopWriteRoot = safewrite::Scope::currentRoots();
    const bool stopWriteStrict = safewrite::Scope::currentStrict();
    // waits on processes (the build, the startup job), so it runs on the process channel
    jobs::SubmitOptions stopOptions;
    stopOptions.name = "play-stop";
    impl->playStopTask = jobs::system().processChannel().submit([this, session, sceneId, startupSucceededAtStop, stopWriteRoot, stopWriteStrict]() mutable {
        safewrite::Scope scope(stopWriteRoot, stopWriteStrict);
        impl->generator.waitForBuildToComplete();

        // Wait for the connect/startup thread to finish to avoid races
        while (!session->startupThreadDone.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // All teardown happens on the main/GL thread so that script
        // destructors and engine resource cleanup run with a valid GL context.
        editor::getEditorHost().enqueueMainThreadTask([this, session, sceneId, startupSucceededAtStop]() {
            const double teardownCpuStart = threadCpuMs();
            SceneProject* mainSceneProject = getScene(sceneId);
            const bool startupSucceeded = session->startupSucceeded.load(std::memory_order_acquire);

            if (startupSucceeded && !startupSucceededAtStop) {
                std::vector<Impl::PlayRuntimeScene> playing;
                {
                    std::scoped_lock lock(impl->playSessionMutex);
                    playing = session->runtimeScenes;
                }
                impl->collectPlayShaderKeys(*session, playing, true);
                Engine::onViewDestroyed.call();
                ScriptRuntime::quitAll();
                Engine::onShutdown.call();
                Engine::pauseGameEvents(true);
                // the actions' script callbacks go while the Lua state is there
                InputActions::unload();
                Engine::clearAllSubscriptions(true);
            }

            std::vector<Impl::PlayRuntimeScene> runtimeScenes;
            {
                std::scoped_lock lock(impl->playSessionMutex);
                runtimeScenes = session->runtimeScenes;
                // the scenes a load replaced: copies deleted, the played scene restored
                runtimeScenes.insert(runtimeScenes.end(), session->retiredRuntimeScenes.begin(), session->retiredRuntimeScenes.end());
            }

            // anime: every animation of the play, and its script callbacks, before the scripts go
            AnimEngine::instance().reset();
            // and timers the scripts' onShutdown made
            Scheduler::game().clear();
            // every coroutine and timer of the play (unowned ones too), before the scripts go
            ScriptScheduler::clear();
            // the PixelFX effects of the play and their callbacks (they may hold Lua)
            jasperengine::pixelart::PixelFxPlayer::reset();
            // a screen transition of the play and its callbacks (they may hold Lua), the scripted glitch
            jasperengine::pixelart::ScreenTransition::reset();
            jasperengine::pixelart::Glitch::stop();
            // the debug overlay and the console commands of the scripts, before the scripts go
            DebugOverlay::shutdown();
            // Debug Draw never records in Edit mode (S106 D9); the shapes went with the played scenes
            DebugDraw::setActive(false);
            PlayBreak::setEnabled(false);
            LuaBreakpoints::setActive(false);
            if (impl->eventsTurnedOnForPlay && Logger::categoryLevel(logCategoryEvents()) == LogLevel::Info)
                EventTrace::setLogging(false);
            impl->eventsTurnedOnForPlay = false;
            impl->debugSettingsInPlay = false;
            Engine::setPlayAsRelease(false);
            // HTTP requests of the play end without their callbacks (nothing waits for a
            // transfer); what worker threads posted for the game is dropped
            Network::shutdown();
            Http::shutdown();
            // the URL videos' downloads of the play (their .part files stay for a resume)
            MediaCache::shutdown();
            // native calls end without their callbacks, Native.on handlers and mocks go (the
            // C++ plugins of the Play library go with it, Conector::disconnect)
            NativeBridge::shutdown();
            MainThreadQueue::clear();

            const bool libraryConnected = impl->conector.isLibraryConnected();
            if (libraryConnected) {
                for (const auto& entry : runtimeScenes) {
                    if (impl->runtimeSceneOf(entry)) impl->conector.cleanup(impl->runtimeSceneOf(entry));
                }
            } else {
                // a startup that failed half way may have started some scripts too
                for (const auto& entry : runtimeScenes) {
                    if (impl->runtimeSceneOf(entry)) LuaBinding::cleanupLuaScripts(impl->runtimeSceneOf(entry));
                }
            }
            // the DontDestroyOnLoad scene (its scripts released above) leaves SceneManager; the
            // session deletes it with its other copies. Nothing persists into edit mode.
            SceneManager::destroyPersistentScene();
            refusePersistentScenes();
            // nothing of the session's lifecycle outlives it (the played scene is edited again)
            for (const auto& entry : runtimeScenes) {
                if (impl->runtimeSceneOf(entry)) ScriptRuntime::forgetScene(impl->runtimeSceneOf(entry));
            }

            // What the scripts registered and did not remove is dropped here, while the code
            // behind those callbacks is still loaded
            for (const auto& entry : runtimeScenes) {
                if (impl->runtimeSceneOf(entry)) Engine::clearComponentSubscriptions(impl->runtimeSceneOf(entry));
            }

            // the saves of the Play (its onDestroy's too) are written; then what they, its reports and its
            // posts would call goes without being called, as MainThreadQueue's tasks: a save's completion
            // came a frame later, into the unloaded library or into Edit mode
            savegame::flushForLifecycle("Play stopped", savegame::PastLimit::LeaveTheRest);
            jasperengine::GameCallbacks::endAll();
            jasperengine::jobs::dropGamePosts();

            if (libraryConnected) {
                impl->conector.disconnect();
            }

            // the Systems window's and set_system_options' switches are Play-mode debug state
            for (const auto& entry : runtimeScenes) {
                if (Scene* scene = impl->runtimeSceneOf(entry)) scene->getScheduler().resetDebugOptions();
            }
            if (mainSceneProject && mainSceneProject->scene) {
                mainSceneProject->scene->getScheduler().resetDebugOptions();
            }

            if (startupSucceeded) {
                std::map<uint32_t, ProjectShaders::PlayedShaderKeys> playShaderKeys;
                {
                    std::scoped_lock lock(impl->playSessionMutex);
                    playShaderKeys = session->playShaderKeys;
                }
                impl->finalizeStop(mainSceneProject, runtimeScenes, playShaderKeys);
            } else {
                impl->cleanupPlaySession(session);
                SceneManager::clearAll();
                PrefabManager::clearAll();
                ObjectManager::clearAll();
                impl->clearPlayPrefabTemplates();
                editor::getEditorHost().resetLastActivatedScene();
                PlayContentCheck::get().end();
                if (mainSceneProject) {
                    mainSceneProject->playState = ScenePlayState::STOPPED;
                    CommandHandle::get(mainSceneProject->id)->endPlaySession(false);
                }
            }

            // the Play's globals are undone at the next start; its Lua garbage goes now (E135)
            LuaBinding::endPlaySession();

            // the played scene's Buttons are the edited ones again: no selection or hold, no state
            // scale, the authored look (their runtime fields survive the snapshot's restore)
            if (mainSceneProject && mainSceneProject->scene) {
                mainSceneProject->scene->getSystem<UISystem>()->resetSelection();
            }

            // matrix and queriesHitTriggers changes made by scripts last only for the Play, never
            // reaching project.yaml
            settings().applyLayerCollisionMatrices();
            settings().applyPhysicsQuerySettings();
            // so do held input, rebinding overrides, simulated input sources and a forced input scheme
            InputSchemeTracker::setOverride(std::nullopt);
            resetPlayInput();
            // and the driver of its capture, and the mixer values scripts set (the remembered ones
            // stay in UserSettings)
            releasePlayAudioDriver();
            resetPlayAudio(false);
            // and the global shader values scripts set (Shader.setGlobal*)
            shaders().resetPlayShaderGlobals();
            // and the fog profiles scripts cloned (FogProfile:clone)
            FogProfileLibrary::resetRuntime();

            // what the game queued in SaveGame and stored in UserSettings / PlayerPrefs is on disk
            // when Play has stopped; the Saved Data window's marks of this Play end
            savegame::flushForLifecycle("Play stopped", savegame::PastLimit::LeaveTheRest);
            // (and the images go: the next Play may have another SaveGame.version and migrations)
            if (savegame::SaveGameStore* saves = savegame::SaveGameStore::existing()){
                saves->clearSessionMarks();
                saves->unload();
            }
            UserSettings::save();

            // simulated focus, pause and rotation end with the Play, as the frame rate a script set
            Engine::resetApplicationState();
            editor::Platform::endPlaySimulation();
            // edit mode keeps every mip and this computer's voxel limits
            Engine::setTextureDefaults({}, {}, {});
            applyVoxelProjectSettings(impl->voxelSettings);

            // the game's bundles: the Play trace compared with the bundles' contents (content bundles R41)
            bundleplay::end(*this);

            session->stopCpuMs += threadCpuMs() - teardownCpuStart;
            impl->lastStopCpuMs = session->stopCpuMs;
            {
                std::scoped_lock lock(impl->playSessionMutex);
                if (impl->activePlaySession == session) impl->activePlaySession.reset();
            }
        });
    }, stopOptions);
    session->stopCpuMs += threadCpuMs() - stopCpuStart;
}

double editor::Project::getLastStopCpuMs() const {
    return impl->lastStopCpuMs;
}

void editor::Project::stopActivePlay() {
    uint32_t mainSceneId;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        if (!impl->activePlaySession) {
            return;
        }
        mainSceneId = impl->activePlaySession->mainSceneId;
    }
    stop(mainSceneId);
}

void editor::Project::step(uint32_t sceneId) {
    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject) {
        return;
    }

    if (sceneProject->playState == ScenePlayState::PLAYING) {
        pause(sceneId);
    }
    if (sceneProject->playState != ScenePlayState::PAUSED) {
        return;
    }

    impl->stepSceneId = sceneId;
    impl->stepPending = true;
    sceneProject->needUpdateRender = true;
}

bool editor::Project::isStepPending(uint32_t sceneId) const {
    return impl->stepPending && impl->stepSceneId == sceneId;
}

bool editor::Project::beginStepFrame(uint32_t sceneId) {
    if (!isStepPending(sceneId)) {
        return false;
    }
    impl->stepPending = false;

    SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || sceneProject->playState != ScenePlayState::PAUSED) {
        return false;
    }

    std::vector<Impl::PlayRuntimeScene> runtimeScenesCopy;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        if (!impl->activePlaySession || impl->activePlaySession->mainSceneId != sceneId) {
            return false;
        }
        runtimeScenesCopy = impl->activePlaySession->runtimeScenes;
    }

    // Unpaused for this one draw only: no onResume/onPause, like a single frame
    // of a game that never stopped
    for (const auto& entry : runtimeScenesCopy) {
        if (impl->runtimeSceneOf(entry)) impl->holdPlayScene(impl->runtimeSceneOf(entry), false);
    }
    Engine::pauseGameEvents(false);

    // The draw measures the time since the last one, which while paused is long.
    // Capping it at the fixed step makes the frame advance exactly one update.
    float frameTime = Engine::getUpdateTime();
    if (frameTime <= 0.0f) frameTime = 1.0f / 60.0f;
    impl->stepSavedMaxDeltatime = Engine::getMaxDeltatime();
    Engine::setMaxDeltatime(frameTime);

    return true;
}

void editor::Project::endStepFrame(uint32_t sceneId) {
    Engine::setMaxDeltatime(impl->stepSavedMaxDeltatime);

    std::vector<Impl::PlayRuntimeScene> runtimeScenesCopy;
    {
        std::scoped_lock lock(impl->playSessionMutex);
        if (impl->activePlaySession && impl->activePlaySession->mainSceneId == sceneId) {
            runtimeScenesCopy = impl->activePlaySession->runtimeScenes;
        }
    }
    for (const auto& entry : runtimeScenesCopy) {
        if (impl->runtimeSceneOf(entry)) impl->holdPlayScene(impl->runtimeSceneOf(entry), true);
    }
    Engine::pauseGameEvents(true);
    Engine::setGameTimeHeld(true);
}

uint32_t editor::Project::getPlaySessionSceneId() const {
    std::scoped_lock lock(impl->playSessionMutex);
    return impl->activePlaySession ? impl->activePlaySession->mainSceneId : NULL_PROJECT_SCENE;
}

Entity editor::Project::getGameCamera(uint32_t sceneId) const {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || !sceneProject->scene) {
        return NULL_ENTITY;
    }
    return sceneProject->scene->resolveDisplayCamera(impl->getSceneCamera(sceneProject));
}

Entity editor::Project::getMainCamera(uint32_t sceneId) const {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || !sceneProject->scene) {
        return NULL_ENTITY;
    }
    return impl->getSceneCamera(sceneProject);
}

bool editor::Project::isNoCameraRendering(uint32_t sceneId) const {
    const SceneProject* sceneProject = getScene(sceneId);
    if (!sceneProject || !sceneProject->scene) {
        return false;
    }
    // while it plays, the camera the game set (a script may set one); stopped, the one it starts with
    const bool running = sceneProject->playState == ScenePlayState::PLAYING || sceneProject->playState == ScenePlayState::PAUSED;
    const Entity camera = running ? sceneProject->scene->getCamera() : getGameCamera(sceneId);
    return !sceneProject->scene->drawsWorldThrough(camera);
}

void editor::Project::waitForPlaySessionToFinish() {
    // Wait for the detached finalizeStop thread to complete
    // so that all cleanup finishes before the app tears down.
    // Also pump the main-thread task queue, because finalizeStop
    // is now enqueued there and the caller (closeWindow) is on
    // the main thread — without pumping we would deadlock.
    while (true) {
        {
            std::scoped_lock lock(impl->playSessionMutex);
            if (!impl->activePlaySession) {
                return;
            }
        }
        editor::getEditorHost().processMainThreadTasks();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

bool editor::Project::isPlayedSceneReplaced(uint32_t sceneId) {
    std::scoped_lock lock(impl->playSessionMutex);
    if (!impl->activePlaySession || impl->activePlaySession->mainSceneId != sceneId) {
        return false;
    }
    for (const Impl::PlayRuntimeScene& entry : impl->activePlaySession->retiredRuntimeScenes) {
        if (!entry.ownedRuntime && entry.sourceSceneId == sceneId) {
            return true;
        }
    }
    return false;
}

editor::SceneProject* editor::Project::getReplacingMainScene(uint32_t sceneId) {
    if (!isPlayedSceneReplaced(sceneId)) {
        return nullptr;
    }
    Scene* loadedMain = SceneManager::getScenePtr(SceneManager::getCurrentSceneId());
    if (!loadedMain) {
        return nullptr;
    }
    for (SceneProject* runtime : getRunningRuntimeLayerScenes(sceneId)) {
        if (runtime->scene == loadedMain) {
            return runtime;
        }
    }
    return nullptr;
}

std::vector<Scene*> editor::Project::getRunningRuntimeLayers(uint32_t sceneId) {
    std::vector<Scene*> runningLayers;
    for (SceneProject* runtimeProject : getRunningRuntimeLayerScenes(sceneId)) {
        runningLayers.push_back(runtimeProject->scene);
    }
    return runningLayers;
}

std::vector<editor::SceneProject*> editor::Project::getRunningRuntimeLayerScenes(uint32_t sceneId) {
    std::vector<SceneProject*> runningLayers;

    std::scoped_lock lock(impl->playSessionMutex);
    if (!impl->activePlaySession || impl->activePlaySession->mainSceneId != sceneId) {
        return runningLayers;
    }
    if (!impl->activePlaySession->startupSucceeded.load(std::memory_order_acquire)) {
        return runningLayers;
    }

    for (const auto& entry : impl->activePlaySession->runtimeScenes) {
        SceneProject* runtimeProject = impl->runtimeOf(entry);
        // the played scene itself is the view's own; a copy of it (it was loaded again) is a layer
        if (!runtimeProject || !runtimeProject->scene || (!entry.ownedRuntime && entry.sourceSceneId == sceneId)) {
            continue;
        }
        if (Engine::isSceneRunning(runtimeProject->scene)) {
            runningLayers.push_back(runtimeProject);
        }
    }

    // as the game draws them (a scene added later can be below one added before: the
    // persistent scene stays above the loaded stack, the loading scene above it)
    const std::vector<Scene*> engineOrder = Engine::getSceneLayers();
    auto layerIndex = [&engineOrder](const SceneProject* layer) {
        return std::find(engineOrder.begin(), engineOrder.end(), layer->scene) - engineOrder.begin();
    };
    std::stable_sort(runningLayers.begin(), runningLayers.end(), [&layerIndex](const SceneProject* a, const SceneProject* b) {
        return layerIndex(a) < layerIndex(b);
    });

    return runningLayers;
}

uint32_t editor::Project::getPersistentPlaySceneId() const {
    std::scoped_lock lock(impl->playSessionMutex);
    if (!impl->activePlaySession) {
        return NULL_PROJECT_SCENE;
    }
    for (const auto& entry : impl->activePlaySession->runtimeScenes) {
        if (entry.persistent && entry.copy) {
            return entry.copy->id;
        }
    }
    return NULL_PROJECT_SCENE;
}

bool editor::Project::isPersistentPlayScene(uint32_t sceneId) const {
    return sceneId != NULL_PROJECT_SCENE && getPersistentPlaySceneId() == sceneId;
}

void editor::Project::refusePersistentScenes() {
    // DontDestroyOnLoad outside Play: nothing to move to (the scene would vanish from the editor)
    SceneManager::setPersistentSceneFactory([]() -> Scene* { return nullptr; }, [](Scene*) {});
}

Scene* editor::Project::Impl::createPersistentRuntimeScene() {
    std::shared_ptr<PlaySession> session;
    {
        std::scoped_lock lock(playSessionMutex);
        session = activePlaySession;
    }
    if (!session || session->cancelled.load(std::memory_order_acquire)) {
        return nullptr;
    }
    SceneProject* mainSceneProject = facade().getScene(session->mainSceneId);
    if (!mainSceneProject) {
        return nullptr;
    }

    // an empty UI scene of the session, like a Play copy: its Play id, the Hierarchy's row, MCP
    std::unique_ptr<SceneProject> runtime(new SceneProject());
    runtime->opened = false;
    runtime->isModified = false;
    runtime->isVisible = false;
    runtime->needUpdateRender = false;
    runtime->name = SceneManager::PERSISTENT_SCENE_NAME;
    runtime->sceneType = SceneType::SCENE_UI;
    runtime->id = SceneManager::PERSISTENT_SCENE_ID;
    runtime->scene = new Scene();
    runtime->defaultCamera = createDefaultCamera(runtime->sceneType, runtime->scene);

    PlayRuntimeScene entry;
    entry.sourceSceneId = SceneManager::PERSISTENT_SCENE_ID;
    entry.copy = runtime.release();
    entry.ownedRuntime = true;
    entry.persistent = true;
    entry.scriptsRan = true;
    assignPlayRuntimeId(entry.copy);
    // the camera, the game's flags (initialized, PLAYING), running systems
    setRuntimeCamera(entry);
    prepareRuntimeScene(entry);
    if (mainSceneProject->playState == ScenePlayState::PAUSED) {
        holdPlayScene(entry.copy->scene, true);
    }
    {
        std::scoped_lock lock(playSessionMutex);
        session->runtimeScenes.push_back(entry);
    }
    mainSceneProject->structureVersion++;
    return entry.copy->scene;
}

void editor::Project::Impl::onPlayObjectsMoved(Scene* from, Scene* to, const std::unordered_map<Entity, Entity>& moved) {
    SceneProject* source = findSceneProjectByScene(from);
    SceneProject* target = findSceneProjectByScene(to);

    // authored GameObjects stay listed (editable in the Inspector), the selection follows
    std::vector<Entity> listed;
    std::vector<Entity> selected;
    if (source) {
        for (Entity entity : source->entities) {
            auto it = moved.find(entity);
            if (it != moved.end()) listed.push_back(it->second);
        }
        for (Entity entity : source->selectedEntities) {
            auto it = moved.find(entity);
            if (it != moved.end()) selected.push_back(it->second);
        }
        auto gone = [&moved](Entity entity) { return moved.count(entity) != 0; };
        source->entities.erase(std::remove_if(source->entities.begin(), source->entities.end(), gone), source->entities.end());
        source->selectedEntities.erase(std::remove_if(source->selectedEntities.begin(), source->selectedEntities.end(), gone),
                                       source->selectedEntities.end());
        source->structureVersion++;
        markSelectionChanged(source);
    }
    if (target) {
        for (Entity entity : listed) {
            if (std::find(target->entities.begin(), target->entities.end(), entity) == target->entities.end()) {
                target->entities.push_back(entity);
            }
        }
        if (!selected.empty()) {
            target->selectedEntities = selected;
            if (source && selectedSceneForProperties == source->id) {
                selectedSceneForProperties = target->id;
            }
        }
        target->structureVersion++;
        markSelectionChanged(target);
    }
    // the Hierarchy of the played scene lists its running layers
    const uint32_t mainId = facade().getPlaySessionSceneId();
    if (SceneProject* mainSceneProject = facade().getScene(mainId)) {
        mainSceneProject->structureVersion++;
    }
}

void editor::Project::setInspectedAsset(const std::filesystem::path& absolutePath){
    impl->inspectedAsset = absolutePath;
}

void editor::Project::clearInspectedAsset(){
    impl->inspectedAsset.clear();
}

void editor::Project::remapInspectedAsset(const std::filesystem::path& oldPath, const std::filesystem::path& newPath){
    if (impl->inspectedAsset.empty()) {
        return;
    }
    const std::filesystem::path relative = impl->inspectedAsset.lexically_normal().lexically_relative(oldPath.lexically_normal());
    if (relative.empty() || *relative.begin() == "..") {
        return;
    }
    impl->inspectedAsset = relative == "." ? newPath.lexically_normal() : (newPath / relative).lexically_normal();
}

void editor::Project::cleanupInspectedAsset(const std::filesystem::path& deletedPath){
    if (impl->inspectedAsset.empty()) {
        return;
    }
    const std::filesystem::path relative = impl->inspectedAsset.lexically_normal().lexically_relative(deletedPath.lexically_normal());
    if (!relative.empty() && *relative.begin() != "..") {
        impl->inspectedAsset.clear();
    }
}

const std::filesystem::path& editor::Project::getInspectedAsset() const{
    return impl->inspectedAsset;
}
