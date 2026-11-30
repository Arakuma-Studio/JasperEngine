// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// check_level (docs/specs/S104-level-design.md R123, R124, R126, R128, R129, §6.7; group tilemaps;
// agent guide docs/mcp/guide/tilemaps.md "Checking a level"): the rules of tilemap/LevelCheck.h on
// a scene, a Level World, a Level or a Grid. Read-only. The result lists the findings
// {id, rule, status, kind, entity or layer and cells, message, fix}, a per-rule summary, the verdict
// and `next` naming the worst finding's fix; a FAIL verdict sets `cli_exit` 1, so
// `jasperengine-editor call check_level` exits non-zero on it (R126).

#include "McpTools.h"
#include "LevelCheckTools.h"

#include "mcp/McpCall.h"
#include "mcp/McpContext.h"
#include "mcp/McpRefs.h"
#include "mcp/McpRegistry.h"
#include "mcp/McpSchema.h"

#include "Project.h"
#include "component/GridComponent.h"
#include "component/LevelComponent.h"
#include "component/LevelWorldComponent.h"
#include "component/Transform.h"
#include "level/LevelQueries.h"
#include "tilemap/LevelCheck.h"

#include <algorithm>
#include <string>
#include <vector>

namespace jasperengine::editor::mcp {

namespace levelchecktools {

namespace {

    namespace lc = jasperengine::editor::levelcheck;

    // the findings a result lists (the counts cover them all)
    constexpr size_t kFindingsListed = 100;
    // the findings the text summary names
    constexpr size_t kFindingsInText = 10;

    struct Problem {
        std::string kind;
        std::string field;
        std::string message;
        std::string fix;
    };

    void failProblem(const CallPtr& call, const Problem& p) {
        Json error = {{"kind", p.kind}, {"message", p.message}, {"fix", p.fix}};
        if (!p.field.empty()) error["field"] = p.field;
        call->fail("check_level did not run: " + p.kind + ": " + p.message + " Fix: " + p.fix, Json{{"errors", Json::array({error})}});
    }

    bool has(const Json& args, const char* key) {
        return args.is_object() && args.contains(key) && !args[key].is_null();
    }

    // the scene's Level Worlds, Levels and Grids, for an error's fix
    std::string scopeChoices(SceneProject* sceneProject) {
        Scene* scene = sceneProject->scene;
        std::string names;
        size_t listed = 0;
        for (Entity entity : sceneProject->entities) {
            if (!scene->isEntityCreated(entity)) continue;
            const bool scope = scene->findComponent<LevelWorldComponent>(entity) || scene->findComponent<LevelComponent>(entity) ||
                               scene->findComponent<GridComponent>(entity);
            if (!scope) continue;
            if (listed++ == 8) {
                names += ", ...";
                break;
            }
            names += (names.empty() ? "" : ", ") + McpRefs::entityPath(sceneProject, entity);
        }
        return names.empty() ? "the scene has none: omit entity to check the whole scene" : "the scene's: " + names + "; or omit entity for the whole scene";
    }

    Json cellsJson(const std::vector<CellCoord>& cells) {
        Json list = Json::array();
        for (const CellCoord& cell : cells) list.push_back(Json::array({cell.x, cell.y}));
        return list;
    }

    Json findingJson(SceneProject* sceneProject, const lc::Finding& finding) {
        Json out = {{"id", finding.id}, {"rule", finding.rule}, {"status", lc::statusName(finding.status)}, {"kind", finding.kind}};
        if (finding.entity != NULL_ENTITY) out["entity"] = McpRefs::entityJson(sceneProject, finding.entity);
        if (!finding.property.empty()) out["property"] = finding.property;
        if (finding.layer != NULL_ENTITY) {
            out["layer"] = McpRefs::entityJson(sceneProject, finding.layer);
            out["cells"] = cellsJson(finding.cells);
            out["cell_count"] = finding.cellCount;
        }
        if (finding.otherLayer != NULL_ENTITY)
            out["other"] = {{"layer", McpRefs::entityJson(sceneProject, finding.otherLayer)}, {"cells", cellsJson(finding.otherCells)}};
        if (finding.nearest) out["nearest"] = Json::array({finding.nearest->x, finding.nearest->y});
        out["message"] = finding.message;
        out["fix"] = finding.fix;
        return out;
    }

