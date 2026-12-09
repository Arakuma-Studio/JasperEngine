// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "preset/Preset.h"

#include "Out.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "command/type/ComponentValuesCmd.h"
#include "reflect/Reflect.h"
#include "util/EntityClipboard.h"
#include "util/FileUtils.h"
#include "util/ProjectFileWrites.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // components whose values are no settings a preset can carry: a prefab instance's link, and a
    // Model, whose values load a file into the GameObject's hierarchy
    std::string presetRefusal(ComponentType type) {
        if (type == ComponentType::PrefabComponent) return "a Prefab instance's link is no setting a preset can hold";
        if (type == ComponentType::ModelComponent) return "a Model loads its file into the GameObject: set its import settings instead";
        return std::string();
    }

    std::string presetLower(std::string text) {
        for (char& c : text) c = (char)std::tolower((unsigned char)c);
        return text;
    }

    bool presetGlob(const char* pattern, const char* text) {
        if (*pattern == '\0') return *text == '\0';
        if (*pattern == '*') return presetGlob(pattern + 1, text) || (*text != '\0' && presetGlob(pattern, text + 1));
        if (*text == '\0') return false;
        return (*pattern == '?' || *pattern == *text) && presetGlob(pattern + 1, text + 1);
    }

    // the component type of a preset file, cached by its size and time (the Presets popup lists them)
    struct PresetTypeCache {
        std::map<std::string, std::pair<std::pair<uintmax_t, int64_t>, int>> types;
    };

    PresetTypeCache& presetTypeCache() {
        static PresetTypeCache cache;
        return cache;
    }

}

std::string presets::componentKey(ComponentType type) {
    const reflect::ComponentDesc* desc = reflect::find(type);
    return desc ? std::string(desc->key) : Catalog::getComponentName(type, true);
}

bool presets::componentFromName(const std::string& name, ComponentType& out) {
    if (const reflect::ComponentDesc* desc = reflect::findByKey(name)) {
        out = desc->type;
        return true;
    }
    for (const reflect::ComponentDesc* desc : reflect::all()) {
        if (desc && presetLower(desc->displayName) == presetLower(name)) {
            out = desc->type;
            return true;
        }
    }
    return false;
}

std::string presets::componentLabel(ComponentType type) {
    return Catalog::getComponentDisplayName(type);
}

std::vector<std::string> presets::propertyNames(ComponentType type) {
    std::vector<std::string> names;
    if (const reflect::ComponentDesc* desc = reflect::find(type)) {
        for (const reflect::FieldDesc& field : desc->body.fields) names.push_back(field.name);
    }
    return names;
}

bool presets::checkProperties(ComponentType type, const std::vector<std::string>& names, std::string& error) {
    const std::vector<std::string> known = propertyNames(type);
    for (const std::string& name : names) {
        if (std::find(known.begin(), known.end(), name) != known.end()) continue;
        std::string list;
        for (const std::string& property : known) list += (list.empty() ? "" : ", ") + property;
        error = "\"" + name + "\" is no property of " + componentLabel(type) + "; its properties: " + (list.empty() ? std::string("none") : list);
        return false;
    }
    return true;
}

bool presets::parse(const std::string& text, Preset& out, std::string& error) {
    YAML::Node root;
    try {
        root = YAML::Load(text);
    } catch (const std::exception& e) {
        error = std::string("not YAML: ") + e.what();
        return false;
    }
    const YAML::Node node = root.IsMap() ? root["preset"] : YAML::Node();
    if (!node || !node.IsMap()) {
        error = "no preset: map (not a preset file)";
        return false;
    }
    const std::string component = node["component"] && node["component"].IsScalar() ? node["component"].as<std::string>() : std::string();
    if (!componentFromName(component, out.type)) {
        error = "\"" + component + "\" is no component (the preset's component: key)";
        return false;
    }
    const YAML::Node values = node["values"];
    if (!values || !values.IsMap()) {
        error = "the preset has no values: map";
        return false;
    }
    out.values = YAML::Clone(values);
    out.excluded.clear();
    if (const YAML::Node excluded = node["excluded"]; excluded && excluded.IsSequence()) {
        for (const YAML::Node& item : excluded) {
            if (item.IsScalar()) out.excluded.push_back(item.as<std::string>());
        }
    }
    // what this version does not read stays for the next save
    out.unknown = YAML::Clone(root);
    out.unknown["preset"].remove("component");
    out.unknown["preset"].remove("excluded");
    out.unknown["preset"].remove("values");
    return true;
}

