// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef LIGHTBAKECOLLECTOR_H
#define LIGHTBAKECOLLECTOR_H

// The main thread's side of a bake (docs/specs/S105-baked-dynamic-lighting.md R18, R30): what of a
// scene is a bake input, read into the baker's immutable LightBakeInput, and the hashes R30's
// staleness compares. Main thread only (it reads the ECS and the meshes' CPU geometry).
//
// A contributor's hash keeps its two halves apart, so staleness can say what changed from the
// file alone: the low 32 bits hash its world transform (mesh_moved), the high 32 bits everything
// else R30 lists (mesh_changed): its geometry, the second UV set inside it, Contribute Baked
// Lighting, Scale In Lightmap, Cast and Receive Shadows, and each submesh's alpha mode and cutoff.
// The geometry enters as a hash of its bytes, computed once per loaded geometry and kept, so a
// check reads revision stamps and transforms, never mesh bytes.

#include "ecs/Entity.h"
#include "lighting/LightBakeInput.h"
#include "math/AABB.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine {
    class Scene;
    struct LightComponent;
    struct MeshComponent;
}

namespace jasperengine::editor {

    class Project;

    // What a contributor's lightmap UV set is (R15)
    enum class LightmapUvState : uint8_t {
        VALID,
        MISSING,        // no second UV set
        OUT_OF_RANGE,   // a triangle leaves [0,1]^2
        OVERLAP         // two triangles cover the same texels
    };

    class LightBakeCollector {
    public:
        // R15: the mesh's lightmap UV set as checkLightmapUvs (LightmapUvCheck.h) reads it
        static LightmapUvState uvState(const Scene& scene, Entity mesh);
        // R17: the quantisation levels of a model mesh's second UV set in the coarsest platform
        // family (ModelCooker::coarsestSecondUvLevels of its cook record); 0 (no cap) for a mesh no
        // cooked model holds (a primitive's set is kept at full precision) or without a project
        static uint32_t uvLevels(const Scene& scene, Entity mesh, const Project* project);
        // The model file a mesh comes from (its own Model's or a parent's), assets-relative; "" for a
        // primitive or a generated mesh. `meshIndex` gets its mesh in the file
        static std::string modelOf(const Scene& scene, Entity mesh, const Project& project, int* meshIndex = nullptr);

        // A light the bake covers: Mixed, point or spot (R10)
        static bool isBakedLight(const LightComponent& light);
        // A mesh the bake covers (R14): enabled, with submeshes, and Contribute Baked Lighting on, its
        // own or its Model's. A Model whose meshes are child entities (Preserve Hierarchy, several
        // nodes) keeps an empty mesh on its own entity, which is where the Inspector and tools set
        // the switch: it covers the Model's mesh nodes
        static bool isContributor(const MeshComponent& mesh);
        // The entity whose Mesh holds the switch for `entity` (itself, or its Model's entity);
        // NULL_ENTITY when the mesh does not contribute
        static Entity contributionOwner(const Scene& scene, Entity entity);
        // R18: why a contributor (or the Model holding its switch) is not ready for a snapshot: its
        // .mesh asset not read yet, its Model loading or cooking, its lightmap UV set not built for
        // its Contribute Baked Lighting yet (MeshSystem's next update); "" when it is ready
        static std::string loadingReason(const Scene& scene, Entity entity, const Project* project);
        // every mesh with the switch on (its own or its Model's) that is not ready, with why, by entity
        static std::vector<std::pair<Entity, std::string>> loadingContributors(const Scene& scene, const Project* project);
        // The scene's Mixed point and spot lights and its contributors (geometry-bearing meshes), by entity
        static std::vector<Entity> bakedLights(const Scene& scene);
        static std::vector<Entity> contributors(const Scene& scene);

        // A light's bake inputs as they are now (R11), from its world transform
        static LightBakeLight lightInputs(const Scene& scene, Entity entity, const LightComponent& light);

        static BakedLightingSettings settingsOf(const Scene& scene);
        static uint64_t settingsHash(const BakedLightingSettings& settings);
        // R30, in the two halves the header describes
        static uint64_t contributorHash(const Scene& scene, Entity entity, const MeshComponent& mesh);
        // Scale In Lightmap as it applies to a contributor (its switch owner's)
        static float lightmapScaleOf(const Scene& scene, Entity entity, const MeshComponent& mesh);
        // the low half of contributorHash alone (an entity without its geometry yet)
        static uint32_t transformHash(const Scene& scene, Entity entity);
        static uint32_t transformPart(uint64_t hash) { return (uint32_t)(hash & 0xFFFFFFFFu); }
        static uint32_t contentPart(uint64_t hash) { return (uint32_t)(hash >> 32); }
        // The mesh's world bounds now; false when they are not known (no bounds yet)
        static bool worldBounds(const Scene& scene, Entity entity, const MeshComponent& mesh, AABB& out);
        // The world area of a submesh's triangles (R52's texel density), 0 when unreadable
        static double submeshWorldArea(const Scene& scene, Entity entity, uint32_t submesh);

        struct Options {
            LightBakeQuality quality = LightBakeQuality::FINAL;
            int64_t bakedAt = 0;
            const Project* project = nullptr;   // for the models' quantisation levels (R17)
        };
        // The scene as the baker reads it. Lights and contributors in entity order; each
        // contributor carries one LightBakeSubmesh per submesh of its mesh (a submesh that is not
        // a triangle list has no indices), so the bake's submesh numbers are the mesh's
        static std::shared_ptr<LightBakeInput> collect(const Scene& scene, const Options& options);
    };

}

#endif