    void checkLevelTool(const CallPtr& call) {
        const Json& args = call->args();
        Project* project = call->ctx().project();
        std::string error;
        SceneProject* sceneProject = McpRefs::resolveScene(project, has(args, "scene") ? args["scene"] : Json(nullptr), error);
        if (!sceneProject) {
            failProblem(call, {"invalid_value", "scene", error, "pass an open scene's id, name or path (list_scenes)"});
            return;
        }
        if (!sceneProject->scene) {
            failProblem(call, {"invalid_value", "scene", McpRefs::notOpenError(project, *sceneProject), "open_scene first"});
            return;
        }

        lc::Options options;
        if (has(args, "entity")) {
            options.scope = McpRefs::resolveEntity(sceneProject, args["entity"], error);
            if (options.scope == NULL_ENTITY) {
                failProblem(call, {"unknown_level", "entity", error, "pass a Level World, a Level or a Grid: " + scopeChoices(sceneProject)});
                return;
            }
        }
        if (has(args, "rules")) {
            if (!args["rules"].is_array()) {
                failProblem(call, {"invalid_value", "rules", "rules is a list of rule names", "pass e.g. [\"references\", \"reachable\"]"});
                return;
            }
            for (const Json& rule : args["rules"]) {
                if (!rule.is_string()) {
                    failProblem(call, {"invalid_value", "rules", "a rule is named by a string", "pass e.g. [\"references\", \"reachable\"]"});
                    return;
                }
                options.rules.push_back(rule.get<std::string>());
            }
        }
        const bool reachable = std::find(options.rules.begin(), options.rules.end(), "reachable") != options.rules.end();
        for (const char* key : {"movement", "start", "targets"}) {
            if (has(args, key) && !reachable) {
                failProblem(call, {"invalid_value", key, std::string(key) + " is for the reachable rule, which runs only when named",
                                   "add \"reachable\" to rules (the other rules then run only if listed too)"});
                return;
            }
        }
        if (has(args, "movement")) {
            const Json& movement = args["movement"];
            if (!movement.is_object()) {
                failProblem(call, {"invalid_value", "movement", "movement is an object", "pass {\"mode\": \"platformer\", \"jump_height\": 3, \"jump_distance\": 4}"});
                return;
            }
            if (has(movement, "mode") && (!movement["mode"].is_string() || !lc::movementModeFromName(movement["mode"].get<std::string>(), options.movement.mode))) {
                failProblem(call, {"invalid_value", "movement.mode", "movement.mode is \"platformer\" or \"top_down\"", "use one of: platformer, top_down"});
                return;
            }
            for (const char* key : {"jump_height", "jump_distance"}) {
                if (!has(movement, key)) continue;
                if (!movement[key].is_number_integer() || movement[key].get<long long>() < 0 || movement[key].get<long long>() > 64) {
                    failProblem(call, {"invalid_value", std::string("movement.") + key, std::string(key) + " is a whole number of cells from 0 to 64",
                                       "pass a cell count, e.g. 3"});
                    return;
                }
                (std::string(key) == "jump_height" ? options.movement.jumpHeight : options.movement.jumpDistance) = (int)movement[key].get<long long>();
            }
        }
        if (has(args, "start")) {
            options.start = McpRefs::resolveEntity(sceneProject, args["start"], error);
            if (options.start == NULL_ENTITY) {
                failProblem(call, {"unresolved_reference", "start", error, "pass the start object's path or id (get_tilemap include_tiles lists the objects)"});
                return;
            }
        }
        if (has(args, "targets")) {
            if (!McpRefs::resolveEntities(sceneProject, args["targets"], options.targets, error)) {
                failProblem(call, {"unresolved_reference", "targets", error, "pass the targets' paths or ids (get_tilemap include_tiles lists the objects)"});
                return;
            }
        }

        const lc::Result result = lc::run(project, sceneProject->id, options);
        if (!result.ok()) {
            Problem p{result.error.kind, result.error.field, result.error.message, result.error.fix};
            if (p.kind == "unknown_level") p.fix += ": " + scopeChoices(sceneProject);
            failProblem(call, p);
            return;
        }

        Json scope = {{"kind", lc::scopeKindName(result.scopeKind)}};
        if (options.scope != NULL_ENTITY) scope["entity"] = McpRefs::entityJson(sceneProject, options.scope);
        Json rules = Json::array();
        std::string ruleText;
        for (const lc::RuleSummary& rule : result.rules) {
            rules.push_back({{"rule", rule.rule}, {"status", lc::statusName(rule.status)}, {"findings", rule.findings}});
            ruleText += (ruleText.empty() ? "" : ", ") + rule.rule + " " + lc::statusName(rule.status);
        }
        Json findings = Json::array();
        for (size_t i = 0; i < result.findings.size() && i < kFindingsListed; i++) findings.push_back(findingJson(sceneProject, result.findings[i]));
        const size_t fails = result.count(lc::Status::Fail), warns = result.count(lc::Status::Warn);
        Json data = {{"scene", {{"id", sceneProject->id}, {"name", sceneProject->name}}},
                     {"scope", scope},
                     {"verdict", lc::statusName(result.verdict)},
                     {"counts", {{"fail", fails}, {"warn", warns}}},
                     {"rules", rules},
                     {"findings", findings}};
        if (result.findings.size() > kFindingsListed) data["findings_omitted"] = result.findings.size() - kFindingsListed;
        if (result.start != NULL_ENTITY) {
            data["start"] = McpRefs::entityJson(sceneProject, result.start);
            if (result.startCell) data["start"]["cell"] = Json::array({result.startCell->x, result.startCell->y});
        }

        const std::string where = options.scope != NULL_ENTITY ? "\"" + McpRefs::entityPath(sceneProject, options.scope) + "\"" : "scene \"" + sceneProject->name + "\"";
        std::string text = "check_level " + where + ": " + lc::statusName(result.verdict) + ", " + std::to_string(fails) + " FAIL, " +
                           std::to_string(warns) + " WARN (" + ruleText + ").";
        for (size_t i = 0; i < result.findings.size() && i < kFindingsInText; i++) {
            const lc::Finding& finding = result.findings[i];
            text += std::string("\n- ") + lc::statusName(finding.status) + " " + finding.id + ": " + finding.message;
        }
        if (result.findings.size() > kFindingsInText) text += "\n- ... " + std::to_string(result.findings.size() - kFindingsInText) + " more in findings";
        if (const lc::Finding* worst = result.worst()) {
            const std::string next = "Fix " + worst->id + " first: " + worst->fix + ". Then call check_level again.";
            data["next"] = next;
            text += "\n" + next;
        }
        // R126: the command line exits non-zero on a FAIL verdict
        if (result.verdict == lc::Status::Fail) data["cli_exit"] = 1;
        call->reply(ToolResult::success(text, data));
    }

}

void addCheckLevelHint(Json& result, SceneProject* sceneProject, Entity edited) {
    if (!sceneProject || !sceneProject->scene || edited == NULL_ENTITY) return;
    Scene* scene = sceneProject->scene;
    Entity target = levels::levelOf(scene, edited);
    if (target == NULL_ENTITY) {
        for (Entity at = edited; at != NULL_ENTITY;) {
            if (scene->findComponent<GridComponent>(at)) {
                target = at;
                break;
            }
            const Transform* transform = scene->findComponent<Transform>(at);
            at = transform ? transform->parent : NULL_ENTITY;
        }
    }
    if (target == NULL_ENTITY) target = edited;
    const std::string hint = "Check the level: check_level {\"scene\": " + std::to_string(sceneProject->id) + ", \"entity\": \"" +
                             McpRefs::entityPath(sceneProject, target) + "\"} (tool_groups: tilemaps).";
    const std::string before = result.contains("next") && result["next"].is_string() ? result["next"].get<std::string>() : std::string();
    result["next"] = before.empty() ? hint : before + " " + hint;
}

} // namespace levelchecktools

void registerLevelCheckTools(McpRegistry& registry) {
    using namespace schema;
    ToolDef tool;
    tool.name = "check_level";
    tool.title = "Check Level";
    tool.description =
        "Checks a scene, or a Level World, Level or Grid (entity): references, fields, bounds, coverage, collision, seams, "
        "limits; reachable (only when listed in rules) walks start to targets by movement. Findings PASS/WARN/FAIL with "
        "fixes; next names the worst. Read-only. Rules: jasper://docs/tilemaps.";
    tool.inputSchema = object({
        {"scene", sceneRef()},
        {"entity", entityRef()},
        {"rules", array(stringEnum("", levelcheck::ruleIds()), "")},
        {"movement", object({
            {"mode", stringEnum("", {"platformer", "top_down"})},
            {"jump_height", integer("")},
            {"jump_distance", integer("")}
        })},
        {"start", entityRef()},
        {"targets", entities()}
    });
    tool.annotations.readOnly = true;
    tool.annotations.idempotent = true;
    tool.allowedWhilePlaying = true;
    tool.activity = ToolActivity::Read;
    tool.handler = levelchecktools::checkLevelTool;
    registry.addTool(std::move(tool));
}

}
