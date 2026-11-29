// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S104's baked lighting in the renderer (docs/specs/S104-baked-dynamic-lighting.md R31-R36, R49,
// R53-R58, R69): the scene's array texture, each light's per-light vector, a baked receiver's
// members of its lights' block, and the Scene view's baked Draw Modes. Hooked from RenderSystem.cpp
// and RenderSystemLighting.cpp; a scene that never had baked data (Scene::findBakedLightingRuntime null)
// does none of it.

#include "RenderSystem.h"

#include "Log.h"
#include "Scene.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "lighting/BakedLightingRuntime.h"
#include "pool/ShaderPool.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

using namespace jasperengine;

Vector4 RenderSystem::packBakedLight(const BakedLightingRuntime* baked, Entity entity, const LightComponent& light){
    BakedLightingRuntime::LightSampling sampling;
    if (!baked || !baked->getLightSampling(entity, sampling))
        return Vector4(0.0f, 0.0f, 0.0f, 0.0f);
    // (includes/baked_lighting.glsl): the ids, an integer of 24 bits, exact in a float. A depth tile
    // past the 11 bits it has draws as one without a tile
    const int mask = (sampling.maskChannel + 1) & 31;
    const int bounce = (sampling.bounceChannel >= 0) ? ((sampling.bounceChannel + 1) & 15) : 0;
    const int pattern = (int)light.pattern & 15;
    const int tile = (sampling.depthTile >= 0 && sampling.depthTile + 1 < 2048) ? sampling.depthTile + 1 : 0;
    const float ids = (float)(mask | (bounce << 5) | (pattern << 9) | (tile << 13));
    float bounceScale = 0.0f;
    float tint = 0.0f;
    if (bounce != 0){
        const Vector3 color(std::max(light.bounceTint.x, 0.0f), std::max(light.bounceTint.y, 0.0f), std::max(light.bounceTint.z, 0.0f));
        const float largest = std::max(color.x, std::max(color.y, color.z));
        if (largest > 0.0f){
            bounceScale = std::max(light.indirectMultiplier, 0.0f) * sampling.bounceScale * largest;
            const int r = (int)std::lround(color.x / largest * 255.0f);
            const int g = (int)std::lround(color.y / largest * 255.0f);
            const int b = (int)std::lround(color.z / largest * 255.0f);
            tint = (float)(r | (g << 8) | (b << 16));
        }
    }
    return Vector4(ids, std::clamp(light.shadowStrength, 0.0f, 1.0f), bounceScale, tint);
}

void RenderSystem::updateBakedLighting(bool& restructured){
    BakedLightingRuntime* baked = scene->findBakedLightingRuntime();
    bakedLightRows = false;
    if (!baked)
        return;

    // a new bake (or none now): its texture, and the variants of the receivers it names
    if (baked->getDataRevision() != bakedLightingDataRevision && Engine::isViewLoaded()){
        bakedLightingDataRevision = baked->getDataRevision();
        bakedLightingTexture.destroyTexture();
        const BakedLightingData* data = baked->getData();
        const int layers = data ? data->layerCount() : 0;
        const size_t layerBytes = data ? (size_t)data->pageSize * (size_t)data->pageSize * 4 : 0;
        if (layers > 0 && layerBytes > 0 && data->layers.size() == layerBytes * (size_t)layers){
            std::vector<void*> pointers((size_t)layers);
            std::vector<size_t> sizes((size_t)layers, layerBytes);
            for (int l = 0; l < layers; l++)
                pointers[(size_t)l] = (void*)(data->layers.data() + layerBytes * (size_t)l);
            // R31: RGBA8, bilinear, clamped, without mips
            if (!bakedLightingTexture.createTexture("baked lighting", data->pageSize, data->pageSize, ColorFormat::RGBA, TextureType::TEXTURE_ARRAY,
                                                    layers, pointers.data(), sizes.data(), TextureFilter::LINEAR, TextureFilter::LINEAR,
                                                    TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE)){
                Log::error("Baked lighting: the %d layers of %d x %d texels could not be made into a texture", layers, data->pageSize, data->pageSize);
                bakedLightingTexture.destroyTexture();
            }
        }else if (layers > 0){
            Log::error("Baked lighting: the data holds %zu bytes of layers where %d layers of %d x %d texels need %zu",
                       data->layers.size(), layers, data->pageSize, data->pageSize, layerBytes * (size_t)layers);
        }
        {
            std::lock_guard<std::mutex> lock(bakedLightingFallbacksMutex);
            bakedLightingFallbacks.clear();
        }
        needReloadMeshVariants();
        restructured = true;
    }
    if (!baked->hasData())
        return;

    // R35: the guards of what changed, then each light's vector (a script's Realtime is read live)
    auto lights = scene->getComponentArray<LightComponent>();
    if (restructured)
        baked->structureChanged();
    for (int index : changedLights)
        baked->lightChanged(sceneLightEntities[(size_t)index]);
    baked->update();
    for (size_t i = 0; i < sceneLights.size(); i++){
        SceneLight& light = sceneLights[i];
        if (!light.active)
            continue;
        light.baked = packBakedLight(baked, sceneLightEntities[i], lights->getComponentFromIndex(i));
        bakedLightRows = bakedLightRows || light.baked.x != 0.0f;
    }
    // what samples changed (a guard, the editor's staleness): every mesh picks its lights again (R32)
    if (baked->getStateRevision() != bakedLightingStateRevision){
        bakedLightingStateRevision = baked->getStateRevision();
        restructured = true;
    }
}

