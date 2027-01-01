// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainOpsUndo.h"
#include "component/TerrainComponent.h"
#include "component/TerrainWorldComponent.h"

#include "Project.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/TerrainMapDeltaCmd.h"
#include "command/type/TerrainTextureEditCmd.h"
#include "terrain/EditorTerrainStore.h"
#include "terrain/OverlayMapStore.h"
#include "terrainworld/TerrainWorldEditor.h"
#include "util/TerrainMapUtils.h"
#include "texture/TextureData.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <system_error>

using namespace jasperengine;
using namespace jasperengine::editor;
using terraincore::MapId;
using terraincore::MapKind;

namespace {
    std::string kindName(MapId map) {
        return map.kind == MapKind::Height ? "height" : map.kind == MapKind::Hole ? "hole" : map.kind == MapKind::Blend ? "blend" : "density";
    }

    // R69: past this many expected texels a call is a job (DC14)
    constexpr int64_t JOB_TEXELS = 4 * 1024 * 1024;

    // The height map texels each op's shape box covers, summed: what the ops' kernels will visit
    int64_t expectedTexels(TerrainComponent& terrain, const std::vector<terraincore::Op>& ops) {
        if (!terrain.heightMap.hasData() || terrain.terrainSize <= 0.0f) return 0;
        const double texels = static_cast<double>(terrain.heightMap.getData().getWidth()) * terrain.heightMap.getData().getHeight();
        const float half = terrain.terrainSize * 0.5f;
        double total = 0.0;
        for (const terraincore::Op& op : ops) {
            const terraincore::Shape& shape = op.shape;
            float minX = -half, minZ = -half, maxX = half, maxZ = half;
            switch (shape.type) {
                case terraincore::ShapeType::Circle:
                    minX = shape.center.x - shape.radius; maxX = shape.center.x + shape.radius;
                    minZ = shape.center.y - shape.radius; maxZ = shape.center.y + shape.radius;
                    break;
                case terraincore::ShapeType::Rect:
                    minX = shape.min.x; maxX = shape.max.x; minZ = shape.min.y; maxZ = shape.max.y;
                    break;
                case terraincore::ShapeType::Mask:
                    minX = shape.center.x - shape.size.x * 0.5f; maxX = shape.center.x + shape.size.x * 0.5f;
                    minZ = shape.center.y - shape.size.y * 0.5f; maxZ = shape.center.y + shape.size.y * 0.5f;
                    break;
                case terraincore::ShapeType::Polyline:
                case terraincore::ShapeType::Stroke:
                    if (!shape.points.empty()) {
                        minX = maxX = shape.points[0].x;
                        minZ = maxZ = shape.points[0].y;
                        for (const Vector2& p : shape.points) {
                            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
                            minZ = std::min(minZ, p.y); maxZ = std::max(maxZ, p.y);
                        }
                        minX -= shape.radius; maxX += shape.radius; minZ -= shape.radius; maxZ += shape.radius;
                    }
                    break;
                case terraincore::ShapeType::All:
                    break;
            }
            const double w = std::max(0.0f, std::min(maxX, half) - std::max(minX, -half));
            const double d = std::max(0.0f, std::min(maxZ, half) - std::max(minZ, -half));
            // iterative kernels visit the box once per pass
            const int passes = std::max(1, std::max(op.iterations, 1));
            total += texels * (w * d) / (static_cast<double>(terrain.terrainSize) * terrain.terrainSize) * passes;
        }
        return static_cast<int64_t>(total);
    }
}

bool editor::terrainOpsNeedJob(SceneProject* scene, Entity entity, const std::vector<terraincore::Op>& ops) {
    if (scene->scene->findComponent<TerrainWorldComponent>(entity)) return false;
    return expectedTexels(scene->scene->getComponent<TerrainComponent>(entity), ops) > JOB_TEXELS;
}

