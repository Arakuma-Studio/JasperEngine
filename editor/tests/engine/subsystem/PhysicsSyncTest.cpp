// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The sync between physics bodies and their Transforms (PhysicsSystem): a frame running
// several fixed steps advances the bodies by all of them (the write-back sets the world pose
// too), interpolation draws the bodies between their last two steps without feeding the drawn
// pose back into the simulation, a kinematic body moved by its Transform is moved with a
// velocity (it carries what stands on it) whenever a script wrote it (onUpdate, onFixedUpdate,
// a coroutine: #614), and the 2D ray casts return the closest hit.

#include <gtest/gtest.h>

#include "ScriptTestHarness.h"
#include "EngineTestAccess.h"
#include "Input.h"
#include "Scene.h"
#include "component/ButtonComponent.h"
#include "component/ImageComponent.h"
#include "component/MeshComponent.h"
#include "component/RectTransformComponent.h"
#include "component/Rigidbody2DComponent.h"
#include "component/RigidbodyComponent.h"
#include "component/Transform.h"
#include "component/UIComponent.h"
#include "input/InputActions.h"
#include "math/Ray.h"
#include "math/Sphere.h"
#include "object/Camera.h"
#include "object/physics/Joint2D.h"
#include "object/physics/Joint3D.h"
#include "object/physics/Rigidbody.h"
#include "object/physics/Rigidbody2D.h"
#include "script/ScriptBase.h"
#include "script/ScriptMessages.h"
#include "subsystem/PhysicsSystem.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/TransformPropagation.h"
#include "subsystem/UISystem.h"
#include "util/Angle.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace PhysicsSyncTest_cpp {

using namespace jasperengine;

namespace {

    const float step = 1.0f / 60.0f;

    const std::vector<BodyType> bodyTypes = {BodyType::DYNAMIC, BodyType::STATIC, BodyType::KINEMATIC};
    std::string bodyTypeName(BodyType type) {
        return type == BodyType::DYNAMIC ? "dynamic" : type == BodyType::STATIC ? "static" : "kinematic";
    }

    // what the variable update of a frame does to the Transforms: world poses from the local
    // ones, parents first (entities are created parents first here)
    void updateTransforms(Scene& scene, const std::vector<Entity>& entities) {
        for (Entity entity : entities) {
            Transform* transform = scene.findComponent<Transform>(entity);
            if (transform && transform->needUpdate) {
                scene.getSystem<RenderSystem>()->updateTransform(*transform, entity);
                transform->needUpdate = false;
            }
        }
    }

    // one frame: its fixed steps back to back (as Engine::systemDraw runs them), then the
    // interpolation and the transform update
    void frame(Scene& scene, const std::vector<Entity>& entities, int steps, double alpha = 1.0) {
        for (int i = 0; i < steps; i++) {
            scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
        }
        scene.getSystem<PhysicsSystem>()->interpolate(alpha);
        updateTransforms(scene, entities);
    }

    Entity createEntity(Scene& scene, Vector3 position, Entity parent = NULL_ENTITY) {
        Entity entity = scene.createEntity();
        Transform transform;
        transform.position = position;
        transform.parent = parent;
        scene.addComponent<Transform>(entity, transform);
        return entity;
    }

    Entity createSphere(Scene& scene, Vector3 position, BodyType type, Entity parent = NULL_ENTITY) {
        Entity entity = createEntity(scene, position, parent);
        RigidbodyComponent body;
        body.type = type;
        scene.addComponent<RigidbodyComponent>(entity, body);
        Rigidbody(&scene, entity).createSphereCollider(0.5f);
        return entity;
    }

    Entity createBox(Scene& scene, Vector3 position, BodyType type, Vector3 size, float friction) {
        Entity entity = createEntity(scene, position);
        RigidbodyComponent body;
        body.type = type;
        body.friction = friction;
        scene.addComponent<RigidbodyComponent>(entity, body);
        Rigidbody(&scene, entity).createBoxCollider(size.x, size.y, size.z);
        return entity;
    }

    // a sphere of a weightless world moving at 1 m/s along x after the bodies are loaded
    struct MovingSphere {
        Scene scene;
        std::vector<Entity> entities;
        Entity sphere = NULL_ENTITY;

        explicit MovingSphere(bool interpolation = true, Vector3 parentPosition = Vector3::ZERO, bool parented = false) {
            scene.setGravity3D(Vector3::ZERO);
            scene.setPhysicsInterpolation(interpolation);
            Entity parent = NULL_ENTITY;
            if (parented) {
                parent = createEntity(scene, parentPosition);
                Transform& parentTransform = scene.getComponent<Transform>(parent);
                parentTransform.rotation = Quaternion(Angle::radToDefault((float)M_PI / 2), Vector3(0, 1, 0));
                entities.push_back(parent);
            }
            sphere = createSphere(scene, Vector3(0, 0, 0), BodyType::DYNAMIC, parent);
            entities.push_back(sphere);
            updateTransforms(scene, entities);
            scene.getSystem<PhysicsSystem>()->load();
            Rigidbody body(&scene, sphere);
            body.setLinearVelocity(Vector3(1, 0, 0));
        }

        Vector3 bodyPosition() { return Rigidbody(&scene, sphere).getPosition(); }
        Transform& transform() { return scene.getComponent<Transform>(sphere); }
    };

    void expectNear(const Vector3& a, const Vector3& b, float tolerance = 1e-4f) {
        EXPECT_NEAR(a.x, b.x, tolerance);
        EXPECT_NEAR(a.y, b.y, tolerance);
        EXPECT_NEAR(a.z, b.z, tolerance);
    }

}

TEST(PhysicsSync, SeveralStepsInOneFrameMoveAsFarAsOneStepPerFrame) {
    MovingSphere oneStepFrames(false);
    for (int i = 0; i < 4; i++) frame(oneStepFrames.scene, oneStepFrames.entities, 1);

    MovingSphere oneFrame(false);
    frame(oneFrame.scene, oneFrame.entities, 4);

    const Vector3 expected = oneStepFrames.bodyPosition();
    EXPECT_GT(expected.x, 3.5f * step);
    expectNear(oneFrame.bodyPosition(), expected);
    expectNear(oneFrame.transform().worldPosition, expected);
    expectNear(oneFrame.transform().position, expected);
}

TEST(PhysicsSync, SeveralStepsInOneFrameMoveAParentedBody) {
    const Vector3 parentPosition(10, 2, 0);
    MovingSphere oneStepFrames(false, parentPosition, true);
    for (int i = 0; i < 4; i++) frame(oneStepFrames.scene, oneStepFrames.entities, 1);

    MovingSphere oneFrame(false, parentPosition, true);
    frame(oneFrame.scene, oneFrame.entities, 4);

    const Vector3 expected = oneStepFrames.bodyPosition();
    EXPECT_GT(expected.x - parentPosition.x, 3.5f * step);
    expectNear(oneFrame.bodyPosition(), expected);
    expectNear(oneFrame.transform().worldPosition, expected);
    // the local pose is in the parent's frame (turned 90 degrees about y): x moves to z
    EXPECT_NEAR(oneFrame.transform().position.z, expected.x - parentPosition.x, 1e-4f);
}

TEST(PhysicsSync, InterpolationDrawsBetweenStepsAndLeavesTheSimulationAlone) {
    MovingSphere plain(false);
    MovingSphere interpolated(true);

    for (int i = 0; i < 3; i++) {
        frame(plain.scene, plain.entities, 1);
        const Vector3 before = interpolated.bodyPosition();
        frame(interpolated.scene, interpolated.entities, 1, 0.25);
        const Vector3 after = interpolated.bodyPosition();

        // drawn a quarter of the way from the pose before the step
        expectNear(interpolated.transform().worldPosition, before.lerp(after, 0.25f));
        // and the body goes on from where it really is
        expectNear(after, plain.bodyPosition());
    }

    // a frame with no step draws further along the same step
    const Vector3 current = interpolated.bodyPosition();
    frame(interpolated.scene, interpolated.entities, 0, 0.75);
    EXPECT_GT(interpolated.transform().worldPosition.x, current.x - step * 0.5f);
    EXPECT_LT(interpolated.transform().worldPosition.x, current.x);
    expectNear(interpolated.bodyPosition(), current);

    // off: the Transform shows the body's own pose
    interpolated.scene.setPhysicsInterpolation(false);
    frame(interpolated.scene, interpolated.entities, 1, 0.25);
    expectNear(interpolated.transform().worldPosition, interpolated.bodyPosition());
}

TEST(PhysicsSync, ATransformMovedAfterTheInterpolationMovesTheBody) {
    MovingSphere sphere(true);
    frame(sphere.scene, sphere.entities, 1, 0.5);
    // drawn half a step behind the body
    const float lag = sphere.bodyPosition().x - sphere.transform().worldPosition.x;
    EXPECT_GT(lag, 0.25f * step);

    // a script (or the editor) puts the GameObject somewhere else: the body moves as far,
    // from where it really is
    Transform& transform = sphere.transform();
    transform.position = Vector3(5, 0, 0);
    transform.needUpdate = true;
    updateTransforms(sphere.scene, sphere.entities);

    frame(sphere.scene, sphere.entities, 1, 1.0);
    EXPECT_NEAR(sphere.bodyPosition().x, 5.0f + lag + step, 1e-3f);
}

TEST(PhysicsSync2D, ATransformMovedBackWhereNothingWasSyncedMovesTheBody) {
    // a static Rigidbody 2D physics never writes back, created where its Transform is
    Scene scene;
    Entity entity = createEntity(scene, Vector3(0, 0, 0));
    Rigidbody2DComponent body;
    body.type = BodyType::STATIC;
    scene.addComponent<Rigidbody2DComponent>(entity, body);
    Rigidbody2D rigidbody(&scene, entity);
    rigidbody.createCircleCollider(Vector2(0, 0), 16);
    std::vector<Entity> entities{entity};
    updateTransforms(scene, entities);
    scene.getSystem<PhysicsSystem>()->load();
    frame(scene, entities, 1);

    for (float x : {100.0f, 0.0f}) {
        Transform& transform = scene.getComponent<Transform>(entity);
        transform.position = Vector3(x, 0, 0);
        transform.needUpdate = true;
        updateTransforms(scene, entities);
        frame(scene, entities, 1);
        EXPECT_NEAR(rigidbody.getPosition().x, x, 1e-3f);
    }
}

TEST(PhysicsSync, TeleportsThroughTheBodyAreNotInterpolated) {
    MovingSphere sphere(true);
    frame(sphere.scene, sphere.entities, 1, 0.5);

    Rigidbody(&sphere.scene, sphere.sphere).setPosition(Vector3(-4, 1, 0));
    expectNear(sphere.transform().worldPosition, Vector3(-4, 1, 0));

    frame(sphere.scene, sphere.entities, 0, 0.5);
    expectNear(sphere.transform().worldPosition, Vector3(-4, 1, 0));
}

