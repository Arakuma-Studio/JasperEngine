// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// subsystem/ActionSystem timing: an action's speed applies once (its timecount already runs at
// the speed, durations are not divided by it again), a negative speed holds at the start, sprite
// animations stop on their last frame after its time (also a single frame one) and zero time
// frames cannot hang an update, sprite animations play their speed at every frame rate, a
// tween, track or nested clip calls its listeners once in each turn of a clip, a
// one-shot sprite animation plays once in a clip and holds its last frame, a one-shot particle
// system too, a
// non-looping Animation ends on its last keys, its tweens' and its nested clips' end,
// SpriteAnimation::setAnimation takes a range of only frame 0.
// (The old particle sprite modifier's end-time test is ParticleModules.SetOverAgeFramesStayInsideTheList.)

#include <gtest/gtest.h>

#include "Scene.h"
#include "subsystem/ActionSystem.h"
#include "action/Action.h"
#include "action/Animation.h"
#include "action/PositionTween.h"
#include "action/SpriteAnimation.h"
#include "action/keyframe/TranslateTracks.h"
#include "component/ActionComponent.h"
#include "component/ParticleSystemComponent.h"
#include "component/MeshComponent.h"
#include "component/SpriteAnimationComponent.h"
#include "component/SpriteComponent.h"
#include "component/Transform.h"
#include "object/ParticleSystem.h"
#include "subsystem/ParticleSubsystem.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ActionTimingTest_cpp {

using namespace jasperengine;

namespace {

    void step(Scene& scene, double dt, int count = 1) {
        for (int i = 0; i < count; i++) {
            scene.getSystem<ActionSystem>()->update(dt);
        }
    }

    Entity createTransformTarget(Scene& scene) {
        Entity target = scene.createEntity();
        scene.addComponent<Transform>(target, Transform());
        return target;
    }

    Entity createSpriteTarget(Scene& scene) {
        Entity target = scene.createEntity();
        scene.addComponent<MeshComponent>(target, MeshComponent());
        scene.addComponent<SpriteComponent>(target, SpriteComponent());
        return target;
    }

}

// ---- speed applies once

TEST(ActionSpeed, TweenAtSpeedTwoTakesHalfItsDuration) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
    tween.setTarget(target);
    tween.setSpeed(2.0f);
    tween.start();

    // 0.125 s steps at speed 2: the tween time moves 0.25 per update, from 0 on the first
    step(scene, 0.125, 3);
    EXPECT_FLOAT_EQ(tween.getTime(), 0.5f) << "half way after 0.25 s, not the end";
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 5.0f);

    step(scene, 0.125, 1);
    EXPECT_FLOAT_EQ(tween.getTime(), 0.75f);
    step(scene, 0.125, 1);
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 10.0f) << "the end after 0.5 s";
}

TEST(ActionSpeed, AnimationDurationIsInItsOwnTime) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 10.0f);

    Animation animation(&scene);
    animation.setDuration(1.0f);
    animation.addActionFrame(0.0f, 10.0f, tween.getEntity(), target);
    animation.setSpeed(2.0f);
    animation.start();

    // a 1 s animation at speed 2 runs 0.5 s
    step(scene, 0.125, 4);
    EXPECT_TRUE(animation.isRunning()) << "still running after 0.375 s";
    step(scene, 0.125, 1);
    EXPECT_TRUE(animation.isStopped()) << "stopped once its timecount reached 1 (0.5 s)";
}

TEST(ActionSpeed, LoopingAnimationWrapsAtItsDuration) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 10.0f);

    Animation animation(&scene);
    animation.setDuration(1.0f);
    animation.setLoop(true);
    animation.addActionFrame(0.0f, 10.0f, tween.getEntity(), target);
    animation.setSpeed(2.0f);
    animation.start();

    // 0.375 per update: 1.125 after three, which the fourth wraps to 0.125 and advances
    step(scene, 0.1875, 3);
    EXPECT_TRUE(animation.isRunning());
    EXPECT_FLOAT_EQ(animation.getTimeCount(), 1.125f) << "a 1 s loop has not wrapped at 0.5";
    step(scene, 0.1875, 1);
    EXPECT_FLOAT_EQ(animation.getTimeCount(), 0.5f) << "wrapped keeping the overshoot, then advanced";
}

TEST(ActionSpeed, NegativeSpeedHoldsAtTheStart) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
    tween.setTarget(target);
    tween.start();

    step(scene, 0.125, 3);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.375f);

    tween.setSpeed(-1.0f);
    step(scene, 0.125, 10);
    EXPECT_TRUE(tween.isRunning());
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.0f) << "plays back to the start and stays there";
    EXPECT_FLOAT_EQ(tween.getTime(), 0.0f);
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 0.0f);
}

// a non-looping Animation with a duration samples its tracks at the end of the clip on its last
// update at any speed: the duration is clip time (runtime-core spec 6.3)
TEST(ActionSpeed, NonLoopingAnimationEndsOnItsLastKeyAtSpeedTwo) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    TranslateTracks track(&scene, {0.0f, 1.0f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});

    Animation animation(&scene);
    animation.setDuration(1.0f);
    animation.addActionFrame(0.0f, 1.0f, track.getEntity(), target);
    animation.setSpeed(2.0f);
    animation.start();

    step(scene, 0.3, 4);
    EXPECT_TRUE(animation.isStopped());
    EXPECT_NEAR(scene.getComponent<Transform>(target).position.x, 10.0f, 1e-4f) << "the last key, not the pose at half the clip";
}

// ---- the end of a non-looping Animation

namespace {

    // Plays `clip` with an update that lands `before` seconds of clip time short of `end`, then the
    // one that ends it; the target's x afterwards
    float playToTheEnd(Scene& scene, Animation& clip, Entity target, float end, float before) {
        clip.start();
        step(scene, (end - before) / clip.getSpeed());
        EXPECT_TRUE(clip.isRunning());
        step(scene, 0.125);
        EXPECT_TRUE(clip.isStopped());
        return scene.getComponent<Transform>(target).position.x;
    }

}

// the loop-end tolerance ends a clip up to 1e-5 s early: its last key shows all the same (a Step
// key there never did, a linear track stopped short of its value)
TEST(AnimationEnd, AClipEndingAHairEarlyShowsItsLastKey) {
    struct Case { const char* name; float duration, start, frame, lastKey, speed, trackSpeed, offset, end; };
    const Case cases[] = {
        {"its duration ends it",          1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f, 0.0f, 1.0f},
        {"its actions end it",           -1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f, 0.0f, 1.0f},
        {"clip at speed 2",               1.0f, 0.0f,  0.0f, 1.0f,  2.0f, 1.0f, 0.0f, 1.0f},
        {"frame with a Start Time",       1.0f, 0.25f, 0.0f, 0.75f, 1.0f, 1.0f, 0.0f, 1.0f},
        {"Start Time, its actions end it", -1.0f, 0.7f, 0.0f, 0.6f, 1.0f, 1.0f, 0.0f, 1.3f},
        {"track at speed 2",             -1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 2.0f, 0.0f, 0.5f},
        {"track with a Start Offset",    -1.0f, 0.0f,  0.5f, 1.0f,  1.0f, 1.0f, 0.5f, 0.5f},
    };
    for (EaseType ease : {EaseType::LINEAR, EaseType::STEP}) {
        for (const Case& c : cases) {
            SCOPED_TRACE(std::string(c.name) + (ease == EaseType::STEP ? ", Step" : ", linear"));
            Scene scene;
            Entity target = createTransformTarget(scene);
            TranslateTracks track(&scene, {0.0f, c.lastKey}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});
            track.setEasing(0, ease);
            track.setSpeed(c.trackSpeed);
            track.setStartOffset(c.offset);

            Animation clip(&scene);
            clip.setDuration(c.duration);
            clip.addActionFrame(c.start, c.frame, track.getEntity(), target);
            clip.setSpeed(c.speed);

            EXPECT_NEAR(playToTheEnd(scene, clip, target, c.end, 5e-6f), 10.0f, 1e-5f);
        }
    }
}

