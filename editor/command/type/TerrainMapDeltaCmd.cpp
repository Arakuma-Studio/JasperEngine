// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainMapDeltaCmd.h"
#include "component/TerrainComponent.h"

#include "Project.h"
#include "command/CommandHistory.h"
#include "command/CommandNames.h"
#include "jobs/JobSystem.h"
#include "object/TerrainEdit.h"
#include "pool/TextureDataPool.h"
#include "terrain/EditorTerrainStore.h"
#include "terrain/TerrainBytes.h"
#include "terrain/TerrainOwnMaps.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrainworld/TerrainWorldEditor.h"
#include "terrainworld/TerrainWorldFiles.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>

using namespace jasperengine;

namespace {

    // T1 R49: below this many tiles a stroke's commit packs them on the main thread
    constexpr size_t PARALLEL_DELTA_TILES = 32;

    terraincore::TexelRect deltaTileRect(int x, int y, const terraincore::TexelRect& bounds) {
        return terraincore::intersect(terraincore::TexelRect{x, y, terraincore::OverlayMapStore::TILE_SIZE, terraincore::OverlayMapStore::TILE_SIZE}, bounds);
    }

}

editor::TerrainMapDeltaCmd::TerrainMapDeltaCmd(Project* project, uint32_t sceneId, Entity entity, Entity nameEntity, const terraincore::OverlayMapStore& overlay,
                                               bool alreadyApplied, std::string verb, const std::vector<terraincore::MapId>& skipMaps)
    : project(project), sceneId(sceneId), entity(entity), nameEntity(nameEntity), verb(std::move(verb)), applied(alreadyApplied) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;

    // each tile's XOR, packed on the workers; the steps are put together in the overlay's order, so
    // the stored bytes do not depend on the thread count
    std::vector<terraincore::OverlayMapStore::TileView> views = overlay.tileViews();
    std::erase_if(views, [&](const terraincore::OverlayMapStore::TileView& view) { return std::find(skipMaps.begin(), skipMaps.end(), view.map) != skipMaps.end(); });
    std::vector<std::vector<uint8_t>> packed(views.size());
    auto pack = [&](size_t index) {
        const terraincore::OverlayMapStore::TileView& view = views[index];
        thread_local std::vector<uint8_t> xored;
        xored.resize(view.before.size());
        bool changed = false;
        for (size_t i = 0; i < view.before.size(); i++) {
            xored[i] = view.before[i] ^ view.after[i];
            changed = changed || xored[i] != 0;
        }
        if (changed) packed[index] = packTerrainBytes(xored);
    };
    if (views.size() >= PARALLEL_DELTA_TILES) {
        jobs::parallelFor(views.size(), pack);
    } else {
        for (size_t i = 0; i < views.size(); i++) pack(i);
    }

    for (size_t index = 0; index < views.size(); index++) {
        // an empty pack is an unchanged tile: a changed one packs to at least one byte
        if (packed[index].empty()) continue;
        const terraincore::MapId map = views[index].map;
        if (maps.empty() || maps.back().map != map) {
            MapDelta delta;
            delta.map = map;
            const terraincore::MapFormat format = overlay.format(map);
            delta.bounds = format.bounds;
            delta.channels = format.channels;
            if (Texture* texture = terrain ? terrainMapTexture(*terrain, map) : nullptr) {
                delta.path = texture->getPath(0);
                delta.id = texture->getId();
                if (texture->hasData()) delta.colorFormat = texture->getData().getColorFormat();
                delta.generation = TextureDataPool::generation(delta.id);
            }
            maps.push_back(std::move(delta));
        }
        Tile tile;
        tile.x = views[index].rect.x;
        tile.y = views[index].rect.y;
        tile.bytes = std::move(packed[index]);
        maps.back().tiles.push_back(std::move(tile));
    }
    for (MapDelta& delta : maps) {
        delta.tiles.shrink_to_fit();
    }
}

editor::TerrainMapDeltaCmd::~TerrainMapDeltaCmd() = default;

bool editor::TerrainMapDeltaCmd::record(CommandHistory& history, std::unique_ptr<TerrainMapDeltaCmd> step, std::string& error) {
    std::string why;
    step->firstError = &why;
    if (history.addCommandNoMerge(step.release())) return true;
    error = why.empty() ? "The edit could not be applied." : why;
    return false;
}

