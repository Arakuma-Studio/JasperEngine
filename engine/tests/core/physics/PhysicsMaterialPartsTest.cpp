// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Per-part physics materials (docs/specs/physics-gameplay-volumes.md R19-R24, AC6): a Mesh
// Collider's submesh slots and a heightfield's terrain layers report their own material on ray
// hits and contacts, their friction applies, a blend-map paint changes a square's material in place,
// and a collider without parts builds one surface as before.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/RigidbodyComponent.h"
#include "component/TerrainComponent.h"
#include "component/Transform.h"
#include "object/TerrainEdit.h"
#include "object/physics/Contact3D.h"
#include "object/physics/Rigidbody.h"
#include "physics/PhysicsMaterial.h"
#include "physics/PhysicsSurfaces.h"
#include "pool/PhysicsMaterialPool.h"
#include "pool/TextureDataPool.h"
#include "registry/PhysicsLayers.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/PhysicsSystem.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"
#include "TempDir.h"
#include "../ecs/EcsTestUtil.h"

#include <gtest/gtest.h>

#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace PhysicsMaterialPartsTest_cpp {

using namespace jasperengine;

namespace {

    constexpr float PARTS_DT = 1.0f / 60.0f;

    class PhysicsMaterialPartsTest : public ::testing::Test {
    protected:
        std::unique_ptr<Scene> scene;
        test::TempDir dir;
        float updateTime = 0.0f;
        std::string ice, rubber;
        std::vector<uint8_t> heights, blend;
        std::vector<std::string> textureIds;

        void SetUp() override{
            updateTime = Engine::getUpdateTime();
            Engine::setUpdateTime(PARTS_DT);
            scene = std::make_unique<Scene>();
            test::disableSubSystems(*scene);
            scene->getScheduler().setEnabled("PhysicsSystem", true);
            scene->getSystem<PhysicsSystem>()->setGravity3D(0.0f, -9.81f, 0.0f);
            ice = writeMaterial("ice.physicsmaterial", 0.0f, 0.0f);
            rubber = writeMaterial("rubber.physicsmaterial", 1.0f, 0.5f);
        }

        void TearDown() override{
            scene.reset();
            for (const std::string& id : textureIds) TextureDataPool::remove(id);
            PhysicsMaterialPool::invalidate(ice);
            PhysicsMaterialPool::invalidate(rubber);
            Engine::setUpdateTime(updateTime);
        }

        std::string writeMaterial(const std::string& name, float friction, float bounciness){
            PhysicsMaterialData data;
            data.friction = friction;
            data.bounciness = bounciness;
            data.frictionCombine = PhysicsMaterialCombine::MINIMUM;
            const std::string path = dir.file(name).generic_string();
            std::ofstream(path) << physicsmaterial::write(data);
            return path;
        }

        Entity at(Vector3 position){
            const Entity entity = test::makeTransformEntity(*scene);
            Transform& transform = scene->getComponent<Transform>(entity);
            transform.position = position;
            transform.needUpdate = true;
            return entity;
        }

        // two 4 x 8 m quads in y = 0, slot 0 at x in [-4, 0], slot 1 at x in [0, 4]
        Entity twoSlotFloor(std::vector<std::string> slots){
            const Entity entity = at(Vector3(0, 0, 0));
            scene->addComponent<MeshComponent>(entity);
            MeshComponent& mesh = scene->getComponent<MeshComponent>(entity);
            mesh.buffer.addAttribute(AttributeType::POSITION, 3);
            Attribute* position = mesh.buffer.getAttribute(AttributeType::POSITION);
            for (float x : {-4.0f, 0.0f, 4.0f}){
                mesh.buffer.addVector3(position, Vector3(x, 0.0f, -4.0f));
                mesh.buffer.addVector3(position, Vector3(x, 0.0f, 4.0f));
            }
            mesh.numExternalBuffers = 1;
            ExternalBuffer& indices = mesh.eBuffers[0];
            indices.setName("indices32");
            indices.setType(BufferType::INDEX_BUFFER);
            indices.setRenderAttributes(false);
            indices.setStride(sizeof(uint32_t));
            // vertex 2k: (x_k, -4), 2k + 1: (x_k, 4); each quad faces +y
            const std::vector<uint32_t> list = {0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5};
            indices.importData(list.data(), list.size() * sizeof(uint32_t));
            indices.copyToOwnData();
            mesh.numSubmeshes = 2;
            for (unsigned int s = 0; s < 2; s++){
                Attribute copy = *position;
                copy.setBufferName("vertices");
                mesh.submeshes[s].attributes[AttributeType::POSITION] = copy;
                mesh.submeshes[s].attributes[AttributeType::INDEX] =
                    Attribute(AttributeDataType::UNSIGNED_INT, "indices32", 1, s * 6 * sizeof(uint32_t), 6, false, false);
            }
            Collider3D collider;
            collider.type = Collider3DType::MESH;
            collider.source = Collider3DSource::ENTITY_MESH;
            collider.sourceEntity = entity;
            collider.material = ice;
            collider.physicsMaterials = std::move(slots);
            RigidbodyComponent rigidbody;
            rigidbody.type = BodyType::STATIC;
            rigidbody.colliders = {collider};
            scene->addComponent<RigidbodyComponent>(entity, rigidbody);
            return entity;
        }

