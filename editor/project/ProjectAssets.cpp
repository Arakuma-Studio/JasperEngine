// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Asset identity on the Project's side (docs/specs/S04-asset-identity.md): resolving the
// references of loaded documents by GUID, the identity keys written into scenes, prefabs and
// materials, and the in-memory edges of documents with unsaved edits.

#include "pixelart/PixelArtInput.h"
#include "pixelart/PixelArtMode.h"
#include "pose/PoseRigProvider.h"
#include "sprite/SpriteAtlasBuilder.h"
#include "sprite/SpriteSheetPool.h"
#include "sprite/SpriteSheetSources.h"
#include "animation/ModelSubClips.h"
#include "texture/TextureCookQueue.h"
#include "texture/TextureTypeInference.h"
#include "tilemap/TilesetPool.h"
#include "Project.h"
#include "project/ProjectImpl.h"
#include "Catalog.h"
#include "component/MeshComponent.h"
#include "component/ParticleSystemComponent.h"
#include "component/SpriteComponent.h"
#include "component/TerrainComponent.h"
#include "component/TilemapComponent.h"

#include "Out.h"
#include "DocumentFile.h"
#include "util/FileUtils.h"
#include "Stream.h"
#include "PrefabStage.h"
#include "asset/AssetFileWrite.h"
#include "asset/PathOnlyGuids.h"
#include "command/MadeFiles.h"
#include "util/EntityPath.h"
#include "Log.h"
#include "registry/EntityRegistry.h"

#include <algorithm>
#include <chrono>
#include <cstddef>

using namespace jasperengine;
namespace fs = std::filesystem;

namespace {

    bool isPrefabExpected(const editor::AssetRefSite& site) {
        return site.expected == AssetType::Prefab;
    }

    // What TextureTypeInference reads in the referrer's file, from the open document
    void describeOpenTexture(EntityRegistry* registry, const editor::AssetRefSite& site, editor::DepEdge& edge) {
        edge.open = true;
        const TerrainComponent* terrain = registry->findComponent<TerrainComponent>(site.entity);
        if (terrain && terrain->allowRuntimeEdits)
            edge.openComponents.push_back(editor::TextureTypeInference::TERRAIN_RUNTIME_EDITS_MARK);
        auto add = [&](bool has, editor::ComponentType type) {
            if (has) edge.openComponents.push_back(editor::Catalog::getComponentName(type, true));
        };
        add(registry->findComponent<SpriteComponent>(site.entity), editor::ComponentType::SpriteComponent);
        add(registry->findComponent<TilemapComponent>(site.entity), editor::ComponentType::TilemapComponent);
        add(registry->findComponent<ParticleSystemComponent>(site.entity), editor::ComponentType::ParticleSystemComponent);

        const size_t textures = site.field.rfind("shaderTextures");
        if (textures == std::string::npos) return;
        const editor::ComponentType component = editor::Catalog::getComponentType(site.component);
        for (const char* key : {"shader", "customShader"}) {
            const editor::PropertyData property =
                editor::Catalog::findProperty(registry, site.entity, component, site.field.substr(0, textures) + key);
            if (!property.ref) continue;
            if (property.type == editor::PropertyType::Shader) edge.openShader = static_cast<ShaderRef*>(property.ref)->path;
            else if (property.type == editor::PropertyType::String) edge.openShader = *static_cast<std::string*>(property.ref);
            if (!edge.openShader.empty()) return;
        }
    }

}

editor::AssetIndex::Roots editor::Project::getAssetRoots() const {
    auto relative = [&](const fs::path& root) {
        fs::path path = normalizeToProjectRelative(root);
        const std::string text = path.generic_string();
        return text == "." ? std::string() : text;
    };
    return {relative(getAssetsPath()), relative(getLuaPath())};
}

std::string editor::Project::assetHintToProjectPath(const std::string& hint, AssetPathBase base) const {
    return AssetIndex::toProjectRelative(getAssetRoots(), base, hint);
}

std::string editor::Project::projectPathToAssetHint(const std::string& projectRelative, AssetPathBase base) const {
    return AssetIndex::fromProjectRelative(getAssetRoots(), base, projectRelative);
}

