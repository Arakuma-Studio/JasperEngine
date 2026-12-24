// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "asset/PathOnlyGuids.h"

#include "Log.h"
#include "animation/ModelSubClips.h"
#include "asset/AssetMap.h"
#include "util/Util.h"

#include <filesystem>
#include <mutex>
#include <set>
#include <unordered_map>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // scenes are saved and loaded on background threads too
    std::mutex pathGuidsMutex;
    std::unordered_map<std::string, Guid> rememberedPathGuids;
    std::unordered_map<std::string, Guid> movedPathGuids;
    std::set<std::string> pathGuidConflictsLogged;

    void rememberPathGuid(const std::string& file, const Guid& guid) {
        std::lock_guard<std::mutex> lock(pathGuidsMutex);
        rememberedPathGuids[file] = guid;
    }

    Guid rememberedPathGuid(const std::string& file) {
        std::lock_guard<std::mutex> lock(pathGuidsMutex);
        const auto found = rememberedPathGuids.find(file);
        return found != rememberedPathGuids.end() ? found->second : Guid();
    }

    // the project's answer, not a game's assetmap.bin
    Guid livePathGuid(const std::string& file) {
        return AssetMap::getResolver() ? AssetMap::findGuid(file) : Guid();
    }

}

std::string PathOnlyGuids::fileOf(const std::string& value, AssetType& expected, std::string& clip) {
    if (value.find("://") != std::string::npos || std::filesystem::path(value).is_absolute()) return std::string();
    if (expected == AssetType::ShakePreset && !Util::isShakePresetFile(value)) return std::string();
    anim::SubClipReference sub;
    if (expected != AssetType::AnimationClip || !anim::parseSubClipReference(value, sub)) return value;
    expected = AssetType::Model;
    clip = sub.clip;
    return sub.model;
}

std::string PathOnlyGuids::withFile(const std::string& file, const std::string& clip) {
    return clip.empty() || file.empty() ? file : anim::formatSubClipReference(file, clip);
}

Guid PathOnlyGuids::forValue(const std::string& value, AssetType expected) {
    std::string clip;
    const std::string file = fileOf(value, expected, clip);
    if (file.empty()) return Guid();
    const Guid live = livePathGuid(file);
    if (live.isNull()) return rememberedPathGuid(file);
    rememberPathGuid(file, live);
    return live;
}

std::string PathOnlyGuids::resolved(const std::string& value, const Guid& guid, AssetType expected, const std::string& field) {
    std::string clip;
    const std::string file = fileOf(value, expected, clip);
    if (file.empty() || guid.isNull()) return value;
    std::string current;
    if (!AssetMap::getResolver() || !AssetMap::findPath(guid, current)) {
        rememberPathGuid(file, guid);
        return value;
    }
    const Guid live = livePathGuid(current);
    const Guid named = livePathGuid(file);
    if (named == live) {
        // the path as it is written: an Animator override's `original` is compared with the controller's text
        rememberPathGuid(file, live);
        return value;
    }
    rememberPathGuid(current, live);
    if (!named.isNull()) {
        bool first;
        {
            std::lock_guard<std::mutex> lock(pathGuidsMutex);
            first = pathGuidConflictsLogged.insert(field + "|" + file + "|" + current).second;
        }
        if (first) {
            Log::warn("%s names '%s', but its GUID is that of '%s', which it uses (the GUID wins): set the field again to use '%s'",
                      field.c_str(), file.c_str(), current.c_str(), file.c_str());
        }
    }
    return withFile(current, clip);
}

YAML::Node PathOnlyGuids::stored(const Guid& guid, const std::string& value, AssetType expected) {
    if (expected != AssetType::Video && expected != AssetType::PhysicsMaterial && expected != AssetType::ShakePreset) return YAML::Node(guid.str());
    YAML::Node pair(YAML::NodeType::Map);
    pair.SetStyle(YAML::EmitterStyle::Flow);
    pair["guid"] = guid.str();
    pair["path"] = value;
    return pair;
}

