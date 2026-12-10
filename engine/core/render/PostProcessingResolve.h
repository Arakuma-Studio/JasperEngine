// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef POST_PROCESSING_RESOLVE_H
#define POST_PROCESSING_RESOLVE_H

// The post-processing look at the main camera (docs/specs/scene-rendering-controls.md R4-R8): the
// scene's Post-processing settings (the base, script writes included) with the Post-processing
// Volumes applied in ascending priority, ties by entity id, each lerping its profile's ticked
// blendable fields by its weight at the camera. The pass and variant set is the base's
// (RenderSystem::getPostProcessingTiers): the resolve never moves a value across a threshold that
// turns a pass on or off (an effect the base leaves off keeps the base's values, R6; one the base
// turns on keeps its strength above zero), so a blend never creates or destroys a pass.

#include "Export.h"
#include "render/PostProcessingProfile.h"
#include "component/PostProcessingVolumeComponent.h"
#include "ecs/Entity.h"
#include "math/Vector3.h"

#include <array>
#include <span>
#include <string>
#include <vector>

namespace jasperengine{

    class Scene;
    struct CubeLut;
    struct Transform;

    // a volume as the resolve reads it
    struct PostVolumeSample{
        Entity entity = NULL_ENTITY;
        int priority = 0;
        float weight = 0.0f;                                // after the distance factor
        const PostProcessingProfileData* profile = nullptr;
    };

    struct PostProcessingResolve{
        PostProcessingSettings resolved;
        // per field: the volume that last blended it, NULL_ENTITY for the scene's value
        std::array<Entity, POST_FIELD_COUNT> source{};
        // the ticked fields the resolve did not blend: base-only (R3) or of an effect the base
        // leaves off (R6), any volume's
        PostFieldSet ignoredBaseOnly;
        PostFieldSet ignoredEffectOff;
    };
    // "scene" or "volume:<entity>" (get_post_processing_status's `resolved`)
    JASPERENGINE_API std::string postFieldSourceName(Entity source);

    // R4 on given inputs. Volumes in any order (sorted here by priority, then entity id); one of
    // weight <= 0 or without a profile does nothing. `lut`: the scene's loaded colour LUT (its
    // stage decides whether exposure or the grade owns it), null without one. Allocates nothing
    // for up to 64 volumes.
    JASPERENGINE_API void resolvePostProcessing(const PostProcessingSettings& base, std::span<const PostVolumeSample> volumes,
                                                PostProcessingResolve& out, const CubeLut* lut = nullptr);

    // R6: the field's effect is off in the base, so a volume's value for it has no effect; the
    // effect's name in `effect` (a base-only field is never off: R3 covers it)
    JASPERENGINE_API bool postFieldEffectOff(const PostProcessingSettings& base, size_t index, const CubeLut* lut = nullptr,
                                             std::string* effect = nullptr);
    // R6's warning for an effect
    JASPERENGINE_API std::string postEffectOffWarning(const std::string& effect);

    // the camera's distance to a volume's shape (0 inside, and always for Global), and its
    // weight there (Fog Zone's measure, R1)
    JASPERENGINE_API float postVolumeDistance(const PostProcessingVolumeComponent& volume, const Transform& transform, const Vector3& camera);
    JASPERENGINE_API float postVolumeWeight(const PostProcessingVolumeComponent& volume, float distance);

    // a volume's state at a camera (get_post_processing_status's `volumes`, the Inspector)
    struct PostVolumeState{
        Entity entity = NULL_ENTITY;
        PostProcessingVolumeShape shape = PostProcessingVolumeShape::GLOBAL;
        int priority = 0;
        float distance = 0.0f;
        float weight = 0.0f;            // what it blends with: 0 without a readable profile
        std::string profileKey;         // as the volume names it ("" none)
        bool profileMissing = false;    // named, but missing or unreadable
    };

    // The resolve on a scene's data. Main thread only.
    class JASPERENGINE_API PostProcessingScene{
    public:
        // an active volume with a profile reference exists: the renderer resolves (R4, R48)
        static bool needsResolve(Scene* scene);
        // the look at a camera position over `base`; false (out.resolved = base) when no volume
        // weighs anything there
        static bool resolve(Scene* scene, const PostProcessingSettings& base, const Vector3& camera, PostProcessingResolve& out,
                            const CubeLut* lut = nullptr);
        // every active volume's state at a camera position, by priority then entity id
        static std::vector<PostVolumeState> volumeStates(Scene* scene, const Vector3& camera);
        // the weight a volume blends with at the scene's camera now (0 without a readable profile)
        static float currentWeight(Scene* scene, Entity entity);
        // the warnings of R3 and R6 for a profile over the scene's base settings, one per field
        static std::vector<std::string> profileWarnings(Scene* scene, const PostProcessingProfileData& profile);
        static std::string profileKey(const PostProcessingVolumeComponent& volume);
    };

}

#endif // POST_PROCESSING_RESOLVE_H
