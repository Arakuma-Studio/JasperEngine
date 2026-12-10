// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "DrawSourceLookup.h"

#include "Project.h"
#include "Scene.h"
#include "component/ModelComponent.h"
#include "component/Transform.h"


namespace jasperengine::editor {

namespace {

    SceneProject* drawSourceSceneProject(Project* project, const void* scene){
        return project ? project->findSceneProjectOfAddress(scene) : nullptr;
    }

}

bool resolveDrawSource(Project* project, const void* scene, Entity entity, DrawSourceInfo& out){
    out = DrawSourceInfo();
    SceneProject* sceneProject = drawSourceSceneProject(project, scene);
    if (!sceneProject || !sceneProject->scene || entity == NULL_ENTITY || !sceneProject->scene->isEntityCreated(entity))
        return false;
    Scene* live = sceneProject->scene;
    out.sceneProject = sceneProject;
    out.scene = live;
    out.sceneName = sceneProject->name;
    out.name = live->getEntityName(entity);
    // the model it draws: its own, or the nearest ancestor's (a model's mesh nodes are children)
    Entity current = entity;
    for (int depth = 0; depth < 32 && current != NULL_ENTITY; depth++){
        if (const ModelComponent* model = live->findComponent<ModelComponent>(current)){
            out.model = model->filename.path;
            break;
        }
        const Transform* transform = live->findComponent<Transform>(current);
        current = transform ? transform->parent : NULL_ENTITY;
    }
    return true;
}

bool selectDrawSource(Project* project, const void* scene, Entity entity){
    DrawSourceInfo info;
    if (!resolveDrawSource(project, scene, entity, info))
        return false;
    project->setSelectedEntity(info.sceneProject->id, entity);
    return true;
}

}
