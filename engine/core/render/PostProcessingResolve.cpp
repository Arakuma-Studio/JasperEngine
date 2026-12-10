// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "PostProcessingResolve.h"

#include "Scene.h"
#include "component/FogZoneComponent.h"
#include "component/PostProcessingVolumeComponent.h"
#include "component/Transform.h"
#include "render/FogResolve.h"
#include "util/PostColorLut.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

using namespace jasperengine;

namespace jasperengine::postresolve {
namespace {

    constexpr size_t kPostInlineVolumes = 64;
    // how far a kept strength stays above the value that turns its pass off: invisible, but on
    constexpr float kPostKeepAlive = 1e-6f;

    // the effect whose pass a field feeds: the base turns it on or off (R6)
    enum class PostEffect : uint8_t{
        None,           // base-only (R3)
        Exposure,
        Grade,
        LutContribution,
        Monochrome,
        Vignette,
        ChromaticAberration,
        Pixelate,
        Crt,
        EdgeDetect,
        Cavity,
        FilmGrain,
        FilmFrameRate,
        Vhs,
        FilmDamage,
        Sharpen,
        Bloom,
        Blur,
        DepthOfField,
        Halation,
        Palette,
        Glitch
    };

    const char* postEffectName(PostEffect effect){
        switch (effect){
            case PostEffect::None: return "";
            case PostEffect::Exposure: return "Exposure";
            case PostEffect::Grade: return "Color Grading";
            case PostEffect::LutContribution: return "Color Grading's LUT";
            case PostEffect::Monochrome: return "Monochrome";
            case PostEffect::Vignette: return "Vignette";
            case PostEffect::ChromaticAberration: return "Chromatic Aberration";
            case PostEffect::Pixelate: return "Pixelate";
            case PostEffect::Crt: return "CRT";
            case PostEffect::EdgeDetect: return "Edge Detect";
            case PostEffect::Cavity: return "Cavity";
            case PostEffect::FilmGrain: return "Film Grain";
            case PostEffect::FilmFrameRate: return "Film Grain";
            case PostEffect::Vhs: return "VHS";
            case PostEffect::FilmDamage: return "Film Damage";
            case PostEffect::Sharpen: return "Sharpen";
            case PostEffect::Bloom: return "Bloom";
            case PostEffect::Blur: return "Blur";
            case PostEffect::DepthOfField: return "Depth of Field";
            case PostEffect::Halation: return "Halation";
            case PostEffect::Palette: return "Palette";
            case PostEffect::Glitch: return "Glitch";
        }
        return "";
    }

    PostEffect postEffectOfField(size_t index){
        if (!PostFields::isBlendable(index))
            return PostEffect::None;
        const std::string_view name = PostFields::name(index);
        const std::string_view group = PostFields::info(index).group;
        if (name == "exposure") return PostEffect::Exposure;
        if (name == "lutContribution") return PostEffect::LutContribution;
        if (name == "filmFrameRate") return PostEffect::FilmFrameRate;
        if (group == "Color Grading") return PostEffect::Grade;
        if (group == "Monochrome") return PostEffect::Monochrome;
        if (group == "Vignette") return PostEffect::Vignette;
        if (group == "Chromatic Aberration") return PostEffect::ChromaticAberration;
        if (group == "Pixelate") return PostEffect::Pixelate;
        if (group == "CRT") return PostEffect::Crt;
        if (group == "Edge Detect") return PostEffect::EdgeDetect;
        if (group == "Cavity") return PostEffect::Cavity;
        if (group == "Film Grain") return PostEffect::FilmGrain;
        if (group == "VHS") return PostEffect::Vhs;
        if (group == "Film Damage") return PostEffect::FilmDamage;
        if (group == "Sharpen") return PostEffect::Sharpen;
        if (group == "Bloom") return PostEffect::Bloom;
        if (group == "Blur") return PostEffect::Blur;
        if (group == "Depth of Field") return PostEffect::DepthOfField;
        if (group == "Halation") return PostEffect::Halation;
        if (group == "Palette") return PostEffect::Palette;
        if (group == "Glitch") return PostEffect::Glitch;
        return PostEffect::None;
    }

    struct PostKeep{
        size_t index;
        float threshold;    // the pass is on while the value is above it
    };

