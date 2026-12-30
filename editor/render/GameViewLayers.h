// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What the Game view shows of a scene, as the layers of a secondary view (Engine::drawView): the scene through its
// game camera and the child scenes the game starts with, framed like the game frames the project canvas. The Game
// view's edit-mode preview and the shader coverage (shadercost/ShaderCoverage.h) draw it.

#include "Engine.h"

#include <vector>

namespace jasperengine::editor {

    class Project;
    struct SceneProject;

    // Main thread, after the scenes were updated (a UI scene covers the size it was laid out at). Empty without a game
    // camera or a size. atmosphereQuality: Engine::ViewLayer's.
    std::vector<Engine::ViewLayer> gameViewLayers(Project& project, SceneProject& sceneProject, int width, int height, int atmosphereQuality = -1);

    // The child scenes gameViewLayers takes: those that start active and have a game camera
    std::vector<SceneProject*> gameViewChildScenes(Project& project, const SceneProject& sceneProject);

}
