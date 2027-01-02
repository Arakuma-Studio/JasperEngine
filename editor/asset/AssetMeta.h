// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The `<file name>.meta` sidecar of an asset without an in-file identity:
//
//   metaVersion: 1
//   guid: 4b1e9c0d2a7f4e31b6c58d0f9e2a7c13
//   formerGuids: [9c1d0f3e5b7a42c8a1e06d2f4b8c7a19]   # optional, sorted
//   subAssets:                                         # models only, sorted by key
//     - {key: "mesh:Body", guid: 7f..., name: Body}
//   import: {...}                                      # S14, opaque here
//   labels: [...]                                      # S25, opaque here
//
// Sections this code does not own (import, labels, anything a newer editor wrote) are
// kept byte for byte, in their place; a known section is re-emitted only when its value
// changed. Metas hold no volatile data (no mtimes, hashes or machine paths), are written
// with LF line endings, UTF-8 without BOM, and only when their content changes.

#pragma once

#include "asset/Guid.h"

#include <filesystem>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class AssetMeta {
    public:
        struct SubAsset {
            std::string key;
            Guid guid;
            std::string name;

            bool operator==(const SubAsset& other) const { return key == other.key && guid == other.guid && name == other.name; }
        };

        static constexpr int currentVersion = 1;

        int metaVersion = currentVersion;
        Guid guid;
        std::vector<Guid> formerGuids;      // kept sorted
        std::vector<SubAsset> subAssets;    // kept sorted by key

        // False when the text is not a meta (no valid guid), with a reason
        static bool parse(const std::string& text, AssetMeta& meta, std::string* error = nullptr);
        // `text` without a byte order mark and the blank lines in front: what a guid line can be put before. YAML
        // takes blank lines after that line for more of its value, and refuses a tab there. Empty for a blank file
        static std::string contentOf(const std::string& text);
        // Reads a `text` that lacks only its own guid key, as if it had `guid`. Its sub-assets have guid keys too.
        // False when it has one (also one that is no GUID), or would not read with it
        static bool parseWithoutGuid(const std::string& text, const Guid& guid, AssetMeta& meta);
        // Why `text`, the content of a .meta, can't be used: it does not parse, or holds a merge conflict. The
        // editor leaves such a file as it is. Empty when it reads, or lacks only its guid (an importer's
        // settings written before it)
        static std::string damageOf(const std::string& text);
        // The same for a file: a .meta that can't be opened too. Empty when there is none; `text` gets what it holds
        static std::string damageOfFile(const std::filesystem::path& metaFile, std::string* text = nullptr);
        // What the user reads of a .meta left as it is: the file, why, and the way out
        static std::string damageMessage(const std::string& metaFile, const std::string& damage);
        // The valid GUIDs its top-level guid lines name, each once. A merge conflict elsewhere in the file
        // leaves the one it had; one on that line names two
        static std::vector<Guid> guidsNamedIn(const std::string& text);
        std::string serialize() const;

        // Opaque top-level sections ("import", "labels", ...): the raw YAML of the value as
        // written after "<name>:" (a flow value on the key line, or the indented block below)
        bool hasSection(const std::string& name) const;
        std::string getSection(const std::string& name) const;
        void setSection(const std::string& name, const std::string& valueYaml);
        void removeSection(const std::string& name);

        // metaVersion, guid, formerGuids, subAssets: the sections this class writes itself
        static bool isKnownSection(const std::string& name) { return isKnown(name); }

        void addFormerGuid(const Guid& former);
        bool removeFormerGuid(const Guid& former);
        void setSubAssets(std::vector<SubAsset> entries);

    private:
        struct Section {
            std::string name;
            std::string text;      // the section's lines, key line first, '\n' ended
        };
        std::vector<Section> sections;   // in file order, the known ones included

        // The parsed values of the known sections, to tell which ones changed
        int parsedVersion = -1;
        Guid parsedGuid;
        std::vector<Guid> parsedFormer;
        std::vector<SubAsset> parsedSubAssets;

        static std::string canonical(const std::string& name, const AssetMeta& meta);
        static bool isKnown(const std::string& name);
    };

}
