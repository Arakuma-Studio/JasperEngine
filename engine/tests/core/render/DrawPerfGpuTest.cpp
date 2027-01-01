// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Cheaper frames (docs/superpowers/specs/2026-11-04-draw-perf-design.md), with GPU Instancing off
// so that each draw is one draw: a pass applies a pipeline and bindings equal to the ones it
// applied last only once (SokolSystem's applied state), the opaque queue is culled before its sort
// and sorted by distance band and render state, a rigid mesh's bounds ignore a bone palette it
// holds, the swapchain's pipelines are not made while the frame draws into an engine framebuffer,
// and a scene lit by directional lights alone draws the built-in Lit's 'Dlo' variant (the same
// image), a fork of today's Lit too. Every test here fails without these changes.
// glcore and Vulkan.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/Transform.h"
#include "device/Device.h"
#include "texture/Framebuffer.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Model.h"
#include "object/Primitive.h"
#include "render/LightingTiers.h"
#include "pool/ShaderPool.h"
#include "render/ShaderRender.h"
#include "render/SystemRender.h"
#include "shader/RuntimeShaderCompiler.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <vector>

namespace DrawPerfGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // MESH 'Dlo' (ShaderPool::getDirectionalOnlyProperty), by its number: older engines have no name for it
    constexpr uint64_t DRAW_PERF_DIRECTIONAL_ONLY_BIT = 1ull << 44;

    std::vector<uint8_t> readDrawPerfTarget(){
        Framebuffer& target = GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
        return rgba;
    }

    class DrawPerfGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        std::vector<std::unique_ptr<Light>> lights;
        std::vector<std::unique_ptr<Primitive>> boxes;
        std::vector<std::unique_ptr<Model>> models;

        void SetUp() override{
            scene.setBackgroundColor(0.1f, 0.1f, 0.12f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 30.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            // each draw one draw (S55's batches would merge the equal ones)
            Engine::setGpuInstancingEnabled(false);
            Engine::setScene(&scene);
        }

        void TearDown() override{
            boxes.clear();
            models.clear();
            lights.clear();
            Engine::removeScene(&scene);
            Engine::setGpuInstancingEnabled(true);
            Engine::setDynamicBatching(true);
            LightingTiers::setLightMode(LightMode::AUTOMATIC);
            RenderSystem::setObjectScanEnabled(true);
        }

        Light& sun(bool shadows){
            lights.push_back(std::make_unique<Light>(&scene));
            Light& light = *lights.back();
            light.setType(LightType::DIRECTIONAL);
            light.setDirection(-0.3f, -1.0f, -0.4f);
            light.setIntensity(1.5f);
            light.setShadows(shadows);
            return light;
        }

        Primitive& box(float x, float y, float z, bool lit){
            boxes.push_back(std::make_unique<Primitive>(&scene));
            Primitive& made = *boxes.back();
            made.createBox(0.6f, 0.6f, 0.6f);
            made.setColor(0.8f, 0.5f, 0.2f);
            made.setReceiveLights(lit);
            made.setPosition(x, y, z);
            return made;
        }

        void settle(){
            Scene* current = &scene;
            ASSERT_TRUE(GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            })) << "the scene never finished loading";
            GpuEnvironment::drawFrames(2);
        }

        // the mean luminance of the target's centre (a 20 x 20 square)
        float centreLuminance(){
            const std::vector<uint8_t> rgba = readDrawPerfTarget();
            Framebuffer& target = GpuEnvironment::target();
            const int width = (int)target.getWidth();
            const int height = (int)target.getHeight();
            double sum = 0.0;
            int count = 0;
            for (int y = height / 2 - 10; y < height / 2 + 10; y++){
                for (int x = width / 2 - 10; x < width / 2 + 10; x++){
                    const uint8_t* p = rgba.data() + ((size_t)y * width + x) * 4;
                    sum += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
                    count++;
                }
            }
            return count ? (float)(sum / count) : 0.0f;
        }

        // a grid of boxes, as many as update() scans on the jobs
        void boxGrid(int count, bool lit){
            for (int i = 0; i < count; i++)
                box(-10.0f + 0.5f * (float)(i % 40), -6.0f + 0.5f * (float)(i / 40 % 25), -(float)(i / 1000) * 2.0f, lit);
        }

        const RenderObjectUpdateStats& objectStats(){
            return scene.getSystem<RenderSystem>()->getObjectUpdateStats();
        }

        static size_t differingBytes(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
            if (a.size() != b.size())
                return std::max(a.size(), b.size());
            size_t differ = 0;
            for (size_t i = 0; i < a.size(); i++)
                differ += a[i] != b[i];
            return differ;
        }

        // the last frame's pipelines and bindings applied and draws, every pass
        RenderStats frameStats(){
            return SystemRender::getRenderStats(SystemRender::FRAME_STATS_FRAME);
        }
    };

}

