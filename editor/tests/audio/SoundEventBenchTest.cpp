// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Sound Events' budgets (docs/specs/S37-sound-events.md R22; AC12), on the null audio driver:
// startEvent <= 15 us a voice above startVoice, no file access after the first load, and 64 trigger
// plays in a frame <= 1 ms. Ambience Zones' pass (docs/specs/ambience-zones.md R15, AC12): 16 zones, 4 needing
// line of sight, <= 20 us a frame between rays. Wall-clock budgets scale by perfSlack() on a loaded machine.

#include <gtest/gtest.h>

#include "../ScriptDataTestSupport.h"
#include "support/EditorTestSupport.h"

#include "Scene.h"
#include "audio/Ambience.h"
#include "component/AmbienceZoneComponent.h"
#include "component/Transform.h"
#include "component/CameraComponent.h"
#include "audio/AudioMixer.h"
#include "audio/SoundEventIO.h"
#include "audio/SoundEventLibrary.h"
#include "object/sound/Audio.h"
#include "pool/SoundPool.h"
#include "subsystem/AudioSystem.h"

#include <chrono>
#include <cstdio>
#include <fstream>

namespace SoundEventBenchTest_cpp {

using namespace jasperengine;
namespace fs = std::filesystem;

namespace {

    class SoundEventBench : public scriptdata::ScriptDataTest {
    protected:
        Scene* scene = nullptr;
        bool wasAsync = false;

