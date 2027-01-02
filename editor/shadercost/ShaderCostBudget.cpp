// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostBudget.h"

#include "EditorHost.h"
#include "Project.h"
#include "Scene.h"
#include "device/DeviceTypes.h"
#include "jobs/JobSystem.h"
#include "shader/ShaderBuilder.h"
#include "shadercost/ShaderCoverage.h"
#include "shadercost/ShaderFrameCost.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <future>
#include <map>
#include <memory>
#include <thread>
#include <utility>

namespace jasperengine::editor::shadercost {

namespace {

    // about a frame: a step of the count is one
    constexpr std::chrono::milliseconds kCoverageStep(8);
    constexpr int kJobWaitMs = 50;

    // "6", "12.5"
    std::string limitText(double limit) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.6g", limit);
        return text;
    }

    std::string cyclesNumber(double cycles) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", cycles);
        return text;
    }

    std::string overText(double value, double limit) {
        char text[64];
        std::snprintf(text, sizeof(text), ", the limit is %.6g (+%.0f%%)", limit, (value / limit - 1.0) * 100.0);
        return text;
    }

    const char* basisNote(CostBasis basis) {
        return basis == CostBasis::Total ? " (all of its code: malioc cannot bound its longest path)" : "";
    }

    const char* mostNote(const BudgetShader& shader) {
        return shader.bound == CostBound::AtMost ? "at most " : "";
    }

    std::string clause(std::string sentence) {
        while (!sentence.empty() && sentence.back() == '.') sentence.pop_back();
        return sentence;
    }

    // Why a shader has no fragment cost on `gpu`, "" when it has one
    std::string unmeasured(const ShaderCostReport& report, size_t shader, const std::string& gpu) {
        if (shader >= report.shaders.size()) return "it was not measured";
        const ShaderCostEntry& entry = report.shaders[shader];
        const ShaderStageCost* cost = entry.cost(gpu, CostStage::Fragment);
        if (cost && cost->cost()) return "";
        if (entry.error) return clause(entry.error.message);
        for (const ShaderCostEntry::Failure& failure : entry.failures)
            if (failure.gpu == gpu && failure.stage == CostStage::Fragment) return clause(failure.error.message);
        return "malioc gave no cost for it";
    }

    std::string shaderOf(const ShaderTargets& targets, size_t shader) {
        return shaderName(targets.shaders[shader].key);
    }

    BudgetCheck checkShaders(const TargetGpu& gpu, const ShaderTargets& targets, const ShaderCostReport& report) {
        BudgetCheck check;
        check.metric = kShaderCyclesMetric;
        check.gpu = gpu.core;
        check.limit = gpu.maxShaderCycles;
        std::vector<std::string> failed;
        for (size_t i = 0; i < targets.shaders.size(); i++) {
            const std::string why = unmeasured(report, i, gpu.core);
            if (!why.empty()) {
                failed.push_back(shaderOf(targets, i) + " (" + why + ")");
                continue;
            }
            const ShaderStageCost& cost = *report.shaders[i].cost(gpu.core, CostStage::Fragment);
            check.shaders.push_back({i, *cost.cost(), cost.basis(), std::nullopt, costBound(cost)});
        }
        std::stable_sort(check.shaders.begin(), check.shaders.end(), [](const BudgetShader& a, const BudgetShader& b) { return a.cycles > b.cycles; });
        if (!check.shaders.empty()) check.value = check.shaders.front().cycles;
        const size_t over = std::count_if(check.shaders.begin(), check.shaders.end(), [&check](const BudgetShader& shader) { return shader.cycles > check.limit; });
        check.shaders.resize(std::min(check.shaders.size(), std::max<size_t>(over, 1)));
        if (over > 0) {
            check.state = BudgetState::Over;
            for (const std::string& shader : failed) check.unknown.push_back("not measured: " + shader);
        } else if (!failed.empty()) {
            check.problem = "not measured: " + namesText(failed);
        } else {
            check.state = BudgetState::Within;
        }
        for (const std::string& sentence : targets.unlisted) check.unknown.push_back(clause(sentence));
        return check;
    }

    BudgetCheck checkFrame(const TargetGpu& gpu, const ShaderTargets& targets, const ShaderCostReport& report) {
        BudgetCheck check;
        check.metric = kFrameCyclesMetric;
        check.gpu = gpu.core;
        check.limit = gpu.maxFrameCycles;
        const FrameCost frame = frameCost(targets, report, gpu.core);
        if (!frame.counted) {
            check.problem = "the frame's pixels were not counted: " + (targets.frameError.empty() ? "no frame was drawn" : clause(targets.frameError));
            return check;
        }
        check.value = frame.cyclesPerPixel;
        std::vector<std::string> failed;
        for (const FrameCostRow& row : frame.rows) {
            const DrawnShader& drawn = targets.shaders[row.shader];
            if (row.work) {
                if (*row.work > 0.0) check.shaders.push_back({row.shader, *row.cycles, report.shaders[row.shader].cost(gpu.core, CostStage::Fragment)->basis(), row.share, row.bound});
                continue;
            }
            if (!row.cycles) failed.push_back(shaderOf(targets, row.shader) + " (" + unmeasured(report, row.shader, gpu.core) + ")");
            else check.unknown.push_back("the pixels of " + shaderOf(targets, row.shader) + " are unknown (" + clause(drawn.uncounted) + ")");
        }
        for (const std::string& sentence : targets.unlisted) check.unknown.push_back(clause(sentence));
        if (frame.cyclesPerPixel > check.limit) {
            check.state = BudgetState::Over;
            for (const std::string& shader : failed) check.unknown.push_back("not measured: " + shader);
        } else if (!failed.empty()) {
            check.problem = "not measured: " + namesText(failed);
        } else {
            check.state = BudgetState::Within;
        }
        return check;
    }

    // Every limit of `gpus`, unchecked for one reason
    void uncheck(const std::vector<TargetGpu>& gpus, const std::string& why, std::vector<BudgetCheck>& checks) {
        for (const TargetGpu& gpu : gpus) {
            for (const auto& [metric, limit] : {std::pair<const char*, double>{kShaderCyclesMetric, gpu.maxShaderCycles}, {kFrameCyclesMetric, gpu.maxFrameCycles}}) {
                if (limit <= 0.0) continue;
                BudgetCheck check;
                check.metric = metric;
                check.gpu = gpu.core;
                check.limit = limit;
                check.problem = clause(why);
                checks.push_back(std::move(check));
            }
        }
    }

    // The editor is closing: it runs no task any more
    struct Stopped : std::exception {};

    // Runs `body` between two frames of the editor, or right here on the command line, and waits for it
    void onMainThread(const std::function<void()>& body) {
        const auto done = std::make_shared<std::promise<void>>();
        std::future<void> ended = done->get_future();
        getEditorHost().enqueueMainThreadTask([done, &body]() {
            try {
                body();
                done->set_value();
            } catch (...) {
                done->set_exception(std::current_exception());
            }
        });
        try {
            ended.get();
        } catch (const std::future_error&) {
            throw Stopped();
        }
    }

    class Run {
    public:
        Run(Project* project, const BudgetRequest& request, ShaderCostService& service):
            project(project), settings(request.settings ? request.settings : project), request(request), service(service) {}

        BudgetReport report;

        void all() {
            std::vector<TargetGpu> gpus = request.gpus;
            ToolSearch search;
            onMainThread([&]() {
                const std::vector<TargetGpu>& targets = targetGpus(settings);
                report.mainGpu = mainGpu(targets);
                if (gpus.empty()) gpus = targets;
                search = ShaderCostService::searchFor(project);
            });
            report.limits = hasLimits(gpus);
            if ((!report.limits && !request.everything) || !go("Looking for the Mali Offline Compiler")) return;
            const std::shared_ptr<const ShaderCostStatus> tool = look(search);
            if (tool->state != ShaderCostStatus::State::Ready) {
                report.error = {tool->detection.disabled ? CostErrorKind::ToolDisabled : CostErrorKind::ToolMissing, tool->setup.message};
                report.setup = tool->setup;
                uncheck(gpus, report.error.message, report.general);
                return;
            }
            report.tool = tool->detection.install;
            for (const TargetGpu& gpu : gpus) {
                if (std::find(tool->gpus.begin(), tool->gpus.end(), gpu.core) == tool->gpus.end())
                    uncheck({gpu}, "Mali Offline Compiler " + report.tool->version + " does not support this GPU: choose another in quality.shader_cost.gpus", report.general);
                else if (request.everything || hasLimits({gpu})) measured.push_back(gpu);
            }
            if (request.scenes.empty()) uncheck(measured, "the build has no scene", report.general);
            if (measured.empty() || request.scenes.empty()) return;
            // what a file holds now, not what an earlier run read of it
            ShaderBuilder::dropSourceSnapshots();
            groupByTier();
            for (uint32_t id : request.scenes)
                if (!scene(id)) return;
            // a scene that is only drawn over others has no frame of its own; that is no answer when no scene has one
            const bool anyCamera = std::any_of(report.scenes.begin(), report.scenes.end(), [](const SceneBudget& scene) { return scene.camera; });
            for (SceneBudget& scene : report.scenes) {
                // a frame of its UI alone was counted, and stays
                if (scene.camera || scene.targets.framePixels > 0.0) continue;
                const auto ownFrame = [](const BudgetCheck& check) { return check.metric == kFrameCyclesMetric; };
                if (anyCamera) scene.checks.erase(std::remove_if(scene.checks.begin(), scene.checks.end(), ownFrame), scene.checks.end());
                else for (BudgetCheck& check : scene.checks)
                    if (ownFrame(check)) check.problem += ". The scene has no camera";
            }
        }

    private:
        Project* project;
        Project* settings;   // the build's
        const BudgetRequest& request;
        ShaderCostService& service;
        std::vector<TargetGpu> measured;
        // GPUs whose phones get one device tier, so the same variants
        struct TierGpus {
            DeviceTier tier;
            std::vector<TargetGpu> gpus;
        };
        std::vector<TierGpus> tiers;

        void groupByTier() {
            onMainThread([&]() {
                for (const TargetGpu& gpu : measured) {
                    const DeviceTier tier = gpuTier(gpu.core, settings);
                    auto group = std::find_if(tiers.begin(), tiers.end(), [tier](const TierGpus& other) { return other.tier == tier; });
                    if (group == tiers.end()) group = tiers.insert(tiers.end(), {tier, {}});
                    group->gpus.push_back(gpu);
                }
            });
        }

        // It starts malioc, which the main thread never does: the command line runs all of this there
        std::shared_ptr<const ShaderCostStatus> look(const ToolSearch& search) {
            if (!jobs::isMainThread()) return service.lookNow(search);
            return std::async(std::launch::async, [&]() { return service.lookNow(search); }).get();
        }

        bool go(const std::string& step) {
            if (request.progress && !request.progress(step)) report.cancelled = true;
            return !report.cancelled;
        }

        // Unloads a scene this run loaded, unless the editor uses it by now. On the main thread.
        void release(uint32_t id) {
            SceneProject* held = project->getScene(id);
            if (!held || !held->scene || held->opened) return;
            for (const SceneProject& other : project->getScenes()) {
                if (!other.opened || !other.scene) continue;
                const std::vector<uint32_t> children = project->getChildScenes(other.id);
                if (std::find(children.begin(), children.end(), id) != children.end()) return;
            }
            project->deleteSceneProject(held);
        }

        // false when it was cancelled
        bool scene(uint32_t id) {
            SceneBudget budget;
            budget.sceneId = id;
            bool loaded = false;
            bool there = false;
            onMainThread([&]() {
                SceneProject* found = project->getScene(id);
                if (!found) return;
                budget.name = found->name;
                budget.path = FileUtils::pathToGenericUtf8(found->filepath);
                if (!found->scene && !found->filepath.empty()) {
                    project->loadScene(found->filepath, false, false, true);
                    found = project->getScene(id);
                    loaded = found && found->scene;
                }
                there = found && found->scene;
                budget.camera = there && !project->isNoCameraRendering(id);
            });
            if (!there) {
                budget.problem = "the scene cannot be read";
                uncheck(measured, budget.problem, budget.checks);
                report.scenes.push_back(std::move(budget));
                return true;
            }
            // whatever ends this, the scene unloads
            try {
                for (const TierGpus& tier : tiers) {
                    SceneBudget one = budget;
                    one.tier = DeviceNames::tier(tier.tier);
                    const std::string step = "Measuring shaders of " + budget.name + (tiers.size() > 1 ? " on " + one.tier + " devices" : "");
                    if (!go(step) || !measureScene(one, tier, step)) break;
                    report.scenes.push_back(std::move(one));
                }
            } catch (...) {
                if (loaded) onMainThread([&]() { release(id); });
                throw;
            }
            if (loaded) onMainThread([&]() { release(id); });
            return !report.cancelled;
        }

        bool measureScene(SceneBudget& budget, const TierGpus& tier, const std::string& step) {
            const uint32_t id = budget.sceneId;
            const std::string& phone = tier.gpus.front().core;   // any of them gives the tier
            if (std::any_of(tier.gpus.begin(), tier.gpus.end(), [](const TargetGpu& gpu) { return gpu.maxFrameCycles > 0.0; })) {
                if (!countFrame(budget, phone)) return false;
            } else {
                onMainThread([&]() {
                    SceneProject* open = project->getScene(id);
                    if (open && open->scene) budget.targets = sceneShaders(project, open, phone, settings);
                });
            }
            // a game that plays with a simulated tier draws that one, whatever was asked for
            if (budget.targets.tier && budget.targets.tier->tier != tier.tier) {
                budget.problem = "the game plays as a " + std::string(DeviceNames::tier(budget.targets.tier->tier)) + " device, and phones with this GPU are " + budget.tier +
                                 " ones: stop it, or simulate their tier";
                uncheck(tier.gpus, budget.problem, budget.checks);
                return true;
            }
            ShaderCostRequest wanted;
            for (const TargetGpu& gpu : tier.gpus) wanted.gpus.push_back(gpu.core);
            std::shared_ptr<ShaderCostJob> job;
            onMainThread([&]() {
                for (const DrawnShader& drawn : budget.targets.shaders) {
                    wanted.shaders.push_back(drawn.key);
                    BudgetSubject subject;
                    subject.name = shaderName(drawn.key);
                    subject.file = shaderFile(project, drawn.key);
                    subject.users = usersText(project, id, drawn);
                    subject.entity = drawn.entities.empty() ? NULL_ENTITY : drawn.entities.front();
                    subject.sceneId = drawn.sceneId != 0 ? drawn.sceneId : id;
                    budget.subjects.push_back(std::move(subject));
                }
                if (!wanted.shaders.empty()) job = service.analyze(project, wanted);
            });
            if (job) {
                while (!job->wait(kJobWaitMs))
                    if (!go(step)) job->cancel();
                if (report.cancelled) return false;
                budget.report = job->report();
                if (!budget.report.ok()) {
                    budget.problem = clause(budget.report.error.message);
                    uncheck(tier.gpus, budget.problem, budget.checks);
                    return true;
                }
            }
            budget.checks = checkBudgets(tier.gpus, budget.targets, budget.report);
            return true;
        }

        bool countFrame(SceneBudget& budget, const std::string& phone) {
            std::shared_ptr<ShaderCoverageRun> count;
            const std::string step = "Counting the pixels of " + budget.name;
            onMainThread([&]() { count = std::make_shared<ShaderCoverageRun>(project, budget.sceneId, phone, settings); });
            try {
                for (bool done = false; !done;) {
                    const bool running = go(step);
                    onMainThread([&]() {
                        if (!running) count->stop("Cancelled.");
                        done = count->update();
                        if (!done) return;
                        budget.targets = count->targets();
                        count.reset();
                    });
                    if (!done) std::this_thread::sleep_for(kCoverageStep);
                }
            } catch (const Stopped&) {
                // its GPU resources are the main thread's, which is gone with the process soon
                static_cast<void>(new std::shared_ptr<ShaderCoverageRun>(std::move(count)));
                throw;
            }
            return !report.cancelled;
        }
    };

    BudgetFinding findingOf(const SceneBudget& scene, const BudgetCheck& check, BudgetFinding::Kind kind) {
        BudgetFinding finding;
        finding.kind = kind;
        finding.metric = check.metric;
        finding.gpu = check.gpu;
        finding.scene = scene.path.empty() ? scene.name : scene.path;
        finding.file = scene.path;
        return finding;
    }

    std::string uncheckedText(const BudgetCheck& check) {
        return check.metric + " on " + check.gpu + " cannot be checked: " + check.problem;
    }

}

