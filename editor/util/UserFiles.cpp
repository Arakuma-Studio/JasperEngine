// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "UserFiles.h"

#include "DocumentFile.h"
#include "Out.h"
#include "util/FileUtils.h"
#include "io/AtomicFile.h"
#include "io/ScopedFileLock.h"

#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <system_error>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    std::filesystem::path lockFor(const std::filesystem::path& file, const std::filesystem::path& lockFile) {
        if (!lockFile.empty()) return lockFile;
        std::filesystem::path lock = file;
        lock += ".lock";
        return lock;
    }

    // The files whose last read failed although they are there, and why
    class Unreadable {
    public:
        void remember(const std::filesystem::path& file, const std::string& reason) {
            std::lock_guard<std::mutex> guard(mutex);
            reasons[file.lexically_normal()] = reason;
        }
        void forget(const std::filesystem::path& file) {
            std::lock_guard<std::mutex> guard(mutex);
            reasons.erase(file.lexically_normal());
        }
        // empty: it was read, or is missing
        std::string reason(const std::filesystem::path& file) {
            std::lock_guard<std::mutex> guard(mutex);
            const auto found = reasons.find(file.lexically_normal());
            return found == reasons.end() ? std::string() : found->second;
        }

    private:
        std::mutex mutex;
        std::map<std::filesystem::path, std::string> reasons;
    };

    Unreadable& unreadable() {
        static Unreadable files;
        return files;
    }

}

bool userfiles::read(const std::filesystem::path& file, std::string& text) {
    text.clear();
    std::error_code ec;
    const std::filesystem::file_type type = std::filesystem::status(file, ec).type();
    if (type == std::filesystem::file_type::not_found || file.empty()) {
        unreadable().forget(file);
        return false;
    }
    // (a folder opens as a file does on Linux and macOS, and a pipe would wait for its writer)
    if (type == std::filesystem::file_type::regular) {
        std::ifstream in(file, std::ios::binary);
        // (read() marks the stream bad on a read error, where a streambuf iterator throws)
        char block[16384];
        while (in.read(block, sizeof(block)) || in.gcount() > 0) text.append(block, static_cast<size_t>(in.gcount()));
        if (in.is_open() && !in.bad()) {
            unreadable().forget(file);
            return true;
        }
        text.clear();
    }
    setAsideOnWrite(file, "it could not be opened or read");
    return false;
}

void userfiles::setAsideOnWrite(const std::filesystem::path& file, const std::string& reason) {
    unreadable().remember(file, reason);
}

bool userfiles::setAside(const std::filesystem::path& file, const std::string& reason, std::string* error) {
    std::error_code ec;
    if (std::filesystem::status(file, ec).type() == std::filesystem::file_type::not_found) return true;
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
    io::AtomicWriteOptions options;
    options.createOnly = true;      // never over one set aside in the same second
    for (int n = 1;; n++) {
        std::filesystem::path aside = file;
        aside += std::string(".corrupt-") + stamp + (n > 1 ? "-" + std::to_string(n) : std::string());
        if (io::renameWithRetry(file, aside, options, ec)) {
            Out::warning("\"%s\" could not be read (%s); set aside as \"%s\".", FileUtils::pathToUtf8(file).c_str(), reason.c_str(),
                         FileUtils::pathToUtf8(aside).c_str());
            return true;
        }
        if (ec != std::errc::file_exists || n >= 100) break;
    }
    // a caller that goes on without the file still does not save over it
    setAsideOnWrite(file, reason);
    if (error) {
        *error = "\"" + FileUtils::pathToUtf8(file) + "\" could not be read (" + reason + ") nor set aside (" + ec.message() +
                 "); nothing was written over it.";
    }
    return false;
}

bool userfiles::setAsideUnreadable(const std::filesystem::path& file, std::string* error) {
    std::error_code ec;
    const std::string reason = unreadable().reason(file);
    // (a write fails at a folder by itself)
    if (reason.empty() || !std::filesystem::is_regular_file(file, ec)) return true;
    return setAside(file, reason, error);
}

bool userfiles::write(const std::filesystem::path& file, const std::string& text, std::string* error,
                      const std::filesystem::path& lockFile) {
    std::error_code ec;
    if (!file.parent_path().empty()) std::filesystem::create_directories(file.parent_path(), ec);
    io::ScopedFileLock lock(lockFor(file, lockFile));
    if (!lock.isLocked() && lock.getStatus() != io::ScopedFileLock::Status::Unsupported) {
        if (error) *error = lock.failureReason();
        return false;
    }
    // (one that could not be read when the caller did may be readable by now: a virus scanner had it)
    if (std::string before; unreadable().reason(file).empty()) read(file, before);
    if (!setAsideUnreadable(file, error)) return false;
    io::AtomicWriteOptions options;
    options.durability = io::Durability::Document;
    options.skipIfUnchanged = true;
    const io::WriteResult result = io::writeFileAtomic(file, text, options);
    if (!result.ok()) {
        if (error) *error = DocumentFiles::saveFailureMessage(file, result);
        return false;
    }
    unreadable().forget(file);
    return true;
}

bool userfiles::remove(const std::filesystem::path& file, std::string* error, const std::filesystem::path& lockFile) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return true;
    io::ScopedFileLock lock(lockFor(file, lockFile));
    std::filesystem::remove(file, ec);
    if (ec) {
        if (error) *error = "Could not delete " + file.generic_string() + ": " + ec.message();
        return false;
    }
    return true;
}
