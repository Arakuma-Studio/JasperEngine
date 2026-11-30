// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "lighting/LightBakeCollector.h"

#include "Project.h"
#include "Scene.h"
#include "lighting/LightingTransforms.h"
#include "buffer/Buffer.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "component/ModelComponent.h"
#include "io/Data.h"
#include "lighting/LightModeRules.h"
#include "lighting/LightmapUvCheck.h"
#include "model/ModelCookQueue.h"
#include "model/ModelCooker.h"
#include "model/ModelCpuData.h"
#include "subsystem/VertexColorSceneDetail.h"
#include "texture/Material.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"
#include "tiny_gltf.h"
#include "util/ContentHash.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <type_traits>
#include <unordered_map>

namespace jasperengine::editor {

    namespace {

        namespace lbcVc = jasperengine::vertexcolor::detail;

        // findComponent on a const scene (the cook's provider hands one): the arrays' own lookup
        template<class T>
        T* lbcFind(const Scene& scene, Entity entity){
            return scene.getComponentArray<T>()->findComponent(entity);
        }

        // bytes hashed in a fixed order: scalars only, so no padding enters
        struct LbcHash {
            uint64_t h;
            explicit LbcHash(uint64_t seed): h(seed) {}
            template<class T>
            void put(const T& value){
                static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "scalars only");
                h = hashContent64(&value, sizeof(T), h);
            }
            void bytes(const void* data, size_t size){ h = hashContent64(data, size, h); }
        };