TEST_F(DrawPerfGpu, RepeatedDrawsApplyStateOnce){
    JASPER_REQUIRE_GPU();
    sun(false);
    // 30 Models of one file: one set of vertex and index buffers (MeshBufferPool), one material, so
    // one pipeline and equal bindings, all in one distance band
    for (int i = 0; i < 30; i++){
        models.push_back(std::make_unique<Model>(&scene));
        ASSERT_TRUE(models.back()->loadModel(JASPER_TEST_REPO_DIR "/engine/tests/core/fixtures/gltf/s41/dedup_sphere.obj"));
        models.back()->setPosition(-5.0f + 2.0f * (float)(i % 6), -4.0f + 2.0f * (float)(i / 6), 0.0f);
        models.back()->setScale(0.4f);
    }
    settle();
    const RenderStats stats = frameStats();
    std::printf("[draw-perf] 30 equal Models: %u draws, %u pipelines and %u bindings applied\n", stats.draws,
                stats.pipelinesApplied, stats.bindingsApplied);
    ASSERT_GE(stats.draws, 30u);
    EXPECT_LT(stats.pipelinesApplied * 4, stats.draws) << "a pipeline applied again for equal draws";
    EXPECT_LT(stats.bindingsApplied * 2, stats.draws) << "bindings applied again for equal draws";
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, SortGroupsStatesInABand){
    JASPER_REQUIRE_GPU();
    sun(false);
    // 20 boxes along the view, alternately lit and unlit (two pipelines), nearest first alternating;
    // their nearest points 16.7 to 22.5 m from the camera: one distance band (16 to 32 m)
    for (int i = 0; i < 20; i++)
        box(-3.0f + 0.3f * (float)i, 0.0f, 13.0f - 0.3f * (float)i, i % 2 == 0);
    settle();
    // the colour pass: the one that drew the boxes
    const PassList list = SystemRender::getPassList(SystemRender::FRAME_STATS_FRAME, false);
    const PassRecord* colour = nullptr;
    for (const PassRecord& pass : list.passes){
        if (pass.executed && (!colour || pass.draws > colour->draws))
            colour = &pass;
    }
    ASSERT_NE(colour, nullptr);
    std::printf("[draw-perf] 20 alternating boxes: the colour pass '%s' drew %u with %u pipelines applied\n", colour->label,
                colour->draws, colour->pipelines);
    ASSERT_GE(colour->draws, 20u);
    EXPECT_LE(colour->pipelines, 2u) << "the two states of one band were not drawn as two runs";
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, OpaqueQueueIsCulledBeforeTheSort){
    JASPER_REQUIRE_GPU();
    sun(false);
    // 10 in front of the camera, 90 behind it
    for (int i = 0; i < 100; i++){
        const float z = (i < 10) ? 0.0f : 40.0f + (float)i;
        box(-4.5f + (float)(i % 10), 0.0f, z, true);
    }
    settle();
    const Engine::FrameStats& frame = Engine::getFrameStats();
    std::printf("[draw-perf] 100 boxes, 90 behind the camera: %u visible, %u culled by the visible list\n", frame.visible, frame.culled);
    EXPECT_GE(frame.culled, 90u) << "the queue was not culled before its sort";
    EXPECT_NO_ENGINE_ERRORS();
}

