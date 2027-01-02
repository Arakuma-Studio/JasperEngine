// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Prefab asset files: GUID resolution through the AssetDatabase, the standalone prefab
// list, prefab file discovery, load and save, path remapping on rename/move and what a
// deletion leaves (Missing Prefab instances, see ProjectPrefabMissing.cpp). The other asset
// type referenced by GUID, the .anim animation clip, resolves here too (animation clips spec
// 9.R8): its references are Animation Player entries {clip: path hint, guid}.

#include "Project.h"
#include "project/ProjectImpl.h"
#include "component/VertexAnimatorComponent.h"
#include "component/AnimationPlayerComponent.h"
#include "component/PrefabComponent.h"
#include "command/CommandHistory.h"
#include "command/MadeFiles.h"
#include "asset/AssetFileWrite.h"
#include "EditorHost.h"
#include "DocumentFile.h"
#include "StreamPreserved.h"
#include "animation/AnimationClipDocument.h"
#include "animation/AnimatorAssetDocument.h"
#include "audio/SoundEventDocument.h"
#include "graph/GraphDocument.h"
#include "animation/ModelSubClips.h"
#include "vat/VatAssetFiles.h"
#include "vat/VatDocument.h"
#include "titleart/TitleArtDocument.h"
#include "vfx/VisualEffectDocument.h"
#include "Out.h"
#include "Stream.h"
#include "reflect/Reflect.h"
#include "util/FileUtils.h"
#include "util/PrefabPlacement.h"
#include "util/Util.h"
#include "util/YamlNumbers.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <map>
#include <system_error>
#include <thread>
#include <unordered_set>

using namespace jasperengine;

// ---- GUIDs ----

std::string editor::ProjectPrefabs::getPrefabGuid(const std::filesystem::path& filepath) const {
    if (filepath.empty()) {
        return {};
    }
    return impl->assetDatabase.getGuid(facade().normalizeToProjectRelative(filepath));
}

std::filesystem::path editor::ProjectPrefabs::getPrefabAssetPath(const std::filesystem::path& filepath) const {
    AssetDatabase::AssetInfo info;
    if (impl->assetDatabase.isOpen() && impl->assetDatabase.getInfo(facade().normalizeToProjectRelative(filepath), info)) {
        return info.path;
    }
    return filepath;
}

std::filesystem::path editor::ProjectPrefabs::resolvePrefabPath(const std::string& guid, const std::filesystem::path& pathHint) {
    const fs::path hint = facade().normalizeToProjectRelative(pathHint);
    std::error_code ec;
    const bool hintExists = !hint.empty() && !impl->projectPath.empty() && fs::is_regular_file(impl->projectPath / hint, ec);

    if (!impl->assetDatabase.isOpen()) {
        return hintExists ? hint : fs::path();
    }

    if (!guid.empty()) {
        fs::path path = impl->assetDatabase.getPath(guid);
        if (path.empty() && hintExists && impl->assetDatabase.getGuid(hint).empty() &&
            AssetDatabase::readGuid(impl->projectPath / hint) == guid) {
            // Made outside the editor since the last refresh. Resolving happens in the middle
            // of imports, so what else the database learns waits for the next refresh.
            std::vector<AssetDatabase::Change> changes = impl->assetDatabase.importAssets(hint);
            impl->pendingAssetChanges.insert(impl->pendingAssetChanges.end(), changes.begin(), changes.end());
            path = impl->assetDatabase.getPath(guid);
        }
        // made while the file was still being written, with a GUID the file turned out not to have
        if (path.empty()) {
            if (const Guid now = impl->assetDatabase.replacementOf(Guid::parse(guid)); !now.isNull()) path = impl->assetDatabase.getPath(now);
        }
        return path;
    }

    // A reference written before GUIDs: the GUID its path got on the upgrade follows the file
    if (hint.empty()) {
        return {};
    }
    fs::path path = impl->assetDatabase.getPath(AssetDatabase::legacyGuid(hint));
    if (!path.empty()) {
        return path;
    }
    if (hintExists && impl->assetDatabase.getGuid(hint).empty()) {
        std::vector<AssetDatabase::Change> changes = impl->assetDatabase.importAssets(hint);
        impl->pendingAssetChanges.insert(impl->pendingAssetChanges.end(), changes.begin(), changes.end());
    }
    return impl->assetDatabase.getGuid(hint).empty() ? fs::path() : getPrefabAssetPath(hint);
}

bool editor::ProjectPrefabs::resolvePrefabReference(PrefabComponent& component, bool* pathChanged) {
    if (pathChanged) {
        *pathChanged = false;
    }
    const fs::path resolved = resolvePrefabPath(component.guid, component.path);
    if (resolved.empty()) {
        return false;
    }
    bool changed = fs::path(component.path).lexically_normal() != resolved.lexically_normal();
    if (changed) {
        component.path = resolved.string();
    }
    if (const Guid now = impl->assetDatabase.replacementOf(Guid::parse(component.guid)); !now.isNull()) {
        component.guid = now.str();
        changed = true;
    }
    if (component.guid.empty()) {
        component.guid = impl->assetDatabase.getGuid(resolved);
    }
    if (pathChanged) {
        *pathChanged = changed;
    }
    return true;
}

void editor::Project::Impl::resolveRegistryPrefabRefs(EntityRegistry* registry) {
    if (!registry) {
        return;
    }
    auto components = registry->getComponentArray<PrefabComponent>();
    for (size_t i = 0; i < components->size(); i++) {
        PrefabComponent& component = components->getComponentFromIndex(i);
        if (!component.path.empty() || !component.guid.empty()) {
            facade().prefabs().resolvePrefabReference(component);
        }
    }
    // the other asset references of the prefab's GameObjects, in memory only like these
    facade().resolveRegistryAssetRefs(registry, true);
    // the clips the prefab's Animation Players use follow their GUIDs the same way
    facade().resolveRegistryClipRefs(registry);
}

void editor::Project::Impl::resolveScenePrefabInfos(SceneProject& sceneProject) {
    for (PrefabSceneInfo& info : sceneProject.prefabs) {
        const fs::path resolved = facade().prefabs().resolvePrefabPath(info.guid, info.prefabPath);
        if (resolved.empty()) {
            continue;
        }
        if (info.prefabPath.lexically_normal() != resolved.lexically_normal()) {
            info.prefabPath = resolved;
        }
        if (info.guid.empty()) {
            info.guid = assetDatabase.getGuid(resolved);
        }
    }
}

