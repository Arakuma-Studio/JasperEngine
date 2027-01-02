// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The cycle limits of the project's target GPUs (docs/specs/S108-shader-cost.md R42, R43): max_shader_cycles, of any
// one fragment shader, and max_frame_cycles, of a frame per screen pixel. One check for check_render_budgets, the
// command line and the Android and web builds. A limit that cannot be checked is said, never passed.

#include "ecs/Entity.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostTargets.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    inline constexpr const char* kShaderCyclesMetric = "max_shader_cycles";
    inline constexpr const char* kFrameCyclesMetric = "max_frame_cycles";

    enum class BudgetState { Within, Over, Unchecked };
    const char* budgetStateName(BudgetState state);   // "within" "over" "cannot_be_checked"

    // One shader's part in a check
    struct BudgetShader {
        size_t shader = 0;                      // in the targets and in the report
        double cycles = 0.0;                    // per pixel it shades
        CostBasis basis = CostBasis::Longest;
        std::optional<double> share;            // of the frame's shading, 0 to 1
        CostBound bound = CostBound::None;      // AtMost: a loop is counted at its maximum. The limit holds for that too
    };

    // One limit of one GPU, for one scene
    struct BudgetCheck {
        std::string metric;
        std::string gpu;
        std::string tier;                       // of the phones with it, whose variants were measured: "low"
        double limit = 0.0;
        BudgetState state = BudgetState::Unchecked;
        std::optional<double> value;            // the worst shader's, or the frame's; of what is known
        // max_shader_cycles: every shader over the limit, or the costliest one. max_frame_cycles: the ones that shade
        // the frame. The most first
        std::vector<BudgetShader> shaders;
        std::string problem;                    // why it is Unchecked
        std::vector<std::string> unknown;       // what `value` may leave out, a clause each
    };

    bool hasLimits(const std::vector<TargetGpu>& gpus);
    bool hasLimits(Project* project);           // its target GPUs. Main thread
    // `report` measured `targets.shaders` on (at least) `gpus`, in their order. A limit of 0 is not checked.
    std::vector<BudgetCheck> checkBudgets(const std::vector<TargetGpu>& gpus, const ShaderTargets& targets, const ShaderCostReport& report);

    // ---- a project's scenes

    struct BudgetSubject {
        std::string name;                       // what analyze_shader takes
        std::string file;                       // the project's fragment file, "" for an engine or library shader
        std::string users;                      // "Rock and 3 more"
        Entity entity = NULL_ENTITY;            // the first of them
        uint32_t sceneId = 0;
    };

    // One scene as the phones of one device tier draw it: a scene is there once for each tier with a GPU to measure
    struct SceneBudget {
        uint32_t sceneId = 0;
        std::string tier;                       // "low", "" when it was not measured
        std::string name;
        std::string path;                       // project-relative, "" when it was never saved
        bool camera = false;                    // without one it draws no frame of its own
        ShaderTargets targets;
        ShaderCostReport report;
        std::vector<BudgetSubject> subjects;    // of targets.shaders
        std::vector<BudgetCheck> checks;
        std::string problem;                    // nothing of it was measured: it cannot be read, or the run failed
    };

    struct BudgetReport {
        bool limits = false;                    // false: there is nothing to check
        bool cancelled = false;
        CostError error;                        // nothing was measured: malioc is missing or turned off
        SetupInfo setup;                        // with it: how to get malioc
        std::optional<ToolInstall> tool;
        std::string mainGpu;                    // the project's
        std::vector<BudgetCheck> general;       // Unchecked for every scene, once each: no malioc, a GPU it dropped
        std::vector<SceneBudget> scenes;
    };

    struct BudgetRequest {
        std::vector<uint32_t> scenes;           // one that is not loaded is, and unloads again
        std::vector<TargetGpu> gpus;            // empty: the project's
        Project* settings = nullptr;            // a Build Profile's (Project::makeSettingsSnapshot), none: the project's
        bool everything = false;                // measures every GPU, with or without a limit (the baseline)
        std::function<bool(const std::string& step)> progress;   // false cancels
    };

    // Waits for all of it. From a worker, or from the command line, whose main thread is its own: never from the
    // editor's. Without a limit (and `everything`) it starts nothing: no malioc, no scene.
    BudgetReport runBudgets(Project* project, const BudgetRequest& request, ShaderCostService& service = ShaderCostService::get());

    // The project's Scenes In Build that have a file
    std::vector<uint32_t> buildScenes(Project* project);

    // ---- what to say

    struct BudgetFinding {
        enum class Kind { Over, Unchecked, Incomplete, Within };
        Kind kind = Kind::Unchecked;
        std::string metric;
        std::string gpu;
        std::string shader;                     // max_shader_cycles over its limit: what analyze_shader takes
        std::string scene;                      // path or name of the scene it was seen in, "" for every one
        std::string file;                       // the shader's or the scene's, project-relative, "" for none
        std::string text;                       // one sentence, without its full stop
    };

    // Over first, then what cannot be checked, then what a met limit leaves out, then the met limits. A shader over its
    // limit in several scenes is said once per GPU, and so is one reason for several scenes.
    std::vector<BudgetFinding> budgetFindings(const BudgetReport& report);

    // The analyze_shader call about `subject` ({"shader": ...} or {"scene": ...}) that shows the numbers of `gpu`: by itself
    // the tool measures what the main GPU's tier draws
    nlohmann::json analyzeArguments(const BudgetReport& report, nlohmann::json subject, const std::string& gpu);

    // "a, b", "a, b and 3 more"
    std::string namesText(const std::vector<std::string>& items, const char* separator = ", ");

    // "max_frame_cycles on Mali-G57: 7.10 cycles per screen pixel, the limit is 6 (+18%)"
    std::string checkText(const SceneBudget& scene, const BudgetCheck& check);

}
