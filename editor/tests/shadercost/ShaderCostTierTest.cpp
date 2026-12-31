// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The Device Tier Shader Cost measures at (docs/specs/S108-shader-cost.md R22): a phone's by its GPU, or the project's.

#include "shadercost/ShaderCostTier.h"

#include "device/DeviceSettings.h"

#include <gtest/gtest.h>

#include <string>

namespace ShaderCostTierTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor::shadercost;

TEST(ShaderCostTier, OfAGpu) {
    DeviceSettings settings;
    EXPECT_EQ(gpuTier("Mali-G52", settings), DeviceTier::Low);
    EXPECT_EQ(gpuTier("Mali-G57", settings), DeviceTier::Low);
    EXPECT_EQ(gpuTier("Mali-G615", settings), DeviceTier::Medium);
    EXPECT_EQ(gpuTier("Immortalis-G925", settings), DeviceTier::High);
    EXPECT_EQ(gpuTier("Mali-G9999", settings), DeviceTier::Medium) << "a phone nobody knows";

    settings.forcedTier[static_cast<size_t>(DevicePlatformGroup::Desktop)] = DeviceTier::Ultra;
    EXPECT_EQ(gpuTier("Mali-G57", settings), DeviceTier::Low) << "not a phone's";
    settings.forcedTier[static_cast<size_t>(DevicePlatformGroup::Mobile)] = DeviceTier::High;
    EXPECT_EQ(gpuTier("Mali-G57", settings), DeviceTier::High);
}

TEST(ShaderCostTier, Text) {
    using Source = CostTier::Source;
    EXPECT_EQ(tierText({DeviceTier::Low, Source::Gpu, "Mali-G57"}), "as an Android Low device draws it (Mali-G57)");
    EXPECT_EQ(tierText({DeviceTier::High, Source::Forced, "Mali-G57"}), "as an Android High device draws it (the project's Forced Tier)");
    EXPECT_EQ(tierText({DeviceTier::Medium, Source::Simulated, "Mali-G57"}), "as an Android Medium device draws it (the tier Play runs at)");

    EXPECT_EQ(tierText({DeviceTier::High, Source::Device, "Immortalis-G925 MC12"}), "as an Android High device draws it (Immortalis-G925 MC12)");

    const DeviceSettings settings;
    const CostTier low{DeviceTier::Low, Source::Gpu, "Mali-G57"};
    EXPECT_EQ(otherTiersText(low, {"Mali-G52", "Mali-G57"}, settings), "");
    EXPECT_EQ(otherTiersText(low, {"Mali-G57", "Mali-G615"}, settings), "Mali-G615 is a Medium device: it may draw other variants.");
    EXPECT_EQ(otherTiersText(low, {"Mali-G57", "Mali-G615", "Immortalis-G925"}, settings),
              "Mali-G615 is a Medium device and Immortalis-G925 a High one: they may draw other variants.");
}

}
