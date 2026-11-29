// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A compiled build's engine library (docs/specs/S102-prebuilt-engine-library.md R4, R5, R7, R11, R12, R20): the
// prebuilt one of this editor's release when R5's rules hold (downloaded the first time, with progress and
// cancel), a toolchain block with its fix, or the shared compile tree with the reason.

#include "Exporter.h"

#include "Out.h"
#include "export/EngineLibrary.h"
#include "player/PlayerModules.h"
#include "toolchains/Toolchains.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

std::vector<std::string> editor::Exporter::linuxToolchainArgs() const {
    if (config.mode != ExportMode::Desktop || hostBuildPlatform() != BuildPlatform::Linux) return {};
    // a compiler chosen in Preferences > External Tools is the user's own (R20: the build says parity does not hold)
    if (!config.cmakeCCompiler.empty() || !config.cmakeCxxCompiler.empty()) return {};
    const fs::path file = FileUtils::getEngineDir() / "cmake" / "JasperLinuxClang.cmake";
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return {};
    const toolchains::LinuxToolchain clang = toolchains::linuxToolchain({});
    if (clang.system || clang.problem || clang.root.empty()) return {};
    // (the game's engine copy has no tools/toolchains/linux-clang.json to read the expected name from)
    return {"-DCMAKE_TOOLCHAIN_FILE=" + FileUtils::pathToGenericUtf8(file), "-DJASPER_LINUX_TOOLCHAIN_DIR=" + FileUtils::pathToGenericUtf8(clang.root),
            "-DJASPER_LINUX_TOOLCHAIN_EXPECT=linux-x64-clang-" + clang.llvmVersion + "-" + clang.revision};
}

void editor::Exporter::fallBackFromPrebuiltEngine(const std::string& reason) {
    prebuiltEngine = false;
    prebuiltEngineDir.clear();
    Out::warning("Engine library: %s; building the engine in the shared compile tree", reason.c_str());
    std::lock_guard<std::mutex> lock(progressMutex);
    result.engineLibrary = "local";
    result.engineLibraryReasons = {reason};
    if (config.engineLibrary == EngineLibraryMode::Auto) result.fallbacks.push_back({"engine_library", "prebuilt", "local", reason});
}

EngineLibraryRequest editor::Exporter::engineLibraryRequestFor(Project* project, BuildPlatform platform, const std::string& backend, bool development) {
    EngineLibraryRequest request;
    request.platform = platform;
    request.arch = platformArch(platform);
    const std::string normalized = normalizeBackend(backend);
    request.backend = normalized.empty() ? platformBackends(platform).front() : normalized;
    request.development = development;
    request.cxxStandard = project->getCxxStandard();
    std::error_code ec;
    request.projectBuildCmake = fs::exists(project->getProjectPath() / "ProjectBuild.cmake", ec);
    request.modules = settingsModules(*project, *project);
    parseEngineLibraryMode(project->getEngineLibrary(), request.mode);
    return request;
}

