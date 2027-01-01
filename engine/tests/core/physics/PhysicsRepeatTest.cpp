// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The same scene and the same inputs per fixed step end in the same state, bit for bit, on the same
// build (docs/mcp/guide/physics.md, "Repeatable runs"), whatever thread runs the step's jobs. The
// hashes are printed ([repeat] lines): two CPUs' can be held against each other.

#ifdef JASPERENGINE_PHYSICS_3D

#include "Engine.h"
#include "Input.h"
#include "Scene.h"
#include "component/BuoyancyComponent.h"
#include "component/CharacterController2DComponent.h"
#include "component/CharacterControllerComponent.h"
#include "component/MeshComponent.h"
#include "component/Rigidbody2DComponent.h"
#include "component/RigidbodyComponent.h"
#include "component/Transform.h"
#include "component/WaterVolumeComponent.h"
#include "component/WheelColliderComponent.h"
#include "object/physics/CharacterController.h"
#include "object/physics/CharacterController2D.h"
#include "shader/ShaderUniforms.h"
#include "subsystem/PhysicsSystem.h"
#include "subsystem/RenderSystem.h"
#include "../ecs/EcsTestUtil.h"
#include "support/AllocationCounter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace PhysicsRepeatTest_cpp {

using namespace jasperengine;

namespace {

    constexpr float REPEAT_DT = 1.0f / 60.0f;
    constexpr int REPEAT_STEPS = 300;

    // one hash for each part of the engine that moves bodies
    enum RepeatPart { CRATES, CAR, CHARACTER, FLOATS, PILE_2D, CHARACTER_2D, REPEAT_PARTS };
    const char* const REPEAT_NAMES[REPEAT_PARTS] = {"crates", "car", "character", "floats", "pile2D", "character2D"};
    using RepeatHashes = std::array<uint64_t, REPEAT_PARTS>;

    struct RepeatScene {
        std::unique_ptr<Scene> scene = std::make_unique<Scene>();
        PhysicsSystem* physics = nullptr;
        std::vector<Entity> parts[REPEAT_PARTS];

        explicit RepeatScene(bool callingThread) {
            test::disableSubSystems(*scene);
            scene->getScheduler().setEnabled("PhysicsSystem", true);
            physics = scene->getSystem<PhysicsSystem>().get();
            physics->setGravity3D(0.0f, -9.81f, 0.0f);
            physics->setSynchronousContactEvents3D(callingThread);
            box(Vector3(0.0f, -0.5f, 0.0f), Quaternion(), Vector3(400.0f, 1.0f, 400.0f), BodyType::STATIC);
        }

        Entity box(const Vector3& position, const Quaternion& rotation, const Vector3& size, BodyType type) {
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
            scene->addComponent<RigidbodyComponent>(entity, rigidbody);
            return entity;
        }

        void crates() {
            for (int i = 0; i < 125; i++) {
                const float x = static_cast<float>(i % 5), y = static_cast<float>(i / 25), z = static_cast<float>(i / 5 % 5);
                const Quaternion turned = Quaternion(static_cast<float>(i) * 0.125f, 1.0f, 0.25f, 0.5f).normalized();
                parts[CRATES].push_back(box(Vector3(x * 1.25f + y * 0.125f, 1.0f + y * 1.5f, z * 1.25f), turned, Vector3(1.0f, 1.0f, 1.0f), BodyType::DYNAMIC));
            }
        }

        void car() {
            const Entity body = box(Vector3(40.0f, 1.0f, 0.0f), Quaternion(), Vector3(1.5f, 0.5f, 3.5f), BodyType::DYNAMIC);
            RigidbodyComponent& rigidbody = scene->getComponent<RigidbodyComponent>(body);
            rigidbody.automaticMass = false;
            rigidbody.mass = 1500.0f;
            parts[CAR].push_back(body);
            for (int i = 0; i < 4; i++) {
                const Entity wheel = test::makeTransformEntity(*scene, body);
                Transform& transform = scene->getComponent<Transform>(wheel);
                transform.position = Vector3(i % 2 ? 0.75f : -0.75f, -0.25f, i < 2 ? 1.25f : -1.25f);
                transform.needUpdate = true;
                WheelColliderComponent component;
                component.radius = 0.35f;
                component.motorTorque = 400.0f;
                component.steerAngle = i < 2 ? 12.0f : 0.0f;
                scene->addComponent<WheelColliderComponent>(wheel, component);
                parts[CAR].push_back(wheel);
            }
        }

