// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef VFX_VFXTITLESOURCE_H
#define VFX_VFXTITLESOURCE_H

// Contract (docs/specs/VFX-visual-effects.md R16, R38, Risk 5)
// - Purpose: the seam a Lettering layer reads a title through: "the texture and UV rectangle of
//   title X at animation `name` and time T". A Visual Effect draws that on a quad it owns; no
//   GameObject and no Title Art Renderer is made.
// - What it shows: the title's Baked output (its bake sidecar and main PNG) and, when the
//   animation has a Baked flipbook (`<title>.anim.json`), the flipbook page and frame at T, with
//   the animation's title pose (scale, stretch, rotation, opacity) for the quad to apply. A
//   Realtime title is not rendered here: without a bake it shows nothing and create() says so.
// - R38: Lettering needs the `titleart` player module. Without it (JASPERENGINE_TITLE_ART 0)
//   isBuilt() is false and create() returns null with the reason; the layer is skipped.
// - Thread-safety: main thread (textures load through the engine's pools).

#include "Export.h"
#include "math/Vector2.h"
#include "math/Vector4.h"

#include <memory>
#include <string>

namespace jasperengine {
    class Texture;
}

namespace jasperengine { namespace vfx {

    // what a Lettering quad shows at one time
    struct JASPERENGINE_API VfxTitleFrame {
        // the bake or the flipbook page; null while nothing is on the GPU yet (draw nothing)
        Texture* texture = nullptr;
        // its part: xy offset, zw size, v down from the image's top row (vfx_card's uvRect)
        Vector4 uvRect = Vector4(0.0f, 0.0f, 1.0f, 1.0f);
        // the frame's width / height (the quad's x scale for a height of 1)
        float aspect = 1.0f;
        // the animation's title pose: scale x stretch, a turn in degrees clockwise, opacity
        Vector2 scale = Vector2(1.0f, 1.0f);
        float rotation = 0.0f;
        float opacity = 1.0f;
    };

    class JASPERENGINE_API VfxTitleSource {
    public:
        // false in a player built without the titleart module (R38)
        static bool isBuilt();
        // the source of a `.titleart` path, or null with `error` (no module, no bake)
        static std::unique_ptr<VfxTitleSource> create(const std::string& titlePath, std::string* error = nullptr);

        ~VfxTitleSource();
        VfxTitleSource(const VfxTitleSource&) = delete;
        VfxTitleSource& operator=(const VfxTitleSource&) = delete;

        // The frame of animation `animation` ("" the title's default; a name it does not have
        // shows the still) at `time` seconds. False when there is nothing to draw yet.
        bool frameAt(const std::string& animation, double time, VfxTitleFrame& out);

    private:
        VfxTitleSource();
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

}}

#endif // VFX_VFXTITLESOURCE_H
