// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The results a project already has (docs/specs/S108-shader-cost.md R11): one small JSON file per GLSL ES text, stage,
// GPU and compiler version under <project>/.jasperengine/cache/shadercost/v1. The least recently used go first past
// the cap; a lost or damaged file only means one more run. Any thread.

#include "shadercost/ShaderCostTypes.h"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>

namespace jasperengine::editor::shadercost {

    struct ToolInstall;

    class ShaderCostCache {
    public:
        static constexpr uint64_t kCapBytes = uint64_t(64) << 20;

        // Another folder than the open one; "" (no project) closes it
        void open(const std::filesystem::path& directory, uint64_t capBytes = kCapBytes);

        static std::string key(CostStage stage, const std::string& source, const std::string& gpu, const ToolInstall& install);

        bool load(const std::string& key, ShaderStageCost& cost);   // true marks it as just used
        void store(const std::string& key, const ShaderStageCost& cost);

    private:
        void sweep();

        std::mutex mutex;
        std::filesystem::path directory;
        uint64_t cap = kCapBytes;
        uint64_t bytes = 0;
    };

}
