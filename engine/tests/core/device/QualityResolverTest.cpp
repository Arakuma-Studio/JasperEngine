// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// QualityResolver (spec S56 R3, R6, R7, R13, AC2, AC6): a tier's cells cap the project's values
// and empty ones inherit, the defaults cut nothing, the Recommended preset does, the thermal response steps up
// at once and recovers one state per 30 s of a simulated clock, memory pressure drops a mip, and
// the platform layers' entry points (Device::reportThermalState / reportLowMemory, what the JNI,
// NSProcessInfo and web glue call) reach it through Device::update on the main thread.

#include "Engine.h"
#include "device/Device.h"
#include "device/DeviceSettings.h"
#include "device/QualityResolver.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace QualityResolverTest_cpp {

using namespace jasperengine;

namespace {

    class QualityResolverTest : public ::testing::Test {
    protected:
        void SetUp() override{
            Device::resetSession();
            QualityResolver::reset();
        }
        void TearDown() override{
            Device::reportThermalState(ThermalState::Nominal);
            Device::resetSession();
            Device::onThermalStateChanged.clear();
            Device::onLowMemory.clear();
            QualityResolver::reset();
        }

        static DeviceSettings recommended(){
            DeviceSettings settings;
            settings.applyRecommended();
            return settings;
        }
    };

}

// R13: without a tier (the editor's Auto, a test, a player before configure) nothing changes
TEST_F(QualityResolverTest, NoTierChangesNothing){
    QualityResolver::setSettings(DeviceSettings());
    EXPECT_FALSE(QualityResolver::getTier().has_value());
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 1.0f);
    EXPECT_EQ(QualityResolver::msaaSamples(4), 4);
    EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::ULTRA), ShadowTier::ULTRA);
    EXPECT_FLOAT_EQ(QualityResolver::lodBias(), 1.0f);
    EXPECT_TRUE(QualityResolver::ssao(true));
    EXPECT_TRUE(QualityResolver::bloom(true));
    EXPECT_EQ(QualityResolver::volumetrics(AtmosphereQuality::HIGH), AtmosphereQuality::HIGH);
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), -1);
    EXPECT_EQ(QualityResolver::textureQuality(1), 1);
    EXPECT_EQ(QualityResolver::particleBudget(1000u), 1000u);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 16);
}

// The defaults cut nothing: every tier of every family draws the project's values, hot or not, and a
// thermal state asks no consumer to resolve again. Detection, the tier and the platform's state stay
TEST_F(QualityResolverTest, DefaultsCutNothing){
    QualityResolver::setSettings(DeviceSettings());
    for (DevicePlatformGroup group : {DevicePlatformGroup::Desktop, DevicePlatformGroup::Mobile, DevicePlatformGroup::Web}){
        for (DeviceTier tier : {DeviceTier::Low, DeviceTier::Medium, DeviceTier::High, DeviceTier::Ultra}){
            QualityResolver::reset();
            QualityResolver::setPlatformGroup(group);
            QualityResolver::setTier(tier);
            const uint32_t revision = QualityResolver::getRevision();
            for (ThermalState state : {ThermalState::Nominal, ThermalState::Serious, ThermalState::Critical}){
                SCOPED_TRACE(std::string(DeviceNames::group(group)) + " " + DeviceNames::tier(tier) + " " + DeviceNames::thermal(state));
                QualityResolver::setThermalState(state);
                EXPECT_EQ(QualityResolver::getReportedThermalState(), state);
                EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Nominal);
                EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 1.0f);
                EXPECT_EQ(QualityResolver::msaaSamples(4), 4);
                EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::ULTRA), ShadowTier::ULTRA);
                EXPECT_FLOAT_EQ(QualityResolver::shadowDistance(150.0f), 150.0f);
                EXPECT_FLOAT_EQ(QualityResolver::lodBias(), 1.0f);
                EXPECT_FLOAT_EQ(QualityResolver::shadowLodBias(), 1.0f);
                EXPECT_EQ(QualityResolver::litQuality(LitQuality::HIGH), LitQuality::HIGH);
                EXPECT_EQ(QualityResolver::textureQuality(0), 0);
                EXPECT_TRUE(QualityResolver::bloom(true));
                EXPECT_TRUE(QualityResolver::ssao(true));
                EXPECT_EQ(QualityResolver::ssaoQuality(2), 2);
                EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 16);
                EXPECT_EQ(QualityResolver::volumetrics(AtmosphereQuality::HIGH), AtmosphereQuality::HIGH);
                EXPECT_EQ(QualityResolver::targetFrameRate(-1), -1);
                EXPECT_EQ(QualityResolver::targetFrameRate(120), 120);
                EXPECT_EQ(QualityResolver::maxPixelLights(8), 8);
                EXPECT_EQ(QualityResolver::particleBudget(1000u), 1000u);
                EXPECT_EQ(QualityResolver::maxDecals(256u), 256u);
                EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 1.0f);
                EXPECT_TRUE(QualityResolver::springBones());
                for (DeviceOverride choice : {DeviceOverride::LightingQuality, DeviceOverride::ContactShadows, DeviceOverride::VfxQuality,
                                              DeviceOverride::TitleArtQuality})
                    EXPECT_FALSE(QualityResolver::automaticChoice(choice).has_value()) << DeviceOverrides::info(choice).key;
                EXPECT_TRUE(QualityResolver::getAppliedOverrides().empty());
                QualityResolver::addMemoryPressure();
            }
            EXPECT_EQ(QualityResolver::getTier(), tier);
            EXPECT_EQ(QualityResolver::getRevision(), revision) << "heat nothing acts on resolves nothing again";
        }
    }
}

