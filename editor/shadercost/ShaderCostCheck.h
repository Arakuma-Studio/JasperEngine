// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// `check --shader-cost` (docs/specs/S108-shader-cost.md R43, R44): the build's scenes against the cycle limits of the
// project's target GPUs and against its baseline (ShaderCostBaseline.h).

#include "shadercost/ShaderCostService.h"
#include "util/ProjectChecks.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    struct ShaderCostCheckOptions {
        bool updateBaseline = false;              // writes the baseline, in place of comparing with it
        std::optional<double> maxRegression;      // percent; given: a missing baseline is an error
        std::function<void(const std::string&)> say;   // a line of progress, or a met limit
    };

    struct ShaderCostCheckRun {
        // Errors: a limit exceeded, a rise over the baseline, and everything that could not be checked. Of another
        // malioc version the baseline is a warning. Info: nothing to check, and what an answer leaves out
        std::vector<ProjectChecks::Finding> findings;
        size_t shaders = 0;                       // variants measured
    };

    // `project` is loaded; its scenes need not be. Waits for all of it: the command line's, never the editor's.
    // Without a limit and a baseline it measures nothing and does not look for malioc.
    ShaderCostCheckRun checkShaderCost(Project* project, const ShaderCostCheckOptions& options, ShaderCostService& service = ShaderCostService::get());

}
