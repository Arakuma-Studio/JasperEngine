// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's cooked scenes and generated build files, and what an export takes from it, reached as
// project->cook(). Apart from Project.h: a new method here rebuilds the sources that use them, not
// every reader of Project.

#pragma once

#include "Project.h"
#include "util/ImplPtr.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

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
        // prefabTiers: ProjectShaders::prefabTerrainTiers, what a script can spawn asks for
        // build: the settings the export is made with (a Build Profile's), by default the project's
        void beginTerrainExport(const std::vector<int>& platforms, uint32_t prefabTiers = 0, const Project* build = nullptr);
        void endTerrainExport();
        uint32_t getShippedTerrainTiers() const;
        // the tiers the Quality of the registry's own Terrains names, Auto none: 0 without any
        static uint32_t getTerrainTiersOf(const EntityRegistry& registry);
        // the tiers the generated main.cpp ships: the running export's, else all (Play draws them all)
        uint32_t getGeneratedTerrainTiers() const;

        // S30: what the generated main.cpp gives SceneManager::registerScene, for game.json
        void collectInvolvedScenesForExport(uint32_t sceneId, std::vector<uint32_t>& involvedSceneIds);
        void collectStartActiveScenesForExport(uint32_t sceneId, std::vector<uint32_t>& activeSceneIds);

        // editorFrame: the editor's frame number (its steps' frames, CookProgress); -1: not known (tests)
        void updateGeneratedSources(int editorFrame = -1);
        void markGeneratedSourcesDirty();

        // The cook pass of the scenes without their cooked file (the editor_status job "cook_scenes")
        struct CookProgress {
            uint64_t pass = 0;
            size_t done = 0;
            size_t total = 0;
            bool active = false;
            // the pass's steps (its frames) so far, or the last pass's: how many, the longest; the step
            // times kept for the test report (0 without it)
            size_t steps = 0;
            double longestStepMs = 0;
            size_t stepTimesKept = 0;
            // closed scenes whose decode started again (a prefab changed between two steps)
            unsigned restarts = 0;
            // the most top-level GameObjects a step decoded, and the steps that ran in the same
            // engine frame as the step before them (0: the frames go on between steps)
            size_t mostNodesInAStep = 0;
            size_t stepsSharingAFrame = 0;
            // the longest step of each kind of work (0: none): a loaded scene's cook from its text, a
            // scene's decode and cook from its file, a prefab's bake, the build's prefabs and files at
            // the end
            double longestLoadedMs = 0;
            double longestClosedMs = 0;
            double longestBakeMs = 0;
            double lastStepMs = 0;
            // a job reads the file of the queue's next scene, queued or running (false without a pass)
            bool reading = false;
            // prefabs only a cooked scene used, unloaded and still to free, a few a step
            size_t prefabsToFree = 0;
        };
        CookProgress getCookProgress() const;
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
