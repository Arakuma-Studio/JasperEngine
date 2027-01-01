// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// check_render_budgets' answer about the cycle limits of the target GPUs (docs/specs/S108-shader-cost.md R42, R43)

#include "json.hpp"
#include "shadercost/ShaderCostBudget.h"

#include <string>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::mcp {

    struct ShaderBudgetReply {
        nlohmann::json cost;                                       // the result's shader_cost
        nlohmann::json violations = nlohmann::json::array();       // {metric, gpu, value, limit, over_fraction, code}
        nlohmann::json offenders = nlohmann::json::array();        // {shader, gpu, cycles, drawn_by, entity, next}
        nlohmann::json next;                                       // the call to make, null when every limit is met
        std::string failure;                                       // what is over or cannot be checked, with that call; "" when neither
        std::string passed;                                        // the met limits and what they leave out, or that none is set
    };

    // `report` is of one scene, or of none without a limit. Main thread.
    ShaderBudgetReply shaderBudgetReply(Project* project, const shadercost::BudgetReport& report);

}
