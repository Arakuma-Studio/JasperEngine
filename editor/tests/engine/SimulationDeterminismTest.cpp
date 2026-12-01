// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// The determinism harness: the same scene and the same inputs give the same simulation, step for
// step and bit for bit, through the engine's own frame (Engine::systemUpdate: the fixed steps, the
// scripts, the physics and its interpolation). A 3D scene (Jolt: a pile of boxes and convex hulls,
// a kinematic lift, a pushed body) and a 2D one (Box2D: a ramp, circles and boxes, a lift, a
// pushed ball). The inputs come from onFixedUpdate, so they are the same per step however the steps
// fall in frames. Each run hashes every body's pose and velocity after every frame.
// - the same run twice in fresh scenes;
// - one step per frame against several (a frame delta of N steps): equal after the same steps;
// - a scene whose worlds already ran the level (its GameObjects put back, their scripts made again
//   and the worlds restarted, as the editor's Play does) against fresh worlds: Box2D and Jolt repeat a run
//   only from the same history, so without PhysicsSystem::restartWorlds the level leaves the
//   fresh run at its first frame (#44, #463).

#include "ScriptTestHarness.h"

#include "component/Rigidbody2DComponent.h"
#include "component/RigidbodyComponent.h"
#include "object/physics/Rigidbody.h"
#include "object/physics/Rigidbody2D.h"
#include "subsystem/PhysicsSystem.h"
#include "subsystem/RenderSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace SimulationDeterminismTest_cpp {

using namespace jasperengine;
using namespace jasperengine::scripttest;

namespace {

    // a power of two: N steps a frame are exactly N fixed steps, no rounding left over
    constexpr double STEP = 1.0 / 64.0;

    // inputs per fixed step: a force pattern and an impulse on a dynamic body, a lift moved by
    // MovePosition, all counted in steps
    const char* PUSHER_3D =
        "local M = {}\n"
        "function M:init() self.rb = Rigidbody(self.scene, self.entity); self.n = 0; RegisterEngineEvent(self, 'onFixedUpdate') end\n"
        "function M:onFixedUpdate()\n"
        "  self.n = self.n + 1\n"
        "  if self.n % 37 < 9 then self.rb:applyForce(Vector3(1500 * math.sin(self.n * 0.1), 0, 900)) end\n"
        "  if self.n == 50 then self.rb:applyImpulse(Vector3(0, 2500, -400)) end\n"
        "end\n"
        "return M\n";
    const char* LIFT_3D =
        "local M = {}\n"
        "function M:init() self.rb = Rigidbody(self.scene, self.entity); self.n = 0; self.base = GameObject(self.scene, self.entity).position; RegisterEngineEvent(self, 'onFixedUpdate') end\n"
        "function M:onFixedUpdate()\n"
        "  self.n = self.n + 1\n"
        "  self.rb:movePosition(Vector3(self.base.x + 2 * math.sin(self.n * 0.03), self.base.y + 0.5 * math.sin(self.n * 0.05), self.base.z))\n"
        "end\n"
        "return M\n";
    const char* PUSHER_2D =
        "local M = {}\n"
        "function M:init() self.rb = Rigidbody2D(self.scene, self.entity); self.n = 0; RegisterEngineEvent(self, 'onFixedUpdate') end\n"
        "function M:onFixedUpdate()\n"
        "  self.n = self.n + 1\n"
        "  if self.n % 29 < 7 then self.rb:applyForceToCenter(Vector2(40 * math.sin(self.n * 0.13), 0), true) end\n"
        "  if self.n == 40 then self.rb:applyLinearImpulseToCenter(Vector2(-3, 6), true) end\n"
        "end\n"
        "return M\n";
    const char* LIFT_2D =
        "local M = {}\n"
        "function M:init() self.rb = Rigidbody2D(self.scene, self.entity); self.n = 0; self.base = GameObject(self.scene, self.entity).position; RegisterEngineEvent(self, 'onFixedUpdate') end\n"
        "function M:onFixedUpdate()\n"
        "  self.n = self.n + 1\n"
        "  self.rb:movePosition(Vector2(self.base.x + 96 * math.sin(self.n * 0.04), self.base.y + 32 * math.sin(self.n * 0.07)))\n"
        "end\n"
        "return M\n";