void RenderSystem::releaseBakedLighting(){
    bakedLightingTexture.destroyTexture();
    bakedLightingDataRevision = 0;
    bakedLightingStateRevision = 0;
    bakedLightRows = false;
    std::lock_guard<std::mutex> lock(bakedLightingFallbacksMutex);
    bakedLightingFallbacks.clear();
}

uint8_t RenderSystem::bakedLightingInput(Entity entity, unsigned int submesh) const{
    const BakedLightingRuntime* baked = scene->findBakedLightingRuntime();
    if (!baked || !baked->hasData() || !baked->isReceiver(entity, submesh))
        return 0;
    return (uint8_t)(baked->getData()->bounceLayersPerPage > 0 ? ShaderPool::BakedLighting::MASKS_AND_BOUNCE : ShaderPool::BakedLighting::MASKS);
}

void RenderSystem::writeBakedLightingTail(const LightDataTail& tail, Entity entity, unsigned int submesh, const MeshComponent& mesh,
                                          uint64_t properties, bool records, unsigned char* block, size_t size) const{
    if (tail.baked < 0)
        return;
    auto put = [&](int offset, const Vector4* values, size_t count){
        if (offset >= 0 && (size_t)offset + count * sizeof(Vector4) <= size)
            std::memcpy(block + offset, values, count * sizeof(Vector4));
    };
    const bool tiled = (properties & ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS)) != 0;
    const BakedLightingRuntime* baked = scene->findBakedLightingRuntime();
    BakedLightingRuntime::ReceiverPlacement placement;
    const bool sampling = baked && baked->hasData() && bakedLightingTexture.getWidth() > 0 && baked->getReceiver(entity, submesh, placement);

    // where the per-light vectors are: the block's own, the frame's records or the view's Tiled rows
    float rows = 1.0f;
    if (tiled){
        const TiledLightsView* tiles = ps().tiledLights.get();
        rows = (tiles && tiles->uploaded && tiles->bakedRows) ? 1.0f : 0.0f;
    }else if (records){
        rows = (lightDataBakedBase >= 0) ? (float)(lightDataBakedBase + 1) : 0.0f;
    }
    int view = 0;
#ifdef JE_VIEW_DRAW_MODES
    // R69: the Scene view's baked Draw Modes, the Baked Shadow Mask's selected Mixed light alone
    if (!isDrawModeExempt(entity)){
        if (rv().drawMode == ViewDrawMode::BAKED_SHADOW_MASK){
            view = 1;
            const LightComponent* light = scene->findComponent<LightComponent>(bakedViewLight);
            BakedLightingRuntime::LightSampling selected;
            if (light && baked && baked->getLightSampling(bakedViewLight, selected))
                view |= (selected.maskChannel + 1) << 2;
        }else if (rv().drawMode == ViewDrawMode::LIGHTMAP_TEXEL_DENSITY){
            view = 2;
        }else if (rv().drawMode == ViewDrawMode::BAKED_BOUNCE){
            view = 3;
        }
    }
#endif
    const BakedLightingData* data = baked ? baked->getData() : nullptr;
    const bool bounce = ShaderPool::getBakedLighting(properties) == ShaderPool::BakedLighting::MASKS_AND_BOUNCE;
    const Vector4 members[3] = {
        sampling ? placement.scaleOffset : Vector4(0.0f, 0.0f, 0.0f, 0.0f),
        sampling ? Vector4((float)placement.firstMaskLayer, (float)placement.maskLayers, (float)std::max(placement.firstBounceLayer, 0),
                           bounce ? (float)placement.bounceLayers : 0.0f)
                 : Vector4(0.0f, 0.0f, 0.0f, 0.0f),
        Vector4(rows, (float)view, data ? data->settings.texelsPerMeter : 0.0f, data ? (float)data->pageSize : 0.0f)
    };
    put(tail.baked, members, 3);

    if (tail.bakedLights >= 0){
        // the block form: a vector a pixel light, in the order the block lists them
        const int capacity = (properties & shaderPropertyBit(29)) ? 4 : ((properties & shaderPropertyBit(30)) ? 16 : 8);
        int order[MAX_LIGHTS_PER_OBJECT];
        int pixelCount = 0;
        int vertexCount = 0;
        orderObjectLights(mesh, properties, order, pixelCount, vertexCount);
        Vector4 vectors[MAX_LIGHTS_PER_OBJECT];
        for (int n = 0; n < capacity; n++)
            vectors[n] = (n < pixelCount) ? sceneLights[(size_t)order[n]].baked : Vector4(0.0f, 0.0f, 0.0f, 0.0f);
        put(tail.bakedLights, vectors, (size_t)capacity);
    }
}

void RenderSystem::applyBakedLighting(Submesh& submesh, ObjectRender& render){
    if (submesh.slotBakedLighting.first == -1)
        return;
    render.addTexture(submesh.slotBakedLighting, ShaderStageType::FRAGMENT,
                      bakedLightingTexture.isCreated() ? &bakedLightingTexture : &emptyArrayWhite);
}

std::vector<RenderSystem::BakedLightingFallback> RenderSystem::getBakedLightingFallbacks() const{
    std::vector<BakedLightingFallback> fallbacks;
    std::lock_guard<std::mutex> lock(bakedLightingFallbacksMutex);
    for (const auto& [key, material] : bakedLightingFallbacks){
        BakedLightingFallback fallback;
        fallback.entity = key.first;
        fallback.submesh = key.second;
        fallback.material = material;
        fallbacks.push_back(fallback);
    }
    return fallbacks;
}
