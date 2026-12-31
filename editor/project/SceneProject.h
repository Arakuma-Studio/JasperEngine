// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// An open scene of the project, and a prefab stage (a scene of its own).

#pragma once

#include "Configs.h"
#include "GeneratorTypes.h"
#include "LoadReport.h"
#include "Scene.h"
#include "SceneBackup.h"
#include "asset/ReadStamp.h"
#include "render/SceneDisplaySettings.h"
#include "sceneview/SceneViewState.h"
#include "shader/ShaderBuildTypes.h"
#include "util/ModifiedFlag.h"
#include "util/PrefabInstance.h"

#include "yaml-cpp/yaml.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace jasperengine {
    struct VoxelAsset;
}

namespace jasperengine::editor{

    class SceneRender;
    class PrefabContextOverlay;  // editor/PrefabStage.h

    enum class SceneType{
        SCENE_3D,
        SCENE_2D,
        SCENE_UI
    };

    enum class ScenePlayState {
        STOPPED,
        SAVING,
        LOADING,
        PLAYING,
        PAUSED,
        CANCELLING
    };

    struct ChildSceneRef {
        uint32_t id = NULL_PROJECT_SCENE;
        bool startActive = true;
    };

    // Local ids the GameObjects of prefab instances had, by instance root then registry
    // entity: an instance made again (a Missing Prefab relinked) takes them back where free
    using PrefabMemberIds = std::unordered_map<Entity, std::unordered_map<Entity, Entity>>;

    // Unity's Missing Prefab: a prefab instance root whose asset cannot be found (deleted,
    // or a GUID no file has). The root stays with its own components; everything the scene
    // stored for the instance is kept as written and saved again unchanged, and the
    // instance is rebuilt from it when the asset comes back. See editor/project/PREFABS.md.
    struct MissingPrefabInstance {
        std::string guid;      // of the PrefabComponent when it went missing
        std::string path;      // last known path
        // The instance's keys, relative to this root: `prefabInstance` (or the keys written
        // before it: prefabOverrides, prefabLocalEntities, prefabRemovedGameObjects) and any
        // other key a scene file holds next to a prefab root, everything but the root's own
        // GameObject keys (type, entity, name, active, tag, layer, components, children)
        YAML::Node data;
        PrefabMemberIds memberIds;  // the ids its GameObjects had, when it went missing in this session
        Entity mainCamera = NULL_ENTITY;  // the scene's main camera, when it was one of them
    };

    // What a scene's prefab instances are (ProjectPrefabs::capturePlayPrefabState): Play mode puts
    // it back at Stop with the scene's snapshot
    struct PlayPrefabState {
        bool valid = false;
        std::map<std::filesystem::path, std::vector<PrefabInstance>> instances;
        std::map<Entity, MissingPrefabInstance> missingPrefabs;
    };