// frame times summed in floats end a clip early by themselves: 144 Hz ends a 1 s clip at 0.99999827 s
// and 100, 120 and 144 Hz a 2 s one just below 2 s, on every play
TEST(AnimationEnd, EveryFrameRateShowsTheLastKey) {
    for (EaseType ease : {EaseType::LINEAR, EaseType::STEP}) {
        for (float length : {1.0f, 2.0f}) {
            for (int rate : {30, 60, 100, 120, 144}) {
                SCOPED_TRACE(std::to_string(rate) + " Hz, " + std::to_string(length) + (ease == EaseType::STEP ? " s, Step" : " s, linear"));
                Scene scene;
                Entity target = createTransformTarget(scene);
                TranslateTracks track(&scene, {0.0f, length}, {Vector3(0, 0, 0), Vector3(0.4f, 0, 0)});
                track.setEasing(0, ease);
                Animation clip(&scene);
                clip.setDuration(length);
                clip.addActionFrame(0.0f, track.getEntity(), target);
                clip.start();
                step(scene, 1.0f / (float)rate, (int)length * rate + 2);
                EXPECT_TRUE(clip.isStopped());
                EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 0.4f);
            }
        }
    }
}

// tweens and nested clips are sampled at the end as tracks are: they stopped up to a frame short of it
// (a nested clip only when its parent updates first, which is the order they were created in)
TEST(AnimationEnd, TweensAndNestedClipsReachTheirEnd) {
    for (const char* kind : {"tween", "tween in a nested clip", "nested clip, parent first", "nested clip, parent last",
                             "nested clip at speed 2"}) {
        for (float duration : {-1.0f, 1.0f}) {
            for (bool early : {false, true}) {
                SCOPED_TRACE(std::string(kind) + ", duration " + std::to_string(duration) + (early ? ", a hair early" : ", 0.3 s updates"));
                const std::string name = kind;
                const bool nested = name != "tween";
                const bool faster = name == "nested clip at speed 2";
                Scene scene;
                Entity target = createTransformTarget(scene);
                PositionTween tween(&scene);
                tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
                TranslateTracks track(&scene, {0.0f, faster ? 2.0f : 1.0f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});

                Animation first(&scene), second(&scene);
                Animation& clip = name == "nested clip, parent last" ? second : first;
                Animation& inner = name == "nested clip, parent last" ? first : second;
                const Entity action = name.rfind("tween", 0) == 0 ? tween.getEntity() : track.getEntity();
                if (nested) {
                    inner.addActionFrame(0.0f, action, target);
                    inner.setSpeed(faster ? 2.0f : 1.0f);
                    clip.addActionFrame(0.0f, inner.getEntity());
                } else {
                    clip.addActionFrame(0.0f, action, target);
                }
                clip.setDuration(duration);

                if (early) {
                    EXPECT_NEAR(playToTheEnd(scene, clip, target, 1.0f, 5e-6f), 10.0f, 1e-5f);
                } else {
                    clip.start();
                    step(scene, 0.3, 5);
                    EXPECT_TRUE(clip.isStopped());
                    EXPECT_NEAR(scene.getComponent<Transform>(target).position.x, 10.0f, 1e-5f);
                }
            }
        }
    }
}

// what ends with its clip stops before it, a tween as a track: each onStop is called once
TEST(AnimationEnd, ActionsStopBeforeTheirClip) {
    for (bool useTween : {false, true}) {
        SCOPED_TRACE(useTween ? "tween" : "track");
        Scene scene;
        Entity target = createTransformTarget(scene);
        TranslateTracks track(&scene, {0.0f, 1.0f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});
        PositionTween tween(&scene);
        tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
        const Entity action = useTween ? tween.getEntity() : track.getEntity();
        Animation clip(&scene);
        clip.addActionFrame(0.0f, action, target);

        std::vector<std::string> stopped;
        scene.getComponent<ActionComponent>(action).onStop.add("test", std::function<void()>([&stopped]() { stopped.push_back("action"); }));
        scene.getComponent<ActionComponent>(clip.getEntity()).onStop.add("test", std::function<void()>([&stopped]() { stopped.push_back("clip"); }));
        clip.start();
        step(scene, 0.3, 6);
        EXPECT_EQ(stopped, (std::vector<std::string>{"action", "clip"}));
    }
}

// the end moves no action back: a looping one does not start over, a frame shorter than its keys
// is sampled at the clip's time as on every other update
TEST(AnimationEnd, NothingJumpsBack) {
    {
        Scene scene;
        Entity target = createTransformTarget(scene);
        TranslateTracks track(&scene, {0.0f, 1.0f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});
        track.setLoop(true);
        Animation clip(&scene);
        clip.setDuration(1.0f);
        clip.addActionFrame(0.0f, track.getEntity(), target);
        EXPECT_NEAR(playToTheEnd(scene, clip, target, 1.0f, 5e-6f), 10.0f, 1e-3f) << "a looping track";
    }
    {
        Scene scene;
        Entity target = createTransformTarget(scene);
        PositionTween tween(&scene);
        tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
        tween.setLoop(true);
        Animation clip(&scene);
        clip.addActionFrame(0.0f, tween.getEntity(), target);
        clip.start();
        step(scene, 0.3, 5);
        EXPECT_TRUE(clip.isStopped());
        EXPECT_NEAR(scene.getComponent<Transform>(target).position.x, 9.0f, 1e-4f) << "a looping tween keeps its value";
    }
    {
        Scene scene;
        Entity target = createTransformTarget(scene);
        TranslateTracks track(&scene, {0.0f, 1.0f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});
        Animation clip(&scene);
        clip.addActionFrame(0.0f, 0.5f, track.getEntity(), target);
        clip.start();
        step(scene, 0.3, 3);
        EXPECT_TRUE(clip.isStopped());
        EXPECT_NEAR(scene.getComponent<Transform>(target).position.x, 6.0f, 1e-4f) << "a 0.5 s frame of a 1 s track";
    }
}

// ---- Start Offset and Random Start (runtime-core spec 6.7)

TEST(ActionStartOffset, TweenStartsAtItsOffset) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
    tween.setTarget(target);
    tween.setStartOffset(0.25f);
    tween.start();

    step(scene, 0.0, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.25f);
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 2.5f);
    // an update applies the value at the time it starts from, then advances
    step(scene, 0.25, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.5f) << "it plays on from there";
    step(scene, 0.0, 1);
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 5.0f);
}

TEST(ActionStartOffset, LoopingTweenWrapsAnOffsetPastItsPeriod) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f, true);
    tween.setTarget(target);
    tween.setStartOffset(2.25f);
    tween.start();

    step(scene, 0.0, 1);
    EXPECT_TRUE(tween.isRunning());
    EXPECT_NEAR(scene.getComponent<Transform>(target).position.x, 2.5f, 1e-4f) << "two whole cycles in, then a quarter";
}

TEST(ActionStartOffset, NonLoopingOffsetPastTheEndHoldsTheEnd) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
    tween.setTarget(target);
    tween.setStartOffset(5.0f);
    tween.start();

    step(scene, 0.0, 1);
    EXPECT_TRUE(tween.isStopped());
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(target).position.x, 10.0f);
}

TEST(ActionStartOffset, ResumeAfterPauseKeepsTheTime) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 4.0f);
    tween.setTarget(target);
    tween.setStartOffset(0.25f);
    tween.start();
    step(scene, 0.0, 1);
    step(scene, 0.5, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.75f);

    tween.pause();
    step(scene, 0.5, 1);
    tween.start();
    step(scene, 0.0, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.75f) << "a resume is no new run";

    tween.restart();
    step(scene, 0.0, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.25f) << "a restart is a new run: the offset again";
}

