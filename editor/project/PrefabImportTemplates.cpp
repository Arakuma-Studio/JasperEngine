// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "PrefabImportTemplates.h"

#include "Catalog.h"
#include "EditorHost.h"
#include "LoadReport.h"
#include "ProjectPrefabInternal.h"
#include "Stream.h"
#include "StreamPreserved.h"
#include "StreamSchema.h"
#include "component/PrefabComponent.h"
#include "component/Transform.h"
#include "script/ScriptProperty.h"
#include "util/CameraTextureLink.h"
#include "util/ProjectUtils.h"

#include <stdexcept>
#include <utility>

using namespace jasperengine;

namespace jasperengine::editor {

    bool PrefabImportTemplates::off = false;

    namespace {

        thread_local PrefabImportTemplates* currentTemplates = nullptr;

        // A texture held by its pixels or its id: the pixels are in a pool, shared by id
        bool holdsPooledTexture(const YAML::Node& node) {
            if (node.IsMap()) {
                if (const YAML::Node source = node["source"]; source && source.IsScalar() && node["textureType"] &&
                        (source.Scalar() == "data" || source.Scalar() == "id")) {
                    return true;
                }
                for (YAML::const_iterator entry = node.begin(); entry != node.end(); ++entry) {
                    if (holdsPooledTexture(entry->second)) return true;
                }
            } else if (node.IsSequence()) {
                for (YAML::const_iterator item = node.begin(); item != node.end(); ++item) {
                    if (holdsPooledTexture(*item)) return true;
                }
            }
            return false;
        }

        bool canCopy(ComponentType type, const YAML::Node& node) {
            if (!PrefabImportTemplates::copiesDecodedValue(type)) {
                return false;
            }
            // a sheet's frame is looked up in the sheet as it is loaded now
            if (type == ComponentType::SpriteComponent && node["sheet"]) {
                return false;
            }
            return !holdsPooledTexture(node);
        }

        // What Project::remapEntityProperties would change: any of the asset's ids, a link to another
        // scene's GameObject, a texture showing a camera
        bool namesAGameObject(const PropertyData& property) {
            if (!property.ref) {
                return false;
            }
            switch (property.type) {
                case PropertyType::Entity:
                    return *static_cast<const Entity*>(property.ref) != NULL_ENTITY;
                case PropertyType::EntityReference: {
                    const EntityReference* reference = static_cast<const EntityReference*>(property.ref);
                    return reference->entity != NULL_ENTITY || reference->sceneId != 0;
                }
                case PropertyType::Texture:
                    return CameraTextureLink::parseLink(static_cast<const Texture*>(property.ref)->getId()) != NULL_ENTITY;
                default:
                    return false;
            }
        }

        bool namesAGameObject(EntityRegistry* registry, Entity entity) {
            for (ComponentType type : Catalog::findComponents(registry, entity)) {
                if (!Catalog::mayHoldReferences(registry, entity, type, true, true)) {
                    continue;
                }
                for (const auto& [name, property] : Catalog::findEntityProperties(registry, entity, type)) {
                    if (namesAGameObject(property)) return true;
                }
            }
            return false;
        }

        YAML::Node single(const char* key, const YAML::Node& value) {
            YAML::Node node(YAML::NodeType::Map);
            node[key] = YAML::Clone(value);   // its own memory: the GameObject's node goes
            return node;
        }

    }

    bool PrefabImportTemplates::copiesDecodedValue(ComponentType type) {
        // Audited: its codec reads only the node (and, for a new component, nothing of its GameObject
        // that differs between instances), it makes no object the component points to, and its
        // pointers and subscriptions are empty until a system runs. A type added to the engine is
        // decoded until someone checks that and lists it (PrefabImportTemplatesTest)
        switch (type) {
            case ComponentType::Transform:
            case ComponentType::ScriptComponent:
            case ComponentType::MeshComponent:
            case ComponentType::LightComponent:
            case ComponentType::UIComponent:
            case ComponentType::RectTransformComponent:
            case ComponentType::RigidbodyComponent:
            case ComponentType::PrefabComponent:
            case ComponentType::ButtonComponent:
            case ComponentType::ImageComponent:
            case ComponentType::PanelComponent:
            case ComponentType::TextComponent:
            case ComponentType::LayoutGroupComponent:
            case ComponentType::SpriteComponent:
                return true;
            default:
                return false;
        }
    }

