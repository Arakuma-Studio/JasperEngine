// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Finding Arm's Mali Offline Compiler (docs/specs/S108-shader-cost.md R7, R60). The candidate list is a pure function
// of an injected environment, so every system's layout is testable on any host.

#include "shadercost/ShaderCostProvider.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    // What the search reads from the machine; fromSystem() fills it from the real one
    struct MaliocEnvironment {
        std::string os;                         // "windows" "macos" "linux"
        std::string preferencePath;             // the program or its folder ("" = unset)
        std::filesystem::path projectDir;       // nothing in it is a candidate ("" = no project)
        std::filesystem::path toolFolder;       // where Use Downloaded File... unpacks: <toolchains root>/malioc
        std::filesystem::path home;
        std::function<std::optional<std::string>(const std::string&)> env;                          // nullopt when unset
        std::function<bool(const std::filesystem::path&)> isExecutable;                             // a regular file that can run
        std::function<std::vector<std::string>(const std::filesystem::path&)> folders;              // the names of a folder's folders
        std::function<std::filesystem::path(const std::filesystem::path&)> canonical;               // links resolved

        static MaliocEnvironment fromSystem(const ToolSearch& search);
    };

    struct MaliocCandidate {
        std::filesystem::path executable;
        std::string source;     // "preference" "JASPER_MALIOC" "tool_folder" "install_folder" "path"
    };

    struct MaliocCandidates {
        bool disabled = false;                      // JASPER_MALIOC is set to nothing
        std::vector<MaliocCandidate> found;         // the ones that exist, each once, in the order of R7
        std::vector<std::string> searched;          // every place looked at, in order
        std::string preferenceProblem;              // the path in Preferences names no program
    };

    // Preferences, JASPER_MALIOC, the tool folder, Arm's install folders (newest version first), PATH's absolute entries
    MaliocCandidates maliocCandidates(const MaliocEnvironment& env);

    // The program Preferences or JASPER_MALIOC means: the file itself, or the one in the folder given (malioc's own, or
    // Arm Performance Studio's)
    std::vector<std::filesystem::path> maliocPrograms(const std::filesystem::path& fileOrFolder, const std::string& os);

    // version and build from what `malioc --version` prints; false when it is another program
    bool parseMaliocVersion(const std::string& text, std::string& version, std::string& build);

    // Runs a candidate's --version; the error when it does not run or is another program
    using MaliocConfirm = std::function<bool(const std::filesystem::path& executable, ToolInstall& install, std::string& error)>;
    bool confirmMalioc(const std::filesystem::path& executable, ToolInstall& install, std::string& error);

    // The first candidate that confirms. Off the main thread with confirmMalioc.
    ToolDetection findMalioc(const MaliocEnvironment& env, const MaliocConfirm& confirm = confirmMalioc);

    // <toolchains root>/malioc
    std::filesystem::path maliocToolFolder();
    // malioc's place below that folder and below an Arm Performance Studio folder
    std::filesystem::path maliocRelativeProgram(const std::string& os);
    std::string maliocHostOs();   // "windows" "macos" "linux"

}
