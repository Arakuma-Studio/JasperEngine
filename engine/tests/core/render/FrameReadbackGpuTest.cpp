// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// S80 R36, AC28: FrameReadback::readTexture reads float targets (8 bytes per pixel: RGBA16F as
// IEEE halves; 16: RGBA32F) exactly, rows top first, on the backend the suite runs on (GL core
// and Vulkan in CI; D3D11 and Metal by the same test on their runners). A read in the middle of a
// frame sees what the frame drew (the Title Art generators' analysis grids read so).

#include "GpuEnvironment.h"
#include "JobsTestUtil.h"
#include "LogCapture.h"

#include "math/Vector4.h"
#include "pool/ShaderPool.h"
#include "render/CameraRender.h"
#include "render/FrameReadback.h"
#include "render/FramebufferRender.h"
#include "render/ObjectRender.h"
#include "render/PipelineState.h"
#include "render/ShaderRender.h"
#include "render/SystemRender.h"
#include "shader/ShaderVariantCompiler.h"
#include "texture/Framebuffer.h"
#include "texture/TexturePrepare.h"
#include "sokol_gfx.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace FrameReadbackGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class FrameReadbackGpu : public ::testing::Test {
    protected:
        void SetUp() override {
            JASPER_REQUIRE_GPU();
        }
    };

    // a pass that clears the target's colour, recorded in the frame being drawn (not committed)
    void clearInTheFrame(Framebuffer& target, float r, float g, float b) {
        sg_pass pass = {};
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        pass.action.colors[0].store_action = SG_STOREACTION_STORE;
        pass.action.colors[0].clear_value = {r, g, b, 1.0f};
        pass.attachments = target.getRender().backend.get(0);
        sg_begin_pass(&pass);
        sg_end_pass();
    }

    bool makeTarget(Framebuffer& target, const char* label) {
        FramebufferDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.color = ColorFormat::RGBA;
        desc.depth = DepthStencilFormat::NONE;
        desc.minFilter = desc.magFilter = TextureFilter::NEAREST;
        desc.label = label;
        return target.create(desc);
    }

    // a post shader drawing its block's colour (the 1 x 1 white texture gives the draw a binding:
    // sokol's validation refuses a draw with none)
    const char* COLOR_PROBE = R"(#version 450
in vec2 v_texcoord;
out vec4 frag_color;

uniform texture2D u_probeOneTexture;
uniform sampler u_probeOne_smp;

uniform u_fs_colorProbe {
    vec4 color;
} probe;

void main(){
    frag_color = probe.color * texture(sampler2D(u_probeOneTexture, u_probeOne_smp), v_texcoord);
}
)";

    // a target cleared to `value` and read back with `bytesPerPixel`; the values of each channel
    bool clearAndRead(ColorFormat format, const float value[4], int bytesPerPixel, std::vector<float>& out, std::string& error) {
        const int width = 5, height = 3;
        Framebuffer target;
        FramebufferDesc desc;
        desc.width = width;
        desc.height = height;
        desc.color = format;
        desc.depth = DepthStencilFormat::NONE;
        desc.minFilter = desc.magFilter = TextureFilter::NEAREST;
        desc.label = "frame-readback-float-test";
        if (!target.create(desc)) {
            error = "the target was not created";
            return false;
        }
        SystemRender::commit();
        sg_pass pass = {};
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        pass.action.colors[0].store_action = SG_STOREACTION_STORE;
        pass.action.colors[0].clear_value = {value[0], value[1], value[2], value[3]};
        pass.attachments = target.getRender().backend.get(0);
        sg_begin_pass(&pass);
        sg_end_pass();
        SystemRender::commit();

        std::vector<uint8_t> bytes;
        const bool ok = FrameReadback::readTexture(target.getRender().getColorTexture(), width, height, bytesPerPixel, bytes, &error);
        target.destroy();
        if (!ok) return false;
        if (bytes.size() != static_cast<size_t>(width) * height * bytesPerPixel) {
            error = "wrong byte count " + std::to_string(bytes.size());
            return false;
        }
        out.clear();
        for (size_t i = 0; i < bytes.size() / (bytesPerPixel / 4); i++) {
            if (bytesPerPixel == 16) {
                float v;
                std::memcpy(&v, bytes.data() + i * 4, 4);
                out.push_back(v);
            } else {
                uint16_t h;
                std::memcpy(&h, bytes.data() + i * 2, 2);
                out.push_back(halfToFloat(h));
            }
        }
        return true;
    }

}