TEST(SpriteAnimationPause, ResumeGoesOnFromTheFrameItHolds) {
    Scene scene;
    const Entity target = createSpriteTarget(scene);
    scene.getComponent<MeshComponent>(target).numSubmeshes = 1;
    scene.getComponent<SpriteComponent>(target).sheet = AssetRef("hero.sheet");   // its frames are the shown ones
    SpriteAnimation anim(&scene);
    anim.setAnimation({4, 5, 6, 7}, {100, 100, 100, 100}, true);
    anim.setTarget(target);
    anim.start();
    step(scene, 0.0);
    step(scene, 0.25);
    const SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
    ASSERT_EQ(spriteanim.frameIndex, 2);

    anim.pause();
    step(scene, 1.0);
    EXPECT_EQ(spriteanim.frameIndex, 2);
    anim.start();
    step(scene, 0.0);
    EXPECT_EQ(spriteanim.frameIndex, 2) << "a resume is no new run";
    EXPECT_FLOAT_EQ(anim.getTimeCount(), 0.25f);
    step(scene, 0.0625);
    EXPECT_EQ(spriteanim.frameIndex, 3) << "the 50 ms its third frame had left";

    // other frames given while paused: their first one shows at once
    anim.pause();
    step(scene, 0.0);
    anim.setAnimation({8, 9}, {100, 100}, true);
    anim.start();
    step(scene, 0.0);
    EXPECT_EQ(scene.getComponent<SpriteComponent>(target).frame, 8);
    step(scene, 0.125);
    ASSERT_EQ(spriteanim.frameIndex, 1);

    anim.restart();
    step(scene, 0.0);
    EXPECT_EQ(spriteanim.frameIndex, 0) << "a restart is a new run";
    anim.stop();
    step(scene, 0.0);
    anim.start();
    step(scene, 0.0);
    EXPECT_EQ(spriteanim.frameIndex, 0);
}

TEST(SpriteAnimationPause, RestartAndStopThenStartBeginAgain) {
    Scene scene;
    SpriteAnimation anim(&scene);
    anim.setAnimation({4, 5, 6, 7}, {100, 100, 100, 100}, true);
    anim.setTarget(createSpriteTarget(scene));
    const SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
    for (const bool restart : {true, false}) {
        SCOPED_TRACE(restart ? "restart()" : "stop() then start() in one frame");
        anim.start();
        step(scene, 0.0);
        step(scene, 0.25);
        anim.pause();
        step(scene, 0.0);
        ASSERT_EQ(spriteanim.frameIndex, 2);
        if (restart) {
            anim.restart();
        } else {
            anim.stop();
            anim.start();
        }
        step(scene, 0.0);
        EXPECT_TRUE(anim.isRunning());
        EXPECT_EQ(spriteanim.frameIndex, 0);
        EXPECT_FLOAT_EQ(anim.getTimeCount(), 0.0f);
        anim.stop();
        step(scene, 0.0);
    }
}

TEST(ActionStartOffset, SpeedDoesNotScaleTheOffset) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 4.0f);
    tween.setTarget(target);
    tween.setSpeed(2.0f);
    tween.setStartOffset(0.5f);
    tween.start();

    step(scene, 0.0, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.5f) << "seconds of the action's own time";
    step(scene, 0.1, 1);
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.7f);
}

TEST(ActionStartOffset, NegativeOffsetIsZero) {
    Scene scene;
    PositionTween tween(&scene);
    tween.setStartOffset(-1.0f);
    EXPECT_FLOAT_EQ(tween.getStartOffset(), 0.0f);
}

namespace {
    // the start phases of two looping tweens with Random Start, after one update of 0 s
    std::vector<float> randomPhases(Scene& scene, bool restart = false) {
        std::vector<float> phases;
        std::vector<std::unique_ptr<PositionTween>> tweens;
        for (int i = 0; i < 2; i++) {
            auto tween = std::make_unique<PositionTween>(&scene);
            tween->setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f, true);
            tween->setTarget(createTransformTarget(scene));
            tween->setRandomStart(true);
            tween->start();
            tweens.push_back(std::move(tween));
        }
        step(scene, 0.0, 1);
        if (restart) {
            for (auto& tween : tweens) tween->restart();
            step(scene, 0.0, 1);
        }
        for (auto& tween : tweens) phases.push_back(tween->getTimeCount());
        return phases;
    }
}

TEST(ActionStartOffset, RandomStartIsDeterministicAndDiffersBetweenCopies) {
    Scene first;
    const std::vector<float> a = randomPhases(first);
    ASSERT_EQ(a.size(), 2u);
    for (float phase : a) {
        EXPECT_GE(phase, 0.0f);
        EXPECT_LT(phase, 1.0f) << "a point of one cycle";
    }
    EXPECT_NE(a[0], a[1]) << "copies start apart";

    Scene second;
    EXPECT_EQ(randomPhases(second), a) << "the same scene starts the same every playthrough";

    Scene third;
    const std::vector<float> restarted = randomPhases(third, true);
    EXPECT_NE(restarted[0], a[0]) << "each new run picks again";
}

TEST(ActionStartOffset, AnimationChildOffsetShiftsItsTrack) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    TranslateTracks track(&scene, {0.0f, 1.0f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)});
    track.setStartOffset(0.5f);

    Animation animation(&scene);
    animation.addActionFrame(0.0f, 1.0f, track.getEntity(), target);
    animation.setLoop(true);
    animation.start();

    step(scene, 0.0, 1);
    EXPECT_NEAR(scene.getComponent<Transform>(target).position.x, 5.0f, 1e-4f) << "the track starts half way";
}

TEST(ActionStartOffset, SpriteAnimationStartsOnTheOffsetFrame) {
    Scene scene;
    Entity target = createSpriteTarget(scene);

    SpriteAnimation anim(&scene);
    anim.setAnimation({0, 1, 2, 3}, {100, 100, 100, 100}, true);
    anim.setTarget(target);
    anim.setStartOffset(0.25f);
    anim.start();

    SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
    step(scene, 0.0, 1);
    EXPECT_EQ(spriteanim.frameIndex, 2) << "250 ms in: the third frame";
    step(scene, 0.05, 1);
    EXPECT_EQ(spriteanim.frameIndex, 3) << "its remaining 50 ms";

    // past the end of a non-looping one: the last frame, then it stops
    SpriteAnimation once(&scene);
    once.setAnimation({0, 1, 2}, {100, 100, 100}, false);
    once.setTarget(createSpriteTarget(scene));
    once.setStartOffset(10.0f);
    once.start();
    step(scene, 0.0, 1);
    EXPECT_EQ(scene.getComponent<SpriteAnimationComponent>(once.getEntity()).frameIndex, 2);
    step(scene, 0.01, 1);
    EXPECT_TRUE(once.isStopped());
}

// frames and frame times of different lengths wrap on their own: a looping cycle is lcm(3, 2) = 6 steps,
// 100 200 100 200 100 200 ms; a huge offset of a one-shot is its end (no overflow)
TEST(ActionStartOffset, SpriteOffsetWrapsMixedListsAndHugeOffsets) {
    Scene scene;
    SpriteAnimation anim(&scene);
    anim.setAnimation({0, 1, 2}, {100, 200}, true);
    anim.setTarget(createSpriteTarget(scene));
    anim.setStartOffset(10 * 0.9f + 0.35f);   // ten cycles, then 350 ms: 100 + 200 in, 50 into the third frame
    anim.start();
    step(scene, 0.0, 1);
    const SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
    EXPECT_EQ(spriteanim.frameIndex, 2);
    EXPECT_EQ(spriteanim.frameTimeIndex, 0) << "the third step takes the first frame time again";
    EXPECT_NEAR((double)spriteanim.spriteFrameCount, 50.0, 1.0);

    SpriteAnimation once(&scene);
    once.setAnimation({0, 1, 2}, {100, 100, 100}, false);
    once.setTarget(createSpriteTarget(scene));
    once.setStartOffset(1.0e7f);
    once.start();
    step(scene, 0.0, 1);
    EXPECT_EQ(scene.getComponent<SpriteAnimationComponent>(once.getEntity()).frameIndex, 2) << "the last frame";
    step(scene, 0.01, 1);
    EXPECT_TRUE(once.isStopped());
}

