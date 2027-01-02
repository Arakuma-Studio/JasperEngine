// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// `jasperengine-editor build` builds with what Build Settings > Build uses: the config it makes from a
// project (ShippingCommands::resolveBuildConfig), before anything is exported.

#include "cli/ShippingCommands.h"

#include "AppSettings.h"
#include "Exporter.h"
#include "Project.h"
#include "buildprofile/BuildProfile.h"
#include "mcp/tools/BuildDevices.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectShaders.h"
#include "shadercost/TargetGpu.h"
#include "support/EditorTestSupport.h"
#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace BuildCommandConfigTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    std::unique_ptr<Project> projectIn(const fs::path& root, const std::string& settings = {}) {
        std::ofstream(root / "project.yaml") << "name: game\n" << settings;
        auto project = std::make_unique<Project>();
        project->setSkipProjectLock(true);
        EXPECT_TRUE(project->loadProject(root, false));
        return project;
    }

    ExportConfig playerConfig(BuildPlatform platform) {
        ExportConfig config;
        config.mode = ExportMode::Player;
        config.platform = platform;
        config.destinationDir = "out";
        return config;
    }

}

TEST(BuildCommandConfig, TakesTheShadersBuildSettingsAddsAndExcludes) {
    jasperengine::test::TestTempDir dir("build-command-shaders");
    const std::unique_ptr<Project> project = projectIn(dir.path());
    const ShaderKey added = ShaderPool::getShaderKey(ShaderType::MESH, 1), excluded = ShaderPool::getShaderKey(ShaderType::MESH, 2);
    project->shaders().getShaderOverrides().additions = {added};
    project->shaders().getShaderOverrides().exclusions = {excluded};

    ExportConfig config = playerConfig(BuildPlatform::Linux);
    std::string error;
    ASSERT_EQ(ShippingCommands::resolveBuildConfig(*project, {}, config, error), 0) << error;
    EXPECT_EQ(config.shaderAdditions, std::set<ShaderKey>{added});
    EXPECT_EQ(config.shaderExclusions, std::set<ShaderKey>{excluded});
    EXPECT_TRUE(config.leaveOutBrokenAdditions) << "the command built without them before";

    // `export --shader` names the whole set
    ExportConfig named;
    named.shaderKeysOverride = {added};
    applyProjectBuildSettings(*project, named);
    EXPECT_TRUE(named.shaderAdditions.empty());
    EXPECT_TRUE(named.shaderExclusions.empty());
}

TEST(BuildCommandConfig, TakesTheFoldersTheProjectUses) {
    // an empty folder is the project's own: left empty, the export would copy no Lua tree
    jasperengine::test::TestTempDir empty("build-command-no-folders"), named("build-command-folders");
    const std::unique_ptr<Project> inRoot = projectIn(empty.path(), "assetsDir: \"\"\nluaDir: \"\"\n");
    const std::unique_ptr<Project> inFolders = projectIn(named.path(), "assetsDir: assets\nluaDir: scripts\n");
    ASSERT_TRUE(inRoot->settings().getLuaDir().empty());

    std::string error;
    ExportConfig root = playerConfig(BuildPlatform::Linux);
    ASSERT_EQ(ShippingCommands::resolveBuildConfig(*inRoot, {}, root, error), 0) << error;
    EXPECT_EQ(root.assetsDir, inRoot->getProjectPath());
    EXPECT_EQ(root.luaDir, inRoot->getProjectPath());

    ExportConfig folders = playerConfig(BuildPlatform::Linux);
    ASSERT_EQ(ShippingCommands::resolveBuildConfig(*inFolders, {}, folders, error), 0) << error;
    EXPECT_EQ(folders.assetsDir, inFolders->getProjectPath() / "assets");
    EXPECT_EQ(folders.luaDir, inFolders->getProjectPath() / "scripts");

    // `export --lua-dir`: a folder that is given stays
    ExportConfig given;
    given.luaDir = "other";
    applyProjectBuildSettings(*inFolders, given);
    EXPECT_EQ(given.luaDir, "other");
}

