// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What the prefab operations of Project take and give back: undo records, overrides, replace and usage
// reports. ProjectPrefabs.h only names them.

#pragma once

#include "Catalog.h"
#include "project/SceneProject.h"
#include "util/PrefabInstance.h"

#include "yaml-cpp/yaml.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace jasperengine::editor{

    class Prefab;   // util/Prefab.h

    struct NestedPrefabRecovery {
        std::filesystem::path path;
        Entity rootEntity = NULL_ENTITY;
        std::vector<PrefabEntityMember> members;
    };

    struct NodeRecoveryEntry {
        YAML::Node node;
        size_t transformIndex = 0;
        std::vector<PrefabEntityMember> members;
        std::map<Entity, PrefabObjectOverrides> overrides;
        std::vector<NestedPrefabRecovery> nestedPrefabs;
        // Removed GameObject entries of the instance inside the branch the Prefab lost,
        // dropped with it. An entry with no node is an instance that did not hold the branch.
        std::unordered_map<Entity, std::vector<PrefabEntityMember>> removed;
    };

    using NodeRecovery = std::map<std::string, NodeRecoveryEntry>;

    // A Prefab GameObject branch taken out of one prefab instance only: a removed GameObject
    // override, or what a Prefab change left below one. Holds what puts it back exactly.
    struct PrefabBranchRecovery {
        std::filesystem::path path;           // prefab of the instance
        Entity instanceRoot = NULL_ENTITY;
        Entity registryEntity = NULL_ENTITY;  // the branch's top in the prefab registry
        bool recorded = false;                // a removed GameObject entry was added for it
        YAML::Node node;                      // the branch; nested instances as instance roots
        Entity parent = NULL_ENTITY;
        size_t index = 0;                     // Transform index, or tracked list index
        bool hasTransform = false;
        std::vector<PrefabEntityMember> members;  // the instance's members in the branch
        std::map<Entity, PrefabObjectOverrides> overrides;
        std::vector<NestedPrefabRecovery> nestedPrefabs;  // containing ones first

        bool valid() const { return registryEntity != NULL_ENTITY && node.IsMap(); }
    };

    // One removed GameObject override of an instance, or of an instance nested in it
    struct PrefabRemovalInfo {
        std::filesystem::path path;           // prefab that holds the GameObject
        Entity instanceRoot = NULL_ENTITY;    // instance that removed it
        Entity registryEntity = NULL_ENTITY;
        std::string name;                     // its name in the prefab
        bool belowRemoved = false;            // a removed GameObject above it keeps it out too
    };

    // What Revert of a removed GameObject did, for its undo
    struct PrefabRemovalRevert {
        std::vector<PrefabEntityMember> entry;    // the entry's recorded members
        std::vector<PrefabEntityMember> created;  // what the revert made, whose ids a redo takes
        Entity local = NULL_ENTITY;                 // the GameObject brought back, if any
    };

    // What Apply of a removed GameObject did, for its undo
    struct PrefabRemovalApply {
        std::vector<PrefabEntityMember> entry;  // the applying instance's entry
        Entity registryParent = NULL_ENTITY;
        NodeRecovery recovery;                    // the GameObject in the Prefab and its instances
    };

    // An instance nested in an unpacked one as it was: unpacking makes what the prefab overrides
    // of it its own overrides (ProjectPrefabs::promoteNestedAssetData)
    struct PrefabNestedState {
        Entity root = NULL_ENTITY;
        std::map<Entity, PrefabObjectOverrides> overrides;
        std::unordered_map<Entity, std::vector<PrefabEntityMember>> removed;
        std::filesystem::path path;   // the level at that root (a variant's base level)
    };

    // ---- Prefab Variants (editor/project/ProjectPrefabVariant.cpp, PREFABS.md 19) ----

    // One prefab level of the instances rooted at one GameObject. A Prefab Variant's root is
    // an instance of its base, so the root of an instance of a variant roots the instance of
    // that base too (and of the base's base, down the chain): one level each, the outermost
    // (the prefab the GameObject's PrefabComponent names) first.
    struct PrefabInstanceLevel {
        std::filesystem::path path;
        Prefab* prefab = nullptr;
        PrefabInstance* instance = nullptr;
    };

    // An instance nested in another one, as the holding instance sees it: a member that is a
    // nested root, or, for an instance of a variant, the instance of its base at the same root
    struct NestedInstanceLevel {
        Entity registryEntity = NULL_ENTITY;      // in the holder's prefab: a nested root, or its root (variant)
        Entity localRoot = NULL_ENTITY;
        std::filesystem::path path;               // the nested instance's prefab
        PrefabInstance* instance = nullptr;     // nullptr: a Missing Prefab
        bool variantBase = false;                 // the base level of a variant instance
    };

    // The instance holding another one (the next level outwards): the instance it is a member
    // of, or the instance of the variant whose base it is (same root)
    struct PrefabHolderLink {
        std::filesystem::path path;
        Prefab* prefab = nullptr;
        PrefabInstance* instance = nullptr;
        Entity registryEntity = NULL_ENTITY;      // the held instance's root in `prefab`
        bool variant = false;
    };

    // A GameObject of a prefab instance, at the level that owns its overrides: the instance
    // it is a member of (a nested instance root is a member of the instance holding it),
    // else the instance it is the root of (a top-level instance root)
    struct PrefabObjectRef {
        std::filesystem::path path;               // prefab of that instance
        Prefab* prefab = nullptr;
        PrefabInstance* instance = nullptr;
        Entity localEntity = NULL_ENTITY;
        Entity registryEntity = NULL_ENTITY;      // in `prefab`
        bool isRoot = false;                      // the instance's root
    };

    // The value a prefab GameObject property has in its prefab (the instance's own override
    // left out): a copy of the component in a registry of its own, references already in the
    // instance's local ids
    struct PrefabSourceValue {
        std::unique_ptr<EntityRegistry> registry;
        Entity entity = NULL_ENTITY;
        PropertyData property{};                  // property.ref points into `registry`
        YAML::Node component;                     // the whole component as Stream encodes it
        bool valid() const { return registry && property.ref; }
    };

    // One override of a prefab instance (or of one nested in it), for the Overrides dropdown
    struct PrefabOverrideEntry {
        enum class Kind { Property, State, AddedComponent, RemovedComponent, AddedGameObject, RemovedGameObject };
        Kind kind = Kind::Property;
        Entity entity = NULL_ENTITY;        // the GameObject (an added one itself; a removed one: NULL)
        Entity parent = NULL_ENTITY;        // AddedGameObject: the prefab GameObject it hangs from
        ComponentType type = ComponentType::Transform;
        std::set<std::string> properties;   // Property: the overridden names ("*": the whole component)
        uint8_t state = 0;                  // State: PrefabObjectOverrides::State bits
        PrefabRemovalInfo removal;          // RemovedGameObject
    };

    // What putting prefab assets and the instances using them back takes: the undo of an
    // override operation (ProjectPrefabs::capturePrefabUndoState)
    struct PrefabUndoState {
        struct Asset {
            std::filesystem::path path;
            YAML::Node node;          // ProjectPrefabs::encodePrefabNode
            bool isModified = false;
            bool needsUpgrade = false;
            uint64_t savedAt = 0;        // Prefab::savedAt: a write since makes the restore modified
        };
        struct InstanceState {
            uint32_t sceneId = NULL_PROJECT_SCENE;
            Entity root = NULL_ENTITY;   // an outermost instance root
            YAML::Node rootNode;         // the root as the scene file writes it
            bool sceneModified = false;
            uint64_t sceneSavedAt = 0;   // SceneProject::savedAt, as the asset's
        };
        std::vector<Asset> assets;
        std::vector<InstanceState> instances;
    };

    // ---- Replace Prefab, previews, usage (editor/project/ProjectPrefabReplace.cpp) ----

    // Unity's PrefabReplacingSettings: how Replace Prefab carries an instance's overrides over
    // to the new asset (editor/project/PREFABS.md, section 13)
    struct PrefabReplaceSettings {
        enum class Match {
            ByName,       // the same name path from the root (Unity's default)
            ByHierarchy,  // the same sibling index path from the root
            None          // only the root: every other override is dropped
        };
        Match match = Match::ByName;
        bool keepOverrides = true;   // false: Unity's ClearAllNonDefaultOverrides
        bool renameRoot = true;      // Unity's changeRootNameToAssetName
    };

    // What a replace kept and dropped, for the log
    struct PrefabReplaceReport {
        size_t kept = 0;
        std::vector<std::string> dropped;
    };

    // Where a prefab is used: by scene (closed ones read from their file), and the prefabs
    // nesting it. Instances counts the instances in the scene itself (added prefab instances
    // included), nested the ones inside other prefab instances.
    struct PrefabSceneUsage {
        uint32_t sceneId = NULL_PROJECT_SCENE;
        std::string sceneName;
        bool loaded = false;
        size_t instances = 0;
        size_t nested = 0;
        size_t missing = 0;      // Missing Prefab instances of it (its GUID resolves to no file)
    };

    struct PrefabUsage {
        std::string guid;
        std::filesystem::path path;               // the last path known for a missing one
        std::vector<PrefabSceneUsage> scenes;
        std::vector<std::filesystem::path> nestedIn;
        // Prefab Variants (PREFABS.md 19): its base (a variant), and the variants of it
        std::filesystem::path base;
        bool baseMissing = false;
        std::vector<std::filesystem::path> variants;
        size_t totalInstances() const;
        size_t totalMissing() const;
    };

}
