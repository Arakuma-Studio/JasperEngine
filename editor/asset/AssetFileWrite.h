// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The writes of the asset identity code (meta sidecars, in-file GUID lines, the asset
// index cache) and its renames, on S03's atomic writes (engine/core/io/AtomicFile.h): a
// temporary sibling `.<file>.<pid>-<n>.je-tmp` is written, synced for documents, then
// renamed over the target, so a crash leaves either the old or the new bytes. Renames retry
// while the file is briefly locked (antivirus, indexers).

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace jasperengine::editor::assetio {

    enum class Durability { Cache, Document };

    // Unchanged content is not written (the file and its mtime stay as they are) and counts
    // as success; *written tells which happened
    bool writeFile(const std::filesystem::path& target, std::string_view bytes, Durability durability,
                   std::string* error = nullptr, bool* written = nullptr);

    bool readFile(const std::filesystem::path& path, std::string& bytes);

    // What a file was when it was read (taken before reading it)
    struct ReadStamp {
        bool exists = false;
        std::uintmax_t size = 0;
        std::filesystem::file_time_type modified{};
        bool operator==(const ReadStamp&) const = default;
    };
    ReadStamp stampOf(const std::filesystem::path& path);

    // writeFile for an edit of the bytes read after `read` was taken (a GUID line put into a
    // clip or a prefab): when the file changed since (another program saved it meanwhile),
    // nothing is written and *superseded is set, so the caller reads it again and redoes its
    // edit instead of putting the old bytes back over that save. It is asked right before the rename
    // that publishes the bytes, with `before` (what was read) by its content too: a change of the same
    // size within the file system's time step has the same stamp. That narrows the window to the rename
    // and does not close it: what is written to the file between the two is lost
    bool rewriteFile(const std::filesystem::path& target, std::string_view bytes, Durability durability, const ReadStamp& read,
                     bool* superseded, std::string* error = nullptr, const std::string* before = nullptr);

    // rewriteFile for the lines of a scene's or prefab's file that a save of the open one keeps or writes
    // itself: its GUID, a scene's id and name, labels. `before`: the bytes read. An edit of anything else
    // in the document is rewriteFile's
    bool rewriteOwnLines(const std::filesystem::path& target, const std::string& before, const std::string& bytes, const ReadStamp& read,
                         bool* superseded, std::string* error = nullptr);
    // Whether the contents with these SHA-1s differ by such edits of this session alone. Any thread
    bool sameButOwnLines(const std::string& sha1, const std::string& otherSha1);

    // A write the editor makes by itself, outside the undo history (an asset's GUID, the import settings
    // inferred for a texture), told before it is published, so undoing a step that wrote the file does not
    // take it for another program's change (command/StepFiles.h). `before`: the bytes it starts from,
    // empty: no file. A write that is a step, or the user's, is not one
    void noteOwnWrite(const std::string& before, const std::string& bytes);
    // Whether such writes alone made the contents with this SHA-1, from those with `fromSha1` or from no
    // file: nothing in them is another program's. Any thread
    bool madeByOwnWrites(const std::string& sha1, const std::string& fromSha1);

    // writeFile for a file that did not exist when it was looked at (a new meta): published only
    // while it is still absent (io::AtomicWriteOptions::createOnly). When another program created
    // it meanwhile, nothing is written and *superseded is set: the caller reads that file instead
    bool createFile(const std::filesystem::path& target, std::string_view bytes, Durability durability, bool* superseded,
                    std::string* error = nullptr);

    // Refuses to replace an existing destination
    bool renameFile(const std::filesystem::path& from, const std::filesystem::path& to, std::string* error = nullptr);

    bool isTemporarySiblingName(std::string_view filename);

}
