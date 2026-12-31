// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef NAV_TERRAIN_WORLD_H
#define NAV_TERRAIN_WORLD_H

// T4 R25, D15 (docs/specs/T4-terrain-worlds.md): navigation on Terrain Worlds. A surface collects a
// World's tiles, one lattice each, holding their data by shared reference for the bake. A tile not in
// memory is demanded from the World's streamer, which loads it on its jobs, and the collection is
// retried until every tile is in: S19's collection is a main-thread snapshot that hashes every tile's
// inputs before a job runs, so the tiles must be there when it runs, and retrying needs no
// main-thread read, no job holding the runtime and no worker to wait on (single-threaded web). A
// surface with Follow Terrain World Focus bakes the tiles round the World's focus and rebakes through
// NavigationSystem::updateTiles once the focus has moved a quarter tile. Where one navmesh cannot hold
// whole World tiles at the surface's voxel size, it bakes only the navmesh tiles within the Radius.

#include "Export.h"
#include "ecs/Entity.h"
#include "math/AABB.h"
#include "navigation/NavBakeInput.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace jasperengine {

    class NavigationSystem;
    class Scene;
    class TerrainWorldRuntime;
    namespace terraincore {
        struct WorldTile;
    }

}

namespace jasperengine::nav {

    // A surface without a Volume (or Follow) refuses a World of more tiles than this
    constexpr int MAX_UNBOUNDED_WORLD_TILES = 64;

    struct NavWorldHeld {
        std::shared_ptr<const terraincore::WorldTile> data;
        // the runtime's revision of the tile when it was taken: an edit since takes it again
        uint32_t revision = 0;
    };

    // The height range of a tile's lattice, read once: the data and the revision it was read from, and
    // the lattice's sample step
    struct NavWorldHeights {
        std::weak_ptr<const terraincore::WorldTile> data;
        uint32_t revision = 0;
        int step = 0;
        float low = 0.0f;
        float high = 0.0f;
    };

    // What a Follow surface bakes round its focus. Its settings and the World's tile size alone
    // decide it, never where the focus is, so it stays the same all through a walk.
    struct JASPERENGINE_API NavFollowPlan {
        // only the navmesh tiles round the focus: whole World tiles do not fit one navmesh
        bool nearOnly = false;
        // nearOnly: half the side of the square baked round the focus, and how far the focus moves
        // from its middle before the next one. Their difference is the Radius, so all of it is
        // baked whenever a step starts, and going back and forth over a border rebakes nothing.
        float reach = 0.0f;
        float step = 0.0f;
        // the tile pool the navmesh needs wherever it goes (NavBakeInput::reserveTiles)
        int64_t reserveTiles = 0;
        // neither fits: a bake is refused
        bool fits = true;
        // what is too large, and the values that would do; empty where it fits. It searches for them, so
        // only a bake and the Inspector ask, never the fixed tick
        std::string error() const;

        // what it was planned from
        float radius = 0.0f;
        float cellSize = 0.0f;
        int tileCells = 0;
    };
    JASPERENGINE_API NavFollowPlan planFollow(float radius, float worldTileSize, float cellSize, int tileCells);

    // What a surface keeps of its Terrain Worlds between collections
    struct JASPERENGINE_API NavWorldContext {
        // tiles in memory, held while the others load (world entity << 32 | tile key); dropped
        // once a collection takes them all
        std::map<uint64_t, NavWorldHeld> held;
        // the tiles of the last collection, by the same keys: a step scans only the tiles that came in
        std::map<uint64_t, NavWorldHeights> heights;

        // Follow: the World followed, the tiles of its last bake and the focus it was made round
        Entity world = NULL_ENTITY;
        std::set<uint32_t> region;
        float focusX = 0.0f;
        float focusZ = 0.0f;
        bool followed = false;
        // a bake round focusX/Z was asked and did not land: asked again once the focus moves S/4
        bool tried = false;
        // what the next collection takes: a step sets it before its updateTiles, so a retried
        // collection takes the region the step's box was made for
        std::set<uint32_t> target;
        float targetX = 0.0f;
        float targetZ = 0.0f;
        bool hasTarget = false;
        // NavFollowPlan::nearOnly of the last collection, its navmesh tiles, whether they all landed,
        // and that the next collection is a step from them
        bool nearOnly = false;
        NavTileWindow window;
        bool landed = false;
        bool stepping = false;
        // the world box of the last step's updateTiles, and the steps so far
        AABB lastBounds;
        int steps = 0;
    };

    // The World a Follow surface follows: the first active Terrain World (entity order) whose
    // runtime runs; NULL_ENTITY when there is none
    JASPERENGINE_API Entity followedTerrainWorld(Scene* scene);
    // The focus a Follow surface bakes round, entity-local: the World's Focus GameObject, else its
    // camera, else a script's focus; false when it has none
    JASPERENGINE_API bool terrainWorldFocus(const TerrainWorldRuntime& runtime, float& x, float& z);
    // A Follow region's tile keys: the present tiles within radius of the focus, and those of the
    // previous region still within radius + S/2 (a tile leaves half a tile later than it came)
    JASPERENGINE_API std::set<uint32_t> followTiles(const TerrainWorldRuntime& runtime, float x, float z, float radius,
                                                    const std::set<uint32_t>& previous);
    // One Follow step of a surface no bake runs on (the fixed tick): the first bake round the focus, then an
    // updateTiles over the tiles that come and go once the focus has moved S/4
    JASPERENGINE_API void followTerrainWorldFocus(NavigationSystem& system, Scene* scene, Entity surface, NavWorldContext& context);

}

#endif // NAV_TERRAIN_WORLD_H
