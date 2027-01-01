// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The GPU database and detection (spec S56 R1, R2, AC1): renderer strings of every platform map
// to the expected tier through the expected rule, unknown GPUs get the platform's heuristic, and
// the embedded database is the checked-in gpu_tiers.json.

#include "Engine.h"
#include "device/Device.h"
#include "device/GpuTierDatabase.h"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace GpuTierTest_cpp {

using namespace jasperengine;

namespace {

    struct GpuTierCase {
        Platform platform;
        const char* renderer;
        int memoryMB;
        DeviceTier tier;
        const char* kind;
    };

    DeviceDetection detectGpuTier(Platform platform, const std::string& renderer, int memoryMB = 0, int cores = 8){
        DeviceSpecs specs;
        specs.platform = (int)platform;
        specs.gpuName = renderer;
        specs.memoryMB = memoryMB;
        specs.cores = cores;
        return Device::detectTier(specs, GpuTierDatabase::builtIn());
    }

}

TEST(GpuTier, Normalize){
    EXPECT_EQ(GpuTierDatabase::normalize("Adreno (TM) 650"), "adreno 650");
    EXPECT_EQ(GpuTierDatabase::normalize("Mesa Intel(R) UHD Graphics 620 (KBL GT2)"), "mesa intel uhd graphics 620 kbl gt2");
    EXPECT_EQ(GpuTierDatabase::normalize("  NVIDIA GeForce RTX 3060/PCIe/SSE2  "), "nvidia geforce rtx 3060 pcie sse2");
    EXPECT_EQ(GpuTierDatabase::normalize("Mali-G78"), "mali g78");
    EXPECT_EQ(GpuTierDatabase::normalize(""), "");
}

TEST(GpuTier, FamilyPatternsMatchWholeWords){
    EXPECT_TRUE(GpuTierDatabase::familyMatches("adreno 6[0-4]\\d", "adreno 640"));
    EXPECT_FALSE(GpuTierDatabase::familyMatches("adreno 6[0-4]\\d", "adreno 650"));
    // a word end after the pattern: 6401 is not a 6xx
    EXPECT_FALSE(GpuTierDatabase::familyMatches("adreno 6[0-4]\\d", "adreno 6401"));
    // from a word start: "xadreno" is not adreno
    EXPECT_FALSE(GpuTierDatabase::familyMatches("adreno 6\\d\\d", "xadreno 650"));
    EXPECT_TRUE(GpuTierDatabase::familyMatches("mali g7[7-9]", "arm mali g78 mp14"));
    EXPECT_TRUE(GpuTierDatabase::familyMatches("apple m\\d", "apple m4 max"));
    EXPECT_TRUE(GpuTierDatabase::familyMatches("a.c", "abc"));
}

// AC1: the table of the spec, each with the rule that decided it
TEST(GpuTier, RendererStringsMapToTiers){
    const GpuTierCase cases[] = {
        {Platform::Android, "Adreno (TM) 530", 4096, DeviceTier::Low, "name"},
        {Platform::Android, "Adreno (TM) 650", 8192, DeviceTier::Medium, "name"},
        {Platform::Android, "Adreno (TM) 740", 8192, DeviceTier::High, "name"},
        {Platform::Android, "Adreno (TM) 830", 12288, DeviceTier::High, "family"},
        {Platform::Android, "Mali-G52 MC2", 4096, DeviceTier::Low, "name"},
        {Platform::Android, "Mali-G78", 8192, DeviceTier::Medium, "name"},
        {Platform::Android, "PowerVR Rogue GE8320", 3072, DeviceTier::Low, "name"},
        {Platform::Android, "PowerVR B-Series BXM-8-256", 4096, DeviceTier::Low, "family"},
        {Platform::iOS, "Apple A12 GPU", 4096, DeviceTier::Medium, "name"},
        {Platform::iOS, "Apple A15 GPU", 6144, DeviceTier::High, "name"},
        {Platform::MacOS, "Apple M1", 16384, DeviceTier::High, "name"},
        {Platform::Linux, "Mesa Intel(R) UHD Graphics 620 (KBL GT2)", 8192, DeviceTier::Medium, "name"},
        {Platform::Windows, "NVIDIA GeForce RTX 3060", 16384, DeviceTier::High, "name"},
        {Platform::Linux, "NVIDIA GeForce RTX 3060/PCIe/SSE2", 16384, DeviceTier::High, "name"},
        {Platform::Web, "ANGLE (NVIDIA, NVIDIA GeForce RTX 3060 (0x00002487) Direct3D11 vs_5_0 ps_5_0, D3D11)", 8192, DeviceTier::High, "device"},
        {Platform::Web, "ANGLE (Google, Vulkan 1.3.0 (SwiftShader Device (Subzero) (0x0000C0DE)), SwiftShader driver)", 8192, DeviceTier::Low, "family"},
        {Platform::Linux, "llvmpipe (LLVM 15.0.7, 256 bits)", 16384, DeviceTier::Low, "family"},
        {Platform::Windows, "Microsoft Basic Render Driver", 16384, DeviceTier::Low, "family"},
        {Platform::Windows, "NVIDIA GeForce RTX 5070", 32768, DeviceTier::High, "family"},
        {Platform::Windows, "Intel(R) Arc(TM) B580 Graphics", 16384, DeviceTier::High, "family"},
        {Platform::Windows, "Intel(R) Graphics 2025", 16384, DeviceTier::Medium, "vendor"},
    };
    for (const GpuTierCase& c : cases){
        const DeviceDetection detection = detectGpuTier(c.platform, c.renderer, c.memoryMB);
        EXPECT_EQ(detection.tier, c.tier) << c.renderer << ": " << detection.reason;
        EXPECT_EQ(detection.kind, c.kind) << c.renderer << ": " << detection.reason;
        EXPECT_NE(detection.reason.find(std::string("tier ") + DeviceNames::tierLabel(c.tier)), std::string::npos) << detection.reason;
    }
}

