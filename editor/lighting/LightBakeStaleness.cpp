// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "lighting/LightBakeStaleness.h"

#include "lighting/LightBakeCollector.h"

#include "Scene.h"
#include "component/LightComponent.h"
#include "component/MeshComponent.h"
#include "math/Matrix4.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace jasperengine::editor {

    namespace {

        // a direction within 0.1 degree, a cone's cosine within this, a range or radius within a
        // micrometre of float noise: unchanged
        constexpr float kStaleDirectionCos = 0.99999848f;
        constexpr float kStaleConeCos = 1e-5f;
        constexpr float kStaleEpsilon = 1e-6f;

        bool lbsSphereTouches(const Vector3& centre, float radius, const AABB& box){
            const Vector3& lo = box.getMinimum();
            const Vector3& hi = box.getMaximum();
            const float dx = std::max({lo.x - centre.x, 0.0f, centre.x - hi.x});
            const float dy = std::max({lo.y - centre.y, 0.0f, centre.y - hi.y});
            const float dz = std::max({lo.z - centre.z, 0.0f, centre.z - hi.z});
            return dx * dx + dy * dy + dz * dz <= radius * radius;
        }

        // a receiver's bounds at the bake: its mesh's bounds now through the baked transform (only
        // while its geometry is the baked one)
        bool lbsReceiverBounds(const Scene& scene, const BakedLightingData& data, Entity entity, AABB& out){
            const MeshComponent* mesh = scene.getComponentArray<MeshComponent>()->findComponent(entity);
            if (!mesh || mesh->aabb.isNull() || mesh->aabb.isInfinite()) return false;
            for (const BakedReceiver& receiver : data.receivers){
                if (receiver.entity != entity) continue;
                Matrix4 matrix;
                for (int c = 0; c < 4; c++){
                    for (int r = 0; r < 4; r++) matrix.set(c, r, receiver.worldTransform[c * 4 + r]);
                }
                out = mesh->aabb;
                out.transform(matrix);
                return true;
            }
            return false;
        }

    }

    const char* lightStaleReasonName(uint32_t reason){
        switch (reason){
            case LIGHT_STALE_LIGHT_MOVED: return "light_moved";
            case LIGHT_STALE_LIGHT_RANGE: return "light_range";
            case LIGHT_STALE_LIGHT_SOURCE_RADIUS: return "light_source_radius";
            case LIGHT_STALE_LIGHT_BOUNCE: return "light_bounce";
            case LIGHT_STALE_LIGHT_ROTATED: return "light_rotated";
            case LIGHT_STALE_MESH_MOVED: return "mesh_moved";
            case LIGHT_STALE_MESH_CHANGED: return "mesh_changed";
            case LIGHT_STALE_MESH_ADDED: return "mesh_added";
            case LIGHT_STALE_MESH_REMOVED: return "mesh_removed";
            case LIGHT_STALE_SETTINGS_CHANGED: return "settings_changed";
            default: return "";
        }
    }

    std::vector<const char*> lightStaleReasonNames(uint32_t reasons){
        std::vector<const char*> names;
        for (int bit = 0; bit < LIGHT_STALE_REASON_COUNT; bit++){
            if (reasons & (1u << bit)) names.push_back(lightStaleReasonName(1u << bit));
        }
        return names;
    }

    const LightBakeLightStatus* LightBakeStaleness::find(Entity light) const {
        const auto it = std::lower_bound(lights.begin(), lights.end(), light,
                                         [](const LightBakeLightStatus& status, Entity entity){ return status.entity < entity; });
        return it != lights.end() && it->entity == light ? &*it : nullptr;
    }

    std::set<Entity> LightBakeStaleness::unbaked() const {
        std::set<Entity> out;
        for (const LightBakeLightStatus& light : lights){
            if (light.state != LightBakeState::BAKED) out.insert(light.entity);
        }
        return out;
    }

    std::vector<Entity> LightBakeStaleness::retrace() const {
        std::vector<Entity> out;
        for (const LightBakeLightStatus& light : lights){
            if (light.state == LightBakeState::STALE || light.state == LightBakeState::OVERFLOWED) out.push_back(light.entity);
        }
        return out;
    }

    uint32_t lightInputChanges(const Scene& scene, Entity entity, const BakedLight& baked, float* movedBy){
        const LightComponent* light = scene.getComponentArray<LightComponent>()->findComponent(entity);
        if (!light) return 0;
        const LightBakeLight now = LightBakeCollector::lightInputs(scene, entity, *light);
        uint32_t reasons = 0;
        const float distance = (now.position - baked.position).length();
        if (movedBy) *movedBy = distance;
        if (distance > bakedlighting::POSITION_TOLERANCE) reasons |= LIGHT_STALE_LIGHT_MOVED;
        if (now.range > baked.range * (1.0f + kStaleEpsilon) + kStaleEpsilon) reasons |= LIGHT_STALE_LIGHT_RANGE;
        if (now.softShadows != baked.softShadows ||
                (now.softShadows && std::fabs(now.sourceRadius - baked.sourceRadius) > kStaleEpsilon * std::max(1.0f, baked.sourceRadius))){
            reasons |= LIGHT_STALE_LIGHT_SOURCE_RADIUS;
        }
        if (now.bakeBounce != baked.bounce){
            reasons |= LIGHT_STALE_LIGHT_BOUNCE;
        }else if (now.bakeBounce && (now.spot || baked.spot)){
            // R11: with bake bounce the bounce follows a spot light's direction and outer cone
            if (now.spot != baked.spot || now.direction.dotProduct(baked.direction) < kStaleDirectionCos ||
                    std::fabs(now.outerConeCos - baked.outerConeCos) > kStaleConeCos){
                reasons |= LIGHT_STALE_LIGHT_ROTATED;
            }
        }
        return reasons;
    }

    LightBakeStaleness computeLightBakeStaleness(const Scene& scene, const BakedLightingData* data,
                                                 std::unordered_map<Entity, AABB>& bakedBounds, const Project* project){
        LightBakeStaleness out;
        const std::vector<Entity> lights = LightBakeCollector::bakedLights(scene);
        out.lights.reserve(lights.size());
        for (Entity entity : lights){
            LightBakeLightStatus status;
            status.entity = entity;
            out.lights.push_back(status);
        }
        if (!data) return out;
        out.hasData = true;
        out.settingsChanged = data->settingsHash != LightBakeCollector::settingsHash(LightBakeCollector::settingsOf(scene));

        // contributors against the stored hashes, each change with the bounds it touches (where
        // the mesh was at the bake and where it is now)
        struct Touch {
            uint32_t reasons = 0;
            std::vector<AABB> boxes;
            bool everywhere = false;
        };
        std::map<Entity, uint64_t> stored;
        for (const BakedContributorHash& hash : data->contributors) stored[hash.entity] = hash.hash;
        std::map<Entity, Touch> touches;
        auto addOld = [&](Entity entity, Touch& touch){
            const auto known = bakedBounds.find(entity);
            AABB box;
            if (known != bakedBounds.end()) touch.boxes.push_back(known->second);
            else if (lbsReceiverBounds(scene, *data, entity, box)) touch.boxes.push_back(box);
            else touch.everywhere = true;
        };
        auto meshes = scene.getComponentArray<MeshComponent>();
        for (Entity entity : LightBakeCollector::contributors(scene)){
            const MeshComponent& mesh = *meshes->findComponent(entity);
            const uint64_t hash = LightBakeCollector::contributorHash(scene, entity, mesh);
            AABB now;
            const bool hasBounds = LightBakeCollector::worldBounds(scene, entity, mesh, now);
            const auto found = stored.find(entity);
            Touch touch;
            if (found == stored.end()){
                touch.reasons = LIGHT_STALE_MESH_ADDED;
            }else{
                const uint64_t old = found->second;
                stored.erase(found);
                if (LightBakeCollector::transformPart(hash) != LightBakeCollector::transformPart(old)) touch.reasons |= LIGHT_STALE_MESH_MOVED;
                if (LightBakeCollector::contentPart(hash) != LightBakeCollector::contentPart(old) &&
                        LightBakeCollector::loadingReason(scene, entity, project).empty()){
                    touch.reasons |= LIGHT_STALE_MESH_CHANGED;
                }
                if (!touch.reasons){
                    if (hasBounds) bakedBounds[entity] = now;
                    continue;
                }
                addOld(entity, touch);
            }
            if (hasBounds) touch.boxes.push_back(now);
            else touch.everywhere = true;
            touches[entity] = std::move(touch);
        }
        for (const auto& [entity, hash] : stored){
            Touch touch;
            touch.reasons = LIGHT_STALE_MESH_REMOVED;
            // not a contributor now because its geometry is still loading: only its place counts
            if (scene.isEntityCreated(entity) && !LightBakeCollector::loadingReason(scene, entity, project).empty()){
                if (LightBakeCollector::transformHash(scene, entity) == LightBakeCollector::transformPart(hash)) continue;
                touch.reasons = LIGHT_STALE_MESH_MOVED;
            }
            addOld(entity, touch);
            touches[entity] = std::move(touch);
        }
        for (const auto& [entity, touch] : touches) out.contributors.push_back({entity, touch.reasons});

        std::map<Entity, int> bakedIndex;
        for (size_t i = 0; i < data->lights.size(); i++) bakedIndex[data->lights[i].entity] = (int)i;
        for (LightBakeLightStatus& status : out.lights){
            const auto found = bakedIndex.find(status.entity);
            if (found == bakedIndex.end()) continue;
            status.baked = found->second;
            bakedIndex.erase(found);
            const BakedLight& baked = data->lights[(size_t)status.baked];
            uint32_t reasons = lightInputChanges(scene, status.entity, baked, &status.movedBy);
            if (out.settingsChanged) reasons |= LIGHT_STALE_SETTINGS_CHANGED;
            for (const auto& [entity, touch] : touches){
                (void)entity;
                if ((reasons & touch.reasons) == touch.reasons) continue;
                bool reaches = touch.everywhere;
                for (size_t t = 0; !reaches && t < touch.boxes.size(); t++) reaches = lbsSphereTouches(baked.position, baked.range, touch.boxes[t]);
                if (reaches) reasons |= touch.reasons;
            }
            status.reasons = reasons;
            status.state = reasons ? LightBakeState::STALE
                                   : (baked.state == LightBakeState::OVERFLOWED ? LightBakeState::OVERFLOWED : LightBakeState::BAKED);
        }
        for (const auto& [entity, index] : bakedIndex){
            (void)index;
            out.removedLights.push_back(entity);
        }
        return out;
    }

}