AssetRef editor::Project::makeAssetRef(const std::string& hint, AssetPathBase base) const {
    if (hint.empty()) {
        return AssetRef();
    }
    const AssetDatabase::Resolution found = impl->assetDatabase.lookupPath(assetHintToProjectPath(hint, base));
    return AssetRef(hint, found.found() ? found.guid : Guid());
}

// a settings snapshot has a resolver that never answers: the open project's stays
editor::Project::Impl::EditorAssetResolver::~EditorAssetResolver() {
    if (AssetMap::getResolver() == this) AssetMap::setResolver(nullptr);
}

// Paths as references hold them: relative to the assets directory for asset types, to the
// project otherwise (the form assetmap.bin has in builds)
bool editor::Project::Impl::EditorAssetResolver::findPath(const Guid& guid, std::string& path, AssetType& type) const {
    const AssetDatabase::Resolution found = project->getAssetDatabase().resolve(guid, std::string(), AssetType::Unknown, false);
    if (!found.found()) {
        return false;
    }
    type = found.type;
    std::string container, key;
    const bool sub = splitSubAssetPath(found.path, container, key);
    const AssetTypeInfo* info = AssetTypes::find(sub ? container : found.path, project->getAssetRoots().assetsDir);
    path = info ? project->projectPathToAssetHint(found.path, info->base == AssetPathBase::Lua ? AssetPathBase::Project : info->base) : found.path;
    return true;
}

Guid editor::Project::Impl::EditorAssetResolver::findGuid(const std::string& path) const {
    const AssetDatabase& database = project->getAssetDatabase();
    const AssetIndex::Roots roots = project->getAssetRoots();
    // an asset-type path is relative to the assets directory; any other to the project
    const AssetDatabase::Resolution inAssets = database.lookupPath(AssetIndex::toProjectRelative(roots, AssetPathBase::Assets, path));
    if (inAssets.found() && (inAssets.type == AssetType::SubAsset || AssetTypes::info(inAssets.type).base == AssetPathBase::Assets)) {
        return inAssets.guid;
    }
    const AssetDatabase::Resolution inProject = database.lookupPath(path);
    return inProject.found() ? inProject.guid : Guid();
}

editor::MissingAssetTracker& editor::Project::getMissingAssets() {
    impl->missingAssets.update(impl->assetDatabase, impl->assetIndex);
    return impl->missingAssets;
}

bool editor::Project::resolveRegistryAssetRefs(EntityRegistry* registry, bool loading) {
    if (!registry || !impl->assetDatabase.isOpen()) {
        return false;
    }
    const AssetIndex::Roots roots = getAssetRoots();
    bool hintChanged = false;
    AssetRefSchema::forEachAssetRef(*registry, [&](AssetRef& ref, const AssetRefSite& site) {
        // instance roots resolve through the prefab code (PREFABS.md §3), which owns their
        // Missing Prefab state
        if (isPrefabExpected(site) && site.kind != DepEdgeKind::ScriptProperty) {
            return;
        }
        const std::string hint = AssetIndex::toProjectRelative(roots, site.base, ref.path);
        AssetDatabase::Resolution found = impl->assetDatabase.resolve(ref.guid, hint, site.expected,
                                                                !isPrefabExpected(site), !loading);
        // a plain path stays as it is written while it names the file: RefVisit::pathOnly keeps it too
        if (site.kind == DepEdgeKind::ComponentFile &&
                (!found.found() || PathOnlyGuids::sameFile(ref.path, AssetIndex::fromProjectRelative(roots, site.base, found.path)))) {
            return;
        }
        if (!found.found() && site.base == AssetPathBase::Assets && !isPrefabExpected(site)) {
            // #998: a project-relative path in an assets-relative field ("assets/x" stored as is
            // by an older editor): the one asset without the second assets folder, in memory only;
            // the scene is written with it when it is next saved
            found = impl->assetDatabase.resolveDoubledAssetsDir(hint, site.expected);
            if (found.found()) {
                ref.path = AssetIndex::fromProjectRelative(roots, site.base, found.path);
                ref.guid = found.guid;
                impl->doubledAssetPathsCorrected++;
                hintChanged = true;
                return;
            }
        }
        if (!found.found()) {
            return; // Missing: the reference stays as it is (R15)
        }
        const std::string current = AssetIndex::fromProjectRelative(roots, site.base, found.path);
        if (found.by == AssetDatabase::ResolvedBy::PathFallback) {
            // R11: listed under "Resolved by path" until the owner saves with the file's GUID
            if (!loading) ref.guid = found.guid;
            return;
        }
        if (ref.guid.isNull()) {
            ref.guid = found.guidToHold();
        }
        if (ref.path != current) {
            // a path that names another asset than the GUID (a hand-edited path, a stale GUID),
            // not a moved file: the GUID wins, and that is said once (#348)
            const AssetDatabase::Resolution named = ref.path.empty() ? AssetDatabase::Resolution() : impl->assetDatabase.lookupPath(hint);
            if (named.found() && named.guid != found.guid &&
                    impl->assetRefConflictsLogged.insert(site.locator() + "|" + hint + "|" + found.path).second) {
                const std::string owner = site.entity != NULL_ENTITY ? "GameObject '" + registry->getEntityName(site.entity) + "' " : std::string();
                Log::warn("%s%s names '%s', but its GUID is that of '%s', which it uses (the GUID wins): set the field again to use '%s'",
                          owner.c_str(), (site.component.empty() ? site.field : site.component + "." + site.field).c_str(), ref.path.c_str(),
                          current.c_str(), ref.path.c_str());
            }
            ref.path = current;
            hintChanged = true;
        }
    });
    return hintChanged;
}

