// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Runtime decals (docs/specs/scene-rendering-controls.md AC15-AC17, AC21): the receivers (meshes,
// Terrain at its own resolution without its holes, never skinned meshes), the 1,024-vertex cap, the
// shared world-space mesh of a material on a system entity, the pool (recycling, all-permanent
// refusal, the Device Tier cap), overlap replacement, lifetime and fade, receivers that move or go
// and terrain edits, and the R49 bench. CPU only: transforms are resolved and MeshSystem updated by
// hand, scene time stepped with setSceneTime.

#include "Scene.h"
#include "System.h"
#include "component/MeshComponent.h"
#include "component/TerrainComponent.h"
#include "component/Transform.h"
#include "device/DeviceSettings.h"
#include "device/QualityResolver.h"
#include "math/Vector2.h"
#include "math/Vector4.h"
#include "object/TerrainEdit.h"
#include "render/Render.h"
#include "render/RuntimeDecals.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"
#include "terrain/TerrainHoles.h"
#include "texture/Material.h"
#include "texture/TextureData.h"
#include "util/DecalGeometry.h"
#include "util/MeshTriangles.h"
#include "support/AllocationCounter.h"

#include "LogCapture.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace RuntimeDecalsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    const char* const kDecalTexture = "decals/hole.png";
    const char* const kOtherTexture = "decals/scorch.png";

    constexpr int kTerrainSamples = 33;
    constexpr float kTerrainSize = 32.0f;
    constexpr float kTerrainMaxHeight = 8.0f;
    const float kTerrainSurface = kTerrainMaxHeight * 128.0f / 255.0f;

    // a scene of hand-placed receivers; the pool and the Device Tier go back to their defaults after
    struct DecalWorld{
        Scene scene;
        std::vector<uint8_t> heights;
        std::vector<uint8_t> holes;

        DecalWorld(){
            scene.setSceneTime(0.0);
        }
        ~DecalWorld(){
            RuntimeDecals::setProjectMaxDecals(RuntimeDecals::DEFAULT_MAX_DECALS);
            QualityResolver::reset();
        }

        Entity place(const Vector3& position){
            const Entity entity = scene.createEntity();
            scene.addComponent<Transform>(entity);
            Transform& transform = scene.getComponent<Transform>(entity);
            transform.position = position;
            transform.needUpdate = true;
            return entity;
        }

        Entity box(const Vector3& center, const Vector3& size){
            const Entity entity = place(center);
            scene.addComponent<MeshComponent>(entity);
            MeshSystem* meshes = scene.getSystem<MeshSystem>().get();
            MeshComponent& mesh = scene.getComponent<MeshComponent>(entity);
            meshes->createBox(mesh, size.x, size.y, size.z);
            meshes->calculateMeshAABB(mesh);
            return entity;
        }

        // the wall the mesh tests decal: its front face at z = -4.9, facing +Z
        Entity wall(){
            return box(Vector3(0.0f, 0.0f, -5.0f), Vector3(10.0f, 10.0f, 0.2f));
        }

        // a 32 m terrain, a texel a metre, flat at kTerrainSurface; holeTexels: a square of holes
        // over texels [10, 20) on both axes (local -5.8 .. 2.9 at their centres)
        Entity terrain(bool holeTexels){
            heights.assign((size_t)kTerrainSamples * kTerrainSamples, 128);
            holes.assign((size_t)kTerrainSamples * kTerrainSamples, terraincore::SOLID_VALUE);
            for (int y = 10; y < 20 && holeTexels; y++){
                for (int x = 10; x < 20; x++)
                    holes[(size_t)y * kTerrainSamples + x] = terraincore::HOLE_VALUE;
            }
            const Entity entity = place(Vector3(0.0f, 0.0f, 0.0f));
            TerrainComponent component;
            component.terrainSize = kTerrainSize;
            component.maxHeight = kTerrainMaxHeight;
            const std::string id = "runtime-decals-" + std::to_string(entity);
            component.heightMap.setData(id + "-height", TextureData(kTerrainSamples, kTerrainSamples, (unsigned int)heights.size(),
                                                                    ColorFormat::RED, 1, heights.data()));
            component.heightMap.setReleaseDataAfterLoad(false);
            if (holeTexels)
                component.holeMap.setData(id + "-holes", TextureData(kTerrainSamples, kTerrainSamples, (unsigned int)holes.size(),
                                                                     ColorFormat::RED, 1, holes.data()));
            scene.addComponent<TerrainComponent>(entity, component);
            return entity;
        }

        void resolve(){
            auto transforms = scene.getComponentArray<Transform>();
            RenderSystem* render = scene.getSystem<RenderSystem>().get();
            for (size_t i = 0; i < transforms->size(); i++){
                Transform& transform = transforms->getComponentFromIndex(i);
                transform.needUpdate = true;
                render->updateTransform(transform, transforms->getEntity(i));
            }
        }

        // a frame: transforms, then MeshSystem (RuntimeDecals::update)
        void frame(){
            resolve();
            scene.getSystem<MeshSystem>()->update(0.0);
        }

        uint32_t spawn(const Vector3& point, const Vector3& normal, float size, DecalSpawn options = DecalSpawn()){
            if (options.material.empty())
                options.material = kDecalTexture;
            options.point = point;
            options.normal = normal;
            options.size = Vector3(size, size, size);
            resolve();
            const uint32_t handle = RuntimeDecals::spawn(&scene, options);
            RuntimeDecals::finishPending(&scene);
            return handle;
        }

        uint32_t onWall(float x, float size, DecalSpawn options = DecalSpawn()){
            return spawn(Vector3(x, 0.0f, -4.9f), Vector3(0.0f, 0.0f, 1.0f), size, options);
        }

        RuntimeDecalInfo info(uint32_t handle){
            for (const RuntimeDecalInfo& decal : RuntimeDecals::list(&scene)){
                if (decal.handle == handle)
                    return decal;
            }
            return RuntimeDecalInfo();
        }

        MeshComponent* decalMesh(const std::string& material = kDecalTexture){
            const Entity entity = RuntimeDecals::getMeshEntity(&scene, material);
            return entity != NULL_ENTITY ? scene.findComponent<MeshComponent>(entity) : nullptr;
        }

        // the live vertices of a material's mesh (the rest is the capacity's tail)
        std::vector<Vector3> positions(const std::string& material = kDecalTexture){
            std::vector<Vector3> out;
            uint32_t vertices = 0;
            for (const RuntimeDecalInfo& decal : RuntimeDecals::list(&scene))
                vertices += decal.material == material ? decal.vertices : 0u;
            MeshComponent* mesh = decalMesh(material);
            if (!mesh)
                return out;
            for (uint32_t v = 0; v < vertices; v++)
                out.push_back(mesh->buffer.getVector3(AttributeType::POSITION, v));
            return out;
        }
    };

}