TEST(PhysicsSync, AKinematicBodyMovedByItsTransformCarriesWhatStandsOnIt) {
    Scene scene;
    scene.setGravity3D(Vector3(0, -9.81f, 0));
    Entity platform = createBox(scene, Vector3(0, 0, 0), BodyType::KINEMATIC, Vector3(8, 0.5f, 8), 1.0f);
    Entity crate = createBox(scene, Vector3(0, 0.75f, 0), BodyType::DYNAMIC, Vector3(1, 1, 1), 1.0f);
    std::vector<Entity> entities{platform, crate};
    updateTransforms(scene, entities);
    scene.getSystem<PhysicsSystem>()->load();

    // the crate settles on the platform
    for (int i = 0; i < 30; i++) frame(scene, entities, 1);
    const float crateStart = Rigidbody(&scene, crate).getPosition().x;

    // the platform slides along x, moved by its Transform as an animation would
    for (int i = 1; i <= 30; i++) {
        Transform& transform = scene.getComponent<Transform>(platform);
        transform.position = Vector3(0.05f * i, 0, 0);
        transform.needUpdate = true;
        updateTransforms(scene, entities);
        frame(scene, entities, 1);

        // where its Transform is at the end of the frame, at its speed
        EXPECT_NEAR(Rigidbody(&scene, platform).getPosition().x, 0.05f * i, 1e-4f);
        EXPECT_NEAR(Rigidbody(&scene, platform).getLinearVelocity().x, 0.05f / step, 1e-3f);
        // and its Transform is left as the animation wrote it
        EXPECT_FLOAT_EQ(scene.getComponent<Transform>(platform).position.x, 0.05f * i);
    }

    // a teleported platform would slide out under the crate
    EXPECT_GT(Rigidbody(&scene, crate).getPosition().x - crateStart, 0.5f);

    // the animation stops: so does the platform, at the next step
    frame(scene, entities, 1);
    EXPECT_NEAR(Rigidbody(&scene, platform).getPosition().x, 1.5f, 1e-4f);
    EXPECT_NEAR(Rigidbody(&scene, platform).getLinearVelocity().x, 0.0f, 1e-4f);

    // put back where it started, a pose physics had written before the animation
    Transform& transform = scene.getComponent<Transform>(platform);
    transform.position = Vector3(0, 0, 0);
    transform.needUpdate = true;
    updateTransforms(scene, entities);
    frame(scene, entities, 1);
    EXPECT_NEAR(Rigidbody(&scene, platform).getPosition().x, 0.0f, 1e-4f);
    EXPECT_FLOAT_EQ(scene.getComponent<Transform>(platform).position.x, 0.0f);
}

namespace {

    // a dynamic sphere falling for 20 frames drawn halfway between steps; turned (or held at
    // x = 0) by a script after every frame's update when asked
    float fallDistance(bool turnEachFrame, bool clampX) {
        Scene scene;
        scene.setGravity3D(Vector3(0, -9.81f, 0));
        std::vector<Entity> entities{createSphere(scene, Vector3(0, 10, 0), BodyType::DYNAMIC)};
        updateTransforms(scene, entities);
        scene.getSystem<PhysicsSystem>()->load();
        Rigidbody body(&scene, entities[0]);
        body.setLinearVelocity(Vector3(clampX ? 1.0f : 0.0f, 0, 0));

        for (int i = 1; i <= 20; i++) {
            frame(scene, entities, 1, 0.5);
            Transform& transform = scene.getComponent<Transform>(entities[0]);
            if (turnEachFrame) {
                transform.rotation = Quaternion(Angle::radToDefault(0.05f * i), Vector3(0, 1, 0));
                transform.needUpdate = true;
            }
            if (clampX) {
                transform.position.x = 0;
                transform.needUpdate = true;
            }
            updateTransforms(scene, entities);
        }
        return 10.0f - body.getPosition().y;
    }

}

TEST(PhysicsSync, AScriptTurningADrawnBodyLeavesItsFallAlone) {
    const float free = fallDistance(false, false);
    EXPECT_GT(free, 0.4f);
    // the rotation written over an interpolated pose does not put the body back to that pose
    EXPECT_NEAR(fallDistance(true, false), free, 1e-4f);
    // nor does holding one axis: the others go on as physics has them
    EXPECT_NEAR(fallDistance(false, true), free, 1e-4f);
}

TEST(PhysicsSync, SettingHalfThePoseOfANewBodyKeepsTheOtherHalf) {
    for (int path = 0; path < 2; path++) {
        Scene scene;
        Entity entity = createSphere(scene, Vector3(3, 2, 1), BodyType::DYNAMIC);
        Transform& transform = scene.getComponent<Transform>(entity);
        const Quaternion turned(Angle::radToDefault(0.5f), Vector3(0, 0, 1));
        transform.rotation = turned;
        std::vector<Entity> entities{entity};
        updateTransforms(scene, entities);

        // as a Lua init() reaching its body before the scene steps, made on the spot or by load()
        Rigidbody body(&scene, entity);
        if (path == 1) body.load();
        body.setRotation(Quaternion(Angle::radToDefault(1.0f), Vector3(0, 0, 1)));
        expectNear(scene.getComponent<Transform>(entity).worldPosition, Vector3(3, 2, 1));
        body.setPosition(Vector3(-1, 5, 0));
        const Quaternion rotation = scene.getComponent<Transform>(entity).worldRotation;
        EXPECT_NEAR(std::fabs(rotation.dot(Quaternion(Angle::radToDefault(1.0f), Vector3(0, 0, 1)))), 1.0f, 1e-4f) << "path " << path;

        frame(scene, entities, 1);
        EXPECT_NEAR(body.getPosition().x, -1.0f, 1e-3f) << "path " << path;
    }
}

TEST(PhysicsSync2D, SettingHalfThePoseOfANewBodyKeepsTheOtherHalf) {
    Scene scene;
    Entity entity = createEntity(scene, Vector3(100, 50, 0));
    Rigidbody2DComponent component;
    component.type = BodyType::DYNAMIC;
    scene.addComponent<Rigidbody2DComponent>(entity, component);
    Rigidbody2D body(&scene, entity);
    body.createCircleCollider(Vector2(0, 0), 16);
    std::vector<Entity> entities{entity};
    updateTransforms(scene, entities);

    body.load();
    body.setAngle(Angle::radToDefault(1.0f));
    EXPECT_NEAR(scene.getComponent<Transform>(entity).worldPosition.x, 100.0f, 1e-3f);
    EXPECT_NEAR(scene.getComponent<Transform>(entity).worldPosition.y, 50.0f, 1e-3f);
}

TEST(PhysicsSync, AKinematicBodyKeepsItsVelocityWhenOnlyItsRotationIsAnimated) {
    Scene scene;
    scene.setGravity3D(Vector3::ZERO);
    Entity platform = createBox(scene, Vector3(0, 0, 0), BodyType::KINEMATIC, Vector3(1, 1, 1), 0.2f);
    std::vector<Entity> entities{platform};
    updateTransforms(scene, entities);
    scene.getSystem<PhysicsSystem>()->load();
    Rigidbody body(&scene, platform);
    body.setLinearVelocity(Vector3(2, 0, 0));

    for (int i = 1; i <= 10; i++) {
        frame(scene, entities, 1, 0.5);
        // a rotation Tween turning it
        Transform& transform = scene.getComponent<Transform>(platform);
        transform.rotation = Quaternion(Angle::radToDefault(0.02f * i), Vector3(0, 1, 0));
        transform.needUpdate = true;
        updateTransforms(scene, entities);
    }
    frame(scene, entities, 1, 0.5);

    EXPECT_NEAR(body.getLinearVelocity().x, 2.0f, 1e-3f);
    EXPECT_NEAR(body.getPosition().x, 2.0f * 11 * step, 1e-3f);
    // turned as the Tween has it
    EXPECT_NEAR(std::fabs(body.getRotation().dot(Quaternion(Angle::radToDefault(0.2f), Vector3(0, 1, 0)))), 1.0f, 1e-5f);
}

TEST(PhysicsSync, AKinematicBodyTurnedOnceByAScriptStaysTurned) {
    // #614: a door leaf with a kinematic body, under its frame, that a script turns once
    // (GameObject:setRotation): the body takes the Transform's pose, the Transform keeps it
    for (bool interpolation : {false, true}) {
        for (float degrees : {60.0f, 120.0f}) {
            SCOPED_TRACE(std::string(interpolation ? "interpolated, " : "") + std::to_string(degrees));
            Scene scene;
            scene.setGravity3D(Vector3::ZERO);
            scene.setPhysicsInterpolation(interpolation);
            const Quaternion frameRotation(Angle::radToDefault(0.3f), Vector3(0, 1, 0));
            const Entity doorFrame = createEntity(scene, Vector3(2, 0, 0));
            scene.getComponent<Transform>(doorFrame).rotation = frameRotation;
            const Entity leaf = createEntity(scene, Vector3(0.5f, 1, 0), doorFrame);
            RigidbodyComponent component;
            component.type = BodyType::KINEMATIC;
            scene.addComponent<RigidbodyComponent>(leaf, component);
            Rigidbody(&scene, leaf).createBoxCollider(1, 2, 0.1f);
            std::vector<Entity> entities{doorFrame, leaf};
            updateTransforms(scene, entities);
            scene.getSystem<PhysicsSystem>()->load();
            frame(scene, entities, 1, 0.5);

            const Quaternion open(Angle::degToDefault(degrees), Vector3(0, 1, 0));
            Transform& transform = scene.getComponent<Transform>(leaf);
            transform.rotation = open;
            transform.needUpdate = true;
            updateTransforms(scene, entities);
            for (int i = 0; i < 10; i++) frame(scene, entities, 1, 0.5);

            EXPECT_NEAR(std::fabs(scene.getComponent<Transform>(leaf).rotation.dot(open)), 1.0f, 1e-4f);
            EXPECT_NEAR(std::fabs(Rigidbody(&scene, leaf).getRotation().dot(frameRotation * open)), 1.0f, 1e-4f);
        }
    }
}

TEST(PhysicsSync, AKinematicBodyMovedFarByItsTransformIsTeleported) {
    Scene scene;
    scene.setGravity3D(Vector3::ZERO);
    Entity platform = createBox(scene, Vector3(0, 0, 0), BodyType::KINEMATIC, Vector3(1, 1, 1), 0.2f);
    std::vector<Entity> entities{platform};
    updateTransforms(scene, entities);
    scene.getSystem<PhysicsSystem>()->load();
    frame(scene, entities, 1);

    // a respawn
    Transform& transform = scene.getComponent<Transform>(platform);
    transform.position = Vector3(50, 0, 0);
    transform.needUpdate = true;
    updateTransforms(scene, entities);
    scene.getSystem<PhysicsSystem>()->fixedUpdate(step);

    Rigidbody body(&scene, platform);
    expectNear(body.getPosition(), Vector3(50, 0, 0));
    // not swept there at 3000 m/s
    EXPECT_NEAR(body.getLinearVelocity().length(), 0.0f, 1e-4f);
}

namespace {

    // a weightless kinematic box its Transform moved along x for a frame (followed)
    struct FollowingBox {
        Scene scene;
        std::vector<Entity> entities;
        Entity box = NULL_ENTITY;

        explicit FollowingBox(Vector3 colliderOffset = Vector3::ZERO, Quaternion rotation = Quaternion()) {
            scene.setGravity3D(Vector3::ZERO);
            box = createEntity(scene, Vector3(0, 0, 0));
            scene.getComponent<Transform>(box).rotation = rotation;
            RigidbodyComponent component;
            component.type = BodyType::KINEMATIC;
            scene.addComponent<RigidbodyComponent>(box, component);
            Rigidbody(&scene, box).createBoxCollider(colliderOffset, Quaternion(), 1, 1, 1);
            entities.push_back(box);
            updateTransforms(scene, entities);
            scene.getSystem<PhysicsSystem>()->load();
            frame(scene, entities, 1);
        }

        void moveTransform(float x) {
            Transform& transform = scene.getComponent<Transform>(box);
            transform.position = Vector3(x, transform.position.y, transform.position.z);
            transform.needUpdate = true;
            updateTransforms(scene, entities);
        }

        Rigidbody body() { return Rigidbody(&scene, box); }
    };

}

TEST(PhysicsSync, AReleasedKinematicBodyKeepsTheVelocityAScriptGaveIt) {
    FollowingBox carried;
    carried.moveTransform(0.1f);
    frame(carried.scene, carried.entities, 1);

    // released and thrown by a script after the frame
    Rigidbody body = carried.body();
    body.setType(BodyType::DYNAMIC);
    body.setLinearVelocity(Vector3(0, 4, 0));
    frame(carried.scene, carried.entities, 1);

    EXPECT_NEAR(body.getLinearVelocity().y, 4.0f, 0.01f);
    EXPECT_NEAR(body.getLinearVelocity().x, 0.0f, 1e-3f);
}