TEST(GpuTier, ReasonSaysGpuRuleAndTier){
    const DeviceDetection detection = detectGpuTier(Platform::Android, "Adreno (TM) 650", 8192);
    EXPECT_EQ(detection.reason, "Adreno (TM) 650, rule name (adreno 650), tier Medium");
    EXPECT_EQ(detection.vendor, "qualcomm");
}

// R2: an unknown GPU never fails, and its tier comes from the platform's memory and cores
TEST(GpuTier, UnknownGpusGetTheHeuristic){
    EXPECT_EQ(detectGpuTier(Platform::Android, "Some GPU 9000", 2048).tier, DeviceTier::Low);
    EXPECT_EQ(detectGpuTier(Platform::Android, "Some GPU 9000", 4096).tier, DeviceTier::Medium);
    EXPECT_EQ(detectGpuTier(Platform::Android, "Some GPU 9000", 8192).tier, DeviceTier::High);
    EXPECT_EQ(detectGpuTier(Platform::Android, "", 0).tier, DeviceTier::Medium);
    EXPECT_EQ(detectGpuTier(Platform::iOS, "Some GPU", 2048).tier, DeviceTier::Low);
    EXPECT_EQ(detectGpuTier(Platform::iOS, "Some GPU", 8192).tier, DeviceTier::High);
    EXPECT_EQ(detectGpuTier(Platform::Linux, "Some GPU", 8192, 8).tier, DeviceTier::High);
    EXPECT_EQ(detectGpuTier(Platform::Linux, "Some GPU", 8192, 2).tier, DeviceTier::Medium);
    // the web: Medium, Low under 4 GB of deviceMemory; Safari's masked name has no vendor default
    EXPECT_EQ(detectGpuTier(Platform::Web, "Apple GPU", 8192).tier, DeviceTier::Medium);
    EXPECT_EQ(detectGpuTier(Platform::Web, "Apple GPU", 2048).tier, DeviceTier::Low);
    EXPECT_EQ(detectGpuTier(Platform::Web, "WebKit WebGL", 0).tier, DeviceTier::Medium);
    const DeviceDetection unknown = detectGpuTier(Platform::Android, "Some GPU 9000", 4096, 8);
    EXPECT_EQ(unknown.kind, "heuristic");
    EXPECT_EQ(unknown.reason, "Some GPU 9000, unknown GPU, heuristic: Android with 4096 MB and 8 cores, tier Medium");
}

// Nothing set: the thresholds are the numbers above, on a grid around each of them
TEST(GpuTier, DefaultDetectionSettingsChangeNoTier){
    const DeviceDetectionSettings none;
    EXPECT_TRUE(none.rules.empty());
    EXPECT_EQ(DeviceSettings().toJson(), "{}");
    const auto expected = [](Platform platform, int mb, int cores){
        if (platform == Platform::Android || platform == Platform::iOS)
            return mb <= 0 ? DeviceTier::Medium : mb < 3072 ? DeviceTier::Low : mb < 6144 ? DeviceTier::Medium : DeviceTier::High;
        if (platform == Platform::Web)
            return mb > 0 && mb < 4096 ? DeviceTier::Low : DeviceTier::Medium;
        return cores > 0 && cores <= 2 ? DeviceTier::Medium : DeviceTier::High;
    };
    for (const Platform platform : {Platform::Android, Platform::iOS, Platform::Web, Platform::Windows, Platform::Linux, Platform::MacOS})
        for (const int mb : {0, 1024, 3071, 3072, 4095, 4096, 6143, 6144, 16384})
            for (const int cores : {0, 1, 2, 3, 8})
                EXPECT_EQ(detectGpuTier(platform, "Some GPU 9000", mb, cores).tier, expected(platform, mb, cores))
                    << (int)platform << ", " << mb << " MB, " << cores << " cores";
}

