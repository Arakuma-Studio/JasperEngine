// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// audio/OutputRecovery.h and its callers: the output an OS interruption stopped (a call, an alarm,
// Siri on iOS) starts again when it ends and when the app resumes, on a device of the test's own.
// The iOS notifications themselves need an audio session: not run here.

#include "Engine.h"
#include "audio/OutputRecovery.h"
#include "subsystem/AudioSystem.h"

#include <gtest/gtest.h>

#include <atomic>

namespace OutputRecoveryTest_cpp {

using namespace jasperengine;
using audio::OutputDevice;
using audio::OutputRecovery;
using Result = audio::OutputRecovery::Result;

namespace {

    std::atomic<bool> deviceStopped{false};
    bool deviceRefuses = false;
    int deviceStarts = 0;

    constexpr OutputDevice fakeDevice = {
        []() { return deviceStopped.load(); },
        []() {
            deviceStarts++;
            if (deviceRefuses) return false;
            deviceStopped = false;
            return true;
        },
    };

    void resetDevice(bool stopped, bool refuses = false) {
        deviceStopped = stopped;
        deviceRefuses = refuses;
        deviceStarts = 0;
    }

    // the engine's audio on the fake device
    struct FakeOutput {
        FakeOutput() {
            resetDevice(false);
            AudioSystem::setOutputDevice(&fakeDevice);
        }
        ~FakeOutput() {
            // nothing asked for is left to the next test
            AudioSystem::onOutputInterruption(true);
            AudioSystem::updateOutputDevice();
            AudioSystem::setOutputDevice(nullptr);
        }
    };

}

TEST(OutputRecovery, AStoppedDeviceStaysSoUntilAskedFor) {
    OutputRecovery recovery;
    resetDevice(true);
    EXPECT_EQ(recovery.update(0.0, fakeDevice), Result::Idle);
    recovery.hold();
    EXPECT_EQ(recovery.update(1.0, fakeDevice), Result::Idle) << "the call holds the output";
    EXPECT_EQ(deviceStarts, 0);

    recovery.request();
    EXPECT_EQ(recovery.update(2.0, fakeDevice), Result::Started);
    EXPECT_FALSE(deviceStopped);
}

// the interruption's end can reach the engine before miniaudio's own handler stopped the device
TEST(OutputRecovery, ADeviceStoppedJustAfterTheRequestStartsToo) {
    OutputRecovery recovery;
    resetDevice(false);
    recovery.request();
    EXPECT_EQ(recovery.update(0.0, fakeDevice), Result::Idle);
    deviceStopped = true;
    EXPECT_EQ(recovery.update(0.1, fakeDevice), Result::Started);

    // past the window a device that runs is left alone: what stops it later is not the recovery's
    EXPECT_EQ(recovery.update(OutputRecovery::WINDOW + 0.1, fakeDevice), Result::Idle);
    deviceStopped = true;
    EXPECT_EQ(recovery.update(OutputRecovery::WINDOW + 1.0, fakeDevice), Result::Idle);
    EXPECT_EQ(deviceStarts, 1);
}

TEST(OutputRecovery, RefusedStartsRetryAtAPaceWarnOnceAndAnInterruptionEndsThem) {
    OutputRecovery recovery;
    resetDevice(true, true);
    recovery.request();
    int warnings = 0;
    for (int frame = 0; frame <= 600; frame++) {   // 10 s at 60 fps
        if (recovery.update(frame / 60.0, fakeDevice) == Result::GaveWarning) warnings++;
    }
    EXPECT_NEAR(deviceStarts, 20, 2) << "one start each half second, not one a frame";
    EXPECT_EQ(warnings, 1);

    deviceRefuses = false;
    EXPECT_EQ(recovery.update(11.0, fakeDevice), Result::Started) << "the OS gave it back at last";

    deviceStopped = true;
    recovery.hold();
    EXPECT_EQ(recovery.update(11.1, fakeDevice), Result::Idle) << "a new call";
}

TEST(OutputRecovery, TheEngineRestartsItWhenTheInterruptionEnds) {
    FakeOutput output;
    deviceStopped = true;
    AudioSystem::onOutputInterruption(true);
    AudioSystem::updateOutputDevice();
    EXPECT_TRUE(deviceStopped);

    AudioSystem::onOutputInterruption(false);
    AudioSystem::updateOutputDevice();
    EXPECT_FALSE(deviceStopped);
    EXPECT_EQ(deviceStarts, 1);
}

// no end is told of some interruptions (a call answered, then the app opened again)
TEST(OutputRecovery, TheEngineRestartsItWhenTheAppResumes) {
    FakeOutput output;
    AudioSystem::onOutputInterruption(true);
    deviceStopped = true;
    Engine::systemPause();
    AudioSystem::updateOutputDevice();
    EXPECT_TRUE(deviceStopped);

    Engine::systemResume();
    AudioSystem::updateOutputDevice();
    EXPECT_FALSE(deviceStopped);
    Engine::systemFocus(true);
}

}  // namespace OutputRecoveryTest_cpp
