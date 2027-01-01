// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The small YAML files S25 keeps per user (shortcuts.yaml and layouts/ in the config directory)
// and per user and project (.jasperengine/user/layout.yaml, organisation.yaml): read whole, and
// written with S03's atomic write under the file's own lock (<file>.lock), as settings.yaml is,
// because two editors may share them. One that is there and cannot be read is no missing one: what the
// editor starts with instead never replaces it, the next write sets it aside first.

#include <filesystem>
#include <string>

namespace jasperengine::editor::userfiles {

    // False (text empty) when the file does not exist or cannot be read (a folder): never throws for it
    bool read(const std::filesystem::path& file, std::string& text);

    // What was read is damaged and the caller starts without it: the next write sets the file aside
    void setAsideOnWrite(const std::filesystem::path& file, const std::string& reason);

    // Moves a file that cannot be read to <file>.corrupt-<YYYYmmdd-HHMMSS> and says where. True when
    // nothing is left at `file`; else false with *error, and the next write tries again before it writes
    bool setAside(const std::filesystem::path& file, const std::string& reason, std::string* error = nullptr);

    // setAside when the last read() of `file` failed or setAsideOnWrite named it, as write() does first;
    // for a writer of its own, under the file's lock
    bool setAsideUnreadable(const std::filesystem::path& file, std::string* error = nullptr);

    // Atomic, under the lock (lockFile, or <file>.lock when empty); unchanged content is not
    // rewritten. False with *error (the file keeps its previous bytes)
    bool write(const std::filesystem::path& file, const std::string& text, std::string* error = nullptr,
               const std::filesystem::path& lockFile = {});

    // Deletes the file (a layout preset) under the same lock: false with *error when it exists
    // and cannot be removed
    bool remove(const std::filesystem::path& file, std::string* error = nullptr, const std::filesystem::path& lockFile = {});

}
