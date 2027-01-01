// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The GPU of the device a game ran on, read from the lines every player logs as it starts
// (docs/specs/S108-shader-cost.md R46): "Graphics: gles3; OpenGL ES 3.2; Mali-G57 MC2" and "Device tier: ...".

#include <string>

namespace jasperengine::editor::platform {

    class DeviceGpu {
    public:
        // as the driver names it: "Mali-G57 MC2"; "" before the game logged it
        const std::string& name() const { return gpuName; }
        // low, medium, high, ultra: what the game plays at (a forced tier, else the detected one); "" before it is logged
        const std::string& tier() const { return tierName; }

        // one line of the run's log, in order
        void read(const std::string& line);

    private:
        std::string gpuName, tierName;
        int tierRank = 0;     // 1 detected, 2 forced by the project, 3 set by the game or --device-tier
    };

}
