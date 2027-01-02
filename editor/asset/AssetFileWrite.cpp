// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AssetFileWrite.h"

#include "DocumentFile.h"
#include "io/AtomicFile.h"
#include "io/watch/FileWatchService.h"
#include "io/watch/SharedFileReader.h"
#include "util/FileUtils.h"
#include "util/Util.h"
#include "util/SafeWrite.h"

#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // Contents by their SHA-1; those of one group come from each other by the editor's own edits alone
    struct ContentGroups {
        std::mutex mutex;
        std::unordered_map<std::string, size_t> groupOf;
        std::unordered_set<size_t> fromNothing;     // the groups with a file the editor made
        size_t next = 0;

        void join(const std::string& from, const std::string& to) {
            std::lock_guard<std::mutex> lock(mutex);
            const auto [known, added] = groupOf.try_emplace(from, next);
            if (added) next++;
            const size_t group = known->second;
            const auto [left, first] = groupOf.try_emplace(to, group);
            if (const size_t old = left->second; !first && old != group) {
                for (auto& [sha1, of] : groupOf) {
                    if (of == old) of = group;
                }
                if (fromNothing.erase(old)) fromNothing.insert(group);
            }
        }
        void make(const std::string& sha1) {
            std::lock_guard<std::mutex> lock(mutex);
            const auto [known, added] = groupOf.try_emplace(sha1, next);
            if (added) next++;
            fromNothing.insert(known->second);
        }
        bool same(const std::string& sha1, const std::string& otherSha1, bool orMade) {
            std::lock_guard<std::mutex> lock(mutex);
            const auto one = groupOf.find(sha1);
            if (one == groupOf.end()) return false;
            if (orMade && fromNothing.count(one->second)) return true;
            const auto other = groupOf.find(otherSha1);
            return other != groupOf.end() && one->second == other->second;
        }
    };
    // by the lines rewriteOwnLines writes
    ContentGroups& ownLinesGroups() {
        static ContentGroups groups;
        return groups;
    }
    // by the writes outside the undo history (labels are steps of it: theirs are not here)
    ContentGroups& ownWriteGroups() {
        static ContentGroups groups;
        return groups;
    }

}

bool assetio::sameButOwnLines(const std::string& sha1, const std::string& otherSha1) {
    return ownLinesGroups().same(sha1, otherSha1, false);
}

void assetio::noteOwnWrite(const std::string& before, const std::string& bytes) {
    if (bytes == before) return;
    if (before.empty()) ownWriteGroups().make(DocumentFiles::sha1(bytes));
    else ownWriteGroups().join(DocumentFiles::sha1(before), DocumentFiles::sha1(bytes));
}

bool assetio::madeByOwnWrites(const std::string& sha1, const std::string& fromSha1) {
    return ownWriteGroups().same(sha1, fromSha1, true);
}

bool assetio::writeFile(const fs::path& target, std::string_view bytes, Durability durability,
                        std::string* error, bool* written) {
    io::AtomicWriteOptions options;
    options.durability = durability == Durability::Document ? io::Durability::Document : io::Durability::Cache;
    options.skipIfUnchanged = true;
    const io::WriteResult result = io::writeFileAtomic(target, bytes, options);
    if (written) {
        *written = result.written();
    }
    if (!result.ok() && error) {
        *error = io::describeWriteError(result);
    }
    return result.ok();
}

assetio::ReadStamp assetio::stampOf(const fs::path& path) {
    ReadStamp stamp;
    std::error_code ec;
    // (Windows gives a folder a size, other systems an error: it is no file on any)
    if (!fs::is_regular_file(path, ec)) return ReadStamp();
    stamp.size = fs::file_size(path, ec);
    if (ec) return ReadStamp();
    stamp.modified = fs::last_write_time(path, ec);
    if (ec) return ReadStamp();
    stamp.exists = true;
    return stamp;
}