TEST_F(FrameReadbackGpu, FloatTargetsRoundTrip) {
    const RenderFeatures& features = SystemRender::getFeatures();
    // values a half holds exactly, and two it rounds (1/3 and -1 / 3 to the nearest half)
    const float first[4] = {0.0f, 0.5f, 1.0f, 4.0f};
    const float second[4] = {1.0f / 3.0f, -1.0f, 0.25f, 2.0f};
    int checked = 0;
    for (const float* value : {first, second}) {
        if (features.renderRGBA32F) {
            std::vector<float> got;
            std::string error;
            ASSERT_TRUE(clearAndRead(ColorFormat::RGBA32F, value, 16, got, error)) << error;
            for (size_t i = 0; i < got.size(); i++) EXPECT_EQ(got[i], value[i % 4]) << "RGBA32F channel " << i % 4 << " of texel " << i / 4;
            checked++;
        }
        if (features.renderRGBA16F) {
            std::vector<float> got;
            std::string error;
            ASSERT_TRUE(clearAndRead(ColorFormat::RGBA16F, value, 8, got, error)) << error;
            for (size_t i = 0; i < got.size(); i++) {
                EXPECT_EQ(got[i], halfToFloat(floatToHalf(value[i % 4]))) << "RGBA16F channel " << i % 4 << " of texel " << i / 4;
            }
            checked++;
        }
    }
    if (checked == 0) GTEST_SKIP() << "the device renders no float target";
}

TEST_F(FrameReadbackGpu, RefusesOtherSizes) {
    Framebuffer target;
    FramebufferDesc desc;
    desc.width = 2;
    desc.height = 2;
    desc.depth = DepthStencilFormat::NONE;
    desc.label = "frame-readback-size-test";
    ASSERT_TRUE(target.create(desc));
    SystemRender::commit();
    std::vector<uint8_t> bytes;
    std::string error;
    EXPECT_FALSE(FrameReadback::readTexture(target.getRender().getColorTexture(), 2, 2, 12, bytes, &error));
    EXPECT_EQ(error, "bad readback size");
    target.destroy();
}

TEST_F(FrameReadbackGpu, AReadInTheMiddleOfAFrameSeesWhatTheFrameDrew) {
    // red in a committed frame, then green in the frame being drawn: the read sees green. Before:
    // Metal waited forever behind the frame's enqueued command buffer (a Realtime title with an
    // analysing generator froze a macOS/iOS game); Vulkan read red
    Framebuffer target;
    ASSERT_TRUE(makeTarget(target, "frame-readback-mid-frame-test"));
    SystemRender::commit();
    clearInTheFrame(target, 1.0f, 0.0f, 0.0f);
    SystemRender::commit();
    clearInTheFrame(target, 0.0f, 1.0f, 0.0f);
    std::vector<uint8_t> bytes;
    std::string error;
    bool read = false;
    testsupport::runWithWatchdog(60.0, "FrameReadbackGpu.AReadInTheMiddleOfAFrameSeesWhatTheFrameDrew: a readback in the frame", [&] {
        read = FrameReadback::readTexture(target.getRender().getColorTexture(), 4, 4, 4, bytes, &error);
    });
    EXPECT_TRUE(read) << error;
    if (read) {
        ASSERT_EQ(bytes.size(), 4u * 4u * 4u);
        for (size_t i = 0; i < bytes.size(); i += 4) {
            EXPECT_EQ(bytes[i], 0) << "texel " << i / 4 << ": the read saw the frame before";
            EXPECT_EQ(bytes[i + 1], 255) << "texel " << i / 4;
        }
    }
    // the frame goes on after the read: another pass, its commit, and the next frame's read
    clearInTheFrame(target, 0.0f, 0.0f, 1.0f);
    SystemRender::commit();
    EXPECT_TRUE(FrameReadback::readTexture(target.getRender().getColorTexture(), 4, 4, 4, bytes, &error)) << error;
    if (bytes.size() == 4u * 4u * 4u) {
        EXPECT_EQ(bytes[1], 0);
        EXPECT_EQ(bytes[2], 255);
    }
    target.destroy();
}

