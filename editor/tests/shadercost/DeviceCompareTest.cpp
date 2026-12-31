// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Two versions of a shader on a phone (docs/specs/S108-shader-cost.md R48), without one: the captures and the pictures a
// phone's runs would bring, and what is decided from them. The runs themselves, through a fake adb, are
// tools/mcp/tests/test_device_run.py's.

#include "platform/DeviceRecords.h"
#include "shadercost/DeviceCompare.h"
#include "shadercost/ShaderCompare.h"
#include "shadercost/ShaderCostSettings.h"

#include "TempDir.h"

#include "json.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace DeviceCompareTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor::shadercost;
namespace platform = jasperengine::editor::platform;
using nlohmann::json;
using Version = ComparePhone::Version;

namespace {

    // A --profile-capture file: `ms` for the camera's pass each frame, with a spread every GPU has, and an uber pass
    std::string capture(double ms, int frames = 300, double spread = 0.05, const std::function<void(json&)>& change = {}) {
        json root = {{"traceEvents", json::array()}, {"jasper", {{"version", 1}, {"semantics", "elapsed"}, {"frames", json::array()}, {"passes", json::array()}}}};
        for (int i = 0; i < frames; i++) {
            const double camera = ms + spread * std::sin(i * 1.7);
            root["jasper"]["frames"].push_back({{"index", 100 + i}, {"gpuMs", camera + 1.0}});
            root["jasper"]["passes"].push_back({{"frame", 100 + i}, {"label", "camera"}, {"gpuMs", camera}, {"valid", true}});
            root["jasper"]["passes"].push_back({{"frame", 100 + i}, {"label", "uber"}, {"gpuMs", 1.0}, {"valid", true}});
        }
        if (change) change(root);
        return root.dump();
    }

    GpuCapture read(const std::string& text) {
        GpuCapture out;
        std::string error;
        EXPECT_TRUE(readGpuCapture(text, out, error)) << error;
        return out;
    }

    // before, after, after, before
    DeviceTiming times(double a1, double b1, double b2, double a2, ShaderType type = ShaderType::MESH) {
        return compareTimes({read(capture(a1)), read(capture(b1)), read(capture(b2)), read(capture(a2))}, affectedPasses(type));
    }

    FloatImage picture(float value) {
        FloatImage image;
        image.width = image.height = 32;
        for (int i = 0; i < 32 * 32; i++) image.rgba.insert(image.rgba.end(), {value, i < 512 ? 0.2f : value, 0.3f, 1.0f});
        return image;
    }

    // A phone whose runs are given: by default the after version is faster and looks the same
    class FakePhone : public ComparePhone {
    public:
        std::string gpu = "Mali-G57 MC2";
        std::vector<Version> ran;
        std::function<void(size_t, Version, Run&)> change;
        size_t failAt = 99;            // the phone goes away in this run
        std::string left;              // putBack fails with this
        int putBacks = 0;

        bool run(Version version, bool timed, Run& out, std::string& error) override {
            const size_t index = ran.size();
            ran.push_back(version);
            if (index == failAt) {
                error = "Pixel 7: device not found";
                return false;
            }
            out.gpu = gpu;
            out.tier = "low";
            if (timed) out.capture = capture(version == Version::After ? 4.0 : 5.0);
            out.picture = picture(version == Version::Hidden ? 0.0f : 0.5f);
            if (change) change(index, version, out);
            return true;
        }
        bool putBack(std::string& error) override {
            putBacks++;
            error = left;
            return left.empty();
        }
    };

    DeviceCompareReport onPhone(FakePhone& phone, ImageTolerance tolerance = ImageTolerance::Identical, const DeviceStep& step = [](const std::string&, float) { return true; }) {
        DeviceCompareReport report;
        report.name = "Pixel 7";
        compareOnPhone(phone, ShaderType::MESH, tolerance, knownCores({}), step, report);
        EXPECT_EQ(phone.putBacks, 1) << "whatever happened";
        return report;
    }

    // What the computer said: cheaper, the same, with 16-bit maths nobody checked
    ShaderCompareReport estimate() {
        ShaderCompareReport report;
        report.mainGpu = "Mali-G57";
        CompareCost cost;
        cost.gpu = "Mali-G57";
        cost.before = 2.0;
        cost.after = 1.0;
        report.costs = {cost};
        CompareImage image;
        image.difference.comparable = image.noise.comparable = image.passed = true;
        report.images = {image};
        report.precision = ShaderPrecision::Unverified;
        decide(report);
        return report;
    }

