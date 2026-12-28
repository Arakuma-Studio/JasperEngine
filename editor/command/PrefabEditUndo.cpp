// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "PrefabEditUndo.h"

#include "project/ProjectPrefabs.h"

using namespace jasperengine;

void editor::PrefabEditUndo::capture(Project* project, uint32_t sceneId, Entity entity){
    if (saved.count(entity)){
        return;
    }
    PrefabObjectOverrides overrides;
    if (project->prefabs().getPrefabEditOverrides(sceneId, entity, overrides)){
        saved[entity] = overrides;
    }else{
        saved[entity] = std::nullopt;
    }
}

void editor::PrefabEditUndo::restore(Project* project, uint32_t sceneId) const{
    for (const auto& [entity, overrides] : saved){
        if (overrides){
            project->prefabs().setPrefabEditOverrides(sceneId, entity, *overrides);
        }
    }
}

void editor::PrefabEditUndo::restore(Project* project, uint32_t sceneId, Entity entity) const{
    auto it = saved.find(entity);
    if (it != saved.end() && it->second){
        project->prefabs().setPrefabEditOverrides(sceneId, entity, *it->second);
    }
}

void editor::PrefabEditUndo::recordEdit(Project* project, uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties){
    project->prefabs().recordPrefabEdit(sceneId, entity, type, properties);
}

void editor::PrefabEditUndo::recordStateEdit(Project* project, uint32_t sceneId, Entity entity, uint8_t stateBits){
    project->prefabs().recordPrefabStateEdit(sceneId, entity, stateBits);
}
