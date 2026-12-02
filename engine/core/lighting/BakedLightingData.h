// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef BAKEDLIGHTINGDATA_H
#define BAKEDLIGHTINGDATA_H

// What a scene's bake holds (docs/specs/S105-baked-dynamic-lighting.md §6.3): the plain data the
// editor's baker writes, a .lightbake file stores, and the runtime and the renderer read. This
// header also fixes the conventions the baker (CPU) and the shaders (GLSL) must agree on: where
// a receiver's texels are, which layer and component a channel is, how a bounce factor is
// stored, and how a depth tile maps directions.
//
// The atlas. Pages are squares of pageSize texels. A receiver owns a block of
// (size + 2 * RECEIVER_PADDING) texels a side at (x, y) of its page; its lightmap UV (u, v) in
// [0,1] is the continuous texel position (x + RECEIVER_PADDING + u * size,
// y + RECEIVER_PADDING + v * size), texel centres at +0.5.
//
// The layers. One RGBA8 2D array, four channels a layer: the mask layers of every page first
// (page * maskLayersPerPage + channel / 4), then the bounce layers of every page
// (pageCount * maskLayersPerPage + page * bounceLayersPerPage + channel / 4); a channel's
// component is channel % 4 (R, G, B, A).
//   - a mask component is the coverage (R21): 0 no ray reached the light, 255 every ray did;
//   - a bounce component is round(255 * sqrt(factor / the light's bounceScale)) (R47).
//     The factor is the bounce irradiance per unit light intensity divided by pi, so a receiver's
//     outgoing bounce light is albedo * factor (R49), as the direct path's BRDF_lambertian gives.
//
// The depth atlas. One R16F 2D texture (half floats). A light's tile is
// (depthTileSize + 2) texels a side, at ((tile % tilesPerRow) * (depthTileSize + 2),
// (tile / tilesPerRow) * (depthTileSize + 2)), tilesPerRow = depthAtlasSize / (depthTileSize + 2);
// its inner texel (i, j) is at +1 +i, +1 +j and holds the distance from the light to the nearest
// occluder along octDecode(((i + 0.5) / depthTileSize, (j + 0.5) / depthTileSize)), divided by the
// light's baked range and clamped to 1 (1: nothing within range). The one-texel border holds the
// texels octWrap() names, so four taps around any inner position are valid.