TEST_F(FrameReadbackGpu, TwoReadsInOneFrameKeepEveryDrawsUniforms) {
    // draws with a uniform block before, between and after two reads in one frame, each read
    // submitting what the frame recorded: every target shows its own draw's colour, read in the
    // frame and after its commit (a uniform buffer offset reset at a submission shows as another
    // draw's colour)
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable());
    const std::string path = "tests/frame_readback_color_probe.frag";
    const uint16_t id = ShaderPool::registerCustomShader(path);
    const CustomShaderSources sources = ShaderVariantCompiler::resolveCustomShaderSources(path,
        [&](const std::string& file, std::string& content) {
            if (file != path) return false;
            content = COLOR_PROBE;
            return true;
        }, ShaderType::POSTPROCESS);
    ASSERT_TRUE(sources.valid) << sources.error;
    ShaderData data;
    std::string compileError, compileLog;
    ASSERT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::POSTPROCESS, 0, id), ShaderPool::getShaderBackend(),
                                               &sources, data, &compileError, &compileLog)) << compileError << "\n" << compileLog;
    ShaderRender shader;
    ASSERT_TRUE(shader.createShader(data));
    SystemRender::commitQueue();
    SystemRender::executeQueue();
    ASSERT_TRUE(SystemRender::waitGpuCreationIdle(30000));
    ASSERT_TRUE(shader.isCreated());
    const int slot = shader.shaderData.getUniformBlockIndexByName("u_fs_colorProbe");
    ASSERT_GE(slot, 0);
    const std::pair<int, int> oneSlot = shader.shaderData.getTextureIndexByName("u_probeOneTexture");
    ASSERT_GE(oneSlot.first, 0);

    TextureRender one;
    uint8_t white[4] = {255, 255, 255, 255};
    void* oneData[1] = {white};
    size_t oneSize[1] = {sizeof(white)};
    ASSERT_TRUE(one.createTexture("FrameReadbackGpu|one", 1, 1, ColorFormat::RGBA, TextureType::TEXTURE_2D, 1, oneData, oneSize,
                                  TextureFilter::NEAREST, TextureFilter::NEAREST, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE));
    SystemRender::commitQueue();
    SystemRender::executeQueue();
    ASSERT_TRUE(one.isCreated());

    std::array<FramebufferRender, 3> targets;
    for (FramebufferRender& target : targets) {
        FramebufferDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.color = ColorFormat::RGBA;
        desc.depth = DepthStencilFormat::NONE;
        desc.minFilter = desc.magFilter = TextureFilter::NEAREST;
        desc.label = "frame-readback-uniforms-test";
        ASSERT_TRUE(target.createFramebuffer(desc));
    }
    ObjectRender object;
    object.beginLoad(PrimitiveType::TRIANGLES);
    object.setShader(&shader);
    object.setImmediatePipelines(true);
    ASSERT_TRUE(object.endLoadDynamic(PrimitiveType::TRIANGLES, IndexType::NONE));
    PipelineState state;
    state.target.color = ColorFormat::RGBA;
    state.target.depth = DepthStencilFormat::NONE;
    state.blend = BlendMode::NONE;
    auto draw = [&](FramebufferRender& target, float r, float g, float b) {
        float color[4] = {r, g, b, 1.0f};
        CameraRender pass;
        pass.setClearColor(Vector4(0.0f, 0.0f, 0.0f, 0.0f));
        pass.startRenderPass(&target);
        object.addTexture(oneSlot, ShaderStageType::FRAGMENT, &one);
        if (object.beginDraw(state)) {
            object.applyUniformBlock(slot, sizeof(color), color);
            object.draw(0, 3, 1);
        } else {
            ADD_FAILURE() << "no draw";
        }
        pass.endRenderPass();
    };
    // the first texel's RGB
    auto colorOf = [&](FramebufferRender& target, std::string& error) {
        std::vector<uint8_t> bytes;
        if (!FrameReadback::readTexture(target.getColorTexture(), 4, 4, 4, bytes, &error) || bytes.size() < 4) return std::string("unread");
        return std::to_string(bytes[0]) + "," + std::to_string(bytes[1]) + "," + std::to_string(bytes[2]);
    };

    SystemRender::commit();
    std::string first, second, error;
    testsupport::runWithWatchdog(60.0, "FrameReadbackGpu.TwoReadsInOneFrameKeepEveryDrawsUniforms", [&] {
        draw(targets[0], 1.0f, 0.0f, 0.0f);
        draw(targets[2], 1.0f, 1.0f, 0.0f);
        first = colorOf(targets[0], error);
        draw(targets[1], 0.0f, 1.0f, 0.0f);
        second = colorOf(targets[1], error);
        draw(targets[2], 0.0f, 0.0f, 1.0f);
        SystemRender::commit();
    });
    EXPECT_EQ(first, "255,0,0") << error;
    EXPECT_EQ(second, "0,255,0") << error;
    EXPECT_EQ(colorOf(targets[0], error), "255,0,0") << error;
    EXPECT_EQ(colorOf(targets[1], error), "0,255,0") << error;
    EXPECT_EQ(colorOf(targets[2], error), "0,0,255") << error;

    object.destroy();
    shader.destroyShader();
    for (FramebufferRender& target : targets) target.destroyFramebuffer();
    one.destroyTexture();
    SystemRender::commitQueue();
    SystemRender::executeQueue();
}

TEST_F(FrameReadbackGpu, AReadInsideAPassIsRefused) {
    Framebuffer drawn, read;
    ASSERT_TRUE(makeTarget(drawn, "frame-readback-in-pass-drawn"));
    ASSERT_TRUE(makeTarget(read, "frame-readback-in-pass-read"));
    SystemRender::commit();
    LogCapture log;
    sg_pass pass = {};
    pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
    pass.attachments = drawn.getRender().backend.get(0);
    sg_begin_pass(&pass);
    std::vector<uint8_t> bytes;
    std::string error;
    bool readInside = true;
    testsupport::runWithWatchdog(60.0, "FrameReadbackGpu.AReadInsideAPassIsRefused", [&] {
        readInside = FrameReadback::readTexture(read.getRender().getColorTexture(), 4, 4, 4, bytes, &error);
    });
    sg_end_pass();
    SystemRender::commit();
    EXPECT_FALSE(readInside);
    EXPECT_NE(error.find("inside a pass"), std::string::npos) << error;
    EXPECT_TRUE(log.contains("FrameReadback: a readback inside a pass"));
    drawn.destroy();
    read.destroy();
}

}  // namespace FrameReadbackGpuTest_cpp