    struct Fnv {
        uint64_t value = 1469598103934665603ull;
        void add(float f) {
            uint32_t bits;
            std::memcpy(&bits, &f, sizeof(bits));
            for (int i = 0; i < 4; i++) {
                value ^= (bits >> (i * 8)) & 0xffu;
                value *= 1099511628211ull;
            }
        }
    };

    // the hash of the scene after each frame, and the fixed steps run by then
    struct Trace {
        std::vector<uint64_t> hashes;
        std::vector<uint64_t> steps;
        // after the first frame: each body's pose and velocity, for the report of a difference
        std::vector<std::string> firstFrame;

        // the hash after `step` fixed steps (0 when no frame ended there)
        uint64_t atStep(uint64_t step) const {
            for (size_t i = 0; i < steps.size(); i++) {
                if (steps[i] == step) return hashes[i];
            }
            return 0;
        }
    };

    class SimulationDeterminism : public ScriptTest {
    protected:
        float previousUpdateTime = 0.0f;
        std::vector<Entity> bodies;
        uint64_t stepsRun = 0;

        void SetUp() override {
            ScriptTest::SetUp();
            previousUpdateTime = Engine::getUpdateTime();
            Engine::setUpdateTime((float)STEP);
            writeScript("Pusher3D", PUSHER_3D);
            writeScript("Lift3D", LIFT_3D);
            writeScript("Pusher2D", PUSHER_2D);
            writeScript("Lift2D", LIFT_2D);
            Engine::onFixedUpdate.add("determinism-steps", std::function<void()>([this]() { stepsRun++; }));
        }

        void TearDown() override {
            Engine::onFixedUpdate.remove("determinism-steps");
            Engine::setUpdateTime(previousUpdateTime);
            ScriptTest::TearDown();
        }

        Entity body3D(Scene* scene, const std::string& name, const Vector3& position, BodyType type, const Collider3D& collider) {
            const Entity e = entity(scene, name);
            Transform& transform = scene->getComponent<Transform>(e);
            transform.position = position;
            transform.rotation = Quaternion(17.0f * (float)bodies.size(), Vector3(0.3f, 1.0f, 0.2f).normalized());
            RigidbodyComponent body;
            body.type = type;
            body.colliders.push_back(collider);
            scene->addComponent<RigidbodyComponent>(e, body);
            bodies.push_back(e);
            return e;
        }

        static Collider3D box(const Vector3& size) {
            Collider3D collider;
            collider.type = Collider3DType::BOX;
            collider.width = size.x;
            collider.height = size.y;
            collider.depth = size.z;
            return collider;
        }

        // an irregular hull, different per body
        static Collider3D hull(int seed) {
            Collider3D collider;
            collider.type = Collider3DType::CONVEX_HULL;
            collider.source = Collider3DSource::RAW_VERTICES;
            for (int i = 0; i < 14; i++) {
                const float a = (float)i * 2.399963f + (float)seed;
                const float y = -0.5f + (float)i / 13.0f;
                const float r = 0.35f + 0.15f * std::sin((float)(i * 7 + seed));
                collider.vertices.push_back(Vector3(r * std::cos(a), y * (0.8f + 0.05f * (float)seed), r * std::sin(a)));
            }
            return collider;
        }

        // the 3D level: a floor, a pile of boxes and hulls, a lift and a pushed box (ids from first)
        void level3D(Scene* scene) {
            body3D(scene, "Floor", Vector3(0, -0.5f, 0), BodyType::STATIC, box(Vector3(40, 1, 40)));
            for (int i = 0; i < 12; i++) {
                const float x = (float)(i % 4) * 1.05f - 1.5f;
                const float y = 0.6f + (float)(i / 4) * 1.1f;
                body3D(scene, "Box" + std::to_string(i), Vector3(x + 0.07f * (float)(i % 3), y, 0.1f * (float)(i % 2)), BodyType::DYNAMIC,
                       box(Vector3(1, 1, 1)));
            }
            for (int i = 0; i < 6; i++) {
                body3D(scene, "Hull" + std::to_string(i), Vector3(-1.0f + 0.45f * (float)i, 4.5f + 0.8f * (float)i, -0.3f + 0.1f * (float)i),
                       BodyType::DYNAMIC, hull(i));
            }
            const Entity lift = body3D(scene, "Lift", Vector3(3, 0.3f, 3), BodyType::KINEMATIC, box(Vector3(2, 0.2f, 2)));
            addScript(scene, lift, "Lift3D");
            body3D(scene, "Rider", Vector3(3, 1.0f, 3), BodyType::DYNAMIC, box(Vector3(0.5f, 0.5f, 0.5f)));
            const Entity pushed = body3D(scene, "Pushed", Vector3(-4, 0.6f, -2), BodyType::DYNAMIC, box(Vector3(1, 1, 1)));
            addScript(scene, pushed, "Pusher3D");
        }