// R34, R35: a decal on a wall is that wall's face in the box, in world space a hair in front of
// it, in a dynamic 32-bit-indexed mesh on a system entity casting no shadow, pulled forward by the
// projector's polygon offset; nothing exists before the first decal
TEST(RuntimeDecals, MeshReceiverTakesTheDecal){
    DecalWorld world;
    world.wall();
    world.frame();
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 0u);
    EXPECT_EQ(RuntimeDecals::getMeshEntity(&world.scene, kDecalTexture), NULL_ENTITY) << "no decal: no entity";

    const uint32_t handle = world.onWall(0.0f, 1.0f);
    ASSERT_NE(handle, 0u);
    EXPECT_TRUE(RuntimeDecals::isAlive(handle));
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 1u);
    const RuntimeDecalInfo decal = world.info(handle);
    EXPECT_FALSE(decal.pending);
    EXPECT_GT(decal.vertices, 0u);
    EXPECT_LE(decal.vertices, RuntimeDecals::MAX_VERTICES);

    const Entity entity = RuntimeDecals::getMeshEntity(&world.scene, kDecalTexture);
    ASSERT_NE(entity, NULL_ENTITY);
    EXPECT_TRUE(world.scene.isPooledSystemEntity(entity)) << "never saved";
    MeshComponent* mesh = world.decalMesh();
    ASSERT_NE(mesh, nullptr);
    EXPECT_FALSE(mesh->castShadows);
    EXPECT_FLOAT_EQ(mesh->submeshes[0].material.depthOffsetFactor, -RuntimeDecals::DEPTH_BIAS);
    EXPECT_FLOAT_EQ(mesh->submeshes[0].material.depthOffsetUnits, -RuntimeDecals::DEPTH_BIAS);
    EXPECT_EQ(mesh->submeshes[0].material.alphaMode, MaterialAlphaMode::BLEND) << "a texture path takes the projector's look";
    EXPECT_EQ(mesh->buffer.getUsage(), BufferUsage::DYNAMIC);
    EXPECT_EQ(mesh->indices.getUsage(), BufferUsage::DYNAMIC);
    ASSERT_TRUE(mesh->submeshes[0].attributes.count(AttributeType::INDEX));
    EXPECT_EQ(mesh->submeshes[0].attributes[AttributeType::INDEX].getDataType(), AttributeDataType::UNSIGNED_INT);

    const std::vector<Vector3> points = world.positions();
    ASSERT_EQ(points.size(), (size_t)decal.vertices);
    for (const Vector3& p : points){
        EXPECT_NEAR(p.z, -4.9f + RuntimeDecals::SURFACE_OFFSET, 1e-4f) << "on the wall's face, lifted off it";
        EXPECT_LE(std::fabs(p.x), 0.5f + 1e-4f);
        EXPECT_LE(std::fabs(p.y), 0.5f + 1e-4f);
    }
    EXPECT_FLOAT_EQ(mesh->buffer.getVector4(AttributeType::COLOR, 0).w, 1.0f);

    EXPECT_TRUE(RuntimeDecals::remove(handle));
    EXPECT_FALSE(RuntimeDecals::remove(handle));
    EXPECT_FALSE(RuntimeDecals::isAlive(handle));
    world.frame();
    EXPECT_EQ(RuntimeDecals::getMeshEntity(&world.scene, kDecalTexture), NULL_ENTITY) << "the last decal gone: its entity too";
    EXPECT_NO_ENGINE_ERRORS();
}

