// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Post-processing Volume resolve (docs/specs/scene-rendering-controls.md R1, R3-R6, AC1, AC2,
// AC21): Global, Box and Sphere weights, priority then entity order, the blend distance, skipped
// volumes, the reported sources; the pass set a blend can never change; its cost with 16 volumes.

#include "render/PostProcessingResolve.h"
#include "render/PostProcessingProfile.h"
#include "component/PostProcessingVolumeComponent.h"
#include "component/Transform.h"
#include "subsystem/RenderSystem.h"
#include "Scene.h"

#include "support/AllocationCounter.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace PostProcessingResolveTest_cpp {

using namespace jasperengine;

namespace {

    size_t fieldIndex(const char* name){
        size_t index = 0;
        EXPECT_TRUE(PostFields::find(name, index)) << name;
        return index;
    }

    PostProcessingProfileData exposureProfile(float exposure){
        PostProcessingSettings values;
        values.exposure = exposure;
        PostProcessingProfileData profile;
        profile.setFrom(values, fieldIndex("exposure"));
        return profile;
    }

    // a base whose colour curve is on (ACES), so a volume's exposure shows
    PostProcessingSettings curveBase(){
        PostProcessingSettings base;
        base.tonemap = TonemapMode::ACES;
        return base;
    }

    Entity makeVolume(Scene& scene, const Vector3& position, const PostProcessingVolumeComponent& volume){
        const Entity entity = scene.createEntity();
        scene.addComponent<Transform>(entity, {});
        Transform& transform = scene.getComponent<Transform>(entity);
        transform.position = position;
        transform.worldPosition = position;
        scene.addComponent<PostProcessingVolumeComponent>(entity, volume);
        return entity;
    }

    struct LibraryScope{
        LibraryScope(){ PostProcessingProfileLibrary::clear(); }
        ~LibraryScope(){ PostProcessingProfileLibrary::clear(); }
    };

    bool sameTiers(const PostProcessingTiers& a, const PostProcessingTiers& b){
        return a.tailColor == b.tailColor && a.tailGrade == b.tailGrade && a.uber == b.uber && a.uberFeatures == b.uberFeatures &&
               a.renderScale == b.renderScale && a.msaaSamples == b.msaaSamples && a.halationChain == b.halationChain &&
               a.dynamicResolution == b.dynamicResolution && a.paletteMissing == b.paletteMissing && a.depthOfField == b.depthOfField;
    }

    PostProcessingTiers tiersOf(const PostProcessingSettings& settings){
        return RenderSystem::getPostProcessingTiers(settings, nullptr, true);
    }

    // every effect on at a strength away from its threshold
    PostProcessingSettings everyEffectOn(){
        PostProcessingSettings s;
        s.exposure = 0.5f;
        s.tonemap = TonemapMode::ACES;
        s.colorGradingEnabled = true;
        s.contrast = 1.2f;
        s.monochromeEnabled = true;
        s.monochromeIntensity = 0.5f;
        s.vignetteEnabled = true;
        s.ditherEnabled = true;
        s.fxaaEnabled = true;
        s.chromaticAberrationEnabled = true;
        s.pixelateEnabled = true;
        s.crtEnabled = true;
        s.edgeDetectEnabled = true;
        s.cavityEnabled = true;
        s.filmGrainEnabled = true;
        s.filmDamageEnabled = true;
        s.sharpenEnabled = true;
        s.bloomEnabled = true;
        s.blurEnabled = true;
        s.depthOfFieldEnabled = true;
        s.halationEnabled = true;
        s.glitchEnabled = true;
        s.paletteEnabled = true;
        s.palette = AssetRef("palettes/x.palette");
        return s;
    }

    // every effect switched on with its strength at the threshold (off as far as the passes go)
    PostProcessingSettings everyEffectAtZero(){
        PostProcessingSettings s = everyEffectOn();
        s.exposure = 0.0f;
        s.tonemap = TonemapMode::NONE;
        s.contrast = 1.0f;
        s.monochromeIntensity = 0.0f;
        s.vignetteIntensity = 0.0f;
        s.chromaticAberrationIntensity = 0.0f;
        s.pixelateSize = 1.0f;
        s.edgeDetectIntensity = 0.0f;
        s.filmGrainIntensity = 0.0f;
        s.filmDamageIntensity = 0.0f;
        s.filmGateWeave = 0.0f;
        s.sharpenIntensity = 0.0f;
        s.bloomIntensity = 0.0f;
        s.halationIntensity = 0.0f;
        s.vhsEnabled = true;
        s.vhsIntensity = 0.0f;
        return s;
    }

}