// The visible list culls a mesh's submeshes by their own bounds. MeshComponent keeps each Submesh in
// its own allocation (StableArray), so the bounds are gathered for it rather than walked by a stride
// from the first submesh, which read past it into other memory (AddressSanitizer: heap-buffer-overflow
// in AABB::isNull from VisibleList::cull). One mesh, three triangles: the middle one 1000 m to the side
TEST_F(DrawPerfGpu, SubmeshesAreCulledByTheirOwnBounds){
    JASPER_REQUIRE_GPU();
    sun(false);
    models.push_back(std::make_unique<Model>(&scene));
    ASSERT_TRUE(models.back()->loadModel(JASPER_TEST_REPO_DIR "/engine/tests/core/fixtures/gltf/three_primitives_apart.gltf"));
    settle();
    const Engine::FrameStats& frame = Engine::getFrameStats();
    std::printf("[draw-perf] one mesh, three submeshes, one 1000 m away: %u visible, %u culled\n", frame.visible, frame.culled);
    // per pass that draws the mesh: the two in view kept, the one 1000 m to the side culled
    EXPECT_GT(frame.culled, 0u) << "the submesh 1000 m to the side";
    EXPECT_EQ(frame.visible, 2u * frame.culled) << "two kept for each one culled";
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, RigidMeshIgnoresABonePalette){
    JASPER_REQUIRE_GPU();
    Primitive& rigid = box(0.0f, 0.0f, 0.0f, true);
    settle();
    MeshComponent& mesh = rigid.getComponent<MeshComponent>();
    for (unsigned int s = 0; s < mesh.numSubmeshes; s++)
        ASSERT_FALSE(mesh.submeshes[s].hasSkinning);
    // a palette entry it holds (a posed palette read from a file, a script's write) moves nothing:
    // its vertices have no bones
    mesh.bonesMatrix[3] = Matrix4::scaleMatrix(Vector3(5.0f, 5.0f, 5.0f));
    rigid.setPosition(1.0f, 0.0f, 0.0f);
    GpuEnvironment::drawFrames(2);
    const Transform& transform = rigid.getComponent<Transform>();
    const AABB expected = transform.modelMatrix * mesh.aabb;
    EXPECT_TRUE(mesh.skinnedAABB.isNull());
    EXPECT_NEAR(mesh.worldAABB.getMinimum().x, expected.getMinimum().x, 1e-4f);
    EXPECT_NEAR(mesh.worldAABB.getMaximum().x, expected.getMaximum().x, 1e-4f);
    EXPECT_NEAR(mesh.worldAABB.getMaximum().y, expected.getMaximum().y, 1e-4f);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, SunOnlySceneDrawsDirectionalOnly){
    JASPER_REQUIRE_GPU();
    sun(true);
    Primitive& made = box(0.0f, 0.0f, 0.0f, true);
    settle();
    const Submesh& submesh = made.getComponent<MeshComponent>().submeshes[0];
    EXPECT_NE(submesh.shaderProperties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u) << "a sun-only scene's Lit is not 'Dlo'";
    EXPECT_EQ(ShaderPool::getShaderPropertyName(ShaderType::MESH, 44), "Dlo");

    // a point light, even switched off, takes the general variant
    lights.push_back(std::make_unique<Light>(&scene));
    lights.back()->setType(LightType::POINT);
    lights.back()->setEnabled(false);
    settle();
    EXPECT_EQ(made.getComponent<MeshComponent>().submeshes[0].shaderProperties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u)
        << "a point light in the scene, and the Lit is still 'Dlo'";

    // and keeps it until the scene loads again: lights that come and go reload nothing
    lights.pop_back();
    settle();
    EXPECT_EQ(made.getComponent<MeshComponent>().submeshes[0].shaderProperties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u)
        << "the point light gone, and the Lit is 'Dlo' again (every mesh reloaded)";
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, DirectionalOnlyDrawsTheSameImage){
    JASPER_REQUIRE_GPU();
    // the object lists, not Tiled (a point light under Automatic would draw the general variant's
    // tiled form)
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    sun(true);
    for (int i = 0; i < 6; i++)
        box(-3.0f + 1.2f * (float)i, -0.5f + 0.2f * (float)i, 26.0f - 0.5f * (float)i, true).setScale(1.5f);
    settle();
    ASSERT_NE(boxes[0]->getComponent<MeshComponent>().submeshes[0].shaderProperties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u);
    const std::vector<uint8_t> directional = readDrawPerfTarget();
    // the general variant: a point light that gives no light
    lights.push_back(std::make_unique<Light>(&scene));
    lights.back()->setType(LightType::POINT);
    lights.back()->setEnabled(false);
    settle();
    const uint64_t general = boxes[0]->getComponent<MeshComponent>().submeshes[0].shaderProperties;
    ASSERT_EQ(general & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u);
    ASSERT_EQ(general & ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS), 0u);
    const std::vector<uint8_t> generalImage = readDrawPerfTarget();
    ASSERT_EQ(generalImage.size(), directional.size());
    size_t differing = 0;
    for (size_t i = 0; i < generalImage.size(); i++){
        const int d = (int)generalImage[i] - (int)directional[i];
        if (d > 1 || d < -1)
            differing++;
    }
    EXPECT_EQ(differing, 0u) << "the 'Dlo' variant draws another image";
    LightingTiers::setLightMode(LightMode::AUTOMATIC);
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, ArrivingPointLightIsDrawnByDirectionalOnlyMeshes){
    JASPER_REQUIRE_GPU();
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    sun(false).setIntensity(0.2f);
    Primitive& lit = box(0.0f, 0.0f, 24.0f, true);
    lit.setScale(3.0f);
    settle();
    ASSERT_NE(lit.getComponent<MeshComponent>().submeshes[0].shaderProperties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u);
    const float before = centreLuminance();
    // a bright point light in front of the box: the very next frame shows it, whether the box
    // still draws 'Dlo' (the light in its ambient) or already the general variant
    lights.push_back(std::make_unique<Light>(&scene));
    Light& bulb = *lights.back();
    bulb.setType(LightType::POINT);
    bulb.setPosition(0.0f, 0.0f, 27.0f);
    bulb.setRange(20.0f);
    bulb.setIntensity(30.0f);
    GpuEnvironment::drawFrames(1);
    const float arriving = centreLuminance();
    settle();
    const float settled = centreLuminance();
    std::printf("[draw-perf] a point light arriving: luminance %.1f before, %.1f its first frame, %.1f settled\n", before, arriving, settled);
    EXPECT_GT(arriving, before + 10.0f) << "the arriving point light was not drawn";
    EXPECT_GT(settled, before + 10.0f);
    LightingTiers::setLightMode(LightMode::AUTOMATIC);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    // shaders/litFork: today's Lit, as fork_shader copies it; oldFork/litFork: with its own copy of a
    // lights.glsl from before the one-light variants
    bool readLitFork(const std::string& path, std::string& content){
        if (path == "oldFork/includes/lights.glsl"){
            std::ifstream in(JASPER_TEST_SOURCE_DIR "/fixtures/shader/old_lights_fork/includes/lights.glsl");
            content.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            return !content.empty();
        }
        const auto& sources = ShaderVariantCompiler::getLibrarySources();
        const bool fork = path.rfind("shaders/litFork.", 0) == 0 || path.rfind("oldFork/litFork.", 0) == 0;
        const auto source = fork ? sources.find("mesh" + path.substr(path.rfind('.'))) : sources.end();
        if (source == sources.end())
            return false;
        content = source->second;
        return true;
    }

}

