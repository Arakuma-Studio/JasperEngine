// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// malioc as the service uses it (docs/specs/S108-shader-cost.md R13): the seam where a test puts a fake one. Every call
// may run a process: never on the main thread.

#include "jobs/Primitives.h"
#include "shadercost/ShaderCostTypes.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    struct ToolInstall {
        std::filesystem::path executable;   // absolute
        std::string source;                 // MaliocLocator.h
        std::string version;                // "2026.7.0"
        std::string build;                  // "39474b"
    };

    // Where to look: what the main thread knows when it asks
    struct ToolSearch {
        std::string preferencePath;             // Preferences > External Tools ("" = unset)
        std::filesystem::path projectDir;       // nothing in it ever runs ("" = no project)
    };

    struct ToolDetection {
        std::optional<ToolInstall> install;
        bool disabled = false;              // JASPER_MALIOC=""
        std::string problem;                // why there is no install
        std::string preferenceProblem;      // why the path in Preferences does not work, also when another install does
        std::vector<std::string> searched;  // every place looked at, in order
    };

    class ShaderCostProvider {
    public:
        virtual ~ShaderCostProvider() = default;

        // Looks for the tool now: nothing is remembered between calls
        virtual ToolDetection find(const ToolSearch& search) = 0;
        // The GPUs `install` can measure, by the tool's own names
        virtual bool listGpus(const ToolInstall& install, std::vector<std::string>& gpus, CostError& error) = 0;
        // Measures one stage's GLSL ES on one of listGpus' names. False with the error when there is no cost.
        virtual bool analyze(const ToolInstall& install, CostStage stage, const std::string& source, const std::string& gpu,
                             const jobs::CancelToken* cancel, ShaderStageCost& cost, CostError& error) = 0;
    };

}