// Quality follows the table, never the tier itself: a feature that read the tier would change the picture of
// a project whose table is empty. The files here report it (Lua, the profiler, user reports) or resolve it
TEST(QualityResolverSources, OnlyReportsReadTheTier){
    const std::set<std::string> allowed = {
        "engine/core/Engine.cpp", "engine/core/device/Device.cpp", "engine/core/device/Device.h", "engine/core/device/QualityResolver.cpp",
        "engine/core/device/QualityResolver.h", "engine/core/diag/UserReport.cpp", "engine/core/profiler/PerfSampler.cpp",
        "engine/core/script/binding/CoreClassesLua.cpp"};
    const std::regex reads(R"((Device::(getTier|isTierApplied)|QualityResolver::getTier)\b)");
    const std::filesystem::path repository(JASPER_TEST_REPO_DIR);
    size_t files = 0;
    for (const char* folder : {"engine/core", "engine/renders", "engine/player"}){
        for (const auto& entry : std::filesystem::recursive_directory_iterator(repository / folder)){
            const std::string extension = entry.path().extension().string();
            if (extension != ".cpp" && extension != ".h" && extension != ".mm") continue;
            files++;
            const std::string name = entry.path().lexically_relative(repository).generic_string();
            if (allowed.count(name)) continue;
            std::ifstream file(entry.path(), std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            EXPECT_FALSE(std::regex_search(text, reads)) << name << " reads the device tier: make it a cell of DeviceSettings and ask QualityResolver";
        }
    }
    EXPECT_GT(files, 500u);
}

// The Recommended preset fills the empty cells with the usual cuts and turns Mobile's thermal response
// on; what the project set stays, and clearing the cuts keeps the rest of the settings
TEST_F(QualityResolverTest, RecommendedFillsTheEmptyCells){
    DeviceSettings settings;
    settings.lodBias = 0.75f;
    settings.forcedTier[(size_t)DevicePlatformGroup::Web] = DeviceTier::Medium;
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::RenderScale, 1.0f);
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::High).set(DeviceOverride::TargetFrameRate, 60.0f);
    settings.applyRecommended();
    const DeviceTierOverrides& low = settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low);
    EXPECT_EQ(low.get(DeviceOverride::RenderScale), std::optional<float>(1.0f)) << "the project's own cell stays";
    EXPECT_EQ(low.get(DeviceOverride::LodBias), std::optional<float>(0.5f));
    EXPECT_EQ(settings.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).get(DeviceOverride::RenderScale), std::optional<float>(0.5f));
    EXPECT_EQ(settings.tier(DevicePlatformGroup::Mobile, DeviceTier::High).get(DeviceOverride::TargetFrameRate), std::optional<float>(60.0f));
    EXPECT_EQ(settings.thermalResponse, (std::array<bool, DEVICE_PLATFORM_GROUP_COUNT>{false, true, false}));
    EXPECT_EQ(settings.lowMemoryMips, 1);
    EXPECT_FLOAT_EQ(settings.lodBias, 0.75f);
    EXPECT_FALSE(settings.sameQualityCuts(recommended()));
    DeviceSettings twice = settings;
    twice.applyRecommended();
    EXPECT_EQ(twice, settings);

    // it is the project's own from then on: written and read back
    DeviceSettings back;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), back, error)) << error;
    EXPECT_EQ(back, settings);
    settings.clearQualityCuts();
    EXPECT_TRUE(settings.sameQualityCuts(DeviceSettings()));
    EXPECT_FLOAT_EQ(settings.lodBias, 0.75f);
    EXPECT_EQ(settings.forcedTier[(size_t)DevicePlatformGroup::Web], std::optional<DeviceTier>(DeviceTier::Medium));
}

// A project saved while the defaults cut quality: a cell it cleared (null) and a thermal response it
// turned off stay off, a value it wrote stays, and what it left out is off now
TEST_F(QualityResolverTest, SettingsOfAnOlderProject){
    DeviceSettings old;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson(R"({"tiers":{"mobile":{"low":{"ssao":null,"render_scale":0.6},"medium":{"render_scale":0.85}}},
                                             "thermal_response":{"mobile":false,"desktop":true}})", old, error)) << error;
    const DeviceTierOverrides& low = old.tier(DevicePlatformGroup::Mobile, DeviceTier::Low);
    EXPECT_FALSE(low.get(DeviceOverride::SSAO).has_value()) << "cleared on purpose";
    EXPECT_EQ(low.get(DeviceOverride::RenderScale), std::optional<float>(0.6f));
    EXPECT_FALSE(low.get(DeviceOverride::ShadowQuality).has_value()) << "an old default it never wrote";
    EXPECT_EQ(old.tier(DevicePlatformGroup::Mobile, DeviceTier::Medium).get(DeviceOverride::RenderScale), std::optional<float>(0.85f))
        << "a value that was the default, written by hand";
    EXPECT_FALSE(old.thermalResponse[(size_t)DevicePlatformGroup::Mobile]);
    EXPECT_TRUE(old.thermalResponse[(size_t)DevicePlatformGroup::Desktop]);
    EXPECT_EQ(old.lowMemoryMips, 0);
    DeviceSettings back;
    ASSERT_TRUE(DeviceSettings::fromJson(old.toJson(), back, error)) << error;
    EXPECT_EQ(back, old);
}

// The Recommended tiers (R3): Low halves, Low shadows, LOD Bias 0.5, no volumetrics or SSAO; Medium
// 0.85; High and Ultra are the project's values
TEST_F(QualityResolverTest, RecommendedTiers){
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);

    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.5f);
    EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::HIGH), ShadowTier::LOW);
    EXPECT_FLOAT_EQ(QualityResolver::lodBias(), 0.5f);
    EXPECT_FALSE(QualityResolver::ssao(true));
    EXPECT_EQ(QualityResolver::volumetrics(AtmosphereQuality::MEDIUM), AtmosphereQuality::OFF);
    // empty cells inherit
    EXPECT_TRUE(QualityResolver::bloom(true));
    EXPECT_EQ(QualityResolver::msaaSamples(4), 4);

    QualityResolver::setTier(DeviceTier::Medium);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f);
    EXPECT_TRUE(QualityResolver::ssao(true));
    EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::HIGH), ShadowTier::HIGH);

    for (DeviceTier tier : {DeviceTier::High, DeviceTier::Ultra}){
        QualityResolver::setTier(tier);
        EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 1.0f);
        EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::ULTRA), ShadowTier::ULTRA);
        EXPECT_TRUE(QualityResolver::ssao(true));
        EXPECT_FLOAT_EQ(QualityResolver::lodBias(), 1.0f);
        const std::vector<AppliedDeviceOverride> applied = QualityResolver::getAppliedOverrides();
        ASSERT_EQ(applied.size(), 3u) << "the automatic choices at their best, no cut";
        EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::LightingQuality), 2);
        EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::ContactShadows), 2);
        EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::TitleArtQuality), 2);
        EXPECT_FALSE(QualityResolver::automaticChoice(DeviceOverride::VfxQuality).has_value());
    }
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::LightingQuality), 0);
    EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::ContactShadows), 0);
    EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::TitleArtQuality), 0);
    EXPECT_EQ(QualityResolver::automaticChoice(DeviceOverride::VfxQuality), 0);
}