    // the per-field facts the resolve reads, worked out once
    struct PostResolveTable{
        std::array<PostEffect, POST_FIELD_COUNT> effect{};
        std::vector<PostKeep> keep;
        size_t exposure = 0;
        size_t contrast = 0;
    };

    const PostResolveTable& postResolveTable(){
        static const PostResolveTable table = []{
            PostResolveTable t;
            const size_t n = PostFields::count();
            for (size_t i = 0; i < n; i++)
                t.effect[i] = postEffectOfField(i);
            PostFields::find("exposure", t.exposure);
            PostFields::find("contrast", t.contrast);
            // the strengths RenderSystem::getPostProcessingTiers (and PostColorLut's hasCurve,
            // hasGrade) compare against a threshold to turn a pass on
            const std::pair<const char*, float> keeps[] = {
                {"chromaticAberrationIntensity", 0.0f}, {"pixelateSize", 1.0f}, {"edgeDetectIntensity", 0.0f},
                {"filmGrainIntensity", 0.0f}, {"sharpenIntensity", 0.0f}, {"bloomIntensity", 0.0f}, {"halationIntensity", 0.0f},
                {"vhsIntensity", 0.0f}, {"vignetteIntensity", 0.0f}, {"monochromeIntensity", 0.0f}, {"lutContribution", 0.0f},
                {"filmDamageIntensity", 0.0f}, {"filmHairAmount", 0.0f}, {"filmScratchAmount", 0.0f}, {"filmDustAmount", 0.0f},
                {"filmGateWeave", 0.0f}};
            for (const auto& [name, threshold] : keeps){
                size_t index = 0;
                if (PostFields::find(name, index))
                    t.keep.push_back({index, threshold});
            }
            return t;
        }();
        return table;
    }

    bool postHasCurve(const PostProcessingSettings& s, const CubeLut* lut){
        return lut ? PostColorLut::hasCurve(s, lut) : PostColorLut::hasCurve(s);
    }

    bool postHasGrade(const PostProcessingSettings& s, const CubeLut* lut){
        return lut ? PostColorLut::hasGrade(s, lut) : PostColorLut::hasGrade(s);
    }

    // the white balance ... gain away from neutral (PostColorLut's parametric grade)
    bool postParametricGrade(const PostProcessingSettings& s){
        if (!s.colorGradingEnabled)
            return false;
        const PostProcessingSettings d;
        return s.temperature != d.temperature || s.tint != d.tint || s.contrast != d.contrast || s.saturation != d.saturation ||
               s.lift != d.lift || s.gamma != d.gamma || s.gain != d.gain;
    }

    bool postFilmDamageOn(const PostProcessingSettings& s){
        return s.filmDamageEnabled && ((s.filmDamageIntensity > 0.0f && (s.filmHairAmount > 0.0f || s.filmScratchAmount > 0.0f ||
               s.filmDustAmount > 0.0f)) || s.filmGateWeave > 0.0f || s.filmGateMask != FilmGateMask::NONE);
    }

    // the base turns the effect's pass on (getPostProcessingTiers' conditions)
    bool postEffectOn(const PostProcessingSettings& s, PostEffect effect, const CubeLut* lut){
        switch (effect){
            case PostEffect::None: return false;
            case PostEffect::Exposure: return postHasCurve(s, lut);
            case PostEffect::Grade: return s.colorGradingEnabled && postHasGrade(s, lut);
            case PostEffect::LutContribution: return s.colorGradingEnabled && !s.lutTexture.empty() && s.lutContribution > 0.0f;
            case PostEffect::Monochrome: return s.monochromeEnabled && s.monochromeIntensity > 0.0f;
            case PostEffect::Vignette: return s.vignetteEnabled && s.vignetteIntensity > 0.0f;
            case PostEffect::ChromaticAberration: return s.chromaticAberrationEnabled && s.chromaticAberrationIntensity > 0.0f;
            case PostEffect::Pixelate: return s.pixelateEnabled && s.pixelateSize > 1.0f;
            case PostEffect::Crt: return s.crtEnabled;
            case PostEffect::EdgeDetect: return s.edgeDetectEnabled && s.edgeDetectIntensity > 0.0f;
            case PostEffect::Cavity: return s.cavityEnabled;
            case PostEffect::FilmGrain: return s.filmGrainEnabled && s.filmGrainIntensity > 0.0f;
            case PostEffect::FilmFrameRate: return (s.filmGrainEnabled && s.filmGrainIntensity > 0.0f) || postFilmDamageOn(s);
            case PostEffect::Vhs: return s.vhsEnabled && s.vhsIntensity > 0.0f;
            case PostEffect::FilmDamage: return postFilmDamageOn(s);
            case PostEffect::Sharpen: return s.sharpenEnabled && s.sharpenIntensity > 0.0f && !(s.vhsEnabled && s.vhsIntensity > 0.0f);
            case PostEffect::Bloom: return s.bloomEnabled && s.bloomIntensity > 0.0f;
            case PostEffect::Blur: return s.blurEnabled;
            case PostEffect::DepthOfField: return s.depthOfFieldEnabled;
            case PostEffect::Halation: return s.halationEnabled && s.halationIntensity > 0.0f;
            case PostEffect::Palette: return s.paletteEnabled && !s.palette.empty();
            case PostEffect::Glitch: return s.glitchEnabled;
        }
        return false;
    }

