// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainSliceCook.h"

#include "Project.h"
#include "component/TerrainComponent.h"
#include "component/VoxelVolumeComponent.h"
#include "asset/AssetIndex.h"
#include "export/AssetStripping.h"
#include "players/ModuleUsage.h"
#include "registry/EntityRegistry.h"
#include "subsystem/VoxelSystem.h"
#include "texture/CookedTextures.h"
#include "texture/TextureData.h"
#include "util/AssetDatabase.h"
#include "util/BuildGlob.h"
#include "util/EditorScripts.h"
#include "util/FileUtils.h"
#include "util/PngWriter.h"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <filesystem>
#include <span>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // The fixed settings of a slice (R16): one format per family, so an array's slices can concatenate,
    // and at most the tier table's largest for that family
    void sliceSettings(TextureImportSettings& settings, terraincore::DetailSliceKind kind) {
        settings.type = kind == terraincore::DetailSliceKind::NORMAL ? TextureImportType::Normal : TextureImportType::Default;
        // data to the array: the shader decodes a colour itself (terrain_fs.glsl), and one sampler reads them all
        settings.srgb = false;
        settings.mipmaps = true;
        settings.shipSource = false;
        settings.maxSize = MAX_TERRAIN_DETAIL_SIZE;
        const auto family = [&](TextureFamily which, const char* format, int maxSize) {
            TexturePlatformSettings& platform = settings.platforms[static_cast<size_t>(which)];
            platform.override = true;
            platform.format = format;
            platform.maxSize = maxSize;
        };
        family(TextureFamily::Desktop, "BC7", 2048);
        family(TextureFamily::Mobile, "ASTC_6x6", 1024);
        family(TextureFamily::AndroidEtc2, "ETC2_RGBA8", 1024);
        family(TextureFamily::Web, "UASTC", 2048);
    }

    const Texture* mapsOf(const TerrainSurfaceLayer& layer, size_t index) {
        const Texture* maps[] = {&layer.colorTexture, &layer.normalTexture, &layer.roughnessTexture, &layer.metallicTexture, &layer.occlusionTexture, &layer.heightTexture};
        return index < std::size(maps) ? maps[index] : nullptr;
    }

    // The maps of every layer that the array reads, as the texture report names them
    std::set<std::string> sourcesOf(const TerrainLayerArray& array) {
        std::set<std::string> sources;
        for (const TerrainSurfaceLayer& layer : array.layers) {
            for (size_t m = 0; const Texture* texture = mapsOf(layer, m); m++) {
                if (!texture->empty()) sources.insert(CookedTextures::normalize(texture->getPath(0)));
            }
        }
        return sources;
    }

    std::vector<TerrainSurfaceLayer> pathsOnly(std::span<const TerrainSurfaceLayer> layers) {
        std::vector<TerrainSurfaceLayer> out(layers.size());
        const auto copy = [](const Texture& from, Texture& to) {
            if (from.getPath(0).empty()) return;
            to.setPath(from.getPath(0));
            to.setSvgScale(from.getSvgScale());
        };
        for (size_t i = 0; i < layers.size(); i++) {
            out[i].pbr = layers[i].pbr;
            copy(layers[i].colorTexture, out[i].colorTexture);
            copy(layers[i].normalTexture, out[i].normalTexture);
            copy(layers[i].roughnessTexture, out[i].roughnessTexture);
            copy(layers[i].metallicTexture, out[i].metallicTexture);
            copy(layers[i].occlusionTexture, out[i].occlusionTexture);
            copy(layers[i].heightTexture, out[i].heightTexture);
        }
        return out;
    }

    // why an array cannot be cooked, from its plan alone; empty when it can
    std::string planProblem(const TerrainLayerArray& array) {
        if (std::none_of(array.plan.sliceKeys.begin(), array.plan.sliceKeys.end(), [](const std::string& key) { return key.empty(); })) return {};
        if (array.volume) return "a material slot has no color map";
        for (const TerrainSurfaceLayer& layer : array.layers) {
            if (layer.colorTexture.empty()) return "a layer has no color map";
        }
        return "it has " + std::to_string(array.layers.size()) + " layers, not a multiple of 3";
    }

    struct ArraySize {
        int width = 0;
        int height = 0;
        std::string problem;
    };

}