TEST(PostProcessingResolve, GlobalBoxAndSphereWeights){
    Transform transform;
    transform.worldPosition = Vector3(0.0f, 0.0f, 0.0f);
    PostProcessingVolumeComponent volume;

    // Global: its weight everywhere
    volume.weight = 0.6f;
    EXPECT_FLOAT_EQ(postVolumeDistance(volume, transform, Vector3(1000.0f, 0.0f, 0.0f)), 0.0f);
    EXPECT_FLOAT_EQ(postVolumeWeight(volume, 0.0f), 0.6f);
    volume.weight = 3.0f;
    EXPECT_FLOAT_EQ(postVolumeWeight(volume, 0.0f), 1.0f) << "the weight is 0..1";
    volume.weight = 1.0f;

    // Box: inside and on the surface its weight, then linear over the blend distance
    volume.shape = PostProcessingVolumeShape::BOX;
    volume.size = Vector3(10.0f, 10.0f, 10.0f);
    volume.blendDistance = 5.0f;
    const float expected[][2] = {{0.0f, 1.0f}, {5.0f, 1.0f}, {6.25f, 0.75f}, {7.5f, 0.5f}, {8.75f, 0.25f}, {10.0f, 0.0f}, {30.0f, 0.0f}};
    for (const auto& row : expected){
        const Vector3 camera(row[0], 0.0f, 0.0f);
        EXPECT_NEAR(postVolumeWeight(volume, postVolumeDistance(volume, transform, camera)), row[1], 1e-5f) << row[0];
    }
    // blend distance 0: a hard switch at the surface
    volume.blendDistance = 0.0f;
    EXPECT_FLOAT_EQ(postVolumeWeight(volume, postVolumeDistance(volume, transform, Vector3(4.99f, 0.0f, 0.0f))), 1.0f);
    EXPECT_FLOAT_EQ(postVolumeWeight(volume, postVolumeDistance(volume, transform, Vector3(5.01f, 0.0f, 0.0f))), 0.0f);
    volume.blendDistance = 5.0f;

    // Sphere of that size: radius 5; a non-uniform scale makes it the ellipsoid
    volume.shape = PostProcessingVolumeShape::SPHERE;
    EXPECT_NEAR(postVolumeDistance(volume, transform, Vector3(0.0f, 7.5f, 0.0f)), 2.5f, 1e-5f);
    EXPECT_NEAR(postVolumeWeight(volume, 2.5f), 0.5f, 1e-6f);
    EXPECT_FLOAT_EQ(postVolumeDistance(volume, transform, Vector3(3.0f, 3.0f, 0.0f)), 0.0f);
    transform.worldScale = Vector3(2.0f, 1.0f, 1.0f);
    EXPECT_NEAR(postVolumeDistance(volume, transform, Vector3(9.0f, 0.0f, 0.0f)), 0.0f, 1e-5f) << "10 m along the scaled axis";
}

TEST(PostProcessingResolve, BlendDistanceIsLinearOnAScene){
    LibraryScope library;
    PostProcessingProfileLibrary::set("cave.postprofile", exposureProfile(-2.0f));
    Scene scene;
    PostProcessingVolumeComponent volume;
    volume.shape = PostProcessingVolumeShape::BOX;
    volume.blendDistance = 10.0f;
    volume.profile = "cave.postprofile";
    const Entity entity = makeVolume(scene, Vector3(0.0f, 0.0f, 0.0f), volume);

    PostProcessingResolve out;
    for (const auto& [x, weight] : std::vector<std::pair<float, float>>{{0.0f, 1.0f}, {10.0f, 0.5f}, {12.5f, 0.25f}}){
        ASSERT_TRUE(PostProcessingScene::resolve(&scene, curveBase(), Vector3(x, 0.0f, 0.0f), out)) << x;
        EXPECT_NEAR(out.resolved.exposure, -2.0f * weight, 1e-5f) << x;
        EXPECT_EQ(out.source[fieldIndex("exposure")], entity);
    }
    // outside the shell: nothing resolves, the base is what comes out
    EXPECT_FALSE(PostProcessingScene::resolve(&scene, curveBase(), Vector3(30.0f, 0.0f, 0.0f), out));
    EXPECT_FLOAT_EQ(out.resolved.exposure, 0.0f);
    EXPECT_EQ(out.source[fieldIndex("exposure")], Entity(NULL_ENTITY));

    const std::vector<PostVolumeState> states = PostProcessingScene::volumeStates(&scene, Vector3(10.0f, 0.0f, 0.0f));
    ASSERT_EQ(states.size(), 1u);
    EXPECT_EQ(states[0].entity, entity);
    EXPECT_EQ(states[0].shape, PostProcessingVolumeShape::BOX);
    EXPECT_NEAR(states[0].distance, 5.0f, 1e-5f);
    EXPECT_NEAR(states[0].weight, 0.5f, 1e-5f);
    EXPECT_EQ(states[0].profileKey, "cave.postprofile");
}

