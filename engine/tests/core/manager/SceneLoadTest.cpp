// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// A scene load's bookkeeping (#1137): SceneManager waits for the objects of the stack it loads
// while anything makes progress, then shows the scenes and says what is still loading. A phone's
// cold start makes shaders and pipelines for seconds before an object finishes: that is progress,
// a stuck builder is not. A scene left while it loads is not reported, and the decodes it started
// serve the scene loaded next. The frames are stepped as the engine runs them (applyPendingLoad,
// updateLoading); the loading timeout is real time, so the waits are for a state, under a deadline.

#include "Engine.h"
#include "Scene.h"
#include "System.h"
#include "component/PointsComponent.h"
#include "jobs/JobSystem.h"
#include "manager/SceneManager.h"
#include "pool/ShaderPool.h"
#include "pool/TextureDataPool.h"
#include "subsystem/AudioSystem.h"
#include "subsystem/RenderSystem.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"

#include "LogCapture.h"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace SceneLoadTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    using Clock = std::chrono::steady_clock;

    // objects that load when the test says so: Points, which no frame of these tests loads
    void addPoints(Scene& scene, const std::string& name){
        const Entity entity = scene.createEntity();
        scene.setEntityName(entity, name);
        scene.addComponent<PointsComponent>(entity, PointsComponent());
    }

    void setAllLoaded(Scene& scene){
        auto points = scene.getComponentArray<PointsComponent>();
        for (int i = 0; i < points->size(); i++)
            points->getComponentFromIndex(i).loaded = true;
    }

    // what SceneManager counts of a scene: its renderers' loads and its Audio Sources
    size_t loadTotal(Scene& scene){
        size_t loaded = 0;
        size_t total = 0;
        size_t audioTotal = 0;
        scene.getSystem<RenderSystem>()->getLoadCount(loaded, total);
        scene.getSystem<AudioSystem>()->getLoadCount(loaded, audioTotal);
        return total + audioTotal;
    }

    std::vector<std::string> stillLoadingLines(const LogCapture& log){
        std::vector<std::string> lines;
        for (const TestSystem::LogEntry& entry : log.entries(D_LOG_WARN, "objects still loading"))
            lines.push_back(entry.message);
        return lines;
    }

    // a frame of the engine for the load: the deferred loadScene, then the load's bookkeeping
    void loadFrame(){
        SceneManager::applyPendingLoad();
        SceneManager::updateLoading();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    // frames until the load ends (false at the deadline); `each` runs before every frame
    bool framesUntilLoaded(double seconds, const std::function<void()>& each = {}){
        const Clock::time_point deadline = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
        while (SceneManager::isLoading() && Clock::now() < deadline){
            if (each)
                each();
            loadFrame();
        }
        return !SceneManager::isLoading();
    }

    class SceneLoad : public ::testing::Test {
    protected:
        Scene placeholder;
        Scene left;
        Scene next;

        void SetUp() override{
            SceneManager::clearAll();
            // a scene runs: a loadScene applies at the next frame, as in a game
            Engine::setScene(&placeholder);
            SceneManager::registerScene(57801, "SceneLoadLeft", [this](){
                SceneManager::setScenePtr(57801, &left);
                Engine::setScene(&left);
            }, {57801});
            SceneManager::registerScene(57802, "SceneLoadNext", [this](){
                SceneManager::setScenePtr(57802, &next);
                Engine::setScene(&next);
            }, {57802});
        }

        void TearDown() override{
            ShaderPool::setShaderBuilder(nullptr);
            Engine::removeAllScenes();
            SceneManager::clearAll();
        }
    };

    // a texture made by a job that waits until the test lets it go
    struct HeldTexture {
        std::mutex mutex;
        std::condition_variable released;
        bool open = false;
        int made = 0;

        void registerAs(const std::string& id){
            TextureDataPool::setGenerator(id, [this]() -> TextureData {
                std::unique_lock<std::mutex> lock(mutex);
                released.wait(lock, [this](){ return open; });
                made++;
                unsigned char* pixels = static_cast<unsigned char*>(std::malloc(4));
                if (!pixels)
                    return TextureData();
                pixels[0] = pixels[1] = pixels[2] = pixels[3] = 255;
                // not owned: the pool's copy owns the pixels
                return TextureData(1, 1, 4, ColorFormat::RGBA, 4, pixels);
            });
        }

        void release(){
            {
                std::lock_guard<std::mutex> lock(mutex);
                open = true;
            }
            released.notify_all();
        }

        int madeCount(){
            std::lock_guard<std::mutex> lock(mutex);
            return made;
        }
    };

    ResourceLoadState loadUntilSettled(Texture& texture){
        const Clock::time_point deadline = Clock::now() + std::chrono::seconds(30);
        ResourceLoadState state = texture.load().state;
        while (state == ResourceLoadState::Loading && Clock::now() < deadline){
            jobs::drainMainQueue();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            state = texture.load().state;
        }
        return state;
    }

    // the app paused and back, as a platform does it (onPause; onResume with the focus)
    struct AppPause {
        bool paused = false;
        void pause(){
            Engine::systemPause();
            paused = true;
        }
        void resume(){
            Engine::systemResume();
            Engine::systemFocusChanged(true);
            Engine::systemFocus(true);
            paused = false;
        }
        ~AppPause(){
            if (paused)
                resume();
        }
    };

    // frames for `seconds` of real time, or until the load ends
    void framesFor(double seconds){
        framesUntilLoaded(seconds);
    }

}

