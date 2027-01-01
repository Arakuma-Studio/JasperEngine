// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/TerrainFoliagePanel.h"

#include "Backend.h"
#include "Out.h"
#include "component/MeshComponent.h"
#include "App.h"
#include "Project.h"
#include "Theme.h"
#include "command/CommandHandle.h"
#include "command/type/PropertyCmd.h"
#include "command/type/TreeEditCmd.h"
#include "component/InstancedMeshComponent.h"
#include "component/ModelComponent.h"
#include "component/TerrainComponent.h"
#include "component/TerrainWorldComponent.h"
#include "foliage/FoliageOpRunner.h"
#include "terrain/TerrainOverlay.h"
#include "foliage/TreeDataFile.h"
#include "terrain/TreeStore.h"
#include "subsystem/FoliageSystem.h"
#include "terrain/FoliageRules.h"
#include "terrain/FoliageScatter.h"
#include "terrainworld/TerrainWorldTrees.h"
#include "util/FileDialogs.h"
#include "util/ImpostorBaker.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "util/Util.h"
#include "widget/ColorField.h"
#include "widget/ColorPickerWindow.h"
#include "widget/PanelRows.h"
#include "window/EditorModal.h"
#include "window/ProjectWindow.h"

#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>

using namespace jasperengine;
namespace fs = std::filesystem;

namespace {

    // trees are counted per cell of this grid, so a big image does not read as single dots
    constexpr int TREE_OVERLAY_GRID = 96;

    // blue, through green and yellow, to red; nothing at all stays faint
    Vector4 foliageHeat(float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        const float r = std::clamp(t * 2.0f - 0.5f, 0.0f, 1.0f);
        const float g = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f;
        const float b = std::clamp(1.0f - t * 2.0f, 0.0f, 1.0f);
        return Vector4(r, g, b, t > 0.0f ? 1.0f : 0.15f);
    }

    int foliageOverlayLayer(const editor::TerrainOverlayBake& context) {
        return std::max(context.settings->layer, 0);
    }

    // Each texel's value per square unit, in the image's order
    std::vector<float> densityValues(const editor::TerrainOverlayBake& context) {
        std::vector<float> values(static_cast<size_t>(context.width) * context.height, 0.0f);
        const int layer = foliageOverlayLayer(context);
        if (layer >= static_cast<int>(context.terrain->foliageLayers.size())) return values;
        const terraincore::MapId map{terraincore::MapKind::Density, layer};
        const terraincore::MapFormat format = context.store->format(map);
        if (!format.exists || format.bounds.empty()) return values;
        std::vector<float> densities(static_cast<size_t>(format.bounds.area()));
        if (!context.store->read(map, format.bounds, densities)) return values;
        const float scale = context.terrain->foliageLayers[layer].density;
        for (int y = 0; y < context.height; y++) {
            for (int x = 0; x < context.width; x++) {
                const Vector2 local = context.localOf(x, y);
                const Vector2 at = context.store->texelOfWorld(map, local.x, local.y);
                const int tx = std::clamp(static_cast<int>(std::lround(at.x)), 0, format.bounds.w - 1);
                const int ty = std::clamp(static_cast<int>(std::lround(at.y)), 0, format.bounds.h - 1);
                values[static_cast<size_t>(y) * context.width + x] = densities[static_cast<size_t>(ty) * format.bounds.w + tx] * scale;
            }
        }
        return values;
    }

    std::vector<float> treeValues(const editor::TerrainOverlayBake& context) {
        std::vector<float> values(static_cast<size_t>(context.width) * context.height, 0.0f);
        const float size = context.terrain->terrainSize;
        const FoliageSystem* foliage = context.scene ? context.scene->getSystem<FoliageSystem>().get() : nullptr;
        const std::shared_ptr<const terraincore::TreeStore> trees = foliage ? foliage->getTreeStore(context.entity) : nullptr;
        if (!trees || size <= 0.0f) return values;
        const float half = size * 0.5f;
        const float cell = size / static_cast<float>(TREE_OVERLAY_GRID);
        std::vector<float> cells(static_cast<size_t>(TREE_OVERLAY_GRID) * TREE_OVERLAY_GRID, 0.0f);
        for (const terraincore::TreeRecord& record : trees->records()) {
            const int cx = std::clamp(static_cast<int>((terraincore::foliageTreeLocalX(record, size) + half) / cell), 0, TREE_OVERLAY_GRID - 1);
            const int cz = std::clamp(static_cast<int>((terraincore::foliageTreeLocalZ(record, size) + half) / cell), 0, TREE_OVERLAY_GRID - 1);
            cells[static_cast<size_t>(cz) * TREE_OVERLAY_GRID + cx] += 1.0f / (cell * cell);
        }
        for (int y = 0; y < context.height; y++) {
            for (int x = 0; x < context.width; x++) {
                const Vector2 local = context.localOf(x, y);
                const int cx = std::clamp(static_cast<int>((local.x + half) / cell), 0, TREE_OVERLAY_GRID - 1);
                const int cz = std::clamp(static_cast<int>((local.y + half) / cell), 0, TREE_OVERLAY_GRID - 1);
                values[static_cast<size_t>(y) * context.width + x] = cells[static_cast<size_t>(cz) * TREE_OVERLAY_GRID + cx];
            }
        }
        return values;
    }

    float largestValue(const std::vector<float>& values) {
        float top = 0.0f;
        for (float value : values) top = std::max(top, value);
        return top;
    }

    void bakeHeat(const std::vector<float>& values, std::vector<uint8_t>& rgba) {
        const float top = largestValue(values);
        const float scale = top > 0.0f ? 1.0f / top : 0.0f;
        for (size_t i = 0; i < values.size(); i++) {
            const Vector4 color = foliageHeat(values[i] * scale);
            rgba[i * 4 + 0] = static_cast<uint8_t>(std::lround(color.x * 255.0f));
            rgba[i * 4 + 1] = static_cast<uint8_t>(std::lround(color.y * 255.0f));
            rgba[i * 4 + 2] = static_cast<uint8_t>(std::lround(color.z * 255.0f));
            rgba[i * 4 + 3] = static_cast<uint8_t>(std::lround(color.w * 255.0f));
        }
    }

    std::vector<editor::TerrainOverlayLegendStop> heatLegend(const std::vector<float>& values) {
        const float top = largestValue(values);
        const auto label = [](float value) {
            char text[48];
            std::snprintf(text, sizeof(text), "%.3g per m2", value);
            return std::string(text);
        };
        return {{"none", foliageHeat(0.0f)}, {label(top * 0.5f), foliageHeat(0.5f)}, {label(top), foliageHeat(1.0f)}};
    }

    // T5 R51, R57: T1's terrain overlays gain "density" (the overlay's layer) and "tree_density"
    void registerFoliageOverlays() {
        editor::TerrainOverlay::registerSource("density",
            [](const editor::TerrainOverlayBake& context, std::vector<uint8_t>& rgba) { bakeHeat(densityValues(context), rgba); },
            [](const editor::TerrainOverlayBake& context) { return heatLegend(densityValues(context)); });
        editor::TerrainOverlay::registerSource("tree_density",
            [](const editor::TerrainOverlayBake& context, std::vector<uint8_t>& rgba) { bakeHeat(treeValues(context), rgba); },
            [](const editor::TerrainOverlayBake& context) { return heatLegend(treeValues(context)); });
    }


    const char* const FOLIAGE_TIER_NAMES[] = {"Desktop", "Mobile", "Web"};

    double foliageSeconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    std::string prototypeName(const TerrainTreePrototype& prototype) {
        return prototype.meshPath.empty() ? std::string("Empty") : fs::path(prototype.meshPath.str()).stem().string();
    }

}

editor::TerrainFoliagePanel::TerrainFoliagePanel(Project* project): project(project) {
    registerFoliageOverlays();
}

editor::TerrainFoliagePanel::~TerrainFoliagePanel() = default;

// The Scene view's terrain overlay (T1 R65) set to one of T5's sources, or back to none
void editor::TerrainFoliagePanel::showOverlay(SceneProject* sceneProject, const char* label, const char* source, int layer) {
    TerrainOverlaySettings& overlay = sceneProject->displaySettings.terrainOverlay;
    bool shown = overlay.source == source && (layer < 0 || overlay.layer == layer);
    if (!ImGui::Checkbox(label, &shown)) return;
    if (shown) {
        overlay.source = source;
        if (layer >= 0) overlay.layer = layer;
    } else {
        overlay.source.clear();
    }
    sceneProject->needUpdateRender = true;
    project->saveWorkspaceFile();
}