void editor::Project::bindLoadedAssetRefs() {
    if (!impl->assetDatabase.isOpen()) {
        return;
    }
    for (SceneProject* sceneProject : getScenesAndPrefabStages()) {
        if (sceneProject->scene && sceneProject->playState == ScenePlayState::STOPPED) {
            resolveSceneAssetRefs(*sceneProject, false);
        }
    }
    for (auto& [path, prefab] : impl->prefabAssets) {
        if (prefab.registry && resolveRegistryAssetRefs(prefab.registry.get(), false)) {
            prefab.contentVersion++;
        }
    }
}

bool editor::Project::resolveSceneAssetRefs(SceneProject& sceneProject, bool loading) {
    if (!sceneProject.scene || !impl->assetDatabase.isOpen()) {
        return false;
    }
    bool hintChanged = resolveRegistryAssetRefs(sceneProject.scene, loading);
    const AssetIndex::Roots roots = getAssetRoots();
    auto refresh = [&](AssetRef& ref, const AssetRefSite& site) {
        const std::string hint = AssetIndex::toProjectRelative(roots, site.base, ref.path);
        const AssetDatabase::Resolution found = impl->assetDatabase.resolve(ref.guid, hint, site.expected, true, !loading);
        if (!found.found()) {
            return;
        }
        if (found.by == AssetDatabase::ResolvedBy::PathFallback) {
            if (!loading) ref.guid = found.guid;
            return;
        }
        const std::string current = AssetIndex::fromProjectRelative(roots, site.base, found.path);
        if (ref.guid.isNull()) {
            ref.guid = found.guidToHold();
        }
        if (ref.path != current) {
            ref.path = current;
            hintChanged = true;
        }
    };
    AssetRefSchema::forEachSceneSettingsRef(*sceneProject.scene, refresh);
    // the scene's String Tables (content-bundles R48): project-relative, as its file lists them
    AssetRefSite tableSite;
    tableSite.expected = AssetType::StringTable;
    tableSite.base = AssetPathBase::Project;
    for (AssetRef& table : sceneProject.stringTables) refresh(table, tableSite);
    if (hintChanged) {
        // the links of submeshes whose .material file moved follow it
        for (auto& [key, link] : impl->materialFileLinks) {
            if (std::get<0>(key) != sceneProject.id) continue;
            MeshComponent* mesh = sceneProject.scene->findComponent<MeshComponent>(std::get<1>(key));
            if (mesh && std::get<2>(key) < mesh->numSubmeshes) {
                link.filePath = mesh->submeshes[std::get<2>(key)].material.name.path;
            }
        }
    }
    return hintChanged;
}

