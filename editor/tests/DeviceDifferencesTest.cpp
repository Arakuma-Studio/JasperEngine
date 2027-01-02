// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// device/DeviceDifferences.h: the rows of Window > Device Preview hold the values the engine resolves,
// every setting that differs by platform has one, and reading them changes nothing. And what the Game
// view simulates with its Tier on Auto (window/DeviceProfiles.h).

#include <gtest/gtest.h>

#include "Engine.h"
#include "Project.h"
#include "device/Device.h"
#include "device/DeviceDifferences.h"
#include "device/QualityResolver.h"
#include "project/ProjectSettings.h"
#include "render/shadow/ShadowTiers.h"
#include "settings/SettingsRegistry.h"
#include "window/DevicePreviewWindow.h"
#include "window/DeviceProfiles.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace DeviceDifferencesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using Target = jasperengine::Platform;

namespace {

    constexpr Target PLATFORMS[] = {Target::MacOS, Target::iOS, Target::Web, Target::Android, Target::Linux, Target::Windows};

    const DeviceDifference* findRow(const std::vector<DeviceDifference>& rows, const std::string& id) {
        for (const DeviceDifference& row : rows) {
            if (row.id == id) return &row;
        }
        return nullptr;
    }

    // graphics.shadow_tier.android -> graphics.shadow_tier; "" when the key names no platform
    std::string familyOf(const std::string& key) {
        for (const char* name : {"windows", "linux", "macos", "ios", "android", "web", "desktop", "mobile"}) {
            const std::string token = name;
            if (key.size() <= token.size() + 1 || key.compare(key.size() - token.size(), token.size(), token) != 0) continue;
            const char separator = key[key.size() - token.size() - 1];
            if (separator == '.' || separator == '_') return key.substr(0, key.size() - token.size() - 1);
        }
        return "";
    }

    class DeviceDifferences : public ::testing::Test {
    protected:
        Project project;
        void SetUp() override { Device::resetSession(); }
        void TearDown() override {
            Device::resetSession();
            QualityResolver::setSettings(DeviceSettings());
        }
    };

}

TEST_F(DeviceDifferences, EveryPlatformListsItsOwnValues) {
    struct Case {
        const char* row;
        std::map<Target, std::string> there;
    };
    const std::vector<Case> cases = {
        {"voxel_memory", {{Target::Web, "32 MiB"}, {Target::Android, "64 MiB"}, {Target::iOS, "256 MiB"}}},
        {"shadow_memory", {{Target::Web, "48 MiB"}, {Target::Android, "16 MiB"}, {Target::Linux, "192 MiB"}}},
        {"particle_budget", {{Target::Web, "131,072"}, {Target::Android, "65,536"}, {Target::iOS, "65,536"}, {Target::Linux, "262,144"}}},
        {"world_collision", {{Target::Web, "64 m"}, {Target::Android, "96 m"}, {Target::iOS, "128 m"}}},
        {"carved_tiles", {{Target::Web, "2"}, {Target::Windows, "4"}}},
        {"water_wakes", {{Target::iOS, "128 px"}, {Target::MacOS, "256 px"}}},
        {"texture_memory", {{Target::Web, "384 MB"}, {Target::Android, "512 MB"}, {Target::Windows, "No limit"}}},
        {"upload_budget", {{Target::Web, "6 MiB"}, {Target::iOS, "8 MiB"}, {Target::Linux, "32 MiB"}}},
        {"frame_rate", {{Target::Web, "The display's"}, {Target::Android, "At most 60 fps"}, {Target::iOS, "At most 60 fps"}}},
        {"texture_fallback", {{Target::Web, "On"}, {Target::Android, "Off"}}},
        {"contact_shadows", {{Target::Web, "Half resolution"}, {Target::Android, "Off"}, {Target::Linux, "Full resolution"}}},
    };
    for (const Case& c : cases) {
        for (const auto& [platform, expected] : c.there) {
            const std::vector<DeviceDifference> rows = compareDevice(project, {platform, std::nullopt});
            const DeviceDifference* row = findRow(rows, c.row);
            ASSERT_NE(row, nullptr) << c.row;
            EXPECT_EQ(row->there, expected) << c.row << " on " << DeviceNames::platform(platform);
        }
    }
}