TEST(ActionStartOffset, PreviewIgnoresOffsets) {
    Scene scene;
    Entity target = createTransformTarget(scene);

    PositionTween tween(&scene);
    tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 1.0f);
    tween.setTarget(target);
    tween.setStartOffset(0.5f);
    tween.setRandomStart(true);
    tween.start();

    scene.getSystem<ActionSystem>()->updateActionPreview(0.0, tween.getEntity());
    EXPECT_FLOAT_EQ(tween.getTimeCount(), 0.0f) << "an editor preview starts at the clip's beginning";
}

TEST(ActionStartOffset, ParticleControllerIgnoresOffsets) {
    Scene scene;
    Entity system = createTransformTarget(scene);
    scene.addComponent<ParticleSystemComponent>(system, ParticleSystemComponent());

    Action controller(&scene);
    controller.setTarget(system);
    controller.setStartOffset(1.0f);
    controller.start();
    step(scene, 0.0, 1);
    EXPECT_FLOAT_EQ(controller.getTimeCount(), 0.0f) << "a Particle System has Start Delay and Prewarm instead";
}

// ---- sprite animations

TEST(SpriteAnimationStop, LastFrameKeepsItsTime) {
    Scene scene;
    Entity target = createSpriteTarget(scene);

    SpriteAnimation anim(&scene);
    anim.setAnimation({0, 1, 2}, {100, 100, 100}, false);
    anim.setTarget(target);
    anim.start();

    SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());

    // 50 ms steps: frame 1 at 100 ms, frame 2 at 200 ms, the end at 300 ms
    step(scene, 0.05, 4);
    EXPECT_EQ(spriteanim.frameIndex, 2);
    EXPECT_TRUE(anim.isRunning()) << "the last frame shows for its own time";
    step(scene, 0.05, 1);
    EXPECT_TRUE(anim.isRunning());
    step(scene, 0.05, 1);
    EXPECT_TRUE(anim.isStopped()) << "stopped after the 300 ms the three frames take";
    EXPECT_EQ(spriteanim.frameIndex, 2) << "stopped on its last frame";

    step(scene, 0.05, 4);
    EXPECT_EQ(spriteanim.frameIndex, 2);
}

// ---- the listeners of a clip's actions

namespace {

    // A clip of `duration` with one action of 0.3 s that moves its target to x = 10; "+" and "-": the
    // action's onStart and onStop, "S" and "E": the clip's
    struct ListenedClip {
        Scene scene;
        Animation clip{&scene};
        TranslateTracks track{&scene, {0.0f, 0.3f}, {Vector3(0, 0, 0), Vector3(10, 0, 0)}};
        PositionTween tween{&scene};
        Animation nested{&scene};
        TranslateTracks filler{&scene};
        Entity target = createTransformTarget(scene);
        std::string calls;

        // kind: 0 a track, 1 a tween, 2 a nested clip that ends before its track does
        ListenedClip(int kind, float duration, bool loop = false, float start = 0.0f) {
            tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 0.3f);
            Entity child = kind == 1 ? tween.getEntity() : track.getEntity();
            if (kind == 2) {
                track.setTimes({0.0f, 0.3f, 3.0f});
                track.setValues({Vector3(0, 0, 0), Vector3(10, 0, 0), Vector3(10, 0, 0)});
                nested.setDuration(0.3f);
                nested.addActionFrame(0.0f, child, target);
                child = nested.getEntity();
                listen(track.getEntity(), "(", ")");
            }
            listen(child, "+", "-");
            listen(clip.getEntity(), "S", "E");
            if (kind == 2) clip.addActionFrame(start, child);
            else clip.addActionFrame(start, child, target);
            filler.setTimes({0.0f, duration});
            filler.setValues({Vector3(0, 0, 0), Vector3(1, 0, 0)});
            clip.addActionFrame(0.0f, filler.getEntity(), createTransformTarget(scene));
            clip.setDuration(duration);
            clip.setLoop(loop);
        }

        void listen(Entity action, const char* start, const char* stop) {
            scene.getComponent<ActionComponent>(action).onStart.add("test", std::function<void()>([this, start]() { calls += start; }));
            scene.getComponent<ActionComponent>(action).onStop.add("test", std::function<void()>([this, stop]() { calls += stop; }));
        }

        // the calls of the next updates
        std::string go(int updates, double dt = 0.05, bool preview = false) {
            calls.clear();
            for (int i = 0; i < updates; i++) {
                if (preview) scene.getSystem<ActionSystem>()->updateAnimationPreview(dt, clip.getEntity());
                else step(scene, dt);
            }
            return calls;
        }

        float x() { return scene.getComponent<Transform>(target).position.x; }
        float& time() { return scene.getComponent<ActionComponent>(clip.getEntity()).timecount; }
    };

    const char* const kListenedKinds[] = {"track", "tween", "nested clip"};
}

// an action shorter than its clip calls onStart and onStop once and holds its end value (the clip
// started it again on every update to hold it, listeners included)
TEST(ActionListenersInClip, OnceInAClipThatLastsLonger) {
    for (int kind = 0; kind < 3; kind++) {
        for (double dt : {0.05, 0.1, 0.07, 1.0 / 60.0, 1.0 / 144.0}) {
            for (bool preview : {false, true}) {
                SCOPED_TRACE(std::string(kListenedKinds[kind]) + (preview ? ", preview" : ", Play") + ", updates of " + std::to_string(dt) + " s");
                ListenedClip once(kind, 1.0f);
                once.clip.start();
                const std::string first = once.go((int)(0.5 / dt), dt, preview);
                EXPECT_EQ(first, kind == 2 ? "S+(-)" : "S+-");
                for (int i = 0; i < (int)(0.4 / dt); i++) {
                    EXPECT_EQ(once.go(1, dt, preview), "");
                    EXPECT_FLOAT_EQ(once.x(), 10.0f) << "held";
                }
                EXPECT_EQ(once.go((int)(0.3 / dt) + 2, dt, preview), "E");
                EXPECT_FLOAT_EQ(once.x(), 10.0f);
            }
        }
    }
}

// once in each turn of a looping clip, also when the turn ends before the action does
TEST(ActionListenersInClip, OnceInEachTurnOfALoopingClip) {
    for (int kind = 0; kind < 3; kind++) {
        for (float duration : {1.0f, 0.3f, 0.2f}) {
            SCOPED_TRACE(std::string(kListenedKinds[kind]) + ", turns of " + std::to_string(duration) + " s");
            ListenedClip turns(kind, duration, true);
            turns.clip.start();
            // into the fourth turn
            std::string calls = turns.go((int)std::lround(duration * 3.5 / 0.05));
            turns.clip.stop();
            calls += turns.go(1);
            std::string own;
            for (char c : calls) if (c == '+' || c == '-') own += c;
            EXPECT_EQ(own, "+-+-+-+-") << calls;
            EXPECT_EQ(std::count(calls.begin(), calls.end(), '('), std::count(calls.begin(), calls.end(), ')'));
            if (kind == 2) {
                EXPECT_EQ(std::count(calls.begin(), calls.end(), '('), 4) << calls;
            }
        }
    }
}

// a clip that starts again, or whose time a script sets back, calls them again
TEST(ActionListenersInClip, AgainAfterARestartOrATimeSetBack) {
    for (int kind = 0; kind < 3; kind++) {
        SCOPED_TRACE(kListenedKinds[kind]);
        const std::string once = kind == 2 ? "+(-)" : "+-";
        ListenedClip again(kind, 2.0f);
        again.clip.start();
        EXPECT_EQ(again.go(20), "S" + once);
        again.clip.restart();
        EXPECT_EQ(again.go(20), "ES" + once) << "started again";
        again.time() = 0.0f;
        EXPECT_EQ(again.go(20), once) << "set back to its start";
        again.time() = 0.6f;
        EXPECT_EQ(again.go(10), "") << "set back to after its end";
        EXPECT_FLOAT_EQ(again.x(), 10.0f);

        ListenedClip later(kind, 2.0f, false, 0.25f);
        later.clip.start();
        EXPECT_EQ(later.go(20), "S" + once);
        later.time() = 0.0f;
        EXPECT_EQ(later.go(20), once) << "set back to before its Start Time";
    }
}

