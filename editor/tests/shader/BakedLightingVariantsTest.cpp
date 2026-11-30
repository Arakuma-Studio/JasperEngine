// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S104 in the variants a build ships (docs/specs/S104-baked-dynamic-lighting.md R87, AC24): the scene's
// .lightbake decides its receivers' mask variants, the other lit meshes' depth tile variants and the
// fog's baked variants, also when the editor has not loaded that bake (a closed scene); a patterned
// light brings 'Lpt'; a scene without either ships none of them (R58).

#include "shader/ShaderVariantCollector.h"

#include "Scene.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "lighting/BakedLightingData.h"
#include "lighting/BakedLightingRuntime.h"
#include "object/Light.h"
#include "object/Mesh.h"
#include "object/Primitive.h"
#include "object/environment/Fog.h"
#include "pool/ShaderPool.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"

#include "TempDir.h"

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"

#include <set>
#include <string>

namespace BakedLightingVariantsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    class BakedLightingVariants : public ::testing::Test {
    protected:
        static void SetUpTestSuite(){
            editor::test::ensureEngine();
        }
    };

    // a 2 x 2 quad with both UV sets and normals
    void bakedVariantsQuad(Scene& scene, Mesh& quad){
        MeshComponent& mesh = quad.getComponent<MeshComponent>();
        mesh.submeshes[0].primitiveType = PrimitiveType::TRIANGLES;
        mesh.numSubmeshes = 1;
        mesh.buffer.clear();
        mesh.buffer.addAttribute(AttributeType::POSITION, 3);
        mesh.buffer.addAttribute(AttributeType::TEXCOORD1, 2);
        mesh.buffer.addAttribute(AttributeType::TEXCOORD2, 2);
        mesh.buffer.addAttribute(AttributeType::NORMAL, 3);
        const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
        for (const auto& corner : corners){
            mesh.buffer.addVector3(AttributeType::POSITION, Vector3(corner[0], 0.0f, corner[1]));
            mesh.buffer.addVector2(AttributeType::TEXCOORD1, Vector2((corner[0] + 1.0f) * 0.5f, (corner[1] + 1.0f) * 0.5f));
            mesh.buffer.addVector2(AttributeType::TEXCOORD2, Vector2((corner[0] + 1.0f) * 0.5f, (corner[1] + 1.0f) * 0.5f));
            mesh.buffer.addVector3(AttributeType::NORMAL, Vector3(0.0f, 1.0f, 0.0f));
        }
        const std::vector<uint16_t> indices = {0, 3, 2, 0, 2, 1};
        mesh.indices.clear();
        mesh.indices.setValues(0, mesh.indices.getAttribute(AttributeType::INDEX), indices.size(), (char*)indices.data(), sizeof(uint16_t));
        scene.getSystem<MeshSystem>()->calculateMeshAABB(mesh);
    }

    struct BakedVariantCounts {
        size_t masks = 0;        // MESH keys with the masks field (2 or 3)
        size_t depthTiles = 0;   // with field 1
        size_t patterns = 0;     // with 'Lpt'
        bool fogTiles = false;   // VOLUMETRIC_FOG 'Btl'
        std::string names;
    };

    BakedVariantCounts bakedVariantsCollect(Scene& scene){
        ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, content, {}, keys);
        BakedVariantCounts out;
        for (ShaderKey key : keys){
            const uint64_t properties = ShaderPool::getPropertiesFromKey(key);
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            if (type == ShaderType::VOLUMETRIC_FOG && (properties & 2u))
                out.fogTiles = true;
            if (type != ShaderType::MESH)
                continue;
            out.names += " " + ShaderPool::getShaderStr(ShaderType::MESH, properties, 0);
            const ShaderPool::BakedLighting field = ShaderPool::getBakedLighting(properties);
            out.masks += field >= ShaderPool::BakedLighting::MASKS ? 1 : 0;
            out.depthTiles += field == ShaderPool::BakedLighting::DEPTH_TILES ? 1 : 0;
            out.patterns += (properties & ShaderPool::getLightPatternsProperty()) ? 1 : 0;
        }
        return out;
    }

}

// R87: the bake's file alone (the editor holds no data for the scene) lists the receiver's masks,
// the other lit mesh's depth tiles and the fog's baked variants
TEST_F(BakedLightingVariants, BakeFileListsItsVariants){
    Scene scene;
    Mesh floor(&scene);
    bakedVariantsQuad(scene, floor);
    Primitive box(&scene);
    box.createBox(1.0f, 1.0f, 1.0f);
    Light light(&scene);
    light.setType(LightType::POINT);
    light.getComponent<LightComponent>().bakeMode = LightBakeMode::MIXED;
    Fog fog(&scene);
    fog.setType(FogType::HEIGHT);
    fog.setVolumetric(true);
    fog.setLightShafts(true);

    const BakedVariantCounts before = bakedVariantsCollect(scene);
    EXPECT_EQ(before.masks + before.depthTiles + before.patterns, 0u) << "R58: no bake, no baked variant:" << before.names;
    EXPECT_FALSE(before.fogTiles);

    BakedLightingData data;
    data.pageSize = 16;
    data.pageCount = 1;
    data.maskLayersPerPage = 1;
    data.layers.assign(16 * 16 * 4, 255);
    BakedLight baked;
    baked.entity = light.getEntity();
    baked.range = 10.0f;
    baked.maskChannel = 0;
    baked.depthTile = 0;
    data.lights.push_back(baked);
    BakedReceiver receiver;
    receiver.entity = floor.getEntity();
    receiver.size = 8;
    receiver.lights = {{0, 255}};
    data.receivers.push_back(receiver);
    data.depthTileSize = 32;
    data.depthAtlasSize = 34;
    data.depth.assign(34 * 34, 0x3C00);
    jasperengine::test::TempDir dir;
    const std::filesystem::path file = dir.file("Main.lightbake");
    std::string error;
    ASSERT_TRUE(bakedlighting::writeFile(file, data, bakedlighting::FileForm::Player, nullptr, error)) << error;
    scene.setBakedLighting(AssetRef(file.generic_string()));
    ASSERT_TRUE(scene.findBakedLightingRuntime() == nullptr || !scene.findBakedLightingRuntime()->hasData());

    const BakedVariantCounts after = bakedVariantsCollect(scene);
    EXPECT_GT(after.masks, 0u) << after.names;
    EXPECT_GT(after.depthTiles, 0u) << after.names;
    EXPECT_TRUE(after.fogTiles);
}

// R43: a patterned point or spot light ships 'Lpt' on the pixel-lit variants
TEST_F(BakedLightingVariants, PatternShipsLpt){
    Scene scene;
    Primitive box(&scene);
    box.createBox(1.0f, 1.0f, 1.0f);
    Light light(&scene);
    light.setType(LightType::POINT);
    EXPECT_EQ(bakedVariantsCollect(scene).patterns, 0u);
    light.getComponent<LightComponent>().pattern = LightPattern::ROTOR;
    EXPECT_GT(bakedVariantsCollect(scene).patterns, 0u);
}

}  // namespace BakedLightingVariantsTest_cpp
