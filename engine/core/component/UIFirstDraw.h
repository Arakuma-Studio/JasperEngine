// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef UIFIRSTDRAW_H
#define UIFIRSTDRAW_H

#include <cstdint>

namespace jasperengine{

    // When an element of a UI draws first (#1365): it waits for the images its UI showed up with, while the
    // frame's upload budget puts them off, so the UI appears whole (RenderSystem::holdsUI). Runtime only
    struct UIFirstDraw{
        static constexpr uint64_t NONE = UINT64_MAX;
        // RenderSystem's count of draws at the first one it could draw in, or waited for the budget in
        uint64_t serial = NONE;
        // the scene's first draw had it already: the UI a scene starts with appears together
        bool start = false;
        // it was drawn: never held back again
        bool drawn = false;
    };

}

#endif //UIFIRSTDRAW_H