void editor::ProjectModels::bindMaterialAssetRefs(Material& material) {
    if (!impl->assetDatabase.isOpen()) {
        return;
    }
    const AssetIndex::Roots roots = facade().getAssetRoots();
    AssetRefSchema::forEachMaterialRef(material, std::string(), [&](AssetRef& ref, const AssetRefSite& site) {
        // name: in a .material file, the file itself (not a reference)
        if (!ref.guid.isNull() || site.kind == DepEdgeKind::MeshMaterialFile) {
            return;
        }
        // a path picked on Windows holds '\': a separator, as on every platform (Stream::portablePath)
        const std::string hint = AssetIndex::toProjectRelative(roots, site.base, Stream::portablePath(ref.path));
        AssetDatabase::Resolution found = impl->assetDatabase.resolve(ref.guid, hint, site.expected, true, true);
        // written a moment ago (a fork_shader, a tool's file) and not seen by a refresh yet
        if (!found.found() && facade().importUnseenAsset(hint)) found = impl->assetDatabase.resolve(ref.guid, hint, site.expected, true, true);
        if (found.found()) {
            // the GUID, and the path in the database's form, as the scene resolver writes it
            // (resolveAssetRefs): the file opens anywhere, not only where it was picked
            ref.guid = found.guidToHold();
            ref.path = AssetIndex::fromProjectRelative(roots, site.base, found.path);
        }
    });
}

bool editor::Project::importUnseenAsset(const std::string& relative) {
    if (relative.empty() || !impl->assetDatabase.isOpen() || impl->assetDatabase.lookupPath(relative).found()) return false;
    const fs::path file = FileUtils::pathFromUtf8(relative);
    std::error_code ec;
    if (!fs::is_regular_file(impl->projectPath / file, ec)) return false;
    // what else the database learns waits for the next refresh, as resolvePrefabPath does
    std::vector<AssetDatabase::Change> changes = impl->assetDatabase.importAssets(file);
    impl->pendingAssetChanges.insert(impl->pendingAssetChanges.end(), changes.begin(), changes.end());
    return impl->assetDatabase.lookupPath(relative).found();
}

editor::AssetDatabase::Resolution editor::Project::resolveAsset(const std::string& asset, const std::string& hint, AssetType expected) {
    const auto lookup = [&]() {
        if (Guid::isValidText(asset)) return impl->assetDatabase.resolve(Guid::parse(asset), hint, expected, expected != AssetType::Prefab);
        const std::string path = normalizeToProjectRelative(asset).generic_string();
        AssetDatabase::Resolution found = impl->assetDatabase.lookupPath(path);
        if (!found.found()) found = impl->assetDatabase.resolve(Guid(), path, expected, false);
        return found;
    };
    AssetDatabase::Resolution found = lookup();
    if (found.found()) {
        // found by a path whose file was still being written when the database last read it: the GUID
        // it shows by now is the asset's, not the one kept in memory for it
        if (Guid::isValidText(asset) || !impl->assetDatabase.changedWhileWaiting(found.path)) return found;
        refreshAssetDatabase(true);
        return lookup();
    }
    // a GUID names no path: only a walk can find a file the database has not seen
    if (Guid::isValidText(asset)) refreshAssetDatabase(true);
    else if (!importUnseenAsset(normalizeToProjectRelative(asset).generic_string())) return found;
    return lookup();
}

void editor::Project::refreshAssetHints() {
    for (SceneProject* sceneProject : getScenesAndPrefabStages()) {
        if (sceneProject->scene && resolveSceneAssetRefs(*sceneProject, false)) {
            sceneProject->isModified = true;
            sceneProject->needUpdateRender = true;
        }
    }
    // prefab files get the new hints when they are saved anyway (PREFABS.md §3)
    for (auto& [prefabPath, prefab] : impl->prefabAssets) {
        if (prefab.registry && resolveRegistryAssetRefs(prefab.registry.get(), false)) {
            prefab.contentVersion++;
        }
    }
}

