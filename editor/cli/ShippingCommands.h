// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The shipping commands of the command line (docs/specs/S30-shipping.md R31), headless: they
// print stable `key: value` lines (or --json) and exit non-zero on failure.
//
//   build    --project P --platform <windows|linux|macos|android|ios|web> --out D [...]
//   players  list | install <zip> | download <id> | remove <id> [--players-dir D]
//   publish  init | prepare | verify | steam-vdf | steam-upload | deck-deploy | deck-rollback | deck-smoke
//   reflect  --emit-runtime-fields <file>
//   bundle   info <file> | check <file>... | create-key   (content bundles; `build --bundle` exports them)

#include <filesystem>
#include <string>

namespace jasperengine::editor {

    class Project;
    struct ExportConfig;

    // what `build` was given that takes the loaded project to resolve ("" not given)
    struct BuildCommandOptions {
        std::string platformName;
        std::string backend;
        std::string androidFormat;
        std::string startScene;
        std::string profileName;
        std::filesystem::path out;
    };

    class ShippingCommands {
    public:
        // Completes the config of `build` with what the project, its Build Profile and this computer's
        // preferences say, as Build Settings > Build does. 0, or the exit code with the reason in `error`
        static int resolveBuildConfig(Project& project, const BuildCommandOptions& options, ExportConfig& config, std::string& error);
        // argv[0] is the subcommand itself
        static int runBuild(int argc, char** argv, const char* executableName);
        static int runBundle(int argc, char** argv, const char* executableName);
        static int runPlayers(int argc, char** argv, const char* executableName);
        static int runPublish(int argc, char** argv, const char* executableName);
        static int runReflect(int argc, char** argv, const char* executableName);
    };

}