void editor::TerrainLayerArrays::collect(const ModuleContent& content, bool ships) {
    if (!content.registry) {
        complete = false;
        return;
    }
    for (Entity entity : content.entities) {
        if (!content.registry->isEntityCreated(entity)) continue;
        const auto add = [&](std::vector<TerrainSurfaceLayer> layers, terraincore::DetailPlan plan, bool volume) {
            if (plan.anySource) arrays.push_back({content.label, content.registry->getEntityName(entity), volume, ships, std::move(layers), std::move(plan)});
        };
        // T6 R50: a Voxel Volume's array, slot by slot as it draws, keyed as a terrain's, so a linked slot shares its slices
        if (const VoxelVolumeComponent* volume = content.registry->findComponent<VoxelVolumeComponent>(entity)) {
            std::vector<TerrainSurfaceLayer> layers = pathsOnly(voxelSlotLayers(content.registry, *volume));
            terraincore::DetailPlanOptions options;
            options.wholeBlendMaps = false;
            terraincore::DetailPlan plan = terraincore::planDetailArray(layers, options);
            add(std::move(layers), std::move(plan), true);
        }
        if (const TerrainComponent* terrain = content.registry->findComponent<TerrainComponent>(entity)) {
            const size_t count = std::min(terrain->surfaceLayers.size(), static_cast<size_t>(MAX_TERRAIN_LAYERS));
            add(pathsOnly({terrain->surfaceLayers.data(), count}), terraincore::planDetailArray(*terrain), false);
        }
    }
}

std::set<std::string> editor::terrainSourcesOfScripts(const Project& project, const TerrainLayerArrays& arrays) {
    std::set<std::string> sources;
    for (const TerrainLayerArray& array : arrays.arrays) sources.merge(sourcesOf(array));
    if (sources.empty()) return sources;
    const std::set<std::string> named = filesNamedByLiterals(project);
    std::vector<AssetIndex::RuntimePath> built;
    project.getAssetDatabase().forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        if (info.type != AssetType::Script && info.type != AssetType::UIDocument) return;
        if (EditorScripts::isEditorOnlyScript(project.getProjectPath() / FileUtils::pathFromUtf8(info.path), project.getProjectPath())) return;
        for (const AssetIndex::RuntimePath& path : project.getAssetIndex().runtimePathsOf(info.guid)) {
            // a broad one may name anything: it says nothing of a terrain's maps
            if (!path.broad) built.push_back(path);
        }
    });
    const std::string assetsDir = project.getAssetRoots().assetsDir;
    std::erase_if(sources, [&](const std::string& source) {
        const std::string path = assetsDir.empty() ? source : assetsDir + "/" + source;
        return !named.count(path) && !buildglob::firstMatch(project.settings().getAssetStripping().alwaysInclude, path) &&
               std::none_of(built.begin(), built.end(), [&](const AssetIndex::RuntimePath& pattern) { return pattern.matches(path); });
    });
    return sources;
}