void editor::Project::forEachLoadedAssetRef(const std::function<bool(AssetRef& ref, const AssetRefSite& site, const std::string& document)>& visit) {
    bool changed = false;
    std::string document;
    const auto visitor = [&](AssetRef& ref, const AssetRefSite& site) { changed |= visit(ref, site, document); };
    // project-relative, as the scene's file lists them
    AssetRefSite tableSite;
    tableSite.expected = AssetType::StringTable;
    tableSite.base = AssetPathBase::Project;
    for (SceneProject* sceneProject : getScenesAndPrefabStages()) {
        if (!sceneProject->scene) continue;
        changed = false;
        document = "scene:" + std::to_string(sceneProject->id);
        AssetRefSchema::forEachAssetRef(*sceneProject->scene, visitor);
        AssetRefSchema::forEachSceneSettingsRef(*sceneProject->scene, visitor);
        for (AssetRef& table : sceneProject->stringTables) visitor(table, tableSite);
        if (changed) {
            sceneProject->isModified = true;
            sceneProject->needUpdateRender = true;
        }
    }
    for (auto& [prefabPath, prefab] : impl->prefabAssets) {
        if (!prefab.registry) continue;
        changed = false;
        document = FileUtils::pathToUtf8(prefabPath);
        AssetRefSchema::forEachAssetRef(*prefab.registry, visitor);
        if (changed) prefab.contentVersion++;
    }
}

Guid editor::Project::prepareDocumentIdentity(YAML::Node& root, const fs::path& relativePath) {
    const std::string relative = normalizeToProjectRelative(relativePath).generic_string();
    AssetDatabase::AssetInfo info;
    Guid guid;
    std::vector<Guid> formerGuids;
    if (impl->assetDatabase.getInfo(fs::path(relative), info)) {
        guid = info.guid;
        formerGuids = info.formerGuids;
    }
    // a prefab carries its own GUID (Prefab::guid); a new file gets a fresh one
    if (root["guid"] && Guid::isValidText(root["guid"].as<std::string>())) {
        const Guid written = Guid::parse(root["guid"].as<std::string>());
        if (written != guid) {
            guid = written;
            formerGuids.clear();
        }
    }
    if (guid.isNull()) {
        guid = Guid::parse(AssetDatabase::generateGuid());
        while (!impl->assetDatabase.getPath(guid).empty()) {
            guid = Guid::parse(AssetDatabase::generateGuid());
        }
    }

    // guid (then formerGuids) after the leading header keys (formatVersion, type, version),
    // the rest in its order: readInFileIdentity finds formerGuids right after guid
    YAML::Node ordered(YAML::NodeType::Map);
    bool placed = false;
    // S25 R22: the asset's labels, from the label store (the file's own until the store has
    // read them), so a save keeps them and a label edit needs no save
    std::vector<std::string> labels;
    if (impl->assetLabels.isReady()) {
        labels = impl->assetLabels.labelsOf(guid);
    } else {
        AssetLabels::readFileLabels(impl->projectPath / relative, true, labels);
    }
    auto place = [&]() {
        ordered["guid"] = guid.str();
        if (!formerGuids.empty()) {
            YAML::Node list(YAML::NodeType::Sequence);
            list.SetStyle(YAML::EmitterStyle::Flow);
            for (const Guid& former : formerGuids) list.push_back(former.str());
            ordered["formerGuids"] = list;
        }
        if (!labels.empty()) {
            YAML::Node list(YAML::NodeType::Sequence);
            list.SetStyle(YAML::EmitterStyle::Flow);
            for (const std::string& label : labels) list.push_back(label);
            ordered["labels"] = list;
        }
        placed = true;
    };
    for (const auto& entry : root) {
        const std::string key = entry.first.as<std::string>();
        if (key == "guid" || key == "formerGuids" || key == "labels") {
            if (!placed && key == "guid") place();
            continue;
        }
        if (!placed && key != "formatVersion" && key != "type" && key != "version") {
            place();
        }
        ordered[key] = entry.second;
    }
    if (!placed) {
        place();
    }
    root = ordered;
    return guid;
}

std::string editor::ProjectModels::materialFileText(const fs::path& file, const Material& material) {
    Material bound = material;
    bindMaterialAssetRefs(bound);
    YAML::Node root = Stream::encodeMaterial(bound);
    // a file the database has not scanned yet (copied in from outside) keeps the GUID it came with
    AssetDatabase::AssetInfo known;
    if (!impl->assetDatabase.getInfo(facade().normalizeToProjectRelative(file), known)) {
        std::error_code ec;
        if (fs::exists(file, ec)) {
            try {
                const YAML::Node existing = DocumentFiles::read(file, DocumentKind::Material).root;
                if (existing["guid"]) root["guid"] = existing["guid"];
            } catch (const std::exception&) {
                // unreadable: a new identity, as a new file gets
            }
        }
    }
    facade().prepareDocumentIdentity(root, file);
    return FileUtils::withLineEndings(file, DocumentFiles::materialText(root, file) + "\n");
}

