// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What a cost says to change (docs/specs/S108-shader-cost.md R22 `next`, R23): plain functions over the numbers, shared
// by MCP and the editor's windows.

#include "json.hpp"
#include "shadercost/ShaderCostTypes.h"

#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    // Cycles per pixel a fragment shader is not worth optimising at. A low-end phone GPU (two Mali-G57 cores) has about
    // 15 for each pixel of a 1080p screen at 60 fps, for everything that covers it.
    inline constexpr double kCheapFragmentCycles = 2.0;

    struct CostFinding {
        std::string code;      // "limited_by_texture" "spill" "low_thread_occupancy"...
        std::string message;   // what the numbers say
        std::string change;    // what to do about it

        bool operator==(const CostFinding&) const = default;
    };

    // The findings of one stage on one GPU, the one to fix first at the front and what the cycles do not say at the end.
    // Unknown numbers give none; unknown loops do.
    std::vector<CostFinding> costFindings(const ShaderStageCost& cost);
    nlohmann::json toJson(const CostFinding& finding);
    // What the cycles do not say, in one text: the messages of counted_at_maximum and loop_count_unknown; "" for none
    std::string boundText(const std::vector<CostFinding>& findings);

    // The shader a next step is about
    struct CostedShader {
        std::string name;                       // as analyze_shader takes it
        std::string file;                       // the project's file to edit; "" for the engine's and the library's
        std::string fork;                       // the fork_shader call that makes one; "" for an engine pass, which has none
        const ShaderStageCost* fragment = nullptr;   // on the main GPU; nullptr: it was not measured
        std::string snapshot{};                 // of a project shader, to compare its next version with; "" without one
        std::optional<CostFinding> first{};     // what comes before the findings of its cost
    };
    // The one thing to do next: fix the biggest finding (in a copy, when the shader is the engine's), or stop because
    // the shader is cheap
    std::string costNext(const CostedShader& shader);

    // What to ask an agent to make `target` cheaper: a shader, a GameObject or a scene, as the reader would name it (the
    // optimize_shader prompt, the Shader Cost window's Copy Agent Prompt)
    std::string optimizePrompt(const std::string& target);

}
