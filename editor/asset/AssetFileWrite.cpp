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
#include <utility>

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    struct DocumentEdits {
        std::mutex mutex;
        // per file, the SHA-1 an edit found -> the one it left
        std::unordered_map<std::string, std::unordered_map<std::string, std::string>> steps;
    };
    DocumentEdits& documentEdits() {
        static DocumentEdits edits;
        return edits;
    }
    std::string editedFileKey(const fs::path& file) {
        return FileUtils::pathToGenericUtf8(file.lexically_normal());
    }

    // One write of a scene's or prefab's file: taken before it, noted when it wrote
    class DocumentEdit {
    public:
        explicit DocumentEdit(const fs::path& file) : file(file) {
            const std::string name = FileUtils::pathToUtf8(file);
            if (Util::isSceneFile(name) || Util::isPrefabFile(name)) before = DocumentFiles::fileSha1(file);
        }
        void wrote(std::string_view bytes) {
            if (before.empty()) return;
            DocumentEdits& edits = documentEdits();
            std::lock_guard<std::mutex> lock(edits.mutex);
            edits.steps[editedFileKey(file)][before] = DocumentFiles::sha1(std::string(bytes));
        }
    private:
        const fs::path& file;
        std::string before;
    };

}

bool assetio::editedByEditor(const fs::path& file, const std::string& fromSha1, const std::string& toSha1) {
    DocumentEdits& edits = documentEdits();
    std::lock_guard<std::mutex> lock(edits.mutex);
    const auto steps = edits.steps.find(editedFileKey(file));
    if (steps == edits.steps.end()) {
        return false;
    }
    std::string at = fromSha1;
    // (an edit and its undo lead back: no more steps than there are)
    for (size_t i = 0; i < steps->second.size(); i++) {
        const auto next = steps->second.find(at);
        if (next == steps->second.end()) return false;
        at = next->second;
        if (at == toSha1) return true;
    }
    return false;
}

bool assetio::writeFile(const fs::path& target, std::string_view bytes, Durability durability,
                        std::string* error, bool* written) {
    io::AtomicWriteOptions options;
    options.durability = durability == Durability::Document ? io::Durability::Document : io::Durability::Cache;
    options.skipIfUnchanged = true;
    DocumentEdit edit(target);
    const io::WriteResult result = io::writeFileAtomic(target, bytes, options);
    if (result.written()) {
        edit.wrote(bytes);
    }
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
    stamp.size = fs::file_size(path, ec);
    if (ec) return ReadStamp();
    stamp.modified = fs::last_write_time(path, ec);
    if (ec) return ReadStamp();
    stamp.exists = true;
    return stamp;
}

bool assetio::rewriteFile(const fs::path& target, std::string_view bytes, Durability durability, const ReadStamp& read,
                          bool* superseded, std::string* error) {
    if (superseded) *superseded = false;
    io::AtomicWriteOptions options;
    options.durability = durability == Durability::Document ? io::Durability::Document : io::Durability::Cache;
    options.skipIfUnchanged = true;
    // polled right before the publish rename: the window left is that rename
    options.shouldCancel = [&target, &read]() { return stampOf(target) != read; };
    DocumentEdit edit(target);
    const io::WriteResult result = io::writeFileAtomic(target, bytes, options);
    if (result.written()) {
        edit.wrote(bytes);
    }
    if (result.error == io::WriteError::Cancelled) {
        if (superseded) *superseded = true;
        return false;
    }
    if (!result.ok() && error) {
        *error = io::describeWriteError(result);
    }
    return result.ok();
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