// What Recommended writes, and the defaults were before format 3, only lowers: a project without it
// draws no value worse than it did, on any tier, family or thermal state
TEST_F(QualityResolverTest, RecommendedRaisesNothing){
    const auto values = [](){
        return std::vector<float>{
            QualityResolver::renderScale(1.0f), QualityResolver::renderScale(0.6f), (float)QualityResolver::msaaSamples(4),
            (float)(int)QualityResolver::shadowTier(ShadowTier::ULTRA), (float)(int)QualityResolver::shadowTier(ShadowTier::LOW),
            QualityResolver::shadowDistance(500.0f), QualityResolver::lodBias(), QualityResolver::shadowLodBias(),
            (float)(int)QualityResolver::litQuality(LitQuality::HIGH), -(float)QualityResolver::textureQuality(0),
            QualityResolver::springBones() ? 1.0f : 0.0f, QualityResolver::bloom(true) ? 1.0f : 0.0f,
            QualityResolver::ssao(true) ? 1.0f : 0.0f, (float)QualityResolver::ssaoQuality(2), (float)QualityResolver::ssaoQuality(0),
            (float)QualityResolver::cavityWorldSamples(16), (float)QualityResolver::cavityWorldSamples(4),
            (float)(int)QualityResolver::volumetrics(AtmosphereQuality::HIGH), (float)QualityResolver::targetFrameRate(120),
            (float)QualityResolver::maxPixelLights(16), (float)QualityResolver::particleBudget(100000u),
            (float)QualityResolver::maxDecals(1024u), QualityResolver::simulationDistanceScale()};
    };
    for (DevicePlatformGroup group : {DevicePlatformGroup::Desktop, DevicePlatformGroup::Mobile, DevicePlatformGroup::Web}){
        for (DeviceTier tier : {DeviceTier::Low, DeviceTier::Medium, DeviceTier::High, DeviceTier::Ultra}){
            for (ThermalState state : {ThermalState::Nominal, ThermalState::Serious, ThermalState::Critical}){
                QualityResolver::reset();
                QualityResolver::setPlatformGroup(group);
                QualityResolver::setTier(tier);
                QualityResolver::forceThermalResponse(state);
                const std::vector<float> without = values();
                QualityResolver::setSettings(recommended());
                const std::vector<float> with = values();
                for (size_t i = 0; i < with.size(); i++)
                    EXPECT_LE(with[i], without[i]) << "value " << i << ", " << DeviceNames::group(group) << " " << DeviceNames::tier(tier)
                                                   << " " << DeviceNames::thermal(state);
            }
        }
    }
}

// The order of docs/device-tiers.md: what the project gives the platform first, then the tier's cell,
// which only lowers it. Every cell, with one below the project's value and one above
TEST_F(QualityResolverTest, ACellNeverRaisesTheProjectsValue){
    struct Case {
        DeviceOverride field;
        std::function<double()> now;
        float below;
        double lowered;
        std::optional<float> above;   // none: the cell only turns off
        double project;
    };
    const std::vector<Case> cases = {
        {DeviceOverride::RenderScale, [](){ return (double)QualityResolver::renderScale(0.75f); }, 0.5f, 0.5, 1.0f, 0.75},
        {DeviceOverride::MsaaSamples, [](){ return (double)QualityResolver::msaaSamples(2); }, 1.0f, 1, 4.0f, 2},
        {DeviceOverride::ShadowQuality, [](){ return (double)(int)QualityResolver::shadowTier(ShadowTier::MEDIUM); }, 0.0f, 0, 3.0f, 1},
        {DeviceOverride::ShadowDistance, [](){ return (double)QualityResolver::shadowDistance(60.0f); }, 40.0f, 40, 100.0f, 60},
        {DeviceOverride::LodBias, [](){ return (double)QualityResolver::lodBias(); }, 0.5f, 1, 1.0f, 2},
        {DeviceOverride::ShadowLodBias, [](){ return (double)QualityResolver::shadowLodBias(); }, 0.5f, 1, 1.0f, 2},
        {DeviceOverride::LitQuality, [](){ return (double)(int)QualityResolver::litQuality(LitQuality::HIGH); }, 0.0f, 0, 1.0f, 1},
        {DeviceOverride::TextureQuality, [](){ return (double)QualityResolver::textureQuality(1); }, 2.0f, 2, 0.0f, 1},
        {DeviceOverride::Bloom, [](){ return QualityResolver::bloom(true) ? 1.0 : 0.0; }, 0.0f, 0, std::nullopt, 1},
        {DeviceOverride::SSAO, [](){ return QualityResolver::ssao(true) ? 1.0 : 0.0; }, 0.0f, 0, std::nullopt, 1},
        {DeviceOverride::Volumetrics, [](){ return (double)(int)QualityResolver::volumetrics(AtmosphereQuality::LOW); }, 0.0f,
            (double)(int)AtmosphereQuality::OFF, std::nullopt, (double)(int)AtmosphereQuality::LOW},
        {DeviceOverride::TargetFrameRate, [](){ return (double)QualityResolver::targetFrameRate(60); }, 30.0f, 30, 120.0f, 60},
        {DeviceOverride::MaxPixelLights, [](){ return (double)QualityResolver::maxPixelLights(6); }, 4.0f, 4, 8.0f, 6},
        {DeviceOverride::ParticleBudget, [](){ return (double)QualityResolver::particleBudget(65536u); }, 5000.0f, 5000, 100000.0f, 65536},
        {DeviceOverride::Cavity, [](){ return (double)QualityResolver::cavityWorldSamples(8); }, 4.0f, 4, 16.0f, 8},
        {DeviceOverride::SimulationDistance, [](){ return (double)QualityResolver::simulationDistanceScale(); }, 0.5f, 0.5, 1.0f, 1},
        {DeviceOverride::SpringBones, [](){ return QualityResolver::springBones() ? 1.0 : 0.0; }, 0.0f, 0, std::nullopt, 1},
        {DeviceOverride::MaxDecals, [](){ return (double)QualityResolver::maxDecals(256u); }, 64.0f, 64, 1024.0f, 256},
        {DeviceOverride::SSAOQuality, [](){ return (double)QualityResolver::ssaoQuality(1); }, 0.0f, 0, 2.0f, 1},
    };
    ASSERT_EQ(cases.size(), 19u) << "the cells this order was agreed for";
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    for (const Case& c : cases){
        const char* name = DeviceOverrides::info(c.field).key;
        auto with = [&c](std::optional<float> cell){
            DeviceSettings settings;
            settings.lodBias = settings.shadowLodBias = 2.0f;
            settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low) = DeviceTierOverrides();
            settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(c.field, cell);
            QualityResolver::setSettings(settings);
            QualityResolver::setTier(DeviceTier::Low);
            return c.now();
        };
        EXPECT_DOUBLE_EQ(with(std::nullopt), c.project) << name << " inherits";
        EXPECT_DOUBLE_EQ(with(c.below), c.lowered) << name << " lowers";
        if (c.above) {
            EXPECT_DOUBLE_EQ(with(c.above), c.project) << name << " does not raise";
        }
    }
}