void editor::Project::Impl::invalidateClosedSceneSources(const std::function<bool(const PrefabSceneInfo&)>& affected) {
    bool invalidated = false;
    for (const SceneProject& sceneProject : scenes) {
        if (sceneProject.scene || sceneProject.filepath.empty()) {
            continue;
        }
        if (std::any_of(sceneProject.prefabs.begin(), sceneProject.prefabs.end(), affected)) {
            clearCookedScene(sceneProject.id);
            invalidated = true;
        }
    }
    if (invalidated) {
        generatedSourcesDirty.store(true);
    }
}

void editor::Project::Impl::waitForAssetScan() {
    if (assetScan.isValid()) {
        assetScan.wait();
        assetScan = jobs::Task<AssetDatabase::DiskScan>();
    }
}

void editor::Project::refreshAssetDatabase(bool force) {
    // Not while a scene plays or saves (a background save writes prefab files)
    if (!impl->assetDatabase.isOpen() || isAnyScenePlaying()) {
        return;
    }
    std::vector<AssetDatabase::Change> found;
    if (force) {
        // the disk as it is now
        impl->waitForAssetScan();
        impl->assetScanRequested = false;
        found = impl->assetDatabase.refresh();
    } else if (impl->assetScan.isValid()) {
        // the walk runs as a Background job (R23), its result is applied here
        if (!impl->assetScan.isReady()) {
            return;
        }
        jobs::Task<AssetDatabase::DiskScan> done = std::move(impl->assetScan);
        impl->assetScan = jobs::Task<AssetDatabase::DiskScan>();
        if (done.status() != jobs::TaskStatus::Completed) {
            return;   // cancelled (shutdown)
        }
        const AssetDatabase::DiskScan& scan = done.get();
        if (scan.valid && scan.version != impl->assetDatabase.getVersion()) {
            // the editor changed the database during the walk (refresh ignores such a scan)
            impl->assetScanRequested = true;
        } else {
            found = impl->assetDatabase.refresh(scan);
        }
    } else if (impl->assetScanRequested || impl->assetDatabase.identitiesDue()) {
        // the file watcher saw a change (applyFileChanges): one walk for every batch since. Or a file
        // kept still for long enough to get its GUID, and nothing else will bring a walk
        impl->assetScanRequested = false;
        const AssetDatabase* database = &impl->assetDatabase;
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "asset-refresh-walk";
        impl->assetScan = jobs::submit([database] { return database->scanDisk(); }, options);
        // the idle editor loop wakes to apply it (a continuation: the walk is ready by then)
        options.name = "asset-refresh-wake";
        impl->assetScan.then([]() { editor::getEditorHost().enqueueMainThreadTask([]() {}); }, options);
        return;
    } else if (impl->pendingAssetChanges.empty()) {
        return;
    }
    std::vector<AssetDatabase::Change> changes = std::move(impl->pendingAssetChanges);
    impl->pendingAssetChanges.clear();
    // A removal a read found (forgetGonePrefabFile) whose file is back, the same asset at the same
    // path: nothing went. Its Added (this walk's, or a resolve's) relinks what the read left
    // Missing, and the instances made from the file since stay as they are
    changes.erase(std::remove_if(changes.begin(), changes.end(), [&](const AssetDatabase::Change& change) {
        return change.type == AssetDatabase::Change::Type::Removed && !change.guid.empty() &&
            impl->assetDatabase.getPath(change.guid) == change.path;
    }), changes.end());
    changes.insert(changes.end(), found.begin(), found.end());
    onAssetFilesChanged(changes);
}

std::vector<std::string> editor::Project::settleAssetIdentities(std::chrono::milliseconds limit) {
    std::vector<std::string> waiting = impl->assetDatabase.waitingIdentities();
    const auto start = std::chrono::steady_clock::now();
    while (!isAnyScenePlaying()) {
        writeWaitingSceneIds();
        if ((waiting.empty() && impl->sceneIdsWaiting.empty()) || std::chrono::steady_clock::now() - start >= limit) break;
        if (impl->assetDatabase.identitiesDue()) refreshAssetDatabase(true);
        else std::this_thread::sleep_for(std::chrono::milliseconds(20));
        waiting = impl->assetDatabase.waitingIdentities();
    }
    for (const auto& [id, still] : impl->sceneIdsWaiting) {
        const SceneProject* sceneProject = getScene(id);
        if (!sceneProject) continue;
        const std::string file = FileUtils::pathToGenericUtf8(sceneProject->filepath);
        if (std::find(waiting.begin(), waiting.end(), file) == waiting.end()) waiting.push_back(file);
    }
    return waiting;
}

void editor::Project::Impl::forgetGonePrefabFile(const fs::path& filepath) {
    // The editor saw the file gone (a Missing Prefab instance is made from that) while the
    // database still lists it: a file put back before its next walk would look unchanged to it
    // (no Added), and those instances would never be relinked
    if (projectPath.empty() || filepath.empty() || !assetDatabase.isOpen()) {
        return;
    }
    std::error_code ec;
    const fs::path full = filepath.is_absolute() ? filepath : projectPath / filepath;
    if (fs::exists(full, ec) || ec || assetDatabase.getGuid(facade().normalizeToProjectRelative(full)).empty()) {
        return;
    }
    std::vector<AssetDatabase::Change> removed = assetDatabase.removeAssets(facade().normalizeToProjectRelative(full));
    pendingAssetChanges.insert(pendingAssetChanges.end(), removed.begin(), removed.end());
}

bool editor::Project::applyFileChanges(std::span<const FileChange> fileChanges) {
    if (!impl->assetDatabase.isOpen() || impl->projectPath.empty()) {
        return true;
    }
    if (isAnyScenePlaying()) {
        return false;
    }
    if (fileChanges.empty()) {
        return true;
    }
    // S04's refresh tells the cases apart (a move that carried its meta, a file renamed
    // without it, a copy, an edit): a batch asks for a walk of the disk, not per-path updates.
    // The walk is a Background job (an MCP call's pick-up too: a tool answering from the
    // database refreshes it first)
    impl->assetScanRequested = true;
    updateAssetScan();
    return true;
}

void editor::ProjectPrefabs::importPrefabFiles(const std::filesystem::path& path, bool copy, std::map<std::string, std::string>* copyGuids) {
    if (impl->projectPath.empty()) {
        return;
    }
    impl->applyAssetChanges(impl->assetDatabase.importAssets(path, copy, copyGuids));
}