    const CompareReason* reason(const ShaderCompareReport& report, const std::string& code) {
        const auto found = std::find_if(report.reasons.begin(), report.reasons.end(), [&code](const CompareReason& r) { return r.code == code; });
        return found == report.reasons.end() ? nullptr : &*found;
    }

}

TEST(DeviceTiming, ADifferenceCountsOnlyOutsideTheNoise) {
    const DeviceTiming faster = times(5.0, 4.0, 4.05, 5.02);
    EXPECT_EQ(faster.result, DeviceTiming::Result::Faster) << faster.why;
    EXPECT_EQ(faster.passes, std::vector<std::string>{"camera"});
    EXPECT_NEAR(faster.beforeMs, 5.01, 0.02);
    EXPECT_NEAR(faster.afterMs, 4.025, 0.02);
    EXPECT_GE(faster.noiseMs, 0.05);
    EXPECT_EQ(times(4.0, 5.0, 5.0, 4.0).result, DeviceTiming::Result::Slower);

    // the two runs of the before version are further apart than the versions are
    const DeviceTiming noisy = times(5.0, 4.6, 4.7, 4.4);
    EXPECT_EQ(noisy.result, DeviceTiming::Result::NoDifference);
    EXPECT_TRUE(noisy.measured);
    EXPECT_NEAR(noisy.noiseMs, 0.6, 0.02);
    EXPECT_NE(noisy.why.find("noise"), std::string::npos);
    // under 1%, whatever the runs say
    EXPECT_EQ(times(5.0, 4.97, 4.97, 5.0).result, DeviceTiming::Result::NoDifference);
    // a phone that warms up steadily: both versions had the same share of it
    EXPECT_EQ(times(5.0, 5.2, 5.4, 5.6).result, DeviceTiming::Result::NoDifference);
}

TEST(DeviceTiming, TheShadersOwnPassesAreTimed) {
    const DeviceTiming post = times(5.0, 4.0, 4.0, 5.0, ShaderType::POSTPROCESS);
    EXPECT_EQ(post.passes, std::vector<std::string>{"uber"});
    EXPECT_EQ(post.result, DeviceTiming::Result::NoDifference) << "the camera's pass is not its own";
    // a capture with none of them: the frame
    const DeviceTiming frame = times(5.0, 4.0, 4.0, 5.0, ShaderType::UI_EFFECT);
    EXPECT_TRUE(frame.passes.empty());
    EXPECT_NEAR(frame.beforeMs, 6.0, 0.02);
    EXPECT_EQ(frame.result, DeviceTiming::Result::Faster);
}

TEST(DeviceTiming, WhatCannotBeTimedIsNoGain) {
    const std::vector<std::string> passes = affectedPasses(ShaderType::MESH);
    const GpuCapture slow = read(capture(5.0)), fast = read(capture(1.0));
    const auto untimed = [](json& root) {
        for (json& frame : root["jasper"]["frames"]) frame["gpuMs"] = nullptr;
        for (json& pass : root["jasper"]["passes"]) pass["valid"] = false;
    };
    const GpuCapture none = read(capture(1.0, 300, 0.05, untimed));
    EXPECT_FALSE(none.timed());
    const DeviceTiming noTimers = compareTimes({none, none, none, none}, passes);
    EXPECT_EQ(noTimers.result, DeviceTiming::Result::NoDifference);
    EXPECT_FALSE(noTimers.measured);
    EXPECT_NE(noTimers.why.find("no GPU times"), std::string::npos) << noTimers.why;

    // one run's driver dropped nearly every frame
    const auto mostlyLost = [](json& root) {
        for (size_t i = 0; i < root["jasper"]["passes"].size(); i++)
            if (i > 60) root["jasper"]["passes"][i]["valid"] = false;
    };
    const DeviceTiming few = compareTimes({slow, read(capture(1.0, 300, 0.05, mostlyLost)), fast, slow}, passes);
    EXPECT_EQ(few.result, DeviceTiming::Result::NoDifference);
    EXPECT_FALSE(few.measured);
    EXPECT_NE(few.why.find("frames of a run were timed"), std::string::npos) << few.why;

    // Dynamic Resolution gave the after version fewer pixels
    const auto scaled = [](double scale) {
        return [scale](json& root) { root["traceEvents"].push_back({{"name", "Render scale"}, {"ph", "C"}, {"args", {{"value", scale}}}}); };
    };
    const GpuCapture full = read(capture(5.0, 300, 0.05, scaled(1.0))), small = read(capture(2.0, 300, 0.05, scaled(0.7)));
    const DeviceTiming resized = compareTimes({full, small, small, full}, passes);
    EXPECT_EQ(resized.result, DeviceTiming::Result::NoDifference);
    EXPECT_NE(resized.why.find("0.70 to 1.00"), std::string::npos) << resized.why;

    GpuCapture out;
    std::string error;
    for (const char* text : {"", "[]", "{}", "{\"jasper\": 3}", "{\"jasper\": {\"frames\": 1}}"}) EXPECT_FALSE(readGpuCapture(text, out, error)) << text;
}

