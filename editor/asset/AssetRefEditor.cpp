// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AssetRefEditor.h"
#include "animation/ModelSubClips.h"
#include "particles/ParticleEffectCodec.h"
#include "particles/ParticleModules.h"

#include "DocumentFile.h"
#include "Out.h"
#include "Project.h"
#include "PrefabStage.h"
#include "asset/AssetFileWrite.h"
#include "asset/AssetRefSchema.h"
#include "asset/PathOnlyGuids.h"
#include "reload/HotReloadService.h"
#include "util/Util.h"
#include "util/EntityClipboard.h"

#include "yaml-cpp/yaml.h"
#include "asset/AssetIndex.h"
#include "util/Prefab.h"
#include "project/ProjectPrefabs.h"

#include <algorithm>
#include <functional>
#include <map>
#include <system_error>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // "a.b[2].c" -> {"a", "b[2]", "c"}
    std::vector<std::string> fieldParts(const std::string& field) {
        std::vector<std::string> parts;
        size_t begin = 0;
        while (begin <= field.size() && !field.empty()) {
            const size_t dot = field.find('.', begin);
            parts.push_back(field.substr(begin, dot == std::string::npos ? std::string::npos : dot - begin));
            if (dot == std::string::npos) break;
            begin = dot + 1;
        }
        return parts;
    }

    // "name[3]" -> name, 3; "name" -> name, -1
    std::string splitIndex(const std::string& part, long& index) {
        index = -1;
        const size_t open = part.find('[');
        if (open == std::string::npos || part.back() != ']') return part;
        index = std::strtol(part.c_str() + open + 1, nullptr, 10);
        return part.substr(0, open);
    }

    // yaml-cpp: a default YAML::Node is a defined null (truthy), and `node = other` on a bound
    // node overwrites the tree node it refers to. The finders return found/not found and bind
    // the result with reset(); the editors below rebind with reset() too.
    bool findEntityNode(const YAML::Node& list, uint64_t id, YAML::Node& out) {
        if (!list || !list.IsSequence()) return false;
        for (const YAML::Node& entity : list) {
            if (!entity.IsMap()) continue;
            if (entity["entity"] && entity["entity"].as<uint64_t>(0) == id) {
                out.reset(entity);
                return true;
            }
            if (findEntityNode(entity["children"], id, out)) return true;
            if (const YAML::Node block = entity["prefabInstance"]) {
                if (findEntityNode(block["addedGameObjects"], id, out)) return true;
            } else if (findEntityNode(entity["prefabLocalEntities"], id, out)) { // written before that block
                return true;
            }
        }
        return false;
    }

    bool findOverrideIn(const YAML::Node& overrides, const std::string& registryEntity, YAML::Node& out) {
        if (!overrides || !overrides.IsSequence()) return false;
        for (const YAML::Node& entry : overrides) {
            if (entry["registryEntity"] && entry["registryEntity"].as<std::string>() == registryEntity) {
                out.reset(entry);
                return true;
            }
        }
        return false;
    }

    bool findOverride(const YAML::Node& block, const std::string& registryEntity, YAML::Node& out) {
        if (!block || !block.IsMap()) return false;
        if (findOverrideIn(block["overrides"], registryEntity, out)) return true;
        if (const YAML::Node nested = block["nested"]) {
            for (const YAML::Node& entry : nested) {
                if (findOverride(entry, registryEntity, out)) return true;
            }
        }
        return false;
    }

    // The new value of one file of a shader reference
    void replaceShaderFile(std::string& value, std::string& guids, uint32_t ordinal, const std::string& hint, const Guid& guid) {
        std::string vert, frag;
        AssetRefSchema::shaderFiles(value, vert, frag);
        const size_t bar = guids.find('|');
        Guid vertGuid = Guid::parse(bar == std::string::npos ? guids : guids.substr(0, bar));
        Guid fragGuid = bar == std::string::npos ? Guid() : Guid::parse(guids.substr(bar + 1));
        if (hint.empty()) {
            value.clear();
            guids.clear();
            return;
        }
        if (ordinal == 0) { vert = hint; vertGuid = guid; } else { frag = hint; fragGuid = guid; }
        value = vert.empty() || frag.empty() ? hint : Util::makeCustomShader(vert, frag);
        guids = vertGuid.isNull() && fragGuid.isNull() ? std::string() : vertGuid.str() + "|" + fragGuid.str();
    }

    // Edits one field of a closed document's YAML; the new reference is project-relative
    bool editYaml(YAML::Node root, const AssetRefTarget& target, const AssetRef& newRef, const AssetIndex::Roots& roots,
                  std::string& error) {
        const size_t slash = target.locator.find('/');
        const std::string scope = target.locator.substr(0, slash);
        std::string rest = slash == std::string::npos ? std::string() : target.locator.substr(slash + 1);

        YAML::Node base;
        const AssetRefField* row = nullptr;
        if (scope.compare(0, 7, "entity:") == 0) {
            const uint64_t id = std::strtoull(scope.c_str() + 7, nullptr, 10);
            YAML::Node entity;
            bool foundEntity = findEntityNode(root["entities"], id, entity) || findEntityNode(root["members"], id, entity);
            if (!foundEntity && root["components"]) {
                entity.reset(root); // a version 1 prefab
                foundEntity = true;
            }
            if (!foundEntity) {
                error = "no GameObject " + std::to_string(id) + " in the file";
                return false;
            }
            YAML::Node components = entity["components"];
            if (rest.compare(0, 15, "prefabInstance[") == 0) {
                const size_t close = rest.find(']');
                YAML::Node entry;
                const std::string registryEntity = rest.substr(15, close - 15);
                const YAML::Node instance = entity["prefabInstance"];
                // (a file written before that block has its overrides in a list of their own)
                if (!(instance && instance.IsMap() ? findOverride(instance, registryEntity, entry) : findOverrideIn(entity["prefabOverrides"], registryEntity, entry))) {
                    error = "no override record " + rest.substr(0, close + 1);
                    return false;
                }
                components.reset(entry["components"]);
                rest = rest.substr(std::min(rest.size(), close + 2));
            }
            const size_t dot = rest.find('.');
            const std::string componentName = rest.substr(0, dot);
            ComponentType component;
            if (!AssetRefSchema::componentByName(componentName, component) || !components) {
                error = "no " + componentName + " on GameObject " + std::to_string(id);
                return false;
            }
            base.reset(components[Catalog::getComponentName(component, true)]);
            rest = dot == std::string::npos ? std::string("path") : rest.substr(dot + 1);
            row = AssetRefSchema::findRow(AssetRefScope::Component, component, rest);
        } else if (scope == "settings") {
            base.reset(root["scene"]);
            row = AssetRefSchema::findRow(AssetRefScope::SceneSettings, ComponentType::Transform, rest);
        } else if (scope == "material") {
            base.reset(root);
            row = AssetRefSchema::findRow(AssetRefScope::Material, ComponentType::MeshComponent, rest);
        } else if (scope == "scene") {
            base.reset(root);
            row = AssetRefSchema::findRow(AssetRefScope::SceneFile, ComponentType::Transform, rest);
        } else if (scope == "project") {
            base.reset(root);
            row = AssetRefSchema::findRow(AssetRefScope::Project, ComponentType::Transform, rest);
        }
        if (!row || !base || base.IsNull()) {
            error = "the field " + target.locator + " is not an asset reference of the file";
            return false;
        }
        if (row->kind == DepEdgeKind::ChildScene) {
            error = "child scenes are referenced by scene id: change them in the scene's settings";
            return false;
        }

        // to the node holding the last part
        std::vector<std::string> parts = fieldParts(rest);
        YAML::Node parent = base;
        std::string key;
        long index = -1;
        if (row->shape == AssetRefShape::PrefabRef && rest == "path") {
            parts.clear();
        }
        // an inline effect: the JSON string node (the path inside it is rewritten below)
        if (row->shape == AssetRefShape::ParticleEffect) {
            parts = {row->path};
        }
        for (size_t i = 0; i < parts.size(); i++) {
            long partIndex = -1;
            const std::string name = splitIndex(parts[i], partIndex);
            const bool last = i + 1 == parts.size();
            if (last) {
                key = name;
                index = partIndex;
                break;
            }
            const YAML::Node next = partIndex >= 0 ? parent[name][static_cast<size_t>(partIndex)] : parent[name];
            if (!next || next.IsNull()) {
                error = "the file has no " + target.locator;
                return false;
            }
            parent.reset(next);
            if (!parent) {
                error = "the file has no " + target.locator;
                return false;
            }
        }

        const AssetPathBase base_ = row->base;
        AssetPathBase hintBase = base_;
        // Lua script entries are relative to the Lua directory
        if (row->path == "scripts[].path") {
            long scriptIndex = -1;
            splitIndex(parts.empty() ? std::string() : parts[0], scriptIndex);
            if (scriptIndex >= 0 && base["scripts"][static_cast<size_t>(scriptIndex)]["type"] &&
                base["scripts"][static_cast<size_t>(scriptIndex)]["type"].as<std::string>() == "lua") {
                hintBase = AssetPathBase::Lua;
            }
        }
        const std::string hint = AssetIndex::fromProjectRelative(roots, hintBase, newRef.path);
        const bool clear = newRef.path.empty();

        switch (row->shape) {
            case AssetRefShape::Texture: {
                YAML::Node texture = index >= 0 ? parent[key][static_cast<size_t>(index)] : parent[key];
                if (clear) {
                    if (index >= 0) parent[key][static_cast<size_t>(index)] = YAML::Node(YAML::NodeType::Map);
                    else parent[key] = YAML::Node(YAML::NodeType::Map);
                    break;
                }
                if (!texture || !texture.IsMap() || !texture["textureType"]) {
                    YAML::Node fresh(YAML::NodeType::Map);
                    fresh["textureType"] = "2D";
                    fresh["source"] = "path";
                    fresh["path"] = hint;
                    if (!newRef.guid.isNull()) fresh["guid"] = newRef.guid.str();
                    if (index >= 0) parent[key][static_cast<size_t>(index)] = fresh; else parent[key] = fresh;
                    break;
                }
                if (texture["paths"] && texture["paths"].IsSequence()) {
                    texture["paths"][static_cast<size_t>(target.ordinal)] = hint;
                    YAML::Node guids = texture["guids"];
                    if (!guids || !guids.IsSequence() || guids.size() != texture["paths"].size()) {
                        guids.reset(YAML::Node(YAML::NodeType::Sequence));
                        guids.SetStyle(YAML::EmitterStyle::Flow);
                        for (size_t f = 0; f < texture["paths"].size(); f++) guids.push_back(std::string());
                    }
                    guids[static_cast<size_t>(target.ordinal)] = newRef.guid.str();
                    texture["guids"] = guids;
                } else {
                    texture["path"] = hint;
                    if (!newRef.guid.isNull()) texture["guid"] = newRef.guid.str(); else texture.remove("guid");
                }
                break;
            }
            case AssetRefShape::Asset: {
                parent[key] = hint;
                if (!newRef.guid.isNull()) parent[key + "Guid"] = newRef.guid.str(); else parent.remove(key + "Guid");
                break;
            }
            case AssetRefShape::GuidSibling: {
                parent[key] = clear ? std::string() : hint;
                if (!clear && !newRef.guid.isNull()) parent["guid"] = newRef.guid.str(); else parent.remove("guid");
                break;
            }
            case AssetRefShape::PathOnly:
            case AssetRefShape::TypedPath: {
                if (index >= 0) {
                    YAML::Node list = parent[key];
                    if (!list || !list.IsSequence() || static_cast<size_t>(index) >= list.size()) {
                        error = "the file has no " + target.locator;
                        return false;
                    }
                    const std::string value = clear ? std::string() : hint;
                    list[static_cast<size_t>(index)] = value;
                    YAML::Node guids = parent[key + "Guid"];
                    if (!guids || !guids.IsSequence() || guids.size() != list.size()) {
                        guids.reset(YAML::Node(YAML::NodeType::Sequence));
                        for (size_t i = 0; i < list.size(); i++) guids.push_back(std::string());
                    }
                    guids[static_cast<size_t>(index)] = clear || newRef.guid.isNull() ? YAML::Node(std::string()) : PathOnlyGuids::stored(newRef.guid, value, row->expected);
                    parent[key + "Guid"] = guids;
                    break;
                }
                anim::SubClipReference sub;
                const bool subClip = row->expected == AssetType::AnimationClip && parent[key] && parent[key].IsScalar() &&
                                     anim::parseSubClipReference(parent[key].as<std::string>(), sub);
                parent[key] = clear ? std::string() : subClip ? anim::formatSubClipReference(hint, sub.clip) : hint;
                if (!clear && !newRef.guid.isNull()) parent[key + "Guid"] = PathOnlyGuids::stored(newRef.guid, parent[key].as<std::string>(), row->expected);
                else parent.remove(key + "Guid");
                break;
            }
            case AssetRefShape::Shader: {
                std::string value = parent[key] ? parent[key].as<std::string>() : std::string();
                std::string guids = parent[key + "Guid"] ? parent[key + "Guid"].as<std::string>() : std::string();
                replaceShaderFile(value, guids, target.ordinal, hint, newRef.guid);
                parent[key] = value;
                if (!guids.empty()) parent[key + "Guid"] = guids; else parent.remove(key + "Guid");
                break;
            }
            case AssetRefShape::AssetList: {
                YAML::Node list = parent[key];
                if (!list || !list.IsSequence() || index < 0 || static_cast<size_t>(index) >= list.size()) {
                    error = "the file has no " + target.locator;
                    return false;
                }
                list[static_cast<size_t>(index)] = hint;
                YAML::Node guids = parent[key + "Guid"];
                if (!guids || !guids.IsSequence() || guids.size() != list.size()) {
                    guids.reset(YAML::Node(YAML::NodeType::Sequence));
                    guids.SetStyle(YAML::EmitterStyle::Flow);
                    for (size_t i = 0; i < list.size(); i++) guids.push_back(std::string());
                }
                guids[static_cast<size_t>(index)] = newRef.guid.str();
                parent[key + "Guid"] = guids;
                break;
            }
            case AssetRefShape::PrefabRef: {
                YAML::Node map = parts.empty() ? parent : (index >= 0 ? parent[key][static_cast<size_t>(index)] : parent[key]);
                if (clear) {
                    map["path"] = std::string();
                    map.remove("guid");
                } else {
                    map["path"] = hint;
                    map["guid"] = newRef.guid.str();
                    if (map["name"]) map["name"] = fs::path(hint).stem().string();
                }
                break;
            }
            case AssetRefShape::ParticleEffect: {
                // the path inside the inline effect's JSON ("inlineEffect.renderer.texture")
                const std::string prefix = row->path + ".";
                const size_t at = rest.find(prefix);
                const std::string inner = at == std::string::npos ? std::string() : rest.substr(at + prefix.size());
                YAML::Node effect = parent[key];
                if (inner.empty() || !effect || !effect.IsScalar()) {
                    error = "the file has no " + target.locator;
                    return false;
                }
                particles::ParticleEffectDocument document;
                std::vector<particles::Diagnostic> diagnostics;
                particles::ParticleEffectCodec::read(effect.as<std::string>(), document, diagnostics);
                bool rewritten = false;
                particles::ParticleModules::visitAssets(document, [&](std::string& path, std::string& guid, particles::ParticleModules::AssetKind, const std::string& field) {
                    if (field != inner) return;
                    path = hint;
                    guid = newRef.guid.isNull() ? std::string() : newRef.guid.str();
                    rewritten = true;
                });
                if (!rewritten) {
                    error = "the inline effect has no " + inner;
                    return false;
                }
                parent[key] = particles::ParticleEffectCodec::write(document);
                break;
            }
            case AssetRefShape::ClipEntry: {
                // an .anim entry takes the path and GUID; a sub-clip entry ("<model>#<clip>") its
                // new model, keeping the clip part (and no GUID)
                YAML::Node list = parent[key];
                if (!list || !list.IsSequence() || index < 0 || static_cast<size_t>(index) >= list.size()) {
                    error = "the file has no " + target.locator;
                    return false;
                }
                YAML::Node entry = list[static_cast<size_t>(index)];
                if (!entry.IsMap()) {
                    YAML::Node map(YAML::NodeType::Map);
                    map["clip"] = entry.IsScalar() ? entry.as<std::string>() : std::string();
                    list[static_cast<size_t>(index)] = map;
                    entry.reset(list[static_cast<size_t>(index)]);
                }
                const std::string clip = entry["clip"] && entry["clip"].IsScalar() ? entry["clip"].as<std::string>() : std::string();
                anim::SubClipReference sub;
                if (anim::parseSubClipReference(clip, sub)) {
                    entry["clip"] = clear ? std::string() : anim::formatSubClipReference(hint, sub.clip);
                    entry.remove("guid");
                    if (!clear && !newRef.guid.isNull()) entry["clipGuid"] = newRef.guid.str(); else entry.remove("clipGuid");
                } else {
                    entry["clip"] = clear ? std::string() : hint;
                    if (!clear && !newRef.guid.isNull()) entry["guid"] = newRef.guid.str(); else entry.remove("guid");
                }
                break;
            }
            case AssetRefShape::ScriptProperty: {
                YAML::Node property = parent[key][static_cast<size_t>(std::max(index, 0L))];
                YAML::Node value(YAML::NodeType::Map);
                if (!clear) {
                    if (!newRef.guid.isNull()) value["guid"] = newRef.guid.str();
                    value["path"] = hint;
                }
                // an element of a List: "properties[2][1]"
                const size_t element = rest.rfind("][");
                if (element == std::string::npos) {
                    property["value"] = value;
                    break;
                }
                YAML::Node list = property["value"];
                const size_t at = static_cast<size_t>(std::strtoul(rest.c_str() + element + 2, nullptr, 10));
                if (!list || !list.IsSequence() || at >= list.size()) {
                    error = "the file has no " + target.locator;
                    return false;
                }
                list[at] = value;
                break;
            }
        }
        return true;
    }

    // The loaded document a file is, if any: a scene, a prefab stage, a prefab asset
    struct LoadedOwner {
        SceneProject* scene = nullptr;
        Prefab* prefab = nullptr;
        EntityRegistry* registry() const { return scene ? scene->scene : prefab ? prefab->registry.get() : nullptr; }
    };

    LoadedOwner findLoaded(Project& project, const std::string& owner) {
        LoadedOwner loaded;
        for (SceneProject* sceneProject : project.getScenesAndPrefabStages()) {
            if (!sceneProject->scene) continue;
            const PrefabStage* stage = project.prefabs().getPrefabStage(sceneProject->id);
            const fs::path path = stage ? stage->assetPath : sceneProject->filepath;
            if (!path.empty() && project.normalizeToProjectRelative(path).generic_string() == owner) {
                loaded.scene = sceneProject;
                return loaded;
            }
        }
        if (Util::isPrefabFile(owner)) {
            Prefab* prefab = project.prefabs().getPrefab(fs::path(owner));
            if (prefab && prefab->registry) loaded.prefab = prefab;
        }
        return loaded;
    }

    const ShaderType defaultShaderTypes[5] = {ShaderType::MESH, ShaderType::UI, ShaderType::SKYBOX, ShaderType::POINTS, ShaderType::LINES};

    // Sets the fields of a loaded document, after a snapshot of what they are in (the
    // components touched, the scene settings) for the undo
    bool editMemory(Project& project, const LoadedOwner& loaded, const std::vector<AssetRefTarget>& targets,
                    const AssetRef& newRef, AssetRefEditor::Undo& undo, std::string& error) {
        EntityRegistry* registry = loaded.registry();
        undo.wasModified = loaded.scene ? loaded.scene->isModified : loaded.prefab->isModified;
        undo.diskSha1 = loaded.scene ? loaded.scene->diskSha1 : loaded.prefab->diskSha1;
        for (const AssetRefTarget& target : targets) {
            const FieldLocatorParts parts = parseFieldLocator(target.locator);
            if (parts.hasEntity) {
                ComponentType type;
                if (!AssetRefSchema::componentByName(parts.component, type)) {
                    error = "no field " + target.locator + " in " + target.owner;
                    return false;
                }
                const Entity entity = static_cast<Entity>(parts.entity);
                const bool captured = std::any_of(undo.components.begin(), undo.components.end(), [&](const AssetRefEditor::ComponentSnapshot& snapshot) {
                    return snapshot.entity == entity && snapshot.type == type;
                });
                if (!captured) {
                    undo.components.push_back({entity, type, EntityClipboard::encodeComponent(registry, entity, type)});
                }
            } else if (parts.scope == "settings" && loaded.scene && loaded.scene->scene && !undo.hasSettings) {
                Scene* scene = loaded.scene->scene;
                undo.hasSettings = true;
                for (int i = 0; i < 5; i++) undo.defaultShaders[i] = scene->getDefaultShaderRef(defaultShaderTypes[i]);
                undo.passes = scene->getPostProcessPasses();
                undo.postProcessing = scene->getPostProcessing();
            }
        }

        const AssetIndex::Roots roots = project.getAssetRoots();
        std::vector<bool> done(targets.size(), false);
        auto visitor = [&](AssetRef& ref, const AssetRefSite& site, const std::string& scope) {
            const std::string locator = site.locator(scope);
            for (size_t i = 0; i < targets.size(); i++) {
                if (done[i] || targets[i].locator != locator || targets[i].ordinal != site.ordinal) continue;
                done[i] = true;
                ref = newRef.path.empty() ? AssetRef()
                    : AssetRef(AssetIndex::fromProjectRelative(roots, site.base, newRef.path), newRef.guid);
            }
        };
        AssetRefSchema::forEachAssetRef(*registry, [&](AssetRef& ref, const AssetRefSite& site) { visitor(ref, site, std::string()); });
        if (loaded.scene && loaded.scene->scene) {
            AssetRefSchema::forEachSceneSettingsRef(*loaded.scene->scene, [&](AssetRef& ref, const AssetRefSite& site) { visitor(ref, site, "settings"); });
        }
        for (size_t i = 0; i < targets.size(); i++) {
            if (!done[i]) {
                error = "no field " + targets[i].locator + " in " + targets[i].owner;
                return false;
            }
        }
        if (loaded.scene) {
            loaded.scene->isModified = true;
            loaded.scene->needUpdateRender = true;
        }
        if (loaded.prefab) {
            loaded.prefab->isModified = true;
        }
        return true;
    }

    void restoreMemory(const LoadedOwner& loaded, const AssetRefEditor::Undo& undo) {
        EntityRegistry* registry = loaded.registry();
        for (auto it = undo.components.rbegin(); it != undo.components.rend(); ++it) {
            if (it->before.IsMap()) {
                EntityClipboard::applyComponentValue(registry, it->entity, it->type, it->before);
            }
        }
        if (undo.hasSettings && loaded.scene && loaded.scene->scene) {
            Scene* scene = loaded.scene->scene;
            for (int i = 0; i < 5; i++) scene->setDefaultShaderRef(defaultShaderTypes[i], undo.defaultShaders[i]);
            scene->setPostProcessPasses(undo.passes);
            scene->setPostProcessing(undo.postProcessing);
        }
        // (saved since the edit: its file holds the edit, the document does not any more)
        if (loaded.scene) {
            loaded.scene->isModified = undo.wasModified || loaded.scene->diskSha1 != undo.diskSha1;
            loaded.scene->needUpdateRender = true;
        }
        if (loaded.prefab) {
            loaded.prefab->isModified = undo.wasModified || loaded.prefab->diskSha1 != undo.diskSha1;
            // (unmodified again, but no longer what whoever read it since the edit saw)
            loaded.prefab->contentVersion++;
        }
    }

    // A closed file read, edited and written back. One that changes meanwhile is read again and edited as
    // it is now; when it never stops, nothing is written and `error` names it. `before`, `after`: its bytes.
    // `edit` returns false to leave the file as it is
    bool editClosedFile(const fs::path& full, const std::string& name, std::string& before, std::string& after, std::string& error,
                        const std::function<bool(YAML::Node& root)>& edit) {
        constexpr int ATTEMPTS = 5;
        for (int attempt = 0; attempt < ATTEMPTS; attempt++) {
            const assetio::ReadStamp read = assetio::stampOf(full);
            if (!assetio::readFile(full, before)) {
                error = "cannot read " + name;
                return false;
            }
            try {
                YAML::Node root = YAML::Load(before);
                if (!edit(root)) return false;
                after = YAML::Dump(root) + "\n";
            } catch (const std::exception& e) {
                error = name + ": " + e.what();
                return false;
            }
            bool superseded = false;
            std::string why;
            if (assetio::rewriteFile(full, after, assetio::Durability::Document, read, &superseded, &why, &before)) return true;
            if (!superseded) {
                error = "Couldn't save \"" + name + "\": " + why;
                return false;
            }
        }
        error = "\"" + name + "\" was not written: another program kept changing it";
        return false;
    }

    // Where the closed file of an edit is now, project-relative: where it was, or where its asset was moved
    // to since; "" when it is gone
    std::string closedFileNow(const Project& project, const AssetRefEditor::Undo& entry) {
        std::error_code ec;
        if (fs::is_regular_file(project.getProjectPath() / entry.owner, ec)) return entry.owner;
        const std::string moved = entry.guid.isNull() ? std::string() : project.getAssetDatabase().getPath(entry.guid).generic_string();
        return !moved.empty() && fs::is_regular_file(project.getProjectPath() / moved, ec) ? moved : std::string();
    }

    void extractRefs(const YAML::Node& root, const std::string& file, const AssetRefEmitter& emit) {
        if (file == "project.yaml") AssetRefSchema::extractProjectRefs(root, emit);
        else if (Util::isMaterialFile(file)) AssetRefSchema::extractMaterialFileRefs(root, emit);
        else AssetRefSchema::extractDocumentRefs(root, Util::isPrefabFile(file), emit);
    }

    // What the edited fields hold in these bytes of the file; empty where there is none
    std::vector<AssetRef> refsOf(const std::string& bytes, const AssetRefEditor::Undo& entry) {
        std::vector<AssetRef> refs(entry.targets.size());
        try {
            extractRefs(YAML::Load(bytes), entry.owner, [&](const AssetRefFound& found) {
                const std::string locator = found.site.locator(found.scope);
                for (size_t i = 0; i < entry.targets.size(); i++) {
                    if (entry.targets[i].locator == locator && entry.targets[i].ordinal == found.site.ordinal) refs[i] = found.ref;
                }
            });
        } catch (const std::exception&) {
            // no YAML: the edit says so
        }
        return refs;
    }

}