TEST_F(DeviceDifferences, ThisComputerIsNotDifferentFromItself) {
    for (const DeviceDifference& row : compareDevice(project, {})) EXPECT_FALSE(row.isDifferent()) << row.id << ": " << row.here << " / " << row.there;
    EXPECT_EQ(countDeviceDifferences(compareDevice(project, {Engine::getPlatform(), std::nullopt})), 0u);
}

// what may be missing from the game is read first
TEST_F(DeviceDifferences, RowsAreInTheOrderOfTheirKind) {
    const std::vector<DeviceDifference> rows = compareDevice(project, {Target::Web, DeviceTier::Low});
    ASSERT_FALSE(rows.empty());
    EXPECT_EQ((int)rows.front().kind, (int)DeviceDifferenceKind::Missing);
    EXPECT_TRUE(std::is_sorted(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.kind < b.kind; }));
    std::set<std::string> ids;
    for (const DeviceDifference& row : rows) {
        EXPECT_TRUE(ids.insert(row.id).second) << row.id;
        EXPECT_FALSE(row.label.empty() || row.what.empty()) << row.id;
    }
}

TEST_F(DeviceDifferences, ATierAddsItsOwnCells) {
    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::RenderScale, 0.5f);
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::ParticleBudget, 2000.0f);
    QualityResolver::setSettings(settings);
    const std::vector<DeviceDifference> rows = compareDevice(project, {Target::Android, DeviceTier::Low});
    const DeviceDifference* scale = findRow(rows, "tier_render_scale");
    ASSERT_NE(scale, nullptr);
    EXPECT_TRUE(scale->isDifferent());
    EXPECT_EQ(scale->setting, "quality.device_tiers.mobile.low");
    EXPECT_EQ(findRow(rows, "tier_particle_budget"), nullptr) << "the Particle Budget row has it";
    EXPECT_EQ(findRow(rows, "particle_budget")->there, "2,000");
    EXPECT_EQ(scale->notInPlay, "");
    settings.fixedResolution.height = 720;
    QualityResolver::setSettings(settings);
    EXPECT_NE(findRow(compareDevice(project, {Target::Android, DeviceTier::Low}), "tier_render_scale")->notInPlay, "") << "a fixed resolution uses no scale";
}

// The cells of the automatic choices are in the rows of what they decide, which open the cell then
TEST_F(DeviceDifferences, AnAutomaticChoicesRowFollowsItsCell) {
    const auto at = [&](DeviceTier tier, const char* id) {
        const std::vector<DeviceDifference> rows = compareDevice(project, {Target::Android, tier});
        const DeviceDifference* row = findRow(rows, id);
        return row ? *row : DeviceDifference{};
    };
    EXPECT_EQ(at(DeviceTier::High, "contact_shadows").there, "Off") << "the platform's default on every tier";
    EXPECT_EQ(at(DeviceTier::High, "lights").setting, "graphics.light_mode");
    const std::string titleSetting = at(DeviceTier::High, "title_3d").setting;
    EXPECT_EQ(titleSetting, "title_art.realtime_3d_quality");

    DeviceSettings settings;
    DeviceTierOverrides& high = settings.tier(DevicePlatformGroup::Mobile, DeviceTier::High);
    high.set(DeviceOverride::LightingQuality, 2.0f);
    high.set(DeviceOverride::ContactShadows, 1.0f);
    high.set(DeviceOverride::TitleArtQuality, 2.0f);
    high.set(DeviceOverride::VfxQuality, 0.0f);
    settings.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).set(DeviceOverride::TitleArtQuality, 0.0f);
    QualityResolver::setSettings(settings);
    const std::string cell = "quality.device_tiers.mobile.high";
    EXPECT_EQ(at(DeviceTier::High, "contact_shadows").there, "Half resolution");
    for (const char* id : {"contact_shadows", "lights", "title_3d"}) EXPECT_EQ(at(DeviceTier::High, id).setting, cell) << id;
    EXPECT_EQ(at(DeviceTier::High, "lights").there, "All");
    EXPECT_EQ(at(DeviceTier::High, "title_effects").setting, "title_art.effects_quality") << "only Low takes effects away";
    for (const char* id : {"tier_lighting_quality", "tier_contact_shadows", "tier_title_art_quality"}) EXPECT_EQ(at(DeviceTier::High, id).id, "") << id;
    EXPECT_EQ(at(DeviceTier::High, "tier_vfx_quality").setting, cell) << "no other row has it";
    EXPECT_EQ(at(DeviceTier::Medium, "contact_shadows").there, "Off");

    // the computer's setting is no value of a tier's cells
    for (const DeviceDifference& row : compareDevice(project, {Target::Android, DeviceTier::High})) {
        if (row.setting != cell) continue;
        EXPECT_TRUE(equalizeDeviceDifference(project, row, {Target::Android, DeviceTier::High}).empty()) << row.id;
    }
    const std::vector<DeviceDifference> desktop = compareDevice(project, {Target::Windows, DeviceTier::Low});
    EXPECT_EQ(findRow(desktop, "title_effects")->there, "Mobile");
    EXPECT_EQ(findRow(desktop, "title_effects")->setting, "quality.device_tiers.desktop.low");
}

