// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Running Arm's Mali Offline Compiler and reading its reports (docs/specs/S108-shader-cost.md R8, R9). It gets GLSL ES
// the engine generated, on its standard input, and arguments the engine wrote; the only text from outside is a core's
// name, and only one malioc itself listed.

#include "shadercost/ShaderCostProvider.h"

#include <string>
#include <vector>

namespace jasperengine::editor::vcs {
    struct ProcessResult;
}

namespace jasperengine::editor::shadercost {

    class MaliocProvider : public ShaderCostProvider {
    public:
        ToolDetection find(const ToolSearch& search) override;
        bool listGpus(const ToolInstall& install, std::vector<std::string>& gpus, CostError& error) override;
        bool analyze(const ToolInstall& install, CostStage stage, const std::string& source, const std::string& gpu,
                     const jobs::CancelToken* cancel, ShaderStageCost& cost, CostError& error) override;
    };

    // The arguments of one measurement
    std::vector<std::string> maliocArguments(CostStage stage, const std::string& gpu);

    // What one run answered. False with an error, never a cost of zero, for a crash, a timeout, a usage error (text),
    // a compile error, a report cut short, of another schema, or of another core or stage than asked.
    bool readMaliocResult(const vcs::ProcessResult& result, CostStage stage, const std::string& gpu, ShaderStageCost& cost, CostError& error);
    // The cores of `malioc --list --format json` that compile OpenGL ES
    bool readMaliocList(const std::string& text, std::vector<std::string>& gpus, std::string& error);

}