// Project Settings > Quality > Device Detection: the first rule that holds wins over the database and
// over the thresholds
TEST(GpuTier, ProjectRulesWin){
    DeviceSpecs phone;
    phone.platform = (int)Platform::Android;
    phone.gpuName = "Adreno (TM) 650";
    phone.memoryMB = 3700;
    phone.cores = 8;
    const auto tierWith = [&phone](std::vector<DeviceTierRule> rules){
        DeviceDetectionSettings settings;
        settings.rules = std::move(rules);
        return Device::detectTier(phone, GpuTierDatabase::builtIn(), settings);
    };
    const auto rule = [](const char* gpu, DeviceTier tier){
        DeviceTierRule out;
        out.gpu = gpu;
        out.tier = tier;
        return out;
    };
    ASSERT_EQ(tierWith({}).tier, DeviceTier::Medium);

    const DeviceDetection own = tierWith({rule("Mali-G7[7-9]", DeviceTier::High), rule("mali g57, Adreno (TM) 6[4-5]\\d", DeviceTier::Ultra)});
    EXPECT_EQ(own.tier, DeviceTier::Ultra);
    EXPECT_EQ(own.kind, "project");
    EXPECT_EQ(own.reason, "Adreno (TM) 650, project rule 2 (mali g57, Adreno (TM) 6[4-5]\\d), tier Ultra");
    EXPECT_EQ(own.vendor, "qualcomm");
    EXPECT_EQ(tierWith({rule("adreno 65", DeviceTier::Low)}).kind, "name") << "whole words";

    // every condition of a rule has to hold
    DeviceTierRule memory;
    memory.vendor = "qualcomm";
    memory.memoryToMB = 3800;
    memory.tier = DeviceTier::Low;
    EXPECT_EQ(tierWith({memory}).tier, DeviceTier::Low);
    phone.memoryMB = 3801;
    EXPECT_EQ(tierWith({memory}).tier, DeviceTier::Medium);
    phone.memoryMB = 0;
    EXPECT_EQ(tierWith({memory}).tier, DeviceTier::Medium) << "memory the device does not report holds for no range";
    memory.memoryToMB = 0;
    memory.coresFrom = memory.coresTo = 8;
    EXPECT_EQ(tierWith({memory}).tier, DeviceTier::Low);

    // a platform alone is a rule
    DeviceTierRule web;
    web.platform = DeviceRulePlatform::Web;
    web.tier = DeviceTier::High;
    EXPECT_EQ(tierWith({web}).tier, DeviceTier::Medium);
    phone.platform = (int)Platform::Web;
    EXPECT_EQ(tierWith({web}).tier, DeviceTier::High);

    DeviceDetectionSettings thresholds;
    thresholds.thresholds.mobileLowMB = 5000;
    phone.platform = (int)Platform::Android;
    phone.gpuName = "Some GPU 9000";
    phone.memoryMB = 4096;
    EXPECT_EQ(Device::detectTier(phone, GpuTierDatabase::builtIn(), thresholds).tier, DeviceTier::Low);
}

