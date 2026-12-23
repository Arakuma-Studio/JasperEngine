// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LeftOutReferences.h"

#include "asset/AssetFileWrite.h"
#include "util/FileUtils.h"

#include "json.hpp"
#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    constexpr uintmax_t MAX_DOCUMENT_BYTES = 16u << 20;

    // text whose words may be paths (a script's literals and an include keep what they name; a licence or a
    // readme names files no game loads)
    bool hasPathWords(const std::string& source) {
        static const std::set<std::string> extensions = {".html", ".htm", ".rml", ".css", ".rcss", ".mtl", ".csv", ".tsv", ".xml", ".svg"};
        std::string extension = FileUtils::pathFromUtf8(source).extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return extensions.count(extension) > 0;
    }

    std::string joinedPath(const std::string& folder, const std::string& path) {
        const fs::path joined = folder.empty() ? FileUtils::pathFromUtf8(path) : FileUtils::pathFromUtf8(folder) / FileUtils::pathFromUtf8(path);
        return FileUtils::pathToGenericUtf8(joined.lexically_normal());
    }

    // what a document keeps for the editor alone and no game reads: a preview's model or backdrop
    bool editorOnlyKey(const std::string& key) {
        return key.compare(0, 7, "preview") == 0;
    }

    // every string of a scene or prefab file with where it is: "Enemy > videoplayer.clip"
    void walkSceneFile(const YAML::Node& node, const std::string& object, const std::string& field,
                       const std::function<void(const std::string&, const std::string&)>& string) {
        if (node.IsScalar()) {
            string(node.Scalar(), object.empty() ? field : object + " > " + field);
        } else if (node.IsSequence()) {
            for (size_t i = 0; i < node.size(); i++) walkSceneFile(node[i], object, field + "[" + std::to_string(i) + "]", string);
        } else if (node.IsMap()) {
            // a GameObject starts its own field names
            const bool gameObject = node["entity"] && node["components"];
            const std::string name = gameObject && node["name"] && node["name"].IsScalar() ? node["name"].Scalar() : object;
            for (const auto& entry : node) {
                const std::string key = entry.first.IsScalar() ? entry.first.Scalar() : std::string();
                if (gameObject && key == "components") walkSceneFile(entry.second, name, std::string(), string);
                else walkSceneFile(entry.second, name, field.empty() || gameObject ? key : field + "." + key, string);
            }
        }
    }

    void walkJson(const nlohmann::json& node, const std::string& field, const std::function<void(const std::string&, const std::string&)>& string) {
        if (node.is_string()) {
            string(node.get_ref<const std::string&>(), field);
        } else if (node.is_array()) {
            for (size_t i = 0; i < node.size(); i++) walkJson(node[i], field + "[" + std::to_string(i) + "]", string);
        } else if (node.is_object()) {
            for (auto it = node.begin(); it != node.end(); ++it)
                if (!editorOnlyKey(it.key())) walkJson(it.value(), field.empty() ? it.key() : field + "." + it.key(), string);
        }
    }

    // the words of markup, styles and tables, comments skipped: what quotes, spaces, commas and brackets part
    void walkText(const std::string& text, const std::function<void(const std::string&, const std::string&)>& string) {
        size_t line = 1;
        size_t begin = 0;
        const auto word = [&](size_t end) {
            if (end > begin) string(text.substr(begin, end - begin), "line " + std::to_string(line));
        };
        for (size_t i = 0; i <= text.size(); i++) {
            const bool markup = text.compare(i, 4, "<!--") == 0;
            if (i < text.size() && (markup || text.compare(i, 2, "/*") == 0)) {
                word(i);
                const size_t close = text.find(markup ? "-->" : "*/", i + 2);
                const size_t end = close == std::string::npos ? text.size() : close + (markup ? 3 : 2);
                line += static_cast<size_t>(std::count(text.begin() + static_cast<std::ptrdiff_t>(i), text.begin() + static_cast<std::ptrdiff_t>(end), '\n'));
                begin = end;
                i = end - 1;
                continue;
            }
            if (i < text.size() && !std::strchr("\"'`()<>[]{},;=| \t\r\n", text[i])) continue;
            word(i);
            if (i < text.size() && text[i] == '\n') line++;
            begin = i + 1;
        }
    }

}

LeftOutReferences::LeftOutReferences(fs::path projectPath, AssetIndex::Roots roots, const std::set<std::string>& leftOut):
    projectPath(std::move(projectPath)), roots(std::move(roots)) {
    for (const std::string& path : leftOut) byName[path.substr(path.find_last_of('/') + 1)].push_back(path);
}

