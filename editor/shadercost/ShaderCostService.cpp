// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostService.h"

#include "AppSettings.h"
#include "EditorHost.h"
#include "Project.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "shader/ShaderBuilder.h"
#include "shadercost/MaliocProvider.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <map>
#include <system_error>
#include <thread>
#include <utility>

namespace fs = std::filesystem;

namespace jasperengine::editor::shadercost {

namespace {

    // malioc uses one core each; the editor keeps the rest
    constexpr size_t kHelperRuns = 2;

    ShaderData buildGlslEs(ShaderKey key, Project* project, const SpirvLoopReader& reader) {
        ShaderBuilder builder;
        return builder.buildShaderForExport(key, project, ShaderBackend::GLES3, reader);
    }

    std::string shaderCostName(ShaderKey key) {
        const std::string text = ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(key), ShaderPool::getPropertiesFromKey(key),
                                                          ShaderPool::getCustomIdFromKey(key));
        std::string spec;
        return ShaderPool::getShaderCliSpec(text, spec) ? spec : text;
    }

    bool sameSearch(const ToolSearch& a, const ToolSearch& b) {
        return a.preferencePath == b.preferencePath && a.projectDir == b.projectDir;
    }

    fs::file_time_type programTime(const fs::path& program) {
        std::error_code ec;
        const fs::file_time_type time = fs::last_write_time(program, ec);
        return ec ? fs::file_time_type::min() : time;
    }

    bool containsName(const std::vector<std::string>& names, const std::string& name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    }

}

// What the main thread knows, for a run on a worker
struct ShaderCostService::Plan {
    ToolSearch search;
    Project* project = nullptr;
    fs::path cacheFolder;
    std::vector<ShaderKey> keys;
    std::vector<std::string> names;
    std::vector<std::string> gpus;      // the request's own, as typed
    std::vector<TargetGpu> targets;     // the project's
    CostError error;
    std::function<ShaderData(ShaderKey key, const SpirvLoopReader& reader)> build;
};

struct ShaderCostService::Unit {
    size_t entry = 0;
    std::string gpu;
    CostStage stage = CostStage::Fragment;
    const std::string* source = nullptr;
    const std::optional<std::vector<ShaderLoop>>* loops = nullptr;
    ShaderStageCost cost;
    CostError error;
    bool cached = false;
};

const ShaderStageCost* ShaderCostEntry::cost(const std::string& gpu, CostStage stage) const {
    for (const ShaderStageCost& result : costs)
        if (result.gpu == gpu && result.stage == stage) return &result;
    return nullptr;
}

bool ShaderCostReport::complete() const {
    return ok() && std::all_of(shaders.begin(), shaders.end(), [](const ShaderCostEntry& entry) { return !entry.error && entry.failures.empty() && !entry.costs.empty(); });
}

std::string checkResultText(const ShaderCostReport& report) {
    if (report.error) return report.error.message;
    if (report.shaders.empty()) return "nothing was measured";
    const ShaderCostEntry& entry = report.shaders.front();
    if (entry.error) return entry.error.message;
    if (const ShaderStageCost* cost = entry.cost(report.mainGpu, CostStage::Fragment))
        return "The sprite shader on " + cost->gpu + ": " + costText(*cost);
    return entry.failures.empty() ? "nothing was measured" : entry.failures.front().error.message;
}

std::string ShaderCostTask::step() const {
    std::lock_guard<std::mutex> lock(mutex);
    return stepText;
}

bool ShaderCostTask::wait(int timeoutMs) const {
    std::unique_lock<std::mutex> lock(mutex);
    return ended.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this]() { return finished.load(); });
}

void ShaderCostTask::setStep(const std::string& text, float value) {
    fraction = value;
    std::lock_guard<std::mutex> lock(mutex);
    stepText = text;
}

void ShaderCostTask::finish() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        fraction = 1.0f;
        finished = true;
    }
    ended.notify_all();
}

ShaderCostService& ShaderCostService::get() {
    // never destroyed: the App shuts it down, and a job may outlive static destruction in a test
    static ShaderCostService* service = new ShaderCostService(std::make_unique<MaliocProvider>());
    return *service;
}