// backwards and forwards again calls them again once the clip comes back to before their action's end
TEST(ActionListenersInClip, AgainAfterTheClipRanBackwards) {
    for (int kind = 0; kind < 3; kind++) {
        SCOPED_TRACE(kListenedKinds[kind]);
        const std::string once = kind == 2 ? "+(-)" : "+-";
        ListenedClip rewound(kind, 3.0f, false, 0.25f);
        rewound.clip.start();
        EXPECT_EQ(rewound.go(20), "S" + once);
        rewound.clip.setSpeed(-1);
        EXPECT_EQ(rewound.go(5), "") << "back to after its end";
        rewound.clip.setSpeed(1);
        EXPECT_EQ(rewound.go(5), "");
        rewound.clip.setSpeed(-1);
        EXPECT_EQ(rewound.go(12), "") << "back to before its end";
        rewound.clip.setSpeed(1);
        EXPECT_EQ(rewound.go(12), once);
        rewound.clip.setSpeed(-1);
        EXPECT_EQ(rewound.go(30), "") << "back to the clip's start, which holds";
        rewound.clip.setSpeed(1);
        EXPECT_EQ(rewound.go(20), once);
        EXPECT_FLOAT_EQ(rewound.x(), 10.0f);
    }
}

// one that is held is not one that ended when it is played on its own afterwards
TEST(ActionListenersInClip, OnItsOwnAfterTheClip) {
    ListenedClip alone(1, 0.6f);
    alone.clip.start();
    EXPECT_EQ(alone.go(20), "S+-E");
    alone.tween.start();
    EXPECT_EQ(alone.go(20), "+-");
}

// ---- sprite animations in a clip

namespace {

    // Three frames of 125 ms in a clip, 62.5 ms updates: the frame shown after each update
    struct SpriteClip {
        Scene scene;
        SpriteAnimation sprite{&scene};
        TranslateTracks track{&scene};
        Animation clip{&scene};

        // `duration`: the clip's, with a track that long, or -1: as long as its sprite animation
        explicit SpriteClip(float duration, bool spriteLoop = false, float start = 0.0f) {
            sprite.setAnimation({0, 1, 2}, {125, 125, 125}, spriteLoop);
            clip.setDuration(duration);
            clip.addActionFrame(start, sprite.getEntity(), createSpriteTarget(scene));
            if (duration > 0) {
                track.setTimes({0.0f, duration});
                track.setValues({Vector3(0, 0, 0), Vector3(1, 0, 0)});
                clip.addActionFrame(0.0f, track.getEntity(), createTransformTarget(scene));
            }
        }

        float& time() { return scene.getComponent<ActionComponent>(clip.getEntity()).timecount; }
        int shown() { return scene.getComponent<SpriteAnimationComponent>(sprite.getEntity()).frameIndex; }

        std::string play(int updates, bool preview = false, double dt = 0.0625) {
            clip.start();
            return go(updates, preview, dt);
        }

        std::string go(int updates, bool preview = false, double dt = 0.0625) {
            std::string frames;
            for (int i = 0; i < updates; i++) {
                if (preview) scene.getSystem<ActionSystem>()->updateAnimationPreview(dt, clip.getEntity());
                else step(scene, dt);
                frames += std::to_string(shown());
            }
            return frames;
        }
    };

}

// Loop off plays once in the clip and holds the last frame until the clip ends, in Play and in the
// editor's preview (the clip started it again to hold its value, which showed the first frame)
TEST(SpriteAnimationInClip, OneShotPlaysOnceAndHoldsItsLastFrame) {
    for (bool preview : {false, true}) {
        SCOPED_TRACE(preview ? "preview" : "Play");
        SpriteClip longer(1.0f);
        EXPECT_EQ(longer.play(18, preview), "011222222222222222") << "a clip longer than its sprite animation";
        EXPECT_TRUE(longer.clip.isStopped());
        SpriteClip same(-1.0f);
        EXPECT_EQ(same.play(9, preview), "011222222") << "a clip as long as its sprite animation";
        EXPECT_TRUE(same.clip.isStopped());

        for (double dt : {0.125, 0.124999, 0.1, 0.07, 1.0 / 60.0, 1.0 / 144.0, 0.4}) {
            for (float duration : {-1.0f, 1.0f}) {
                SCOPED_TRACE("updates of " + std::to_string(dt) + " s, duration " + std::to_string(duration));
                SpriteClip any(duration);
                const std::string frames = any.play((int)(1.0 / dt) + 3, preview, dt);
                EXPECT_TRUE(any.clip.isStopped());
                EXPECT_TRUE(std::is_sorted(frames.begin(), frames.end())) << frames;
                EXPECT_EQ(frames.back(), '2');
            }
        }
    }
}

// each turn of a looping clip starts it again from its first frame, one still running included
TEST(SpriteAnimationInClip, EachTurnOfALoopingClipStartsItAgain) {
    SpriteClip longer(0.625f);
    longer.clip.setLoop(true);
    EXPECT_EQ(longer.play(30), "0112222222" "0112222222" "0112222222");

    SpriteClip shorter(0.25f);
    shorter.clip.setLoop(true);
    EXPECT_EQ(shorter.play(12), "0112" "0112" "0112") << "a clip shorter than its sprite animation";

    SpriteClip later(0.625f, false, 0.125f);
    later.clip.setLoop(true);
    EXPECT_EQ(later.play(20), "0001122222" "2201122222") << "the last frame holds until its Start Time";
}

// a script that sets the clip's time back plays it again, not when it had ended at that time too
TEST(SpriteAnimationInClip, TimeSetBackPlaysItAgain) {
    SpriteClip set(2.0f);
    EXPECT_EQ(set.play(12), "011222222222");
    set.time() = 0.0f;
    EXPECT_EQ(set.go(6), "011222");
    set.time() = 0.5f;
    EXPECT_EQ(set.go(6), "222222");

    SpriteClip later(2.0f, false, 0.25f);
    later.play(16);
    later.time() = 0.0f;
    EXPECT_EQ(later.go(12), "222201122222") << "from its Start Time";
}

// a nested clip's own clock runs ahead of a slower outer clip: uneven updates set no time back
TEST(SpriteAnimationInClip, UnevenUpdatesDoNotPlayItAgain) {
    for (bool outerFirst : {true, false}) {
        SCOPED_TRACE(outerFirst ? "outer updates first" : "nested updates first");
        Scene scene;
        Animation first(&scene), second(&scene);
        Animation& outer = outerFirst ? first : second;
        Animation& nested = outerFirst ? second : first;
        SpriteAnimation sprite(&scene);
        sprite.setAnimation({0, 1, 2}, {125, 125, 125}, false);
        nested.addActionFrame(0.0f, sprite.getEntity(), createSpriteTarget(scene));
        nested.setDuration(3.0f);
        outer.addActionFrame(0.0f, nested.getEntity());
        outer.setSpeed(0.25f);
        outer.start();
        std::string frames;
        for (int i = 0; i < 40; i++) {
            step(scene, i % 2 ? 0.1 : 0.005);
            frames += std::to_string(scene.getComponent<SpriteAnimationComponent>(sprite.getEntity()).frameIndex);
        }
        EXPECT_TRUE(std::is_sorted(frames.begin(), frames.end())) << frames;
        EXPECT_EQ(frames.back(), '2');
    }
}

