// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// `jasperengine-editor build` builds with what Build Settings > Build uses: the config it makes from a
// project (ShippingCommands::resolveBuildConfig), before anything is exported.

#include "cli/ShippingCommands.h"

#include "AppSettings.h"
#include "Exporter.h"
#include "Project.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "project/ProjectShaders.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>

namespace BuildCommandConfigTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    std::unique_ptr<Project> projectIn(const fs::path& root) {
        std::ofstream(root / "project.yaml") << "name: game\n";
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

    // `export --shader` names the whole set
    ExportConfig named;
    named.shaderKeysOverride = {added};
    applyProjectBuildSettings(*project, named);
    EXPECT_TRUE(named.shaderAdditions.empty());
    EXPECT_TRUE(named.shaderExclusions.empty());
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
    EXPECT_EQ(web.graphicBackend, "");
}

}
