// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The platform lifecycle the engine owns (platform-lifecycle spec D4, D9): the window's
// visibility, a view destroyed that was never loaded, a loading-thread scope opened on the
// main thread before the view exists, and a native game's global Scene destroyed at exit.

#include "Engine.h"
#include "LogCapture.h"
#include "Scene.h"
#include "component/ScriptComponent.h"
#include "log/Logger.h"
#include "object/ui/Image.h"
#include "script/ScriptBase.h"
#include "script/ScriptMessages.h"
#include "script/ScriptRuntime.h"
#include "support/JobsTestUtil.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <vector>

namespace EngineLifecycleTest_cpp {

using namespace jasperengine;

namespace {

    const char* engineLifecycleCallbackTag = "core-tests-engine-lifecycle";

    struct ExitScript : public ScriptBase {
        using ScriptBase::ScriptBase;
    };

    // A native game's globals (engine/project/main.cpp: `Scene scene; Image image(&scene);`). This
    // holder is made by the test binary's static initialisation, which runs before the static engine
    // library's (as a game's main.cpp does), so the exit handlers destroy what it holds after every
    // engine static: the engine's scene list, the script runtime's states. Set only in a death
    // test's child; there it reads what the engine and the runtime know of the scene, deletes the
    // image and then the scene as the game's exit does, and ends the child with the verdict.
    struct GameGlobals {
        Scene* scene = nullptr;
        Image* image = nullptr;
        const void* script = nullptr;
        bool running = false;

        ~GameGlobals(){
            if (!scene)
                return;
            // the runtime still knows its script; the engine still runs the scene, and its scripts
            // are still started, unless the engine shut down (which let go of both)
            const bool known = ScriptRuntime::getState(script) != nullptr && Engine::isSceneRunning(scene) == running &&
                               (Engine::getMainScene() == scene) == running && ScriptRuntime::hasStarted(scene) == running;
            delete image;
            Scene* gone = scene;
            delete scene;
            // and the scene's destructor took it out of both
            const bool forgotten = !Engine::isSceneRunning(gone) && Engine::getMainScene() == nullptr &&
                                   ScriptRuntime::getState(script) == nullptr && !ScriptRuntime::hasStarted(gone);
            std::_Exit(known ? (forgotten ? 0 : 4) : 3);
        }
    };
    GameGlobals gameGlobals;

    // the child's game: its scene set and started, with a C++ script; then the exit handlers
    void runGameAndExit(bool shutdown){
        Scene* scene = new Scene();
        gameGlobals.scene = scene;
        gameGlobals.image = new Image(scene);
        // the script on the image's GameObject
        const Entity entity = gameGlobals.image->getEntity();
        ExitScript* script = new ExitScript(scene, entity);
        ScriptEntry entry;
        entry.type = ScriptType::CPP;
        entry.className = "ExitScript";
        entry.enabled = true;
        entry.instance = script;
        entry.cppScript = ScriptMessages::asScriptBase(script);
        entry.cppMessageMask = ScriptMessages::cppMask<ExitScript>();
        ScriptComponent scripts;
        scripts.scripts.push_back(entry);
        scene->addComponent<ScriptComponent>(entity, scripts);
        gameGlobals.script = script;
        Engine::setScene(scene);
        ScriptRuntime::awakeScene(scene);
        if (!ScriptRuntime::hasStarted(scene) || ScriptRuntime::getState(script) == nullptr)
            std::_Exit(2);
        gameGlobals.running = !shutdown;
        if (shutdown)
            Engine::systemShutdown();
        // (the script object is the game's: it outlives the process)
        std::exit(0);
    }

}

TEST(EngineVisibility, ChangeEventsOnceAndResets){
    Engine::resetApplicationState();
    ASSERT_TRUE(Engine::isVisible());

    std::vector<bool> events;
    Engine::onVisibilityChanged.add(engineLifecycleCallbackTag, [&events](bool visible) { events.push_back(visible); });

    Engine::systemVisibilityChanged(false);
    Engine::systemVisibilityChanged(false);
    EXPECT_FALSE(Engine::isVisible());
    EXPECT_EQ(events, std::vector<bool>({false}));

    Engine::systemVisibilityChanged(true);
    EXPECT_TRUE(Engine::isVisible());
    EXPECT_EQ(events, std::vector<bool>({false, true}));

    Logger::flush();
    const test::LogCapture log = test::LogCapture::sinceTestStart();
    EXPECT_TRUE(log.contains("Window hidden: updating at 60 Hz without drawing"));
    EXPECT_TRUE(log.contains("Window visible: drawing again"));

    // Play start and stop in the editor: visible again, without an event
    Engine::systemVisibilityChanged(false);
    Engine::resetApplicationState();
    EXPECT_TRUE(Engine::isVisible());
    EXPECT_EQ(events.size(), 3u);

    Engine::onVisibilityChanged.remove(engineLifecycleCallbackTag);
}

// A macOS launch that fails before systemViewLoaded quits through applicationWillTerminate, which
// calls systemViewDestroyed: nothing may run then (no onViewDestroyed, no sg_shutdown without
// sg_setup). In a child process: the destroy without the guard tears the render system down.
TEST(EngineLifecycle, ViewDestroyedWithoutViewIsIgnored){
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT({
        if (Engine::isViewLoaded())
            Engine::systemViewDestroyed();
        int calls = 0;
        Engine::onViewDestroyed.add(engineLifecycleCallbackTag, [&calls]() { calls++; });
        Engine::systemViewDestroyed();
        std::exit(calls == 0 && !Engine::isViewLoaded() ? 0 : 1);
    }, ::testing::ExitedWithCode(0), "");
}

// A script's init runs on the main thread before the view loads, and a prebuilt player's script
// may call Engine.startAsyncThread there: the main thread is the one that runs the render queue,
// so the scope must not wait for it (the players hung there on every backend). In a child process:
// the view is not loaded there, and a hang is ended by the watchdog.
TEST(EngineLifecycle, LoadingThreadScopeOnTheMainThreadNeverWaits){
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT({
        bool mainThreadAllAlong = true;
        testsupport::runWithWatchdog(30.0, "loading-thread scopes on the main thread", [&mainThreadAllAlong]() {
            // twice: a second commit before a frame ran the first waits too
            for (int scope = 0; scope < 2; scope++){
                Engine::startAsyncThread();
                mainThreadAllAlong = mainThreadAllAlong && !Engine::isAsyncThread();
                Engine::commitThreadQueue();
                Engine::endAsyncThread();
            }
        });
        std::_Exit(mainThreadAllAlong && !Engine::isViewLoaded() ? 0 : 1);
    }, ::testing::ExitedWithCode(0), "");
}

// A native game keeps its Scene and Image as globals (engine/project/main.cpp): made before the engine
// library's statics, they are destroyed by the exit handlers after them. Their destructors leave the
// engine's scene list and the script runtime then, which must still be there (Windows faulted in
// ScriptRuntime::forgetScene). Both exits: the players' (the engine shuts down, then main returns)
// and std::exit with the scene still running. Exit code 3: the engine or the runtime had lost the
// scene before its destructor ran; 4: the destructor left it there.
TEST(EngineLifecycle, GlobalSceneOutlivesTheEngineStatics){
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(runGameAndExit(true), ::testing::ExitedWithCode(0), "");
    EXPECT_EXIT(runGameAndExit(false), ::testing::ExitedWithCode(0), "");
}

}  // namespace EngineLifecycleTest_cpp