// a tier caps (never raises), Texture Quality drops at least, the LOD biases multiply
TEST_F(QualityResolverTest, CellsCapAndInherit){
    DeviceSettings settings;
    settings.lodBias = 2.0f;
    DeviceTierOverrides& high = settings.tier(DevicePlatformGroup::Desktop, DeviceTier::High);
    high.set(DeviceOverride::RenderScale, 0.75f);
    high.set(DeviceOverride::MsaaSamples, 2.0f);
    high.set(DeviceOverride::ShadowDistance, 40.0f);
    high.set(DeviceOverride::LodBias, 0.5f);
    high.set(DeviceOverride::TextureQuality, 1.0f);
    high.set(DeviceOverride::TargetFrameRate, 60.0f);
    high.set(DeviceOverride::MaxPixelLights, 4.0f);
    high.set(DeviceOverride::ParticleBudget, 5000.0f);
    high.set(DeviceOverride::LitQuality, 0.0f);
    high.set(DeviceOverride::Bloom, 0.0f);
    QualityResolver::setSettings(settings);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Desktop);
    QualityResolver::setTier(DeviceTier::High);

    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.75f);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(0.6f), 0.6f) << "a cap never raises the scene's value";
    EXPECT_EQ(QualityResolver::msaaSamples(4), 2);
    EXPECT_EQ(QualityResolver::msaaSamples(1), 1);
    EXPECT_FLOAT_EQ(QualityResolver::shadowDistance(150.0f), 40.0f);
    EXPECT_FLOAT_EQ(QualityResolver::shadowDistance(20.0f), 20.0f);
    EXPECT_FLOAT_EQ(QualityResolver::lodBias(), 1.0f);
    EXPECT_EQ(QualityResolver::textureQuality(0), 1);
    EXPECT_EQ(QualityResolver::textureQuality(2), 2);
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), 60);
    EXPECT_EQ(QualityResolver::targetFrameRate(120), 60);
    EXPECT_EQ(QualityResolver::targetFrameRate(30), 30);
    EXPECT_EQ(QualityResolver::maxPixelLights(8), 4);
    EXPECT_EQ(QualityResolver::particleBudget(65536u), 5000u);
    EXPECT_EQ(QualityResolver::litQuality(LitQuality::HIGH), LitQuality::STANDARD);
    EXPECT_FALSE(QualityResolver::bloom(true));
    EXPECT_FALSE(QualityResolver::bloom(false));
    // the cells not set inherit
    EXPECT_TRUE(QualityResolver::ssao(true));
    EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::ULTRA), ShadowTier::ULTRA);
    // another group's table does not apply
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Web);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 1.0f);
}

TEST_F(QualityResolverTest, RevisionGoesUpOnChangesOnly){
    const uint32_t start = QualityResolver::getRevision();
    QualityResolver::setTier(std::nullopt);
    QualityResolver::setSettings(DeviceSettings());
    EXPECT_EQ(QualityResolver::getRevision(), start) << "nothing changed";
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_GT(QualityResolver::getRevision(), start);
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    const uint32_t cool = QualityResolver::getRevision();
    QualityResolver::setThermalState(ThermalState::Serious);
    EXPECT_GT(QualityResolver::getRevision(), cool) << "a response that is on";
}

// R6 and AC2: Serious lowers the scale by 20 % and caps at 30 fps, Critical adds the tier below's
// shadows and post-processing, recovery after 30 s per state (hysteresis), on a simulated clock
TEST_F(QualityResolverTest, ThermalStepsAndRecovery){
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    QualityResolver::setTier(DeviceTier::Medium);

    QualityResolver::setThermalState(ThermalState::Fair);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Fair);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f) << "Fair changes nothing";

    QualityResolver::setThermalState(ThermalState::Serious);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f * 0.8f);
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), 30);
    EXPECT_EQ(QualityResolver::targetFrameRate(60), 30);
    EXPECT_EQ(QualityResolver::targetFrameRate(24), 24) << "a target at or below 30 stays";
    EXPECT_TRUE(QualityResolver::ssao(true)) << "Serious keeps the shadows and post-processing";

    QualityResolver::setThermalState(ThermalState::Critical);
    // Low's cells for shadows and post-processing, Medium's for the rest
    EXPECT_FALSE(QualityResolver::ssao(true));
    EXPECT_EQ(QualityResolver::volumetrics(AtmosphereQuality::HIGH), AtmosphereQuality::OFF);
    EXPECT_EQ(QualityResolver::shadowTier(ShadowTier::HIGH), ShadowTier::LOW);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f * 0.8f) << "the render scale is Medium's, scaled";
    EXPECT_FLOAT_EQ(QualityResolver::lodBias(), 1.0f) << "LOD Bias is content: Critical leaves it";

    // the device cools down: nothing changes for 30 s, then one state a step
    QualityResolver::setThermalState(ThermalState::Nominal);
    for (int i = 0; i < 29; i++)
        QualityResolver::update(1.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Critical);
    EXPECT_NEAR(QualityResolver::getRecoverySeconds(), 1.0, 1e-6);
    QualityResolver::update(1.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Serious);
    EXPECT_TRUE(QualityResolver::ssao(true));
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), 30);

    // heating up again resets the clock (hysteresis); the step up is immediate
    QualityResolver::update(20.0);
    QualityResolver::setThermalState(ThermalState::Serious);
    QualityResolver::setThermalState(ThermalState::Nominal);
    QualityResolver::update(20.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Serious) << "20 s since it cooled again";
    QualityResolver::update(10.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Fair);
    QualityResolver::update(30.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Nominal);
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), -1);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f);
}

// What a hot device does is the project's: each state its own scale, frame cap and lower tier, and the wait
TEST_F(QualityResolverTest, ThermalStepsAreTheProjects){
    DeviceSettings settings = recommended();
    settings.thermalSerious = {0, 45, true};
    settings.thermalCritical = {70, 0, false};
    settings.recoverySeconds = 5.0f;
    QualityResolver::setSettings(settings);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    QualityResolver::setTier(DeviceTier::Medium);

    QualityResolver::setThermalState(ThermalState::Serious);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f) << "0: unchanged";
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), 45);
    EXPECT_EQ(QualityResolver::frameRateCap(), 45);
    EXPECT_FALSE(QualityResolver::ssao(true)) << "Low's cells at Serious";
    QualityResolver::setThermalState(ThermalState::Critical);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.85f * 0.7f);
    EXPECT_EQ(QualityResolver::targetFrameRate(-1), -1) << "0: no cap";
    EXPECT_EQ(QualityResolver::frameRateCap(), 0);
    EXPECT_TRUE(QualityResolver::ssao(true));

    QualityResolver::setThermalState(ThermalState::Nominal);
    EXPECT_NEAR(QualityResolver::getRecoverySeconds(), 5.0, 1e-6);
    QualityResolver::update(5.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Serious);
}

// The developer's percentages are free down to a tenth; heat stops at the project's Lowest Render Scale
TEST_F(QualityResolverTest, RenderScalesUnderHalf){
    DeviceSettings settings = recommended();
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Medium).set(DeviceOverride::RenderScale, 0.2f);
    QualityResolver::setSettings(settings);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    QualityResolver::setTier(DeviceTier::Medium);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.2f);
    QualityResolver::setThermalState(ThermalState::Serious);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.2f) << "already under Lowest Render Scale: kept, not raised";
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.5f) << "a hot Low device stays at half, as it always did";
    settings.thermalMinRenderScale = 10;
    settings.thermalSerious.renderScale = 20;
    QualityResolver::setSettings(settings);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.1f);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(0.3f), MIN_RENDER_SCALE);
    std::string error;
    EXPECT_TRUE(DeviceOverrides::validate(DeviceOverride::RenderScale, 0.1f, error)) << error;
    EXPECT_FALSE(DeviceOverrides::validate(DeviceOverride::RenderScale, 0.05f, error));
}

