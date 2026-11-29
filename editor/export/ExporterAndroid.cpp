// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// An Android build with native code, made in the editor (docs/specs/S103-android-compile-in-editor.md
// R2-R6): the Compile build's generation steps (runExport), then per ABI the game's native library
// with the pinned NDK and CMake, on S102's engine library archive of that ABI or in the shared
// compile tree, stripped as the Android Gradle plugin strips it; then the player template of the
// build's flavour repacked (S30 R13) with those libraries and the game's content. No Gradle runs.

#include "Exporter.h"

#include "App.h"
#include "EditorVersion.h"
#include "Generator.h"
#include "Out.h"
#include "export/AndroidNativeBuild.h"
#include "export/EngineLibrary.h"
#include "io/AtomicFile.h"
#include "platform/AndroidPackager.h"
#include "platform/PinnedDownload.h"
#include "players/PlayerRuntimes.h"
#include "publish/Notices.h"
#include "publish/PayloadValidator.h"
#include "toolchains/Toolchains.h"
#include "util/FileUtils.h"
#include "util/ZipArchive.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <optional>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // a tree's files copied over another, keeping what is there (the content roots merge as the
    // Gradle template's sync merges them: assets, lua and the cooked content at one root)
    bool androidMergeTree(const fs::path& from, const fs::path& to, const std::vector<std::string>& skip, std::string& error) {
        std::error_code ec;
        if (!fs::exists(from, ec)) return true;
        for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            const std::string relative = it->path().lexically_relative(from).generic_string();
            if (std::any_of(skip.begin(), skip.end(), [&relative](const std::string& s) { return relative == s || relative.rfind(s + "/", 0) == 0; })) {
                if (it->is_directory(ec)) it.disable_recursion_pending();
                continue;
            }
            const fs::path target = to / it->path().lexically_relative(from);
            if (it->is_directory(ec)) {
                fs::create_directories(target, ec);
            } else if (it->is_regular_file(ec)) {
                fs::create_directories(target.parent_path(), ec);
                fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing, ec);
            }
            if (ec) {
                error = "cannot copy " + it->path().string() + " to " + target.string() + ": " + ec.message();
                return false;
            }
        }
        if (ec) {
            error = "cannot read " + from.string() + ": " + ec.message();
            return false;
        }
        return true;
    }

    // a pinned AAR's prefab/ folder, extracted once into the tools cache
    bool androidAarPrefab(const androidnative::PinnedAar& aar, const std::function<bool()>& cancelled, fs::path& prefab, std::string& error) {
        const fs::path tools = App::getUserCacheBaseDir() / "jasperengine" / "tools";
        const std::string coordinate = aar.coordinate;
        const std::string file = coordinate.substr(coordinate.find(':') + 1);
        std::string flat = file;
        std::replace(flat.begin(), flat.end(), ':', '-');
        prefab = tools / "prefab" / (flat + "-" + std::string(aar.sha256).substr(0, 12)) / "prefab";
        std::error_code ec;
        if (fs::is_regular_file(prefab / "prefab.json", ec)) return true;
        platform::PinnedDownload download;
        download.what = coordinate;
        download.url = androidnative::mavenAarUrl(coordinate);
        download.sha256 = aar.sha256;
        download.target = tools / (flat + ".aar");
        if (!platform::fetchPinned(download, cancelled, error)) return false;
        ZipReader zip;
        if (!zip.open(download.target, error)) return false;
        // unpacked beside, then renamed into place whole
        const fs::path temp = prefab.parent_path().string() + ".unpacking-" + std::to_string(io::currentProcessId());
        fs::remove_all(temp, ec);
        for (const ZipEntryInfo& entry : zip.entries()) {
            if (entry.directory || entry.name.rfind("prefab/", 0) != 0 || entry.name.find("..") != std::string::npos) continue;
            std::vector<uint8_t> bytes;
            if (!zip.read(entry.name, bytes, error)) return false;
            const io::WriteResult written =
                io::writeFileAtomic(temp / FileUtils::pathFromUtf8(entry.name), std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            if (!written.ok()) {
                error = "cannot unpack " + coordinate + ": " + io::describeWriteError(written);
                fs::remove_all(temp, ec);
                return false;
            }
        }
        fs::remove_all(prefab.parent_path(), ec);
        if (!io::renameWithRetry(temp, prefab.parent_path(), ec)) {
            error = "cannot unpack " + coordinate + " into " + prefab.parent_path().string() + ": " + ec.message();
            fs::remove_all(temp, ec);
            return false;
        }
        return true;
    }

    // the first line of a failed prebuilt configure that says why (S102 R7: the first differing
    // fingerprint input, or what the archive lacks)
    std::string androidPrebuiltRefusal(const std::string& output) {
        std::string first;
        size_t start = 0;
        while (start < output.size()) {
            size_t end = output.find('\n', start);
            if (end == std::string::npos) end = output.size();
            const std::string line = output.substr(start, end - start);
            if (line.find("fingerprint") != std::string::npos || line.find("JASPERENGINE_PREBUILT_ENGINE") != std::string::npos) {
                std::string trimmed = line;
                trimmed.erase(0, trimmed.find_first_not_of(" \t"));
                return trimmed;
            }
            if (first.empty() && line.find("Error") != std::string::npos) first = line;
            start = end + 1;
        }
        return first.empty() ? "its configure failed" : first;
    }

}