ShaderCostService::ShaderCostService(std::unique_ptr<ShaderCostProvider> tool, SourceBuilder builder)
    : provider(std::move(tool)), build(builder ? std::move(builder) : SourceBuilder(buildGlslEs)), state(std::make_shared<ShaderCostStatus>()) {}

ShaderCostService::~ShaderCostService() {
    shutdown();
}

std::shared_ptr<const ShaderCostStatus> ShaderCostService::status() const {
    std::lock_guard<std::mutex> lock(mutex);
    return state;
}

ToolSearch ShaderCostService::searchFor(Project* project) {
    ToolSearch search;
    search.preferencePath = AppSettings::getExternalToolPath("malioc");
    if (project) search.projectDir = project->getProjectPath();
    return search;
}

void ShaderCostService::start(const std::shared_ptr<ShaderCostTask>& task, const char* name, std::function<void()> body) {
    jobs::SubmitOptions options;
    options.lane = jobs::Lane::Background;
    options.gate = jobs::GateClass::Heavy;
    options.name = name;
    std::unique_lock<std::mutex> lock(mutex);
    if (closed) {
        lock.unlock();
        task->finish();
        return;
    }
    tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [](const std::weak_ptr<ShaderCostTask>& t) { return t.expired(); }), tasks.end());
    tasks.push_back(task);
    // submitted under the lock: shutdown sees either no task or its handle
    task->task = jobs::submit([task, body = std::move(body)]() {
        body();
        task->finish();
        getEditorHost().enqueueMainThreadTask([]() {});   // draws the frame that shows it
    }, options);
}