// A tier's cap also holds a desktop with vsync, so the row says it
TEST_F(DeviceDifferences, ATiersFrameCapShowsWithVSync) {
    project.settings().setVSyncEnabled(true);
    EXPECT_EQ(findRow(compareDevice(project, {Target::Windows, DeviceTier::Low}), "frame_rate")->there, "The display's");
    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).set(DeviceOverride::TargetFrameRate, 30.0f);
    QualityResolver::setSettings(settings);
    EXPECT_EQ(findRow(compareDevice(project, {Target::Windows, DeviceTier::Low}), "frame_rate")->there, "At most 30 fps");
}

// Every frame of the Game view, the panel and the Build window: read once, and again when it matters
TEST_F(DeviceDifferences, TheLatestAreReadAgainOnlyAfterAChange) {
    const DeviceTarget android{Target::Android, std::nullopt};
    const DeviceTarget web{Target::Web, std::nullopt};
    const std::shared_ptr<const DeviceComparison> first = latestDeviceDifferences(project, android);
    EXPECT_EQ(first->different, countDeviceDifferences(first->rows));
    EXPECT_EQ(findRow(first->rows, "particle_budget")->there, "65,536");
    const std::shared_ptr<const DeviceComparison> browser = latestDeviceDifferences(project, web);
    EXPECT_EQ(findRow(browser->rows, "particle_budget")->there, "131,072");
    EXPECT_EQ(latestDeviceDifferences(project, android), first);
    EXPECT_EQ(latestDeviceDifferences(project, web), browser);

    // a project setting
    project.settings().setParticleWorldBudget(5000);
    const std::shared_ptr<const DeviceComparison> edited = latestDeviceDifferences(project, android);
    EXPECT_EQ(findRow(edited->rows, "particle_budget")->there, "5,000");
    EXPECT_EQ(latestDeviceDifferences(project, android), edited);
    // the tier table
    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::ParticleBudget, 2000.0f);
    QualityResolver::setSettings(settings);
    EXPECT_EQ(findRow(latestDeviceDifferences(project, {Target::Android, DeviceTier::Low})->rows, "particle_budget")->there, "2,000");
    // what is held is not changed under its reader
    EXPECT_EQ(findRow(first->rows, "particle_budget")->there, "65,536");
}

// Reading them while the game runs: nothing the game reads moves, and no consumer resolves again
TEST_F(DeviceDifferences, ReadingThemChangesNothing) {
    DeviceSimulation simulation;
    simulation.platform = Target::iOS;
    simulation.tier = DeviceTier::Medium;
    Device::setSimulation(simulation);
    const uint32_t revision = QualityResolver::getRevision();
    compareDevice(project, {Target::Web, DeviceTier::Low});
    EXPECT_EQ(QualityResolver::getRevision(), revision);
    EXPECT_TRUE(Device::getSimulation() == simulation);
    EXPECT_EQ(QualityResolver::getTier(), std::optional<DeviceTier>(DeviceTier::Medium));
    EXPECT_EQ((int)QualityResolver::getPlatformGroup(), (int)DevicePlatformGroup::Mobile);
}