#include "Export.h"
#include "ecs/Entity.h"
#include "lighting/LightingTypes.h"
#include "math/Vector2.h"
#include "math/Vector3.h"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jasperengine {

    // The settings a bake ran with (SceneSettings keeps the scene's; S105 R83)
    struct BakedLightingSettings {
        float texelsPerMeter = 32.0f;   // 1..256
        int maxAtlasSize = 2048;        // 512, 1024, 2048 or 4096
        int maskChannels = 8;           // 4, 8, 12 or 16
        int bounceChannels = 4;         // 0, 4 or 8
        int bounceSamples = 32;         // 16..256
        int depthTileSize = 64;         // 32, 64 or 128

        bool operator==(const BakedLightingSettings&) const = default;
    };

    // One Mixed light of the bake
    struct BakedLight {
        Entity entity = 0;              // the entity number the scene file stores (R85)

        // its bake inputs, as they were (R11, R30)
        Vector3 position;               // world
        float range = 0.0f;
        float sourceRadius = 0.0f;      // shadowSourceRadius, 0 with softShadows off
        bool softShadows = false;
        bool bounce = false;            // bakeBounce
        bool spot = false;
        Vector3 direction;              // world, unit; a spot light's (used by the bounce bake)
        float outerConeCos = -1.0f;     // a spot light's

        // what the bake gave it; -1: none
        int maskChannel = -1;
        int bounceChannel = -1;
        int depthTile = -1;
        float bounceScale = 0.0f;       // the largest bounce factor of its texels (the 8-bit scale)
        LightBakeState state = LightBakeState::BAKED;   // BAKED or OVERFLOWED

        // statistics for the report and get_lighting_info (editor only; a cook zeroes them)
        uint32_t texels = 0;            // receiver texels within its range
        float meanCoverage = 0.0f;      // over those texels, 0..1
        uint32_t receivers = 0;         // receivers it reaches
    };

    // A Mixed light reaching a receiver (R23)
    struct BakedReceiverLight {
        uint32_t light = 0;             // index into BakedLightingData::lights
        uint8_t meanCoverage = 0;       // over the receiver's texels, 0..255; 0: the light reaches it only by bounce
    };

    // One baked receiver: a submesh of a contributor with a valid lightmap UV set
    struct BakedReceiver {
        Entity entity = 0;              // the entity number the scene file stores
        uint32_t submesh = 0;
        float worldTransform[16] = {};  // column-major, as it was at the bake (R35)
        int page = 0;
        int x = 0;                      // the block's origin in its page, texels
        int y = 0;
        int size = 0;                   // the inner square's side, texels (the block is size + 2 * padding)
        std::vector<BakedReceiverLight> lights;
    };

    struct BakedContributorHash {
        Entity entity = 0;
        uint64_t hash = 0;
    };

    struct JASPERENGINE_API BakedLightingData {
        static constexpr uint32_t MAGIC = 0x4B424C4Au;   // "JLBK", little endian
        static constexpr uint32_t VERSION = 1;

        BakedLightingSettings settings;
        LightBakeQuality quality = LightBakeQuality::FINAL;
        int64_t bakedAt = 0;            // seconds since the Unix epoch

        int pageSize = 0;               // texels a side, a power of two
        int pageCount = 0;              // 1..MAX_PAGES
        int maskLayersPerPage = 0;      // maskChannels / 4 in use
        int bounceLayersPerPage = 0;    // bounceChannels / 4 in use (0: no bounce light baked)

        std::vector<BakedLight> lights;
        std::vector<BakedReceiver> receivers;

        // RGBA8: layerCount() * pageSize * pageSize * 4 bytes, layer after layer, rows top to bottom
        // in texel order (row y of the atlas at byte offset y * pageSize * 4 of its layer)
        std::vector<uint8_t> layers;

        int depthAtlasSize = 0;         // texels a side; 0: no depth tiles
        int depthTileSize = 0;          // a tile's inner side
        std::vector<uint16_t> depth;    // half floats, depthAtlasSize * depthAtlasSize

        // editor only: a cook drops them (R30, R86)
        std::vector<BakedContributorHash> contributors;
        uint64_t settingsHash = 0;

        int layerCount() const { return pageCount * (maskLayersPerPage + bounceLayersPerPage); }
        int maskLayer(int page, int channel) const { return page * maskLayersPerPage + channel / 4; }
        int bounceLayer(int page, int channel) const {
            return pageCount * maskLayersPerPage + page * bounceLayersPerPage + channel / 4;
        }
        int depthTilesPerRow() const { return depthTileSize > 0 ? depthAtlasSize / (depthTileSize + 2) : 0; }
        bool empty() const { return lights.empty() && receivers.empty(); }
    };

    // The .lightbake file (§6.3, R85), little endian, implemented in BakedLightingData.cpp:
    //   u32 MAGIC, u32 VERSION, u32 flags (bit 0: the editor section follows the receivers;
    //   bit 1: the payload is zstd), the settings, quality and bake time, the atlas, the lights,
    //   the receivers, [the editor section: settings hash, contributor hashes, per-light
    //   statistics], then u64 raw size, u64 stored size and the payload: `layers`, then `depth`.
    // The bytes are a pure function of the data and the compressor (R24).
    namespace bakedlighting {

        inline constexpr const char* FILE_EXTENSION = ".lightbake";

        enum class FileForm : uint8_t {
            Editor,     // everything (what a bake writes)
            Player      // without the contributor hashes, settings hash and per-light statistics (R86)
        };

        // Compresses the payload (zstd). The engine links only zstd's decoder, so the editor passes
        // one in (editor/cook/LightBakeCook.h); without one the payload is stored raw
        using PayloadCompressor = bool (*)(std::span<const uint8_t> raw, std::vector<uint8_t>& packed);

        // false, with the reason, when the data breaks the layout above (a size or an index out
        // of range): such data is never written
        JASPERENGINE_API bool validate(const BakedLightingData& data, std::string& error);
        JASPERENGINE_API bool encode(const BakedLightingData& data, FileForm form, PayloadCompressor compress,
                                     std::vector<uint8_t>& out, std::string& error);
        // Refuses a newer version naming both versions, and truncated or corrupt input; `out` is
        // left unchanged unless it succeeds
        JASPERENGINE_API bool decode(std::span<const uint8_t> bytes, BakedLightingData& out, std::string& error);
        // S03: through io::writeFileAtomic, the file left untouched when it already holds the bytes
        JASPERENGINE_API bool writeFile(const std::filesystem::path& file, const BakedLightingData& data, FileForm form,
                                        PayloadCompressor compress, std::string& error);
        // A player's and the editor's load, by the asset path the scene's reference holds, through
        // the engine's file IO (packs, the web's preloaded files, Android assets)
        JASPERENGINE_API bool loadFile(const std::string& path, BakedLightingData& out, std::string& error);

        // R86: the data a bake without these lights would give the runtime: their entries removed and
        // every receiver's light list re-indexed (a receiver keeps its place in the atlas). Returns
        // the entities removed, in the data's order
        JASPERENGINE_API std::vector<Entity> dropLights(BakedLightingData& data, const std::set<Entity>& lights);
        // R85: every key through `map` (old entity -> new); an entry whose entity the map lacks is
        // removed, a light's from the receivers' lists too
        JASPERENGINE_API void remapEntities(BakedLightingData& data, const std::unordered_map<Entity, Entity>& map);

        // R83: a scene's bake settings to the nearest allowed value (what Scene's setters store)
        JASPERENGINE_API float snapTexelsPerMeter(float value);
        JASPERENGINE_API int snapMaxAtlasSize(int value);
        JASPERENGINE_API int snapMaskChannels(int value);
        JASPERENGINE_API int snapBounceChannels(int value);
        JASPERENGINE_API int snapBounceSamples(int value);
        JASPERENGINE_API int snapDepthTileSize(int value);
        // R83: "" when `value` is allowed for the setting `name` (the scene property name,
        // "bake_texels_per_meter", or bake_lighting's "texels_per_meter"), else what is allowed
        // ("512, 1024, 2048 or 4096"); "not a bake setting" for another name
        JASPERENGINE_API std::string settingProblem(std::string_view name, double value);

    }

    namespace bakedlighting {

        // A unit direction to the unit square (the octahedral map every depth tile uses)
        inline Vector2 octEncode(const Vector3& direction){
            const float sum = std::fabs(direction.x) + std::fabs(direction.y) + std::fabs(direction.z);
            if (sum <= 0.0f) return Vector2(0.5f, 0.5f);
            float x = direction.x / sum;
            float y = direction.y / sum;
            if (direction.z < 0.0f){
                const float ox = (1.0f - std::fabs(y)) * (x >= 0.0f ? 1.0f : -1.0f);
                const float oy = (1.0f - std::fabs(x)) * (y >= 0.0f ? 1.0f : -1.0f);
                x = ox;
                y = oy;
            }
            return Vector2(x * 0.5f + 0.5f, y * 0.5f + 0.5f);
        }

        // The unit square back to a unit direction (octEncode's inverse)
        inline Vector3 octDecode(const Vector2& uv){
            float x = uv.x * 2.0f - 1.0f;
            float y = uv.y * 2.0f - 1.0f;
            const float z = 1.0f - std::fabs(x) - std::fabs(y);
            if (z < 0.0f){
                const float ox = (1.0f - std::fabs(y)) * (x >= 0.0f ? 1.0f : -1.0f);
                const float oy = (1.0f - std::fabs(x)) * (y >= 0.0f ? 1.0f : -1.0f);
                x = ox;
                y = oy;
            }
            const float length = std::sqrt(x * x + y * y + z * z);
            return length > 0.0f ? Vector3(x / length, y / length, z / length) : Vector3(0.0f, 0.0f, 1.0f);
        }

        // A position just outside the unit square to the position inside it that shows the same
        // direction: the octahedral map continues across an edge mirrored about that edge's
        // middle. What a tile's border texels hold.
        inline Vector2 octWrap(Vector2 uv){
            if (uv.x < 0.0f){ uv.x = -uv.x; uv.y = 1.0f - uv.y; }
            else if (uv.x > 1.0f){ uv.x = 2.0f - uv.x; uv.y = 1.0f - uv.y; }
            if (uv.y < 0.0f){ uv.y = -uv.y; uv.x = 1.0f - uv.x; }
            else if (uv.y > 1.0f){ uv.y = 2.0f - uv.y; uv.x = 1.0f - uv.x; }
            return uv;
        }

        // A stored bounce component back to a bounce factor (R47)
        inline float decodeBounce(uint8_t stored, float bounceScale){
            const float s = static_cast<float>(stored) / 255.0f;
            return s * s * bounceScale;
        }

        inline uint8_t encodeBounce(float factor, float bounceScale){
            if (bounceScale <= 0.0f || factor <= 0.0f) return 0;
            const float s = std::sqrt(factor / bounceScale);
            return static_cast<uint8_t>(std::lround((s < 1.0f ? s : 1.0f) * 255.0f));
        }

    }

}

#endif
