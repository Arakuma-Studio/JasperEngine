// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "export/AssetNameSpelling.h"

#include "Out.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "asset/AssetIndex.h"
#include "asset/TextReferences.h"
#include "export/AssetStripping.h"
#include "io/ContentReads.h"
#include "io/FileData.h"
#include "util/AssetDatabase.h"
#include "util/EditorScripts.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <cctype>
#include <set>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    std::string foldName(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // What the open project loads: each spelling is looked at once
    struct NameSpellingWatch {
        NameSpellingWatch(const fs::path& project): projectPath(project), lookup(project) {
            prefix = FileUtils::pathToGenericUtf8(project.lexically_normal());
            if (!prefix.empty() && prefix.back() != '/') prefix += '/';
        }
        fs::path projectPath;
        std::string prefix;
        NameSpellingLookup lookup;
        std::mutex mutex;
        std::unordered_set<std::string> seen;      // as opened
        std::unordered_set<std::string> warned;    // project-relative
    };

    std::mutex nameSpellingWatchMutex;
    std::shared_ptr<NameSpellingWatch> nameSpellingWatch;

    void nameSpellingOpened(const char* path) {
        if (!path || !*path) return;
        std::shared_ptr<NameSpellingWatch> watch;
        {
            std::lock_guard<std::mutex> lock(nameSpellingWatchMutex);
            watch = nameSpellingWatch;
        }
        if (!watch) return;
        {
            std::lock_guard<std::mutex> lock(watch->mutex);
            if (!watch->seen.insert(path).second) return;
        }
        std::string file = FileUtils::pathToGenericUtf8(FileUtils::pathFromUtf8(FileData::getSystemPath(path)).lexically_normal());
        if (file.rfind(watch->prefix, 0) != 0) return;
        file = file.substr(watch->prefix.size());
        // the editor's own files (.jasperengine/)
        if (file.empty() || file[0] == '.') return;
        const std::string real = watch->lookup.realName(file);
        if (real.empty()) return;
        {
            // "x.png" and "asset://x.png" are one path
            std::lock_guard<std::mutex> lock(watch->mutex);
            if (!watch->warned.insert(file).second) return;
        }
        Out::warning(assetnames::message(file, real));
    }

}

const NameSpellingLookup::Directory& NameSpellingLookup::list(const std::string& relative) {
    const fs::path folder = root / FileUtils::pathFromUtf8(relative);
    std::error_code ec;
    const fs::file_time_type time = fs::last_write_time(folder, ec);
    const auto [found, added] = directories.try_emplace(relative);
    Directory& directory = found->second;
    if (!added && directory.time == time) return directory;
    directory = Directory();
    directory.time = time;
    ec.clear();
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::string name = FileUtils::pathToUtf8(it->path().filename());
        directory.byFolded.emplace(foldName(name), name);
        directory.names.insert(std::move(name));
    }
    return directory;
}

std::string NameSpellingLookup::realName(const std::string& relative) {
    std::lock_guard<std::mutex> lock(mutex);
    std::string real;
    for (size_t begin = 0; begin <= relative.size();) {
        const size_t end = std::min(relative.find('/', begin), relative.size());
        std::string name = relative.substr(begin, end - begin);
        const Directory& directory = list(real);
        if (!directory.names.count(name)) {
            const auto other = directory.byFolded.find(foldName(name));
            if (other == directory.byFolded.end()) return std::string();
            name = other->second;
        }
        real += (real.empty() ? "" : "/") + name;
        begin = end + 1;
    }
    return real == relative ? std::string() : real;
}

std::string assetnames::message(const std::string& named, const std::string& real) {
    return named + " is written with the wrong upper or lower case: the file is " + real + ". Windows and macOS find it anyway; a game on "
           "Android, iOS, Linux or the web, or with its content in a pack, does not. Write the name as the file has it.";
}

void assetnames::watch(const fs::path& projectPath) {
    {
        std::lock_guard<std::mutex> lock(nameSpellingWatchMutex);
        nameSpellingWatch = std::make_shared<NameSpellingWatch>(projectPath);
    }
    ContentReads::setObserver(&nameSpellingOpened, ContentReads::Slot::NameSpelling);
}

void assetnames::unwatch(const fs::path& projectPath) {
    std::lock_guard<std::mutex> lock(nameSpellingWatchMutex);
    // another project opened since keeps its own
    if (!nameSpellingWatch || nameSpellingWatch->projectPath != projectPath) return;
    ContentReads::setObserver(nullptr, ContentReads::Slot::NameSpelling);
    nameSpellingWatch.reset();
}

void assetnames::recheck() {
    std::lock_guard<std::mutex> lock(nameSpellingWatchMutex);
    if (!nameSpellingWatch) return;
    std::lock_guard<std::mutex> seen(nameSpellingWatch->mutex);
    nameSpellingWatch->seen.clear();
}

std::vector<assetnames::Named> assetnames::findIn(Project& project, const std::vector<std::pair<std::string, std::vector<std::string>>>& cooked,
                                                  const std::function<bool(const std::string&)>& ships) {
    const fs::path projectPath = project.getProjectPath();
    const AssetIndex::Roots roots = project.getAssetRoots();
    project.getAssetIndex().waitUntilReady();
    NameSpellingLookup lookup(projectPath);
    std::vector<Named> found;
    std::set<std::pair<std::string, std::string>> said;
    auto check = [&](const std::string& source, const std::vector<std::string>& candidates) {
        std::string named, real;
        for (const std::string& candidate : candidates) {
            const std::string spelled = lookup.realName(candidate);
            std::error_code ec;
            if (spelled.empty()) {
                // spelled right: that is the file meant
                if (fs::is_regular_file(projectPath / FileUtils::pathFromUtf8(candidate), ec)) return;
            } else if (real.empty() && fs::is_regular_file(projectPath / FileUtils::pathFromUtf8(spelled), ec)) {
                named = candidate;
                real = spelled;
            }
        }
        if (!real.empty() && said.insert({source, named}).second) found.push_back({source, named, real});
    };
    for (const auto& [source, strings] : cooked)
        for (const std::string& text : strings) check(source, literalPathCandidates(text, roots));
    std::vector<AssetDatabase::AssetInfo> sources;
    project.getAssetDatabase().forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        const bool text = info.type == AssetType::Script || info.type == AssetType::UIDocument || info.type == AssetType::Stylesheet ||
                          info.type == AssetType::Data || info.type == AssetType::DataAsset || info.type == AssetType::Dialogue;
        if (text && ships(info.path)) sources.push_back(info);
    });
    std::sort(sources.begin(), sources.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    for (const AssetDatabase::AssetInfo& info : sources) {
        const fs::path absolute = projectPath / FileUtils::pathFromUtf8(info.path);
        if (EditorScripts::isEditorOnlyScript(absolute, projectPath)) continue;
        // require(), src=, url(), @import: relative to their document, as the index resolved them
        for (const DepEdge& edge : project.getAssetIndex().fileEdgesOf(info.guid))
            if (!edge.targetPath.empty()) check(info.path, {edge.targetPath});
        const std::string extension = foldName(FileUtils::pathToUtf8(absolute.extension()));
        const bool document = info.type == AssetType::UIDocument;
        if (info.type == AssetType::Stylesheet || (info.type == AssetType::Data && extension != ".json")) continue;
        std::string text;
        if (!assetio::readFile(absolute, text)) continue;
        if (document) text = TextReferences::inlineLua(text);
        for (const std::string& literal : TextReferences::scanStringLiterals(text, extension == ".lua" || document))
            check(info.path, literalPathCandidates(literal, roots));
    }
    return found;
}
