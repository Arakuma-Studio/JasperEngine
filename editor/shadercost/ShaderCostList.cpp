// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostList.h"

#include "Project.h"
#include "Scene.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "shader/ShaderBuilder.h"
#include "shadercost/ShaderCompareChoices.h"
#include "shadercost/ShaderCostFindings.h"
#include "shadercost/ShaderCostSettings.h"

#include <algorithm>
#include <cstdio>

namespace jasperengine::editor::shadercost {

namespace {

    std::string usersText(Project* project, const ShaderCostQuery& query, const DrawnShader& drawn) {
        if (drawn.entities.empty()) {
            std::string pass = drawn.pass;
            std::replace(pass.begin(), pass.end(), '_', ' ');
            return drawn.pass == "color" ? "no open scene" : "the " + pass + " pass";
        }
        const SceneProject* scene = project->getScene(drawn.sceneId != 0 ? drawn.sceneId : query.sceneId);
        std::string text = scene && scene->scene && scene->scene->isEntityCreated(drawn.entities.front()) ? scene->scene->getEntityName(drawn.entities.front()) : "a deleted GameObject";
        if (drawn.entities.size() > 1) text += " and " + std::to_string(drawn.entities.size() - 1) + " more";
        if (scene && drawn.sceneId != 0) text += " (" + scene->name + ")";
        return text;
    }

    // a list never fills the folder: the shaders that weigh less keep the versions they have
    constexpr size_t kVersionsKept = 8;