TEST(DeviceCompare, AMaliThatDrawsBothTheSameChecksThePrecision) {
    FakePhone phone;
    ShaderCompareReport report = estimate();
    ASSERT_EQ(report.verdict, CompareVerdict::Review) << "its 16-bit maths is not checked";
    addDevice(report, onPhone(phone));
    EXPECT_EQ(phone.ran, (std::vector<Version>{Version::Before, Version::After, Version::After, Version::Before, Version::Hidden}));
    EXPECT_EQ(report.device->core, "Mali-G57");
    EXPECT_EQ(report.device->tier, "low");
    EXPECT_EQ(report.precision, ShaderPrecision::Device);
    EXPECT_EQ(report.verdict, CompareVerdict::Keep) << verdictText(report);
    ASSERT_NE(reason(report, "faster_on_device"), nullptr) << verdictText(report);
    EXPECT_NE(reason(report, "faster_on_device")->message.find("5.00 to 4.00 ms, noise 0.05 ms"), std::string::npos) << verdictText(report);

    const json data = toJson(report);
    EXPECT_EQ(data["precision"], "device");
    EXPECT_EQ(data["device"]["gpu"]["core"], "Mali-G57");
    EXPECT_EQ(data["device"]["gpu_time"]["result"], "faster");
    EXPECT_EQ(data["device"]["gpu_time"]["runs"].size(), 4u);
    EXPECT_EQ(data["device"]["picture"]["looks_the_same"], true);
}

// the pictures prove the precision; nothing may read as if time was measured
TEST(DeviceCompare, WithoutGpuTimersThePrecisionIsCheckedAndNoGainIsClaimed) {
    FakePhone phone;
    phone.change = [](size_t, Version, ComparePhone::Run& run) {
        run.capture = capture(1.0, 300, 0.05, [](json& root) {
            for (json& frame : root["jasper"]["frames"]) frame["gpuMs"] = nullptr;
            root["jasper"]["passes"] = json::array();
        });
    };
    ShaderCompareReport report = estimate();
    addDevice(report, onPhone(phone));
    EXPECT_EQ(report.precision, ShaderPrecision::Device);
    EXPECT_EQ(report.verdict, CompareVerdict::Keep) << verdictText(report);
    EXPECT_EQ(reason(report, "faster_on_device"), nullptr);
    ASSERT_NE(reason(report, "gpu_time_unknown"), nullptr) << verdictText(report);
    EXPECT_NE(reason(report, "gpu_time_unknown")->message.find("No measurable difference in GPU time: it was not measured"), std::string::npos) << verdictText(report);
    const json time = toJson(report)["device"]["gpu_time"];
    EXPECT_EQ(time["result"], "no_measurable_difference");
    EXPECT_EQ(time["measured"], false);
    EXPECT_FALSE(time.contains("after_ms"));
}

TEST(DeviceCompare, APhoneThatIsNoMaliProvesNothingAboutOne) {
    FakePhone phone;
    phone.gpu = "Adreno (TM) 740";
    ShaderCompareReport report = estimate();
    addDevice(report, onPhone(phone));
    EXPECT_EQ(report.device->core, "");
    EXPECT_EQ(report.precision, ShaderPrecision::Unverified);
    EXPECT_EQ(report.verdict, CompareVerdict::Review) << verdictText(report);
    EXPECT_NE(verdictText(report).find("Adreno (TM) 740"), std::string::npos) << "and it is named";
    EXPECT_EQ(toJson(report)["device"]["gpu"]["core"], nullptr);
}

