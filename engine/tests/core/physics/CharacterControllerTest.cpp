// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The 3D CharacterController (docs/specs/S22-gameplay.md R19-R27, AC6-AC9) on Jolt's
// CharacterVirtual: a scene with only its PhysicsSystem running, stepped at 60 Hz as the engine's
// fixed phase does (scripts' moves first, then the step).

#include "Engine.h"
#include "Input.h"
#include "LogCapture.h"
#include "Scene.h"
#include "component/CameraFollowComponent.h"
#include "component/CharacterController2DComponent.h"
#include "component/CharacterControllerComponent.h"
#include "component/RigidbodyComponent.h"
#include "component/Transform.h"
#include "math/Ray.h"
#include "object/GameObject.h"
#include "object/physics/CharacterController.h"
#include "object/physics/Rigidbody.h"
#include "serialization/RuntimeFields.h"
#include "subsystem/CameraControlSystem.h"
#include "subsystem/PhysicsSystem.h"
#include "subsystem/RenderSystem.h"
#include "support/EngineTestAccess.h"
#include "util/Angle.h"
#include "../ecs/EcsTestUtil.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace CharacterControllerTest_cpp {

using namespace jasperengine;

namespace {

    constexpr float CHARACTER_CONTROLLER_DT = 1.0f / 60.0f;

    class CharacterControllerTest : public ::testing::Test {
    protected:
        std::unique_ptr<Scene> scene;
        PhysicsSystem* physics = nullptr;
        float updateTime = 0.0f;
        double deltatime = 0.0;

        void SetUp() override{
            updateTime = Engine::getUpdateTime();
            // else a move outside a step takes the delta of whatever frame an earlier test last ran
            deltatime = EngineTestAccess::setDeltatime(CHARACTER_CONTROLLER_DT);
            Engine::setUpdateTime(CHARACTER_CONTROLLER_DT);
            scene = std::make_unique<Scene>();
            test::disableSubSystems(*scene);
            scene->getScheduler().setEnabled("PhysicsSystem", true);
            physics = scene->getSystem<PhysicsSystem>().get();
            physics->setGravity3D(0.0f, -9.81f, 0.0f);
        }

        void TearDown() override{
            scene.reset();
            Engine::setUpdateTime(updateTime);
            EngineTestAccess::setDeltatime(deltatime);
        }

        Entity body(Vector3 position, Vector3 size, BodyType type, Quaternion rotation = Quaternion::IDENTITY, float density = 1000.0f){
            const Entity entity = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(entity);
            transform.position = position;
            transform.rotation = rotation;
            transform.needUpdate = true;
            RigidbodyComponent rigidbody;
            rigidbody.type = type;
            rigidbody.colliders.resize(1);
            rigidbody.colliders[0].type = Collider3DType::BOX;
            rigidbody.colliders[0].width = size.x;
            rigidbody.colliders[0].height = size.y;
            rigidbody.colliders[0].depth = size.z;
            rigidbody.colliders[0].density = density;
            scene->addComponent<RigidbodyComponent>(entity, rigidbody);
            return entity;
        }

        // a capsule standing with its feet at `foot`
        Entity controller(Vector3 foot, float radius = 0.4f, float height = 1.8f, float stepOffset = 0.3f){
            const Entity entity = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(entity);
            transform.position = foot + Vector3(0.0f, height * 0.5f, 0.0f);
            transform.needUpdate = true;
            CharacterControllerComponent component;
            component.radius = radius;
            component.height = height;
            component.stepOffset = stepOffset;
            scene->addComponent<CharacterControllerComponent>(entity, component);
            return entity;
        }

        // a dynamic platform that only moves as it is told, upright; with a wall on it from x = 0.9
        Entity lift(Vector3 size, Vector3 at = Vector3(0.0f, 1.0f, 0.0f), bool wall = false){
            const Entity entity = body(at, size, BodyType::DYNAMIC);
            RigidbodyComponent& rigidbody = scene->getComponent<RigidbodyComponent>(entity);
            rigidbody.gravityFactor = 0.0f;
            if (wall){
                Collider3D collider = rigidbody.colliders[0];
                collider.width = 0.2f;
                collider.height = 2.0f;
                collider.position = Vector3(1.0f, 1.1f, 0.0f);
                rigidbody.colliders.push_back(collider);
            }
            Rigidbody(scene.get(), entity).setAllowedDOFs(true, true, true, false, false, false);
            return entity;
        }

        Vector3 position(Entity entity){
            return scene->getComponent<Transform>(entity).worldPosition;
        }

        float foot(Entity entity){
            const CharacterControllerComponent& c = scene->getComponent<CharacterControllerComponent>(entity);
            return position(entity).y + c.center.y - c.height * 0.5f;
        }

        CharacterControllerComponent& component(Entity entity){
            return scene->getComponent<CharacterControllerComponent>(entity);
        }

        // one engine fixed step: what the scripts do in onFixedUpdate, then the physics
        // the Transforms written since the last frame resolved (world poses), as the frame's
        // render pass does between the engine's fixed steps
        void resolveTransforms(){
            auto transforms = scene->getComponentArray<Transform>();
            for (size_t i = 0; i < transforms->size(); i++){
                Transform& transform = transforms->getComponentFromIndex(i);
                if (transform.needUpdate)
                    scene->getSystem<RenderSystem>()->updateTransform(transform, transforms->getEntity(i));
            }
        }

        // one engine fixed step: what the scripts do in onFixedUpdate, then the physics
        void step(const std::function<void()>& scripts = nullptr){
            resolveTransforms();
            Input::beginFixedStep();
            if (scripts)
                scripts();
            scene->fixedUpdate(CHARACTER_CONTROLLER_DT);
            Input::endFixedStep();
            resolveTransforms();
        }

        void steps(int count, const std::function<void()>& scripts = nullptr){
            for (int i = 0; i < count; i++)
                step(scripts);
        }

        // the scripts of a frame, each where Engine::runFrame calls it
        struct FrameScripts{
            std::function<void()> fixedUpdate;
            std::function<void()> update;
            std::function<void()> postUpdate;
            // the frame is drawn
            std::function<void()> draw;
        };
        double frameTimeLeft = 0.0;

        // the frames of a display of `fps`, in Engine::runFrame's order: the fixed steps due, the
        // drawn poses, onUpdate, the scene's update (the cameras), onPostUpdate, the draw
        void frames(int count, float fps, const FrameScripts& scripts){
            CameraControlSystem& cameras = *scene->getSystem<CameraControlSystem>();
            for (int i = 0; i < count; i++){
                cameras.preUpdate();
                frameTimeLeft += 1.0 / fps;
                while (frameTimeLeft >= CHARACTER_CONTROLLER_DT){
                    step(scripts.fixedUpdate);
                    frameTimeLeft -= CHARACTER_CONTROLLER_DT;
                }
                physics->interpolate(frameTimeLeft / CHARACTER_CONTROLLER_DT);
                if (scripts.update)
                    scripts.update();
                cameras.update(1.0f / fps);
                resolveTransforms();
                if (scripts.postUpdate)
                    scripts.postUpdate();
                resolveTransforms();
                if (scripts.draw)
                    scripts.draw();
            }
        }

        // how far a value drawn every frame strays from moving evenly: the most a frame's change
        // differs from the mean one
        static float judder(const std::vector<float>& drawn){
            const float mean = (drawn.back() - drawn.front()) / (float)(drawn.size() - 1);
            float worst = 0.0f;
            for (size_t i = 1; i < drawn.size(); i++)
                worst = std::max(worst, std::fabs(drawn[i] - drawn[i - 1] - mean));
            return worst;
        }

        Entity floor(float size = 40.0f){
            return body(Vector3(0.0f, -0.5f, 0.0f), Vector3(size, 1.0f, size), BodyType::STATIC);
        }

        float yawDegrees(Entity entity){
            const Quaternion q = scene->getComponent<Transform>(entity).worldRotation;
            const Vector3 forward = q * Vector3(0.0f, 0.0f, 1.0f);
            return std::atan2(forward.x, forward.z) * 57.29578f;
        }
    };

    // 6 steps of 0.2 m risers and 0.3 m treads from x = 0, and a top landing
    void stairs(CharacterControllerTest* test, std::function<Entity(Vector3, Vector3, BodyType)> make){
        for (int k = 1; k <= 6; k++){
            const float start = (k - 1) * 0.3f;
            const float end = 6 * 0.3f + 10.0f;
            const float height = 0.2f * k;
            make(Vector3((start + end) * 0.5f, height * 0.5f, 0.0f), Vector3(end - start, height, 4.0f), BodyType::STATIC);
        }
        (void)test;
    }

}