bool editor::Exporter::selectEngineLibrary() {
    prebuiltEngine = false;
    prebuiltEngineDir.clear();
    prebuiltModules.clear();

    EngineLibraryRequest request = engineLibraryRequestFor(project, config.mode == ExportMode::Web ? BuildPlatform::Web : hostBuildPlatform(),
                                                           config.graphicBackend, config.developmentBuild);
    request.buildType = config.buildType;
    request.extraCMakeArgs = extraCMakeArgs;
    request.modules = compiledModules();
    request.mode = config.engineLibrary;
    std::error_code ec;
    const EngineLibraryEnvironment environment = EngineLibraryEnvironment::current(config.engineLibsDir);
    setProgress("Choosing the engine library...", 0.2f);
    EngineLibrarySelection selection = EngineLibrary::select(request, environment);

    auto record = [this](const EngineLibrarySelection& chosen) {
        std::lock_guard<std::mutex> lock(progressMutex);
        result.engineLibrary = chosen.use == EngineLibraryUse::Prebuilt ? "prebuilt" : chosen.use == EngineLibraryUse::Local ? "local" : "blocked";
        result.engineLibraryId = chosen.id;
        result.engineLibraryReasons = chosen.use == EngineLibraryUse::Blocked ? std::vector<std::string>{chosen.block.message} : chosen.reasons;
        result.engineLibraryNext = chosen.next();
    };
    auto listed = [](const std::vector<std::string>& reasons) {
        std::string text;
        for (const std::string& reason : reasons) text += "\n  - " + reason;
        return text;
    };

    // --engine-library prebuilt: every reason, as --method prebuilt does
    if (config.engineLibrary == EngineLibraryMode::Prebuilt && selection.use != EngineLibraryUse::Prebuilt) {
        record(selection);
        setError("this project cannot use a prebuilt engine library:" + listed(selection.reasons));
        return false;
    }
    // R5(e), R21: the fix, never minutes of compiling the engine on its own
    if (selection.use == EngineLibraryUse::Blocked) {
        record(selection);
        setError(selection.block.message + "\n" + selection.block.fixLabel +
                 (selection.block.fixCommand.empty() ? std::string() : " (" + selection.block.fixCommand + ")") +
                 "\nOr compile the engine instead: Build Settings > Engine Library > Compile Locally (--engine-library local).");
        return false;
    }

    if (selection.use == EngineLibraryUse::Prebuilt && !selection.installed()) {
        std::string installedId, error;
        std::vector<std::string> warnings;
        bool ok = false;
        if (!selection.archive.empty()) {
            setProgress("Installing the engine library " + selection.id + "...", 0.2f);
            ok = EngineLibrary::install(selection.archive, {}, installedId, warnings, error, environment.releaseEditor ? &environment.hashes : nullptr);
        } else {
            // R4: the first time, with progress and cancel
            const double totalMb = static_cast<double>(selection.downloadBytes) / (1024.0 * 1024.0);
            setProgress("Downloading the engine library " + selection.id + " (" + std::to_string(std::lround(totalMb)) + " MB)...", 0.2f);
            std::atomic<uint64_t> received{0};
            std::atomic<bool> done{false};
            std::thread watcher([&]() {
                while (!done.load()) {
                    char line[128];
                    std::snprintf(line, sizeof(line), "%.1f of %.1f MB", static_cast<double>(received.load()) / (1024.0 * 1024.0), totalMb);
                    setDetail(line);
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
            });
            ok = EngineLibrary::download(selection.id, {}, &cancelRequested, installedId, warnings, error, &received);
            done.store(true);
            watcher.join();
        }
        for (const std::string& warning : warnings) warn("W-ENGINE-LIBRARY", warning);
        if (isCancelled()) {
            setError("Build cancelled");
            return false;
        }
        if (ok) {
            if (const std::optional<EngineLibraryInfo> found = EngineLibrary::find(selection.id, environment)) selection.dir = found->dir;
            else error = "installed " + selection.id + ", but this editor does not take it (another version)";
        }
        if (selection.dir.empty()) {
            if (config.engineLibrary == EngineLibraryMode::Prebuilt) {
                record(selection);
                setError("the prebuilt engine library " + selection.id + " could not be installed: " + error);
                return false;
            }
            selection.use = EngineLibraryUse::Local;
            selection.reasons = {"the engine library " + selection.id + " could not be installed: " + error};
        }
    }

    record(selection);
    if (selection.use == EngineLibraryUse::Prebuilt) {
        prebuiltEngine = true;
        prebuiltEngineDir = selection.dir;
        // in the engine's order, as compiledModules() gives them
        std::vector<std::string> ordered;
        for (const std::string& module : player::allModules())
            if (std::find(selection.modules.begin(), selection.modules.end(), module) != selection.modules.end()) ordered.push_back(module);
        prebuiltModules = ordered;
        // the web's prebuilt link takes the pinned emsdk only (R8)
        if (request.platform == BuildPlatform::Web) {
            const toolchains::EmsdkToolset emsdk = toolchains::emsdk({});
            if (!emsdk.problem && !emsdk.root.empty()) config.emsdkPath = FileUtils::pathToUtf8(emsdk.root);
        }
    } else if (config.engineLibrary == EngineLibraryMode::Auto) {
        std::string reasons;
        for (const std::string& reason : selection.reasons) reasons += (reasons.empty() ? "" : "; ") + reason;
        std::lock_guard<std::mutex> lock(progressMutex);
        result.fallbacks.push_back({"engine_library", "prebuilt", "local", reasons});
    }
    // R20: a Linux game from the user's own compiler is not built as the players are
    if (config.mode == ExportMode::Desktop && hostBuildPlatform() == BuildPlatform::Linux && linuxToolchainArgs().empty() &&
        fs::is_regular_file(FileUtils::getEngineDir() / "cmake" / "JasperLinuxClang.cmake", ec) &&
        (!config.cmakeCCompiler.empty() || !config.cmakeCxxCompiler.empty() || toolchains::linuxToolchain({}).system))
        warn("W-LINUX-TOOLCHAIN", "the compiler chosen in Preferences > External Tools is not the pinned Linux toolchain: this game is not "
                                  "built as the players are, so their parity does not hold");
    Out::info("Engine library: %s", selection.summary().c_str());
    return true;
}
