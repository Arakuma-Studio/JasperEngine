// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "NavTerrainWorld.h"

#include "Log.h"
#include "Scene.h"
#include "component/NavMeshSurfaceComponent.h"
#include "navigation/NavBakeCollector.h"
#include "subsystem/NavigationSystem.h"

#if JASPERENGINE_TERRAIN_WORLD
#include "component/Transform.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::nav;

namespace {

    // checkPolyRefBits without its text
    bool navFollowPoolFits(int64_t tiles, int tileCells) {
        return saltBitsFor(tiles, NavBuildConfig::maxPolysOf(tileCells)) >= 10;
    }

    // the navmesh tiles, tileSize long, that a square of 2 * reach a side may touch
    int64_t navFollowTiles(float reach, float tileSize) {
        const int64_t side = (int64_t)std::ceil(2.0f * reach / tileSize) + 1;
        return side * side;
    }

    // a step is a quarter of the Radius, and a navmesh tile at least
    float navFollowStep(float radius, float tileSize) {
        return std::max(radius * 0.25f, tileSize);
    }

    bool navFollowFits(float radius, float cellSize, int tileCells) {
        const float tileSize = cellSize * (float)tileCells;
        return navFollowPoolFits(navFollowTiles(radius + navFollowStep(radius, tileSize), tileSize), tileCells);
    }

}

NavFollowPlan nav::planFollow(float radius, float worldTileSize, float cellSize, int tileCells) {
    NavFollowPlan plan;
    plan.radius = radius;
    plan.cellSize = cellSize;
    plan.tileCells = tileCells;
    // whole World tiles: the pool covers the region wherever it goes, with a navmesh tile to spare a side
    const auto whole = [&](float tileSize) {
        const int64_t side = (int64_t)std::ceil(2.0f * (radius + worldTileSize) / tileSize) + 2;
        return side * side;
    };
    const float tileSize = cellSize * (float)tileCells;
    plan.reserveTiles = whole(tileSize);
    if (navFollowPoolFits(plan.reserveTiles, tileCells)) {
        return plan;
    }
    plan.nearOnly = true;
    plan.step = navFollowStep(radius, tileSize);
    plan.reach = radius + plan.step;
    plan.reserveTiles = navFollowTiles(plan.reach, tileSize);
    plan.fits = navFollowFits(radius, cellSize, tileCells);
    return plan;
}

std::string NavFollowPlan::error() const {
    if (fits)
        return std::string();
    // the largest whole-metre Radius at this voxel size, and the smallest voxel at this Radius
    char text[320];
    std::snprintf(text, sizeof(text), "Surface too large: a Radius of %.0f m has too many voxels of %.3f m for one navmesh; set ", radius, cellSize);
    std::string error = text;
    int metres = (int)std::ceil(std::min(radius, 1e6f)) - 1;
    while (metres > 0 && !navFollowFits((float)metres, cellSize, tileCells))
        metres--;
    int centimetres = (int)std::floor(cellSize * 100.0f) + 1;
    while (centimetres < 1000 && !navFollowFits(radius, (float)centimetres * 0.01f, tileCells))
        centimetres++;
    if (metres > 0) {
        std::snprintf(text, sizeof(text), "Radius to %d m or less", metres);
        error += text;
    }
    if (centimetres < 1000) {
        std::snprintf(text, sizeof(text), "%sVoxel Size to %.2f m or more", metres > 0 ? ", or " : "", (float)centimetres * 0.01f);
        error += text;
    }
    // tiles so large that a navmesh holds only a few of them
    if (metres <= 0 && centimetres >= 1000)
        error += "Tile Size to 64";
    return error;
}

#if JASPERENGINE_TERRAIN_WORLD

namespace {

    // the distance from a point to a tile's square, entity-local
    float navDistanceToTile(float x, float z, terraincore::TileCoord tile, float size) {
        const float minX = (float)tile.x * size, minZ = (float)tile.z * size;
        const float dx = x < minX ? minX - x : (x > minX + size ? x - minX - size : 0.0f);
        const float dz = z < minZ ? minZ - z : (z > minZ + size ? z - minZ - size : 0.0f);
        return std::sqrt(dx * dx + dz * dz);
    }

    TerrainWorldRuntime* navFollowedRuntime(Scene* scene, Entity world) {
        std::shared_ptr<TerrainWorldSystem> worlds = scene->findSystem<TerrainWorldSystem>();
        TerrainWorldRuntime* runtime = worlds && world != NULL_ENTITY ? worlds->ensureRuntime(world) : nullptr;
        return runtime && runtime->started() ? runtime : nullptr;
    }

}

bool nav::terrainWorldFocus(const TerrainWorldRuntime& runtime, float& x, float& z) {
    // TerrainWorldSystem's ids: -2 the component's Focus GameObject, -1 the camera; scripts' are positive
    const std::vector<terraincore::StreamFocus>& focuses = runtime.tiles().focuses();
    for (int wanted : {-2, -1}) {
        for (const terraincore::StreamFocus& focus : focuses) {
            if (focus.id == wanted) {
                x = focus.x;
                z = focus.z;
                return true;
            }
        }
    }
    if (focuses.empty())
        return false;
    x = focuses.front().x;
    z = focuses.front().z;
    return true;
}

