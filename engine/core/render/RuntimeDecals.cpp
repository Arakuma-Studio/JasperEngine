// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "RuntimeDecals.h"

#include "Log.h"
#include "Scene.h"
#include "buffer/Attribute.h"
#include "component/DecalProjectorComponent.h"
#include "component/InstancedMeshComponent.h"
#include "component/MeshComponent.h"
#include "component/SpriteComponent.h"
#include "component/TerrainComponent.h"
#include "component/Transform.h"
#include "device/QualityResolver.h"
#include "jobs/JobSystem.h"
#include "math/AABB.h"
#include "math/Matrix4.h"
#include "math/Ray.h"
#include "math/Vector2.h"
#include "math/Vector4.h"
#include "model/ModelCpuData.h"
#include "object/DecalProjector.h"
#include "object/TerrainEdit.h"
#include "registry/PhysicsLayers.h"
#include "subsystem/MeshSystem.h"
#include "texture/Material.h"
#include "util/DecalGeometry.h"
#include "util/MeshTriangles.h"
#include "util/Signal.h"
#if JASPERENGINE_TERRAIN_WORLD
#include "subsystem/TerrainWorldRuntime.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace jasperengine;

namespace{

    // what a job clips: the receivers' triangles in world space, gathered on the main thread
    struct RuntimeDecalClip{
        DecalGeometry::Projector projector;
        struct Surface{
            std::vector<Vector3> vertices;
            std::vector<uint32_t> indices;
        };
        std::vector<Surface> surfaces;

        // the result, in the decal's local space (DecalGeometry's)
        DecalGeometry::Mesh mesh;
        std::vector<uint8_t> hit;       // per surface: it took triangles
        bool overflow = false;          // past RuntimeDecals::MAX_VERTICES
        std::atomic<bool> done{false};

        void run(){
            hit.assign(surfaces.size(), 0);
            for (size_t s = 0; s < surfaces.size(); s++){
                const size_t before = mesh.positions.size();
                DecalGeometry::appendSurface(projector, surfaces[s].vertices, surfaces[s].indices, mesh);
                hit[s] = mesh.positions.size() > before ? 1 : 0;
                if (mesh.positions.size() > RuntimeDecals::MAX_VERTICES){
                    overflow = true;
                    break;
                }
            }
            // the inputs are not needed past here
            surfaces = std::vector<Surface>();
            done.store(true, std::memory_order_release);
        }
    };

    // a receiver the decal lies on, as it was when its triangles were gathered (R41)
    struct RuntimeDecalReceiver{
        Entity entity = NULL_ENTITY;
        Matrix4 model;
        bool terrain = false;
        // a terrain's: the box's footprint in the terrain's local x and z
        float minX = 0.0f, minZ = 0.0f, maxX = 0.0f, maxZ = 0.0f;
    };

    struct RuntimeDecal{
        uint32_t handle = 0;
        size_t material = 0;
        Vector3 point;
        Vector3 normal;
        Vector3 size;
        Matrix4 model;          // the box: centred on point, +Z along the normal, unscaled
        double born = 0.0;
        float lifetime = 0.0f;
        float fade = 0.0f;
        bool permanent = false;
        float alpha = 1.0f;
        // candidates while the clip runs, then the receivers that took triangles
        std::vector<RuntimeDecalReceiver> receivers;
        std::shared_ptr<RuntimeDecalClip> clip;
        jobs::TaskRef task;
        // world space; indices from 0 within the decal
        std::vector<Vector3> positions;
        std::vector<Vector3> normals;
        std::vector<Vector2> uvs;
        std::vector<uint32_t> indices;

        bool pending() const { return clip != nullptr; }
    };

    // the dynamic mesh of one material's decals, on a system entity while it has any
    struct RuntimeDecalMaterial{
        std::string key;
        Material material;
        Entity entity = NULL_ENTITY;
        uint32_t vertexCapacity = 0;
        uint32_t indexCapacity = 0;
        bool dirty = false;
    };

    struct RuntimeDecalEdit{
        Entity terrain = NULL_ENTITY;
        terraincore::MapId map;
        terraincore::TexelRect rect;
    };

    struct RuntimeDecalScene{
        std::vector<RuntimeDecal> decals;            // in spawn order: the first is the oldest
        std::vector<RuntimeDecalMaterial> materials;
        uint64_t recycled = 0;
        uint32_t recycledThisFrame = 0;
        uint32_t recycledLastFrame = 0;
        uint32_t recyclingFrames = 0;
        // the scene's terrain edits since the last update (R41), heard only while a decal lies on a terrain
        Subscription terrainEdits;
        bool listening = false;
        std::vector<RuntimeDecalEdit> edits;
    };

    // main thread only, as the scenes are. Never destroyed: a scene deleted during static
    // destruction still finds them (Scene::~Scene calls forgetScene)
    std::map<Scene*, std::unique_ptr<RuntimeDecalScene>>& runtimeDecalScenes(){
        static auto* scenes = new std::map<Scene*, std::unique_ptr<RuntimeDecalScene>>();
        return *scenes;
    }

    std::unordered_map<uint32_t, Scene*>& runtimeDecalHandles(){
        static auto* handles = new std::unordered_map<uint32_t, Scene*>();
        return *handles;
    }

    uint32_t runtimeDecalNextHandle = 1;
    uint32_t runtimeDecalProjectMax = RuntimeDecals::DEFAULT_MAX_DECALS;

    RuntimeDecalScene* runtimeDecalSceneOf(Scene* scene){
        auto found = runtimeDecalScenes().find(scene);
        return found != runtimeDecalScenes().end() ? found->second.get() : nullptr;
    }

    std::string runtimeDecalKey(const std::string& path){
        std::string key = path;
        std::replace(key.begin(), key.end(), '\\', '/');
        while (key.compare(0, 2, "./") == 0)
            key.erase(0, 2);
        return key;
    }