bool AssetRefEditor::apply(Project& project, const std::vector<AssetRefTarget>& targets, const AssetRef& newRef,
                           std::vector<Undo>& undo, std::vector<std::string>& filesWritten, std::string& error, bool leaveFiles) {
    std::map<std::string, std::vector<AssetRefTarget>> byOwner;
    for (const AssetRefTarget& target : targets) {
        byOwner[target.owner].push_back(target);
    }
    const auto giveUp = [&]() {
        const std::string left = revert(project, undo);
        if (!left.empty()) error += "; " + left;
        undo.clear();
        return false;
    };
    const AssetIndex::Roots roots = project.getAssetRoots();
    for (const auto& [owner, ownerTargets] : byOwner) {
        Undo entry;
        entry.owner = owner;
        const LoadedOwner loaded = findLoaded(project, owner);
        if (loaded.registry()) {
            if (!editMemory(project, loaded, ownerTargets, newRef, entry, error)) {
                restoreMemory(loaded, entry);
                return giveUp();
            }
            undo.push_back(std::move(entry));
            continue;
        }
        if (leaveFiles) continue;
        const fs::path full = project.getProjectPath() / owner;
        entry.closedFile = true;
        entry.targets = ownerTargets;
        entry.guid = project.getAssetDatabase().getAssetGuid(owner);
        const bool saved = editClosedFile(full, owner, entry.bytes, entry.written, error, [&](YAML::Node& root) {
            for (const AssetRefTarget& target : ownerTargets) {
                if (!editYaml(root, target, newRef, roots, error)) {
                    error = owner + ": " + error;
                    return false;
                }
            }
            return true;
        });
        if (!saved) return giveUp();
        filesWritten.push_back(owner);
        project.getAssetDatabase().importAssets(full);
        project.getAssetIndex().updateReferrer(owner);
        undo.push_back(std::move(entry));
    }
    return true;
}