// R34: Terrain at its own resolution (a lattice node a texel), the cells touching a hole left out
TEST(RuntimeDecals, TerrainLatticeLeavesHolesOut){
    DecalWorld world;
    world.terrain(true);
    world.frame();
    const Vector3 up(0.0f, 1.0f, 0.0f);

    const uint32_t solid = world.spawn(Vector3(8.0f, kTerrainSurface, 8.0f), up, 2.0f);
    ASSERT_NE(solid, 0u);
    const RuntimeDecalInfo whole = world.info(solid);
    EXPECT_GT(whole.vertices, 0u);
    for (const Vector3& p : world.positions())
        EXPECT_NEAR(p.y, kTerrainSurface + RuntimeDecals::SURFACE_OFFSET, 1e-3f) << "on the heightfield";

    // wholly over the holes: nothing receives it
    LogCapture log;
    EXPECT_EQ(world.spawn(Vector3(-1.5f, kTerrainSurface, -1.5f), up, 2.0f), 0u);
    EXPECT_GE(log.count(D_LOG_WARN, "nothing in its box"), 1u);

    // over the holes' edge (the last hole texel's centre at x 2.91, the first solid one's at 3.88):
    // only the solid side's cells take it
    RuntimeDecals::clear(&world.scene);
    const uint32_t edge = world.spawn(Vector3(3.4f, kTerrainSurface, -1.5f), up, 2.0f);
    ASSERT_NE(edge, 0u);
    const RuntimeDecalInfo half = world.info(edge);
    EXPECT_GT(half.vertices, 0u);
    EXPECT_LT(half.vertices, whole.vertices) << "the hole's side took nothing";
    const float firstSolidNode = (20.5f / (float)kTerrainSamples) * kTerrainSize - 0.5f * kTerrainSize;
    for (const Vector3& p : world.positions())
        EXPECT_GE(p.x, firstSolidNode - 1e-3f) << "no triangle over a hole";
}

// R42: over skinned meshes only, the spawn returns nothing and says why
TEST(RuntimeDecals, SkinnedOnlyIsRefused){
    DecalWorld world;
    const Entity body = world.box(Vector3(0.0f, 0.0f, -5.0f), Vector3(2.0f, 2.0f, 0.2f));
    world.scene.getComponent<MeshComponent>(body).bonesMatrix.resize(1);
    world.frame();
    LogCapture log;
    EXPECT_EQ(world.onWall(0.0f, 0.5f), 0u);
    EXPECT_GE(log.count(D_LOG_WARN, "skinned"), 1u);
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 0u);
}

