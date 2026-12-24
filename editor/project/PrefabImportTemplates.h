// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A prefab asset's GameObjects as an import makes them, decoded once (#1443). An instance's
// GameObjects are the asset's encoded and decoded again, which is no plain copy: the encode leaves
// runtime fields and generated geometry out, the decode sets defaults and sanitises. So each asset
// GameObject goes through both once, and every instance gets copies of the decoded components.
//
// What a copy could not make the same keeps the decode, once an instance: a component type nobody
// audited (copiesDecodedValue), a texture held by its pixels or its id, and the whole GameObject
// when it holds data this editor cannot read or its decode reports an issue (StreamPreserved.h).

#pragma once

#include "ecs/Entity.h"
#include "registry/EntityRegistry.h"
#include "reflect/Reflect.h"
#include "util/Prefab.h"
#include "yaml-cpp/yaml.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace jasperengine::editor {

    namespace prefabinternal {
        struct ScratchEntity;
    }

    class PrefabImportTemplates {
    public:
        PrefabImportTemplates();
        ~PrefabImportTemplates();

        struct Component {
            const reflect::ComponentDesc* desc = nullptr;
            // as decoded for a GameObject that has none; empty: decoded from `node` each time
            reflect::Value value;
            // {key: value}, kept where something decodes it: no value, or the asset's root (whose
            // components decode over what an instance's root has)
            YAML::Node node;
        };

        struct Object {
            Entity registryEntity = NULL_ENTITY;
            // the root of a nested instance: its registry children are what the asset adds to that one
            bool nestedRoot = false;
            // false: decoded whole from `node` for every instance
            bool plain = false;
            // false: nothing in it names a GameObject, so an instance has nothing to make local
            bool references = true;
            std::vector<Component> components;   // plain ones, in serialization order
            YAML::Node node;                     // the others: the GameObject's node, without children

            const Component* find(ComponentType type) const;
        };

        using Children = std::unordered_map<Entity, std::vector<Entity>>;

        // One prefab's, made as they are asked for. Held by who uses it: a change of the asset makes
        // the next forAsset give another
        class Asset {
        public:
            explicit Asset(const Prefab& prefab): registry(prefab.registry.get()), root(prefab.root) {}
            const Object& object(Entity registryEntity);
            bool has(Entity registryEntity) const { return objects.count(registryEntity) != 0; }
            // the GameObjects of a branch by parent, in Transform order (Stream::encodeEntity's walk)
            const Children& branch(Entity top);
            // A new GameObject of `scene` from one of these, without its children: Stream::decodeEntity
            // of its node. `local`: the id it takes when free, NULL_ENTITY for a new one
            Entity create(const Object& object, Entity local, EntityRegistry* scene, std::vector<Entity>& tracked, Entity parent) const;

        private:
            const EntityRegistry* registry;
            Entity root;
            std::unordered_map<Entity, std::unique_ptr<Object>> objects;
            std::unordered_map<Entity, Children> branches;
        };

        // The templates of a prefab as it is now. assetsVersion (AssetDatabase::getVersion): the decode
        // turns a reference's GUID into the asset's path of now
        std::shared_ptr<Asset> forAsset(const std::filesystem::path& path, const Prefab& prefab, uint64_t assetsVersion);
        // the one of a registry, nullptr when nothing imported it yet
        std::shared_ptr<Asset> find(const EntityRegistry* registry) const;
        // times a prefab had changed since its templates were made
        unsigned getRestarts(const std::filesystem::path& path) const;

        // a GameObject with nothing, in a registry of its own, valid until the next call
        prefabinternal::ScratchEntity& emptyScratch();

        // Adds the components of `object` that `wanted` takes to a GameObject that has none of them
        static void addComponents(const Object& object, EntityRegistry* target, Entity entity, Entity parent,
            const std::function<bool(ComponentType)>& wanted = {});
        // One onto a GameObject of an instance, over what it has
        static void applyComponent(const Component& component, EntityRegistry* target, Entity entity, Entity parent);

        // Whether a copy of a component's decoded value is the same as decoding it again: the decode
        // reads the node alone and the value shares nothing that changes. False for a type not listed
        static bool copiesDecodedValue(ComponentType type);

        // Imports on this thread use these while it lives; without one, each outermost import its own
        class Use {
        public:
            explicit Use(PrefabImportTemplates& templates);
            ~Use();
            Use(const Use&) = delete;
            Use& operator=(const Use&) = delete;
        private:
            PrefabImportTemplates* previous;
        };
        static PrefabImportTemplates* current();
        // Tests compare with an import that encodes and decodes every instance
        static bool isOff() { return off; }

    private:
        friend class PrefabImportTemplatesTestAccess;
        static bool off;

        struct Entry {
            const Prefab* prefab = nullptr;
            const EntityRegistry* registry = nullptr;
            uint64_t modifiedSets = 0;
            uint64_t contentVersion = 0;
            uint64_t assetsVersion = 0;
            std::string diskSha1;   // a prefab loaded again can get the same address and counts
            std::shared_ptr<Asset> asset;
            unsigned restarts = 0;
        };
        std::map<std::filesystem::path, Entry> entries;
        std::unique_ptr<prefabinternal::ScratchEntity> scratch;
    };

}
