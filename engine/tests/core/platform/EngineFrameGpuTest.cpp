// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The frame after the app comes back (S95 REQ-17): its measured delta holds the time spent in the
// background, which no game clock may jump by. It is clamped to the fixed step, as after a hold.
// And a loading thread's commits after the view came back: each batch still runs.

#include "Engine.h"
#include "EngineTime.h"
#include "GpuEnvironment.h"
#include "Scene.h"
#include "manager/SceneManager.h"
#include "render/SystemRender.h"

#include "sokol_time.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace jasperengine {

    struct EngineTestAccess {
        // the last frame started `seconds` earlier (not before the clock's start: 1 tick at least)
        static void rewindFrameClock(double seconds){
            const uint64_t ticks = (uint64_t)(seconds / stm_sec(1));
            Engine::lastTime = Engine::lastTime > ticks ? Engine::lastTime - ticks : 1;
        }
    };

}

namespace EngineFrameGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    const char* callbackTag = "core-tests-engine-frame";

}

TEST(EngineFrameGpu, ResumeClampsDelta){
    JASPER_REQUIRE_GPU();
    const float updateTime = Engine::getUpdateTime();
    GpuEnvironment::drawFrames(2);

    Engine::systemPause();
    GpuEnvironment::drawFrames(1);
    // five seconds in the background, then the first frame back
    EngineTestAccess::rewindFrameClock(5.0);
    Engine::systemResume();

    double delta = -1.0;
    Engine::onUpdate.add(callbackTag, std::function<void()>([&delta](){
        if (delta < 0.0) delta = Engine::getDeltatime();
    }));
    GpuEnvironment::drawFrames(1);
    Engine::onUpdate.remove(callbackTag);
    // the pause took the focus: back, as a platform gives it on return (an unfocused Engine dropped the
    // next test's focus_lost: InputRecorderTest.SendInputParityEventsGiveTheSameSystemCalls)
    Engine::systemFocusChanged(true);
    Engine::systemFocus(true);

    ASSERT_GE(delta, 0.0);
    EXPECT_LE(delta, updateTime + 1e-9);
}

TEST(EngineFrameGpu, ViewRestoreClampsDelta){
    JASPER_REQUIRE_GPU();
    const float updateTime = Engine::getUpdateTime();
    GpuEnvironment::drawFrames(2);

    // an Android return after the context went (LOW_MEMORY without a window): the frame that
    // brings the view back measured the whole absence
    Engine::systemViewDestroyed();
    EngineTestAccess::rewindFrameClock(5.0);
    Engine::systemViewLoaded();
    Engine::systemViewChanged();

    double delta = -1.0;
    Engine::onUpdate.add(callbackTag, std::function<void()>([&delta](){
        if (delta < 0.0) delta = Engine::getDeltatime();
    }));
    GpuEnvironment::drawFrames(1);
    Engine::onUpdate.remove(callbackTag);

    ASSERT_GE(delta, 0.0);
    EXPECT_LE(delta, updateTime + 1e-9);
}

// #574: a scene load that blocks the main thread (a big level built, a phone making its shaders)
// is not game time either. The load runs inside a frame (SceneManager::applyPendingLoad), so the
// frame after it measured the load: without the clamp a 0.3 s load gave it Time.maximumDeltaTime
// (0.25 s) with 15 catch-up fixed steps, and everything driven by deltaTime jumped by it.
TEST(EngineFrameGpu, SceneLoadClampsDelta){
    JASPER_REQUIRE_GPU();
    const float updateTime = Engine::getUpdateTime();
    std::vector<std::unique_ptr<Scene>> made;
    auto factory = [&made](uint32_t id, double loadSeconds){
        return [&made, id, loadSeconds](){
            made.push_back(std::make_unique<Scene>());
            SceneManager::setScenePtr(id, made.back().get());
            Engine::setScene(made.back().get());
            // the load holds the main thread that long
            if (loadSeconds > 0.0) std::this_thread::sleep_for(std::chrono::duration<double>(loadSeconds));
        };
    };
    SceneManager::registerScene(57401, "SmoothStartFirst", factory(57401, 0.0));
    SceneManager::registerScene(57402, "SmoothStartSlow", factory(57402, 0.3));
    ASSERT_TRUE(SceneManager::loadScene(57401));
    GpuEnvironment::drawFrames(2);

    std::vector<double> deltas;
    std::vector<double> unscaled;
    std::vector<int> steps;
    int stepsThisFrame = 0;
    Engine::onFixedUpdate.add(callbackTag, std::function<void()>([&stepsThisFrame](){ stepsThisFrame++; }));
    Engine::onUpdate.add(callbackTag, std::function<void()>([&](){
        deltas.push_back(Engine::getDeltatime());
        unscaled.push_back(Time::getUnscaledDeltaTime());
        steps.push_back(stepsThisFrame);
        stepsThisFrame = 0;
    }));
    // a load asked for by a running game applies at the next frame's start
    ASSERT_TRUE(SceneManager::loadScene(57402));
    GpuEnvironment::drawFrames(3);
    Engine::onUpdate.remove(callbackTag);
    Engine::onFixedUpdate.remove(callbackTag);
    Engine::removeAllScenes();
    SceneManager::clearAll();

    ASSERT_EQ(deltas.size(), 3u);
    // frame 0 loaded the scene; frame 1 measured the load
    EXPECT_LE(deltas[1], updateTime + 1e-9) << "the frame after the load got its duration: " << deltas[1] << " s";
    EXPECT_LE(unscaled[1], updateTime + 1e-9) << unscaled[1];
    EXPECT_LE(steps[1], 1) << "catch-up fixed steps after the load";
    EXPECT_LE(deltas[2], 0.25) << "the frames after it are measured again";
}

// A loading thread commits twice in a row after the view came back: the second commit waits for
// the frame that runs the first batch, as before the view went. A permit the restore added let it
// commit at once, and the commit dropped the batch no frame had run yet (a preview's shaders, never
// made: TextureDataPoolThreadsGpu waited forever for a model whose variants a batch had lost).
TEST(EngineFrameGpu, AfterAViewRestoreEveryCommittedBatchRuns){
    JASPER_REQUIRE_GPU();
    GpuEnvironment::drawFrames(2);
    Engine::systemViewDestroyed();
    Engine::systemViewLoaded();
    Engine::systemViewChanged();
    GpuEnvironment::drawFrames(2);

    std::atomic<int> ran{0};
    std::atomic<bool> secondCommit{false};
    std::atomic<bool> done{false};
    std::thread loader([&](){
        for (int batch = 0; batch < 2; batch++){
            Engine::AsyncThreadScope scope;
            SystemRender::addQueueCommand([](void* counter){ static_cast<std::atomic<int>*>(counter)->fetch_add(1); }, &ran);
            secondCommit.store(batch == 1);
        }
        done.store(true);
    });
    // no frame until the second commit had its chance to overtake the first batch
    while (!secondCommit.load())
        std::this_thread::yield();
    const auto overtake = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (!done.load() && std::chrono::steady_clock::now() < overtake)
        std::this_thread::yield();
    for (int frame = 0; frame < 600 && !done.load(); frame++)
        GpuEnvironment::drawFrames(1);
    loader.join();
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(ran.load(), 2) << "a committed batch never ran";
}

}  // namespace EngineFrameGpuTest_cpp
