// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "OffscreenDraw.h"

#include "Project.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "project/ProjectSettings.h"
#include "render/ObjectRender.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/UISystem.h"
#include "texture/Framebuffer.h"
#include "util/GraphicUtils.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;

editor::OffscreenDraw editor::drawOffscreen(uint32_t viewId, Framebuffer& target, const std::vector<Engine::ViewLayer>& layers, bool& warmed,
                                            std::vector<uint8_t>& rgba, std::string& waitingFor,
                                            const std::function<bool(std::string&)>& ready,
                                            const std::function<bool(std::string&)>& after){
    return drawOffscreenWith(viewId, target, layers, warmed, waitingFor, [&](){ return GraphicUtils::readFramebufferRGBA(&target, rgba); }, ready, after);
}

editor::OffscreenDraw editor::drawOffscreenWith(uint32_t viewId, Framebuffer& target, const std::vector<Engine::ViewLayer>& layers, bool& warmed,
                                                std::string& waitingFor, const std::function<bool()>& read,
                                                const std::function<bool(std::string&)>& ready,
                                                const std::function<bool(std::string&)>& after){
    if (!Engine::isViewLoaded()){
        waitingFor = "the graphics view";
        return OffscreenDraw::Wait;
    }
    auto loaded = [&](){
        for (const Engine::ViewLayer& layer : layers){
            if (layer.scene && !layer.scene->getSystem<RenderSystem>()->isAllLoaded()) return false;
        }
        return true;
    };
    if (!loaded()){
        waitingFor = "the scene's loading";
        return OffscreenDraw::Wait;
    }
    if (!warmed){
        // the first draw adds the cameras' pipelines; the objects load them on the next update
        Engine::drawView(viewId, &target, layers);
        warmed = true;
        waitingFor = "the first draw's pipelines";
        return OffscreenDraw::Wait;
    }
    if (ready && !ready(waitingFor)){
        return OffscreenDraw::Wait;
    }
    // a pipeline still being made draws nothing: never read that back
    const uint32_t waitingBefore = ObjectRender::getWaitingDrawCount();
    Engine::drawView(viewId, &target, layers);
    if (ObjectRender::getWaitingDrawCount() != waitingBefore){
        waitingFor = "pipelines being compiled";
        return OffscreenDraw::Wait;
    }
    if (after && !after(waitingFor)){
        return OffscreenDraw::Wait;
    }
    if (!read()){
        waitingFor = "the read-back";
        return OffscreenDraw::Wait;
    }
    return OffscreenDraw::Done;
}

void editor::setOffscreenFloatTargets(bool on){
    RenderSystem::setFloatViewTargets(on);
}

std::vector<Engine::ViewLayer> editor::gameViewLayers(Project& project, SceneProject& sceneProject, int width, int height) {
    const Entity cameraEntity = project.getGameCamera(sceneProject.id);
    if (cameraEntity == NULL_ENTITY) return {};

    int canvasWidth = 0;
    int canvasHeight = 0;
    Rect viewRect;
    Engine::computeViewLayout(width, height, (int)project.settings().getCanvasWidth(), (int)project.settings().getCanvasHeight(), project.settings().getScalingMode(),
                              canvasWidth, canvasHeight, viewRect);
    // a Pixel Perfect Camera on the game camera lays the view out as Play does (S41 R20); its layer
    // scenes draw on the same viewport and canvas
    PixelPerfectViewRequest pixelRequest;
    if (Engine::getPixelPerfectRequest(sceneProject.scene, cameraEntity, pixelRequest)) {
        // Use Project Canvas is the project's canvas (the Engine's is the editor's view here)
        if (pixelRequest.referenceWidth <= 0 || pixelRequest.referenceHeight <= 0) {
            pixelRequest.referenceWidth = (int)project.settings().getCanvasWidth();
            pixelRequest.referenceHeight = (int)project.settings().getCanvasHeight();
        }
        const jasperengine::pixelart::PixelPerfectLayout layout = Engine::computePixelPerfectView(pixelRequest, width, height,
                                                                                    Engine::getPixelPerfectForcedScale());
        if (layout.baseWidth > 0) {
            viewRect = layout.viewport;
            canvasWidth = std::max(1, (int)std::lround(layout.canvasWidth));
            canvasHeight = std::max(1, (int)std::lround(layout.canvasHeight));
        }
    }

    // a UI scene's camera covers its Canvas Scaler UI size (what it is laid out at), any other the canvas
    auto layerCanvas = [&](SceneProject* layerScene, Entity layerCamera, float& layerWidth, float& layerHeight) {
        layerWidth = (float)canvasWidth;
        layerHeight = (float)canvasHeight;
        CameraComponent* camera = layerScene->scene->findComponent<CameraComponent>(layerCamera);
        if (layerScene->sceneType == SceneType::SCENE_UI && layerScene->scene->getCanvasScale().scaled &&
            camera && camera->type == CameraType::CAMERA_UI) {
            const Vector2 ui = layerScene->scene->getSystem<UISystem>()->getCanvasSize();
            layerWidth = ui.x;
            layerHeight = ui.y;
        }
    };

    std::vector<Engine::ViewLayer> layers;
    float mainCanvasWidth = 0.0f, mainCanvasHeight = 0.0f;
    layerCanvas(&sceneProject, cameraEntity, mainCanvasWidth, mainCanvasHeight);
    layers.push_back({sceneProject.scene, cameraEntity, viewRect, false, true, false, mainCanvasWidth, mainCanvasHeight});

    for (const ChildSceneRef& childSceneRef : sceneProject.childScenes) {
        SceneProject* childScene = project.getScene(childSceneRef.id);
        if (!childSceneRef.startActive || !childScene || !childScene->scene) continue;
        const Entity childCamera = project.getGameCamera(childSceneRef.id);
        if (childCamera == NULL_ENTITY) continue;

        // an inline child was updated and drawn this frame as a layer of the Scene view
        if (!childScene->expandedInline) {
            childScene->scene->getSystem<MeshSystem>()->update(0);
            childScene->scene->getSystem<UISystem>()->update(0);
            childScene->scene->getSystem<UIDocumentSystem>()->update(0);
            childScene->scene->getSystem<RenderSystem>()->update(0);
        }
        float childCanvasWidth = 0.0f, childCanvasHeight = 0.0f;
        layerCanvas(childScene, childCamera, childCanvasWidth, childCanvasHeight);
        layers.push_back({childScene->scene, childCamera, viewRect, false, false, false, childCanvasWidth, childCanvasHeight});
    }
    return layers;
}
