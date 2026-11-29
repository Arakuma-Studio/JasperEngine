// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A mesh from per-vertex arrays at runtime (#329, Unity's Mesh.vertices / normals / uv / colors /
// triangles): MeshSystem::createMesh fills the buffers the primitives use, computes what is left
// out, refuses arrays that do not fit, goes 32-bit past 65536 vertices and back, rewrites a dynamic
// mesh in place; Lua's Mesh:setGeometry takes vectors or flat numbers. And #332's Material.load: a
// .material asset's material as a mesh of the running scenes carries it.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "object/Mesh.h"
#include "object/Primitive.h"
#include "subsystem/MeshSystem.h"
#include "script/LuaBinding.h"

#include "lua.hpp"
#include "LuaBridge.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace MeshGeometryTest_cpp {

using namespace jasperengine;

namespace {

    std::string runGeometryLua(lua_State* L, const std::string& code){
        if (luaL_loadstring(L, code.c_str()) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK){
            std::string error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error)";
            lua_pop(L, 1);
            return error;
        }
        return std::string();
    }

    // a unit quad in the XY plane, counter-clockwise seen from +Z
    const std::vector<Vector3> kQuad = {Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(1, 1, 0), Vector3(0, 1, 0)};
    const std::vector<uint32_t> kQuadIndices = {0, 1, 2, 0, 2, 3};

}

TEST(MeshGeometry, FillsThePrimitiveLayoutAndComputesWhatIsLeftOut){
    Scene scene;
    Mesh mesh(&scene);
    MeshSystem& meshes = *scene.getSystem<MeshSystem>();
    MeshComponent& component = scene.getComponent<MeshComponent>(mesh.getEntity());
    std::string error;
    ASSERT_TRUE(meshes.createMesh(component, kQuad, {}, {}, {}, kQuadIndices, false, error)) << error;

    EXPECT_EQ(component.numSubmeshes, 1u);
    EXPECT_EQ(component.submeshes[0].primitiveType, PrimitiveType::TRIANGLES);
    EXPECT_EQ(component.buffer.getCount(), 4u);
    EXPECT_EQ(component.indices.getCount(), 6u);
    EXPECT_EQ(component.indices.getStride(), sizeof(uint16_t));
    EXPECT_EQ(mesh.getVertexCount(), 4u);
    for (unsigned int i = 0; i < 4; i++){
        const Vector3 normal = component.buffer.getVector3(AttributeType::NORMAL, i);
        EXPECT_NEAR(normal.z, 1.0f, 1e-5f) << "the quad faces +Z, vertex " << i;
        EXPECT_EQ(component.buffer.getVector4(AttributeType::COLOR, i), Vector4(1, 1, 1, 1));
    }
    EXPECT_EQ(component.indices.getUInt16(AttributeType::INDEX, 5), 3);
    EXPECT_EQ(component.aabb.getMaximum(), Vector3(1, 1, 0));

    // no indices: the vertices in order, three a triangle
    const std::vector<Vector3> triangle = {Vector3(0, 0, 0), Vector3(0, 0, 1), Vector3(1, 0, 0)};
    const std::vector<Vector4> red = {Vector4(1, 0, 0, 1), Vector4(1, 0, 0, 1), Vector4(1, 0, 0, 1)};
    ASSERT_TRUE(meshes.createMesh(component, triangle, {}, {}, red, {}, false, error)) << error;
    EXPECT_EQ(component.indices.getCount(), 3u);
    EXPECT_EQ(component.indices.getUInt16(AttributeType::INDEX, 2), 2);
    EXPECT_NEAR(component.buffer.getVector3(AttributeType::NORMAL, 0).y, 1.0f, 1e-5f);
    EXPECT_EQ(component.buffer.getVector4(AttributeType::COLOR, 1), Vector4(1, 0, 0, 1));
    EXPECT_EQ(mesh.getVertexCount(), 3u);
}