void editor::Project::Impl::applyAssetChanges(const std::vector<AssetDatabase::Change>& allChanges) {
    // the audio clips back at a path: the Sound Events naming them by GUID follow
    std::map<std::string, fs::path> movedAudio;
    for (const AssetDatabase::Change& change : allChanges) {
        const bool arrived = change.type == AssetDatabase::Change::Type::Moved || change.type == AssetDatabase::Change::Type::Added;
        if (arrived && !change.guid.empty() && Util::isAudioFile(change.path.string())) {
            movedAudio[change.guid] = (projectPath / change.path).lexically_normal();
        }
    }
    SoundEventDocument::relinkGuids(&facade(), movedAudio);

    // the Title Art documents naming a moved font, image or SVG by GUID take its new path (R5)
    {
        std::map<std::string, fs::path> moved;
        for (const AssetDatabase::Change& change : allChanges) {
            if (change.type == AssetDatabase::Change::Type::Moved && !change.guid.empty()) moved[change.guid] = projectPath / change.path;
        }
        if (!moved.empty()) TitleArtDocument::relinkGuids(&facade(), moved);
    }

    // the database tracks every asset type: the .anim clips' and .vat Vertex Animations'
    // references follow in applyClipAssetChanges, the prefab files' here
    std::vector<AssetDatabase::Change> changes;
    std::vector<AssetDatabase::Change> clipChanges;
    for (const AssetDatabase::Change& change : allChanges) {
        // (Avatar Masks too: the Animation Player layers and the controllers naming them follow)
        const auto clipLike = [](const fs::path& path) {
            return Util::isAnimationClipFile(path.string()) || Util::isVertexAnimationFile(path.string()) ||
                   Util::isAvatarMaskFile(path.string());
        };
        if (clipLike(change.path) || clipLike(change.oldPath) ||
            (change.type == AssetDatabase::Change::Type::Moved && Util::isModelFile(change.path.string()))) {
            // (a moved model: the Animation Player sub-clips taken from it name it again)
            clipChanges.push_back(change);
        } else if (Util::isPrefabFile(change.path.string()) || Util::isPrefabFile(change.oldPath.string())) {
            changes.push_back(change);
        }
    }
    if (!clipChanges.empty()) {
        applyClipAssetChanges(clipChanges);
    }
    if (changes.empty()) {
        return;
    }
    bool added = false;
    std::unordered_set<std::string> touchedGuids;
    for (const AssetDatabase::Change& change : changes) {
        touchedGuids.insert(change.guid);
    }
    // What went first: a file replaced by another asset at the same path leaves its
    // instances missing before anything is resolved again
    for (const AssetDatabase::Change& change : changes) {
        if (change.type == AssetDatabase::Change::Type::Removed) {
            convertPrefabInstancesToMissing(change.path);
            prefabFileCache.erase(projectPath / change.path);
            shaderKeyPreviews.scenes.erase(change.path);
        }
    }
    for (const AssetDatabase::Change& change : changes) {
        if (change.type == AssetDatabase::Change::Type::Moved) {
            remapPrefabPathsInMemory(change.oldPath, change.path);
            prefabFileCache.erase(projectPath / change.oldPath);
        } else if (change.type == AssetDatabase::Change::Type::Added) {
            added = true;
        }
    }
    // Edited outside the editor: the loaded prefab is read again and its open instances
    // follow (one with unsaved changes made in the editor asks, the Scene view's bar). A new
    // file too, when something (the cook pass) loaded the prefab before the file was whole
    for (const AssetDatabase::Change& change : changes) {
        if (change.type != AssetDatabase::Change::Type::Modified &&
                !(change.type == AssetDatabase::Change::Type::Added && facade().prefabs().prefabFileDiffers(change.path))) {
            continue;
        }
        prefabFileCache.erase(projectPath / change.path);
        Prefab* prefab = facade().prefabs().getPrefab(change.path);
        if (!prefab) {
            continue;
        }
        if (prefab->isModified) {
            if (facade().prefabs().prefabFileReplaced(change.path)) {
                replacedPrefabs.insert(change.path);
                Out::warning("Prefab \"%s\" changed on disk but has unsaved changes in the editor: choose Reload or Keep Mine in the "
                    "Scene view. Until then it is not saved.", change.path.string().c_str());
            } else {
                replacedPrefabs.erase(change.path); // (the file is what was read again: nothing to ask)
            }
            continue;
        }
        Out::info("Prefab \"%s\" changed on disk: its instances are updated", change.path.string().c_str());
        facade().prefabs().refreshPrefabInstances(change.path, true);
    }
    if (added) {
        for (const fs::path& prefabPath : std::vector<fs::path>(standalonePrefabs)) {
            if (!facade().prefabs().getPrefab(prefabPath)) {
                loadStandalonePrefab(prefabPath);
            }
        }
        facade().prefabs().relinkMissingPrefabs();
    }
    invalidateClosedSceneSources([&](const PrefabSceneInfo& info) {
        return !info.guid.empty() && touchedGuids.count(info.guid);
    });
}

// ---- Rename, move, delete ----

void editor::Project::Impl::remapPrefabPathsInMemory(const fs::path& oldRelative, const fs::path& newRelative) {
    if (oldRelative.empty() || newRelative.empty()) {
        return;
    }

    std::vector<std::pair<fs::path, Prefab>> remappedPrefabs;
    std::unordered_set<uint32_t> affectedSceneIds;

    for (auto it = prefabAssets.begin(); it != prefabAssets.end();) {
        fs::path updatedPath;
        if (!remapRelativePath(oldRelative, newRelative, it->first, updatedPath)) {
            ++it;
            continue;
        }

        Prefab updatedPrefab = std::move(it->second);
        for (const auto& [sceneId, instances] : updatedPrefab.instances) {
            if (!instances.empty()) {
                affectedSceneIds.insert(sceneId);
            }
        }

        remappedPrefabs.emplace_back(updatedPath, std::move(updatedPrefab));
        it = prefabAssets.erase(it);
    }

    for (auto& [filepath, prefab] : remappedPrefabs) {
        prefabAssets.emplace(std::move(filepath), std::move(prefab));
    }

    for (const fs::path& prefabPath : std::vector<fs::path>(prefabsCookedUnsaved.begin(), prefabsCookedUnsaved.end())) {
        fs::path updatedPath;
        if (remapRelativePath(oldRelative, newRelative, prefabPath, updatedPath)) {
            prefabsCookedUnsaved.erase(prefabPath);
            prefabsCookedUnsaved.insert(updatedPath);
        }
    }

    bool standaloneChanged = false;
    for (fs::path& prefabPath : standalonePrefabs) {
        fs::path updatedPath;
        if (remapRelativePath(oldRelative, newRelative, prefabPath, updatedPath)) {
            prefabPath = updatedPath;
            standaloneChanged = true;
        }
    }

    if (standaloneChanged) {
        facade().saveProject();
    }

    // Nested prefab references held by loaded prefabs: the files keep the GUID, which is
    // what finds the prefab, and get the new path as a hint when they are saved anyway
    for (auto& [prefabPath, prefab] : prefabAssets) {
        if (!prefab.registry) {
            continue;
        }
        auto prefabArray = prefab.registry->getComponentArray<PrefabComponent>();
        for (size_t i = 0; i < prefabArray->size(); ++i) {
            PrefabComponent& prefabComp = prefabArray->getComponentFromIndex(i);
            std::string updatedPath;
            if (remapRelativeString(oldRelative, newRelative, prefabComp.path, updatedPath)) {
                prefabComp.path = updatedPath;
            }
        }
    }

    // Closed scenes too: the build's prefab list comes from them, and their generated
    // sources call the prefabs by names made from the paths
    invalidateClosedSceneSources([&](const PrefabSceneInfo& info) {
        return matchesRelativePath(oldRelative, info.prefabPath);
    });
    for (auto& sceneProject : scenes) {
        for (PrefabSceneInfo& info : sceneProject.prefabs) {
            fs::path updatedPath;
            if (remapRelativePath(oldRelative, newRelative, info.prefabPath, updatedPath)) {
                info.prefabPath = updatedPath;
            }
        }

        if (!sceneProject.scene) {
            continue;
        }

        bool scenePrefabChanged = false;
        auto prefabArray = sceneProject.scene->getComponentArray<PrefabComponent>();
        for (size_t i = 0; i < prefabArray->size(); ++i) {
            PrefabComponent& prefabComp = prefabArray->getComponentFromIndex(i);
            std::string updatedPath;
            if (remapRelativeString(oldRelative, newRelative, prefabComp.path, updatedPath)) {
                prefabComp.path = updatedPath;
                sceneProject.isModified = true;
                scenePrefabChanged = true;
            }
        }

        if (scenePrefabChanged) {
            updateScenePrefabs(&sceneProject);
        }
    }

    for (uint32_t sceneId : affectedSceneIds) {
        if (SceneProject* sceneProject = facade().getScene(sceneId)) {
            sceneProject->isModified = true;
            if (sceneProject->scene) {
                updateScenePrefabs(sceneProject);
            }
        }
    }
}