TEST_F(CharacterControllerTest, Stairs){
    floor();
    stairs(this, [this](Vector3 p, Vector3 s, BodyType t){ return body(p, s, t); });
    const Entity walker = controller(Vector3(-1.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(30);
    ASSERT_TRUE(cc.isGrounded());

    steps(240, [&](){ cc.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_NEAR(foot(walker), 1.2f, 0.05f);
    EXPECT_TRUE(cc.isGrounded());
    EXPECT_GT(position(walker).x, 1.8f);

    // and down again past the first riser, never off the ground more than 2 steps in a row
    // (stick to floor); a step climbed lands up to a radius further on, so it walks back further
    int airborne = 0, longest = 0;
    steps(360, [&](){
        cc.simpleMove(Vector3(-2.0f, 0.0f, 0.0f));
        airborne = cc.isGrounded() ? 0 : airborne + 1;
        longest = std::max(longest, airborne);
    });
    EXPECT_NEAR(foot(walker), 0.0f, 0.05f);
    EXPECT_LE(longest, 2);

    // a step offset under the risers: stopped at the first one
    const Entity short_ = controller(Vector3(-1.0f, 0.0f, 3.0f), 0.4f, 1.8f, 0.1f);
    stairs(this, [this](Vector3 p, Vector3 s, BodyType t){ return body(p + Vector3(0.0f, 0.0f, 3.0f), s, t); });
    CharacterController low(scene.get(), short_);
    steps(240, [&](){ low.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_LT(position(short_).x, 0.0f + 0.05f);
    EXPECT_NEAR(foot(short_), 0.0f, 0.05f);
}

TEST_F(CharacterControllerTest, StairsWithTheDefaultCapsule){
    // Unity's default capsule (r 0.5, h 2, stepOffset 0.3) up the same stairs
    floor();
    stairs(this, [this](Vector3 p, Vector3 s, BodyType t){ return body(p, s, t); });
    const Entity walker = controller(Vector3(-1.0f, 0.0f, 0.0f), 0.5f, 2.0f, 0.3f);
    CharacterController cc(scene.get(), walker);
    steps(30);
    steps(240, [&](){ cc.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_NEAR(foot(walker), 1.2f, 0.05f);
    EXPECT_TRUE(cc.isGrounded());
    EXPECT_GT(position(walker).x, 1.8f);
}

TEST_F(CharacterControllerTest, Slopes){
    floor(80.0f);
    // a 30 degree ramp rising along +X from x = 0
    const float rise30 = 30.0f * 0.01745329f;
    body(Vector3(std::cos(rise30) * 10.0f, std::sin(rise30) * 10.0f - 0.25f, 0.0f), Vector3(20.0f, 0.5f, 4.0f), BodyType::STATIC,
         Quaternion(Angle::radToDefault(rise30), Vector3(0.0f, 0.0f, 1.0f)));
    const Entity climber = controller(Vector3(-1.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), climber);
    steps(10);
    const float start = foot(climber);
    steps(180, [&](){ cc.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_GT(foot(climber) - start, 1.0f);

    // a 50 degree ramp in the air: the controller stands on it, cannot climb it, is not grounded
    const float rise50 = 50.0f * 0.01745329f;
    const Vector3 rampCenter(0.0f, 30.0f, 20.0f);
    body(rampCenter, Vector3(60.0f, 0.5f, 4.0f), BodyType::STATIC, Quaternion(Angle::radToDefault(rise50), Vector3(0.0f, 0.0f, 1.0f)));
    const Vector3 normal(-std::sin(rise50), std::cos(rise50), 0.0f);
    // the feet just over the surface: gravity puts the capsule on it
    const Entity slider = controller(rampCenter + normal * 0.25f + Vector3(0.0f, 0.1f, 0.0f));
    CharacterController steep(scene.get(), slider);
    steps(2);
    const float before = foot(slider);
    bool sawSteep = false, sawGrounded = false;
    steps(60, [&](){
        steep.simpleMove(Vector3(2.0f, 0.0f, 0.0f));
        sawSteep = sawSteep || steep.isOnSteepSlope();
        sawGrounded = sawGrounded || steep.isGrounded();
    });
    EXPECT_LT(foot(slider) - before, 0.05f);
    EXPECT_TRUE(sawSteep);
    EXPECT_FALSE(sawGrounded);
    EXPECT_TRUE(steep.isOnSteepSlope());
    EXPECT_FALSE(steep.isGrounded());
}

TEST_F(CharacterControllerTest, IdleOnAWalkableSlopeDoesNotSlide){
    // #558: standing still on a tilted floor well under slopeLimit, with the usual small move down
    // that keeps a controller on the ground each step (a game's own gravity), it stays put, as
    // Unity's does; Jolt slid the move's downward part along the slope (~0.3 m/s at 15 degrees)
    floor(80.0f);
    for (float degrees : {8.0f, 15.0f, 30.0f}){
        SCOPED_TRACE(degrees);
        const float rise = degrees * 0.01745329f;
        const Vector3 rampCenter(0.0f, 10.0f, degrees * 2.0f);
        body(rampCenter, Vector3(20.0f, 0.5f, 4.0f), BodyType::STATIC, Quaternion(Angle::radToDefault(rise), Vector3(0.0f, 0.0f, 1.0f)));
        const Vector3 normal(-std::sin(rise), std::cos(rise), 0.0f);
        const Entity idle = controller(rampCenter + normal * 0.25f + Vector3(0.0f, 0.05f, 0.0f));
        CharacterController cc(scene.get(), idle);
        const auto stick = [&](){ cc.move(Vector3(0.0f, -1.15f, 0.0f) * CHARACTER_CONTROLLER_DT); };
        steps(30, stick);
        ASSERT_TRUE(cc.isGrounded());
        const Vector3 start = position(idle);
        steps(180, stick);
        EXPECT_NEAR(position(idle).x, start.x, 0.01f);
        EXPECT_NEAR(position(idle).y, start.y, 0.01f);
        EXPECT_TRUE(cc.isGrounded());

        // and walks down it about as fast as it is told (on the slope, not sliding faster)
        steps(60, [&](){ cc.move(Vector3(-1.0f, -1.15f, 0.0f) * CHARACTER_CONTROLLER_DT); });
        EXPECT_NEAR(position(idle).x - start.x, -1.0f, 0.3f);
        EXPECT_TRUE(cc.isGrounded());
    }
}

TEST_F(CharacterControllerTest, KinematicBodyPushesTheController){
    // #559: a kinematic box 1 x 2 x 1 driven 2 m along +x into a controller standing at x = 0
    // (its back at x = -0.4), by its velocity or by its Transform, while the controller idles or
    // makes the small move down of a game's gravity each step: with pushedByKinematics it is
    // shoved ahead of the box
    floor();
    struct Case { bool byTransform; bool sticking; };
    float lane = 0.0f;
    for (Case c : {Case{false, false}, Case{false, true}, Case{true, false}, Case{true, true}}){
        SCOPED_TRACE(std::string(c.byTransform ? "by its Transform" : "by its velocity") + (c.sticking ? ", moving down" : ", idle"));
        const Entity pusher = body(Vector3(-2.0f, 1.0f, lane), Vector3(1.0f, 2.0f, 1.0f), BodyType::KINEMATIC);
        const Entity pushed = controller(Vector3(0.0f, 0.0f, lane));
        component(pushed).pushedByKinematics = true;
        lane += 4.0f;
        CharacterController cc(scene.get(), pushed);
        steps(5);
        const float start = position(pushed).x;
        if (!c.byTransform)
            Rigidbody(scene.get(), pusher).setLinearVelocity(Vector3(1.0f, 0.0f, 0.0f));
        for (int i = 1; i <= 120; i++){
            // a Transform moved outside the fixed step (onUpdate, a Tween), as a kinematic body's is
            if (c.byTransform){
                Transform& transform = scene->getComponent<Transform>(pusher);
                transform.position = Vector3(-2.0f + i * CHARACTER_CONTROLLER_DT, 1.0f, transform.position.z);
                transform.needUpdate = true;
            }
            step([&](){
                if (c.sticking)
                    cc.move(Vector3(0.0f, -1.0f, 0.0f) * CHARACTER_CONTROLLER_DT);
            });
        }
        if (!c.byTransform)
            Rigidbody(scene.get(), pusher).setLinearVelocity(Vector3(0.0f, 0.0f, 0.0f));
        const float front = position(pusher).x + 0.5f;
        const float overlap = front - (position(pushed).x - 0.4f);
        const float moved = position(pushed).x - start;
        EXPECT_NEAR(front, 0.5f, 0.05f);
        EXPECT_LT(overlap, 0.05f) << "moved " << moved;
        EXPECT_NEAR(moved, 0.9f, 0.1f) << "overlap " << overlap;
    }
}

TEST_F(CharacterControllerTest, CollisionFlags){
    floor();
    body(Vector3(2.0f, 1.5f, 0.0f), Vector3(1.0f, 3.0f, 6.0f), BodyType::STATIC);
    body(Vector3(-10.0f, 2.2f, 0.0f), Vector3(4.0f, 0.4f, 4.0f), BodyType::STATIC);
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(5);
    int flags = 0;
    steps(60, [&](){ flags = cc.move(Vector3(2.0f, -0.5f, 0.0f) * CHARACTER_CONTROLLER_DT); });
    EXPECT_TRUE(flags & CharacterCollision_Sides) << flags;
    EXPECT_TRUE(flags & CharacterCollision_Below) << flags;
    EXPECT_EQ(cc.getCollisionFlags(), flags);
    EXPECT_LT(position(walker).x, 2.0f - 0.5f - 0.4f + 0.05f);

    // under a ceiling 2 m up: a jump hits it
    const Entity jumper = controller(Vector3(-10.0f, 0.0f, 0.0f));
    CharacterController up(scene.get(), jumper);
    steps(5);
    bool above = false;
    steps(30, [&](){ above = above || (up.move(Vector3(0.0f, 3.0f, 0.0f) * CHARACTER_CONTROLLER_DT) & CharacterCollision_Above); });
    EXPECT_TRUE(above);
    EXPECT_LT(foot(jumper), 2.0f - 1.8f + 0.05f);
}

TEST_F(CharacterControllerTest, MovingPlatform){
    floor();
    const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(3.0f, 0.2f, 3.0f), BodyType::KINEMATIC);
    const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
    steps(10);
    ASSERT_TRUE(component(rider).isGrounded);
    ASSERT_EQ(component(rider).groundEntity, platform);
    Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(1.0f, 0.0f, 0.0f));
    const float startX = position(rider).x;
    steps(120);
    EXPECT_NEAR(position(rider).x - startX, 2.0f, 0.05f);
    EXPECT_TRUE(component(rider).isGrounded);
    // the controller's own velocity is its moves', not the platform's
    EXPECT_NEAR(component(rider).velocity.x, 0.0f, 1e-4f);
    EXPECT_NEAR(component(rider).groundVelocity.x, 1.0f, 0.05f);
}

TEST_F(CharacterControllerTest, ARiderStaysOnALiftThatRisesFallsStopsAndTurnsRound){
    // on its floor and grounded after every step and every move: not over it, not in it, whoever moves
    // the rider. It stood one step's rise over a rising lift, lost it when it stopped, and the lift
    // went through it when it rose again
    enum class Rider { Idle, WalkingInUpdate, WalkingWithGravity, WalkingInTheStep };
    for (const Rider kind : {Rider::Idle, Rider::WalkingInUpdate, Rider::WalkingWithGravity, Rider::WalkingInTheStep}){
        for (const auto& kindOfLift : {std::pair(BodyType::KINEMATIC, 0.3f), std::pair(BodyType::KINEMATIC, 0.0f),
                                       std::pair(BodyType::DYNAMIC, 0.3f), std::pair(BodyType::DYNAMIC, 0.0f)}){
            const BodyType type = kindOfLift.first;
            const float stepOffset = kindOfLift.second;
            const bool dynamic = type == BodyType::DYNAMIC;
            const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(30.0f, 0.2f, 30.0f), type);
            scene->getComponent<RigidbodyComponent>(platform).gravityFactor = 0.0f;
            // (upright: the weight of a rider walking off its middle would tilt a dynamic one)
            Rigidbody(scene.get(), platform).setAllowedDOFs(true, true, true, false, false, false);
            const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f), 0.4f, 1.8f, stepOffset);
            CharacterController cc(scene.get(), rider);
            steps(10);
            const float standing = position(rider).y - position(platform).y;
            for (const float fps : {30.0f, 60.0f, 144.0f, 240.0f}){
                EngineTestAccess::setDeltatime(1.0 / fps);
                for (const float speed : {1.0f, 0.0f, 5.0f, -5.0f, 5.0f, 0.0f, -5.0f, 0.0f, 10.0f, -10.0f, 0.0f}){
                    Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(0.0f, speed, 0.0f));
                    float highest = -1.0f, lowest = 1.0f;
                    int ungrounded = 0;
                    auto look = [&](){
                        const float off = position(rider).y - position(platform).y - standing;
                        highest = std::max(highest, off);
                        lowest = std::min(lowest, off);
                        if (!component(rider).isGrounded) ungrounded++;
                    };
                    // (a script drives a dynamic lift by its velocity in each step)
                    const bool walks = kind == Rider::WalkingInTheStep;
                    const auto inTheStep = [&](){
                        if (dynamic) Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(0.0f, speed, 0.0f));
                        if (walks) cc.move(Vector3(0.5f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT);
                    };
                    double left = 0.0;
                    for (int frame = 0; frame < (int)fps / 4; frame++){
                        for (left += 1.0 / fps; left >= CHARACTER_CONTROLLER_DT; left -= CHARACTER_CONTROLLER_DT){
                            step(inTheStep);
                            look();
                        }
                        if (kind == Rider::WalkingInUpdate || kind == Rider::WalkingWithGravity){
                            cc.move(Vector3(0.5f / fps, kind == Rider::WalkingWithGravity ? -2.0f / fps : 0.0f, 0.0f));
                            resolveTransforms();
                            look();
                        }
                    }
                    const auto context = ::testing::Message() << (dynamic ? "dynamic" : "kinematic") << " lift, rider " << (int)kind << ", step offset " << stepOffset << ", " << fps
                                                              << " fps, the lift now at " << speed << " m/s";
                    EXPECT_LT(highest, 0.002f) << context;
                    EXPECT_GT(lowest, -0.002f) << context;
                    EXPECT_EQ(ungrounded, 0) << context;
                    // (a dynamic one is damped in the step, 0.0083 m/s at 10 m/s)
                    EXPECT_NEAR(component(rider).groundVelocity.y, speed, dynamic ? 0.02f : 0.01f) << context;
                }
            }
            scene->destroyEntity(rider);
            scene->destroyEntity(platform);
            steps(1);
        }
    }
}

TEST_F(CharacterControllerTest, ACrateInFreeFallLosesItsRiderAsBefore){
    // a crate whose support goes: with no step offset its rider is in the air at once and falls by its
    // own gravity, as before a driven lift kept its rider on the way down; with one it sticks to the crate
    for (const float stepOffset : {0.0f, 0.3f}){
        const Entity support = body(Vector3(0.0f, 100.0f, 0.0f), Vector3(4.0f, 1.0f, 4.0f), BodyType::STATIC);
        const Entity crate = body(Vector3(0.0f, 101.0f, 0.0f), Vector3(2.0f, 1.0f, 2.0f), BodyType::DYNAMIC, Quaternion::IDENTITY, 300.0f);
        const Entity rider = controller(Vector3(0.0f, 101.5f, 0.0f), 0.4f, 1.8f, stepOffset);
        CharacterController cc(scene.get(), rider);
        const auto fall = [&](){ cc.simpleMove(Vector3(0.0f, 0.0f, 0.0f)); };
        steps(30, fall);
        ASSERT_EQ(component(rider).groundEntity, crate);
        scene->destroyEntity(support);
        Rigidbody(scene.get(), crate).setLinearVelocity(Vector3(0.0f, -0.01f, 0.0f));   // (awake)
        int grounded = 0;
        for (int i = 0; i < 60; i++){
            step(fall);
            if (component(rider).isGrounded) grounded++;
        }
        EXPECT_LT(position(crate).y, 97.0f);
        if (stepOffset == 0.0f)
            EXPECT_LE(grounded, 4);
        else
            EXPECT_EQ(grounded, 60);
        scene->destroyEntity(rider);
        scene->destroyEntity(crate);
        steps(1);
    }
}

TEST_F(CharacterControllerTest, ARiderTiltsASeesawByItsWeight){
    // a plank that turns about its middle under a rider that a script moves down each step. The angles
    // are those from before a rising platform stopped pushing its rider: one that goes down is not changed
    const Entity plank = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(6.0f, 0.2f, 2.0f), BodyType::DYNAMIC, Quaternion::IDENTITY, 400.0f);
    Rigidbody(scene.get(), plank).setAllowedDOFs(false, false, false, false, false, true);
    const Entity rider = controller(Vector3(1.5f, 1.1f, 0.0f));
    CharacterController cc(scene.get(), rider);
    for (const float degrees : {1.524f, 5.373f, 11.342f}){
        steps(20, [&](){ cc.simpleMove(Vector3(0.0f, 0.0f, 0.0f)); });
        const Vector3 along = scene->getComponent<Transform>(plank).worldRotation * Vector3(1.0f, 0.0f, 0.0f);
        EXPECT_NEAR(std::atan2(-along.y, along.x) * 57.29578f, degrees, 0.01f * degrees + 0.01f);
    }
}

TEST_F(CharacterControllerTest, APlatformHitsARiderThatGotOffIt){
    // however the rider got off, the platform that carried it, or one made in its place, stops at it
    // as any body does
    enum class Off { Jump, Walk, Teleport, TeleportInTheStep, DisabledMeanwhile, PlatformDestroyed };
    for (const Off off : {Off::Jump, Off::Walk, Off::Teleport, Off::TeleportInTheStep, Off::DisabledMeanwhile, Off::PlatformDestroyed}){
        const Vector3 rising(0.0f, 1.0f, 0.0f);
        const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
        CharacterController cc(scene.get(), rider);
        Entity platform = lift(Vector3(3.0f, 0.2f, 3.0f));
        steps(10);
        // carried, then off it to beside it: its side at the rider's waist, 0.3 m of air between them
        steps(10, [&](){ Rigidbody(scene.get(), platform).setLinearVelocity(rising); });
        ASSERT_EQ(component(rider).groundEntity, platform) << (int)off;
        const Vector3 beside = position(platform) + Vector3(2.2f, 0.4f, 0.0f);
        const auto hold = [&](){ Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(0.0f, 0.0f, 0.0f)); };
        const auto goTo = [&](Vector3 there){
            for (int i = 0; i < 100 && (there - position(rider)).length() > 1.0e-3f; i++){
                step([&](){
                    hold();
                    const Vector3 left = there - position(rider);
                    cc.move(left * std::min(1.0f, 0.05f / left.length()));
                });
            }
        };
        const auto teleport = [&](){
            Transform& transform = scene->getComponent<Transform>(rider);
            transform.position = beside;
            transform.needUpdate = true;
        };
        const float height = position(rider).y;
        switch (off){
            case Off::Jump:
                goTo(position(rider) + Vector3(0.0f, 1.0f, 0.0f));
                goTo(Vector3(beside.x, height + 1.0f, 0.0f));
                goTo(beside);
                break;
            case Off::Walk:
                goTo(Vector3(beside.x, height, 0.0f));
                goTo(beside);
                break;
            case Off::Teleport:
                hold();
                teleport();
                steps(1);
                break;
            case Off::TeleportInTheStep:
                break;   // below: in the step that would take the platform through it
            case Off::DisabledMeanwhile:
                hold();
                component(rider).enabled = false;
                steps(2);
                teleport();
                component(rider).enabled = true;
                steps(1);
                break;
            case Off::PlatformDestroyed: {
                const Vector3 there = position(platform);
                scene->destroyEntity(platform);
                teleport();
                platform = lift(Vector3(3.0f, 0.2f, 3.0f), there);
                steps(1);
                break;
            }
        }
        const float start = position(platform).x;
        if (off == Off::TeleportInTheStep){
            Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(20.0f, 1.0f, 0.0f));
            step(teleport);
        }else{
            EXPECT_NEAR(position(rider).x, beside.x, 0.01f) << (int)off;
            Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(5.0f, 0.0f, 0.0f));
        }
        steps(10);
        EXPECT_NEAR(Rigidbody(scene.get(), platform).getLinearVelocity().x, 0.0f, 0.01f) << (int)off;
        EXPECT_LT(position(platform).x - start, 0.75f) << (int)off << ": it went through the rider";
        scene->destroyEntity(rider);
        scene->destroyEntity(platform);
        steps(1);
    }
}

