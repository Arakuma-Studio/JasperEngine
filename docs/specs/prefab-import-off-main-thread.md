# Prefab import off the main thread

Status: slicing (12.1, WPS) implemented in #1445, with a 10 ms budget; how it differs from this
design is in section 14. The job (WP1 to WP5) is not approved and not implemented. WP0 (measurement)
is in section 13. Follow-up of #1371 (#1393, #1395); known limits: #1443, #1446. The cheaper import
of 12.4 is implemented in another form (section 15). Line
numbers are of `dbf87e6639` (main when this was written); "inferred" marks what was read in the
code and not run.

## 1. Goal

After Play, the editor cooks every closed scene the project's build lacks, about one a frame. #1395
moved each scene's file read, parse and migration to a Background job. The decode stays on the
main thread because it builds every prefab instance through `ProjectPrefabs::importPrefab`, which reads
and writes the project's prefab registry. On a prefab-heavy project that import is 343 of 407 ms
per scene (#1395's measure: 28 nested prefabs, 30 instances per scene). This spec moves the decode,
prefab instances included, to a job that works on a snapshot of the prefabs and a registry of
its own. The main thread keeps the snapshot, the staleness check, the cook and the publish: about
3.6 ms a scene on WP0's machine (section 11). Section 12 weighs it against slicing the decode on
the main thread, which WP0 recommends first (12.5).

## 2. Scope

In scope:
- The cook pass's decode and cook of a closed scene (`Project::cookMissingScene`, `stepCookPass`).
- The cook pass's prefab bakes (`bakePrefabForExport` from `stepCookPass`), on the same context.
- A prefab context through which `importPrefab` and its helpers reach the registry.

Out of scope:
- Loading a scene into the editor, Prefab Mode, undo: they keep the project's registry.
- Play's runtime copies: `preparePlayStartup` stays one main-thread task (7303b5d7a5).
- The export's cook (`SceneCooker::cookProject`) and the script build's synchronous cook
  (`writeMissingCookedScenes`, from `prepareScriptBuild`). The latter stays the reference of the
  byte-identity test (AC1), so it keeps the editor's path on purpose.
- Play startup's shader-key read (`readClosedSceneShaderKeys`): a later user of the same core
  (WP7), not needed for the bar.
- `configureGenerator`'s frame (39.5 ms in #1395's measure): under the bar, a separate cause.

## 3. Current state

### 3.1 The call chain

- `stepCookPass` (`editor/Project.cpp:9806`) waits for the job's read (#1395), then calls
  `cookMissingScene` (`:9702`).
- `cookMissingScene` → `createRuntimeCloneFromNode` (`:5008`): `Stream::decodeSceneProject`
  (`:5020`), `createDefaultCamera` (`:5023`), `Stream::decodeSceneProjectEntities` (`:5024`),
  `resolveRegistryClipRefs` (`:5028`), `pauseEngineScene` (`:5029`).
- Then, back in `cookMissingScene`: `applyFirstDrawSettings` (`:9715`), `resolveSceneAssetRefs`
  (`:9716`), `SceneCooker::cookScene` (`:9717`), `FileUtils::writeIfChanged` (`:9720`),
  `deleteSceneProject` (`:9726`), `cleanupPrefabsForScene` (`:9729`).
- `decodeSceneProjectEntities` (`editor/Stream.cpp:5569`) → `decodeEntity` → `decodePrefabInstance`
  (`editor/StreamPrefab.cpp:638`, called at `Stream.cpp:6729`) → `ProjectPrefabs::importPrefab`
  (`editor/project/ProjectPrefabImport.cpp:946`, called at `StreamPrefab.cpp:653`).
- `importPrefab` recurses for each nested root (`:1337`) and, through `decodeSceneAddedGameObjects`
  (`:676`, `decodeEntity` at `:725`), for each prefab instance among a scene's added GameObjects.
- The probe has the closed scene's id (`:5022`) and is never in `Project::scenes`.

### 3.2 What the decode of a closed scene's prefab instances reads and writes

R = reads, W = writes. "Probe" means state of the probe `SceneProject` or its `Scene`, which
nothing else sees: it is private already.

Project prefab registry (shared with open scenes, the Inspector, Prefab Mode and MCP):

| State | R/W | Where | Note |
|---|---|---|---|
| `Project::prefabAssets` (`Project.h:1536`) | R | `getPrefab` (`ProjectPrefabOverrides.cpp:26`), `findInstanceAt` (`ProjectPrefabVariant.cpp:41`), `getNestedInstanceLevels` (`:85`, `:111`), `getMissingPrefab` (`ProjectPrefabMissing.cpp:42`) | every lookup of a prefab by path |
| `prefabAssets` | R (iterate) | standalone nested root (`ProjectPrefabImport.cpp:1121`), `findPrefabHolder` (`ProjectPrefabVariant.cpp:143`), `updateScenePrefabs` (`ProjectPrefabImport.cpp:47`) | whole-map walks |
| `prefabAssets` | W (insert) | `loadPrefabAsset` (`ProjectPrefabImport.cpp:885`-`903`), from `importPrefab` (`:1029`), `getPrefabVariantChain` (`ProjectPrefabVariant.cpp:210`), `nestedAssetLayer` (`ProjectPrefabImport.cpp:926`) | a prefab no open scene uses is loaded |
| `prefabAssets` | W (erase) | `cleanupPrefabsForScene` (`ProjectPrefabPaths.cpp:987`-`995`), after each scene (`Project.cpp:9729`) | erases an entry left with no instance: the next scene loads it again (inferred) |
| `Prefab::nextInstanceId` (`Prefab.h:234`) | W | `ProjectPrefabImport.cpp:1067` | per-session counter on the shared asset; the probe's ids are never read after the cleanup |
| `Prefab::instances[sceneId]` (`Prefab.h:178`) | W | `ProjectPrefabImport.cpp:1429`; erased by `cleanupPrefabsForScene` | keyed by the closed scene's id |
| `Prefab::instances` | R | `findInstanceAt`, `findPrefabHolder`, `getInstanceById` (`:1541`), `decodePrefabInstance` (`StreamPrefab.cpp:660`), standalone root (`:1122`) | the probe's own instances, found through the shared asset |
| `Prefab::nestedInstances` (`Prefab.h:189`) | W | `nestedAssetLayer` (`ProjectPrefabImport.cpp:906`-`944`): inserts a default entry; a legacy entry is upgraded in place and sets `needsUpgrade` (`:942`) | a write to the asset itself |
| `Prefab` asset data: `registry`, `registryEntities`, `root`, `stripped`, `addedObjects`, `isVariant`/`getBaseComponent` | R | `importPrefab` `:1057`-`:1059`, `:1136`-`:1290`, `:1377`, `addStrippedToMap` (`:472`, called at `:1386`) | the import copies the asset registry by `Stream::encodeEntity` → `decodeEntity` (`:1136`, `:1255`, `:1290`, `:1377`) |
| Thread-local import state: `nextImportDeferred`, `nextImportPath`, `nextImportLevel`, `nextImportRootKept` (`ProjectPrefabImport.cpp:245`-`258`), `loadingPaths` (`:964`) | R/W | `importPrefab` | already `thread_local`, not Project members as #1397's text says: safe on a job as they are |

Files, caches and the asset database:

