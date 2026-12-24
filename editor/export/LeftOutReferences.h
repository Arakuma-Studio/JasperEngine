// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What ships and names a file Asset Stripping left out (W-LEFT-OUT-REFERENCE). It reads what the
// build wrote, the cooked scenes and prefabs' strings and the text documents beside them, so a
// field no reference table declares is found as well as any other, and one the cook drops is not.
// A path that only exists while the game runs cannot be found this way.

#include "asset/AssetIndex.h"

#include <filesystem>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace jasperengine::editor {

    struct LeftOutReference {
        std::string document;   // project-relative
        std::string where;      // "Enemy > videoplayer.clip", a JSON path, "line 12"; "" when only the document is known
        std::string path;       // the file left out, project-relative

        bool operator==(const LeftOutReference&) const = default;
    };

    class LeftOutReferences {
    public:
        // `leftOut`: the files the build left out as unreferenced, project-relative
        LeftOutReferences(std::filesystem::path projectPath, AssetIndex::Roots roots, const std::set<std::string>& leftOut);

        // the strings of a cooked scene or prefab; `source` is its file, "" for a scene never saved
        void addCooked(const std::vector<std::string>& strings, const std::string& source, const std::string& name);
        // a document as the build ships it (`shipped`), whose source is `source`
        void addDocument(const std::filesystem::path& shipped, const std::string& source);
        // every text document under the build's assets folder that has a source in the project's
        void addDocuments(const std::filesystem::path& shippedAssets);

        const std::vector<LeftOutReference>& found() const { return references; }
        // the build's warnings: one per file and document, the first `limit` in full
        std::vector<std::string> warnings(size_t limit = 20) const;

    private:
        // the left out file a string names, "" for none
        std::string match(std::string value, const std::string& folder) const;
        void add(const std::string& document, const std::string& where, const std::string& path);

        std::filesystem::path projectPath;
        AssetIndex::Roots roots;
        std::unordered_map<std::string, std::vector<std::string>> byName;   // file name -> the files left out
        std::vector<LeftOutReference> references;
    };

}
