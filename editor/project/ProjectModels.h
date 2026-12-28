// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Project's model imports and linked .material files, reached as project->models(). Out of Project.h, so that
// a new method here rebuilds the sources that use them and not every reader of Project.

#pragma once

#include "Project.h"
#include "util/ImplPtr.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace jasperengine{
    struct Material;
}

namespace jasperengine::editor{

    struct ModelProjectSettings;   // editor/model/ModelImportSettings.h

    class ProjectModels{
    private:
        ImplRef<Project::Impl> impl;   // it holds no state: Project's private part does
        Project& facade();
        const Project& facade() const;

    public:
        explicit ProjectModels(Project::Impl& impl): impl(impl) {}
        ProjectModels(const ProjectModels&) = delete;
        ProjectModels& operator=(const ProjectModels&) = delete;

        // requestModelImport: its answer and what it is asked for
        enum class ModelImport { Ready, Pending, Failed };
        enum class ModelImportRequest { Load, Reimport, Preview };
        // The import batch: conversions done and to do (editor_status, the MCP import job)
        struct ModelImportProgress {
            uint64_t batch = 0;
            size_t done = 0;
            size_t total = 0;
            size_t failed = 0;
            bool active = false;
        };

        // Project Settings > Mesh (S53 R19) and Quality's render budgets (R25): per-platform
        // model import defaults, the cook cache, scripts' mesh data
        const ModelProjectSettings& getModelSettings() const;
        // stores them; the model cook queue re-keys every model
        void setModelSettings(const ModelProjectSettings& settings);

        // Once a frame: starts the queued FBX imports, reimports the scenes' changed FBX files and
        // reloads their models
        void refreshFbxImports();

        // Queues an FBX's import and never waits (S98 REQ-32): Ready when its .glb loads (an old one
        // is reimported in the background and reloads), Pending while it is queued or converting,
        // Failed when there is nothing to load. Any thread.
        ModelImport requestModelImport(const std::filesystem::path& fbxPath, ModelImportRequest request = ModelImportRequest::Load);
        // Queued or converting
        bool isModelImportPending(const std::filesystem::path& fbxPath) const;
        // A model file whose GameObjects are not the file as it is yet: its FBX import is queued or
        // converting, or the reload of the scenes' models from a new import has not run (the reload
        // runs on a later frame, refreshFbxImports). get_model_info says loading until it is over.
        bool isModelReloadPending(const std::string& filename);
        // Imports an FBX into its .glb when that is missing or stale, or always when forced, on the
        // calling thread; false when there is nothing to load. Never waits on the main thread, where
        // it only queues (requestModelImport). An older import still loads: `failed` says that this one
        // did not land.
        bool importFbxModel(const std::filesystem::path& fbxPath, bool force = false, bool* failed = nullptr);
        // Imports every FBX in the assets a build would ship (S98 REQ-12: Asset Stripping), since
        // scripts can load any of them by path. Not on the main thread (Play startup, an export).
        void importFbxModels();
        // requestModelImport for a model path; Ready for a file that needs no import
        ModelImport prepareModelFile(const std::string& modelPath);
        // Runs `then` on the main thread once the FBX is no longer queued or converting (at once
        // if it is not). Any thread.
        void whenModelImported(const std::filesystem::path& fbxPath, std::function<void()> then);
        // The import batch as it is now
        ModelImportProgress getModelImportProgress() const;
        // The .glb an FBX is imported into
        std::filesystem::path getImportedModelPath(const std::filesystem::path& fbxPath) const;
        // Stops the reimports while an export reads the scenes
        void setFbxImportsPaused(bool paused);
        // reimports whose reload waits for the model's cook (#1138): an export waits for them first. Any thread
        int countModelReloadsWaitingForCook();
        // For exports: applies the reloads of imports done before, fails while one of their models loads
        bool flushFbxReloads(std::string& error);
        // What a reimport's reload of a placed model dropped (parts no longer in the file, values the
        // scene set that a rebuild could not keep): said in the Console, and taken by an export for its report
        void noteModelReloadWarning(const std::string& line);
        std::vector<std::string> takeModelReloadWarnings();
        // For exports, with all scenes loaded: makes the imports of their FBX models current or fails
        bool prepareFbxModelsForExport(std::string& error);
        // The .material files submeshes are linked to (project-relative). Their changes on
        // disk reach the links through the hot reload (editor/reload, S05).
        std::vector<std::string> getLinkedMaterialFiles() const;
        // Each linked .material as its file says now (Stop: the Play snapshot holds their values from
        // before an edit made while playing)
        void reapplyLinkedMaterialFiles();
        // `relativePath` was read again: every submesh linked to it takes `material`, in the open
        // scenes, the loaded prefab assets and their Prefab Mode stages (S98 REQ-29).
        // `inFile` false: an edit shown before the file has it
        void applyLinkedMaterialFile(const std::string& relativePath, const Material& material, bool inFile = true);
        // Each submesh of `registry` that names a .material file (Material::name, S04 deviation 1)
        // takes the file's current values, as a scene's do when it opens: a prefab follows its
        // linked materials wherever it is read (Prefab Mode, instances, Play's templates, the cook
        // and the export; S98 REQ-29). The prefab file is written only when the prefab is saved.
        // updateRender: the registry draws (its meshes reload what changed). document: names the
        // scene or prefab in one warning when values saved in it were replaced. True when one changed.
        bool applyLinkedMaterialFiles(EntityRegistry* registry, bool updateRender = false, const std::string& document = {}) const;
        // the GUIDs of a material's references by path alone, as a load resolves them
        void resolveMaterialRefGuids(Material& material) const;
        // a linked submesh's copy holds the .material file's values, its references compared once both
        // have their GUIDs (a file names textures by path alone)
        bool sameLinkedMaterial(const Material& copy, const Material& fileMaterial) const;

        // `version`: the sha1 of the file the submesh's material was read from, "" as the file is now
        void linkMaterialFile(uint32_t sceneId, Entity entity, unsigned int submeshIndex, const std::string& filePath,
                              const std::string& version = {});
        bool isMaterialFileLinked(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const;
        std::string getMaterialFilePath(uint32_t sceneId, Entity entity, unsigned int submeshIndex) const;
        // The sha1 of the version of `filePath` the submesh was last read from or written to: an edit
        // of it writes over no other. Of no version for a submesh that came with other values than the
        // file's (an undone delete, say). A submesh not linked to it: the file as it is now
        std::string getMaterialFileVersion(uint32_t sceneId, Entity entity, unsigned int submeshIndex, const std::string& filePath) const;
        void unlinkMaterialFile(uint32_t sceneId, Entity entity, unsigned int submeshIndex);
        void unlinkAllMaterialFiles(uint32_t sceneId, Entity entity);
        void unlinkAllMaterialFiles(uint32_t sceneId);

        // A material about to be written to a .material file: its references that name an
        // asset only by path (a tool's or a paste's new values) get the asset's GUID, so the
        // file follows the asset when it moves (R13 rewrites no referrer)
        void bindMaterialAssetRefs(Material& material);

        // Writes a .material file with its identity (and registers it), through S03's material
        // save: a file that did not read completely is refused (RefusedDegraded, why in error)
        // unless the policy accepts the loss
        SaveResult writeMaterialFile(const std::filesystem::path& relativePath, const Material& material,
                                     DegradedSavePolicy policy = DegradedSavePolicy::Refuse, std::string* error = nullptr);
        // The text of a .material with its identity, for an undoable write of it
        std::string materialFileText(const std::filesystem::path& file, const Material& material);
    };

}
