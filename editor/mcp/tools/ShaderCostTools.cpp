// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// analyze_shader (docs/specs/S108-shader-cost.md R22-R25): what shaders cost on phone GPUs, measured with the Mali
// Offline Compiler the user installed. Everything about the scene is read before the job starts, so its worker only
// waits for the measurements and writes the answer.

#include "McpTools.h"

#include "mcp/McpCall.h"
#include "mcp/McpContext.h"
#include "mcp/McpJobs.h"
#include "mcp/McpRefs.h"
#include "mcp/McpRegistry.h"
#include "mcp/McpSchema.h"

#include "Project.h"
#include "component/MeshComponent.h"
#include "pool/ShaderPool.h"
#include "project/ProjectShaders.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderManifest.h"
#include "shadercost/ShaderCostFindings.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostTargets.h"
#include "subsystem/RenderSystem.h"
#include "util/Util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace jasperengine::editor::mcp {

using namespace shadercost;

namespace {

// a client's own limit is often a minute: the call answers with the job before it
constexpr double kCostReplySeconds = 50.0;
constexpr int kMeshLoadMs = 10000;
constexpr size_t kUsersListed = 5;

// One variant asked for, as the answer names it
struct CostRow {
    std::string shader;    // what analyze_shader takes to ask for it again
    std::string file;      // the project's fragment file, "" for the engine's
    std::string fork;      // the fork_shader arguments that copy it, "" when there is none
    std::string pass;
    std::string source;
    int submesh = -1;
    Json users = Json::array();
    size_t userCount = 0;
};

struct CostAnswer {
    std::string what;      // "the scene Level"
    std::vector<CostRow> rows;
    std::vector<std::string> unlisted;
    size_t limit = 10;
};

Json costValue(const std::optional<double>& value) {
    return value ? Json(std::round(*value * 1000.0) / 1000.0) : Json(nullptr);
}

// The units of a stage by id, added over its programs (a vertex shader runs Position, then Varying)
Json costUnits(const ShaderStageCost& cost) {
    Json units = Json::object();
    for (const CostProgram& program : cost.programs) {
        for (const HardwareUnit& unit : program.units) {
            Json& amounts = units[unit.id];
            const std::pair<const char*, const std::optional<double>*> paths[] = {
                {"shortest", &unit.shortest}, {"longest", &unit.longest}, {"total", &unit.total}};
            for (const auto& [name, amount] : paths) {
                if (!amounts.contains(name)) amounts[name] = costValue(*amount);
                else if (!amounts[name].is_null()) amounts[name] = *amount ? costValue(amounts[name].get<double>() + **amount) : Json(nullptr);
            }
        }
    }
    return units;
}

Json costJson(const ShaderStageCost& cost, bool numbers, bool units) {
    const HardwareUnit* limiting = cost.limitingUnit();
    Json data = {{"gpu", cost.gpu}, {"stage", stageName(cost.stage)}, {"cycles", costValue(cost.cost())}, {"basis", basisName(cost.basis())},
                 {"limiting_unit", limiting ? Json(limiting->id) : Json(nullptr)}};
    if (!numbers) return data;
    for (const char* id : {kWorkRegisters, kThreadOccupancy, kUniformRegisters, kSpillBytes, kFp16Share}) data[id] = costValue(cost.statistic(id));
    if (limiting) {
        if (const std::optional<DerivedOperations> operations = derivedOperations(cost.gpu, limiting->id, limiting->amount(cost.basis())))
            data["operations_derived"] = {{"count", std::round(operations->count)}, {"what", operations->what}};
    }
    if (!units) return data;
    data["units"] = costUnits(cost);
    Json flags = Json::object();
    for (const CostFlag& flag : cost.flags) flags[flag.id] = flag.value ? Json(*flag.value) : Json(nullptr);
    data["flags"] = std::move(flags);
    return data;
}

const ShaderStageCost* mainCost(const ShaderCostReport& report, size_t index) {
    return report.shaders[index].cost(report.mainGpu, CostStage::Fragment);
}

Json costRowJson(const CostRow& row, const ShaderCostReport& report, size_t index, bool detail) {
    const ShaderCostEntry& entry = report.shaders[index];
    Json data = {{"shader", row.shader}, {"variant", entry.shader}, {"source", row.source}, {"pass", row.pass}};
    if (!row.file.empty()) data["file"] = row.file;
    if (row.submesh >= 0) data["submesh"] = row.submesh;
    if (row.userCount > 0) {
        data["used_by"] = row.users;
        if (row.userCount > row.users.size()) data["used_by_count"] = row.userCount;
    }
    if (entry.error) {
        data["error"] = toJson(entry.error);
        return data;
    }
    const ShaderStageCost* main = mainCost(report, index);
    data["cycles"] = main ? costValue(main->cost()) : Json(nullptr);
    Json findings = Json::array();
    for (CostStage stage : {CostStage::Fragment, CostStage::Vertex}) {
        const ShaderStageCost* cost = entry.cost(report.mainGpu, stage);
        if (!cost) continue;
        for (const CostFinding& finding : costFindings(*cost)) {
            // what limits a vertex shader matters only when something is wrong with it
            if (stage == CostStage::Vertex && finding.code != "spill" && finding.code != "longest_path_unknown") continue;
            Json item = toJson(finding);
            if (stage == CostStage::Vertex) item["stage"] = "vertex";
            findings.push_back(std::move(item));
        }
    }
    data["findings"] = std::move(findings);
    Json costs = Json::array();
    for (const ShaderStageCost& cost : entry.costs) {
        if (!detail && cost.stage == CostStage::Vertex) continue;
        costs.push_back(costJson(cost, detail || cost.gpu == report.mainGpu, detail));
    }
    data["costs"] = std::move(costs);
    if (!entry.failures.empty()) {
        Json failures = Json::array();
        for (const ShaderCostEntry::Failure& failure : entry.failures) {
            Json item = toJson(failure.error);
            item["gpu"] = failure.gpu;
            item["stage"] = stageName(failure.stage);
            failures.push_back(std::move(item));
        }
        data["failures"] = std::move(failures);
    }
    return data;
}

// R24: an agent sees only this text, so it has the whole setup and who decides about the licence
std::string missingToolText(const SetupInfo& setup) {
    if (setup.steps.empty()) return setup.message + (setup.next.empty() ? "" : "\n" + setup.next);
    std::string text = setup.message + "\nIt is Arm's own free program. STOP and ask the user first: installing it means accepting Arm's licence, " +
                       setup.licenceUrl + ". Only the user can accept it: never do it for them, and run none of these steps before they say yes.\n"
                       "After a yes:";
    int number = 0;
    for (const SetupStep& step : setup.steps) {
        text += "\n" + std::to_string(++number) + ". " + step.title + ": " + step.text;
        if (!step.command.empty()) text += "\n   " + step.command;
    }
    return text + "\nThen call analyze_shader again: the editor finds it with no restart.";
}

void finishCosts(McpJob& job, const ShaderCostReport& report, const CostAnswer& answer) {
    if (report.error) {
        switch (report.error.kind) {
            case CostErrorKind::Cancelled: job.markCancelled("Shader analysis cancelled."); return;
            case CostErrorKind::ToolMissing:
            case CostErrorKind::ToolDisabled:
                job.fail(missingToolText(report.setup), {{"error", toJson(report.error)}, {"setup", toJson(report.setup)}});
                return;
            default: job.fail(report.error.message, {{"error", toJson(report.error)}}); return;
        }
    }

    // the most expensive first; what could not be measured last, named and never counted as free
    std::vector<size_t> order(report.shaders.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    auto cycles = [&report](size_t index) {
        const ShaderStageCost* cost = mainCost(report, index);
        return cost ? cost->cost().value_or(-1.0) : -1.0;
    };
    std::stable_sort(order.begin(), order.end(), [&cycles](size_t a, size_t b) { return cycles(a) > cycles(b); });
    const size_t unknown = static_cast<size_t>(std::count_if(order.begin(), order.end(), [&cycles](size_t index) { return cycles(index) < 0.0; }));
    if (unknown == order.size()) {
        const ShaderCostEntry& entry = report.shaders[order.front()];
        const CostError error = entry.error                ? entry.error
                                : entry.failures.empty()   ? CostError{CostErrorKind::ToolFailed, "the report has no cost for " + entry.shader}
                                                           : entry.failures.front().error;
        job.fail("Nothing was measured. " + answer.rows[order.front()].shader + ": " + error.message, {{"error", toJson(error)}});
        return;
    }

    const bool detail = order.size() == 1;
    Json shaders = Json::array();
    std::string text = detail ? std::string() : std::to_string(order.size()) + " shader(s) of " + answer.what + " on " + report.mainGpu + ", most expensive first:";
    for (size_t position = 0; position < std::min(order.size(), answer.limit); position++) {
        const size_t index = order[position];
        const ShaderStageCost* main = mainCost(report, index);
        shaders.push_back(costRowJson(answer.rows[index], report, index, detail));
        text += (detail ? "" : "\n" + std::to_string(position + 1) + ". ") + answer.rows[index].shader + (detail ? " on " + report.mainGpu : "") + ": " +
                (main ? costText(*main) : "not measured");
        if (position == 0) {
            const std::vector<CostFinding> findings = costFindings(*main);
            // the first finding is often the limiting unit the line already names
            const auto biggest = std::find_if(findings.begin(), findings.end(), [](const CostFinding& f) { return f.code.rfind("limited_by_", 0) != 0; });
            text += "." + (biggest == findings.end() ? std::string() : " " + biggest->message);
        }
    }
    const CostRow& top = answer.rows[order.front()];
    CostedShader costed{top.shader, top.file, top.fork, mainCost(report, order.front())};
    const std::string next = costNext(costed);

    Json data = {{"main_gpu", report.mainGpu}, {"gpus", report.gpus}, {"unit", "estimated cycles per pixel (vertex: per vertex), not time"},
                 {"tool_version", report.tool ? report.tool->version : std::string()}, {"shaders", std::move(shaders)}, {"total", order.size()}, {"next", next}};
    if (!report.skippedGpus.empty()) data["skipped_gpus"] = report.skippedGpus;
    if (unknown > 0) {
        Json names = Json::array();
        for (size_t i = order.size() - unknown; i < order.size(); i++) names.push_back(answer.rows[order[i]].shader);
        data["not_measured"] = names;
        text += "\nNot measured (their cost is unknown, not zero): " + std::to_string(unknown) + ".";
    }
    if (!answer.unlisted.empty()) data["unlisted"] = answer.unlisted;
    job.succeed(text + "\nEstimated cycles per pixel, not time.\n" + next, std::move(data));
}

// The fork_shader arguments that copy what this row draws with, "" when it has no fork
std::string forkCall(SceneProject* sceneProject, const DrawnShader& drawn, const std::string& base, ShaderSource source) {
    if (source == ShaderSource::Project) return "";
    const ShaderType type = ShaderPool::getShaderTypeFromKey(drawn.key);
    Json args = Json::object();
    if (source == ShaderSource::Library) args["source"] = base;
    if (type == ShaderType::POSTPROCESS) {
        args["target"] = "post_process";
        if (sceneProject) {
            const std::vector<PostProcessPass>& passes = sceneProject->scene->getPostProcessPasses();
            for (size_t i = 0; i < passes.size(); i++) {
                if (ShaderReference::getBase(passes[i].shader) != base) continue;
                args["pass_index"] = i;
                break;
            }
            args["scene"] = sceneProject->id;
        }
        return args.dump();
    }
    const bool forkable = type == ShaderType::MESH || type == ShaderType::UI || type == ShaderType::POINTS || type == ShaderType::LINES || type == ShaderType::SKYBOX;
    if (!forkable || drawn.pass != "color") return "";
    if (drawn.entities.empty() || !sceneProject) return args.empty() ? "{\"entity\": <one that draws with it>}" : "{\"entity\": <one that draws with it>, \"source\": \"" + base + "\"}";
    const Entity entity = drawn.entities.front();
    args["entity"] = entity;
    args["scene"] = sceneProject->id;
    args["target"] = "component";
    const MeshComponent* mesh = sceneProject->scene->findComponent<MeshComponent>(entity);
    if (type == ShaderType::MESH && source == ShaderSource::Library && mesh && drawn.submesh >= 0 && static_cast<unsigned int>(drawn.submesh) < mesh->numSubmeshes &&
        ShaderReference::getBase(mesh->submeshes[drawn.submesh].material.shader) == base) {
        args["target"] = "material";
        args["submesh"] = drawn.submesh;
    }
    return args.dump();
}

CostRow describeRow(Project* project, SceneProject* sceneProject, const std::unordered_map<Entity, std::string>& paths, const DrawnShader& drawn) {
    CostRow row;
    const ShaderSource source = sourceOf(drawn.key);
    const std::string base = shaderBase(drawn.key);
    row.source = sourceName(source);
    row.pass = drawn.pass;
    row.submesh = drawn.submesh;
    if (base.empty()) {
        const std::string text = ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(drawn.key), ShaderPool::getPropertiesFromKey(drawn.key),
                                                          ShaderPool::getCustomIdFromKey(drawn.key));
        if (!ShaderPool::getShaderCliSpec(text, row.shader)) row.shader = text;
    } else {
        row.shader = base;
    }
    if (source == ShaderSource::Project) {
        row.file = project->shaders().resolveCustomShaderFiles(base).frag;
        // a UI effect is its .frag alone
        if (ShaderPool::getShaderTypeFromKey(drawn.key) == ShaderType::UI_EFFECT) row.file = base;
    }
    row.fork = forkCall(sceneProject, drawn, base, source);
    row.userCount = drawn.entities.size();
    for (size_t i = 0; i < std::min(drawn.entities.size(), kUsersListed); i++) {
        const auto path = paths.find(drawn.entities[i]);
        row.users.push_back({{"id", drawn.entities[i]}, {"path", path != paths.end() ? path->second : std::string()}});
    }
    return row;
}

void startCosts(const CallPtr& call, Project* project, SceneProject* sceneProject, const ShaderTargets& targets, const std::string& what) {
    const Json& args = call->args();
    auto answer = std::make_shared<CostAnswer>();
    answer->what = what;
    answer->unlisted = targets.unlisted;
    answer->limit = static_cast<size_t>(std::max<long long>(1, args.value("limit", 10LL)));
    ShaderCostRequest request;
    if (args.contains("gpus") && args["gpus"].is_array()) {
        for (const Json& gpu : args["gpus"])
            if (gpu.is_string()) request.gpus.push_back(gpu.get<std::string>());
    }
    const std::unordered_map<Entity, std::string> paths = sceneProject ? McpRefs::entityPaths(sceneProject) : std::unordered_map<Entity, std::string>();
    for (const DrawnShader& drawn : targets.shaders) {
        request.shaders.push_back(drawn.key);
        answer->rows.push_back(describeRow(project, sceneProject, paths, drawn));
    }

    // the files as they are now, not as the last build read them
    ShaderBuilder::dropSourceSnapshots();
    const std::shared_ptr<ShaderCostJob> costs = ShaderCostService::get().analyze(project, request);
    JobPtr job = call->ctx().jobs().create("shader_cost", "Shader cost of " + what);
    job->setCancelHandler([costs]() { costs->cancel(); });
    // its own thread: a Background worker waiting for the service's Background work could leave none to do it
    std::thread([costs, job, answer]() {
        const std::string step = "measuring " + std::to_string(answer->rows.size()) + " shader(s)";
        while (!costs->wait(100)) job->setProgress(costs->progress(), step);
        finishCosts(*job, costs->report(), *answer);
    }).detach();
    replyWhenJobDone(call, job, true, kCostReplySeconds, [](const McpJob& finished) {
        return finished.status() == JobStatus::Succeeded ? ToolResult::success(finished.message(), finished.result())
                                                         : ToolResult::error(finished.message(), finished.result());
    });
}

void analyzeShaderTool(const CallPtr& call) {
    const Json& args = call->args();
    Project* project = call->ctx().project();
    const std::string shader = args.contains("shader") && args["shader"].is_string() ? args["shader"].get<std::string>() : std::string();
    const bool byEntity = args.contains("entity") && !args["entity"].is_null();
    if (!shader.empty() && (byEntity || args.contains("scene"))) {
        call->fail("Give shader, or entity, or scene: each names other shaders.");
        return;
    }
    if (args.contains("submesh") && !byEntity) {
        call->fail("submesh is of an entity: give entity too.");
        return;
    }
    std::string error;
    if (!shader.empty()) {
        const ShaderTargets targets = namedShaders(project, shader, error);
        if (targets.shaders.empty()) call->fail(error);
        else startCosts(call, project, nullptr, targets, shader);
        return;
    }

    SceneProject* sceneProject = McpRefs::resolveScene(project, args.contains("scene") ? args["scene"] : Json(), error);
    if (sceneProject) sceneProject = McpRefs::runtimeScene(project, sceneProject);
    if (!sceneProject || !sceneProject->scene) {
        call->fail(error.empty() ? "The scene is not loaded: open_scene first." : error);
        return;
    }
    Entity entity = NULL_ENTITY;
    int submesh = -1;
    if (byEntity) {
        entity = McpRefs::resolveEntity(sceneProject, args["entity"], error);
        if (entity == NULL_ENTITY) {
            call->fail(error);
            return;
        }
        submesh = args.value("submesh", -1);
        const MeshComponent* mesh = sceneProject->scene->findComponent<MeshComponent>(entity);
        const int count = mesh ? static_cast<int>(mesh->numSubmeshes) : 0;
        if (submesh >= count) {
            call->fail(McpRefs::entityPath(sceneProject, entity) + (count ? " has submeshes 0.." + std::to_string(count - 1) + "." : " has no Mesh: leave submesh out."));
            return;
        }
    }

    // a mesh that has drawn once knows its variants; one that never will gives the ones it would load with
    const uint32_t sceneId = sceneProject->id;
    sceneProject->needUpdateRender = true;
    call->waitUntil([project, sceneId]() {
        SceneProject* open = project->getScene(sceneId);
        if (!open || !open->scene) return true;
        const std::shared_ptr<RenderSystem> renderer = open->scene->getSystem<RenderSystem>();
        if (!renderer || renderer->isAllLoaded()) return true;
        open->needUpdateRender = true;
        return false;
    }, kMeshLoadMs, [call, project, sceneId, entity, submesh](bool) {
        SceneProject* open = project->getScene(sceneId);
        if (!open || !open->scene) {
            call->fail("The scene was closed.");
            return;
        }
        const std::string what = entity != NULL_ENTITY ? McpRefs::entityPath(open, entity) : "the scene " + open->name;
        const ShaderTargets targets = entity != NULL_ENTITY ? entityShaders(project, open, entity, submesh) : sceneShaders(project, open);
        if (targets.shaders.empty()) {
            std::string why = what + " draws nothing that can be measured.";
            for (const std::string& unlisted : targets.unlisted) why += " " + unlisted;
            call->fail(why);
            return;
        }
        startCosts(call, project, open, targets, what);
    });
}

}

void registerShaderCostTools(McpRegistry& registry) {
    using namespace schema;
    ToolDef tool;
    tool.name = "analyze_shader";
    tool.title = "Analyze Shader";
    tool.description =
        "What shaders cost on phone GPUs: estimated cycles per pixel, the limiting unit and what to change, from Arm's Mali Offline "
        "Compiler. Use it when a material, effect or shader is too slow on phones. By shader, by entity, or (neither) every shader of "
        "a scene, most expensive first. Whether a shader compiles: check_shader. Slow frames: get_frame_times.";
    tool.inputSchema = object({
        {"shader", string("Fork path, library:<name> or built-in spec (mesh:Ult,Uv1).")},
        {"entity", entityRef()},
        {"submesh", integer("", 0, 1024)},
        {"scene", sceneRef()},
        {"gpus", array(string(""), "Default: the project's. E.g. Mali-G57.")},
        {"limit", withDefault(integer("", 1, 100), 10)}
    });
    tool.annotations.readOnly = true;
    tool.annotations.idempotent = true;
    tool.handler = analyzeShaderTool;
    registry.addTool(std::move(tool));
}

}