// an unmodified fork of Lit draws 'Dlo' under a sun, and a point light added at run time, as the
// built-in Lit does
TEST_F(DrawPerfGpu, AForkOfLitDrawsDirectionalOnlyAndAnArrivingPointLight){
    JASPER_REQUIRE_GPU();
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    ShaderManifests::setForkReader(readLitFork);
    ShaderManifests::clearForks();
    sun(true).setIntensity(0.4f);
    for (int i = 0; i < 4; i++)
        box(-1.8f + 1.2f * (float)i, -0.3f + 0.2f * (float)i, 26.0f - 0.5f * (float)i, true).setScale(1.5f);
    const auto draw = [&](const std::string& shader, bool directionalOnly){
        for (const auto& made : boxes)
            made->setCustomShader(shader);
        settle();
        const uint64_t properties = boxes[0]->getComponent<MeshComponent>().submeshes[0].shaderProperties;
        EXPECT_EQ((properties & DRAW_PERF_DIRECTIONAL_ONLY_BIT) != 0, directionalOnly) << "'" << shader << "'";
        return readDrawPerfTarget();
    };
    const std::vector<uint8_t> builtinSun = draw("", true);
    EXPECT_EQ(differingBytes(builtinSun, draw("shaders/litFork", true)), 0u) << "the fork draws another image under the sun";

    // the point light arrives while the fork draws 'Dlo'
    lights.push_back(std::make_unique<Light>(&scene));
    Light& bulb = *lights.back();
    bulb.setType(LightType::POINT);
    bulb.setPosition(0.0f, 1.0f, 28.0f);
    bulb.setRange(20.0f);
    bulb.setIntensity(20.0f);
    settle();
    const std::vector<uint8_t> forkBulb = draw("shaders/litFork", false);
    EXPECT_GT(differingBytes(builtinSun, forkBulb), 1000u) << "the arriving point light was not drawn";
    EXPECT_EQ(differingBytes(forkBulb, draw("", false)), 0u) << "the fork draws the point light another way";
    ShaderManifests::setForkReader(nullptr);
    ShaderManifests::clearForks();
    EXPECT_NO_ENGINE_ERRORS();
}

