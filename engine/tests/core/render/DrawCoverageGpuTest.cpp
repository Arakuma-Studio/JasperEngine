// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// How many pixels each shader shades in a frame (render/DrawCoverage.h; docs/specs/S108-shader-cost.md
// R37, R38, AC18), against sizes known in pixels: opaque draws count what is left of them after the
// depth test, blended ones every layer, whatever the overlap; a discard and a moved vertex count as
// drawn; a full-screen pass counts its target; what has no counting shader is unknown and still
// hides what is behind it; a frame with no room for the replay is asked for again, and nothing it
// counted is lost; a frame whose buffers grow counts whole. glcore and Vulkan.

#include "Engine.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "component/MeshComponent.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "pool/ShaderPool.h"
#include "render/DrawCoverage.h"
#include "render/ShaderRender.h"
#include "render/SystemRender.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "sokol/SokolSystem.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"

#include "sokol_gfx.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace DrawCoverageGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    constexpr int WIDTH = 640;
    constexpr int HEIGHT = 360;

    // shaders/Cover<letters>: a flat mesh shader of its own per name, so each object is a shader.
    // A in the name blends additively, C discards the quarter of the quad at u < 0.25 and W moves
    // its vertices 100 units along x
    bool readCoverShader(const std::string& path, std::string& content){
        const std::string prefix = "shaders/Cover";
        if (path.rfind(prefix, 0) != 0)
            return false;
        const size_t dot = path.rfind('.');
        const std::string name = path.substr(prefix.size(), dot - prefix.size());
        if (name.find('_') != std::string::npos)
            return false;
        const auto is = [&name](char letter){ return name.find(letter) != std::string::npos; };
        if (path.substr(dot) == ".vert"){
            content = "#version 450\n";
            if (is('W'))
                content += "#define SURFACE_DISPLACE\n";
            content += "#include \"includes/surface_vs.glsl\"\n";
            if (is('W'))
                content += "vec3 surfaceDisplace(vec3 objectPosition, vec3 objectNormal, vec4 color, vec2 uv){ return objectPosition + vec3(100.0, 0.0, 0.0); }\n";
            return true;
        }
        content = "#version 450\n// @shader mesh\n// @require uv1\n";
        content += is('A') ? "// @state blend=additive\n" : "// @state blend=opaque\n";
        content += "in vec2 v_uv1;\nout vec4 g_finalColor;\n#include \"includes/output.glsl\"\nvoid main(){\n";
        if (is('C'))
            content += "if (v_uv1.x < 0.25) discard;\n";
        content += "g_finalColor = finalizeColor(vec4(v_uv1, 0.25, 0.5));\n}\n";
        return true;
    }

    class DrawCoverageGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        std::map<uint32_t, std::shared_ptr<ShaderRender>> made;   // by the drawn shader's handle
        std::vector<std::unique_ptr<Primitive>> quads;

        void SetUp() override{
            ShaderManifests::setForkReader(readCoverShader);
            ShaderManifests::clearForks();
            GpuEnvironment::setView(WIDTH, HEIGHT, WIDTH, HEIGHT, Scaling::FITWIDTH);
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            // straight down, one unit a pixel, x right and z down the screen
            camera.setType(CameraType::CAMERA_ORTHO);
            camera.setPosition(0.0f, 100.0f, 0.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.setUp(0.0f, 0.0f, -1.0f);
            camera.setOrtho(-WIDTH / 2.0f, WIDTH / 2.0f, -HEIGHT / 2.0f, HEIGHT / 2.0f, 1.0f, 200.0f);
            camera.activate();
            Engine::setScene(&scene);
        }

        void TearDown() override{
            DrawCoverage::cancel();
            SokolSystem::restoreBudgets();
            for (auto& [handle, shader] : made)
                shader->destroyShader();
            quads.clear();
            Engine::removeScene(&scene);
            ShaderManifests::setForkReader(nullptr);
            ShaderManifests::clearForks();
        }

        // a quad of a size in pixels at a height, drawn with shaders/Cover<name>
        Primitive& quad(const std::string& name, float width, float depth, float height, float x = 0.0f, float z = 0.0f){
            quads.push_back(std::make_unique<Primitive>(&scene));
            Primitive& made = *quads.back();
            made.createPlane(width, depth);
            made.setPosition(x, height, z);
            made.setReceiveLights(false);
            Material material = made.getMaterial();
            material.shader = "shaders/Cover" + name;
            made.setMaterial(material);
            return made;
        }

        bool settle(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); });
        }

        static std::string nameOf(uint32_t handle){
            ShaderKey key;
            if (!ShaderPool::findKeyOfHandle(handle, key))
                return "?";
            const uint16_t custom = ShaderPool::getCustomIdFromKey(key);
            if (custom == 0)
                return ShaderPool::getShaderTypeName(ShaderPool::getShaderTypeFromKey(key));
            // without its features ("#BLEND_ADDITIVE")
            const std::string name = ShaderReference::getBase(ShaderPool::getCustomShaderName(custom));
            return name.rfind("shaders/Cover", 0) == 0 ? name.substr(13) : name;
        }

        DrawCoverageResult frame(const DrawCoverageRequest& request){
            DrawCoverage::request(request);
            GpuEnvironment::drawFrames(1);
            EXPECT_FALSE(DrawCoverage::isRecording());
            return DrawCoverage::takeResult();
        }

        void makeCounting(uint32_t handle){
            ShaderKey key;
            ASSERT_TRUE(ShaderPool::findKeyOfHandle(handle, key));
            const uint16_t custom = ShaderPool::getCustomIdFromKey(key);
            CustomShaderSources sources;
            if (custom != 0)
                sources = ShaderVariantCompiler::resolveCustomShaderSources(ShaderPool::getCustomShaderName(custom), readCoverShader);
            ShaderData data;
            std::string error, log;
            ASSERT_TRUE(ShaderVariantCompiler::compileCounting(key, ShaderPool::getShaderBackend(), custom != 0 ? &sources : nullptr, data, &error, &log))
                << nameOf(handle) << ": " << error << "\n" << log;
            auto shader = std::make_shared<ShaderRender>();
            shader->createShader(data);
            ASSERT_TRUE(GpuEnvironment::runFrames([shader](){ return shader->isCreated() || shader->isFailed(); }));
            ASSERT_TRUE(shader->isCreated());
            made[handle] = shader;
        }

        DrawCoverageRequest ready(){
            DrawCoverageRequest request;
            for (auto& [handle, shader] : made)
                request.counting[handle] = SystemRender::getShaderHandleId(shader.get());
            return request;
        }

        // the frame's shaders by name, their counting variants made on the way
        std::map<std::string, DrawCoverageShader> count(){
            DrawCoverageResult result = frame(ready());
            EXPECT_EQ(result.error, "");
            for (const DrawCoverageShader& shader : result.shaders)
                if (shader.state == DrawCoverageShader::State::NeedsVariant)
                    makeCounting(shader.shader);
            result = frame(ready());
            EXPECT_FALSE(result.needsVariants());
            EXPECT_EQ(result.width, WIDTH);
            EXPECT_EQ(result.height, HEIGHT);
            return byName(result);
        }

        static std::map<std::string, DrawCoverageShader> byName(const DrawCoverageResult& result){
            std::map<std::string, DrawCoverageShader> named;
            for (const DrawCoverageShader& shader : result.shaders)
                named[nameOf(shader.shader)] = shader;
            return named;
        }

        // within 1% of the pixels it should shade (AC18), and exactly 0 for 0
        static void expectCount(const std::map<std::string, DrawCoverageShader>& shaders, const std::string& name, double pixels){
            std::string drawn;
            for (const auto& [other, shader] : shaders)
                drawn += " " + other;
            const auto found = shaders.find(name);
            ASSERT_TRUE(found != shaders.end()) << name << " is not in the frame:" << drawn;
            EXPECT_EQ(found->second.state, DrawCoverageShader::State::Counted) << name << ": " << found->second.reason;
            EXPECT_NEAR(found->second.fragments, pixels, pixels * 0.01) << name;
        }
    };

}