TEST(BuildCommandConfig, TakesTheCompilerKitAndTheGraphicsApi) {
    jasperengine::test::TestTempDir dir("build-command-kit");
    const std::unique_ptr<Project> project = projectIn(dir.path());
    LocalBuildSettings kit;
    kit.cCompiler = "my-cc";
    kit.cxxCompiler = "my-cxx";
    kit.generator = "Ninja";
    kit.buildJobs = 3;
    ASSERT_TRUE(AppSettings::setBuildSettings(dir.path() / "project.yaml", kit));
    // the last API of this computer's platform, so it is not the default one where there are two
    const std::string api = platformBackends(hostBuildPlatform()).back();
    DesktopExportSettings& desktop = project->settings().getDesktopExportSettings();
    desktop.graphicBackend = shaderBackendOf(hostBuildPlatform(), api);
    desktop.graphicBackendConfigured = true;

    ExportConfig config = playerConfig(hostBuildPlatform());
    std::string error;
    ASSERT_EQ(ShippingCommands::resolveBuildConfig(*project, {}, config, error), 0) << error;
    EXPECT_EQ(config.cmakeCCompiler, "my-cc");
    EXPECT_EQ(config.cmakeCxxCompiler, "my-cxx");
    EXPECT_EQ(config.cmakeGenerator, "Ninja");
    EXPECT_EQ(config.buildJobs, 3u);
    EXPECT_EQ(config.graphicBackend, api);

    // --backend wins, and another platform's player keeps its own default
    ExportConfig asked = playerConfig(hostBuildPlatform());
    asked.graphicBackend = platformBackends(hostBuildPlatform()).front();
    ASSERT_EQ(ShippingCommands::resolveBuildConfig(*project, {.backend = asked.graphicBackend}, asked, error), 0) << error;
    EXPECT_EQ(asked.graphicBackend, platformBackends(hostBuildPlatform()).front());
    ExportConfig web = playerConfig(BuildPlatform::Web);
    ASSERT_EQ(ShippingCommands::resolveBuildConfig(*project, {}, web, error), 0) << error;
    EXPECT_EQ(web.graphicBackend, "gles3");
}

// red before: the project's format was taken, so a profile's APK build made an App Bundle
TEST(BuildCommandConfig, TakesTheAndroidPackageFormatOfTheBuildProfile) {
    jasperengine::test::TestTempDir dir("build-command-format");
    const std::unique_ptr<Project> project = projectIn(dir.path());
    ASSERT_EQ(project->settings().getAndroidProjectSettings().packageFormat, "aab");
    BuildProfile profile;
    profile.name = "Testers";
    profile.platform = BuildPlatform::Android;
    profile.overrides["android.package_format"] = "apk";
    ASSERT_TRUE(BuildProfileFile::write(BuildProfileFile::pathOf(dir.path(), profile.name), profile).ok());

    const auto formatOf = [&](const BuildCommandOptions& options, AndroidFormat given) {
        ExportConfig config = playerConfig(BuildPlatform::Android);
        config.androidFormat = given;
        std::string error;
        EXPECT_EQ(ShippingCommands::resolveBuildConfig(*project, options, config, error), 0) << error;
        return config.androidFormat;
    };
    EXPECT_EQ(formatOf({}, AndroidFormat::Aab), AndroidFormat::Aab);
    EXPECT_EQ(formatOf({.profileName = "Testers", .out = "out"}, AndroidFormat::Aab), AndroidFormat::Apk);
    // --android-format wins
    EXPECT_EQ(formatOf({.androidFormat = "aab", .profileName = "Testers", .out = "out"}, AndroidFormat::Aab), AndroidFormat::Aab);
}