std::string AssetRefEditor::revert(Project& project, const std::vector<Undo>& undo, bool overChanged, bool leaveFiles) {
    std::string problems;
    const auto problem = [&problems](const std::string& text) { problems += (problems.empty() ? "" : "; ") + text; };
    for (auto it = undo.rbegin(); it != undo.rend(); ++it) {
        const Undo& entry = *it;
        if (!entry.closedFile) {
            const LoadedOwner loaded = findLoaded(project, entry.owner);
            if (loaded.registry()) restoreMemory(loaded, entry);
            else Out::info("\"%s\" was closed since: its references are not put back", entry.owner.c_str());
            continue;
        }
        if (leaveFiles) continue;
        const std::string owner = closedFileNow(project, entry);
        if (owner.empty()) {
            Out::info("\"%s\" was deleted since: its references are not put back", entry.owner.c_str());
            continue;
        }
        const fs::path full = project.getProjectPath() / owner;
        const assetio::ReadStamp read = assetio::stampOf(full);
        std::string now, error;
        bool superseded = false;
        if (!assetio::readFile(full, now)) {
            problem("cannot read " + owner);
            continue;
        }
        if (!overChanged && now != entry.written && !assetio::madeByOwnWrites(DocumentFiles::sha1(now), DocumentFiles::sha1(entry.written))) {
            superseded = true;
        }
        if (superseded || !assetio::rewriteFile(full, entry.bytes, assetio::Durability::Document, read, &superseded, &error, &now)) {
            problem(superseded ? "\"" + owner + "\" changed on disk meanwhile and was left as it is"
                               : "couldn't restore \"" + owner + "\": " + error);
            continue;
        }
        project.getAssetDatabase().importAssets(full);
        project.getAssetIndex().updateReferrer(owner);
        // opened since the edit: a scene or Prefab Mode offers Reload / Keep Mine; a loaded prefab, the one
        // under Prefab Mode too, is read again unless it has unsaved changes
        if (const LoadedOwner loaded = findLoaded(project, owner); loaded.scene) {
            HotReloadService::get().noteExternalChange(loaded.scene->id);
            // (one without changes takes the file in the next frame, and nothing is asked)
            if (PrefabStage* stage = project.prefabs().getPrefabStage(loaded.scene->id)) stage->lastSyncCheck = {};
        }
        if (Util::isPrefabFile(owner)) project.prefabs().followPrefabFile(owner);
    }
    return problems;
}