// R33: a clip past 1,024 vertices is refused with a warning (a 64 x 64 quad grid under a 2 m decal)
TEST(RuntimeDecals, VertexCapRefusesADenseSurface){
    DecalWorld world;
    const Entity floor = world.place(Vector3(0.0f, 0.0f, 0.0f));
    world.scene.addComponent<MeshComponent>(floor);
    std::vector<Vector3> positions;
    std::vector<uint32_t> indices;
    const int quads = 64;
    for (int j = 0; j <= quads; j++){
        for (int i = 0; i <= quads; i++)
            positions.push_back(Vector3(-1.0f + 2.0f * (float)i / quads, 0.0f, -1.0f + 2.0f * (float)j / quads));
    }
    for (int j = 0; j < quads; j++){
        for (int i = 0; i < quads; i++){
            const uint32_t a = (uint32_t)(j * (quads + 1) + i);
            const uint32_t b = a + 1, c = a + (uint32_t)(quads + 1), d = c + 1;
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
    }
    std::string error;
    MeshSystem* meshes = world.scene.getSystem<MeshSystem>().get();
    ASSERT_TRUE(meshes->createMesh(world.scene.getComponent<MeshComponent>(floor), positions, {}, {}, {}, indices, false, error)) << error;
    world.frame();
    LogCapture log;
    const uint32_t handle = world.spawn(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 2.0f);
    // refused at once without a job system, else dropped when its clip comes back
    EXPECT_FALSE(handle != 0 && RuntimeDecals::isAlive(handle));
    EXPECT_GE(log.count(D_LOG_WARN, "1024"), 1u);
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 0u);
    // a small one on the same grid stands
    EXPECT_NE(world.spawn(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 0.2f), 0u);
}

// R36: a full pool recycles its oldest non-permanent decal, counted for get_render_stats
TEST(RuntimeDecals, FullPoolRecyclesTheOldest){
    DecalWorld world;
    world.wall();
    world.frame();
    RuntimeDecals::setProjectMaxDecals(3);
    EXPECT_EQ(RuntimeDecals::maxDecals(), 3u);
    DecalSpawn permanent;
    permanent.permanent = true;
    const uint32_t kept = world.onWall(-4.0f, 0.5f, permanent);
    std::vector<uint32_t> handles;
    for (float x : {-2.0f, 0.0f, 2.0f})
        handles.push_back(world.onWall(x, 0.5f));
    ASSERT_EQ(handles.size(), 3u);
    EXPECT_TRUE(RuntimeDecals::isAlive(kept)) << "the oldest, but permanent";
    EXPECT_FALSE(RuntimeDecals::isAlive(handles[0])) << "the oldest non-permanent one went";
    EXPECT_TRUE(RuntimeDecals::isAlive(handles[1]));
    EXPECT_TRUE(RuntimeDecals::isAlive(handles[2]));
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 3u);
    world.frame();
    RuntimeDecalStats stats;
    ASSERT_TRUE(RuntimeDecals::getStats(&world.scene, stats));
    EXPECT_EQ(stats.max, 3u);
    EXPECT_EQ(stats.used, 3u);
    EXPECT_EQ(stats.recycled, 1u);
    EXPECT_EQ(stats.recycledLastFrame, 1u);
    EXPECT_EQ(stats.recyclingFrames, 1u);
    ASSERT_EQ(stats.byMaterial.size(), 1u);
    EXPECT_EQ(stats.byMaterial[0].count, 3u);
    world.frame();
    ASSERT_TRUE(RuntimeDecals::getStats(&world.scene, stats));
    EXPECT_EQ(stats.recycledLastFrame, 0u);
    EXPECT_EQ(stats.recyclingFrames, 0u);
}

// R36: when every decal is permanent the spawn is refused and nothing goes
TEST(RuntimeDecals, AllPermanentPoolRefuses){
    DecalWorld world;
    world.wall();
    world.frame();
    RuntimeDecals::setProjectMaxDecals(2);
    DecalSpawn permanent;
    permanent.permanent = true;
    const uint32_t a = world.onWall(-2.0f, 0.5f, permanent);
    const uint32_t b = world.onWall(2.0f, 0.5f, permanent);
    LogCapture log;
    EXPECT_EQ(world.onWall(0.0f, 0.5f), 0u);
    EXPECT_GE(log.count(D_LOG_WARN, "permanent"), 1u);
    EXPECT_TRUE(RuntimeDecals::isAlive(a));
    EXPECT_TRUE(RuntimeDecals::isAlive(b));
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 2u);
}

