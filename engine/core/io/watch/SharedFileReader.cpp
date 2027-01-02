// Copyright (c) 2026 Gamecrafters Guild Limited and contributors (OpenEngine, MIT)
// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// From OpenEngine's Engine/Modules/AssetCore/Source/SharedFileRead.cpp (NOTICE.md).

#include "SharedFileReader.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>

using namespace jasperengine;

namespace fs = std::filesystem;

namespace {

    std::mutex readFaultMutex;
    std::shared_ptr<const ReadFaultInjector> readFaultInjector;
    std::atomic<bool> hasReadFaultInjector{false};

    bool readFaultAt(const fs::path& path, uint64_t offset) {
        std::shared_ptr<const ReadFaultInjector> injector;
        {
            std::lock_guard<std::mutex> lock(readFaultMutex);
            injector = readFaultInjector;
        }
        return injector && (*injector)(path, offset);
    }

}

void jasperengine::setReadFaultInjector(ReadFaultInjector injector) {
    std::lock_guard<std::mutex> lock(readFaultMutex);
    readFaultInjector = injector ? std::make_shared<const ReadFaultInjector>(std::move(injector)) : nullptr;
    hasReadFaultInjector.store(readFaultInjector != nullptr, std::memory_order_release);
}

SharedFileReader::SharedFileReader(const fs::path& path) {
    open(path);
}

SharedFileReader::~SharedFileReader() {
    close();
}

SharedFileReader::SharedFileReader(SharedFileReader&& other) noexcept {
    *this = std::move(other);
}

SharedFileReader& SharedFileReader::operator=(SharedFileReader&& other) noexcept {
    if (this != &other) {
        close();
#ifdef _WIN32
        handle = other.handle;
        other.handle = nullptr;
#else
        fd = other.fd;
        other.fd = -1;
#endif
        faultPath = std::move(other.faultPath);
        other.faultPath.clear();
        faultOffset = other.faultOffset;
    }
    return *this;
}

#ifdef _WIN32

namespace {

    HANDLE openShared(const wchar_t* path) {
        return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    }

}

bool SharedFileReader::open(const fs::path& path) {
    close();
    HANDLE h = openShared(path.c_str());
    if (h == INVALID_HANDLE_VALUE) return false;
    handle = h;
    if (hasReadFaultInjector.load(std::memory_order_acquire)) faultPath = path;
    return true;
}

void SharedFileReader::close() {
    if (handle) {
        CloseHandle(static_cast<HANDLE>(handle));
        handle = nullptr;
    }
    faultPath.clear();
    faultOffset = 0;
}

bool SharedFileReader::isOpen() const {
    return handle != nullptr;
}

int64_t SharedFileReader::size() const {
    if (!handle) return -1;
    LARGE_INTEGER value{};
    if (!GetFileSizeEx(static_cast<HANDLE>(handle), &value)) return -1;
    return static_cast<int64_t>(value.QuadPart);
}

bool SharedFileReader::seekTo(uint64_t offset) {
    if (!handle) return false;
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    faultOffset = offset;
    return SetFilePointerEx(static_cast<HANDLE>(handle), position, nullptr, FILE_BEGIN) != 0;
}

int64_t SharedFileReader::read(void* dst, uint64_t bytes) {
    if (!handle) return -1;
    uint8_t* out = static_cast<uint8_t*>(dst);
    uint64_t total = 0;
    while (total < bytes) {
        const DWORD chunk = static_cast<DWORD>(std::min<uint64_t>(bytes - total, faultPath.empty() ? 64ull * 1024ull * 1024ull : kFaultChunkSize));
        if (!faultPath.empty() && readFaultAt(faultPath, faultOffset)) return -1;
        DWORD got = 0;
        if (!::ReadFile(static_cast<HANDLE>(handle), out + total, chunk, &got, nullptr)) return -1;
        if (got == 0) break;
        total += got;
        faultOffset += got;
    }
    return static_cast<int64_t>(total);
}

FILE* SharedFileReader::openStream(const char* utf8Path) {
    if (!utf8Path) return nullptr;
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Path, -1, nullptr, 0);
    if (length <= 0) return nullptr;
    std::wstring wide(static_cast<size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Path, -1, wide.data(), length) <= 0) return nullptr;
    HANDLE h = openShared(wide.c_str());
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(h), _O_RDONLY | _O_BINARY);
    if (descriptor == -1) {
        CloseHandle(h);
        return nullptr;
    }
    FILE* stream = _fdopen(descriptor, "rb");
    if (!stream) _close(descriptor);   // closes the handle too
    return stream;
}

#else

bool SharedFileReader::open(const fs::path& path) {
    close();
    int descriptor;
    do {
        descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) return false;
    fd = descriptor;
    if (hasReadFaultInjector.load(std::memory_order_acquire)) faultPath = path;
    return true;
}

void SharedFileReader::close() {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
    faultPath.clear();
    faultOffset = 0;
}

bool SharedFileReader::isOpen() const {
    return fd >= 0;
}

int64_t SharedFileReader::size() const {
    if (fd < 0) return -1;
    struct stat st{};
    if (::fstat(fd, &st) != 0) return -1;
    return static_cast<int64_t>(st.st_size);
}

bool SharedFileReader::seekTo(uint64_t offset) {
    if (fd < 0) return false;
    faultOffset = offset;
    return ::lseek(fd, static_cast<off_t>(offset), SEEK_SET) != static_cast<off_t>(-1);
}

int64_t SharedFileReader::read(void* dst, uint64_t bytes) {
    if (fd < 0) return -1;
    uint8_t* out = static_cast<uint8_t*>(dst);
    uint64_t total = 0;
    while (total < bytes) {
        const size_t chunk = static_cast<size_t>(std::min<uint64_t>(bytes - total, faultPath.empty() ? 64ull * 1024ull * 1024ull : kFaultChunkSize));
        if (!faultPath.empty() && readFaultAt(faultPath, faultOffset)) return -1;
        const ssize_t got = ::read(fd, out + total, chunk);
        if (got < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (got == 0) break;
        total += static_cast<uint64_t>(got);
        faultOffset += static_cast<uint64_t>(got);
    }
    return static_cast<int64_t>(total);
}

FILE* SharedFileReader::openStream(const char* utf8Path) {
    // POSIX opens never block a rename over the file
    return utf8Path ? std::fopen(utf8Path, "rb") : nullptr;
}

#endif

namespace {

    // The size is only what the first buffer holds: a file can grow or shrink while it is read, and some
    // say 0 and are not empty (/proc) or cannot be read at all (a folder on btrfs)
    template <typename Bytes>
    bool readToEnd(const fs::path& path, Bytes& out) {
        out.clear();
        SharedFileReader reader;
        if (!reader.open(path)) return false;
        size_t used = 0;
        out.resize(static_cast<size_t>(std::max<int64_t>(reader.size(), 0)) + 1);
        while (true) {
            const int64_t got = reader.read(out.data() + used, out.size() - used);
            if (got < 0) {
                out.clear();
                return false;
            }
            used += static_cast<size_t>(got);
            if (used < out.size()) break;   // read() fills the buffer unless the file ends
            out.resize(used + std::max<size_t>(used / 2, 64 * 1024));
        }
        out.resize(used);
        return true;
    }

}

bool SharedFileReader::readAll(const fs::path& path, std::vector<uint8_t>& out) {
    return readToEnd(path, out);
}

bool SharedFileReader::readAll(const fs::path& path, std::string& out) {
    return readToEnd(path, out);
}
