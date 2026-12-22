# Prefab import off the main thread

Status: proposal (#1397). Follow-up of #1371 (#1393, #1395). Nothing here is implemented. Line
numbers are of `dbf87e6639` (main when this was written); "inferred" marks what was read in the
code and not run.

## 1. Goal

After Play, the editor cooks every closed scene the project's build lacks, about one a frame. #1395
moved each scene's file read, parse and migration to a Background job. The decode stays on the
main thread because it builds every prefab instance through `Project::importPrefab`, which reads
and writes the project's prefab registry. On a prefab-heavy project that import is 343 of 407 ms
per scene (#1395's measure: 28 nested prefabs, 30 instances per scene). This spec moves the decode,
prefab instances included, to a job that works on a snapshot of the prefabs and a registry of
its own. The main thread keeps the snapshot, the staleness check, the cook and the publish: about
12 ms a scene, 6 if the cook follows it (section 11).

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
  (`editor/StreamPrefab.cpp:638`, called at `Stream.cpp:6729`) → `Project::importPrefab`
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

- **A closed scene's prefabs are loaded again for every scene** (inferred). `cleanupPrefabsForScene`
  erases each asset no open scene uses, so the next closed scene reads, migrates and resolves them
  again: the parse is cached (`prefabFileCache`), but `loadRegistry`, the reference resolution,
  the script fields and the `.material` reads are not. How much of the 343 ms this is is not
  measured: WP0 measures it.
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
- `Project::withUnsavedPrefabStages` (`PrefabStage.cpp:881`) lists what a `Prefab`'s asset data is
  (registry, its entities, root, nested data, stripped and added objects, `needsUpgrade`) and swaps
  it for a build.
- `Project::encodePrefabNode` (`ProjectPrefabPaths.cpp:849`) and its use to capture an asset for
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
- R8. The job decodes each prefab asset once per pass, not once per scene.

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
`updatePrefabAssetScriptProperties`, and `withUnsavedPrefabStages`. A prefab the job read from its
file is reused while its file's stamp is the same. A site missed costs a copy a few frames older
than memory, which a save then catches through the first question.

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
  GPU texture, the second writes three Project members (3.3). About 7 ms a scene.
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
  scene, 40 closed scenes); the main thread's longest stall while it cooks after Stop, reported
  through `harness.over_budget` against R7. Not a gate (outside the CI suite, as its siblings).

## 8. Dependencies and conflicts

- Builds on #1395 (`cook-read-scene`, the step bakes, `cookedPrefabWrites`) and #1393.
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
- **The probe's deletion stays on the main thread** and is not measured (about 5 ms assumed). If
  WP0 finds it large on big scenes, the deletion is spread (the probe's entities a step) before the
  bar can be met.
- **The reference must not drift.** If `writeMissingCookedScenes` ever moved to the job's path,
  AC1 would compare the path with itself. Default: it keeps the editor's context, said in its
  comment.

## 10. Work packages

Each is one PR from its own branch, with its red control: the run that fails without the change.
Each runs `tools/check-changed` and the targeted suites `ProjectCook*:CookedPrefab*:*Prefab*`.

- **WP0. Measure and read (no PR).** A timing patch, not committed, on #1395's generated project:
  the 343 ms split into prefab loads (`readPrefabFile` and its steps), the instances' build and
  `updateScenePrefabs`; the probe's deletion; one snapshot copy per prefab. And 3.4 checked once
  more for the components the test projects hold. The numbers go into this spec; a decoder found
  main-thread only revises 6.3 before WP1.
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
  publish. Worth about 7 ms a scene (section 11).
- **WP7 (optional). The shader-key read through the core.** `readClosedSceneShaderKeys`
  (`ProjectShaderLists.cpp:220`) decodes a closed scene the same way, on the main thread, for
  Play's first start, the MCP shader-list job and the Export window. Since #1423 it reads only
  scenes whose file changed, so it gains on a first Play. It uses another id and another cleanup
  (`allocateSceneId`, `forgetPrefabsLoadedSince`): the core takes both as parameters.

## 11. Expected main-thread time

Inferred from #1395's split (mean ms per scene on the generated project, b7, main's code before
#1395): read+parse+migrate 25.8, decode 25.9, prefab import 342.9, resolve 1.7, cook 4.8, write
0.7; total 406.9. The 5.1 ms the steps do not account for is taken here as the probe's deletion
and the prefab cleanup (assumed; WP0 measures it). #1395 moved the read to a job: about 381 ms a
scene are left.

| After | Main thread per scene | What is left there |
|---|---|---|
| #1395 (today) | ~381 ms | decode, import, resolve, cook, write, deletion |
| WP2 | 381 minus WP0's prefab-load share | as today, each prefab read once per pass |
| WP4 | ~12 ms | resolve 1.7, cook 4.8, write 0.7, deletion ~5 (assumed) |
| WP6 | ~6 ms | write, deletion |

Spread over the pass: one snapshot copy per prefab an open scene holds, made one a step within the
20 ms budget (WP0 measures a copy). The prefab stage after WP5: the cook of the bakes in one frame
(serialize 4.7, write 3.2), then `configureGenerator` (39.5). Every frame stays under R7's 50 ms.
The job's own time a scene stays about 370 ms, less what WP2 saves; the pass ends no sooner unless
WP2 saves much.