    struct SceneProject{
        uint32_t id = NULL_PROJECT_SCENE;
        std::string name = "Unknown";
        Scene* scene = nullptr;
        SceneType sceneType;
        std::vector<Entity> entities;
        Entity mainCamera = NULL_ENTITY;
        Entity defaultCamera = NULL_ENTITY;
        SceneRender* sceneRender = nullptr;
        std::vector<Entity> selectedEntities;
        fs::path filepath;
        bool needUpdateRender = true;
        // when the editor last moved its clock while stopped (Always Refresh, updateSceneRender)
        std::chrono::steady_clock::time_point editClockLast;
        bool editClockValid = false;
        // Extra frames to keep drawing after a change so late async uploads still show.
        int renderSettleFrames = 0;
        // Bumped on structural changes so the Hierarchy window can cache its tree.
        uint64_t structureVersion = 0;
        ModifiedFlag isModified;
        // CommandHistory::stampSave of its last write (Project::markSceneSaved), 0 = none since it
        // loaded: a capture that restores isModified compares it with the one it saw
        uint64_t savedAt = 0;
        // Voxel Volumes recovery brought back (T6 R77): dirty, and in nothing else yet
        std::vector<std::shared_ptr<VoxelAsset>> restoredVoxelAssets;
        // True while the id has never reached disk, so a scene replacing this one
        // can take it over instead of drawing a new one
        bool transientId = false;
        bool isVisible = false;
        bool opened = true;
        // project.yaml lists it: the build's scenes (Build Settings). A file opened without being
        // listed (S98 REQ-28) is false: open in a tab (the workspace remembers it), in no build,
        // and closing it takes it out of the editor. A child scene of a listed one is listed.
        bool inBuild = true;
        bool expandedInline = false;
        // a Play copy a game load put in place of the played scene: the editor camera's mirror in
        // it, which the Scene view draws it through (render/ViewCameraMirror.h)
        Entity sceneViewMirror = NULL_ENTITY;
        SceneDisplaySettings displaySettings;
        ScenePlayState playState = ScenePlayState::STOPPED;
        YAML::Node playStateSnapshot;
        std::set<Entity> playStateEntities;
        // isModified when the snapshot was taken: Stop puts both back
        bool playStateModified = false;
        // The prefab instances' bookkeeping when the snapshot was taken (capturePlayPrefabState)
        PlayPrefabState playPrefabState;
        // the maxValues block of a scene saved by an editor that sized fixed arrays (capacities) and
        // collider caps: nothing reads it, written back as it was so re-saving changes no line; a
        // scene saved since has none (null)
        YAML::Node legacyMaxValues;
        std::set<ShaderKey> shaderKeys;
        // the scene's shadow Quality when an export last had it loaded, as shaderKeys are
        // (ProjectShaders::buildAsksForHighShadows)
        ShadowQuality shadowQuality = ShadowQuality::AUTO;
        // the tiers its Terrains' own Quality asks for (ProjectCook::getTerrainTiersOf), as its file or
        // an export last had them: the build ships them with the scene closed too
        uint32_t terrainTiers = 0;
        std::vector<ChildSceneRef> childScenes;
        // Scene Settings > String Tables (content-bundles R48): the .stringtable assets the scene's
        // texts come from, project-relative; a bundle carries its scenes' tables and no others
        std::vector<AssetRef> stringTables;
        std::vector<SceneScriptSource> cppScripts;
        // While the scene is closed: the write time and size of the file cppScripts were read
        // from (ProjectScripts::collectClosedSceneCppScripts), so an unchanged file is not read again.
        // Forgotten when the scene closes: what it had in memory is not its file's.
        bool cppScriptsRead = false;
        fs::file_time_type cppScriptsReadStamp{};
        std::uintmax_t cppScriptsReadSize = 0;
        std::vector<PrefabSceneInfo> prefabs;
        // FBX model path -> the import its saved model parts were built from
        std::map<std::string, std::string> imports;
        YAML::Node editorCameraState;
        // this user's Scene view of it: camera settings, layout, bookmarks, measures, filters
        // (S26, workspace.yaml)
        SceneViewState viewState;
        // Missing Prefab instances by root entity (ProjectPrefabs::getMissingPrefab validates them)
        std::map<Entity, MissingPrefabInstance> missingPrefabs;
        // Set while decoding when a prefab reference resolved to another path by its GUID:
        // the loaded scene is then marked modified
        bool prefabRefsChanged = false;
        // While the scene file is decoded: every entity id it holds (GameObjects, prefab
        // member ids, added GameObjects). A prefab member without a saved id never takes one
        // of these, which a GameObject further down the file needs.
        std::unordered_set<Entity> reservedEntityIds;
        // Every id kept, since the scene opened, for a GameObject its prefab did not have
        // (PrefabInstance::unused): the scene's references can name them, so no other GameObject gets one
        std::unordered_set<Entity> keptEntityIds;
        // A scene of ProjectPrefabs::instantiatePrefabPreview (a thumbnail): its Missing Prefabs are
        // not reported
        bool prefabPreview = false;
        // What its file's load could not read (docs/data-safety.md): with dropped issues
        // outstanding, saves to its own file are gated and autosave is off
        LoadReport loadReport;
        // SHA-1 of the file's bytes as last loaded or saved by this session (a crash backup
        // applies to exactly these bytes)
        std::string diskSha1;
        // the file as it was then, or when a save last found those bytes in it
        assetio::ReadStamp diskStamp;
    };

    // Unity's prefab stage (Prefab Mode): a prefab asset opened for editing in a scene of its
    // own. Its GameObjects are the asset's (their ids are the asset's file ids), so every
    // edit made in it is an edit of the asset; the instances nested in it are instances, and
    // what they override is the asset's override of them. Stages stack (a nested prefab
    // opened from inside one goes on top, Unity's breadcrumbs); the top one is shown. See
    // editor/PrefabStage.cpp and editor/project/PREFABS.md, section 16.
    struct PrefabStage {
        SceneProject sceneProject;                     // the stage's scene (never in Project::scenes)
        std::filesystem::path assetPath;               // project-relative .prefab
        std::string guid;
        Entity root = NULL_ENTITY;                     // the prefab's root GameObject
        uint32_t returnSceneId = NULL_PROJECT_SCENE;   // the scene Prefab Mode was entered from
        // In Context: the instance it was opened from, drawn behind the stage
        uint32_t contextSceneId = NULL_PROJECT_SCENE;
        Entity contextRoot = NULL_ENTITY;
        Entity contextCamera = NULL_ENTITY;            // a system camera in the context scene
        bool contextHidden = false;                    // the instance is hidden while drawn
        bool contextWasActive = true;
        std::shared_ptr<PrefabContextOverlay> overlay; // the Gray context's veil
        std::vector<Entity> environment;               // system entities: light, sky (never saved)
        bool frameOnOpen = true;                       // the Scene view frames the root once sized
        int frameDelay = 3;                            // ... and drawn (bounds and camera settled)
        bool changePending = false;                    // a change Auto Save has not written yet
        bool autoSaveFailed = false;                   // retried after the next change only
        std::chrono::steady_clock::time_point lastChange{};
        std::chrono::steady_clock::time_point lastSyncCheck{};
        std::string syncedAsset;                       // the asset as the stage last read or wrote it
        bool outsideChangeWarned = false;

        bool inContext() const { return contextSceneId != NULL_PROJECT_SCENE; }
    };

}