std::string presets::encode(const Preset& preset) {
    YAML::Node root = preset.unknown && preset.unknown.IsMap() ? YAML::Clone(preset.unknown) : YAML::Node(YAML::NodeType::Map);
    YAML::Node node = root["preset"];
    if (!node.IsMap()) node = YAML::Node(YAML::NodeType::Map);
    YAML::Node fresh(YAML::NodeType::Map);
    fresh["component"] = componentKey(preset.type);
    YAML::Node excluded(YAML::NodeType::Sequence);
    for (const std::string& name : preset.excluded) excluded.push_back(name);
    excluded.SetStyle(YAML::EmitterStyle::Flow);
    fresh["excluded"] = excluded;
    for (const auto& item : node) {
        const std::string key = item.first.as<std::string>();
        if (key != "component" && key != "excluded" && key != "values") fresh[key] = item.second;
    }
    fresh["values"] = preset.values ? YAML::Clone(preset.values) : YAML::Node(YAML::NodeType::Map);
    root["preset"] = fresh;
    YAML::Emitter out;
    out << root;
    return std::string(out.c_str()) + "\n";
}

std::string presets::projectRelativePath(Project* project, const std::string& path) {
    std::string rel = path;
    std::replace(rel.begin(), rel.end(), '\\', '/');
    while (rel.rfind("./", 0) == 0) rel = rel.substr(2);
    if (rel.empty() || rel[0] == '/' || rel.find(':') != std::string::npos || rel.rfind("..", 0) == 0) return std::string();
    if (rel.size() < 8 || presetLower(rel.substr(rel.size() - 7)) != EXTENSION) return std::string();
    const std::string assetsDir = project->getAssetRoots().assetsDir;
    std::error_code ec;
    if (!assetsDir.empty() && rel.rfind(assetsDir + "/", 0) != 0 && !fs::exists(project->getProjectPath() / FileUtils::pathFromUtf8(rel), ec))
        rel = assetsDir + "/" + rel;
    return FileUtils::pathToGenericUtf8(FileUtils::pathFromUtf8(rel).lexically_normal());
}

bool presets::read(Project* project, const std::string& path, Preset& out, std::string& error, std::string* projectRelative) {
    const std::string rel = projectRelativePath(project, path);
    if (rel.empty()) {
        error = "\"" + path + "\" is no .preset path inside the project";
        return false;
    }
    std::string text;
    if (!assetio::readFile(project->getProjectPath() / FileUtils::pathFromUtf8(rel), text)) {
        error = rel + " does not exist";
        return false;
    }
    if (!parse(text, out, error)) {
        error = rel + ": " + error;
        return false;
    }
    if (projectRelative) *projectRelative = rel;
    return true;
}

