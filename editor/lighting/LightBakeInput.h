// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef LIGHTBAKEINPUT_H
#define LIGHTBAKEINPUT_H

// What the light baker reads (docs/specs/S105-baked-dynamic-lighting.md R18): a plain, immutable
// snapshot the main thread fills from the scene before the bake runs on the Background lane. It
// holds no ECS, GPU or editor type, so LightBaker::bake is a pure function of it and a unit test
// can build one by hand. Everything is in world space unless a field says otherwise; entity
// numbers are the ones the scene file stores (R85).

#include "ecs/Entity.h"
#include "lighting/BakedLightingData.h"
#include "lighting/LightingTypes.h"
#include "math/Vector2.h"
#include "math/Vector3.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace jasperengine::editor {

    // One Mixed point or spot light: its bake inputs (R11)
    struct LightBakeLight {
        Entity entity = 0;
        Vector3 position;
        float range = 0.0f;             // the light's range, > 0 (a light with range 0 is refused)
        bool softShadows = false;       // with it, coverage aims at a disc of sourceRadius (R21)
        float sourceRadius = 0.0f;      // shadowSourceRadius, metres
        bool bakeBounce = false;        // R45
        bool spot = false;
        Vector3 direction = Vector3(0.0f, 0.0f, -1.0f);  // a spot light's forward, unit
        float outerConeCos = -1.0f;     // a spot light's outer cone (cos of the half angle)
    };

    // How a submesh's material treats alpha (the filler maps MaterialAlphaMode: AUTO resolved, then
    // ALPHA_OPAQUE to SOLID). (Not OPAQUE: wingdi.h defines that name.)
    enum class LightBakeAlphaMode : uint8_t {
        SOLID,  // occludes everywhere
        MASK,   // alpha tested: occludes where baseAlpha * the texture's alpha at UV0 >= alphaCutoff
        BLEND   // blended: never occludes (R19)
    };

    // A material's base colour alpha on the CPU, for alpha-tested occluders (R19): one byte a
    // texel, rows top to bottom, sampled at the hit's UV0 with nearest filtering and repeat wrap
    struct LightBakeAlphaTexture {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> alpha;     // width * height
    };

    // One submesh of a contributor: its triangles and what its material and flags say
    struct LightBakeSubmesh {
        std::vector<uint32_t> indices;  // 3 a triangle, into the contributor's vertex arrays
        bool occludes = false;          // the mesh's castShadows (R14)
        bool receives = false;          // the mesh's receiveShadows (R14); it also needs valid lightmap UVs

        // the material (R19)
        LightBakeAlphaMode alphaMode = LightBakeAlphaMode::SOLID;
        float alphaCutoff = 0.5f;
        float baseAlpha = 1.0f;         // the base colour factor's alpha
        std::shared_ptr<const LightBakeAlphaTexture> alphaTexture;   // null: baseAlpha alone
        Vector2 uvScale = Vector2(1.0f, 1.0f);    // the base colour texture's transform of UV0
        Vector2 uvOffset = Vector2(0.0f, 0.0f);

        // the luminance of the base colour (the factor times the texture's average colour), 0..1:
        // what this surface reflects of a bounce light (R46)
        float albedoLuminance = 0.5f;
    };

    // One mesh with Contribute Baked Lighting on. Each submesh that receives becomes one
    // BakedReceiver with its own square of the atlas.
    struct LightBakeContributor {
        Entity entity = 0;
        float worldTransform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   // column-major
        float lightmapScale = 1.0f;     // Scale In Lightmap (R14, R20)

        // Vertex arrays in the mesh's own space, shared by its submeshes (LOD0).
        std::vector<Vector3> positions;
        std::vector<Vector3> normals;       // one per position, or empty: face normals
        std::vector<Vector2> lightmapUVs;   // the second UV set, one per position, or empty: none (R15)
        std::vector<Vector2> uvs;           // UV0, one per position, or empty (needed by MASK materials)

        // The lightmap UV set's quantisation steps per axis in the coarsest platform family
        // (2^bits of the cook's rule, R17); 0: not quantised (a generated set is 16-bit: 65536).
        // A receiver's square is capped at a quarter of it.
        uint32_t lightmapUvLevels = 0;

        std::vector<LightBakeSubmesh> submeshes;
    };

    struct LightBakeInput {
        BakedLightingSettings settings;
        LightBakeQuality quality = LightBakeQuality::FINAL;
        int64_t bakedAt = 0;            // stored as BakedLightingData::bakedAt (the baker reads no clock)

        std::vector<LightBakeLight> lights;             // the scene's Mixed point and spot lights
        std::vector<LightBakeContributor> contributors;

        // Passed through to the result for staleness (R30): computed by whoever fills the input.
        std::vector<BakedContributorHash> contributorHashes;
        uint64_t settingsHash = 0;

        // A dirty bake (R25): the scene's current bake, and the lights whose bake inputs changed.
        // Lights in `lights` that `previous` lacks are re-traced too. The caller asks for a dirty
        // bake only when no contributor changed; the baker runs a full bake, and says why, when
        // the settings, the quality or the receivers' squares differ, or the stale lights do not
        // fit the kept layout.
        std::shared_ptr<const BakedLightingData> previous;
        std::vector<Entity> staleLights;
    };

}

#endif
