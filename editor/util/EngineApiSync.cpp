// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "EngineApiSync.h"

#include "Out.h"
#include "io/watch/FileWatcher.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>

using namespace jasperengine;

// a named namespace: the editor's unity build puts other files' helpers beside these
namespace jasperengine::editor::engineapi {

namespace fs = std::filesystem;

// what a file was at the last sync: its size and modification time
struct Stamp {
    uintmax_t size = 0;
    int64_t mtime = 0;
    bool operator==(const Stamp& other) const { return size == other.size && mtime == other.mtime; }
};

struct ManifestEntry {
    Stamp source;
    Stamp copy;
};

bool stampOf(const fs::path& path, Stamp& out) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec) return false;
    const fs::file_time_type time = fs::last_write_time(path, ec);
    if (ec) return false;
    out.size = size;
    out.mtime = static_cast<int64_t>(time.time_since_epoch().count());
    return true;
}

// "<source size> <source mtime> <copy size> <copy mtime> <relative path>" per line
std::map<std::string, ManifestEntry> readManifest(const fs::path& manifest) {
    std::map<std::string, ManifestEntry> entries;
    std::ifstream in(manifest, std::ios::in | std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream fields(line);
        ManifestEntry entry;
        std::string relative;
        if (!(fields >> entry.source.size >> entry.source.mtime >> entry.copy.size >> entry.copy.mtime)) continue;
        fields.get();
        std::getline(fields, relative);
        if (!relative.empty()) entries[relative] = entry;
    }
    return entries;
}

// Deletes a copy no longer wanted, and the folders that empties. False when it should go but could not
// (the next sync tries again); a copy edited since, or a path that leaves `dest`, stays for good.
bool removeCopy(const fs::path& dest, const std::string& relative, const Stamp& written, int& removed) {
    const fs::path rel(relative);
    if (rel.is_absolute() || rel.has_root_name() || rel != rel.lexically_normal() || *rel.begin() == "..") return true;
    const fs::path copy = dest / rel;
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(copy, ec))) return true;
    // a link in place of one of its folders leads out of the snapshot
    if (fs::canonical(copy.parent_path(), ec) != fs::canonical(dest, ec) / rel.parent_path() && rel.has_parent_path()) return true;
    Stamp now;
    if (!stampOf(copy, now) || !(now == written)) return true;
    if (!FileUtils::removePath(copy, ec)) return false;
    removed++;
    for (fs::path folder = rel.parent_path(); !folder.empty(); folder = folder.parent_path()) {
        if (!fs::is_empty(dest / folder, ec) || ec || !FileUtils::removePath(dest / folder, ec)) break;
    }
    return true;
}

SyncStats sync(const fs::path& source, const fs::path& dest, const fs::path& manifest,
               const std::function<bool(const fs::path& dir)>& skipDir,
               const std::function<bool(const fs::path& relative)>& wanted,
               const std::function<void()>& progress) {
    SyncStats stats;
    const std::map<std::string, ManifestEntry> before = readManifest(manifest);
    std::map<std::string, ManifestEntry> after;
    for (auto it = fs::recursive_directory_iterator(source); it != fs::recursive_directory_iterator(); ++it) {
        const fs::directory_entry& dirEntry = *it;
        if (progress) progress();
        if (dirEntry.is_directory() && skipDir && skipDir(dirEntry.path())) {
            it.disable_recursion_pending();
            continue;
        }
        if (!dirEntry.is_regular_file()) continue;
        const fs::path relPath = fs::relative(dirEntry.path(), source);
        if (wanted && !wanted(relPath)) continue;
        const std::string key = relPath.generic_string();
        const fs::path destPath = dest / relPath;

        ManifestEntry now;
        const bool sourceStamped = stampOf(dirEntry.path(), now.source);
        // unchanged on both sides since the last sync: nothing to read (a copy edited or removed by
        // hand has another stamp, and is written again)
        auto known = before.find(key);
        if (sourceStamped && known != before.end() && known->second.source == now.source && stampOf(destPath, now.copy) &&
            known->second.copy == now.copy) {
            after[key] = now;
            stats.skipped++;
            continue;
        }

        std::error_code folderError;
        FileUtils::createDirectories(destPath.parent_path(), folderError);
        std::ifstream sourceFile(dirEntry.path(), std::ios::in | std::ios::binary);
        if (!sourceFile) {
            Out::warning("Failed to read engine API source file: %s", dirEntry.path().string().c_str());
            stats.failed++;
            continue;
        }
        const std::string sourceContent((std::istreambuf_iterator<char>(sourceFile)), std::istreambuf_iterator<char>());
        stats.read++;
        const FileUtils::WriteResult written = FileUtils::writeFile(destPath, sourceContent);
        if (written == FileUtils::WriteResult::Written) stats.updated++;
        if (written != FileUtils::WriteResult::Failed && sourceStamped && stampOf(destPath, now.copy)) after[key] = now;
    }

    for (const auto& [relative, entry] : before) {
        if (!wanted || wanted(fs::path(relative))) continue;
        if (!removeCopy(dest, relative, entry.copy, stats.removed)) after[relative] = entry;
    }

    std::string text;
    for (const auto& [relative, entry] : after) {
        text += std::to_string(entry.source.size) + " " + std::to_string(entry.source.mtime) + " " + std::to_string(entry.copy.size) +
                " " + std::to_string(entry.copy.mtime) + " " + relative + "\n";
    }
    if (FileUtils::writeFile(manifest, text) == FileUtils::WriteResult::Failed) {
        Out::warning("Could not write the engine API manifest %s: the next open reads every file again", manifest.string().c_str());
    }
    return stats;
}

