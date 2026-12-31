// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S108 R33: the SPIR-V rewrite that rounds reduced-precision results to 16 bits, translated for every backend. What a
// GPU makes of it: engine/tests/core/shadercost/HalfPrecisionGpuTest.cpp.

#include "pool/ShaderPool.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderVariantCompiler.h"
#include "shadercost/HalfPrecision.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace HalfPrecisionTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;

namespace {

    const char* kVertex = R"(#version 450
in vec4 a_position;
out vec2 v_uv;
void main() {
    v_uv = a_position.zw;
    gl_Position = vec4(a_position.xy, 0.0, 1.0);
}
)";

    // every kind of value a fragment shader can compute with reduced precision
    const char* kEveryKind = R"(#version 450
in vec2 v_uv;
out vec4 g_finalColor;
uniform u_fs_values {
    vec4 tint;
    mat3 turn;
    ivec4 steps;
} values;
uniform texture2D u_map;
uniform sampler u_map_smp;
mediump float gain(mediump float x, const mediump vec3 y) { return x * 2.0 + y.x; }
void main() {
    mediump vec4 color = texture(sampler2D(u_map, u_map_smp), v_uv) * values.tint;
    mediump mat3 turn = values.turn;
    mediump vec3 turned = turn * color.rgb;
    mediump vec2 two = v_uv * 4096.0;
    mediump float sum = 0.0;
    mediump int step = values.steps.x * 300;
    for (int i = 0; i < values.steps.y; i++) {
        sum += gain(two.x, turned);
        if (sum > 8.0) break;
    }
    mediump uint cell = uint(two.y) * 77u;
    g_finalColor = vec4(turned, color.a > 0.5 ? sum : fract(two.y)) + vec4(float(step)) + vec4(float(cell));
}
)";

    const char* kFullPrecision = R"(#version 450
in vec2 v_uv;
out vec4 g_finalColor;
void main() { g_finalColor = vec4(fract(v_uv * 4096.0), 0.0, 1.0); }
)";

    struct Compiled {
        bool ok = false;
        std::string error;
        ShaderData data;
        HalfPrecisionCount fragment;
        bool changed = false;
    };

    Compiled compileRounded(const char* fragment, ShaderBackend backend) {
        Compiled result;
        std::string log;
        result.ok = ShaderVariantCompiler::compileSources(kVertex, fragment, backend, result.data, &result.error, &log,
            [&result](ShaderStageType stage, std::vector<uint32_t>& spirv, std::string&) {
                const std::vector<uint32_t> before = spirv;
                HalfPrecisionCount count;
                const bool ok = roundHalfPrecision(spirv, count);
                if (stage == ShaderStageType::FRAGMENT) {
                    result.fragment = count;
                    result.changed = spirv != before;
                }
                return ok;
            });
        result.error += log;
        return result;
    }

    const std::string& fragmentText(const Compiled& compiled) {
        static const std::string none;
        for (const ShaderStage& stage : compiled.data.stages)
            if (stage.type == ShaderStageType::FRAGMENT) return stage.source;
        return none;
    }

}

TEST(HalfPrecision, EveryBackendTranslatesTheRounding) {
    for (const ShaderBackend backend : ShaderPool::getShaderBackends()) {
        SCOPED_TRACE(ShaderPool::getShaderBackendName(backend));
        Compiled compiled = compileRounded(kEveryKind, backend);
        ASSERT_TRUE(compiled.ok) << compiled.error;
        EXPECT_TRUE(compiled.changed);
        EXPECT_GT(compiled.fragment.reduced, 20u);
        EXPECT_EQ(compiled.fragment.unsupported, 0u);
        const std::string& text = fragmentText(compiled);
        const char* bits = backend == ShaderBackend::D3D11 ? "asuint(" : backend == ShaderBackend::GLCore || backend == ShaderBackend::GLES3 ? "floatBitsToUint(" : "as_type<uint";
        // Vulkan takes the SPIR-V itself
        if (backend != ShaderBackend::Vulkan) {
            EXPECT_NE(text.find(bits), std::string::npos) << text;
        }
        // GLSL 4.1 has no such function, HLSL neither
        EXPECT_EQ(text.find("packHalf2x16"), std::string::npos) << text;
        // Direct3D's own compiler takes it (Windows only)
        if (backend == ShaderBackend::D3D11) {
            EXPECT_NO_THROW(ShaderBuilder::compileHlslBytecode(compiled.data));
        }
    }
}

TEST(HalfPrecision, LeavesAFullPrecisionShaderAlone) {
    const Compiled compiled = compileRounded(kFullPrecision, ShaderBackend::GLCore);
    ASSERT_TRUE(compiled.ok) << compiled.error;
    EXPECT_FALSE(compiled.changed);
    EXPECT_EQ(compiled.fragment.reduced, 0u);
}

TEST(HalfPrecision, RoundsTheEnginesOwnReducedPrecisionShaders) {
    // the post-processing uber and bloom passes, which ship with mediump
    for (const char* spec : {"blit:Fxa,Cab,Lut,Vig,Dth,Blm", "bloom:0x1", "bloom:0x4"}) {
        SCOPED_TRACE(spec);
        ShaderKey key;
        std::string error, log;
        ASSERT_TRUE(ShaderPool::parseShaderSpec(spec, key, &error)) << error;
        for (const ShaderBackend backend : {ShaderBackend::GLCore, ShaderBackend::Vulkan, ShaderBackend::D3D11}) {
            HalfPrecisionCount count;
            ShaderData data;
            const bool ok = ShaderVariantCompiler::compile(key, backend, nullptr, data, &error, &log, {}, {},
                [&count](ShaderStageType stage, std::vector<uint32_t>& spirv, std::string&) {
                    HalfPrecisionCount found;
                    const bool read = roundHalfPrecision(spirv, found);
                    if (stage == ShaderStageType::FRAGMENT) count = found;
                    return read;
                });
            ASSERT_TRUE(ok) << error << log;
            EXPECT_GT(count.reduced, 0u);
            EXPECT_EQ(count.unsupported, 0u);
        }
    }
}

TEST(HalfPrecision, RefusesADamagedModule) {
    HalfPrecisionCount count;
    std::vector<uint32_t> spirv;
    ASSERT_TRUE(ShaderVariantCompiler::compileFragmentToSpirv(kFullPrecision, spirv));
    spirv.back() += 4u << 16;   // its last instruction runs past the end
    const std::vector<uint32_t> before = spirv;
    EXPECT_FALSE(roundHalfPrecision(spirv, count));
    EXPECT_EQ(spirv, before);
    spirv.clear();
    EXPECT_FALSE(countHalfPrecision(spirv, count));
}

}