void editor::TerrainMapDeltaCmd::addUndoHook(std::shared_ptr<terraincore::TerrainStoreUndoHook> hook) {
    if (auto own = std::dynamic_pointer_cast<TerrainOwnMaps>(hook)) {
        ownMaps = std::move(own);
    } else if (hook) {
        undoHooks.push_back(std::move(hook));
    }
}

void editor::TerrainMapDeltaCmd::noteBindings() {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;
    if (!terrain || !ownMaps) return;
    for (MapDelta& delta : maps) {
        Texture* texture = ownMaps->moved(delta.map) ? terrainMapTexture(*terrain, delta.map) : nullptr;
        if (!texture) continue;
        delta.path = texture->getPath(0);
        delta.id = texture->getId();
        delta.generation = TextureDataPool::generation(delta.id);
        if (!ownMaps->isUndone() && texture->hasData()) delta.colorFormat = texture->getData().getColorFormat();
    }
}

void editor::TerrainMapDeltaCmd::addLargeEdit(std::shared_ptr<terraincore::TerrainLargeEdit> edit) {
    if (edit) largeEdits.push_back(std::move(edit));
}

std::string editor::TerrainMapDeltaCmd::refusal() const {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;
    // T4 R30: a World's maps are its tiles, which only this history writes in the editor
    if (terrain && terrain->world) return std::string();
    // the tiles it made and its large edits go back on the World's store only
    const bool madeTiles = std::any_of(undoHooks.begin(), undoHooks.end(), [](const auto& hook) { return !hook->madeTiles().empty(); });
    if (madeTiles || !largeEdits.empty()) {
        return "The Terrain World this step edited is not running: turn its component on (the Console says why it did not start), then try again.";
    }
    for (const MapDelta& delta : maps) {
        Texture* texture = terrain ? terrainMapTexture(*terrain, delta.map) : nullptr;
        const std::string name = delta.path.empty() ? delta.id : delta.path;
        const std::string changed = "The map changed outside this history (" + name + "): this step no longer applies to it.";
        if (!texture || texture->getPath(0) != delta.path || texture->getId() != delta.id) return changed;
        // (the file the terrain had is bound again, whatever it holds now: a redo takes its own copy)
        if (ownMaps && ownMaps->isUndone() && ownMaps->moved(delta.map)) continue;
        if (TextureDataPool::generation(delta.id) != delta.generation) return changed;
        if (texture->empty() || texture->isFramebuffer() || !texture->hasData()) return changed;
        TextureData& data = texture->getData();
        if (data.getWidth() != delta.bounds.w || data.getHeight() != delta.bounds.h || data.getChannels() != delta.channels ||
            data.getColorFormat() != delta.colorFormat || !data.getData()) {
            return changed;
        }
    }
    return std::string();
}

std::string editor::TerrainMapDeltaCmd::undoRefusal() const {
    const std::string why = Command::undoRefusal();
    return why.empty() ? refusal() : why;
}

std::string editor::TerrainMapDeltaCmd::redoRefusal() const {
    const std::string why = Command::redoRefusal();
    return why.empty() ? refusal() : why;
}

void editor::TerrainMapDeltaCmd::onStore(const std::function<void(terraincore::TerrainMapStore&)>& run) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;
    if (!terrain) return;
    EditorTerrainStore store(project, sceneId, sceneProject->scene, entity, *terrain);
    run(store);
}