TEST(PhysicsSync, AKinematicBodyPlacedByAScriptAfterFollowingStaysThere) {
    FollowingBox respawned;
    respawned.moveTransform(0.1f);
    frame(respawned.scene, respawned.entities, 1);

    // the documented teleport, the frame after its Transform last moved it
    Rigidbody body = respawned.body();
    body.setPosition(Vector3(-3, 0, 0));
    expectNear(respawned.scene.getComponent<Transform>(respawned.box).worldPosition, Vector3(-3, 0, 0));
    frame(respawned.scene, respawned.entities, 1);
    frame(respawned.scene, respawned.entities, 1);

    expectNear(body.getPosition(), Vector3(-3, 0, 0));
    EXPECT_NEAR(body.getLinearVelocity().length(), 0.0f, 1e-5f);
}

TEST(PhysicsSync, AKinematicBodyWithItsCentreOfMassOffItsOriginStopsFollowing) {
    // the collider off the origin moves the centre of mass there; turned, its pose reads back rounded
    FollowingBox offset(Vector3(0.7f, 0.3f, 0), Quaternion(Angle::radToDefault(0.6f), Vector3(0, 1, 0)));
    for (int i = 1; i <= 3; i++) {
        offset.moveTransform(0.05f * i);
        frame(offset.scene, offset.entities, 1);
    }
    frame(offset.scene, offset.entities, 1);

    // and is driven by its velocity again
    Rigidbody body = offset.body();
    const float start = body.getPosition().x;
    body.setLinearVelocity(Vector3(1, 0, 0));
    for (int i = 0; i < 5; i++) frame(offset.scene, offset.entities, 1);
    EXPECT_NEAR(body.getPosition().x - start, 5 * step, 1e-4f);
    EXPECT_NEAR(body.getLinearVelocity().x, 1.0f, 1e-5f);
}

TEST(PhysicsSync, AKinematicBodyFollowsUpToItsSizeAStepAndJumpsBeyond) {
    // the box is 1 m wide
    FollowingBox box;
    box.moveTransform(0.9f);
    box.scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
    EXPECT_NEAR(box.body().getLinearVelocity().x, 0.9f / step, 1e-2f);

    FollowingBox far;
    far.moveTransform(1.2f);
    far.scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
    EXPECT_NEAR(far.body().getLinearVelocity().length(), 0.0f, 1e-5f);
    EXPECT_NEAR(far.body().getPosition().x, 1.2f, 1e-4f);
}

TEST(PhysicsSync2D, AKinematicBodyWithoutCollidersFollowsItsTransform) {
    // a joint anchor (a crane hook) animated by its Transform
    Scene scene;
    Entity hook = createEntity(scene, Vector3(0, 0, 0));
    Rigidbody2DComponent component;
    component.type = BodyType::KINEMATIC;
    scene.addComponent<Rigidbody2DComponent>(hook, component);
    std::vector<Entity> entities{hook};
    updateTransforms(scene, entities);
    scene.getSystem<PhysicsSystem>()->load();
    frame(scene, entities, 1);

    Rigidbody2D body(&scene, hook);
    for (int i = 1; i <= 3; i++) {
        Transform& transform = scene.getComponent<Transform>(hook);
        transform.position = Vector3(5.0f * i, 0, 0);
        transform.needUpdate = true;
        updateTransforms(scene, entities);
        frame(scene, entities, 1);
        // moved with a velocity, not teleported
        EXPECT_NEAR(body.getLinearVelocity().x, 5.0f / step, 1e-2f);
        EXPECT_NEAR(body.getPosition().x, 5.0f * i, 1e-3f);
    }
}

TEST(PhysicsSync2D, SeveralStepsInOneFrameMoveAsFarAsOneStepPerFrame) {
    auto run = [](int frames, int stepsPerFrame) {
        Scene scene;
        scene.setGravity2D(Vector2(0, 0));
        scene.setPhysicsInterpolation(false);
        Entity entity = createEntity(scene, Vector3(0, 0, 0));
        Rigidbody2DComponent body;
        body.type = BodyType::DYNAMIC;
        scene.addComponent<Rigidbody2DComponent>(entity, body);
        Rigidbody2D rigidbody(&scene, entity);
        rigidbody.createCircleCollider(Vector2(0, 0), 16);
        std::vector<Entity> entities{entity};
        updateTransforms(scene, entities);
        scene.getSystem<PhysicsSystem>()->load();
        rigidbody.setLinearVelocity(Vector2(64, 0));

        for (int i = 0; i < frames; i++) frame(scene, entities, stepsPerFrame);

        const Transform& transform = scene.getComponent<Transform>(entity);
        EXPECT_NEAR(transform.worldPosition.x, rigidbody.getPosition().x, 1e-3f);
        return rigidbody.getPosition().x;
    };

    const float oneStepFrames = run(4, 1);
    EXPECT_GT(oneStepFrames, 64 * 3.5f * step);
    EXPECT_NEAR(run(1, 4), oneStepFrames, 1e-3f);
}

TEST(PhysicsRay2D, ClosestColliderWhateverTheirOrder) {
    for (int order = 0; order < 2; order++) {
        Scene scene;
        Entity entity = createEntity(scene, Vector3(0, 0, 0));
        Rigidbody2DComponent body;
        body.type = BodyType::STATIC;
        scene.addComponent<Rigidbody2DComponent>(entity, body);
        Rigidbody2D rigidbody(&scene, entity);
        if (order == 0) {
            rigidbody.createCircleCollider(Vector2(100, 0), 10);
            rigidbody.createCircleCollider(Vector2(300, 0), 10);
        } else {
            rigidbody.createCircleCollider(Vector2(300, 0), 10);
            rigidbody.createCircleCollider(Vector2(100, 0), 10);
        }
        std::vector<Entity> entities{entity};
        updateTransforms(scene, entities);
        scene.getSystem<PhysicsSystem>()->load();

        RayReturn hit = Ray(Vector3(0, 0, 0), Vector3(400, 0, 0)).intersects(rigidbody);
        ASSERT_TRUE(hit.hit) << "order " << order;
        EXPECT_NEAR(hit.point.x, 90.0f, 0.5f) << "order " << order;
        EXPECT_EQ(hit.colliderIndex, order == 0 ? 0u : 1u) << "order " << order;

        // a collider index out of range misses
        EXPECT_FALSE(Ray(Vector3(0, 0, 0), Vector3(400, 0, 0)).intersects(rigidbody, 5).hit);
    }
}

TEST(PhysicsRay, FiniteRayMissesSpheresBehindOrBeyondIt) {
    const Ray ray(Vector3(0, 0, 0), Vector3(10, 0, 0));
    EXPECT_TRUE(ray.intersects(Sphere(Vector3(5, 0, 0), 1)).hit);
    EXPECT_FALSE(ray.intersects(Sphere(Vector3(-5, 0, 0), 1)).hit);
    EXPECT_FALSE(ray.intersects(Sphere(Vector3(15, 0, 0), 1)).hit);
    // from inside, it leaves through the far side
    RayReturn inside = ray.intersects(Sphere(Vector3(0, 0, 0), 1));
    ASSERT_TRUE(inside.hit);
    EXPECT_NEAR(inside.point.x, 1.0f, 1e-4f);
}


// ---- #614: a kinematic body follows its Transform, whenever a script writes it ----------------

namespace {

    // a weightless door leaf with a kinematic body (and a mesh, whose shadow caster revision
    // counts the updates of its Transform), stepped by hand
    struct KinematicLeaf {
        Scene scene;
        std::vector<Entity> entities;
        Entity leaf = NULL_ENTITY;
        bool twoD = false;

        KinematicLeaf(bool twoD, bool interpolation) : twoD(twoD) {
            scene.setGravity3D(Vector3::ZERO);
            scene.setPhysicsInterpolation(interpolation);
            leaf = createEntity(scene, Vector3(0, 0, 0));
            scene.addComponent<MeshComponent>(leaf, MeshComponent());
            if (twoD) {
                Rigidbody2DComponent component;
                component.type = BodyType::KINEMATIC;
                scene.addComponent<Rigidbody2DComponent>(leaf, component);
                Rigidbody2D(&scene, leaf).createCenteredBoxCollider(32, 64);
            } else {
                RigidbodyComponent component;
                component.type = BodyType::KINEMATIC;
                scene.addComponent<RigidbodyComponent>(leaf, component);
                Rigidbody(&scene, leaf).createBoxCollider(1, 2, 0.1f);
            }
            entities.push_back(leaf);
            updateTransforms(scene, entities);
            scene.getSystem<PhysicsSystem>()->load();
            frame(scene, entities, 1);
        }

        Transform& transform() { return scene.getComponent<Transform>(leaf); }

        // as GameObject:setRotation(0, yaw, 0) (2D: about z) writes it: the local value, to be
        // composed by the next transform pass
        Quaternion turn(float degrees) {
            const Quaternion rotation(Angle::degToDefault(degrees), twoD ? Vector3(0, 0, 1) : Vector3(0, 1, 0));
            transform().rotation = rotation;
            transform().needUpdate = true;
            return rotation;
        }

        // 1 - |cos| of the angle between the body's rotation and `rotation`
        float bodyOff(const Quaternion& rotation) {
            if (twoD) {
                const Quaternion body(Rigidbody2D(&scene, leaf).getAngle(), Vector3(0, 0, 1));
                return 1.0f - std::fabs(body.dot(rotation));
            }
            return 1.0f - std::fabs(Rigidbody(&scene, leaf).getRotation().dot(rotation));
        }

        uint32_t transformUpdates() { return scene.getComponent<MeshComponent>(leaf).shadowCasterRevision; }
    };

}

TEST(PhysicsSync, AKinematicBodyFollowsATransformWrittenInTheFixedStep) {
    for (bool twoD : {false, true}) {
        for (bool interpolation : {false, true}) {
            SCOPED_TRACE(std::string(twoD ? "2D" : "3D") + (interpolation ? ", interpolated" : ""));
            KinematicLeaf door(twoD, interpolation);
            for (int i = 1; i <= 15; i++) {
                // onFixedUpdate: written before the step, no transform pass in between
                const Quaternion written = door.turn(6.0f * i);
                frame(door.scene, door.entities, 1, 0.5);
                ASSERT_NEAR(std::fabs(door.transform().rotation.dot(written)), 1.0f, 1e-5f) << "step " << i << ": the write was undone";
                EXPECT_LT(door.bodyOff(written), 1e-5f) << "step " << i;
            }
        }
    }
}

TEST(PhysicsSync, TheInterpolationLeavesATransformWrittenAfterTheUpdateAlone) {
    for (bool twoD : {false, true}) {
        SCOPED_TRACE(twoD ? "2D" : "3D");
        KinematicLeaf door(twoD, true);
        // a coroutine after the update writes it, the next frame runs no fixed step
        const Quaternion written = door.turn(20.0f);
        door.scene.getSystem<PhysicsSystem>()->interpolate(0.5);
        EXPECT_NEAR(std::fabs(door.transform().rotation.dot(written)), 1.0f, 1e-5f);
        // and the next step takes it
        frame(door.scene, door.entities, 1);
        EXPECT_LT(door.bodyOff(written), 1e-5f);
    }
}

TEST(PhysicsSync, AnUnmovedKinematicBodyResolvesNoTransformBeforeItsSteps) {
    for (bool twoD : {false, true}) {
        SCOPED_TRACE(twoD ? "2D" : "3D");
        KinematicLeaf door(twoD, false);
        // none from the write-back of a pose that did not change, none from following a Transform
        // nobody moved
        const uint32_t before = door.transformUpdates();
        for (int i = 0; i < 4; i++) door.scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
        EXPECT_EQ(door.transformUpdates() - before, 0u);
        // moved: its pose is composed once before the step that follows it
        door.turn(10.0f);
        const uint32_t moved = door.transformUpdates();
        door.scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
        EXPECT_EQ(door.transformUpdates() - moved, 2u);
    }
}

