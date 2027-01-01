// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Which shaders matter in a frame (docs/specs/S108-shader-cost.md R39): the pixels each one shades (ShaderCoverage.h)
// times its cost per pixel (ShaderCostService.h). The list of analyze_shader, the Shader Cost window and the budgets.

#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostTargets.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    struct FrameCostRow {
        size_t shader = 0;                 // in the targets and in the report
        std::optional<double> cycles;      // per pixel, on the GPU asked for; nullopt: not measured
        std::optional<double> fragments;   // pixels shaded; nullopt: not counted, or no frame was
        std::optional<double> work;        // fragments x cycles
        std::optional<double> share;       // of `work` over every row that has one, 0 to 1
        CostBound bound = CostBound::None;        // of the cycles
        // Of the share. AtMost only while no other row's work is a maximum too, which would leave this one more; without
        // one the share is at least what it says
        CostBound shareBound = CostBound::None;

        bool unknown() const { return !work; }
    };

    struct FrameCost {
        std::string gpu;
        bool counted = false;              // of a frame: ShaderTargets::framePixels
        double pixels = 0.0;
        // The most work first, then the ones whose work is unknown (named, never counted as free), then the ones that
        // shade nothing. Without a counted frame: by cycles, the unmeasured last
        std::vector<FrameCostRow> rows;
        double work = 0.0;                 // of the rows that have one
        // work / pixels: what every pixel of the screen costs on average, the unknown rows left out
        double cyclesPerPixel = 0.0;
        size_t unknown = 0;                // rows that shade the frame with their work unknown

        const FrameCostRow* row(size_t shader) const;
    };

    // `targets` are what `report` was asked for, in its order (request.shaders). `gpu`: one of the report's, "" its main
    FrameCost frameCost(const ShaderTargets& targets, const ShaderCostReport& report, const std::string& gpu = {});

    // "34% of the frame's shading", "at most 34% of the frame's shading"; "" without a share
    std::string shareText(const FrameCostRow& row);
    // "34% of the frame's shading, 120% of the screen", "not on screen", "unknown: <why>"
    std::string frameShareText(const FrameCost& cost, const FrameCostRow& row, const DrawnShader& drawn);

    // How the tier's frame differs from the counted one: its render scale, the passes it does not draw. A sentence each,
    // "" when nothing does
    std::string tierFrameText(const ShaderTargets& targets);

}