// A size over 8192, or over the device's largest texture, shrinks on both axes: cut on one, the picture
// would be squeezed
TEST_F(QualityResolverTest, FixedResolutionKeepsItsShapeAtTheLimit){
    struct Case { FixedResolution asked; int deviceLimit; unsigned int width, height; };
    for (const Case& c : {Case{{0, 8192, false}, 0, 8192, 3511}, Case{{0, 8192, false}, 16384, 8192, 3511},
                          Case{{16384, 9216, false}, 16384, 8192, 4608}, Case{{3840, 2160, false}, 2048, 2048, 1152},
                          Case{{2160, 3840, false}, 2048, 1152, 2048}, Case{{8000, 1, false}, 2048, 2048, 1},
                          Case{{2048, 2048, false}, 2048, 2048, 2048}, Case{{640, 360, false}, 4096, 640, 360}}){
        unsigned int width = 0, height = 0;
        SCOPED_TRACE(std::to_string(c.asked.width) + " x " + std::to_string(c.asked.height) + " on " + std::to_string(c.deviceLimit));
        ASSERT_TRUE(c.asked.resolve(2520.0f, 1080.0f, c.deviceLimit, width, height));
        EXPECT_EQ(width, c.width);
        EXPECT_EQ(height, c.height);
    }
}

// The project's Fixed Resolution: off by default, the same pixels on every tier and at every heat, a
// script's choice for the rest of the run
TEST_F(QualityResolverTest, FixedResolution){
    unsigned int width = 0, height = 0;
    bool nearest = false;
    EXPECT_FALSE(QualityResolver::fixedResolution(2400.0f, 1080.0f, width, height, nearest)) << "off by default";

    DeviceSettings settings = recommended();
    settings.fixedResolution = {0, 720, true};
    QualityResolver::setSettings(settings);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    for (const DeviceTier tier : {DeviceTier::Low, DeviceTier::Ultra}){
        QualityResolver::setTier(tier);
        for (const ThermalState state : {ThermalState::Nominal, ThermalState::Critical}){
            QualityResolver::setThermalState(state);
            ASSERT_TRUE(QualityResolver::fixedResolution(2400.0f, 1080.0f, width, height, nearest));
            EXPECT_EQ(width, 1600u) << "as wide as the view's shape asks for";
            EXPECT_EQ(height, 720u);
            EXPECT_TRUE(nearest);
        }
    }
    settings.fixedResolution = {640, 360, false};
    QualityResolver::setSettings(settings);
    ASSERT_TRUE(QualityResolver::fixedResolution(2400.0f, 1080.0f, width, height, nearest));
    EXPECT_EQ(width, 640u);
    EXPECT_EQ(height, 360u);
    EXPECT_FALSE(nearest);

    Device::setFixedResolution(0, 540);
    ASSERT_TRUE(QualityResolver::fixedResolution(1920.0f, 1080.0f, width, height, nearest));
    EXPECT_EQ(width, 960u);
    Device::setFixedResolution(0, 0);
    EXPECT_FALSE(QualityResolver::fixedResolution(1920.0f, 1080.0f, width, height, nearest)) << "a menu's Native";
    Device::resetFixedResolution();
    ASSERT_TRUE(QualityResolver::fixedResolution(1920.0f, 1080.0f, width, height, nearest));
    EXPECT_EQ(width, 640u);
    Device::setFixedResolution(0, 540);
    Device::resetSession();
    ASSERT_TRUE(QualityResolver::fixedResolution(1920.0f, 1080.0f, width, height, nearest));
    EXPECT_EQ(width, 640u) << "Play and Stop start from the project's";

    DeviceSettings read;
    std::string error;
    settings.fixedResolution = {0, 720, true};
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), read, error)) << error;
    EXPECT_EQ(read, settings);
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"fixed_resolution": {"height": -1}})", read, error));
    EXPECT_NE(error.find("fixed_resolution.height"), std::string::npos) << error;
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"fixed_resolution": {"filter": "cubic"}})", read, error));
}

TEST_F(QualityResolverTest, ThermalStepsRoundTrip){
    EXPECT_EQ(DeviceSettings().toJson(), "{}");
    DeviceSettings settings;
    settings.thermalSerious.renderScale = 0;
    settings.thermalCritical = {50, 20, false};
    settings.recoverySeconds = 12.5f;
    settings.thermalMinRenderScale = 30;
    DeviceSettings read;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), read, error)) << error;
    EXPECT_EQ(read, settings);
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"thermal_serious": {"render_scale": 5}})", read, error));
    EXPECT_NE(error.find("render_scale"), std::string::npos) << error;
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"thermal_critical": {"max_frame_rate": -1}})", read, error));
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"recovery_seconds": -1})", read, error));
}

TEST_F(QualityResolverTest, ThermalResponseFollowsTheGroupsSetting){
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Desktop);
    QualityResolver::setThermalState(ThermalState::Serious);
    EXPECT_EQ(QualityResolver::getReportedThermalState(), ThermalState::Serious);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Nominal) << "desktop: off";
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 1.0f);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Serious) << "mobile: on, whatever was reported before";
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.8f);
}

TEST_F(QualityResolverTest, MemoryPressureDropsTheProjectsMips){
    const uint32_t revision = QualityResolver::getRevision();
    QualityResolver::addMemoryPressure();
    EXPECT_EQ(QualityResolver::textureQuality(0), 0) << "off by default";
    EXPECT_EQ(QualityResolver::getRevision(), revision);

    QualityResolver::setSettings(recommended());
    QualityResolver::addMemoryPressure();
    EXPECT_EQ(QualityResolver::textureQuality(0), 1);
    EXPECT_EQ(QualityResolver::textureQuality(3), 3);
    QualityResolver::addMemoryPressure();
    EXPECT_EQ(QualityResolver::getMemoryDrop(), 1) << "at most the project's";

    DeviceSettings two = recommended();
    two.lowMemoryMips = 2;
    QualityResolver::setSettings(two);
    QualityResolver::addMemoryPressure();
    EXPECT_EQ(QualityResolver::textureQuality(0), 2);
    QualityResolver::setSettings(DeviceSettings());
    EXPECT_EQ(QualityResolver::textureQuality(0), 0) << "turned off, the textures come back";
    QualityResolver::setSettings(two);
    QualityResolver::addMemoryPressure();
    QualityResolver::resetResponse();
    EXPECT_EQ(QualityResolver::textureQuality(0), 0);
}