bool editor::TerrainMapDeltaCmd::applyXor(bool makesTiles) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;
    if (!terrain) return true;

    EditorTerrainStore store(project, sceneId, sceneProject->scene, entity, *terrain);
    if (makesTiles) {
        // before the first texel, so an edit of several maps is refused whole
        std::vector<terraincore::MapId> ids;
        for (const MapDelta& delta : maps) ids.push_back(delta.map);
        if (!store.moveToOwnFiles(ids, lastError)) return false;
        if (!terrain->world) {
            addUndoHook(store.takeUndoHook());
            noteBindings();
        }
    }
    // T4 R29, R30: the first application of an overlay's bytes makes the World's tiles it reaches;
    // replaying them never does, as the store's hook puts back the ones it made
    std::optional<TerrainWorldAutoAddPause> pause;
    if (!makesTiles) pause.emplace(*terrain);
    std::vector<uint8_t> xored;
    std::vector<uint8_t> current;
    std::vector<std::pair<const MapDelta*, const Tile*>> written;
    for (const MapDelta& delta : maps) {
        // (a World's maps have no texture: their stored texels say it)
        const int stride = terrain->world ? bytesPerTexel(store.format(delta.map))
                                          : delta.channels * TextureData::getBytesPerChannel(delta.colorFormat);
        for (const Tile& tile : delta.tiles) {
            const terraincore::TexelRect rect = deltaTileRect(tile.x, tile.y, delta.bounds);
            const size_t bytes = static_cast<size_t>(rect.area()) * stride;
            xored.resize(bytes);
            current.resize(bytes);
            if (!unpackTerrainBytes(tile.bytes, xored) || !store.readBytes(delta.map, rect, current)) continue;
            for (size_t i = 0; i < bytes; i++) {
                current[i] ^= xored[i];
            }
            const terraincore::WriteResult wrote = store.writeBytes(delta.map, rect, current);
            if (makesTiles && terrain->world && !wrote.ok) {
                // ops that fit the World one by one and not together: none of the edit stays
                lastError = "The Terrain World refused the edit: " + wrote.error + ". Nothing was changed.";
                // (the refused write can have reached a part of its texels)
                for (size_t i = 0; i < bytes; i++) current[i] ^= xored[i];
                store.writeBytes(delta.map, rect, current);
                for (auto it = written.rbegin(); it != written.rend(); ++it) {
                    const auto& [done, doneTile] = *it;
                    const terraincore::TexelRect doneRect = deltaTileRect(doneTile->x, doneTile->y, done->bounds);
                    const size_t doneBytes = static_cast<size_t>(doneRect.area()) * bytesPerTexel(store.format(done->map));
                    xored.resize(doneBytes);
                    current.resize(doneBytes);
                    if (!unpackTerrainBytes(doneTile->bytes, xored) || !store.readBytes(done->map, doneRect, current)) continue;
                    for (size_t i = 0; i < doneBytes; i++) current[i] ^= xored[i];
                    store.writeBytes(done->map, doneRect, current);
                }
                if (std::unique_ptr<terraincore::TerrainStoreUndoHook> hook = store.takeUndoHook()) hook->undo(store);
                return false;
            }
            written.emplace_back(&delta, &tile);
        }
    }
    if (makesTiles) {
        if (std::unique_ptr<terraincore::TerrainStoreUndoHook> hook = store.takeUndoHook()) undoHooks.push_back(std::move(hook));
    }
    return true;
}

bool editor::TerrainMapDeltaCmd::execute() {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (!sceneProject) return false;
    lastError.clear();
    wasModified = sceneProject->isModified;
    if (applied) {
        // the map already holds it: only the next redo has work to do
        applied = false;
    } else {
        if (ownMaps) {
            if (!ownMaps->redo(lastError)) {
                sceneProject->isModified = wasModified;
                return false;
            }
            noteBindings();
        }
        onStore([&](terraincore::TerrainMapStore& store) {
            for (const auto& edit : largeEdits) edit->redo(store);
        });
        // the hooks of this step so far: one the first application adds has nothing to redo yet
        const std::vector<std::shared_ptr<terraincore::TerrainStoreUndoHook>> hooks = undoHooks;
        if (!applyXor(!replayed)) {
            sceneProject->isModified = wasModified;
            if (firstError) *firstError = lastError;
            return false;
        }
        onStore([&](terraincore::TerrainMapStore& store) {
            for (const auto& hook : hooks) hook->redo(store);
        });
    }
    replayed = true;
    firstError = nullptr;
    // Painting writes the map's file, an asset like Unity's TerrainData: no override, and every
    // terrain on that file follows (R41)
    sceneProject->isModified = true;
    return true;
}

