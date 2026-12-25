// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Instances of one scene reimported in a row (a changed prefab's, an undo's). What a reimport does to
// the whole scene is done once, when the batch ends, or the time grew with the square of the
// instances (#1604): the list sorted, the world values computed, the prefabs the scene uses listed (a
// walk over its scripts). The prefab's GameObjects are decoded once for all of them. No edit of the
// scene goes between two reimports of a batch.

#pragma once

#include "Project.h"
#include "Out.h"
#include "PrefabImportTemplates.h"
#include "util/WorldTransforms.h"

#include <exception>
#include <optional>
#include <vector>

namespace jasperengine::editor {

    class Project::PrefabReimportBatch {
    public:
        PrefabReimportBatch(Project& project, SceneProject* sceneProject)
            : project(project), sceneProject(sceneProject), previous(project.reimportBatch), order(sceneProject->entities),
              worldTransforms(sceneProject->scene), useTemplates(templates) {
            project.reimportBatch = this;
        }

        ~PrefabReimportBatch() {
            project.reimportBatch = previous;
            // (an exception out of a destructor ends the editor: a path a script names that is no valid
            // text throws on Windows)
            try {
                project.placeReimported(sceneProject, order);
                project.updateScenePrefabs(sceneProject);
            } catch (const std::exception& e) {
                Out::error("Scene \"%s\": the list of the prefabs it uses is not up to date: %s", sceneProject->name.c_str(), e.what());
            }
        }

        PrefabReimportBatch(const PrefabReimportBatch&) = delete;
        PrefabReimportBatch& operator=(const PrefabReimportBatch&) = delete;

        // `batch` is this scene's: the one of the scene before ends
        static void of(std::optional<PrefabReimportBatch>& batch, Project& project, SceneProject* sceneProject) {
            if (!batch || batch->sceneProject != sceneProject) {
                batch.reset();
                batch.emplace(project, sceneProject);
            }
        }

        bool holds(const SceneProject* scene) const { return sceneProject == scene; }

    private:
        Project& project;
        SceneProject* sceneProject;
        PrefabReimportBatch* previous;
        const std::vector<Entity> order;   // the list before the first one
        WorldTransformScope worldTransforms;
        PrefabImportTemplates templates;
        PrefabImportTemplates::Use useTemplates;
    };

}
