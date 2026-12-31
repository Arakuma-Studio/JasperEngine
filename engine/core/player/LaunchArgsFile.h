// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Android: the launch arguments a system property cannot carry (it holds 91 bytes and no blanks inside an argument).
// Build And Run and run_build write them with run-as into the app's own files folder, a JSON list of strings that only the
// app's user can read, and a Development player takes them once at start (docs/specs/build-and-run-on-device.md R4).
// Release players never look: the check is compiled only when JASPERENGINE_DEVELOPMENT_BUILD is set.

#include "Export.h"

#include <cstddef>
#include <string>
#include <vector>

namespace jasperengine::player {

    // the file's name inside the app's files folder
    inline constexpr const char* LAUNCH_ARGS_FILE = ".je-launch-args";
    inline constexpr size_t LAUNCH_ARGS_MAX_BYTES = 64 * 1024;
    // the editor starts the app right after writing it: one older than this was left by a launch that never happened (the
    // cable came out), and a later start from the phone's home screen must not run with it
    inline constexpr int LAUNCH_ARGS_MAX_AGE_SECONDS = 60;

    // A file handed over for this process alone, read once and deleted whatever it held. Taken only when it is a plain file
    // of this process's user that no other user may read or write; else `problem` says why (`what` names it in the text:
    // "the token file"), as it does for one written over maxAgeSeconds ago (0: any age). False with `problem` empty when there
    // is no file. Not on Windows: always false.
    JASPERENGINE_API bool takePrivateFile(const std::string& path, const char* what, size_t maxBytes, int maxAgeSeconds, std::string& text,
                                          std::string& problem);

    // The arguments in `path`, taken as takePrivateFile does. False with `problem` empty when there is no file.
    JASPERENGINE_API bool readLaunchArgsFile(const std::string& path, std::vector<std::string>& args, std::string& problem);

    // The gate: a release player compiles to a constant nothing (Development false), touching no file
    template <bool Development>
    bool takeLaunchArgsFor(const std::string& path, std::vector<std::string>& args, std::string& problem) {
        if constexpr (Development) {
            return readLaunchArgsFile(path, args, problem);
        } else {
            (void)path;
            (void)args;
            (void)problem;
            return false;
        }
    }

#if defined(JASPERENGINE_DEVELOPMENT_BUILD) && JASPERENGINE_DEVELOPMENT_BUILD
    inline constexpr bool LAUNCH_ARGS_FILE_READ = true;
#else
    inline constexpr bool LAUNCH_ARGS_FILE_READ = false;
#endif

    // What Engine::systemInit gets as its command line: the launch arguments the engine reads by itself (--profile,
    // --profile-capture, --log-level), after a program's name as on a desktop. An app has no command line, so a release
    // player gets an empty one. Called before the remote console's token joins the launch arguments.
    template <bool Development>
    std::vector<std::string> engineArgsFor(const std::vector<std::string>& launchArgs) {
        std::vector<std::string> args;
        if constexpr (Development) {
            args.emplace_back("game");
            args.insert(args.end(), launchArgs.begin(), launchArgs.end());
        } else {
            (void)launchArgs;
        }
        return args;
    }

    // what a player calls at start
    inline std::vector<std::string> engineArgs(const std::vector<std::string>& launchArgs) { return engineArgsFor<LAUNCH_ARGS_FILE_READ>(launchArgs); }
    inline bool takeLaunchArgs(const std::string& path, std::vector<std::string>& args, std::string& problem) {
        return takeLaunchArgsFor<LAUNCH_ARGS_FILE_READ>(path, args, problem);
    }

}