TEST(MeshGeometry, RefusesArraysThatDoNotFit){
    Scene scene;
    Mesh mesh(&scene);
    MeshSystem& meshes = *scene.getSystem<MeshSystem>();
    MeshComponent& component = scene.getComponent<MeshComponent>(mesh.getEntity());
    std::string error;
    ASSERT_TRUE(meshes.createMesh(component, kQuad, {}, {}, {}, kQuadIndices, false, error));

    EXPECT_FALSE(meshes.createMesh(component, kQuad, {}, {}, {}, {0, 1, 4}, false, error));
    EXPECT_NE(error.find("indices[3] is 4: indices are 0-based"), std::string::npos) << error;
    EXPECT_FALSE(meshes.createMesh(component, kQuad, {Vector3(0, 0, 1)}, {}, {}, kQuadIndices, false, error));
    EXPECT_NE(error.find("normals has 1 values for 4 positions"), std::string::npos) << error;
    EXPECT_FALSE(meshes.createMesh(component, kQuad, {}, {}, {}, {}, false, error));
    EXPECT_NE(error.find("positions has 4 values: three a triangle"), std::string::npos) << error;
    EXPECT_FALSE(meshes.createMesh(component, {}, {}, {}, {}, {}, false, error));
    EXPECT_NE(error.find("positions is empty"), std::string::npos) << error;
    // the mesh is left as it was
    EXPECT_EQ(component.buffer.getCount(), 4u);
    EXPECT_EQ(component.indices.getCount(), 6u);
}

TEST(MeshGeometry, WideIndicesAndBackToAPrimitive){
    Scene scene;
    Primitive primitive(&scene);
    MeshSystem& meshes = *scene.getSystem<MeshSystem>();
    MeshComponent& component = scene.getComponent<MeshComponent>(primitive.getEntity());
    std::vector<Vector3> positions(70002);
    for (size_t i = 0; i < positions.size(); i++){
        positions[i] = Vector3((float)(i % 3 == 1), (float)(i % 3 == 2), (float)(i / 3));
    }
    std::string error;
    ASSERT_TRUE(meshes.createMesh(component, positions, {}, {}, {}, {}, false, error)) << error;
    EXPECT_EQ(component.indices.getStride(), sizeof(uint32_t));
    ASSERT_TRUE(component.submeshes[0].attributes.count(AttributeType::INDEX));
    EXPECT_EQ(component.submeshes[0].attributes[AttributeType::INDEX].getDataType(), AttributeDataType::UNSIGNED_INT);
    EXPECT_EQ(component.submeshes[0].attributes[AttributeType::INDEX].getCount(), 70002u);
    EXPECT_EQ(component.indices.getUInt32(AttributeType::INDEX, 70001), 70001u);

    // a primitive made over it gets the 16-bit layout back
    primitive.createPlane(1, 1);
    EXPECT_EQ(component.indices.getStride(), sizeof(uint16_t));
    EXPECT_FALSE(component.submeshes[0].attributes.count(AttributeType::INDEX));
    EXPECT_TRUE(component.indices.isRenderAttributes());
    EXPECT_EQ(component.indices.getCount(), 6u);
}

TEST(MeshGeometry, DynamicMeshIsRewrittenInPlaceWhileTheCountsStay){
    Scene scene;
    Mesh mesh(&scene);
    MeshSystem& meshes = *scene.getSystem<MeshSystem>();
    MeshComponent& component = scene.getComponent<MeshComponent>(mesh.getEntity());
    std::string error;
    ASSERT_TRUE(meshes.createMesh(component, kQuad, {}, {}, {}, kQuadIndices, true, error));
    EXPECT_EQ(component.buffer.getUsage(), BufferUsage::DYNAMIC);
    EXPECT_EQ(component.indices.getUsage(), BufferUsage::DYNAMIC);

    // as the render system leaves a loaded mesh
    component.loaded = true;
    component.needReload = false;
    component.needUpdateBuffer = false;
    std::vector<Vector3> moved = kQuad;
    moved[2].z = 0.5f;
    ASSERT_TRUE(meshes.createMesh(component, moved, {}, {}, {}, kQuadIndices, true, error));
    EXPECT_TRUE(component.needUpdateBuffer);
    EXPECT_FALSE(component.needReload);

    // another vertex count: the GPU buffers are made again
    component.needUpdateBuffer = false;
    const std::vector<Vector3> triangle = {Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(0, 1, 0)};
    ASSERT_TRUE(meshes.createMesh(component, triangle, {}, {}, {}, {}, true, error));
    EXPECT_TRUE(component.needReload);
}