TEST_F(DeviceDifferences, EverySettingExists) {
    for (Target platform : PLATFORMS) {
        for (const DeviceDifference& row : compareDevice(project, {platform, DeviceTier::Low})) {
            if (row.setting.empty()) continue;
            EXPECT_NE(SettingsRegistry::get().find(row.setting), nullptr) << row.id << " on " << DeviceNames::platform(platform) << ": " << row.setting;
        }
    }
}

// A setting with a value per platform changes the game there: it needs a row, or a reason here
TEST_F(DeviceDifferences, EverySettingPerPlatformHasARow) {
    const std::map<std::string, std::string> withoutRow = {
        {"quality.forced_tier", "it chooses the tier the rows are read with"},
        {"player.download_budget_mb", "a check of the build: the game does not read it"},
        {"particles.qa.cpu_ms", "a check in the editor: the game does not read it"},
        {"particles.qa.overdraw", "a check in the editor: the game does not read it"},
        {"vfx.qa.cpu_ms", "a check in the editor: the game does not read it"},
        {"vfx.qa.overdraw", "a check in the editor: the game does not read it"},
        {"vfx.qa.draw_calls", "a check in the editor: the game does not read it"},
        {"vfx.qa.bake_mib", "a check in the editor: the game does not read it"},
    };
    std::set<std::string> shown;
    for (Target platform : PLATFORMS) {
        for (const DeviceDifference& row : compareDevice(project, {platform, DeviceTier::Low})) shown.insert(familyOf(row.setting));
    }
    std::set<std::string> used;
    for (const SettingRow& row : SettingsRegistry::get().rows()) {
        if (row.scope != SettingsScope::Project) continue;
        const std::string family = familyOf(row.key);
        if (family.empty() || shown.count(family)) continue;
        if (withoutRow.count(family)) used.insert(family);
        else ADD_FAILURE() << row.key << " differs by platform and Device Preview does not list it";
    }
    for (const auto& [family, reason] : withoutRow) EXPECT_TRUE(used.count(family)) << family << " (" << reason << ") is not needed";
}

TEST_F(DeviceDifferences, TheLabelCountsThem) {
    EXPECT_EQ(DevicePreviewWindow::summary({}, 0), "Full quality");
    EXPECT_EQ(DevicePreviewWindow::summary({Target::Android, std::nullopt}, 7), "As Android: 7 differences");
    EXPECT_EQ(DevicePreviewWindow::summary({Target::iOS, DeviceTier::Low}, 1), "As iOS, Low: 1 difference");
    EXPECT_EQ(DevicePreviewWindow::summary({Target::Windows, std::nullopt}, 0), "As Windows: no differences");
    EXPECT_EQ(deviceTargetLabel({std::nullopt, DeviceTier::High}), "High");
}

// Tier on Auto: what an exported game applies, the Forced Tier of its platform, else the phone's own
TEST(GameViewSimulation, AutoTakesTheForcedTierThenThePhones) {
    const DeviceProfile* iphoneX = findDeviceProfile("iphone_x");
    ASSERT_NE(iphoneX, nullptr);
    DeviceSettings plain, forced;
    forced.forcedTier[(size_t)DevicePlatformGroup::Mobile] = DeviceTier::Low;
    struct Case {
        const char* name;
        int tier;
        std::optional<Target> platform;
        const DeviceProfile* device;
        const DeviceSettings* project;
        std::optional<DeviceTier> expected;
    };
    const std::vector<Case> cases = {
        {"this computer", -1, std::nullopt, nullptr, &plain, std::nullopt},
        {"a platform alone", -1, Target::Android, nullptr, &plain, std::nullopt},
        {"a phone", -1, std::nullopt, iphoneX, &plain, DeviceTier::Medium},
        {"a phone shown as the web", -1, Target::Web, iphoneX, &plain, std::nullopt},
        {"the Forced Tier over the phone's", -1, std::nullopt, iphoneX, &forced, DeviceTier::Low},
        {"the Forced Tier without a phone", -1, Target::Android, nullptr, &forced, DeviceTier::Low},
        {"another group's Forced Tier", -1, Target::Web, nullptr, &forced, std::nullopt},
        {"the tier chosen", (int)DeviceTier::High, std::nullopt, iphoneX, &forced, DeviceTier::High},
        {"the Custom device", -1, std::nullopt, &customDeviceProfile(), &plain, std::nullopt},
    };
    for (const Case& c : cases) {
        GameViewSettings settings;
        settings.deviceTier = c.tier;
        settings.devicePlatform = c.platform ? (int)*c.platform : -1;
        EXPECT_EQ(gameViewSimulation(settings, c.device, *c.project).tier, c.expected) << c.name;
    }
    // every phone of the list is one the database knows by its name
    for (const DeviceProfile& profile : deviceProfiles()) {
        DeviceSpecs specs;
        specs.gpuName = profile.gpu;
        specs.platform = (int)profilePlatform(profile);
        EXPECT_EQ(Device::detectTier(specs, GpuTierDatabase::builtIn()).kind, "name") << profile.name << ": " << profile.gpu;
    }
}

