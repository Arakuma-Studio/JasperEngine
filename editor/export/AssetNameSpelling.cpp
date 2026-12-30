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
#include "util/StringUtils.h"

#include <hb.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // The letters of a name whatever form its accents are stored in: a Mac's file dialogs and older disks write
    // e + U+0301 where a keyboard types U+00E9, and macOS takes either for the other
    std::u32string decomposedName(const std::string& text) {
        bool invalid = false;
        std::u32string out;
        hb_unicode_funcs_t* const unicode = hb_unicode_funcs_get_default();
        const std::function<void(hb_codepoint_t)> add = [&](hb_codepoint_t letter) {
            hb_codepoint_t first = 0, second = 0;
            if (hb_unicode_decompose(unicode, letter, &first, &second)) {
                add(first);
                if (second) add(second);
                return;
            }
            // the marks on one letter in their canonical order
            const auto order = [&](hb_codepoint_t c) { return hb_unicode_combining_class(unicode, c); };
            size_t at = out.size();
            if (order(letter) != HB_UNICODE_COMBINING_CLASS_NOT_REORDERED)
                while (at > 0 && order(out[at - 1]) > order(letter)) at--;
            out.insert(at, 1, static_cast<char32_t>(letter));
        };
        for (const uint32_t letter : StringUtils::decodeUtf8ToCodepoints(text, invalid)) add(letter);
        // not text: only itself
        if (invalid) return std::u32string(text.begin(), text.end());
        return out;
    }

    // and whatever their case (Latin, Greek and Cyrillic; an accented letter is its base letter here)
    std::u32string foldName(const std::string& text) {
        std::u32string letters = decomposedName(text);
        for (char32_t& c : letters) {
            if ((c >= U'A' && c <= U'Z') || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F)) c += 32;
            else if (c >= 0x400 && c <= 0x40F) c += 80;
        }
        return letters;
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
    if (decomposedName(named) == decomposedName(real))
        return named + " looks like the file's name, but its accented letters are stored in another form (a letter and its accent apart). macOS finds "
               "it anyway; Windows, Linux, Android and the web, or a game with its content in a pack, do not. Rename the file in the Project window, "
               "typing its name, or copy the file's name into what names it.";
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
        const std::u32string extension = foldName(FileUtils::pathToUtf8(absolute.extension()));
        const bool document = info.type == AssetType::UIDocument;
        if (info.type == AssetType::Stylesheet || (info.type == AssetType::Data && extension != U".json")) continue;
        std::string text;
        if (!assetio::readFile(absolute, text)) continue;
        if (document) text = TextReferences::inlineLua(text);
        for (const std::string& literal : TextReferences::scanStringLiterals(text, extension == U".lua" || document))
            check(info.path, literalPathCandidates(literal, roots));
    }
    return found;
}
