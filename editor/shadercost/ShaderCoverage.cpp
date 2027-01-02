// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCoverage.h"

#include "Engine.h"
#include "Project.h"
#include "Scene.h"
#include "jobs/JobSystem.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "render/DrawCoverage.h"
#include "render/ObjectRender.h"
#include "render/OffscreenDraw.h"
#include "render/RenderUtil.h"
#include "render/ShaderRender.h"
#include "render/SystemRender.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderSourceOverrides.h"
#include "texture/Framebuffer.h"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

namespace jasperengine::editor::shadercost {

namespace {

    // a scene still loading past this is counted as it is, and the list says so
    constexpr double kLoadSeconds = 20.0;
    // builds and draws that never end (a pipeline the device refuses)
    constexpr double kCountSeconds = 120.0;
    constexpr int kLargestSide = 4096;

    bool stopped(const SceneProject& scene) {
        return scene.playState == ScenePlayState::STOPPED;
    }

    // a scene that plays draws through the camera the game set; the others as the Game view previews them
    std::vector<Engine::ViewLayer> frameLayers(Project* project, SceneProject* scene, int width, int height) {
        if (stopped(*scene)) {
            updateForDrawing(scene->scene);
            return gameViewLayers(*project, *scene, width, height);
        }
        std::vector<SceneProject*> scenes{scene};
        for (SceneProject* layer : project->getRunningRuntimeLayerScenes(project->getPlaySessionSceneId()))
            if (layer != scene) scenes.push_back(layer);
        std::vector<Engine::ViewLayer> layers;
        Rect rect;
        int canvasWidth = 0, canvasHeight = 0;
        const ProjectSettings& settings = project->settings();
        Engine::computeViewLayout(width, height, static_cast<int>(settings.getCanvasWidth()), static_cast<int>(settings.getCanvasHeight()), settings.getScalingMode(),
                                  canvasWidth, canvasHeight, rect);
        for (const SceneProject* layer : scenes) {
            if (layer->scene->getCamera() == NULL_ENTITY) continue;
            layers.push_back({layer->scene, layer->scene->getCamera(), rect, false, layers.empty()});
        }
        return layers;
    }

}

// The counting shaders and what was counted so far
struct ShaderCoverageRun::Counting {
    struct Build {
        jobs::Task<ShaderData> task;
        std::shared_ptr<ShaderRender> shader;   // once compiled
    };
    Framebuffer target;
    int width = 0;
    int height = 0;
    bool warmed = false;
    std::map<uint32_t, Build> builds;            // by the drawn shader's handle
    DrawCoverageRequest request;
    std::map<uint32_t, DrawCoverageShader> counted;
    std::vector<uint32_t> order;                 // as they first draw
    std::vector<Scene*> scenes;

    ~Counting() {
        for (auto& [handle, build] : builds) {
            if (!build.shader) build.task.cancel();
            else build.shader->destroyShader();
        }
        target.destroy();
    }

    // Compiles the counting variant of a shader the frame draws with
    void start(uint32_t handle, Project* project) {
        if (builds.count(handle) || request.refused.count(handle)) return;
        ShaderKey key;
        if (!ShaderPool::findKeyOfHandle(handle, key)) {
            request.refused[handle] = "its shader was unloaded";
            return;
        }
        try {
            jobs::SubmitOptions options;
            options.lane = jobs::Lane::Background;
            options.gate = jobs::GateClass::Heavy;
            options.name = "counting-shader";
            builds[handle].task = jobs::submit(ShaderBuilder::countingBuild(key, project), options);
        } catch (const std::exception& error) {
            builds.erase(handle);
            request.refused[handle] = std::string("its counting shader does not compile: ") + error.what();
        }
    }

    // true when every build is a shader or a refusal
    bool settle() {
        bool all = true;
        for (auto it = builds.begin(); it != builds.end();) {
            Build& build = it->second;
            std::string problem;
            if (!build.shader && build.task.isReady()) {
                try {
                    ShaderData data = build.task.get();
                    build.shader = std::make_shared<ShaderRender>();
                    build.shader->createShader(data);
                } catch (const std::exception& error) {
                    build.shader.reset();
                    problem = std::string("its counting shader does not compile: ") + error.what();
                }
            }
            if (build.shader && build.shader->isFailed()) problem = "the graphics driver refused its counting shader";
            if (!problem.empty()) {
                request.refused[it->first] = problem;
                it = builds.erase(it);
                continue;
            }
            if (build.shader && build.shader->isCreated()) request.counting[it->first] = SystemRender::getShaderHandleId(build.shader.get());
            else all = false;
            ++it;
        }
        return all;
    }

