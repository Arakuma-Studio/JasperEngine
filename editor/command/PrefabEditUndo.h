// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Project.h"
#include "util/PrefabInstance.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor{

    // The prefab overrides of the GameObjects an edit command touches, as they were before
    // its first run: Unity's instance edits record overrides (ProjectPrefabs::recordPrefabEdit and
    // friends), and their undo puts the overrides back with the values. Merged commands keep
    // the oldest state (mergeOlder), like their old values. What calls ProjectPrefabs is in
    // PrefabEditUndo.cpp: the command headers include this one, and few of their readers use prefabs.
    class PrefabEditUndo{
    private:
        // nullopt: not a GameObject of a prefab instance when captured
        std::map<Entity, std::optional<PrefabObjectOverrides>> saved;

    public:
        // Before the edit; a later call for the same GameObject keeps the first state
        void capture(Project* project, uint32_t sceneId, Entity entity);

        // After the edit was undone
        void restore(Project* project, uint32_t sceneId) const;
        void restore(Project* project, uint32_t sceneId, Entity entity) const;

        // ProjectPrefabs::recordPrefabEdit and recordPrefabStateEdit, for the commands defined in their headers
        static void recordEdit(Project* project, uint32_t sceneId, Entity entity, ComponentType type, const std::vector<std::string>& properties);
        static void recordStateEdit(Project* project, uint32_t sceneId, Entity entity, uint8_t stateBits);

        // `older` ran before this command: its states are the ones from before both
        void mergeOlder(const PrefabEditUndo& older){
            for (const auto& [entity, overrides] : older.saved){
                saved[entity] = overrides;
            }
        }

        void clear(){
            saved.clear();
        }
    };

}