// The mips come back one per Recovery Time without a warning; another warning starts the wait again
TEST_F(QualityResolverTest, TheMipsComeBackAfterTheRecoveryTime){
    DeviceSettings settings;
    settings.lowMemoryMips = 2;
    settings.recoverySeconds = 10.0f;
    QualityResolver::setSettings(settings);
    QualityResolver::addMemoryPressure();
    QualityResolver::update(9.0);
    QualityResolver::addMemoryPressure();
    QualityResolver::update(9.0);
    EXPECT_EQ(QualityResolver::textureQuality(0), 2);
    QualityResolver::addMemoryPressure();
    QualityResolver::update(9.0);
    EXPECT_EQ(QualityResolver::textureQuality(0), 2) << "a warning at the lowest quality starts the wait again too";
    QualityResolver::update(1.0);
    EXPECT_EQ(QualityResolver::textureQuality(0), 1);
    QualityResolver::update(10.0);
    EXPECT_EQ(QualityResolver::textureQuality(0), 0);
    const uint32_t revision = QualityResolver::getRevision();
    QualityResolver::update(100.0);
    EXPECT_EQ(QualityResolver::getRevision(), revision);
}

// A game that needs the memory gets the next warning when its mip comes back: the mip stays away then, so
// the textures do not change every Recovery Time for the rest of the run
TEST_F(QualityResolverTest, AWarningAfterAMipCameBackKeepsItAway){
    DeviceSettings settings;
    settings.lowMemoryMips = 2;
    settings.recoverySeconds = 10.0f;
    QualityResolver::setSettings(settings);
    const auto warnAndWait = [](double seconds) {
        QualityResolver::addMemoryPressure();
        QualityResolver::update(seconds);
        return QualityResolver::textureQuality(0);
    };
    EXPECT_EQ(warnAndWait(10.0), 0) << "the first warning's mip comes back";
    EXPECT_EQ(warnAndWait(10.0), 1) << "a warning after that: it stays away";
    QualityResolver::update(1000.0);
    EXPECT_EQ(QualityResolver::textureQuality(0), 1);
    // the second mip has its own try, above the one that stays
    EXPECT_EQ(warnAndWait(10.0), 1);
    EXPECT_EQ(warnAndWait(10.0), 2);
    const uint32_t revision = QualityResolver::getRevision();
    for (int i = 0; i < 5; i++) EXPECT_EQ(warnAndWait(1000.0), 2);
    EXPECT_EQ(QualityResolver::getRevision(), revision) << "nothing changes any more";
    // a lower limit is the project's word; the next run starts afresh, also after a run whose mip had come back
    settings.lowMemoryMips = 1;
    QualityResolver::setSettings(settings);
    EXPECT_EQ(QualityResolver::textureQuality(0), 1);
    QualityResolver::resetResponse();
    EXPECT_EQ(warnAndWait(10.0), 0);
    QualityResolver::resetResponse();
    EXPECT_EQ(warnAndWait(10.0), 0);
}

// AC6: the platform glue's entry points, from another thread, reach the response and the events
// on the next Device::update (the main thread's frame)
TEST_F(QualityResolverTest, PlatformSignalsReachTheResponse){
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    std::vector<int> states;
    int lowMemory = 0;
    Device::onThermalStateChanged.add("test_thermal", [&states](int state) { states.push_back(state); });
    Device::onLowMemory.add("test_low_memory", [&lowMemory]() { lowMemory++; });

    std::thread platform([](){
        Device::reportThermalState(ThermalState::Critical);
        Device::reportLowMemory();
        Device::reportLowMemory();
    });
    platform.join();
    EXPECT_TRUE(states.empty()) << "nothing happens off the main thread";
    Device::update(1.0 / 60.0);
    ASSERT_EQ(states.size(), 1u);
    EXPECT_EQ(states[0], (int)ThermalState::Critical);
    EXPECT_EQ(Device::getThermalState(), ThermalState::Critical);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Critical);
    EXPECT_EQ(lowMemory, 1) << "warnings of one frame are one response";
    EXPECT_EQ(Device::getLowMemoryCount(), 1);
    EXPECT_EQ(QualityResolver::getMemoryDrop(), 1);

    Device::reportThermalState(ThermalState::Nominal);
    Device::update(1.0);
    ASSERT_EQ(states.size(), 2u);
    EXPECT_EQ(states[1], (int)ThermalState::Nominal);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Critical) << "the response waits 30 s";
    for (int i = 0; i < 31; i++)
        Device::update(1.0);
    EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Serious);
}

// the simulation (the editor's Game view) wins over the device; Play stop ends it
TEST_F(QualityResolverTest, SimulationAndSetTier){
    DeviceDetection detection;
    detection.detected = true;
    detection.tier = DeviceTier::High;
    Device::setDetection(detection);
    EXPECT_FALSE(Device::isTierApplied()) << "not configured: the editor applies no detected tier";
    Device::setTier(DeviceTier::Medium);
    EXPECT_EQ(QualityResolver::getTier(), DeviceTier::Medium);
    DeviceSimulation simulation;
    simulation.tier = DeviceTier::Low;
    simulation.platform = Platform::Web;
    simulation.thermal = ThermalState::Serious;
    Device::setSimulation(simulation);
    Device::update(0.0);
    EXPECT_EQ(Device::getTier(), DeviceTier::Low);
    EXPECT_EQ(QualityResolver::getPlatformGroup(), DevicePlatformGroup::Web);
    EXPECT_EQ(Device::getThermalState(), ThermalState::Serious);
    Device::resetSession();
    EXPECT_FALSE(Device::isTierApplied());
    EXPECT_EQ(Device::getTier(), DeviceTier::High);
    EXPECT_EQ(Device::getThermalState(), ThermalState::Nominal);
}

// R13 and the codec of main.cpp and game.json: only what differs is written, a missing key keeps
// its default
TEST_F(QualityResolverTest, SettingsJsonRoundTrip){
    EXPECT_EQ(DeviceSettings().toJson(), "{}");
    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::RenderScale, 0.5f);
    settings.tier(DevicePlatformGroup::Web, DeviceTier::High).set(DeviceOverride::TargetFrameRate, 30.0f);
    settings.lodBias = 0.75f;
    settings.thermalResponse[0] = true;
    settings.uploadBudgetMB[2] = 4;
    DeviceSettings back;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), back, error)) << error;
    EXPECT_EQ(back, settings);
    EXPECT_TRUE(back.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).get(DeviceOverride::RenderScale).has_value());
    EXPECT_FALSE(back.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).get(DeviceOverride::RenderScale).has_value());

    EXPECT_FALSE(DeviceSettings::fromJson("{\"tiers\": {\"mobile\": {\"low\": {\"render_scale\": 3}}}}", back, error));
    EXPECT_FALSE(DeviceSettings::fromJson("{\"tiers\": {\"mobile\": {\"low\": {\"ssao\": true}}}}", back, error));
    EXPECT_FALSE(DeviceSettings::fromJson("{\"upload_budget_mb\": {\"web\": 0}}", back, error));
    // a newer player's cell is ignored
    ASSERT_TRUE(DeviceSettings::fromJson("{\"tiers\": {\"mobile\": {\"low\": {\"future_cell\": 1}}}}", back, error)) << error;
    EXPECT_EQ(back, DeviceSettings());
}