std::string namesText(const std::vector<std::string>& items, const char* separator) {
    std::string text;
    const size_t shown = items.size() > 3 ? 2 : items.size();
    for (size_t i = 0; i < shown; i++) text += (text.empty() ? "" : separator) + items[i];
    if (items.size() > shown) text += " and " + std::to_string(items.size() - shown) + " more";
    return text;
}

const char* budgetStateName(BudgetState state) {
    switch (state) {
        case BudgetState::Within: return "within";
        case BudgetState::Over: return "over";
        case BudgetState::Unchecked: return "cannot_be_checked";
    }
    return "";
}

bool hasLimits(const std::vector<TargetGpu>& gpus) {
    return std::any_of(gpus.begin(), gpus.end(), [](const TargetGpu& gpu) { return gpu.maxShaderCycles > 0.0 || gpu.maxFrameCycles > 0.0; });
}

bool hasLimits(Project* project) {
    return hasLimits(targetGpus(project));
}

std::vector<BudgetCheck> checkBudgets(const std::vector<TargetGpu>& gpus, const ShaderTargets& targets, const ShaderCostReport& report) {
    std::vector<BudgetCheck> checks;
    for (const TargetGpu& gpu : gpus) {
        if (gpu.maxShaderCycles > 0.0) checks.push_back(checkShaders(gpu, targets, report));
        if (gpu.maxFrameCycles > 0.0) checks.push_back(checkFrame(gpu, targets, report));
    }
    for (BudgetCheck& check : checks)
        if (targets.tier) check.tier = DeviceNames::tier(targets.tier->tier);
    return checks;
}