// Every place a clip can turn at after it ran backwards, and every time a script can set: how often a
// one-shot sprite animation plays and a tween calls onStart (+) and onStop (-). Both start at 0.25 s and
// end at 0.625 s; updates of 0.0625 s
TEST(ActionInClip, EveryTurnAndEveryTimeSet) {
    constexpr float kForwards = 1, kBackwards = -1, kStill = 0, kSet = 2;
    struct Step { float what; float amount; }; // a speed and its updates, or kSet and a time
    struct Case { const char* name; std::vector<Step> steps; int plays; const char* calls; bool loop = false; };
    const Case cases[] = {
        {"turn before its start", {{kForwards, 12}, {kBackwards, 10}, {kForwards, 12}}, 2, "+-+-"},
        {"turn at its start", {{kForwards, 12}, {kBackwards, 8}, {kForwards, 12}}, 2, "+-+-"},
        {"turn inside it, after it ended", {{kForwards, 12}, {kBackwards, 4}, {kForwards, 12}}, 1, "+-+-"},
        {"turn inside it, while it runs", {{kForwards, 7}, {kBackwards, 2}, {kForwards, 14}}, 1, "+-"},
        {"turn before its start, while it runs", {{kForwards, 5}, {kBackwards, 2}, {kForwards, 14}}, 1, "+-"},
        {"turn after its end", {{kForwards, 16}, {kBackwards, 4}, {kForwards, 12}}, 1, "+-"},
        {"rest at 0", {{kForwards, 12}, {kBackwards, 30}, {kForwards, 12}}, 2, "+-+-"},
        {"rest at 0, stopped there", {{kForwards, 12}, {kBackwards, 16}, {kStill, 8}, {kForwards, 12}}, 2, "+-+-"},
        {"stopped before its start", {{kForwards, 12}, {kBackwards, 10}, {kStill, 8}, {kForwards, 12}}, 2, "+-+-"},
        {"stopped after its end", {{kForwards, 16}, {kBackwards, 4}, {kStill, 8}, {kForwards, 12}}, 1, "+-"},
        {"no turn", {{kForwards, 12}, {kBackwards, 30}, {kStill, 8}}, 1, "+-"},
        {"two turns", {{kForwards, 12}, {kBackwards, 10}, {kForwards, 12}, {kBackwards, 30}, {kForwards, 12}}, 3, "+-+-+-"},
        {"a turn, then the next turn of a looping clip", {{kForwards, 12}, {kBackwards, 10}, {kForwards, 28}}, 3, "+-+-+-", true},
        {"set back to before its start", {{kForwards, 12}, {kSet, 0.125f}, {kForwards, 12}}, 2, "+-+-"},
        {"set back to 0", {{kForwards, 12}, {kSet, 0}, {kForwards, 14}}, 2, "+-+-"},
        // (not as a turn there: a time set back inside it starts it from its beginning)
        {"set back to inside it", {{kForwards, 12}, {kSet, 0.5f}, {kForwards, 12}}, 2, "+-+-"},
        {"set back to after its end", {{kForwards, 16}, {kSet, 0.75f}, {kForwards, 12}}, 1, "+-"},
        {"set forwards after its end", {{kForwards, 12}, {kSet, 1.5f}, {kForwards, 12}}, 1, "+-"},
        {"set forwards over its first start", {{kForwards, 2}, {kSet, 1.5f}, {kForwards, 12}}, 1, "+-"},
        {"set forwards after it ran back inside it", {{kForwards, 12}, {kBackwards, 4}, {kSet, 1.5f}, {kForwards, 12}}, 1, "+-"},
        {"set forwards after it ran back past its start", {{kForwards, 12}, {kBackwards, 10}, {kSet, 1.5f}, {kForwards, 12}}, 1, "+-"},
        {"set back further while it runs backwards", {{kForwards, 16}, {kBackwards, 4}, {kSet, 0.125f}, {kForwards, 12}}, 2, "+-+-"}};
    for (const Case& c : cases) {
        SCOPED_TRACE(c.name);
        SpriteClip clip(c.loop ? 1.0f : 3.0f, false, 0.25f);
        PositionTween tween(&clip.scene);
        tween.setAction(Vector3(0, 0, 0), Vector3(10, 0, 0), 0.375f);
        clip.clip.addActionFrame(0.25f, tween.getEntity(), createTransformTarget(clip.scene));
        std::string calls, frames;
        ActionComponent& listened = clip.scene.getComponent<ActionComponent>(tween.getEntity());
        listened.onStart.add("test", std::function<void()>([&calls]() { calls += "+"; }));
        listened.onStop.add("test", std::function<void()>([&calls]() { calls += "-"; }));
        clip.clip.setLoop(c.loop);
        clip.clip.start();
        for (const Step& s : c.steps) {
            if (s.what == kSet) {
                clip.time() = s.amount;
                continue;
            }
            clip.clip.setSpeed(s.what);
            frames += clip.go((int)s.amount);
        }
        frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
        std::string plays;
        for (int i = 0; i < c.plays; i++) plays += "012";
        EXPECT_EQ(frames, plays);
        EXPECT_EQ(calls, c.calls);
    }
}

// the same inside a nested clip, when the outer clip runs backwards past it
TEST(SpriteAnimationInClip, NestedClipThatRanBackwardsPlaysItAgain) {
    // the sprite animation starts at 0.375 s of the outer clip, in a nested clip that starts at 0.25 s
    struct Case { const char* name; int backwards; const char* shown; };
    const Case cases[] = {{"to the outer clip's start", 30, "012012"},
                          {"into the nested clip, before its Start Time", 11, "012012"},
                          {"into the nested clip, after its Start Time", 8, "012"}};
    for (const Case& c : cases) for (bool outerFirst : {true, false}) for (float duration : {-1.0f, 5.0f}) {
        SCOPED_TRACE(std::string(c.name) + (outerFirst ? ", outer updates first" : ", nested updates first") + ", nested duration " + std::to_string(duration));
        Scene scene;
        Animation first(&scene), second(&scene);
        Animation& outer = outerFirst ? first : second;
        Animation& nested = outerFirst ? second : first;
        SpriteAnimation sprite(&scene);
        sprite.setAnimation({0, 1, 2}, {125, 125, 125}, false);
        nested.addActionFrame(0.125f, sprite.getEntity(), createSpriteTarget(scene));
        nested.setDuration(duration);
        outer.addActionFrame(0.25f, nested.getEntity());
        TranslateTracks track(&scene, {0.0f, 4.0f}, {Vector3(0, 0, 0), Vector3(1, 0, 0)});
        outer.addActionFrame(0.0f, track.getEntity(), createTransformTarget(scene));
        outer.start();
        std::string frames;
        auto go = [&](int updates) {
            for (int i = 0; i < updates; i++) {
                step(scene, 0.0625);
                frames += std::to_string(scene.getComponent<SpriteAnimationComponent>(sprite.getEntity()).frameIndex);
            }
        };
        go(16);
        outer.setSpeed(-1);
        go(c.backwards);
        outer.setSpeed(1);
        go(20);
        frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
        EXPECT_EQ(frames, c.shown);
    }
}

// Loop on repeats until the clip ends
TEST(SpriteAnimationInClip, LoopingOneRepeats) {
    SpriteClip looping(1.0f, true);
    EXPECT_EQ(looping.play(16), "0112200112200112");
    EXPECT_TRUE(looping.clip.isRunning());
}

// a turn of the outer clip is one for the sprite animations of a nested clip too
TEST(SpriteAnimationInClip, NestedClipPlaysItOncePerTurn) {
    for (bool outerFirst : {true, false}) for (bool setBack : {false, true}) {
        SCOPED_TRACE(outerFirst ? "outer updates first" : "nested updates first");
        Scene scene;
        Animation first(&scene), second(&scene);
        Animation& outer = outerFirst ? first : second;
        Animation& nested = outerFirst ? second : first;
        SpriteAnimation sprite(&scene);
        sprite.setAnimation({0, 1, 2}, {125, 125, 125}, false);
        nested.addActionFrame(0.0f, sprite.getEntity(), createSpriteTarget(scene));
        outer.addActionFrame(0.0f, nested.getEntity());
        TranslateTracks track(&scene, {0.0f, 1.0f}, {Vector3(0, 0, 0), Vector3(1, 0, 0)});
        outer.addActionFrame(0.0f, track.getEntity(), createTransformTarget(scene));
        // a script that sets the time back does as a turn
        outer.setLoop(!setBack);
        outer.setDuration(setBack ? 10.0f : 1.0f);
        outer.start();
        std::string turns;
        int before = -1;
        for (int i = 0; i < 46; i++) {
            float& time = scene.getComponent<ActionComponent>(outer.getEntity()).timecount;
            if (setBack && time >= 1.0f) time = 0.0f;
            step(scene, 0.0625);
            const int now = scene.getComponent<SpriteAnimationComponent>(sprite.getEntity()).frameIndex;
            if (now != before) turns += std::to_string(now);
            before = now;
        }
        EXPECT_EQ(turns, "012012012") << "three turns, each once";
    }
}

