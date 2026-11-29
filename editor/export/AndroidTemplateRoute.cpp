// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The template route of an Android Compile build (docs/specs/S103-android-compile-in-editor.md
// R7-R12): the project template Gradle builds once per Android dependency set, repacked with the
// native libraries runAndroidCompile built (androidLibraries) and the staged content (contentDir).
// The template's Gradle side is engine/platform/android/template/jasper-template.gradle; the rest is
// platform/AndroidSdkTemplate (fingerprint, cache, Gradle) and AndroidPackager (the repack).

#include "Exporter.h"

#include "Out.h"
#include "export/AndroidNativeBuild.h"
#include "platform/AndroidPackager.h"
#include "platform/AndroidSdkTemplate.h"
#include "platform/AndroidTools.h"
#include "players/PlayerRuntimes.h"
#include "publish/PayloadValidator.h"
#include "toolchains/Toolchains.h"
#include "util/FileUtils.h"
#include "util/NativePluginMerge.h"
#include "util/PlatformRules.h"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <sstream>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    namespace fs = std::filesystem;

    std::string templateRouteFile(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // The pinned AGP and Gradle of the editor's Gradle project (an AGP or Gradle bump changes every fingerprint, R8)
    void templateRouteGradleVersions(const fs::path& engineDir, std::string& agp, std::string& gradle) {
        std::smatch m;
        const std::string root = templateRouteFile(engineDir / "workspaces" / "androidstudio" / "build.gradle");
        static const std::regex agpLine(R"(com\.android\.tools\.build:gradle:([0-9][^'"]*))");
        if (std::regex_search(root, m, agpLine)) agp = m[1].str();
        const std::string wrapper = templateRouteFile(engineDir / "workspaces" / "androidstudio" / "gradle" / "wrapper" / "gradle-wrapper.properties");
        static const std::regex distribution(R"(gradle-([0-9][0-9.]*[0-9])-(all|bin)\.zip)");
        if (std::regex_search(wrapper, m, distribution)) gradle = m[1].str();
    }

}