        // an 8 x 8 m flat terrain (surface y = 1) with two layers: the first painted on its left
        // half, the second on its right
        Entity terrain(){
            const Entity entity = at(Vector3(0, 0, 0));
            constexpr int MAP = 9;
            heights.assign((size_t)MAP * MAP, 128);
            blend.assign((size_t)MAP * MAP * 4, 0);
            for (int y = 0; y < MAP; y++){
                for (int x = 0; x < MAP; x++){
                    blend[((size_t)y * MAP + (size_t)x) * 4 + (x < MAP / 2 ? 0 : 1)] = 255;
                }
            }
            TerrainComponent component;
            component.terrainSize = 8.0f;
            component.maxHeight = 255.0f / 128.0f;
            const std::string name = ::testing::UnitTest::GetInstance()->current_test_info()->name();
            textureIds = {"parts-height-" + name, "parts-blend-" + name};
            component.heightMap.setData(textureIds[0], TextureData(MAP, MAP, (unsigned int)heights.size(), ColorFormat::RED, 1, heights.data()));
            component.blendMaps.resize(1);
            component.blendMaps[0].setData(textureIds[1], TextureData(MAP, MAP, (unsigned int)blend.size(), ColorFormat::RGBA, 4, blend.data()));
            component.surfaceLayers.resize(2);
            component.surfaceLayers[0].physicsMaterial = ice;
            component.surfaceLayers[1].physicsMaterial = rubber;
            component.needUpdateTerrain = false;
            component.heightMapLoaded = true;
            scene->addComponent<TerrainComponent>(entity, component);
            Collider3D collider;
            collider.type = Collider3DType::HEIGHTFIELD;
            collider.source = Collider3DSource::ENTITY_HEIGHTFIELD;
            collider.sourceEntity = entity;
            RigidbodyComponent rigidbody;
            rigidbody.type = BodyType::STATIC;
            rigidbody.colliders = {collider};
            scene->addComponent<RigidbodyComponent>(entity, rigidbody);
            return entity;
        }

        Entity slider(Vector3 position){
            const Entity entity = at(position);
            Collider3D collider;
            collider.type = Collider3DType::BOX;
            collider.width = collider.height = collider.depth = 0.5f;
            RigidbodyComponent rigidbody;
            rigidbody.type = BodyType::DYNAMIC;
            rigidbody.colliders = {collider};
            rigidbody.linearDamping = 0.0f;
            scene->addComponent<RigidbodyComponent>(entity, rigidbody);
            return entity;
        }

        void step(){
            auto transforms = scene->getComponentArray<Transform>();
            for (size_t i = 0; i < transforms->size(); i++){
                Transform& transform = transforms->getComponentFromIndex(i);
                if (transform.needUpdate)
                    scene->getSystem<RenderSystem>()->updateTransform(transform, transforms->getEntity(i));
            }
            scene->fixedUpdate(PARTS_DT);
        }

        PhysicsMaterial materialUnder(float x, float y, int* part = nullptr){
            const RayReturn hit = Physics::raycast(scene.get(), Vector3(x, y, 0.5f), Vector3(0, -1, 0), 10.0f);
            EXPECT_TRUE(hit.hit) << "at x " << x;
            if (part) *part = hit.part;
            return PhysicsSurfaces::materialOf3D(scene.get(), hit.body, (int)hit.colliderIndex, hit.part);
        }
    };

}

TEST_F(PhysicsMaterialPartsTest, MeshColliderSlotsReportTheirMaterial){
    twoSlotFloor({"", rubber});
    step();
    int part = 7;
    EXPECT_EQ(materialUnder(-2.0f, 2.0f, &part).getPath(), ice) << "slot 0 without its own: the collider's";
    EXPECT_EQ(part, -1);
    EXPECT_EQ(materialUnder(2.0f, 2.0f, &part).getPath(), rubber);
    EXPECT_EQ(part, 1);
}

TEST_F(PhysicsMaterialPartsTest, AColliderWithoutPartsBuildsOneSurface){
    const Entity floor = twoSlotFloor({});
    step();
    EXPECT_TRUE(scene->getComponent<RigidbodyComponent>(floor).colliders[0].partSurfaces.empty());
    int part = 7;
    EXPECT_EQ(materialUnder(2.0f, 2.0f, &part).getPath(), ice);
    EXPECT_EQ(part, -1);
}