bool editor::gatherTerrainSliceInputs(Project& project, const TerrainLayerArrays& arrays, const std::set<std::string>& scriptSources,
                                      std::map<std::string, TextureCookInputs>& inputs, TerrainSliceCook& cook, std::string& error) {
    cook = TerrainSliceCook();
    if (!project.settings().isCompressTerrainLayers() || arrays.arrays.empty()) return true;

    const fs::path dir = project.getProjectInternalPath() / "cache" / "terrain-slices";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        error = "cannot create " + dir.generic_string() + ": " + ec.message();
        return false;
    }

    // the size of each array by itself: a file is read once, whatever arrays name it
    std::map<std::string, std::pair<int, int>> fileSizes;
    std::vector<ArraySize> sizes(arrays.arrays.size());
    for (size_t a = 0; a < arrays.arrays.size(); a++) {
        const TerrainLayerArray& array = arrays.arrays[a];
        ArraySize& size = sizes[a];
        size.problem = planProblem(array);
        if (!size.problem.empty()) continue;
        for (const TerrainSurfaceLayer& layer : array.layers) {
            for (size_t m = 0; const Texture* texture = mapsOf(layer, m); m++) {
                // without PBR a layer draws its color alone
                const std::string key = layer.pbr || m == 0 ? terraincore::detailSourceKey(*texture) : std::string();
                if (key.empty()) continue;
                auto [file, unread] = fileSizes.try_emplace(key, 0, 0);
                if (unread) {
                    TextureData data;
                    if (data.loadTextureFromFile(key.c_str())) {
                        data.setDataOwned(true);
                        file->second = {data.getWidth(), data.getHeight()};
                    }
                }
                if (file->second.first <= 0 || file->second.second <= 0) size.problem = key + " cannot be read";
                size.width = std::max(size.width, std::min(file->second.first, MAX_TERRAIN_DETAIL_SIZE));
                size.height = std::max(size.height, std::min(file->second.second, MAX_TERRAIN_DETAIL_SIZE));
            }
        }
    }
    // then the largest of the arrays it shares a slice with, until none grows
    std::map<std::string, std::pair<int, int>> sliceSizes;
    for (bool grew = true; grew;) {
        grew = false;
        for (size_t a = 0; a < sizes.size(); a++) {
            if (!sizes[a].problem.empty()) continue;
            for (const std::string& key : arrays.arrays[a].plan.sliceKeys) {
                std::pair<int, int>& shared = sliceSizes[key];
                const std::pair<int, int> largest(std::max(shared.first, sizes[a].width), std::max(shared.second, sizes[a].height));
                if (largest != shared || sizes[a].width != largest.first || sizes[a].height != largest.second) grew = true;
                shared = largest;
                sizes[a].width = largest.first;
                sizes[a].height = largest.second;
            }
        }
    }

    // a source an array that is not cooked reads, which must ship
    std::set<std::string> rawSources;
    std::map<std::string, std::set<std::string>> slicesOf;
    for (size_t a = 0; a < arrays.arrays.size(); a++) {
        const TerrainLayerArray& array = arrays.arrays[a];
        const std::set<std::string> sources = sourcesOf(array);
        if (!sizes[a].problem.empty()) {
            rawSources.insert(sources.begin(), sources.end());
            if (array.ships) cook.uncooked.push_back(array.object + " in " + array.content + ": " + sizes[a].problem);
            continue;
        }
        if (!array.ships) continue;
        std::unique_ptr<terraincore::DetailSliceBuilder> builder;
        std::set<std::string> keys;
        for (size_t s = 0; s < array.plan.sliceKeys.size(); s++) {
            const std::string key = terraincore::cookedSliceIndexKey(array.plan.sliceKeys[s]);
            keys.insert(key);
            if (inputs.count(key)) continue;
            if (!builder) {
                builder = std::make_unique<terraincore::DetailSliceBuilder>(array.layers, array.plan);
                builder->setSize(sizes[a].width, sizes[a].height);
            }
            std::vector<uint8_t> rgba;
            builder->buildTop(static_cast<int>(s), rgba);
            TextureCookInputs in;
            in.assetPath = key;
            in.absolute = dir / fs::path(key).filename();
            in.projectRelative = project.normalizeToProjectRelative(in.absolute).generic_string();
            if (!writePng(in.absolute, builder->width(), builder->height(), 4, rgba.data(), builder->width() * 4, io::Durability::Cache)) {
                error = "cannot write " + in.absolute.generic_string();
                return false;
            }
            sliceSettings(in.settings, terraincore::detailSliceKind(array.plan, static_cast<int>(s)));
            in.hasSettings = true;
            in.inference.linear = true;
            inputs.emplace(key, std::move(in));
        }
        for (const std::string& source : sources) slicesOf[source].insert(keys.begin(), keys.end());
    }

    // R16: a source goes when every reference to it reads it as a terrain layer; with a scene or a prefab
    // unread a reference may be anywhere, so nothing goes
    if (!arrays.complete) return true;
    for (auto& [source, slices] : slicesOf) {
        const auto it = inputs.find(source);
        if (it == inputs.end() || rawSources.count(source) || scriptSources.count(source)) continue;
        const std::vector<TextureReferenceUse>& uses = it->second.inference.uses;
        if (uses.empty() || std::any_of(uses.begin(), uses.end(), [](const TextureReferenceUse& use) { return use.where.find("TerrainComponent.surfaceLayers") != 0; })) continue;
        cook.replacements.emplace(source, std::move(slices));
    }
    return true;
}

std::set<std::string> editor::replacedTerrainSources(const TerrainSliceCook& cook, const std::set<std::string>& cooked) {
    std::set<std::string> replaced;
    for (const auto& [source, slices] : cook.replacements) {
        if (!slices.empty() && std::includes(cooked.begin(), cooked.end(), slices.begin(), slices.end())) replaced.insert(source);
    }
    return replaced;
}