    void keep(const DrawCoverageShader& shader) {
        if (!counted.count(shader.shader)) order.push_back(shader.shader);
        counted[shader.shader] = shader;
    }
};

ShaderCoverageRun::ShaderCoverageRun(Project* project, uint32_t sceneId, std::string gpu, const Project* settings):
    project(project), settings(settings), sceneId(sceneId), gpu(std::move(gpu)), stepText("Loading the scene"), started(std::chrono::steady_clock::now()), counting(std::make_unique<Counting>()) {}

ShaderCoverageRun::~ShaderCoverageRun() {
    stop("Stopped.");
}

bool ShaderCoverageRun::update() {
    if (!finished && advance()) {
        if (result.frameError.empty()) end();
        else stop(result.frameError);
    }
    return finished;
}

// true when the frame was counted, or cannot be (ShaderTargets::frameError)
bool ShaderCoverageRun::advance() {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const auto fail = [this](const std::string& error) {
        result.frameError = error;
        return true;
    };
    SceneProject* scene = project->getScene(sceneId);
    if (!scene || !scene->scene) return fail("The scene was closed.");
    if (!Engine::isViewLoaded()) return fail("There is no graphics device.");
    // a comparison draws the scene with another version of a shader: the frame after it is the scene's own
    if (ShaderSourceOverrides::count() > 0 && seconds < kCountSeconds) return false;
    const ProjectSettings& canvas = (settings ? settings : project)->settings();
    const int width = std::clamp(static_cast<int>(canvas.getCanvasWidth()), 1, kLargestSide);
    const int height = std::clamp(static_cast<int>(canvas.getCanvasHeight()), 1, kLargestSide);
    const std::vector<Engine::ViewLayer> layers = frameLayers(project, scene, width, height);
    if (layers.empty()) return fail("The scene has no camera.");
    std::vector<SceneProject*> scenes{scene};
    counting->scenes = {scene->scene};
    for (const Engine::ViewLayer& layer : layers) {
        SceneProject* drawn = layer.scene != scene->scene ? project->findSceneProjectOfAddress(layer.scene) : nullptr;
        if (!drawn) continue;
        scenes.push_back(drawn);
        counting->scenes.push_back(layer.scene);
    }

    const bool loaded = std::all_of(layers.begin(), layers.end(), [](const Engine::ViewLayer& layer) { return sceneLoaded(layer.scene); });
    if (!loaded && seconds < kLoadSeconds) return false;
    if (seconds > kCountSeconds) return fail("The frame's shaders were not ready in time.");

    Counting& count = *counting;
    if (count.width != width || count.height != height || !count.target.isCreated()) {
        count.target.destroy();
        count.target.setWidth(static_cast<unsigned int>(width));
        count.target.setHeight(static_cast<unsigned int>(height));
        count.target.create();
        count.width = width;
        count.height = height;
    }
    if (!count.warmed) {
        // the first draw adds the camera's pipelines; the objects load them on the next update
        Engine::drawView(SHADER_COVERAGE_VIEW_ID, &count.target, layers);
        count.warmed = true;
        return false;
    }
    stepText = "Counting pixels";
    if (!count.settle()) return false;

    const uint32_t waiting = ObjectRender::getWaitingDrawCount();
    DrawCoverage::request(count.request);
    Engine::drawView(SHADER_COVERAGE_VIEW_ID, &count.target, layers);
    const DrawCoverageResult frame = DrawCoverage::takeResult();
    if (!frame.error.empty()) return fail(frame.error);
    // a pipeline still being made drew nothing
    if (ObjectRender::getWaitingDrawCount() != waiting) return false;

    bool more = false;
    size_t progress = 0;
    for (const DrawCoverageShader& shader : frame.shaders) {
        if (shader.state == DrawCoverageShader::State::NeedsVariant) {
            count.start(shader.shader, project);
            more = true;
        } else if (shader.state != DrawCoverageShader::State::NoRoom) {
            count.keep(shader);
        }
    }
    // the shaders are asked for together, so that every count is of one frame
    if (more) return false;
    for (const DrawCoverageShader& shader : frame.shaders)
        if (shader.state == DrawCoverageShader::State::Counted && count.request.done.insert(shader.shader).second) progress++;
    if (frame.needsRoom()) {
        if (progress > 0) return false;
        for (DrawCoverageShader shader : frame.shaders) {
            if (shader.state != DrawCoverageShader::State::NoRoom) continue;
            shader.state = DrawCoverageShader::State::Unknown;
            shader.reason = "its draws do not fit in one frame's uniform buffer";
            count.keep(shader);
        }
    }

    std::vector<FrameShader> drawn;
    for (uint32_t handle : count.order) {
        const DrawCoverageShader& shader = count.counted[handle];
        FrameShader entry;
        if (!ShaderPool::findKeyOfHandle(handle, entry.key)) continue;
        entry.fullScreen = shader.fullScreen;
        if (shader.state == DrawCoverageShader::State::Counted) entry.fragments = shader.fragments;
        else entry.uncounted = shader.reason;
        entry.entity = shader.entity;
        entry.scene = static_cast<const Scene*>(shader.scene);
        drawn.push_back(std::move(entry));
    }
    result = frameShaders(project, scenes, drawn, static_cast<double>(width) * height, gpu, settings);
    if (!loaded) countedWhileLoading(result);
    return true;
}

void ShaderCoverageRun::stop(std::string why) {
    if (finished) return;
    end();
    SceneProject* scene = project->getScene(sceneId);
    result = scene && scene->scene ? sceneShaders(project, scene, gpu, settings) : ShaderTargets();
    result.frameError = why;
}

void ShaderCoverageRun::end() {
    finished = true;
    // one closed meanwhile released its views itself
    for (Scene* drawn : counting->scenes)
        if (project->findSceneProjectOfAddress(drawn)) releaseView(drawn, SHADER_COVERAGE_VIEW_ID);
    counting.reset();
}

}
