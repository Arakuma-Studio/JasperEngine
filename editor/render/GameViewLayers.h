// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What the Game view draws of a scene that is not playing: the scene and the child scenes the game starts with, through
// their game cameras, framed in `width` x `height` as the game frames the project's canvas. The Game view, and the
// comparison of two shaders in a scene (docs/specs/S108-shader-cost.md R30), draw it.

#include "Engine.h"

#include <vector>

namespace jasperengine::editor {

    class Project;
    struct SceneProject;

    // Empty for a scene without a game camera. Main thread, in a frame.
    std::vector<Engine::ViewLayer> gameViewLayers(Project& project, SceneProject& sceneProject, int width, int height);

}
