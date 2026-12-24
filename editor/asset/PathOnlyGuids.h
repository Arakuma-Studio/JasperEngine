// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "asset/AssetType.h"
#include "asset/Guid.h"
#include "util/AssetDatabase.h"

#include "yaml-cpp/yaml.h"

#include <string>
#include <vector>

namespace jasperengine::editor {

    // The identity of a file that a component names in a plain string (AssetForm::PathOnly and TypedPath: an
    // Animator override's clips, a Title Art override's image; the model of a ClipEntry's "<model>#<clip>").
    // The component holds the path alone, so nothing that sets it can leave a GUID behind that names another
    // file; the YAML has the file's GUID beside the path ("<key>Guid"), written from the asset database on an
    // encode and turned into the file's path of now on a decode. What a file or a snapshot said of a path is
    // remembered, for a file that is not there.
    class PathOnlyGuids {
    public:
        // The file a value names: "" for a URL, an absolute path or a built-in shake preset's name (no asset), the model of a "<model>#<clip>"
        // where a clip is expected (its clip in `clip`, and `expected` a model)
        static std::string fileOf(const std::string& value, AssetType& expected, std::string& clip);
        // The value with another file, its clip kept
        static std::string withFile(const std::string& file, const std::string& clip);

        // The GUID to write beside a value: null when it names no asset of the project
        static Guid forValue(const std::string& value, AssetType expected);
        // The value a load takes: the path the GUID's file has now, else the value as it is. The GUID wins over
        // a path that names another asset, as in every reference (Project::resolveRegistryAssetRefs), and that
        // is said once; `field` names the field in the message
        static std::string resolved(const std::string& value, const Guid& guid, AssetType expected, const std::string& field);

        // "<key>Guid" beside "<key>: value" in a YAML map: the GUID, or {guid, path} for a video, a physics
        // material or a shake preset. Components have those directly, and there an older editor keeps the key it
        // does not know while it writes another path: the GUID counts only for the path it was written with
        static YAML::Node stored(const Guid& guid, const std::string& value, AssetType expected);
        static Guid storedGuid(const YAML::Node& stored, const std::string& value);
        static void encode(YAML::Node& node, const std::string& key, const std::string& value, AssetType expected);
        static std::string decode(const YAML::Node& node, const std::string& key, const std::string& value, AssetType expected, const std::string& field);
        // A list of paths: "<key>Guid" is a list too, written when one of them has a GUID
        static void encode(YAML::Node& node, const std::string& key, const std::vector<std::string>& values, AssetType expected);
        static void decode(const YAML::Node& node, const std::string& key, std::vector<std::string>& values, AssetType expected, const std::string& field);

        // The GUID a component's path stands for: of the file that moved away from it (MovedScope), else what was
        // last read or written for it; null when nothing said so
        static Guid known(const std::string& file);
        // The same file in another spelling ("assets/x" and "x" in an assets-relative field)
        static bool sameFile(const std::string& a, const std::string& b);

        // While references follow a set of changes: a path a file moved away from is that file, also when
        // another one is there now
        class MovedScope {
        public:
            MovedScope(const std::vector<AssetDatabase::Change>& changes, const std::string& assetsDir);
            ~MovedScope();
            MovedScope(const MovedScope&) = delete;
            MovedScope& operator=(const MovedScope&) = delete;
        };

        // Another project
        static void clear();
    };

}
