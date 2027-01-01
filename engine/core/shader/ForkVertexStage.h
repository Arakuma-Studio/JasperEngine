// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef FORKVERTEXSTAGE_H
#define FORKVERTEXSTAGE_H

#include <string>

namespace jasperengine{

    // Whether a mesh fork's vertices are where the engine puts them: its .vert and every include it
    // copied are versions of the engine's own files (EngineVertexSources.gen.inc), whatever its .frag
    // does. A mesh drawn with it may then use the levels, the batches and the fades the built-in
    // shader does. Anything else is "no": a level of a mesh whose shader moves the vertices draws wrong
    struct ForkVertexStage{
        bool engine = false;      // detail levels (RenderSystem::updateMeshLods)
        bool instancing = false;  // and GPU Instancing: it reads the object's values through includes/object_params.glsl
        bool lodFade = false;     // and the cross-fade: both of its stages have includes/lod_fade.glsl's part
        std::string reason;       // why not `engine`, for the Inspector ("" when it is, and in a game)
    };

}

#endif //FORKVERTEXSTAGE_H