// the cycles are of the variants the phone draws: the last game there told its GPU and tier
TEST(DeviceCompare, ThePhoneSaysWhoseVariantsAreMeasured) {
    jasperengine::test::TempDir dir;
    EXPECT_FALSE(comparedPhone(dir.path(), "auto")) << "no game ran yet";
    const auto told = [&dir](const char* gpu, const char* tier) {
        std::string error;
        EXPECT_TRUE(platform::DeviceRecords::update(dir.path(), [&](platform::DeviceRecords& records) {
            records.devices["serial-7"].name = "Pixel 7";
            records.devices["serial-8"].name = "Pixel 8";
            records.lastGpu = {"Pixel 7", gpu, tier};
        }, error)) << error;
    };
    told("Mali-G57 MC2", "high");
    for (const char* device : {"auto", "", "serial-7"}) {
        const std::optional<CostDevice> phone = comparedPhone(dir.path(), device);
        ASSERT_TRUE(phone) << device;
        EXPECT_EQ(phone->gpu, "Mali-G57 MC2");
        EXPECT_EQ(phone->tier, DeviceTier::High) << "what it plays at, not what its GPU would get";
    }
    EXPECT_FALSE(comparedPhone(dir.path(), "serial-8")) << "another phone";
    EXPECT_FALSE(comparedPhone(dir.path(), "serial-9"));
    told("Mali-G57 MC2", "");
    ASSERT_TRUE(comparedPhone(dir.path(), "auto"));
    EXPECT_FALSE(comparedPhone(dir.path(), "auto")->tier) << "an older player says no tier: its GPU's";
}

// one answer never mixes one phone's cycles with another's time unsaid
TEST(DeviceCompare, CyclesOfAnotherPhoneAreSaid) {
    using Source = CostTier::Source;
    struct Case {
        CostTier tier;
        CompareVerdict verdict;
    };
    // the fake phone is a Mali-G57 MC2 that plays at low
    for (const Case& test : {Case{{DeviceTier::Low, Source::Device, "Mali-G57 MC2"}, CompareVerdict::Keep}, Case{{DeviceTier::Low, Source::Gpu, "Mali-G57"}, CompareVerdict::Keep},
                             Case{{DeviceTier::High, Source::Gpu, "Immortalis-G925"}, CompareVerdict::Review}, Case{{DeviceTier::Low, Source::Device, "Mali-G52"}, CompareVerdict::Review}}) {
        FakePhone phone;
        ShaderCompareReport report = estimate();
        report.tier = test.tier;
        addDevice(report, onPhone(phone));
        EXPECT_EQ(report.verdict, test.verdict) << verdictText(report);
        EXPECT_EQ(reason(report, "cycles_of_another_phone") != nullptr, test.verdict == CompareVerdict::Review) << verdictText(report);
        EXPECT_EQ(toJson(report)["device_tier"], DeviceNames::tier(test.tier.tier));
    }
}

TEST(DeviceCompare, WhatAPhoneCanSay) {
    struct Case {
        const char* name;
        std::function<void(FakePhone&)> setup;
        CompareVerdict verdict;
        ShaderPrecision precision;
        const char* code;
        const char* text;
        size_t runs;
    };
    const auto draws = [](size_t which, float value) {
        return [which, value](FakePhone& phone) { phone.change = [which, value](size_t index, Version, ComparePhone::Run& run) { if (index == which) run.picture = picture(value); }; };
    };
    const auto fails = [](Version which, const char* why) {
        return [which, why](FakePhone& phone) { phone.change = [which, why](size_t, Version version, ComparePhone::Run& run) { if (version == which) run.failure = why; }; };
    };
    const Case cases[] = {
        {"another colour", [](FakePhone& phone) { phone.change = [](size_t, Version v, ComparePhone::Run& run) { if (v == Version::After) run.picture = picture(0.7f); }; },
         CompareVerdict::Revert, ShaderPrecision::Unverified, "looks_different_on_device", "51.0/255 apart", 5},
        // the scene, and not the shader: neither same nor different
        {"the before version does not repeat itself", draws(3, 0.7f), CompareVerdict::Review, ShaderPrecision::Unverified, "device_picture_not_comparable", "random", 5},
        {"the after version does not repeat itself", draws(2, 0.7f), CompareVerdict::Review, ShaderPrecision::Unverified, "device_picture_not_comparable", "new version", 5},
        {"the frame does not show it", draws(4, 0.5f), CompareVerdict::Review, ShaderPrecision::Unverified, "device_picture_not_comparable", "does not show the shader", 5},
        {"the after version falls back", fails(Version::After, "it draws with another shader there"), CompareVerdict::Revert, ShaderPrecision::Unverified, "fails_on_device",
         "does not work on Pixel 7 (Mali-G57 MC2)", 2},
        {"the before version does not compile", fails(Version::Before, "the phone cannot use it"), CompareVerdict::Review, ShaderPrecision::Unverified, "device_not_compared",
         "nothing to compare to", 1},
        {"the cable came out", [](FakePhone& phone) { phone.failAt = 2; }, CompareVerdict::Review, ShaderPrecision::Unverified, "device_not_compared", "device not found", 3},
        {"slower there", [](FakePhone& phone) { phone.change = [](size_t, Version v, ComparePhone::Run& run) { if (v == Version::After) run.capture = capture(7.0); }; },
         CompareVerdict::Review, ShaderPrecision::Device, "slower_on_device", "5.00 to 7.00 ms", 5},
        {"the phone got hot", [](FakePhone& phone) { phone.change = [](size_t i, Version, ComparePhone::Run& run) { run.hot = i == 2; }; },
         CompareVerdict::Keep, ShaderPrecision::Device, "no_measurable_difference", "hot", 5},
        {"it keeps the comparison's shader", [](FakePhone& phone) { phone.left = "Pixel 7 still has a version of shaders/water"; }, CompareVerdict::Review, ShaderPrecision::Device,
         "left_on_device", "still has a version", 5},
    };
    for (const Case& test : cases) {
        FakePhone phone;
        test.setup(phone);
        ShaderCompareReport report = estimate();
        addDevice(report, onPhone(phone));
        EXPECT_EQ(report.verdict, test.verdict) << test.name << ": " << verdictText(report);
        EXPECT_EQ(report.precision, test.precision) << test.name;
        ASSERT_NE(reason(report, test.code), nullptr) << test.name << ": " << verdictText(report);
        EXPECT_NE(reason(report, test.code)->message.find(test.text), std::string::npos) << test.name << ": " << reason(report, test.code)->message;
        EXPECT_EQ(phone.ran.size(), test.runs) << test.name;
    }
}