editor::SaveResult editor::ProjectModels::writeMaterialFile(const fs::path& relativePath, const Material& material,
                                                            DegradedSavePolicy policy, std::string* error) {
    // the GUIDs it records have their metas on disk: a meta deleted alone is written now (no refresh writes it)
    impl->assetDatabase.writeMissingMetas();
    const fs::path relative = facade().normalizeToProjectRelative(relativePath);
    Material bound = material;
    bindMaterialAssetRefs(bound);
    YAML::Node root = Stream::encodeMaterial(bound);
    const Guid guid = facade().prepareDocumentIdentity(root, relative);
    const bool held = MadeDocuments::holds(impl->projectPath / relative);
    const SaveResult saved = DocumentFiles::saveMaterial(impl->projectPath / relative, root, policy, error);
    if (saved == SaveResult::Saved) {
        MadeDocuments::saved(impl->projectPath / relative, held);
        impl->assetDatabase.registerAsset(relative, guid.str());
        impl->assetIndex.updateReferrer(relative.generic_string());
        // what is linked to it takes it through the hot reload; an edit until then is no edit of another program's version
        const std::string written = DocumentFiles::fileSha1(impl->projectPath / relative);
        for (auto& [key, link] : impl->materialFileLinks) {
            if (link.filePath == relative.generic_string()) link.fileSha1 = written;
        }
    }
    return saved;
}

void editor::Project::collectRegistryEdges(EntityRegistry* registry, const Guid& referrer, DepEdgeKind componentKind, std::vector<DepEdge>& out) {
    const AssetIndex::Roots roots = getAssetRoots();
    EntityPath::Cache cache;
    AssetRefSchema::forEachAssetRef(*registry, [&](AssetRef& ref, const AssetRefSite& site) {
        DepEdge edge;
        edge.referrer = referrer;
        edge.kind = site.kind == DepEdgeKind::SceneComponent ? componentKind : site.kind;
        edge.field = site.locator();
        edge.ordinal = site.ordinal;
        edge.entity = site.entity;
        edge.entityPath = EntityPath::of(registry, site.entity, &cache);
        edge.component = site.component;
        edge.expected = site.expected;
        edge.target = ref.guid;
        edge.targetPath = AssetIndex::toProjectRelative(roots, site.base, ref.path);
        if (edge.target.isNull()) {
            const AssetDatabase::Resolution found = impl->assetDatabase.lookupPath(edge.targetPath);
            if (found.found()) edge.target = found.guid;
        }
        AssetIndex::followDoubledAssetsDir(impl->assetDatabase, edge);
        if (!isValidDepEdge(edge)) return;
        if (site.expected == AssetType::Texture && site.entity != NULL_ENTITY) describeOpenTexture(registry, site, edge);
        out.push_back(std::move(edge));
    });
}

