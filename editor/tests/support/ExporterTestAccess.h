// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// TEST-ONLY seam (Exporter.h befriends it): one definition for every test that reaches the
// exporter's internals

#include "Exporter.h"
#include "export/EngineLibrary.h"
#include "platform/IosProject.h"
#include "platform/WindowsResources.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectSettings.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace jasperengine::editor {

    struct ExporterTestAccess {
        static void walkTree(Exporter& exporter, const std::filesystem::path& root, const Exporter::TreeVisitor& visit, std::error_code& ec) {
            exporter.walkTree(root, visit, ec);
        }
        static std::filesystem::path treeListFailure(const Exporter& exporter) { return exporter.treeListFailure; }
        // the export's wait for the model cooks its reloads need (#1138)
        static void waitForModelCooks(Exporter& exporter, const std::function<int()>& waiting) { exporter.waitForModelCooks(waiting); }
        // what every export starts with
        static bool prepare(Exporter& exporter, Project* project) {
            exporter.project = project;
            exporter.resetResult();
            return exporter.prepareBuildProfile();
        }
        // the project the last build's settings came from: the open one, or its Build Profile's own
        static const Project* buildSettings(const Exporter& exporter) { return exporter.settings; }
        // what a build for `platform` says of the project's audio session
        static std::vector<BuildWarning> audioSessionWarnings(Project* project, BuildPlatform platform) {
            Exporter exporter;
            exporter.project = project;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = platform;
            exporter.resetResult();
            exporter.settings = project;
            exporter.warnIosAudioSession();
            return exporter.result.warnings;
        }
        using TreeStep = Exporter::TreeStep;

        // what preparing an export of `mode` for `platform` makes of `project` (prepareBuildProfile): the Android Min SDK
        // the build reads, and the warnings it found (a player build's, which it reports when it starts, and the result's)
        static unsigned int preparedAndroidMinSdk(Exporter& exporter, Project* project, ExportMode mode, BuildPlatform platform,
                                                  std::vector<BuildWarning>& warnings) {
            exporter.project = project;
            exporter.config.mode = mode;
            exporter.config.platform = platform;
            exporter.resetResult();
            exporter.prepareBuildProfile();
            warnings = exporter.profileWarnings;
            warnings.insert(warnings.end(), exporter.result.warnings.begin(), exporter.result.warnings.end());
            return exporter.settings->settings().getAndroidProjectSettings().minSdk;
        }

        // what a build for this platform says of the on-screen keyboard, with the project's scenes as they are
        static std::vector<BuildWarning> keyboardWarnings(Project* project, BuildPlatform platform) {
            Exporter exporter;
            exporter.project = project;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = platform;
            exporter.resetResult();
            exporter.warnKeyboardCoversFields();
            return exporter.result.warnings;
        }

        // a source export's Android Studio project written into targetDir (its workspaces/ and
        // platform/ copied there first); the export's error on failure
        static bool writeAndroidProjectSettings(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, std::string& error,
                                                bool development = false, Project* settings = nullptr) {
            exporter.project = project;
            // the settings an export reads (startExport sets them: the project, or a Build Profile's snapshot)
            exporter.settings = settings ? settings : project;
            exporter.config.mode = ExportMode::SourceCode;
            exporter.config.targetDir = targetDir;
            exporter.config.developmentBuild = development;
            const bool ok = exporter.writeAndroidProjectSettings();
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // a prebuilt macOS build's bundle finished in stagingDir (a placeholder player staged there first, as the
        // runtime's is): bundle is the .app; the export's error on failure
        static bool finalizeMacOS(Exporter& exporter, Project* project, const std::filesystem::path& stagingDir, std::filesystem::path& bundle,
                                  std::string& error, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.stagingDir = stagingDir;
            bundle = stagingDir / (exporter.getAppName() + ".app");
            std::filesystem::create_directories(bundle / "Contents" / "MacOS");
            std::ofstream(bundle / "Contents" / "MacOS" / "jasperengine-player") << "player";
            const bool ok = exporter.finalizeMacOS();
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the page of a prebuilt web build, made in `stagingDir` from the engine's own player.html and no player; the
        // export's error on failure
        static bool finalizeWeb(Project* project, Project* settings, const std::filesystem::path& stagingDir, std::string& error) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = BuildPlatform::Web;
            exporter.stagingDir = stagingDir;
            exporter.contentDir = stagingDir / "content";
            std::filesystem::create_directories(stagingDir);
            for (const char* file : {"jasperengine-player-st.js", "jasperengine-player-st.wasm", "jasperengine-player-mt.js", "player-loader.js"})
                std::ofstream(stagingDir / file) << "player";
            std::filesystem::copy_file(std::filesystem::path(JASPER_TEST_REPO_DIR) / "engine/platform/emscripten/web/player.html", stagingDir / "index.html");
            const bool ok = exporter.finalizeWeb();
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // a player build's cycle limits (Quality > Shader Cost > When Over Budget): "<code> <message>" of each warning, and
        // the error of a build it stops. `settings`: a Build Profile's, none: the project's
        static bool checkShaderBudgets(Exporter& exporter, Project* project, BuildPlatform platform, std::vector<std::string>& warnings,
                                       std::string& error, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = platform;
            exporter.resetResult();
            const bool ok = exporter.checkShaderBudgets();
            warnings.clear();
            for (const BuildWarning& warning : exporter.getResult().warnings) warnings.push_back(warning.code + " " + warning.message);
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // a player build of `project` as `config` says, as far as its content; the export's error on failure
        static bool cookContent(Exporter& exporter, Project* project, const ExportConfig& config, std::string& error) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config = config;
            exporter.resetResult();
            const bool ok = exporter.cookContent(true);
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // what a prebuilt iOS build stages its Xcode project with, and the warnings it gave
        static platform::IosProjectSettings iosProjectSettings(Exporter& exporter, Project* project, std::vector<BuildWarning>& warnings,
                                                               Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.platform = BuildPlatform::IOS;
            exporter.resetResult();
            platform::IosProjectSettings values = exporter.iosProjectSettings();
            warnings = exporter.getResult().warnings;
            return values;
        }
        // the version resource of a prebuilt Windows build's executable
        static platform::WindowsVersionInfo windowsVersionInfo(Exporter& exporter, Project* project, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            return exporter.windowsVersionInfo();
        }
        // what an iOS or macOS build, prebuilt or a source export, warns about its identifier
        static std::vector<BuildWarning> appleIdentifierWarnings(Project* project, BuildPlatform platform, bool prebuilt) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = project;
            exporter.resetResult();
            exporter.warnAppleIdentifier(platform, prebuilt);
            return exporter.getResult().warnings;
        }

        // the modules `project`'s settings allow (the most a game of it can need)
        static std::vector<std::string> settingsModules(const Project& project) { return Exporter::settingsModules(project, project); }

        // the notes of a finished release (or Development) Compile build whose report is written into outputDir, the
        // engine library as `engineLibrary` ("prebuilt" or "local") of the archive `id` holding `archiveModules`, for a
        // game whose content needs `gameModules`
        static std::vector<std::string> buildReportNotes(Exporter& exporter, Project* project, const std::filesystem::path& outputDir,
                                                         const std::string& engineLibrary, const std::string& id,
                                                         const std::vector<std::string>& archiveModules, const std::vector<std::string>& gameModules,
                                                         bool development) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.developmentBuild = development;
            exporter.config.buildType = "Release";
            exporter.result.engineLibrary = engineLibrary;
            exporter.result.engineLibraryId = id;
            exporter.prebuiltModules = archiveModules;
            exporter.moduleUsage.modules = std::set<std::string>(gameModules.begin(), gameModules.end());
            exporter.moduleUsageKnown = true;
            std::filesystem::create_directories(outputDir);
            exporter.writeBuildReport(outputDir, "compile");
            return exporter.getResult().notes;
        }

        // a source export's Xcode workspace written into targetDir (its workspaces/xcode copied there
        // first); the export's error on failure
        static bool writeAppleProjectSettings(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, std::string& error,
                                              bool development = false, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.mode = ExportMode::SourceCode;
            exporter.config.targetDir = targetDir;
            exporter.config.developmentBuild = development;
            const bool ok = exporter.writeAppleProjectSettings();
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the shader step of an export of `project` into targetDir: an Android Compile build's
        // (androidCompile), else a Desktop Compile build's, with `backends`, `keys` and the export's
        // default shader format; the export's error on failure
        static bool buildShaders(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, const std::set<ShaderBackend>& backends,
                                 const std::set<ShaderKey>& keys, bool androidCompile, std::string& error,
                                 const std::shared_ptr<const BundleCook>& cook = {}, const std::vector<CookedBundle>* embedded = nullptr) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.mode = androidCompile ? ExportMode::Player : ExportMode::Desktop;
            exporter.config.targetDir = targetDir;
            exporter.config.selectedBackends = backends;
            exporter.config.selectedShaderKeys = keys;
            exporter.config.shaderOutputFormat = ExportConfig().shaderOutputFormat;
            exporter.androidCompile = androidCompile;
            exporter.bundleCook = cook;
            bool ok = exporter.buildAndSaveShaders();
            if (ok && embedded) {
                exporter.contentDir = exporter.getExportProjectRoot() / "content";
                ok = exporter.writeEmbeddedBundles(*embedded, 1);
            }
            exporter.androidCompile = false;
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // a prebuilt iOS player's staged Xcode project (projectDir: the runtime's template copied there)
        // given the game's native plugins and settings; the export's error on failure
        static bool addNativeToIosPlayer(Exporter& exporter, Project* project, const std::filesystem::path& projectDir, std::string& error) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.mode = ExportMode::Player;
            const bool ok = exporter.addNativeToIosPlayer(projectDir);
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the shader keys an export of `project` builds (no --shader list, no Build Settings overrides)
        // (`settings`: a Build Profile's snapshot, here and below; by default the project's)
        static std::set<ShaderKey> resolveShaderKeys(Exporter& exporter, Project* project, Project* settings = nullptr,
                                                    const std::set<ShaderKey>& additions = {}) {
            exporter.config.shaderAdditions = additions;
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.resolveShaderKeys();
            return exporter.config.selectedShaderKeys;
        }

        // ...and those of the export `exporter` ran last
        static const std::set<ShaderKey>& shaderKeys(const Exporter& exporter) { return exporter.config.selectedShaderKeys; }

        // the modules a Compile build of `project` compiles in, its scenes loaded and cooked first; the
        // notes say why
        static std::vector<std::string> compiledModules(Exporter& exporter, Project* project, const std::filesystem::path& targetDir,
                                                        ExportMode mode = ExportMode::Desktop, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.mode = mode;
            exporter.config.targetDir = targetDir;
            exporter.resetResult();
            if (!exporter.loadAndCookAllScenes() || !exporter.resolveShaders()) return {exporter.getProgress().errorMessage};
            exporter.noteShaderCompiler();
            return exporter.compiledModules();
        }

        // the player a prebuilt Linux build of `project` takes from playersDir, its scenes loaded and cooked
        // first; "" and the export's error when none fits
        static std::string chosenPlayer(Exporter& exporter, Project* project, const std::filesystem::path& targetDir,
                                        const std::filesystem::path& playersDir) {
            exporter.config.platform = BuildPlatform::Linux;
            exporter.config.graphicBackend = "glcore";
            exporter.config.playersDir = playersDir;
            compiledModules(exporter, project, targetDir);
            exporter.result.notes.clear();
            return exporter.selectPlayerVariant() ? exporter.getResult().playerId : std::string();
        }

        // the engine library a Compile build takes whose shader compiler is kept for a doubt alone
        static EngineLibrarySelection selectLibraryInDoubt(Exporter& exporter, EngineLibraryRequest& request, const EngineLibraryEnvironment& environment) {
            exporter.resetResult();
            exporter.moduleUsage.modules = {request.modules.begin(), request.modules.end()};
            exporter.moduleUsageKnown = true;
            exporter.shaderCompilerDoubt = "scene Main: the mesh of Filled";
            return exporter.selectLibrary(request, environment);
        }

        // the shader files (targetDir/shaders) and the game.json of a prebuilt player's build of `project`, its
        // scenes loaded and cooked first; of `keys` instead of what the scenes need. The export's error on failure
        static bool cookShaders(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, const std::set<ShaderBackend>& backends,
                                const std::set<ShaderKey>& keys, player::PlayerConfig& game, std::string& error,
                                std::optional<BuildPlatform> platform = {}, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.mode = ExportMode::Player;
            if (platform) exporter.config.platform = *platform;
            exporter.config.targetDir = targetDir;
            exporter.config.selectedBackends = backends;
            exporter.config.shaderOutputFormat = ShaderOutputFormat::Binary;
            exporter.resetResult();
            bool ok = exporter.loadAndCookAllScenes();
            if (ok) {
                exporter.resolveShaderKeys();
                exporter.config.selectedShaderKeys = keys;
                ok = exporter.buildAndSaveShaders();
                exporter.fillGameConfig(game);
            }
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // what an export of `mode` takes from the build's settings where its caller names nothing
        static ExportConfig takenBuildSettings(Project* project, Project* settings, ExportMode mode) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            exporter.config.mode = mode;
            exporter.takeBuildSettings();
            return exporter.config;
        }

        static bool includesTests(Project* project, Project* settings) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            return exporter.includesTests();
        }

        // the game.json of a player build for `platform` that cooked no scene, its start scene named
        static void gameConfig(Project* project, Project* settings, BuildPlatform platform, player::PlayerConfig& game) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = platform;
            exporter.config.startSceneId = 1;
            exporter.fillGameConfig(game);
        }

        // the web page's and the Linux desktop entry's values of a source export, written into targetDir
        static bool writeExportSettingsScript(Project* project, Project* settings, const std::filesystem::path& targetDir, std::string& error) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            exporter.config.mode = ExportMode::SourceCode;
            exporter.config.targetDir = targetDir;
            std::string cmake;
            const bool ok = exporter.writeExportSettingsScript(cmake);
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the Build Report of a finished release player build for `platform` whose files are in outputDir: its budgets, and
        // whether the build goes on
        static bool reportBudgets(Project* project, Project* settings, BuildPlatform platform, const std::filesystem::path& outputDir, ExportResult& result) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = platform;
            exporter.config.assetsDir = project->getAssetsPath();
            exporter.resetResult();
            exporter.measureBuildEngine(outputDir);
            const bool ok = exporter.writeBuildReport(outputDir, "prebuilt");
            result = exporter.getResult();
            return ok;
        }

        // whether a player build whose method the settings choose compiles
        static bool compiles(Project* project, Project* settings) {
            Exporter exporter;
            exporter.project = project;
            exporter.settings = settings;
            exporter.config.mode = ExportMode::Player;
            return exporter.isCompiledBuild();
        }

        // a Desktop export's asset copy into targetDir/project/assets; the export's error on failure
        static bool copyAssets(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, std::string& error,
                               const std::shared_ptr<const BundleCook>& cook = {}, Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.mode = ExportMode::Desktop;
            exporter.config.assetsDir = project->getAssetsPath();
            exporter.config.targetDir = targetDir;
            exporter.bundleCook = cook;
            const bool ok = ((!cook && !settings) || exporter.planAssetStripping()) && exporter.copyAssets();
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the Lua tree and then the assets of a source export into targetDir, as an export copies them
        static bool copyLuaAndAssets(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, std::string& error) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.mode = ExportMode::SourceCode;
            exporter.config.assetsDir = project->getAssetsPath();
            exporter.config.luaDir = project->getLuaPath();
            exporter.config.targetDir = targetDir;
            const bool ok = exporter.copyLua() && exporter.copyAssets();
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the asset copy of an export of `mode` for `platform` whose build holds only `scenes`, cooked first as an
        // export cooks them; the warnings it gave and its error
        static bool copyAssetsFor(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, ExportMode mode, BuildPlatform platform,
                                  const std::set<uint32_t>& scenes, std::vector<BuildWarning>& warnings, std::string& error) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.mode = mode;
            exporter.config.platform = platform;
            exporter.config.assetsDir = project->getAssetsPath();
            exporter.config.targetDir = targetDir;
            exporter.resetResult();
            if (!cook::SceneCooker::cookProject(project, exporter.cookedFiles, exporter.cookedPrefabs, error, &scenes)) return false;
            const bool ok = exporter.copyAssets();
            warnings = exporter.getResult().warnings;
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // what an export of every scene warns about names in the wrong letter case; false when the cook fails
        static bool nameSpellingWarnings(Exporter& exporter, Project* project, std::vector<BuildWarning>& warnings) {
            exporter.project = project;
            exporter.settings = project;
            exporter.resetResult();
            std::string error;
            if (!cook::SceneCooker::cookProject(project, exporter.cookedFiles, exporter.cookedPrefabs, error)) return false;
            exporter.warnAssetNameSpelling();
            warnings = exporter.getResult().warnings;
            return true;
        }

        // what a player build for `platform` warns about the animation data of its assets folder
        static std::vector<BuildWarning> animationTextureWarnings(Project* project, BuildPlatform platform, const std::filesystem::path& shippedAssets,
                                                                  const std::map<std::string, std::pair<std::string, uint64_t>>& cookedModels) {
            Exporter exporter;
            exporter.project = project;
            exporter.config.mode = ExportMode::Player;
            exporter.config.platform = platform;
            exporter.cookedModelSizes = cookedModels;
            exporter.resetResult();
            exporter.warnAnimationTexturesOverDeviceLimit(shippedAssets);
            return exporter.getResult().warnings;
        }

        // a source export's AppIcon set (appIconSetDir, the template's copy) with the project's icons
        static bool writeAppleAppIcon(Exporter& exporter, Project* project, const std::filesystem::path& appIconSetDir, std::string& error) {
            exporter.project = project;
            exporter.settings = project;
            const bool ok = exporter.writeAppleAppIcon(appIconSetDir);
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // VFX AC44: the Visual Effect shaders' notice of a build of `shaderKeys` into targetDir
        // (its shaderlib/ there); the export's error on failure
        static bool writeVfxLicense(Exporter& exporter, const std::set<ShaderKey>& shaderKeys, const std::filesystem::path& targetDir, std::string& error) {
            exporter.config.selectedShaderKeys = shaderKeys;
            exporter.config.targetDir = targetDir;
            const bool ok = exporter.writeVfxLicense();
            error = exporter.getProgress().errorMessage;
            return ok;
        }
        static const char* vfxLicensePath() { return Exporter::vfxLicensePath(); }

        // The notice step without optional shaders. Only Desktop also copies to a loose game folder.
        static bool exportLicenses(Exporter& exporter, Project& project, const std::filesystem::path& targetDir,
                                   const std::filesystem::path& destinationDir, std::string& error, ExportMode mode, bool androidCompile = false) {
            exporter.project = &project;
            exporter.settings = &project;
            exporter.config.mode = mode;
            exporter.androidCompile = androidCompile;
            exporter.config.targetDir = targetDir;
            exporter.config.destinationDir = destinationDir;
            const bool ok = exporter.writeEffectLicense() && (mode != ExportMode::Desktop || exporter.copyLicenses());
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the shared compile tree (S33 R8) of a Desktop build of `project` compiling `modules` (S102 D7; none: what the settings allow)
        static std::filesystem::path sharedBuildCacheDir(Exporter& exporter, Project* project, const std::vector<std::string>& modules,
                                                         Project* settings = nullptr) {
            exporter.project = project;
            exporter.settings = settings ? settings : project;
            exporter.config.mode = ExportMode::Desktop;
            exporter.prebuiltModules = modules;
            return exporter.getSharedBuildCacheDir();
        }

        // a source export's iOS Xcode project (S102 R9) of `project` for those shader backends under that engine
        // library choice, with the archives of `libsDir`: whether the export goes on
        static bool applyIosEngineLibrary(Exporter& exporter, Project* project, EngineLibraryMode mode,
                                          const std::set<ShaderBackend>& backends, const std::filesystem::path& libsDir,
                                          const std::filesystem::path& xcodeDir) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.mode = ExportMode::SourceCode;
            exporter.config.engineLibrary = mode;
            exporter.config.selectedBackends = backends;
            exporter.config.engineLibsDir = libsDir;
            std::string pbx;
            return exporter.applyIosEngineLibrary(pbx, xcodeDir);
        }

        // a Desktop build linking the prebuilt engine library `id` whose configure refused it (S102 R7) for `reason`,
        // under that engine library choice
        static void refusePrebuiltEngine(Exporter& exporter, EngineLibraryMode mode, const std::string& id, const std::string& reason) {
            exporter.config.mode = ExportMode::Desktop;
            exporter.config.engineLibrary = mode;
            exporter.prebuiltEngine = true;
            exporter.result.engineLibrary = "prebuilt";
            exporter.result.engineLibraryId = id;
            exporter.fallBackFromPrebuiltEngine(reason);
        }

        // a Compile build's split symbols kept for publish prepare (S30 R23) from targetDir, the build linked on a
        // prebuilt engine library or in the shared tree; an Android Compile build names its ABIs' packaged libraries
        // (androidLibraries), else `executable` is the desktop one: whether the export goes on, the kept folder ("" none)
        static bool keepBuildSymbols(Exporter& exporter, Project* project, const std::filesystem::path& targetDir, bool prebuiltEngine,
                                     const std::map<std::string, std::vector<std::filesystem::path>>& androidLibraries,
                                     const std::filesystem::path& executable, std::filesystem::path& kept, std::string& error) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.platform = androidLibraries.empty() ? hostBuildPlatform() : BuildPlatform::Android;
            exporter.config.targetDir = targetDir;
            exporter.prebuiltEngine = prebuiltEngine;
            exporter.androidLibraries = androidLibraries;
            const bool ok = exporter.keepBuildSymbols(executable);
            kept = exporter.buildSymbolsDir;
            error = exporter.getProgress().errorMessage;
            return ok;
        }

        // the platforms (Engine::Platform) whose Terrain Quality an export of `mode` for `platform` ships
        static std::vector<int> terrainPlatforms(Exporter& exporter, ExportMode mode, BuildPlatform platform) {
            exporter.config.mode = mode;
            exporter.config.platform = platform;
            return exporter.terrainExportPlatforms();
        }

        // what an export of `mode` for `platform` (a source export: for `backends`) with `script` as its lua/save.lua
        // warns of the files the script writes; targetDir is the export's
        static std::vector<BuildWarning> luaFileWriteWarnings(const std::filesystem::path& targetDir, const std::string& script, ExportMode mode,
                                                              BuildPlatform platform, const std::set<ShaderBackend>& backends = {}) {
            Exporter exporter;
            exporter.config.mode = mode;
            exporter.config.platform = platform;
            exporter.config.selectedBackends = backends;
            exporter.config.targetDir = targetDir;
            exporter.resetResult();
            std::filesystem::create_directories(exporter.getExportProjectRoot() / "lua");
            std::ofstream(exporter.getExportProjectRoot() / "lua" / "save.lua", std::ios::binary) << script;
            exporter.luaExportedPaths = {"save.lua"};
            exporter.warnLuaFileWrites();
            return exporter.getResult().warnings;
        }

        // what a Compile build of `project` for `mode` warns of the modules its switches turn off, `scan` being its
        // content and `archiveModules` those of the prebuilt engine library it links (none: it compiles the engine)
        static std::vector<BuildWarning> switchedOffWarnings(Exporter& exporter, Project* project, const ModuleScan& scan, ExportMode mode,
                                                             const std::vector<std::string>& archiveModules) {
            exporter.project = project;
            exporter.settings = project;
            exporter.config.mode = mode;
            exporter.resetResult();
            exporter.prebuiltModules = archiveModules;
            exporter.moduleUsageKnown = mode != ExportMode::SourceCode;
            if (exporter.moduleUsageKnown) exporter.moduleUsage = ModuleUsageDetector::analyze(scan);
            exporter.switchedOffContent = ModuleUsageDetector::switchedOffContent(scan, *project, *project);
            exporter.warnSwitchedOffModules();
            return exporter.getResult().warnings;
        }

        // a desktop build's check of its binaries (docs/specs/content-bundles.md R60, R62): whether the
        // export goes on, its error, and what its result says the check found
        static bool checkReleaseSymbols(Exporter& exporter, const std::vector<std::filesystem::path>& binaries, bool developmentBuild,
                                        std::string& error, std::string& found) {
            exporter.config.developmentBuild = developmentBuild;
            const bool ok = exporter.checkReleaseSymbols(binaries, true, "make a Development Build");
            error = exporter.getProgress().errorMessage;
            found = exporter.getResult().symbolCheck;
            return ok;
        }
    };

}