// ---- particle systems in a clip

namespace {

    // A burst of 4 particles at the start of a 0.2 s effect of at most 10, in a clip with a track of
    // `duration`, updates of 1/60 s
    struct BurstClip {
        Scene scene;
        ParticleSystem system{&scene};
        Action controller{&scene};
        TranslateTracks track{&scene};
        Animation clip{&scene};
        std::vector<unsigned int> counts; // the living particles after each update
        std::vector<double> times;        // the system's time after each update

        explicit BurstClip(float duration, float lifetime = 0.1f, const std::string& settings = R"("looping": false)") {
            system.setPlayOnAwake(false);
            EXPECT_TRUE(system.setInlineEffect(R"({"version": 1, "duration": 0.2, "maxParticles": 10, )" + settings +
                R"(, "modules": [{"type": "main", "startSpeed": 0, "startLifetime": )" + std::to_string(lifetime) +
                R"(}, {"type": "emission", "rateOverTime": 0, "bursts": [{"time": 0, "count": 4}]}, {"type": "shape", "enabled": false}]})"));
            track.setTimes({0.0f, duration});
            track.setValues({Vector3(0, 0, 0), Vector3(1, 0, 0)});
            clip.setDuration(duration);
            clip.addActionFrame(0.0f, controller.getEntity(), system.getEntity());
            clip.addActionFrame(0.0f, track.getEntity(), createTransformTarget(scene));
        }

        // the updates in which particles were added
        std::vector<int> play(int updates, bool preview = false) {
            std::vector<int> bursts;
            for (int i = 0; i < updates; i++) {
                const unsigned int before = system.getParticleCount();
                if (preview) {
                    scene.getSystem<ActionSystem>()->updateAnimationPreview(1.0 / 60.0, clip.getEntity());
                } else {
                    step(scene, 1.0 / 60.0);
                    scene.getSystem<ParticleSubsystem>()->update(1.0 / 60.0);
                }
                counts.push_back(system.getParticleCount());
                times.push_back(system.getTime());
                if (counts.back() > before) bursts.push_back(i);
            }
            return bursts;
        }
    };

    void expectBurstsAt(const std::vector<int>& bursts, const std::vector<int>& expected) {
        EXPECT_EQ(bursts.size(), expected.size()) << ::testing::PrintToString(bursts);
        for (size_t i = 0; i < std::min(bursts.size(), expected.size()); i++) EXPECT_NEAR(bursts[i], expected[i], 2) << ::testing::PrintToString(bursts);
    }

}

// Loop off plays once in the clip (the clip played the system again each time it had ended)
TEST(ParticleSystemInClip, OneShotPlaysOnce) {
    for (bool preview : {false, true}) {
        SCOPED_TRACE(preview ? "preview" : "Play");
        BurstClip once(2.0f);
        once.clip.start();
        expectBurstsAt(once.play(115, preview), {0});
        EXPECT_TRUE(once.clip.isRunning());
        EXPECT_EQ(once.system.getParticleCount(), 0u);
    }
}

// each turn of a looping clip emits its burst, and the living particles of the turn before stay
TEST(ParticleSystemInClip, EachTurnOfALoopingClipStartsItAgain) {
    for (bool preview : {false, true}) {
        SCOPED_TRACE(preview ? "preview" : "Play");
        BurstClip turns(0.5f);
        turns.clip.setLoop(true);
        turns.clip.start();
        expectBurstsAt(turns.play(110, preview), {0, 30, 60, 90});

        BurstClip shorter(0.5f, 0.7f);
        shorter.clip.setLoop(true);
        shorter.clip.start();
        expectBurstsAt(shorter.play(110, preview), {0, 30, 60, 90});
        EXPECT_EQ(shorter.counts[25], 4u);
        EXPECT_EQ(shorter.counts[35], 8u) << "the living ones and one burst";
        EXPECT_EQ(shorter.counts[50], 4u) << "the first ones died in their own time";

        // a turn shorter than the emission too, and only what Max Particles leaves room for
        BurstClip full(0.15f, 3.0f);
        full.clip.setLoop(true);
        full.clip.start();
        full.play(40, preview);
        EXPECT_EQ(full.counts[5], 4u);
        EXPECT_EQ(full.counts[14], 8u);
        EXPECT_EQ(full.counts[23], 10u);
        EXPECT_EQ(full.counts[39], 10u);
    }
}

// an Analytic effect places all its particles by one clock: it starts again once the last has died
TEST(ParticleSystemInClip, AnalyticStartsAgainAfterItsLastParticle) {
    const std::string analytic = R"("looping": false, "simulationMode": "analytic")";
    for (bool preview : {false, true}) {
        SCOPED_TRACE(preview ? "preview" : "Play");
        BurstClip once(2.0f, 0.1f, analytic);
        once.clip.start();
        expectBurstsAt(once.play(115, preview), {0});

        BurstClip turns(0.5f, 0.1f, analytic);
        turns.clip.setLoop(true);
        turns.clip.start();
        expectBurstsAt(turns.play(110, preview), {0, 30, 60, 90});

        BurstClip shorter(0.5f, 0.7f, analytic);
        shorter.clip.setLoop(true);
        shorter.clip.start();
        shorter.play(110, preview);
        // it starts in the update the last particle dies in: its time begins again, the count never drops
        std::vector<int> starts;
        for (int i = 1; i < 110; i++) if (shorter.times[i] < shorter.times[i - 1]) starts.push_back(i);
        expectBurstsAt(starts, {42, 84});
        for (int i = 2; i < 110; i++) EXPECT_EQ(shorter.counts[i], 4u) << "update " << i;
    }
}

// the Stop Action (here Disable) runs when the effect ended, not at a turn its particles outlive
TEST(ParticleSystemInClip, StopActionInALoopingClip) {
    for (const char* mode : {"simulated", "analytic"}) {
        SCOPED_TRACE(mode);
        const std::string settings = std::string(R"("looping": false, "stopAction": "disable", "simulationMode": ")") + mode + "\"";
        BurstClip outlived(0.5f, 0.7f, settings);
        outlived.clip.setLoop(true);
        outlived.clip.start();
        outlived.play(110);
        EXPECT_TRUE(outlived.system.isActive());
        outlived.clip.stop();
        outlived.play(60);
        EXPECT_FALSE(outlived.system.isActive()) << "the clip stopped, then its last particle died";

        BurstClip ended(0.5f, 0.1f, settings);
        ended.clip.setLoop(true);
        ended.clip.start();
        ended.play(10);
        EXPECT_TRUE(ended.system.isActive());
        ended.play(15);
        EXPECT_FALSE(ended.system.isActive());
    }
}

// a clip started again while the particles of its last run live emits at once and keeps them, a system
// that already emits as the clip starts (Play On Awake) goes on, a seek of the preview starts clean
TEST(ParticleSystemInClip, StartOfTheClip) {
    BurstClip again(0.3f, 1.0f);
    again.clip.start();
    again.play(24);
    ASSERT_TRUE(again.clip.isStopped());
    ASSERT_EQ(again.system.getParticleCount(), 4u);
    again.clip.start();
    again.play(3);
    EXPECT_EQ(again.system.getParticleCount(), 8u);

    BurstClip awake(2.0f);
    awake.system.play();
    awake.play(3);
    awake.clip.start();
    awake.play(2);
    EXPECT_EQ(awake.system.getParticleCount(), 4u);

    BurstClip seek(2.0f, 1.0f);
    for (int i = 0; i < 3; i++) {
        // as the Animation window does
        for (Entity entity : {seek.clip.getEntity(), seek.controller.getEntity()}) {
            ActionComponent& action = seek.scene.getComponent<ActionComponent>(entity);
            action.state = ActionState::Stopped;
            action.timecount = 0.0f;
            action.startTrigger = entity == seek.clip.getEntity();
        }
        seek.play(20, true);
        EXPECT_EQ(seek.system.getParticleCount(), 4u) << "seek " << i;
    }
}