// a scene of one light without shadows draws with light loops of one turn ('Lim', LIGHT_CAPACITY 1): the
// built-in Lit, forks of it and the library's lit shaders. The image is the one the variant for several
// lights draws, and a second light added at run time is drawn from its first frame on
TEST_F(DrawPerfGpu, OneLightDrawsTheSameImageAndASecondOneIsDrawn){
    JASPER_REQUIRE_GPU();
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    ShaderManifests::setForkReader(readLitFork);
    ShaderManifests::clearForks();
    sun(false).setIntensity(0.4f);
    for (int i = 0; i < 4; i++)
        box(-1.2f + 1.2f * (float)i, -0.2f + 0.2f * (float)i, 26.0f - 0.5f * (float)i, true).setScale(1.5f);   // the second in the centre
    const std::vector<std::string> shaders = {"", "shaders/litFork", "oldFork/litFork", "library:toon", "library:simple_lit", "library:foliage"};
    const auto draw = [&](const std::string& shader, bool one){
        for (const auto& made : boxes){
            made->setCustomShader(shader);
            // (the wind moves with the time)
            if (shader == "library:foliage")
                made->setShaderUniform("windStrength", 0.0f);
            else
                made->removeShaderUniform("windStrength");
        }
        settle();
        const uint64_t properties = boxes[0]->getComponent<MeshComponent>().submeshes[0].shaderProperties;
        EXPECT_NE(properties & shaderPropertyBit(3), 0u) << "'" << shader << "' is not lit";
        EXPECT_EQ(ShaderPool::isSingleLight(properties), one) << "'" << shader << "'";
        return readDrawPerfTarget();
    };
    std::vector<std::vector<uint8_t>> one, several, both;
    for (const std::string& shader : shaders)
        one.push_back(draw(shader, true));

    // the second light arrives while the last shader's boxes draw the variant of one: in their SH at first
    const float before = centreLuminance();
    lights.push_back(std::make_unique<Light>(&scene));
    Light& second = *lights.back();
    second.setType(LightType::DIRECTIONAL);
    second.setDirection(0.3f, -0.4f, -1.0f);
    second.setIntensity(2.0f);
    second.setShadows(false);
    GpuEnvironment::drawFrames(1);
    EXPECT_GT(centreLuminance(), before + 10.0f) << "the arriving light was not drawn";
    for (const std::string& shader : shaders)
        both.push_back(draw(shader, false));
    // (a disabled light is still one of the scene's: the variants for several lights, one light drawn)
    second.setEnabled(false);
    for (const std::string& shader : shaders)
        several.push_back(draw(shader, false));

    for (size_t i = 0; i < shaders.size(); i++){
        EXPECT_EQ(differingBytes(one[i], several[i]), 0u) << "'" << shaders[i] << "' draws one light another way";
        EXPECT_GT(differingBytes(one[i], both[i]), 1000u) << "'" << shaders[i] << "' does not draw the second light";
    }
    ShaderManifests::setForkReader(nullptr);
    ShaderManifests::clearForks();
    EXPECT_NO_ENGINE_ERRORS();
}

