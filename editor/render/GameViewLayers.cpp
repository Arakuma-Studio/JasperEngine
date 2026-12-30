// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "render/GameViewLayers.h"

#include "Project.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "project/ProjectSettings.h"
#include "subsystem/UISystem.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;

std::vector<editor::SceneProject*> editor::gameViewChildScenes(Project& project, const SceneProject& sceneProject) {
    std::vector<SceneProject*> children;
    for (const ChildSceneRef& childSceneRef : sceneProject.childScenes) {
        SceneProject* childScene = project.getScene(childSceneRef.id);
        if (childSceneRef.startActive && childScene && childScene->scene && project.getGameCamera(childSceneRef.id) != NULL_ENTITY)
            children.push_back(childScene);
    }
    return children;
}

std::vector<Engine::ViewLayer> editor::gameViewLayers(Project& project, SceneProject& sceneProject, int width, int height, int atmosphereQuality) {
    std::vector<Engine::ViewLayer> layers;
    const Entity cameraEntity = project.getGameCamera(sceneProject.id);
    if (width <= 0 || height <= 0 || cameraEntity == NULL_ENTITY)
        return layers;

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

    auto add = [&](const SceneProject& layerScene, Entity layerCamera) {
        // a UI scene's camera covers its Canvas Scaler UI size (what it is laid out at), any other the canvas
        float layerWidth = (float)canvasWidth;
        float layerHeight = (float)canvasHeight;
        const CameraComponent* camera = layerScene.scene->findComponent<CameraComponent>(layerCamera);
        if (layerScene.sceneType == SceneType::SCENE_UI && layerScene.scene->getCanvasScale().scaled &&
            camera && camera->type == CameraType::CAMERA_UI) {
            const Vector2 ui = layerScene.scene->getSystem<UISystem>()->getCanvasSize();
            layerWidth = ui.x;
            layerHeight = ui.y;
        }
        const bool base = layers.empty();
        layers.push_back({layerScene.scene, layerCamera, viewRect, false, base, false, layerWidth, layerHeight});
    };
    add(sceneProject, cameraEntity);
    layers.back().atmosphereQuality = atmosphereQuality;
    for (const SceneProject* childScene : gameViewChildScenes(project, sceneProject))
        add(*childScene, project.getGameCamera(childScene->id));
    return layers;
}