// Build And Run takes the phone the profile's build runs on (red before: the project's Architectures and Min SDK were read)
TEST(BuildCommandConfig, BuildAndRunTakesTheBuildProfilesAndroidSettings) {
    jasperengine::test::TestTempDir dir("build-command-device");
    const std::unique_ptr<Project> project = projectIn(dir.path());
    AndroidProjectSettings& android = project->settings().getAndroidProjectSettings();
    android.abiArm64V8a = true;
    android.minSdk = 26;
    BuildProfile profile;
    profile.name = "Emulator";
    profile.platform = BuildPlatform::Android;
    profile.overrides["android.abis"] = mcp::Json::array({"x86_64"});
    profile.overrides["android.min_sdk"] = 30;
    ASSERT_TRUE(BuildProfileFile::write(BuildProfileFile::pathOf(dir.path(), profile.name), profile).ok());

    platform::RunDevice device;
    device.platform = BuildPlatform::Android;
    device.abis = {"arm64-v8a", "x86_64"};
    const auto abiOf = [&](const std::string& name) {
        ExportConfig config = playerConfig(BuildPlatform::Android);
        config.buildProfile = name;
        std::string error;
        const std::shared_ptr<mcp::builddevice::BuildDeploy> deploy = mcp::builddevice::prepare(project.get(), config, device, false, error);
        return deploy ? deploy->androidAbi : error;
    };
    EXPECT_EQ(abiOf(""), "arm64-v8a");
    EXPECT_EQ(abiOf("Emulator"), "x86_64");
    EXPECT_EQ(mcp::builddevice::minSdkOf(*project, ""), 26u);
    EXPECT_EQ(mcp::builddevice::minSdkOf(*project, "Emulator"), 30u);
}

namespace {

    // a computer whose tools build a config or not, and the configs it was asked to build
    struct FakeComputer {
        std::function<bool(const ExportConfig&)> builds;
        bool toolsFail = true;
        BuildMethod method = BuildMethod::Compile;
        std::vector<ExportConfig> asked = {};
        ExportResult result = {};
        std::string error = {};

        bool run(ExportConfig& config, const BuildCommandOptions& options = {}) {
            return ShippingCommands::buildWithFallback(config, options, result, error,
                                                       [this](const ExportConfig& attempt, ExportResult& made, std::string& failure) {
                asked.push_back(attempt);
                made = ExportResult();
                made.methodUsed = method;
                if (builds(attempt)) return true;
                made.toolsFailed = toolsFail;
                failure = "no tool for it";
                return false;
            });
        }
    };

}

TEST(BuildCommandConfig, AGraphicsApiThisComputerCannotBuildFallsBackWithANote) {
    FakeComputer computer{[](const ExportConfig& config) { return config.graphicBackend == "glcore"; }};
    computer.method = BuildMethod::Prebuilt;    // Vulkan's player is not installed
    ExportConfig config = playerConfig(BuildPlatform::Linux);
    config.graphicBackend = "vulkan";
    config.cmakeCxxCompiler = "my-cxx";
    EXPECT_TRUE(computer.run(config)) << computer.error;
    EXPECT_EQ(computer.asked.size(), 2u);
    EXPECT_EQ(config.graphicBackend, "glcore");
    EXPECT_EQ(config.cmakeCxxCompiler, "my-cxx") << "no compiler took part";
    ASSERT_EQ(computer.result.notes.size(), 1u) << "the fallback, and not the API: it built with the one earlier versions used";
    EXPECT_TRUE(computer.result.warnings.empty()) << "a script that stops on a warning built before";
    for (const char* part : {"Build Settings (vulkan", "now glcore", "--backend", "no tool for it"})
        EXPECT_NE(computer.result.notes[0].find(part), std::string::npos) << computer.result.notes[0];
}

TEST(BuildCommandConfig, AGraphicsApiOfBuildSettingsIsNoted) {
    FakeComputer computer{[](const ExportConfig&) { return true; }};
    ExportConfig config = playerConfig(BuildPlatform::Linux);
    config.graphicBackend = "vulkan";
    EXPECT_TRUE(computer.run(config));
    ASSERT_EQ(computer.result.notes.size(), 1u);
    for (const char* part : {"Build Settings, vulkan", "used glcore", "--backend glcore"})
        EXPECT_NE(computer.result.notes[0].find(part), std::string::npos) << computer.result.notes[0];
    EXPECT_EQ(computer.result.notes[0].find("Bundles"), std::string::npos) << computer.result.notes[0];

    config.bundle = "all";
    EXPECT_TRUE(computer.run(config));
    ASSERT_EQ(computer.result.notes.size(), 1u);
    EXPECT_NE(computer.result.notes[0].find("only in a game built with the same Graphics API"), std::string::npos) << computer.result.notes[0];

    EXPECT_TRUE(computer.run(config, {.backend = "vulkan"}));
    EXPECT_TRUE(computer.result.notes.empty()) << "--backend named it";
}