// a second light that casts shadows, on a device at the Low tier, while its shadowed variant is not there:
// the variant for several lights stands in, never the one-light variant the scene drew with before
TEST_F(DrawPerfGpu, ASecondLightIsDrawnWhileItsLowShadowVariantIsMissing){
    JASPER_REQUIRE_GPU();
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    sun(false).setIntensity(0.4f);
    box(0.0f, 0.0f, 26.0f, true).setScale(1.5f);
    settle();
    const uint64_t oneLight = boxes[0]->getComponent<MeshComponent>().submeshes[0].shaderProperties;
    ASSERT_TRUE(ShaderPool::isSingleLight(oneLight));
    // (the variant the box draws, Lit Quality included)
    const std::shared_ptr<ShaderRender> keptOne = boxes[0]->getComponent<MeshComponent>().submeshes[0].shader;
    const float before = centreLuminance();

    lights.push_back(std::make_unique<Light>(&scene));
    Light& second = *lights.back();
    second.setType(LightType::DIRECTIONAL);
    second.setDirection(0.3f, -0.4f, -1.0f);
    second.setIntensity(2.0f);
    second.setShadows(false);
    settle();
    const uint64_t several = boxes[0]->getComponent<MeshComponent>().submeshes[0].shaderProperties;
    ASSERT_EQ(several, oneLight & ~ShaderPool::getSingleLightProperty());
    const std::shared_ptr<ShaderRender> keptSeveral = boxes[0]->getComponent<MeshComponent>().submeshes[0].shader;
    const float both = centreLuminance();
    ASSERT_GT(both, before + 10.0f);

    // the shadowed variants never finish building
    ShaderPool::setShaderBuilder([](ShaderKey key){
        if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH && (ShaderPool::getPropertiesFromKey(key) & shaderPropertyBit(4)))
            return ShaderBuildResult({}, ResourceLoadState::Loading);
        return RuntimeShaderCompiler::request(key);
    });
    DeviceSimulation simulation;
    simulation.platform = Platform::Android;
    Device::setSimulation(simulation);
    struct Reset{ ~Reset(){ ShaderPool::setShaderBuilder(nullptr); Device::setSimulation({}); } } reset;
    boxes.clear();
    scene.setShadowQuality(ShadowQuality::LOW);
    second.setShadows(true);
    box(0.0f, 0.0f, 26.0f, true).setScale(1.5f);
    const auto& submesh = boxes[0]->getComponent<MeshComponent>().submeshes[0];
    ASSERT_TRUE(GpuEnvironment::runFrames([&](){ return submesh.shader && submesh.shader->isCreated(); })) << "nothing stood in";
    GpuEnvironment::drawFrames(3);
    EXPECT_EQ(submesh.shaderProperties, several | shaderPropertyBit(4) | ShaderPool::getShadowsLowProperty());
    EXPECT_EQ(submesh.shader, keptSeveral);
    EXPECT_NEAR(centreLuminance(), both, 2.0f) << "the second light was not drawn";
    EXPECT_NO_ENGINE_ERRORS();
}