void editor::Project::collectMemoryEdges(std::unordered_map<Guid, std::vector<DepEdge>>& edges) {
    const AssetIndex::Roots roots = getAssetRoots();
    auto collectRegistry = [this](EntityRegistry* registry, const Guid& referrer, DepEdgeKind componentKind, std::vector<DepEdge>& out) {
        collectRegistryEdges(registry, referrer, componentKind, out);
    };

    // every loaded document answers from memory: its unsaved edits count, and its field
    // locators are the ones the editor edits (AssetRefEditor)
    for (SceneProject* sceneProject : getScenesAndPrefabStages()) {
        if (!sceneProject->scene) {
            continue;
        }
        // a prefab stage edits its prefab asset; a scene its file (a never-saved one has no edges)
        Guid referrer;
        DepEdgeKind kind = DepEdgeKind::SceneComponent;
        if (PrefabStage* stage = prefabs().getPrefabStage(sceneProject->id)) {
            referrer = impl->assetDatabase.getAssetGuid(stage->assetPath);
            kind = DepEdgeKind::PrefabComponent;
        } else if (!sceneProject->filepath.empty()) {
            referrer = impl->assetDatabase.getAssetGuid(sceneProject->filepath);
        }
        if (referrer.isNull()) {
            continue;
        }
        std::vector<DepEdge>& out = edges[referrer];
        collectRegistry(sceneProject->scene, referrer, kind, out);
        AssetRefSchema::forEachSceneSettingsRef(*sceneProject->scene, [&](AssetRef& ref, const AssetRefSite& site) {
            DepEdge edge;
            edge.referrer = referrer;
            edge.kind = site.kind;
            edge.field = site.locator("settings");
            edge.ordinal = site.ordinal;
            edge.expected = site.expected;
            edge.target = ref.guid;
            edge.targetPath = AssetIndex::toProjectRelative(roots, site.base, ref.path);
            if (isValidDepEdge(edge)) out.push_back(std::move(edge));
        });
        // the build's prefab list and the child scenes
        for (size_t i = 0; i < sceneProject->prefabs.size(); i++) {
            const PrefabSceneInfo& info = sceneProject->prefabs[i];
            DepEdge edge;
            edge.referrer = referrer;
            edge.kind = DepEdgeKind::ScenePrefabList;
            edge.field = "scene/prefabs[" + std::to_string(i) + "]";
            edge.expected = AssetType::Prefab;
            edge.target = Guid::parse(info.guid);
            edge.targetPath = info.prefabPath.generic_string();
            if (isValidDepEdge(edge)) out.push_back(std::move(edge));
        }
        for (size_t i = 0; i < sceneProject->childScenes.size(); i++) {
            const SceneProject* child = getScene(sceneProject->childScenes[i].id);
            if (!child || child->filepath.empty()) continue;
            DepEdge edge;
            edge.referrer = referrer;
            edge.kind = DepEdgeKind::ChildScene;
            edge.field = "scene/childScenes[" + std::to_string(i) + "]";
            edge.expected = AssetType::Scene;
            edge.targetPath = child->filepath.generic_string();
            edge.target = impl->assetDatabase.getAssetGuid(child->filepath);
            if (isValidDepEdge(edge)) out.push_back(std::move(edge));
        }
        // its String Tables, as AssetRefSchema's stringTables row reads them from the file
        for (size_t i = 0; i < sceneProject->stringTables.size(); i++) {
            const AssetRef& table = sceneProject->stringTables[i];
            DepEdge edge;
            edge.referrer = referrer;
            edge.kind = DepEdgeKind::SceneSettings;
            edge.field = "scene/stringTables[" + std::to_string(i) + "]";
            edge.expected = AssetType::StringTable;
            edge.target = table.guid;
            edge.targetPath = table.path;
            if (edge.target.isNull()) {
                const AssetDatabase::Resolution found = impl->assetDatabase.lookupPath(edge.targetPath);
                if (found.found()) edge.target = found.guid;
            }
            if (isValidDepEdge(edge)) out.push_back(std::move(edge));
        }
    }
    for (auto& [prefabPath, prefab] : impl->prefabAssets) {
        if (!prefab.registry) {
            continue;
        }
        const Guid referrer = impl->assetDatabase.getAssetGuid(prefabPath);
        if (referrer.isNull() || edges.count(referrer)) {
            continue;
        }
        collectRegistry(prefab.registry.get(), referrer, DepEdgeKind::PrefabComponent, edges[referrer]);
    }
}

bool editor::Project::applyOpenAssetChanges(double budgetMs) {
    if (impl->openAssetChangesDone >= impl->openAssetChanges.size()) {
        return true;
    }
    // as a refresh's changes, applied after Play
    if (isAnyScenePlaying()) {
        return true;
    }
    // in batches as a walk reports them, so the per-batch work (references, tilesets) runs once
    // per batch and a large set of new files does not hold one frame
    constexpr size_t batch = 16;
    const auto started = std::chrono::steady_clock::now();
    while (impl->openAssetChangesDone < impl->openAssetChanges.size()) {
        const size_t end = std::min(impl->openAssetChanges.size(), impl->openAssetChangesDone + batch);
        const std::vector<AssetDatabase::Change> changes(impl->openAssetChanges.begin() + (std::ptrdiff_t)impl->openAssetChangesDone,
                                                         impl->openAssetChanges.begin() + (std::ptrdiff_t)end);
        impl->openAssetChangesDone = end;
        onAssetFilesChanged(changes);
        if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() >= budgetMs) break;
    }
    if (impl->openAssetChangesDone < impl->openAssetChanges.size()) {
        return false;
    }
    impl->openAssetChanges.clear();
    impl->openAssetChangesDone = 0;
    return true;
}