// #1137: shaders and pipelines being made (a cold start on a phone) keep the load waiting although
// no object finishes; once that work stops moving, the load gives up after the Loading Timeout,
// and says the objects are still loading (not lost), which ones, and what to raise
TEST_F(SceneLoad, ShaderWorkKeepsTheLoadWaitingUntilItStopsMoving){
    addPoints(left, "Rock");
    addPoints(left, "Tree");
    SceneManager::setLoadingTimeout(0.1f);
    size_t building = 100000;
    ShaderPool::setShaderBuilder([](ShaderKey){ return ShaderBuildResult(); }, [&building](){ return building; });

    LogCapture log;
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadLeft"));
    // ten times the timeout, a variant made before every frame
    EXPECT_FALSE(framesUntilLoaded(1.0, [&building](){ building--; })) << "declared loaded while its shaders were being made";
    EXPECT_TRUE(stillLoadingLines(log).empty());

    // the builder stuck: nothing moves, so the load gives up after the timeout all the same
    ASSERT_TRUE(framesUntilLoaded(10.0)) << "a builder that never finishes held the load";
    const std::vector<std::string> lines = stillLoadingLines(log);
    ASSERT_EQ(lines.size(), 1u);
    // (a scene counts loads of its own besides its objects': all of them loaded here)
    EXPECT_EQ(lines[0], "SceneManager: 'SceneLoadLeft' shown with 2 of " + std::to_string(loadTotal(left)) +
                        " objects still loading (no progress for 0.1 s); they finish in the background (raise Project Settings > "
                        "Player > Loading Timeout to wait longer): Rock (points), Tree (points)");
    EXPECT_TRUE(SceneManager::isLoadComplete());
}

// #1137 (the reporter's capture): a permission dialog over an Android app pauses it (onPause) while
// it still draws; a paused app does not update its scenes, where their objects load, so its load
// waits for the resume instead of being declared done 5 s into the dialog. Back after a pause with
// no frame at all (backgrounded), the timeout counts from the resume, not from before the pause. Then
// its objects finish and it completes without a line
TEST_F(SceneLoad, ALoadWaitsWhileTheAppIsPaused){
    addPoints(left, "Rock");
    SceneManager::setLoadingTimeout(0.3f);
    AppPause app;

    LogCapture log;
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadLeft"));
    loadFrame();
    ASSERT_TRUE(SceneManager::isLoading());

    // paused, drawing: five times the timeout
    app.pause();
    EXPECT_FALSE(framesUntilLoaded(1.5)) << "declared loaded while the app was paused";
    app.resume();
    // paused without a frame for twice the timeout, then the first frame back
    app.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    app.resume();
    loadFrame();
    EXPECT_TRUE(SceneManager::isLoading()) << "the first frame back timed the pause";
    EXPECT_TRUE(stillLoadingLines(log).empty()) << stillLoadingLines(log).front();

    setAllLoaded(left);
    ASSERT_TRUE(framesUntilLoaded(10.0));
    EXPECT_TRUE(stillLoadingLines(log).empty());
}

// #1137: dialogs coming and going (each resume shorter than the timeout) do not end the load early,
// and an app back for good whose load really stalls gives up a timeout after its last resume
TEST_F(SceneLoad, AStalledLoadOfAnAppPausedOnAndOffGivesUpATimeoutAfterTheResume){
    addPoints(left, "Rock");
    SceneManager::setLoadingTimeout(0.3f);
    AppPause app;

    LogCapture log;
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadLeft"));
    loadFrame();
    for (int i = 0; i < 10; i++){
        app.pause();
        framesFor(0.1);
        app.resume();
        framesFor(0.1);
    }
    EXPECT_TRUE(SceneManager::isLoading()) << "a resume shorter than the timeout ended the load";
    EXPECT_TRUE(stillLoadingLines(log).empty()) << stillLoadingLines(log).front();

    const Clock::time_point lastResume = Clock::now() - std::chrono::milliseconds(100);
    ASSERT_TRUE(framesUntilLoaded(10.0)) << "a stalled load held by its pauses for good";
    const double after = std::chrono::duration<double>(Clock::now() - lastResume).count();
    EXPECT_GE(after, 0.3) << "gave up before a timeout had passed since the resume";
    EXPECT_EQ(stillLoadingLines(log).size(), 1u);
}

