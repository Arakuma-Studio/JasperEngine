// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Textures whose Wrap U or Wrap V is Clamp to Border in a build for devices without it: OpenGL ES 3
// and WebGL2 have no border colour, Metal has one from the A14 on. sokol draws Clamp to Edge there,
// so the last row of texels is dragged out instead of ending in the border's black.

#pragma once

#include <string>
#include <vector>

namespace jasperengine::editor {
    struct ModuleScan;
}

namespace jasperengine::editor::cook {

    // a platform (buildPlatformName's names) whose players, or some of them, draw Clamp to Edge instead
    bool lacksClampToBorder(const std::string& platform);

    // one line for each scene or prefab of the build with such a texture, naming up to three GameObjects
    std::vector<std::string> clampToBorderUses(const ModuleScan& scan);

}