        void SetUp() override {
            ScriptDataTest::SetUp();
            wasAsync = Engine::isAsyncLoading();
            Engine::setAsyncLoading(false);
            AudioSystem::close();
            AudioSystem::setBackend(AudioBackend::Null);
            AudioSystem::configure(AudioConfig());
            AudioMixer::unload();
            SoundPool::clear();
            SoundEventLibrary::clear();
            AudioSystem::resetSoundEventRuntime();
            // 0.05 s of silence, 16-bit mono
            const uint32_t samples = 2205;
            std::ofstream out(root / "assets" / "c.wav", std::ios::binary);
            auto u32 = [&out](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
            auto u16 = [&out](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
            out.write("RIFF", 4); u32(36 + samples * 2); out.write("WAVEfmt ", 8); u32(16); u16(1); u16(1); u32(44100); u32(88200); u16(2); u16(16);
            out.write("data", 4); u32(samples * 2);
            for (uint32_t i = 0; i < samples; i++) u16(0);
            out.close();
            SoundEventDef def;
            def.mode = SoundEventMode::Shuffle;
            def.pitchMax = 1.0f;
            SoundEventClip clip;
            clip.clip.path = "c.wav";
            def.clips.push_back(clip);
            def.clips.push_back(clip);
            std::ofstream(root / "assets" / "e.soundevent", std::ios::binary) << SoundEventIO::write(def);
            scene = new Scene();
            Engine::setScene(scene);
        }

        void TearDown() override {
            Engine::removeScene(scene);
            delete scene;
            AudioSystem::close();
            AudioMixer::unload();
            SoundPool::clear();
            SoundEventLibrary::clear();
            AudioSystem::resetSoundEventRuntime();
            Engine::setAsyncLoading(wasAsync);
            ScriptDataTest::TearDown();
        }

        // seconds a play over `plays` plays of `name`, the voices stopped between batches so the
        // voice table stays small
        double timePlays(const char* name, int plays) {
            using Clock = std::chrono::steady_clock;
            double total = 0.0;
            for (int i = 0; i < plays; i++) {
                const auto start = Clock::now();
                SoundHandle handle = Audio::play(name);
                total += std::chrono::duration<double>(Clock::now() - start).count();
                EXPECT_TRUE(handle.isValid());
                handle.stop();
            }
            return total / plays;
        }
    };

}

TEST_F(SoundEventBench, StartEventAboveStartVoice) {
    // the first of each loads its file
    Audio::play("c.wav").stop();
    Audio::play("e.soundevent").stop();
    // no file access after the first load: the event plays with its file gone
    fs::remove(root / "assets" / "e.soundevent");
    const double clip = timePlays("c.wav", 2000);
    const double event = timePlays("e.soundevent", 2000);
    const double above = (event - clip) * 1e6;
    std::printf("[bench] startEvent above startVoice: %.2f us a voice (clip %.2f us, event %.2f us)\n", above, clip * 1e6, event * 1e6);
    if (const double slack = editor::test::perfSlack(); slack > 0.0) {
        EXPECT_LE(above, 15.0 * slack);
    }
}

// ambience-zones.md R15: the pass over 16 zones holding the listener, 4 of them needing line of sight,
// the best playing two looping events: its cost a frame once they play
TEST_F(SoundEventBench, AmbienceSixteenZonesPerFrame) {
    SoundEventDef bed;
    bed.mode = SoundEventMode::Sequence;
    SoundEventClip clip;
    clip.clip.path = "c.wav";
    bed.clips.push_back(clip);
    bed.loop = true;
    std::ofstream(root / "assets" / "bed1.soundevent", std::ios::binary) << SoundEventIO::write(bed);
    std::ofstream(root / "assets" / "bed2.soundevent", std::ios::binary) << SoundEventIO::write(bed);
    for (int i = 0; i < 16; i++) {
        const Entity entity = scene->createEntity();
        Transform transform;
        transform.worldPosition = Vector3((float)i, 0.0f, 0.0f);
        scene->addComponent<Transform>(entity, transform);
        AmbienceZoneComponent zone;
        zone.radius = 100.0f;
        zone.priority = i;
        zone.requireLineOfSight = i % 4 == 0;
        zone.events = {AssetRef("bed1.soundevent"), AssetRef("bed2.soundevent")};
        scene->addComponent<AmbienceZoneComponent>(entity, zone);
    }
    // the listener: an Audio Listener needs a camera's scene; a plain camera at the origin hears
    const Entity camera = scene->createEntity();
    scene->addComponent<Transform>(camera, Transform());
    CameraComponent component;
    component.type = CameraType::CAMERA_PERSPECTIVE;
    component.worldTarget = Vector3(0, 0, -1);
    component.steadyWorldUp = Vector3(0, 1, 0);
    scene->addComponent<CameraComponent>(camera, component);
    scene->setCamera(camera);
    for (int i = 0; i < 20; i++) Ambience::update(scene, 0.02);
    ASSERT_EQ(Ambience::status().events.size(), 2u) << "the best zone's two events play";

    using Clock = std::chrono::steady_clock;
    const int frames = 2000;
    const auto start = Clock::now();
    // 0.1 ms a frame: the four line-of-sight zones cast one ray each within the timed frames
    for (int i = 0; i < frames; i++) Ambience::update(scene, 0.0001);
    const double perFrame = std::chrono::duration<double>(Clock::now() - start).count() / frames * 1e6;
    std::printf("[bench] Ambience pass, 16 zones: %.2f us a frame\n", perFrame);
    if (const double slack = editor::test::perfSlack(); slack > 0.0) {
        EXPECT_LE(perFrame, 20.0 * slack);
    }
}

// ambience-zones.md R15: a fire of a scattered event costs at most 5 us above a play of the same
// event: the frames that fire once each, against the same frames with the play paused
TEST_F(SoundEventBench, ScatterFireAbovePlay) {
    SoundEventDef def;
    def.mode = SoundEventMode::Shuffle;
    SoundEventClip clip;
    clip.clip.path = "c.wav";
    def.clips = {clip, clip};
    def.scatter = SoundEventScatter{0.05f, 0.05f, 2.0f, 4.0f, 0.0f, 0.0f};
    std::ofstream(root / "assets" / "s.soundevent", std::ios::binary) << SoundEventIO::write(def);
    Audio::play("e.soundevent").stop();
    const double play = timePlays("e.soundevent", 2000);
    using Clock = std::chrono::steady_clock;
    AudioSystem* system = scene->getSystem<AudioSystem>().get();
    auto frames = [&](int count) {
        double total = 0.0;
        for (int i = 0; i < count; i++) {
            AudioMixer::update(0.05, 0.05);
            const auto start = Clock::now();
            system->update(0.05);
            total += std::chrono::duration<double>(Clock::now() - start).count();
        }
        return total / count;
    };
    SoundHandle handle = Audio::play("s.soundevent");
    ASSERT_TRUE(handle.isValid());
    frames(50);
    const double firing = frames(2000);
    handle.pause();
    frames(50);
    const double held = frames(2000);
    handle.stop();
    const double above = (firing - held - play) * 1e6;
    std::printf("[bench] scatter fire above a play: %.2f us (fire frame %.2f us, held frame %.2f us, play %.2f us)\n", above,
                firing * 1e6, held * 1e6, play * 1e6);
    if (const double slack = editor::test::perfSlack(); slack > 0.0) {
        EXPECT_LE(above, 5.0 * slack);
    }
}

}  // namespace SoundEventBenchTest_cpp