// AC18: what the depth test leaves of the opaque quads, a hidden one zero, whatever the draw order
TEST_F(DrawCoverageGpu, OpaqueDrawsCountWhatIsLeftAfterTheDepthTest){
    JASPER_REQUIRE_GPU();
    quad("Under", 300.0f, 200.0f, 0.0f);
    quad("Over", 100.0f, 200.0f, 10.0f, -50.0f);
    quad("Hidden", 50.0f, 50.0f, 5.0f, -50.0f);
    quad("Beside", 80.0f, 40.0f, 0.0f, 260.0f, 150.0f);
    ASSERT_TRUE(settle());
    const auto shaders = count();
    expectCount(shaders, "Under", 200.0 * 200.0);
    expectCount(shaders, "Over", 100.0 * 200.0);
    expectCount(shaders, "Hidden", 0.0);
    // it reaches x 300 and z 170: whole
    expectCount(shaders, "Beside", 80.0 * 40.0);
    EXPECT_EQ(shaders.at("Under").entity, quads[0]->getEntity());
    EXPECT_NO_ENGINE_ERRORS();
}

// AC18: two overlapping blended quads count twice, an opaque one hides both; five shaders blend, one
// more than a pass counts
TEST_F(DrawCoverageGpu, BlendedDrawsCountEveryLayer){
    JASPER_REQUIRE_GPU();
    quad("Atwice", 200.0f, 100.0f, 1.0f);
    quads.push_back(std::make_unique<Primitive>(&scene));
    quads.back()->createPlane(200.0f, 100.0f);
    quads.back()->setPosition(50.0f, 2.0f, 0.0f);
    quads.back()->setReceiveLights(false);
    quads.back()->setMaterial(quads.front()->getMaterial());
    quad("Aone", 100.0f, 100.0f, 3.0f);
    quad("Atwo", 100.0f, 50.0f, 4.0f);
    quad("Athree", 40.0f, 50.0f, 5.0f);
    quad("Afour", 30.0f, 30.0f, 6.0f);
    // over a 50 x 100 part of the first two, of Aone and of the middle ones' right halves
    quad("Lid", 50.0f, 100.0f, 20.0f, 25.0f);
    ASSERT_TRUE(settle());
    const auto shaders = count();
    expectCount(shaders, "Atwice", 2.0 * 150.0 * 100.0);
    expectCount(shaders, "Aone", 50.0 * 100.0);
    expectCount(shaders, "Atwo", 50.0 * 50.0);
    expectCount(shaders, "Athree", 20.0 * 50.0);
    expectCount(shaders, "Afour", 15.0 * 30.0);
    expectCount(shaders, "Lid", 50.0 * 100.0);
    EXPECT_NO_ENGINE_ERRORS();
}

