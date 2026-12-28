// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What an instance of a Prefab holds, apart from class Prefab: the undo records and SceneProject keep
// these by value and need nothing else of util/Prefab.h.

#pragma once

#include "ecs/Entity.h"

#include "yaml-cpp/yaml.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace jasperengine::editor {

    enum class ComponentType : int;   // Catalog.h

// What one prefab instance changes on one of its prefab's GameObjects (Unity's
// PropertyModifications and friends, per object). See editor/project/PREFABS.md.
struct PrefabObjectOverrides {
    // The name, active state, tag and layer of the GameObject (`state` bits)
    enum State : uint8_t {
        StateName   = 1 << 0,
        StateActive = 1 << 1,
        StateTag    = 1 << 2,
        StateLayer  = 1 << 3
    };
    // A property name standing for every property of the component: what component-level
    // overrides (files written before property overrides, "Override Prefab Component", a
    // reference outside the instance) record
    static constexpr const char* WHOLE_COMPONENT = "*";

    // Overridden properties per component, by the Catalog property names PropertyCmd uses
    // ("position", "color", "submeshes[0].material", ...): whole-property granularity, an
    // indexed name is one element, a compound one (scripts, actions) the whole of it
    std::map<ComponentType, std::set<std::string>> properties;
    uint8_t state = 0;
    // Components the instance added to the GameObject, and prefab components it removed
    std::set<ComponentType> addedComponents;
    std::set<ComponentType> removedComponents;

    bool empty() const {
        return properties.empty() && state == 0 && addedComponents.empty() && removedComponents.empty();
    }
    // Any property of the component
    bool hasComponent(ComponentType type) const {
        return properties.count(type) != 0;
    }
    bool hasProperty(ComponentType type, const std::string& property) const;
    bool isWholeComponent(ComponentType type) const;
    void addProperty(ComponentType type, const std::string& property);
    void addWholeComponent(ComponentType type);
    // Merges `other` in (an added component stays added)
    void merge(const PrefabObjectOverrides& other);
};

// The data an instance keeps relative to its prefab, as files hold it (scene files, the
// Missing Prefab records, and prefab files for the instances nested in them): every key is
// a registry entity of the prefab. Read from the v3 `prefabInstance` block or from the
// older prefabOverrides/prefabLocalEntities/prefabRemovedGameObjects keys
// (Stream::decodePrefabInstanceData). Recursive: `nested` holds the same for each nested
// instance, by the registry entity of its root in this prefab, to any depth.
struct PrefabInstanceData {
    struct Object {
        PrefabObjectOverrides overrides;
        // The values: name/active/tag/layer and `components` (whole components as Stream
        // writes them; only the overridden properties and the added components are read).
        // Null for a root, whose values are its own (the instance root node, or the nested
        // root in the containing prefab's registry).
        YAML::Node values;
    };

    bool present = false;  // read from something: false for an instance without data
    // Written before the real-root model (no `prefabInstance` block): the root's own
    // components and state are the old per-instance wrapper's, made into overrides against
    // the prefab's root when imported
    bool legacy = false;

    std::map<Entity, Object> objects;            // by registry entity, the root included
    std::set<Entity> removedGameObjects;         // removed GameObject overrides
    // Added GameObjects: entity nodes with parentRegistryEntity (the root's, or NULL for it)
    // and childIndex among the parent's children
    std::vector<YAML::Node> addedGameObjects;
    std::map<Entity, Entity> memberIds;          // registry entity -> local entity, members

    // Nested instances: by their root's registry entity in this prefab (nestedRoot), or for
    // the oldest files by the nested prefab's path (nestedRoot NULL_ENTITY)
    Entity nestedRoot = NULL_ENTITY;
    std::string nestedPath;
    std::vector<PrefabInstanceData> nested;

    const PrefabInstanceData* findNested(Entity registryRoot, const std::string& path) const;
    PrefabInstanceData* findNested(Entity registryRoot, const std::string& path);
    // The nested entry for registryRoot, made when missing
    PrefabInstanceData& nestedFor(Entity registryRoot, const std::string& path);
    bool empty() const;
};

// A GameObject of an instance: PrefabEntityMember
struct PrefabEntityMember {
    Entity localEntity;     // Entity in the scene
    Entity registryEntity;  // Corresponding entity in the shared registry
};

// PrefabInstance
struct PrefabInstance {
    uint32_t instanceId;
    Entity rootEntity = NULL_ENTITY;          // Root entity of this instance in the scene
    Entity rootRegistryEntity = NULL_ENTITY;  // the prefab's root GameObject it instantiates
    // The instance's other GameObjects (the root is not one of them)
    std::vector<PrefabEntityMember> members;
    // Overrides by local entity, the root's included (see PREFABS.md for what the root
    // keeps: its name, position and rotation are never overrides)
    std::map<Entity, PrefabObjectOverrides> overrides;
    // Unity's removed GameObject overrides: registry entities taken out of this instance
    // only, each with the members its branch had then (whose ids a revert takes back;
    // empty after a reload). A Prefab GameObject is absent from the instance when it or
    // one of its registry ancestors is listed, so what the Prefab adds below a removed
    // GameObject stays out too. Members only ever hold the GameObjects present.
    std::unordered_map<Entity, std::vector<PrefabEntityMember>> removed;
    // What the scene holds for GameObjects the prefab does not have now (another branch's
    // file, a child deleted in it): written back as it was read, and applied again when they
    // return. All but `addedGameObjects`: those are in the scene, see unusedParents
    PrefabInstanceData unused;
    // The added GameObjects whose parent is one of those, below the root meanwhile, by local
    // entity: the parent and the place their entry names
    struct AddedPlace {
        Entity parentRegistryEntity;
        size_t childIndex;
    };
    std::map<Entity, AddedPlace> unusedParents;

    // Root included
    Entity getRegistryEntity(Entity localEntity) const;
    Entity getLocalEntity(Entity registryEntity) const;
    const PrefabObjectOverrides* findOverrides(Entity localEntity) const;
};

}