// #603: Project Settings > Quality > Forced Tier, per platform group: an optional key, a player
// uses it instead of the detected tier; a simulated or set tier still wins, the editor applies none
TEST_F(QualityResolverTest, ForcedTier){
    DeviceSettings settings;
    settings.forcedTier[(size_t)DevicePlatformGroup::Mobile] = DeviceTier::Low;
    EXPECT_EQ(settings.toJson(), "{\"forced_tier\":{\"mobile\":\"low\"}}");
    DeviceSettings back;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), back, error)) << error;
    EXPECT_EQ(back, settings);
    EXPECT_NE(back, DeviceSettings());
    EXPECT_FALSE(back.forcedTier[(size_t)DevicePlatformGroup::Desktop].has_value());
    EXPECT_FALSE(DeviceSettings::fromJson("{\"forced_tier\": {\"mobile\": \"potato\"}}", back, error));
    ASSERT_TRUE(DeviceSettings::fromJson("{\"forced_tier\": {\"mobile\": null}}", back, error)) << error;
    EXPECT_EQ(back, DeviceSettings());

    DeviceDetection detection;
    detection.detected = true;
    detection.tier = DeviceTier::Ultra;
    const std::optional<DeviceTier> none;
    EXPECT_EQ(Device::pickTier(none, none, true, DeviceTier::Low, detection), DeviceTier::Low) << "a player: forced over detected";
    EXPECT_EQ(Device::pickTier(none, none, true, none, detection), DeviceTier::Ultra) << "no forced tier: the detected one";
    EXPECT_EQ(Device::pickTier(none, none, true, DeviceTier::Low, DeviceDetection()), DeviceTier::Low) << "before detection too";
    EXPECT_EQ(Device::pickTier(none, DeviceTier::High, true, DeviceTier::Low, detection), DeviceTier::High) << "Device.setTier wins";
    EXPECT_EQ(Device::pickTier(DeviceTier::Medium, DeviceTier::High, true, DeviceTier::Low, detection), DeviceTier::Medium) << "the simulation wins";
    EXPECT_EQ(Device::pickTier(none, none, false, DeviceTier::Low, detection), none) << "the editor applies no tier by itself";
}

// culling-group-and-simulation-distance R16: recommended Low 0.6, Medium 0.8, High and Ultra 1; a
// project cell wins and is kept in 0.25..1; never a thermal step's
TEST_F(QualityResolverTest, SimulationDistanceCell){
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 1.0f) << "no tier applied";
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 0.6f);
    QualityResolver::setTier(DeviceTier::Medium);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 0.8f);
    QualityResolver::setTier(DeviceTier::High);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 1.0f);
    QualityResolver::setTier(DeviceTier::Ultra);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 1.0f);

    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::SimulationDistance, 0.5f);
    QualityResolver::setSettings(settings);
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 0.5f);
    QualityResolver::forceThermalResponse(ThermalState::Critical);
    EXPECT_FLOAT_EQ(QualityResolver::simulationDistanceScale(), 0.5f) << "not thermal-adjusted";
    QualityResolver::forceThermalResponse(ThermalState::Nominal);

    std::string error;
    float value = 0.0f;
    EXPECT_FALSE(DeviceOverrides::validate(DeviceOverride::SimulationDistance, 0.1f, error));
    EXPECT_FALSE(DeviceOverrides::validate(DeviceOverride::SimulationDistance, 1.5f, error));
    EXPECT_TRUE(DeviceOverrides::parse(DeviceOverride::SimulationDistance, "0.25", value, error)) << error;
    EXPECT_STREQ(DeviceOverrides::info(DeviceOverride::SimulationDistance).key, "simulation_distance");
    EXPECT_STREQ(DeviceOverrides::info(DeviceOverride::SimulationDistance).label, "Simulation Distance");
}

// R37: a tier JSON written before the cell existed loads without it; the defaults write nothing
TEST_F(QualityResolverTest, OldTierJsonLoads){
    DeviceSettings back;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson("{\"tiers\": {\"mobile\": {\"low\": {\"render_scale\": 0.6}}}}", back, error)) << error;
    EXPECT_FALSE(back.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).get(DeviceOverride::SimulationDistance).has_value());
    EXPECT_FALSE(back.tier(DevicePlatformGroup::Desktop, DeviceTier::Medium).get(DeviceOverride::SimulationDistance).has_value());
    EXPECT_FALSE(back.tier(DevicePlatformGroup::Web, DeviceTier::High).get(DeviceOverride::SimulationDistance).has_value());
    EXPECT_EQ(DeviceSettings().toJson().find("simulation_distance"), std::string::npos);
    DeviceSettings changed;
    changed.tier(DevicePlatformGroup::Web, DeviceTier::High).set(DeviceOverride::SimulationDistance, 0.7f);
    EXPECT_NE(changed.toJson().find("\"simulation_distance\""), std::string::npos);
}

TEST_F(QualityResolverTest, CortaoQualityCappedIndependentlyOfSsaoSwitch){
    EXPECT_EQ(QualityResolver::ssaoQuality(-1), 0);
    EXPECT_EQ(QualityResolver::ssaoQuality(3), 2);
    QualityResolver::setSettings(recommended());
    for (DevicePlatformGroup group : {DevicePlatformGroup::Desktop, DevicePlatformGroup::Mobile, DevicePlatformGroup::Web}){
        QualityResolver::setPlatformGroup(group);
        QualityResolver::setTier(DeviceTier::Low);
        EXPECT_FALSE(QualityResolver::ssao(true));
        EXPECT_EQ(QualityResolver::ssaoQuality(2), 0);
        QualityResolver::setTier(DeviceTier::Medium);
        EXPECT_TRUE(QualityResolver::ssao(true));
        EXPECT_FALSE(QualityResolver::ssao(false));
        EXPECT_EQ(QualityResolver::ssaoQuality(2), 1);
        EXPECT_EQ(QualityResolver::ssaoQuality(0), 0) << "a cap never raises quality";
        for (DeviceTier tier : {DeviceTier::High, DeviceTier::Ultra}){
            QualityResolver::setTier(tier);
            EXPECT_EQ(QualityResolver::ssaoQuality(2), 2);
        }
    }

    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    QualityResolver::setTier(DeviceTier::High);
    QualityResolver::forceThermalResponse(ThermalState::Serious);
    EXPECT_EQ(QualityResolver::ssaoQuality(2), 2);
    QualityResolver::forceThermalResponse(ThermalState::Critical);
    EXPECT_EQ(QualityResolver::ssaoQuality(2), 1) << "Critical applies Medium's cap";
    QualityResolver::setTier(DeviceTier::Medium);
    EXPECT_FALSE(QualityResolver::ssao(true)) << "Critical applies Low's SSAO Off";
    DeviceSettings settings = recommended();
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::SSAO, std::nullopt);
    QualityResolver::setSettings(settings);
    EXPECT_TRUE(QualityResolver::ssao(true));
    EXPECT_EQ(QualityResolver::ssaoQuality(2), 0);
    QualityResolver::resetResponse();
    EXPECT_EQ(QualityResolver::ssaoQuality(2), 1);
}

