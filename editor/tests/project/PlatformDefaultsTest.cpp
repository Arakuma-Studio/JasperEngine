// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Project Settings > Quality > Platform Defaults (project/PlatformDefaultValues.h): a project from
// before it keeps its values and gains no key, an Equal one has one value on every platform, the
// change is one undo step that leaves what the developer set alone, and a row of Device Preview can be
// equalized by itself. The engine's own table is in QualityPlatform.

#include <gtest/gtest.h>

#include "Engine.h"
#include "Project.h"
#include "Stream.h"
#include "StreamMigrations.h"
#include "Workspace.h"
#include "command/CommandHistory.h"
#include "command/type/DeviceSettingsCmd.h"
#include "command/type/ProjectSettingsValuesCmd.h"
#include "device/Device.h"
#include "device/DeviceDifferences.h"
#include "device/DeviceSettings.h"
#include "player/PlayerConfig.h"
#include "project/PlatformDefaultValues.h"
#include "project/ProjectSettings.h"
#include "subsystem/UIDocumentSystem.h"

#include "support/EditorTestSupport.h"

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace PlatformDefaultsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;
namespace fs = std::filesystem;
using Target = jasperengine::Platform;

namespace {

    constexpr Target PLATFORMS[] = {Target::MacOS, Target::iOS, Target::Web, Target::Android, Target::Linux, Target::Windows};

    class PlatformDefaultsProject : public ::testing::Test {
    protected:
        Project project;
        void SetUp() override { Device::resetSession(); }
        void TearDown() override {
            load("name: after\n");
            Device::resetSession();
        }
        void load(const std::string& yaml) { Stream::decodeProject(&project, YAML::Load(yaml), Workspace()); }
        YAML::Node saved() { return YAML::Load(YAML::Dump(Stream::encodeProject(&project))); }
        static bool writesShadowTier(const YAML::Node& node) { return node["graphics"].IsDefined() && node["graphics"]["shadowTier"].IsDefined(); }
        void choose(PlatformDefaultsMode mode) {
            auto* command = new PlatformDefaultsCmd(&project, mode);
            command->setNoMerge();
            project.getProjectCommandHistory()->addCommand(command);
        }
        PlatformDefaultValues values() { return PlatformDefaultValues::of(project); }
        std::set<std::string> different(Target platform) {
            std::set<std::string> ids;
            for (const DeviceDifference& row : compareDevice(project, {platform, std::nullopt})) {
                if (row.isDifferent() && row.kind != DeviceDifferenceKind::Memory && row.kind != DeviceDifferenceKind::Speed) ids.insert(row.id);
            }
            return ids;
        }
    };

}

// Opened and saved, a project from before the setting draws what it drew
TEST_F(PlatformDefaultsProject, AnOldProjectKeepsItsValuesAndGainsNoKey) {
    for (const char* yaml : {"name: older\n",
                             // what every new project had written before Platform Defaults
                             "name: old\nfoliageQuality: {desktop: high, mobile: low, web: low}\n"
                             "graphics: {terrainQuality: {windows: high, linux: high, macos: high, web: medium, android: low, ios: low}}\n"}) {
        load(yaml);
        EXPECT_EQ(project.settings().getPlatformDefaults(), PlatformDefaultsMode::PER_PLATFORM);
        EXPECT_FALSE(PlatformDefaults::isEqual());
        const PlatformDefaultValues before = values();
        EXPECT_EQ(before.shadowTiers[(size_t)Target::Android], ShadowTier::LOW);
        EXPECT_EQ(before.shadowTiers[(size_t)Target::Windows], ShadowTier::HIGH);
        EXPECT_EQ(before.mobilePbrTier, PbrTier::REDUCED);
        EXPECT_EQ(before.realtime3DQuality.of("ios"), "medium");
        EXPECT_TRUE(before.titleEffects.of("desktop"));
        EXPECT_FALSE(before.titleEffects.of("mobile"));
        const YAML::Node node = saved();
        EXPECT_FALSE(node["platformDefaults"].IsDefined());
        EXPECT_FALSE(node["atmosphereQuality"].IsDefined());
        EXPECT_FALSE(writesShadowTier(node));
        Stream::decodeProject(&project, node, Workspace());
        EXPECT_TRUE(values() == before) << yaml;
    }
}