bool editor::canMakeTerrainMap(Project* project, SceneProject* scene, Entity entity, MapId map, std::string& error) {
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(entity);
    const Texture* texture = terrainMapTexture(terrain, map);
    const std::string path = texture ? texture->getPath(0) : std::string();
    if (path.empty()) return true;
    // (a World's maps are its tiles', whatever image is left in its component; a map that was read is one
    // Generate replaces at another size)
    const EditorTerrainStore store(project, scene->id, scene->scene, entity, terrain);
    if (store.sparse() || store.format(map).exists) return true;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(project->resolveAssetPath(path), ec)) return true;
    error = "The terrain's " + kindName(map) + " map " + path + " could not be read: nothing was changed. The Console says why.";
    return false;
}

bool editor::makeTerrainBlankMap(Project* project, SceneProject* scene, Entity entity, MapId map, const terraincore::MapFormat& format, TerrainMadeMap& made,
                                 std::string& error) {
    made.map = map;
    made.ref = TerrainMapUtils::refOfMap(map);
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(entity);
    TerrainMapUtils::ensureMapSlot(terrain, made.ref);
    Texture* texture = TerrainMapUtils::findTexture(terrain, made.ref);
    error = "The " + kindName(map) + " map could not be made.";
    if (!texture) return false;
    if (!canMakeTerrainMap(project, scene, entity, map, error)) return false;
    made.before = TerrainMapUtils::captureSnapshot(project, *texture, true);
    TerrainMapSnapshot& blank = made.blank;
    blank.empty = false;
    blank.path = TerrainMapUtils::makeEditableTexturePath(project, scene->id, entity, made.ref);
    blank.id = blank.path;
    blank.colorFormat = TerrainMapUtils::expectedFormat(made.ref.target);
    blank.channels = TerrainMapUtils::expectedChannels(made.ref.target);
    blank.width = format.bounds.w;
    blank.height = format.bounds.h;
    // a height map's texels are 16-bit
    const size_t texels = static_cast<size_t>(blank.width) * blank.height;
    blank.pixels.assign(texels * blank.channels * TextureData::getBytesPerChannel(blank.colorFormat), map.kind == MapKind::Hole ? 255 : 0);
    if (blank.channels == 4) {
        for (size_t i = 3; i < blank.pixels.size(); i += 4) blank.pixels[i] = 255;
    }
    // made at once so the edit has a map to write; the step that keeps it comes after it
    TerrainTextureEditCmd making(project, scene->id, entity, made.ref, made.before, made.blank);
    if (!making.execute()) return false;
    error.clear();
    return true;
}

bool editor::keepTerrainMadeMap(Project* project, SceneProject* scene, Entity entity, const TerrainMadeMap& made,
                                const terraincore::TerrainMapStore& edited, const std::string& stepName, std::string& error) {
    TerrainMapSnapshot after = made.blank;
    if (!edited.readBytes(made.map, terraincore::TexelRect{0, 0, after.width, after.height}, after.pixels)) {
        error = "A new map could not be read back.";
        return false;
    }
    Command* command = new TerrainTextureEditCmd(project, scene->id, entity, made.ref, made.before, std::move(after), stepName);
    command->setNoMerge();
    if (!CommandHandle::get(scene->id)->addCommand(command)) {
        error = "A new map could not be made.";
        return false;
    }
    return true;
}

bool editor::ensureTerrainWorldMap(terraincore::TerrainMapStore& store, MapId map, std::string& error) {
    if (store.format(map).exists) return true;
    const terraincore::WriteResult made = store.createMap(map, terraincore::MapFormat(), map.kind == MapKind::Hole ? 1.0f : 0.0f);
    if (!made.ok) error = made.error;
    return made.ok;
}

terraincore::TerrainOpResult editor::previewTerrainOps(Project* project, SceneProject* scene, Entity entity, const std::vector<terraincore::Op>& ops,
                                                   const terraincore::OpOptions& options) {
    // a World that is not running has no tiles to edit, and the images in its component are not its maps
    terraincore::TerrainOpResult refused;
    if (scene->scene->findComponent<TerrainWorldComponent>(entity) && !terrainWorldRuntimeOf(scene->scene, entity, refused.error)) return refused;
    EditorTerrainStore store(project, scene->id, scene->scene, entity, scene->scene->getComponent<TerrainComponent>(entity));
    terraincore::OpOptions dry = options;
    dry.dryRun = true;
    return terraincore::applyOps(store, ops, dry);
}