std::vector<StepFile> AssetRefEditor::undoFiles(const Project& project, const std::vector<Undo>& undo) {
    std::vector<StepFile> files;
    for (const Undo& entry : undo) {
        if (!entry.closedFile) continue;
        const std::string owner = closedFileNow(project, entry);
        if (!owner.empty()) files.push_back({project.getProjectPath() / owner, stepText(entry.written), stepText(entry.bytes)});
    }
    return files;
}

std::vector<StepFile> AssetRefEditor::redoFiles(const Project& project, const std::vector<Undo>& undone) {
    std::vector<StepFile> files;
    for (const Undo& entry : undone) {
        if (!entry.closedFile) continue;
        StepFile file;
        file.path = project.getProjectPath() / entry.owner;
        std::string now;
        // (one that is gone or does not read: the edit says so)
        if (!assetio::readFile(file.path, now)) continue;
        file.changed = false;
        if (now != entry.bytes && now != entry.written) {
            const std::vector<AssetRef> held = refsOf(now, entry), before = refsOf(entry.bytes, entry), after = refsOf(entry.written, entry);
            for (size_t i = 0; i < entry.targets.size(); i++) {
                if (held[i] != before[i] && held[i] != after[i]) file.changed = true;
            }
        }
        files.push_back(std::move(file));
    }
    return files;
}

