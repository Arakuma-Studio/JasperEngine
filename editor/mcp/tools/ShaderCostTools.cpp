// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// analyze_shader (docs/specs/S108-shader-cost.md R22-R25): what shaders cost on phone GPUs, measured with the Mali
// Offline Compiler the user installed. Everything about the scene is read before the job starts, so its worker only
// waits for the measurements and writes the answer. With compare_to (R27-R34) it compares a fork with an earlier version
// of itself, in the editor's frames; restore_shader puts one back.

#include "McpTools.h"
#include "ShaderCostTools.h"

#include "mcp/McpCall.h"
#include "mcp/McpContext.h"
#include "mcp/McpJobs.h"
#include "mcp/McpRefs.h"
#include "mcp/McpRegistry.h"
#include "mcp/McpSchema.h"

#include "App.h"
#include "EditorHost.h"
#include "Project.h"
#include "command/CommandHistory.h"
#include "command/StepFiles.h"
#include "device/DeviceSettings.h"
#include "pose/PoseImage.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectShaders.h"
#include "shader/ShaderManifest.h"
#include "shadercost/DeviceCompare.h"
#include "shadercost/ShaderCompare.h"
#include "shadercost/ShaderCostFindings.h"
#include "shadercost/ShaderCostFork.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostSettings.h"
#include "shadercost/ShaderCostTargets.h"
#include "shadercost/ShaderCostTier.h"
#include "shadercost/ShaderCoverage.h"
#include "shadercost/ShaderFrameCost.h"
#include "shadercost/ShaderVersions.h"
#include "thread/ThreadUtil.h"
#include "util/Base64.h"
#include "util/Util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jasperengine::editor::mcp {

using namespace shadercost;

namespace {

// a client's own limit is often a minute: the call answers with the job before it
constexpr double kCostReplySeconds = 50.0;
constexpr int kMeshLoadMs = 10000;
// the frame's shaders are compiled again to count their pixels
constexpr int kCoverageMs = 40000;
constexpr size_t kUsersListed = 5;
constexpr int kPictureSize = 512;
constexpr size_t kMostListed = 100;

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
    std::optional<ShaderVersion> version;   // a project shader's sources as they are measured
};