    const PrefabImportTemplates::Component* PrefabImportTemplates::Object::find(ComponentType type) const {
        for (const Component& component : components) {
            if (component.desc->type == type) return &component;
        }
        return nullptr;
    }

    const PrefabImportTemplates::Object& PrefabImportTemplates::Asset::object(Entity registryEntity) {
        std::unique_ptr<Object>& slot = objects[registryEntity];
        if (slot) {
            return *slot;
        }
        auto object = std::make_unique<Object>();
        object->registryEntity = registryEntity;
        const Signature signature = registry->getSignature(registryEntity);
        object->nestedRoot = signature.test(registry->getComponentId<PrefabComponent>());
        const YAML::Node encoded = Stream::encodeComponents(registryEntity, registry, signature);

        const PreservedStore* preserved = findPreservedStore(registry);
        bool plain = !off && !(preserved && preserved->find(registryEntity));
        if (plain && encoded.IsMap()) {
            // decoded on a GameObject of its own, in a registry with nothing else: what the decoders
            // of a new component read of theirs (a body its scale) is there
            EntityRegistry scratch;
            const Entity entity = scratch.createUserEntity();
            LoadReport report;
            ScopedLoadReport reportScope(report);
            try {
                for (const reflect::ComponentDesc* desc : reflect::serializationOrder()) {
                    const YAML::Node value = encoded[desc->key];
                    if (!value) {
                        continue;
                    }
                    Component component;
                    component.desc = desc;
                    const bool copied = canCopy(desc->type, value);
                    StreamLoad::decodeComponent(desc->type, entity, &scratch, encoded, [&](const YAML::Node& node) {
                        reflect::Value decoded = Stream::decodeNewComponent(*desc, entity, &scratch, node);
                        if (copied) {
                            component.value = decoded;
                        }
                        Stream::addDecodedComponent(*desc, entity, NULL_ENTITY, &scratch, decoded.get());
                    });
                    if (!copied || registryEntity == root) {
                        component.node = single(desc->key, value);
                    }
                    object->components.push_back(std::move(component));
                }
            } catch (const std::exception&) {
                plain = false;   // thrown again, with the instance's GameObject named, where one decodes it
            }
            const PreservedStore* kept = findPreservedStore(&scratch);
            plain = plain && report.issues.empty() && !(kept && kept->find(entity));
            object->references = !plain || namesAGameObject(&scratch, entity);
        }
        object->plain = plain;
        if (!plain) {
            object->components.clear();
            YAML::Node node;
            node["type"] = "Entity";
            node["name"] = registry->getEntityName(registryEntity);
            if (encoded.IsMap() && encoded.size() > 0) {
                node["components"] = encoded;
            }
            StreamSave::applyRootKeys(registry, registryEntity, node);
            object->node = node;
        }
        slot = std::move(object);
        return *slot;
    }

    const PrefabImportTemplates::Children& PrefabImportTemplates::Asset::branch(Entity top) {
        const auto [it, added] = branches.try_emplace(top);
        Children& children = it->second;
        if (!added) {
            return children;
        }
        children.try_emplace(top);
        if (!registry->getSignature(top).test(registry->getComponentId<Transform>())) {
            return children;
        }
        auto transforms = registry->getComponentArray<Transform>();
        for (size_t i = transforms->getIndex(top) + 1; i < transforms->size(); i++) {
            auto parent = children.find(transforms->getComponentFromIndex(i).parent);
            if (parent == children.end()) {
                break;   // past the branch
            }
            const Entity entity = transforms->getEntity(i);
            parent->second.push_back(entity);
            children.try_emplace(entity);
        }
        return children;
    }