std::string editor::Exporter::androidNdkRevision() const {
    return androidTools ? androidTools->ndkRevision : std::string();
}

void editor::Exporter::runAndroidCompile(const BuildMethodChoice& choice) {
    {
        std::lock_guard<std::mutex> lock(progressMutex);
        result.androidRoute = choice.androidRoute;
    }
    if (config.contentOnly) {
        // Patch And Run sends content to the prebuilt player's development folder, which only it reads
        setError("Patch And Run needs the prebuilt player, and this project compiles (" + choice.reasons.front() + "): use Build And Run");
        return;
    }
    // the managed tools (S103 R1, D4): the pinned NDK and CMake, never another from PATH
    toolchains::ProbeContext context;
    context.androidTargetSdk = settings->getAndroidProjectSettings().targetSdk;
    // (the template route builds its template with the pinned Gradle too)
    const toolchains::AndroidToolset toolset = toolchains::android(context, choice.androidRoute == AndroidRoute::Template);
    if (!toolset.ok()) {
        const std::optional<toolchains::Block> block = toolchains::blockFor(toolset.problems);
        std::string message = "needs the Android tools to compile native code (" + choice.reasons.front() + ")";
        if (block) {
            message += ":\n" + block->message;
            if (!block->next.empty()) message += "\nInstall them: " + block->next;
        }
        setError(message);
        return;
    }
    if (!toolset.pinned) warn("W-TOOLCHAIN-UNPINNED", "the Android SDK chosen in Preferences > External Tools is not the editor's pinned one");
    androidTools = std::make_shared<androidnative::NativeTools>(androidnative::nativeTools(toolset));
    if (!androidTools->ok()) {
        std::string missing;
        for (const std::string& file : androidTools->missing) missing += "\n  - " + file;
        setError("the Android NDK or CMake is incomplete (reinstall them: jasperengine-editor toolchains install android):" + missing);
        return;
    }
    // the repack's template: the player runtime of the build's flavour (R6)
    // (the template route repacks the project's own template, R11: it needs no player runtime)
    if (!player && choice.androidRoute != AndroidRoute::Template) {
        const std::string id = playerIdFor(config, config.developmentBuild);
        setError("an Android build with native code repacks the " + id + " player runtime's template: download it in Build Settings "
                 "(or `jasperengine-editor players download " + id + "`)");
        return;
    }
    androidAbis = config.androidRunAbi.empty() ? platform::selectedAndroidAbis(settings->getAndroidProjectSettings())
                                               : std::vector<std::string>{config.androidRunAbi};
    if (androidAbis.empty()) {
        setError("no Android architecture is selected (Project Settings > Android > Architectures)");
        return;
    }
    androidLibraries.clear();
    androidDebugMetadata.clear();
    config.selectedBackends = {shaderBackendOf(config.platform, config.graphicBackend)};

    androidCompile = true;
    holdFinish = true;
    runExport();
    holdFinish = false;
    androidCompile = false;
    if (getProgress().failed) return;
    // both routes stage the content the same way; the fast route repacks the player template, the
    // template route the project's (R11, repackAndroidTemplate)
    const bool packaged = stageAndroidCompileContent() &&
                          (choice.androidRoute == AndroidRoute::Template ? repackAndroidTemplate(choice) : packageAndroidCompile());
    if (!packaged) {
        discardStaging();
        return;
    }
    measureBuildEngine(config.destinationDir);
    if (!writeBuildReport(config.destinationDir, "compile")) return;
    setProgressRaw("Build complete", 1.0f);
    {
        std::lock_guard<std::mutex> lock(progressMutex);
        progress.finished = true;
    }
    Out::info("Build completed: %s", config.destinationDir.string().c_str());
}