        void character() {
            // it walks into a crate
            parts[CHARACTER].push_back(box(Vector3(-40.0f, 0.5f, 3.0f), Quaternion(), Vector3(1.0f, 1.0f, 1.0f), BodyType::DYNAMIC));
            const Entity entity = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(entity);
            transform.position = Vector3(-39.75f, 1.0f, 0.0f);
            transform.needUpdate = true;
            scene->addComponent<CharacterControllerComponent>(entity, CharacterControllerComponent());
            parts[CHARACTER].push_back(entity);
        }

        void floats() {
            const Entity lake = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(lake);
            transform.position = Vector3(0.0f, 5.0f, 60.0f);
            transform.needUpdate = true;
            WaterVolumeComponent volume;
            volume.size = Vector3(30.0f, 4.0f, 30.0f);
            scene->addComponent<WaterVolumeComponent>(lake, volume);
            MeshComponent mesh;
            mesh.numSubmeshes = 1;
            mesh.submeshes[0].material.shader = "library:water";
            mesh.submeshes[0].material.shaderFeatures = {"WAVES"};
            ShaderUniforms::set(mesh.submeshes[0].material.shaderParams, "waveHeight", Vector4(0.3f, 0.0f, 0.0f, 0.0f));
            ShaderUniforms::set(mesh.submeshes[0].material.shaderParams, "waveLength", Vector4(12.0f, 0.0f, 0.0f, 0.0f));
            ShaderUniforms::set(mesh.submeshes[0].material.shaderParams, "waveSpeed", Vector4(2.0f, 0.0f, 0.0f, 0.0f));
            scene->addComponent<MeshComponent>(lake, mesh);
            for (int i = 0; i < 9; i++) {
                const Entity crate = box(Vector3(-8.0f + 8.0f * static_cast<float>(i % 3), 6.0f, 52.0f + 8.0f * static_cast<float>(i / 3)), Quaternion(), Vector3(1.0f, 1.0f, 1.0f), BodyType::DYNAMIC);
                scene->getComponent<RigidbodyComponent>(crate).colliders[0].density = 500.0f;
                scene->addComponent<BuoyancyComponent>(crate, BuoyancyComponent{});
                parts[FLOATS].push_back(crate);
            }
        }

        Entity shape2D(const Vector2& position, Collider2DType kind, const Vector2& size, BodyType type) {
            const Entity entity = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(entity);
            transform.position = Vector3(position.x, position.y, 0.0f);
            transform.needUpdate = true;
            Rigidbody2DComponent rigidbody;
            rigidbody.type = type;
            rigidbody.colliders.resize(1);
            Collider2D& collider = rigidbody.colliders[0];
            collider.type = kind;
            if (kind == Collider2DType::POLYGON) {
                collider.pointA = size * -0.5f;
                collider.pointB = size * 0.5f;
            } else {
                collider.pointB = Vector2(size.x, 0.0f);  // a capsule's other end
                collider.radius = size.y * 0.5f;
            }
            scene->addComponent<Rigidbody2DComponent>(entity, rigidbody);
            return entity;
        }

        // 64 points to the metre
        void flat() {
            shape2D(Vector2(0.0f, -32.0f), Collider2DType::POLYGON, Vector2(12800.0f, 64.0f), BodyType::STATIC);
            const Collider2DType kinds[3] = {Collider2DType::POLYGON, Collider2DType::CIRCLE, Collider2DType::CAPSULE};
            for (int i = 0; i < 60; i++) {
                const Vector2 at(static_cast<float>(i % 6) * 72.0f + static_cast<float>(i / 6) * 9.0f, 48.0f + static_cast<float>(i / 6) * 80.0f);
                parts[PILE_2D].push_back(shape2D(at, kinds[i % 3], Vector2(48.0f, 40.0f), BodyType::DYNAMIC));
            }
            parts[CHARACTER_2D].push_back(shape2D(Vector2(-1000.0f, 32.0f), Collider2DType::POLYGON, Vector2(64.0f, 64.0f), BodyType::DYNAMIC));
            const Entity entity = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(entity);
            transform.position = Vector3(-1200.0f, 80.0f, 0.0f);
            transform.needUpdate = true;
            CharacterController2DComponent component;
            component.radius = 25.0f;
            component.height = 115.0f;
            component.stepOffset = 20.0f;
            scene->addComponent<CharacterController2DComponent>(entity, component);
            parts[CHARACTER_2D].push_back(entity);
        }