TEST(PostProcessingResolve, PriorityThenEntityId){
    const PostProcessingProfileData dark = exposureProfile(-2.0f);
    const PostProcessingProfileData bright = exposureProfile(1.0f);
    const PostProcessingSettings base = curveBase();
    PostProcessingResolve out;

    // the higher priority applies last, whatever order the volumes come in
    const PostVolumeSample byPriority[] = {{Entity(1), 2, 1.0f, &dark}, {Entity(2), 1, 1.0f, &bright}};
    resolvePostProcessing(base, byPriority, out);
    EXPECT_FLOAT_EQ(out.resolved.exposure, -2.0f);
    EXPECT_EQ(out.source[fieldIndex("exposure")], Entity(1));

    // the same priority: the higher entity id applies last
    const PostVolumeSample byEntity[] = {{Entity(10), 0, 1.0f, &dark}, {Entity(5), 0, 1.0f, &bright}};
    resolvePostProcessing(base, byEntity, out);
    EXPECT_FLOAT_EQ(out.resolved.exposure, -2.0f);
    EXPECT_EQ(out.source[fieldIndex("exposure")], Entity(10));

    // half weights stack in that order: bright (priority 5) over dark (1) over the base's 0
    const PostVolumeSample halves[] = {{Entity(3), 5, 0.5f, &bright}, {Entity(4), 1, 0.5f, &dark}};
    resolvePostProcessing(base, halves, out);
    EXPECT_NEAR(out.resolved.exposure, (0.0f + (-2.0f - 0.0f) * 0.5f) + (1.0f - -1.0f) * 0.5f, 1e-6f);
    EXPECT_EQ(out.source[fieldIndex("exposure")], Entity(3));

    // on a scene, ordered the same way
    LibraryScope library;
    PostProcessingProfileLibrary::set("dark.postprofile", dark);
    PostProcessingProfileLibrary::set("bright.postprofile", bright);
    Scene scene;
    PostProcessingVolumeComponent high;
    high.priority = 3;
    high.profile = "dark.postprofile";
    PostProcessingVolumeComponent low;
    low.priority = -1;
    low.profile = "bright.postprofile";
    const Entity highEntity = makeVolume(scene, Vector3(0.0f, 0.0f, 0.0f), high);
    makeVolume(scene, Vector3(0.0f, 0.0f, 0.0f), low);
    ASSERT_TRUE(PostProcessingScene::resolve(&scene, base, Vector3(0.0f, 0.0f, 0.0f), out));
    EXPECT_FLOAT_EQ(out.resolved.exposure, -2.0f);
    EXPECT_EQ(out.source[fieldIndex("exposure")], highEntity);
}

TEST(PostProcessingResolve, WeightZeroAndMissingProfileAreSkipped){
    LibraryScope library;
    PostProcessingProfileLibrary::set("dark.postprofile", exposureProfile(-2.0f));
    Scene scene;
    PostProcessingVolumeComponent none;
    const Entity noProfile = makeVolume(scene, Vector3(0.0f, 0.0f, 0.0f), none);
    EXPECT_FALSE(PostProcessingScene::needsResolve(&scene)) << "no volume with a profile: no resolve (R48)";

    PostProcessingVolumeComponent zero;
    zero.weight = 0.0f;
    zero.profile = "dark.postprofile";
    makeVolume(scene, Vector3(0.0f, 0.0f, 0.0f), zero);
    PostProcessingVolumeComponent gone;
    gone.profile = "gone.postprofile";
    const Entity goneEntity = makeVolume(scene, Vector3(0.0f, 0.0f, 0.0f), gone);
    EXPECT_TRUE(PostProcessingScene::needsResolve(&scene));

    PostProcessingResolve out;
    EXPECT_FALSE(PostProcessingScene::resolve(&scene, curveBase(), Vector3(0.0f, 0.0f, 0.0f), out));
    EXPECT_FLOAT_EQ(out.resolved.exposure, 0.0f);
    const std::vector<PostVolumeState> states = PostProcessingScene::volumeStates(&scene, Vector3(0.0f, 0.0f, 0.0f));
    ASSERT_EQ(states.size(), 3u);
    for (const PostVolumeState& state : states){
        EXPECT_FLOAT_EQ(state.weight, 0.0f) << state.entity;
        EXPECT_EQ(state.profileMissing, state.entity == goneEntity) << state.entity;
    }
    EXPECT_FLOAT_EQ(PostProcessingScene::currentWeight(&scene, noProfile), 0.0f);

    // a sample without a profile or of weight 0 does nothing
    const PostProcessingProfileData dark = exposureProfile(-2.0f);
    const PostVolumeSample samples[] = {{Entity(1), 0, 0.0f, &dark}, {Entity(2), 0, 1.0f, nullptr}};
    resolvePostProcessing(curveBase(), samples, out);
    EXPECT_FLOAT_EQ(out.resolved.exposure, 0.0f);
    EXPECT_EQ(out.source[fieldIndex("exposure")], Entity(NULL_ENTITY));
}