// the editor's Stop: what a light the game made asked for is over, whatever its kind, and the meshes draw with
// the variant of the scene's own lights again. Until then it stays (the test below)
TEST_F(DrawPerfGpu, AfterStopTheVariantsFollowTheScenesOwnLights){
    JASPER_REQUIRE_GPU();
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    sun(false);
    box(0.0f, 0.0f, 0.0f, true);
    settle();
    struct Variant{
        uint64_t properties;
        uint64_t defines;
        bool operator==(const Variant&) const = default;
    };
    const auto drawn = [&](){
        const Submesh& submesh = boxes[0]->getComponent<MeshComponent>().submeshes[0];
        return Variant{submesh.shaderProperties, submesh.litDefineBits};
    };
    const Variant own = drawn();
    ASSERT_NE(own.properties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u);
    ASSERT_TRUE(ShaderPool::isSingleLight(own.properties));
    const struct{ const char* name; std::function<void(Light&)> set; } kinds[] = {
        {"a second sun", [](Light& light){ light.setType(LightType::DIRECTIONAL); }},
        {"a point light", [](Light& light){ light.setType(LightType::POINT); }},
        {"an Area Light", [](Light& light){ light.setType(LightType::AREA); }},
        {"an IES Profile", [](Light& light){ light.setType(LightType::SPOT); light.setIesProfile(JASPER_TEST_REPO_DIR "/engine/tests/core/fixtures/ies/oval_beam.ies"); }},
        {"a pattern", [](Light& light){ light.setType(LightType::POINT); light.setPattern(LightPattern::DISCOBALL); }},
    };
    for (const auto& kind : kinds){
        SCOPED_TRACE(kind.name);
        lights.push_back(std::make_unique<Light>(&scene));
        kind.set(*lights.back());
        settle();
        const Variant with = drawn();
        EXPECT_FALSE(with == own) << "the light changes no variant";
        lights.pop_back();
        settle();
        EXPECT_EQ(drawn().properties, with.properties) << "the running scene reloaded for a light that left";
        EXPECT_EQ(drawn().defines, with.defines);
        scene.getSystem<RenderSystem>()->forgetLightKinds();
        settle();
        EXPECT_EQ(drawn().properties, own.properties) << "the variant of the light that left stays";
        EXPECT_EQ(drawn().defines, own.defines);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

TEST_F(DrawPerfGpu, LightsComingAndGoingReloadNothing){
    JASPER_REQUIRE_GPU();
    // the object lists: under Automatic on Medium and above a point light switches the scene to
    // Light Mode Tiled and back (S57's own variant change), which is not what this checks
    LightingTiers::setLightMode(LightMode::PER_OBJECT);
    sun(false);
    for (int i = 0; i < 20; i++)
        box(-4.75f + 0.5f * (float)i, 0.0f, 0.0f, true);
    lights.push_back(std::make_unique<Light>(&scene));
    lights.back()->setType(LightType::POINT);
    settle();
    // what each box draws with once a point light was seen: the general variant's pipelines
    std::vector<uint64_t> properties;
    std::vector<uint32_t> pipelines;
    for (const auto& made : boxes){
        const Submesh& submesh = made->getComponent<MeshComponent>().submeshes[0];
        properties.push_back(submesh.shaderProperties);
        pipelines.push_back(submesh.render.getPipelineId(PIP_RTT));
        EXPECT_EQ(submesh.shaderProperties & DRAW_PERF_DIRECTIONAL_ONLY_BIT, 0u);
    }
    for (int round = 0; round < 3; round++){
        lights.pop_back();
        settle();
        lights.push_back(std::make_unique<Light>(&scene));
        lights.back()->setType(round % 2 ? LightType::SPOT : LightType::POINT);
        settle();
    }
    for (size_t i = 0; i < boxes.size(); i++){
        const Submesh& submesh = boxes[i]->getComponent<MeshComponent>().submeshes[0];
        EXPECT_EQ(submesh.shaderProperties, properties[i]) << "box " << i << " changed variant";
        EXPECT_EQ(submesh.render.getPipelineId(PIP_RTT), pipelines[i]) << "box " << i << " reloaded";
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// #104: update()'s per-object pass checks the meshes' state on the job workers and acts only on the
// meshes that need it (RenderSystem::meshNeedsObjectUpdate). Still meshes cost the main thread
// nothing once loaded; with the scan off (the old pass) it visits every one of them
TEST_F(DrawPerfGpu, StillMeshesCostNothingOnceLoaded){
    JASPER_REQUIRE_GPU();
    boxGrid(2000, true);
    settle();
    GpuEnvironment::drawFrames(1);
    EXPECT_TRUE(objectStats().scanned);
    EXPECT_EQ(objectStats().meshesVisited, 0u) << "a still, loaded mesh is not visited";
    EXPECT_EQ(objectStats().meshesSkipped, 2000u);

    RenderSystem::setObjectScanEnabled(false);
    GpuEnvironment::drawFrames(1);
    EXPECT_FALSE(objectStats().scanned);
    EXPECT_EQ(objectStats().meshesVisited, 2000u) << "the control: without the scan every mesh is visited";
    EXPECT_NO_ENGINE_ERRORS();
}

// A move shows in the frame it is made: the moved boxes' bounds (culling, the shadow casters' and the
// receivers' picks), a child's world matrix and the instances' matrices. The frame drawn right after
// the move is the frame drawn once everything settled, with the scan and without it. A moved mesh
// whose state is as loaded costs only its move
TEST_F(DrawPerfGpu, MovedMeshesDrawWhereTheyAreInTheirFrame){
    JASPER_REQUIRE_GPU();
    Engine::setGpuInstancingEnabled(true);
    sun(true);
    boxGrid(2000, true);
    Primitive& child = box(0.0f, 0.0f, 0.0f, true);
    boxes[100]->addChild(&child);
    child.setPosition(0.0f, 0.8f, 0.0f);
    settle();
    for (const bool scan : {true, false}){
        RenderSystem::setObjectScanEnabled(scan);
        const char* mode = scan ? "scan" : "no scan";
        const float shift = scan ? 1.0f : -1.0f;
        // one box out of the view (culled), one in it, the child's parent, and one under the others' shadow
        boxes[0]->setPosition(40.0f * shift, 0.0f, 0.0f);
        boxes[50]->setPosition(1.0f, 1.0f, 3.0f + shift);
        boxes[100]->setPosition(-2.0f, -1.0f + shift, 4.0f);
        boxes[1500]->setPosition(2.0f + shift, -2.0f, 2.0f);
        GpuEnvironment::drawFrames(1);
        if (scan){
            EXPECT_TRUE(objectStats().scanned);
            EXPECT_EQ(objectStats().meshesMoved, 5u) << "the four moved boxes and the moved child: their bounds and matrices";
            EXPECT_EQ(objectStats().meshesVisited, 0u) << "their state as loaded: not checked on the main thread";
        }
        const std::vector<uint8_t> moved = readDrawPerfTarget();
        const MeshComponent& mesh = scene.getComponent<MeshComponent>(boxes[50]->getEntity());
        EXPECT_NEAR(mesh.worldAABB.getCenter().z, 3.0f + shift, 1e-4f) << mode << ": the moved box's bounds";
        const MeshComponent& childMesh = scene.getComponent<MeshComponent>(child.getEntity());
        EXPECT_NEAR(childMesh.worldAABB.getCenter().y, -1.0f + shift + 0.8f, 1e-4f) << mode << ": the child's bounds";
        GpuEnvironment::drawFrames(3);
        const std::vector<uint8_t> settled = readDrawPerfTarget();
        EXPECT_EQ(differingBytes(moved, settled), 0u) << mode << ": the frame of the move draws what the settled frames draw";
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// The scan reads what a script may write without a setter: an alpha mode and a lighting mode
// written straight into a loaded material reload the mesh, as the full pass does
TEST_F(DrawPerfGpu, ScannedMeshesSeeADirectMaterialWrite){
    JASPER_REQUIRE_GPU();
    sun(false);
    boxGrid(2000, true);
    settle();
    GpuEnvironment::drawFrames(1);
    ASSERT_EQ(objectStats().meshesVisited, 0u);
    MeshComponent& masked = scene.getComponent<MeshComponent>(boxes[10]->getEntity());
    MeshComponent& unlit = scene.getComponent<MeshComponent>(boxes[20]->getEntity());
    masked.submeshes[0].material.alphaMode = MaterialAlphaMode::MASK;
    unlit.submeshes[0].material.lighting = MaterialLighting::VERTEX;
    GpuEnvironment::drawFrames(1);
    EXPECT_EQ(objectStats().meshesVisited, 2u) << "the two written meshes";
    settle();
    EXPECT_NE(masked.submeshes[0].shaderProperties & (1u << 24), 0u) << "the mask variant ('Amk') after the write";
    EXPECT_EQ(unlit.submeshes[0].loadedLighting, MaterialLighting::VERTEX) << "the vertex-lit variant after the write";
    GpuEnvironment::drawFrames(1);
    EXPECT_EQ(objectStats().meshesVisited, 0u) << "reloaded, they are still again";
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace DrawPerfGpuTest_cpp