// A large overdraw: 300 layers on the same pixels, past what an 8 bit channel holds
TEST_F(DrawCoverageGpu, ALargeOverdrawDoesNotSaturate){
    JASPER_REQUIRE_GPU();
    Primitive& smoke = quad("Asmoke", 64.0f, 64.0f, 0.0f);
    smoke.createInstancedMesh();
    for (int i = 0; i < 300; i++)
        smoke.addInstance(Vector3(0.0f, 0.1f * (float)i, 0.0f));
    ASSERT_TRUE(settle());
    expectCount(count(), "Asmoke", 300.0 * 64.0 * 64.0);
    EXPECT_NO_ENGINE_ERRORS();
}

// R37: a discard and a vertex stage that moves its vertices count with the shape they draw
TEST_F(DrawCoverageGpu, DiscardsAndMovedVerticesCountAsDrawn){
    JASPER_REQUIRE_GPU();
    quad("Floor", 640.0f, 360.0f, 0.0f);
    // a quarter of it lets the floor through
    quad("Clipped", 200.0f, 100.0f, 5.0f, -100.0f);
    // drawn at x 200..300: the last 30 columns of the quad are past nothing, 100 to 200 stay the floor's
    quad("Wave", 100.0f, 100.0f, 5.0f, 150.0f);
    ASSERT_TRUE(settle());
    const auto shaders = count();
    expectCount(shaders, "Clipped", 150.0 * 100.0);
    expectCount(shaders, "Wave", 100.0 * 100.0);
    expectCount(shaders, "Floor", 640.0 * 360.0 - 150.0 * 100.0 - 100.0 * 100.0);
    EXPECT_NO_ENGINE_ERRORS();
}

// R37: a full-screen pass counts its target
TEST_F(DrawCoverageGpu, AFullScreenPassCountsItsTarget){
    JASPER_REQUIRE_GPU();
    quad("Under", 300.0f, 200.0f, 0.0f);
    PostProcessingSettings settings;
    settings.fxaaEnabled = true;
    scene.setPostProcessing(settings);
    ASSERT_TRUE(settle());
    const auto shaders = count();
    int fullScreen = 0;
    for (const auto& [name, shader] : shaders){
        if (!shader.fullScreen)
            continue;
        fullScreen++;
        EXPECT_EQ(shader.state, DrawCoverageShader::State::Counted) << name;
        EXPECT_EQ(shader.fragments, (double)WIDTH * HEIGHT) << name << " in " << shader.pass;
    }
    EXPECT_EQ(fullScreen, 1) << "the post-processing pass";
    expectCount(shaders, "Under", 300.0 * 200.0);
    EXPECT_NO_ENGINE_ERRORS();
}

