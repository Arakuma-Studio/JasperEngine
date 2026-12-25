// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "foliage/TreeDataFile.h"

#include "Log.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/TreeEditCmd.h"
#include "component/TerrainComponent.h"
#include "subsystem/FoliageSystem.h"
#include "util/ContentHash.h"

#include "zstd.h"

#include <set>
#include <utility>

using namespace jasperengine;
namespace fs = std::filesystem;

namespace {

    bool treeFileCompress(const void* input, size_t inputBytes, std::vector<uint8_t>& output) {
        output.resize(ZSTD_compressBound(inputBytes));
        const size_t written = ZSTD_compress(output.data(), output.size(), input, inputBytes, 3);
        if (ZSTD_isError(written)) return false;
        output.resize(written);
        return true;
    }

    std::string treeFileStem(uint32_t sceneId, Entity terrain) {
        return "terrain_edit_trees_" + std::to_string(sceneId) + "_" + std::to_string(terrain) + "_";
    }

    // what waits for its flush, in the order it was asked
    std::set<std::pair<uint32_t, Entity>>& dirtyStores() {
        static std::set<std::pair<uint32_t, Entity>> stores;
        return stores;
    }

    editor::EditedAssetFiles::AsRead treeFileAsRead(const FoliageSystem& foliage, Entity terrain) {
        return [hash = foliage.treeFileHash(terrain)](std::span<const uint8_t> bytes) { return hash != 0 && hashContent64(bytes.data(), bytes.size()) == hash; };
    }

    // The Terrains whose trees are in the file
    template<typename F>
    void forEachTerrainOfFile(editor::Project& project, const fs::path& file, F&& fn) {
        const fs::path normal = file.lexically_normal();
        for (editor::SceneProject* sceneProject : project.getScenesAndPrefabStages()) {
            if (!sceneProject->scene) continue;
            auto terrains = sceneProject->scene->getComponentArray<TerrainComponent>();
            for (size_t i = 0; i < terrains->size(); i++) {
                const TerrainComponent& terrain = terrains->getComponentFromIndex(i);
                if (terrain.treeData.empty() || project.resolveAssetPath(terrain.treeData.str()).lexically_normal() != normal) continue;
                fn(*sceneProject, terrains->getEntity(i), *sceneProject->scene->getSystem<FoliageSystem>());
            }
        }
    }

    // The store takes the file; the steps of its strokes were cut from the old one
    void takeTreeFile(editor::SceneProject& sceneProject, Entity terrain, FoliageSystem& foliage) {
        dirtyStores().erase({sceneProject.id, terrain});
        foliage.rereadTreeFile(terrain);
        sceneProject.needUpdateRender = true;
        if (editor::CommandHistory* history = editor::CommandHandle::find(sceneProject.id)) {
            history->dropSteps([terrain](editor::Command& command) {
                const auto* edit = dynamic_cast<const editor::TreeEditCmd*>(&command);
                return edit && edit->isOf(terrain);
            });
        }
    }

}

void editor::TreeDataFile::eachEdited(Project& project, SceneProject& sceneProject, const std::function<void(const fs::path&, const EditedAssetFiles::AsRead&)>& visit) {
    if (!sceneProject.scene) return;
    for (const std::pair<uint32_t, Entity>& entry : dirtyStores()) {
        const TerrainComponent* component = entry.first == sceneProject.id ? sceneProject.scene->findComponent<TerrainComponent>(entry.second) : nullptr;
        if (component) visit(project.resolveAssetPath(component->treeData.str()), treeFileAsRead(*sceneProject.scene->getSystem<FoliageSystem>(), entry.second));
    }
}

void editor::TreeDataFile::note(Project& project, const fs::path& file, std::span<const uint8_t> bytes) {
    if (file.extension() != ".jetrees") return;
    forEachTerrainOfFile(project, file, [&](SceneProject&, Entity terrain, FoliageSystem& foliage) { foliage.noteTreeFile(terrain, hashContent64(bytes.data(), bytes.size())); });
}

void editor::TreeDataFile::reload(Project& project, const fs::path& file) {
    if (file.extension() != ".jetrees") return;
    forEachTerrainOfFile(project, file, [](SceneProject& sceneProject, Entity terrain, FoliageSystem& foliage) { takeTreeFile(sceneProject, terrain, foliage); });
}