namespace {

    // static ground turned under a turned parent, a box asleep on it, a mesh on each, drawn
    // between steps
    struct RestingBox {
        Scene scene;
        Entity level = NULL_ENTITY, ground = NULL_ENTITY, box = NULL_ENTITY;

        RestingBox() {
            scene.setPhysicsInterpolation(true);
            level = createEntity(scene, Vector3(3, 1, -2));
            scene.getComponent<Transform>(level).rotation = Quaternion(Angle::degToDefault(30.0f), Vector3(0, 1, 0));
            ground = createBody(Vector3(0, 0, 0), BodyType::STATIC, Vector3(10, 1, 10));
            box = createBody(Vector3(0, 1.3f, 0), BodyType::DYNAMIC, Vector3(1, 1, 1));
            transformPass();
            scene.getSystem<PhysicsSystem>()->load();
        }

        Entity createBody(Vector3 position, BodyType type, Vector3 size) {
            const Entity entity = createEntity(scene, position, level);
            RigidbodyComponent body;
            body.type = type;
            scene.addComponent<RigidbodyComponent>(entity, body);
            Rigidbody(&scene, entity).createBoxCollider(size.x, size.y, size.z);
            scene.addComponent<MeshComponent>(entity, MeshComponent());
            return entity;
        }

        // RenderSystem's: what is below a moved Transform moves too
        void transformPass() {
            propagateTransforms(scene, [this](Transform& transform, Entity entity) {
                scene.getSystem<RenderSystem>()->updateTransform(transform, entity);
            });
            auto transforms = scene.getComponentArray<Transform>();
            for (size_t i = 0; i < transforms->size(); i++) transforms->getComponentFromIndex(i).needUpdate = false;
        }
        void drawFrame(int steps, double alpha) {
            for (int i = 0; i < steps; i++) scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
            scene.getSystem<PhysicsSystem>()->interpolate(alpha);
            transformPass();
        }

        bool asleep() { return Rigidbody(&scene, box).isSleeping(); }
        bool settle() {
            for (int i = 0; i < 600 && !asleep(); i++) drawFrame(1, 0.5);
            return asleep();
        }
        uint32_t updates(Entity entity) { return scene.getComponent<MeshComponent>(entity).shadowCasterRevision; }
        void expectDrawnWhereItsBodyIs() {
            expectNear(scene.getComponent<Transform>(box).worldPosition, Rigidbody(&scene, box).getPosition(), 1e-5f);
        }
    };

    // Bodies of one world, 3D or 2D (a unit is 64 points there), for the writes taken before a step
    struct TakenWorld {
        Scene scene;
        const bool twoD;
        std::vector<Entity> entities;

        explicit TakenWorld(bool twoD) : twoD(twoD) {
            scene.setGravity3D(Vector3::ZERO);
            scene.setGravity2D(Vector2(0, 0));
            scene.setPhysicsInterpolation(true);
        }

        float unit() const { return twoD ? 64.0f : 1.0f; }
        PhysicsSystem& physics() { return *scene.getSystem<PhysicsSystem>(); }

        Entity add(Vector3 position, Entity parent = NULL_ENTITY) {
            entities.push_back(createEntity(scene, position * unit(), parent));
            return entities.back();
        }
        Entity add(Vector3 position, BodyType type, Entity parent = NULL_ENTITY, float width = 1.0f) {
            const Entity entity = add(position, parent);
            if (twoD) {
                Rigidbody2DComponent body;
                body.type = type;
                scene.addComponent<Rigidbody2DComponent>(entity, body);
                Rigidbody2D(&scene, entity).createCenteredBoxCollider(width * unit(), unit());
            } else {
                RigidbodyComponent body;
                body.type = type;
                scene.addComponent<RigidbodyComponent>(entity, body);
                Rigidbody(&scene, entity).createBoxCollider(width, 1, width);
            }
            return entity;
        }
        void setVelocity(Entity entity, Vector3 velocity) {
            if (twoD) Rigidbody2D(&scene, entity).setLinearVelocity(Vector2(velocity.x, velocity.y) * unit());
            else Rigidbody(&scene, entity).setLinearVelocity(velocity);
        }

        void transformPass() {
            propagateTransforms(scene, [this](Transform& transform, Entity entity) {
                scene.getSystem<RenderSystem>()->updateTransform(transform, entity);
            });
            auto transforms = scene.getComponentArray<Transform>();
            for (size_t i = 0; i < transforms->size(); i++) transforms->getComponentFromIndex(i).needUpdate = false;
        }
        void load() {
            transformPass();
            physics().load();
        }
        void drawFrame(int steps, bool taking, const std::function<void(int)>& beforeStep = nullptr) {
            for (int i = 0; i < steps; i++) {
                EngineTestAccess::setFixedStepsLeft(steps - i);
                if (beforeStep) beforeStep(i);
                if (taking) physics().takeTransformWrites();
                physics().fixedUpdate(step);
            }
            EngineTestAccess::setFixedStepsLeft(1);
            physics().interpolate(0.5);
            transformPass();
        }
    };

    // A GameObject with two bodies below it, one of them with a body below itself, moved by their
    // Transforms before a step of a frame: where all are in that frame and the three after it. The
    // writes are taken before the step, or a transform pass runs between, or neither.
    struct HierarchyWrite {
        enum class Between { TAKE, PASS, NOTHING };

        bool twoD = false;
        BodyType upper = BodyType::DYNAMIC, lower = BodyType::DYNAMIC;
        int written = 0;            // a bit for each of its names
        int steps = 1;              // a frame
        int beforeStep = 0;         // of the first frame
        float distance = 20.0f;     // in units; a kinematic body is swept there when it is short

        static const char* name(size_t i) {
            static const char* names[] = {"holder", "body", "child", "sibling"};
            return names[i % 4];
        }

        static int above(int i) { return i == 2 ? 1 : i == 0 ? -1 : 0; }
        bool isWritten(int i) const { return (written & 1 << i) != 0; }
        bool isOfType(int i, BodyType type) const { return i > 0 && (i == 1 ? upper : lower) == type; }
        bool takes(int i) const { return i > 0 && isWritten(i) && !isOfType(i, BodyType::KINEMATIC); }

        // a dynamic one that was not written, below a GameObject that moved and moves a kinematic
        // body too, is left to that body; the nearest taken body above it takes it along
        bool isLeft(int i) const {
            if (!takes(1) && !takes(2) && !takes(3)) return true;
            if (!isOfType(i, BodyType::DYNAMIC) || isWritten(i)) return false;
            for (int a = above(i); a >= 0; a = above(a)) {
                if (takes(a)) return false;
                bool moved = false, sweeps = false;
                for (int b = a; b >= 0; b = above(b)) moved = moved || isWritten(b);
                for (int k = 1; k < 4; k++) {
                    for (int b = k; b >= 0 && isOfType(k, BodyType::KINEMATIC); b = above(b)) sweeps = sweeps || b == a;
                }
                if (moved && sweeps) return true;
            }
            return false;
        }

        std::vector<Vector3> run(Between between) const {
            const bool taking = between == Between::TAKE;
            TakenWorld world(twoD);
            const Entity holder = world.add(Vector3(1, 1, 0));
            const Entity body = world.add(Vector3(4, 0, 0), upper, holder);
            world.add(Vector3(0, 4, 0), lower, body);
            world.add(Vector3(-8, 0, 0), lower, holder);
            world.load();
            for (int i = 0; i < 3; i++) world.drawFrame(steps, false);
            std::vector<Vector3> positions;
            for (int drawn = 0; drawn < 4; drawn++) {
                world.drawFrame(steps, taking, [&](int next) {
                    if (drawn > 0 || next != beforeStep) return;
                    for (int i = 0; i < 4; i++) {
                        if (!(written & 1 << i)) continue;
                        Transform& transform = world.scene.getComponent<Transform>(world.entities[i]);
                        transform.position += Vector3(0.25f, distance * (float)(i + 1), 0) * world.unit();
                        transform.needUpdate = true;
                    }
                    if (between == Between::PASS) world.transformPass();
                });
                for (Entity entity : world.entities) positions.push_back(world.scene.getComponent<Transform>(entity).worldPosition / world.unit());
            }
            return positions;
        }

        void expectTaken(size_t fromFrame) const {
            const std::vector<Vector3> taken = run(Between::TAKE), passed = run(Between::PASS), nothing = run(Between::NOTHING);
            ASSERT_EQ(taken.size(), passed.size());
            ASSERT_EQ(taken.size(), nothing.size());
            for (size_t i = fromFrame * 4; i < taken.size(); i++) {
                const bool left = isLeft((int)(i % 4));
                EXPECT_LT((taken[i] - (left ? nothing : passed)[i]).length(), 1e-3f)
                    << name(i) << " in frame " << i / 4 << " is not as " << (left ? "without the take" : "after a transform pass") << ", "
                    << (twoD ? "2D " : "3D ") << bodyTypeName(upper) << " body with " << bodyTypeName(lower) << " ones, written " << written << " by "
                    << distance << " before step " << beforeStep << " of " << steps;
            }
        }
    };

    // A kinematic platform with a crate on it, both moved from above for a second: where the crate is
    // after each frame. The crate is below the platform, below the same mover, or below a mover that
    // has the platform a level further down.
    struct CarriedCrate {
        enum class Layout { BELOW_THE_PLATFORM, BESIDE_IT, PLATFORM_FURTHER_DOWN };
        bool twoD = false;
        Layout layout = Layout::BELOW_THE_PLATFORM;
        int steps = 1;              // a frame
        int beforeStep = 0;
        bool another = false;       // a dynamic body below the mover is written too

        std::vector<Vector3> run(bool taking) const {
            TakenWorld world(twoD);
            world.scene.setGravity3D(Vector3(0, -9.8f, 0));
            world.scene.setGravity2D(Vector2(0, -9.8f * 64));
            Entity mover = NULL_ENTITY, crate = NULL_ENTITY;
            if (layout == Layout::BELOW_THE_PLATFORM) {
                mover = world.add(Vector3(0, 0, 0), BodyType::KINEMATIC, NULL_ENTITY, 12);
            } else {
                mover = world.add(Vector3(0, 0, 0));
                world.add(Vector3(0, 0, 0), BodyType::KINEMATIC, layout == Layout::BESIDE_IT ? mover : world.add(Vector3(0, 0, 0), mover), 12);
            }
            crate = world.add(Vector3(0, 1, 0), BodyType::DYNAMIC, mover);
            const Entity other = world.add(Vector3(0, 40, 0), BodyType::DYNAMIC, mover);
            world.load();
            for (int i = 0; i < 10; i++) world.drawFrame(steps, taking);
            std::vector<Vector3> positions;
            const int frames = 60 / steps;
            for (int i = 0; i < frames; i++) {
                world.drawFrame(steps, taking, [&](int next) {
                    if (next != beforeStep) return;
                    for (Entity entity : {mover, another ? other : mover}) {
                        Transform& transform = world.scene.getComponent<Transform>(entity);
                        transform.position.x = 2.0f * world.unit() * (float)(i + 1) / (float)frames;
                        transform.needUpdate = true;
                    }
                });
                positions.push_back(world.scene.getComponent<Transform>(crate).worldPosition / world.unit());
            }
            return positions;
        }
    };

}

// An update counts as a move for the shadow cache: a body at rest redrew its shadows every step
TEST(PhysicsSync, ABodyAtRestUpdatesNoTransform) {
    RestingBox rest;
    ASSERT_TRUE(rest.settle());
    rest.drawFrame(1, 0.5);
    const uint32_t ground = rest.updates(rest.ground), box = rest.updates(rest.box);
    for (int i = 0; i < 4; i++) rest.drawFrame(2, 0.5);
    EXPECT_EQ(rest.updates(rest.ground) - ground, 0u);
    EXPECT_EQ(rest.updates(rest.box) - box, 0u);
}