// ---- Animation clip references (animation clips spec 4.1, 9.R8/R26) ----

bool editor::Project::resolveClipReference(AnimationPlayerClip& entry, bool mayImport) {
    // sub-clips ("<model>#<clip>") are path-only: they follow the model's rename instead
    if (anim::isSubClipReference(entry.clip)) {
        return false;
    }
    return resolveAssetReference(entry.clip, entry.guid, mayImport);
}

bool editor::Project::resolveAssetReference(std::string& path, std::string& guid, bool mayImport) {
    if (path.empty() && guid.empty()) {
        return false;
    }
    if (!impl->assetDatabase.isOpen() || impl->projectPath.empty()) {
        return false;
    }

    fs::path hint = path.empty() ? fs::path() : normalizeToProjectRelative(resolveAssetPath(path));
    // a path outside the project is never imported (nor given a GUID)
    if (!hint.empty() && (hint.is_absolute() || *hint.begin() == "..")) {
        hint.clear();
    }
    std::error_code ec;
    const bool hintExists = !hint.empty() && fs::is_regular_file(impl->projectPath / hint, ec);

    fs::path resolved;
    if (!guid.empty()) {
        resolved = impl->assetDatabase.getPath(guid);
        if (resolved.empty() && mayImport && hintExists && impl->assetDatabase.getGuid(hint).empty() &&
            AssetDatabase::readGuid(impl->projectPath / hint) == guid) {
            // made outside the editor since the last refresh (what else the database learns
            // waits for the next refresh, as for prefabs)
            std::vector<AssetDatabase::Change> found = impl->assetDatabase.importAssets(hint);
            impl->pendingAssetChanges.insert(impl->pendingAssetChanges.end(), found.begin(), found.end());
            resolved = impl->assetDatabase.getPath(guid);
        }
        if (resolved.empty()) {
            return false;   // no file has it: Missing, the hint stays (an undone delete relinks it)
        }
    } else {
        if (hint.empty()) {
            return false;
        }
        std::string found = impl->assetDatabase.getGuid(hint);
        if (found.empty() && mayImport && hintExists) {
            std::vector<AssetDatabase::Change> imported = impl->assetDatabase.importAssets(hint);
            impl->pendingAssetChanges.insert(impl->pendingAssetChanges.end(), imported.begin(), imported.end());
            found = impl->assetDatabase.getGuid(hint);
        }
        if (found.empty()) {
            // written before the file had a GUID, and moved since: the GUID its path got
            const fs::path moved = impl->assetDatabase.getPath(AssetDatabase::legacyGuid(hint));
            if (moved.empty()) {
                return false;
            }
            found = AssetDatabase::legacyGuid(hint);
            resolved = moved;
        } else {
            resolved = hint;
        }
        // filled in silently: where the reference points did not change
        guid = found;
    }

    const std::string form = normalizeToAssetsRelative(impl->projectPath / resolved).generic_string();
    if (fs::path(path).lexically_normal().generic_string() == form) {
        return false;
    }
    path = form;
    return true;
}

bool editor::Project::resolveRegistryClipRefs(EntityRegistry* registry, bool mayImport) {
    if (!registry) {
        return false;
    }
    bool changed = false;
    auto players = registry->getComponentArray<AnimationPlayerComponent>();
    for (size_t i = 0; i < players->size(); i++) {
        AnimationPlayerComponent& player = players->getComponentFromIndex(i);
        bool playerChanged = false;
        for (AnimationPlayerClip& entry : player.clips) {
            playerChanged |= resolveClipReference(entry, mayImport);
        }
        // layer masks follow their GUIDs the same way (anim layers spec 6.3)
        for (AnimationPlayerLayer& layer : player.layers) {
            playerChanged |= resolveAssetReference(layer.mask, layer.maskGuid, mayImport);
        }
        if (playerChanged) {
            player.needsLoad = true;
            changed = true;
        }
    }
    auto animators = registry->getComponentArray<VertexAnimatorComponent>();
    for (size_t i = 0; i < animators->size(); i++) {
        VertexAnimatorComponent& animator = animators->getComponentFromIndex(i);
        const std::string before = animator.animation;
        if (resolveAssetReference(animator.animation, animator.guid, mayImport)) {
            animator.needsLoad = true;
            changed = true;
            // its GameObject's Model played the .vat's mesh under the old name: the pair was
            // renamed or moved together (vertex animation spec 2.1)
            vat::followVatMesh(registry, animators->getEntity(i), before, animator.animation, false);
        }
    }
    return changed;
}