bool editor::TerrainFoliagePanel::isReady(const TerrainComponent& terrain) const {
    return prototype >= 0 && prototype < static_cast<int>(terrain.treePrototypes.size());
}

bool editor::TerrainFoliagePanel::setPrototypes(SceneProject* sceneProject, Entity entity, const std::vector<TerrainTreePrototype>& prototypes, const std::string& name) {
    (void)name;
    CommandHandle::get(sceneProject->id)->addCommandNoMerge(new PropertyCmd<std::vector<TerrainTreePrototype>>(
        project, sceneProject->id, entity, ComponentType::TerrainComponent, "treePrototypes", prototypes));
    return true;
}

void editor::TerrainFoliagePanel::addPrototype(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain, const std::string& meshPath) {
    if (terrain.treePrototypes.size() >= static_cast<size_t>(terraincore::FOLIAGE_MAX_PROTOTYPES)) return;
    std::vector<TerrainTreePrototype> prototypes = terrain.treePrototypes;
    TerrainTreePrototype added;
    uint32_t id = 1;
    for (const TerrainTreePrototype& existing : prototypes) id = std::max(id, existing.id + 1);
    added.id = id;
    added.meshPath = AssetRef(meshPath);
    prototypes.push_back(added);
    if (setPrototypes(sceneProject, entity, prototypes, "Add Tree Prototype")) {
        prototype = static_cast<int>(prototypes.size()) - 1;
    }
}

bool editor::TerrainFoliagePanel::removePrototype(SceneProject* sceneProject, Entity entity, int index, std::string& error) {
    TerrainComponent& terrain = sceneProject->scene->getComponent<TerrainComponent>(entity);
    if (index < 0 || index >= static_cast<int>(terrain.treePrototypes.size())) return false;
    FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();
    const uint32_t id = terrain.treePrototypes[index].id;

    // one undo step: the records go with their prototype
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    const size_t start = history->mark();
    if (sceneProject->scene->findComponent<TerrainWorldComponent>(entity)) {
        // T4 R27: every tile's, those out of memory too
        TerrainWorldTreeEdit edit(project, sceneProject->id, entity);
        for (const terraincore::TileCoord& tile : edit.presentTiles()) {
            const terraincore::TreeStore* store = edit.trees(tile, &error);
            if (!store) {
                // its trees would stay, and show as the next prototype that takes the id
                edit.revert();
                error += "; nothing was changed.";
                return false;
            }
            std::vector<uint32_t> removed;
            for (const terraincore::TreeRecord& record : store->records()) {
                if (record.prototypeId == id) removed.push_back(record.id);
            }
            if (!removed.empty()) edit.apply(tile, removed, {});
        }
        if (!edit.commit("Erase Trees (" + sceneProject->scene->getEntityName(entity) + ")", &error)) return false;
    } else if (std::shared_ptr<terraincore::TreeStore> store = foliage->getTreeStore(entity)) {
        std::vector<uint32_t> removed;
        for (const terraincore::TreeRecord& record : store->records()) {
            if (record.prototypeId == id) removed.push_back(record.id);
        }
        if (!removed.empty()) {
            terraincore::TreeDelta delta;
            store->apply(removed, {}, {}, &delta);
            history->addCommand(new TreeEditCmd(project, sceneProject->id, entity, "Erase Trees (" + sceneProject->scene->getEntityName(entity) + ")", std::move(delta)));
        }
    }
    std::vector<TerrainTreePrototype> prototypes = terrain.treePrototypes;
    prototypes.erase(prototypes.begin() + index);
    setPrototypes(sceneProject, entity, prototypes, "Remove Tree Prototype");
    history->groupSince(start, "Remove Tree Prototype");
    prototype = std::clamp(prototype, 0, std::max(0, static_cast<int>(prototypes.size()) - 1));
    return true;
}