        Entity body2D(Scene* scene, const std::string& name, const Vector3& position, BodyType type) {
            const Entity e = entity(scene, name);
            scene->getComponent<Transform>(e).position = position;
            Rigidbody2DComponent body;
            body.type = type;
            scene->addComponent<Rigidbody2DComponent>(e, body);
            bodies.push_back(e);
            return e;
        }

        // the 2D level (points, 64 a metre): a ground with a 45-degree ramp and a step, circles
        // and boxes dropped on it, a lift with a box on it and a pushed ball
        void level2D(Scene* scene) {
            const Entity ground = body2D(scene, "Ground", Vector3(0, 0, 0), BodyType::STATIC);
            Rigidbody2D(scene, ground).createChainCollider({Vector2(-640, 400), Vector2(-640, 0), Vector2(-128, 0), Vector2(64, 192), Vector2(256, 192),
                                                           Vector2(256, 128), Vector2(640, 128), Vector2(640, 400)}, false);
            for (int i = 0; i < 10; i++) {
                const Entity e = body2D(scene, "Drop" + std::to_string(i), Vector3(-200.0f + 37.0f * (float)i, 300.0f + 41.0f * (float)i, 0), BodyType::DYNAMIC);
                if (i % 2 == 0) {
                    Rigidbody2D(scene, e).createCircleCollider(Vector2(0, 0), 14.0f + (float)i);
                } else {
                    Rigidbody2D(scene, e).createCenteredBoxCollider(28.0f, 20.0f + (float)i);
                }
            }
            const Entity lift = body2D(scene, "Lift", Vector3(420, 200, 0), BodyType::KINEMATIC);
            Rigidbody2D(scene, lift).createCenteredBoxCollider(128.0f, 16.0f);
            addScript(scene, lift, "Lift2D");
            const Entity rider = body2D(scene, "Rider", Vector3(420, 240, 0), BodyType::DYNAMIC);
            Rigidbody2D(scene, rider).createCenteredBoxCollider(24.0f, 24.0f);
            const Entity ball = body2D(scene, "Ball", Vector3(-500, 40, 0), BodyType::DYNAMIC);
            Rigidbody2D(scene, ball).createCircleCollider(Vector2(0, 0), 20.0f);
            addScript(scene, ball, "Pusher2D");
        }

        // a body's pose and velocity, as floats
        std::vector<float> bodyState(Scene* scene, Entity e) {
            if (scene->findComponent<RigidbodyComponent>(e)) {
                Rigidbody rb(scene, e);
                const Vector3 p = rb.getPosition();
                const Quaternion q = rb.getRotation();
                const Vector3 v = rb.getLinearVelocity();
                const Vector3 w = rb.getAngularVelocity();
                return {p.x, p.y, p.z, q.w, q.x, q.y, q.z, v.x, v.y, v.z, w.x, w.y, w.z};
            }
            if (scene->findComponent<Rigidbody2DComponent>(e)) {
                Rigidbody2D rb(scene, e);
                const Vector2 p = rb.getPosition();
                const Vector2 v = rb.getLinearVelocity();
                return {p.x, p.y, rb.getAngle(), v.x, v.y, rb.getAngularVelocity()};
            }
            return {};
        }

        uint64_t hashBodies(Scene* scene) {
            Fnv fnv;
            for (Entity e : bodies) {
                for (float f : bodyState(scene, e)) fnv.add(f);
            }
            return fnv.value;
        }