TEST(PostProcessingResolve, SourcesAndIgnoredFieldsAreReported){
    PostProcessingSettings values;
    values.exposure = -1.0f;
    values.vignetteIntensity = 0.8f;
    values.bloomEnabled = true;
    PostProcessingProfileData profile;
    profile.setFrom(values, fieldIndex("exposure"));
    profile.setFrom(values, fieldIndex("vignetteIntensity"));
    profile.setFrom(values, fieldIndex("bloomEnabled"));

    // the base has the curve on, the vignette off
    PostProcessingResolve out;
    const PostVolumeSample samples[] = {{Entity(7), 0, 1.0f, &profile}};
    resolvePostProcessing(curveBase(), samples, out);
    EXPECT_FLOAT_EQ(out.resolved.exposure, -1.0f);
    EXPECT_EQ(postFieldSourceName(out.source[fieldIndex("exposure")]), "volume:7");
    // R6: an effect the base leaves off keeps the base's value
    EXPECT_FLOAT_EQ(out.resolved.vignetteIntensity, PostProcessingSettings().vignetteIntensity);
    EXPECT_EQ(postFieldSourceName(out.source[fieldIndex("vignetteIntensity")]), "scene");
    EXPECT_TRUE(out.ignoredEffectOff.test(fieldIndex("vignetteIntensity")));
    // R3: a switch is the scene's
    EXPECT_FALSE(out.resolved.bloomEnabled);
    EXPECT_TRUE(out.ignoredBaseOnly.test(fieldIndex("bloomEnabled")));

    std::string effect;
    EXPECT_TRUE(postFieldEffectOff(curveBase(), fieldIndex("vignetteIntensity"), nullptr, &effect));
    EXPECT_EQ(effect, "Vignette");
    EXPECT_FALSE(postFieldEffectOff(curveBase(), fieldIndex("exposure")));
    EXPECT_NE(postEffectOffWarning(effect).find("Vignette is off in the scene's settings"), std::string::npos);
    EXPECT_NE(PostFields::baseOnlyWarning(fieldIndex("bloomEnabled")).find("taken from the scene's settings only"), std::string::npos);

    // the warnings a profile gets over a scene's settings: one per field
    Scene scene;
    const std::vector<std::string> warnings = PostProcessingScene::profileWarnings(&scene, profile);
    ASSERT_EQ(warnings.size(), 3u) << "exposure (curve off in a new scene), vignette, bloom_enabled";
}

