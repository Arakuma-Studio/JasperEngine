// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// subsystem/ActionSystem timing: an action's speed applies once (its timecount already runs at
// the speed, durations are not divided by it again), a negative speed holds at the start, sprite
// animations stop on their last frame after its time (also a single frame one) and zero time
// frames cannot hang an update, sprite animations play their speed at every frame rate, a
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
