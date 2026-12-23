// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Scene.h"
#include "object/Camera.h"
#include "object/Model.h"
#include "object/Light.h"

#include <memory>

namespace jasperengine::editor{

    // the objects of a scene taken out of a ModelRender: they go with this
    struct TakenModelScene{
        Scene* scene = nullptr;
        Camera* camera = nullptr;
        Light* light = nullptr;
        Model* model = nullptr;

        TakenModelScene() = default;
        ~TakenModelScene();
        TakenModelScene(const TakenModelScene&) = delete;
        TakenModelScene& operator=(const TakenModelScene&) = delete;
    };

    class ModelRender{
    private:
        Scene* scene = nullptr;
        Camera* camera = nullptr;
        Light* light = nullptr;
        Model* model = nullptr;

        void clearAndInitScene();

    public:
        ModelRender() = default;
        ~ModelRender();

        ModelRender(const ModelRender&) = delete;
        ModelRender& operator=(const ModelRender&) = delete;

        void clearScene();
        // the scene's objects, out of this render (it has none after)
        std::unique_ptr<TakenModelScene> takeScene();
        bool loadModel(const std::string& filename);
        void positionCameraForModel();
        void fixDarkMaterials();

        Framebuffer* getFramebuffer();
        Scene* getScene();
    };

}