TEST(MeshGeometry, LuaSetGeometry){
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_NE(L, nullptr);

    Scene scene;
    luabridge::setGlobal(L, &scene, "geometryScene");
    EXPECT_EQ(runGeometryLua(L, R"(
        local mesh = Mesh(geometryScene)
        mesh:setGeometry{
            positions = {Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(1, 1, 0), Vector3(0, 1, 0)},
            uvs = {0, 0, 1, 0, 1, 1, 0, 1},
            colors = {Vector4(1, 0, 0, 1), Vector4(0, 1, 0, 1), Vector4(0, 0, 1, 1), Vector4(1, 1, 1, 1)},
            indices = {0, 1, 2, 0, 2, 3},
        }
        assert(mesh.vertexCount == 4, "4 vertices: " .. tostring(mesh.vertexCount))
        local box = mesh:getAABB()
        assert(box.maximum.x == 1 and box.maximum.y == 1)
        -- flat numbers work as well, normals given
        mesh:setGeometry{positions = {0, 0, 0, 0, 0, 1, 1, 0, 0}, normals = {0, 1, 0, 0, 1, 0, 0, 1, 0}, dynamic = true}
        assert(mesh.vertexCount == 3)
        geometryMesh = mesh
    )"), "");

    std::string error = runGeometryLua(L, "geometryMesh:setGeometry{positions = {0, 0, 0, 1, 0, 0, 0, 1, 0}, indices = {0, 1, 3}}");
    EXPECT_NE(error.find("indices[3] is 3: indices are 0-based"), std::string::npos) << error;
    error = runGeometryLua(L, "geometryMesh:setGeometry{positions = {0, 0, 0, 1, 0}}");
    EXPECT_NE(error.find("positions has 5 numbers: 3 a vertex"), std::string::npos) << error;
    error = runGeometryLua(L, "geometryMesh:setGeometry{positions = {Vector2(0, 0)}}");
    EXPECT_NE(error.find("positions[1] must be a Vector3 or a number"), std::string::npos) << error;
    error = runGeometryLua(L, "geometryMesh:setGeometry{positions = {0, 0, 0, 1, 0, 0, 0, 1, 0}, indices = {0, 1, -2}}");
    EXPECT_NE(error.find("indices[3] must be an integer of 0 or more"), std::string::npos) << error;
    error = runGeometryLua(L, "geometryMesh:setGeometry(5)");
    EXPECT_NE(error.find("call it with a table"), std::string::npos) << error;

    ASSERT_EQ(runGeometryLua(L, "geometryMesh = nil; geometryScene = nil"), "");
}

TEST(MeshGeometry, LuaMaterialLoadCopiesALinkedMaterial){
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_NE(L, nullptr);

    Scene scene;
    Primitive coin(&scene);
    coin.createBox(1, 1, 1);
    Material linked;
    linked.name = AssetRef("assets/Models/Coin/CoinBlinn.material");
    linked.baseColorFactor = Vector4(1.0f, 0.8f, 0.1f, 1.0f);
    linked.metallicFactor = 0.9f;
    coin.setMaterial(linked);

    // only the running scenes are read
    Material found;
    EXPECT_FALSE(MeshSystem::findLinkedMaterial("Models/Coin/CoinBlinn.material", found));
    Engine::setScene(&scene);
    ASSERT_TRUE(MeshSystem::findLinkedMaterial("assets/Models/Coin/CoinBlinn.material", found));
    EXPECT_EQ(found.baseColorFactor, linked.baseColorFactor);

    EXPECT_EQ(runGeometryLua(L, R"(
        local material = Material.load("Models/Coin/CoinBlinn.material")
        assert(material ~= nil, "an assets-relative path finds it")
        assert(math.abs(material.metallicFactor - 0.9) < 1e-6)
        assert(Material.load("Models/Coin/Missing.material") == nil, "nil for a material no mesh carries")
    )"), "");
    Engine::removeScene(&scene);
}

}  // namespace MeshGeometryTest_cpp