// A rule that is wrong says why, holds for no device, and stops neither the others nor the game
TEST(GpuTier, BadProjectRulesAreSkipped){
    DeviceSettings settings;
    std::string error;
    ASSERT_TRUE(DeviceSettings::fromJson(R"({"detection": {"rules": [
        {"gpu": "adreno 6[0-", "tier": "low"}, {"tier": "low"}, {"gpu": "adreno", "tier": "hihg"},
        {"gpu": "adreno", "ray_tracing": true, "tier": "low"}, {"memory_from_mb": 4096, "memory_to_mb": 2048, "tier": "low"},
        {"vendor": "acme", "tier": "low"}, {"gpu": 650, "tier": "ultra"}, {"gpu": "650", "tier": "high"}]}})", settings, error)) << error;
    const std::vector<DeviceTierRule>& rules = settings.detection.rules;
    ASSERT_EQ(rules.size(), 8u);
    const char* const says[] = {"[0-3]", "Forced Tier", "cannot read", "ray_tracing", "4096 to 2048", "qualcomm"};
    for (size_t i = 0; i < 6; i++){
        EXPECT_FALSE(rules[i].validate(error)) << i;
        EXPECT_NE(error.find(says[i]), std::string::npos) << error;
    }
    DeviceSpecs phone;
    phone.platform = (int)Platform::Android;
    phone.gpuName = "Adreno (TM) 650";
    phone.memoryMB = 3000;
    const DeviceDetection detection = Device::detectTier(phone, GpuTierDatabase::builtIn(), settings.detection);
    EXPECT_EQ(detection.tier, DeviceTier::Ultra) << detection.reason;
    EXPECT_NE(detection.reason.find("project rule 7"), std::string::npos) << detection.reason;

    // what this version cannot read is written back as it was
    EXPECT_NE(settings.toJson().find("ray_tracing"), std::string::npos);
    DeviceSettings back;
    ASSERT_TRUE(DeviceSettings::fromJson(settings.toJson(), back, error)) << error;
    EXPECT_EQ(back, settings);

    // 2^32 + 3072, which an int reads as 3072
    for (const char* const bad : {"4294970368", "1048577", "-1", "30.5"}){
        DeviceSettings read;
        EXPECT_FALSE(DeviceSettings::fromJson(std::string(R"({"detection": {"thresholds": {"mobile_low_mb": )") + bad + "}}}", read, error)) << bad;
        EXPECT_NE(error.find("1048576"), std::string::npos) << error;
    }

    std::vector<std::string> patterns;
    for (const char* const bad : {"", "a,,b", "\\w", "[]", "[9-0]", "[a_b]", "(tm)"})
        EXPECT_FALSE(DeviceRules::parsePatterns(bad, patterns, error)) << bad;
}

TEST(GpuTier, ShadowedProjectRules){
    DeviceDetectionSettings settings;
    settings.rules.resize(5);
    settings.rules[0].gpu = "adreno";
    settings.rules[1].platform = DeviceRulePlatform::Android;
    settings.rules[2].platform = DeviceRulePlatform::Android;
    settings.rules[2].memoryToMB = 3000;
    settings.rules[3].gpu = "adreno";
    settings.rules[4].platform = DeviceRulePlatform::Web;
    EXPECT_EQ(settings.shadowedBy(0), -1);
    EXPECT_EQ(settings.shadowedBy(1), -1);
    EXPECT_EQ(settings.shadowedBy(2), 1) << "the whole platform is taken";
    EXPECT_EQ(settings.shadowedBy(3), 0) << "the same conditions";
    EXPECT_EQ(settings.shadowedBy(4), -1);
}

TEST(GpuTier, BadDatabaseIsRefused){
    GpuTierDatabase database;
    std::string error;
    EXPECT_FALSE(database.load("not json", error));
    EXPECT_FALSE(database.load("{\"version\": 2, \"rules\": []}", error));
    EXPECT_FALSE(database.load("{\"version\": 1, \"rules\": [{\"kind\": \"name\", \"name\": \"x\", \"tier\": \"huge\"}]}", error));
    EXPECT_NE(error.find("tier"), std::string::npos) << error;
    EXPECT_TRUE(database.load("{\"version\": 1, \"rules\": [{\"platform\": \"any\", \"kind\": \"name\", \"name\": \"acme 1\", \"tier\": \"ultra\"}]}", error)) << error;
    GpuQuery query;
    query.renderer = "ACME 1";
    query.platform = "pc";
    const GpuMatch match = database.match(query);
    EXPECT_TRUE(match.matched);
    EXPECT_EQ(match.tier, DeviceTier::Ultra);
}

// gpu_tiers.json is what the engine embeds (GpuTiersData.cpp, written by
// tools/device/convert_forge_gpu_data.py --embed)
TEST(GpuTier, EmbeddedDatabaseIsTheCheckedInFile){
    std::ifstream file(std::string(JASPER_TEST_REPO_DIR) + "/engine/core/device/gpu_tiers.json", std::ios::binary);
    ASSERT_TRUE(file.good());
    std::stringstream text;
    text << file.rdbuf();
    EXPECT_EQ(GpuTierDatabase::embeddedJson(), text.str()) << "run tools/device/convert_forge_gpu_data.py --embed";
    EXPECT_GT(GpuTierDatabase::builtIn().getRuleCount(), 500u);
}

}  // namespace GpuTierTest_cpp