TEST_F(QualityResolverTest, CortaoQualityCellRoundTrips){
    DeviceSettings settings = recommended();
    std::string error;
    DeviceTierOverrides& low = settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low);
    EXPECT_EQ(low.get(DeviceOverride::SSAOQuality), std::optional<float>(0.0f));
    EXPECT_EQ(settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Medium).get(DeviceOverride::SSAOQuality), std::optional<float>(1.0f));
    low.set(DeviceOverride::SSAOQuality, std::nullopt);
    settings.tier(DevicePlatformGroup::Web, DeviceTier::High).set(DeviceOverride::SSAOQuality, 1.0f);
    DeviceSettings back;
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), back, error)) << error;
    EXPECT_EQ(settings, back);
    QualityResolver::setSettings(back);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_EQ(QualityResolver::ssaoQuality(2), 2) << "clearing the cap restores scene quality";
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Web);
    QualityResolver::setTier(DeviceTier::High);
    EXPECT_EQ(QualityResolver::ssaoQuality(2), 1) << "the custom web cap applies";
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"tiers":{"mobile":{"high":{"ssao_quality":3}}}})", back, error));
    EXPECT_FALSE(DeviceSettings::fromJson(R"({"tiers":{"mobile":{"high":{"ssao_quality":1.5}}}})", back, error));
}

// S100: Cavity's World samples are as authored on High and Ultra, recommended at most 8 on Medium and
// 4 on Low (a cap: never raised, never off); a Critical thermal step takes the tier below's cap; the
// cell is 4, 8 or 16, and a project saved before it has none
TEST_F(QualityResolverTest, CavitySamplesCappedByTier){
    QualityResolver::setSettings(recommended());
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Mobile);

    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 4);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(8), 4);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(4), 4);
    QualityResolver::setTier(DeviceTier::Medium);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 8);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(8), 8);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(4), 4) << "a cap never raises the scene's value";
    for (DeviceTier tier : {DeviceTier::High, DeviceTier::Ultra}){
        QualityResolver::setTier(tier);
        EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 16);
    }

    QualityResolver::setTier(DeviceTier::High);
    QualityResolver::forceThermalResponse(ThermalState::Critical);
    EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 8) << "Critical: Medium's post-processing cells";
    QualityResolver::resetResponse();
    EXPECT_EQ(QualityResolver::cavityWorldSamples(16), 16);

    float value = 0.0f;
    std::string error;
    EXPECT_FALSE(DeviceOverrides::validate(DeviceOverride::Cavity, 6.0f, error));
    EXPECT_NE(error.find("4, 8 or 16"), std::string::npos) << error;
    EXPECT_TRUE(DeviceOverrides::parse(DeviceOverride::Cavity, "16", value, error)) << error;
    EXPECT_FLOAT_EQ(value, 16.0f);
    DeviceOverride field;
    ASSERT_TRUE(DeviceOverrides::fromKey("cavity_samples", field));
    EXPECT_EQ(field, DeviceOverride::Cavity);

    // the defaults are not written; an older project's table (no cavity_samples) has no cap
    EXPECT_EQ(DeviceSettings().toJson(), "{}");
    DeviceSettings old;
    ASSERT_TRUE(DeviceSettings::fromJson("{\"tiers\": {\"mobile\": {\"low\": {\"render_scale\": 0.6}}}}", old, error)) << error;
    EXPECT_FALSE(old.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).get(DeviceOverride::Cavity).has_value());
    EXPECT_FALSE(DeviceSettings::fromJson("{\"tiers\": {\"web\": {\"high\": {\"cavity_samples\": 12}}}}", old, error));
}

// The editor asks what another device gets (Shader Cost): this thread alone reads it, and nothing is changed
TEST_F(QualityResolverTest, ATargetScopeAnswersForAnotherDeviceOnThisThreadOnly){
    DeviceSettings settings = recommended();
    settings.tier(DevicePlatformGroup::Mobile, DeviceTier::Low).set(DeviceOverride::MaxPixelLights, 2.0f);
    settings.thermalResponse = {true, true, true};
    QualityResolver::setSettings(settings);
    DeviceSimulation simulation;
    simulation.tier = DeviceTier::High;
    simulation.platform = Platform::Windows;
    simulation.thermal = ThermalState::Critical;
    Device::setSimulation(simulation);
    Device::update(0.0);
    const uint32_t revision = QualityResolver::getRevision();
    const float scale = QualityResolver::renderScale(1.0f);
    ASSERT_LT(scale, 1.0f) << "the hot simulated device";

    const auto ask = [&](){
        const QualityTargetScope low(Platform::Android, DeviceTier::Low);
        EXPECT_EQ(Device::getQualityPlatform(), Platform::Android);
        EXPECT_EQ(Device::getTier(), DeviceTier::Low);
        EXPECT_EQ(QualityResolver::getPlatformGroup(), DevicePlatformGroup::Mobile);
        EXPECT_EQ(QualityResolver::maxPixelLights(8), 2) << "the project's own cell";
        EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), 0.5f);
        EXPECT_EQ(QualityResolver::getThermalResponse(), ThermalState::Nominal);
        {
            const QualityTargetScope high(Platform::Android, DeviceTier::High);
            EXPECT_EQ(Device::getTier(), DeviceTier::High);
            EXPECT_EQ(QualityResolver::maxPixelLights(8), 8);
        }
        EXPECT_EQ(Device::getTier(), DeviceTier::Low) << "the outer one again";
        std::thread([&](){
            EXPECT_EQ(Device::getQualityPlatform(), Platform::Windows) << "a job reads the device that draws";
            EXPECT_EQ(Device::getTier(), DeviceTier::High);
            EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), scale);
        }).join();
        throw std::runtime_error("left early");
    };
    EXPECT_THROW(ask(), std::runtime_error);
    EXPECT_EQ(Device::getQualityPlatform(), Platform::Windows);
    EXPECT_EQ(Device::getTier(), DeviceTier::High);
    EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), scale);
    EXPECT_EQ(QualityTargetScope(Platform::Android, DeviceTier::Low, true).currentPlatform(), Platform::Android);
    {
        const QualityTargetScope hot(Platform::Windows, DeviceTier::High, true);
        EXPECT_FLOAT_EQ(QualityResolver::renderScale(1.0f), scale) << "a simulated phone's heat stays";
    }
    EXPECT_EQ(QualityResolver::getRevision(), revision) << "nothing draws again for it";
}

}  // namespace QualityResolverTest_cpp