void editor::Project::Impl::applyClipAssetChanges(const std::vector<AssetDatabase::Change>& changes) {
    std::vector<fs::path> touched;
    // the clips and masks back at a path: the controllers naming them by GUID follow
    std::map<std::string, fs::path> relinked;
    std::map<std::string, std::string> movedModels;
    for (const AssetDatabase::Change& change : changes) {
        if (Util::isModelFile(change.path.string()) && !Util::isAnimationClipFile(change.path.string())) {
            // a model moved: "<model>#<clip>" entries are path-only, their model part follows (R26)
            const std::string from = facade().normalizeToAssetsRelative(projectPath / change.oldPath).generic_string();
            const std::string to = facade().normalizeToAssetsRelative(projectPath / change.path).generic_string();
            if (change.type == AssetDatabase::Change::Type::Moved && !change.oldPath.empty()) movedModels[from] = to;
            auto remap = [&](std::string& path) {
                if (path != from) return false;
                path = to;
                return true;
            };
            for (SceneProject* sceneProject : facade().getScenesAndPrefabStages()) {
                if (sceneProject->scene && visitClipPathsInRegistry(sceneProject->scene, remap)) {
                    sceneProject->isModified = true;
                }
            }
            for (auto& [prefabPath, prefab] : prefabAssets) {
                if (prefab.registry && visitClipPathsInRegistry(prefab.registry.get(), remap)) {
                    prefab.isModified = true;
                }
            }
            continue;
        }
        touched.push_back((projectPath / change.path).lexically_normal());
        if (change.type == AssetDatabase::Change::Type::Moved && !change.oldPath.empty()) {
            touched.push_back((projectPath / change.oldPath).lexically_normal());
        }
        if (change.type != AssetDatabase::Change::Type::Moved && change.type != AssetDatabase::Change::Type::Added) {
            continue;   // removed: the references stay (Missing); modified: only the content changed
        }
        // moved outside the editor, or back (an undone delete): every entry with the GUID
        // points at the file again
        const std::string form = facade().normalizeToAssetsRelative(projectPath / change.path).generic_string();
        if (!change.guid.empty() && (Util::isAnimationClipFile(change.path.string()) || Util::isAvatarMaskFile(change.path.string()))) {
            relinked[change.guid] = (projectPath / change.path).lexically_normal();
        }
        auto relink = [&](EntityRegistry* registry) {
            bool changed = false;
            if (!registry) {
                return changed;
            }
            auto players = registry->getComponentArray<AnimationPlayerComponent>();
            for (size_t i = 0; i < players->size(); i++) {
                AnimationPlayerComponent& player = players->getComponentFromIndex(i);
                for (AnimationPlayerClip& entry : player.clips) {
                    if (entry.guid != change.guid || anim::isSubClipReference(entry.clip)) {
                        continue;
                    }
                    player.needsLoad = true;
                    if (fs::path(entry.clip).lexically_normal().generic_string() != form) {
                        entry.clip = form;
                        changed = true;
                    }
                }
                // a layer's mask (anim layers spec 6.3, L6)
                auto relinkPath = [&](std::string& path, const std::string& guid) {
                    if (guid != change.guid) {
                        return;
                    }
                    player.needsLoad = true;
                    if (fs::path(path).lexically_normal().generic_string() != form) {
                        path = form;
                        changed = true;
                    }
                };
                for (AnimationPlayerLayer& layer : player.layers) {
                    relinkPath(layer.mask, layer.maskGuid);
                }
            }
            auto animators = registry->getComponentArray<VertexAnimatorComponent>();
            for (size_t i = 0; i < animators->size(); i++) {
                VertexAnimatorComponent& animator = animators->getComponentFromIndex(i);
                if (animator.guid != change.guid) {
                    continue;
                }
                animator.needsLoad = true;
                const std::string before = animator.animation;
                if (fs::path(animator.animation).lexically_normal().generic_string() != form) {
                    animator.animation = form;
                    changed = true;
                }
                // the Model follows its .vat (a pair moved outside the editor), and an undone
                // delete of the pair gives the cleared Model its mesh back
                const bool restored = change.type == AssetDatabase::Change::Type::Added;
                changed |= vat::followVatMesh(registry, animators->getEntity(i), before.empty() ? form : before, form, restored);
            }
            return changed;
        };
        for (SceneProject* sceneProject : facade().getScenesAndPrefabStages()) {
            if (sceneProject->scene && relink(sceneProject->scene)) {
                sceneProject->isModified = true;
            }
        }
        // prefab assets in memory only: their files keep the GUID that finds the clip
        for (auto& [prefabPath, prefab] : prefabAssets) {
            relink(prefab.registry.get());
        }
    }
    // the controllers and montages naming them by GUID, or a moved model's clips (their documents reload there)
    AnimatorAssetDocument::relinkGuids(&facade(), relinked, movedModels);
    AnimationClipDocument::filesChanged(touched, &facade());
    // Vertex Animations: their documents reload, the pool drops them, their animators reload
    VatDocument::filesChanged(touched, &facade());
}

void editor::Project::Impl::relinkAnimatorFiles(const std::vector<AssetDatabase::Change>& moves) {
    std::map<std::string, fs::path> files;
    std::map<std::string, std::string> models;
    for (const AssetDatabase::Change& move : moves) {
        const std::string name = move.path.string();
        if (Util::isAnimationClipFile(name) || Util::isAvatarMaskFile(name)) {
            files[move.guid] = (projectPath / move.path).lexically_normal();
        } else if (Util::isModelFile(name)) {
            files[move.guid] = (projectPath / move.path).lexically_normal();
            if (!move.oldPath.empty()) models[facade().normalizeToAssetsRelative(projectPath / move.oldPath).generic_string()] = facade().normalizeToAssetsRelative(projectPath / move.path).generic_string();
        }
    }
    const std::vector<fs::path> written = AnimatorAssetDocument::relinkGuids(&facade(), files, models);
    if (written.empty()) return;
    // nobody asked for these writes: version control would show them unexplained
    std::string list;
    for (size_t i = 0; i < std::min<size_t>(written.size(), 5); i++)
        list += (i ? ", " : "") + FileUtils::pathToGenericUtf8(facade().normalizeToProjectRelative(written[i]));
    if (written.size() > 5) list += " and " + std::to_string(written.size() - 5) + " more";
    Out::info("Clips, masks or models they name were renamed or moved outside the editor, so their paths were updated in: %s", list.c_str());
}