TEST_F(CharacterControllerTest, WhatHitsARiderOnALiftIsStoppedByIt){
    // a body from the side and from above, and the wall of the lift itself; two riders, one lift
    enum class Hit { Side, Above, OwnWall };
    for (const Hit hit : {Hit::Side, Hit::Above, Hit::OwnWall}){
        const Entity platform = lift(Vector3(6.0f, 0.2f, 6.0f), Vector3(0.0f, 1.0f, 0.0f), hit == Hit::OwnWall);
        const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
        const Entity second = controller(Vector3(0.0f, 1.1f, 2.0f));
        CharacterController cc(scene.get(), rider);
        steps(10);
        const auto drive = [&](){
            const Vector3 velocity = Rigidbody(scene.get(), platform).getLinearVelocity();
            Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(velocity.x, 2.0f, velocity.z));
            if (hit == Hit::OwnWall)
                cc.move(Vector3(0.05f, 0.0f, 0.0f));
        };
        steps(5, drive);
        if (hit == Hit::OwnWall){
            steps(20, drive);
            // at its wall, which starts 0.9 m from the lift's middle
            EXPECT_NEAR(position(rider).x - position(platform).x, 0.48f, 0.03f);
        }else{
            const float y = position(rider).y;
            const Entity ball = body(hit == Hit::Side ? Vector3(-1.2f, y, 0.0f) : Vector3(0.0f, y + 1.8f, 0.0f), Vector3(0.4f, 0.4f, 0.4f), BodyType::DYNAMIC);
            scene->getComponent<RigidbodyComponent>(ball).gravityFactor = 0.0f;
            steps(1, drive);
            Rigidbody(scene.get(), ball).setLinearVelocity(hit == Hit::Side ? Vector3(4.0f, 2.0f, 0.0f) : Vector3(0.0f, -4.0f, 0.0f));
            float nearest = 10.0f;
            for (int i = 0; i < 20; i++){
                step(drive);
                const Vector3 off = position(ball) - position(rider);
                nearest = std::min(nearest, hit == Hit::Side ? Vector3(off.x, 0.0f, off.z).length() : off.y);
            }
            // not into the capsule (radius 0.4, half its height 0.9) by more than 3 cm
            EXPECT_GT(nearest, (hit == Hit::Side ? 0.6f : 1.1f) - 0.03f) << (int)hit;
            scene->destroyEntity(ball);
        }
        if (hit != Hit::Above){
            EXPECT_NEAR(Rigidbody(scene.get(), platform).getLinearVelocity().y, 2.0f, 0.01f) << (int)hit;
            EXPECT_NEAR(position(second).y - position(platform).y, 1.0f, 0.002f) << (int)hit;
        }
        scene->destroyEntity(rider);
        scene->destroyEntity(second);
        scene->destroyEntity(platform);
        steps(1);
    }
}