std::set<std::string> includedLibraries(const std::vector<std::string>& includeDirs) {
    std::set<std::string> libraries;
    for (const std::string& dir : includeDirs) {
        const fs::path path(dir);
        auto part = path.begin();
        if (part != path.end() && *part == "libs" && ++part != path.end()) libraries.insert(part->string());
    }
    return libraries;
}

bool isApiFile(const fs::path& relative, const std::set<std::string>* libraries) {
    if (relative.empty()) return false;
    const std::string top = relative.begin()->string();
    if (libraries && top == "libs") {
        auto library = std::next(relative.begin());
        if (library == relative.end() || libraries->count(library->string()) == 0) return false;
    }
    const std::string ext = relative.extension().string();
    // The native application backends are compiled by the project's own build (see
    // Generator::getPlatformCMakeConfig), so their implementations travel with the snapshot;
    // everything else is header-only API.
    if (top == "platform" && (ext == ".cpp" || ext == ".mm" || ext == ".m")) return true;
    return ext == ".h" || ext == ".hpp" || ext == ".inl" || ext == ".glsl" || ext == ".frag" || ext == ".vert";
}

bool namesOtherLibrary(const std::string& text, const fs::path& engineDir, const std::set<std::string>& libraries) {
    if (text.find("engine-api") != std::string::npos || text.find("JASPERENGINE_API_DIR") != std::string::npos) return true;
    // Windows and macOS take an include in any case and with either slash
    std::string plain = text;
    std::transform(plain.begin(), plain.end(), plain.begin(),
                   [](unsigned char c) { return c == '\\' ? '/' : static_cast<char>(std::tolower(c)); });
    static const std::string prefix = "libs/";
    for (size_t at = plain.find(prefix); at != std::string::npos; at = plain.find(prefix, at + 1)) {
        const size_t start = plain.find_first_not_of('/', at + prefix.size() - 1);
        if (start == std::string::npos) break;
        size_t end = start;
        while (end < plain.size() && (std::isalnum(static_cast<unsigned char>(plain[end])) || plain[end] == '-' || plain[end] == '_')) end++;
        const std::string library = plain.substr(start, end - start);
        std::error_code ec;
        if (!library.empty() && libraries.count(library) == 0 && fs::is_directory(engineDir / "libs" / library, ec)) return true;
    }
    return false;
}

bool projectNamesOtherLibrary(const std::vector<fs::path>& roots, const fs::path& generatedCMake, const fs::path& engineDir,
                              const std::set<std::string>& libraries) {
    static const std::set<std::string> extensions = {".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".c", ".cc", ".cpp", ".cxx", ".m", ".mm", ".cmake"};
    for (const fs::path& root : roots) {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code entryError;
            const fs::path& path = it->path();
            if (it->is_directory(entryError)) {
                // the project's hidden and build folders, .jasperengine included
                if (watch::isExcludedName(FileUtils::pathToUtf8(path.filename()))) it.disable_recursion_pending();
                continue;
            }
            std::string ext = FileUtils::pathToUtf8(path.extension());
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (extensions.count(ext) == 0 && path.filename() != "CMakeLists.txt") continue;
            if (path.lexically_normal() == generatedCMake.lexically_normal()) continue;
            std::ifstream file(path, std::ios::in | std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (namesOtherLibrary(text, engineDir, libraries)) return true;
        }
    }
    return false;
}

}
