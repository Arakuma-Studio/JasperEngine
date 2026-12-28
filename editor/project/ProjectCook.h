// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's cooked scenes and generated build files, and what an export takes from it, reached as
// project->cook(). Apart from Project.h: a new method here rebuilds the sources that use them, not
// every reader of Project.

#pragma once

#include "Project.h"
#include "util/ImplPtr.h"

namespace jasperengine::editor{

    class ProjectCook{
    private:
        ImplRef<Project::Impl> impl;   // it holds no state: Project's private part does
        Project& facade();
        const Project& facade() const;

    public:
        explicit ProjectCook(Project::Impl& impl): impl(impl) {}
        ProjectCook(const ProjectCook&) = delete;
        ProjectCook& operator=(const ProjectCook&) = delete;

        // <internal>/cooked: the project's own CMake build's game.json, scenes and prefabs
        std::filesystem::path getCookedCacheDir() const;
        // Deletes the generated scene_*/prefab_* C++ an editor before S98 left in <internal>/generated
        void removeGeneratedSceneSources();

        // T3 R34: the tiers an export ships: the project's of its target platforms, any component's own,
        // all three when a script names them or Ship All Terrain Tiers is on. The Exporter names its
        // platforms before its scenes save and main.cpp is written, for that export only: a save or a
        // main.cpp written after it does not follow the last export's target
        void beginTerrainExport(const std::vector<int>& platforms);
        void endTerrainExport();
        uint32_t getShippedTerrainTiers() const;
        // the tiers the generated main.cpp ships: the running export's, else all (Play draws them all)
        uint32_t getGeneratedTerrainTiers() const;

        // S30: what the generated main.cpp gives SceneManager::registerScene, for game.json
        void collectInvolvedScenesForExport(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds);
        void collectStartActiveScenesForExport(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds);

        // editorFrame: the editor's frame number (its steps' frames, CookProgress); -1: not known (tests)
        void updateGeneratedSources(int editorFrame = -1);
        void markGeneratedSourcesDirty();

        Project::CookProgress getCookProgress() const;
        bool isCookPassActive() const;
        // cancel_job: the pass stops; what it left is cooked by the next one, or when a script build needs it
        void cancelCookPass();
        // Exporter::runExport, around its whole run (any thread): updateGeneratedSources waits until
        // the export has finished, keeping the dirty flag, so what changed meanwhile is regenerated
        // after it. Waits for a regeneration in progress.
        void beginGeneratedExport();
        // An export is running: its worker reads the project, so what changes it (reading a closed
        // scene's prefabs) waits
        bool isGeneratedExportRunning() const;
        void endGeneratedExport();
    };

}