        uint64_t lbcMix(uint64_t h, uint64_t v){
            return h ^ (v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2));
        }

        void lbcMatrix(const Scene& scene, Entity entity, float out[16]){
            Matrix4 matrix;
            lightingtransform::modelMatrix(scene, entity, matrix);
            std::memcpy(out, (const float*)matrix, sizeof(float) * 16);
        }

        // MaterialAlphaMode resolved as the renderer resolves AUTO (RenderSystem's usesAlphaBlend
        // and usesAlphaMask): blended first, then alpha tested
        LightBakeAlphaMode lbcAlphaMode(const Submesh& submesh){
            const Material& material = submesh.material;
            if (material.alphaMode == MaterialAlphaMode::BLEND ||
                    (material.alphaMode == MaterialAlphaMode::AUTO &&
                     (material.baseColorTexture.isTransparent() || material.baseColorFactor.w != 1.0f))){
                return LightBakeAlphaMode::BLEND;
            }
            if (material.alphaMode == MaterialAlphaMode::MASK || (material.alphaMode == MaterialAlphaMode::AUTO && submesh.textureShadow)){
                return LightBakeAlphaMode::MASK;
            }
            return LightBakeAlphaMode::SOLID;
        }

        void lbcHashBuffer(LbcHash& hash, const Buffer& buffer){
            hash.put((uint64_t)buffer.getSize());
            hash.put((uint64_t)buffer.getCount());
            hash.put((uint64_t)buffer.getStride());
            if (buffer.getData() && !buffer.isDataReleased()) hash.bytes(buffer.getData(), buffer.getSize());
            for (const auto& [type, attribute] : buffer.getAttributes()){
                hash.put((int)type);
                hash.put((uint64_t)attribute.getOffset());
                hash.put((int)attribute.getDataType());
                hash.put(attribute.getElements());
                hash.put(attribute.getNormalized());
            }
        }

        // The bytes of a mesh's geometry as a hash that does not change across sessions (R30's mesh
        // and lightmap UV revisions: a reimport, a rebuilt primitive or new second UV set changes
        // them). Read once per loaded geometry: vertexcolor::detail::geometryStamp names it
        // without reading the bytes of a model, so a check after the first costs a map lookup.
        uint64_t lbcGeometryContent(const MeshComponent& mesh){
            uint64_t stamp = lbcMix(0x4C42u, mesh.numSubmeshes);
            for (unsigned int s = 0; s < mesh.numSubmeshes; s++) stamp = lbcMix(stamp, lbcVc::geometryStamp(mesh, s));
            static std::unordered_map<uint64_t, uint64_t> cache;
            const auto found = cache.find(stamp);
            if (found != cache.end()) return found->second;

            ModelCpuData::ensure(mesh, "light bake");
            LbcHash hash(0x47454F4Du);
            hash.put(mesh.numSubmeshes);
            lbcHashBuffer(hash, mesh.buffer);
            lbcHashBuffer(hash, mesh.indices);
            hash.put(mesh.numExternalBuffers);
            for (unsigned int i = 0; i < mesh.numExternalBuffers; i++){
                const std::string& name = mesh.eBuffers[i].getName();
                hash.bytes(name.data(), name.size());
                lbcHashBuffer(hash, mesh.eBuffers[i]);
            }
            for (unsigned int s = 0; s < mesh.numSubmeshes; s++){
                const Submesh& submesh = mesh.submeshes[s];
                hash.put((int)submesh.primitiveType);
                for (const auto& [type, attribute] : submesh.attributes){
                    hash.put((int)type);
                    const std::string& name = attribute.getBufferName();
                    hash.bytes(name.data(), name.size());
                    hash.put((uint64_t)attribute.getOffset());
                    hash.put(attribute.getCount());
                    hash.put((int)attribute.getDataType());
                    hash.put(attribute.getElements());
                    hash.put(attribute.getNormalized());
                }
            }
            // a bound against a long session of reloads: what is dropped is read again when asked
            if (cache.size() > 8192) cache.clear();
            cache.emplace(stamp, hash.h);
            return hash.h;
        }

        float lbcSrgbToLinear(uint8_t value){
            static const auto table = [](){
                std::array<float, 256> t{};
                for (int i = 0; i < 256; i++){
                    const float c = (float)i / 255.0f;
                    t[(size_t)i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
                }
                return t;
            }();
            return table[value];
        }

        // A base colour texture as the bake reads it (R19, R46): its average linear colour and,
        // for alpha tests, its alpha
        struct LbcTextureInfo {
            bool read = false;
            Vector3 average = Vector3(1.0f, 1.0f, 1.0f);
            std::shared_ptr<const LightBakeAlphaTexture> alpha;
        };

        // The texture's pixels: its CPU copy when it has one, else its file (a missing file reads
        // nothing and logs nothing: the factor alone counts then)
        bool lbcTexturePixels(const Texture& texture, std::vector<uint8_t>& rgba, int& width, int& height){
            if (texture.empty() || texture.isFramebuffer()) return false;
            if (texture.hasData()){
                TextureData& data = texture.getData();
                if (data.toRgba8(rgba) && data.getWidth() > 0 && data.getHeight() > 0 &&
                        rgba.size() == (size_t)data.getWidth() * (size_t)data.getHeight() * 4){
                    width = data.getWidth();
                    height = data.getHeight();
                    return true;
                }
            }
            const std::string path = texture.getPath(0);
            if (path.empty()) return false;
            jasperengine::Data file;
            if (file.open(path.c_str()) != FileErrors::FILEDATA_OK) return false;
            TextureData data;
            if (!data.loadTexture(&file) || !data.toRgba8(rgba)) return false;
            width = data.getWidth();
            height = data.getHeight();
            return width > 0 && height > 0 && rgba.size() == (size_t)width * (size_t)height * 4;
        }

        LbcTextureInfo lbcReadTexture(const Texture& texture){
            LbcTextureInfo info;
            std::vector<uint8_t> rgba;
            int width = 0, height = 0;
            if (!lbcTexturePixels(texture, rgba, width, height)) return info;
            info.read = true;
            const size_t count = (size_t)width * (size_t)height;
            double sum[3] = {0.0, 0.0, 0.0};
            auto alpha = std::make_shared<LightBakeAlphaTexture>();
            alpha->width = width;
            alpha->height = height;
            alpha->alpha.resize(count);
            for (size_t i = 0; i < count; i++){
                for (int c = 0; c < 3; c++) sum[c] += lbcSrgbToLinear(rgba[i * 4 + (size_t)c]);
                alpha->alpha[i] = rgba[i * 4 + 3];
            }
            info.average = Vector3((float)(sum[0] / (double)count), (float)(sum[1] / (double)count), (float)(sum[2] / (double)count));
            info.alpha = std::move(alpha);
            return info;
        }

        // The vertices one submesh draws, appended to the contributor's arrays once per range
        // (submeshes commonly share one vertex buffer and differ in their indices)
        struct LbcVertexReader {
            LightBakeContributor& contributor;
            bool normals = true;
            bool lightmapUvs = true;
            bool uvs = true;
            std::map<std::tuple<const void*, size_t, uint32_t, const void*, const void*, const void*>, uint32_t> bases;

            // false when the submesh's positions or indices cannot be read
            bool read(const MeshComponent& mesh, const Submesh& submesh, std::vector<uint32_t>& indices){
                if (submesh.primitiveType != PrimitiveType::TRIANGLES) return false;
                const uint32_t count = lbcVc::submeshVertexCount(mesh, submesh);
                const lbcVc::AttributeSource position = lbcVc::findAttribute(mesh, submesh, AttributeType::POSITION);
                if (!position || count == 0) return false;
                if (!lbcVc::readSubmeshIndices(mesh, submesh, count, indices)) return false;
                const lbcVc::AttributeSource normal = lbcVc::findAttribute(mesh, submesh, AttributeType::NORMAL);
                const lbcVc::AttributeSource uv0 = lbcVc::findAttribute(mesh, submesh, AttributeType::TEXCOORD1);
                const lbcVc::AttributeSource uv1 = lbcVc::findAttribute(mesh, submesh, AttributeType::TEXCOORD2);
                const auto key = std::make_tuple((const void*)position.buffer, position.attribute.getOffset(), count,
                                                 (const void*)normal.buffer, (const void*)uv0.buffer, (const void*)uv1.buffer);
                auto found = bases.find(key);
                if (found == bases.end()){
                    const uint32_t base = (uint32_t)contributor.positions.size();
                    float v[4];
                    for (uint32_t i = 0; i < count; i++){
                        if (!lbcVc::readAttribute(position, i, 3, v)){
                            contributor.positions.resize(base);
                            contributor.normals.resize(base);
                            contributor.lightmapUVs.resize(base);
                            contributor.uvs.resize(base);
                            return false;
                        }
                        contributor.positions.push_back(Vector3(v[0], v[1], v[2]));
                        const bool hasNormal = normal && lbcVc::readAttribute(normal, i, 3, v);
                        normals = normals && hasNormal;
                        contributor.normals.push_back(hasNormal ? Vector3(v[0], v[1], v[2]) : Vector3());
                        const bool hasUv0 = uv0 && lbcVc::readAttribute(uv0, i, 2, v);
                        uvs = uvs && hasUv0;
                        contributor.uvs.push_back(hasUv0 ? Vector2(v[0], v[1]) : Vector2());
                        const bool hasUv1 = uv1 && lbcVc::readAttribute(uv1, i, 2, v);
                        lightmapUvs = lightmapUvs && hasUv1;
                        contributor.lightmapUVs.push_back(hasUv1 ? Vector2(v[0], v[1]) : Vector2());
                    }
                    found = bases.emplace(key, base).first;
                }
                for (uint32_t& index : indices) index += found->second;
                return true;
            }

            // an array some range lacks is left out whole: the baker reads empty as none (face
            // normals; no lightmap UV set: MISSING; no UV0: alpha from the factor)
            void finish(){
                if (!normals) contributor.normals.clear();
                if (!lightmapUvs) contributor.lightmapUVs.clear();
                if (!uvs) contributor.uvs.clear();
            }
        };

    }

    LightmapUvState LightBakeCollector::uvState(const Scene& scene, Entity entity){
        const MeshComponent* mesh = lbcFind<MeshComponent>(scene, entity);
        if (!mesh) return LightmapUvState::MISSING;
        switch (checkLightmapUvs(*mesh).problem){
            case LightmapUvProblem::None: return LightmapUvState::VALID;
            case LightmapUvProblem::Missing: return LightmapUvState::MISSING;
            case LightmapUvProblem::OutsideUnitSquare: return LightmapUvState::OUT_OF_RANGE;
            case LightmapUvProblem::Overlapping: return LightmapUvState::OVERLAP;
        }
        return LightmapUvState::MISSING;
    }

    std::string LightBakeCollector::modelOf(const Scene& scene, Entity entity, const Project& project, int* meshIndex){
        for (Entity current = entity; current != NULL_ENTITY;){
            const ModelComponent* model = lbcFind<ModelComponent>(scene, current);
            if (model && !model->filename.empty()){
                const std::filesystem::path absolute = project.resolveAssetPath(model->filename).lexically_normal();
                if (!project.isInsideAssetsPath(absolute)) return "";
                if (meshIndex){
                    // a mesh node's mesh, else the model's own (one mesh, or its meshes merged)
                    *meshIndex = 0;
                    for (const auto& [node, mapped] : model->meshNodesMapping){
                        if (mapped != entity || !model->gltfModel || node < 0 || (size_t)node >= model->gltfModel->nodes.size()) continue;
                        *meshIndex = std::max(0, model->gltfModel->nodes[(size_t)node].mesh);
                    }
                }
                return project.normalizeToAssetsRelative(absolute).generic_string();
            }
            current = lightingtransform::parentOf(scene, current);
        }
        return "";
    }

    uint32_t LightBakeCollector::uvLevels(const Scene& scene, Entity entity, const Project* project){
        if (!project) return 0;
        int mesh = 0;
        const std::string path = modelOf(scene, entity, *project, &mesh);
        if (path.empty() || !isModelSource(path)) return 0;
        ModelImportSettings settings;
        if (!modelSettingsOf(*project, path, settings)) return 0;
        // any family's record: its entries are the source's levels
        for (ModelFamily family : {ModelFamily::Desktop, ModelFamily::Mobile, ModelFamily::Web}){
            ModelCookState state;
            if (ModelCookQueue::get().getState(path, family, state) && state.status == ModelCookStatus::Cooked)
                return ModelCooker::coarsestSecondUvLevels(state.record, mesh, settings, project->getModelSettings());
        }
        return 0;
    }

    bool LightBakeCollector::isBakedLight(const LightComponent& light){
        return lightmode::isMixed(light);
    }

    bool LightBakeCollector::isContributor(const MeshComponent& mesh){
        return mesh.enabled && mesh.contributeBakedLighting && mesh.numSubmeshes > 0;
    }

    std::vector<Entity> LightBakeCollector::bakedLights(const Scene& scene){
        std::vector<Entity> out;
        auto lights = scene.getComponentArray<LightComponent>();
        for (size_t i = 0; i < lights->size(); i++){
            if (isBakedLight(lights->getComponentFromIndex(i))) out.push_back(lights->getEntity(i));
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    std::vector<Entity> LightBakeCollector::contributors(const Scene& scene){
        std::vector<Entity> out;
        auto meshes = scene.getComponentArray<MeshComponent>();
        for (size_t i = 0; i < meshes->size(); i++){
            if (isContributor(meshes->getComponentFromIndex(i))) out.push_back(meshes->getEntity(i));
        }
        // a Model's switch on its own (empty) mesh covers the meshes of its nodes
        auto models = scene.getComponentArray<ModelComponent>();
        for (size_t i = 0; i < models->size(); i++){
            const ModelComponent& model = models->getComponentFromIndex(i);
            if (model.meshNodesMapping.empty()) continue;
            const MeshComponent* own = meshes->findComponent(models->getEntity(i));
            if (!own || !own->enabled || !own->contributeBakedLighting) continue;
            for (const auto& [node, child] : model.meshNodesMapping){
                (void)node;
                const MeshComponent* mesh = child != models->getEntity(i) ? meshes->findComponent(child) : nullptr;
                if (mesh && mesh->enabled && mesh->numSubmeshes > 0) out.push_back(child);
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    std::string LightBakeCollector::loadingReason(const Scene& scene, Entity entity, const Project* project){
        if (const MeshComponent* mesh = lbcFind<MeshComponent>(scene, entity)){
            if (!mesh->meshAsset.empty() && mesh->loadedMeshAsset != mesh->meshAsset.path) return "its mesh asset is not read yet";
            // MeshSystem adds or drops a built-in primitive's lightmap set on its next update
            if (mesh->primitiveLightmapMatched != mesh->contributeBakedLighting) return "its lightmap UV set is not built yet";
        }
        for (Entity current = entity; current != NULL_ENTITY; current = lightingtransform::parentOf(scene, current)){
            const ModelComponent* model = lbcFind<ModelComponent>(scene, current);
            if (!model || model->filename.empty()) continue;
            if (model->needUpdateModel) return "its model is loading";
            // the editor draws a model's Desktop cook once it is done (Generate Lightmap UVs lives there)
            if (project && ModelCookQueue::get().getProject() == project){
                const std::string path = modelOf(scene, entity, *project);
                if (!path.empty() && ModelCookQueue::get().isPending(path, ModelFamily::Desktop)) return "its model is cooking";
            }
            break;
        }
        return "";
    }

    std::vector<std::pair<Entity, std::string>> LightBakeCollector::loadingContributors(const Scene& scene, const Project* project){
        std::vector<Entity> candidates;
        auto meshes = scene.getComponentArray<MeshComponent>();
        for (size_t i = 0; i < meshes->size(); i++){
            const MeshComponent& mesh = meshes->getComponentFromIndex(i);
            if (mesh.enabled && mesh.contributeBakedLighting) candidates.push_back(meshes->getEntity(i));
        }
        for (Entity entity : contributors(scene)) candidates.push_back(entity);
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
        std::vector<std::pair<Entity, std::string>> out;
        for (Entity entity : candidates){
            std::string why = loadingReason(scene, entity, project);
            if (!why.empty()) out.push_back({entity, std::move(why)});
        }
        return out;
    }

    Entity LightBakeCollector::contributionOwner(const Scene& scene, Entity entity){
        auto meshes = scene.getComponentArray<MeshComponent>();
        const MeshComponent* mesh = meshes->findComponent(entity);
        if (!mesh) return NULL_ENTITY;
        if (mesh->contributeBakedLighting) return entity;
        // a mesh node: the Model above it that maps it
        for (Entity current = entity; current != NULL_ENTITY;){
            const ModelComponent* model = lbcFind<ModelComponent>(scene, current);
            if (model && current != entity){
                for (const auto& [node, child] : model->meshNodesMapping){
                    (void)node;
                    if (child != entity) continue;
                    const MeshComponent* own = meshes->findComponent(current);
                    return own && own->contributeBakedLighting ? current : NULL_ENTITY;
                }
            }
            current = lightingtransform::parentOf(scene, current);
        }
        return NULL_ENTITY;
    }

    float LightBakeCollector::lightmapScaleOf(const Scene& scene, Entity entity, const MeshComponent& mesh){
        const Entity owner = contributionOwner(scene, entity);
        const MeshComponent* own = owner != NULL_ENTITY && owner != entity ? lbcFind<MeshComponent>(scene, owner) : nullptr;
        return own ? own->lightmapScale : mesh.lightmapScale;
    }

    LightBakeLight LightBakeCollector::lightInputs(const Scene& scene, Entity entity, const LightComponent& light){
        LightBakeLight out;
        out.entity = entity;
        out.range = light.range;
        out.softShadows = light.softShadows;
        out.sourceRadius = light.softShadows ? light.shadowSourceRadius : 0.0f;
        out.bakeBounce = light.bakeBounce;
        out.spot = light.type == LightType::SPOT;
        out.outerConeCos = out.spot ? light.outerConeCos : -1.0f;
        Quaternion rotation;
        if (lightingtransform::worldPosition(scene, entity, out.position) && lightingtransform::worldRotation(scene, entity, rotation)){
            Vector3 direction = rotation * light.direction;
            const float length = direction.length();
            out.direction = length > 0.0f ? direction / length : Vector3(0.0f, 0.0f, -1.0f);
        }
        return out;
    }

    BakedLightingSettings LightBakeCollector::settingsOf(const Scene& scene){
        BakedLightingSettings settings;
        settings.texelsPerMeter = scene.getBakeTexelsPerMeter();
        settings.maxAtlasSize = scene.getBakeMaxAtlasSize();
        settings.maskChannels = scene.getBakeMaskChannels();
        settings.bounceChannels = scene.getBakeBounceChannels();
        settings.bounceSamples = scene.getBakeBounceSamples();
        settings.depthTileSize = scene.getBakeDepthTileSize();
        return settings;
    }

    uint64_t LightBakeCollector::settingsHash(const BakedLightingSettings& settings){
        LbcHash hash(0x53455454u);
        hash.put(settings.texelsPerMeter);
        hash.put(settings.maxAtlasSize);
        hash.put(settings.maskChannels);
        hash.put(settings.bounceChannels);
        hash.put(settings.bounceSamples);
        hash.put(settings.depthTileSize);
        return hash.h;
    }

    uint32_t LightBakeCollector::transformHash(const Scene& scene, Entity entity){
        float matrix[16];
        lbcMatrix(scene, entity, matrix);
        return (uint32_t)(hashContent64(matrix, sizeof(matrix), 0x5452414Eu) & 0xFFFFFFFFull);
    }

    uint64_t LightBakeCollector::contributorHash(const Scene& scene, Entity entity, const MeshComponent& mesh){
        const uint64_t transform = transformHash(scene, entity);

        LbcHash content(0x434F4E54u);
        content.put(lbcGeometryContent(mesh));
        content.put(contributionOwner(scene, entity) != NULL_ENTITY);
        content.put(lightmapScaleOf(scene, entity, mesh));
        content.put(mesh.castShadows);
        content.put(mesh.receiveShadows);
        content.put(mesh.numSubmeshes);
        for (unsigned int s = 0; s < mesh.numSubmeshes; s++){
            content.put(lbcAlphaMode(mesh.submeshes[s]));
            content.put(mesh.submeshes[s].material.alphaCutoff);
        }
        return (content.h & 0xFFFFFFFF00000000ull) | (transform & 0xFFFFFFFFull);
    }

    bool LightBakeCollector::worldBounds(const Scene& scene, Entity entity, const MeshComponent& mesh, AABB& out){
        if (mesh.aabb.isNull() || mesh.aabb.isInfinite()) return false;
        Matrix4 matrix;
        out = mesh.aabb;
        if (lightingtransform::modelMatrix(scene, entity, matrix)) out.transform(matrix);
        return true;
    }

    double LightBakeCollector::submeshWorldArea(const Scene& scene, Entity entity, uint32_t submesh){
        const MeshComponent* mesh = lbcFind<MeshComponent>(scene, entity);
        if (!mesh || submesh >= mesh->numSubmeshes) return 0.0;
        ModelCpuData::ensure(*mesh, "light bake");
        LightBakeContributor scratch;
        LbcVertexReader reader{scratch};
        std::vector<uint32_t> indices;
        if (!reader.read(*mesh, mesh->submeshes[submesh], indices)) return 0.0;
        float m[16];
        lbcMatrix(scene, entity, m);
        auto world = [&](const Vector3& p){
            return Vector3(m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                           m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]);
        };
        double area = 0.0;
        for (size_t k = 0; k + 2 < indices.size(); k += 3){
            const Vector3 a = world(scratch.positions[indices[k]]);
            const Vector3 b = world(scratch.positions[indices[k + 1]]);
            const Vector3 c = world(scratch.positions[indices[k + 2]]);
            area += 0.5 * (double)(b - a).crossProduct(c - a).length();
        }
        return area;
    }

    std::shared_ptr<LightBakeInput> LightBakeCollector::collect(const Scene& scene, const Options& options){
        auto input = std::make_shared<LightBakeInput>();
        input->settings = settingsOf(scene);
        input->quality = options.quality;
        input->bakedAt = options.bakedAt;
        input->settingsHash = settingsHash(input->settings);

        bool anyBounce = false;
        for (Entity entity : bakedLights(scene)){
            const LightComponent* light = lbcFind<LightComponent>(scene, entity);
            input->lights.push_back(lightInputs(scene, entity, *light));
            anyBounce = anyBounce || light->bakeBounce;
        }
        // albedo only matters to a bounce (R46): no texture is decoded for a bake without one
        const bool needAlbedo = anyBounce && options.quality == LightBakeQuality::FINAL && input->settings.bounceChannels > 0;

        std::map<std::string, LbcTextureInfo> textures;
        auto textureInfo = [&](const Texture& texture) -> const LbcTextureInfo& {
            const std::string key = texture.getId().empty() ? texture.getPath(0) : texture.getId();
            auto found = textures.find(key);
            if (found == textures.end()) found = textures.emplace(key, lbcReadTexture(texture)).first;
            return found->second;
        };

        for (Entity entity : contributors(scene)){
            const MeshComponent& mesh = *lbcFind<MeshComponent>(scene, entity);
            ModelCpuData::ensure(mesh, "light bake");
            LightBakeContributor contributor;
            contributor.entity = entity;
            lbcMatrix(scene, entity, contributor.worldTransform);
            contributor.lightmapScale = lightmapScaleOf(scene, entity, mesh);
            contributor.lightmapUvLevels = uvLevels(scene, entity, options.project);

            LbcVertexReader reader{contributor};
            for (unsigned int s = 0; s < mesh.numSubmeshes; s++){
                const Submesh& source = mesh.submeshes[s];
                LightBakeSubmesh submesh;
                submesh.occludes = mesh.castShadows;
                submesh.receives = mesh.receiveShadows;
                if (!reader.read(mesh, source, submesh.indices)) submesh.indices.clear();

                const Material& material = source.material;
                submesh.alphaMode = lbcAlphaMode(source);
                submesh.alphaCutoff = material.alphaCutoff;
                submesh.baseAlpha = material.baseColorFactor.w;
                const bool texture = !material.baseColorTexture.empty() && !material.baseColorTexture.isFramebuffer();
                Vector3 average(1.0f, 1.0f, 1.0f);
                if (texture && (needAlbedo || submesh.alphaMode == LightBakeAlphaMode::MASK)){
                    const LbcTextureInfo& info = textureInfo(material.baseColorTexture);
                    average = info.average;
                    if (submesh.alphaMode == LightBakeAlphaMode::MASK) submesh.alphaTexture = info.alpha;
                }
                if (source.hasTextureRect){
                    submesh.uvScale = Vector2(source.textureRect.getWidth(), source.textureRect.getHeight());
                    submesh.uvOffset = Vector2(source.textureRect.getX(), source.textureRect.getY());
                }
                const Vector3 albedo(material.baseColorFactor.x * average.x, material.baseColorFactor.y * average.y,
                                     material.baseColorFactor.z * average.z);
                submesh.albedoLuminance = std::clamp(0.2126f * albedo.x + 0.7152f * albedo.y + 0.0722f * albedo.z, 0.0f, 1.0f);
                contributor.submeshes.push_back(std::move(submesh));
            }
            reader.finish();
            input->contributorHashes.push_back({entity, contributorHash(scene, entity, mesh)});
            input->contributors.push_back(std::move(contributor));
        }
        return input;
    }

}
