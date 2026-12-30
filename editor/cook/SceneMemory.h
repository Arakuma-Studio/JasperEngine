// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What each shipped scene needs of the memory a target gives textures, Terrain Worlds and voxels. A phone
// or a browser gives much less than this computer, and a game over a limit does not stop: textures lose
// their sharpest levels, near ground keeps its far version, digging is refused. So the export
// says which scene, how much and what happens, from 80% of a limit (docs/device-tiers.md).

#include "BuildReport.h"
#include "Reachability.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace jasperengine::editor {

    // What the cooks measured, by asset key (relative to the assets root)
    struct AssetMemory {
        struct World {
            uint64_t nearBytes = 0;     // the tiles around the camera in full detail, with the layers and holes they have
            uint64_t limitBytes = 0;    // its own: larger tiles get more (terraincore::fitWorldBudget)
        };
        std::map<std::string, uint64_t> textures;   // on the target's GPU
        std::map<std::string, World> worlds;
        std::map<std::string, uint64_t> voxels;     // loaded
        bool empty() const { return textures.empty() && worlds.empty() && voxels.empty(); }
        void clear() { *this = AssetMemory(); }
    };

    struct AssetMemoryLimits {
        uint64_t textures = 0;          // 0: no limit
        uint64_t voxels = 0;            // every volume's together
    };

    // A row for each scene and kind of memory it uses and the target limits, in scene then kind order. A
    // scene's child scenes load with it and count; a scene it only names (the next level) does not, nor does
    // what a script loads by a name it builds.
    std::vector<BuildReportSceneMemory> sceneMemoryRows(const std::vector<ReachEdge>& edges, const std::vector<std::string>& scenes,
                                                        const AssetMemory& memory, const AssetMemoryLimits& limits);

    // The export warning's code and text; "" below 80% of the limit
    const char* sceneMemoryWarningCode(const BuildReportSceneMemory& row);
    std::string sceneMemoryWarning(const BuildReportSceneMemory& row, const std::string& platformName);

}