TEST(PostProcessingResolve, BlendableFieldsNeverChangeThePassSet){
    // R3: every Bool, enum, integer and asset field is base-only, and the render scales
    const std::vector<PostProcessingSettings::Field>& fields = PostProcessingSettings::getFields();
    ASSERT_EQ(fields.size(), POST_FIELD_COUNT) << "POST_FIELD_COUNT follows PostProcessingSettings' field table";
    for (size_t i = 0; i < fields.size(); i++){
        const bool numeric = fields[i].type == PostProcessingSettings::FieldType::Float ||
                             fields[i].type == PostProcessingSettings::FieldType::Vector3;
        if (!numeric){
            EXPECT_FALSE(PostFields::isBlendable(i)) << fields[i].name;
        }
    }
    EXPECT_FALSE(PostFields::isBlendable(fieldIndex("renderScale")));
    EXPECT_FALSE(PostFields::isBlendable(fieldIndex("dynamicResolutionMinScale")));
    EXPECT_TRUE(PostFields::isBlendable(fieldIndex("exposure")));

    // D2: a volume blending any blendable field from the base to either end of its range, at any
    // weight, leaves the pass and variant set as the base's, whatever the base turns on
    const PostProcessingSettings bases[] = {PostProcessingSettings(), everyEffectOn(), everyEffectAtZero()};
    int checked = 0;
    for (const PostProcessingSettings& base : bases){
        const PostProcessingTiers expected = tiersOf(base);
        for (size_t i = 0; i < fields.size(); i++){
            if (!PostFields::isBlendable(i))
                continue;
            for (const float end : {fields[i].minValue, fields[i].maxValue}){
                PostProcessingSettings target;
                if (fields[i].type == PostProcessingSettings::FieldType::Float)
                    *(float*)fields[i].ref(target) = end;
                else
                    *(Vector3*)fields[i].ref(target) = Vector3(end, end, end);
                PostProcessingProfileData profile;
                profile.setFrom(target, i);
                for (const float weight : {0.5f, 1.0f}){
                    const PostVolumeSample samples[] = {{Entity(1), 0, weight, &profile}};
                    PostProcessingResolve out;
                    resolvePostProcessing(base, samples, out);
                    EXPECT_TRUE(sameTiers(tiersOf(out.resolved), expected)) << fields[i].name << " to " << end << " at " << weight;
                    checked++;
                }
            }
        }
    }
    EXPECT_GT(checked, 300);

    // and every blendable field at once to its low end, over a base with everything on
    PostProcessingProfileData all;
    PostProcessingSettings low;
    for (size_t i = 0; i < fields.size(); i++){
        if (!PostFields::isBlendable(i))
            continue;
        if (fields[i].type == PostProcessingSettings::FieldType::Float)
            *(float*)fields[i].ref(low) = fields[i].minValue;
        else
            *(Vector3*)fields[i].ref(low) = Vector3(fields[i].minValue, fields[i].minValue, fields[i].minValue);
        all.setFrom(low, i);
    }
    const PostVolumeSample samples[] = {{Entity(1), 0, 1.0f, &all}};
    PostProcessingResolve out;
    resolvePostProcessing(everyEffectOn(), samples, out);
    EXPECT_TRUE(sameTiers(tiersOf(out.resolved), tiersOf(everyEffectOn())));
}

TEST(PostProcessingResolve, Bench){
    // R49: the resolve of 16 volumes at the main camera, <= 0.05 ms on the desktop reference
    LibraryScope library;
    Scene scene;
    PostProcessingSettings base = everyEffectOn();
    base.palette = AssetRef();
    base.paletteEnabled = false;
    for (int i = 0; i < 16; i++){
        PostProcessingSettings values;
        values.exposure = -0.1f * (float)i;
        values.contrast = 1.0f + 0.01f * (float)i;
        values.vignetteIntensity = 0.02f * (float)i;
        values.bloomTint = Vector3(1.0f, 0.9f, 0.8f);
        values.saturation = 0.9f;
        const std::string path = "PostProcessingProfiles/volume" + std::to_string(i) + ".postprofile";
        PostProcessingProfileLibrary::set(path, PostProcessingProfileData::fromSettings(values, path));
        PostProcessingVolumeComponent volume;
        volume.shape = i % 4 == 0 ? PostProcessingVolumeShape::GLOBAL : (i % 2 ? PostProcessingVolumeShape::BOX : PostProcessingVolumeShape::SPHERE);
        volume.priority = i % 3;
        volume.blendDistance = 40.0f;
        volume.weight = 0.5f;
        volume.profile = path;
        makeVolume(scene, Vector3((float)i * 4.0f, 0.0f, 0.0f), volume);
    }

    PostProcessingResolve out;
    const Vector3 camera(30.0f, 0.0f, 0.0f);
    ASSERT_TRUE(PostProcessingScene::resolve(&scene, base, camera, out));   // warm the scratch buffers
    int active = 0;
    for (const PostVolumeState& state : PostProcessingScene::volumeStates(&scene, camera))
        active += state.weight > 0.0f ? 1 : 0;
    EXPECT_EQ(active, 16);

    constexpr int runs = 20000;
    testsupport::ThreadAllocationCount allocations;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < runs; i++)
        PostProcessingScene::resolve(&scene, base, camera, out);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / runs;
    std::printf("[bench] PostProcessingScene::resolve, 16 volumes: %.5f ms (budget 0.05 ms)\n", ms);
    EXPECT_EQ(allocations.count(), 0u);
    if (testsupport::perfSlack() > 0.0){
        EXPECT_LE(ms, 0.05 * testsupport::perfSlack());
    }
}

}  // namespace PostProcessingResolveTest_cpp