struct CostAnswer {
    std::string what;      // "the scene Level"
    std::vector<CostRow> rows;
    ShaderTargets targets;  // the rows' shaders, in their order
    size_t limit = 10;
    std::filesystem::path snapshots;
    DeviceSettings device;  // the project's, for the other GPUs' tiers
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

// a share of 0 to 1 as a percentage with one decimal
Json percentValue(const std::optional<double>& share) {
    return share ? Json(std::round(*share * 1000.0) / 10.0) : Json(nullptr);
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

    // the most work in the frame first, or the most expensive when no frame was counted; what is not known is named
    // and never counted as free
    const FrameCost frame = frameCost(answer.targets, report);
    std::vector<size_t> order;
    std::vector<std::string> unmeasured;
    for (const FrameCostRow& row : frame.rows) {
        order.push_back(row.shader);
        if (!row.cycles) unmeasured.push_back(answer.rows[row.shader].shader);
    }
    if (order.empty()) {
        job.fail(answer.what + " draws nothing that can be measured.");
        return;
    }
    const size_t unknown = unmeasured.size();
    if (unknown == order.size()) {
        const ShaderCostEntry& entry = report.shaders[order.front()];
        const CostError error = entry.error                ? entry.error
                                : entry.failures.empty()   ? CostError{CostErrorKind::ToolFailed, "the report has no cost for " + entry.shader}
                                                           : entry.failures.front().error;
        job.fail("Nothing was measured. " + answer.rows[order.front()].shader + ": " + error.message, {{"error", toJson(error)}});
        return;
    }

    const size_t first = *std::find_if(order.begin(), order.end(), [&report](size_t index) { return mainCost(report, index) != nullptr; });
    std::string snapshot;   // of the first
    const bool detail = order.size() == 1;
    Json shaders = Json::array();
    const size_t listed = std::min(order.size(), answer.limit);
    const std::optional<CostTier>& tier = answer.targets.tier;
    std::string text;
    if (!detail) {
        text = (listed < order.size() ? std::to_string(listed) + " of " : "") + std::to_string(order.size()) + " shader(s) of " + answer.what + " on " + report.mainGpu +
               (tier ? ", " + tierText(*tier) : "") + (frame.counted ? ", the most work in the frame first:" : ", most expensive first:");
    }
    for (size_t position = 0; position < listed; position++) {
        const size_t index = order[position];
        const ShaderStageCost* main = mainCost(report, index);
        const FrameCostRow& share = frame.rows[position];
        Json item = costRowJson(answer.rows[index], report, index, detail);
        if (frame.counted) {
            item["frame_share_percent"] = percentValue(share.share);
            item["screen_percent"] = percentValue(share.fragments ? std::optional<double>(*share.fragments / frame.pixels) : std::nullopt);
        }
        if (const std::optional<ShaderVersion>& version = answer.rows[index].version) {
            std::string problem;
            const std::string id = ShaderVersions::save(answer.snapshots, *version, problem);
            if (!id.empty()) item["snapshot"] = id;
            if (index == first) snapshot = id;
        }
        shaders.push_back(std::move(item));
        text += (detail ? "" : "\n" + std::to_string(position + 1) + ". ") + answer.rows[index].shader + (detail ? " on " + report.mainGpu : "") + ": " +
                (main ? costText(*main) : "not measured") + (frame.counted ? "; " + frameShareText(frame, share, answer.targets.shaders[index]) : "");
        if (position == 0 && main) {
            const std::vector<CostFinding> findings = costFindings(*main);
            // the first finding is often the limiting unit the line already names
            const auto biggest = std::find_if(findings.begin(), findings.end(), [](const CostFinding& f) { return f.code.rfind("limited_by_", 0) != 0; });
            text += "." + (biggest == findings.end() ? std::string() : " " + biggest->message);
        }
    }
    if (listed < order.size()) {
        text += "\nNot shown: " + std::to_string(order.size() - listed) + ". " +
                (listed < kMostListed ? "Raise limit (at most " + std::to_string(kMostListed) + "), or give entity." : "Give entity for the ones of a GameObject.");
    }
    if (tier) {
        if (detail) text += "\nMeasured " + tierText(*tier) + ".";
        if (const std::string others = otherTiersText(*tier, report.gpus, answer.device); !others.empty()) {
            text += "\n" + others;
            if (tier->source == CostTier::Source::Gpu) text += " To measure what one draws, give its GPU first in gpus.";
        }
        if (const std::string note = tierFrameText(answer.targets); !note.empty()) text += "\n" + note;
    }
    const CostRow& top = answer.rows[first];
    CostedShader costed{top.shader, top.file, top.fork, mainCost(report, first), snapshot};
    const std::string next = costNext(costed);

    Json data = {{"main_gpu", report.mainGpu}, {"gpus", report.gpus}, {"unit", "estimated cycles per pixel (vertex: per vertex), not time"},
                 {"tool_version", report.tool ? report.tool->version : std::string()}, {"shaders", std::move(shaders)}, {"total", order.size()}, {"next", next}};
    if (tier) {
        data["device_tier"] = DeviceNames::tier(tier->tier);
        data["device_tier_source"] = tierSourceName(tier->source);
        Json others = Json::object();
        for (const std::string& gpu : report.gpus)
            if (const DeviceTier own = gpuTier(gpu, answer.device); own != tier->tier) others[gpu] = DeviceNames::tier(own);
        if (!others.empty()) data["other_device_tiers"] = std::move(others);
        if (frame.counted && answer.targets.renderScale < 1.0f) data["render_scale"] = costValue(static_cast<double>(answer.targets.renderScale));
        if (!answer.targets.skippedPasses.empty()) data["passes_not_drawn"] = answer.targets.skippedPasses;
    }
    if (!report.skippedGpus.empty()) data["skipped_gpus"] = report.skippedGpus;
    if (unknown > 0) {
        data["not_measured"] = unmeasured;
        text += "\nNot measured (their cost is unknown, not zero): " + std::to_string(unknown) + ".";
    }
    if (!answer.targets.unlisted.empty()) data["unlisted"] = answer.targets.unlisted;
    if (frame.counted) {
        data["frame"] = {{"cycles_per_screen_pixel", costValue(frame.cyclesPerPixel)}, {"pixels", frame.pixels}};
        Json uncounted = Json::array();
        for (const FrameCostRow& row : frame.rows)
            if (!row.fragments) uncounted.push_back({{"shader", answer.rows[row.shader].shader}, {"reason", answer.targets.shaders[row.shader].uncounted}});
        if (!uncounted.empty()) {
            text += "\nNot in the shares (their pixels are unknown, not zero): " + std::to_string(uncounted.size()) + ".";
            data["uncounted"] = std::move(uncounted);
        }
    } else if (!answer.targets.frameError.empty()) {
        data["frame_error"] = answer.targets.frameError;
        text += "\nBy cycles alone: the frame's pixels were not counted. " + answer.targets.frameError;
    }
    // malioc takes a loop's constant bound, whatever uniform ends it sooner
    const std::string limits = frame.counted ? "\nEstimated cycles per pixel, the worst case, not time: a shader with a loop that a setting limits can cost far less.\n"
                                             : "\nEstimated cycles per pixel, not time.\n";
    if (frame.counted) data["unit"] = "estimated cycles per pixel, the worst case, not time: a shader with a loop that a setting limits can cost far less";
    job.succeed(text + limits + next, std::move(data));
}

// The fork_shader arguments that copy what this row draws with, "" when it has no fork
std::string forkCall(SceneProject* sceneProject, const DrawnShader& drawn) {
    const ForkTarget fork = forkTarget(sceneProject, drawn);
    Json args = Json::object();
    if (!fork.library.empty()) args["source"] = fork.library;
    switch (fork.kind) {
        case ForkTarget::Kind::None: return "";
        case ForkTarget::Kind::PostProcess:
            args["target"] = "post_process";
            if (fork.pass >= 0) args["pass_index"] = fork.pass;
            if (sceneProject) args["scene"] = sceneProject->id;
            return args.dump();
        case ForkTarget::Kind::Component:
        case ForkTarget::Kind::Material: break;
    }
    if (fork.uses.empty() || !sceneProject)
        return fork.library.empty() ? "{\"entity\": <one that draws with it>}" : "{\"entity\": <one that draws with it>, \"source\": \"" + fork.library + "\"}";
    args["entity"] = fork.uses.front().entity;
    args["scene"] = sceneProject->id;
    args["target"] = fork.kind == ForkTarget::Kind::Material ? "material" : "component";
    if (fork.kind == ForkTarget::Kind::Material) args["submesh"] = fork.uses.front().submesh;
    return args.dump();
}

// the GameObjects' paths, read once for each scene
class ScenePaths {
public:
    const std::string& path(SceneProject* scene, Entity entity) {
        const auto [it, inserted] = scenes.try_emplace(scene->id);
        if (inserted) it->second = McpRefs::entityPaths(scene);
        return it->second[entity];
    }

private:
    std::map<uint32_t, std::unordered_map<Entity, std::string>> scenes;
};

CostRow describeRow(Project* project, SceneProject* sceneProject, ScenePaths& paths, const DrawnShader& drawn) {
    CostRow row;
    row.source = sourceName(sourceOf(drawn.key));
    row.pass = drawn.pass;
    row.submesh = drawn.submesh;
    row.shader = shaderName(drawn.key);
    row.file = shaderFile(project, drawn.key);
    ShaderVersion version;
    std::string error;
    if (sourceOf(drawn.key) == ShaderSource::Project &&
        ShaderVersions::current(project, row.shader, ShaderPool::getShaderTypeFromKey(drawn.key), version, error)) row.version = std::move(version);
    row.fork = forkCall(sceneProject, drawn);
    row.userCount = drawn.entities.size();
    for (size_t i = 0; i < std::min(drawn.entities.size(), kUsersListed); i++) {
        row.users.push_back({{"id", drawn.entities[i]}, {"path", sceneProject ? paths.path(sceneProject, drawn.entities[i]) : std::string()}});
        // of a scene drawn over the one asked for
        if (drawn.sceneId != 0) row.users.back()["scene"] = drawn.sceneId;
    }
    return row;
}

void startCosts(const CallPtr& call, Project* project, SceneProject* sceneProject, const ShaderTargets& targets, const std::string& what,
                double replySeconds = kCostReplySeconds) {
    const Json& args = call->args();
    auto answer = std::make_shared<CostAnswer>();
    answer->what = what;
    answer->targets = targets;
    answer->snapshots = ShaderVersions::folderOf(project);
    answer->device = project->settings().getDeviceSettings();
    answer->limit = static_cast<size_t>(std::max<long long>(1, args.value("limit", 10LL)));
    ShaderCostRequest request;
    if (args.contains("gpus") && args["gpus"].is_array()) {
        for (const Json& gpu : args["gpus"])
            if (gpu.is_string()) request.gpus.push_back(gpu.get<std::string>());
    }
    ScenePaths paths;
    for (const DrawnShader& drawn : targets.shaders) {
        request.shaders.push_back(drawn.key);
        answer->rows.push_back(describeRow(project, drawn.sceneId != 0 ? project->getScene(drawn.sceneId) : sceneProject, paths, drawn));
    }

    const std::shared_ptr<ShaderCostJob> costs = ShaderCostService::get().analyze(project, request);
    JobPtr job = call->ctx().jobs().create("shader_cost", "Shader cost of " + what);
    job->setCancelHandler([costs]() { costs->cancel(); });
    // its own thread: a Background worker waiting for the service's Background work could leave none to do it
    std::thread([costs, job, answer]() {
        const std::string step = "measuring " + std::to_string(answer->rows.size()) + " shader(s)";
        while (!costs->wait(100)) job->setProgress(costs->progress(), step);
        finishCosts(*job, costs->report(), *answer);
    }).detach();
    replyWhenJobDone(call, job, true, replySeconds, [](const McpJob& finished) {
        return finished.status() == JobStatus::Succeeded ? ToolResult::success(finished.message(), finished.result())
                                                         : ToolResult::error(finished.message(), finished.result());
    });
}

// ---- compare_to

// At most kPictureSize on its longer side, each pixel the mean of the ones it stands for
PoseImage smallPicture(int width, int height, const std::vector<unsigned char>& rgba) {
    const int factor = std::max(1, (std::max(width, height) + kPictureSize - 1) / kPictureSize);
    PoseImage small(width / factor, height / factor);
    for (int y = 0; y < small.getHeight(); y++) {
        for (int x = 0; x < small.getWidth(); x++) {
            unsigned int sum[3] = {0, 0, 0};
            for (int v = 0; v < factor; v++)
                for (int u = 0; u < factor; u++)
                    for (int c = 0; c < 3; c++) sum[c] += rgba[(static_cast<size_t>(y * factor + v) * width + x * factor + u) * 4 + c];
            uint8_t* pixel = small.data() + (static_cast<size_t>(y) * small.getWidth() + x) * 4;
            for (int c = 0; c < 3; c++) pixel[c] = static_cast<uint8_t>(sum[c] / static_cast<unsigned int>(factor * factor));
            pixel[3] = 255;
        }
    }
    return small;
}

// Before, after and their difference beside each other
bool comparePicture(const FloatImage& before, const FloatImage& after, const std::string& where, std::vector<ToolImage>& images) {
    if (before.empty() || before.width != after.width || before.height != after.height) return false;
    const std::pair<std::string, std::vector<unsigned char>> pictures[] = {
        {"before" + where, toRgba8(before)}, {"after", toRgba8(after)}, {"difference x8", differenceRgba8(before, after)}};
    constexpr int kGap = 8, kLabel = PoseImage::GLYPH_HEIGHT + 4;
    PoseImage sheet;
    int x = 0;
    for (const auto& [label, rgba] : pictures) {
        const PoseImage picture = smallPicture(before.width, before.height, rgba);
        if (sheet.isEmpty()) sheet.create(picture.getWidth() * 3 + kGap * 2, picture.getHeight() + kLabel, PoseColor(24, 24, 24, 255));
        sheet.drawText(x + 2, 2, label, PoseColor(255, 255, 255, 255));
        sheet.blit(picture, x, kLabel);
        x += picture.getWidth() + kGap;
    }
    std::vector<uint8_t> png;
    if (!sheet.encodePng(png)) return false;
    images.push_back({Base64::encode(png.data(), png.size()), "image/png"});
    return true;
}

// The project's next undo step, when undoing it gives the version compared to; 0 otherwise
uint64_t undoStepTo(Project* project, const ShaderCompareReport& report) {
    CommandHistory* history = project->getProjectCommandHistory();
    const UndoEntry* top = history ? history->top() : nullptr;
    if (!top) return 0;
    std::map<std::filesystem::path, std::string_view> now, then;
    const auto read = [project, &report](const ShaderVersion& version, std::map<std::filesystem::path, std::string_view>& files) {
        for (const auto& [path, content] : version.files) files[ShaderVersions::fileOf(project, report.shader, path)] = content;
    };
    read(report.after, now);
    read(report.before, then);
    bool ours = false;
    for (const StepFile& file : top->cmd->stepFiles(true)) {
        const auto found = now.find(file.path.lexically_normal());
        if (found == now.end()) continue;
        ours = true;
        if (file.next) found->second = *file.next;
        else now.erase(found);
    }
    return ours && now == then ? top->info.id : 0;
}

std::string compareNext(Project* project, const ShaderCompareReport& report) {
    switch (report.verdict) {
        case CompareVerdict::Keep:
            if (report.device) return "Keep it. Report what the phone said and what it did not: a GPU time inside the noise is no gain.";
            return "Keep it. Change one more thing, or stop and report the cycles before and after per GPU: they are an estimate, not a frame time.";
        case CompareVerdict::Review:
            if (std::any_of(report.reasons.begin(), report.reasons.end(), [](const CompareReason& reason) { return reason.code == "loop_maximum_changed"; }))
                return "Put the loop's old maximum back and compare again.";
            return "Do not call it done: fix what the reasons name, or tell the user and let them decide.";
        case CompareVerdict::Revert: break;
    }
    if (const uint64_t step = undoStepTo(project, report))
        return "Put it back: undo {\"scope\": \"project\", \"expect_top_id\": " + std::to_string(step) + "}. Then try another change; stop after three without a gain.";
    if (report.before.sameSources(report.after)) return "Nothing changed since " + report.comparedTo + ": change one thing, then compare again.";
    if (report.beforeSnapshot.empty()) return "Put the files back as they were. Then try another change; stop after three without a gain.";
    return "Put it back: restore_shader {\"snapshot\": \"" + report.beforeSnapshot + "\"}. Then try another change; stop after three without a gain.";
}

void finishCompare(McpJob& job, Project* project, const ShaderCompareReport& report) {
    if (!report.ok()) {
        switch (report.costError.kind) {
            case CostErrorKind::None: job.fail(report.error); return;
            case CostErrorKind::Cancelled: job.markCancelled("Shader comparison cancelled."); return;
            case CostErrorKind::ToolMissing:
            case CostErrorKind::ToolDisabled:
                job.fail(missingToolText(report.setup), {{"error", toJson(report.costError)}, {"setup", toJson(report.setup)}});
                return;
            default: job.fail(report.error, {{"error", toJson(report.costError)}}); return;
        }
    }
    Json data = toJson(report);
    data["unit"] = "estimated cycles per pixel (vertex: per vertex), not time";
    data["next"] = compareNext(project, report);
    std::vector<ToolImage> images;
    comparePicture(report.beforeImage, report.afterImage, "", images);
    if (report.device) comparePicture(report.device->beforeImage, report.device->afterImage, ", phone", images);
    if (!images.empty()) job.setImages(std::move(images));
    const std::string text = verdictText(report) + "\nEstimated cycles, not time" + (report.tier ? ", " + tierText(*report.tier) : "") + ".\n" + data["next"].get<std::string>();
    job.succeed(text, std::move(data));
}

// R48: then on the phone, with the versions the comparison read. A new version that does not compile has nothing to run.
void comparePhone(const JobPtr& job, Project* project, const ShaderCompareReport& compared, const std::shared_ptr<const DeviceComparePlan>& plan) {
    auto report = std::make_shared<ShaderCompareReport>(compared);
    if (!report->ok() || !report->compileError.empty()) {
        finishCompare(*job, project, *report);
        return;
    }
    const std::shared_ptr<DeviceComparison> phone = DeviceComparison::start(plan, report->before, report->after, report->tolerance);
    // not held by the job, which stays in memory once it is done
    job->setCancelHandler([running = std::weak_ptr<DeviceComparison>(phone)]() {
        if (const std::shared_ptr<DeviceComparison> held = running.lock()) held->cancel();
    });
    jasperengine::thread::spawnNamed("je-phone-wait", [phone, job, project, report]() {
        while (!phone->done()) {
            job->setProgress(0.3f + 0.7f * phone->progress(), phone->step());
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        getEditorHost().enqueueMainThreadTask([phone, job, project, report]() {
            const DeviceCompareReport& device = phone->report();
            if (device.cancelled) {
                job->markCancelled("Shader comparison cancelled." + (device.left.empty() ? std::string() : " " + device.left));
                return;
            }
            addDevice(*report, device);
            finishCompare(*job, project, *report);
        });
    }).detach();
}

// What to measure for a comparison on a phone: its own core, then the project's GPUs; none (the project's) when it is
// not a Mali the tool has
std::vector<std::string> phoneFirst(Project* project, const std::string& phone) {
    const std::vector<std::string> known = ShaderCostService::get().status()->gpus;
    const std::string core = phoneGpu(phone, known).core;
    if (core.empty()) return {};
    std::vector<std::string> gpus = {core};
    for (const TargetGpu& gpu : effectiveTargetGpus(project->settings().getShaderCostGpus()))
        if (gpu.core != core && std::find(known.begin(), known.end(), gpu.core) != known.end()) gpus.push_back(gpu.core);
    return gpus;
}

void startCompare(const CallPtr& call, Project* project, const ShaderTargets& targets, uint32_t sceneId, const CostDevice& drawnBy) {
    const Json& args = call->args();
    ShaderCompareRequest request;
    request.compareTo = args["compare_to"].get<std::string>();
    request.sceneId = sceneId;
    if (args.value("tolerance", std::string()) == toleranceName(ImageTolerance::Similar)) request.tolerance = ImageTolerance::Similar;
    const std::string view = args.value("view", std::string());
    for (CompareView known : {CompareView::Preview, CompareView::Scene, CompareView::None})
        if (view == compareViewName(known)) request.view = known;
    if (args.contains("gpus") && args["gpus"].is_array()) {
        for (const Json& gpu : args["gpus"])
            if (gpu.is_string()) request.gpus.push_back(gpu.get<std::string>());
    }
    request.tier = targets.tier;
    if (request.gpus.empty() && !drawnBy.gpu.empty()) request.gpus = phoneFirst(project, drawnBy.gpu);
    // of a GameObject that draws with the engine's shaders too, the project's
    const bool anyFork = std::any_of(targets.shaders.begin(), targets.shaders.end(), [](const DrawnShader& drawn) { return sourceOf(drawn.key) == ShaderSource::Project; });
    for (const DrawnShader& drawn : targets.shaders)
        if (!anyFork || sourceOf(drawn.key) == ShaderSource::Project) request.shaders.push_back(drawn.key);

    std::shared_ptr<const DeviceComparePlan> plan;
    if (args.contains("device")) {
        DeviceCompareRequest wanted;
        wanted.device = args["device"].get<std::string>();
        wanted.input = args.value("input_script", std::string());
        wanted.sceneId = sceneId;
        std::string error;
        const ShaderKey key = request.shaders.front();
        plan = planDeviceCompare(project, shaderBase(key), ShaderPool::getShaderTypeFromKey(key), wanted, error);
        if (!plan) {
            call->fail("device: " + error + ".");
            return;
        }
    }

    const std::shared_ptr<ShaderComparison> comparison = ShaderComparison::start(project, request);
    if (comparison->done()) {
        call->fail(comparison->report().error);
        return;
    }
    JobPtr job = call->ctx().jobs().create("shader_compare", "Comparing " + comparison->report().shader + " to " + request.compareTo);
    // the phone takes most of the time
    followComparison(job, comparison, [job, project, plan](McpJob& finished, const ShaderCompareReport& report) {
        if (plan) comparePhone(job, project, report, plan);
        else finishCompare(finished, project, report);
    }, plan ? 0.3f : 1.0f);
    replyWhenJobDone(call, job, true, kCostReplySeconds, [](const McpJob& finished) {
        if (finished.status() != JobStatus::Succeeded) return ToolResult::error(finished.message(), finished.result());
        ToolResult result = ToolResult::success(finished.message(), finished.result());
        result.images = finished.images();
        return result;
    });
}

void restoreShaderTool(const CallPtr& call) {
    Project* project = call->ctx().project();
    ShaderVersion version;
    std::string error;
    bool changed = false;
    if (!ShaderVersions::load(ShaderVersions::folderOf(project), call->args()["snapshot"].get<std::string>(), version, error) ||
        !ShaderVersions::restore(project, version, error, &changed)) {
        call->fail("Nothing was restored: " + error + ".");
        return;
    }
    Json files = Json::array();
    if (changed)
        for (const auto& [path, content] : version.files) files.push_back(path);
    call->ok(changed ? "Restored " + version.shader + "." : version.shader + " already has these sources: nothing changed.",
             {{"shader", version.shader}, {"changed", changed}, {"files", files}});
}

void replySceneCosts(const CallPtr& call, Project* project, SceneProject* open, const std::string& what, const ShaderTargets& targets, double replySeconds) {
    if (!targets.shaders.empty()) {
        startCosts(call, project, open, targets, what, replySeconds);
        return;
    }
    std::string why = what + " draws nothing that can be measured.";
    for (const std::string& unlisted : targets.unlisted) why += " " + unlisted;
    call->fail(why);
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
    const bool compare = args.contains("compare_to") && args["compare_to"].is_string();
    if (compare && shader.empty() && !byEntity) {
        call->fail("compare_to compares one shader of the project: give shader, or entity.");
        return;
    }
    if (!compare && (args.contains("view") || args.contains("tolerance"))) {
        call->fail("view and tolerance say how compare_to looks at two versions: give compare_to too.");
        return;
    }
    if (!compare && args.contains("device")) {
        call->fail("device compares two versions on a phone: give compare_to too.");
        return;
    }
    if (args.contains("input_script") && !args.contains("device")) {
        call->fail("input_script is what the phone replays: give device too.");
        return;
    }
    // whose device tier the variants are of: the phone's they are compared on, else the first GPU's asked for
    CostDevice drawnBy;
    if (args.contains("gpus") && args["gpus"].is_array() && !args["gpus"].empty() && args["gpus"][0].is_string()) drawnBy = args["gpus"][0].get<std::string>();
    if (args.contains("device"))
        if (const std::optional<CostDevice> phone = comparedPhone(project->getProjectInternalPath(), args["device"].get<std::string>())) drawnBy = *phone;
    std::string error;
    if (!shader.empty()) {
        const ShaderTargets targets = namedShaders(project, shader, error, drawnBy);
        if (targets.shaders.empty()) call->fail(error);
        else if (compare) startCompare(call, project, targets, 0, drawnBy);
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
        const int count = static_cast<int>(submeshCount(sceneProject->scene, entity));
        if (submesh >= count) {
            call->fail(McpRefs::entityPath(sceneProject, entity) + (count ? " has submeshes 0.." + std::to_string(count - 1) + "." : " has no Mesh: leave submesh out."));
            return;
        }
    }

    const uint32_t sceneId = sceneProject->id;
    if (entity == NULL_ENTITY) {
        // the whole scene: by the work each shader is in the Game camera's frame (R39)
        const auto coverage = std::make_shared<ShaderCoverageRun>(project, sceneId, drawnBy.gpu);
        const auto started = std::chrono::steady_clock::now();
        App& app = call->ctx().app();
        call->waitUntil([coverage, &app]() {
            app.requestContinuousFrames(1.0);
            return coverage->update();
        }, kCoverageMs, [call, project, sceneId, coverage, started](bool) {
            coverage->stop("Counting them took too long.");
            SceneProject* open = project->getScene(sceneId);
            if (!open || !open->scene) {
                call->fail("The scene was closed.");
                return;
            }
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            replySceneCosts(call, project, open, "the scene " + open->name, coverage->targets(), std::max(5.0, kCostReplySeconds - seconds));
        });
        return;
    }

    // a mesh that has drawn once knows its variants; one that never will gives the ones it would load with
    sceneProject->needUpdateRender = true;
    call->waitUntil([project, sceneId]() {
        SceneProject* open = project->getScene(sceneId);
        if (!open || !open->scene) return true;
        if (sceneLoaded(open->scene)) return true;
        open->needUpdateRender = true;
        return false;
    }, kMeshLoadMs, [call, project, sceneId, entity, submesh, compare, drawnBy](bool) {
        SceneProject* open = project->getScene(sceneId);
        if (!open || !open->scene) {
            call->fail("The scene was closed.");
            return;
        }
        const ShaderTargets targets = entityShaders(project, open, entity, submesh, drawnBy);
        if (compare && !targets.shaders.empty()) startCompare(call, project, targets, sceneId, drawnBy);
        else replySceneCosts(call, project, open, McpRefs::entityPath(open, entity), targets, kCostReplySeconds);
    });
}

}

void followComparison(const std::shared_ptr<McpJob>& job, const std::shared_ptr<ShaderComparison>& comparison,
                      std::function<void(McpJob& job, const ShaderCompareReport& report)> finish, float share) {
    const std::weak_ptr<ShaderComparison> running = comparison;
    job->setCancelHandler([running]() {
        if (const std::shared_ptr<ShaderComparison> held = running.lock()) held->cancel();
    });
    comparison->setOnProgress([job, running, share]() {
        if (const std::shared_ptr<ShaderComparison> held = running.lock()) job->setProgress(held->progress() * share, held->step());
    });
    comparison->setOnFinished([job, running, finish = std::move(finish)]() {
        if (const std::shared_ptr<ShaderComparison> held = running.lock()) finish(*job, held->report());
    });
}

void registerShaderCostTools(McpRegistry& registry) {
    using namespace schema;
    ToolDef tool;
    tool.name = "analyze_shader";
    tool.title = "Analyze Shader";
    tool.description =
        "What shaders cost on phone GPUs: estimated cycles per pixel, the limiting unit and what to change, from Arm's Mali Offline "
        "Compiler. Use it when a material, effect or shader is too slow on phones. By shader, by entity, or (neither) every shader of "
        "a scene, by share of frame shading. compare_to: did an edit of a fork make it cheaper with the same look: verdict "
        "keep, review or revert. Whether a shader compiles: check_shader. Slow frames: get_frame_times.";
    tool.inputSchema = object({
        {"shader", string("Fork path, library:<name> or built-in spec (mesh:Ult,Uv1).")},
        {"entity", entityRef()},
        {"submesh", integer("", 0, 1024)},
        {"scene", sceneRef()},
        {"gpus", array(string(""), "Default: the project's. E.g. Mali-G57.")},
        {"limit", withDefault(integer("", 1, kMostListed), 10)},
        {"compare_to", string("A snapshot id of an earlier result, engine (what it was forked from) or committed.")},
        {"view", stringEnum("preview: a sphere and a quad; scene: the Game camera.", {"preview", "scene", "none"})},
        {"tolerance", withDefault(stringEnum("", {"identical", "similar"}), "identical")},
        {"device", string("With compare_to: also run both on this Android phone (or auto): GPU time and look.")},
        {"input_script", string("With device: the .input.json both replay.")}
    });
    tool.annotations.readOnly = true;
    tool.annotations.idempotent = true;
    // it runs on the phone what the project's build is not, and gives it back
    tool.writesFiles = [](const Json& args) { return args.contains("device"); };
    tool.handler = analyzeShaderTool;
    registry.addTool(std::move(tool));

    ToolDef restore;
    restore.name = "restore_shader";
    restore.title = "Restore Shader";
    restore.description = "Put a fork's files back as an analyze_shader snapshot has them, as one undo step of scope project.";
    restore.inputSchema = object({{"snapshot", string("")}}, {"snapshot"});
    restore.annotations.destructive = true;
    restore.annotations.idempotent = true;
    restore.handler = restoreShaderTool;
    registry.addTool(std::move(restore));
}

}