TEST_F(PlatformDefaultsProject, EqualIsOneValueEverywhereAndRoundTrips) {
    load("name: new\nplatformDefaults: equal\n");
    EXPECT_TRUE(PlatformDefaults::isEqual());
    EXPECT_TRUE(values() == PlatformDefaultValues::defaults(PlatformDefaultsMode::EQUAL));
    for (Target platform : PLATFORMS) {
        EXPECT_EQ(UIDocumentSystem::autoSampleCount(platform), 1) << DeviceNames::platform(platform);
        // the export refuses the first, a volume's memory is the device's, the others are the files' format
        std::set<std::string> allowed = {"world_tile", "voxel_memory", "texture_quality", "texture_format", "texture_fallback"};
        for (const std::string& id : different(platform)) EXPECT_TRUE(allowed.count(id)) << id << " on " << DeviceNames::platform(platform);
    }
    const YAML::Node node = saved();
    EXPECT_EQ(node["platformDefaults"].as<std::string>(), "equal");
    for (const char* key : {"atmosphereQuality", "mobilePbrTier", "titleArt"}) EXPECT_FALSE(node[key].IsDefined()) << key << " is the default";
    EXPECT_FALSE(writesShadowTier(node));
    load("name: other\n");
    Stream::decodeProject(&project, node, Workspace());
    EXPECT_TRUE(values() == PlatformDefaultValues::defaults(PlatformDefaultsMode::EQUAL));

    // a value of the project wins, also one that is the other mode's default
    load("platformDefaults: equal\nmobilePbrTier: reduced\natmosphereQuality: {desktop: high, mobile: low, web: low}\n"
         "graphics: {shadowTier: {android: low}}\n");
    const PlatformDefaultValues set = values();
    Stream::decodeProject(&project, saved(), Workspace());
    EXPECT_TRUE(values() == set);
    EXPECT_EQ(set.shadowTiers[(size_t)Target::Android], ShadowTier::LOW);
    EXPECT_EQ(set.shadowTiers[(size_t)Target::iOS], ShadowTier::MEDIUM);
    EXPECT_EQ(set.mobilePbrTier, PbrTier::REDUCED);
    EXPECT_EQ(set.atmosphereQuality[0], AtmosphereQuality::HIGH);
}

TEST_F(PlatformDefaultsProject, EqualizeIsOneStepAndLeavesWhatWasSet) {
    load("name: old\nfoliageQuality: {desktop: high, mobile: low, web: low}\ngraphics: {shadowTier: {web: ultra}}\n");
    const PlatformDefaultValues before = values();
    choose(PlatformDefaultsMode::EQUAL);
    PlatformDefaultValues expected = PlatformDefaultValues::defaults(PlatformDefaultsMode::EQUAL);
    expected.shadowTiers[(size_t)Target::Web] = ShadowTier::ULTRA;
    EXPECT_TRUE(values() == expected);
    EXPECT_TRUE(PlatformDefaults::isEqual());
    EXPECT_TRUE(project.getProjectCommandHistory()->undo());
    EXPECT_TRUE(values() == before);
    EXPECT_FALSE(PlatformDefaults::isEqual());

    // Project Settings has no undo for a tier: one set after Equalize stays
    choose(PlatformDefaultsMode::EQUAL);
    project.settings().setShadowTier((int)Target::iOS, ShadowTier::HIGH);
    EXPECT_TRUE(project.getProjectCommandHistory()->undo());
    PlatformDefaultValues after = before;
    after.shadowTiers[(size_t)Target::iOS] = ShadowTier::HIGH;
    EXPECT_TRUE(values() == after);
}