TEST_F(CharacterControllerTest, ATriggerZoneOnALiftSeesItsRider){
    // the rider's contact with the lift does not push, but it is there: a trigger in the lift's body
    // is told when the rider comes, stays and leaves
    const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(6.0f, 0.2f, 6.0f), BodyType::DYNAMIC);
    RigidbodyComponent& rigidbody = scene->getComponent<RigidbodyComponent>(platform);
    rigidbody.gravityFactor = 0.0f;
    Collider3D zone = rigidbody.colliders[0];
    zone.height = 0.4f;
    zone.position = Vector3(0.0f, 0.3f, 0.0f);
    zone.isTrigger = true;
    rigidbody.colliders.push_back(zone);
    Rigidbody(scene.get(), platform).setAllowedDOFs(true, true, true, false, false, false);
    int added = 0, stayed = 0;
    physics->onContactAdded3D.add("test", std::function<void(Rigidbody, Rigidbody, Contact3D)>([&](Rigidbody, Rigidbody, Contact3D){ added++; }));
    physics->onContactPersisted3D.add("test", std::function<void(Rigidbody, Rigidbody, Contact3D)>([&](Rigidbody, Rigidbody, Contact3D){ stayed++; }));
    int removed = 0;
    physics->onContactRemoved3D.add("test", std::function<void(Rigidbody, Rigidbody, unsigned long, unsigned long)>([&](Rigidbody, Rigidbody, unsigned long, unsigned long){ removed++; }));
    const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
    CharacterController cc(scene.get(), rider);
    const auto drive = [&](){ Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(0.0f, 1.0f, 0.0f)); };
    steps(30, drive);
    EXPECT_EQ(added, 1);
    EXPECT_GE(stayed, 28);
    EXPECT_EQ(removed, 0);
    steps(20, [&](){ drive(); cc.move(Vector3(0.0f, 0.1f, 0.0f)); });
    EXPECT_EQ(added, 1);
    EXPECT_EQ(removed, 1);
}

TEST_F(CharacterControllerTest, ALiftStopsUnderARiderThatCannotGoUp){
    // a ceiling 0.2 m over the rider, a lift driven by its velocity and one by a force: it stops at the
    // rider and does not go through it, and takes it down again
    for (const bool byForce : {false, true}){
        for (const float speed : {1.0f, 2.0f, 5.0f}){
            const Entity platform = lift(Vector3(4.0f, 0.2f, 4.0f));
            const Entity ceiling = body(Vector3(0.0f, 3.6f, 0.0f), Vector3(4.0f, 1.0f, 4.0f), BodyType::STATIC);
            const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
            steps(10);
            const float standing = position(rider).y - position(platform).y;
            float lowest = 1.0f;
            for (int i = 0; i < 90; i++){
                step([&](){
                    Rigidbody driven(scene.get(), platform);
                    if (byForce) driven.applyForce(Vector3(0.0f, speed * 5000.0f, 0.0f));
                    else driven.setLinearVelocity(Vector3(0.0f, speed, 0.0f));
                });
                lowest = std::min(lowest, position(rider).y - position(platform).y - standing);
            }
            EXPECT_GT(lowest, -0.025f) << byForce << " " << speed;
            steps(30, [&](){ Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(0.0f, -1.0f, 0.0f)); });
            EXPECT_NEAR(position(rider).y - position(platform).y, standing, 0.002f) << byForce << " " << speed;
            EXPECT_TRUE(component(rider).isGrounded) << byForce << " " << speed;
            scene->destroyEntity(rider);
            scene->destroyEntity(ceiling);
            scene->destroyEntity(platform);
            steps(1);
        }
    }
}

TEST_F(CharacterControllerTest, RotatingPlatform){
    floor();
    const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(6.0f, 0.2f, 6.0f), BodyType::KINEMATIC);
    const Entity rider = controller(Vector3(1.0f, 1.1f, 0.0f));
    steps(10);
    ASSERT_TRUE(component(rider).isGrounded);
    const float yawBefore = yawDegrees(rider);
    Rigidbody(scene.get(), platform).setAngularVelocity(Vector3(0.0f, 90.0f * 0.01745329f, 0.0f));
    steps(60);
    float turned = yawDegrees(rider) - yawBefore;
    if (turned < -180.0f) turned += 360.0f;
    if (turned > 180.0f) turned -= 360.0f;
    EXPECT_NEAR(turned, 90.0f, 3.0f);
    // carried round with it: a quarter turn about the platform's centre
    EXPECT_NEAR(position(rider).x, 0.0f, 0.1f);
    EXPECT_NEAR(std::fabs(position(rider).z), 1.0f, 0.1f);
}

TEST_F(CharacterControllerTest, PlatformDropsAway){
    const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(3.0f, 0.2f, 3.0f), BodyType::KINEMATIC);
    const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
    steps(10);
    ASSERT_TRUE(component(rider).isGrounded);
    // taken away under it (teleported 20 m down)
    Transform& platformTransform = scene->getComponent<Transform>(platform);
    platformTransform.position = Vector3(0.0f, -20.0f, 0.0f);
    platformTransform.needUpdate = true;
    int steppedUntilAir = 0;
    while (component(rider).isGrounded && steppedUntilAir < 10){
        step();
        steppedUntilAir++;
    }
    EXPECT_LE(steppedUntilAir, 2);
    EXPECT_FALSE(component(rider).isGrounded);
}