bool editor::Exporter::androidPrefabPackages(const std::string& abi, std::map<std::string, fs::path>& packageDirs) {
    // R4: in the shared tree, the AARs the template pins (an engine library archive brings its own
    // copies, which its prebuilt configure imports)
    std::vector<androidnative::PrefabPackage> packages;
    for (const androidnative::PinnedAar& aar : androidnative::pinnedAars()) {
        fs::path prefab;
        std::string error;
        if (!androidAarPrefab(aar, [this]() { return isCancelled(); }, prefab, error)) {
            setError(isCancelled() ? "Build cancelled" : "GameActivity and Swappy for the native library: " + error);
            return false;
        }
        androidnative::PrefabPackage package;
        if (!androidnative::readPrefabPackage(prefab, package, error)) {
            setError(error);
            return false;
        }
        packages.push_back(package);
    }
    const fs::path out = config.targetDir / "prefab-config" / abi;
    std::error_code ec;
    fs::remove_all(out, ec);
    for (const androidnative::PrefabPackage& package : packages) {
        std::string error;
        if (!androidnative::writePrefabConfig(package, abi, out, packageDirs, error)) {
            setError(error);
            return false;
        }
    }
    return true;
}

bool editor::Exporter::buildAndroidAbi(const std::string& abi, const fs::path& engineLibrary, std::string& configureOutput) {
    const androidnative::NativeTools& tools = *androidTools;
    androidnative::Configure configure;
    configure.abi = abi;
    configure.minSdk = settings->getAndroidProjectSettings().minSdk;
    configure.sourceDir = config.targetDir;
    configure.buildDir = config.targetDir / ("build-android-" + abi + (engineLibrary.empty() ? "" : "-prebuilt"));
    configure.development = config.developmentBuild;
    configure.graphicBackend = config.graphicBackend;
    configure.sharedArgs = androidnative::readCMakeArgs(config.targetDir / "workspaces" / "androidstudio" / "cmake-args.txt");
    configure.prebuiltEngine = engineLibrary;
    configure.jobs = effectiveBuildJobs();
    if (engineLibrary.empty() && !androidPrefabPackages(abi, configure.packageDirs)) return false;

    // CMake cannot change toolchains in place: a tree of another kit is started again
    std::error_code ec;
    const std::string kit = androidnative::kitId(tools, configure);
    const fs::path marker = configure.buildDir / ".jasperengine_export_kit";
    {
        std::ifstream in(marker, std::ios::binary);
        const std::string previous((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (fs::exists(configure.buildDir, ec) && previous != kit) {
            Out::info("Android %s: the build settings changed, its build folder starts again", abi.c_str());
            fs::remove_all(configure.buildDir, ec);
        }
    }
    setProgressRaw("Configuring the native library (" + abi + ")...", 0.55f);
    configureOutput.clear();
    buildErrors.clear();
    const bool configured = commandRunner.run(androidnative::configureArguments(tools, configure), config.targetDir, [this, &configureOutput](const std::string& line) {
        Out::build("%s", line.c_str());
        buildErrors.add(line);
        configureOutput += line + "\n";
        setDetail(line);
    });
    if (!configured) {
        if (isCancelled()) setError("Build cancelled");
        return false;
    }
    if (!writeOrFail(marker, kit)) return false;

    setProgressRaw("Compiling the native library (" + abi + ")...", 0.6f);
    buildErrors.clear();
    const std::vector<std::string> build = {tools.cmake.string(), "--build", configure.buildDir.string(), "--target", "jasperengine-android",
                                            "--parallel", std::to_string(effectiveBuildJobs())};
    const bool built = commandRunner.run(build, configure.buildDir, [this](const std::string& line) {
        Out::build("%s", line.c_str());
        buildErrors.add(line);
        float fraction = 0.0f;
        std::lock_guard<std::mutex> lock(progressMutex);
        progress.detailLine = line;
        if (Generator::parseBuildProgress(line, fraction)) progress.overallProgress = 0.6f + 0.25f * fraction;
    });
    if (!built) {
        if (isCancelled()) setError("Build cancelled");
        else failBuild("Compiling the Android native library (" + abi + ") failed");
        return false;
    }

    // R5: stripped into the package as AGP strips, the unstripped copy kept as the build's symbols
    const fs::path library = androidnative::builtLibrary(configure.buildDir);
    const fs::path packaged = configure.buildDir / "package";
    fs::remove_all(packaged, ec);
    fs::create_directories(packaged, ec);
    const fs::path cxx = androidnative::cxxShared(tools, abi);
    for (const fs::path& input : {library, cxx}) {
        if (!fs::is_regular_file(input, ec)) {
            setError("the Android native build made no " + input.string());
            return false;
        }
        const fs::path output = packaged / input.filename();
        if (!commandRunner.run(androidnative::stripArguments(tools, input, output), configure.buildDir)) {
            setError(isCancelled() ? "Build cancelled" : "llvm-strip failed on " + input.string());
            return false;
        }
        androidLibraries[abi].push_back(output);
    }
    const fs::path symbols = config.targetDir / "build" / "symbols" / abi;
    fs::create_directories(symbols, ec);
    fs::copy_file(library, symbols / library.filename(), fs::copy_options::overwrite_existing, ec);
    if (ec) {
        setError("Symbols: cannot copy " + library.string() + ": " + ec.message());
        return false;
    }
    // a release App Bundle carries the debug metadata Google Play symbolicates with
    if (!config.developmentBuild && config.androidFormat == AndroidFormat::Aab && config.androidRunAbi.empty()) {
        const fs::path metadata = configure.buildDir / (std::string(androidnative::LIBRARY) + ".dbg");
        if (!commandRunner.run(androidnative::debugMetadataArguments(tools, library, metadata), configure.buildDir)) {
            setError(isCancelled() ? "Build cancelled" : "llvm-objcopy failed on " + library.string());
            return false;
        }
        androidDebugMetadata[androidnative::debugMetadataPath(abi, androidnative::LIBRARY)] = metadata;
    }
    return true;
}

bool editor::Exporter::buildAndroidLibraries() {
    std::error_code ec;
    fs::remove_all(config.targetDir / "build" / "symbols", ec);
    // S102 R5: per ABI, its engine library archive when one fits, else the shared tree
    EngineLibraryRequest request;
    request.platform = BuildPlatform::Android;
    request.backend = config.graphicBackend;
    request.development = config.developmentBuild;
    request.buildType = config.buildType;
    request.cxxStandard = project->getCxxStandard();
    request.projectBuildCmake = fs::exists(project->getProjectPath() / "ProjectBuild.cmake", ec);
    request.modules = compiledModules();
    if (!parseEngineLibraryMode(config.engineLibrary, request.mode)) request.mode = EngineLibraryMode::Auto;
    const EngineLibraryEnvironment environment = EngineLibraryEnvironment::current(config.engineLibsDir);
    std::vector<std::string> reports;
    for (const std::string& abi : androidAbis) {
        if (isCancelled()) {
            setError("Build cancelled");
            return false;
        }
        request.arch = abi;
        EngineLibrarySelection selection = EngineLibrary::select(request, environment);
        if (selection.use == EngineLibraryUse::Blocked) {
            // (the NDK was checked before the generation: a block here is the archive's own)
            setError("the prebuilt engine library for " + abi + " cannot be linked: " + selection.block.message + "\nNext: " + selection.next());
            return false;
        }
        if (selection.use == EngineLibraryUse::Prebuilt && !selection.installed()) {
            // R4: installed from the libs dir, or downloaded, the first time
            std::string installedId, error;
            std::vector<std::string> warnings;
            bool installed = false;
            if (!selection.archive.empty()) {
                setProgressRaw("Installing the engine library " + selection.id + "...", 0.52f);
                installed = EngineLibrary::install(selection.archive, {}, installedId, warnings, error, &environment.hashes);
            } else {
                setProgressRaw("Downloading the engine library " + selection.id + "...", 0.52f);
                std::atomic<bool> cancel{false};
                installed = EngineLibrary::download(selection.id, {}, &cancel, installedId, warnings, error);
            }
            for (const std::string& warning : warnings) warn("W-ENGINE-LIBRARY", warning);
            const std::optional<EngineLibraryInfo> info = installed ? EngineLibrary::find(selection.id, environment) : std::nullopt;
            if (info) {
                selection.dir = info->dir;
            } else {
                selection.use = EngineLibraryUse::Local;
                selection.reasons.push_back("the " + selection.id + " archive could not be installed: " + (error.empty() ? "not found after install" : error));
            }
        }
        if (selection.use == EngineLibraryUse::Local && request.mode == EngineLibraryMode::Prebuilt) {
            std::string reasons;
            for (const std::string& reason : selection.reasons) reasons += "\n  - " + reason;
            setError("the prebuilt engine library cannot be used for " + abi + ":" + reasons);
            return false;
        }
        std::string output;
        if (selection.use == EngineLibraryUse::Prebuilt) {
            Out::info("Android %s: linking the prebuilt engine library %s", abi.c_str(), selection.id.c_str());
            if (buildAndroidAbi(abi, selection.dir, output)) {
                reports.push_back(selection.summary());
                continue;
            }
            if (getProgress().failed) return false;
            // R7: a refused archive (its fingerprint) falls back, named, unless prebuilt was forced
            std::vector<std::string> lines;
            for (size_t start = 0; start < output.size();) {
                const size_t end = std::min(output.find('\n', start), output.size());
                lines.push_back(output.substr(start, end - start));
                start = end + 1;
            }
            std::string refusal = EngineLibrary::fingerprintMismatch(lines);
            if (refusal.empty()) refusal = androidPrebuiltRefusal(output);
            selection.use = EngineLibraryUse::Local;
            selection.reasons = {"the " + selection.id + " archive was refused: " + refusal};
            if (request.mode == EngineLibraryMode::Prebuilt) {
                setError("the prebuilt engine library cannot be used for " + abi + ": " + selection.reasons.front());
                return false;
            }
        }
        Out::info("Android %s: compiling the engine locally (%s)", abi.c_str(), selection.summary().c_str());
        if (!buildAndroidAbi(abi, {}, output)) {
            if (!getProgress().failed) failBuild("Configuring the Android native library (" + abi + ") failed");
            return false;
        }
        reports.push_back(selection.summary());
    }
    std::vector<std::string> unique;
    for (const std::string& report : reports)
        if (std::find(unique.begin(), unique.end(), report) == unique.end()) unique.push_back(report);
    std::string joined;
    for (size_t i = 0; i < unique.size(); i++) joined += (i ? "; " : "") + unique[i];
    std::lock_guard<std::mutex> lock(progressMutex);
    result.engineLibrary = joined;
    result.androidAbis = androidAbis;
    return true;
}

bool editor::Exporter::stageAndroidCompileContent() {
    // R7 of S30: the old build stays as it is until the new one is complete
    config.destinationDir = fs::absolute(config.destinationDir).lexically_normal();
    stagingDir = config.destinationDir.parent_path() / (config.destinationDir.filename().string() + ".staging-" + std::to_string(io::currentProcessId()));
    std::error_code ec;
    fs::remove_all(stagingDir, ec);
    fs::create_directories(stagingDir, ec);
    // the content at the assets root, as the Gradle template syncs it: the assets (without the
    // texture families of other platforms), the Lua tree and the cooked content
    setProgressRaw("Staging the content...", 0.86f);
    contentDir = config.targetDir / "android-content";
    fs::remove_all(contentDir, ec);
    fs::create_directories(contentDir, ec);
    std::string error;
    if (!androidMergeTree(getExportProjectRoot() / "assets", contentDir, {"je-cooked/desktop", "je-cooked/web"}, error) ||
        !androidMergeTree(getExportProjectRoot() / "lua", contentDir, {}, error) ||
        !androidMergeTree(getExportProjectRoot() / "content", contentDir, {}, error)) {
        setError(error);
        return false;
    }
    // the notices of what it compiled, read by people from the package as a prebuilt game's
    std::vector<std::string> staged;
    const std::vector<std::string> compiled = compiledModules();
    reportModules(compiled);
    if (!publish::stageCompileNotices(contentDir, compiled, staged, error)) {
        setError("Notices: " + error);
        return false;
    }
    compileNotices.clear();
    for (const std::string& name : staged) {
        const size_t suffix = name.rfind("-LICENSE");
        if (suffix != std::string::npos && suffix + 8 == name.size()) compileNotices.push_back(name.substr(0, suffix));
    }
    // the symbols under the first library's hash (publish prepare finds them through the manifest)
    if (!androidLibraries.empty() && !keepBuildSymbols(androidLibraries.begin()->second.front())) return false;
    if (!writeContentManifest(false)) return false;
    if (isCancelled()) {
        setError("Build cancelled");
        return false;
    }
    return true;
}

bool editor::Exporter::packageAndroidCompile() {
    if (!finalizeAndroid()) return false;
    std::error_code ec;

    setProgressRaw("Checking the build...", 0.97f);
    publish::ValidationTarget target;
    target.platform = config.platform;
    target.arch = platformArch(config.platform);
    target.backend = config.graphicBackend;
    target.executable = fs::relative(getResult().executable, stagingDir, ec).generic_string();
    target.flavour = config.developmentBuild ? "development" : "release";
    std::vector<std::string> findings;
    publish::validatePayload(stagingDir, target, findings);
    if (!findings.empty()) {
        setError("The built package does not pass the payload check: " + findings.front());
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(progressMutex);
        result.methodUsed = BuildMethod::Compile;
        result.androidRoute = AndroidRoute::Repack;
        result.contentDir = contentDir;
    }
    return swapStagingIntoPlace();
}