// a clip that runs backwards to its start, then forwards, plays it again, unless it still plays
TEST(ParticleSystemInClip, ClipThatRanBackwardsPlaysItAgain) {
    for (const char* mode : {"simulated", "analytic"}) for (float lifetime : {0.1f, 1.5f}) {
        SCOPED_TRACE(std::string(mode) + ", particles live " + std::to_string(lifetime) + " s");
        BurstClip rewound(3.0f, lifetime, std::string(R"("looping": false, "simulationMode": ")") + mode + "\"");
        rewound.clip.start();
        expectBurstsAt(rewound.play(30), {0});
        rewound.clip.setSpeed(-1);
        expectBurstsAt(rewound.play(40), {});
        rewound.clip.setSpeed(1);
        expectBurstsAt(rewound.play(40), lifetime < 1 ? std::vector<int>{0} : std::vector<int>{});
    }
}

// Loop on repeats until the clip ends
TEST(ParticleSystemInClip, LoopingOneRepeats) {
    // (no camera sees it here, and a looping effect pauses unseen by default)
    BurstClip looping(2.0f, 0.1f, R"("looping": true, "cullingMode": "alwaysSimulate")");
    looping.clip.start();
    EXPECT_GE(looping.play(115).size(), 9u);
    EXPECT_TRUE(looping.clip.isRunning());
}

TEST(SpriteAnimationStop, SingleFrameAnimationStops) {
    Scene scene;
    Entity target = createSpriteTarget(scene);

    SpriteAnimation anim(&scene);
    anim.setAnimation(0, 0, 100, false);
    anim.setTarget(target);
    anim.start();

    step(scene, 0.05, 1);
    EXPECT_TRUE(anim.isRunning());
    step(scene, 0.05, 1);
    EXPECT_TRUE(anim.isStopped());
    EXPECT_EQ(scene.getComponent<SpriteAnimationComponent>(anim.getEntity()).frameIndex, 0);
}

TEST(SpriteAnimationStop, ZeroTimeFramesAdvanceOncePerUpdate) {
    Scene scene;
    Entity target = createSpriteTarget(scene);

    SpriteAnimation anim(&scene);
    anim.setAnimation({0, 1, 2}, {0, 0, 0}, true);
    anim.setTarget(target);
    anim.start();

    SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());

    // would never leave the first update before
    step(scene, 0.016, 1);
    EXPECT_EQ(spriteanim.frameIndex, 1);
    step(scene, 0.016, 1);
    EXPECT_EQ(spriteanim.frameIndex, 2);
    step(scene, 0.016, 1);
    EXPECT_EQ(spriteanim.frameIndex, 0);
    EXPECT_TRUE(anim.isRunning());
}

TEST(SpriteAnimationStop, SpeedScalesFrameTimes) {
    Scene scene;
    Entity target = createSpriteTarget(scene);

    SpriteAnimation anim(&scene);
    anim.setAnimation({0, 1, 2}, {100, 100, 100}, false);
    anim.setTarget(target);
    anim.setSpeed(2.0f);
    anim.start();

    step(scene, 0.05, 2);
    EXPECT_EQ(scene.getComponent<SpriteAnimationComponent>(anim.getEntity()).frameIndex, 2);
    step(scene, 0.05, 1);
    EXPECT_TRUE(anim.isStopped()) << "300 ms of frames at speed 2 take 150 ms";
}

// ---- the same speed at every frame rate: a frame is rarely a whole number of milliseconds

namespace {

    constexpr int kFrameRates[] = {30, 60, 144, 360, 2000};
    constexpr int kSpriteFrameTimes[] = {70, 110, 90, 130};   // no update below skips a whole 400 ms cycle

    // where a sprite animation of kSpriteFrameTimes is in its cycle, in ms
    double spritePosition(const SpriteAnimationComponent& spriteanim) {
        double position = spriteanim.spriteFrameCount;
        for (int i = 0; i < spriteanim.frameIndex; i++) position += kSpriteFrameTimes[i];
        return position;
    }

    // the animation's own time that passes in `seconds` of updates at `fps`, in ms
    double playedMs(Scene& scene, const SpriteAnimationComponent& spriteanim, int fps, double seconds) {
        double played = 0;
        double from = spritePosition(spriteanim);
        for (int i = 0; i < (int)std::lround(fps * seconds); i++) {
            step(scene, 1.0 / fps);
            const double to = spritePosition(spriteanim);
            played += to >= from ? to - from : to - from + 400;
            from = to;
        }
        return played;
    }

}

TEST(SpriteAnimationFrameRate, LoopPlaysItsSpeedForTenSeconds) {
    for (const float speed : {1.0f, 0.1f, 0.37f, 2.5f, -1.0f}) {
        for (const int fps : kFrameRates) {
            SCOPED_TRACE("speed " + std::to_string(speed) + " at " + std::to_string(fps) + " fps");
            Scene scene;
            SpriteAnimation anim(&scene);
            anim.setAnimation({0, 1, 2, 3}, {70, 110, 90, 130}, true);
            anim.setTarget(createSpriteTarget(scene));
            anim.setSpeed(speed);
            anim.start();
            step(scene, 0.0);

            const SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
            // a negative speed holds the frame
            EXPECT_NEAR(playedMs(scene, spriteanim, fps, 10.0), 10000.0 * std::max(speed, 0.0f), 1.5);
        }
    }
}

TEST(SpriteAnimationFrameRate, PauseHoldsAndResumeKeepsTheSpeed) {
    for (const int fps : kFrameRates) {
        SCOPED_TRACE(std::to_string(fps) + " fps");
        Scene scene;
        SpriteAnimation anim(&scene);
        anim.setAnimation({0, 1, 2, 3}, {70, 110, 90, 130}, true);
        anim.setTarget(createSpriteTarget(scene));
        anim.start();
        step(scene, 0.0);

        const SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
        EXPECT_NEAR(playedMs(scene, spriteanim, fps, 5.0), 5000.0, 1.5);
        anim.pause();
        step(scene, 0.0);
        EXPECT_EQ(playedMs(scene, spriteanim, fps, 1.0), 0.0) << "paused";
        anim.start();
        step(scene, 0.0);
        EXPECT_NEAR(playedMs(scene, spriteanim, fps, 5.0), 5000.0, 1.5);
    }
}

TEST(SpriteAnimationFrameRate, OneShotEndsOnTime) {
    for (const int fps : kFrameRates) {
        SCOPED_TRACE(std::to_string(fps) + " fps");
        Scene scene;
        SpriteAnimation anim(&scene);
        anim.setAnimation({0, 1, 2, 3}, {70, 110, 90, 130}, false);
        anim.setTarget(createSpriteTarget(scene));
        anim.start();
        step(scene, 0.0);

        int updates = 0;
        while (anim.isRunning() && updates < fps) {
            step(scene, 1.0 / fps);
            updates++;
        }
        EXPECT_NEAR(updates * 1000.0 / fps, 400.0, 1000.0 / fps + 0.001) << "ended within one update of its 400 ms";
    }
}

TEST(SpriteAnimationRange, OnlyFrameZero) {
    Scene scene;

    SpriteAnimation anim(&scene);
    anim.setAnimation(0, 0, 100, false);

    SpriteAnimationComponent& spriteanim = scene.getComponent<SpriteAnimationComponent>(anim.getEntity());
    ASSERT_EQ(spriteanim.framesSize, 1u);
    EXPECT_EQ(spriteanim.frames[0], 0);
    EXPECT_EQ(spriteanim.framesTimeSize, 1u);
    EXPECT_EQ(spriteanim.framesTime[0], 100);

    anim.setAnimation(2, 4, 50, true);
    EXPECT_EQ(spriteanim.framesSize, 3u);
    EXPECT_EQ(spriteanim.frames[2], 4);
}

}  // namespace ActionTimingTest_cpp