Guid PathOnlyGuids::storedGuid(const YAML::Node& stored, const std::string& value) {
    if (!stored) return Guid();
    if (stored.IsScalar()) return Guid::parse(stored.Scalar());
    if (!stored.IsMap()) return Guid();
    const YAML::Node guid = stored["guid"];
    const YAML::Node path = stored["path"];
    return guid && guid.IsScalar() && path && path.IsScalar() && path.Scalar() == value ? Guid::parse(guid.Scalar()) : Guid();
}

void PathOnlyGuids::encode(YAML::Node& node, const std::string& key, const std::string& value, AssetType expected) {
    const Guid guid = forValue(value, expected);
    if (!guid.isNull()) node[key + "Guid"] = stored(guid, value, expected);
}

std::string PathOnlyGuids::decode(const YAML::Node& node, const std::string& key, const std::string& value, AssetType expected, const std::string& field) {
    return resolved(value, storedGuid(node[key + "Guid"], value), expected, field);
}

void PathOnlyGuids::encode(YAML::Node& node, const std::string& key, const std::vector<std::string>& values, AssetType expected) {
    YAML::Node guids(YAML::NodeType::Sequence);
    bool any = false;
    for (const std::string& value : values) {
        const Guid guid = forValue(value, expected);
        any |= !guid.isNull();
        guids.push_back(guid.isNull() ? YAML::Node(std::string()) : stored(guid, value, expected));
    }
    if (any) node[key + "Guid"] = guids;
}

void PathOnlyGuids::decode(const YAML::Node& node, const std::string& key, std::vector<std::string>& values, AssetType expected, const std::string& field) {
    const YAML::Node guids = node[key + "Guid"];
    if (!guids || !guids.IsSequence()) return;
    for (size_t i = 0; i < values.size() && i < guids.size(); i++) {
        values[i] = resolved(values[i], storedGuid(guids[i], values[i]), expected, field);
    }
}

Guid PathOnlyGuids::known(const std::string& file) {
    {
        std::lock_guard<std::mutex> lock(pathGuidsMutex);
        const auto moved = movedPathGuids.find(file);
        if (moved != movedPathGuids.end()) return moved->second;
    }
    const Guid remembered = rememberedPathGuid(file);
    if (remembered.isNull()) return Guid();
    const Guid live = livePathGuid(file);
    return live.isNull() ? remembered : live;
}

bool PathOnlyGuids::sameFile(const std::string& a, const std::string& b) {
    if (a == b) return true;
    const Guid guid = livePathGuid(a);
    return !guid.isNull() && guid == livePathGuid(b);
}

PathOnlyGuids::MovedScope::MovedScope(const std::vector<AssetDatabase::Change>& changes, const std::string& assetsDir) {
    using Type = AssetDatabase::Change::Type;
    std::lock_guard<std::mutex> lock(pathGuidsMutex);
    // a file moved away and another one put at its path in one walk: Removed there, Added elsewhere
    std::set<std::string> added;
    for (const AssetDatabase::Change& change : changes) {
        if (change.type == Type::Added) added.insert(change.guid);
    }
    for (const AssetDatabase::Change& change : changes) {
        const Guid guid = Guid::parse(change.guid);
        const std::filesystem::path& from = change.type == Type::Removed && added.count(change.guid) ? change.path : change.oldPath;
        if (from.empty() || guid.isNull()) continue;
        // both spellings a component may have
        const std::string path = from.generic_string();
        movedPathGuids[path] = guid;
        const std::string prefix = assetsDir.empty() || assetsDir == "." ? std::string() : assetsDir + "/";
        if (!prefix.empty() && path.compare(0, prefix.size(), prefix) == 0) movedPathGuids[path.substr(prefix.size())] = guid;
    }
}

PathOnlyGuids::MovedScope::~MovedScope() {
    std::lock_guard<std::mutex> lock(pathGuidsMutex);
    movedPathGuids.clear();
}

void PathOnlyGuids::clear() {
    std::lock_guard<std::mutex> lock(pathGuidsMutex);
    rememberedPathGuids.clear();
    movedPathGuids.clear();
    pathGuidConflictsLogged.clear();
}