TEST_F(PhysicsMaterialPartsTest, FrictionFollowsTheSlot){
    twoSlotFloor({"", rubber});
    const Entity onIce = slider(Vector3(-2.0f, 0.25f, -3.0f));
    const Entity onRubber = slider(Vector3(2.0f, 0.25f, -3.0f));
    step();
    Rigidbody(scene.get(), onIce).setLinearVelocity(Vector3(0, 0, 3));
    Rigidbody(scene.get(), onRubber).setLinearVelocity(Vector3(0, 0, 3));
    for (int i = 0; i < 30; i++) step();
    const float iceSpeed = Rigidbody(scene.get(), onIce).getLinearVelocity().length();
    const float rubberSpeed = Rigidbody(scene.get(), onRubber).getLinearVelocity().length();
    // minimum combine: ice's 0 slides on, the slot's rubber (with the box's 0.2) brakes
    EXPECT_GT(iceSpeed, 2.9f);
    EXPECT_LT(rubberSpeed, iceSpeed - 0.5f);
}

TEST_F(PhysicsMaterialPartsTest, ContactsCarryThePartMaterial){
    twoSlotFloor({"", rubber});
    std::vector<std::string> seen;
    scene->getSystem<PhysicsSystem>()->onContactAdded3D.add("test", std::function<void(Rigidbody, Rigidbody, Contact3D)>(
        [&](Rigidbody a, Rigidbody b, Contact3D contact){
            (void)a;
            (void)b;
            seen.push_back(contact.getMaterial1().getPath() + "|" + contact.getMaterial2().getPath());
        }));
    slider(Vector3(2.0f, 0.5f, 0.0f));
    for (int i = 0; i < 30; i++) step();
    ASSERT_FALSE(seen.empty());
    EXPECT_NE(seen.front().find(rubber), std::string::npos) << seen.front();
}

TEST_F(PhysicsMaterialPartsTest, TerrainLayersAndAPaintInPlace){
    const Entity entity = terrain();
    step();
    int part = 7;
    EXPECT_EQ(materialUnder(-2.0f, 3.0f, &part).getPath(), ice);
    EXPECT_EQ(part, 0);
    EXPECT_EQ(materialUnder(2.0f, 3.0f, &part).getPath(), rubber);
    EXPECT_EQ(part, 1);

    // a runtime paint: the left half takes the second layer, the squares their new material in place
    const Collider3D& before = scene->getComponent<RigidbodyComponent>(entity).colliders[0];
    const JPH::Shape* shape = before.shape.GetPtr();
    for (int y = 0; y < 9; y++){
        for (int x = 0; x < 4; x++){
            blend[((size_t)y * 9 + (size_t)x) * 4 + 0] = 0;
            blend[((size_t)y * 9 + (size_t)x) * 4 + 1] = 255;
        }
    }
    TerrainComponent& component = scene->getComponent<TerrainComponent>(entity);
    noteTerrainMapEdited(scene.get(), entity, component, terraincore::MapId{terraincore::MapKind::Blend, 0}, terraincore::TexelRect{0, 0, 4, 9});
    ASSERT_TRUE(component.editState && component.editState->materialsDirty);
    step();
    EXPECT_FALSE(component.editState->materialsDirty);
    EXPECT_EQ(scene->getComponent<RigidbodyComponent>(entity).colliders[0].shape.GetPtr(), shape) << "not built again";
    EXPECT_EQ(materialUnder(-2.0f, 3.0f, &part).getPath(), rubber);
    EXPECT_EQ(part, 1);
}

TEST_F(PhysicsMaterialPartsTest, ATerrainWithoutLayerMaterialsBuildsOneSurface){
    const Entity entity = terrain();
    TerrainComponent& component = scene->getComponent<TerrainComponent>(entity);
    component.surfaceLayers[0].physicsMaterial.clear();
    component.surfaceLayers[1].physicsMaterial.clear();
    step();
    EXPECT_TRUE(scene->getComponent<RigidbodyComponent>(entity).colliders[0].partSurfaces.empty());
    int part = 7;
    EXPECT_FALSE(materialUnder(2.0f, 3.0f, &part).valid());
    EXPECT_EQ(part, -1);
    // and a paint marks nothing for the colliders
    noteTerrainMapEdited(scene.get(), entity, component, terraincore::MapId{terraincore::MapKind::Blend, 0}, terraincore::TexelRect{0, 0, 4, 9});
    EXPECT_FALSE(component.editState && component.editState->materialsDirty);
}

}