// what scripts wrote before a step is taken from the Transforms that were written, no others
TEST(PhysicsSync, TakingWritesLeavesABodyAtRestAlone) {
    RestingBox rest;
    ASSERT_TRUE(rest.settle());
    rest.drawFrame(1, 0.5);
    const uint32_t ground = rest.updates(rest.ground), box = rest.updates(rest.box);
    for (int i = 0; i < 4; i++) {
        rest.scene.getSystem<PhysicsSystem>()->takeTransformWrites();
        rest.drawFrame(1, 0.5);
    }
    EXPECT_TRUE(rest.asleep());
    EXPECT_EQ(rest.updates(rest.ground) - ground, 0u);
    EXPECT_EQ(rest.updates(rest.box) - box, 0u);
}

// Nothing was written: every pose stays the same to the last bit
TEST(PhysicsSync, TakingWritesChangesNothingWhereNoneWas) {
    for (bool twoD : {false, true}) {
        const auto record = [twoD](bool taking) {
            TakenWorld world(twoD);
            world.scene.setGravity3D(Vector3(0, -9.8f, 0));
            world.scene.setGravity2D(Vector2(0, -9.8f * 64));
            const Entity level = world.add(Vector3(0.3f, 0.2f, 0));
            world.scene.getComponent<Transform>(level).rotation = Quaternion(Angle::degToDefault(7.0f), Vector3(0, 0, 1));
            world.add(Vector3(0, 0, 0), BodyType::STATIC, level, 30);
            // a stack that topples, a body below a body and one below a GameObject without one
            for (int i = 0; i < 6; i++) world.add(Vector3(0.3f * (float)i, 1.1f + 1.05f * (float)i, 0), BodyType::DYNAMIC, i % 2 ? level : NULL_ENTITY);
            const Entity carrier = world.add(Vector3(-6, 4, 0), BodyType::DYNAMIC);
            world.add(Vector3(0, 1.2f, 0), BodyType::DYNAMIC, world.add(Vector3(0.1f, 0, 0), carrier));
            const Entity door = world.add(Vector3(-10, 3, 0), BodyType::KINEMATIC);
            world.add(Vector3(0, 1.1f, 0), BodyType::DYNAMIC, door);
            const Entity frame = world.add(Vector3(8, 9, 0), BodyType::STATIC), ball = world.add(Vector3(10, 9, 0), BodyType::DYNAMIC);
            std::unique_ptr<Joint2D> joint2D;
            std::unique_ptr<Joint3D> joint3D;
            if (twoD) {
                joint2D = std::make_unique<Joint2D>(&world.scene);
                joint2D->setDistanceJoint(frame, ball);
            } else {
                joint3D = std::make_unique<Joint3D>(&world.scene);
                joint3D->setPointJoint(frame, ball, Vector3(8, 9, 0));
            }
            world.load();
            world.setVelocity(door, Vector3(0.7f, 0, 0));
            std::vector<Vector3> positions;
            std::vector<Quaternion> rotations;
            for (int i = 0; i < 200; i++) {
                world.drawFrame(2, taking);
                for (Entity entity : world.entities) {
                    const Transform& transform = world.scene.getComponent<Transform>(entity);
                    positions.push_back(transform.worldPosition);
                    positions.push_back(transform.position);
                    rotations.push_back(transform.worldRotation);
                }
            }
            const size_t last = positions.size() - 2 * world.entities.size();
            float moved = 0.0f;
            for (size_t i = 0; i < 2 * world.entities.size(); i++) moved += (positions[last + i] - positions[i]).length() / world.unit();
            EXPECT_GT(moved, 20.0f) << "the bodies move";
            return std::make_pair(positions, rotations);
        };
        const auto with = record(true), without = record(false);
        ASSERT_EQ(with.first.size(), without.first.size());
        size_t different = 0;
        for (size_t i = 0; i < with.first.size(); i++) different += !(with.first[i] == without.first[i]);
        for (size_t i = 0; i < with.second.size(); i++) different += !(with.second[i] == without.second[i]);
        EXPECT_EQ(different, 0u) << (twoD ? "2D" : "3D");
    }
}

// What was written moves the bodies below it too, as after the transform pass of a frame between, but
// for a dynamic body that was not written where a kinematic one is moved as well
TEST(PhysicsSync, TakingWritesDoesWhatATransformPassDoes) {
    for (bool twoD : {false, true}) {
        for (BodyType upper : bodyTypes) {
            for (BodyType lower : bodyTypes) {
                for (int written = 1; written < 16; written++) {
                    for (int steps : {1, 2}) {
                        HierarchyWrite write;
                        write.twoD = twoD;
                        write.upper = upper;
                        write.lower = lower;
                        write.written = written;
                        write.steps = steps;
                        write.expectTaken(3);
                    }
                }
            }
        }
    }
}

// A kinematic body's step reads its Transform: what is below one that was written stays as its step
// leaves it
TEST(PhysicsSync, TakingWritesLeavesASweptBodyToItsStep) {
    for (bool twoD : {false, true}) {
        for (BodyType lower : bodyTypes) {
            for (int steps : {1, 2}) {
                for (int beforeStep = 0; beforeStep < steps; beforeStep++) {
                    HierarchyWrite write;
                    write.twoD = twoD;
                    write.upper = BodyType::KINEMATIC;
                    write.lower = lower;
                    write.written = 1 << 1;
                    write.steps = steps;
                    write.beforeStep = beforeStep;
                    write.distance = 0.2f;
                    write.expectTaken(0);
                }
            }
        }
    }
}

// A platform moved from above carries the crate on it by friction: moved with what is above it as
// well, the crate goes twice as far
TEST(PhysicsSync, TakingWritesMovesACrateOnAPlatformOnce) {
    using Layout = CarriedCrate::Layout;
    const char* names[] = {"below the platform", "beside it", "the platform further down"};
    for (bool twoD : {false, true}) {
        for (Layout layout : {Layout::BELOW_THE_PLATFORM, Layout::BESIDE_IT, Layout::PLATFORM_FURTHER_DOWN}) {
            for (int beforeStep : {0, 1}) {
                for (bool another : {false, true}) {
                    CarriedCrate crate;
                    crate.twoD = twoD;
                    crate.layout = layout;
                    crate.steps = beforeStep + 1;
                    crate.beforeStep = beforeStep;
                    crate.another = another;
                    const std::vector<Vector3> with = crate.run(true), without = crate.run(false);
                    ASSERT_EQ(with.size(), without.size());
                    float difference = 0.0f;
                    for (size_t i = 0; i < with.size(); i++) difference = std::max(difference, (with[i] - without[i]).length());
                    EXPECT_LE(difference, another ? 1e-4f : 0.0f)
                        << (twoD ? "2D, " : "3D, ") << names[(int)layout] << ", before step " << beforeStep << (another ? ", another body written" : "")
                        << ": at " << with.back().x << " instead of " << without.back().x;
                    EXPECT_GT(with.back().x, 0.5f) << "the platform carries it";
                }
            }
        }
    }
}

TEST(PhysicsSync, ABodyPutToSleepIsDrawnWhereItStopped) {
    RestingBox rest;
    for (int i = 0; i < 5; i++) rest.drawFrame(1, 0.5);
    const float drawn = rest.scene.getComponent<Transform>(rest.box).worldPosition.y;
    const float real = Rigidbody(&rest.scene, rest.box).getPosition().y;
    ASSERT_GT(drawn - real, 1e-3f) << "it is drawn behind its body while it falls";
    Rigidbody(&rest.scene, rest.box).sleep();
    rest.drawFrame(1, 0.5);
    rest.drawFrame(1, 0.5);
    ASSERT_TRUE(rest.asleep());
    rest.expectDrawnWhereItsBodyIs();
}

TEST(PhysicsSync, ABodyAtRestIsWrittenAgainOnceItMoves) {
    RestingBox rest;
    ASSERT_TRUE(rest.settle());
    const Vector3 rested = rest.scene.getComponent<Transform>(rest.box).worldPosition;

    // woken and teleported through its body
    Rigidbody(&rest.scene, rest.box).setPosition(rested + Vector3(0, 2, 0));
    rest.scene.getSystem<PhysicsSystem>()->fixedUpdate(step);
    rest.expectDrawnWhereItsBodyIs();
    EXPECT_GT(rest.scene.getComponent<Transform>(rest.box).modelMatrix[3][1], rested.y + 1.9f);
    rest.drawFrame(1, 1.0);
    ASSERT_TRUE(rest.settle());

    // moved by its Transform
    Transform& transform = rest.scene.getComponent<Transform>(rest.box);
    transform.position.y += 3.0f;
    transform.needUpdate = true;
    rest.transformPass();
    rest.drawFrame(1, 1.0);
    EXPECT_GT(transform.worldPosition.y, rested.y + 2.9f);
    rest.expectDrawnWhereItsBodyIs();
    ASSERT_TRUE(rest.settle());

    // the GameObject above both moves, the static ground with it
    Transform& level = rest.scene.getComponent<Transform>(rest.level);
    level.position.x += 4.0f;
    level.needUpdate = true;
    rest.transformPass();
    const Vector3 before = Rigidbody(&rest.scene, rest.ground).getPosition();
    rest.drawFrame(1, 1.0);
    expectNear(Rigidbody(&rest.scene, rest.ground).getPosition() - before, Vector3(4, 0, 0));
    expectNear(rest.scene.getComponent<Transform>(rest.ground).worldPosition, before + Vector3(4, 0, 0));
}

// The write-back places a body from the matrices above it, a Transform without a body in between
TEST(PhysicsSync, AHitboxFollowsABodyThatMovesAgainAfterResting) {
    RestingBox rest;
    const Entity bone = createEntity(rest.scene, Vector3(0, 0.5f, 0), rest.box);
    const Entity hitbox = createSphere(rest.scene, Vector3(3, 0, 0), BodyType::KINEMATIC, bone);
    rest.transformPass();
    ASSERT_TRUE(rest.settle());
    rest.drawFrame(1, 1.0);
    Rigidbody(&rest.scene, rest.box).setLinearVelocity(Vector3(0, 5, 0));
    const Vector3 offset = rest.scene.getComponent<Transform>(hitbox).worldPosition - rest.scene.getComponent<Transform>(rest.box).worldPosition;
    const float height = rest.scene.getComponent<Transform>(rest.box).worldPosition.y;
    for (int i = 0; i < 5; i++) rest.drawFrame(2, 0.5);
    ASSERT_GT(rest.scene.getComponent<Transform>(rest.box).worldPosition.y, height + 0.2f);
    expectNear(rest.scene.getComponent<Transform>(hitbox).worldPosition - rest.scene.getComponent<Transform>(rest.box).worldPosition, offset, 1e-2f);
}

TEST(PhysicsSync2D, AKinematicBodyTurnedFasterThanBox2DTurnsAStepIsTeleported) {
    // Box2D turns a body at most physics2DMaxRotation (45 degrees) a step: followed with a
    // velocity it would fall behind and keep turning with the capped velocity
    KinematicLeaf door(true, false);
    const Quaternion written = door.turn(60.0f);
    updateTransforms(door.scene, door.entities);
    for (int i = 0; i < 5; i++) frame(door.scene, door.entities, 1);
    EXPECT_LT(door.bodyOff(written), 1e-5f);
    EXPECT_NEAR(std::fabs(door.transform().rotation.dot(written)), 1.0f, 1e-5f);
    EXPECT_NEAR(Rigidbody2D(&door.scene, door.leaf).getAngularVelocity(), 0.0f, 1e-5f);
}

namespace {