    Entity PrefabImportTemplates::Asset::create(const Object& object, Entity local, EntityRegistry* scene, std::vector<Entity>& tracked,
            Entity parent) const {
        getEditorHost().reportLoadingProgress();
        Entity entity = local;
        if (entity == NULL_ENTITY || !scene->recreateEntity(entity)) {
            entity = scene->createUserEntity();
        }
        tracked.push_back(entity);
        const std::string name = registry->getEntityName(object.registryEntity);
        scene->setEntityName(entity, name);
        scene->setEntityActive(entity, registry->isEntityActive(object.registryEntity));
        scene->setEntityTag(entity, registry->getEntityTag(object.registryEntity));
        scene->setEntityLayer(entity, registry->getEntityLayer(object.registryEntity));
        // the id may have been another GameObject's
        preservedStore(scene).reset(entity);
        StreamLoad::EntityScope scope(scene, entity);
        try {
            if (object.plain) {
                addComponents(object, scene, entity, parent);
            } else if (const YAML::Node components = object.node["components"]) {
                Stream::decodeComponents(entity, parent, scene, components);
            }
        } catch (const std::exception& e) {
            throw std::runtime_error("entity '" + name + "' (id " + std::to_string(entity) + "): " + e.what());
        }
        if (!object.plain) {
            StreamLoad::preserveRootKeys(scene, entity, object.node, RootKind::Entity);
        }
        return entity;
    }

    void PrefabImportTemplates::addComponents(const Object& object, EntityRegistry* target, Entity entity, Entity parent,
            const std::function<bool(ComponentType)>& wanted) {
        for (const Component& component : object.components) {
            if (wanted && !wanted(component.desc->type)) {
                continue;
            }
            if (component.value.empty()) {
                Stream::decodeComponents(entity, parent, target, component.node);
                continue;
            }
            reflect::Value value(component.value);
            Stream::addDecodedComponent(*component.desc, entity, parent, target, value.get());
        }
    }

    void PrefabImportTemplates::applyComponent(const Component& component, EntityRegistry* target, Entity entity, Entity parent) {
        const ComponentType type = component.desc->type;
        // (a UI and a body are decoded by what else their GameObject has, here already there)
        if (component.value.empty() || type == ComponentType::UIComponent || type == ComponentType::RigidbodyComponent ||
                target->getSignature(entity).test(component.desc->componentId(target))) {
            Stream::decodeComponents(entity, parent, target, component.node);
            return;
        }
        preservedStore(target).resetComponent(entity, component.desc->key);
        reflect::Value value(component.value);
        Stream::addDecodedComponent(*component.desc, entity, parent, target, value.get());
    }

    PrefabImportTemplates::PrefabImportTemplates() = default;
    PrefabImportTemplates::~PrefabImportTemplates() = default;

    prefabinternal::ScratchEntity& PrefabImportTemplates::emptyScratch() {
        if (scratch) scratch->reset();
        else scratch = std::make_unique<prefabinternal::ScratchEntity>();
        return *scratch;
    }

    std::shared_ptr<PrefabImportTemplates::Asset> PrefabImportTemplates::forAsset(const std::filesystem::path& path, const Prefab& prefab,
            uint64_t assetsVersion) {
        Entry& entry = entries[path];
        const bool same = entry.asset && !off && entry.prefab == &prefab && entry.registry == prefab.registry.get() &&
            entry.modifiedSets == prefab.isModified.setCount() && entry.contentVersion == prefab.contentVersion &&
            entry.assetsVersion == assetsVersion && entry.diskSha1 == prefab.diskSha1;
        if (!same) {
            entry = {&prefab, prefab.registry.get(), prefab.isModified.setCount(), prefab.contentVersion, assetsVersion, prefab.diskSha1,
                     std::make_shared<Asset>(prefab), entry.asset ? entry.restarts + 1 : 0};
        }
        return entry.asset;
    }

    std::shared_ptr<PrefabImportTemplates::Asset> PrefabImportTemplates::find(const EntityRegistry* registry) const {
        for (const auto& [path, entry] : entries) {
            if (entry.registry == registry) return entry.asset;
        }
        return nullptr;
    }

    unsigned PrefabImportTemplates::getRestarts(const std::filesystem::path& path) const {
        const auto entry = entries.find(path);
        return entry != entries.end() ? entry->second.restarts : 0;
    }

    PrefabImportTemplates::Use::Use(PrefabImportTemplates& templates): previous(currentTemplates) {
        currentTemplates = &templates;
    }

    PrefabImportTemplates::Use::~Use() {
        currentTemplates = previous;
    }

    PrefabImportTemplates* PrefabImportTemplates::current() {
        return currentTemplates;
    }

}