bool presets::fromComponent(Project* project, uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& excluded,
                            Preset& out, std::string& error) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (!sceneProject || !sceneProject->scene || !sceneProject->scene->isEntityCreated(entity)) {
        error = "the GameObject is not in a loaded scene";
        return false;
    }
    Scene* scene = sceneProject->scene;
    const std::vector<ComponentType> has = Catalog::findComponents(scene, entity);
    if (std::find(has.begin(), has.end(), type) == has.end()) {
        error = "\"" + scene->getEntityName(entity) + "\" has no " + componentLabel(type);
        return false;
    }
    if (const std::string refusal = presetRefusal(type); !refusal.empty()) {
        error = refusal;
        return false;
    }
    if (!checkProperties(type, excluded, error)) return false;
    // R7: the scene's GameObjects are not the preset's: references are left out of the encode
    std::vector<std::pair<PropertyData, std::pair<Entity, EntityReference>>> held;
    for (auto& [name, property] : Catalog::findEntityProperties(scene, entity, type)) {
        if (!property.ref) continue;
        if (property.type == PropertyType::Entity) {
            held.push_back({property, {*static_cast<Entity*>(property.ref), EntityReference{}}});
            *static_cast<Entity*>(property.ref) = NULL_ENTITY;
        } else if (property.type == PropertyType::EntityReference) {
            held.push_back({property, {NULL_ENTITY, *static_cast<EntityReference*>(property.ref)}});
            *static_cast<EntityReference*>(property.ref) = EntityReference{NULL_ENTITY, 0};
        }
    }
    out.values = EntityClipboard::encodeComponent(scene, entity, type);
    for (const auto& [property, value] : held) {
        if (property.type == PropertyType::Entity) *static_cast<Entity*>(property.ref) = value.first;
        else *static_cast<EntityReference*>(property.ref) = value.second;
    }
    out.type = type;
    out.excluded = excluded;
    out.unknown = YAML::Node();
    return true;
}

bool presets::save(Project* project, const std::string& path, const Preset& preset, std::string& error, std::string* projectRelative,
                   const std::string& stepName) {
    const std::string rel = projectRelativePath(project, path);
    if (rel.empty()) {
        error = "\"" + path + "\": a preset is saved to a relative path inside the project ending with .preset (e.g. Presets/Sun.preset)";
        return false;
    }
    std::vector<WriteFilesCmd::Item> items = {{project->getProjectPath() / FileUtils::pathFromUtf8(rel), encode(preset)}};
    const std::string name = !stepName.empty() ? stepName : "Save Preset " + FileUtils::pathToUtf8(FileUtils::pathFromUtf8(rel).filename());
    if (!ProjectFileWrites::writeUndoable(project, std::move(items), error, nullptr, nullptr, {}, false, name)) {
        return false;
    }
    presetTypeCache().types.erase(rel);
    if (projectRelative) *projectRelative = rel;
    return true;
}

Command* presets::buildApply(Project* project, uint32_t sceneId, const std::vector<Entity>& entities, const Preset& preset,
                             const std::string& presetName, const std::vector<std::string>& extraExcluded, std::string& error) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (!sceneProject || !sceneProject->scene || entities.empty()) {
        error = "no GameObject to apply it to";
        return nullptr;
    }
    if (const std::string refusal = presetRefusal(preset.type); !refusal.empty()) {
        error = refusal;
        return nullptr;
    }
    Scene* scene = sceneProject->scene;
    for (Entity entity : entities) {
        const std::vector<ComponentType> has = Catalog::findComponents(scene, entity);
        if (std::find(has.begin(), has.end(), preset.type) != has.end()) continue;
        error = presetName + " is a " + componentLabel(preset.type) + " preset: \"" + scene->getEntityName(entity) + "\" has no " +
                componentLabel(preset.type);
        return nullptr;
    }
    std::vector<std::string> excluded = preset.excluded;
    for (const std::string& name : extraExcluded) {
        if (std::find(excluded.begin(), excluded.end(), name) == excluded.end()) excluded.push_back(name);
    }
    if (!checkProperties(preset.type, extraExcluded, error)) return nullptr;
    std::vector<std::string> keys;
    if (const reflect::ComponentDesc* desc = reflect::find(preset.type)) {
        for (const reflect::FieldDesc& field : desc->body.fields) {
            if (std::find(excluded.begin(), excluded.end(), field.name) != excluded.end()) keys.push_back(field.yamlKey);
        }
    }
    auto clip = std::make_shared<ComponentClip>();
    clip->project = EntityClipboard::projectKey(project);
    clip->sceneId = 0;
    clip->type = preset.type;
    clip->entity = NULL_ENTITY;
    clip->value = YAML::Clone(preset.values);
    std::string reason;
    if (!ComponentValuesCmd::canPasteValues(project, sceneId, entities, preset.type, clip.get(), &reason)) {
        error = reason;
        return nullptr;
    }
    auto* command = new ComponentValuesCmd(project, sceneId, entities, preset.type, clip);
    command->setKeptKeys(keys);
    command->setKeepReferences(true);
    command->setName("Apply Preset " + FileUtils::pathToUtf8(FileUtils::pathFromUtf8(presetName).stem()));
    return command;
}