    // A door's hinge: a kinematic body whose collider, the panel, is off its origin (its centre of
    // mass with it), optionally the child of a turned frame. A script turns it about its origin
    // (and with `slide` moves it) before each step, as onFixedUpdate or a coroutine writes it.
    struct OffsetHinge {
        Scene scene;
        std::vector<Entity> entities;
        Entity hinge = NULL_ENTITY;
        bool twoD = false;
        float unit = 1.0f;                  // 2D: points per metre
        Vector3 framePosition;
        Quaternion frameRotation;
        Vector3 start;                      // the hinge's local position

        OffsetHinge(bool twoD, bool parented, bool interpolation) : twoD(twoD), unit(twoD ? 32.0f : 1.0f) {
            scene.setGravity3D(Vector3::ZERO);
            scene.setPhysicsInterpolation(interpolation);
            Entity parent = NULL_ENTITY;
            if (parented) {
                framePosition = Vector3(2, 0, twoD ? 0 : 1) * unit;
                frameRotation = Quaternion(Angle::degToDefault(30.0f), axis());
                parent = createEntity(scene, framePosition);
                scene.getComponent<Transform>(parent).rotation = frameRotation;
                entities.push_back(parent);
            }
            start = Vector3(-0.72f, 0, 0) * unit;
            hinge = createEntity(scene, start, parent);
            // the panel from 0.12 to 1.32 m along the hinge's x
            if (twoD) {
                Rigidbody2DComponent component;
                component.type = BodyType::KINEMATIC;
                scene.addComponent<Rigidbody2DComponent>(hinge, component);
                Rigidbody2D(&scene, hinge).createCenteredBoxCollider(1.2f * unit, 0.1f * unit, Vector2(0.72f * unit, 0), 0);
            } else {
                RigidbodyComponent component;
                component.type = BodyType::KINEMATIC;
                scene.addComponent<RigidbodyComponent>(hinge, component);
                Rigidbody(&scene, hinge).createBoxCollider(Vector3(0.72f, 0, 0), Quaternion(), 1.2f, 2, 0.1f);
            }
            entities.push_back(hinge);
            updateTransforms(scene, entities);
            scene.getSystem<PhysicsSystem>()->load();
            frame(scene, entities, 1);
        }

        Vector3 axis() const { return twoD ? Vector3(0, 0, 1) : Vector3(0, 1, 0); }
        Transform& transform() { return scene.getComponent<Transform>(hinge); }

        void write(const Vector3& position, const Quaternion& rotation) {
            transform().position = position;
            transform().rotation = rotation;
            transform().needUpdate = true;
        }

        // a point of the hinge's frame in the world
        Vector3 world(const Vector3& local, const Vector3& position, const Quaternion& rotation) const {
            return framePosition + frameRotation * (position + rotation * local);
        }

        Vector3 bodyOrigin() {
            if (twoD) {
                const Vector2 p = Rigidbody2D(&scene, hinge).getPosition();
                return Vector3(p.x, p.y, 0);
            }
            return Rigidbody(&scene, hinge).getPosition();
        }

        // the body's pose against the written one, and which rays across the panel hit (a failure's message)
        std::string describe(const Vector3& position, const Quaternion& rotation) {
            std::string text = "body origin " + bodyOrigin().toString() + ", expected " + world(Vector3::ZERO, position, rotation).toString();
            if (twoD) {
                text += ", body angle " + std::to_string(Rigidbody2D(&scene, hinge).getAngle()) + " against roll " +
                        std::to_string((frameRotation * rotation).getRoll());
            } else {
                text += ", body rotation " + Rigidbody(&scene, hinge).getRotation().toString() + " against " + (frameRotation * rotation).toString();
            }
            for (float along : {0.3f, 0.72f, 1.25f}) {
                text += ", ray at " + std::to_string(along) + " m: " + (panelAt(position, rotation, along) ? "hit" : "miss");
            }
            return text;
        }

        // a ray across the panel near its far end, 1.25 m from the hinge
        bool panelAt(const Vector3& position, const Quaternion& rotation, float along = 1.25f) {
            const Vector3 tip = world(Vector3(along, 0, 0) * unit, position, rotation);
            if (twoD) {
                const Vector3 across = frameRotation * (rotation * Vector3(0, 1, 0)) * unit;
                return Ray(tip - across, across * 2.0f).intersects(Rigidbody2D(&scene, hinge)).hit;
            }
            // the world query (a Rigidbody's own ray test is in its shape's space)
            const RayReturn hit = Ray(tip + Vector3(0, 5, 0), Vector3(0, -10, 0)).intersects(&scene, RayFilter::BODY_3D);
            return hit.hit && hit.body == hinge;
        }
    };

}

TEST(PhysicsSync, AKinematicBodyTurnedByItsTransformTurnsAboutItsOrigin) {
    // a door's hinge, its panel off its origin, opened 100 degrees over a second by a script:
    // the body turns about the GameObject's origin, the Transform's position stays what was written
    for (bool twoD : {false, true}) {
        for (bool parented : {false, true}) {
            for (bool slide : {false, true}) {
                for (bool interpolation : {false, true}) {
                    SCOPED_TRACE(std::string(twoD ? "2D" : "3D") + (parented ? ", parented" : "") + (slide ? ", sliding" : "") +
                                 (interpolation ? ", interpolated" : ""));
                    OffsetHinge door(twoD, parented, interpolation);
                    for (int i = 1; i <= 60; i++) {
                        const Vector3 position = door.start + (slide ? Vector3(0.01f * i, 0, 0) * door.unit : Vector3::ZERO);
                        const Quaternion rotation(Angle::degToDefault(-100.0f * i / 60), door.axis());
                        door.write(position, rotation);
                        frame(door.scene, door.entities, 1, 0.5);
                        const Vector3 drift = door.transform().position - position;
                        ASSERT_LT(drift.length(), 1e-3f * door.unit) << "step " << i << ": the Transform's position moved by " << drift.toString();
                        ASSERT_LT((door.bodyOrigin() - door.world(Vector3::ZERO, position, rotation)).length(), 1e-3f * door.unit) << "step " << i;
                        ASSERT_TRUE(door.panelAt(position, rotation)) << "step " << i << ": the panel is not where the hinge turned it (" << door.describe(position, rotation) << ")";
                    }
                    // and it rests there
                    const Vector3 position = door.transform().position;
                    for (int i = 0; i < 10; i++) frame(door.scene, door.entities, 1, 0.5);
                    EXPECT_LT((door.transform().position - position).length(), 1e-3f * door.unit);
                }
            }
        }
    }
}

// ---- the same through Lua and the engine's frame (Engine::systemUpdate) -----------------------

namespace {

    // A door leaf script: yaws its GameObject 90 degrees over 0.5 s with setRotation (2D: about z),
    // or moves it 2 m (2D: 64 points) with `position`, from onUpdate, onFixedUpdate or a coroutine;
    // `once` writes 60 degrees on its third frame only. Before each write it checks the last one is
    // still what the GameObject reads (probe.bad counts the frames it is not).
    std::string doorScript(const std::string& mode, bool twoD) {
        return
            "local M = {}\n"
            "local MODE = '" + mode + "'\n"
            "local TWO_D = " + (twoD ? "true" : "false") + "\n"
            "function M:init()\n"
            "  self.go = GameObject(self.scene, self.entity); self.t = 0; self.n = 0\n"
            "  probe = { bad = 0, writes = 0 }\n"
            "  if MODE == 'fixed' then RegisterEngineEvent(self, 'onFixedUpdate') else RegisterEngineEvent(self, 'onUpdate') end\n"
            "end\n"
            "function M:start()\n"
            "  if MODE == 'coroutine' then\n"
            "    self:startCoroutine(function() while true do self:check(); self:write(Time.deltaTime); Coroutine.nextFrame() end end)\n"
            "  end\n"
            "end\n"
            "function M:check()\n"
            "  if self.expectRotation and math.abs(self.go.rotation:dot(self.expectRotation)) < 0.99999 then\n"
            "    probe.bad = probe.bad + 1; probe.last = tostring(self.go.rotation) .. ' vs ' .. tostring(self.expectRotation)\n"
            "  end\n"
            "  if self.expectPosition then\n"
            "    local d = self.go.position - self.expectPosition\n"
            "    if math.abs(d.x) + math.abs(d.y) + math.abs(d.z) > 1e-3 then\n"
            "      probe.bad = probe.bad + 1; probe.last = tostring(self.go.position) .. ' vs ' .. tostring(self.expectPosition)\n"
            "    end\n"
            "  end\n"
            "end\n"
            "function M:write(dt)\n"
            "  self.t = self.t + dt; self.n = self.n + 1\n"
            "  local k = math.min(self.t / 0.5, 1.0)\n"
            "  if MODE == 'once' then if self.n ~= 3 then return end; k = 2 / 3 end\n"
            "  if MODE == 'position' then\n"
            "    if TWO_D then self.go.position = Vector3(64 * k, 0, 0) else self.go.position = Vector3(2 * k, 0, 0) end\n"
            "    self.expectPosition = self.go.position\n"
            "  else\n"
            "    if TWO_D then self.go:setRotation(0, 0, 90 * k) else self.go:setRotation(0, 90 * k, 0) end\n"
            "    self.expectRotation = self.go.rotation\n"
            "  end\n"
            "  probe.writes = probe.writes + 1\n"
            "end\n"
            "function M:onUpdate() self:check(); if MODE ~= 'coroutine' then self:write(Time.deltaTime) end end\n"
            "function M:onFixedUpdate() self:check(); self:write(Time.fixedDeltaTime) end\n"
            "return M\n";
    }

    constexpr double DOOR_STEP = 1.0 / 64.0;

    class KinematicDoorScript : public scripttest::ScriptTest {
    protected:
        float previousUpdateTime = 0.0f;
        int scripts = 0;

        void SetUp() override {
            ScriptTest::SetUp();
            previousUpdateTime = Engine::getUpdateTime();
            Engine::setUpdateTime((float)DOOR_STEP);
        }

        void TearDown() override {
            lua("probe = nil");
            Engine::setUpdateTime(previousUpdateTime);
            ScriptTest::TearDown();
        }

        struct Outcome {
            int bad = 0;
            int writes = 0;
            float bodyOff = 0.0f;           // body against the Transform at the end
            float midSpeed = 0.0f;          // the body's speed (m/s or rad/s; 2D points/s) at 0.25 s
            Quaternion rotation;            // the Transform's at the end
            std::string summary;
        };

