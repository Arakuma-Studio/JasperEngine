// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T3 R34, AC10: the collector reaches every variant a player can ask for, by the tiers the export ships.

#include "Scene.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "component/TerrainWorldComponent.h"
#include "component/Transform.h"
#include "object/Terrain.h"
#include "pool/ShaderPool.h"
#include "shader/ShaderVariantCollector.h"
#include "subsystem/MeshSystem.h"
#include "terrain/TerrainQuality.h"
#include "texture/MaterialPbr.h"

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <vector>

namespace ShaderVariantCollectorTerrainTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    struct TierKeys {
        bool high = false;
        bool medium = false;
        bool low = false;
        bool debug = false;
        bool holes = false;
        // the World's variants, plain and with holes, and its depth program's
        bool world = false;
        bool worldHoles = false;
        bool worldDepth = false;
    };

    TierKeys shaderVariantCollectorTerrainCollect(Scene& scene, uint32_t tiers){
        ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, content, {}, keys, std::filesystem::path(), false, false, {}, false, false, PbrTier::FULL, tiers);
        TierKeys out;
        for (ShaderKey key : keys){
            const uint64_t properties = ShaderPool::getPropertiesFromKey(key);
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::DEPTH){
                out.worldDepth |= (properties & ShaderPool::getTerrainWorldProperty(ShaderType::DEPTH)) != 0;
            }
            if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH && (properties & ShaderPool::getTerrainWorldProperty(ShaderType::MESH))){
                ((properties & ShaderPool::getTerrainHolesProperty(ShaderType::MESH)) ? out.worldHoles : out.world) = true;
            }
            if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH || !(properties & shaderPropertyBit(17))){
                continue;
            }
            // each variant also ships the built-in program it draws with while it compiles (custom id 0),
            // which has no defines: not a tier of its own
            if (ShaderPool::getCustomIdFromKey(key) == 0){
                out.holes |= (properties & ShaderPool::getTerrainHolesProperty(ShaderType::MESH)) != 0;
                continue;
            }
            const std::string name = ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key));
            const bool medium = name.find("TERRAIN_QUALITY_MEDIUM") != std::string::npos;
            const bool low = name.find("TERRAIN_QUALITY_LOW") != std::string::npos;
            out.medium |= medium;
            out.low |= low;
            // High is the tier that keeps a limited terrain's TERRAIN_LAYER_LIMIT
            out.high |= name.find("TERRAIN_LAYER_LIMIT") != std::string::npos;
            out.debug |= name.find("TERRAIN_DEBUG_VIEW") != std::string::npos;
            out.holes |= (properties & ShaderPool::getTerrainHolesProperty(ShaderType::MESH)) != 0;
        }
        return out;
    }

}

TEST(ShaderVariantCollectorTerrain, TiersReachable){
    Scene scene;
    // the handle owns its entity: it lives as long as the collection
    Terrain terrain(&scene);
    TerrainComponent& component = scene.getComponent<TerrainComponent>(terrain.getEntity());
    component.heightMap.setPath("height.png");
    // only High defines the layer limit, so its key has a name of its own; it needs more layers than the
    // cap keeps, and a terrain with no layer would draw its base material alone at every tier
    component.limitLayersPerPixel = true;
    component.surfaceLayers.resize(5);
    // a project at Low on Android: Low's keys, and no High's
    const TierKeys low = shaderVariantCollectorTerrainCollect(scene, terraincore::terrainQualityBit(terraincore::TerrainQuality::LOW));
    EXPECT_TRUE(low.low);
    EXPECT_FALSE(low.high);
    EXPECT_FALSE(low.medium);
    // a script names them: all three
    const TierKeys all = shaderVariantCollectorTerrainCollect(scene, terraincore::TERRAIN_ALL_TIERS);
    EXPECT_TRUE(all.low);
    EXPECT_TRUE(all.medium);
    EXPECT_TRUE(all.high);
    EXPECT_FALSE(all.debug) << "never collected for an export";
    EXPECT_FALSE(all.holes) << "no hole map, no Thl";
}

TEST(ShaderVariantCollectorTerrain, HoleMapShipsThl){
    Scene scene;
    Terrain terrain(&scene);
    TerrainComponent& component = scene.getComponent<TerrainComponent>(terrain.getEntity());
    component.heightMap.setPath("height.png");
    component.holeMap.setPath("holes.png");
    EXPECT_TRUE(shaderVariantCollectorTerrainCollect(scene, terraincore::TERRAIN_ALL_TIERS).holes);
}

// A World's Terrain has no height map (its tiles hold the heights) and, in a scene that is not running, no
// TerrainComponent::world: it was listed as a Terrain that draws nothing, and a game built without the
// runtime shader compiler had no land
TEST(ShaderVariantCollectorTerrain, ATerrainWorldShipsItsVariants){
    Scene scene;
    Terrain terrain(&scene);
    TerrainComponent& component = scene.getComponent<TerrainComponent>(terrain.getEntity());
    component.limitLayersPerPixel = true;
    component.surfaceLayers.resize(5);
    EXPECT_FALSE(shaderVariantCollectorTerrainCollect(scene, terraincore::TERRAIN_ALL_TIERS).low) << "no height map and no World: never drawn";

    TerrainWorldComponent world;
    world.worldData = AssetRef("Land.terrainworld");
    scene.addComponent<TerrainWorldComponent>(terrain.getEntity(), world);
    LightComponent sun;
    sun.type = LightType::DIRECTIONAL;
    sun.shadows = true;
    const Entity light = scene.createUserEntity();
    scene.addComponent<Transform>(light, {});
    scene.addComponent<LightComponent>(light, sun);

    const TierKeys all = shaderVariantCollectorTerrainCollect(scene, terraincore::TERRAIN_ALL_TIERS);
    EXPECT_TRUE(all.world);
    EXPECT_TRUE(all.worldHoles) << "only its files say whether it has holes, and a script can dig one";
    EXPECT_TRUE(all.worldDepth) << "its shadows";
    EXPECT_TRUE(all.low && all.medium && all.high);
    // a phone's build
    const TierKeys low = shaderVariantCollectorTerrainCollect(scene, terraincore::terrainQualityBit(terraincore::TerrainQuality::LOW));
    EXPECT_TRUE(low.world && low.low);
    EXPECT_FALSE(low.medium || low.high);
}

}  // namespace ShaderVariantCollectorTerrainTest_cpp
