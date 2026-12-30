// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// SaveGame's test project (docs/specs/savegame.md AC22, AC23): lua/main.lua writes slot1 the first
// time and reads it back on every later start. Checked in a browser (WEB_PROJECT=savegame
// tools/build.sh web, then GATE=savegame tools/build.sh web-gate: the page reloads and reads the
// slot from IndexedDB, pollPausedFile below finds a file written at time scale 0 there, and
// settingsWithoutSaves checks UserSettings;
// GATE=savegame-quota: a 64 KiB site quota fails the larger write with
// "quota") and on an Android emulator (ANDROID_PROJECT=savegame tools/build.sh android, then
// tools/android-emulator-test.sh <apk> --kill-relaunch-after 'savegame: written'
// --expect-file tools/test-projects/savegame/android-expect.txt).

#include "JasperEngine.h"
using namespace jasperengine;

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

Scene scene;

// Logs once that IndexedDB has the file main.lua writes while the game is paused: a store follows
// a write within half a second of real time
static void pollPausedFile(){
#ifdef __EMSCRIPTEN__
    EM_ASM({
        var timer = setInterval(function(){
            if (!FS.analyzePath('/datafs/paused.txt').exists) return;
            IDBFS.getDB('/datafs', function(error, db){
                if (error || !timer) return;
                db.transaction('FILE_DATA').objectStore('FILE_DATA').getKey('/datafs/paused.txt').onsuccess = function(event){
                    if (!event.target.result || !timer) return;
                    clearInterval(timer);
                    timer = 0;
                    console.log('savegame: paused write stored');
                };
            });
        }, 100);
    });
#endif
}

// The settings of a session played without the saves (the player's choice in user_data.js, put on here for
// a moment): the game reads what it sets, and localStorage keeps what it had. Last, as the settings stay a
// copy in memory once that choice is made
static void settingsWithoutSaves(){
#ifdef __EMSCRIPTEN__
    UserSettings::setStringForKey("volume", "stored");
    UserSettings::setStringForKey("name", "stored");
    EM_ASM({
        Module.storedSettings = JSON.stringify(localStorage);
        Module.jasperengineUserData.declined = function(){ return true; };
    });
    UserSettings::setStringForKey("volume", "session");
    UserSettings::removeKey("name");
    const bool works = UserSettings::getStringForKey("volume") == "session" && !UserSettings::hasKey("name");
    UserSettings::removeAllKeys();
    const bool kept = EM_ASM_INT({ return JSON.stringify(localStorage) === Module.storedSettings ? 1 : 0; });
    if (works && kept && !UserSettings::hasKey("volume")) Log::print("savegame: settings of a session without saves are not stored");
    else Log::print("savegame: settings of a session without saves: read back %d, stored ones kept %d", works, kept);
#endif
}

JASPERENGINE_INIT void init(){
    Engine::setCanvasSize(1000, 480);
    Engine::setScene(&scene);
    pollPausedFile();
    settingsWithoutSaves();
}