BudgetReport runBudgets(Project* project, const BudgetRequest& request, ShaderCostService& service) {
    Run run(project, request, service);
    try {
        run.all();
    } catch (const Stopped&) {
        run.report.cancelled = true;
    }
    return std::move(run.report);
}

std::vector<uint32_t> buildScenes(Project* project) {
    std::vector<uint32_t> ids;
    for (const SceneProject& scene : project->getScenes())
        if (scene.inBuild && !scene.filepath.empty()) ids.push_back(scene.id);
    return ids;
}

nlohmann::json analyzeArguments(const BudgetReport& report, nlohmann::json subject, const std::string& gpu) {
    if (gpu != report.mainGpu) subject["gpus"] = nlohmann::json::array({gpu});
    return subject;
}

std::string checkText(const SceneBudget& scene, const BudgetCheck& check) {
    if (check.state == BudgetState::Unchecked) return uncheckedText(check);
    const std::string head = check.metric + " on " + check.gpu + ": ";
    const bool over = check.state == BudgetState::Over;
    std::string text;
    if (check.metric == kFrameCyclesMetric) {
        std::vector<std::string> totals, maximums;
        for (const BudgetShader& shader : check.shaders) {
            if (shader.basis == CostBasis::Total) totals.push_back(scene.subjects[shader.shader].name);
            if (shader.bound == CostBound::AtMost) maximums.push_back(scene.subjects[shader.shader].name);
        }
        // what is not counted adds to it, and a loop that ends sooner takes from it: with both it is neither
        const char* bound = maximums.empty() ? (over && !check.unknown.empty() ? "at least " : "") : check.unknown.empty() && totals.empty() ? "at most " : "";
        text = head + bound + cyclesNumber(check.value.value_or(0.0));
        text += over ? " cycles per screen pixel" + overText(*check.value, check.limit) : " of " + limitText(check.limit) + " cycles per screen pixel";
        // the count is of a full resolution frame: too much, never too little
        if (scene.targets.renderScale < 1.0f) text += ", at full resolution (a " + check.tier + " device draws its 3D at " + limitText(scene.targets.renderScale) + " of it)";
        if (!maximums.empty()) text += ", with the loops of " + namesText(maximums) + " at the most turns they can take";
        if (!totals.empty()) text += ", with all of the code of " + namesText(totals) + ": malioc cannot bound the longest path";
        return text;
    }
    if (check.shaders.empty()) return head + "no shader is drawn";
    const BudgetShader& worst = check.shaders.front();
    const BudgetSubject& subject = scene.subjects[worst.shader];
    text = head + (over ? "" : "the costliest is ") + subject.name + (over ? " costs " : ", ") + mostNote(worst) + cyclesNumber(worst.cycles);
    text += over ? " cycles a pixel" + overText(worst.cycles, check.limit) : " of " + limitText(check.limit) + " cycles a pixel";
    return text + basisNote(worst.basis);
}