std::vector<std::pair<std::string, ComponentType>> presets::listAll(Project* project) {
    std::vector<std::pair<std::string, ComponentType>> out;
    if (!project) return out;
    const fs::path projectPath = project->getProjectPath();
    PresetTypeCache& cache = presetTypeCache();
    project->getAssetDatabase().forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        if (info.type != AssetType::Preset) return;
        const fs::path file = projectPath / FileUtils::pathFromUtf8(info.path);
        std::error_code ec;
        const uintmax_t size = fs::file_size(file, ec);
        const int64_t time = ec ? 0 : (int64_t)fs::last_write_time(file, ec).time_since_epoch().count();
        auto it = cache.types.find(info.path);
        if (it == cache.types.end() || it->second.first != std::make_pair(size, time)) {
            std::string text, error;
            Preset preset;
            const int read = assetio::readFile(file, text) && parse(text, preset, error) ? (int)preset.type : -1;
            it = cache.types.insert_or_assign(info.path, std::make_pair(std::make_pair(size, time), read)).first;
        }
        if (it->second.second >= 0) out.emplace_back(info.path, (ComponentType)it->second.second);
    });
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> presets::list(Project* project, ComponentType type) {
    std::vector<std::string> out;
    for (const auto& [path, presetType] : listAll(project)) {
        if (presetType == type) out.push_back(path);
    }
    return out;
}

bool presets::filterMatches(const std::string& filter, const std::string& name) {
    if (filter.empty()) return true;
    return presetGlob(presetLower(filter).c_str(), presetLower(name).c_str());
}

std::shared_ptr<const Preset> presets::defaultFor(Project* project, Scene* scene, Entity entity, ComponentType type, const DefaultPreset** row) {
    if (!project || !scene || project->getPresetManager().empty()) return nullptr;
    static std::set<std::string> warned;
    const std::string key = componentKey(type);
    const std::string name = scene->getEntityName(entity);
    for (const DefaultPreset& candidate : project->getPresetManager()) {
        ComponentType rowType;
        if (!componentFromName(candidate.component, rowType) || rowType != type || !filterMatches(candidate.filter, name)) continue;
        // the GUID first: the file may have moved
        std::string path = candidate.path;
        AssetDatabase::AssetInfo info;
        const Guid guid = Guid::parse(candidate.guid);
        if (!guid.isNull() && project->getAssetDatabase().getInfo(guid, info)) path = info.path;
        auto preset = std::make_shared<Preset>();
        std::string error;
        if (!read(project, path, *preset, error) || preset->type != type) {
            const std::string why = error.empty() ? path + " is a " + componentLabel(preset->type) + " preset" : error;
            if (warned.insert(key + "|" + candidate.path + "|" + candidate.filter).second)
                Out::warning("Preset Manager: the default %s preset %s is skipped: %s", componentLabel(type).c_str(), candidate.path.c_str(), why.c_str());
            continue;
        }
        if (row) *row = &candidate;
        return preset;
    }
    return nullptr;
}