        std::vector<std::string> describeBodies(Scene* scene) {
            std::vector<std::string> out;
            for (Entity e : bodies) {
                std::string line = scene->getEntityName(e);
                char number[32];
                for (float f : bodyState(scene, e)) {
                    std::snprintf(number, sizeof(number), " %.9g", f);
                    line += number;
                }
                out.push_back(line);
            }
            return out;
        }

        // `frames` frames of `stepsPerFrame` fixed steps each
        void runFrames(Scene* scene, Trace& trace, int stepsPerFrame, int frames) {
            Engine::setFixedDeltatime(STEP * stepsPerFrame);
            for (int i = 0; i < frames; i++) {
                frame();
                trace.hashes.push_back(hashBodies(scene));
                if (trace.firstFrame.empty()) trace.firstFrame = describeBodies(scene);
                trace.steps.push_back(stepsRun);
            }
        }

        // a fresh scene with the level, run for `steps` fixed steps
        template <typename Level>
        Trace run(Level level, int stepsPerFrame, int steps) {
            Engine::removeAllScenes();
            bodies.clear();
            stepsRun = 0;
            // the clocks start with the run, as a Play's and a game's do: a part of a fixed step an
            // earlier test's frames left would add a step to the first frame
            Engine::restartGameClocks();
            Scene* scene = newScene();
            level(scene);
            LuaBinding::initializeLuaScripts(scene);
            Engine::setScene(scene);
            Trace trace;
            runFrames(scene, trace, stepsPerFrame, steps / stepsPerFrame);
            EXPECT_EQ(stepsRun, (uint64_t)steps) << "a frame delta of " << stepsPerFrame << " steps runs that many";
            return trace;
        }

        // the same level again in the same scene, as the editor's Play stop and start do it: the
        // GameObjects put back where they were, their scripts made again, the worlds restarted
        template <typename Level>
        Trace runAfterRestart(Level level, int steps) {
            Engine::removeAllScenes();
            bodies.clear();
            stepsRun = 0;
            Engine::restartGameClocks();
            Scene* scene = newScene();
            level(scene);
            std::vector<Transform> initial;
            for (Entity e : bodies) initial.push_back(scene->getComponent<Transform>(e));
            LuaBinding::initializeLuaScripts(scene);
            Engine::setScene(scene);
            Trace before;
            runFrames(scene, before, 1, steps / 2);
            LuaBinding::cleanupLuaScripts(scene);
            for (size_t i = 0; i < bodies.size(); i++) {
                Transform& transform = scene->getComponent<Transform>(bodies[i]);
                transform.position = initial[i].position;
                transform.rotation = initial[i].rotation;
                transform.needUpdate = true;
                // the editor's frames between a Play's stop and the next start resolve them
                scene->getSystem<RenderSystem>()->updateTransform(transform, bodies[i]);
                transform.needUpdate = false;
            }
            scene->getSystem<PhysicsSystem>()->restartWorlds();
            LuaBinding::initializeLuaScripts(scene);
            stepsRun = 0;
            Trace trace;
            runFrames(scene, trace, 1, steps);
            return trace;
        }

        // the first body whose state after the first frame differs
        static std::string firstBodyDifference(const Trace& a, const Trace& b) {
            for (size_t i = 0; i < a.firstFrame.size() && i < b.firstFrame.size(); i++) {
                if (a.firstFrame[i] != b.firstFrame[i]) return a.firstFrame[i] + "  vs  " + b.firstFrame[i];
            }
            return "";
        }

        static size_t firstDifference(const Trace& a, const Trace& b) {
            for (size_t i = 0; i < a.hashes.size() && i < b.hashes.size(); i++) {
                if (a.hashes[i] != b.hashes[i]) return i;
            }
            return a.hashes.size() == b.hashes.size() ? (size_t)-1 : std::min(a.hashes.size(), b.hashes.size());
        }

        // after every frame of `coarse`, its hash is the one `fine` had after the same steps
        static int firstStepDifference(const Trace& fine, const Trace& coarse) {
            for (size_t i = 0; i < coarse.hashes.size(); i++) {
                if (fine.atStep(coarse.steps[i]) != coarse.hashes[i]) return (int)coarse.steps[i];
            }
            return -1;
        }

    };

    constexpr int STEPS = 256;

}

