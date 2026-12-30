// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/HalfPrecisionProbe.h"

#include "pool/ShaderPool.h"
#include "render/CameraRender.h"
#include "render/FrameReadback.h"
#include "render/ObjectRender.h"
#include "render/PipelineState.h"
#include "render/ShaderRender.h"
#include "render/TextureRender.h"
#include "shader/ShaderVariantCompiler.h"
#include "shadercost/HalfPrecision.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace jasperengine::editor::shadercost {

namespace {

    constexpr int kProbeSize = 4;      // pixels, one vec4 of the table each
    constexpr int kProbeAttempts = 600;

    // A fullscreen triangle with no vertex buffer
    const char* kProbeVertex = R"(#version 450
void main() {
    vec2 corner = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
    #ifdef IS_VULKAN
        gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
    #endif
}
)";

    // White where the reduced-precision copy of a value is, bit for bit, the 16-bit float it must be
    const char* kProbeFragment = R"(#version 450
out vec4 g_finalColor;
uniform u_fs_probe {
    vec4 exact[4];
    vec4 rounded[4];
} probe;
void main() {
    int i = clamp(int(gl_FragCoord.x), 0, 3);
    mediump vec4 reduced = probe.exact[i];
    g_finalColor = vec4(equal(floatBitsToUint(reduced), floatBitsToUint(probe.rounded[i])));
}
)";

    struct ProbeValues {
        float exact[16] = {1.0f, 2049.0f, 2051.0f, 0.1f, 65504.0f, 65519.0f, 65520.0f, -2049.0f,
                           6.0e-5f, 6.103515625e-5f, 1.0f / 3.0f, 1000.3f, 0.0f, 12.9898f, 43758.5453f, -0.1f};
        float rounded[16] = {1.0f, 2048.0f, 2052.0f, 0.0999755859375f, 65504.0f, 65504.0f, std::numeric_limits<float>::infinity(), -2048.0f,
                             0.0f, 6.103515625e-5f, 0.333251953125f, 1000.5f, 0.0f, 12.9921875f, 43744.0f, -0.0999755859375f};
    };

}

struct HalfPrecisionProbe::Gpu {
    std::shared_ptr<ShaderRender> shader = std::make_shared<ShaderRender>();
    ObjectRender object;
    TextureRender target;
    bool loaded = false;
    int attempts = 0;

    ~Gpu() {
        object.destroy();
        shader->destroyShader();
        target.destroyTexture();
    }
};

HalfPrecisionProbe::HalfPrecisionProbe(bool round): round(round) {}

HalfPrecisionProbe::~HalfPrecisionProbe() = default;

HalfPrecisionProbe::State HalfPrecisionProbe::fail(const std::string& what) {
    why = what;
    gpu.reset();
    return state = State::Fails;
}

HalfPrecisionProbe::State HalfPrecisionProbe::advance() {
    if (state != State::Waiting) return state;
    if (!gpu) {
        ShaderVariantCompiler::SpirvFilterFn filter;
        if (round) {
            filter = [](ShaderStageType, std::vector<uint32_t>& spirv, std::string& error) {
                HalfPrecisionCount count;
                if (roundHalfPrecision(spirv, count)) return true;
                error = "the compiled shader could not be read";
                return false;
            };
        }
        ShaderData data;
        std::string error, log;
        if (!ShaderVariantCompiler::compileSources(kProbeVertex, kProbeFragment, ShaderPool::getShaderBackend(), data, &error, &log, filter))
            return fail("16-bit maths does not compile for this graphics API: " + error + (log.empty() ? "" : "\n" + log));
        gpu = std::make_unique<Gpu>();
        if (!gpu->shader->createShader(data)) return fail("this graphics driver refused the 16-bit maths");
        if (!gpu->target.createFramebufferTexture(TextureType::TEXTURE_2D, false, false, kProbeSize, kProbeSize, TextureFilter::NEAREST, TextureFilter::NEAREST,
                                                  TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE, ColorFormat::RGBA, 1, false, false, 1))
            return fail("no render target for the 16-bit check");
    }
    if (++gpu->attempts > kProbeAttempts) return fail("the 16-bit check's shader never got ready");
    if (!gpu->loaded) {
        gpu->object.beginLoad(PrimitiveType::TRIANGLES);
        gpu->object.setShader(gpu->shader.get());
        gpu->object.setImmediatePipelines(true);
        if (!gpu->object.endLoadDynamic(PrimitiveType::TRIANGLES, IndexType::NONE)) return state;
        gpu->loaded = true;
    }

    PipelineState pipeline;
    pipeline.target.color = ColorFormat::RGBA;
    pipeline.target.depth = DepthStencilFormat::NONE;
    pipeline.target.sampleCount = 1;
    pipeline.blend = BlendMode::NONE;
    CameraRender pass;
    pass.setClearColor(Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    pass.setLabel("16-bit check");
    pass.startRenderPass(&gpu->target, 0, 0);
    const bool drawn = gpu->object.beginDraw(pipeline);
    if (drawn) {
        ProbeValues values;
        const int block = gpu->shader->shaderData.getUniformBlockIndexByName("u_fs_probe");
        if (block >= 0) gpu->object.applyUniformBlock(block, sizeof(values), &values);
        gpu->object.draw(0, 3, 1);
    }
    pass.endRenderPass();
    if (!drawn) return state;

    std::vector<uint8_t> pixels;
    std::string error;
    if (!FrameReadback::readTexture(gpu->target, kProbeSize, kProbeSize, 4, pixels, &error)) return fail("the 16-bit check could not be read back: " + error);
    if (!std::all_of(pixels.begin(), pixels.end(), [](uint8_t channel) { return channel == 255; }))
        return fail("this GPU did not round to 16 bits as asked");
    gpu.reset();
    return state = State::Works;
}

}