std::string LeftOutReferences::match(std::string value, const std::string& folder) const {
    if (value.size() > 1024 || value.find('.') == std::string::npos) return std::string();
    for (const char* root : {"asset://", "lua://"})
        if (value.compare(0, std::char_traits<char>::length(root), root) == 0) value.erase(0, std::char_traits<char>::length(root));
    if (value.find("://") != std::string::npos) return std::string();
    // "ui/a.png?v=2", "models/hero.gltf#Run"
    value.resize(std::min(value.size(), value.find_first_of("?#")));
    const size_t begin = value.find_first_not_of('/');
    if (begin == std::string::npos) return std::string();
    value.erase(0, begin);
    const auto named = byName.find(value.substr(value.find_last_of('/') + 1));
    if (named == byName.end()) return std::string();
    for (const std::string& root : {folder, roots.assetsDir, std::string(), roots.luaDir}) {
        const std::string path = joinedPath(root, value);
        if (std::find(named->second.begin(), named->second.end(), path) != named->second.end()) return path;
    }
    return std::string();
}

void LeftOutReferences::add(const std::string& document, const std::string& where, const std::string& path) {
    for (const LeftOutReference& reference : references)
        if (reference.document == document && reference.path == path) return;
    references.push_back({document, where, path});
}

void LeftOutReferences::addCooked(const std::vector<std::string>& strings, const std::string& source, const std::string& name) {
    std::map<std::string, std::string> missed;   // the file left out -> where the source names it
    for (const std::string& value : strings)
        if (const std::string path = match(value, std::string()); !path.empty()) missed.emplace(path, std::string());
    if (missed.empty()) return;
    // the cooked file has no field names: the source tells the GameObject, unless it only changed in the editor
    try {
        if (!source.empty()) {
            walkSceneFile(YAML::LoadFile(FileUtils::pathToUtf8(projectPath / FileUtils::pathFromUtf8(source))), std::string(), std::string(),
                          [&](const std::string& value, const std::string& where) {
                              const auto at = missed.find(match(value, std::string()));
                              if (at != missed.end() && at->second.empty()) at->second = where;
                          });
        }
    } catch (const YAML::Exception&) {
        // the document alone is named
    }
    for (const auto& [path, where] : missed) add(source.empty() ? name : source, where, path);
}

void LeftOutReferences::addDocument(const fs::path& shipped, const std::string& source) {
    std::error_code ec;
    std::string text;
    if (fs::file_size(shipped, ec) > MAX_DOCUMENT_BYTES || ec || !assetio::readFile(shipped, text)) return;
    if (text.find('\0') != std::string::npos) return;
    const size_t slash = source.find_last_of('/');
    const std::string folder = slash == std::string::npos ? std::string() : source.substr(0, slash);
    const auto string = [&](const std::string& value, const std::string& where) {
        if (const std::string path = match(value, folder); !path.empty()) add(source, where, path);
    };
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && (text[first] == '{' || text[first] == '[')) {
        const nlohmann::json root = nlohmann::json::parse(text, nullptr, false, true);
        if (!root.is_discarded()) {
            walkJson(root, std::string(), string);
            return;
        }
    }
    if (hasPathWords(source)) walkText(text, string);
}

void LeftOutReferences::addDocuments(const fs::path& shippedAssets) {
    if (byName.empty()) return;
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(shippedAssets, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileError;
        if (it->is_regular_file(fileError)) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        const std::string source = joinedPath(roots.assetsDir, FileUtils::pathToGenericUtf8(file.lexically_relative(shippedAssets)));
        // (what the build writes for itself, an index or a manifest, has no source)
        if (fs::is_regular_file(projectPath / FileUtils::pathFromUtf8(source), ec)) addDocument(file, source);
    }
}

std::vector<std::string> LeftOutReferences::warnings(size_t limit) const {
    std::vector<std::string> messages;
    for (const LeftOutReference& reference : references) {
        if (messages.size() == limit) {
            messages.push_back(std::to_string(references.size() - limit) + " more references to files this build leaves out. build-report.json lists the files (stripped, unreferenced)");
            break;
        }
        messages.push_back(reference.document + (reference.where.empty() ? std::string() : " > " + reference.where) + " names " + reference.path +
                           ", which Asset Stripping leaves out of this build. If the game uses it, add it to Always Include (Project Settings > Player > Build); "
                           "else clear the reference");
    }
    return messages;
}