void editor::TerrainMapDeltaCmd::undo() {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (!sceneProject) return;
    onStore([&](terraincore::TerrainMapStore& store) {
        for (auto it = undoHooks.rbegin(); it != undoHooks.rend(); ++it) (*it)->undo(store);
    });
    applyXor(false);
    onStore([&](terraincore::TerrainMapStore& store) {
        for (auto it = largeEdits.rbegin(); it != largeEdits.rend(); ++it) (*it)->undo(store);
        if (ownMaps) ownMaps->undo(store);
    });
    if (ownMaps) noteBindings();
    sceneProject->isModified = wasModified;
}

std::vector<editor::Command::Touched> editor::TerrainMapDeltaCmd::touchedPaths(bool) const {
    std::vector<Touched> touched;
    if (!project) return touched;
    for (const MapDelta& delta : maps) {
        // (of a map that moved, its own file: the one it had is only bound)
        if (!delta.path.empty() && !(ownMaps && ownMaps->moved(delta.map))) touched.push_back({project->resolveAssetPath(delta.path), false});
    }
    if (ownMaps) {
        for (Touched& path : ownMaps->touchedPaths(false)) touched.push_back(std::move(path));
    }
    return touched;
}

std::vector<editor::StepFile> editor::TerrainMapDeltaCmd::stepFiles(bool) const {
    std::vector<StepFile> files;
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainWorldSystem* system = sceneProject && sceneProject->scene ? sceneProject->scene->findSystem<TerrainWorldSystem>().get() : nullptr;
    TerrainWorldRuntime* world = system ? system->getRuntime(entity) : nullptr;
    const auto* source = world && world->started() && !world->playing() ? dynamic_cast<const EditorWorldSource*>(&world->source()) : nullptr;
    if (!source) return files;
    for (const terraincore::WorldTileInfo& tile : world->manifest().tiles) {
        if (!reachesTile(world->store(), tile.coord) || !worldTileHasOthersChange(*world, *source, tile.coord)) continue;
        StepFile file;
        file.path = source->folder() / terrainWorldTileName(tile.coord);
        file.changed = true;
        files.push_back(std::move(file));
    }
    return files;
}

bool editor::TerrainMapDeltaCmd::reachesTile(const terraincore::TiledMapStore& world, terraincore::TileCoord coord) const {
    for (const MapDelta& delta : maps) {
        const terraincore::TexelRect held = world.tileRect(delta.map, coord);
        // (a height's gutter holds its neighbours' samples)
        const terraincore::TexelRect reach{held.x - 1, held.y - 1, held.w + 2, held.h + 2};
        for (const Tile& tile : delta.tiles) {
            if (!intersect(deltaTileRect(tile.x, tile.y, delta.bounds), reach).empty()) return true;
        }
    }
    // (a stroke that ended where it began holds the tiles it made and no delta)
    return std::any_of(undoHooks.begin(), undoHooks.end(), [&](const auto& hook) {
        const std::span<const terraincore::TileCoord> made = hook->madeTiles();
        return std::find(made.begin(), made.end(), coord) != made.end();
    });
}

void editor::TerrainStepSamples::add(terraincore::MapId map, int x, int y) {
    blocks[{static_cast<int>(map.kind), map.index, x >> 6, y >> 6}].set(static_cast<size_t>((y & 63) * 64 + (x & 63)));
}

bool editor::TerrainStepSamples::holds(terraincore::MapId map, int x, int y) const {
    const auto it = blocks.find({static_cast<int>(map.kind), map.index, x >> 6, y >> 6});
    return it != blocks.end() && it->second.test(static_cast<size_t>((y & 63) * 64 + (x & 63)));
}

bool editor::TerrainStepSamples::reaches(terraincore::MapKind kind, const terraincore::TexelRect& rect) const {
    for (const auto& [key, samples] : blocks) {
        if (std::get<0>(key) != static_cast<int>(kind)) continue;
        const int left = std::get<2>(key) * 64;
        const int top = std::get<3>(key) * 64;
        const terraincore::TexelRect common = intersect(terraincore::TexelRect{left, top, 64, 64}, rect);
        for (int y = common.y; y < common.bottom(); y++) {
            for (int x = common.x; x < common.right(); x++) {
                if (samples.test(static_cast<size_t>((y - top) * 64 + (x - left)))) return true;
            }
        }
    }
    return false;
}