void editor::TerrainFoliagePanel::drawPrototypeGrid(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    const float cell = ImGui::GetFrameHeight() * 3.0f;
    const float available = ImGui::GetContentRegionAvail().x;
    const float tile = cell + ImGui::GetStyle().FramePadding.x * 2.0f;
    const int columns = std::max(1, static_cast<int>((available + ImGui::GetStyle().ItemSpacing.x) / (tile + ImGui::GetStyle().ItemSpacing.x)));
    FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();

    static int removeIndex = -1;
    ImGui::BeginGroup();
    ImGui::PushID("tree_prototypes");
    for (int i = 0; i < static_cast<int>(terrain.treePrototypes.size()); i++) {
        ImGui::PushID(i);
        if (i % columns != 0) ImGui::SameLine();
        const TerrainTreePrototype& authored = terrain.treePrototypes[i];
        int width = 0, height = 0;
        ImTextureID thumbnail = Backend::getApp().getProjectWindow()->getAssetThumbnail(authored.meshPath.str(), width, height);
        const bool selected = i == prototype;
        if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
        const std::string name = prototypeName(authored);
        bool clicked;
        if (thumbnail) {
            clicked = ImGui::ImageButton("##thumb", thumbnail, ImVec2(cell, cell));
        } else {
            clicked = textfit::button((name + "##thumb").c_str(), ImVec2(cell + ImGui::GetStyle().FramePadding.x * 2.0f, cell + ImGui::GetStyle().FramePadding.y * 2.0f));
        }
        if (selected) ImGui::PopStyleColor();
        if (clicked) prototype = i;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name.c_str());
        if (ImGui::BeginPopupContextItem("##context")) {
            if (ImGui::MenuItem("Edit")) prototype = i;
            if (ImGui::MenuItem("Bake Impostor")) {
                prototype = i;
                ImpostorBaker::Request request;
                request.sceneId = sceneProject->id;
                request.terrain = entity;
                request.prototypes = {i};
                request.views = bakeViews;
                request.resolution = bakeResolution;
                std::string error;
                Project* owner = project;
                const uint32_t sceneId = sceneProject->id;
                ImpostorBaker::start(project, request, [owner, sceneId, entity](const std::vector<ImpostorBakeResult>& results, bool cancelled) {
                    if (!cancelled) ImpostorBaker::applyResults(owner, sceneId, entity, results);
                }, nullptr, error);
                if (!error.empty()) bakeStatus = error;
            }
            if (ImGui::MenuItem("Remove")) removeIndex = i;
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::PopID();

    // removing asks when instances exist
    if (removeIndex >= 0) {
        // a World's trees are in tiles out of memory too: it always asks
        const bool world = sceneProject->scene->findComponent<TerrainWorldComponent>(entity) != nullptr;
        uint64_t count = world ? 1 : 0;
        if (!world && removeIndex < static_cast<int>(terrain.treePrototypes.size())) {
            if (std::shared_ptr<terraincore::TreeStore> store = foliage->getTreeStore(entity)) {
                for (const terraincore::TreeRecord& record : store->records()) {
                    if (record.prototypeId == terrain.treePrototypes[removeIndex].id) count++;
                }
            }
        }
        if (count == 0) {
            bakeStatus.clear();
            removePrototype(sceneProject, entity, removeIndex, bakeStatus);
            removeIndex = -1;
        } else {
            ImGui::OpenPopup("Remove Tree Prototype");
        }
    }
    if (EditorModal::begin("Remove Tree Prototype", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        EditorModal::message("Remove this prototype's trees on the Terrain with it?");
        ImGui::TextWrapped("Remove this prototype's trees on the Terrain with it?");
        if (EditorModal::button("Remove", "ok")) {
            bakeStatus.clear();
            removePrototype(sceneProject, entity, removeIndex, bakeStatus);
            removeIndex = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (EditorModal::button("Cancel", "cancel")) {
            removeIndex = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    const bool full = terrain.treePrototypes.size() >= static_cast<size_t>(terraincore::FOLIAGE_MAX_PROTOTYPES);
    ImGui::BeginDisabled(full);
    if (ImGui::Button("Add##tree_prototype")) {
        const std::string path = FileDialogs::openFileDialog(project->getAssetsPath().string(), FILE_DIALOG_MODEL);
        if (!path.empty()) addDropped(sceneProject, entity, terrain, {path});
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", full ? "A Terrain has no room for another tree: remove one first" : "Choose a model of the project as a tree");
    ImGui::SameLine();
    textfit::text(terrain.treePrototypes.empty() ? "or drop models here" : "or drop models on the trees");
    if (!addError.empty()) textfit::wrappedColored(Theme::Colors::WarningText, addError.c_str());
    ImGui::EndGroup();
    // the whole grid takes a drop, every model of it
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("resource_files")) addDropped(sceneProject, entity, terrain, Util::getStringsFromPayload(payload));
        ImGui::EndDragDropTarget();
    }
}

std::vector<std::string> editor::TerrainFoliagePanel::modelsOf(const std::vector<std::string>& files) {
    std::vector<std::string> models;
    std::copy_if(files.begin(), files.end(), std::back_inserter(models), [](const std::string& file) { return Util::isModelFile(file); });
    return models;
}

void editor::TerrainFoliagePanel::addDropped(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain, const std::vector<std::string>& files) {
    addError.clear();
    const std::vector<std::string> models = modelsOf(files);
    if (models.empty()) {
        addError = "A tree is a model: drop a .gltf, .glb, .obj or .fbx file.";
        return;
    }
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    const size_t start = history->mark();
    for (const std::string& model : models) {
        if (!project->isInsideAssetsPath(model)) {
            addError = "A tree's model must be inside the project: import it first.";
            continue;
        }
        addPrototype(sceneProject, entity, terrain, project->normalizeToAssetsRelative(model).generic_string());
    }
    history->groupSince(start, "Add Tree Prototypes");
}

void editor::TerrainFoliagePanel::drawImpostor(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain, TerrainTreePrototype& authored) {
    ui::panelRow("Impostor", "The last LOD: one quad per instance, lit through baked normals. Baked per mesh, one view per frame.");
    const ImpostorState state = ImpostorBaker::stateOf(project, authored.meshPath.str(), authored.impostorViews, authored.impostorSourceHash);
    ImGui::TextUnformatted(state == ImpostorState::None ? "None" : state == ImpostorState::Baked ? "Baked" : "Out of Date");

    ui::panelRow("Views");
    int viewChoice = bakeViews == 4 ? 0 : bakeViews == 16 ? 2 : 1;
    const char* const viewNames[] = {"4", "8", "16"};
    if (ImGui::Combo("##impostor_views", &viewChoice, viewNames, 3)) bakeViews = viewChoice == 0 ? 4 : viewChoice == 2 ? 16 : 8;
    ui::panelRow("Resolution");
    int resolutionChoice = bakeResolution == 128 ? 0 : bakeResolution == 512 ? 2 : 1;
    const char* const resolutionNames[] = {"128", "256", "512"};
    if (ImGui::Combo("##impostor_resolution", &resolutionChoice, resolutionNames, 3)) bakeResolution = resolutionChoice == 0 ? 128 : resolutionChoice == 2 ? 512 : 256;

    ui::panelRow("Bake");
    const bool baking = ImpostorBaker::isRunning();
    ImGui::BeginDisabled(baking);
    const auto startBake = [&](std::vector<int> prototypes) {
        ImpostorBaker::Request request;
        request.sceneId = sceneProject->id;
        request.terrain = entity;
        request.prototypes = std::move(prototypes);
        request.views = bakeViews;
        request.resolution = bakeResolution;
        std::string error;
        Project* owner = project;
        const uint32_t sceneId = sceneProject->id;
        double* share = &bakeShare;
        bakeShare = 0.0;
        const bool started = ImpostorBaker::start(project, request, [owner, sceneId, entity, share](const std::vector<ImpostorBakeResult>& results, bool cancelled) {
            *share = -1.0;
            if (!cancelled) ImpostorBaker::applyResults(owner, sceneId, entity, results);
        }, [share](double done) { *share = done; }, error);
        bakeStatus = started ? std::string() : error;
        if (!started) bakeShare = -1.0;
    };
    responsive::Flow bakeRow;
    bakeRow.nextButton("Bake Impostor");
    if (ImGui::Button("Bake Impostor")) startBake({prototype});
    bakeRow.nextButton("Bake All");
    if (ImGui::Button("Bake All")) {
        std::vector<int> all;
        for (int i = 0; i < static_cast<int>(terrain.treePrototypes.size()); i++) all.push_back(i);
        startBake(std::move(all));
    }
    ImGui::EndDisabled();
    if (baking) {
        ImGui::ProgressBar(static_cast<float>(std::max(bakeShare, 0.0)), ImVec2(-FLT_MIN, 0.0f));
        if (ImGui::Button("Cancel##bake")) ImpostorBaker::cancel();
    }
    if (!bakeStatus.empty()) ImGui::TextWrapped("%s", bakeStatus.c_str());

    if (!authored.impostorAlbedo.empty()) {
        int width = 0, height = 0;
        ImTextureID atlas = Backend::getApp().getProjectWindow()->getAssetThumbnail(authored.impostorAlbedo.getPath(0), width, height);
        if (atlas) {
            ui::panelRow("Atlas");
            ImGui::Image(atlas, ImVec2(ImGui::GetFrameHeight() * 6.0f, ImGui::GetFrameHeight() * 3.0f));
        }
    }
}

void editor::TerrainFoliagePanel::drawPrototypeFoldout(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    if (!isReady(terrain)) return;
    if (!Theme::foldoutHeader("Selected Prototype", ImGuiTreeNodeFlags_DefaultOpen)) return;

    TerrainTreePrototype authored = terrain.treePrototypes[prototype];
    bool changed = false;
    if (!ui::beginPanelRows("##prototype_rows", "LOD 1 Distance")) return;

    ui::panelRow("LODs", "Explicit LOD meshes and where they start; none: the generated levels of the mesh.");
    ImGui::TextUnformatted(authored.lodMeshes.empty() ? "Generated" : "Explicit");
    for (size_t l = 0; l < authored.lodMeshes.size(); l++) {
        ui::panelRow(("LOD " + std::to_string(l + 1)).c_str());
        responsive::pathText(authored.lodMeshes[l].str().c_str());
        if (l < authored.lodDistances.size()) {
            ui::panelRow(("LOD " + std::to_string(l + 1) + " Distance").c_str());
            changed |= ImGui::DragFloat(("##lod_distance" + std::to_string(l)).c_str(), &authored.lodDistances[l], 1.0f, 0.0f, 5000.0f, "%.0f");
        }
    }

    ui::panelRow("Bend Factor", "How far the wind moves the whole tree, height squared; 0 draws the variant without wind.");
    changed |= ImGui::SliderFloat("##bend_factor", &authored.bendFactor, 0.0f, 1.0f, "%.2f");
    ui::panelRow("Wind Mask", "What masks the leaves' flutter.");
    int windMask = static_cast<int>(authored.windMask);
    const char* const maskNames[] = {"Height", "Vertex Color"};
    if (ImGui::Combo("##wind_mask", &windMask, maskNames, 2)) {
        authored.windMask = static_cast<TerrainTreeWindMask>(windMask);
        changed = true;
    }

    ui::panelRow("Shadows", "Which bands cast: each mesh LOD, and the impostor.");
    responsive::Flow shadows;
    for (int l = 0; l < 4; l++) {
        shadows.nextCheckbox("");
        bool on = (authored.shadowLodMask & (1u << l)) != 0;
        if (ImGui::Checkbox(("##shadow_lod" + std::to_string(l)).c_str(), &on)) {
            authored.shadowLodMask = static_cast<uint8_t>(on ? authored.shadowLodMask | (1u << l) : authored.shadowLodMask & ~(1u << l));
            changed = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("LOD %d casts", l);
    }
    shadows.nextCheckbox("");
    bool impostorCasts = (authored.shadowLodMask & 0x80u) != 0;
    if (ImGui::Checkbox("##shadow_impostor", &impostorCasts)) {
        authored.shadowLodMask = static_cast<uint8_t>(impostorCasts ? authored.shadowLodMask | 0x80u : authored.shadowLodMask & 0x7Fu);
        changed = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The impostor casts");

    ui::panelRow("Collision", "A static capsule per tree, while the scene simulates.");
    int collision = static_cast<int>(authored.collision);
    const char* const collisionNames[] = {"None", "Capsule"};
    if (ImGui::Combo("##collision", &collision, collisionNames, 2)) {
        authored.collision = static_cast<TerrainTreeCollision>(collision);
        changed = true;
    }
    if (authored.collision == TerrainTreeCollision::Capsule) {
        ui::panelRow("Radius");
        changed |= ImGui::DragFloat("##collision_radius", &authored.collisionRadius, 0.01f, 0.01f, 50.0f, "%.2f");
        ui::panelRow("Height");
        changed |= ImGui::DragFloat("##collision_height", &authored.collisionHeight, 0.05f, 0.01f, 500.0f, "%.2f");
        ui::panelRow("Fit");
        if (ImGui::Button("Fit from Mesh")) {
            FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();
            const Entity meshEntity = foliage->getPrototypeEntity(entity, prototype);
            if (const MeshComponent* mesh = meshEntity != NULL_ENTITY ? sceneProject->scene->findComponent<MeshComponent>(meshEntity) : nullptr) {
                if (!mesh->verticesAABB.isNull()) {
                    const Vector3 half = mesh->verticesAABB.getHalfSize();
                    // the trunk: a share of the crown's reach, the whole height
                    authored.collisionRadius = std::max(std::min(half.x, half.z) * 0.25f, 0.05f);
                    authored.collisionHeight = half.y * 2.0f;
                    changed = true;
                }
            }
        }
    }

    ui::panelRow("Nav Obstacle", "Baked navmeshes go around these trees.");
    changed |= ImGui::Checkbox("##nav_obstacle", &authored.navObstacle);

    if (changed) {
        CommandHandle::get(sceneProject->id)->addCommand(new PropertyCmd<TerrainTreePrototype>(
            project, sceneProject->id, entity, ComponentType::TerrainComponent, "treePrototypes[" + std::to_string(prototype) + "]", authored));
    }

    drawImpostor(sceneProject, entity, terrain, authored);
    ImGui::EndTable();
}

void editor::TerrainFoliagePanel::drawMassPlace(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    if (ImGui::Button("Mass Place Trees...")) {
        massOpen = true;
        ImGui::OpenPopup("Mass Place Trees");
    }
    if (!EditorModal::begin("Mass Place Trees", &massOpen, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::DragInt("Number of Trees", &massCount, 10.0f, 0, 2000000);
    ImGui::Checkbox("Keep Existing Trees", &massKeepExisting);
    ImGui::DragInt("Seed", &massSeed, 1.0f, 0, INT32_MAX);
    massWeights.resize(terrain.treePrototypes.size(), 1.0f);
    for (size_t i = 0; i < terrain.treePrototypes.size(); i++) {
        ImGui::DragFloat((prototypeName(terrain.treePrototypes[i]) + "##weight" + std::to_string(i)).c_str(), &massWeights[i], 0.01f, 0.0f, 100.0f, "%.2f");
    }
    ImGui::DragFloat2("Slope", massSlope, 0.5f, 0.0f, 90.0f, "%.0f deg");
    ImGui::DragFloat2("Height", massHeight, 1.0f, -100000.0f, 100000.0f, "%.0f");
    ImGui::Checkbox("Exclude Holes", &massExcludeHoles);

    const auto makeRequest = [&](bool dryRun) {
        FoliageOpRunner::Request request;
        request.sceneId = sceneProject->id;
        request.terrain = entity;
        request.dryRun = dryRun;
        request.undoName = "Mass Place Trees (" + sceneProject->scene->getEntityName(entity) + ")";
        terraincore::Op op;
        op.type = terraincore::OpType::Registered;
        op.registeredName = "scatter_by_rules";
        op.seed = static_cast<uint32_t>(massSeed);
        const auto number = [](double value) { terraincore::OpParam param; param.kind = terraincore::OpParam::Kind::Number; param.number = value; return param; };
        const auto text = [](const std::string& value) { terraincore::OpParam param; param.kind = terraincore::OpParam::Kind::String; param.text = value; return param; };
        terraincore::OpParam targets;
        targets.kind = terraincore::OpParam::Kind::List;
        for (size_t i = 0; i < terrain.treePrototypes.size(); i++) {
            terraincore::OpParam entry;
            entry.kind = terraincore::OpParam::Kind::Object;
            entry.fields.emplace_back("prototype", number(static_cast<double>(i)));
            entry.fields.emplace_back("weight", number(massWeights[i]));
            targets.items.push_back(std::move(entry));
        }
        terraincore::OpParam target;
        target.kind = terraincore::OpParam::Kind::Object;
        target.fields.emplace_back("trees", std::move(targets));
        terraincore::OpParam range;
        range.kind = terraincore::OpParam::Kind::List;
        range.items = {number(massSlope[0]), number(massSlope[1])};
        terraincore::OpParam rangeHeight;
        rangeHeight.kind = terraincore::OpParam::Kind::List;
        rangeHeight.items = {number(massHeight[0]), number(massHeight[1])};
        terraincore::OpParam exclude;
        exclude.kind = terraincore::OpParam::Kind::Object;
        terraincore::OpParam holes;
        holes.kind = terraincore::OpParam::Kind::Bool;
        holes.boolean = massExcludeHoles;
        exclude.fields.emplace_back("holes", std::move(holes));
        terraincore::OpParam rules;
        rules.kind = terraincore::OpParam::Kind::Object;
        rules.fields.emplace_back("slope", std::move(range));
        rules.fields.emplace_back("height", std::move(rangeHeight));
        rules.fields.emplace_back("exclude", std::move(exclude));
        op.params.kind = terraincore::OpParam::Kind::Object;
        op.params.fields.emplace_back("target", std::move(target));
        op.params.fields.emplace_back("count", number(massCount));
        op.params.fields.emplace_back("mode", text(massKeepExisting ? "add" : "replace"));
        op.params.fields.emplace_back("rules", std::move(rules));
        request.ops.push_back(std::move(op));
        return request;
    };

    const bool running = massRunner != nullptr;
    ImGui::BeginDisabled(running || terrain.treePrototypes.empty());
    if (EditorModal::button("Preview Count", "preview")) {
        std::string* status = &massStatus;
        massStatus = "Counting...";
        massRunner = FoliageOpRunner::start(project, makeRequest(true), [status](const FoliageOpRunner::Outcome& outcome) {
            int64_t added = 0;
            for (const terraincore::OpEntry& entry : outcome.result.ops) {
                for (const auto& [key, value] : entry.fields) {
                    if (key == "instances_added") added += static_cast<int64_t>(value.number);
                }
            }
            *status = outcome.error.empty() ? std::to_string(added) + " trees would be placed." : outcome.error;
        });
    }
    ImGui::SameLine();
    if (EditorModal::button("Place", "ok")) {
        std::string* status = &massStatus;
        massStatus = "Placing...";
        massRunner = FoliageOpRunner::start(project, makeRequest(false), [status](const FoliageOpRunner::Outcome& outcome) {
            *status = !outcome.error.empty() ? outcome.error : outcome.cancelled ? std::string("Cancelled.") : std::to_string(outcome.treesAfter) + " trees on the Terrain.";
        });
    }
    ImGui::EndDisabled();
    if (running) {
        ImGui::SameLine();
        if (EditorModal::button("Cancel##mass", "stop")) massRunner->cancel();
        ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-FLT_MIN, 0.0f));
    }
    if (!massStatus.empty()) {
        EditorModal::message(massStatus);
        ImGui::TextWrapped("%s", massStatus.c_str());
    }
    // the job goes on without the dialog: its end lands in the panel's update
    if (EditorModal::button("Close##mass", "close")) {
        massOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

editor::TerrainFoliagePanel::Estimate editor::TerrainFoliagePanel::estimateFor(int tier, const TerrainComponent& terrain, uint64_t detailVisibleHigh, uint64_t treesVisible, uint64_t treesStored, uint32_t draws) {
    const terraincore::FoliageTierLimits limits = terraincore::foliageTierLimits(tier == 0 ? terraincore::FoliageTier::High : terraincore::FoliageTier::Low);
    const float distanceScale = tier == 0 ? 1.0f : 0.5f;
    Estimate estimate;
    // what a tier leaves of what High shows here: density scales it, Foliage Distance by its square
    estimate.detailVisible = static_cast<uint64_t>(static_cast<double>(detailVisibleHigh) * limits.detailDensity * distanceScale * distanceScale);
    estimate.treesVisible = std::min<uint64_t>(treesVisible, limits.maxVisibleTrees);
    estimate.meshTrees = std::min<uint64_t>(treesVisible, std::min<uint64_t>(static_cast<uint64_t>(std::max(terrain.maxMeshTrees, 0)), limits.maxMeshTreesCap));
    estimate.draws = std::min(draws, limits.maxDraws);
    const uint64_t instanceBytes = (estimate.detailVisible + estimate.treesVisible) * sizeof(terraincore::FoliageInstance);
    estimate.cpuBytes = treesStored * sizeof(terraincore::TreeRecord) + instanceBytes;
    estimate.gpuBytes = instanceBytes + estimate.meshTrees * sizeof(terraincore::FoliageInstance);
    estimate.over = detailVisibleHigh * limits.detailDensity > limits.maxDetailInstances || treesVisible > limits.maxVisibleTrees || draws > limits.maxDraws;
    return estimate;
}

void editor::TerrainFoliagePanel::drawStats(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    if (!Theme::foldoutHeader("Stats")) return;
    FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();
    const FoliageStats& stats = foliage->getStats(entity);

    const double now = foliageSeconds();
    if (now >= nextStats) {
        nextStats = now + 0.5;
        shownTotal = stats.treesTotal + stats.detailResident;
        shownResident = stats.treesResident + stats.detailResident;
        shownVisible = stats.treesVisible + stats.detailVisible;
        shownCells = stats.cells;
        shownPending = stats.pendingCells;
        shown = estimateFor(estimateTier, terrain, stats.detailVisible, stats.treesVisible, stats.treesTotal, stats.draws);
    }

    responsive::Form form(8.0f, 6.0f);
    form.row("Estimate For", "Which device the numbers below are for");
    ImGui::Combo("##Estimate For", &estimateTier, FOLIAGE_TIER_NAMES, 3);
    ImGui::TextWrapped("Instances: %llu total, %llu resident, %llu visible", static_cast<unsigned long long>(shownTotal), static_cast<unsigned long long>(shownResident), static_cast<unsigned long long>(shownVisible));
    ImGui::TextWrapped("Cells: %u, pending %u", shownCells, shownPending);
    ImGui::PushStyleColor(ImGuiCol_Text, shown.over ? Theme::Colors::WarningText : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    ImGui::TextWrapped("%s: %llu details, %llu trees (%llu mesh), %u draws", FOLIAGE_TIER_NAMES[estimateTier],
                       static_cast<unsigned long long>(shown.detailVisible), static_cast<unsigned long long>(shown.treesVisible),
                       static_cast<unsigned long long>(shown.meshTrees), shown.draws);
    ImGui::PopStyleColor();
    ImGui::TextWrapped("Estimated memory: CPU %.1f MB, GPU %.1f MB", static_cast<double>(shown.cpuBytes) / (1024.0 * 1024.0), static_cast<double>(shown.gpuBytes) / (1024.0 * 1024.0));
}

void editor::TerrainFoliagePanel::drawTerrainSettings(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    if (!Theme::foldoutHeader("Terrain Settings: Foliage")) return;
    const auto setFloat = [&](const char* field, float value) {
        CommandHandle::get(sceneProject->id)->addCommand(new PropertyCmd<float>(project, sceneProject->id, entity, ComponentType::TerrainComponent, field, value));
    };
    if (!ui::beginPanelRows("##foliage_settings", "Max Mesh Trees")) return;
    float value = terrain.detailDistance;
    ui::panelRow("Detail Distance", "A Terrain-wide limit on every layer's Draw Distance; 0: none.");
    if (ImGui::DragFloat("##detail_distance", &value, 1.0f, 0.0f, 5000.0f, "%.0f")) setFloat("detailDistance", value);
    value = terrain.detailDensity;
    ui::panelRow("Detail Density");
    if (ImGui::SliderFloat("##detail_density", &value, 0.0f, 1.0f, "%.2f")) setFloat("detailDensity", value);
    value = terrain.treeDistance;
    ui::panelRow("Tree Distance");
    if (ImGui::DragFloat("##tree_distance", &value, 1.0f, 0.0f, 20000.0f, "%.0f")) setFloat("treeDistance", value);
    value = terrain.billboardStart;
    ui::panelRow("Billboard Start", "Where meshes hand over to impostors.");
    if (ImGui::DragFloat("##billboard_start", &value, 1.0f, 0.0f, 20000.0f, "%.0f")) setFloat("billboardStart", value);
    value = terrain.fadeLength;
    ui::panelRow("Fade Length", "Dither between mesh and impostor.");
    if (ImGui::DragFloat("##fade_length", &value, 0.1f, 0.0f, 200.0f, "%.1f")) setFloat("fadeLength", value);
    int meshTrees = terrain.maxMeshTrees;
    ui::panelRow("Max Mesh Trees", "Past this, by distance, a cell draws impostors only.");
    if (ImGui::DragInt("##max_mesh_trees", &meshTrees, 1.0f, 0, 100000)) {
        CommandHandle::get(sceneProject->id)->addCommand(new PropertyCmd<int>(project, sceneProject->id, entity, ComponentType::TerrainComponent, "maxMeshTrees", meshTrees));
    }
    Vector3 direction = terrain.windDirection;
    ui::panelRow("Wind Direction");
    if (ImGui::DragFloat3("##wind_direction", &direction.x, 0.01f, -1.0f, 1.0f, "%.2f")) {
        CommandHandle::get(sceneProject->id)->addCommand(new PropertyCmd<Vector3>(project, sceneProject->id, entity, ComponentType::TerrainComponent, "windDirection", direction));
    }
    value = terrain.windSpeed;
    ui::panelRow("Wind Speed");
    if (ImGui::DragFloat("##wind_speed", &value, 0.01f, 0.0f, 20.0f, "%.2f")) setFloat("windSpeed", value);
    value = terrain.windSize;
    ui::panelRow("Wind Size", "World units between waves.");
    if (ImGui::DragFloat("##wind_size", &value, 0.1f, 0.01f, 500.0f, "%.1f")) setFloat("windSize", value);
    value = terrain.windBending;
    ui::panelRow("Wind Bending");
    if (ImGui::SliderFloat("##wind_bending", &value, 0.0f, 2.0f, "%.2f")) setFloat("windBending", value);
    ImGui::EndTable();
}

void editor::TerrainFoliagePanel::drawWarnings(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    FoliageSystem* foliage = sceneProject->scene->getSystem<FoliageSystem>().get();
    const FoliageStats& stats = foliage->getStats(entity);
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::Colors::WarningText);

    for (int i = 0; i < static_cast<int>(terrain.treePrototypes.size()); i++) {
        const TerrainTreePrototype& authored = terrain.treePrototypes[i];
        // (a slot with no model draws nothing)
        if (!authored.meshPath.empty() && authored.impostorViews == 0 && terrain.treeDistance > terrain.billboardStart) {
            ImGui::TextWrapped("%s has no impostor, so far trees draw as meshes and cost more. Bake Impostor makes one.", prototypeName(authored).c_str());
        }
        const Entity meshEntity = foliage->getPrototypeEntity(entity, i);
        if (const MeshComponent* mesh = meshEntity != NULL_ENTITY ? sceneProject->scene->findComponent<MeshComponent>(meshEntity) : nullptr) {
            if (mesh->loaded && mesh->numSubmeshes == 0) {
                ImGui::TextWrapped("%s has no geometry on its root and cannot be instanced.", prototypeName(authored).c_str());
            }
        }
    }
    const terraincore::FoliageTierLimits low = terraincore::foliageTierLimits(terraincore::FoliageTier::Low);
    if (stats.treesTotal > low.maxVisibleTrees) {
        ImGui::TextWrapped("%llu trees: past the Mobile budget of %u visible.", static_cast<unsigned long long>(stats.treesTotal), low.maxVisibleTrees);
    }
    std::string refusal;
    if (foliage->isTreeStoreRefused(entity, &refusal)) {
        ImGui::TextWrapped("The tree file was refused (%s). It draws no trees and will not be overwritten.", refusal.c_str());
        ImGui::PopStyleColor();
        if (ImGui::Button("Overwrite on Next Save")) foliage->allowOverwriteRefusedStore(entity);
        return;
    }
    ImGui::PopStyleColor();
}

void editor::TerrainFoliagePanel::drawConvert(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain) {
    terraincore::FoliageOpHost host;
    FoliageOpRunner::fillHost(project, sceneProject->id, entity, host);
    for (const auto& [key, placed] : host.placedHosts) {
        if (placed.instances.empty()) continue;
        ImGui::PushID(key.c_str());
        // a host needs a prototype of its model to become trees
        std::string label = "Convert Placed Instances to Trees (" + placed.name + ")";
        bool hasPrototype = false;
        for (const terraincore::FoliageOpHost::Prototype& prototypeEntry : host.prototypes) hasPrototype = hasPrototype || prototypeEntry.id == placed.prototypeId;
        ImGui::BeginDisabled(!hasPrototype || terrain.treePrototypes.empty());
        if (textfit::button(label.c_str(), ImVec2(std::min(textfit::buttonWidth(label.c_str()), ImGui::GetContentRegionAvail().x), 0.0f))) {
            FoliageOpRunner::Request request;
            request.sceneId = sceneProject->id;
            request.terrain = entity;
            request.undoName = "Convert Placed Instances (" + sceneProject->scene->getEntityName(entity) + ")";
            terraincore::Op op;
            op.type = terraincore::OpType::Registered;
            op.registeredName = "convert_placed_to_trees";
            op.params.kind = terraincore::OpParam::Kind::Object;
            terraincore::OpParam hostParam;
            hostParam.kind = terraincore::OpParam::Kind::String;
            hostParam.text = key;
            op.params.fields.emplace_back("host", std::move(hostParam));
            request.ops.push_back(std::move(op));
            FoliageOpRunner::start(project, std::move(request), [](const FoliageOpRunner::Outcome& outcome) {
                if (!outcome.error.empty()) Out::error("Convert Placed Instances: %s", outcome.error.c_str());
            });
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
}

bool editor::TerrainFoliagePanel::drawTrees(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain, float& brushSize) {
    update();
    drawPrototypeGrid(sceneProject, entity, terrain);

    if (ui::beginPanelRows("##tree_rows", "Random Tree Rotation")) {
        ui::panelRow("Place As", "Tree: stored in the Terrain's tree data, with LODs, impostors and capsules. GameObject: a child of the Terrain, with its components.");
        int placeAs = placeAsTree ? 0 : 1;
        const char* const placeNames[] = {"Tree", "GameObject"};
        if (ImGui::Combo("##place_as", &placeAs, placeNames, 2)) placeAsTree = placeAs == 0;
        if (placeAsTree) {
            ui::panelRow("Brush Size");
            ImGui::DragFloat("##tree_brush_size", &brushSize, 0.1f, 0.1f, 500.0f, "%.1f");
            ui::panelRow("Tree Density", "Trees per square world unit under the brush.");
            ImGui::DragFloat("##tree_density", &treeDensity, 0.01f, 0.001f, 10.0f, "%.3f");
            ui::panelRow("Tree Height", "Scale of the mesh's height, with a random range.");
            ImGui::DragFloat("##tree_height", &treeHeight, 0.01f, 0.05f, 20.0f, "%.2f");
            ui::panelRow("Height Random");
            ImGui::SliderFloat("##tree_height_random", &treeHeightRandom, 0.0f, 1.0f, "%.2f");
            ui::panelRow("Lock Width to Height");
            ImGui::Checkbox("##tree_lock_width", &lockWidthToHeight);
            ImGui::BeginDisabled(lockWidthToHeight);
            ui::panelRow("Tree Width");
            ImGui::DragFloat("##tree_width", &treeWidth, 0.01f, 0.05f, 20.0f, "%.2f");
            ui::panelRow("Width Random");
            ImGui::SliderFloat("##tree_width_random", &treeWidthRandom, 0.0f, 1.0f, "%.2f");
            ImGui::EndDisabled();
            ui::panelRow("Random Tree Rotation");
            ImGui::Checkbox("##tree_rotation", &randomRotation);
            ui::panelRow("Color Variation");
            ImGui::SliderFloat("##tree_color", &colorVariation, 0.0f, 1.0f, "%.2f");
            ui::panelRow("Normal Alignment");
            ImGui::SliderFloat("##tree_align", &normalAlignment, 0.0f, 1.0f, "%.2f");
            ui::panelRow("Spacing", "Closest two trees of a stroke may get, world units.");
            ImGui::DragFloat("##tree_spacing", &spacing, 0.05f, 0.0f, 100.0f, "%.2f");
        }
        ImGui::EndTable();
    }

    if (!strokeStatus.empty()) ImGui::TextWrapped("%s", strokeStatus.c_str());
    if (placeAsTree) {
        drawPrototypeFoldout(sceneProject, entity, terrain);
        drawMassPlace(sceneProject, entity, terrain);
    }
    drawConvert(sceneProject, entity, terrain);

    showOverlay(sceneProject, "Show Tree Density", "tree_density", -1);
    drawTerrainSettings(sceneProject, entity, terrain);
    drawStats(sceneProject, entity, terrain);
    drawWarnings(sceneProject, entity, terrain);
    return placeAsTree;
}

void editor::TerrainFoliagePanel::drawDetails(SceneProject* sceneProject, Entity entity, TerrainComponent& terrain, int layerIndex) {
    if (layerIndex >= 0 && layerIndex < static_cast<int>(terrain.foliageLayers.size())) {
        TerrainFoliageLayer layer = terrain.foliageLayers[layerIndex];
        const std::string prefix = "foliageLayers[" + std::to_string(layerIndex) + "].";
        const auto set = [&](const char* field, float value) {
            CommandHandle::get(sceneProject->id)->addCommand(new PropertyCmd<float>(project, sceneProject->id, entity, ComponentType::TerrainComponent, prefix + field, value));
        };
        // linear tints through the editor's colour field: one undo step per Color window session
        const auto colorRow = [&](const char* id, const char* label, const char* field, Vector4 value) {
            ui::ColorFieldOptions options;
            options.alpha = false;
            options.label = label;
            const ui::EditPhase phase = ui::colorField(id, value, options);
            if (phase == ui::EditPhase::Begin) {
                ui::ColorPickerWindow::beginEdit(CommandHandle::get(sceneProject->id), label);
            } else if (phase == ui::EditPhase::Changing) {
                CommandHandle::get(sceneProject->id)->addCommand(new PropertyCmd<Vector4>(project, sceneProject->id, entity, ComponentType::TerrainComponent, prefix + field, value));
            }
        };
        if (ui::beginPanelRows("##detail_rows", "Density Falloff Start")) {
            ui::panelRow("Min/Max Height", "Random height over the width scale.");
            if (ImGui::DragFloatRange2("##detail_ratio", &layer.minHeightRatio, &layer.maxHeightRatio, 0.01f, 0.01f, 1.99f, "%.2f", "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
                set("minHeightRatio", layer.minHeightRatio);
                set("maxHeightRatio", layer.maxHeightRatio);
            }
            ui::panelRow("Healthy Color");
            colorRow("##detail_healthy", "Healthy Color", "healthyColor", layer.healthyColor);
            ui::panelRow("Dry Color");
            colorRow("##detail_dry", "Dry Color", "dryColor", layer.dryColor);
            ui::panelRow("Noise Spread", "Noise cells per world unit between Dry and Healthy; 0 picks per instance.");
            if (ImGui::DragFloat("##detail_noise", &layer.noiseSpread, 0.005f, 0.0f, 10.0f, "%.3f")) set("noiseSpread", layer.noiseSpread);
            ui::panelRow("Bend Factor", "How far the wind moves it; 0 draws the variant without wind.");
            if (ImGui::SliderFloat("##detail_bend", &layer.windBend, 0.0f, 1.0f, "%.2f")) set("windBend", layer.windBend);
            ui::panelRow("Density Falloff Start", "Share of the draw distance where it starts to thin.");
            if (ImGui::SliderFloat("##detail_falloff", &layer.densityFalloffStart, 0.0f, 1.0f, "%.2f")) set("densityFalloffStart", layer.densityFalloffStart);
            ui::panelRow("Far Density", "What it thins to at the draw distance.");
            if (ImGui::SliderFloat("##detail_far", &layer.farDensity, 0.0f, 1.0f, "%.2f")) set("farDensity", layer.farDensity);
            ImGui::EndTable();
        }
    }
    showOverlay(sceneProject, "Show Density", "density", layerIndex);
    drawTerrainSettings(sceneProject, entity, terrain);
    drawStats(sceneProject, entity, terrain);
    drawWarnings(sceneProject, entity, terrain);
}

bool editor::TerrainFoliagePanel::beginStroke(SceneProject* sceneProject, Entity entity, const Vector3& local, float brushSize, bool shift, bool ctrl) {
    strokeActive = true;
    strokeId = nextStrokeId++;
    strokeErase = shift || ctrl;
    strokeEraseSelectedOnly = shift && ctrl;
    random.seed(static_cast<uint32_t>(strokeId) * 2654435761u);
    pendingTrees = 0.0f;
    strokeChanged = 0;
    strokeGround = false;
    strokeOverAbsent = false;
    strokeStatus.clear();
    worldStroke.reset();
    strokeName = std::string(strokeErase ? "Erase Trees (" : "Paint Trees (") + sceneProject->scene->getEntityName(entity) + ")";
    if (sceneProject->scene->findComponent<TerrainWorldComponent>(entity)) {
        worldStroke = std::make_unique<TerrainWorldTreeEdit>(project, sceneProject->id, entity);
        if (!worldStroke->runtime()) {
            strokeStatus = worldStroke->error();
            worldStroke.reset();
            strokeActive = false;
            return false;
        }
    }
    return stamp(sceneProject, entity, local, brushSize);
}

void editor::TerrainFoliagePanel::commitStamp(SceneProject* sceneProject, Entity entity, terraincore::TreeDelta&& delta) {
    if (delta.removed.empty() && delta.added.empty()) return;
    strokeChanged += static_cast<int>(delta.removed.size() + delta.added.size());
    CommandHandle::get(sceneProject->id)->addCommand(new TreeEditCmd(project, sceneProject->id, entity, strokeName, std::move(delta), strokeId));
}

terraincore::TreeRecord editor::TerrainFoliagePanel::strokeTree(const TerrainTreePrototype& authored) {
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    terraincore::TreeRecord record{};
    const float tall = treeHeight * (1.0f + (unit(random) * 2.0f - 1.0f) * treeHeightRandom);
    const float wide = lockWidthToHeight ? tall : treeWidth * (1.0f + (unit(random) * 2.0f - 1.0f) * treeWidthRandom);
    record.scale = std::max(wide, 0.01f);
    record.heightRatio = static_cast<uint8_t>(std::clamp(tall / record.scale * 128.0f + 0.5f, 1.0f, 255.0f));
    float rotation[4];
    const float up[3] = {0.0f, 1.0f, 0.0f};
    terraincore::foliageOrientation(randomRotation ? unit(random) : 0.0f, 0.0f, up, rotation);
    terraincore::foliageQuantizeRotation(rotation, record.rotation);
    record.prototypeId = static_cast<uint16_t>(authored.id);
    record.flags = terraincore::TREE_SNAP_TO_TERRAIN | terraincore::treeAlignFlags(normalAlignment);
    const float tint = 1.0f - unit(random) * colorVariation;
    const uint8_t shade = static_cast<uint8_t>(std::clamp(tint * 255.0f + 0.5f, 0.0f, 255.0f));
    record.color[0] = record.color[1] = record.color[2] = shade;
    record.color[3] = 255;
    return record;
}

bool editor::TerrainFoliagePanel::stamp(SceneProject* sceneProject, Entity entity, const Vector3& local, float brushSize) {
    if (!strokeActive) return false;
    Scene* scene = sceneProject->scene;
    TerrainComponent& terrain = scene->getComponent<TerrainComponent>(entity);
    if (worldStroke) return stampWorld(terrain, local, brushSize);
    FoliageSystem* foliage = scene->getSystem<FoliageSystem>().get();
    std::shared_ptr<terraincore::TreeStore> store = foliage->getOrCreateTreeStore(entity);
    if (!store) return false;
    const float size = terrain.terrainSize;
    terraincore::TreeDelta delta;

    if (strokeErase) {
        const uint32_t onlyId = (strokeEraseSelectedOnly && isReady(terrain)) ? terrain.treePrototypes[prototype].id : UINT32_MAX;
        const float radiusSquared = brushSize * brushSize;
        std::vector<uint32_t> removed;
        for (const terraincore::TreeRecord& record : store->records()) {
            if (onlyId != UINT32_MAX && record.prototypeId != onlyId) continue;
            const float dx = foliageTreeLocalX(record, size) - local.x;
            const float dz = foliageTreeLocalZ(record, size) - local.z;
            if (dx * dx + dz * dz <= radiusSquared) removed.push_back(record.id);
        }
        if (removed.empty()) return false;
        store->apply(removed, {}, {}, &delta);
        commitStamp(sceneProject, entity, std::move(delta));
        return true;
    }

    if (!isReady(terrain)) return false;
    const TerrainTreePrototype& authored = terrain.treePrototypes[prototype];
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const float area = 3.14159265f * brushSize * brushSize;
    pendingTrees += std::max(treeDensity * area * 0.05f, 0.05f);
    const int count = static_cast<int>(pendingTrees);
    pendingTrees -= static_cast<float>(count);
    if (count == 0) return false;

    const float half = size * 0.5f;
    const float spacingSquared = spacing * spacing;
    std::vector<terraincore::TreeRecord> added;
    for (int i = 0; i < count; i++) {
        const float angle = unit(random) * 6.28318530718f;
        const float radius = std::sqrt(unit(random)) * brushSize;
        const float x = local.x + std::cos(angle) * radius;
        const float z = local.z + std::sin(angle) * radius;
        if (x < -half || x > half || z < -half || z > half) continue;
        bool close = false;
        if (spacing > 0.0f) {
            for (const terraincore::TreeRecord& other : store->records()) {
                const float dx = foliageTreeLocalX(other, size) - x;
                const float dz = foliageTreeLocalZ(other, size) - z;
                if (dx * dx + dz * dz < spacingSquared) {
                    close = true;
                    break;
                }
            }
            for (const terraincore::TreeRecord& other : added) {
                const float dx = foliageTreeLocalX(other, size) - x;
                const float dz = foliageTreeLocalZ(other, size) - z;
                if (dx * dx + dz * dz < spacingSquared) close = true;
            }
        }
        if (close) continue;
        const terraincore::SurfaceSample sample = querySurface(terrain, x, z);
        // R7: over a hole there is nothing to stand on
        if (sample.hole) continue;
        terraincore::TreeRecord record = strokeTree(authored);
        terraincore::foliageSetTreeSurface(record, size, terrain.maxHeight, x, z, sample.height);
        added.push_back(record);
    }
    if (added.empty()) return false;
    store->apply({}, added, {}, &delta);
    commitStamp(sceneProject, entity, std::move(delta));
    return true;
}

// T4 R27: the same brush over a World's tiles, each tree in the tile under it, in that tile's frame
bool editor::TerrainFoliagePanel::stampWorld(TerrainComponent& terrain, const Vector3& local, float brushSize) {
    TerrainWorldTreeEdit& edit = *worldStroke;
    const float size = edit.tileSize();
    const std::vector<terraincore::TileCoord> reached = edit.tilesIn(local.x - brushSize, local.z - brushSize, local.x + brushSize, local.z + brushSize);
    if (reached.empty()) {
        strokeOverAbsent = true;
        return false;
    }
    strokeGround = true;

    if (strokeErase) {
        const uint32_t onlyId = (strokeEraseSelectedOnly && isReady(terrain)) ? terrain.treePrototypes[prototype].id : UINT32_MAX;
        const float radiusSquared = brushSize * brushSize;
        bool any = false;
        for (const terraincore::TileCoord& tile : reached) {
            const terraincore::TreeStore* store = edit.trees(tile);
            if (!store) continue;
            const Vector2 centre = edit.centre(tile);
            std::vector<uint32_t> removed;
            for (const terraincore::TreeRecord& record : store->records()) {
                if (onlyId != UINT32_MAX && record.prototypeId != onlyId) continue;
                const float dx = foliageTreeLocalX(record, size) + centre.x - local.x;
                const float dz = foliageTreeLocalZ(record, size) + centre.y - local.z;
                if (dx * dx + dz * dz <= radiusSquared) removed.push_back(record.id);
            }
            if (!removed.empty() && edit.apply(tile, removed, {})) {
                strokeChanged += static_cast<int>(removed.size());
                any = true;
            }
        }
        return any;
    }

    if (!isReady(terrain)) return false;
    const TerrainTreePrototype& authored = terrain.treePrototypes[prototype];
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const float area = 3.14159265f * brushSize * brushSize;
    pendingTrees += std::max(treeDensity * area * 0.05f, 0.05f);
    const int count = static_cast<int>(pendingTrees);
    pendingTrees -= static_cast<float>(count);
    if (count == 0) return false;

    const float spacingSquared = spacing * spacing;
    std::map<uint32_t, std::vector<terraincore::TreeRecord>> added;
    std::vector<Vector2> placed;    // this stamp's, entity-local
    for (int i = 0; i < count; i++) {
        const float angle = unit(random) * 6.28318530718f;
        const float radius = std::sqrt(unit(random)) * brushSize;
        const float x = local.x + std::cos(angle) * radius;
        const float z = local.z + std::sin(angle) * radius;
        const terraincore::TileCoord tile = edit.tileAt(x, z);
        // trees need ground: over an absent tile the stamp places nothing
        if (!edit.present(tile)) {
            strokeOverAbsent = true;
            continue;
        }
        if (!edit.trees(tile)) continue;
        bool close = false;
        if (spacing > 0.0f) {
            // the trees of every tile within spacing: a border lets no two trees closer
            for (const terraincore::TileCoord& nearby : edit.tilesIn(x - spacing, z - spacing, x + spacing, z + spacing)) {
                const terraincore::TreeStore* store = edit.trees(nearby);
                if (!store) continue;
                const Vector2 centre = edit.centre(nearby);
                for (const terraincore::TreeRecord& other : store->records()) {
                    const float dx = foliageTreeLocalX(other, size) + centre.x - x;
                    const float dz = foliageTreeLocalZ(other, size) + centre.y - z;
                    if (dx * dx + dz * dz < spacingSquared) {
                        close = true;
                        break;
                    }
                }
                if (close) break;
            }
            for (const Vector2& other : placed) {
                if ((other.x - x) * (other.x - x) + (other.y - z) * (other.y - z) < spacingSquared) close = true;
            }
        }
        if (close) continue;
        const terraincore::SurfaceSample sample = querySurface(terrain, x, z);
        if (sample.hole || !sample.present) continue;
        terraincore::TreeRecord record = strokeTree(authored);
        const Vector2 centre = edit.centre(tile);
        terraincore::foliageSetTreeSurface(record, size, edit.maxHeight(), x - centre.x, z - centre.y, sample.height);
        added[tile.key()].push_back(record);
        placed.push_back(Vector2(x, z));
    }
    bool any = false;
    for (const auto& [key, records] : added) {
        if (edit.apply(terraincore::TileCoord::fromKey(key), {}, records)) {
            strokeChanged += static_cast<int>(records.size());
            any = true;
        }
    }
    return any;
}

void editor::TerrainFoliagePanel::endStroke() {
    strokeActive = false;
    if (!worldStroke) return;
    std::unique_ptr<TerrainWorldTreeEdit> edit = std::move(worldStroke);
    if (!strokeGround && strokeOverAbsent) strokeStatus = "Trees need ground: the stroke was over no tile of the Terrain World.";
    std::string error;
    if (!edit->commit(strokeName, &error)) strokeStatus = error;
}

void editor::TerrainFoliagePanel::cancelStroke() {
    strokeActive = false;
    if (worldStroke) worldStroke->revert();
    worldStroke.reset();
}

bool editor::TerrainFoliagePanel::scriptedStroke(SceneProject* sceneProject, Entity entity, const std::vector<Vector3>& localPoints, float brushSize, bool erase,
                                                 int prototypeIndex, float strokeSpacing, int& changed, std::string& error) {
    changed = 0;
    const TerrainComponent& terrain = sceneProject->scene->getComponent<TerrainComponent>(entity);
    const bool known = prototypeIndex >= 0 && prototypeIndex < static_cast<int>(terrain.treePrototypes.size());
    if (!erase && !known) {
        error = "the Terrain has no such tree prototype to paint: add one with set_properties treePrototypes.";
        return false;
    }
    if (localPoints.empty()) {
        error = "A stroke needs at least one point.";
        return false;
    }
    const int savedPrototype = prototype;
    const float savedSpacing = spacing;
    if (known) prototype = prototypeIndex;
    spacing = std::max(strokeSpacing, 0.0f);
    beginStroke(sceneProject, entity, localPoints[0], brushSize, false, erase);
    for (size_t i = 1; i < localPoints.size(); i++) stamp(sceneProject, entity, localPoints[i], brushSize);
    endStroke();
    prototype = savedPrototype;
    spacing = savedSpacing;
    changed = strokeChanged;
    if (!strokeStatus.empty() && changed == 0) {
        error = strokeStatus;
        return false;
    }
    return true;
}

bool editor::TerrainFoliagePanel::pickPrototype(SceneProject* sceneProject, Entity entity, const Vector3& local, float radius) {
    Scene* scene = sceneProject->scene;
    TerrainComponent& terrain = scene->getComponent<TerrainComponent>(entity);
    FoliageSystem* foliage = scene->getSystem<FoliageSystem>().get();
    float best = radius * radius;
    int found = -1;
    const auto consider = [&](const terraincore::TreeStore& store, float size, float centreX, float centreZ) {
        for (const terraincore::TreeRecord& record : store.records()) {
            const float dx = foliageTreeLocalX(record, size) + centreX - local.x;
            const float dz = foliageTreeLocalZ(record, size) + centreZ - local.z;
            const float squared = dx * dx + dz * dz;
            if (squared > best) continue;
            for (int i = 0; i < static_cast<int>(terrain.treePrototypes.size()); i++) {
                if (terrain.treePrototypes[i].id == record.prototypeId) {
                    best = squared;
                    found = i;
                    break;
                }
            }
        }
    };
    if (scene->findComponent<TerrainWorldComponent>(entity)) {
        // T4 R27: the tiles round the point, each in its own frame
        TerrainWorldTreeEdit edit(project, sceneProject->id, entity);
        for (const terraincore::TileCoord& tile : edit.tilesIn(local.x - radius, local.z - radius, local.x + radius, local.z + radius)) {
            if (const terraincore::TreeStore* store = edit.trees(tile)) consider(*store, edit.tileSize(), edit.centre(tile).x, edit.centre(tile).y);
        }
    } else if (std::shared_ptr<terraincore::TreeStore> store = foliage->getTreeStore(entity)) {
        consider(*store, terrain.terrainSize, 0.0f, 0.0f);
    }
    if (found < 0) return false;
    prototype = found;
    return true;
}

void editor::TerrainFoliagePanel::appendCapsuleLines(const Vector3& base, float radius, float height, std::vector<Vector3>& lines) {
    constexpr int SEGMENTS = 24;
    constexpr float TWO_PI = 6.28318530718f;
    const float bottom = radius;
    const float top = std::max(height - radius, radius);
    for (int i = 0; i < SEGMENTS; i++) {
        const float from = TWO_PI * static_cast<float>(i) / SEGMENTS;
        const float to = TWO_PI * static_cast<float>(i + 1) / SEGMENTS;
        const Vector3 a(std::cos(from) * radius, 0.0f, std::sin(from) * radius);
        const Vector3 b(std::cos(to) * radius, 0.0f, std::sin(to) * radius);
        for (const float ring : {bottom, top}) {
            lines.push_back(base + a + Vector3(0.0f, ring, 0.0f));
            lines.push_back(base + b + Vector3(0.0f, ring, 0.0f));
        }
        // the caps as two arcs each, and the four sides
        if (i < SEGMENTS / 2) {
            const float s0 = std::sin(from) * radius, c0 = std::cos(from) * radius;
            const float s1 = std::sin(to) * radius, c1 = std::cos(to) * radius;
            lines.push_back(base + Vector3(c0, top + s0, 0.0f));
            lines.push_back(base + Vector3(c1, top + s1, 0.0f));
            lines.push_back(base + Vector3(0.0f, top + s0, c0));
            lines.push_back(base + Vector3(0.0f, top + s1, c1));
            lines.push_back(base + Vector3(c0, bottom - s0, 0.0f));
            lines.push_back(base + Vector3(c1, bottom - s1, 0.0f));
            lines.push_back(base + Vector3(0.0f, bottom - s0, c0));
            lines.push_back(base + Vector3(0.0f, bottom - s1, c1));
        }
        if (i % (SEGMENTS / 4) == 0) {
            lines.push_back(base + a + Vector3(0.0f, bottom, 0.0f));
            lines.push_back(base + a + Vector3(0.0f, top, 0.0f));
        }
    }
}

void editor::TerrainFoliagePanel::update() {
    if (massRunner && massRunner->isFinished()) massRunner.reset();
}