void editor::TreeDataFile::changed(Project& project, const fs::path& file) {
    std::string bytes;
    if (file.extension() != ".jetrees" || !assetio::readFile(file, bytes)) return;
    const uint64_t hash = hashContent64(bytes.data(), bytes.size());
    forEachTerrainOfFile(project, file, [&](SceneProject& sceneProject, Entity terrain, FoliageSystem& foliage) {
        if (dirtyStores().count({sceneProject.id, terrain})) EditedAssetFiles::get().askIfChanged(file, treeFileAsRead(foliage, terrain));
        else if (foliage.treeFileHash(terrain) != hash) takeTreeFile(sceneProject, terrain, foliage);
    });
}

void editor::TreeDataFile::encode(const terraincore::TreeStore& store, std::vector<uint8_t>& bytes) {
    store.encode(bytes, treeFileCompress);
}

bool editor::TreeDataFile::isOwnedPath(const std::string& path, uint32_t sceneId, Entity terrain) {
    if (path.empty()) return false;
    const fs::path file(path);
    return file.parent_path().filename() == "terrain_maps" && file.filename().string().rfind(treeFileStem(sceneId, terrain), 0) == 0;
}

std::string editor::TreeDataFile::makePath(Project* project, uint32_t sceneId, Entity terrain) {
    const fs::path directory = project->getTerrainMapsDir();
    for (int serial = 0;; serial++) {
        const fs::path candidate = directory / (treeFileStem(sceneId, terrain) + std::to_string(serial) + ".jetrees");
        std::error_code error;
        if (!fs::exists(candidate, error)) {
            std::error_code relativeError;
            const fs::path relative = fs::relative(candidate, project->getAssetsPath(), relativeError);
            return (!relativeError && !relative.empty()) ? relative.generic_string() : candidate.generic_string();
        }
    }
}

void editor::TreeDataFile::markDirty(Project* project, uint32_t sceneId, Entity terrain) {
    SceneProject* sceneProject = project->getScene(sceneId);
    if (!sceneProject) return;
    // R62: a duplicate shares the file until this, its first write
    TerrainComponent* component = sceneProject->scene->findComponent<TerrainComponent>(terrain);
    if (!component) return;
    if (!isOwnedPath(component->treeData, sceneId, terrain)) {
        component->treeData = AssetRef(makePath(project, sceneId, terrain));
        // the store in memory is this path's, whatever the old file holds
        FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();
        foliage->treeFileWritten(terrain, component->treeData);
    }
    dirtyStores().insert({sceneId, terrain});
    sceneProject->isModified = true;
}

void editor::TreeDataFile::forgetScene(uint32_t sceneId) {
    std::erase_if(dirtyStores(), [sceneId](const std::pair<uint32_t, Entity>& entry) { return entry.first == sceneId; });
}

bool editor::TreeDataFile::flush(Project* project, uint32_t sceneId, Entity terrain, std::string* error) {
    SceneProject* sceneProject = project->getScene(sceneId);
    TerrainComponent* component = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(terrain) : nullptr;
    if (!component) {
        dirtyStores().erase({sceneId, terrain});
        return true;
    }
    FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();

    std::string refusal;
    if (foliage->isTreeStoreRefused(terrain, &refusal)) {
        if (error) *error = component->treeData.str() + " was refused when it loaded (" + refusal + "); it is not overwritten";
        return false;
    }
    std::shared_ptr<terraincore::TreeStore> store = foliage->getTreeStore(terrain);
    if (!store) return true;

    std::vector<uint8_t> bytes;
    encode(*store, bytes);
    const fs::path target = project->resolveAssetPath(component->treeData.str());
    std::string why;
    if (EditedAssetFiles::get().write(target, bytes, treeFileAsRead(*foliage, terrain), &why) != EditedAssetFiles::Written::Yes) {
        if (error) *error = "Could not write " + target.string() + ": " + why;
        return false;
    }
    foliage->treeFileWritten(terrain, component->treeData, hashContent64(bytes.data(), bytes.size()));
    dirtyStores().erase({sceneId, terrain});
    return true;
}

bool editor::TreeDataFile::flushAll(Project* project, std::string* error) {
    bool ok = true;
    const std::set<std::pair<uint32_t, Entity>> stores = dirtyStores();
    for (const std::pair<uint32_t, Entity>& entry : stores) {
        std::string message;
        if (!flush(project, entry.first, entry.second, &message)) {
            ok = false;
            Log::error("%s", message.c_str());
            if (error && error->empty()) *error = message;
        }
    }
    return ok;
}