TEST_F(SimulationDeterminism, Same3DRunTwiceIsBitIdentical) {
    auto level = [this](Scene* scene) { level3D(scene); };
    const Trace first = run(level, 1, STEPS);
    const Trace second = run(level, 1, STEPS);
    EXPECT_EQ(firstDifference(first, second), (size_t)-1) << "the second run left the first at frame " << firstDifference(first, second);
    EXPECT_NE(first.hashes.front(), first.hashes.back()) << "the scene moved";
}

// What an earlier frame left of a fixed step (another test's, run before in the same process: CI's
// editor-2 shard failed with 257 steps for 256) adds no step: each run starts its clocks
TEST_F(SimulationDeterminism, ALeftoverPartOfAStepAddsNoStep) {
    auto level = [this](Scene* scene) { level3D(scene); };
    const Trace first = run(level, 1, STEPS);
    // an earlier test's longer fixed step: 1.5 of this test's steps left in the accumulator
    Engine::setUpdateTime((float)(STEP * 2.0));
    Engine::setFixedDeltatime(STEP * 1.5);
    frame();
    Engine::setUpdateTime((float)STEP);
    const Trace second = run(level, 1, STEPS);
    EXPECT_EQ(firstDifference(first, second), (size_t)-1) << "the second run left the first at frame " << firstDifference(first, second);
}

TEST_F(SimulationDeterminism, Same2DRunTwiceIsBitIdentical) {
    auto level = [this](Scene* scene) { level2D(scene); };
    const Trace first = run(level, 1, STEPS);
    const Trace second = run(level, 1, STEPS);
    EXPECT_EQ(firstDifference(first, second), (size_t)-1) << "the second run left the first at frame " << firstDifference(first, second);
    EXPECT_NE(first.hashes.front(), first.hashes.back()) << "the scene moved";
}

TEST_F(SimulationDeterminism, Same3DRunWithManyStepsPerFrameIsBitIdentical) {
    auto level = [this](Scene* scene) { level3D(scene); };
    const Trace one = run(level, 1, STEPS);
    for (int steps : {4, 16}) {
        const Trace many = run(level, steps, STEPS);
        const Trace again = run(level, steps, STEPS);
        EXPECT_EQ(firstDifference(many, again), (size_t)-1) << steps << " steps a frame, run twice";
        EXPECT_EQ(firstStepDifference(one, many), -1) << steps << " steps a frame against one: they differ after that many steps";
    }
}

TEST_F(SimulationDeterminism, Same2DRunWithManyStepsPerFrameIsBitIdentical) {
    auto level = [this](Scene* scene) { level2D(scene); };
    const Trace one = run(level, 1, STEPS);
    for (int steps : {4, 16}) {
        const Trace many = run(level, steps, STEPS);
        const Trace again = run(level, steps, STEPS);
        EXPECT_EQ(firstDifference(many, again), (size_t)-1) << steps << " steps a frame, run twice";
        EXPECT_EQ(firstStepDifference(one, many), -1) << steps << " steps a frame against one: they differ after that many steps";
    }
}

TEST_F(SimulationDeterminism, ARestarted3DWorldRunsALevelAsAFreshOne) {
    auto level = [this](Scene* scene) { level3D(scene); };
    const Trace fresh = run(level, 1, STEPS);
    const Trace reused = runAfterRestart(level, STEPS);
    EXPECT_EQ(firstDifference(fresh, reused), (size_t)-1) << "the level in restarted worlds left the fresh run at frame "
                                                          << firstDifference(fresh, reused) << "; after frame 0: "
                                                          << firstBodyDifference(fresh, reused);
}

TEST_F(SimulationDeterminism, ARestarted2DWorldRunsALevelAsAFreshOne) {
    auto level = [this](Scene* scene) { level2D(scene); };
    const Trace fresh = run(level, 1, STEPS);
    const Trace reused = runAfterRestart(level, STEPS);
    EXPECT_EQ(firstDifference(fresh, reused), (size_t)-1) << "the level in restarted worlds left the fresh run at frame "
                                                          << firstDifference(fresh, reused) << "; after frame 0: "
                                                          << firstBodyDifference(fresh, reused);
}

}  // namespace SimulationDeterminismTest_cpp