    bool postVolumeBefore(const PostVolumeSample& a, const PostVolumeSample& b){
        if (a.priority != b.priority)
            return a.priority < b.priority;
        return a.entity < b.entity;
    }

    bool postVolumeStateBefore(const PostVolumeState& a, const PostVolumeState& b){
        if (a.priority != b.priority)
            return a.priority < b.priority;
        return a.entity < b.entity;
    }

    void applyPostVolume(const PostVolumeSample& volume, const std::array<bool, POST_FIELD_COUNT>& allowed, PostProcessingResolve& out){
        if (!(volume.weight > 0.0f) || !volume.profile)
            return;
        const PostProcessingProfileData& profile = *volume.profile;
        const size_t n = PostFields::count();
        const float w = std::min(volume.weight, 1.0f);
        for (size_t i = 0; i < n; i++){
            if (!profile.set.test(i))
                continue;
            if (!PostFields::isBlendable(i)){
                out.ignoredBaseOnly.set(i);
                continue;
            }
            if (!allowed[i]){
                out.ignoredEffectOff.set(i);
                continue;
            }
            PostFields::blend(out.resolved, profile.values, i, w);
            out.source[i] = volume.entity;
        }
    }

    // the resolve never turns a pass off that the base turns on (D2): a strength the base has
    // above its threshold stays above it
    void keepPassesOn(const PostProcessingSettings& base, PostProcessingResolve& out){
        const PostResolveTable& table = postResolveTable();
        for (const PostKeep& keep : table.keep){
            if (out.source[keep.index] == NULL_ENTITY)
                continue;
            const PostProcessingSettings::Field& field = *PostFields::info(keep.index).field;
            const float before = *(const float*)base.getFieldRef(field);
            float& after = *(float*)field.ref(out.resolved);
            if (before > keep.threshold && !(after > keep.threshold))
                after = keep.threshold + kPostKeepAlive;
        }
        if (out.source[table.exposure] != NULL_ENTITY && base.exposure != 0.0f && out.resolved.exposure == 0.0f)
            out.resolved.exposure = base.exposure > 0.0f ? kPostKeepAlive : -kPostKeepAlive;
        if (postParametricGrade(base) && !postParametricGrade(out.resolved))
            out.resolved.contrast = PostProcessingSettings().contrast + kPostKeepAlive;
    }

    // a volume's shape as a Fog Zone's (fogZoneDistance, fogZoneWeight measure both)
    FogZoneComponent postAsFogZone(const PostProcessingVolumeComponent& volume){
        FogZoneComponent zone;
        zone.shape = volume.shape == PostProcessingVolumeShape::SPHERE ? FogZoneShape::SPHERE : FogZoneShape::BOX;
        zone.size = volume.size;
        zone.blendDistance = volume.blendDistance;
        zone.weight = volume.weight;
        return zone;
    }

    std::string postRefKey(const AssetRef& ref){
        if (!ref.path.empty())
            return ref.path;
        if (!ref.guid.isNull())
            return ref.guid.str();
        return std::string();
    }

    // reused by every resolve: no allocation once warm (R49)
    std::vector<PostVolumeSample>& postSampleScratch(){
        static std::vector<PostVolumeSample>* scratch = new std::vector<PostVolumeSample>();
        return *scratch;
    }