TEST_F(CharacterControllerTest, PushesDynamicBox){
    floor();
    // 10 kg: a 0.5 m cube at 80 kg/m3
    const Entity box = body(Vector3(1.5f, 0.25f, 0.0f), Vector3(0.5f, 0.5f, 0.5f), BodyType::DYNAMIC, Quaternion::IDENTITY, 80.0f);
    const Entity pusher = controller(Vector3(0.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), pusher);
    steps(10);
    const float start = position(box).x;
    steps(60, [&](){ cc.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_GT(position(box).x - start, 0.5f);
}

TEST_F(CharacterControllerTest, NoPushWhenDisabled){
    floor();
    const Entity box = body(Vector3(1.5f, 0.25f, 0.0f), Vector3(0.5f, 0.5f, 0.5f), BodyType::DYNAMIC, Quaternion::IDENTITY, 80.0f);
    const Entity pusher = controller(Vector3(0.0f, 0.0f, 0.0f));
    component(pusher).pushBodies = false;
    CharacterController cc(scene.get(), pusher);
    steps(10);
    const float start = position(box).x;
    steps(60, [&](){ cc.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_LT(std::fabs(position(box).x - start), 0.01f);
}

TEST_F(CharacterControllerTest, RaycastHitsInnerBody){
    floor();
    const Entity target = controller(Vector3(0.0f, 0.0f, 0.0f));
    steps(2);
    const RayReturn hit = Ray(Vector3(-5.0f, 1.0f, 0.0f), Vector3(10.0f, 0.0f, 0.0f)).intersects(scene.get(), RayFilter::BODY_3D);
    ASSERT_TRUE(hit.hit);
    EXPECT_EQ(hit.body, target);
    EXPECT_NEAR(hit.point.x, -0.4f, 0.05f);

    // without the inner body the world does not see it
    component(target).detectCollisions = false;
    steps(1);
    const RayReturn miss = Ray(Vector3(-5.0f, 1.0f, 0.0f), Vector3(10.0f, 0.0f, 0.0f)).intersects(scene.get(), RayFilter::BODY_3D);
    EXPECT_FALSE(miss.hit && miss.body == target);
}

TEST_F(CharacterControllerTest, TriggerSeesController){
    floor();
    const Entity trigger = body(Vector3(3.0f, 1.0f, 0.0f), Vector3(1.0f, 2.0f, 2.0f), BodyType::STATIC);
    scene->getComponent<RigidbodyComponent>(trigger).sensor = true;
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    int entered = 0;
    bool controllerWrapperValid = true;
    physics->onContactAdded3D.add("test", std::function<void(Rigidbody, Rigidbody, Contact3D)>([&](Rigidbody a, Rigidbody b, Contact3D){
        const bool aIsWalker = a.getEntity() == walker;
        const bool bIsWalker = b.getEntity() == walker;
        if ((aIsWalker && b.getEntity() == trigger) || (bIsWalker && a.getEntity() == trigger)){
            entered++;
            controllerWrapperValid = aIsWalker ? a.isValid() : b.isValid();
        }
    }));
    int otherContacts = 0;
    physics->onContactAdded3D.add("test-floor", std::function<void(Rigidbody, Rigidbody, Contact3D)>([&](Rigidbody a, Rigidbody b, Contact3D){
        if ((a.getEntity() == walker || b.getEntity() == walker) && a.getEntity() != trigger && b.getEntity() != trigger)
            otherContacts++;
    }));
    CharacterController cc(scene.get(), walker);
    steps(90, [&](){ cc.simpleMove(Vector3(2.0f, 0.0f, 0.0f)); });
    EXPECT_GE(entered, 1);
    EXPECT_FALSE(controllerWrapperValid);
    // the inner body's contacts with solid bodies are not reported (it has no Rigidbody)
    EXPECT_EQ(otherContacts, 0);
}

TEST_F(CharacterControllerTest, HitCallbackOncePerContact){
    floor();
    const Entity wall = body(Vector3(1.5f, 1.5f, 0.0f), Vector3(1.0f, 3.0f, 6.0f), BodyType::STATIC);
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    std::vector<ControllerColliderHit> wallHits;
    int moves = 0;
    physics->onControllerColliderHit.add("test", std::function<void(Entity, ControllerColliderHit)>([&](Entity entity, ControllerColliderHit hit){
        if (entity == walker && hit.entity == wall) wallHits.push_back(hit);
    }));
    CharacterController cc(scene.get(), walker);
    steps(5);
    int movesAtWall = 0;
    steps(60, [&](){
        const int before = (int)wallHits.size();
        cc.move(Vector3(2.0f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT);
        moves++;
        const int added = (int)wallHits.size() - before;
        EXPECT_LE(added, 1);
        if (added == 1) movesAtWall++;
    });
    ASSERT_FALSE(wallHits.empty());
    // once per move while touching it
    EXPECT_EQ((int)wallHits.size(), movesAtWall);
    EXPECT_NEAR(wallHits.back().normal.x, -1.0f, 0.05f);
    EXPECT_NEAR(wallHits.back().moveDirection.x, 1.0f, 1e-4f);
    EXPECT_NEAR(wallHits.back().moveLength, 2.0f * CHARACTER_CONTROLLER_DT, 1e-4f);
}

TEST_F(CharacterControllerTest, CharacterVsCharacterBlocks){
    floor();
    const Entity mover = controller(Vector3(0.0f, 0.0f, 0.0f));
    const Entity blocker = controller(Vector3(3.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), mover);
    steps(5);
    steps(120, [&](){ cc.move(Vector3(2.0f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT); });
    EXPECT_LT(position(mover).x, position(blocker).x - 0.8f + 0.05f);
    EXPECT_GT(position(mover).x, 1.5f);

    // with characterCollisions off they pass through each other
    component(mover).characterCollisions = false;
    steps(120, [&](){ cc.move(Vector3(2.0f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT); });
    EXPECT_GT(position(mover).x, position(blocker).x + 1.0f);
}

TEST_F(CharacterControllerTest, TeleportSyncs){
    floor();
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(5);
    // moved by something else (a script setting the position): the next move starts there
    Transform& transform = scene->getComponent<Transform>(walker);
    transform.position = Vector3(10.0f, 0.9f, 5.0f);
    transform.needUpdate = true;
    step([&](){ cc.move(Vector3(0.1f, 0.0f, 0.0f)); });
    EXPECT_NEAR(position(walker).x, 10.1f, 0.01f);
    EXPECT_NEAR(position(walker).z, 5.0f, 0.01f);
}

TEST_F(CharacterControllerTest, CrouchBlockedUnderCeiling){
    floor();
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(5);
    // crouch: 1.0 m, the feet stay on the floor
    ASSERT_TRUE(cc.trySetSize(1.0f, 0.4f, Vector3(0.0f, -0.4f, 0.0f)));
    EXPECT_FLOAT_EQ(cc.getHeight(), 1.0f);
    // walk under a ceiling at 1.3 m
    body(Vector3(3.0f, 1.3f + 0.25f, 0.0f), Vector3(2.0f, 0.5f, 4.0f), BodyType::STATIC);
    steps(90, [&](){ cc.simpleMove(Vector3(position(walker).x < 3.0f ? 2.0f : 0.0f, 0.0f, 0.0f)); });
    ASSERT_GT(position(walker).x, 2.5f);
    ASSERT_LT(position(walker).x, 3.5f);
    // standing up there does not fit: refused, still crouched
    EXPECT_FALSE(cc.trySetSize(1.8f, 0.4f, Vector3(0.0f, 0.0f, 0.0f)));
    EXPECT_FLOAT_EQ(cc.getHeight(), 1.0f);
    EXPECT_FLOAT_EQ(component(walker).center.y, -0.4f);
    EXPECT_NEAR(foot(walker), 0.0f, 0.05f);
}

TEST_F(CharacterControllerTest, RefusedWithRigidbody){
    floor();
    const Entity both = controller(Vector3(0.0f, 0.0f, 0.0f));
    RigidbodyComponent rigidbody;
    rigidbody.type = BodyType::DYNAMIC;
    scene->addComponent<RigidbodyComponent>(both, rigidbody);
    test::LogCapture log;
    steps(3);
    EXPECT_EQ(log.count(D_LOG_ERROR, "has a Rigidbody"), 1u);
    // its checkbox (saved with the scene) stays as it was
    EXPECT_TRUE(component(both).enabled);
    EXPECT_TRUE(component(both).refusedWithRigidbody);
    EXPECT_EQ(component(both).handle, 0u);
}

TEST_F(CharacterControllerTest, ScenesWithoutRigidbodiesStep){
    // nothing but a controller: the world steps for it (its post-step pass runs root motion)
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    steps(1);
    physics->setRootMotion(walker, Vector3(1.0f, 0.0f, 0.0f), 0.0f);
    const float start = position(walker).x;
    steps(60);
    EXPECT_NEAR(position(walker).x - start, 1.0f, 0.03f);
}

TEST_F(CharacterControllerTest, RootMotionVelocityConsumedInFixedSteps){
    floor();
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    steps(5);
    const float start = position(walker).x;
    // published once a frame by the Animator, applied in every fixed step until replaced
    physics->setRootMotion(walker, Vector3(1.0f, 0.0f, 0.0f), 0.5f);
    const float yawBefore = yawDegrees(walker);
    steps(60);
    EXPECT_NEAR(position(walker).x - start, 1.0f, 0.03f);
    float turned = yawDegrees(walker) - yawBefore;
    EXPECT_NEAR(turned, 0.5f * 57.29578f, 0.5f);

    // stopped by a wall
    body(Vector3(2.5f, 1.5f, 0.0f), Vector3(1.0f, 3.0f, 6.0f), BodyType::STATIC);
    physics->setRootMotion(walker, Vector3(1.0f, 0.0f, 0.0f), 0.0f);
    steps(180);
    EXPECT_LT(position(walker).x, 2.0f - 0.4f + 0.05f);

    // a value that is not finite is dropped, once warned
    test::LogCapture log;
    physics->setRootMotion(walker, Vector3(NAN, 0.0f, 0.0f), 0.0f);
    physics->setRootMotion(walker, Vector3(INFINITY, 0.0f, 0.0f), 0.0f);
    EXPECT_EQ(log.count(D_LOG_WARN, "not finite"), 1u);
}

// What the step moves goes in the order the characters were made, on every C++ library: the first of
// two that walk into each other gets its whole way, the second what is left
TEST_F(CharacterControllerTest, TheStepMovesCharactersInTheOrderTheyWereMade){
    floor(200.0f);
    constexpr int PAIRS = 8;
    std::vector<Entity> made;
    for (int i = 0; i < PAIRS; i++){
        // the first one made stands left in one pair, right in the next
        const float side = i % 2 ? 1.0f : -1.0f;
        made.push_back(controller(Vector3(side * 0.55f, 0.0f, 4.0f * (float)i)));
        made.push_back(controller(Vector3(side * -0.55f, 0.0f, 4.0f * (float)i)));
    }
    steps(5);
    std::vector<float> start;
    // 0.3 m apart, and 0.2 m a step for each
    for (const Entity entity : made){
        start.push_back(position(entity).x);
        physics->setRootMotion(entity, Vector3(start.back() < 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f) * (0.2f / CHARACTER_CONTROLLER_DT), 0.0f);
    }
    steps(1);
    for (int i = 0; i < PAIRS; i++){
        const float first = std::fabs(position(made[2 * i]).x - start[2 * i]);
        const float second = std::fabs(position(made[2 * i + 1]).x - start[2 * i + 1]);
        EXPECT_NEAR(first, 0.2f, 0.01f) << "pair " << i;
        EXPECT_LT(second, 0.17f) << "pair " << i;
    }
}

// #560: moveKinematic, a scripted path (a mantle, a ladder): where move steps up, sticks to the
// floor, stops at steep slopes or skips short moves, it keeps to the path; it still collides,
// pushes and reports hits, and both return the part of the motion that was blocked
TEST_F(CharacterControllerTest, MoveKinematicKeepsToAScriptedPath){
    floor();
    // a 0.2 m high landing up to x = 1 they start on, and a wall at x = 4
    body(Vector3(-2.0f, 0.1f, 0.0f), Vector3(6.0f, 0.2f, 12.0f), BodyType::STATIC);
    body(Vector3(4.5f, 1.5f, 0.0f), Vector3(1.0f, 3.0f, 12.0f), BodyType::STATIC);
    const Entity walker = controller(Vector3(0.0f, 0.2f, -3.0f));
    const Entity scripted = controller(Vector3(0.0f, 0.2f, 3.0f));
    CharacterController byMove(scene.get(), walker);
    CharacterController byPath(scene.get(), scripted);
    steps(5);
    std::vector<ControllerColliderHit> hits;
    physics->onControllerColliderHit.add("test", std::function<void(Entity, ControllerColliderHit)>([&](Entity entity, ControllerColliderHit hit){
        if (entity == scripted) hits.push_back(hit);
    }));
    // off the landing: move sticks down to the floor (stepOffset 0.3), the path keeps its height
    const Vector3 stepMotion = Vector3(2.0f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT;
    steps(75, [&](){
        byMove.move(stepMotion);
        byPath.moveKinematic(stepMotion);
    });
    ASSERT_GT(position(walker).x, 2.0f);
    ASSERT_GT(position(scripted).x, 2.0f);
    EXPECT_NEAR(foot(walker), 0.0f, 0.02f) << "move sticks to the floor";
    EXPECT_NEAR(foot(scripted), 0.2f, 0.02f) << "moveKinematic keeps to the path";
    EXPECT_FALSE(byPath.isGrounded());
    hits.clear();

    // into the wall: both stopped, the whole step returned as blocked, the hit reported
    int flags = 0;
    Vector3 walkerBlocked;
    Vector3 blocked;
    steps(60, [&](){
        byMove.move(stepMotion, &walkerBlocked);
        flags = byPath.moveKinematic(stepMotion, &blocked);
    });
    EXPECT_NEAR(position(walker).x, 4.0f - 0.4f, 0.05f);
    EXPECT_NEAR(position(scripted).x, 4.0f - 0.4f, 0.05f);
    EXPECT_NEAR(walkerBlocked.x, stepMotion.x, 1e-3f);
    EXPECT_NEAR(blocked.x, stepMotion.x, 1e-3f);
    EXPECT_TRUE(flags & CharacterCollision_Sides) << flags;
    ASSERT_FALSE(hits.empty());
    EXPECT_NEAR(hits.back().normal.x, -1.0f, 0.05f);
    physics->onControllerColliderHit.remove("test");

    // short steps: move skips what is under minMoveDistance (0.001), a path goes on
    const float startMove = position(walker).z;
    const float startPath = position(scripted).z;
    steps(40, [&](){
        byMove.move(Vector3(0.0f, 0.0f, 0.0005f));
        byPath.moveKinematic(Vector3(0.0f, 0.0f, 0.0005f));
    });
    EXPECT_NEAR(position(walker).z - startMove, 0.0f, 1e-4f);
    EXPECT_NEAR(position(scripted).z - startPath, 0.02f, 1e-3f);
}

TEST_F(CharacterControllerTest, MoveKinematicStopsUnderACeilingAndPushesLikeMove){
    floor();
    // a mantle up 1.5 m under a ceiling whose underside is 2.5 m up: the feet stop at 0.7 m
    body(Vector3(0.0f, 2.75f, 0.0f), Vector3(4.0f, 0.5f, 4.0f), BodyType::STATIC);
    const Entity climber = controller(Vector3(0.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), climber);
    steps(5);
    Vector3 blocked;
    float blockedUp = 0.0f;
    bool above = false;
    steps(30, [&](){
        above = (cc.moveKinematic(Vector3(0.0f, 1.5f / 30.0f, 0.0f), &blocked) & CharacterCollision_Above) || above;
        blockedUp += blocked.y;
    });
    EXPECT_TRUE(above);
    EXPECT_NEAR(foot(climber), 0.7f, 0.05f);
    EXPECT_NEAR(blockedUp, 0.8f, 0.06f) << "what the ceiling kept it from";

    // a 10 kg box in its way is pushed as by move
    for (bool kinematic : {false, true}){
        SCOPED_TRACE(kinematic ? "moveKinematic" : "move");
        const float lane = kinematic ? 10.0f : 6.0f;
        const Entity box = body(Vector3(1.5f, 0.25f, lane), Vector3(0.5f, 0.5f, 0.5f), BodyType::DYNAMIC, Quaternion::IDENTITY, 80.0f);
        const Entity pusher = controller(Vector3(0.0f, 0.0f, lane));
        CharacterController mover(scene.get(), pusher);
        steps(10);
        const float start = position(box).x;
        steps(60, [&](){
            const Vector3 motion = Vector3(2.0f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT;
            if (kinematic) mover.moveKinematic(motion); else mover.move(motion);
        });
        EXPECT_GT(position(box).x - start, 0.5f);
    }
}

// A move on a delta shorter than Jolt's CharacterVirtual minimum (mMinTimeRemaining, 1e-4 s: a
// slow-motion time scale or a Hit-Stop frame) goes as far as the same motion on a longer delta: N
// moves of motion m on a 50 us delta end where one move of N x m on N x 50 us does
TEST_F(CharacterControllerTest, MoveOnADeltaShorterThanJoltsMinimum){
    floor();
    const Entity shortSteps = controller(Vector3(0.0f, 0.0f, 0.0f));
    const Entity oneStep = controller(Vector3(0.0f, 0.0f, 5.0f));
    CharacterController shortController(scene.get(), shortSteps);
    CharacterController oneController(scene.get(), oneStep);
    steps(30);
    ASSERT_TRUE(shortController.isGrounded());
    ASSERT_TRUE(oneController.isGrounded());
    const Vector3 shortStart = position(shortSteps);
    const Vector3 oneStart = position(oneStep);

    constexpr int MOVES = 20;
    constexpr float SHORT_DT = 5.0e-5f;
    const Vector3 motion(0.01f, 0.0f, 0.0f);
    // moveDelta() is the fixed step inside the fixed phase
    resolveTransforms();
    Input::beginFixedStep();
    Engine::setUpdateTime(SHORT_DT);
    for (int i = 0; i < MOVES; i++)
        shortController.move(motion);
    Engine::setUpdateTime(SHORT_DT * MOVES);
    oneController.move(motion * (float)MOVES);
    Engine::setUpdateTime(CHARACTER_CONTROLLER_DT);
    Input::endFixedStep();
    resolveTransforms();

    const Vector3 shortMoved = position(shortSteps) - shortStart;
    const Vector3 oneMoved = position(oneStep) - oneStart;
    EXPECT_NEAR(oneMoved.x, 0.2f, 2.0e-3f) << "the reference move";
    EXPECT_NEAR(shortMoved.x, oneMoved.x, 2.0e-3f) << "the short-delta moves were lost";
    EXPECT_NEAR(shortMoved.y, oneMoved.y, 2.0e-3f);
}

// Short-delta moves on a dynamic body weigh on it as the true delta does: Jolt adds the
// character's weight x the swept time to its ground, so 20 moves of 50 us give it what one of 1 ms
// does, not 20 ms of weight. The moves press down (as simpleMove's fall does): a character that
// walks off its contact point in the move leaves no weight in Jolt
TEST_F(CharacterControllerTest, ShortDeltaMovesWeighOnADynamicGroundByTheirDelta){
    floor();
    const Entity shortGround = body(Vector3(0.0f, 0.5f, 0.0f), Vector3(4.0f, 1.0f, 4.0f), BodyType::DYNAMIC, Quaternion::IDENTITY, 10.0f);
    const Entity oneGround = body(Vector3(0.0f, 0.5f, 10.0f), Vector3(4.0f, 1.0f, 4.0f), BodyType::DYNAMIC, Quaternion::IDENTITY, 10.0f);
    const Entity shortSteps = controller(Vector3(0.0f, 1.0f, 0.0f));
    const Entity oneStep = controller(Vector3(0.0f, 1.0f, 10.0f));
    CharacterController shortController(scene.get(), shortSteps);
    CharacterController oneController(scene.get(), oneStep);
    steps(60);
    ASSERT_TRUE(shortController.isGrounded());
    ASSERT_TRUE(oneController.isGrounded());
    ASSERT_EQ(component(shortSteps).groundEntity, shortGround);
    ASSERT_EQ(component(oneStep).groundEntity, oneGround);
    Rigidbody shortBody(scene.get(), shortGround);
    Rigidbody oneBody(scene.get(), oneGround);
    const float shortBefore = shortBody.getLinearVelocity().y;
    const float oneBefore = oneBody.getLinearVelocity().y;

    constexpr int MOVES = 20;
    constexpr float SHORT_DT = 5.0e-5f;
    const Vector3 motion(0.0f, -0.001f, 0.0f);
    resolveTransforms();
    Input::beginFixedStep();
    Engine::setUpdateTime(SHORT_DT);
    for (int i = 0; i < MOVES; i++)
        shortController.move(motion);
    Engine::setUpdateTime(SHORT_DT * MOVES);
    oneController.move(motion * (float)MOVES);
    Engine::setUpdateTime(CHARACTER_CONTROLLER_DT);
    Input::endFixedStep();

    // 70 kg x 9.81 m/s2 x 1 ms on 160 kg: about -4.3 mm/s
    const float oneChange = oneBody.getLinearVelocity().y - oneBefore;
    const float shortChange = shortBody.getLinearVelocity().y - shortBefore;
    EXPECT_NEAR(oneChange, -70.0f * 9.81f * 1.0e-3f / 160.0f, 5.0e-4f) << "the reference weight";
    EXPECT_NEAR(shortChange, oneChange, 5.0e-4f) << "the short moves weighed for longer than their delta";
}

// Each move reports its velocity over the active fixed step, even when the step changes.
TEST_F(CharacterControllerTest, MoveOnAMillisecondOrMoreIsSweptOverItsDelta){
    floor();
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(30);
    ASSERT_TRUE(cc.isGrounded());
    const Vector3 start = position(walker);
    resolveTransforms();
    Input::beginFixedStep();
    cc.move(Vector3(0.05f, -0.01f, 0.02f));
    EXPECT_NEAR(cc.getVelocity().x, 3.0f, 0.1f);
    Engine::setUpdateTime(1.0e-3f);
    cc.move(Vector3(0.002f, -0.001f, 0.0f));
    EXPECT_NEAR(cc.getVelocity().x, 2.0f, 0.1f);
    Engine::setUpdateTime(CHARACTER_CONTROLLER_DT);
    Input::endFixedStep();
    EXPECT_NEAR(position(walker).x - start.x, 0.052f, 1.0e-3f);
    EXPECT_NEAR(position(walker).z - start.z, 0.02f, 1.0e-3f);
    EXPECT_TRUE(cc.isGrounded());
}

TEST_F(CharacterControllerTest, AMoveAfterMoveKinematicStartsFromItsEnd){
    // falling with simpleMove, then held up by a path (a ladder): the next simpleMove falls from
    // rest, not at the speed of the fall before, and lands grounded on the floor, not through it
    floor();
    const Entity player = controller(Vector3(0.0f, 3.0f, 0.0f));
    CharacterController cc(scene.get(), player);
    steps(20, [&](){ cc.simpleMove(Vector3(0.0f, 0.0f, 0.0f)); });
    ASSERT_LT(component(player).velocity.y, -2.0f) << "falling";
    steps(10, [&](){ cc.moveKinematic(Vector3(0.0f, (2.0f - foot(player)) / 3.0f, 0.0f)); });
    const float held = foot(player);
    ASSERT_NEAR(held, 2.0f, 0.05f);
    EXPECT_FALSE(cc.isGrounded());
    step([&](){ cc.simpleMove(Vector3(0.0f, 0.0f, 0.0f)); });
    EXPECT_LT(held - foot(player), 0.01f) << "fell at the old speed";
    steps(90, [&](){ cc.simpleMove(Vector3(0.0f, 0.0f, 0.0f)); });
    EXPECT_TRUE(cc.isGrounded());
    EXPECT_NEAR(foot(player), 0.0f, 0.05f);

    // a path onto a ledge ends standing on it: the next move walks on along its top
    body(Vector3(3.0f, 0.5f, 0.0f), Vector3(4.0f, 1.0f, 4.0f), BodyType::STATIC);
    steps(10, [&](){ cc.moveKinematic(Vector3(0.0f, (1.05f - foot(player)) / 3.0f, 0.0f)); });
    steps(20, [&](){ cc.moveKinematic(Vector3(1.6f / 20.0f, 0.0f, 0.0f)); });
    ASSERT_GT(position(player).x, 1.3f);
    steps(30, [&](){ cc.simpleMove(Vector3(1.0f, 0.0f, 0.0f)); });
    EXPECT_TRUE(cc.isGrounded());
    EXPECT_NEAR(foot(player), 1.0f, 0.05f) << "on the ledge, not through it";
}

// What the fixed step moves on a controller (root motion, a platform, a launch) is drawn between its
// last two steps, as Rigidbodies are: at 120 and 240 fps it moved on 1 frame of 2 and of 4
TEST_F(CharacterControllerTest, ASceneGoesWhileACharacterIsDrawnBetweenTheSteps){
    // the pose is not put back then: the RenderSystem may be gone before the PhysicsSystem
    floor();
    const Entity walker = controller(Vector3(0.0f, 0.0f, 0.0f));
    steps(5);
    physics->setRootMotion(walker, Vector3(5.0f, 0.0f, 0.0f), 0.0f);
    frames(9, 240.0f, {});
    const float drawn = position(walker).x;
    scene->getSystem<CameraControlSystem>()->preUpdate();
    ASSERT_GT(position(walker).x - drawn, 0.001f) << "it was not drawn between two steps";
    frames(1, 240.0f, {});
    scene.reset();
}

TEST_F(CharacterControllerTest, RootMotionIsDrawnEveryFrame){
    floor(200.0f);
    const Entity walker = controller(Vector3(-20.0f, 0.0f, 0.0f));
    steps(5);
    physics->setRootMotion(walker, Vector3(5.0f, 0.0f, 0.0f), 0.0f);
    // a Camera Follow without damping stays at its offset from the character that is drawn
    const Entity camera = test::makeTransformEntity(*scene);
    CameraFollowComponent follow;
    follow.target = walker;
    follow.offset = Vector3(0.0f, 2.0f, -6.0f);
    follow.damping = Vector3(0.0f, 0.0f, 0.0f);
    follow.lookAt = false;
    scene->addComponent<CameraFollowComponent>(camera, follow);
    for (float fps : {50.0f, 60.0f, 120.0f, 144.0f, 240.0f}){
        std::vector<float> drawn;
        float cameraOff = 0.0f;
        FrameScripts scripts;
        scripts.draw = [&](){
            drawn.push_back(position(walker).x);
            cameraOff = std::max(cameraOff, std::fabs(position(camera).x - position(walker).x));
        };
        frames((int)fps / 2, fps, {});
        frames((int)fps, fps, scripts);
        EXPECT_NEAR(drawn.back() - drawn.front(), 5.0f * (fps - 1.0f) / fps, 0.01f) << fps << " fps";
        EXPECT_LT(judder(drawn), 0.001f) << "of " << 5.0f / fps << " m a frame at " << fps << " fps";
        EXPECT_LT(cameraOff, 1.0e-4f) << fps << " fps";
    }
}

TEST_F(CharacterControllerTest, ARiderIsDrawnStillOnItsPlatform){
    // a lift going up and sideways, its rider idle or walking on it with a script's move in onUpdate
    const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(30.0f, 0.2f, 30.0f), BodyType::KINEMATIC);
    const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
    CharacterController cc(scene.get(), rider);
    steps(10);
    ASSERT_TRUE(component(rider).isGrounded);
    const float standing = position(rider).y - position(platform).y;
    struct Ride{ float walk, rise; };
    for (const Ride& ride : {Ride{0.0f, 1.0f}, Ride{1.5f, 1.0f}, Ride{0.0f, -1.0f}, Ride{1.5f, -1.0f}}){
        const float walk = ride.walk, rise = ride.rise;
        Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(2.0f, rise, 0.0f));
        for (float fps : {60.0f, 120.0f, 144.0f, 240.0f}){
            std::vector<float> lift, x, y;
            FrameScripts scripts;
            scripts.update = [&](){
                if (walk > 0.0f)
                    cc.move(Vector3(walk / fps, 0.0f, 0.0f));
            };
            frames(20, fps, scripts);
            scripts.draw = [&](){
                lift.push_back(position(platform).y);
                x.push_back(position(rider).x - position(platform).x);
                y.push_back(position(rider).y - position(platform).y);
            };
            frames((int)fps / 2, fps, scripts);
            EXPECT_LT(judder(lift), 0.0005f) << "the platform itself, at " << fps << " fps";
            EXPECT_LT(judder(x), 0.001f) << "shakes sideways at " << fps << " fps, walking at " << walk;
            EXPECT_LT(judder(y), 0.001f) << "shakes up and down at " << fps << " fps, walking at " << walk;
            EXPECT_NEAR(x.back() - x.front(), walk * (float)(x.size() - 1) / fps, 0.01f);
            for (const float height : y)
                ASSERT_NEAR(height, standing, 0.002f) << "off the lift at " << fps << " fps, walking at " << walk << ", rising at " << rise;
            EXPECT_TRUE(component(rider).isGrounded) << fps << " fps, walking at " << walk << ", rising at " << rise;
            EXPECT_NEAR(cc.getGroundVelocity().y, rise, 0.01f) << "still told the lift's speed, at " << fps << " fps";
        }
    }
}

TEST_F(CharacterControllerTest, AStepsMoveAndALaunchAreDrawnEveryFrame){
    // a script's move in onFixedUpdate, a turn by root motion, and the velocity a Launch Pad gives
    floor(200.0f);
    const Entity walker = controller(Vector3(-20.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(5);
    std::vector<float> x, y, yaw;
    FrameScripts scripts;
    scripts.fixedUpdate = [&](){ cc.move(Vector3(5.0f, 0.0f, 0.0f) * CHARACTER_CONTROLLER_DT); };
    frames(20, 240.0f, scripts);
    scripts.draw = [&](){ x.push_back(position(walker).x); };
    frames(240, 240.0f, scripts);
    EXPECT_LT(judder(x), 0.001f);

    physics->setRootMotion(walker, Vector3(0.0f, 0.0f, 0.0f), 1.0f);
    scripts = {};
    frames(20, 240.0f, scripts);
    scripts.draw = [&](){ yaw.push_back(yawDegrees(walker)); };
    frames(120, 240.0f, scripts);
    EXPECT_NEAR(yaw.back() - yaw.front(), 57.29578f * 119.0f / 240.0f, 0.1f);
    EXPECT_LT(judder(yaw), 0.02f);
    physics->setRootMotion(walker, Vector3(0.0f, 0.0f, 0.0f), 0.0f);

    component(walker).isLaunched = true;
    component(walker).externalVelocity = Vector3(0.0f, 12.0f, 0.0f);
    scripts = {};
    frames(20, 240.0f, scripts);
    scripts.draw = [&](){ y.push_back(position(walker).y); };
    // up at about 11 m/s: gravity alone changes a frame's rise by 0.2 mm
    frames(24, 240.0f, scripts);
    EXPECT_GT(y.back() - y.front(), 0.8f);
    for (size_t i = 2; i < y.size(); i++)
        EXPECT_NEAR(y[i] - y[i - 1], y[i - 1] - y[i - 2], 0.004f) << "frame " << i;
}

TEST_F(CharacterControllerTest, DrawingBetweenStepsChangesNoPositionAScriptReads){
    // a platform, root motion and scripts reading and moving: the same bits at 60 steps a second
    // whatever the frames between them, in onFixedUpdate and in onUpdate
    auto run = [&](float fps, std::vector<Vector3>& fixedReads, std::vector<Vector3>& updateReads){
        const Entity platform = body(Vector3(0.0f, 1.0f, 0.0f), Vector3(30.0f, 0.2f, 30.0f), BodyType::KINEMATIC);
        const Entity rider = controller(Vector3(0.0f, 1.1f, 0.0f));
        const Entity child = test::makeTransformEntity(*scene, rider);
        scene->getComponent<Transform>(child).position = Vector3(0.0f, 0.5f, 0.3f);
        steps(10);
        Rigidbody(scene.get(), platform).setLinearVelocity(Vector3(2.0f, 1.0f, 0.0f));
        Rigidbody(scene.get(), platform).setAngularVelocity(Vector3(0.0f, 0.5f, 0.0f));
        physics->setRootMotion(rider, Vector3(0.0f, 0.0f, 1.0f), 0.3f);
        frameTimeLeft = 0.0;
        GameObject hand(scene.get(), child);
        int lastStep = 0;
        FrameScripts scripts;
        scripts.fixedUpdate = [&](){
            fixedReads.push_back(position(rider));
            fixedReads.push_back(hand.getWorldPosition());
        };
        scripts.update = [&](){
            // the first frame after each step
            if ((int)fixedReads.size() != lastStep){
                updateReads.push_back(position(rider));
                updateReads.push_back(hand.getWorldPosition());
            }
            lastStep = (int)fixedReads.size();
        };
        frames((int)fps, fps, scripts);
        // the next run starts from an empty world
        TearDown();
        SetUp();
    };
    std::vector<Vector3> fixed60, update60, fixed240, update240;
    run(60.0f, fixed60, update60);
    run(240.0f, fixed240, update240);
    ASSERT_GT(fixed60.size(), 100u);
    const size_t fixedCount = std::min(fixed60.size(), fixed240.size());
    const size_t updateCount = std::min(update60.size(), update240.size());
    ASSERT_GT(updateCount, 100u);
    for (size_t i = 0; i < fixedCount; i++)
        ASSERT_EQ(fixed60[i], fixed240[i]) << "onFixedUpdate " << i;
    for (size_t i = 0; i < updateCount; i++)
        ASSERT_EQ(update60[i], update240[i]) << "onUpdate " << i;
}

TEST_F(CharacterControllerTest, ATeleportIsDrawnWhereItGoes){
    floor(200.0f);
    const Entity walker = controller(Vector3(-20.0f, 0.0f, 0.0f));
    steps(5);
    physics->setRootMotion(walker, Vector3(5.0f, 0.0f, 0.0f), 0.0f);
    const float standing = position(walker).y;
    auto teleport = [&](float x){
        Transform& transform = scene->getComponent<Transform>(walker);
        transform.position = Vector3(x, standing, 5.0f);
        transform.needUpdate = true;
    };
    float drawnX = 0.0f;
    FrameScripts scripts;
    scripts.draw = [&](){ drawnX = position(walker).x; };
    // from each of a frame's scripts, at every frame of a step
    for (int phase = 0; phase < 4; phase++){
        for (int when = 0; when < 3; when++){
            frames(21 + phase, 240.0f, scripts);
            const float to = 40.0f - 10.0f * when;
            bool moved = false;
            auto once = [&](){
                if (!moved)
                    teleport(to);
                moved = true;
            };
            FrameScripts jump = scripts;
            (when == 0 ? jump.fixedUpdate : when == 1 ? jump.update : jump.postUpdate) = once;
            while (!moved)
                frames(1, 240.0f, jump);
            // where it was put, and the step's own root motion after a jump in onFixedUpdate
            EXPECT_GE(drawnX, to - 1.0e-4f) << "phase " << phase << ", script " << when;
            EXPECT_LE(drawnX, to + 5.0f / 60.0f + 1.0e-4f) << "phase " << phase << ", script " << when;
            float last = drawnX;
            for (int i = 0; i < 12; i++){
                frames(1, 240.0f, scripts);
                EXPECT_GE(drawnX, last - 1.0e-4f);
                EXPECT_LE(drawnX, last + 5.0f / 60.0f + 1.0e-4f);
                last = drawnX;
            }
            EXPECT_NEAR(drawnX, to + 5.0f * 13.0f / 240.0f, 5.0f / 60.0f + 0.01f);
        }
    }
}

TEST_F(CharacterControllerTest, LateScriptsMoveAndTurnADrawnCharacter){
    // onPostUpdate and the coroutines run while the drawn pose is in the Transform: a move made
    // there moves by its motion, a turn stays, and nothing of the steps' motion is lost
    floor(200.0f);
    const Entity walker = controller(Vector3(-20.0f, 0.0f, 0.0f));
    CharacterController cc(scene.get(), walker);
    steps(5);
    physics->setRootMotion(walker, Vector3(5.0f, 0.0f, 0.0f), 0.0f);
    frames(24, 240.0f, {});
    std::vector<float> x;
    FrameScripts scripts;
    scripts.postUpdate = [&](){
        cc.move(Vector3(1.0f / 240.0f, 0.0f, 0.0f));
        Transform& transform = scene->getComponent<Transform>(walker);
        transform.rotation = Quaternion(Angle::degToDefault(30.0f), Vector3(0.0f, 1.0f, 0.0f));
        transform.needUpdate = true;
    };
    scripts.update = [&](){ EXPECT_NEAR(yawDegrees(walker), x.empty() ? 0.0f : 30.0f, 0.01f); };
    scripts.draw = [&](){ x.push_back(position(walker).x); };
    frames(240, 240.0f, scripts);
    EXPECT_NEAR(x.back() - x.front(), 6.0f * 239.0f / 240.0f, 0.03f);
    EXPECT_LT(judder(x), 0.001f);

    // and one that writes the position a little further each frame
    x.clear();
    scripts = {};
    scripts.postUpdate = [&](){
        Transform& transform = scene->getComponent<Transform>(walker);
        transform.position.x += 1.0f / 240.0f;
        transform.needUpdate = true;
    };
    scripts.draw = [&](){ x.push_back(position(walker).x); };
    frames(240, 240.0f, scripts);
    EXPECT_NEAR(x.back() - x.front(), 6.0f * 239.0f / 240.0f, 0.03f);
}

TEST_F(CharacterControllerTest, AControllerCookedBeforeTheSettingIsDrawnOnTheSteps){
    // an older build's record has no interpolation: its game is drawn as it was
    for (const char* name : {"CharacterControllerComponent", "CharacterController2DComponent"}){
        for (const bool older : {true, false}){
            const cook::ComponentTable* table = cook::findComponentTableByName(name);
            ASSERT_NE(table, nullptr);
            std::vector<cook::FieldEntry> fields(table->body->fields, table->body->fields + table->body->count);
            if (older)
                std::erase_if(fields, [](const cook::FieldEntry& field){ return std::string_view(field.name) == "interpolation"; });
            ASSERT_EQ(fields.size(), table->body->count - (older ? 1 : 0));
            const cook::StructTable body{table->body->name, fields.data(), fields.size()};
            const CharacterControllerComponent controller3D;
            const CharacterController2DComponent controller2D;
            const bool is2D = std::string_view(name) == "CharacterController2DComponent";
            cook::StringTable strings;
            cook::Writer writer(strings, [](Entity e){ return static_cast<uint32_t>(e); });
            writer.u32(table->keyHash);
            const size_t record = writer.beginLength();
            cook::writeStruct(writer, body, is2D ? static_cast<const void*>(&controller2D) : &controller3D);
            writer.endLength(writer.beginLength());
            writer.endLength(record);
            cook::Reader reader(std::span<const uint8_t>(writer.data().data(), writer.data().size()), strings.strings(),
                                [](uint32_t id){ return static_cast<Entity>(id); });
            const Entity entity = test::makeTransformEntity(*scene);
            cook::LoadContext context;
            context.registry = scene.get();
            context.scene = scene.get();
            context.entity = entity;
            ASSERT_TRUE(cook::readComponent(reader, context));
            const RigidbodyInterpolation read = is2D ? scene->getComponent<CharacterController2DComponent>(entity).interpolation
                                                     : scene->getComponent<CharacterControllerComponent>(entity).interpolation;
            EXPECT_EQ(read, older ? RigidbodyInterpolation::NONE : RigidbodyInterpolation::SCENE) << name;
        }
    }
}

TEST_F(CharacterControllerTest, InterpolationOffDrawsTheSteps){
    floor(200.0f);
    const Entity walker = controller(Vector3(-20.0f, 0.0f, 0.0f));
    steps(5);
    physics->setRootMotion(walker, Vector3(5.0f, 0.0f, 0.0f), 0.0f);
    physics->setInterpolation(false);
    std::vector<float> x;
    FrameScripts scripts;
    scripts.draw = [&](){ x.push_back(position(walker).x); };
    frames(240, 240.0f, scripts);
    int moved = 0;
    for (size_t i = 1; i < x.size(); i++)
        moved += x[i] != x[i - 1] ? 1 : 0;
    EXPECT_NEAR(moved, 60, 1) << "the scene's Interpolate is off: a frame of 4";
}

}  // namespace CharacterControllerTest_cpp