void editor::TerrainMapDeltaCmd::forEachSample(const terraincore::TiledMapStore& world, const std::function<bool(terraincore::MapId, int, int)>& visit) const {
    std::vector<uint8_t> xored;
    for (const MapDelta& delta : maps) {
        const size_t stride = static_cast<size_t>(bytesPerTexel(world.format(delta.map)));
        for (const Tile& tile : delta.tiles) {
            const terraincore::TexelRect rect = deltaTileRect(tile.x, tile.y, delta.bounds);
            xored.resize(static_cast<size_t>(rect.area()) * stride);
            if (!unpackTerrainBytes(tile.bytes, xored)) continue;
            for (size_t i = 0; i < static_cast<size_t>(rect.area()); i++) {
                const auto first = xored.begin() + static_cast<std::ptrdiff_t>(i * stride);
                if (std::all_of(first, first + static_cast<std::ptrdiff_t>(stride), [](uint8_t byte) { return byte == 0; })) continue;
                const int column = static_cast<int>(i % static_cast<size_t>(rect.w));
                const int row = static_cast<int>(i / static_cast<size_t>(rect.w));
                if (!visit(delta.map, rect.x + column, rect.y + row)) return;
            }
        }
    }
}

void editor::TerrainMapDeltaCmd::addSamples(const terraincore::TiledMapStore& world, TerrainStepSamples& samples) const {
    forEachSample(world, [&samples](terraincore::MapId map, int x, int y) {
        samples.add(map, x, y);
        return true;
    });
    for (const auto& hook : undoHooks) {
        for (const terraincore::TileCoord tile : hook->madeTiles()) samples.addTile(tile);
    }
}

bool editor::TerrainMapDeltaCmd::sharesSamples(const terraincore::TiledMapStore& world, const TerrainStepSamples& samples) const {
    if (samples.empty()) return false;
    for (const terraincore::TileCoord tile : samples.tiles()) {
        if (reachesTile(world, tile)) return true;
    }
    for (const auto& hook : undoHooks) {
        for (const terraincore::TileCoord tile : hook->madeTiles()) {
            for (const terraincore::MapKind kind : {terraincore::MapKind::Height, terraincore::MapKind::Blend, terraincore::MapKind::Hole, terraincore::MapKind::Density}) {
                if (samples.reaches(kind, world.tileRect(terraincore::MapId{kind, 0}, tile))) return true;
            }
        }
    }
    bool shares = false;
    forEachSample(world, [&](terraincore::MapId map, int x, int y) {
        shares = samples.holds(map, x, y);
        return !shares;
    });
    return shares;
}

std::string editor::TerrainMapDeltaCmd::describe() const {
    std::string action = verb;
    if (action.empty()) {
        const terraincore::MapKind kind = maps.empty() ? terraincore::MapKind::Height : maps.front().map.kind;
        action = kind == terraincore::MapKind::Blend ? "Paint Terrain" : (kind == terraincore::MapKind::Density ? "Paint Details" : "Sculpt Terrain");
    }
    return action + " (" + CommandNames::entity(project, sceneId, nameEntity) + ")";
}

size_t editor::TerrainMapDeltaCmd::memoryBytes() const {
    size_t bytes = sizeof(*this) + verb.capacity() + maps.capacity() * sizeof(MapDelta);
    for (const MapDelta& delta : maps) {
        bytes += delta.path.capacity() + delta.id.capacity() + delta.tiles.capacity() * sizeof(Tile);
        for (const Tile& tile : delta.tiles) {
            bytes += tile.bytes.capacity();
        }
    }
    if (ownMaps) bytes += ownMaps->memoryBytes();
    return bytes;
}

size_t editor::TerrainMapDeltaCmd::tileCount() const {
    size_t count = 0;
    for (const MapDelta& delta : maps) {
        count += delta.tiles.size();
    }
    return count;
}

size_t editor::TerrainMapDeltaCmd::rawTileCount() const {
    size_t count = 0;
    for (const MapDelta& delta : maps) {
        const int stride = delta.channels * TextureData::getBytesPerChannel(delta.colorFormat);
        for (const Tile& tile : delta.tiles) {
            if (tile.bytes.size() == static_cast<size_t>(deltaTileRect(tile.x, tile.y, delta.bounds).area()) * stride) count++;
        }
    }
    return count;
}