// R37: a decal replaces each older non-permanent one of its material inside its box and smaller
TEST(RuntimeDecals, LargerDecalReplacesTheSmallerInside){
    DecalWorld world;
    world.wall();
    world.frame();
    DecalSpawn other;
    other.material = kOtherTexture;
    DecalSpawn permanent;
    permanent.permanent = true;
    const uint32_t small = world.onWall(0.0f, 0.5f);
    const uint32_t otherMaterial = world.onWall(0.0f, 0.5f, other);
    const uint32_t kept = world.onWall(0.1f, 0.4f, permanent);
    const uint32_t outside = world.onWall(2.0f, 0.5f);
    const uint32_t big = world.onWall(0.0f, 1.0f);
    ASSERT_NE(big, 0u);
    EXPECT_FALSE(RuntimeDecals::isAlive(small)) << "inside and smaller: replaced";
    EXPECT_TRUE(RuntimeDecals::isAlive(otherMaterial)) << "another material stays";
    EXPECT_TRUE(RuntimeDecals::isAlive(kept)) << "a permanent one stays";
    EXPECT_TRUE(RuntimeDecals::isAlive(outside)) << "outside the new box";
    // a smaller decal inside a larger older one replaces nothing
    const uint32_t inner = world.onWall(0.0f, 0.3f);
    EXPECT_TRUE(RuntimeDecals::isAlive(big));
    EXPECT_TRUE(RuntimeDecals::isAlive(inner));
    EXPECT_NE(RuntimeDecals::getMeshEntity(&world.scene, kOtherTexture), RuntimeDecals::getMeshEntity(&world.scene, kDecalTexture))
        << "a mesh per material";
}

// R38: in its last fade seconds a decal's vertex alpha falls linearly; past its lifetime it goes
TEST(RuntimeDecals, LifetimeFadesThenRemoves){
    DecalWorld world;
    world.wall();
    world.frame();
    DecalSpawn timed;
    timed.lifetime = 2.0f;
    timed.fade = 1.0f;
    const uint32_t handle = world.onWall(0.0f, 0.5f, timed);
    ASSERT_NE(handle, 0u);
    const uint32_t lasting = world.onWall(2.0f, 0.5f);
    auto alphaAt = [&](double seconds){
        world.scene.setSceneTime(seconds);
        world.frame();
        MeshComponent* mesh = world.decalMesh();
        return mesh ? mesh->buffer.getVector4(AttributeType::COLOR, 0).w : -1.0f;
    };
    EXPECT_FLOAT_EQ(alphaAt(0.5), 1.0f) << "before the fade";
    EXPECT_NEAR(alphaAt(1.5), 0.5f, 1e-4f) << "half way through the fade";
    EXPECT_NEAR(alphaAt(1.9), 0.1f, 1e-4f);
    world.scene.setSceneTime(2.0);
    world.frame();
    EXPECT_FALSE(RuntimeDecals::isAlive(handle)) << "past its lifetime";
    EXPECT_TRUE(RuntimeDecals::isAlive(lasting)) << "lifetime 0 stays";
    EXPECT_FLOAT_EQ(world.decalMesh()->buffer.getVector4(AttributeType::COLOR, 0).w, 1.0f);
}

// R36: the Device Tier's max_decals caps Max Decals (64 on Low by default)
TEST(RuntimeDecals, TierCapsMaxDecals){
    DecalWorld world;
    world.wall();
    world.frame();
    const DeviceSettings defaults;
    ASSERT_TRUE(defaults.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).get(DeviceOverride::MaxDecals).has_value());
    EXPECT_FLOAT_EQ(*defaults.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).get(DeviceOverride::MaxDecals), 64.0f);
    EXPECT_FALSE(defaults.tier(DevicePlatformGroup::Desktop, DeviceTier::High).get(DeviceOverride::MaxDecals).has_value());
    EXPECT_STREQ(DeviceOverrides::info(DeviceOverride::MaxDecals).key, "max_decals");

    EXPECT_EQ(RuntimeDecals::maxDecals(), RuntimeDecals::DEFAULT_MAX_DECALS) << "no tier: the project's";
    DeviceSettings settings;
    settings.tier(DevicePlatformGroup::Desktop, DeviceTier::Low).set(DeviceOverride::MaxDecals, 2.0f);
    QualityResolver::setSettings(settings);
    QualityResolver::setPlatformGroup(DevicePlatformGroup::Desktop);
    QualityResolver::setTier(DeviceTier::Low);
    EXPECT_EQ(RuntimeDecals::maxDecals(), 2u);
    RuntimeDecals::setProjectMaxDecals(1);
    EXPECT_EQ(RuntimeDecals::maxDecals(), 1u) << "a cap never raises the project's value";
    RuntimeDecals::setProjectMaxDecals(RuntimeDecals::DEFAULT_MAX_DECALS);
    for (float x : {-2.0f, 0.0f, 2.0f})
        world.onWall(x, 0.5f);
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 2u);
}