YAML::Node presets::encodeManager(const std::vector<DefaultPreset>& rows) {
    YAML::Node list(YAML::NodeType::Sequence);
    for (const DefaultPreset& row : rows) {
        YAML::Node node(YAML::NodeType::Map);
        node["component"] = row.component;
        YAML::Node preset(YAML::NodeType::Map);
        if (!row.guid.empty()) preset["guid"] = row.guid;
        preset["path"] = row.path;
        node["preset"] = preset;
        if (!row.filter.empty()) node["filter"] = row.filter;
        list.push_back(node);
    }
    return list;
}

std::vector<DefaultPreset> presets::decodeManager(const YAML::Node& node) {
    std::vector<DefaultPreset> rows;
    if (!node || !node.IsSequence()) return rows;
    for (const YAML::Node& item : node) {
        if (!item.IsMap()) continue;
        DefaultPreset row;
        if (item["component"] && item["component"].IsScalar()) row.component = item["component"].as<std::string>();
        const YAML::Node preset = item["preset"];
        if (preset && preset.IsMap()) {
            if (preset["guid"] && preset["guid"].IsScalar()) row.guid = preset["guid"].as<std::string>();
            if (preset["path"] && preset["path"].IsScalar()) row.path = preset["path"].as<std::string>();
        }
        if (item["filter"] && item["filter"].IsScalar()) row.filter = item["filter"].as<std::string>();
        if (!row.component.empty() && !row.path.empty()) rows.push_back(row);
    }
    return rows;
}

mcp::Json presets::managerJson(Project* project) {
    return rowsJson(project, project->getPresetManager());
}

mcp::Json presets::rowsJson(Project* project, const std::vector<DefaultPreset>& list) {
    mcp::Json rows = mcp::Json::array();
    for (const DefaultPreset& row : list) {
        std::string path = row.path;
        AssetDatabase::AssetInfo info;
        const Guid guid = Guid::parse(row.guid);
        if (!guid.isNull() && project->getAssetDatabase().getInfo(guid, info)) path = info.path;
        rows.push_back({{"component", row.component}, {"preset", path}, {"filter", row.filter}});
    }
    return rows;
}

bool presets::managerFromJson(Project* project, const mcp::Json& value, std::vector<DefaultPreset>& out, std::string& error) {
    out.clear();
    if (!value.is_array()) {
        error = "must be a list of {component, preset, filter} (preset: a .preset path; filter: a name glob, optional)";
        return false;
    }
    for (size_t i = 0; i < value.size(); i++) {
        const mcp::Json& item = value[i];
        const std::string where = "row " + std::to_string(i);
        if (!item.is_object() || !item.contains("component") || !item["component"].is_string() || !item.contains("preset") ||
            !item["preset"].is_string()) {
            error = where + ": {component, preset, filter} with component and preset strings";
            return false;
        }
        for (auto it = item.begin(); it != item.end(); ++it) {
            if (it.key() != "component" && it.key() != "preset" && it.key() != "filter") {
                error = where + ": unknown key \"" + it.key() + "\" (component, preset, filter)";
                return false;
            }
        }
        ComponentType type;
        if (!componentFromName(item["component"].get<std::string>(), type)) {
            error = where + ": \"" + item["component"].get<std::string>() + "\" is no component (list_component_types)";
            return false;
        }
        Preset preset;
        std::string rel;
        if (!read(project, item["preset"].get<std::string>(), preset, error, &rel)) {
            error = where + ": " + error;
            return false;
        }
        if (preset.type != type) {
            error = where + ": " + rel + " is a " + componentLabel(preset.type) + " preset, not a " + componentLabel(type) + " one";
            return false;
        }
        DefaultPreset row;
        row.component = componentKey(type);
        row.path = rel;
        row.guid = project->getAssetDatabase().getAssetGuid(FileUtils::pathFromUtf8(rel)).str();
        if (item.contains("filter")) {
            if (!item["filter"].is_string()) {
                error = where + ": filter is a name glob string (* and ?)";
                return false;
            }
            row.filter = item["filter"].get<std::string>();
        }
        out.push_back(row);
    }
    return true;
}