        // mode: update, fixed, coroutine, position, once; parent: the script on the leaf's
        // parent turns the parent, the leaf's kinematic body goes with it
        Outcome run(const std::string& mode, double frameDelta, int interpolation, bool twoD, bool parent = false) {
            Engine::removeAllScenes();
            Engine::restartGameClocks();
            Scene* scene = newScene();
            scene->setPhysicsInterpolation(interpolation != 0);
            scene->setGravity3D(Vector3::ZERO);
            const std::string className = "Door" + std::to_string(++scripts);
            writeScript(className, doorScript(mode, twoD));
            Entity frameEntity = NULL_ENTITY;
            if (parent) {
                frameEntity = entity(scene, "Frame");
                scene->getComponent<Transform>(frameEntity).position = Vector3(2, 0, 0);
            }
            const Entity leaf = entity(scene, "DoorLeaf", frameEntity);
            scene->getComponent<Transform>(leaf).position = twoD ? Vector3(16, 0, 0) : Vector3(0.5f, 1, 0);
            const RigidbodyInterpolation bodyInterpolation = interpolation == 2 ? RigidbodyInterpolation::EXTRAPOLATE : RigidbodyInterpolation::SCENE;
            if (twoD) {
                Rigidbody2DComponent body;
                body.type = BodyType::KINEMATIC;
                body.interpolation = bodyInterpolation;
                scene->addComponent<Rigidbody2DComponent>(leaf, body);
                Rigidbody2D(scene, leaf).createCenteredBoxCollider(32, 64);
            } else {
                RigidbodyComponent body;
                body.type = BodyType::KINEMATIC;
                body.interpolation = bodyInterpolation;
                Collider3D collider;
                collider.type = Collider3DType::BOX;
                collider.width = 1;
                collider.height = 2;
                collider.depth = 0.1f;
                body.colliders.push_back(collider);
                scene->addComponent<RigidbodyComponent>(leaf, body);
            }
            addScript(scene, parent ? frameEntity : leaf, className);
            LuaBinding::initializeLuaScripts(scene);
            Engine::setScene(scene);
            Engine::setFixedDeltatime(frameDelta);

            Outcome out;
            const int frames = (int)(0.8 / frameDelta);
            for (int i = 0; i < frames; i++) {
                frame();
                if (i == (int)(0.25 / frameDelta)) {
                    out.midSpeed = twoD ? std::fabs(Rigidbody2D(scene, leaf).getAngularVelocity()) : Rigidbody(scene, leaf).getAngularVelocity().length();
                    if (mode == "position") {
                        out.midSpeed = twoD ? Rigidbody2D(scene, leaf).getLinearVelocity().length() : Rigidbody(scene, leaf).getLinearVelocity().length();
                    }
                }
            }

            out.bad = std::atoi(lua("return probe.bad").c_str());
            out.writes = std::atoi(lua("return probe.writes").c_str());
            const Transform& transform = scene->getComponent<Transform>(leaf);
            out.rotation = transform.worldRotation;
            if (mode == "position") {
                const Vector3 body = twoD ? Vector3(Rigidbody2D(scene, leaf).getPosition().x, Rigidbody2D(scene, leaf).getPosition().y, 0)
                                          : Rigidbody(scene, leaf).getPosition();
                out.bodyOff = (body - transform.worldPosition).length();
            } else if (twoD) {
                out.bodyOff = 1.0f - std::fabs(Quaternion(Rigidbody2D(scene, leaf).getAngle(), Vector3(0, 0, 1)).dot(transform.worldRotation));
            } else {
                out.bodyOff = 1.0f - std::fabs(Rigidbody(scene, leaf).getRotation().dot(transform.worldRotation));
            }
            out.summary = std::string(twoD ? "2D " : "3D ") + (parent ? "parent " : "") + mode + " frame " + std::to_string(frameDelta) +
                          " interpolation " + std::to_string(interpolation) + ": " + std::to_string(out.bad) + " of " +
                          std::to_string(out.writes) + " writes undone (" + lua("return tostring(probe.last)") + ")";
            LuaBinding::cleanupLuaScripts(scene);
            Engine::removeAllScenes();
            return out;
        }
    };

}

TEST_F(KinematicDoorScript, FollowsWhatAScriptWritesFromAnyCallback) {
    // half a step, one, two steps and a 144 Hz display a frame; interpolation off, on, extrapolated
    for (bool twoD : {false, true}) {
        for (const char* mode : {"update", "fixed", "coroutine", "position", "once", "parent"}) {
            for (double delta : {DOOR_STEP, DOOR_STEP / 2, DOOR_STEP * 2, 1.0 / 144.0}) {
                for (int interpolation : {0, 1, 2}) {
                    const bool parent = std::string(mode) == "parent";
                    const Outcome out = run(parent ? "update" : mode, delta, interpolation, twoD, parent);
                    EXPECT_GT(out.writes, 0) << out.summary;
                    EXPECT_EQ(out.bad, 0) << out.summary;
                    EXPECT_LT(out.bodyOff, twoD && std::string(mode) == "position" ? 1e-2f : 1e-5f) << out.summary;
                }
            }
        }
    }
}

TEST_F(KinematicDoorScript, OnUpdateOnFixedUpdateAndACoroutineMoveItAlike) {
    // the same follow: a velocity (90 degrees in 0.5 s, pi rad/s), which pushes what it meets, and
    // the same pose at the end
    for (bool twoD : {false, true}) {
        const Outcome update = run("update", DOOR_STEP, 1, twoD);
        for (const char* mode : {"update", "fixed", "coroutine"}) {
            const Outcome out = run(mode, DOOR_STEP, 1, twoD);
            // Box2D's angles go through the Transform's roll in degrees: a little looser in 2D
            EXPECT_NEAR(out.midSpeed, (float)M_PI, twoD ? 5e-3f : 1e-3f) << out.summary;
            EXPECT_NEAR(std::fabs(out.rotation.dot(update.rotation)), 1.0f, 1e-6f) << out.summary;
        }
    }
}

// ---- what a script writes to the Transform of a body before the step --------------------------

namespace {

    // Writes `target` to the Transform of its GameObject: in start, on the third onUpdate or
    // onPostUpdate, on a key or a button, in a coroutine after the draw or between two steps, or in
    // every onFixedUpdate from the third on (`equal`: the pose its body has). `velocity`: then gives
    // it to the body
    const char* placerScript =
        "local M = {}\n"
        "function M:init()\n"
        "  self.go = GameObject(self.scene, self.entity); self.n = 0\n"
        "  if MODE == 'update' then RegisterEngineEvent(self, 'onUpdate') end\n"
        "  if MODE == 'postUpdate' then RegisterEngineEvent(self, 'onPostUpdate') end\n"
        "  if MODE == 'key' then RegisterEngineEvent(self, 'onKeyDown') end\n"
        "  if MODE == 'button' then RegisterEvent(self, button:getButtonComponent().onPress, 'onPress') end\n"
        "  if MODE == 'fixed' then RegisterEngineEvent(self, 'onFixedUpdate') end\n"
        "end\n"
        "function M:start()\n"
        "  if MODE == 'start' or MODE == 'later' or MODE:find('spawn') then self:place() end\n"
        "  if MODE == 'afterDraw' then self:startCoroutine(function() Coroutine.nextFrame(); Coroutine.waitForEndOfFrame(); self:place() end) end\n"
        "  if MODE == 'betweenSteps' then self:startCoroutine(function() for i = 1, 3 do Coroutine.waitForFixedUpdate() end self:place() end) end\n"
        "end\n"
        "function M:onKeyDown() self:place() end\n"
        "function M:onPress() self:place() end\n"
        "function M:onPostUpdate() self.n = self.n + 1; if self.n == 3 then self:place() end end\n"
        "function M:body() if TWO_D then return Rigidbody2D(self.scene, self.entity) end; return Rigidbody(self.scene, self.entity) end\n"
        "function M:place()\n"
        "  self.go.position = target; probe.written = probe.written + 1\n"
        "  if velocity then self:body().linearVelocity = velocity end\n"
        "end\n"
        "function M:onUpdate() self.n = self.n + 1; if self.n == 3 then self:place() end end\n"
        "function M:onFixedUpdate()\n"
        "  self.n = self.n + 1; if self.n < 3 then return end\n"
        "  if equal then local p = self:body().position; self.go.position = Vector3(p.x, p.y, 0); probe.written = probe.written + 1\n"
        "  else self:place() end\n"
        "end\n"
        "return M\n";

    // Makes a copy of the inactive `template` once: on its third onUpdate or onFixedUpdate, or when
    // it touches the ground
    const char* spawnerScript =
        "local M = {}\n"
        "function M:init()\n"
        "  self.n = 0\n"
        "  if MODE == 'spawnUpdate' then RegisterEngineEvent(self, 'onUpdate') end\n"
        "  if MODE == 'spawnFixed' then RegisterEngineEvent(self, 'onFixedUpdate') end\n"
        "end\n"
        "function M:spawn()\n"
        "  if probe.copy then return end\n"
        "  probe.copy = GameObject.instantiate(template); probe.copy:setActive(true)\n"
        "end\n"
        "function M:third() self.n = self.n + 1; if self.n == 3 then self:spawn() end end\n"
        "function M:onUpdate() self:third() end\n"
        "function M:onFixedUpdate() self:third() end\n"
        "function M:onCollisionEnter() if MODE == 'spawnContact' then self:spawn() end end\n"
        "function M:onCollisionEnter2D() if MODE == 'spawnContact' then self:spawn() end end\n"
        "return M\n";

    // The C++ counterpart of the script: its start places the GameObject
    struct CppPlacer : public ScriptBase {
        Vector3 target;
        CppPlacer(Scene* scene, Entity entity, Vector3 target) : ScriptBase(scene, entity), target(target) {}
        void start() override { GameObject(getScene(), getEntity()).setPosition(target); }
    };

    class BodyPlacedByItsTransform : public KinematicDoorScript {
    protected:
        bool wasDevelopment = false;
        bool viewWasLoaded = false;

        void SetUp() override {
            KinematicDoorScript::SetUp();
            InputActions::loadDefaults();
            InputActions::resetRuntimeState();
            viewWasLoaded = EngineTestAccess::setViewLoaded(false);   // no view: no canvas to lay out
            wasDevelopment = Engine::isDevelopmentBuild();
            Engine::setDevelopmentBuild(true);
        }

        void TearDown() override {
            lua("MODE = nil; TWO_D = nil; template = nil; target = nil; velocity = nil; equal = nil");
            Engine::setDevelopmentBuild(wasDevelopment);
            EngineTestAccess::setViewLoaded(viewWasLoaded);
            InputActions::resetRuntimeState();
            KinematicDoorScript::TearDown();
        }

        // what a run is made of, beside the callback that writes
        struct Options {
            double stepsPerFrame = 1.0;
            int phase = 0;              // how many steps later the contact of spawnContact comes
            bool child = false;         // the script is on the body's parent
            bool velocity = false;      // the script gives one too
            bool equal = false;         // it writes the pose the body has
            bool interpolation = false; // the body moves and is drawn between steps
            bool cpp = false;           // a C++ script
            bool twin = false;          // a second body of the same name and script
            bool sleeps = true;         // it may fall asleep
            bool asleep = false;        // a 2D one starts asleep
        };
        struct Placed {
            float kept = 0.0f;          // where the GameObject is, over the distance to the target
            float speed = 0.0f;         // its body's, over the one given
            int warnings = 0;
            std::string summary;
        };

        static float unit(bool twoD) { return twoD ? 64.0f : 1.0f; }

        Entity body(Scene* scene, const std::string& name, Vector3 position, BodyType type, bool twoD, bool active, const Options& options) {
            const Entity e = entity(scene, name, NULL_ENTITY, active);
            scene->getComponent<Transform>(e).position = position * unit(twoD);
            if (twoD) {
                Rigidbody2DComponent component;
                component.type = type;
                component.sleepingMode = !options.sleeps  ? RigidbodySleepMode2D::NEVER_SLEEP
                                         : options.asleep ? RigidbodySleepMode2D::START_ASLEEP
                                                          : RigidbodySleepMode2D::START_AWAKE;
                scene->addComponent<Rigidbody2DComponent>(e, component);
                Rigidbody2D(scene, e).createCenteredBoxCollider(64, 64);
            } else {
                RigidbodyComponent component;
                component.type = type;
                component.allowSleeping = options.sleeps;
                component.linearDamping = 0;   // a velocity stays as it was given
                Collider3D collider;
                collider.type = Collider3DType::BOX;
                collider.width = collider.height = collider.depth = 1;
                component.colliders.push_back(collider);
                scene->addComponent<RigidbodyComponent>(e, component);
            }
            return e;
        }