bool editor::applyTerrainOpsWithUndo(Project* project, SceneProject* scene, Entity entity, const std::vector<terraincore::Op>& ops,
                                     const terraincore::OpOptions& options, const terraincore::TerrainOpResult& preview, const std::string& stepName,
                                     terraincore::TerrainOpResult& reported, std::string& error) {
    CommandHistory* history = CommandHandle::get(scene->id);
    Scene* engineScene = scene->scene;

    for (const MapId& map : preview.createdMaps) {
        if (!canMakeTerrainMap(project, scene, entity, map, error)) return false;
    }
    std::vector<TerrainMadeMap> made;
    std::vector<MapId> madeIds;
    for (const MapId& map : preview.createdMaps) {
        EditorTerrainStore store(project, scene->id, engineScene, entity, engineScene->getComponent<TerrainComponent>(entity));
        if (store.sparse()) {
            if (!ensureTerrainWorldMap(store, map, error)) return false;
            continue;
        }
        terraincore::MapFormat format = store.format(MapId{MapKind::Height, 0});
        if (options.newMapResolution > 0) format.bounds = terraincore::TexelRect{0, 0, options.newMapResolution, options.newMapResolution};
        made.emplace_back();
        if (!makeTerrainBlankMap(project, scene, entity, map, format, made.back(), error)) return false;
        madeIds.push_back(map);
    }

    // the last fill keeps the hole map here; its removal is a structural step of its own
    const bool removesHoles = std::find(preview.removedMaps.begin(), preview.removedMaps.end(), MapId{MapKind::Hole, 0}) != preview.removedMaps.end();
    EditorTerrainStore writer(project, scene->id, engineScene, entity, engineScene->getComponent<TerrainComponent>(entity));
    writer.setKeepsMaps(true);
    terraincore::OverlayMapStore overlay(writer);
    terraincore::OpOptions inPlace = options;
    inPlace.inPlace = true;
    const terraincore::TerrainOpResult result = terraincore::applyOps(overlay, ops, inPlace);
    if (!result.ok) {
        error = result.error;
        return false;
    }
    reported = preview;
    reported.dryRun = false;
    reported.undoHooks = result.undoHooks;

    // a made map's step holds its final pixels: its undo takes the map away, its redo brings it back
    // whole, and the delta below carries only the maps that were there
    for (const TerrainMadeMap& map : made) {
        if (!keepTerrainMadeMap(project, scene, entity, map, overlay, stepName, error)) return false;
    }

    auto delta = std::make_unique<TerrainMapDeltaCmd>(project, scene->id, entity, entity, overlay, false, stepName, madeIds);
    for (const auto& hook : result.undoHooks) delta->addUndoHook(hook);
    if (!delta->empty() && !TerrainMapDeltaCmd::record(*history, std::move(delta), error)) return false;
    overlay.discard();

    if (removesHoles) {
        Texture* holes = TerrainMapUtils::findTexture(engineScene->getComponent<TerrainComponent>(entity), TerrainMapRef(TerrainMapTarget::HoleMap));
        if (holes && !holes->empty()) {
            TerrainMapSnapshot before = TerrainMapUtils::captureSnapshot(project, *holes, true);
            Command* removal = new TerrainTextureEditCmd(project, scene->id, entity, TerrainMapRef(TerrainMapTarget::HoleMap), std::move(before),
                                                         TerrainMapSnapshot(), stepName);
            removal->setNoMerge();
            history->addCommand(removal);
        }
    }
    return true;
}