    bool runtimeDecalIsMaterialAsset(const std::string& key){
        static const std::string extension = ".material";
        return key.size() > extension.size() && key.compare(key.size() - extension.size(), extension.size(), extension) == 0;
    }

    bool runtimeDecalFinite(const Vector3& v){
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    // the decal's box: +Z along the normal (it projects along -normal), x and y turned by rotation
    // about it; an upright image on a wall, north-up on a floor
    Matrix4 runtimeDecalModel(const Vector3& point, const Vector3& normal, float rotationDegrees){
        const Vector3 z = normal.normalized();
        const Vector3 up = std::fabs(z.y) < 0.999f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(0.0f, 0.0f, -1.0f);
        const Vector3 x = up.crossProduct(z).normalized();
        const Vector3 y = z.crossProduct(x);
        const float angle = rotationDegrees * 0.017453292519943295f;
        const float c = std::cos(angle), s = std::sin(angle);
        const Vector3 rx = x * c + y * s;
        const Vector3 ry = y * c - x * s;
        Matrix4 model;
        model.setColumn(0, Vector4(rx.x, rx.y, rx.z, 0.0f));
        model.setColumn(1, Vector4(ry.x, ry.y, ry.z, 0.0f));
        model.setColumn(2, Vector4(z.x, z.y, z.z, 0.0f));
        model.setColumn(3, Vector4(point.x, point.y, point.z, 1.0f));
        return model;
    }

    // every corner of inner's box inside outer's, 1 % tolerance (R37)
    bool runtimeDecalBoxInside(const RuntimeDecal& inner, const Matrix4& outerModel, const Vector3& outerSize){
        const Matrix4 toOuter = outerModel.inverse();
        for (int corner = 0; corner < 8; corner++){
            const Vector3 local((corner & 1 ? 0.5f : -0.5f) * inner.size.x, (corner & 2 ? 0.5f : -0.5f) * inner.size.y,
                                (corner & 4 ? 0.5f : -0.5f) * inner.size.z);
            const Vector3 p = toOuter * (inner.model * local);
            for (int k = 0; k < 3; k++){
                if (std::fabs(p[k]) > 0.5f * outerSize[k] * 1.01f)
                    return false;
            }
        }
        return true;
    }

    float runtimeDecalAlpha(const RuntimeDecal& decal, double now){
        if (decal.lifetime <= 0.0f || decal.fade <= 0.0f)
            return 1.0f;
        const double left = (double)decal.lifetime - (now - decal.born);
        return (float)std::clamp(left / (double)decal.fade, 0.0, 1.0);
    }

    // R34: an opaque, unskinned mesh of triangles of its own (the projector's rule), and none of
    // R42, R43; skinned is told apart for the refusal's reason
    enum class RuntimeDecalSurface { Yes, No, Skinned };

    RuntimeDecalSurface runtimeDecalSurfaceOf(Scene* scene, Entity entity, const MeshComponent& mesh){
        if (!mesh.enabled || mesh.numSubmeshes == 0 || mesh.voxelOwner != NULL_ENTITY || scene->isPooledSystemEntity(entity))
            return RuntimeDecalSurface::No;
        const Signature signature = scene->getSignature(entity);
        if (!signature.test(scene->getComponentId<Transform>()) || signature.test(scene->getComponentId<TerrainComponent>()) ||
                signature.test(scene->getComponentId<DecalProjectorComponent>()) ||
                signature.test(scene->getComponentId<InstancedMeshComponent>()) || signature.test(scene->getComponentId<SpriteComponent>()))
            return RuntimeDecalSurface::No;
        if (mesh.isTransparent() || !scene->isEntityActiveInHierarchy(entity))
            return RuntimeDecalSurface::No;
        if (mesh.bonesMatrix.stored() > 0)
            return RuntimeDecalSurface::Skinned;
        return RuntimeDecalSurface::Yes;
    }

    void runtimeDecalGatherMeshes(Scene* scene, const AABB& box, RuntimeDecalClip& clip, std::vector<RuntimeDecalReceiver>& receivers,
                                  bool& sawSkinned){
        auto meshes = scene->getComponentArray<MeshComponent>();
        for (size_t m = 0; m < meshes->size(); m++){
            const Entity entity = meshes->getEntity(m);
            MeshComponent& mesh = meshes->getComponentFromIndex(m);
            const RuntimeDecalSurface kind = runtimeDecalSurfaceOf(scene, entity, mesh);
            if (kind == RuntimeDecalSurface::No)
                continue;
            const Transform& transform = scene->getComponent<Transform>(entity);
            const AABB bounds = mesh.worldAABB.isNull() ? transform.modelMatrix * mesh.aabb : mesh.worldAABB;
            if (!bounds.intersects(box))
                continue;
            if (kind == RuntimeDecalSurface::Skinned){
                sawSkinned = true;
                continue;
            }
            // a model still loading has nothing to give yet
            if (MeshTriangles::isGeometryLoading(scene, entity))
                continue;
            // a player may have freed a cooked model's CPU bytes (Read/Write off): read them back,
            // and say how to keep them when the file cannot give them
            if (!ModelCpuData::ensure(mesh, "Decals.spawn")){
                Log::error("Decals.spawn: the mesh of '%s' has no CPU data to clip against; turn on Read/Write in its model's import settings",
                           scene->getEntityName(entity).c_str());
                continue;
            }
            RuntimeDecalClip::Surface surface;
            MeshTriangles::appendMeshTriangles(&mesh, transform.modelMatrix, surface.vertices, surface.indices);
            if (surface.indices.empty())
                continue;
            clip.surfaces.push_back(std::move(surface));
            RuntimeDecalReceiver receiver;
            receiver.entity = entity;
            receiver.model = transform.modelMatrix;
            receivers.push_back(receiver);
        }
    }

    // R34: each terrain's heightfield at its own resolution over the box's footprint, the cells
    // touching a hole left out; a Terrain World answers from its resident tiles only
    void runtimeDecalGatherTerrains(Scene* scene, const Matrix4& model, const Vector3& size, RuntimeDecalClip& clip,
                                    std::vector<RuntimeDecalReceiver>& receivers, bool& tooLarge){
        auto terrains = scene->getComponentArray<TerrainComponent>();
        for (size_t t = 0; t < terrains->size(); t++){
            const Entity entity = terrains->getEntity(t);
            TerrainComponent& terrain = terrains->getComponentFromIndex(t);
            Transform* transform = scene->findComponent<Transform>(entity);
            if (!terrain.enabled || !transform || !scene->isEntityActiveInHierarchy(entity) || !(terrain.terrainSize > 0.0f))
                continue;

            bool world = false;
            float spacing = 0.0f;
            int texels = 0;
#if JASPERENGINE_TERRAIN_WORLD
            if (terrain.world && terrain.world->started()){
                world = true;
                spacing = terrain.world->lattice().spacing;
            }
#endif
            if (!world){
                // the first reader of the pixels asks for them and keeps them, as raycastTerrain does
                if (!terrain.heightMap.empty() && !terrain.heightMap.isFramebuffer()){
                    terrain.heightMap.setReleaseDataAfterLoad(false);
                    terrain.heightMap.load();
                }
                prepareTerrainHoleMap(terrain);
                const terraincore::SurfaceView view = terrainSurfaceView(terrain);
                if (!terrain.heightMap.empty() && !view.pixels)
                    continue;
                texels = view.pixels ? std::max(2, view.width) : 64;
                spacing = terrain.terrainSize / (float)texels;
            }
            if (!(spacing > 0.0f))
                continue;

            // the box in the terrain's local space (a World only translates)
            const Matrix4 toLocal = world ? Matrix4::translateMatrix(Vector3(0.0f, 0.0f, 0.0f) - transform->worldPosition)
                                          : transform->modelMatrix.inverse();
            AABB local;
            local.setNull();
            for (int corner = 0; corner < 8; corner++){
                const Vector3 p((corner & 1 ? 0.5f : -0.5f) * size.x, (corner & 2 ? 0.5f : -0.5f) * size.y, (corner & 4 ? 0.5f : -0.5f) * size.z);
                local.merge(toLocal * (model * p));
            }
            // lattice nodes: a World's samples at multiples of its spacing, a map's texel centres
            const float origin = world ? 0.0f : -0.5f * terrain.terrainSize + 0.5f * spacing;
            int i0 = (int)std::floor((local.getMinimum().x - origin) / spacing);
            int i1 = (int)std::ceil((local.getMaximum().x - origin) / spacing);
            int j0 = (int)std::floor((local.getMinimum().z - origin) / spacing);
            int j1 = (int)std::ceil((local.getMaximum().z - origin) / spacing);
            if (!world){
                i0 = std::max(i0, 0);
                j0 = std::max(j0, 0);
                i1 = std::min(i1, texels - 1);
                j1 = std::min(j1, texels - 1);
            }
            if (i1 <= i0 || j1 <= j0)
                continue;
            // two triangles a cell, each clipped polygon its own vertices: past this the cap refuses it
            if ((int64_t)(i1 - i0) * (int64_t)(j1 - j0) > (int64_t)RuntimeDecals::MAX_VERTICES){
                tooLarge = true;
                continue;
            }

            const int columns = i1 - i0 + 1;
            const int rows = j1 - j0 + 1;
            RuntimeDecalClip::Surface surface;
            std::vector<uint8_t> missing((size_t)columns * (size_t)rows, 0);
            surface.vertices.reserve((size_t)columns * (size_t)rows);
            for (int j = 0; j < rows; j++){
                for (int i = 0; i < columns; i++){
                    const float x = origin + (float)(i0 + i) * spacing;
                    const float z = origin + (float)(j0 + j) * spacing;
                    const terraincore::SurfaceSample sample = querySurface(terrain, x, z);
                    const bool absent = world ? !sample.exact : (!sample.present && !terrain.heightMap.empty());
                    missing[(size_t)j * (size_t)columns + (size_t)i] = (sample.hole || absent) ? 1 : 0;
                    const Vector3 at(x, sample.height, z);
                    surface.vertices.push_back(world ? at + transform->worldPosition : transform->modelMatrix * at);
                }
            }
            for (int j = 0; j + 1 < rows; j++){
                for (int i = 0; i + 1 < columns; i++){
                    const uint32_t v00 = (uint32_t)(j * columns + i);
                    const uint32_t v10 = v00 + 1;
                    const uint32_t v01 = v00 + (uint32_t)columns;
                    const uint32_t v11 = v01 + 1;
                    if (missing[v00] || missing[v10] || missing[v01] || missing[v11])
                        continue;
                    // facing +Y: (v00, v01, v10) and (v10, v01, v11)
                    surface.indices.insert(surface.indices.end(), {v00, v01, v10, v10, v01, v11});
                }
            }
            if (surface.indices.empty())
                continue;
            clip.surfaces.push_back(std::move(surface));
            RuntimeDecalReceiver receiver;
            receiver.entity = entity;
            receiver.model = transform->modelMatrix;
            receiver.terrain = true;
            receiver.minX = local.getMinimum().x;
            receiver.minZ = local.getMinimum().z;
            receiver.maxX = local.getMaximum().x;
            receiver.maxZ = local.getMaximum().z;
            receivers.push_back(receiver);
        }
    }

    // a terrain edit's rectangle of texels in the terrain's local x and z, a texel wider each side
    bool runtimeDecalEditedArea(TerrainComponent& terrain, const RuntimeDecalEdit& edit, float& minX, float& minZ, float& maxX, float& maxZ){
        if (edit.rect.empty() || (edit.map.kind != terraincore::MapKind::Height && edit.map.kind != terraincore::MapKind::Hole))
            return false;
        float texel = 0.0f;
        float origin = 0.0f;
#if JASPERENGINE_TERRAIN_WORLD
        if (terrain.world && terrain.world->started()){
            const terraincore::WorldLattice& lattice = terrain.world->lattice();
            const int holeTexels = lattice.holeTexels > 0 ? lattice.holeTexels : lattice.tileQuads;
            texel = edit.map.kind == terraincore::MapKind::Hole ? lattice.tileSize() / (float)std::max(1, holeTexels) : lattice.spacing;
        }
#endif
        if (!(texel > 0.0f)){
            const terraincore::SurfaceView view = terrainSurfaceView(terrain);
            const int width = edit.map.kind == terraincore::MapKind::Hole ? view.holes.width : view.width;
            if (width <= 0)
                return false;
            texel = terrain.terrainSize / (float)width;
            origin = -0.5f * terrain.terrainSize;
        }
        minX = origin + (float)(edit.rect.x - 1) * texel;
        minZ = origin + (float)(edit.rect.y - 1) * texel;
        maxX = origin + (float)(edit.rect.right() + 1) * texel;
        maxZ = origin + (float)(edit.rect.bottom() + 1) * texel;
        return true;
    }

    void runtimeDecalRemoveAt(RuntimeDecalScene& state, size_t index){
        RuntimeDecal& decal = state.decals[index];
        if (!decal.pending())
            state.materials[decal.material].dirty = true;
        runtimeDecalHandles().erase(decal.handle);
        state.decals.erase(state.decals.begin() + (std::ptrdiff_t)index);
    }

    // R36: the oldest non-permanent decal goes; false when every one is permanent
    bool runtimeDecalRecycleOldest(RuntimeDecalScene& state){
        for (size_t i = 0; i < state.decals.size(); i++){
            if (!state.decals[i].permanent){
                runtimeDecalRemoveAt(state, i);
                state.recycled++;
                state.recycledThisFrame++;
                return true;
            }
        }
        return false;
    }

    void runtimeDecalListenToTerrain(Scene* scene, RuntimeDecalScene& state){
        if (state.listening)
            return;
        RuntimeDecalScene* target = &state;
        state.terrainEdits = TerrainEditEvents::subscribe(scene, [target](Entity terrain, terraincore::MapId map, terraincore::TexelRect rect){
            target->edits.push_back(RuntimeDecalEdit{terrain, map, rect});
        });
        state.listening = true;
    }

    // a finished clip into its decal: the receivers that took triangles and the world-space
    // geometry; false (the reason in error) when the decal cannot stand
    bool runtimeDecalTakeClip(Scene* scene, RuntimeDecalScene& state, RuntimeDecal& decal, std::string& error){
        std::shared_ptr<RuntimeDecalClip> clip = std::move(decal.clip);
        decal.task.reset();
        if (!clip || !clip->done.load(std::memory_order_acquire)){
            error = "its clip job did not run (the job system shut down)";
            return false;
        }
        if (clip->overflow){
            error = "it covers more than " + std::to_string(RuntimeDecals::MAX_VERTICES) +
                    " vertices of surfaces (make it smaller, or spawn it where the mesh is coarser)";
            return false;
        }
        if (clip->mesh.indices.empty()){
            error = "no surface in its box faces it (within its max angle)";
            return false;
        }
        std::vector<RuntimeDecalReceiver> kept;
        for (size_t s = 0; s < decal.receivers.size() && s < clip->hit.size(); s++){
            if (clip->hit[s])
                kept.push_back(decal.receivers[s]);
        }
        decal.receivers.swap(kept);
        for (const RuntimeDecalReceiver& receiver : decal.receivers){
            if (receiver.terrain)
                runtimeDecalListenToTerrain(scene, state);
        }
        const DecalGeometry::Mesh& mesh = clip->mesh;
        decal.positions.resize(mesh.positions.size());
        decal.normals.resize(mesh.normals.size());
        for (size_t v = 0; v < mesh.positions.size(); v++){
            decal.positions[v] = decal.model * mesh.positions[v];
            const Vector4 n = decal.model * Vector4(mesh.normals[v].x, mesh.normals[v].y, mesh.normals[v].z, 0.0f);
            decal.normals[v] = Vector3(n.x, n.y, n.z);
        }
        decal.uvs = mesh.uvs;
        decal.indices = mesh.indices;
        state.materials[decal.material].dirty = true;
        return true;
    }

    // takes the clips that came back (all of them, waiting, with wait)
    void runtimeDecalTakeResults(Scene* scene, RuntimeDecalScene& state, bool wait){
        for (size_t i = 0; i < state.decals.size();){
            RuntimeDecal& decal = state.decals[i];
            if (!decal.pending()){
                i++;
                continue;
            }
            if (decal.task.isValid() && !decal.task.isReady()){
                if (!wait){
                    i++;
                    continue;
                }
                decal.task.wait();
            }
            std::string error;
            if (runtimeDecalTakeClip(scene, state, decal, error)){
                i++;
            }else{
                Log::warn("Runtime decal %u is dropped: %s", decal.handle, error.c_str());
                runtimeDecalRemoveAt(state, i);
            }
        }
    }

    uint32_t runtimeDecalCapacity(uint32_t needed, uint32_t minimum){
        uint32_t capacity = minimum;
        while (capacity < needed)
            capacity *= 2;
        return capacity;
    }

    // D9: one material's mesh from its decals, rewritten in place while it fits its capacity (a
    // DYNAMIC buffer), made again larger past it; no decal left: its entity goes
    void runtimeDecalBuildMesh(Scene* scene, RuntimeDecalScene& state, size_t materialIndex){
        RuntimeDecalMaterial& record = state.materials[materialIndex];
        record.dirty = false;
        uint32_t vertices = 0, indices = 0;
        for (const RuntimeDecal& decal : state.decals){
            if (decal.material == materialIndex && !decal.pending()){
                vertices += (uint32_t)decal.positions.size();
                indices += (uint32_t)decal.indices.size();
            }
        }
        if (vertices == 0 || indices == 0){
            if (record.entity != NULL_ENTITY && scene->isEntityCreated(record.entity))
                scene->destroyEntity(record.entity);
            record.entity = NULL_ENTITY;
            record.vertexCapacity = 0;
            record.indexCapacity = 0;
            return;
        }
        if (record.entity == NULL_ENTITY || !scene->isEntityCreated(record.entity) || !scene->findComponent<MeshComponent>(record.entity)){
            record.entity = scene->createSystemEntity();
            scene->addComponent<Transform>(record.entity, Transform());
            scene->addComponent<MeshComponent>(record.entity, {});
            MeshComponent& mesh = scene->getComponent<MeshComponent>(record.entity);
            mesh.numSubmeshes = 1;
            mesh.submeshes[0].primitiveType = PrimitiveType::TRIANGLES;
            mesh.submeshes[0].material = record.material;
            // the projector's polygon offset: pulled towards the camera, never z-fighting
            mesh.submeshes[0].material.depthOffsetFactor = -RuntimeDecals::DEPTH_BIAS;
            mesh.submeshes[0].material.depthOffsetUnits = -RuntimeDecals::DEPTH_BIAS;
            mesh.castShadows = false;
            mesh.lodEnabled = false;
            record.vertexCapacity = 0;
            record.indexCapacity = 0;
        }
        MeshComponent& mesh = scene->getComponent<MeshComponent>(record.entity);
        const bool grow = vertices > record.vertexCapacity || indices > record.indexCapacity;
        if (grow){
            record.vertexCapacity = runtimeDecalCapacity(vertices, 256);
            record.indexCapacity = runtimeDecalCapacity(indices, 384);
        }

        mesh.buffer.clear();
        mesh.buffer.addAttribute(AttributeType::POSITION, 3);
        mesh.buffer.addAttribute(AttributeType::TEXCOORD1, 2);
        mesh.buffer.addAttribute(AttributeType::NORMAL, 3);
        mesh.buffer.addAttribute(AttributeType::COLOR, 4);
        mesh.buffer.setUsage(BufferUsage::DYNAMIC);
        mesh.indices.setUsage(BufferUsage::DYNAMIC);
        Attribute* attPosition = mesh.buffer.getAttribute(AttributeType::POSITION);
        Attribute* attTexcoord = mesh.buffer.getAttribute(AttributeType::TEXCOORD1);
        Attribute* attNormal = mesh.buffer.getAttribute(AttributeType::NORMAL);
        Attribute* attColor = mesh.buffer.getAttribute(AttributeType::COLOR);

        std::vector<uint32_t> meshIndices;
        meshIndices.reserve(record.indexCapacity);
        AABB bounds;
        bounds.setNull();
        Vector3 first;
        bool haveFirst = false;
        uint32_t base = 0;
        for (const RuntimeDecal& decal : state.decals){
            if (decal.material != materialIndex || decal.pending())
                continue;
            const Vector4 color(1.0f, 1.0f, 1.0f, decal.alpha);
            for (size_t v = 0; v < decal.positions.size(); v++){
                mesh.buffer.addVector3(attPosition, decal.positions[v]);
                mesh.buffer.addVector2(attTexcoord, decal.uvs[v]);
                mesh.buffer.addVector3(attNormal, decal.normals[v]);
                mesh.buffer.addVector4(attColor, color);
                bounds.merge(decal.positions[v]);
            }
            if (!haveFirst && !decal.positions.empty()){
                first = decal.positions[0];
                haveFirst = true;
            }
            for (uint32_t index : decal.indices)
                meshIndices.push_back(base + index);
            base += (uint32_t)decal.positions.size();
        }
        // the unused tail: copies of the first vertex (the bounds stay the decals'), and triangles
        // of no area on it, which the rasterizer drops
        for (uint32_t v = vertices; v < record.vertexCapacity; v++){
            mesh.buffer.addVector3(attPosition, first);
            mesh.buffer.addVector2(attTexcoord, Vector2(0.0f, 0.0f));
            mesh.buffer.addVector3(attNormal, Vector3(0.0f, 1.0f, 0.0f));
            mesh.buffer.addVector4(attColor, Vector4(1.0f, 1.0f, 1.0f, 0.0f));
        }
        meshIndices.resize(record.indexCapacity, 0u);
        mesh.vertexCount = record.vertexCapacity;

        // R35: 32-bit indices through the submesh's index range (as MeshSystem::createMesh's wide path)
        Attribute* attIndex = mesh.indices.getAttribute(AttributeType::INDEX);
        mesh.indices.setStride(sizeof(uint32_t));
        Attribute indexRange;
        indexRange.setBufferName("indices");
        indexRange.setDataType(AttributeDataType::UNSIGNED_INT);
        indexRange.setElements(1);
        indexRange.setCount((unsigned int)meshIndices.size());
        indexRange.setOffset(0);
        indexRange.setNormalized(false);
        mesh.submeshes[0].attributes[AttributeType::INDEX] = indexRange;
        mesh.indices.setValues(0, attIndex, (unsigned int)meshIndices.size(), (char*)meshIndices.data(), sizeof(uint32_t));
        mesh.indices.setRenderAttributes(false);

        mesh.verticesAABB = bounds;
        mesh.aabb = bounds;
        mesh.needUpdateAABB = true;
        mesh.pickGeometryHash = 0;
        if (mesh.loaded){
            // a GPU buffer keeps its size: in place while the capacity holds, made again past it
            if (grow)
                mesh.needReload = true;
            else
                mesh.needUpdateBuffer = true;
        }
    }

    size_t runtimeDecalMaterialIndex(RuntimeDecalScene& state, const std::string& key, const Material& material){
        for (size_t m = 0; m < state.materials.size(); m++){
            if (state.materials[m].key == key)
                return m;
        }
        RuntimeDecalMaterial record;
        record.key = key;
        record.material = material;
        state.materials.push_back(std::move(record));
        return state.materials.size() - 1;
    }

    bool runtimeDecalFail(std::string* error, const std::string& why){
        Log::warn("Decals.spawn: %s", why.c_str());
        if (error)
            *error = why;
        return false;
    }

    void runtimeDecalForgetIfEmpty(Scene* scene){
        RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
        if (!state || !state->decals.empty())
            return;
        for (const RuntimeDecalMaterial& record : state->materials){
            if (record.entity != NULL_ENTITY)
                return;
        }
        runtimeDecalScenes().erase(scene);
    }

}

uint32_t RuntimeDecals::spawn(Scene* scene, const DecalSpawn& spawn, std::string* error){
    if (!scene){
        runtimeDecalFail(error, "no scene to spawn the decal in");
        return 0;
    }
    const std::string key = runtimeDecalKey(spawn.material);
    if (key.empty()){
        runtimeDecalFail(error, "material is empty: give a .material path or a texture path");
        return 0;
    }
    if (!runtimeDecalFinite(spawn.point) || !runtimeDecalFinite(spawn.normal) || !(spawn.normal.squaredLength() > 1e-12f)){
        runtimeDecalFail(error, "point and normal must be finite, and the normal not zero");
        return 0;
    }
    for (int k = 0; k < 3; k++){
        if (!std::isfinite(spawn.size[k]) || !(spawn.size[k] > 0.0f)){
            runtimeDecalFail(error, "size must be above 0 and finite on every axis");
            return 0;
        }
    }
    if (!std::isfinite(spawn.rotation) || !std::isfinite(spawn.lifetime) || spawn.lifetime < 0.0f || !std::isfinite(spawn.fade) ||
            spawn.fade < 0.0f || !std::isfinite(spawn.maxAngle) || spawn.maxAngle < 0.0f || spawn.maxAngle > 90.0f){
        runtimeDecalFail(error, "rotation must be finite, lifetime and fade 0 or more, maxAngle 0 to 90");
        return 0;
    }

    // the material: a .material of the build (as Material.load), else a texture on the projector's look
    Material material;
    RuntimeDecalScene* existing = runtimeDecalSceneOf(scene);
    bool known = false;
    if (existing){
        for (const RuntimeDecalMaterial& record : existing->materials){
            if (record.key == key){
                material = record.material;
                known = true;
                break;
            }
        }
    }
    if (!known){
        if (runtimeDecalIsMaterialAsset(key)){
            if (!MeshSystem::findLinkedMaterial(key, material)){
                runtimeDecalFail(error, "'" + key + "' is on no mesh of the running scenes: only materials of the build can be used "
                                 "(put it on a mesh of the scene, a hidden template works), or pass a texture path");
                return 0;
            }
        }else{
            material = DecalProjector::defaultMaterial();
            material.baseColorTexture.setPath(key);
        }
    }

    const Matrix4 model = runtimeDecalModel(spawn.point, spawn.normal, spawn.rotation);
    auto clip = std::make_shared<RuntimeDecalClip>();
    clip->projector.model = model;
    clip->projector.size = spawn.size;
    clip->projector.maxAngle = spawn.maxAngle;
    clip->projector.surfaceOffset = SURFACE_OFFSET;

    // R33: the receivers' triangles in the box, gathered here; the clip runs on a job
    std::vector<RuntimeDecalReceiver> receivers;
    bool sawSkinned = false, tooLarge = false;
    const AABB box = DecalGeometry::worldBounds(model, spawn.size);
    runtimeDecalGatherMeshes(scene, box, *clip, receivers, sawSkinned);
    runtimeDecalGatherTerrains(scene, model, spawn.size, *clip, receivers, tooLarge);
    if (clip->surfaces.empty()){
        if (tooLarge)
            runtimeDecalFail(error, "it covers more than " + std::to_string(MAX_VERTICES) + " vertices of Terrain (make it smaller)");
        else if (sawSkinned)
            runtimeDecalFail(error, "only skinned meshes are in its box, and skinned meshes take no decal");
        else
            runtimeDecalFail(error, "nothing in its box can receive it (an opaque, unskinned mesh or a Terrain)");
        return 0;
    }

    auto& scenes = runtimeDecalScenes();
    std::unique_ptr<RuntimeDecalScene>& slot = scenes[scene];
    if (!slot)
        slot = std::make_unique<RuntimeDecalScene>();
    RuntimeDecalScene& state = *slot;
    const size_t materialIndex = runtimeDecalMaterialIndex(state, key, material);

    // R37: an older non-permanent decal of this material inside the new box, and smaller, goes
    const float area = spawn.size.x * spawn.size.y;
    for (size_t i = 0; i < state.decals.size();){
        const RuntimeDecal& older = state.decals[i];
        if (older.material == materialIndex && !older.permanent && older.size.x * older.size.y < area &&
                runtimeDecalBoxInside(older, model, spawn.size))
            runtimeDecalRemoveAt(state, i);
        else
            i++;
    }
    // R36: a full pool recycles its oldest non-permanent decal; all permanent refuses
    const uint32_t max = maxDecals();
    while (state.decals.size() >= max){
        if (!runtimeDecalRecycleOldest(state)){
            runtimeDecalFail(error, "the pool's " + std::to_string(state.decals.size()) +
                             " decals are all permanent (raise Max Decals, or spawn fewer permanent ones)");
            runtimeDecalForgetIfEmpty(scene);
            return 0;
        }
    }

    RuntimeDecal decal;
    decal.handle = runtimeDecalNextHandle++;
    if (runtimeDecalNextHandle == 0)
        runtimeDecalNextHandle = 1;
    decal.material = materialIndex;
    decal.point = spawn.point;
    decal.normal = spawn.normal.normalized();
    decal.size = spawn.size;
    decal.model = model;
    decal.born = scene->getSceneTime();
    decal.lifetime = spawn.lifetime;
    decal.fade = spawn.fade;
    decal.permanent = spawn.permanent;
    decal.receivers = std::move(receivers);
    decal.clip = clip;
    const uint32_t handle = decal.handle;

    // the same frame without a job system; else a worker clips it while the frame goes on
    const bool inlineClip = !jobs::hasSystem();
    if (inlineClip){
        clip->run();
    }else{
        // the job holds the clip: a decal removed (or a scene gone) meanwhile drops only its own reference
        decal.task = jobs::submit([clip](){ clip->run(); }, {jobs::Lane::Normal, jobs::GateClass::Default, "runtime-decal-clip"});
    }
    state.decals.push_back(std::move(decal));
    runtimeDecalHandles()[handle] = scene;

    if (inlineClip){
        std::string why;
        if (!runtimeDecalTakeClip(scene, state, state.decals.back(), why)){
            runtimeDecalRemoveAt(state, state.decals.size() - 1);
            runtimeDecalFail(error, why);
            runtimeDecalForgetIfEmpty(scene);
            return 0;
        }
    }
    return handle;
}

bool RuntimeDecals::remove(uint32_t handle){
    auto found = runtimeDecalHandles().find(handle);
    if (found == runtimeDecalHandles().end())
        return false;
    return remove(found->second, handle);
}

bool RuntimeDecals::remove(Scene* scene, uint32_t handle){
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    if (!state)
        return false;
    for (size_t i = 0; i < state->decals.size(); i++){
        if (state->decals[i].handle == handle){
            runtimeDecalRemoveAt(*state, i);
            return true;
        }
    }
    return false;
}

void RuntimeDecals::clear(Scene* scene){
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    if (!state)
        return;
    // at once, entities too: a paused scene (the editor's Stop) has no update to do it
    for (const RuntimeDecal& decal : state->decals)
        runtimeDecalHandles().erase(decal.handle);
    for (const RuntimeDecalMaterial& record : state->materials){
        if (record.entity != NULL_ENTITY && scene->isEntityCreated(record.entity))
            scene->destroyEntity(record.entity);
    }
    runtimeDecalScenes().erase(scene);
}

size_t RuntimeDecals::count(Scene* scene){
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    return state ? state->decals.size() : 0;
}

bool RuntimeDecals::isAlive(uint32_t handle){
    return runtimeDecalHandles().count(handle) > 0;
}

uint32_t RuntimeDecals::maxDecals(){
    return std::clamp(QualityResolver::maxDecals(runtimeDecalProjectMax), MIN_MAX_DECALS, MAX_MAX_DECALS);
}

void RuntimeDecals::setProjectMaxDecals(uint32_t max){
    runtimeDecalProjectMax = std::clamp(max, MIN_MAX_DECALS, MAX_MAX_DECALS);
}

uint32_t RuntimeDecals::getProjectMaxDecals(){
    return runtimeDecalProjectMax;
}

void RuntimeDecals::finishPending(Scene* scene){
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    if (!state)
        return;
    runtimeDecalTakeResults(scene, *state, true);
    for (size_t m = 0; m < state->materials.size(); m++){
        if (state->materials[m].dirty)
            runtimeDecalBuildMesh(scene, *state, m);
    }
    runtimeDecalForgetIfEmpty(scene);
}

void RuntimeDecals::update(Scene* scene){
    // R48: a scene without decals stops at this lookup
    if (runtimeDecalScenes().empty())
        return;
    RuntimeDecalScene* found = runtimeDecalSceneOf(scene);
    if (!found)
        return;
    RuntimeDecalScene& state = *found;
    const double now = scene->getSceneTime();

    runtimeDecalTakeResults(scene, state, false);

    // R41: an edit of a terrain's heights or holes removes the decals on the edited area
    if (!state.edits.empty()){
        std::vector<RuntimeDecalEdit> edits;
        edits.swap(state.edits);
        for (const RuntimeDecalEdit& edit : edits){
            TerrainComponent* terrain = scene->findComponent<TerrainComponent>(edit.terrain);
            float minX = 0.0f, minZ = 0.0f, maxX = 0.0f, maxZ = 0.0f;
            if (!terrain || !runtimeDecalEditedArea(*terrain, edit, minX, minZ, maxX, maxZ))
                continue;
            for (size_t i = 0; i < state.decals.size();){
                bool edited = false;
                for (const RuntimeDecalReceiver& receiver : state.decals[i].receivers){
                    edited = edited || (receiver.terrain && receiver.entity == edit.terrain && receiver.maxX >= minX && receiver.minX <= maxX &&
                                        receiver.maxZ >= minZ && receiver.minZ <= maxZ);
                }
                if (edited)
                    runtimeDecalRemoveAt(state, i);
                else
                    i++;
            }
        }
    }

    for (size_t i = 0; i < state.decals.size();){
        RuntimeDecal& decal = state.decals[i];
        // R38: past its lifetime it goes; in its last fade seconds its alpha falls
        bool remove = decal.lifetime > 0.0f && now - decal.born >= (double)decal.lifetime;
        // R41: a receiver that moved, turned off or went takes its decals with it (a pending decal's
        // candidates are checked when its clip comes back)
        if (!remove && !decal.pending()){
            for (const RuntimeDecalReceiver& receiver : decal.receivers){
                const Transform* transform = scene->isEntityCreated(receiver.entity) ? scene->findComponent<Transform>(receiver.entity) : nullptr;
                bool still = transform && transform->modelMatrix == receiver.model && scene->isEntityActiveInHierarchy(receiver.entity);
                if (still && receiver.terrain){
                    const TerrainComponent* terrain = scene->findComponent<TerrainComponent>(receiver.entity);
                    still = terrain && terrain->enabled;
                }else if (still){
                    const MeshComponent* mesh = scene->findComponent<MeshComponent>(receiver.entity);
                    still = mesh && mesh->enabled;
                }
                if (!still){
                    remove = true;
                    break;
                }
            }
        }
        if (remove){
            runtimeDecalRemoveAt(state, i);
            continue;
        }
        const float alpha = runtimeDecalAlpha(decal, now);
        if (alpha != decal.alpha){
            decal.alpha = alpha;
            if (!decal.pending())
                state.materials[decal.material].dirty = true;
        }
        i++;
    }

    // a lower Max Decals (a Device Tier, the project's setting) trims the oldest
    const uint32_t max = maxDecals();
    while (state.decals.size() > max && runtimeDecalRecycleOldest(state)){
    }

    // R44: the recycling of each frame
    state.recycledLastFrame = state.recycledThisFrame;
    state.recyclingFrames = state.recycledThisFrame > 0 ? state.recyclingFrames + 1 : 0;
    state.recycledThisFrame = 0;

    // D9: each changed material's mesh once a frame
    for (size_t m = 0; m < state.materials.size(); m++){
        if (state.materials[m].dirty)
            runtimeDecalBuildMesh(scene, state, m);
    }
    runtimeDecalForgetIfEmpty(scene);
}

void RuntimeDecals::forgetScene(Scene* scene){
    auto found = runtimeDecalScenes().find(scene);
    if (found == runtimeDecalScenes().end())
        return;
    for (const RuntimeDecal& decal : found->second->decals)
        runtimeDecalHandles().erase(decal.handle);
    // the pending clips finish on their own: their results are dropped with the jobs' references
    runtimeDecalScenes().erase(found);
}

std::vector<RuntimeDecalInfo> RuntimeDecals::list(Scene* scene){
    std::vector<RuntimeDecalInfo> out;
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    if (!state)
        return out;
    const double now = scene->getSceneTime();
    out.reserve(state->decals.size());
    for (const RuntimeDecal& decal : state->decals){
        RuntimeDecalInfo info;
        info.handle = decal.handle;
        info.material = state->materials[decal.material].key;
        info.point = decal.point;
        info.normal = decal.normal;
        info.size = decal.size;
        info.age = (float)std::max(0.0, now - decal.born);
        info.lifetime = decal.lifetime;
        info.fade = decal.fade;
        info.permanent = decal.permanent;
        info.pending = decal.pending();
        info.vertices = (uint32_t)decal.positions.size();
        out.push_back(std::move(info));
    }
    return out;
}

bool RuntimeDecals::getStats(Scene* scene, RuntimeDecalStats& out){
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    if (!state || state->decals.empty())
        return false;
    out = RuntimeDecalStats();
    out.max = maxDecals();
    out.used = (uint32_t)state->decals.size();
    out.recycled = state->recycled;
    out.recycledLastFrame = state->recycledLastFrame;
    out.recyclingFrames = state->recyclingFrames;
    for (size_t m = 0; m < state->materials.size(); m++){
        RuntimeDecalStats::Material row;
        row.material = state->materials[m].key;
        for (const RuntimeDecal& decal : state->decals){
            if (decal.material == m){
                row.count++;
                row.vertices += (uint32_t)decal.positions.size();
            }
        }
        if (row.count > 0)
            out.byMaterial.push_back(std::move(row));
    }
    return true;
}

Entity RuntimeDecals::getMeshEntity(Scene* scene, const std::string& material){
    RuntimeDecalScene* state = runtimeDecalSceneOf(scene);
    if (!state)
        return NULL_ENTITY;
    const std::string key = runtimeDecalKey(material);
    for (const RuntimeDecalMaterial& record : state->materials){
        if (record.key == key)
            return record.entity;
    }
    return NULL_ENTITY;
}

bool RuntimeDecals::raycast(Scene* scene, const Vector3& origin, const Vector3& direction, float maxDistance, Vector3& point, Vector3& normal){
    if (!scene || !runtimeDecalFinite(origin) || !runtimeDecalFinite(direction) || !(direction.squaredLength() > 1e-12f) || !(maxDistance > 0.0f))
        return false;
    const Vector3 unit = direction.normalized();
    float best = std::numeric_limits<float>::max();
    bool hit = false;
#ifdef JASPERENGINE_PHYSICS_3D
    // (a game built without 3D physics: Terrain only)
    const RayReturn body = Physics::raycast(scene, origin, unit, maxDistance);
    if (body.hit){
        best = body.distance;
        point = body.point;
        normal = body.normal;
        hit = true;
    }
#endif
    auto terrains = scene->getComponentArray<TerrainComponent>();
    for (size_t t = 0; t < terrains->size(); t++){
        const Entity entity = terrains->getEntity(t);
        TerrainComponent& terrain = terrains->getComponentFromIndex(t);
        const Transform* transform = scene->findComponent<Transform>(entity);
        if (!terrain.enabled || !transform || !scene->isEntityActiveInHierarchy(entity))
            continue;
        Vector3 at;
        if (!raycastTerrain(terrain, *transform, Ray(origin, unit * maxDistance), true, at))
            continue;
        const float distance = (at - origin).length();
        if (distance >= best)
            continue;
        bool world = false;
#if JASPERENGINE_TERRAIN_WORLD
        world = terrain.world && terrain.world->started();
#endif
        const Vector3 local = world ? at - transform->worldPosition : transform->modelMatrix.inverse() * at;
        const Vector3 up = querySurface(terrain, local.x, local.z).normal;
        if (world){
            normal = up;
        }else{
            const Vector4 n = transform->modelMatrix.inverse().transpose() * Vector4(up.x, up.y, up.z, 0.0f);
            normal = Vector3(n.x, n.y, n.z).normalized();
        }
        best = distance;
        point = at;
        hit = true;
    }
    return hit;
}
