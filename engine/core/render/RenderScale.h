// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef RENDERSCALE_H
#define RENDERSCALE_H

namespace jasperengine {

    // The lowest render scale anything may ask for: the scene's, dynamic resolution's, a device tier's, a
    // thermal step's. At a tenth of a 360 pixel high output every half, quarter and eighth size effect
    // target still has a few texels
    constexpr float MIN_RENDER_SCALE = 0.1f;

}

#endif // RENDERSCALE_H