// A held simulation (a tool's hold: MCP auto_pause, a player's replay case waiting for its scene)
// keeps the timer: what waits on the load's end under the hold still gets it
TEST_F(SceneLoad, AHeldSimulationKeepsTheTimeout){
    addPoints(left, "Rock");
    SceneManager::setLoadingTimeout(0.1f);
    struct Release {
        ~Release(){ Engine::setSimulationHeld(false); }
    } release;

    LogCapture log;
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadLeft"));
    Engine::setSimulationHeld(true);
    EXPECT_TRUE(framesUntilLoaded(10.0));
    EXPECT_EQ(stillLoadingLines(log).size(), 1u);
}

// #1137: a scene the game leaves while it loads is not reported (the count is the current stack's),
// the scene loaded instead ends its own load, and the left one loads completely when loaded again
TEST_F(SceneLoad, ASceneLeftWhileLoadingIsNotReported){
    addPoints(left, "Rock");
    addPoints(next, "Coin");
    SceneManager::setLoadingTimeout(600.0f);

    LogCapture log;
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadLeft"));
    loadFrame();
    ASSERT_EQ(SceneManager::getCurrentSceneId(), 57801u);
    ASSERT_TRUE(SceneManager::isLoading());

    // left before its objects loaded, for a scene whose objects are ready; from here a load that
    // does not move gives up at once, so a left scene still counted would be reported in this frame
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadNext"));
    setAllLoaded(next);
    SceneManager::setLoadingTimeout(0.0f);
    loadFrame();
    ASSERT_EQ(SceneManager::getCurrentSceneId(), 57802u);
    EXPECT_TRUE(SceneManager::isLoadComplete());
    EXPECT_TRUE(stillLoadingLines(log).empty()) << stillLoadingLines(log).front();

    // loaded again: its objects finish, and it is complete without a line
    SceneManager::setLoadingTimeout(600.0f);
    ASSERT_TRUE(SceneManager::loadScene("SceneLoadLeft"));
    loadFrame();
    ASSERT_EQ(SceneManager::getCurrentSceneId(), 57801u);
    EXPECT_TRUE(SceneManager::isLoading());
    setAllLoaded(left);
    ASSERT_TRUE(framesUntilLoaded(10.0));
    EXPECT_TRUE(stillLoadingLines(log).empty());
}

// #1137: a texture both scenes use, whose decode the left scene started: the scene's Texture goes
// with it, the decode does not, and the next scene's Texture of that image takes it (made once)
TEST(SceneLoadTextures, ADecodeTheLeftSceneStartedServesTheNextScene){
    const std::string id = "scene-load-1137-shared";
    HeldTexture held;
    held.registerAs(id);

    Texture leftTexture;
    leftTexture.setId(id);
    ASSERT_EQ(leftTexture.load().state, ResourceLoadState::Loading);
    // its scene goes, as the factory of the next one deletes it
    leftTexture.destroy();
    EXPECT_TRUE(TextureDataPool::isLoading(id)) << "the decode goes on";

    Texture nextTexture;
    nextTexture.setId(id);
    EXPECT_EQ(nextTexture.load().state, ResourceLoadState::Loading);
    held.release();
    EXPECT_EQ(loadUntilSettled(nextTexture), ResourceLoadState::Finished);
    EXPECT_EQ(held.madeCount(), 1) << "the left scene's decode, not a second one";

    nextTexture.destroy();
    TextureDataPool::remove(id);
}

// #1137 (what a switch leaves behind): a decode the left scene started and nobody asks for again
// runs to its end and is kept, not adopted; the scene loaded again later takes it without a decode
TEST(SceneLoadTextures, ADecodeNobodyWaitsForIsKeptUntilAskedAgain){
    const std::string id = "scene-load-1137-parked";
    HeldTexture held;
    held.registerAs(id);

    {
        Texture leftTexture;
        leftTexture.setId(id);
        ASSERT_EQ(leftTexture.load().state, ResourceLoadState::Loading);
        leftTexture.destroy();
    }
    held.release();
    const Clock::time_point deadline = Clock::now() + std::chrono::seconds(30);
    while (TextureDataPool::isLoading(id) && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    ASSERT_FALSE(TextureDataPool::isLoading(id));
    EXPECT_EQ(held.madeCount(), 1) << "decoded although its scene had gone";
    EXPECT_EQ(TextureDataPool::get(id), nullptr) << "kept aside, not in the pool";

    Texture again;
    again.setId(id);
    EXPECT_EQ(again.load().state, ResourceLoadState::Finished) << "the kept decode, at once";
    EXPECT_EQ(held.madeCount(), 1);

    again.destroy();
    TextureDataPool::remove(id);
}

}  // namespace SceneLoadTest_cpp