        void resolveTransforms() {
            auto transforms = scene->getComponentArray<Transform>();
            for (size_t i = 0; i < transforms->size(); i++) {
                Transform& transform = transforms->getComponentFromIndex(i);
                if (transform.needUpdate) scene->getSystem<RenderSystem>()->updateTransform(transform, transforms->getEntity(i));
            }
        }

        void run() {
            CharacterController walker(scene.get(), parts[CHARACTER].back());
            CharacterController2D walker2D(scene.get(), parts[CHARACTER_2D].back());
            for (int i = 0; i < REPEAT_STEPS; i++) {
                scene->advanceSceneTime(REPEAT_DT);
                resolveTransforms();
                Input::beginFixedStep();
                walker.simpleMove(Vector3(0.0f, 0.0f, 2.0f));
                walker2D.simpleMove(Vector2(128.0f, 0.0f));
                scene->fixedUpdate(REPEAT_DT);
                Input::endFixedStep();
            }
            resolveTransforms();
        }

        RepeatHashes hashes() const {
            RepeatHashes result;
            for (int part = 0; part < REPEAT_PARTS; part++) {
                uint64_t hash = 1469598103934665603ull;
                for (const Entity entity : parts[part]) {
                    const Transform& transform = scene->getComponent<Transform>(entity);
                    const float pose[7] = {transform.position.x, transform.position.y, transform.position.z,
                                           transform.rotation.x, transform.rotation.y, transform.rotation.z, transform.rotation.w};
                    unsigned char bytes[sizeof(pose)];
                    std::memcpy(bytes, pose, sizeof(pose));
                    for (const unsigned char byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
                }
                result[part] = hash;
            }
            return result;
        }
    };

    RepeatHashes repeatRun(bool callingThread) {
        // the waves read the game's clock
        Engine::setFixedDeltatime(0.0);
        Engine::latchShaderTime();
        Engine::setFixedDeltatime(REPEAT_DT);
        RepeatScene scene(callingThread);
        scene.crates();
        scene.car();
        scene.floats();
        scene.character();
        scene.flat();
        scene.run();
        const Vector3 car = scene.scene->getComponent<Transform>(scene.parts[CAR][0]).position;
        const Vector3 walker = scene.scene->getComponent<Transform>(scene.parts[CHARACTER].back()).position;
        std::printf("[repeat] car at %.4f %.4f %.4f, character at %.4f %.4f %.4f\n", car.x, car.y, car.z, walker.x, walker.y, walker.z);
        // the parts did something
        EXPECT_GT((car - Vector3(40.0f, 1.0f, 0.0f)).length(), 1.0f);
        EXPECT_GT(walker.z, 1.0f);
        return scene.hashes();
    }

}

TEST(PhysicsRepeat, TheSameInputsEndInTheSameStateOnEveryRunAndThreadCount) {
    const float updateTime = Engine::getUpdateTime();
    Engine::setUpdateTime(REPEAT_DT);
    const RepeatHashes jobs = repeatRun(false);
    const RepeatHashes again = repeatRun(false);
    const RepeatHashes alone = repeatRun(true);
    Engine::setFixedDeltatime(0.0);
    Engine::setUpdateTime(updateTime);
    for (int part = 0; part < REPEAT_PARTS; part++) {
        std::printf("[repeat] %s %016llx\n", REPEAT_NAMES[part], static_cast<unsigned long long>(jobs[part]));
        EXPECT_EQ(jobs[part], again[part]) << REPEAT_NAMES[part] << ": a second run";
        EXPECT_EQ(jobs[part], alone[part]) << REPEAT_NAMES[part] << ": the jobs on the calling thread";
    }
}

// every body of a step writes its pose back; the set of those written keeps its storage. What is
// left is the physics library's: two lists while it rebuilds the tree of the bodies that moved
TEST(PhysicsRepeat, AStepAllocatesNothingPerBody) {
    RepeatScene world(true);
    world.crates();
    for (int i = 0; i < REPEAT_STEPS; i++)
        world.scene->fixedUpdate(REPEAT_DT);
    uint64_t least = UINT64_MAX;
    for (int i = 0; i < 20; i++) {
        testsupport::ThreadAllocationCount allocations;
        world.scene->fixedUpdate(REPEAT_DT);
        least = std::min(least, allocations.count());
    }
    if (testsupport::countsAllocations()) {
        EXPECT_LE(least, 2u);
    }
}

}  // namespace PhysicsRepeatTest_cpp

#endif
