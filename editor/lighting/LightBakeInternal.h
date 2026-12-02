// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef LIGHTBAKEINTERNAL_H
#define LIGHTBAKEINTERNAL_H

// The light baker's parts shared by its sources (LightBaker.cpp, LightBakeGeometry.cpp) and its
// tests: the occluder tree over the snapshot, the receivers' texels and the atlas packing. Not an
// API: LightBaker.h is.

#include "lighting/LightBakeInput.h"
#include "lighting/LightBaker.h"
#include "picking/MeshBvh.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace jasperengine::editor::lightbake {

    inline float dot(const Vector3& a, const Vector3& b){ return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline Vector3 cross(const Vector3& a, const Vector3& b){
        return Vector3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }
    inline float length(const Vector3& a){ return std::sqrt(dot(a, a)); }
    inline Vector3 normalizeOr(const Vector3& a, const Vector3& fallback){
        const float l = length(a);
        return l > 0.0f && std::isfinite(l) ? a * (1.0f / l) : fallback;
    }
    inline Vector3 transformPoint(const float* m, const Vector3& p){
        return Vector3(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                       m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                       m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]);
    }
    // an orthonormal pair perpendicular to the unit vector n
    void basis(const Vector3& n, Vector3& b1, Vector3& b2);

    // The triangles of every occluding contributor in world space, in one MeshBvh (the baker's own
    // immutable tree over the snapshot: SceneBvhTree is main-thread only). Blended submeshes are
    // left out; alpha-tested ones come last, so a hit below firstAlphaTriangle needs no test.
    class Occluders {
    public:
        struct Hit {
            float t = 0.0f;
            Vector3 normal;             // the triangle's, facing the ray's origin
            float albedo = 0.0f;        // its submesh's albedoLuminance
        };

        void build(const LightBakeInput& input);

        // anything accepted in (0, 1] along origin + t * delta (a shadow ray)
        bool occluded(const Vector3& origin, const Vector3& delta) const;
        // the nearest accepted hit in (0, tMax] along origin + t * direction
        bool closest(const Vector3& origin, const Vector3& direction, float tMax, Hit& hit) const;

        uint32_t triangleCount() const { return bvh.getTriangleCount(); }
        bool hasAlphaTested() const { return firstAlphaTriangle < bvh.getTriangleCount(); }

    private:
        struct AlphaGroup {
            float cutoff = 0.5f;
            float baseAlpha = 1.0f;
            const LightBakeAlphaTexture* texture = nullptr;
            float uvScale[2] = {1.0f, 1.0f};
            float uvOffset[2] = {0.0f, 0.0f};
        };
        struct AlphaTriangle {
            float uv[3][2] = {};
            uint32_t group = 0;
        };

        MeshBvh bvh;
        std::vector<float> groupAlbedo;             // per occluding submesh, in the tree's submesh order
        uint32_t firstAlphaTriangle = 0;
        std::vector<AlphaGroup> alphaGroups;
        std::vector<AlphaTriangle> alphaTriangles;  // triangle - firstAlphaTriangle
        std::vector<std::shared_ptr<const LightBakeAlphaTexture>> textures;   // kept alive

        static bool acceptHit(const void* context, uint32_t triangle, float u, float v);
        bool accepts(uint32_t triangle, float u, float v) const;
    };

    // One triangle of a receiver, in world space
    struct ReceiverTriangle {
        Vector3 normal;             // the face's, on the side the mesh's normals face
        Vector3 dPds;               // world position per texel along the atlas's x (the texel footprint)
        Vector3 dPdt;               // ... along its y
        float texelSize = 0.0f;     // the side of a square of a texel's world area
        uint32_t chart = 0;         // its UV chart (the lowest triangle index of the chart)
    };

    // A receiver texel some triangle covers (its centre inside the triangle in UV space)
    struct Texel {
        Vector3 position;           // world, at the texel centre
        uint32_t triangle = 0;      // into Receiver::triangles
        uint16_t i = 0;             // inner texel coordinates
        uint16_t j = 0;
    };

    // A receiving submesh with a valid lightmap UV set, its square and its texels
    struct Receiver {
        uint32_t contributor = 0;
        uint32_t submesh = 0;
        Entity entity = 0;
        double area = 0.0;          // world area
        int size = 0;               // the inner square's side (R20)
        int page = 0;
        int x = 0;
        int y = 0;
        Vector3 boundsMin;          // world, of its texels
        Vector3 boundsMax;
        std::vector<ReceiverTriangle> triangles;
        std::vector<Texel> texels;
        // per cell of the padded block ((size + 2 * RECEIVER_PADDING)^2, row after row): the texel
        // whose value the cell takes (its own, or the nearest covered texel out to the padding), -1: none
        std::vector<int32_t> fill;

        int blockSide() const { return size + 2 * bakedlighting::RECEIVER_PADDING; }
    };

    // R20's square for a world area (the density, the mesh's scale and R17's cap applied)
    int receiverSize(double area, float texelsPerMeter, float lightmapScale, uint32_t uvLevels, int maxAtlasSize);

    // The receivers of the input (by entity, then submesh) with their sizes, and the submeshes that
    // cannot receive for their UVs; texels and fills are left empty
    void collectReceivers(const LightBakeInput& input, std::vector<Receiver>& receivers,
                          std::vector<LightBakeUvFinding>& uvProblems);
    // Rasterizes the receiver's triangles at its size: triangles, texels and fill. False when two
    // triangles cover one texel centre (R15's overlap).
    bool rasterizeReceiver(const LightBakeContributor& contributor, Receiver& receiver);

    // Places the blocks (deterministic: larger first, then input order) on pages of pageSize; the
    // pages used, or 0 when they do not fit in MAX_PAGES
    int packBlocks(const std::vector<int>& blockSides, int pageSize, std::vector<int>& page,
                   std::vector<int>& x, std::vector<int>& y);
    // The page size and the placements of the receivers: the smallest page that holds everything
    // in one page, else maxAtlasSize. False when they do not fit.
    bool packReceivers(std::vector<Receiver>& receivers, int maxAtlasSize, int& pageSize, int& pageCount);
    // The largest texels per metre (to 0.1) at which the receivers fit, 0 when none does
    float largestFittingDensity(const LightBakeInput& input, const std::vector<Receiver>& receivers);

}

#endif