void ShaderCostService::shutdown() {
    std::vector<std::shared_ptr<ShaderCostTask>> running;
    {
        std::lock_guard<std::mutex> lock(mutex);
        closed = true;
        for (const std::weak_ptr<ShaderCostTask>& task : tasks)
            if (std::shared_ptr<ShaderCostTask> held = task.lock()) running.push_back(std::move(held));
        tasks.clear();
    }
    for (const std::shared_ptr<ShaderCostTask>& task : running) {
        task->cancel();
        if (task->task.cancel()) task->finish();   // it had not started
    }
    // the task's end, not finish(): its last lines still use this service
    for (const std::shared_ptr<ShaderCostTask>& task : running) {
        while (!task->task.isReady()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

std::shared_ptr<const ShaderCostStatus> ShaderCostService::lookNow(const ToolSearch& search, bool again) {
    std::lock_guard<std::mutex> one(lookMutex);
    const std::shared_ptr<const ShaderCostStatus> known = status();
    if (!again && known->state == ShaderCostStatus::State::Ready && sameSearch(known->search, search) &&
        programTime(known->detection.install->executable) == known->written)
        return known;

    auto next = std::make_shared<ShaderCostStatus>();
    next->search = search;
    next->detection = provider->find(search);
    if (next->detection.install) {
        next->written = programTime(next->detection.install->executable);
        CostError error;
        if (!provider->listGpus(*next->detection.install, next->gpus, error)) {
            next->detection.problem = error.message;
            next->detection.install.reset();
        }
    }
    next->state = next->detection.install ? ShaderCostStatus::State::Ready : ShaderCostStatus::State::Missing;
    const HostPlatform platform = HostPlatform::current();
    next->setup = maliocSetup(platform, SetupPlaces::fromSystem(platform), next->detection);
    std::lock_guard<std::mutex> lock(mutex);
    state = next;
    return next;
}

void ShaderCostService::look(const ToolSearch& search, bool again) {
    const auto known = [this, &search]() {
        const std::shared_ptr<const ShaderCostStatus> found = status();
        return found->state != ShaderCostStatus::State::Unknown && sameSearch(found->search, search);
    };
    if (!again && known()) return;
    if (lookingNow.exchange(true)) return;
    // the look that ran until here has the answer
    if (!again && known()) {
        lookingNow = false;
        return;
    }
    auto task = std::make_shared<ShaderCostTask>();
    start(task, "shader-cost-look", [this, search]() {
        lookNow(search, true);
        lookingNow = false;
    });
    if (task->done()) lookingNow = false;   // the service is closed
}

std::shared_ptr<MaliocInstallJob> ShaderCostService::installPackage(const fs::path& package, const ToolSearch& search) {
    auto job = std::make_shared<MaliocInstallJob>();
    job->problem = "cancelled";   // what a closed service leaves
    start(job, "malioc-install", [this, job, package, search]() {
        PackageInstall options;
        options.toolFolder = maliocToolFolder();
        options.cancel = &job->token.getState()->cancelled;
        options.progress = [&job](const std::string& step, uint64_t done, uint64_t total) {
            job->setStep(step, total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f);
        };
        ToolInstall install;
        std::string error;
        installMaliocPackage(package, options, install, error);
        job->problem = error;
        lookNow(search, true);
    });
    return job;
}

std::shared_ptr<ShaderCostJob> ShaderCostService::analyze(Project* project, const ShaderCostRequest& request) {
    Plan plan;
    plan.search = searchFor(project);
    if (request.preferencePath) plan.search.preferencePath = *request.preferencePath;
    plan.project = project;
    plan.gpus = request.gpus;
    plan.build = request.build;
    plan.targets = effectiveTargetGpus(project ? project->settings().getShaderCostGpus() : std::vector<TargetGpu>());
    if (project && !project->getProjectPath().empty()) plan.cacheFolder = project->getProjectInternalPath() / "cache" / "shadercost" / "v1";
    plan.keys = request.shaders;
    for (const std::string& spec : request.specs) {
        ShaderKey key;
        std::string why;
        if (ShaderPool::parseShaderSpec(spec, key, &why)) plan.keys.push_back(key);
        else if (!plan.error) plan.error = {CostErrorKind::InvalidShader, "\"" + spec + "\" is not a built-in shader: " + why};
    }
    if (plan.keys.empty() && !plan.error) plan.error = {CostErrorKind::InvalidShader, "no shader to measure"};
    for (ShaderKey key : plan.keys) plan.names.push_back(shaderCostName(key));

    auto job = std::make_shared<ShaderCostJob>();
    job->result.error = {CostErrorKind::Cancelled, "cancelled"};   // what a closed service leaves
    start(job, "shader-cost", [this, job, plan = std::move(plan)]() { run(plan, *job); });
    return job;
}

bool ShaderCostService::chooseGpus(const Plan& plan, const ShaderCostStatus& tool, ShaderCostReport& report) const {
    const std::string version = "Mali Offline Compiler " + tool.detection.install->version;
    for (const std::string& name : plan.gpus) {
        const std::string core = coreFromName(name, tool.gpus);
        if (core.empty()) {
            report.error = {CostErrorKind::UnsupportedGpu, unknownCoreError(name, tool.gpus)};
            return false;
        }
        if (!containsName(report.gpus, core)) report.gpus.push_back(core);
    }
    if (!plan.gpus.empty()) {
        report.mainGpu = report.gpus.front();   // whose device tier the variants are of (costTier)
        return true;
    }
    const std::string projectMain = mainGpu(plan.targets);
    for (const TargetGpu& target : plan.targets) (containsName(tool.gpus, target.core) ? report.gpus : report.skippedGpus).push_back(target.core);
    if (!containsName(report.gpus, projectMain)) {
        report.error = {CostErrorKind::UnsupportedGpu, "the project's main GPU " + projectMain + " is not supported by " + version +
                                                           ": choose another main GPU in Project Settings > Quality > Shader Cost "
                                                           "(quality.shader_cost.gpus)"};
        return false;
    }
    report.mainGpu = projectMain;
    return true;
}

void ShaderCostService::measure(const ToolInstall& install, Unit& unit, const jobs::CancelToken& token) {
    const std::string key = ShaderCostCache::key(unit.stage, *unit.source, unit.gpu, install);
    {
        std::unique_lock<std::mutex> lock(mutex);
        underWayChanged.wait(lock, [&]() { return underWay.count(key) == 0; });
        underWay.insert(key);
    }
    unit.cached = cache.load(key, unit.cost);
    if (!unit.cached) {
        try {
            if (provider->analyze(install, unit.stage, *unit.source, unit.gpu, &token, unit.cost, unit.error)) cache.store(key, unit.cost);
        } catch (const std::exception& e) {
            unit.error = {CostErrorKind::ToolFailed, e.what()};
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        underWay.erase(key);
    }
    underWayChanged.notify_all();
}

void ShaderCostService::run(const Plan& plan, ShaderCostJob& job) {
    ShaderCostReport report;
    const jobs::CancelToken& token = job.token;
    auto cancelled = [&]() {
        if (!token.isCancelled()) return false;
        job.result = ShaderCostReport();
        job.result.error = {CostErrorKind::Cancelled, "cancelled"};
        return true;
    };
    if (cancelled()) return;
    if (plan.error) {
        report.error = plan.error;
        job.result = std::move(report);
        return;
    }
    const std::shared_ptr<const ShaderCostStatus> tool = lookNow(plan.search);
    if (tool->state != ShaderCostStatus::State::Ready) {
        report.error = {tool->detection.disabled ? CostErrorKind::ToolDisabled : CostErrorKind::ToolMissing, tool->setup.message};
        report.setup = tool->setup;
        job.result = std::move(report);
        return;
    }
    const ToolInstall install = *tool->detection.install;
    report.tool = install;
    if (!chooseGpus(plan, *tool, report)) {
        job.result = std::move(report);
        return;
    }
    cache.open(plan.cacheFolder);

    // the shaders to GLSL ES
    const std::function<bool()> stop = [&token]() { return token.isCancelled(); };
    jobs::ParallelForOptions parallel;
    parallel.lane = jobs::Lane::Background;
    parallel.maxHelpers = kHelperRuns;
    parallel.stop = &stop;
    report.shaders.resize(plan.keys.size());
    std::vector<ShaderData> sources(plan.keys.size());
    std::vector<std::map<ShaderStageType, std::optional<std::vector<ShaderLoop>>>> loops(plan.keys.size());
    jobs::parallelFor(plan.keys.size(), [&](size_t i) {
        report.shaders[i].key = plan.keys[i];
        report.shaders[i].shader = plan.names[i];
        try {
            const SpirvLoopReader reader = [&loops, i](ShaderStageType stage, const std::vector<uint32_t>& spirv) { loops[i][stage] = shaderLoops(spirv); };
            sources[i] = plan.build ? plan.build(plan.keys[i], reader) : build(plan.keys[i], plan.project, reader);
        } catch (const std::exception& e) {
            report.shaders[i].error = {CostErrorKind::InvalidShader, plan.names[i] + " does not compile to GLSL ES: " + e.what()};
        }
    }, parallel);
    if (cancelled()) return;

    std::vector<Unit> units;
    for (size_t i = 0; i < sources.size(); i++) {
        for (const std::string& gpu : report.gpus) {
            for (CostStage wanted : {CostStage::Fragment, CostStage::Vertex}) {
                for (const ShaderStage& stage : sources[i].stages) {
                    if (stage.source.empty() || stage.type != (wanted == CostStage::Vertex ? ShaderStageType::VERTEX : ShaderStageType::FRAGMENT)) continue;
                    Unit unit;
                    unit.entry = i;
                    unit.gpu = gpu;
                    unit.stage = wanted;
                    unit.source = &stage.source;
                    unit.loops = &loops[i][stage.type];
                    units.push_back(std::move(unit));
                }
            }
        }
    }
    std::atomic<size_t> measured{0};
    jobs::parallelFor(units.size(), [&](size_t i) {
        measure(install, units[i], token);
        job.fraction = static_cast<float>(++measured) / static_cast<float>(units.size());
    }, parallel);
    if (cancelled()) return;

    for (Unit& unit : units) {
        ShaderCostEntry& entry = report.shaders[unit.entry];
        (unit.cached ? report.cachedResults : report.toolRuns)++;
        if (unit.error) entry.failures.push_back({unit.gpu, unit.stage, std::move(unit.error)});
        else {
            // from this build, whoever measured it and when: the cache has none
            unit.cost.loops = *unit.loops;
            entry.costs.push_back(std::move(unit.cost));
        }
    }
    job.result = std::move(report);
}

}