// R41: a receiver that moves, turns off or goes takes its decals with it on the next frame
TEST(RuntimeDecals, MovingReceiverDropsItsDecals){
    DecalWorld world;
    const Entity moving = world.box(Vector3(-3.0f, 0.0f, -5.0f), Vector3(2.0f, 2.0f, 0.2f));
    const Entity hidden = world.box(Vector3(0.0f, 0.0f, -5.0f), Vector3(2.0f, 2.0f, 0.2f));
    const Entity destroyed = world.box(Vector3(3.0f, 0.0f, -5.0f), Vector3(2.0f, 2.0f, 0.2f));
    const Entity still = world.box(Vector3(6.0f, 0.0f, -5.0f), Vector3(2.0f, 2.0f, 0.2f));
    (void)still;
    world.frame();
    const uint32_t onMoving = world.onWall(-3.0f, 0.5f);
    const uint32_t onHidden = world.onWall(0.0f, 0.5f);
    const uint32_t onDestroyed = world.onWall(3.0f, 0.5f);
    const uint32_t onStill = world.onWall(6.0f, 0.5f);
    world.frame();
    world.frame();
    for (uint32_t handle : {onMoving, onHidden, onDestroyed, onStill})
        ASSERT_TRUE(RuntimeDecals::isAlive(handle)) << "nothing moved yet";

    Transform& transform = world.scene.getComponent<Transform>(moving);
    transform.position = Vector3(-3.0f, 0.5f, -5.0f);
    transform.needUpdate = true;
    world.scene.setEntityActive(hidden, false);
    world.scene.destroyEntity(destroyed);
    world.frame();
    EXPECT_FALSE(RuntimeDecals::isAlive(onMoving)) << "its wall moved";
    EXPECT_FALSE(RuntimeDecals::isAlive(onHidden)) << "its wall was deactivated";
    EXPECT_FALSE(RuntimeDecals::isAlive(onDestroyed)) << "its wall was destroyed";
    EXPECT_TRUE(RuntimeDecals::isAlive(onStill));
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 1u);
}

// R41: an edit of a terrain's heights removes the decals on the edited area, not the others
TEST(RuntimeDecals, TerrainEditDropsDecals){
    DecalWorld world;
    const Entity ground = world.terrain(false);
    world.frame();
    const Vector3 up(0.0f, 1.0f, 0.0f);
    const uint32_t edited = world.spawn(Vector3(8.0f, kTerrainSurface, 8.0f), up, 1.0f);
    const uint32_t untouched = world.spawn(Vector3(-8.0f, kTerrainSurface, -8.0f), up, 1.0f);
    ASSERT_NE(edited, 0u);
    ASSERT_NE(untouched, 0u);
    world.frame();
    // texels 23..25 a side: local 7.8 .. 9.7 around (8, 8)
    TerrainEditEvents::publish(&world.scene, ground, terraincore::MapId{terraincore::MapKind::Height, 0}, terraincore::TexelRect{23, 23, 3, 3});
    world.frame();
    world.frame();
    EXPECT_FALSE(RuntimeDecals::isAlive(edited)) << "on the edited heights";
    EXPECT_TRUE(RuntimeDecals::isAlive(untouched)) << "elsewhere on the terrain";
    // a blend (paint) edit moves no surface
    TerrainEditEvents::publish(&world.scene, ground, terraincore::MapId{terraincore::MapKind::Blend, 0}, terraincore::TexelRect{0, 0, 33, 33});
    world.frame();
    world.frame();
    EXPECT_TRUE(RuntimeDecals::isAlive(untouched));
}