// R38: a shader with no counting variant is unknown, not zero, and hides what is behind it
TEST_F(DrawCoverageGpu, WhatCannotBeCountedIsUnknownAndStillHides){
    JASPER_REQUIRE_GPU();
    quad("Under", 300.0f, 200.0f, 0.0f);
    quad("Over", 100.0f, 200.0f, 10.0f);
    ASSERT_TRUE(settle());
    DrawCoverageRequest request;
    const DrawCoverageResult first = frame(request);
    uint32_t over = 0;
    for (const DrawCoverageShader& shader : first.shaders){
        EXPECT_EQ(shader.state, DrawCoverageShader::State::NeedsVariant);
        if (nameOf(shader.shader) == "Over") over = shader.shader;
        else makeCounting(shader.shader);
    }
    ASSERT_NE(over, 0u);
    request = ready();
    request.refused[over] = "it does not compile";
    const auto shaders = byName(frame(request));
    ASSERT_TRUE(shaders.count("Over"));
    EXPECT_EQ(shaders.at("Over").state, DrawCoverageShader::State::Unknown);
    EXPECT_EQ(shaders.at("Over").reason, "it does not compile");
    expectCount(shaders, "Under", 200.0 * 200.0);
    EXPECT_NO_ENGINE_ERRORS();
}

// A uniform buffer with room for the frame and part of the replay (Vulkan and Metal fill one buffer a
// frame): what did not fit says so, and the next requests count it, without a skipped draw or a warning
TEST_F(DrawCoverageGpu, AFullUniformBufferIsAskedForAgain){
    JASPER_REQUIRE_GPU();
    const char* names[] = {"Aa", "Ab", "Ac", "Ad", "Ae", "Af", "Ag", "Ah", "Ai", "Aj"};
    for (int i = 0; i < 10; i++)
        quad(names[i], 10.0f * (float)(i + 1), 10.0f, (float)i);
    ASSERT_TRUE(settle());
    count();
    const uint64_t frameBytes = SokolSystem::getBudgetLastFrame(SokolSystem::UNIFORM_BUDGET);
    ASSERT_GT(frameBytes, 0u);
    TestSystem::get().clearLogs();
    const uint64_t skipped = SystemRender::getUniformSkippedDraws();
    SokolSystem::overrideBudget(SokolSystem::UNIFORM_BUDGET, frameBytes + frameBytes / 2, true);
    std::map<std::string, DrawCoverageShader> all;
    DrawCoverageRequest request = ready();
    int frames = 0;
    for (bool more = true; more && frames < 8; frames++){
        const DrawCoverageResult result = frame(request);
        more = result.needsRoom();
        for (const DrawCoverageShader& shader : result.shaders){
            if (shader.state != DrawCoverageShader::State::Counted)
                continue;
            all[nameOf(shader.shader)] = shader;
            request.done.insert(shader.shader);
        }
    }
    SokolSystem::restoreBudgets();
    EXPECT_GT(frames, 1) << "everything fitted: the case is not tested";
    for (int i = 0; i < 10; i++)
        expectCount(all, names[i], 100.0 * (i + 1));
    EXPECT_EQ(SystemRender::getUniformSkippedDraws(), skipped);
    EXPECT_NO_ENGINE_ERRORS();
}

