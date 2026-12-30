// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainWorldTilesCmd.h"

#include "Out.h"
#include "Project.h"
#include "Scene.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "diag/HangWatchdog.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrain/world/TerrainTileFormat.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <set>

using namespace jasperengine;

namespace {

    std::string worldTileText(terraincore::TileCoord tile) {
        return "(" + std::to_string(tile.x) + ", " + std::to_string(tile.z) + ")";
    }

    // The running world of a scene that is not playing; null with why
    TerrainWorldRuntime* editableWorld(editor::Project* project, uint32_t sceneId, Entity world, std::string& error) {
        editor::SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
        TerrainWorldSystem* system = sceneProject && sceneProject->scene ? sceneProject->scene->findSystem<TerrainWorldSystem>().get() : nullptr;
        if (!system) {
            error = "The scene is not open.";
            return nullptr;
        }
        std::string why;
        TerrainWorldRuntime* runtime = system->ensureRuntime(world, &why);
        if (!runtime) {
            error = "\"" + sceneProject->scene->getEntityName(world) + "\" has no running Terrain World: " + why + ".";
            return nullptr;
        }
        if (runtime->playing()) {
            error = "A Terrain World's tiles change only outside Play: stop Play first.";
            return nullptr;
        }
        return runtime;
    }

}

editor::TerrainWorldTilesCmd::TerrainWorldTilesCmd(Project* project, uint32_t sceneId, Entity entity, std::string verb, std::vector<terraincore::TileCoord> tiles,
                                                   Change change)
    : project(project), sceneId(sceneId), entity(entity), verb(std::move(verb)), tiles(std::move(tiles)), change(std::move(change)) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (sceneProject && sceneProject->scene) name = sceneProject->scene->getEntityName(entity);
}

TerrainWorldRuntime* editor::TerrainWorldTilesCmd::runtime(std::string& error) const {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainWorldSystem* system = sceneProject && sceneProject->scene ? sceneProject->scene->findSystem<TerrainWorldSystem>().get() : nullptr;
    if (!system) {
        error = "The scene of the Terrain World is not open.";
        return nullptr;
    }
    std::string why;
    TerrainWorldRuntime* world = system->ensureRuntime(entity, &why);
    if (!world || !world->started()) {
        error = "The Terrain World is not running: " + (why.empty() ? std::string("its data did not load") : why) + ".";
        return nullptr;
    }
    if (world->playing()) {
        error = "A Terrain World's tiles change only outside Play: stop Play first.";
        return nullptr;
    }
    return world;
}

void editor::TerrainWorldTilesCmd::put(TerrainWorldRuntime& world, bool after) {
    terraincore::TiledMapStore& store = world.store();
    for (const Snapshot& snapshot : snapshots) {
        const std::shared_ptr<const terraincore::WorldTile>& data = after ? snapshot.after : snapshot.before;
        if (data) {
            // the store pins and edits what it is given: the snapshot stays as it was
            store.restoreTile(snapshot.tile, std::make_shared<terraincore::WorldTile>(*data));
        } else if (world.present(snapshot.tile)) {
            store.dropTile(snapshot.tile);
        }
    }
    std::string error;
    if (!TerrainWorldFiles::flushWorld(world, &error) && !error.empty()) Out::error("Terrain World: %s", error.c_str());
}

