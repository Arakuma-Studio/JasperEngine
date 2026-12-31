// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What each shipped scene needs of the memory a target gives textures, Terrain Worlds and voxels. A phone
// or a browser gives much less than this computer, and a game over a limit does not stop: textures that
// can lose their sharpest levels do and the others go over it, near ground keeps its far version, digging
// is refused. So the export says which scene, how much and what happens: a note from 80% of a limit, a
// warning over it (docs/device-tiers.md).

#include "BuildReport.h"
#include "Reachability.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace jasperengine::editor {

    struct TextureCookRecord;

    // What the cooks measured, by asset key (relative to the assets root)
    struct AssetMemory {
        struct Texture {
            uint64_t bytes = 0;         // on the target's GPU, at the project's Texture Quality there
            uint64_t leastBytes = 0;    // at the fewest levels the memory limit may leave it
            Texture& operator+=(const Texture& o) {
                bytes += o.bytes;
                leastBytes += o.leastBytes;
                return *this;
            }
        };
        struct World {
            uint64_t nearBytes = 0;     // the tiles around the camera in full detail, with the layers and holes they have
            uint64_t limitBytes = 0;    // its own: larger tiles get more (terraincore::fitWorldBudget)
        };
        std::map<std::string, Texture> textures;    // the cooked ones: the limit counts no other
        std::map<std::string, World> worlds;
        std::map<std::string, uint64_t> voxels;     // loaded; without the volumes the game refuses to load
        bool empty() const { return textures.empty() && worlds.empty() && voxels.empty(); }
        void clear() { *this = AssetMemory(); }
    };

    struct AssetMemoryLimits {
        uint64_t textures = 0;          // 0: no limit
        uint64_t voxels = 0;            // every volume's together
    };

    // As the game's pool counts it (TextureDataPool::rebalanceBudget): Texture Quality and the limit take the
    // sharpest levels of a streamable texture only, and never its last one
    AssetMemory::Texture textureMemoryOf(const TextureCookRecord& record, int textureQuality);

    // A row for each scene and kind of memory it uses and the target limits, the nearest its limit first. A
    // scene's child scenes load with it and count; a scene it only names (the next level) does not, nor does
    // what a script loads by a name it builds.
    std::vector<BuildReportSceneMemory> sceneMemoryRows(const std::vector<ReachEdge>& edges, const std::vector<std::string>& scenes,
                                                        const AssetMemory& memory, const AssetMemoryLimits& limits);

    // What the row means for the game; "" below 80% of the limit
    std::string sceneMemoryText(const BuildReportSceneMemory& row, const std::string& platformName);

    struct SceneMemoryNotice {
        std::string code;       // a warning's; "" a note: every scene fits, so no build stops on it
        std::string text;
    };
    // The export's, one for each kind of memory some scene is near the limit of: the first of `rows`, and
    // how many other scenes are near or over it
    std::vector<SceneMemoryNotice> sceneMemoryNotices(const std::vector<BuildReportSceneMemory>& rows, const std::string& platformName);

}