    std::vector<std::shared_ptr<const PostProcessingProfileData>>& postProfileScratch(){
        static std::vector<std::shared_ptr<const PostProcessingProfileData>>* scratch =
            new std::vector<std::shared_ptr<const PostProcessingProfileData>>();
        return *scratch;
    }

}
}


std::string jasperengine::postFieldSourceName(Entity source){
    return source == NULL_ENTITY ? std::string("scene") : "volume:" + std::to_string(source);
}

void jasperengine::resolvePostProcessing(const PostProcessingSettings& base, std::span<const PostVolumeSample> volumes,
                                         PostProcessingResolve& out, const CubeLut* lut){
    out.resolved = base;
    out.source.fill(NULL_ENTITY);
    out.ignoredBaseOnly.reset();
    out.ignoredEffectOff.reset();
    if (volumes.empty())
        return;

    // R6: what the base leaves off keeps the base's value
    const postresolve::PostResolveTable& table = postresolve::postResolveTable();
    std::array<bool, POST_FIELD_COUNT> allowed{};
    bool effectOn[32] = {};
    bool effectKnown[32] = {};
    const size_t n = PostFields::count();
    for (size_t i = 0; i < n; i++){
        const postresolve::PostEffect effect = table.effect[i];
        const size_t e = static_cast<size_t>(effect);
        if (!effectKnown[e]){
            effectKnown[e] = true;
            effectOn[e] = postresolve::postEffectOn(base, effect, lut);
        }
        allowed[i] = effectOn[e];
    }

    if (volumes.size() <= postresolve::kPostInlineVolumes){
        std::array<PostVolumeSample, postresolve::kPostInlineVolumes> sorted;
        std::copy(volumes.begin(), volumes.end(), sorted.begin());
        std::sort(sorted.begin(), sorted.begin() + volumes.size(), &postresolve::postVolumeBefore);
        for (size_t v = 0; v < volumes.size(); v++)
            postresolve::applyPostVolume(sorted[v], allowed, out);
    }else{
        std::vector<PostVolumeSample> sorted(volumes.begin(), volumes.end());
        std::sort(sorted.begin(), sorted.end(), &postresolve::postVolumeBefore);
        for (const PostVolumeSample& volume : sorted)
            postresolve::applyPostVolume(volume, allowed, out);
    }
    postresolve::keepPassesOn(base, out);
}

bool jasperengine::postFieldEffectOff(const PostProcessingSettings& base, size_t index, const CubeLut* lut, std::string* effect){
    if (index >= PostFields::count())
        return false;
    const postresolve::PostEffect kind = postresolve::postResolveTable().effect[index];
    if (kind == postresolve::PostEffect::None || postresolve::postEffectOn(base, kind, lut))
        return false;
    if (effect)
        *effect = postresolve::postEffectName(kind);
    return true;
}

std::string jasperengine::postEffectOffWarning(const std::string& effect){
    return effect + " is off in the scene's settings: turn it on there (at a strength above zero) to let volumes blend it";
}

float jasperengine::postVolumeDistance(const PostProcessingVolumeComponent& volume, const Transform& transform, const Vector3& camera){
    if (volume.shape == PostProcessingVolumeShape::GLOBAL)
        return 0.0f;
    return fogZoneDistance(postresolve::postAsFogZone(volume), transform, camera);
}

float jasperengine::postVolumeWeight(const PostProcessingVolumeComponent& volume, float distance){
    if (volume.shape == PostProcessingVolumeShape::GLOBAL)
        return std::clamp(volume.weight, 0.0f, 1.0f);
    return fogZoneWeight(postresolve::postAsFogZone(volume), distance);
}

// ---- PostProcessingScene ----

bool PostProcessingScene::needsResolve(Scene* scene){
    if (!scene || !scene->isComponentRegistered<PostProcessingVolumeComponent>())
        return false;
    auto volumes = scene->getComponentArray<PostProcessingVolumeComponent>();
    for (size_t i = 0; i < volumes->size(); i++){
        if (volumes->getComponentFromIndex(i).profile.isSet())
            return true;
    }
    return false;
}