bool editor::TerrainWorldTilesCmd::execute() {
    lastError.clear();
    TerrainWorldRuntime* world = runtime(lastError);
    if (!world) return false;
    if (auto* source = dynamic_cast<EditorWorldSource*>(&world->source())) folder = FileUtils::pathToUtf8(source->folder());
    if (done) {
        put(*world, true);
        return true;
    }
    snapshots.clear();
    for (const terraincore::TileCoord& tile : tiles) {
        Snapshot snapshot;
        snapshot.tile = tile;
        if (world->present(tile)) {
            std::shared_ptr<const terraincore::WorldTile> current = world->tile(tile);
            if (!current) {
                lastError = "Tile " + worldTileText(tile) + " could not be read; nothing was changed.";
                return false;
            }
            snapshot.before = std::make_shared<terraincore::WorldTile>(*current);
        }
        snapshots.push_back(std::move(snapshot));
    }
    if (!change || !change(*world, lastError)) {
        if (lastError.empty()) lastError = verb + " changed nothing.";
        // whatever the change did before it stopped goes back
        put(*world, false);
        return false;
    }
    // the after side holds the derived sections the files will: a redo writes it as it is
    world->settleEdits();
    bool any = false;
    for (Snapshot& snapshot : snapshots) {
        if (world->present(snapshot.tile)) {
            std::shared_ptr<const terraincore::WorldTile> current = world->tile(snapshot.tile);
            if (current) snapshot.after = std::make_shared<terraincore::WorldTile>(*current);
        }
        any = any || static_cast<bool>(snapshot.before) != static_cast<bool>(snapshot.after) ||
              (snapshot.before && snapshot.after && snapshot.before->height.bytes != snapshot.after->height.bytes);
    }
    noOp = !any;
    done = true;
    std::string error;
    if (!TerrainWorldFiles::flushWorld(*world, &error) && !error.empty()) Out::error("Terrain World: %s", error.c_str());
    return true;
}

void editor::TerrainWorldTilesCmd::undo() {
    std::string error;
    TerrainWorldRuntime* world = runtime(error);
    if (!world) {
        undoProblem = error;
        return;
    }
    put(*world, false);
}

std::vector<editor::Command::Touched> editor::TerrainWorldTilesCmd::touchedPaths(bool) const {
    std::vector<Touched> touched;
    if (folder.empty()) return touched;
    const std::filesystem::path root = FileUtils::pathFromUtf8(folder);
    for (const Snapshot& snapshot : snapshots) touched.push_back(Touched{root / FileUtils::pathFromUtf8(terrainWorldTileName(snapshot.tile)), true});
    return touched;
}

std::string editor::TerrainWorldTilesCmd::describe() const {
    return verb + " (" + (name.empty() ? std::string("Terrain World") : name) + ")";
}

size_t editor::TerrainWorldTilesCmd::memoryBytes() const {
    size_t bytes = sizeof(*this);
    for (const Snapshot& snapshot : snapshots) {
        if (snapshot.before) bytes += snapshot.before->cpuBytes();
        if (snapshot.after) bytes += snapshot.after->cpuBytes();
    }
    return bytes;
}

bool editor::checkTerrainWorldTiles(TerrainWorldRuntime& runtime, const std::vector<terraincore::TileCoord>& tiles, bool remove, std::vector<terraincore::TileCoord>& changed,
                                    std::string& error) {
    changed.clear();
    if (tiles.empty()) {
        error = "No tiles were given: list them as [[x, z], ...].";
        return false;
    }
    if (!runtime.started()) {
        error = "The Terrain World is not running; its data did not load.";
        return false;
    }
    std::set<uint32_t> seen;
    terraincore::TileCoord low, high;
    bool box = runtime.bounds(low, high);
    for (const terraincore::TileCoord& tile : tiles) {
        if (!seen.insert(tile.key()).second) continue;
        if (remove) {
            if (!runtime.present(tile)) {
                error = "Tile " + worldTileText(tile) + " is not in the world: sample_terrain {world} lists its tiles. Nothing was changed.";
                return false;
            }
            changed.push_back(tile);
            continue;
        }
        if (runtime.present(tile)) continue;
        std::string why;
        if (!runtime.store().canCreate(tile, &why)) {
            error = "Tile " + worldTileText(tile) + " cannot be added: " + why + ". Nothing was changed.";
            return false;
        }
        // canCreate measures one tile against the present ones; the call's tiles count together
        if (box) {
            low = terraincore::TileCoord(std::min<int>(low.x, tile.x), std::min<int>(low.z, tile.z));
            high = terraincore::TileCoord(std::max<int>(high.x, tile.x), std::max<int>(high.z, tile.z));
        } else {
            low = high = tile;
            box = true;
        }
        const int maxBox = runtime.store().options().maxBoxTiles;
        if (high.x - low.x + 1 > maxBox || high.z - low.z + 1 > maxBox) {
            error = "These tiles would make the world span more than " + std::to_string(maxBox) +
                    " tiles a side; add fewer, closer to the others. Nothing was changed.";
            return false;
        }
        changed.push_back(tile);
    }
    if (changed.empty()) {
        error = "Every tile given is in the world already; nothing was changed.";
        return false;
    }
    return true;
}

