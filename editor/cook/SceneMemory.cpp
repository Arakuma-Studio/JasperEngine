// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "SceneMemory.h"

#include <algorithm>
#include <set>
#include <unordered_map>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    constexpr const char* kTextureMemory = "textures";
    constexpr const char* kWorldMemory = "terrain_world";
    constexpr const char* kVoxelMemory = "voxels";

    std::string sceneMemoryPercent(const BuildReportSceneMemory& row) {
        return std::to_string(row.bytes * 100 / std::max<uint64_t>(row.limitBytes, 1)) + "%";
    }

}

std::vector<BuildReportSceneMemory> jasperengine::editor::sceneMemoryRows(const std::vector<ReachEdge>& edges, const std::vector<std::string>& scenes,
                                                                          const AssetMemory& memory, const AssetMemoryLimits& limits) {
    std::vector<BuildReportSceneMemory> rows;
    if (memory.empty()) return rows;
    const std::set<std::string> sceneSet(scenes.begin(), scenes.end());
    std::unordered_map<std::string, std::vector<const ReachEdge*>> from;
    for (const ReachEdge& edge : edges) from[edge.from].push_back(&edge);

    for (const std::string& scene : sceneSet) {
        std::set<std::string> reached = {scene};
        std::vector<std::string> queue = {scene};
        while (!queue.empty()) {
            const std::string asset = std::move(queue.back());
            queue.pop_back();
            const auto out = from.find(asset);
            if (out == from.end()) continue;
            for (const ReachEdge* edge : out->second) {
                if (edge->to.empty() || (sceneSet.count(edge->to) && edge->kind != "child_scene")) continue;
                if (reached.insert(edge->to).second) queue.push_back(edge->to);
            }
        }

        BuildReportSceneMemory textures{scene, kTextureMemory, "", 0, limits.textures};
        BuildReportSceneMemory world{scene, kWorldMemory, "", 0, 0};
        BuildReportSceneMemory voxels{scene, kVoxelMemory, "", 0, limits.voxels};
        uint64_t largestTexture = 0, largestVolume = 0;
        for (const std::string& asset : reached) {
            if (const auto it = memory.textures.find(asset); it != memory.textures.end()) {
                textures.bytes += it->second;
                if (it->second > largestTexture) {
                    largestTexture = it->second;
                    textures.largest = asset;
                }
            }
            if (const auto it = memory.voxels.find(asset); it != memory.voxels.end()) {
                voxels.bytes += it->second;
                if (it->second > largestVolume) {
                    largestVolume = it->second;
                    voxels.largest = asset;
                }
            }
            // each world has a limit to itself: the row is the one nearest to its own
            if (const auto it = memory.worlds.find(asset); it != memory.worlds.end()) {
                const AssetMemory::World& w = it->second;
                if (!world.limitBytes || static_cast<double>(w.nearBytes) * static_cast<double>(world.limitBytes) >
                                         static_cast<double>(world.bytes) * static_cast<double>(w.limitBytes)) {
                    world.bytes = w.nearBytes;
                    world.limitBytes = w.limitBytes;
                    world.largest = asset;
                }
            }
        }
        for (const BuildReportSceneMemory* row : {&textures, &world, &voxels}) {
            if (row->bytes && row->limitBytes) rows.push_back(*row);
        }
    }
    return rows;
}

const char* jasperengine::editor::sceneMemoryWarningCode(const BuildReportSceneMemory& row) {
    return row.kind == kTextureMemory ? "W-TEXTURE-MEMORY" : row.kind == kWorldMemory ? "W-TERRAIN-WORLD-MEMORY" : "W-VOXEL-MEMORY";
}

std::string jasperengine::editor::sceneMemoryWarning(const BuildReportSceneMemory& row, const std::string& platformName) {
    if (!row.isNearLimit()) return std::string();
    const bool over = row.overBytes() > 0;
    const std::string sizes = BuildReport::formatBytes(row.bytes) + " of the " + BuildReport::formatBytes(row.limitBytes) + " " + platformName;
    if (row.kind == kTextureMemory) {
        return "Scene " + row.scene + ": its textures need " + sizes + " gives textures (" + sceneMemoryPercent(row) + "). " +
               (over ? "The game shows some of them less sharp. " : "Over the limit, the game shows some of them less sharp. ") +
               "The largest is " + row.largest + ". Lower its Max Size, or raise Project Settings > Texture > Memory Budget.";
    }
    if (row.kind == kWorldMemory) {
        return "Scene " + row.scene + ": the ground near the camera of " + row.largest + " needs " + sizes + " gives a Terrain World (" +
               sceneMemoryPercent(row) + "). " +
               (over ? "Some near tiles keep the far, less detailed ground. " : "Over the limit, some near tiles keep the far, less detailed ground. ") +
               "Use smaller tiles or fewer layers.";
    }
    return "Scene " + row.scene + ": its Voxel Volumes need " + sizes + " gives voxels (" + sceneMemoryPercent(row) + "). " +
           (over ? "Digging and building in them is refused. " : "Over the limit, digging and building in them is refused. ") +
           "The largest is " + row.largest + ". Make it smaller, or discard modified blocks.";
}