| State | R/W | Where | Note |
|---|---|---|---|
| `Project::prefabFileCache` (`Project.h:1547`) | R/W | `loadPrefabFile` (`ProjectPrefabPaths.cpp:955`-`983`), from `readPrefabFile` (`ProjectPrefabImport.cpp:765`) | a parsed node per file stamp; also erased by file changes (`ProjectPrefabPaths.cpp:327`-`344`) |
| `.prefab` files | R | `readPrefabFile` (`ProjectPrefabImport.cpp:757`) through `DocumentFiles::read` | parse and migrate |
| `.material` files | R | `applyLinkedMaterialFiles` (`ProjectPrefabImport.cpp:817`-`881`), from `readPrefabFile` (`:786`) | read on each prefab load, not cached |
| Script files, `ScriptPropertyCache` | R | `updateRegistryScriptProperties` (`Project.cpp:11791`) → `refreshScriptEntries` (`:11809`), from `readPrefabFile` (`ProjectPrefabImport.cpp:781`) | C++ headers parsed, Lua script properties loaded (thread-safety to verify, section 9) |
| `AssetDatabase` lookups (`getGuid`, `getPath`, `getInfo`, `resolve`) | R | `resolvePrefabPath` (`ProjectPrefabPaths.cpp:62`), `resolvePrefabReference` (`:99`), `getPrefabGuid` (`:47`), `resolveRegistryPrefabRefs` (`:120`, asset and clip refs of a loaded prefab), `findScriptPrefabReferences` (`ProjectPrefabRuntime.cpp:48`) | the database takes a `recursive_mutex` (`AssetDatabase.h:325`) and counts its changes (`getVersion`, `:223`) |
| `AssetDatabase::importAssets`, `Project::pendingAssetChanges` | W | `resolvePrefabPath` (`ProjectPrefabPaths.cpp:77`-`78`, `:93`-`94`) | only for a prefab file made outside the editor since the last refresh |
| `AssetDatabase::removeAssets`, `pendingAssetChanges` | W | `forgetGonePrefabFile` (`ProjectPrefabPaths.cpp:231`, `:243`-`244`), from `loadPrefabAsset` (`ProjectPrefabImport.cpp:895`) | a prefab file gone while the database lists it |
| `Project::doubledAssetPathsCorrected` (`Project.h:1589`), `assetRefConflictsLogged` (`:1586`) | W | `resolveRegistryAssetRefs` (`ProjectAssets.cpp:125`, `:147`), from `resolveRegistryPrefabRefs` (`ProjectPrefabPaths.cpp:131`) on each prefab load | a counter and a said-once set, unlocked |
| `ScopedLoadReport` (`LoadReport.cpp:18`-`19`) | R/W | `readPrefabFile` (`ProjectPrefabImport.cpp:763`) | `thread_local` |
| `WorldTransformScope` (`util/WorldTransforms.h:51`) | R/W | `importPrefab` (`:950`) | `thread_local` |
| `Out::` and the Logger | W | missing prefab (`ProjectPrefabMissing.cpp:90`), cycles (`ProjectPrefabImport.cpp:1019`, `:1041`), dropped overrides (`:302`, `:1475`, `:1522`), load reports (`logLoadReport`, `:775`) | #1395's test shows a log line from a job reaching the sinks |

Editor state read through the project:

| State | R/W | Where | Note |
|---|---|---|---|
| `Project::prefabStages` (`Project.h:1384`) | R | `isPrefabStage` (`PrefabStage.cpp:194`), from `importPrefab` (`ProjectPrefabImport.cpp:1011`) | always false for a probe |
| `Project::scenes` | R | `getMissingPrefab` → `getScene(sceneId)` (`ProjectPrefabMissing.cpp:24`), from `updateScenePrefabs` (`ProjectPrefabImport.cpp:59`) | finds the closed scene, not the probe, so it answers "none" (inferred) |

Probe state (private already):

| State | R/W | Where |
|---|---|---|
| `SceneProject::missingPrefabs` | W | `setMissingPrefab` (`ProjectPrefabMissing.cpp:55`), from `decodePrefabInstance` (`StreamPrefab.cpp:663`) and `importPrefab`'s `missingPrefab` (`ProjectPrefabImport.cpp:984`); cleared at `Stream.cpp:5572` |
| `SceneProject::prefabs` | W | `updateScenePrefabs` (`ProjectPrefabImport.cpp:40`-`77`) after each import (`:1433`, `:1561`); the cook never reads the probe's list (inferred) |
| `prefabRefsChanged`, `isModified`, `structureVersion` | W | `ProjectPrefabImport.cpp:999`, `:1563`; `ProjectPrefabMissing.cpp:94` |
| `reservedEntityIds` | R | `importPrefab`'s `localId` (`:1237`); filled and cleared by `decodeSceneProjectEntities` (`Stream.cpp:5598`, `:5607`, `:5610`) |
| The probe `Scene`'s entities and components | R/W | the whole import; the scene's `PrefabComponent` path and GUID are rewritten by `resolvePrefabReference` (`ProjectPrefabPaths.cpp:109`, `:112`) |

