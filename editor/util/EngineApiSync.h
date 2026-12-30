// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The engine API snapshot a project builds against (Project::copyEngineApiToProject): the
// engine's API files copied into the project, only those whose contents changed, so reopening a
// project does not touch header timestamps and rebuild its C++ scripts. A manifest beside the
// snapshot keeps each file's size and modification time, so a file whose source and copy are both
// as the last sync left them is not read again (#503: reading every file on each open took
// minutes on a loaded host).
//
// Of the vendored libraries (engine/libs) a project gets those its scripts have an include
// directory for. A project that names another one itself gets them all.

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor::engineapi {

    struct SyncStats {
        int updated = 0;   // copies written (new or changed contents)
        int read = 0;      // sources read and compared
        int skipped = 0;   // sources unchanged since the last sync, not read
        int failed = 0;    // sources that could not be read
        int removed = 0;   // copies of files no longer wanted, deleted
    };

    // Copies the files of `source` that `wanted` accepts (relative path) into `dest`, skipping the
    // directories `skipDir` names; `progress` runs once per directory entry. The manifest is a
    // regenerable cache: missing or unreadable, every file is read. A copy `wanted` no longer accepts
    // is deleted when the manifest lists it as the last sync left it: a file someone added or edited
    // stays.
    SyncStats sync(const std::filesystem::path& source, const std::filesystem::path& dest, const std::filesystem::path& manifest,
                   const std::function<bool(const std::filesystem::path& dir)>& skipDir,
                   const std::function<bool(const std::filesystem::path& relative)>& wanted,
                   const std::function<void()>& progress);

    // The engine/libs folders that `includeDirs` (engine-relative: "libs/box2d/include") reach
    std::set<std::string> includedLibraries(const std::vector<std::string>& includeDirs);

    // Whether the snapshot holds this file of engine/ (relative path): headers, shaders and the native
    // backends' sources, of `libraries` only under libs/ (null: of every library)
    bool isApiFile(const std::filesystem::path& relative, const std::set<std::string>* libraries);

    // Whether C++ or CMake `text` of a project names a library of `engineDir` that is not one of
    // `libraries` ("libs/stb/stb_image.h"), or the snapshot's folder itself (engine-api,
    // JASPERENGINE_API_DIR), from where it can reach any of them
    bool namesOtherLibrary(const std::string& text, const std::filesystem::path& engineDir, const std::set<std::string>& libraries);

    // Whether a C++ or CMake file under `roots` does. `generatedCMake`, the CMakeLists.txt the editor
    // writes, is not read.
    bool projectNamesOtherLibrary(const std::vector<std::filesystem::path>& roots, const std::filesystem::path& generatedCMake,
                                  const std::filesystem::path& engineDir, const std::set<std::string>& libraries);

}