bool assetio::rewriteFile(const fs::path& target, std::string_view bytes, Durability durability, const ReadStamp& read,
                          bool* superseded, std::string* error, const std::string* before) {
    if (superseded) *superseded = false;
    io::AtomicWriteOptions options;
    options.durability = durability == Durability::Document ? io::Durability::Document : io::Durability::Cache;
    options.skipIfUnchanged = true;
    // polled right before the publish rename: the window left is that rename
    options.shouldCancel = [&target, &read, before]() {
        if (stampOf(target) != read) return true;
        std::string now;
        return before && (!readFile(target, now) || now != *before);
    };
    const io::WriteResult result = io::writeFileAtomic(target, bytes, options);
    if (result.error == io::WriteError::Cancelled) {
        if (superseded) *superseded = true;
        return false;
    }
    if (!result.ok() && error) {
        *error = io::describeWriteError(result);
    }
    return result.ok();
}

bool assetio::rewriteOwnLines(const fs::path& target, const std::string& before, const std::string& bytes, const ReadStamp& read,
                              bool* superseded, std::string* error) {
    // the group first: a scene save's worker can read the file as soon as it is there. (One for bytes that
    // are not written after all says nothing false)
    const std::string name = FileUtils::pathToUtf8(target);
    if (bytes != before && (Util::isSceneFile(name) || Util::isPrefabFile(name))) {
        ownLinesGroups().join(DocumentFiles::sha1(before), DocumentFiles::sha1(bytes));
    }
    return rewriteFile(target, bytes, Durability::Document, read, superseded, error, &before);
}

bool assetio::createFile(const fs::path& target, std::string_view bytes, Durability durability, bool* superseded, std::string* error) {
    if (superseded) *superseded = false;
    io::AtomicWriteOptions options;
    options.durability = durability == Durability::Document ? io::Durability::Document : io::Durability::Cache;
    options.createOnly = true;
    const io::WriteResult result = io::writeFileAtomic(target, bytes, options);
    std::error_code ec;
    if (result.error == io::WriteError::Exists && fs::is_regular_file(target, ec)) {
        if (superseded) *superseded = true;
        return false;
    }
    if (!result.ok() && error) {
        *error = io::describeWriteError(result);
    }
    return result.ok();
}

bool assetio::readFile(const fs::path& path, std::string& bytes) {
    // shared for deletion on Windows (std::ifstream never is): a file the database or a background
    // job reads can still be deleted or replaced meanwhile, by the user or another program
    std::string read;
    if (!SharedFileReader::readAll(path, read)) {
        return false;
    }
    bytes = std::move(read);
    return true;
}

bool assetio::renameFile(const fs::path& from, const fs::path& to, std::string* error) {
    std::error_code ec;
    if (fs::exists(to, ec)) {
        if (error) *error = "\"" + to.generic_string() + "\" already exists";
        return false;
    }
    if (!to.parent_path().empty()) {
        FileUtils::createDirectories(to.parent_path(), ec);
    }
    ec.clear();
    // the editor's own move: the file watcher does not report it back (S05 R10)
    ScopedExpectedWrite expected(to);
    // inside a write scope (an MCP call, a step it made: util/SafeWrite.h) the rename goes
    // beneath the scope's root, never through a link planted on the way
    if (const FileUtils::ScopedOps* ops = FileUtils::scopedOps()) {
        const int scoped = ops->rename(from, to, ec);
        if (scoped == 0) {
            if (error) *error = safewrite::lastScopedError().empty() ? ec.message() : safewrite::lastScopedError();
            return false;
        }
        if (scoped == 1) {
            expected.reportedMoved(from, to);
            return true;
        }
        ec.clear();
    }
    if (!io::renameWithRetry(from, to, ec)) {
        if (error) *error = ec.message();
        return false;
    }
    expected.reportedMoved(from, to);
    return true;
}

bool assetio::isTemporarySiblingName(std::string_view filename) {
    return io::isTemporarySiblingName(filename);
}
