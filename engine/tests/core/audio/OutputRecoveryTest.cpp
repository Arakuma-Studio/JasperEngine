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
    bool deviceWontOpen = false;
    int deviceStarts = 0;
    int deviceReopens = 0;

    constexpr OutputDevice fakeDevice = {
        []() { return deviceStopped.load(); },
        []() {
            deviceStarts++;
            if (deviceRefuses) return false;
            deviceStopped = false;
            return true;
        },
        []() {
            deviceReopens++;
            if (deviceWontOpen) return false;
            deviceStopped = true;
            return true;
        },
    };

    void resetDevice(bool stopped, bool refuses = false) {
        deviceStopped = stopped;
        deviceRefuses = refuses;
        deviceWontOpen = false;
        deviceStarts = 0;
        deviceReopens = 0;
    }

    // the engine's audio on the fake device
    struct FakeOutput {
        FakeOutput() {
            resetDevice(false);
            AudioSystem::setOutputDevice(&fakeDevice);
        }
        ~FakeOutput() { AudioSystem::setOutputDevice(nullptr); }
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

// iOS restarted its media services: the dead device still says it runs, and a start does nothing for it
TEST(OutputRecovery, TheEngineOpensANewDeviceForALostOne) {
    FakeOutput output;
    AudioSystem::onOutputLost();
    for (int frame = 0; frame < 3; frame++) AudioSystem::updateOutputDevice();
    EXPECT_EQ(deviceReopens, 1);
    EXPECT_EQ(deviceStarts, 1);
    EXPECT_FALSE(deviceStopped);
}

// a loss during a call: iOS may never tell that call's end afterwards, so the new device does not wait for
// it, and while iOS refuses it only its start is tried again
TEST(OutputRecovery, ALossDuringACallOpensOneDeviceAndRetriesItsStart) {
    OutputRecovery recovery;
    resetDevice(false, true);
    recovery.hold();
    recovery.lose();
    double now = 0.0;
    const auto seconds = [&](double length) {
        for (const double end = now + length; now < end; now += 1.0 / 60.0) recovery.update(now, fakeDevice);
    };
    seconds(5.0);
    EXPECT_EQ(deviceReopens, 1);
    EXPECT_NEAR(deviceStarts, 10, 1);

    // a second loss meanwhile kills the new device too
    recovery.lose();
    seconds(5.0);
    EXPECT_EQ(deviceReopens, 2);

    deviceRefuses = false;
    seconds(1.0);
    EXPECT_FALSE(deviceStopped);
    EXPECT_EQ(deviceReopens, 2);
}

// a call after a loss holds the output as ever; its end starts the device already opened
TEST(OutputRecovery, ACallAfterALossStartsTheOpenedDeviceAtItsEnd) {
    OutputRecovery recovery;
    resetDevice(false, true);
    recovery.lose();
    EXPECT_EQ(recovery.update(0.0, fakeDevice), Result::Refused);
    recovery.hold();
    EXPECT_EQ(recovery.update(1.0, fakeDevice), Result::Idle);
    EXPECT_EQ(deviceStarts, 1);
    deviceRefuses = false;
    recovery.request();
    EXPECT_EQ(recovery.update(2.0, fakeDevice), Result::Started);
    EXPECT_EQ(deviceReopens, 1);
    EXPECT_EQ(deviceStarts, 2);

    // the same when no frame runs between the two
    resetDevice(false);
    recovery.lose();
    recovery.hold();
    EXPECT_EQ(recovery.update(3.0, fakeDevice), Result::Idle);
    EXPECT_EQ(deviceReopens, 0);
    recovery.request();
    EXPECT_EQ(recovery.update(4.0, fakeDevice), Result::Started);
    EXPECT_EQ(recovery.update(4.1, fakeDevice), Result::Idle);
    EXPECT_EQ(deviceReopens, 1);
    EXPECT_EQ(deviceStarts, 1);
}

TEST(OutputRecovery, ADeviceThatDoesNotOpenIsOpenedAgain) {
    OutputRecovery recovery;
    resetDevice(false);
    deviceWontOpen = true;
    recovery.lose();
    EXPECT_EQ(recovery.update(0.0, fakeDevice), Result::Refused);
    EXPECT_EQ(recovery.update(0.1, fakeDevice), Result::Idle);
    EXPECT_EQ(deviceStarts, 0);
    deviceWontOpen = false;
    EXPECT_EQ(recovery.update(1.0, fakeDevice), Result::Started);
    EXPECT_EQ(deviceReopens, 2);
}

// a game without a sound runs no update: what it was told then, a resume and later an alarm, waits for one
TEST(OutputRecovery, TheLastThingToldBetweenTwoFramesStands) {
    OutputRecovery recovery;
    resetDevice(true);
    recovery.request();
    recovery.hold();
    EXPECT_EQ(recovery.update(0.0, fakeDevice), Result::Idle);
    EXPECT_EQ(deviceStarts, 0) << "the alarm holds the output";
    recovery.hold();
    recovery.request();
    EXPECT_EQ(recovery.update(1.0, fakeDevice), Result::Started);
}

// iOS restarted its media services while the game had no sound: the next one opens a device of its own
TEST(OutputRecovery, ALossBeforeTheOutputOpensIsNotOfItsDevice) {
    AudioSystem::close();
    const AudioBackend backend = AudioSystem::getBackend();
    AudioSystem::setBackend(AudioBackend::Deterministic);
    FakeOutput output;
    AudioSystem::onOutputLost();
    ASSERT_TRUE(AudioSystem::init());
    AudioSystem::updateOutputDevice();
    EXPECT_EQ(deviceReopens, 0);
    deviceStopped = true;
    AudioSystem::updateOutputDevice();
    EXPECT_FALSE(deviceStopped) << "a start that iOS refused at the opening is still tried again";
    AudioSystem::close();
    AudioSystem::setBackend(backend);
}

// other tests resume the engine with no output to restart, which asks for one
TEST(OutputRecovery, ATestsDeviceStartsWithNothingAskedOfIt) {
    AudioSystem::onAppResumed();
    AudioSystem::onOutputLost();
    FakeOutput output;
    deviceStopped = true;
    AudioSystem::updateOutputDevice();
    EXPECT_EQ(deviceStarts, 0);
    EXPECT_EQ(deviceReopens, 0);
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