// The Device Tiers cells a migration wrote are no choice of the developer's
TEST_F(PlatformDefaultsProject, EqualizeClearsTheTierCellsAMigrationWrote) {
    YAML::Node old = YAML::LoadFile(fixture("migrations/project-v4-device-quality.yaml").string());
    StreamMigrations::migrate(DocumentKind::Project, old);
    Stream::decodeProject(&project, old, Workspace());
    const auto cell = [&](DevicePlatformGroup group, DeviceTier tier, DeviceOverride field) { return project.settings().getDeviceSettings().tier(group, tier).get(field); };
    const auto phone = DevicePlatformGroup::Mobile;
    ASSERT_EQ(cell(phone, DeviceTier::High, DeviceOverride::LightingQuality), std::optional<float>(2.0f));
    ASSERT_EQ(cell(phone, DeviceTier::High, DeviceOverride::TitleArtQuality), std::optional<float>(2.0f));
    // one the developer changed, and one added
    DeviceSettings own = project.settings().getDeviceSettings();
    own.tier(phone, DeviceTier::Ultra).set(DeviceOverride::ContactShadows, 1.0f);
    own.tier(phone, DeviceTier::Low).set(DeviceOverride::LightingQuality, 1.0f);
    project.settings().setDeviceSettings(own);

    choose(PlatformDefaultsMode::EQUAL);
    DeviceSettings expected;
    expected.tier(phone, DeviceTier::High).set(DeviceOverride::RenderScale, 0.9f);
    expected.tier(phone, DeviceTier::Ultra).set(DeviceOverride::ContactShadows, 1.0f);
    expected.tier(phone, DeviceTier::Low).set(DeviceOverride::LightingQuality, 1.0f);
    for (int group = 0; group < DEVICE_PLATFORM_GROUP_COUNT; group++) {
        for (int tier = 0; tier < DEVICE_TIER_COUNT; tier++) {
            EXPECT_EQ(project.settings().getDeviceSettings().tier((DevicePlatformGroup)group, (DeviceTier)tier), expected.tier((DevicePlatformGroup)group, (DeviceTier)tier))
                << DeviceNames::group((DevicePlatformGroup)group) << " " << DeviceNames::tier((DeviceTier)tier);
        }
    }
    EXPECT_TRUE(project.getProjectCommandHistory()->undo());
    EXPECT_TRUE(project.settings().getDeviceSettings() == own) << "one step";
}

TEST_F(PlatformDefaultsProject, ARowIsEqualizedByItself) {
    load("name: old\nfoliageQuality: {desktop: high, mobile: low, web: low}\n");
    const DeviceTarget android{Target::Android, std::nullopt};
    const std::set<std::string> can = {"foliage_quality", "shadow_quality", "atmosphere_quality", "material_effects", "title_3d", "title_effects"};
    std::set<std::string> offered;
    for (const DeviceDifference& row : compareDevice(project, android)) {
        const auto settings = equalizeDeviceDifference(project, row, android);
        if (settings.empty()) continue;
        offered.insert(row.id);
        auto* command = new ProjectSettingsValuesCmd(&project, settings, "Equalize " + row.label);
        command->setNoMerge();
        ASSERT_TRUE(project.getProjectCommandHistory()->addCommand(command)) << row.id;
    }
    // (without Title Art's 3D there is no such row to equalize)
    for (const std::string& id : can) {
        if (id == "title_3d") continue;
        EXPECT_TRUE(offered.count(id)) << id;
    }
    for (const std::string& id : offered) EXPECT_TRUE(can.count(id)) << id;
    const std::set<std::string> left = different(Target::Android);
    for (const char* id : {"foliage_quality", "shadow_quality", "atmosphere_quality", "material_effects", "title_effects"}) EXPECT_FALSE(left.count(id)) << id;
    EXPECT_EQ(values().shadowTiers[(size_t)Target::iOS], ShadowTier::LOW) << "only the device looked at";
}

TEST_F(PlatformDefaultsProject, TheGameHasIt) {
    player::PlayerConfig config, read;
    std::string error;
    EXPECT_FALSE(config.toJson().contains("platformDefaults")) << "an existing project's game.json is as it was";
    config.platformDefaults = PlatformDefaultsMode::EQUAL;
    ASSERT_TRUE(player::PlayerConfig::fromJson(config.toJson(), read, error)) << error;
    EXPECT_EQ(read.platformDefaults, PlatformDefaultsMode::EQUAL);
}

TEST(PlatformDefaultsNewProject, IsEqual) {
    fs::path temp;
    {
        Project project;
        project.setSkipProjectLock(true);
        ASSERT_TRUE(project.createTempProject("PlatformDefaultsTemp", true));
        temp = project.getProjectPath();
        EXPECT_TRUE(PlatformDefaultValues::of(project) == PlatformDefaultValues::defaults(PlatformDefaultsMode::EQUAL));
        EXPECT_TRUE(project.settings().isCompressTerrainLayers());
        EXPECT_EQ(Stream::encodeProject(&project)["platformDefaults"].as<std::string>(), "equal");
        Stream::decodeProject(&project, YAML::Load("name: after\n"), Workspace());
        closeProject(project);
    }
    std::error_code ec;
    fs::remove_all(temp, ec);
    EXPECT_FALSE(PlatformDefaults::isEqual());
}

}
