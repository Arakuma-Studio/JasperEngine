// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef DrawCoverage_h
#define DrawCoverage_h

// How many pixels each shader shades in one frame (docs/specs/S108-shader-cost.md R37, R38), for the
// editor. After request(), what is drawn until the next commit is recorded; just before that commit it
// is drawn again into a target of this class's own, each draw with its own geometry, blocks, textures,
// scissor, stencil and depth test, and the variant of its shader that writes 1 (ShaderVariantCompiler::
// compileCounting) in place of its colour:
//   - opaque draws write their shader's number: what is left at the end is what is seen of each;
//   - blended draws add 1 in a channel of their shader, over the opaque draws' depth: overlaps add up;
//   - a full-screen pass counts the part of its target it covers, without a draw.
// Depth, G-buffer and shadow passes belong to no shader of the list and are left out. What cannot be
// counted is named with its reason, never given as zero. No occlusion query, no storage buffer: a float
// target and a read-back, on every backend of the editor. Nothing is recorded, and no hook installed,
// without a request; a build without the Draw Modes (render/ViewDrawMode.h) has none of the code.
// Main thread, outside a frame's passes.

#include "Export.h"
#include "ecs/Entity.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace jasperengine{

    // the shaders by their backend handle (SystemRender::getShaderHandleId, ShaderPool::findKeyOfHandle)
    struct DrawCoverageRequest {
        // the counting variant of each shader, created and ready
        std::unordered_map<uint32_t, uint32_t> counting;
        // counted by an earlier request: drawn for what they hide, not counted again
        std::unordered_set<uint32_t> done;
        // no counting variant can be made: why. They hide what is behind them and stay unknown
        std::unordered_map<uint32_t, std::string> refused;
    };

    struct DrawCoverageShader {
        enum class State : uint8_t {
            Counted,
            NeedsVariant,   // not in the request: ask again with its counting variant
            NoRoom,         // the frame's uniform buffer was full: ask again with `done`
            Unknown         // reason says why
        };
        uint32_t shader = 0;
        State state = State::Unknown;
        std::string reason;
        double fragments = 0.0;         // when Counted
        bool fullScreen = false;
        uint32_t draws = 0;
        std::string pass;               // the label of the first pass that draws with it
        Entity entity = NULL_ENTITY;    // of its first draw (render/DrawSource.h) and its scene
        const void* scene = nullptr;
    };

    struct JASPERENGINE_API DrawCoverageResult {
        std::string error;              // nothing was counted
        int width = 0;                  // of the frame's last pass: its image
        int height = 0;
        std::vector<DrawCoverageShader> shaders;   // in the order they first draw

        bool needsVariants() const;
        bool needsRoom() const;
    };

    class JASPERENGINE_API DrawCoverage{
    public:
        // records what is drawn from now to the next commit, and counts it there
        static void request(const DrawCoverageRequest& request);
        static bool isRecording();
        // of the last request, once its frame was committed
        static DrawCoverageResult takeResult();
        // forgets a request whose frame never came
        static void cancel();

        // SokolSystem::commit, before the frame is submitted (its stream buffers still hold its data)
        static void beforeCommit();
    };

}

#endif /* DrawCoverage_h */