void editor::Project::onAssetFilesChanged(const std::vector<AssetDatabase::Change>& changes) {
    if (changes.empty()) {
        return;
    }
    // prefabs: moved ones get their new path in memory, removed ones leave Missing Prefab
    // instances, added ones relink them (PREFABS.md §3)
    impl->applyAssetChanges(changes);
    impl->assetIndex.update(changes);
    // S45: a member the database saw move (renamed with its .meta) rebuilds the atlases packing it, which
    // find it by GUID: the rebuild its file change started ran on the database before this walk, and
    // found the GUID's old path gone
    if (sprite::SpriteAtlasBuilder::get().getProject() == this) {
        for (const AssetDatabase::Change& change : changes) {
            if (change.type != AssetDatabase::Change::Type::Moved) continue;
            const std::string path = (getProjectPath() / change.path).string();
            if (!SpriteSheetSources::isTexturePath(path) && !SpriteSheetPool::isAsepritePath(path)) continue;
            sprite::SpriteAtlasBuilder::get().memberChanged((getProjectPath() / change.oldPath).string());
            sprite::SpriteAtlasBuilder::get().memberChanged(path);
        }
    }
    // S25: an asset edited, put back or arriving outside the editor brings its labels
    for (const AssetDatabase::Change& change : changes) {
        if (change.type != AssetDatabase::Change::Type::Removed && Guid::isValidText(change.guid)) {
            impl->assetLabels.refreshAsset(Guid::parse(change.guid));
        }
    }
    if (std::any_of(changes.begin(), changes.end(), [](const AssetDatabase::Change& change) {
            return change.type != AssetDatabase::Change::Type::Modified; })) {
        // references follow their assets' GUIDs: moved ones get the new hints, a file put
        // back resolves again
        const PathOnlyGuids::MovedScope moved(changes, getAssetRoots().assetsDir);
        refreshAssetHints();
        // tilesets resolve their sources by GUID when loaded (S50): one whose image moved,
        // went or came back resolves again on its layers' next update
        TilesetPool::clear();
    }
    // Pixel Art Mode (S42 R1): an added image is pixel art from its import, drawn or not yet
    if (impl->pixelArtSettings.enabled) {
        for (const AssetDatabase::Change& change : changes) {
            if (change.type != AssetDatabase::Change::Type::Added) continue;
            const fs::path absolute = getProjectPath() / change.path;
            if (isInsideAssetsPath(absolute)) writeImportSettingsNow(*this, normalizeToAssetsRelative(absolute).generic_string());
        }
    }
    // a model arriving is a new import: it takes the current humanoid naming rules where they map it
    // otherwise (a model imported before keeps its status until a reimport, pose/HumanoidMap.h)
    for (const AssetDatabase::Change& change : changes) {
        // glTF and FBX (an OBJ has no skeleton)
        if (change.type != AssetDatabase::Change::Type::Added || !anim::isModelFilePath(change.path.generic_string())) continue;
        const fs::path absolute = getProjectPath() / change.path;
        if (isInsideAssetsPath(absolute)) PoseRigProvider::adoptNameRules(this, absolute);
    }
    // what the pixel-art check kept of closed scenes follows the files' stamps; files added, moved
    // or removed (references resolve by GUID) and prefabs (instances in those scenes) it cannot see
    if (std::any_of(changes.begin(), changes.end(), [](const AssetDatabase::Change& change) {
            return change.type != AssetDatabase::Change::Type::Modified || change.path.extension() == ".prefab"; })) {
        pixelart::forgetInputCache();
    }
    // the Pixel Art Check window checks again after imports (S42 R19)
    pixelart::PixelArtMode::get().notifyAssets();
    // Pixel Art Mode's Check on Import (S42 R1): registered only while the mode is on
    if (pixelart::PixelArtMode::get().importHookRegistered()) {
        std::vector<std::string> textures;
        for (const AssetDatabase::Change& change : changes) {
            if (change.type == AssetDatabase::Change::Type::Removed) continue;
            const std::string relative = change.path.generic_string();
            if (isTextureSource(relative)) textures.push_back(relative);
        }
        if (!textures.empty()) pixelart::PixelArtMode::get().assetsChanged(this, textures);
    }
}