void editor::Project::remapClipFilePath(const std::filesystem::path& oldPath, const std::filesystem::path& newPath) {
    if (impl->projectPath.empty()) {
        return;
    }
    // open .vat documents go with their files (and reload below)
    VatDocument::filesMoved(oldPath.lexically_normal(), newPath.lexically_normal());
    // open .titleart documents too, and their baked PNGs' recipes name the new path
    TitleArtDocument::filesMoved(this, oldPath.lexically_normal(), newPath.lexically_normal());
    // and open .vfx documents
    vfxedit::VisualEffectDocuments::filesMoved(oldPath.lexically_normal(), newPath.lexically_normal());
    // the database moved the clips' GUIDs with AssetOps (applyClipAssetChanges relinked their
    // references); open documents (clips, a model's sub-clips) go with their files
    AnimationClipDocument::filesMoved(oldPath.lexically_normal(), newPath.lexically_normal());
    // and open graphs (the Graph Editor's)
    GraphDocument::filesMoved(oldPath.lexically_normal(), newPath.lexically_normal());
    AnimationClipDocument::filesChanged({oldPath.lexically_normal(), newPath.lexically_normal()}, this);
    VatDocument::filesChanged({oldPath.lexically_normal(), newPath.lexically_normal()}, this);
}

void editor::ProjectPrefabs::forEachPrefabAsset(const std::function<void(const std::filesystem::path& path, Prefab& prefab)>& visit) {
    for (auto& [prefabPath, prefab] : impl->prefabAssets) {
        visit(prefabPath, prefab);
    }
}

// ---- Standalone prefabs ----

const std::vector<std::filesystem::path>& editor::ProjectPrefabs::getStandalonePrefabs() const {
    return impl->standalonePrefabs;
}

bool editor::ProjectPrefabs::isStandalonePrefab(const std::filesystem::path& filepath) const {
    const std::string key = filepath.generic_string();
    for (const fs::path& prefabPath : impl->standalonePrefabs) {
        if (prefabPath.generic_string() == key) {
            return true;
        }
    }
    return false;
}

void editor::Project::Impl::loadStandalonePrefab(const std::filesystem::path& filepath) {
    const fs::path fullPath = facade().getProjectPath() / filepath;
    std::error_code ec;
    if (prefabAssets.count(filepath) || !fs::exists(fullPath, ec)) {
        return;
    }

    Prefab prefab;
    if (readPrefabFile(filepath, prefab)) {
        prefabAssets.emplace(filepath, std::move(prefab));
    }
}