The rest of the decode (the scene's own GameObjects, `createDefaultCamera`, the clip refs) and of
the cook (`applyFirstDrawSettings`, `resolveSceneAssetRefs`, `cookScene`) is in 3.3.

### 3.3 The rest of the decode and the cook

The cook's steps after the decode, and the probe's end:

| Step | Reads or writes beyond the probe | Verdict |
|---|---|---|
| `createDefaultCamera` (`Project.cpp:1973`) | nothing | job |
| `resolveRegistryClipRefs(scene, false)` (`ProjectPrefabPaths.cpp:548`) | the database (locked reads), the project's roots; with `false` it imports nothing | job, with the roots in the snapshot |
| `pauseEngineScene` (`Project.cpp:7833`) | the probe's systems | job |
| `applyFirstDrawSettings` (`Project.cpp:9579`) | `applyTerrainMapSettings` → `Texture::setWrapU/V` → `TexturePool::remove`, which may destroy a GPU texture (`sg_destroy`) outside an async scope (`TexturePool.cpp:301`, `SokolTexture.cpp:1103`) | main, or the job inside `Engine::startAsyncThread` |
| `resolveSceneAssetRefs(probe, false)` (`ProjectAssets.cpp:176`) | writes `doubledAssetPathsCorrected`, `assetRefConflictsLogged` and `materialFileLinks` (`:207`-`215`, keyed by the scene id, which is the closed scene's) | main |
| `getSceneCamera`, `collectResourcesInRegistry`, `SceneCooker::cookScene` (`SceneCooker.cpp:236`) | the probe; mutex-guarded pools | job |
| `deleteSceneProject` (`Project.cpp:7460`) → `Scene::~Scene` (`engine/core/Scene.cpp:188`) | `EditorHost::sceneDeleting` (UI state, by the real scene id), and in `~Scene` unlocked globals: `SceneManager::forgetScenePtr`, `ObjectManager::forgetScene`, `ScriptRuntime::forgetScene`, `RuntimeDecals::forgetScene`, `AudioSystem::stopSceneSounds`, `RenderSystem::destroy` | main |
| `cleanupPrefabsForScene` (`ProjectPrefabPaths.cpp:987`) | the project's registry | not needed on the job's path (no instance is in it) |

(The decode's own reads beyond prefabs, `Stream::decodeSceneProject` and the component decoders,
are in 3.4.)

### 3.4 The decode's own reads beyond prefabs

`Stream::decodeSceneProject` (`Stream.cpp:5433`) makes the probe's `Scene` (`new Scene`, `:5439`):
it registers in `LiveSceneRegistry` and `EntityRegistry`'s live list, both locked, and is in no
engine scene list; nothing reaches sokol. Most of the decode writes the probe, and the pools it
reaches (`TexturePool`, `TextureDataPool`, `SpriteSheetPool`, `TilesetPool`, `ShaderPool`'s names,
reflect caches) take their own locks. What is not safe off the main thread as it is:

| State | R/W | Where | Why it matters |
|---|---|---|---|
| `ScriptRuntime`'s `runtimeStartedScenes()` (`engine/core/script/ScriptRuntime.cpp:53`) | R | each `setEntityActive` → `isActivationObserved` (`engine/core/registry/EntityRegistry.cpp:884`, `:1166`; `engine/core/Scene.cpp:223`) → `isStarted` (`ScriptRuntime.cpp:74`) | an unlocked vector that Play's start and stop write (`:476`, `:623`, `:727`): undefined behaviour |
| `CullingSystem`'s `activeCulling()` (`engine/core/subsystem/CullingSystem.cpp:62`) | W | `onComponentAdded` → `refreshActive` (`:254`-`266`) when the scene holds a Simulation Culling component | an unlocked global vector the frames read (`:68`) |
| `Stream::makeEmbeddedTextureId`'s counter (`editor/Stream.cpp:322`-`325`) | W | an embedded texture decoded | a plain static; whether its value reaches the cooked bytes is to check (6.10) |
| `TexturePool::remove` → `sg_destroy_image` (`engine/core/pool/TexturePool.cpp:301`, `engine/renders/sokol/SokolTexture.cpp:1103`-`1117`) | W (GPU) | texture setters that release a pooled render (sampler, alpha border, SVG scale, the default sky, terrain wrap) | direct outside an async-thread scope; queued inside `Engine::AsyncThreadScope` (`engine/core/Engine.h:612`) |
| `SortingLayers::table()` (`engine/core/registry/SortingLayers.cpp:17`), `worldCapacity3D()` (`PhysicsSystem.cpp:315`), `Engine::defaultTextureFilter` | R | the sorting-layer report (`Stream.cpp:5639`), the scene's physics world, `Texture`'s constructor | plain statics the main thread may write (project settings) |
| The scene document | W | `decodePrefabInstance` → `restoreWrittenStyle` → `SetStyle` (`StreamPrefab.cpp:618`) | the decode writes the parsed document: the job must own it alone |
| `System::instance().getAssetPath()` → the project's assets path | R | `decodeTexture` (`Stream.cpp:1566`) | constant while a pass runs |
| `Scene::~Scene` | W | on an exception inside the job too | must run on the main thread (3.3) |

`decodeSceneProjectEntities` and `decodeEntity` use their `project` argument only to pass it on
and in `decodePrefabInstance` (`StreamPrefab.cpp:653`, `:660`-`663`). No `ScopedLoadReport` is
installed on the cook path, so the load issues recorded there are dropped as today.

### 3.5 Three findings beside the move

- **A closed scene's prefabs are loaded again for every scene, unless a Play came first**
  (measured, section 13). `cleanupPrefabsForScene` erases each asset that no scene instances and
  that is not standalone. In a pass with no Play before it, every closed scene loads all 28 of
  WP0's prefabs again: 13.4 ms of a 166.6 ms decode. After a Play, they are not loaded again, for
  the reason in the next item.
- **Play's start leaves stale prefab instances under every closed scene's id** (verified by
  WP0's log, the cause read in the code). `preparePlayStartup` calls
  `collectClosedSceneCppScripts` (`Project.cpp:12260`) for each closed scene whose file changed.
  That decodes the scene into a probe with the scene's real id (`:12114`) and deletes the probe
  (`:12121`), but never calls `cleanupPrefabsForScene`. Every prefab the scene uses therefore keeps
  `instances[<closed scene id>]` records whose local entities belong to a deleted `Scene`, until
  that id is cleaned up (the cook pass's own cleanup of that scene, for one). WP0's log after the
  first scene of the pass: all 28 prefabs, standalone 0, each with instance lists under the ids of
  the 11 other closed scenes. That is what kept them loaded. Out of scope here; reported for an
  issue. What a stale record does if the scene is opened before the pass cleans it is not
  checked.
- **A scene save already imports prefabs off the main thread** (inferred). `saveSceneToPathAsync`
  (`Project.cpp:10053`) runs `writeSceneToPath` on the io-write worker; it calls `writeCookedScene`
  (`:9564`) → `withAuthoredScene` (`:9620`) → `createRuntimeCloneFromNode` → `importPrefab` on the
  project's registry, then `cleanupPrefabsForScene` and `writeCookedPrefabs` (`cookedPrefabWrites++`,
  `:9651`). The cook pass does not step meanwhile (a saving scene counts in `isAnyScenePlaying`),
  but the frames go on, and the Inspector, Prefab Mode and MCP read that registry. Out of scope
  here; the context of 6.1 is what would let that cook use a registry of its own.
- **`updateScenePrefabs` runs after every import** (`:1433`, `:1561`), each time walking
  `prefabAssets` and every script of the scene (`addScriptPrefabReferences`). Its result, the
  probe's `prefabs`, is dropped with the probe (inferred).

## 4. Reference

None outside JasperEngine. In our code:
- `ProjectPrefabs::withUnsavedPrefabStages` (`PrefabStage.cpp:881`) lists what a `Prefab`'s asset data is
  (registry, its entities, root, nested data, stripped and added objects, `needsUpgrade`) and swaps
  it for a build.
- `ProjectPrefabs::encodePrefabNode` (`ProjectPrefabPaths.cpp:849`) and its use to capture an asset for
  undo (`ProjectPrefabOverrideModel.cpp:1479`).
- `bakePrefabForExport` (`ProjectPrefabImport.cpp:2104`) and `instantiatePrefabPreview`
  (`ProjectPrefabReplace.cpp:1018`) already import into a scratch scene id and drop its instances.
- `Scene::init` (`engine/core/Scene.cpp:101`) registers a new scene under locks, so a job can
  make one. `Scene::~Scene`'s comments expect a loading thread, but what it calls walks unlocked
  globals (3.3): it stays on the main thread.

## 5. Requirements

Functional:
- R1. The cook pass decodes a closed scene, prefab instances included, and cooks it on a job.
- R2. The job reads a snapshot of the prefabs it needs, taken on the main thread, and nothing of
  the project's prefab registry.
- R3. The job writes nothing of the project's prefab registry, its caches or the asset database.
  Its instances are in a registry of its own, dropped with the job's result.
- R4. A cooked-scene invalidation (a prefab saved, a prefab cook) or an asset database change
  between the snapshot and the publish makes the job's result stale: it is not written, and the
  scene is decoded again from a new snapshot.
- R5. A scene the job cannot decode from its snapshot is decoded on the main thread as today.
- R6. The cooked bytes equal those of the main-thread decode, for every scene of the test projects
  and of AC1's project.

Performance:
- R7. After Stop, every main-thread frame of the cook pass of a prefab-heavy project stays under
  50 ms. The baseline is about 400 ms a scene on the project of section 1.
- R8. The job decodes each prefab asset once per pass, not once per scene. (Kept for the job
  only: in WP0's flow the main thread loads none during the pass, section 13.)

Data and compatibility:
- R9. No format change. Old projects (legacy instance data, legacy prefab files) cook as today.

## 6. Design

### 6.1 The prefab context (the seam)

`importPrefab` and the helpers it calls reach the registry through a `PrefabContext` instead of
`this`. A context is three things:

- **Assets:** the `std::map<std::filesystem::path, Prefab>` the import reads, inserts into and
  writes instances to. The editor's context is `Project::prefabAssets`; a job's is its own map.
- **A resolver:** path and GUID resolution (`resolvePrefabPath`, `getPrefabGuid`), prefab loading
  (`loadPrefabAsset`'s miss), and the questions about the editor (`isPrefabStage`,
  `canInstantiatePrefabIn`). The editor's resolver is the project's code as it is today. A job's
  answers from its snapshot and the database's locked reads, and throws `NeedsMainThread` where
  the editor's would write (`importAssets`, `removeAssets`).
- **Flags:** `listScenePrefabs` (the editor's: true; a cook job's: false, section 3.5).

The functions that take the context are the ones the inventory names: `importPrefab`,
`loadPrefabAsset`, `readPrefabFile`, `nestedAssetLayer`, `getPrefab`, `findInstanceAt`,
`findInstanceRootedAt`, `getInstanceLevels`, `getNestedInstanceLevels`, `findPrefabHolder`,
`getPrefabVariantChain`, `getVariantBasePath`, `resolvePrefabReference`, `applyHolderData`,
`applySceneData`, `decodeSceneAddedGameObjects`, `resolveStrippedObject`, `getPrefabReferenceMap`,
`updateScenePrefabs`, `setMissingPrefab`. Each keeps its current signature as the editor's entry
point, which passes the project's context, so the editor's other callers (about 60) do not change.
`Stream::decodeSceneProjectEntities`, `decodeEntity` and `decodePrefabInstance` take the context
where they take `Project*` today for prefabs. Decision: a struct of references and a small virtual
resolver, not a template, so `ProjectPrefabImport.cpp` keeps one compiled body.

### 6.2 The snapshot

Taken on the main thread when the pass queues a scene's decode, from the closed scene's
`prefabs` list (`SceneProject::prefabs`, read from the file at `Stream.cpp:5491`: every prefab
with an instance in the scene, nested ones and Missing ones included, and its scripts' prefab
references).

For each listed prefab:
- **Loaded in the project** (`prefabAssets` has its registry): a copy of its asset data. The
  registry is copied as the import itself reads it: each top-level GameObject through
  `Stream::encodeEntity` (no document scope, so computed values stay), as text (`YAML::Dump`), with
  the side tables (`registryEntities`, `root`, `stripped`, `addedObjects`, `nestedInstances` with
  its YAML values cloned, `needsUpgrade`, `followMaterialFiles`, the registry's last entity). The
  job decodes it into a registry with the same entity ids. Text, so no `YAML::Node` is shared
  between threads.
- **Not loaded:** a marker. The job reads the file itself through the context's
  `readPrefabFile`, as the main thread would have (`loadPrefabAsset`), with a file cache of its own.
- **A prefab the list does not name** (one nested in a prefab since the scene was saved): the
  job asks the snapshot; when the project has it loaded, the job stops with `NeedsSnapshot(path)`,
  and the main thread adds it and queues the scene again. When the project does not have it
  loaded, the job reads its file.

Each copy is made once per pass and per prefab version (6.5) and shared, read-only, by the jobs
of the pass (`std::shared_ptr<const PrefabCopy>`). The copies are made one a step on the main
thread, within the frame's budget, as #1395's bakes are.

The snapshot also holds the project's roots (`projectPath`, `assetsDir`, `luaDir`), the
`AssetDatabase::getVersion()` and the `cookInvalidations` (6.5) it was taken at, and the job
returns the stamps (time, size) of the prefab files it read.

### 6.3 The job

One Background job per scene (`cook-decode-scene`), after the scene's read (#1395's
`cook-read-scene`) and on its result. It runs:

1. `decodeSceneProject` and `decodeSceneProjectEntities` into a probe, with the job's context.
2. `createDefaultCamera`, `resolveRegistryClipRefs` (roots from the snapshot), `pauseEngineScene`.

It runs inside `Engine::AsyncThreadScope`, so a texture it releases is destroyed by the render
queue (3.4). It owns the scene's parsed document: the read's result moves into it, and the main
thread keeps no handle to it (the decode writes the document's styles, 3.4). On an exception it
still hands the probe back: a `Scene` is deleted on the main thread only.

Its result is the probe, the snapshot's versions and stamps, and what the job's resolver collected
for the project (the two counters of 3.2's `resolveRegistryAssetRefs` row).
The job's assets (decoded copies, prefabs it read) belong to the pass and go to the next scene's
job (R8); only one job of a pass runs at a time, so they need no lock. Its instances are dropped
after each scene, as `cleanupPrefabsForScene` does in the editor's registry.

`applyFirstDrawSettings`, `resolveSceneAssetRefs` and `cookScene` stay on the main thread in WP4:
the first two touch state the main thread owns (3.3). WP6 may move them with a resolver for those
three members. The probe's deletion stays on the main thread for good:
`Scene::~Scene` walks unlocked engine globals (3.3).

### 6.4 The publish (main thread)

On the job's result, in `stepCookPass`:
1. The scene is still in the project, closed, at the same file, and not cooked meanwhile
   (`hasCookedScene`), as `readNextCookScene` checks for the read.
2. The snapshot is current (6.5). If not: the probe is deleted, and the scene goes back to the
   head of the queue with a new snapshot.
3. `applyFirstDrawSettings`, `resolveSceneAssetRefs`, `cookScene`, as `cookMissingScene` does
   today, then the job resolver's counters folded into the project's.
4. `FileUtils::writeIfChanged` of the cooked file, inside `safewrite::EditorInternal`.
5. `deleteSceneProject` of the probe.
6. `cookedAny`, the pass's progress.

A result that says `NeedsMainThread` or `NeedsSnapshot` is handled the same way: the first runs
`cookMissingScene` as today, the second adds the prefab and queues again.

### 6.5 Edits and saves while a job runs

Two questions, answered apart.

**May the result be written?** A main-thread decode cooks the prefabs as they are in that frame;
a job's result is the same decode at the snapshot's frame. That is only wrong when something
between the snapshot and the publish says the scene's cooked file must be made again. The pass
keeps a `cookInvalidations` counter (atomic: a scene save bumps it from the io-write worker),
bumped by `clearCookedScene` (`Project.cpp:9675`, the one place a cooked scene is dropped: a
Prefab Mode save, `PrefabStage.cpp:863`; `invalidateClosedSceneSources`,
`ProjectPrefabPaths.cpp:159`; a scene removed, `Project.cpp:6413`) and by `writeCookedPrefabs`
(`:9651`, which `cookedPrefabWrites` counts today and which it replaces). The publish also compares
`AssetDatabase::getVersion()` (any rename, move, add, delete or GUID change). A difference drops the
result and queues the scene again.

**May the pass reuse a copy for the next scene (R8)?** A copy of a loaded prefab is reused while
the asset is the same. A new `Prefab::version` is bumped wherever an asset in `prefabAssets`
changes in memory, behind one `Project::markPrefabChanged`: the `isModified = true` sites (about
16 in 9 files, e.g. `ProjectPrefabEdit.cpp:590`, `ProjectPrefabOverrideModel.cpp:782`,
`PrefabStage.cpp:820`), the undo of a prefab edit (`restorePrefabUndoState`,
`ProjectPrefabOverrideModel.cpp:1497`), every `loadRegistry` or `takeAssetData` on a held asset, a
save (`savePrefabToDisk`, `ProjectPrefabPaths.cpp:777`), the path and hint rewrites
(`remapPrefabPathsInMemory`, `bindLoadedAssetRefs`, `refreshAssetHints`, `applyClipAssetChanges`),
`updatePrefabAssetScriptProperties` (from the script reload, `reload/handlers/Scripts.cpp:158`),
`applyLinkedMaterialFile`'s walk of the assets (`Project.cpp:1426`, a `.material` saved or
reloaded), and `withUnsavedPrefabStages`. A site missed costs a copy a few frames older than
memory, which a save then catches through the first question.

A prefab the job read from its file took in more than that file: `readPrefabFile` also reads each
linked `.material` (`applyLinkedMaterialFiles`, `ProjectPrefabImport.cpp:786`) and each script
whose fields it refreshes (`updateRegistryScriptProperties`, `:781`). Its reuse key is the stamps
(time, size) of all of them, which the job's resolver records as it reads, plus
`AssetDatabase::getVersion()`. Tests: a linked `.material` changed between two scenes of a pass,
and a script's field default changed the same way, each reach the second scene's bytes; each red
with that stamp left out of the key.

Progress: a scene dropped twice in a pass is decoded on the main thread as today, so a user who
saves prefabs without pause cannot hold the pass back.

This also closes #1395's known gap for the bakes: they use the same two checks.

### 6.6 Variants and nesting

Nothing changes in how they are built: the same `importPrefab` body runs with the job's context.
- A variant's chain (`getPrefabVariantChain`, `ProjectPrefabVariant.cpp:197`) loads each base
  through the context: a base the snapshot copied, or the job reads.
- Nested roots import recursively (`:1337`) with the thread-local `nextImport*` state, which is
  per thread already.
- `nestedAssetLayer`'s writes (a default entry, a legacy upgrade) go to the job's copy. The
  project's asset keeps its legacy entry until something in the editor imports it, as today for
  any asset the probe's cleanup erased (inferred; AC1 has a legacy prefab).
- Cycles are found by `loadingPaths`, `thread_local`.

### 6.7 Missing prefabs

- A prefab the resolver cannot find makes the probe's Missing Prefab record (`setMissingPrefab`,
  probe state), as today. Its warning is logged from the job.
- A file the database lists but which is gone: the editor's `forgetGonePrefabFile` writes the
  database, so the job's resolver throws `NeedsMainThread` and the scene is decoded on the main
  thread (R5).
- A prefab file made outside the editor since the last refresh: the same.

### 6.8 Ids

- **Instance ids** (`Prefab::nextInstanceId`): the job's instances take ids from its copies'
  counters. They are never published and never cooked (`cookScene` takes no prefab registry), so
  the project's counters no longer move during a pass. Unique within each registry, as today.
- **Entity ids** of the probe: chosen by `localId` (`ProjectPrefabImport.cpp:1224`-`1244`) from
  the scene file's member ids, the registry ids and the probe's reserved ids, then the probe
  scene's own allocation. None of this is project state, so they are the same on a job.
- **Scene ids:** the probe keeps the closed scene's id; the job allocates none. The pass checks at
  publish that the id still names that scene (6.4).
- **GUIDs:** the decode allocates none. It reads them (`resolvePrefabReference` fills a missing
  GUID from the database). A path that would need a new one goes to the main thread (6.7).

### 6.9 What stays on the main thread, and why

- The snapshot: it reads `prefabAssets`, the prefab stages and the scene list, which the editor
  changes on the main thread without a lock.
- The staleness check and the publish: they read the counters and the scene list the main thread
  owns. The pass's write stays where it is today. A save's cook writes the same file from the
  io-write worker (3.5) while the pass is held (a saving scene counts in `isAnyScenePlaying`), so the
  two do not overlap, and the save's `clearCookedScene` or `writeCookedPrefabs` drops a job's result
  made before it (6.5).
- `writeCookedPrefabs`, `game.json`, `configureGenerator`.
- The decodes that need the database written (6.7), as today.
- `applyFirstDrawSettings`, `resolveSceneAssetRefs` and `cookScene` until WP6: the first may free a
  GPU texture, the second writes three Project members (3.3). About 2.5 ms a scene (WP0).
- The probe's deletion: `Scene::~Scene` and `EditorHost::sceneDeleting` touch unlocked engine and
  UI state (3.3).

### 6.10 Byte identity

The acceptance test compares the pass's cooked files with `prepareScriptBuild`'s
(`writeMissingCookedScenes`), which keeps the editor's context and the main thread. #1395's test
already does this for one scene; AC1 widens it to the cases of 6.6 and 6.7. A copy that is not
faithful (6.2) shows there as different bytes, and the case falls back to the main thread until
fixed. One value to check in WP1: `makeEmbeddedTextureId` numbers embedded textures from a
process-wide counter (3.4); if that number reaches the cooked bytes, the pass and the reference
differ whatever thread decodes.

### 6.11 Lifecycle: what happens to a running job

The probe is a `Scene`, deleted on the main thread only (3.3), so whoever ends the pass waits for
the job and deletes its probe there:

| Event | Who waits | What is dropped | Where the probe goes |
|---|---|---|---|
| Project close, quit (`Project::~Project`, `Project.cpp:589`-`594`) | the destructor, beside `playStartupTask.wait()` and the other task waits, before `cookPass = CookPass()` | the result, the pass's copies and job-side assets | `deleteSceneProject` there, while the engine still runs |
| Project switch (`resetConfigs`, `Project.cpp:7590`) | the same, before the pass is reset | the same | the same |
| The script build's synchronous cook (`writeMissingCookedScenes`) | it, as it drops #1395's read today | the result | deleted, then the scene is cooked on the calling thread |
| Play starts | nobody: the pass does not step while playing (`isAnyScenePlaying`) | nothing; the result waits | published after Stop, through 6.5's checks (Play's start writes cooked files, so a result made before it is usually dropped) |
| The scene opens, is removed or is renamed meanwhile | the publish | the result (6.4 step 1) | deleted at the publish |

A job cancelled before it ran leaves nothing. The wait is bounded by one scene's decode.

## 7. Acceptance criteria

- AC1. `ProjectCookPassTest` (`editor/tests/project/ProjectCookCacheTest.cpp`): a project made by
  the test with nested prefabs three deep, a variant of a variant with a nested prefab, a missing
  prefab, a missing nested prefab, a scene-added GameObject holding an instance, a removed
  GameObject, an object added to a nested instance, legacy instance data and a legacy prefab file,
  and one prefab loaded by an open scene with an unsaved change. The pass's cooked files equal
  `prepareScriptBuild`'s, byte for byte (R6).
- AC2. Same suite: the prefab import of a closed scene runs off the thread that runs the frames (a
  Missing Prefab warning seen by an inline sink on another thread), and the project's registry is
  as it was: the same `prefabAssets` keys, `nextInstanceId` and instance lists (R1-R3).
- AC3. Same suite: a prefab saved between a scene's job start and its publish makes the pass drop
  that result and cook the scene with the saved prefab (R4).
- AC4. Same suite: a scene whose prefab file is gone while the database lists it cooks on the
  main thread, with the same bytes (R5).
- AC5. `test_lifecycle.py`: a generated project (28 nested prefabs, variants, 30 instances a
  scene, 40 closed scenes); the main thread's longest stall while it cooks after Stop. Bench form:
  several cycles alternating the change and main's code on one machine (or, for the gate alone,
  several cycles of the change), reported as the median of the cycles' longest stalls with their
  range, through `harness.over_budget` against R7. A single run is not evidence. Not a gate
  (outside the CI suite, as its siblings).

## 8. Dependencies and conflicts

- Builds on #1395 (`cook-read-scene`, the step bakes, `cookedPrefabWrites`) and #1393.
- #1426 (a scene save runs `importPrefab` on the project's registry from the io-write worker) lands
  first: whatever it decides for the save's cook bounds what this spec may assume about the
  registry's threads.
- Touches `ProjectPrefabImport.cpp`, `ProjectPrefabVariant.cpp`, `ProjectPrefabPaths.cpp`,
  `ProjectPrefabMissing.cpp`, `StreamPrefab.cpp`, `Stream.cpp`, `Project.h`. Prefab work changes
  these often: WP1 is mechanical and should land quickly.
- WP3 touches engine files other work touches too: `ScriptRuntime.cpp`, `CullingSystem.cpp`,
  `EntityRegistry.cpp`, `SortingLayers.cpp`.
- `Project.h` reaches nearly the whole editor: check-changed selects most editor tests (#1395 saw
  388 units).

## 9. Risks and defaults

- **The seam is wide.** About 20 functions take the context. Default: entry points keep their
  signatures; WP1 changes no cooked byte and lands alone.
- **A copy that is not faithful.** The import copies registries by `encodeEntity` →
  `decodeEntity` already, so a snapshot made the same way needs only that round trip to be
  idempotent. Default: AC1 decides; a prefab whose copy differs goes to the main thread.
- **Code under the decode that is main-thread only** (3.4): a component decoder touching a pool, a
  cache or the engine. Default: that step stays on the main thread; if one is inside the decode
  itself, the whole decode does, and the spec is revised.
- **Script properties on a job.** `refreshScriptEntries` parses C++ headers and loads Lua script
  properties. Default: verify that the Lua path makes its own state; if not, the job reads
  script-bearing prefabs' fields through the snapshot (copied from the loaded asset) or falls back.
- **Logs move threads and get fewer.** Warnings of a prefab load are logged once per pass, not per
  scene, and from a worker. Default: accepted; the Console reads sinks, not threads.
- **Memory.** The pass keeps its decoded prefabs to its end: the size of the prefabs the closed
  scenes use, once. Default: accepted; dropped at the pass's end and on a stale snapshot.
- **One counter for every invalidation** redoes scenes that did not use the saved prefab.
  Default: accepted (6.5); a scene dropped twice goes to the main thread.
- **A copy a few frames old.** A `markPrefabChanged` site missed lets the pass reuse a copy older
  than memory: the same bytes as a main-thread decode a few frames earlier. Default: accepted; the
  save that follows an edit invalidates the scene (6.5).
- **The probe's deletion stays on the main thread.** WP0: 0.7 ms for 280 GameObjects. A much
  larger scene scales it; if it nears the bar, the deletion is spread (the probe's entities a
  step).
- **The reference must not drift.** If `writeMissingCookedScenes` ever moved to the job's path,
  AC1 would compare the path with itself. Default: it keeps the editor's context, said in its
  comment.

## 10. Work packages

Each is one PR from its own branch, with its red control: the run that fails without the change.
Each runs `tools/check-changed` and the targeted suites `ProjectCook*:CookedPrefab*:*Prefab*`.

- **WP0. Measure and read (no PR). Done: section 13.** A timing patch, not committed, on #1395's generated project:
  the 343 ms split into prefab loads (`readPrefabFile` and its steps), the instances' build and
  `updateScenePrefabs`; the probe's deletion; one snapshot copy per prefab. And 3.4 checked once
  more for the components the test projects hold. The numbers go into this spec; a decoder found
  main-thread only revises 6.3 before WP1.
- **WPS. Main-thread slicing (12.1; the recommended first step, 12.5).** One PR: the probe across
  frames, `decodeSceneProjectEntities` in start, node and end, a scope per slice, a private probe
  scene id, `cookInvalidations`, the drops of 6.11. Red:
  `ProjectCookPassTest.AClosedSceneDecodesAcrossFrames`, a closed scene of many instances whose
  decode spans several `updateGeneratedSources` calls, none decoding more nodes after the budget is
  spent. On main's code the scene decodes in one call. Also: a Play started mid-scene leaves no
  probe instance in the registry (on main's code no probe outlives a call, so this one is a guard,
  red with its drop taken out). Green: those, AC1's byte comparison, AC5 in the bench form against
  main.
  If it lands, WP1 to WP5 wait for evidence of nodes over the bar (12.5).
  Conditions set at approval:
  - a private scene id of its own, not `withAuthoredScene`'s `0xFFFFFF02` nor
    `instantiatePrefabPreview`'s. Test: another scene saved between two slices leaves the cooked
    bytes unchanged.
  - No mixed scenes: the probe is dropped when a prefab changes between slices. Red: a prefab
    edited between slices, then undone, never saved.
  - The PR body lists the instance walks (12.1) with a verdict for each, and tests the ones that
    write (`ProjectPrefabOverrideModel.cpp:1428`).
  - The main red is by state: a scene's nodes decoded over more than one frame, with AC1's bytes
    identical. The stall is reported as the median of cycles.
  - The slow-machine case is stated as it is: b7 was about 2x slower than WP0's machine.
  - The editor reports the cook pass's step times: the longest step and the p99 of the pass, as
    WP0's patch logged them (`step` around `stepCookPass` in `updateGeneratedSources`). The PR's
    MCP test asserts on those, not on stall sampling, and is red with #1371's read put back on the
    main thread (`readNextCookScene`'s job replaced by a read on the calling thread). The stall
    sampling in `test_cook_after_stop_keeps_frames_short` is then deleted, not kept beside it:
    #1429 keeps it as a gross-regression alarm only, because it cannot tell #1371's fix from its
    absence.
- **WP1. The prefab context, no threading.** 6.1, with the editor's context for every caller but
  the cook pass, which decodes a closed scene in a private context on the main thread (a copy of
  each loaded asset, the file read for the rest; no reuse yet). Byte-identical.
  Red: `ProjectCookPassTest.AClosedSceneCookLeavesTheProjectPrefabRegistryAsItWas` (AC2's registry
  half). On main's code the closed scene's instances advance `nextInstanceId` of a prefab an open
  scene holds. Green: the registry as it was, and AC1's comparison.
- **WP2. The pass reads each prefab once.** The copies and the job-side assets kept for the pass
  (6.2), `Prefab::version` and `markPrefabChanged` (6.5). Still the main thread.
  Red: `ProjectCookPassTest.APassReadsEachPrefabOnce`: an old-version prefab file's migration line,
  counted by an inline sink, once per pass, not once per scene (WP1's code logs it per scene).
  Guard: a prefab changed in memory between two scenes of a pass reaches the second scene (its red:
  the same test with the version bump taken out). Expected: the main thread's time a scene drops by
  WP0's prefab-load share.
- **WP3. A scene decode that races nothing.** The engine side of 3.4: `isActivationObserved`
  reads a per-scene flag `ScriptRuntime` sets on the main thread, not the shared vector;
  `CullingSystem` registers in `activeCulling()` from the main thread (default: when its scene
  loads), not from the component hook, with the culling tests unchanged; `makeEmbeddedTextureId`'s counter atomic; `SortingLayers`'s table,
  `worldCapacity3D` and the default texture filter read as atomics or copied. Touches
  `engine/core/script` (`.claude/rules/scripting.md`). Red: a new gtest under `SANITIZE=thread`
  that decodes a scene holding Simulation Culling and scripted GameObjects on a job while the main
  thread starts and stops another scene's scripts; ThreadSanitizer reports on main's code. Green:
  none reported.
- **WP4. The decode on a job.** 6.3, 6.4, 6.7 and `cookInvalidations` (6.5): `cook-decode-scene`,
  the publish, `NeedsMainThread` and `NeedsSnapshot`. The fallbacks land here, not later: without
  them a job could write the asset database.
  Red: AC2's thread half (on WP3's code the Missing Prefab warning is logged on the frames'
  thread), AC3 (a prefab saved between the job's start and its publish: without the counter the old
  bytes are written and stay), AC4 (a prefab file gone while the database lists it). Green: AC1 to
  AC4; AC5 measured before and after.
- **WP5. The bakes on the job.** `stepCookPass`'s `bakePrefabForExport` with the pass's context, a
  prefab a job, under the same checks; the bake's `Scene` deleted on the main thread. Red: a bake's
  log line (a missing nested prefab) seen on the frames' thread. Green: the cooked prefabs equal
  `prepareScriptBuild`'s (#1395's test).
- **WP6 (optional). The resolve and the cook on the job.** A resolver for
  `doubledAssetPathsCorrected`, `assetRefConflictsLogged` and `materialFileLinks`, folded in at the
  publish. Worth about 2.5 ms a scene (section 11).
- **WP7 (optional). The shader-key read through the core.** `readClosedSceneShaderKeys`
  (`ProjectShaderLists.cpp:220`) decodes a closed scene the same way, on the main thread, for
  Play's first start, the MCP shader-list job and the Export window. Since #1423 it reads only
  scenes whose file changed, so it gains on a first Play. It uses another id and another cleanup
  (`allocateSceneId`, `forgetPrefabsLoadedSince`): the core takes both as parameters.

## 11. Expected main-thread time

From WP0 (section 13; Namespace 8x16, medians of five runs of the "held" variant, ms per closed
scene). This machine ran #1395's project 2.2 times faster than b7 did (185 against 407 ms a
scene); slower machines scale every figure below.

| After | Main thread per scene | What is left there |
|---|---|---|
| Today (#1395) | 185 (one frame) | decode 185, of which the prefab import 172; resolve 0.7, cook 1.8, write 0.4, deletion 0.7 |
| WP2 alone | ~185 | nothing to save: no prefab is loaded during the pass (section 13) |
| Slicing (12.1), 10 ms budget | worst frame 23 [21, 28] | a few top-level nodes a frame; the last frame: 5.4 after the nodes, then resolve, cook, write, deletion |
| Slicing, 20 ms budget | worst frame 34 [32, 42] | the same |
| WP4 (the job) | ~3.6 | resolve, cook, write, deletion |
| WP6 | ~1.1 | write, deletion |

Spread over a job's pass: one snapshot copy per prefab an open scene holds, at most 4.6 ms each to
encode (28 prefabs: 84 ms in all), made one a step. The prefab stage after WP5: the cook of the
bakes in one frame, then `configureGenerator`. The job's own time a scene stays about the decode's.

## 12. Alternatives

### 12.1 Main-thread slicing

Decode a closed scene a few top-level nodes a frame, on the main thread, within the pass's 20 ms
budget (or a lower one), instead of on a job.

What it needs:
- **The probe kept across frames.** The pass holds the probe, its parsed document and the index
  of the next top-level node. `decodeSceneProjectEntities` splits into a start (the reserved ids,
  `setLastEntity`), a node, and an end (world transforms, layouts, Camera Texture links, the
  sorting-layer report, the audio slots). The pass's cook and write run after the end, as today.
- **`WorldTransformScope` not held across frames.** It is `thread_local` with a depth: held open, it
  would defer the world transforms of whatever else the main thread decodes in between. Each slice
  opens and closes its own; the end computes the probe's once more. That assumes
  `updateWorldTransforms` depends only on the hierarchy and local values, so the bytes are the same;
  AC1 checks it.
- **The probe's instances invisible between slices.** They sit in the project's registry
  (`prefab.instances[id]`) across frames. The probe takes a scene id that no project scene has, as
  `withAuthoredScene` (`0xFFFFFF02`) and `instantiatePrefabPreview` do, so every `getScene(id)`
  misses it. About 29 places walk every scene id of a prefab's instances: each must skip an id with
  no scene. Most look the scene up first (`ProjectPrefabOverrideModel.cpp:1434`,
  `ProjectPrefabMissing.cpp:157`), but some write every instance (`:1428`, a reload sets their root
  registry entity). Each is checked in the PR. A private id also keeps `resolveSceneAssetRefs` off
  the real scene's `materialFileLinks`.
- **Staleness.** `cookInvalidations` and `AssetDatabase::getVersion()` (6.5) are checked before each
  slice and at the publish. A change drops the probe (deleted, its instances cleaned up) and starts
  the scene again. An in-memory prefab edit between slices can still give a scene half before and
  half after the edit; the save that follows the edit invalidates it.
- **Lifecycle.** The probe is dropped, deleted and cleaned up at Play's start, at project close, quit
  and switch, by the script build's synchronous cook, and when the scene is opened or removed: the
  same table as 6.11, without the wait.

What it does not need: no job, no snapshot, no prefab context, no engine-global changes (WP3), no
`NeedsMainThread`, and no lifecycle wait.

Its limit: a frame holds at least one whole top-level node. On WP0's machine a node costs 0.53 to
0.75 ms per GameObject it holds (medians of the runs). One instance of more than about 65 to 90
GameObjects is over 50 ms by itself there, and on a machine twice as slow, one of more than about
35. The worst node WP0 saw was 25.2 ms (21 GameObjects); none was over 50 ms.

### 12.2 WP2 alone

Rejected on WP0's numbers. After a Play, no prefab is loaded during the pass (0 loads in all runs,
3.5). With no Play first, the loads are 13.4 ms of a 166.6 ms decode (8%). `updateScenePrefabs`
is about 1 ms. At most it saves 8%, and the frame stays one scene.

### 12.3 The job (WP1 to WP5)

It takes the main thread to about 3.6 ms a scene whatever the prefabs' size. It costs five PRs, a
seam through about 20 functions, a snapshot, engine-global fixes (WP3), fallbacks and a lifecycle
wait.

### 12.4 A cheaper import (profiled, section 13)

The import's copy is node to node, with no text: `Stream::encodeEntity` builds a `YAML::Node` tree
of the asset's branch, `decodeEntity` reads it into the scene (`ProjectPrefabImport.cpp:1136`,
`:1255`, `:1290`, `:1377`). Of a 172 ms scene import (30 instances, 280 GameObjects):
- encoding the asset's branches is 38%;
- the root's handling is 18% (its components through a scratch registry, by encode and decode);
- decoding the branches is 13%;
- the layers of nested data and the scene's data are 9%;
- remapping references is 5%;
- the rest (`updateScenePrefabs`, the branch preparation, the root's own values) is under 2%;
- 15% is not split (instance lookups, the nested-import loop).

Inside every component decode: the reflected decode is 69%, the component's construction 3%, and
the walk of about 130 component descriptors per GameObject the rest.

A direct copy of each component through its reflected copy constructor (`reflect::Value(ops,
from)` then `desc.add`) was timed on the same registries: 0.024 ms a GameObject against 0.20 ms
for encode plus decode, 8 to 12 times faster.

**Could it cut the import several times over? No, by about 2.5 times** (inferred). Replacing the
two copies (51%) and the root's encode-decode (18%) by direct copies leaves the layers, the remap
and the unsplit rest (about 51 ms of 172). That gives about 70 ms a scene and about 0.25 ms a
GameObject. The experiment is a lower bound of a real copy: it remaps nothing, prepares no branch
and carries no preserved unknown keys (`StreamPreserved`). A direct copy must carry those, and must
cook the same bytes (AC1).

What it would change:
- It does not make the job moot, because the main thread still holds the whole import.
- It widens slicing's node limit about 2.5 times (one instance of about 160 to 220 GameObjects
  before 50 ms on WP0's machine).
- It speeds up every path that imports (scene open, Play, export).

It is its own spec, not part of this one. (Section 15: what was built for #1443, and why it is not
this copy.)

### 12.5 Recommendation

Slicing (12.1) first, as one PR, with a 10 ms budget.
- On WP0's project and machine it meets R7 with margin: the worst frame was 23 ms [21, 28] against
  185 ms today.
- It needs none of the job's engine-global fixes, snapshot or seam.
- Its pieces (the private probe id, `cookInvalidations`, the drop on Play, close and the script
  build) are the ones the job needs too, so nothing is thrown away if the job follows.
- The PR logs a top-level node over the bar (its scene, its GameObject count, its ms) through the
  cook pass's phase.

The job (12.3) stays specified and waits for evidence of nodes over the bar: a project whose single
instances hold more than about 65 GameObjects, or a machine about twice as slow as WP0's. A
cheaper import (12.4) would push that limit out about 2.5 times, on its own spec.

Reason for not taking the job now: on the measured project it buys 20 ms of frame time over
slicing at five times the change and the only engine-global edits of the plan. Its advantage is
real only above slicing's node limit, which WP0 did not reach.

## 13. WP0 results

**Method.** A timing patch, not committed (kept outside the repository), on `dbf87e6639`, WERROR=1.
One Namespace 8x16 instance (CI's linux cache) ran #1395's generated project: 20 leaf prefabs of 5
GameObjects, 8 prefabs nesting 4 leaves each (21 GameObjects), and 12 closed scenes of 30
instances (280 GameObjects, 32 top-level nodes).

Each run: a fresh copy of the project, the cooked scenes deleted, Play and Stop, then the pass
measured. There are two variants:
- **held:** `Base`, which instances all 28 prefabs, is open;
- **unheld:** only an empty scene is open.

Five cycles alternated the variants and the order within each cycle, ten runs in all. Figures are
medians of the runs' per-scene means, with [min, max] over the runs; 12 scenes a run. MCP test: 1
passed, 0 failed, 0 skipped (268 s).

| ms per closed scene | held | unheld |
|---|---|---|
| Decode (`createRuntimeCloneFromNode`) | 184.7 [180.7, 221.7] | 158.9 [157.7, 168.5] |
| … prefab import (outermost `importPrefab`) | 171.6 [167.8, 206.9] | 148.0 [146.8, 156.9] |
| … … prefab loads (`readPrefabFile`) | 0 (0 loads) | 0 (0 loads) |
| … … `updateScenePrefabs` | 1.2 [1.2, 1.6] | 1.0 [1.0, 1.1] |
| … … instances' build (the rest) | 170.4 [166.6, 205.2] | 146.9 [145.8, 155.8] |
| … decode outside the import | 13.1 [12.9, 14.8] | 11.0 [10.9, 11.6] |
| … after the nodes (world transforms, layouts, links, reports) | 5.4 [5.2, 5.8] | 5.3 [5.1, 5.4] |
| `applyFirstDrawSettings` + `resolveSceneAssetRefs` | 0.67 [0.64, 0.76] | 0.67 [0.63, 0.69] |
| `cookScene` | 1.84 [1.70, 2.21] | 1.90 [1.74, 1.96] |
| Write | 0.38 [0.35, 0.43] | 0.38 [0.36, 0.39] |
| The probe's deletion (`deleteSceneProject`) | 0.68 [0.63, 0.90] | 0.77 [0.69, 0.82] |
| `cleanupPrefabsForScene` | 0.03 [0.03, 0.04] | 0.11 [0.10, 0.11] |
| Total | 188.4 [184.1, 226.1] | 162.8 [161.3, 172.4] |
| Slowest scene of the run | 212.7 [198.1, 269.2] | 184.3 [177.9, 193.7] |

Top-level nodes of `decodeSceneProjectEntities` (384 a run):

| ms per node | held | unheld |
|---|---|---|
| p50 | 2.71 [2.68, 3.47] | 2.33 [2.31, 2.45] |
| p99 | 17.3 [16.3, 23.5] | 14.4 [12.7, 15.7] |
| max | 20.3 [17.1, 25.2] | 15.5 [14.6, 18.3] |
| nodes over 20 ms / over 50 ms | 1 [0, 11] / 0 | 0 / 0 |
| ms per GameObject | 0.61 [0.59, 0.75] | 0.53 [0.53, 0.56] |

Frames and stalls:
- The pass's longest step, before the prefab stage, is one scene: held 213.7 [199.1, 270.6], unheld
  185.3 [178.9, 194.7].
- The longest stall `get_editor_health` saw, sampled every 25 ms: held 205 [157, 253], unheld 151
  [126, 170].
- The pass's last step (prefab cook, `configureGenerator`, and this patch's copy timing) is
  left out of both.

Snapshot copy, per loaded prefab (28, of up to 28.5 KB as text):

| ms | median of the runs' max per prefab | median of the runs' sum over 28 |
|---|---|---|
| `encodePrefabNode` + `YAML::Dump` (main thread) | 4.0 held, 2.8 unheld | 84 held, 72 unheld |
| `encodeEntity` per top-level GameObject + `Dump` (main thread) | 4.1, 3.1 | 87, 76 |
| `YAML::Load` + `Prefab::loadRegistry` (the job's side) | 2.8, 2.8 | 62, 56 |

Slicing, simulated from the same logs: each scene's nodes in file order, a frame cut once it
reaches the budget; the decode before the nodes starts the first frame; the after-node work plus
resolve, cook, write and deletion is the last frame.

| Budget | Worst frame, held | Worst frame, unheld |
|---|---|---|
| 10 ms | 22.7 [21.0, 27.6] | 21.1 [20.8, 24.7] |
| 20 ms | 34.3 [32.5, 42.1] | 31.6 [30.8, 35.3] |

**Second run** (the same instance type, a new instance and build): the same project, adding a
third variant and the import's split. Five cycles rotated three variants, 15 runs; MCP 1 passed,
0 failed, 0 skipped (290 s). The **noplay** variant is an editor opened on the project with no
cooked scenes. Creating a scene (which selects it) starts the pass, and there is no Play.

| ms per closed scene | held | unheld | noplay |
|---|---|---|---|
| Decode | 185.4 [177.5, 202.6] | 161.8 [158.6, 179.6] | 166.6 [163.4, 171.4] |
| Prefab import | 172.0 [164.5, 188.5] | 150.5 [147.7, 167.4] | 156.4 [153.4, 160.2] |
| Prefab loads | 0 (0 loads) | 0 (0 loads) | 13.4 [12.9, 14.0] (28 loads) |
| Largest node | 18.2 [17.6, 24.5] | 14.8 [14.2, 20.6] | 16.5 [14.7, 17.9] |

**Why the loads are 0 after a Play** (verified by the log; the cause read in the code):
- In the held and unheld runs, every prefab still had instance lists under the ids of the other
  closed scenes after the first scene's cleanup. None was standalone.
- Play's `collectClosedSceneCppScripts` registers them and never cleans them up (3.5).
- In the noplay run, the first cleanup emptied `prefabAssets`.

The import's split (held; medians of the runs' per-scene sums inside the outermost imports, 30
imports a scene):

| Part | ms | share of 172.0 |
|---|---|---|
| `encodeEntity` of the asset's branches, and their `YAML::Clone` | 66.1 [63.1, 73.0] | 38% |
| The root: its own components through a scratch registry, the overrides diff, the prefab root's components | 30.5 [29.3, 33.2] | 18% |
| `decodeEntity` of the branches | 22.2 [21.4, 23.0] | 13% |
| Nested data and the scene's data (`nestedAssetLayer`, `applyHolderData`, `applySceneData`) | 16.0 [15.5, 17.3] | 9% |
| References made local (`addStrippedToMap`, `remapEntityProperties`) | 8.8 [8.5, 9.2] | 5% |
| `updateScenePrefabs`, `prepareBranch`, the root's own values back | 2.5 | 1% |
| Not split: the nested-import loop, instance lookups | about 26 | 15% |
| Across the above, every `decodeComponents`: 37.3, of which `reflect::decode` 25.7, `desc.add` 1.0, unknown keys 0.2, the descriptor walk about 10.4 | | |

There is no text dump or parse in the import: YAML is a node tree there.

Copy experiment, at the pass's end, on every loaded prefab's registry (140 GameObjects), ms per
GameObject:

| | held | unheld | noplay |
|---|---|---|---|
| `encodeEntity` | 0.119 | 0.113 | 0.104 |
| `decodeEntity` | 0.082 | 0.079 | 0.077 |
| Direct reflected copy | 0.024 | 0.016 | 0.016 |

**Read from them** (inferred):
- After a Play, the prefab import is all instance building: there are no loads, and
  `updateScenePrefabs` is under 1%. With no Play first, the loads are 8%.
- The deletion is 0.7 ms, not the 5 ms section 11 assumed before WP0.
- With `Base` open, each import is about 15% slower (171.6 against 148.0 ms). The instance lists
  of the prefabs are longer then, and `findInstanceAt` and `getInstanceByRoot` walk them (not
  profiled).
- A snapshot copy costs less than a top-level node (at most 4.6 ms), so one a step fits the budget.

## 14. Deviations

Slicing (WPS, #1397) as built, against 12.1 and WPS's conditions:

- **Staleness checks between steps.** Three checks, run before each step of a scene:
  - the scene's file and state (still closed, still at that path, not cooked meanwhile);
  - its cooked file not cleared meanwhile (`clearCookedScene` marks the slice);
  - stamps of the prefabs the probe holds instances of: the entry's address, its registry,
    `isModified`'s set count and a new `contentVersion`.

  `AssetDatabase::getVersion()` is not checked. Every scene save bumps it, so any save would start
  the decode again, and the private-id test (condition 1) could not tell a shared id from its
  own. A rename, move, delete or reload of a held prefab changes its stamp. A prefab file that
  appears clears the cooked files of the closed scenes listing it (`invalidateClosedSceneSources`).
- **Stamps only for the prefabs the probe already holds.** A prefab the decode has not reached yet
  is read as it is when it is reached, the same as a decode that started at that moment. A
  changed prefab that the probe holds is what makes a mixed scene.
- **No `markPrefabChanged` sites.** `Prefab::isModified` is a `ModifiedFlag` now: the class
  moved from `Project.h` to `util/ModifiedFlag.h`. Its set count covers every
  `isModified = true` site without listing them.
  - `contentVersion` is bumped in `Prefab::loadRegistry` and `takeAssetData`. That covers undo,
    reload, Prefab Mode save and `withUnsavedPrefabStages`.
  - It is also bumped at the in-place changes that leave a prefab unmodified: a linked
    `.material`'s values, script fields, `bindLoadedAssetRefs` and `refreshAssetHints`.
- **One budget for the whole pass:** 10 ms, the prefab bakes included (20 ms before).
- **Step times are reported two ways:** `CookProgress` and a test report on stderr
  (`JASPER_TEST_REPORT_COOK_STEPS`), which the MCP tests read. `CookProgress` gives running values:
  the step count, the longest step, the longest per kind of work, the most top-level GameObjects in
  one step, and the steps sharing an editor frame. Each step's time is kept only for the report,
  which computes its p99. No MCP result field changes: a new result field would be agent-facing
  text, which needs an eval case.
- **The tests' budget comes from `JASPER_TEST_COOK_STEP_BUDGET_MS`**, read when a pass starts (0:
  one top-level GameObject a step). A friend test accessor is not used, so the main red run
  compiles against main's `Project.h`.
- **A dropped scene is held, not decoded again at once.** When a prefab it held changes, the
  slice is dropped and the scene goes to the back of the queue. The others cook meanwhile. The
  scene is decoded again only once those prefabs have stayed unchanged for `COOK_QUIET_STEPS` (30)
  steps.
  - A drag on a prefab therefore leaves the pass behind until it stops. The scene is not decoded
    again and again.
  - A prefab that never stops changing leaves its scene uncooked; nothing else depends on the
    pass for it. The script build cooks it at once from the prefab as it is (tested). An export
    cooks its own scenes. Play drops the slice.
  - There is no whole-scene fallback.
- **A loaded scene is sliced too.** It is decoded from the text a save would write, made in one
  step, as `withAuthoredScene` makes it. It is then decoded across steps and cooked as
  `writeCookedScene` cooks it. The spec only covered closed scenes, but the measure showed that
  the loaded scene's cook was the pass's longest frame (117 ms on the prefab-heavy project).
  Making the text, which is one lump, stays one step (205.2 ms for the bench's 900 KB scene, median of 5 cooks, range 202.2–218.7 ms; #1446).
- **The build's prefabs and files are cooked in a step of their own** after the bakes
  (`writeCookedPrefabs`, `configureGenerator`: about 25 ms).
- **Slicing's limit, measured:** one top-level instance of a 337-GameObject prefab takes a single
  step of about 182 ms, and the prefab's own bake another of about 184 ms (Namespace 8x16). Both
  stay single steps by design (12.1). Section 15 makes them cheaper.

## 15. The cheaper import as built (#1443)

`editor/project/PrefabImportTemplates.*`. An import encodes and decodes each GameObject of a prefab
once, on a GameObject of its own, and every instance gets copies of the decoded components.

- **Why not 12.4's copy of the asset's components.** Encode then decode is not an identity: the
  encode leaves runtime fields and generated geometry out, and the decode sets defaults and
  sanitises. A copy of the decoded value is the same as decoding again.
- **What is still decoded for each instance:**
  - a component type nobody audited (`copiesDecodedValue`: a new type is not copied until someone
    lists it; a Camera owns its framebuffer, a 2D body keeps pointers to its colliders);
  - a texture held by its pixels or its id, and a Sprite that takes its frame from a sheet;
  - a whole GameObject that holds data this editor cannot read, or whose decode reports an issue;
  - the components of an instance's root that it already has: they are decoded over its own.
- **References.** A GameObject whose components name no other GameObject has nothing to make local,
  so its properties are not listed for each instance.
- **The cook pass keeps its templates between steps** and makes them a few GameObjects a step before
  the top-level GameObject or the bake that needs them. A prefab's templates are dropped when it was
  loaded again (`Prefab::loadId`) or its content changed: `isModified`'s set count, its
  `contentVersion`, the file's hash or `AssetDatabase::getVersion()` differ. A prefab whose content
  changed more than 16 times in a pass is no longer made ready ahead; its import makes what it needs.
- **Nothing is looked up by an address.** The pass outlives the prefabs it unloads with a scene, and
  the next one loaded can get the address of one of them. An import hands its own templates down.
- **Any other import** (scene open, Play, export, an edit) has templates of its own, for the instance
  and what is nested in it.
- **Load reports.** A value a nested root cannot decode was listed once more, without a GameObject's
  path, from a copy nothing read. That line is gone; the one with the path stays.
- **Measured** (`PrefabImportBenchSlow`, one top-level instance of a 337-GameObject prefab in memory,
  median of 5 cooks, a Hetzner cpx51, about half as fast as section 14's machine):

  | Prefab | Longest step of the scene | Longest step of the bake |
  | --- | --- | --- |
  | 16 nested of 4 nested of 5 | 358.8 to 29.1 ms | 373.6 to 41.6 ms |
  | flat, nothing nested | 272.7 to 33.9 ms | 279.3 to 19.7 ms |

- **Not covered.** A GameObject with a large ordinary hierarchy below it is still one step, and so is
  the read of a prefab file that is not in memory: the first cook that parses the flat prefab's file
  has a step of 320 to 400 ms on that machine (about 640 before).