std::shared_ptr<editor::TerrainOpsSnapshot> editor::snapshotTerrainMaps(Project* project, SceneProject* scene, Entity entity) {
    TerrainComponent& terrain = scene->scene->getComponent<TerrainComponent>(entity);
    EditorTerrainStore live(project, scene->id, scene->scene, entity, terrain);
    if (live.sparse()) return nullptr;
    auto snapshot = std::make_shared<TerrainOpsSnapshot>();
    snapshot->store = std::make_unique<terraincore::RawMapStore>(terrain.terrainSize, terrain.maxHeight);
    std::vector<MapId> maps = {MapId{MapKind::Height, 0}, MapId{MapKind::Hole, 0}};
    for (size_t i = 0; i < terrain.blendMaps.size(); i++) maps.push_back(MapId{MapKind::Blend, static_cast<int>(i)});
    for (size_t i = 0; i < terrain.foliageLayers.size(); i++) maps.push_back(MapId{MapKind::Density, static_cast<int>(i)});
    for (const MapId& map : maps) {
        const terraincore::MapFormat format = live.format(map);
        if (!format.exists) continue;
        std::vector<uint8_t> bytes(static_cast<size_t>(format.bounds.area()) * terraincore::bytesPerTexel(format));
        if (!live.readBytes(map, format.bounds, bytes)) continue;
        snapshot->store->addMap(map, format.bounds.w, format.bounds.h, format.channels, format.bitsPerChannel, std::move(bytes));
        snapshot->hashes.emplace_back(map, terraincore::mapHash(live, map));
    }
    snapshot->overlay = std::make_unique<terraincore::OverlayMapStore>(*snapshot->store);
    return snapshot;
}

bool editor::commitTerrainOpsWithUndo(Project* project, SceneProject* scene, Entity entity, const TerrainOpsSnapshot& snapshot,
                                      const terraincore::TerrainOpResult& result, const std::string& stepName, std::string& error) {
    Scene* engineScene = scene && scene->scene ? scene->scene : nullptr;
    if (!engineScene || !engineScene->findComponent<TerrainComponent>(entity)) {
        error = "The terrain was removed while the job ran: nothing was applied.";
        return false;
    }
    {
        EditorTerrainStore live(project, scene->id, engineScene, entity, engineScene->getComponent<TerrainComponent>(entity));
        for (const auto& [map, hash] : snapshot.hashes) {
            if (!live.format(map).exists || terraincore::mapHash(live, map) != hash) {
                error = "The terrain changed while the job ran (" + kindName(map) +
                        " map): nothing was applied. Call edit_terrain again.";
                return false;
            }
        }
    }
    CommandHistory* history = CommandHandle::get(scene->id);
    // a map the ops made is one step holding its final pixels, as applyTerrainOpsWithUndo does
    for (const MapId& map : result.createdMaps) {
        const terraincore::MapFormat format = snapshot.overlay->format(map);
        TerrainMadeMap made;
        if (!makeTerrainBlankMap(project, scene, entity, map, format, made, error)) return false;
        if (!keepTerrainMadeMap(project, scene, entity, made, *snapshot.overlay, stepName, error)) return false;
    }
    // the live maps equal the copy, so the copy's before and after tiles are the live map's
    auto delta = std::make_unique<TerrainMapDeltaCmd>(project, scene->id, entity, entity, *snapshot.overlay, false, stepName, result.createdMaps);
    for (const auto& hook : result.undoHooks) delta->addUndoHook(hook);
    if (!delta->empty() && !TerrainMapDeltaCmd::record(*history, std::move(delta), error)) return false;
    if (std::find(result.removedMaps.begin(), result.removedMaps.end(), MapId{MapKind::Hole, 0}) != result.removedMaps.end()) {
        Texture* holes = TerrainMapUtils::findTexture(engineScene->getComponent<TerrainComponent>(entity), TerrainMapRef(TerrainMapTarget::HoleMap));
        if (holes && !holes->empty()) {
            TerrainMapSnapshot before = TerrainMapUtils::captureSnapshot(project, *holes, true);
            Command* removal = new TerrainTextureEditCmd(project, scene->id, entity, TerrainMapRef(TerrainMapTarget::HoleMap), std::move(before),
                                                         TerrainMapSnapshot(), stepName);
            removal->setNoMerge();
            history->addCommand(removal);
        }
    }
    return true;
}