// R39: clear drops every decal of the scene; another scene keeps its own
TEST(RuntimeDecals, ClearDropsTheScenesDecals){
    DecalWorld world;
    DecalWorld other;
    world.wall();
    other.wall();
    world.frame();
    other.frame();
    const uint32_t mine = world.onWall(0.0f, 0.5f);
    const uint32_t theirs = other.onWall(0.0f, 0.5f);
    RuntimeDecals::clear(&world.scene);
    EXPECT_EQ(RuntimeDecals::count(&world.scene), 0u);
    EXPECT_FALSE(RuntimeDecals::isAlive(mine));
    EXPECT_TRUE(RuntimeDecals::isAlive(theirs));
    EXPECT_EQ(RuntimeDecals::count(&other.scene), 1u);
}

// R49, AC21: the main thread's gather (a 1 m decal over a 10,000-triangle mesh and a terrain) and
// the clip a worker runs. Budgets (0.5 ms gather, 2 ms clip) enforced where perfSlack() asks
TEST(RuntimeDecals, Bench){
    DecalWorld world;
    world.terrain(false);
    const Entity floor = world.place(Vector3(0.0f, kTerrainSurface, 0.0f));
    world.scene.addComponent<MeshComponent>(floor);
    std::vector<Vector3> positions;
    std::vector<uint32_t> indices;
    const int columns = 100, rows = 50;   // 10,000 triangles over 20 x 10 m
    for (int j = 0; j <= rows; j++){
        for (int i = 0; i <= columns; i++)
            positions.push_back(Vector3(-10.0f + 20.0f * (float)i / columns, 0.0f, -5.0f + 10.0f * (float)j / rows));
    }
    for (int j = 0; j < rows; j++){
        for (int i = 0; i < columns; i++){
            const uint32_t a = (uint32_t)(j * (columns + 1) + i);
            const uint32_t b = a + 1, c = a + (uint32_t)(columns + 1), d = c + 1;
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
    }
    std::string error;
    MeshSystem* meshes = world.scene.getSystem<MeshSystem>().get();
    MeshComponent& mesh = world.scene.getComponent<MeshComponent>(floor);
    ASSERT_TRUE(meshes->createMesh(mesh, positions, {}, {}, {}, indices, false, error)) << error;
    world.frame();

    const int runs = 50;
    double gatherMs = 0.0;
    for (int r = 0; r < runs; r++){
        DecalSpawn spawn;
        spawn.material = kDecalTexture;
        spawn.point = Vector3(-8.0f + 0.3f * (float)r, kTerrainSurface, 0.0f);
        spawn.size = Vector3(1.0f, 1.0f, 1.0f);
        const auto start = std::chrono::steady_clock::now();
        const uint32_t handle = RuntimeDecals::spawn(&world.scene, spawn);
        gatherMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        ASSERT_NE(handle, 0u);
        RuntimeDecals::finishPending(&world.scene);
    }
    gatherMs /= runs;

    // the clip alone, as the job runs it: the mesh's triangles under a 1 m box
    std::vector<Vector3> vertices;
    std::vector<uint32_t> triangles;
    MeshTriangles::appendMeshTriangles(&mesh, world.scene.getComponent<Transform>(floor).modelMatrix, vertices, triangles);
    DecalGeometry::Projector projector;
    projector.model.setColumn(0, Vector4(1.0f, 0.0f, 0.0f, 0.0f));
    projector.model.setColumn(1, Vector4(0.0f, 0.0f, -1.0f, 0.0f));
    projector.model.setColumn(2, Vector4(0.0f, 1.0f, 0.0f, 0.0f));
    projector.model.setColumn(3, Vector4(0.0f, kTerrainSurface, 0.0f, 1.0f));
    double clipMs = 0.0;
    size_t clipped = 0;
    for (int r = 0; r < runs; r++){
        DecalGeometry::Mesh out;
        const auto start = std::chrono::steady_clock::now();
        DecalGeometry::appendSurface(projector, vertices, triangles, out);
        clipMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        clipped = out.positions.size();
    }
    clipMs /= runs;
    EXPECT_GT(clipped, 0u);
    std::printf("[bench] RuntimeDecals 1 m decal over a 10,000-triangle mesh and a terrain: gather %.3f ms on the main thread "
                "(budget 0.5), clip %.3f ms (budget 2; %zu vertices)\n", gatherMs, clipMs, clipped);
#ifdef NDEBUG
    if (const double slack = testsupport::perfSlack(); slack > 0.0){
        EXPECT_LT(gatherMs, 0.5 * slack);
        EXPECT_LT(clipMs, 2.0 * slack);
    }
#endif
}

}  // namespace RuntimeDecalsTest_cpp