TEST(DeviceCompare, CancellingStillGivesThePhoneItsFilesBack) {
    FakePhone phone;
    int steps = 0;
    const DeviceCompareReport report = onPhone(phone, ImageTolerance::Identical, [&steps](const std::string&, float) { return ++steps < 3; });
    EXPECT_TRUE(report.cancelled);
    EXPECT_EQ(phone.ran.size(), 2u);
}

TEST(DeviceCompare, TheLogLinesAgainstAShader) {
    const std::string name = "shaders_water";
    for (const char* line : {"Shader mesh_shaders_water_UltUv1 (glsl300es) is not in this build, using mesh_shaders_water_Ult",
                             "Shader mesh_shaders_water_Ult (glsl300es) failed to compile at runtime: 0:1: syntax error",
                             "Shader build failed: mesh_shaders_water", "Shader resource creation failed: mesh_shaders_water_Ult",
                             "[gpu] warm-up done 11/12, 1 failed: mesh_Ult, mesh_shaders_water_Ult"})
        EXPECT_NE(shaderProblem(line, name), "") << line;
    // another shader's trouble is not this one's
    for (const char* line : {"Shader mesh_shaders_fire_Ult (glsl300es) is not in this build, using mesh_shaders_fire", "Shader resource creation failed: mesh_shaders_waterfall_Ult",
                             "[gpu] warm-up done 11/12, 1 failed: mesh_Ult", "[gpu] warm-up done 12/12", "Loaded shaders_water",
                             "Shader mesh_Ult (glsl300es) is not in this build, using mesh_shaders_water"})
        EXPECT_EQ(shaderProblem(line, name), "") << line;
}

TEST(DeviceCompare, AFileNewerThanTheBuildMakesItOld) {
    namespace fs = std::filesystem;
    jasperengine::test::TempDir dir;
    const auto built = fs::file_time_type::clock::now() - std::chrono::hours(1);
    const auto file = [&dir](const char* name, fs::file_time_type at) {
        dir.write(name, "x");
        fs::last_write_time(dir.path() / name, at);
    };
    file("assets/shaders/water.frag", built + std::chrono::minutes(5));
    file("assets/rock.png", built - std::chrono::minutes(5));
    file("lua/Hello.lua", built - std::chrono::minutes(5));
    file("assets/.jasperengine/cache.bin", built + std::chrono::minutes(5));
    const std::vector<fs::path> roots = {dir.path() / "assets", dir.path() / "lua", dir.path() / "project.yaml"};
    const auto own = [&dir](const fs::path& path) { return path == dir.path() / "assets/shaders/water.frag"; };
    EXPECT_EQ(newerThanBuild(roots, built, own), "") << "the shader compared is the only change";
    file("lua/Hello.lua", built + std::chrono::minutes(1));
    EXPECT_NE(newerThanBuild(roots, built, own).find("lua/Hello.lua"), std::string::npos);
}

}