// The project's Device Detection rules give the simulated phone its tier, as on a real one; the answer
// follows an edit
TEST(GameViewSimulation, AutoFollowsTheProjectsRules) {
    const DeviceProfile* iphoneX = findDeviceProfile("iphone_x");
    const DeviceProfile* pixel = findDeviceProfile("pixel_8");
    ASSERT_TRUE(iphoneX && pixel);
    const GameViewSettings automatic;
    const auto tierOf = [&automatic](const DeviceProfile* device, const DeviceSettings& project) {
        return gameViewSimulation(automatic, device, project).tier;
    };
    const DeviceSettings plain;
    const std::optional<DeviceTier> pixelsOwn = tierOf(pixel, plain);
    ASSERT_TRUE(pixelsOwn && *pixelsOwn != DeviceTier::Low);
    ASSERT_EQ(tierOf(iphoneX, plain), DeviceTier::Medium);

    DeviceSettings ruled;
    ruled.detection.rules.resize(2);
    ruled.detection.rules[0].gpu = "mali g715";
    ruled.detection.rules[0].tier = DeviceTier::Low;
    ruled.detection.rules[1].platform = DeviceRulePlatform::Apple;
    ruled.detection.rules[1].tier = DeviceTier::Ultra;
    EXPECT_EQ(tierOf(pixel, ruled), DeviceTier::Low);
    EXPECT_EQ(tierOf(iphoneX, ruled), DeviceTier::Ultra);
    EXPECT_EQ(gameViewTierNote(automatic, pixel, ruled), "");
    EXPECT_EQ(tierOf(pixel, plain), pixelsOwn) << "the rules removed";
    EXPECT_EQ(tierOf(iphoneX, plain), DeviceTier::Medium) << "the rules removed";

    // the editor does not know the phone's memory: the rule gives it no tier, and the Game view says so
    DeviceSettings ranged = ruled;
    ranged.detection.rules.erase(ranged.detection.rules.begin());
    ranged.detection.rules.resize(2);
    ranged.detection.rules[1].memoryToMB = 3800;
    ranged.detection.rules[1].tier = DeviceTier::Low;
    EXPECT_EQ(tierOf(pixel, ranged), pixelsOwn);
    EXPECT_NE(gameViewTierNote(automatic, pixel, ranged).find("rule 2"), std::string::npos) << gameViewTierNote(automatic, pixel, ranged);
    EXPECT_EQ(gameViewTierNote(automatic, iphoneX, ranged), "") << "the rule before it decides";
    ranged.detection.rules[1].gpu = "adreno";
    EXPECT_EQ(gameViewTierNote(automatic, pixel, ranged), "") << "another GPU's rule";
    ranged.detection.rules[1].gpu.clear();
    ranged.detection.rules[1].tier = *pixelsOwn;
    EXPECT_EQ(gameViewTierNote(automatic, pixel, ranged), "") << "the tier it has already";
    ranged.detection.rules[1].tier = DeviceTier::Low;
    ranged.forcedTier[(size_t)DevicePlatformGroup::Mobile] = DeviceTier::High;
    EXPECT_EQ(gameViewTierNote(automatic, pixel, ranged), "") << "the Forced Tier decides";
}

}
