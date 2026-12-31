// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LaunchArgsFile.h"

#include "json.hpp"

#include <algorithm>
#include <ctime>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace jasperengine::player {

bool takePrivateFile(const std::string& path, const char* what, size_t maxBytes, int maxAgeSeconds, std::string& text, std::string& problem) {
    problem.clear();
#if defined(_WIN32)
    (void)path;
    (void)what;
    (void)maxBytes;
    (void)maxAgeSeconds;
    (void)text;
    return false;
#else
    const std::string name = what;
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0) return false;
    if (!S_ISREG(info.st_mode)) {
        problem = name + " is not a plain file";
    } else if (info.st_uid != ::getuid()) {
        problem = name + " belongs to another user";
    } else if ((info.st_mode & 077) != 0) {
        problem = name + " may be read by others (mode " + std::to_string(info.st_mode & 0777) + ")";
    } else if (maxAgeSeconds > 0 && std::time(nullptr) - info.st_mtime > maxAgeSeconds) {
        problem = name + " is of an earlier launch";
    } else {
        std::string bytes;
        const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
        ssize_t n = -1;
        if (fd >= 0) {
            char block[4096];
            while ((n = ::read(fd, block, sizeof(block))) > 0 && bytes.size() <= maxBytes) bytes.append(block, static_cast<size_t>(n));
            ::close(fd);
        }
        if (n < 0 || bytes.empty()) problem = name + " is empty or unreadable";
        else if (bytes.size() > maxBytes) problem = name + " is over " + std::to_string(maxBytes) + " bytes";
        else text = std::move(bytes);
    }
    // used once, whatever it held
    ::unlink(path.c_str());
    return problem.empty();
#endif
}

bool readLaunchArgsFile(const std::string& path, std::vector<std::string>& args, std::string& problem) {
    std::string text;
    if (!takePrivateFile(path, "the launch arguments file", LAUNCH_ARGS_MAX_BYTES, LAUNCH_ARGS_MAX_AGE_SECONDS, text, problem)) return false;
    const nlohmann::json list = nlohmann::json::parse(text, nullptr, false);
    if (!list.is_array() || !std::all_of(list.begin(), list.end(), [](const nlohmann::json& item) { return item.is_string(); })) {
        problem = "the launch arguments file is not a list of strings";
        return false;
    }
    args = list.get<std::vector<std::string>>();
    return true;
}

}