std::set<uint32_t> nav::followTiles(const TerrainWorldRuntime& runtime, float x, float z, float radius, const std::set<uint32_t>& previous) {
    std::set<uint32_t> tiles;
    const float size = runtime.lattice().tileSize();
    const float reach = radius + size * 0.5f;
    const int lowX = std::max(terraincore::WORLD_TILE_MIN, (int)std::floor((x - reach) / size));
    const int highX = std::min(terraincore::WORLD_TILE_MAX, (int)std::floor((x + reach) / size));
    const int lowZ = std::max(terraincore::WORLD_TILE_MIN, (int)std::floor((z - reach) / size));
    const int highZ = std::min(terraincore::WORLD_TILE_MAX, (int)std::floor((z + reach) / size));
    for (int tz = lowZ; tz <= highZ; tz++) {
        for (int tx = lowX; tx <= highX; tx++) {
            const terraincore::TileCoord tile(tx, tz);
            if (!runtime.occupancy().present(tile))
                continue;
            const float distance = navDistanceToTile(x, z, tile, size);
            if (distance <= radius || (distance <= reach && previous.count(tile.key())))
                tiles.insert(tile.key());
        }
    }
    return tiles;
}

void nav::followTerrainWorldFocus(NavigationSystem& system, Scene* scene, Entity surface, NavWorldContext& context) {
    const NavMeshSurfaceComponent* component = scene->findComponent<NavMeshSurfaceComponent>(surface);
    if (!component || !component->enabled || !component->followTerrainWorldFocus || component->plane != NavPlane::XZ)
        return;
    const Entity world = followedTerrainWorld(scene);
    TerrainWorldRuntime* runtime = navFollowedRuntime(scene, world);
    float x = 0.0f, z = 0.0f;
    if (!runtime || !terrainWorldFocus(*runtime, x, z))
        return;
    const float size = runtime->lattice().tileSize();
    const float dx = x - context.focusX, dz = z - context.focusZ;
    const NavFollowPlan plan = NavBakeCollector::followPlanOf(scene, *component, size);
    const float step = plan.nearOnly ? plan.step : size * 0.25f;
    const bool moved = dx * dx + dz * dz >= step * step;
    std::string error;

    // the first bake round the focus: only the tiles whose inputs differ from the navmesh it has
    if (!context.followed || context.world != world || context.nearOnly != plan.nearOnly) {
        if (context.tried && context.world == world && !moved)
            return;
        context.world = world;
        context.tried = true;
        context.focusX = x;
        context.focusZ = z;
        context.hasTarget = false;
        if (!system.bake(surface, NavBakeMode::DIRTY, error))
            Log::warn("NavMeshSurface '%s' cannot follow its Terrain World: %s", scene->getEntityName(surface).c_str(), error.c_str());
        return;
    }
    if (!moved)
        return;
    if (plan.nearOnly) {
        // the collection finds the square's tiles and what it keeps of the last one; the box holds
        // everything, so that every other baked tile goes
        context.targetX = x;
        context.targetZ = z;
        context.hasTarget = true;
        context.stepping = true;
        context.lastBounds = AABB(-1e6f, -1e6f, -1e6f, 1e6f, 1e6f, 1e6f);
        context.steps++;
        if (!system.updateTiles(surface, context.lastBounds, error)) {
            context.focusX = x;
            context.focusZ = z;
            Log::warn("NavMeshSurface '%s' cannot follow its Terrain World: %s", scene->getEntityName(surface).c_str(), error.c_str());
        }
        return;
    }
    const std::set<uint32_t> target = followTiles(*runtime, x, z, component->followRadius, context.region);
    if (target == context.region) {
        context.focusX = x;
        context.focusZ = z;
        return;
    }
    // the box of the tiles that come and go: updateTiles rebuilds the navmesh tiles it meets, and
    // drops those left with nothing
    Vector3 origin;
    if (const Transform* transform = scene->findComponent<Transform>(world))
        origin = transform->worldPosition;
    AABB bounds;
    auto add = [&](uint32_t key) {
        const terraincore::TileCoord tile = terraincore::TileCoord::fromKey(key);
        const float minX = origin.x + (float)tile.x * size, minZ = origin.z + (float)tile.z * size;
        bounds.merge(Vector3(minX, origin.y, minZ));
        bounds.merge(Vector3(minX + size, origin.y + runtime->maxHeight(), minZ + size));
    };
    for (uint32_t key : target) {
        if (!context.region.count(key))
            add(key);
    }
    for (uint32_t key : context.region) {
        if (!target.count(key))
            add(key);
    }
    context.target = target;
    context.targetX = x;
    context.targetZ = z;
    context.hasTarget = true;
    context.lastBounds = bounds;
    context.steps++;
    if (!system.updateTiles(surface, bounds, error)) {
        context.hasTarget = false;
        context.focusX = x;
        context.focusZ = z;
        Log::warn("NavMeshSurface '%s' cannot follow its Terrain World: %s", scene->getEntityName(surface).c_str(), error.c_str());
    }
}

#else

bool nav::terrainWorldFocus(const TerrainWorldRuntime&, float&, float&) {
    return false;
}

std::set<uint32_t> nav::followTiles(const TerrainWorldRuntime&, float, float, float, const std::set<uint32_t>&) {
    return {};
}

void nav::followTerrainWorldFocus(NavigationSystem&, Scene*, Entity, NavWorldContext&) {
}

#endif // JASPERENGINE_TERRAIN_WORLD
