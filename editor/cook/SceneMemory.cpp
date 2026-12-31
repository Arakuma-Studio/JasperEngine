// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "SceneMemory.h"

#include "texture/TextureCookCache.h"
#include "texture/TextureData.h"
#include "texture/TextureFormat.h"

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

    double sceneMemoryShare(const BuildReportSceneMemory& row) {
        return static_cast<double>(row.bytes) / static_cast<double>(std::max<uint64_t>(row.limitBytes, 1));
    }

}

AssetMemory::Texture jasperengine::editor::textureMemoryOf(const TextureCookRecord& record, int textureQuality) {
    if (!(record.flags & TEXTURE_FLAG_STREAMABLE) || record.levels <= 1) return {record.gpuBytes, record.gpuBytes};
    // each level's share is that of its texels: close enough for block formats
    const auto texelsFrom = [&](int first) {
        double texels = 0.0;
        for (int level = first; level < record.levels; level++)
            texels += static_cast<double>(mipDimension(record.width, level)) * mipDimension(record.height, level);
        return texels;
    };
    const auto bytesFrom = [&](int first) {
        return first == 0 ? record.gpuBytes : static_cast<uint64_t>(static_cast<double>(record.gpuBytes) * texelsFrom(first) / texelsFrom(0));
    };
    constexpr int kSmallestSide = 64;   // the pool's kTextureTailSize
    const int shown = std::clamp(std::clamp(textureQuality, 0, 3), 0, record.levels - 1);
    int least = shown;
    while (least + 1 < record.levels && std::max(mipDimension(record.width, least + 1), mipDimension(record.height, least + 1)) >= kSmallestSide) least++;
    return {bytesFrom(shown), bytesFrom(least)};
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
                textures.bytes += it->second.bytes;
                textures.leastBytes += it->second.leastBytes;
                if (it->second.bytes > largestTexture) {
                    largestTexture = it->second.bytes;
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
    // (stable: scene order between equal shares)
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return sceneMemoryShare(a) > sceneMemoryShare(b); });
    return rows;
}

std::string jasperengine::editor::sceneMemoryText(const BuildReportSceneMemory& row, const std::string& platformName) {
    if (!row.isNearLimit()) return std::string();
    const bool over = row.overBytes() > 0;
    const std::string sizes = BuildReport::formatBytes(row.bytes) + " of the " + BuildReport::formatBytes(row.limitBytes) + " " + platformName;
    if (row.kind == kTextureMemory) {
        // what is left once the game has made smaller what it may
        const bool stays = over ? row.leastBytes > row.limitBytes : row.leastBytes >= row.limitBytes / 5 * 4;
        const std::string what = !stays ? (over ? "The game shows some of them less sharp. " : "Over the limit, the game shows some of them less sharp. ")
                                        : std::string(over ? "The game goes over the limit" : "With more, the game goes over the limit") +
                                              ": textures with no mip maps, with Read/Write on or Streamable off keep their size. ";
        return "Scene " + row.scene + ": its textures need " + sizes + " gives textures (" + sceneMemoryPercent(row) + "). " +
               what + "The largest is " + row.largest + ". Lower its Max Size, or raise Project Settings > Texture > Memory Budget.";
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

std::vector<SceneMemoryNotice> jasperengine::editor::sceneMemoryNotices(const std::vector<BuildReportSceneMemory>& rows, const std::string& platformName) {
    std::vector<SceneMemoryNotice> notices;
    // (a volume the game does not load at all is the cook's W-VOXEL-MEMORY)
    for (const auto& [kind, code] : {std::pair{kTextureMemory, "W-TEXTURE-MEMORY"}, std::pair{kWorldMemory, "W-TERRAIN-WORLD-MEMORY"}, std::pair{kVoxelMemory, "W-VOXEL-EDIT-MEMORY"}}) {
        const BuildReportSceneMemory* worst = nullptr;
        size_t others = 0;
        for (const BuildReportSceneMemory& row : rows) {
            if (row.kind != kind || !row.isNearLimit()) continue;
            if (!worst) worst = &row;
            else others++;
        }
        if (!worst) continue;
        std::string text = sceneMemoryText(*worst, platformName);
        if (others) text += " " + std::to_string(others) + (others == 1 ? " other scene is" : " other scenes are") + " near or over the limit too: Build Report > Device.";
        notices.push_back({worst->overBytes() > 0 ? code : "", std::move(text)});
    }
    return notices;
}
