// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "command/MadeFiles.h"

#include "DocumentFile.h"
#include "asset/AssetTypes.h"
#include "asset/ContentHash.h"
#include "util/FileUtils.h"
#include "util/SafeWrite.h"

#include <limits>
#include <map>
#include <mutex>
#include <string>
#include <system_error>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    bool hashOfMadeFile(const fs::path& path, uint64_t& hash) {
        return ContentHash::ofFile(path, hash, std::numeric_limits<uint64_t>::max());
    }

    struct MadeDocumentList {
        std::mutex mutex;
        std::map<fs::path, std::string> sha1Of;
    };
    MadeDocumentList& madeDocumentList() {
        static MadeDocumentList list;
        return list;
    }

}

void editor::MadeFiles::add(const fs::path& path) {
    std::error_code ec;
    const auto addFile = [this](const fs::path& file, bool regular) {
        File made;
        made.path = file;
        if (regular && file.extension() != ".meta") {
            made.stamp = assetio::stampOf(file);
            made.compared = made.stamp.exists;
            if (made.compared && made.stamp.size <= HASHED_BYTES - hashedBytes) {
                hashedBytes += made.stamp.size;
                made.hashed = made.compared = hashOfMadeFile(file, made.hash);
            }
        }
        files.push_back(std::move(made));
    };
    const fs::file_status status = fs::symlink_status(path, ec);
    if (!fs::exists(status)) return;
    if (!fs::is_directory(status)) {
        addFile(path, fs::is_regular_file(status));
        return;
    }
    folders.push_back(path);
    for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entryError;
        const fs::file_status entry = it->symlink_status(entryError);
        if (fs::is_directory(entry)) folders.push_back(it->path());
        else addFile(it->path(), fs::is_regular_file(entry));
    }
}

std::set<fs::path> editor::MadeFiles::replacedFolders() const {
    std::set<fs::path> out;
    std::error_code ec;
    for (const fs::path& folder : folders) {
        // (a junction is a type of its own: no directory either)
        if (out.count(folder.parent_path()) || !fs::is_directory(fs::symlink_status(folder, ec))) out.insert(folder);
    }
    return out;
}

std::vector<StepFile> editor::MadeFiles::stepFiles(bool removed) const {
    std::vector<StepFile> out;
    const std::set<fs::path> replaced = replacedFolders();
    for (const File& file : files) {
        if (!file.compared || replaced.count(file.path.parent_path())) continue;
        StepFile entry;
        entry.path = file.path;
        entry.made = removed;
        const assetio::ReadStamp now = assetio::stampOf(file.path);
        uint64_t hash = 0;
        // (one that is gone holds nothing to lose)
        entry.changed = now.exists && now != file.stamp &&
                        (now.size != file.stamp.size || !file.hashed || !hashOfMadeFile(file.path, hash) || hash != file.hash);
        out.push_back(std::move(entry));
    }
    return out;
}

std::string editor::MadeFiles::remove() const {
    std::string first;
    size_t more = 0;
    std::error_code ec;
    const auto stays = [&first, &more](const fs::path& path, const std::string& why) {
        if (first.empty()) first = FileUtils::pathToGenericUtf8(path) + " is still there: " + why;
        else more++;
    };
    const auto there = [&ec](const fs::path& path) { return fs::exists(fs::symlink_status(path, ec)); };
    const auto gone = [&ec, &stays, &there](const fs::path& path) {
        if (!there(path)) return;
        if (FileUtils::removePath(path, ec)) {
            FileUtils::reportRemoved(path);
            return;
        }
        stays(path, !safewrite::lastScopedError().empty() ? safewrite::lastScopedError() : ec ? ec.message() : "it could not be removed");
    };
    const std::set<fs::path> replaced = replacedFolders();
    for (const fs::path& folder : replaced) {
        if (!replaced.count(folder.parent_path()) && fs::exists(fs::symlink_status(folder, ec))) {
            stays(folder, "it is no longer the folder the step made");
        }
    }
    // (a .meta goes after what it is for, and stays with one that could not be removed: it holds its GUID)
    for (const bool metas : {false, true}) {
        for (const File& file : files) {
            if ((file.path.extension() == ".meta") != metas || replaced.count(file.path.parent_path())) continue;
            if (metas && there(fs::path(file.path).replace_extension())) continue;
            gone(file.path);
            if (!metas && !there(file.path)) gone(AssetTypes::metaPathFor(file.path));
        }
    }
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
        if (!fs::is_directory(fs::symlink_status(*it, ec)) || !fs::is_empty(*it, ec) || ec) continue;
        gone(*it);
        if (!there(*it)) gone(AssetTypes::metaPathFor(*it));
    }
    return more == 0 ? first : first + " (and " + std::to_string(more) + " more)";
}

size_t editor::MadeFiles::memoryBytes() const {
    size_t bytes = files.capacity() * sizeof(File) + folders.capacity() * sizeof(fs::path);
    for (const File& file : files) bytes += file.path.native().size() * sizeof(fs::path::value_type);
    for (const fs::path& folder : folders) bytes += folder.native().size() * sizeof(fs::path::value_type);
    return bytes;
}

void editor::MadeDocuments::made(const fs::path& file) {
    std::string sha1 = DocumentFiles::fileSha1(file);
    MadeDocumentList& list = madeDocumentList();
    std::lock_guard<std::mutex> lock(list.mutex);
    list.sha1Of[file.lexically_normal()] = std::move(sha1);
}

bool editor::MadeDocuments::holds(const fs::path& file) {
    std::string sha1;
    {
        MadeDocumentList& list = madeDocumentList();
        std::lock_guard<std::mutex> lock(list.mutex);
        const auto it = list.sha1Of.find(file.lexically_normal());
        if (it == list.sha1Of.end()) return false;
        sha1 = it->second;
    }
    if (sha1.empty()) return false;
    const std::string now = DocumentFiles::fileSha1(file);
    return now == sha1 || assetio::madeByOwnWrites(now, sha1);
}

void editor::MadeDocuments::saved(const fs::path& file, bool held) {
    if (held) {
        made(file);
        return;
    }
    MadeDocumentList& list = madeDocumentList();
    std::lock_guard<std::mutex> lock(list.mutex);
    list.sha1Of.erase(file.lexically_normal());
}