bool editor::editTerrainWorldTiles(Project* project, uint32_t sceneId, Entity world, const std::vector<terraincore::TileCoord>& tiles, bool remove, std::string& error,
                                   std::vector<terraincore::TileCoord>* changedOut) {
    TerrainWorldRuntime* runtime = editableWorld(project, sceneId, world, error);
    if (!runtime) return false;
    std::vector<terraincore::TileCoord> changed;
    if (!checkTerrainWorldTiles(*runtime, tiles, remove, changed, error)) return false;
    // the history frees a command that failed: its reason comes back through this
    auto reason = std::make_shared<std::string>();
    auto change = [changed, remove, reason](TerrainWorldRuntime& target, std::string& failure) {
        for (const terraincore::TileCoord& tile : changed) {
            if (remove) {
                target.store().removeTile(tile);
            } else if (!target.store().addTile(tile, &failure)) {
                failure = "Tile " + worldTileText(tile) + " cannot be added: " + failure + ". Nothing was changed.";
                *reason = failure;
                return false;
            }
        }
        return true;
    };
    auto* command = new TerrainWorldTilesCmd(project, sceneId, world, remove ? "Remove Tiles" : "Add Tiles", changed, change);
    command->setNoMerge();
    CommandHistory* history = CommandHandle::get(sceneId);
    if (!history->addCommandNoMerge(command)) {
        error = reason->empty() ? std::string(remove ? "The tiles could not be removed." : "The tiles could not be added.") : *reason;
        return false;
    }
    if (changedOut) *changedOut = changed;
    return true;
}

std::vector<terraincore::TileCoord> editor::terrainWorldSeamTiles(TerrainWorldRuntime& runtime, const std::vector<terraincore::TileCoord>& tiles, int& errors) {
    // it reads every tile on this thread: seconds in a world of thousands
    const diag::BusyScope busy("Checking Terrain World seams");
    return runtime.store().seamTiles(tiles.empty() ? runtime.occupancy().presentTiles() : tiles, errors);
}

bool editor::repairTerrainWorldSeams(Project* project, uint32_t sceneId, Entity world, const std::vector<terraincore::TileCoord>& tiles,
                                     std::vector<terraincore::TileCoord>& repaired, int& samples, std::string& error) {
    repaired.clear();
    samples = 0;
    TerrainWorldRuntime* runtime = editableWorld(project, sceneId, world, error);
    if (!runtime) return false;
    int errors = 0;
    const std::vector<terraincore::TileCoord> found = terrainWorldSeamTiles(*runtime, tiles, errors);
    if (found.empty()) return true;
    // the repair writes the tile with the higher (x, z) of each pair: the neighbours are kept too
    std::set<terraincore::TileCoord> keep;
    for (const terraincore::TileCoord& tile : found) {
        for (int dz = -1; dz <= 1; dz++) {
            for (int dx = -1; dx <= 1; dx++) {
                const terraincore::TileCoord beside(tile.x + dx, tile.z + dz);
                if (beside.addressable() && runtime->present(beside)) keep.insert(beside);
            }
        }
    }
    const diag::BusyScope busy("Repairing Terrain World seams");
    auto fixed = std::make_shared<int>(0);
    auto change = [found, fixed](TerrainWorldRuntime& target, std::string&) {
        for (const terraincore::TileCoord& tile : found) *fixed += target.store().seamErrors(tile, true);
        return true;
    };
    auto* command = new TerrainWorldTilesCmd(project, sceneId, world, "Repair Seams", std::vector<terraincore::TileCoord>(keep.begin(), keep.end()), change);
    command->setNoMerge();
    if (!CommandHandle::get(sceneId)->addCommandNoMerge(command)) {
        error = "The seams could not be repaired. Nothing was changed.";
        return false;
    }
    repaired = found;
    samples = *fixed;
    return true;
}