    // What to ask for: nothing, the project's GPUs, unless the list is by another one, which joins those the tool has
    std::vector<std::string> gpuNames(const std::vector<TargetGpu>& gpus, const std::string& listed, const std::vector<std::string>& known) {
        const auto isListed = [&listed](const TargetGpu& gpu) { return gpu.core == listed; };
        std::vector<std::string> names;
        if (listed.empty() || std::any_of(gpus.begin(), gpus.end(), isListed)) return names;
        for (const TargetGpu& gpu : gpus)
            if (std::find(known.begin(), known.end(), gpu.core) != known.end()) names.push_back(gpu.core);
        names.push_back(listed);
        return names;
    }

}

void ShaderCostList::clear() {
    if (job) job->cancel();
    job.reset();
    coverage.reset();
    shown = ShaderTargets();
    measured = ShaderCostReport();
    frame = FrameCost();
    lines.clear();
    stale = true;
    current = State::Running;
}

void ShaderCostList::update(Project* project, const ShaderCostQuery& asked, uint32_t sourceRevision) {
    service.look(ShaderCostService::searchFor(project));
    const std::shared_ptr<const ShaderCostStatus> status = service.status();
    if (status->state != ShaderCostStatus::State::Ready || !status->detection.install) {
        const bool missing = status->state == ShaderCostStatus::State::Missing;
        clear();
        current = missing ? State::ToolMissing : State::Running;
        text = missing ? "" : "Looking for the Mali Offline Compiler";
        return;
    }

    const std::vector<TargetGpu>& target = effectiveTargetGpus(project->settings().getShaderCostGpus());
    const bool other = !(asked.scope == query.scope && asked.sceneId == query.sceneId && asked.shader == query.shader);
    if (other) clear();
    if (other || asked.gpu != query.gpu || gpus != target || tool != status->detection.install->version || revision != sourceRevision) {
        // the pixels stay the same on another GPU, and so do the cycles of one already measured
        const bool sameShaders = !other && tool == status->detection.install->version && revision == sourceRevision;
        const std::string listed = asked.gpu.empty() ? mainGpu(target) : asked.gpu;
        const bool has = std::find(measured.gpus.begin(), measured.gpus.end(), listed) != measured.gpus.end();
        query = asked;
        tool = status->detection.install->version;
        revision = sourceRevision;
        const bool sameGpus = gpus == target;
        gpus = target;
        if (sameShaders && !stale && !coverage && !job && current == State::Ready) {
            if (sameGpus && has) {
                fill(project);
            } else {
                next = shown;
                measure(project);
            }
        } else {
            stale = true;
        }
    }
    if (stale) start(project);

    if (coverage) {
        text = coverage->step();
        if (!coverage->update()) return;
        next = coverage->targets();
        coverage.reset();
        measure(project);
    }
    if (!job || !job->done()) return;
    const std::shared_ptr<ShaderCostJob> ended = std::move(job);
    job.reset();
    if (ended->report().error) {
        // malioc went away meanwhile: the next look says so
        current = State::Failed;
        text = ended->report().error.message;
        lines.clear();
        return;
    }
    shown = std::move(next);
    measured = ended->report();
    fill(project);
    current = State::Ready;
    text.clear();
    // what was measured can be compared to later. The heaviest last: the folder keeps the latest ones
    std::vector<const ShaderVersion*> kept;
    for (const FrameCostRow& row : frame.rows)
        if (kept.size() < kVersionsKept && row.cycles && versions[row.shader] &&
            std::none_of(kept.begin(), kept.end(), [&](const ShaderVersion* other) { return other->shader == versions[row.shader]->shader; }))
            kept.push_back(&*versions[row.shader]);
    std::string error;
    for (auto version = kept.rbegin(); version != kept.rend(); ++version) ShaderVersions::save(ShaderVersions::folderOf(project), **version, error);
}

void ShaderCostList::start(Project* project) {
    stale = false;
    if (job) job->cancel();
    job.reset();
    coverage.reset();
    if (lines.empty()) current = State::Running;
    switch (query.scope) {
        case CostScope::Scene:
            coverage = std::make_unique<ShaderCoverageRun>(project, query.sceneId);
            return;
        case CostScope::Project:
            next = projectShaders(project);
            break;
        case CostScope::Shader: {
            std::string error;
            next = namedShaders(project, query.shader, error);
            if (!error.empty()) {
                current = State::Failed;
                text = error;
                lines.clear();
                return;
            }
            break;
        }
    }
    measure(project);
}

void ShaderCostList::measure(Project* project) {
    if (next.shaders.empty()) {
        shown = std::move(next);
        measured = ShaderCostReport();
        lines.clear();
        frame = FrameCost();
        current = State::Ready;
        text.clear();
        return;
    }
    ShaderCostRequest request;
    versions.clear();
    for (const DrawnShader& drawn : next.shaders) {
        request.shaders.push_back(drawn.key);
        versions.push_back(versionToKeep(project, drawn.key));
    }
    request.gpus = gpuNames(gpus, query.gpu, service.status()->gpus);
    // the files as they are now, not as the last build read them
    ShaderBuilder::dropSourceSnapshots();
    job = service.analyze(project, request);
    text = "Measuring " + std::to_string(request.shaders.size()) + (request.shaders.size() == 1 ? " shader" : " shaders");
}

void ShaderCostList::fill(Project* project) {
    frame = frameCost(shown, measured, query.gpu.empty() ? mainGpu(gpus) : query.gpu);
    lines.clear();
    for (const FrameCostRow& row : frame.rows) {
        const DrawnShader& drawn = shown.shaders[row.shader];
        const ShaderCostEntry& entry = measured.shaders[row.shader];
        ShaderCostItem item;
        item.shader = row.shader;
        item.name = shaderName(drawn.key);
        item.users = usersText(project, query, drawn);
        item.file = shaderFile(project, drawn.key);
        if (frame.counted && row.fragments) item.screen = *row.fragments / frame.pixels;
        item.cycles = row.cycles;
        item.share = row.share;
        if (const ShaderStageCost* cost = entry.cost(frame.gpu, CostStage::Fragment)) {
            if (const HardwareUnit* unit = cost->limitingUnit()) item.limitedBy = unit->label;
            item.fp16 = cost->statistic(kFp16Share);
            item.spill = cost->statistic(kSpillBytes);
        }
        if (entry.error) item.problem = entry.error.message;
        for (const ShaderCostEntry::Failure& failure : entry.failures)
            if (item.problem.empty() && failure.gpu == frame.gpu && failure.stage == CostStage::Fragment) item.problem = failure.error.message;
        if (item.problem.empty() && !drawn.uncounted.empty()) item.problem = "Its pixels are unknown: " + drawn.uncounted + ".";
        lines.push_back(std::move(item));
    }
}

std::string agentPrompt(const ShaderCostItem& item, const FrameCost& frame, const std::string& scene) {
    std::string prompt = optimizePrompt("the shader " + item.name) + "\nMeasured now";
    if (!scene.empty()) prompt += " in the scene " + scene;
    prompt += ": " + cyclesText(item.cycles) + " per pixel on " + frame.gpu;
    if (!item.limitedBy.empty()) prompt += ", limited by " + item.limitedBy;
    char line[96];
    if (item.share) {
        std::snprintf(line, sizeof(line), ", %.0f%% of the frame's shading", *item.share * 100.0);
        prompt += line;
    }
    if (item.screen) {
        std::snprintf(line, sizeof(line), ", %.0f%% of the screen", *item.screen * 100.0);
        prompt += line;
    }
    prompt += ". It draws " + item.users + ".";
    if (!item.file.empty()) prompt += " Its file is " + item.file + ".";
    return prompt;
}

}