bool Exporter::repackAndroidTemplate(const BuildMethodChoice& choice) {
    namespace at = platform::androidtemplate;
    setProgressRaw("Preparing the Android template...", 0.87f);
    const AndroidProjectSettings& own = settings->getAndroidProjectSettings();
    const NativePluginMerge::Effective effective = NativePluginMerge::compute(*settings);
    if (const std::string refusal = effective.errorFor("android"); !refusal.empty()) {
        setError(refusal);
        return false;
    }
    const fs::path engineDir = FileUtils::getEngineDir();

    // R7's inputs
    at::Inputs inputs;
    inputs.projectPath = project->getProjectPath();
    inputs.settings = effective.android;
    inputs.pluginInputs = NativePluginMerge::androidFingerprintInputs(effective, inputs.projectPath);
    inputs.pluginModules = effective.androidModules();
    // the package's id as AndroidPackager names it: a package the debug key signs takes the Debug Package Suffix
    inputs.applicationId = applicationId() + (own.keystorePath.empty() ? own.debugPackageSuffix : std::string());
    for (const std::string& permission : own.permissions) {
        if (const char* name = androidPermissionName(permission)) inputs.permissions.push_back(std::string("android.permission.") + name);
    }
    for (const std::string& permission : inputs.settings.extraPermissions) inputs.permissions.push_back(permission);
    inputs.astc = !settings->getTextureSettings().androidEtc2Fallback;
    inputs.development = config.buildType == "Debug" || config.developmentBuild;
    inputs.playerVersion = PlayerRuntimes::editorVersion();
    inputs.playerSourcesSha256 = at::playerSourcesSha256(engineDir);
    if (inputs.playerSourcesSha256.empty()) {
        setError("the editor's Android player sources are missing (" + (engineDir / "platform" / "android").string() + "): reinstall the editor");
        return false;
    }

    // R1's tools (runAndroidCompile checked them, Gradle among them)
    toolchains::ProbeContext context;
    context.androidTargetSdk = inputs.settings.targetSdk;
    const toolchains::AndroidToolset tools = toolchains::android(context, true);
    if (!tools.ok()) {
        const std::optional<toolchains::Block> block = toolchains::blockFor(tools.problems);
        setError("the Android template build needs tools that are not installed:\n" + (block ? block->message : std::string()) +
                 (block && !block->next.empty() ? "\nInstall them: " + block->next : std::string()));
        return false;
    }
    inputs.tools.jdk = toolchains::probe(toolchains::JDK, context).foundVersion;
    inputs.tools.buildTools = tools.buildTools.filename().string();
    inputs.tools.platform = "android-" + std::to_string(inputs.settings.targetSdk);
    inputs.tools.pinned = tools.pinned;
    templateRouteGradleVersions(engineDir, inputs.tools.agp, inputs.tools.gradle);
    if (inputs.tools.agp.empty() || inputs.tools.gradle.empty()) {
        setError("the editor's Android Gradle project names no Android Gradle plugin or Gradle version (" +
                 (engineDir / "workspaces" / "androidstudio").string() + "): reinstall the editor");
        return false;
    }

    std::string error;
    at::EnsureRequest request;
    request.build.inputs = inputs;
    request.build.engineDir = engineDir;
    // the engine's libraries in the template build: this build's (valid shared libraries, which AGP packages as they
    // are); they only hold the slots the repack fills, so they are no input
    request.build.libsDir = config.targetDir / "android-template-libs";
    std::error_code ec;
    fs::remove_all(request.build.libsDir, ec);
    for (const auto& [abi, libraries] : androidLibraries) {
        fs::create_directories(request.build.libsDir / abi, ec);
        for (const fs::path& library : libraries) fs::copy_file(library, request.build.libsDir / abi / library.filename(), ec);
    }
    if (ec || androidLibraries.empty()) {
        setError("the Android template build's libraries: " + (ec ? ec.message() : std::string("the native build made none")));
        return false;
    }
    request.build.tools = {tools.sdk, tools.jdk, tools.gradleUserHome};
    if (const char* extra = std::getenv("JASPER_TEST_GRADLE_ARGS")) {
        std::istringstream words(extra);
        for (std::string word; words >> word;) request.build.extraGradleArguments.push_back(word);
    }
    request.root = at::cacheRoot(project->getProjectInternalPath());
    request.rebuild = config.rebuildAndroidTemplate;
    const PresentationSettings presentation = settings->getPresentationSettings();
    std::string label = settings->getApplicationName(own.applicationName);
    if (label.empty()) label = project->getName();
    request.movedValue = [&](const std::string& setting) -> std::string {
        if (setting == at::SETTING_LABEL) return label;
        if (setting == at::SETTING_FULLSCREEN) return own.fullscreen ? "true" : "false";
        if (setting == at::SETTING_KEEP_SCREEN_ON) return presentation.keepScreenOn ? "true" : "false";
        bool unsupported = false;
        return PlatformRules::androidManifestOrientation(
            PlatformRules::androidRequestedOrientation(presentation.defaultOrientation, presentation.effectiveAllowedOrientations(), &unsupported));
    };
    request.build.label = label;
    request.build.presentation = presentation;
    request.bundletool = platform::AndroidTools::bundletoolJar([this]() { return isCancelled(); }, error);
    if (request.bundletool.empty()) {
        setError(error == "cancelled" ? "Build cancelled" : error);
        return false;
    }

    setProgressRaw("Android template...", 0.88f);
    at::EnsureResult ensured;
    if (!at::ensureTemplate(request, commandRunner, [](const std::string& line) { Out::build("%s", line.c_str()); }, ensured, error)) {
        setError(error);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(progressMutex);
        result.androidTemplate = std::string(ensured.built ? "built " : "cached ") + ensured.fingerprint;
    }
    if (ensured.built) {
        std::string changed;
        for (size_t i = 0; i < ensured.changed.size() && i < 5; i++) changed += (i ? ", " : "") + ensured.changed[i];
        Out::info("Android template %s built in %.1f s (%s%s)", ensured.fingerprint.substr(0, 12).c_str(), ensured.gradleSeconds,
                  ensured.rebuildReason.c_str(), changed.empty() ? "" : (": " + changed).c_str());
    } else {
        Out::info("Android template %s: up to date, repacked without Gradle", ensured.fingerprint.substr(0, 12).c_str());
    }
    for (const std::string& reason : choice.androidTemplateReasons) Out::info("Android template input: %s", reason.c_str());

    // R11: the repack, one package per format/ABI choice as finalizeAndroid makes them
    setProgressRaw("Packaging for Android...", 0.9f);
    platform::AndroidPackage package;
    package.settings = inputs.settings;
    package.presentation = presentation;
    package.label = label;
    package.applicationId = inputs.applicationId;
    package.versionCode = std::max(1u, settings->getApplicationVersionCode(own.versionCode));
    package.versionName = settings->getApplicationVersion(own.versionName);
    if (package.versionName.empty()) package.versionName = "1.0";
    package.astc = inputs.astc;
    package.contentDir = contentDir;
    package.contentFolder.clear();
    package.nativeLibraries = androidLibraries;
    package.bundleMetadata = androidDebugMetadata;
    package.projectPath = project->getProjectPath();
    package.format = config.androidFormat;
    package.debug = inputs.development;
    package.keystore = own.keystorePath.empty() || own.keystorePath.is_absolute() ? own.keystorePath : project->getProjectPath() / own.keystorePath;
    package.keystoreAlias = own.keystoreAlias;
    package.keystorePassword = config.keystorePassword;
    package.keyPassword = config.keyPassword;
    package.bundletool = request.bundletool;
    std::vector<std::vector<std::string>> packages;
    if (!config.androidRunAbi.empty()) {
        package.format = AndroidFormat::Apk;
        packages.push_back({config.androidRunAbi});
    } else if (config.androidFormat == AndroidFormat::ApkPerAbi) {
        for (const std::string& abi : androidAbis) packages.push_back({abi});
    } else {
        packages.push_back(androidAbis);
    }
    // S103 AC7: the same build made by a full Gradle build too, for tools/ci/android_template_route.sh to compare
    const bool reference = std::getenv("JASPER_TEST_ANDROID_GRADLE_REFERENCE") != nullptr;
    std::vector<fs::path> outputs;
    std::vector<BuildWarning> warnings;
    for (const std::vector<std::string>& abis : packages) {
        package.abis = abis;
        const std::string suffix = config.androidFormat == AndroidFormat::ApkPerAbi || !config.androidRunAbi.empty() ? "-" + abis.front() : "";
        package.workDir = config.targetDir / ("android" + suffix);
        package.output = stagingDir / (getAppName() + suffix + (package.format == AndroidFormat::Aab ? ".aab" : ".apk"));
        if (!platform::buildAndroidPackageFromTemplate(package, ensured.dir, commandRunner, [this]() { return isCancelled(); }, warnings, error)) {
            setError(error);
            return false;
        }
        outputs.push_back(package.output);
        if (!reference) continue;
        // the libraries as the native build made them, before the strip (AGP strips them as R5 does)
        const fs::path unstripped = config.targetDir / ("android-unstripped" + suffix);
        fs::remove_all(unstripped, ec);
        for (const std::string& abi : abis) {
            fs::create_directories(unstripped / abi, ec);
            fs::copy_file(config.targetDir / "build" / "symbols" / abi / androidnative::LIBRARY, unstripped / abi / androidnative::LIBRARY, ec);
            if (!ec) fs::copy_file(androidnative::cxxShared(*androidTools, abi), unstripped / abi / "libc++_shared.so", ec);
            if (ec) {
                setError("the full Gradle build's libraries: " + ec.message());
                return false;
            }
        }
        at::GradleBuild full = request.build;
        full.full = true;
        full.workDir = config.targetDir / ("android-gradle" + suffix);
        full.libsDir = unstripped;
        full.contentDir = contentDir;
        full.format = package.format == AndroidFormat::Aab ? "aab" : "apk";
        full.abis = abis;
        full.versionCode = package.versionCode;
        full.versionName = package.versionName;
        if (!at::writeGradleProject(full, error) || !at::runGradle(full, commandRunner, [](const std::string& line) { Out::build("%s", line.c_str()); }, error)) {
            setError(error);
            return false;
        }
        const fs::path made = at::fullBuildOutput(full);
        const fs::path copy = config.destinationDir.parent_path() / (getAppName() + suffix + ".gradle-unsigned" + (full.format == "aab" ? ".aab" : ".apk"));
        if (made.empty() || !fs::copy_file(made, copy, fs::copy_options::overwrite_existing, ec)) {
            setError("the full Gradle build made no " + full.format + (ec ? ": " + ec.message() : std::string()));
            return false;
        }
        Out::info("Android: the full Gradle build of the same inputs is %s (S103 AC7)", copy.string().c_str());
    }
    std::set<std::string> warned;
    for (const BuildWarning& warning : warnings)
        if (warned.insert(warning.code + "\n" + warning.message).second) warn(warning.code, warning.message);

    // as the fast route: the payload check, then the staged build in place
    setProgressRaw("Checking the build...", 0.97f);
    publish::ValidationTarget target;
    target.platform = config.platform;
    target.arch = platformArch(config.platform);
    target.backend = config.graphicBackend;
    target.executable = fs::relative(outputs.front(), stagingDir, ec).generic_string();
    target.flavour = inputs.development ? "development" : "release";
    std::vector<std::string> findings;
    publish::validatePayload(stagingDir, target, findings);
    if (!findings.empty()) {
        setError("The built package does not pass the payload check: " + findings.front());
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(progressMutex);
        result.executable = outputs.front();
        result.artifacts = outputs;
        result.debuggable = package.debug;
        result.methodUsed = BuildMethod::Compile;
        result.androidRoute = AndroidRoute::Template;
        result.contentDir = contentDir;
    }
    return swapStagingIntoPlace();
}
