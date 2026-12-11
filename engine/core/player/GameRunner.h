// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What every game does at start (docs/specs/S98-editor-tooling-gaps.md D1): apply game.json's
// settings, register its scene stacks and prefabs, built from their cooked files
// (CookedSceneLoader), and load the start scene. The prebuilt player calls it with no hooks; a
// Compile build's generated main.cpp hands over its C++ scripts (scene_scripts.cpp), the only
// code the editor generates for a game.

#include "Export.h"
#include "manager/ObjectManager.h"
#include "player/PlayerConfig.h"

#include <string>
#include <vector>

namespace jasperengine {
    class Scene;
}

namespace jasperengine::player {

    struct ProjectHooks {
        // a scene's scripts once it is built (instances, then init and onEnable) and before it
        // goes; null: its Lua scripts only (LuaBinding::initializeLuaScripts / cleanupLuaScripts)
        void (*initScripts)(Scene* scene) = nullptr;
        void (*cleanupScripts)(Scene* scene) = nullptr;
        // the C++ scripts of GameObjects instantiated, destroyed and moved while the game runs
        ObjectManager::ScriptHook initEntityScripts = nullptr;
        ObjectManager::ScriptHook cleanupEntityScripts = nullptr;
        ObjectManager::ScriptMoveHook moveEntityScripts = nullptr;
        // whether the game has a C++ script class (content bundles R25: a bundle whose scenes use
        // one this game lacks is not mounted); null: none
        bool (*hasScriptClass)(const char* className) = nullptr;
    };

    // game.json under `contentUrl` ("content://", or a folder path ending in '/'); false with a
    // message saying what is wrong. A content-manifest.json beside it gives StrippedAssets its list.
    JASPERENGINE_API bool readGameConfig(const std::string& contentUrl, PlayerConfig& out, std::string& error);

    // The settings, before any scene: what game.json holds besides its scenes and prefabs
    JASPERENGINE_API void applySettings(const PlayerConfig& game);

    // applySettings, then the scene stacks and prefabs from the cooked files game.json names
    // (relative to `contentUrl`), then the start scene (--scene, else game.json's). With content
    // bundles (content://bundles/index.json, docs/specs/content-bundles.md) the bundles are
    // mounted first: the settings of the newest active bundle apply, and the scenes and prefabs
    // of bundle files are registered beside (or in place of) game.json's
    JASPERENGINE_API void runGame(const PlayerConfig& game, const ProjectHooks& hooks = {}, const std::string& contentUrl = "content://");

    // The end of what runGame started (Engine::systemShutdown, while the Lua state still exists):
    // the scenes it made go with their scripts, and what it registered is forgotten. An Android
    // activity relaunched in the same process (a configuration change) runs the game again from
    // nothing, not on the last run's scenes, whose scripts held the closed Lua state's references
    JASPERENGINE_API void endGame();

    // Scene stacks and prefabs that come after runGame (a bundle mounted while the game runs, R19),
    // registered as game.json's are: loading, stacks and cleanup behave the same
    JASPERENGINE_API void registerContent(const std::vector<GameScene>& scenes, const std::vector<GamePrefab>& prefabs);

}
