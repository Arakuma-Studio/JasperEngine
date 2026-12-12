// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef VIEWDRAWMODE_H
#define VIEWDRAWMODE_H

#include <cstdint>

// The Draw Modes are drawn in the editor, and in the unit tests' engine that checks them
// (JASPERENGINE_VIEW_DRAW_MODES, engine/CMakeLists.txt): a game has none of their code
#if defined(JASPERENGINE_EDITOR) || defined(JASPERENGINE_VIEW_DRAW_MODES)
    #define JE_VIEW_DRAW_MODES 1
#endif

namespace jasperengine{

    // The Scene view's Draw Mode (spec S54 R11), editor views only: Wireframe draws the meshes'
    // wires alone (the editor's line overlay, SceneRender), Shaded Wireframe both, LOD Level
    // tints each mesh by the level it draws (the two of a fade dithered: striped), Overdraw adds
    // a constant heat per layer, without depth, Vertex Color draws each mesh unlit in its raw
    // vertex colour (V1 R102: ViewVertexColorChannel). S105 R69's baked lighting modes draw the
    // baked receivers by their bake (the other meshes in a flat slate): Baked Shadow Mask their
    // coverage in grey (the selected Mixed light's alone, RenderSystem::setBakedViewLight),
    // Lightmap Texel Density a checker of their texels tinted blue (dense) to red (sparse), Baked
    // Bounce their summed bounce light alone. Light Probes (docs/specs/baked-probes-and-indirect.md R52)
    // shades as Shaded and the editor draws the bake's light probes and Light Probe Groups over it.
    // Render Cost (docs/specs/profiler-attribution.md R21) tints each mesh by what it cost the
    // view's previous frame (RenderCostMetric). Saved by name: append only
    enum class ViewDrawMode : uint8_t{
        SHADED,
        WIREFRAME,
        SHADED_WIREFRAME,
        LOD_LEVEL,
        OVERDRAW,
        VERTEX_COLOR,
        BAKED_SHADOW_MASK,
        LIGHTMAP_TEXEL_DENSITY,
        BAKED_BOUNCE,
        LIGHT_PROBES,
        RENDER_COST
    };

    // What the renderer draws for a Scene view's Draw Mode: the modes that only add editor overlays
    // shade as Shaded
    inline ViewDrawMode renderedDrawMode(ViewDrawMode mode){
        return mode == ViewDrawMode::LIGHT_PROBES ? ViewDrawMode::SHADED : mode;
    }

    // What the Vertex Color Draw Mode shows: the colour, or one channel as grey (A over a
    // checker, so where it is 0 shows). Stored as ints: append only
    enum class ViewVertexColorChannel : uint8_t{
        RGB,
        R,
        G,
        B,
        A
    };

}

#endif //VIEWDRAWMODE_H