bool AssetRefEditor::migrateFile(Project& project, const std::string& relativePath, bool& written, std::string& error) {
    written = false;
    error.clear();
    const fs::path full = project.getProjectPath() / relativePath;
    const AssetIndex::Roots roots = project.getAssetRoots();
    std::string before, after;
    const bool saved = editClosedFile(full, relativePath, before, after, error, [&](YAML::Node& root) {
        std::vector<std::pair<AssetRefTarget, AssetRef>> updates;
        extractRefs(root, relativePath, [&](const AssetRefFound& found) {
            if (found.sceneId != 0 || found.site.kind == DepEdgeKind::ChildScene) return;
            const std::string hint = AssetIndex::toProjectRelative(roots, found.site.base, found.ref.path);
            const AssetDatabase::Resolution resolved = project.getAssetDatabase().resolve(
                found.ref.guid, hint, found.site.expected, found.site.expected != AssetType::Prefab);
            if (!resolved.found() || resolved.by == AssetDatabase::ResolvedBy::PathFallback) return;
            const bool needsGuid = found.ref.guid.isNull();
            const bool staleHint = hint != resolved.path;
            if (!needsGuid && !staleHint) return;
            // a reference by a former GUID keeps it: the redirect is what makes it resolve
            const Guid guid = resolved.by == AssetDatabase::ResolvedBy::Former ? found.ref.guid : resolved.guidToHold();
            updates.push_back({{relativePath, found.site.locator(found.scope), found.site.ordinal}, AssetRef(resolved.path, guid)});
        });
        for (const auto& [target, ref] : updates) {
            if (!editYaml(root, target, ref, roots, error)) {
                error = relativePath + ": " + error;
                return false;
            }
        }
        return !updates.empty();
    });
    // (nothing to update: the file stays as it is)
    if (!saved) return error.empty();
    written = after != before;
    if (written) {
        project.getAssetDatabase().importAssets(full);
        project.getAssetIndex().updateReferrer(relativePath);
    }
    return true;
}
