// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The animation data a build ships in textures larger than many phones and browsers take
// (W-TEXTURE-SIZE). It has no smaller copy to fall back to, as a picture has: such a device draws
// the mesh in its rest pose, or not at all.

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace jasperengine::editor {

    struct AnimationTexturesOverLimit {
        std::vector<std::string> vertexAnimations;   // "vat/crowd.vat (256 x 6000)"
        std::vector<std::string> skins;              // "models/crowd.glb (5000 joints)": a row of the texture each
    };

    // Of the build's assets folder: a Vertex Animation's payload, and a cooked or copied model's skins.
    // `sourceOf`: the project's asset behind a cooked file (its path below the folder), "" for none
    AnimationTexturesOverLimit animationTexturesOverLimit(const std::filesystem::path& shippedAssets, int limit,
                                                          const std::function<std::string(const std::string&)>& sourceOf);

}
