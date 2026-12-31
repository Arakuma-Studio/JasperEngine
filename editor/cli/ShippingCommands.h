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
#include <functional>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;
    struct BuildWarning;
    struct ExportConfig;
    struct ExportResult;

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

        // Runs `build`, and again without the settings nobody named on the command line when this computer's
        // tools cannot build with them (a Graphics API without its player or SDK, a compiler or an Emscripten
        // SDK that is gone): a build server's script keeps the build it had. A warning names each; `config`
        // is left as the last build's
        static bool buildWithFallback(ExportConfig& config, const BuildCommandOptions& options, ExportResult& result, std::string& error,
                                      std::vector<BuildWarning>& warnings,
                                      const std::function<bool(const ExportConfig&, ExportResult&, std::string&)>& build);
        // argv[0] is the subcommand itself
        static int runBuild(int argc, char** argv, const char* executableName);
        static int runBundle(int argc, char** argv, const char* executableName);
        static int runPlayers(int argc, char** argv, const char* executableName);
        static int runPublish(int argc, char** argv, const char* executableName);
        static int runReflect(int argc, char** argv, const char* executableName);
    };

}