bool PostProcessingScene::resolve(Scene* scene, const PostProcessingSettings& base, const Vector3& camera, PostProcessingResolve& out,
                                  const CubeLut* lut){
    std::vector<PostVolumeSample>& samples = postresolve::postSampleScratch();
    std::vector<std::shared_ptr<const PostProcessingProfileData>>& held = postresolve::postProfileScratch();
    samples.clear();
    held.clear();
    if (scene && scene->isComponentRegistered<PostProcessingVolumeComponent>()){
        auto volumes = scene->getComponentArray<PostProcessingVolumeComponent>();
        for (size_t i = 0; i < volumes->size(); i++){
            const PostProcessingVolumeComponent& volume = volumes->getComponentFromIndex(i);
            if (!volume.profile.isSet() || !(volume.weight > 0.0f))
                continue;
            const Entity entity = volumes->getEntity(i);
            const Transform* transform = scene->findComponent<Transform>(entity);
            if (!transform || !scene->isEntityActiveInHierarchy(entity))
                continue;
            std::shared_ptr<const PostProcessingProfileData> profile = PostProcessingProfileLibrary::getRef(volume.profile);
            if (!profile)
                continue;
            const float weight = postVolumeWeight(volume, postVolumeDistance(volume, *transform, camera));
            if (!(weight > 0.0f))
                continue;
            samples.push_back({entity, volume.priority, weight, profile.get()});
            held.push_back(std::move(profile));
        }
    }
    resolvePostProcessing(base, samples, out, lut);
    held.clear();
    return !samples.empty();
}

std::vector<PostVolumeState> PostProcessingScene::volumeStates(Scene* scene, const Vector3& camera){
    std::vector<PostVolumeState> states;
    if (!scene || !scene->isComponentRegistered<PostProcessingVolumeComponent>())
        return states;
    auto volumes = scene->getComponentArray<PostProcessingVolumeComponent>();
    for (size_t i = 0; i < volumes->size(); i++){
        const Entity entity = volumes->getEntity(i);
        const Transform* transform = scene->findComponent<Transform>(entity);
        if (!transform || !scene->isEntityActiveInHierarchy(entity))
            continue;
        const PostProcessingVolumeComponent& volume = volumes->getComponentFromIndex(i);
        PostVolumeState state;
        state.entity = entity;
        state.shape = volume.shape;
        state.priority = volume.priority;
        state.distance = postVolumeDistance(volume, *transform, camera);
        state.profileKey = postresolve::postRefKey(volume.profile);
        const std::shared_ptr<const PostProcessingProfileData> profile =
            volume.profile.isSet() ? PostProcessingProfileLibrary::getRef(volume.profile) : nullptr;
        state.profileMissing = volume.profile.isSet() && !profile;
        state.weight = profile ? postVolumeWeight(volume, state.distance) : 0.0f;
        states.push_back(std::move(state));
    }
    std::sort(states.begin(), states.end(), &postresolve::postVolumeStateBefore);
    return states;
}

float PostProcessingScene::currentWeight(Scene* scene, Entity entity){
    if (!scene || entity == NULL_ENTITY || !scene->isComponentRegistered<PostProcessingVolumeComponent>())
        return 0.0f;
    const PostProcessingVolumeComponent* volume = scene->findComponent<PostProcessingVolumeComponent>(entity);
    const Transform* transform = scene->findComponent<Transform>(entity);
    if (!volume || !transform || !scene->isEntityActiveInHierarchy(entity) || !volume->profile.isSet())
        return 0.0f;
    if (!PostProcessingProfileLibrary::getRef(volume->profile))
        return 0.0f;
    return postVolumeWeight(*volume, postVolumeDistance(*volume, *transform, FogScene::mainCameraPosition(scene)));
}

std::vector<std::string> PostProcessingScene::profileWarnings(Scene* scene, const PostProcessingProfileData& profile){
    std::vector<std::string> warnings;
    const PostProcessingSettings base = scene ? scene->getPostProcessing() : PostProcessingSettings();
    const size_t n = PostFields::count();
    for (size_t i = 0; i < n; i++){
        if (!profile.set.test(i))
            continue;
        std::string warning;
        std::string effect;
        if (!PostFields::isBlendable(i))
            warning = PostFields::baseOnlyWarning(i);
        else if (postFieldEffectOff(base, i, nullptr, &effect))
            warning = postEffectOffWarning(effect);
        if (!warning.empty() && std::find(warnings.begin(), warnings.end(), warning) == warnings.end())
            warnings.push_back(std::move(warning));
    }
    return warnings;
}

std::string PostProcessingScene::profileKey(const PostProcessingVolumeComponent& volume){
    return postresolve::postRefKey(volume.profile);
}
