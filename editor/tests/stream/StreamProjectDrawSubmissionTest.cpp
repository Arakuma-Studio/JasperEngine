// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// project.yaml's GPU Instancing (spec S55 R11): a project saved before it takes the default (on)
// and writes no key while it holds; off round-trips under `graphics`, the change is undoable
// through DrawSubmissionSettingsCmd and applies to the engine at once, and an export's generated
// main carries it when off. (Shadow LOD Bias is S56's quality.shadow_lod_bias.)

#include "Engine.h"
#include "Generator.h"
#include "Project.h"
#include "Stream.h"
#include "Workspace.h"
#include "command/type/DrawSubmissionSettingsCmd.h"

#include "TempDir.h"
#include "project/ProjectSettings.h"
#include "render/shadow/ShadowTiers.h"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

namespace StreamProjectDrawSubmissionTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {
    struct RestoreEngine {
        ~RestoreEngine(){
            Engine::setGpuInstancingEnabled(true);
        }
    };
}

TEST(StreamProjectDrawSubmission, MissingKeysGiveTheDefaults) {
    RestoreEngine restore;
    Project project;
    DrawSubmissionSettings changed;
    changed.gpuInstancing = false;
    project.settings().setDrawSubmissionSettings(changed);
    // a project.yaml from before S55
    Stream::decodeProject(&project, YAML::Load("vsync: true\ngraphics:\n  shadowTier:\n    web: low\n"), Workspace());
    EXPECT_TRUE(project.settings().getDrawSubmissionSettings() == DrawSubmissionSettings());
    EXPECT_TRUE(Engine::isGpuInstancingEnabled());
    // the default writes nothing
    const YAML::Node encoded = YAML::Load(YAML::Dump(Stream::encodeProject(&project)));
    EXPECT_FALSE(encoded["graphics"] && encoded["graphics"]["gpuInstancing"]);
}

TEST(StreamProjectDrawSubmission, RoundTrips) {
    RestoreEngine restore;
    Project project;
    DrawSubmissionSettings settings;
    settings.gpuInstancing = false;
    project.settings().setDrawSubmissionSettings(settings);
    EXPECT_FALSE(Engine::isGpuInstancingEnabled());
    const YAML::Node encoded = YAML::Load(YAML::Dump(Stream::encodeProject(&project)));
    EXPECT_FALSE(encoded["graphics"]["gpuInstancing"].as<bool>());
    Project loaded;
    Stream::decodeProject(&loaded, encoded, Workspace());
    EXPECT_TRUE(loaded.settings().getDrawSubmissionSettings() == settings);
}

TEST(StreamProjectDrawSubmission, CommandIsUndoable) {
    RestoreEngine restore;
    Project project;
    const DrawSubmissionSettings before = project.settings().getDrawSubmissionSettings();
    DrawSubmissionSettings after;
    after.gpuInstancing = false;
    DrawSubmissionSettingsCmd command(&project, after);
    ASSERT_TRUE(command.execute());
    EXPECT_TRUE(project.settings().getDrawSubmissionSettings() == after);
    EXPECT_FALSE(Engine::isGpuInstancingEnabled());
    command.undo();
    EXPECT_TRUE(project.settings().getDrawSubmissionSettings() == before);
    EXPECT_TRUE(Engine::isGpuInstancingEnabled());
}

// graphics.shadowMemoryMiB.<platform>: an older project takes each tier's and writes no key
TEST(StreamProjectShadowMemory, RoundTripsPerPlatform) {
    struct Restore {
        ~Restore(){
            for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) ShadowTiers::setPlatformMemoryMiB(platform, 0);
        }
    } restore;
    Project project;
    project.settings().setShadowMemoryMiB(3, 40);
    Stream::decodeProject(&project, YAML::Load("vsync: true\ngraphics:\n  shadowTier:\n    web: low\n"), Workspace());
    EXPECT_EQ(project.settings().getShadowMemoryMiB(3), 0);
    EXPECT_FALSE(Stream::encodeProject(&project)["graphics"]["shadowMemoryMiB"]);

    project.settings().setShadowMemoryMiB(3, 40);
    EXPECT_EQ(ShadowTiers::getPlatformMemoryMiB(3), 40) << "the editor's scenes use it";
    const YAML::Node encoded = YAML::Load(YAML::Dump(Stream::encodeProject(&project)));
    EXPECT_EQ(encoded["graphics"]["shadowMemoryMiB"].size(), 1u);
    EXPECT_EQ(encoded["graphics"]["shadowMemoryMiB"]["android"].as<int>(), 40);
    Project loaded;
    Stream::decodeProject(&loaded, encoded, Workspace());
    EXPECT_EQ(loaded.settings().getShadowMemoryMiB(3), 40);
    EXPECT_EQ(loaded.settings().getShadowMemoryMiB(1), 0);
}

}  // namespace StreamProjectDrawSubmissionTest_cpp