std::vector<BudgetFinding> budgetFindings(const BudgetReport& report) {
    using Kind = BudgetFinding::Kind;
    std::vector<BudgetFinding> findings;
    // max_shader_cycles: the variant that costs most of each shader, wherever it is drawn
    struct Worst {
        const SceneBudget* scene;
        const BudgetCheck* check;
        BudgetShader shader;
        std::vector<std::string> scenes;
    };
    std::vector<Worst> worst;
    std::map<std::pair<std::string, std::string>, size_t> known;   // GPU, shader
    for (const SceneBudget& scene : report.scenes) {
        for (const BudgetCheck& check : scene.checks) {
            if (check.state != BudgetState::Over || check.metric != kShaderCyclesMetric) continue;
            for (const BudgetShader& shader : check.shaders) {
                const auto [at, added] = known.emplace(std::make_pair(check.gpu, scene.subjects[shader.shader].name), worst.size());
                if (added) worst.push_back({&scene, &check, shader, {}});
                Worst& kept = worst[at->second];
                if (std::find(kept.scenes.begin(), kept.scenes.end(), scene.name) == kept.scenes.end()) kept.scenes.push_back(scene.name);
                if (shader.cycles > kept.shader.cycles) {
                    kept.scene = &scene;
                    kept.check = &check;
                    kept.shader = shader;
                }
            }
        }
    }
    std::stable_sort(worst.begin(), worst.end(), [](const Worst& a, const Worst& b) { return a.shader.cycles / a.check->limit > b.shader.cycles / b.check->limit; });
    for (const Worst& item : worst) {
        const BudgetSubject& subject = item.scene->subjects[item.shader.shader];
        BudgetFinding finding = findingOf(*item.scene, *item.check, Kind::Over);
        finding.shader = subject.name;
        if (!subject.file.empty()) finding.file = subject.file;
        finding.text = std::string(kShaderCyclesMetric) + " on " + item.check->gpu + ": " + subject.name + " costs " + mostNote(item.shader) + cyclesNumber(item.shader.cycles) + " cycles a pixel" +
                       overText(item.shader.cycles, item.check->limit) + basisNote(item.shader.basis) + ", drawn by " + subject.users + " in " + namesText(item.scenes);
        findings.push_back(std::move(finding));
    }
    for (const SceneBudget& scene : report.scenes) {
        for (const BudgetCheck& check : scene.checks) {
            if (check.state != BudgetState::Over || check.metric != kFrameCyclesMetric) continue;
            BudgetFinding finding = findingOf(scene, check, Kind::Over);
            finding.text = checkText(scene, check) + ", in " + scene.name;
            std::vector<std::string> most;
            for (size_t i = 0; i < check.shaders.size() && i < 3; i++) {
                char share[16];
                std::snprintf(share, sizeof(share), " (%.0f%%)", check.shaders[i].share.value_or(0.0) * 100.0);
                most.push_back(scene.subjects[check.shaders[i].shader].name + share);
            }
            if (!most.empty()) finding.text += ", most of it " + namesText(most);
            if (!check.unknown.empty()) finding.text += "; incomplete: " + namesText(check.unknown, "; ");
            findings.push_back(std::move(finding));
        }
    }

    // one reason, however many scenes it stops
    std::map<size_t, std::vector<std::string>> stopped;   // finding -> the scenes' names
    const auto addOnce = [&findings, &stopped](BudgetFinding finding, const std::string& scene = {}) {
        size_t at = 0;
        while (at < findings.size() && (findings[at].kind != finding.kind || findings[at].text != finding.text)) at++;
        if (at == findings.size()) findings.push_back(std::move(finding));
        else if (findings[at].scene != finding.scene) findings[at].scene = findings[at].file = "";
        if (!scene.empty()) stopped[at].push_back(scene);
    };
    for (const BudgetCheck& check : report.general) {
        BudgetFinding finding = findingOf(SceneBudget(), check, Kind::Unchecked);
        finding.text = uncheckedText(check);
        addOnce(std::move(finding));
    }
    for (const SceneBudget& scene : report.scenes) {
        for (const BudgetCheck& check : scene.checks) {
            if (check.state != BudgetState::Unchecked) continue;
            BudgetFinding finding = findingOf(scene, check, Kind::Unchecked);
            finding.text = uncheckedText(check);
            addOnce(std::move(finding), scene.name);
        }
    }
    for (const auto& [at, scenes] : stopped) findings[at].text += ", in " + namesText(scenes);
    for (const SceneBudget& scene : report.scenes) {
        for (const BudgetCheck& check : scene.checks) {
            if (check.unknown.empty() || (check.state == BudgetState::Over && check.metric == kFrameCyclesMetric) || check.state == BudgetState::Unchecked) continue;
            BudgetFinding finding = findingOf(scene, check, Kind::Incomplete);
            finding.text = check.metric + " on " + check.gpu + " is incomplete in " + scene.name + ": " + namesText(check.unknown, "; ");
            addOnce(std::move(finding));
        }
    }
    for (const SceneBudget& scene : report.scenes) {
        for (const BudgetCheck& check : scene.checks) {
            if (check.state != BudgetState::Within) continue;
            BudgetFinding finding = findingOf(scene, check, Kind::Within);
            finding.text = checkText(scene, check) + ", in " + scene.name;
            findings.push_back(std::move(finding));
        }
    }
    return findings;
}

}
