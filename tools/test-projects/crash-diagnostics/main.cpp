// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S28's test project (docs/crash-diagnostics.md): a development build that logs a few lines and
// then crashes when asked to, so a platform's crash path can be checked end to end. The web
// build crashes with ?jasperengine_debug_crash=<mode> (GATE=crash-diagnostics tools/build.sh
// web-gate after WEB_PROJECT=crash-diagnostics tools/build.sh web); desktop builds with
// JASPERENGINE_DEBUG_CRASH=<mode>@<frame>. lua/main.lua uses the Lua Crash API.

#include "JasperEngine.h"
#include "diag/CrashHandler.h"

#if defined(__ANDROID__)
#include "thread/ThreadUtil.h"
#include <sys/system_properties.h>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>
#endif

using namespace jasperengine;

Scene scene;

JASPERENGINE_INIT void init(){
    Engine::setCanvasSize(1000, 480);
    Engine::setScene(&scene);

    Log::print("[gate] crash diagnostics: cpp init");
#if defined(__ANDROID__)
    // Android cannot inherit a shell environment: the property debug.jasperengine.scene picks what
    // frame 10 does (tools/android-emulator-test.sh). "anr": the game's thread stalls, so that a return
    // to the game makes the system report an ANR (--expect-anr); "run": nothing; "throw": an exception
    // that nothing catches, on a thread of the game's own; else the same fault as
    // JASPERENGINE_DEBUG_CRASH=segv@10, retaining debuggerd's original handler.
    char property[PROP_VALUE_MAX] = "";
    __system_property_get("debug.jasperengine.scene", property);
    static std::string mode;
    mode = property;
    Engine::onUpdate.add("crashDiagnostics", [] {
        static unsigned frame = 0;
        if (++frame != 10) return;
        if (mode == "run") {
            Log::print("[gate] crash diagnostics: running");
        } else if (mode == "anr") {
            Log::print("[gate] crash diagnostics: the game thread stalls now");
            std::this_thread::sleep_for(std::chrono::seconds(40));
        } else if (mode == "throw") {
            thread::spawnNamed("Save worker", [] { throw std::runtime_error("disk full"); }).join();
        } else {
            Log::print("last Android log line before deliberate crash");
            diag::crash::debugCrash("segv");
        }
    });
#endif
}