// Loads the listed prefabs, dropping the ones whose file is gone or cannot be read
void editor::ProjectPrefabs::setStandalonePrefabs(std::vector<std::filesystem::path> prefabPaths) {
    impl->standalonePrefabs = std::move(prefabPaths);

    for (auto it = impl->prefabAssets.begin(); it != impl->prefabAssets.end();) {
        if (it->second.instances.empty() && !isStandalonePrefab(it->first)) {
            it = impl->prefabAssets.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = impl->standalonePrefabs.begin(); it != impl->standalonePrefabs.end();) {
        impl->loadStandalonePrefab(*it);

        if (!impl->prefabAssets.count(*it)) {
            Out::warning("Prefab \"%s\" is not available, removed from the standalone prefabs", it->string().c_str());
            it = impl->standalonePrefabs.erase(it);
            continue;
        }

        ++it;
    }
}

std::vector<std::filesystem::path> editor::ProjectPrefabs::findPrefabFiles() const {
    return impl->findProjectFiles(&Util::isPrefabFile);
}

// ---- Prefab files ----

bool editor::ProjectPrefabs::prefabFileDiffers(const std::filesystem::path& filepath) const {
    const Prefab* prefab = getPrefab(filepath);
    if (!prefab || prefab->diskSha1.empty()) {
        return false;
    }
    // (no hash: the file is gone or cannot be read, maybe between a delete and its new version)
    return DocumentFiles::fileSha1(facade().getProjectPath() / filepath) != prefab->diskSha1;
}

bool editor::ProjectPrefabs::prefabFileReplaced(const std::filesystem::path& filepath) const {
    return prefabFileDiffers(filepath) && !impl->isFileAsRead(filepath, getPrefab(filepath)->diskSha1);
}

bool editor::ProjectPrefabs::readPrefabIfChanged(const std::filesystem::path& filepath) {
    if (!prefabFileDiffers(filepath)) {
        return true;
    }
    for (const auto& [sceneId, instances] : getPrefab(filepath)->instances) {
        const SceneProject* sceneProject = facade().getScene(sceneId);
        if (sceneProject && sceneProject->playState == ScenePlayState::SAVING) {
            return false;
        }
    }
    impl->prefabFileCache.erase(facade().getProjectPath() / filepath);
    refreshPrefabInstances(filepath, true);
    if (prefabFileDiffers(filepath)) {
        return false;
    }
    Out::info("Prefab \"%s\" changed on disk: read again before the save.", filepath.generic_string().c_str());
    return true;
}

void editor::ProjectPrefabs::followPrefabFile(const std::filesystem::path& filepath) {
    if (!prefabFileDiffers(filepath)) {
        return;
    }
    if (getPrefab(filepath)->isModified || facade().isAnyScenePlaying()) {
        impl->replacedPrefabs.insert(filepath); // (updateReplacedPrefabs reads one without changes)
    } else {
        readPrefabIfChanged(filepath);
    }
}

std::vector<std::filesystem::path> editor::ProjectPrefabs::getReplacedPrefabs(uint32_t sceneId) const {
    std::vector<std::filesystem::path> paths;
    for (const std::filesystem::path& path : impl->replacedPrefabs) {
        const Prefab* prefab = getPrefab(path);
        if (prefab && prefab->hasInstances(sceneId)) {
            paths.push_back(path);
        }
    }
    return paths;
}

bool editor::ProjectPrefabs::reloadPrefabFile(const std::filesystem::path& filepath) {
    if (!getPrefab(filepath)) {
        impl->replacedPrefabs.erase(filepath);
        return true;
    }
    if (facade().isAnyScenePlaying()) {
        Out::warning("Prefab \"%s\" not reloaded: a scene is playing.", filepath.generic_string().c_str());
        return false;
    }
    impl->prefabFileCache.erase(facade().getProjectPath() / filepath);
    refreshPrefabInstances(filepath, true);
    if (prefabFileDiffers(filepath)) {
        return false; // (logged)
    }
    impl->replacedPrefabs.erase(filepath);
    Out::info("Prefab \"%s\" reloaded from disk", filepath.generic_string().c_str());
    return true;
}

void editor::ProjectPrefabs::keepPrefabFile(const std::filesystem::path& filepath) {
    if (Prefab* prefab = getPrefab(filepath)) {
        prefab->diskSha1 = DocumentFiles::fileSha1(facade().getProjectPath() / filepath);
    }
    impl->replacedPrefabs.erase(filepath);
}

void editor::ProjectPrefabs::updateReplacedPrefabs() {
    if (impl->replacedPrefabs.empty() || facade().isAnyScenePlaying()) {
        return;
    }
    for (const std::filesystem::path& path : std::vector<std::filesystem::path>(impl->replacedPrefabs.begin(), impl->replacedPrefabs.end())) {
        const Prefab* prefab = getPrefab(path);
        if (!prefab || !prefab->isModified) {
            impl->replacedPrefabs.erase(path); // (closed, undone or saved)
            readPrefabIfChanged(path);
        }
    }
}

std::vector<std::filesystem::path> editor::ProjectPrefabs::prefabsSavedWith(uint32_t sceneId) const {
    std::vector<std::filesystem::path> paths;
    for (const auto& [filepath, prefab] : impl->prefabAssets) {
        if (prefab.instances.count(sceneId) && (prefab.isModified || prefab.needsUpgrade)) {
            paths.push_back(filepath);
        }
    }
    return paths;
}

bool editor::Project::Impl::refuseReplacedPrefabFile(const std::filesystem::path& filepath) {
    const Prefab* prefab = facade().prefabs().getPrefab(filepath);
    std::error_code ec;
    // (one that is gone is written again, one that cannot be read is not)
    if (!prefab || !prefab->isModified || !facade().prefabs().prefabFileReplaced(filepath) ||
            !std::filesystem::is_regular_file(facade().getProjectPath() / filepath, ec)) {
        return false;
    }
    replacedPrefabs.insert(filepath);
    refusedPrefabFileSaves++;
    Out::warning("Prefab \"%s\" not saved: another program changed its file since it was read, or it cannot be read now. Choose Reload or Keep Mine in the "
                 "Scene view.", filepath.generic_string().c_str());
    return true;
}

editor::SaveResult editor::ProjectPrefabs::savePrefabToDisk(const std::filesystem::path& filepath, DegradedSavePolicy policy) {
    // the GUIDs it records have their metas on disk: a meta deleted alone is written now (no refresh writes it)
    impl->assetDatabase.writeMissingMetas();
    Prefab* prefab = getPrefab(filepath);
    if (!prefab) {
        return SaveResult::Failed;
    }
    // Without an edit of the user the save only brings the file to the current version: never over
    // what another program wrote since it was read
    if (!prefab->isModified && prefab->needsUpgrade) {
        if (!readPrefabIfChanged(filepath)) {
            Out::warning("Prefab \"%s\" not upgraded: its file changed on disk and cannot be read now. The file was left as it is.",
                         filepath.generic_string().c_str());
            return SaveResult::Failed;
        }
        prefab = getPrefab(filepath);
        if (!prefab) {
            return SaveResult::Failed;
        }
        if (!prefab->needsUpgrade) {
            return SaveResult::Saved;
        }
    }
    // a prefab file that did not load completely is not written over unless the loss was accepted
    if (impl->prefabSaveScopeDepth > 0 && impl->prefabSaveScopePolicy == DegradedSavePolicy::SaveAnyway) {
        policy = DegradedSavePolicy::SaveAnyway;
    }
    // Another program wrote the file since this session read or wrote it: this save does not replace
    // what the user has not seen (a file that is gone is written again). Looked at first: the answer to
    // the lost values (allow_data_loss) writes over both, so a refusal names both
    const bool replaced = policy == DegradedSavePolicy::Refuse && impl->refuseReplacedPrefabFile(filepath);
    if (prefab->loadReport.dropped() > 0 && policy == DegradedSavePolicy::Refuse) {
        if (impl->prefabSaveScopeDepth > 0 &&
                std::find(impl->refusedPrefabSaves.begin(), impl->refusedPrefabSaves.end(), filepath) == impl->refusedPrefabSaves.end()) {
            impl->refusedPrefabSaves.push_back(filepath);
        }
        Out::warning("Prefab \"%s\" not saved: it did not load completely and saving it would remove %zu value(s) "
                     "this editor could not read.", filepath.generic_string().c_str(), prefab->loadReport.dropped());
        return SaveResult::RefusedDegraded;
    }
    if (replaced) {
        return SaveResult::Failed;
    }
    if (prefab->registry && editor::getEditorHost().isMainThread()) {
        // paths assigned in the prefab since it loaded get their assets' GUIDs (S04); a
        // background scene save had it done before it started
        facade().resolveRegistryAssetRefs(prefab->registry.get(), false);
    }
    YAML::Node encodedNode = encodePrefabNode(filepath);
    if (!encodedNode || encodedNode.IsNull()) {
        return SaveResult::Failed;
    }
    std::filesystem::path fullPrefabPath = facade().getProjectPath() / filepath;
    // the prefab's GUID and the former GUIDs the database keeps for it
    const Guid guid = facade().prepareDocumentIdentity(encodedNode, filepath);
    // a file of a Windows checkout keeps its \r\n
    const std::string text = FileUtils::withLineEndings(fullPrefabPath, YAML::Dump(encodedNode));
    const bool held = MadeDocuments::holds(fullPrefabPath);
    const io::WriteResult written = DocumentFiles::write(fullPrefabPath, text);
    if (!written.ok()) {
        const std::string message = DocumentFiles::saveFailureMessage(filepath, written);
        Out::error(message);
        impl->alertUser("Error", message);
        return SaveResult::Failed;
    }
    MadeDocuments::saved(fullPrefabPath, held);
    prefab->diskSha1 = DocumentFiles::sha1(text);
    if (prefab->loadReport.dropped() > 0) {
        Out::warning("Saved prefab \"%s\" without %zu value(s) this editor could not read.",
                     filepath.generic_string().c_str(), prefab->loadReport.dropped());
        prefab->loadReport.clearDropped();
    }
    prefab->isModified = false;
    impl->prefabsCookedUnsaved.erase(filepath);
    prefab->savedAt = CommandHistory::stampSave();
    prefab->needsUpgrade = false;
    impl->markReferencedSceneIdsPersisted(prefab->registry.get());
    // the database keeps the GUID and learns the file's new time and size
    impl->assetDatabase.registerAsset(filepath, guid.str());
    impl->assetIndex.updateReferrer(facade().normalizeToProjectRelative(filepath).generic_string());
    return SaveResult::Saved;
}

void editor::ProjectPrefabs::beginPrefabSaveScope(DegradedSavePolicy policy) {
    if (impl->prefabSaveScopeDepth++ == 0) {
        impl->refusedPrefabSaves.clear();
    }
    impl->prefabSaveScopePolicy = policy;
}

std::vector<std::filesystem::path> editor::ProjectPrefabs::endPrefabSaveScope() {
    if (impl->prefabSaveScopeDepth > 0 && --impl->prefabSaveScopeDepth == 0) {
        impl->prefabSaveScopePolicy = DegradedSavePolicy::Refuse;
        return std::move(impl->refusedPrefabSaves);
    }
    return {};
}

YAML::Node editor::ProjectPrefabs::encodePrefabNode(const std::filesystem::path& filepath) const {
    // a prefab file: without the values loading computes (S29 R20)
    reflect::DocumentEncodeScope document;
    const Prefab* prefab = getPrefab(filepath);
    if (!prefab || !prefab->registry) {
        return YAML::Node();
    }

    std::string guid = getPrefabGuid(filepath);
    if (guid.empty()) {
        guid = AssetDatabase::legacyGuid(facade().normalizeToProjectRelative(filepath));
    }

    // Prefab file v3 (editor/project/PREFABS.md): the header always, the root GameObject
    // first under members (then any GameObject without a Transform next to it), the
    // instances nested in it with their `prefabInstance` block
    YAML::Node prefabNode;
    prefabNode["type"] = "Prefab";
    prefabNode["version"] = Prefab::FILE_VERSION;
    prefabNode["guid"] = guid;
    prefabNode["nextEntity"] = prefab->getNextEntity();
    prefabNode["root"] = prefab->root;
    // an older file keeps its embedded material copies across saves (S98 REQ-29, prefab 9 -> 10)
    if (!prefab->followMaterialFiles) {
        prefabNode["followMaterialFiles"] = false;
    }
    // the editor-only placement block (S106 R49): written only when the prefab has one
    if (prefab->placement) {
        prefabNode[prefabplacement::KEY] = prefabplacement::encode(*prefab->placement);
    }
    std::vector<Entity> topLevel = Project::getTopLevelEntities(prefab->registry.get(), prefab->registryEntities);
    auto rootIt = std::find(topLevel.begin(), topLevel.end(), prefab->root);
    if (rootIt != topLevel.end() && rootIt != topLevel.begin()) {
        topLevel.erase(rootIt);
        topLevel.insert(topLevel.begin(), prefab->root);
    }
    // Without the project: the children of a nested root are written, they are the
    // GameObjects this prefab adds to that nested instance (PREFABS.md 17)
    YAML::Node membersNode(YAML::NodeType::Sequence);
    for (Entity entity : topLevel) {
        membersNode.push_back(Stream::encodeEntity(entity, prefab->registry.get()));
    }

    // What this prefab overrides of the instances nested in it, on their roots, and where
    // the GameObjects it adds to them go
    std::function<void(YAML::Node)> addNestedBlocks = [&](YAML::Node node) {
        if (!node.IsMap()) {
            return;
        }
        const YAML::Node readNode = node;
        if (readNode["entity"]) {
            const Entity entity = YamlNumbers::as<Entity>(readNode["entity"]);
            auto data = prefab->nestedInstances.find(entity);
            if (data != prefab->nestedInstances.end() && prefab->isInstanceRoot(entity)) {
                YAML::Node block = Stream::encodePrefabInstanceBlock(data->second);
                if (block.size() > 0) {
                    node["prefabInstance"] = block;
                }
            }
            auto added = prefab->addedObjects.find(entity);
            if (added != prefab->addedObjects.end()) {
                if (added->second.parent != NULL_ENTITY) {
                    node["addedTo"] = added->second.parent;
                }
                if (added->second.childIndex >= 0) {
                    node["childIndex"] = added->second.childIndex;
                }
            }
        }
        if (readNode["children"] && readNode["children"].IsSequence()) {
            for (YAML::Node child : node["children"]) {
                addNestedBlocks(child);
            }
        }
    };
    if (!prefab->nestedInstances.empty() || !prefab->addedObjects.empty()) {
        for (YAML::Node member : membersNode) {
            addNestedBlocks(member);
        }
    }
    prefabNode["members"] = membersNode;

    if (!prefab->stripped.empty()) {
        YAML::Node strippedNode(YAML::NodeType::Sequence);
        for (const auto& [id, source] : prefab->stripped) {
            if (source.empty() || !prefab->isInstanceRoot(source[0])) {
                continue; // into a nested instance the prefab no longer has
            }
            YAML::Node entry;
            entry["entity"] = id;
            YAML::Node way(YAML::NodeType::Sequence);
            way.SetStyle(YAML::EmitterStyle::Flow);
            for (Entity step : source) {
                way.push_back(step);
            }
            entry["source"] = way;
            strippedNode.push_back(entry);
        }
        if (strippedNode.size() > 0) {
            prefabNode["stripped"] = strippedNode;
        }
    }
    StreamSave::applyRootKeys(prefab->registry.get(), NULL_ENTITY, prefabNode);
    return prefabNode;
}

editor::Project::Impl::PrefabFileCache editor::Project::Impl::parsePrefabFile(const std::filesystem::path& fullPath) {
    // the time and size from before the read: a file written meanwhile does not pass for the one read
    PrefabFileCache file;
    std::error_code gone;   // (DocumentFiles::read says so)
    file.writeTime = std::filesystem::last_write_time(fullPath, gone);
    file.size = std::filesystem::file_size(fullPath, gone);
    DocumentFile document = DocumentFiles::read(fullPath, DocumentKind::Prefab);
    file.node = document.root;
    file.sha1 = std::move(document.sha1);
    file.migration = std::move(document.migration);
    return file;
}

bool editor::Project::Impl::isPrefabFileCached(const std::filesystem::path& fullPath) const {
    const auto cached = prefabFileCache.find(fullPath);
    if (cached == prefabFileCache.end()) {
        return false;
    }
    std::error_code timeError;
    std::error_code sizeError;
    return std::filesystem::last_write_time(fullPath, timeError) == cached->second.writeTime &&
           std::filesystem::file_size(fullPath, sizeError) == cached->second.size && !timeError && !sizeError;
}

YAML::Node editor::Project::Impl::loadPrefabFile(const std::filesystem::path& fullPath, std::string* sha1, bool* migrated) {
    // What reading the file gives, parsed again only when the file changed
    if (isPrefabFileCached(fullPath)) {
        DocumentFiles::recordVersionIssues(DocumentKind::Prefab, prefabFileCache.at(fullPath).migration);
    } else {
        prefabFileCache.erase(fullPath);
        prefabFileCache.emplace(fullPath, parsePrefabFile(fullPath)); // throws for a missing file
    }
    const PrefabFileCache& file = prefabFileCache.at(fullPath);
    if (sha1) *sha1 = file.sha1;
    if (migrated) *migrated = file.migration.migrated();
    return file.node;
}

void editor::ProjectPrefabs::cleanupPrefabsForScene(uint32_t sceneId, std::vector<std::map<fs::path, Prefab>::node_type>* unloaded){
    for (auto it = impl->prefabAssets.begin(); it != impl->prefabAssets.end(); ) {
        it->second.instances.erase(sceneId);
        const auto prefab = it++;
        if (prefab->second.instances.empty() && !isStandalonePrefab(prefab->first)) {
            if (unloaded) {
                unloaded->push_back(impl->prefabAssets.extract(prefab));
            } else {
                impl->prefabAssets.erase(prefab);
            }
        }
    }
}