// The buffers of a frame grow page by page (PATCHES.md, "Per-frame buffers grow"), and the replay takes
// pages as the frame does: with pages the frame fills alone, ones its replay goes past, also after a
// readback, and a frame of several pages. One request counts it all, nothing is skipped, and the
// growth is not logged as the scene's
TEST_F(DrawCoverageGpu, TheReplayGoesOnInTheNextPage){
    JASPER_REQUIRE_GPU();
    const char* names[] = {"Aa", "Ab", "Ac", "Ad", "Ae", "Af", "Ag", "Ah", "Ai", "Aj"};
    for (int i = 0; i < 10; i++)
        quad(names[i], 10.0f * (float)(i + 1), 10.0f, (float)i);
    ASSERT_TRUE(settle());
    count();
    GpuEnvironment::drawFrames(1);
    const uint64_t uniforms = SokolSystem::getBudgetLastFrame(SokolSystem::UNIFORM_BUDGET);
    const uint64_t descriptors = SystemRender::hasDescriptorBufferLimit() ? SokolSystem::getBudgetLastFrame(SokolSystem::DESCRIPTOR_BUDGET) : 0;
    ASSERT_GT(uniforms, 0u);
    // in steps every backend aligns to
    const auto page = [](uint64_t frame, double part){ return (uint64_t)((double)frame * part + 256.0) / 256 * 256; };
    for (const double part : {1.0, 1.25, 1.5, 0.6}){
        SCOPED_TRACE("pages of " + std::to_string(part) + " of the frame");
        const LogCapture captured;
        const uint64_t uniformSkipped = SystemRender::getUniformSkippedDraws();
        const uint64_t descriptorSkipped = SystemRender::getDescriptorSkippedDraws();
        SokolSystem::overrideBudgetPages(SokolSystem::UNIFORM_BUDGET, page(uniforms, part));
        if (descriptors > 0)
            SokolSystem::overrideBudgetPages(SokolSystem::DESCRIPTOR_BUDGET, page(descriptors, part));
        const DrawCoverageResult result = frame(ready());
        EXPECT_EQ(result.error, "");
        EXPECT_FALSE(result.needsRoom());
        const auto shaders = byName(result);
        for (int i = 0; i < 10; i++)
            expectCount(shaders, names[i], 100.0 * (i + 1));
#if defined(SOKOL_METAL) || defined(SOKOL_VULKAN)
        EXPECT_GT(SokolSystem::getBudgetPagesAlive(SokolSystem::UNIFORM_BUDGET), 0) << "nothing grew: the case is not tested";
#endif
        EXPECT_EQ(SokolSystem::getBudgetLastFrame(SokolSystem::UNIFORM_BUDGET), uniforms) << "the replay is not the frame's";
        EXPECT_EQ(SystemRender::getUniformSkippedDraws(), uniformSkipped);
        EXPECT_EQ(SystemRender::getDescriptorSkippedDraws(), descriptorSkipped);
        // the next frame draws whole: the replay blocked no page of it
        GpuEnvironment::drawFrames(2);
        EXPECT_EQ(SystemRender::getUniformSkippedDraws(), uniformSkipped);
        EXPECT_EQ(SystemRender::getDescriptorSkippedDraws(), descriptorSkipped);
        const size_t grown = part < 1.0 ? (descriptors > 0 ? 2u : 1u) : 0u;
        EXPECT_EQ(captured.count(D_LOG_WARN, "it grew for it"), grown) << "only what the frame itself needs is the scene's";
        EXPECT_NO_ENGINE_ERRORS();
        SokolSystem::restoreBudgets();
    }
}

// Without a request nothing is recorded, and a frame draws as before
TEST_F(DrawCoverageGpu, NothingIsRecordedWithoutARequest){
    JASPER_REQUIRE_GPU();
    quad("Under", 300.0f, 200.0f, 0.0f);
    ASSERT_TRUE(settle());
    // sokol calls no hook of the count: the frame is the one it would draw without this code
    const auto installed = [](){
        const sg_trace_hooks none = {};
        const sg_trace_hooks hooks = sg_install_trace_hooks(&none);
        sg_install_trace_hooks(&hooks);
        return hooks;
    };
    const sg_trace_hooks before = installed();
    EXPECT_FALSE(DrawCoverage::isRecording());
    const DrawCoverageResult result = DrawCoverage::takeResult();
    EXPECT_TRUE(result.shaders.empty());
    DrawCoverage::request({});
    EXPECT_NE(installed().draw, before.draw) << "a request installs them";
    GpuEnvironment::drawFrames(1);
    const sg_trace_hooks after = installed();
    EXPECT_EQ(after.draw, before.draw) << "for one frame";
    EXPECT_EQ(after.draw_ex, before.draw_ex);
    EXPECT_EQ(after.apply_uniforms, before.apply_uniforms);
    EXPECT_EQ(after.apply_bindings, before.apply_bindings);
    EXPECT_EQ(after.apply_pipeline, before.apply_pipeline);
    EXPECT_EQ(after.begin_pass, before.begin_pass);
    EXPECT_EQ(after.end_pass, before.end_pass);
    EXPECT_NO_ENGINE_ERRORS();
}

}