TEST(BuildCommandConfig, ANamedGraphicsApiIsNeverReplaced) {
    FakeComputer computer{[](const ExportConfig& config) { return config.graphicBackend == "glcore"; }};
    ExportConfig config = playerConfig(BuildPlatform::Linux);
    config.graphicBackend = "vulkan";
    EXPECT_FALSE(computer.run(config, {.backend = "vulkan"}));
    EXPECT_EQ(computer.asked.size(), 1u);
    EXPECT_EQ(config.graphicBackend, "vulkan");
    EXPECT_EQ(computer.error, "no tool for it");
    EXPECT_TRUE(computer.result.notes.empty());
}

TEST(BuildCommandConfig, ACompilerAndAnEmscriptenSdkThatAreGoneFallBackWithANote) {
    FakeComputer noKit{[](const ExportConfig& config) {
        return config.cmakeCCompiler.empty() && config.cmakeCxxCompiler.empty() && config.cmakeGenerator.empty();
    }};
    ExportConfig config = playerConfig(hostBuildPlatform());
    config.graphicBackend = platformBackends(hostBuildPlatform()).front();
    config.cmakeCCompiler = "gone-cc";
    config.cmakeCxxCompiler = "gone-cxx";
    config.cmakeGenerator = "Ninja";
    EXPECT_TRUE(noKit.run(config));
    ASSERT_EQ(noKit.result.notes.size(), 1u);
    EXPECT_NE(noKit.result.notes[0].find("External Tools (gone-cc, gone-cxx, Ninja)"), std::string::npos) << noKit.result.notes[0];

    FakeComputer noSdk{[](const ExportConfig& attempt) { return attempt.emsdkPath.empty(); }};
    ExportConfig web = playerConfig(BuildPlatform::Web);
    web.graphicBackend = "gles3";
    web.emsdkPath = "/gone/emsdk";
    EXPECT_TRUE(noSdk.run(web));
    ASSERT_EQ(noSdk.result.notes.size(), 1u);
    EXPECT_NE(noSdk.result.notes[0].find("Emscripten SDK of Preferences > External Tools (/gone/emsdk)"), std::string::npos)
        << noSdk.result.notes[0];
}

TEST(BuildCommandConfig, AFailureOfTheProjectIsNotBuiltAgain) {
    FakeComputer computer{[](const ExportConfig&) { return false; }};
    computer.toolsFail = false;     // a missing asset, say
    ExportConfig config = playerConfig(BuildPlatform::Linux);
    config.graphicBackend = "vulkan";
    EXPECT_FALSE(computer.run(config));
    EXPECT_EQ(computer.asked.size(), 1u);
    EXPECT_TRUE(computer.result.notes.empty());
}

TEST(BuildCommandConfig, AShaderOverItsBudgetIsNotBuiltAgain) {
    editor::test::ensureEngine();
    jasperengine::test::TestTempDir dir("build-command-budget");
    const std::unique_ptr<Project> project = projectIn(dir.path());
    std::string error;
    ASSERT_NE(project->getScene(project->createSceneNow("Level", SceneType::SCENE_3D, "Level.scene", false, UnsavedChoice::Discard, &error)), nullptr) << error;
    // fails with malioc (every shader costs more) and without it (nothing is checked)
    shadercost::TargetGpu gpu{"Mali-G57", true};
    gpu.maxShaderCycles = 0.001;
    project->settings().setShaderCostGpus({gpu});
    project->settings().setShaderCostBuildAction(shadercost::BudgetAction::Fail);

    // (a failure of the tools would build again without the SDK)
    ExportConfig config = playerConfig(BuildPlatform::Web);
    config.graphicBackend = "gles3";
    config.emsdkPath = "/some/emsdk";
    config.targetDir = dir.path() / "out";
    ExportResult result;
    size_t builds = 0;
    EXPECT_FALSE(ShippingCommands::buildWithFallback(config, {}, result, error, [&](const ExportConfig& attempt, ExportResult& made, std::string& failure) {
        builds++;
        Exporter exporter;
        const bool built = ExporterTestAccess::cookContent(exporter, project.get(), attempt, failure);
        made = exporter.getResult();
        return built;
    }));
    EXPECT_EQ(builds, 1u);
    EXPECT_FALSE(result.toolsFailed);
    EXPECT_NE(error.find("Shader budget: "), std::string::npos) << error;
}

}
