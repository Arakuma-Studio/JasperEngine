// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's prefabs: assets, instances, overrides, variants and Prefab Mode's stages, reached as
// project->prefabs(). Apart from Project.h: a new method here rebuilds the sources that use them, not
// every reader of Project.

#pragma once

#include "Project.h"
#include "util/ImplPtr.h"
#include "util/PrefabInstance.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace jasperengine{
    struct PrefabComponent;
}

namespace jasperengine::editor{

    class Prefab;
    class ScriptPropertyCache;  // editor/util/ScriptPropertyCache.h
    struct BakedPrefab;         // editor/cook/SceneCooker.h
    struct PrefabUnpackRecord;  // editor/project/PrefabUnpackRecord.h
    namespace prefabinternal { struct ScratchEntity; }   // editor/project/ProjectPrefabInternal.h

    // project/PrefabRecords.h
    struct NestedInstanceLevel;
    struct NodeRecoveryEntry;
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
    using NodeRecovery = std::map<std::string, NodeRecoveryEntry>;

    // Unity's Prefab Mode, Context: how the scene an In Context prefab stage was opened from
    // shows behind it
    enum class PrefabContextVisibility {
        Normal,
        Gray,
        Hidden
    };

    class ProjectPrefabs{
    private:
        ImplRef<Project::Impl> impl;   // it holds no state: Project's private part does
        Project& facade();
        const Project& facade() const;

    public:
        explicit ProjectPrefabs(Project::Impl& impl): impl(impl) {}
        ProjectPrefabs(const ProjectPrefabs&) = delete;
        ProjectPrefabs& operator=(const ProjectPrefabs&) = delete;

        bool hasUnsavedPrefabs(uint32_t sceneId) const;

        bool hasUnsavedPrefabs() const;

        // updateScriptProperties of the prefab assets loaded (their instances are made from them),
        // not an edit of the prefabs: true when one changed
        bool updatePrefabAssetScriptProperties(ScriptPropertyCache* cache);

        // Promotes to a per-instance override every member component holding an entity
        // reference that points outside the prefab (cross-scene, or a non-member local
        // entity). Such references cannot be shared, so overriding keeps and persists them.
        static void overrideExternalRefComponents(EntityRegistry* scene, PrefabInstance& instance);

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

        // A prefab file or a directory holding some appeared (a copy, a deleted file put back
        // by an undo): they are registered, and Missing Prefab instances they resolve relinked
        void importPrefabFiles(const std::filesystem::path& path, bool copy = false, std::map<std::string, std::string>* copyGuids = nullptr);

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

        // Once a frame: one whose changes were undone follows its file again
        void updateReplacedPrefabs();
        // How many saves left such a file alone (an MCP call reports its own)
        uint64_t getRefusedPrefabFileSaves() const;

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

        YAML::Node clearEntitiesNode(YAML::Node node);
        // The entity ids of a node (members, children) replaced by `ids`, the others cleared
        YAML::Node assignEntitiesNode(YAML::Node node, const std::unordered_map<Entity, Entity>& ids);
        YAML::Node changeEntitiesNode(Entity& firstEntity, YAML::Node node);
    };

}