        // a body at the origin whose script writes (3, 2, 0)
        Placed run(const std::string& mode, BodyType type, bool twoD, const Options& options) {
            Engine::removeAllScenes();
            Engine::restartGameClocks();
            Logger::flush();
            system.logLines.clear();
            Scene* scene = newScene();
            scene->setGravity3D(Vector3::ZERO);
            scene->setGravity2D(Vector2(0, 0));
            scene->setPhysicsInterpolation(options.interpolation);
            const Vector3 target = Vector3(3, 2, 0) * unit(twoD);
            const auto number = [](float value) { return std::to_string(value); };
            lua("MODE = '" + mode + "'; TWO_D = " + (twoD ? "true" : "false") + "; probe = { written = 0 }; equal = " +
                (options.equal ? "true" : "nil") + "; target = Vector3(" + number(target.x) + ", " + number(target.y) + ", 0); velocity = " +
                (!options.velocity ? "nil" : twoD ? "Vector2(32, 0)" : "Vector3(0.5, 0, 0)"));
            setScene("scene", scene);
            writeScript("Placer", placerScript);
            writeScript("Spawner", spawnerScript);
            const bool spawned = mode.rfind("spawn", 0) == 0;
            const bool later = mode == "later";
            Entity root = NULL_ENTITY;
            if (options.child) root = entity(scene, "Holder", NULL_ENTITY, !spawned);
            Entity placed = body(scene, "Placed", Vector3(0, 0, 0), type, twoD, options.child || !spawned, options);
            if (options.child) scene->addEntityChild(root, placed, false);
            else root = placed;
            std::unique_ptr<CppPlacer> cppScript;
            if (options.cpp) {
                cppScript = std::make_unique<CppPlacer>(scene, root, target);
                ScriptEntry entry;
                entry.type = ScriptType::CPP;
                entry.className = "CppPlacer";
                entry.enabled = !later;
                entry.instance = cppScript.get();
                entry.cppScript = ScriptMessages::asScriptBase(cppScript.get());
                entry.cppMessageMask = ScriptMessages::cppMask<CppPlacer>();
                ScriptComponent component;
                component.scripts.push_back(entry);
                scene->addComponent<ScriptComponent>(root, component);
            } else {
                addScript(scene, root, "Placer", !later);
            }
            if (options.twin) addScript(scene, body(scene, "Placed", Vector3(0, -20, 0), type, twoD, true, options), "Placer");
            std::unique_ptr<Camera> camera;
            Entity button = NULL_ENTITY;
            if (mode == "button") {
                // a scene with a UI camera: keys reach its UI
                camera = std::make_unique<Camera>(scene);
                camera->setType(CameraType::CAMERA_UI);
                scene->setCamera(camera->getEntity());
                button = entity(scene, "Button");
                scene->addComponent<RectTransformComponent>(button, {});
                scene->addComponent<UIComponent>(button, {});
                scene->addComponent<ImageComponent>(button, {});
                scene->addComponent<ButtonComponent>(button, {});
                scene->getSystem<UISystem>()->createButtonObjects(button, scene->getComponent<ButtonComponent>(button));
                lua("button = Button(scene, " + std::to_string(button) + ")");
            }
            Entity spawner = NULL_ENTITY;
            if (mode == "spawnContact") {
                body(scene, "Ground", Vector3(20, 0, 0), BodyType::STATIC, twoD, true, options);
                spawner = body(scene, "Ball", Vector3(20, 1.25f + 0.1f * (float)options.phase, 0), BodyType::DYNAMIC, twoD, true, options);
            } else if (spawned) {
                spawner = entity(scene, "Spawner");
            }
            if (spawned) {
                addScript(scene, spawner, "Spawner");
                lua("template = GameObject(scene, " + std::to_string(root) + ")");
            }
            const auto setVelocity = [&](Entity e, float x, float y) {
                if (twoD) Rigidbody2D(scene, e).setLinearVelocity(Vector2(x, y) * unit(twoD));
                else Rigidbody(scene, e).setLinearVelocity(Vector3(x, y, 0));
            };
            LuaBinding::initializeLuaScripts(scene);
            Engine::setScene(scene);
            Engine::setFixedDeltatime(DOOR_STEP * options.stepsPerFrame);
            for (int i = 0; i < 40; i++) {
                frame();
                if (i == 3 && mode == "spawnContact") setVelocity(spawner, 0, -0.1f / (float)DOOR_STEP);
                if (i == 3 && later) ScriptRuntime::setScriptEnabled(scene, root, 0, true);
                if (i == 8 && button != NULL_ENTITY) scene->getSystem<UISystem>()->setSelected(button);
                if (i == 8 && (mode == "key" || mode == "button")) {
                    Engine::systemKeyDown(D_KEY_ENTER, false, 0);
                    Engine::systemKeyUp(D_KEY_ENTER, false, 0);
                }
                if (i == 0 && options.interpolation && type == BodyType::DYNAMIC) setVelocity(placed, 1, 0);
            }

            Placed out;
            out.summary = std::string(twoD ? "2D " : "3D ") + bodyTypeName(type) + " " + mode + (options.child ? " below the script" : "") +
                          (options.cpp ? " C++" : "") + ", " + number((float)options.stepsPerFrame) + " steps a frame, phase " + std::to_string(options.phase);
            if (!options.cpp) {
                EXPECT_GT(std::atoi(lua("return probe.written").c_str()), 0) << out.summary;
            }
            if (spawned) {
                placed = (Entity)std::atoll(lua("return probe.copy and probe.copy.entity or 0").c_str());
                auto transforms = scene->getComponentArray<Transform>();
                for (size_t i = 0; options.child && i < transforms->size(); i++) {
                    if (transforms->getComponentFromIndex(i).parent == placed) {
                        placed = transforms->getEntity(i);
                        break;
                    }
                }
            }
            const Transform* transform = scene->findComponent<Transform>(placed);
            if (!transform) {
                ADD_FAILURE() << out.summary << ": no copy was made";
                return out;
            }
            Vector3 real, velocity;
            if (twoD) {
                const Vector2 position = Rigidbody2D(scene, placed).getPosition(), linear = Rigidbody2D(scene, placed).getLinearVelocity();
                real = Vector3(position.x, position.y, 0);
                velocity = Vector3(linear.x, linear.y, 0);
            } else {
                real = Rigidbody(scene, placed).getPosition();
                velocity = Rigidbody(scene, placed).getLinearVelocity();
            }
            if (!options.interpolation) {
                EXPECT_LT((transform->worldPosition - real).length(), 1e-3f * unit(twoD)) << out.summary << ": the body is not where its GameObject is";
            }
            out.kept = transform->worldPosition.length() / target.length();
            out.speed = velocity.length() / (0.5f * unit(twoD));
            Logger::flush();
            for (const std::string& line : system.logLines) {
                if (line.find("moved or turned by its Transform") != std::string::npos) out.warnings++;
            }
            lua("template = nil; probe = nil; button = nil");
            if (cppScript) {
                ScriptRuntime::forgetInstance(cppScript.get());
                scene->getComponent<ScriptComponent>(root).scripts.clear();
            }
            LuaBinding::cleanupLuaScripts(scene);
            Engine::removeAllScenes();
            return out;
        }
    };

}

// Where a script places a body it stays, whatever callback writes it but onFixedUpdate and however
// many steps its frame runs (at 240, 60 and 30 frames a second): what start, a key or a button wrote
// was lost in a frame that ran a step
TEST_F(BodyPlacedByItsTransform, AWriteFromAnyOtherCallbackPlacesIt) {
    for (const char* mode : {"update", "start", "spawnUpdate", "spawnFixed", "spawnContact", "later", "key", "button",
                             "postUpdate", "afterDraw", "betweenSteps"}) {
        for (bool twoD : {false, true}) {
            for (BodyType type : bodyTypes) {
                for (double steps : {0.25, 1.0, 2.0}) {
                    for (int phase = 0; phase < (std::string(mode) == "spawnContact" ? 2 : 1); phase++) {
                        Options options;
                        options.stepsPerFrame = steps;
                        options.phase = phase;
                        const Placed out = run(mode, type, twoD, options);
                        EXPECT_NEAR(out.kept, 1.0f, 1e-3f) << out.summary;
                        EXPECT_EQ(out.warnings, 0) << out.summary;
                    }
                }
            }
        }
    }
}

TEST_F(BodyPlacedByItsTransform, StartOfAParentAndOfACppScriptPlaceItToo) {
    for (bool twoD : {false, true}) {
        for (BodyType type : bodyTypes) {
            for (double steps : {0.25, 1.0, 2.0}) {
                Options child;
                child.child = true;
                child.stepsPerFrame = steps;
                for (const char* mode : {"spawnFixed", "later"}) {
                    const Placed out = run(mode, type, twoD, child);
                    EXPECT_NEAR(out.kept, 1.0f, 1e-3f) << out.summary;
                }
                Options cpp;
                cpp.cpp = true;
                cpp.stepsPerFrame = steps;
                const Placed out = run("later", type, twoD, cpp);
                EXPECT_NEAR(out.kept, 1.0f, 1e-3f) << out.summary;
            }
        }
    }
}

TEST_F(BodyPlacedByItsTransform, AVelocityGivenInStartStays) {
    Options options;
    options.velocity = true;
    for (bool twoD : {false, true}) {
        for (BodyType type : {BodyType::DYNAMIC, BodyType::KINEMATIC}) {
            const Placed control = run("spawnUpdate", type, twoD, options);
            EXPECT_NEAR(control.speed, 1.0f, 1e-3f) << control.summary;
            EXPECT_GT(control.kept, 1.02f) << control.summary << ": it moves on from there";
            for (const char* mode : {"spawnFixed", "later"}) {
                const Placed out = run(mode, type, twoD, options);
                EXPECT_NEAR(out.speed, 1.0f, 1e-3f) << out.summary;
                EXPECT_GT(out.kept, 1.02f) << out.summary << ": it moves on from there";
            }
        }
    }
}

// By design the step writes a dynamic body's pose, and a static 3D one's, over what onFixedUpdate
// wrote: said once for a name, in development builds
TEST_F(BodyPlacedByItsTransform, AWriteInOnFixedUpdateIsDiscardedAndSaidOnce) {
    for (bool twoD : {false, true}) {
        for (BodyType type : bodyTypes) {
            const bool discarded = type == BodyType::DYNAMIC || (type == BodyType::STATIC && !twoD);
            for (double steps : {0.25, 1.0, 2.0}) {
                Options options;
                options.stepsPerFrame = steps;
                options.sleeps = false;
                const Placed out = run("fixed", type, twoD, options);
                EXPECT_NEAR(out.kept, discarded ? 0.0f : 1.0f, 1e-3f) << out.summary;
                EXPECT_EQ(out.warnings, discarded ? 1 : 0) << out.summary;
                if (discarded) {
                    EXPECT_TRUE(logged("\"Placed\" was moved")) << out.summary;
                }
            }
        }
        Options twin;
        twin.twin = true;
        const Placed both = run("fixed", BodyType::DYNAMIC, twoD, twin);
        EXPECT_EQ(both.warnings, 1) << both.summary << ", two of one name";
        Engine::setDevelopmentBuild(false);
        Options awake;
        awake.sleeps = false;
        const Placed release = run("fixed", BodyType::DYNAMIC, twoD, awake);
        EXPECT_NEAR(release.kept, 0.0f, 1e-3f) << release.summary;
        EXPECT_EQ(release.warnings, 0) << release.summary;
        Engine::setDevelopmentBuild(true);
    }
}

TEST_F(BodyPlacedByItsTransform, NothingIsSaidWhereNothingIsLost) {
    for (bool twoD : {false, true}) {
        for (double steps : {0.25, 1.0, 2.0}) {
            // the engine's own writes: a moving body drawn between its steps
            Options moving;
            moving.stepsPerFrame = steps;
            moving.interpolation = true;
            const Placed drawn = run("update", BodyType::DYNAMIC, twoD, moving);
            EXPECT_EQ(drawn.warnings, 0) << drawn.summary;
            // and a script that writes the pose the body has over the drawn one
            moving.equal = true;
            const Placed equal = run("fixed", BodyType::DYNAMIC, twoD, moving);
            EXPECT_EQ(equal.warnings, 0) << equal.summary;
            if (twoD) {
                // and a 2D body asleep: its step writes nothing back
                Options asleep;
                asleep.stepsPerFrame = steps;
                asleep.asleep = true;
                const Placed kept = run("fixed", BodyType::DYNAMIC, twoD, asleep);
                EXPECT_NEAR(kept.kept, 1.0f, 1e-3f) << kept.summary;
                EXPECT_EQ(kept.warnings, 0) << kept.summary;
            }
        }
    }
}

}  // namespace PhysicsSyncTest_cpp
