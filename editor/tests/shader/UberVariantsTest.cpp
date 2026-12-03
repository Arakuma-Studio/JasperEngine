// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The S13 uber variants on every backend an export targets (docs/specs/S13-post-fx.md AC11):
// each new bit alone (the grain types with the grain) and all bits on compile to GLSL 410,
// GLSL 300 es, HLSL 5, MSL (macOS, iOS) and SPIR-V within the engine's resource budget. The
// editor's shader compiler has every language (a game's has its own platform's only).

#include <gtest/gtest.h>

#include "pool/ShaderPool.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"

#include <string>
#include <vector>

namespace UberVariantsTest_cpp {

using namespace jasperengine;

TEST(UberVariants, CompileForEveryBackend) {
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    const std::vector<uint32_t> variants = {
        UBER_VHS, UBER_HALATION, UBER_FILM_DAMAGE, UBER_GRAIN | UBER_GRAIN_LENS, UBER_GRAIN | UBER_GRAIN_FILMIC,
        UBER_VHS | UBER_HALATION | UBER_FILM_DAMAGE | UBER_GRAIN | UBER_GRAIN_LENS | UBER_BLOOM | UBER_LUT | UBER_DITHER,
        // S48's Glitch alone and with the pixel-art bits it meets (Stretch Fill, Palette Quantize)
        UBER_GLITCH, UBER_GLITCH | UBER_SHARP_BILINEAR | UBER_PALETTE | UBER_PIXELATE,
        (1u << UBER_FEATURE_COUNT) - 1u,
    };
    for (ShaderBackend backend : ShaderPool::getShaderBackends()) {
        for (uint32_t features : variants) {
            ShaderData data;
            std::string error, log;
            const std::string name = ShaderPool::getShaderStr(ShaderType::BLIT, features, 0) + " (" + ShaderPool::getShaderLangStr(backend) + ")";
            EXPECT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::BLIT, features), backend, nullptr, data, &error, &log))
                << name << ": " << error << "\n" << log;
            EXPECT_EQ(ShaderVariantCompiler::checkResourceBudget(data), "") << name;
        }
    }
}

// #78: the background's vignette and dither under the in-shader colour, on every backend
TEST(UberVariants, BackgroundCompilesForEveryBackend) {
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    for (ShaderBackend backend : ShaderPool::getShaderBackends()) {
        ShaderData data;
        std::string error, log;
        EXPECT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::BACKGROUND, 0), backend, nullptr, data, &error, &log))
            << ShaderPool::getShaderLangStr(backend) << ": " << error << "\n" << log;
        EXPECT_NE(data.getUniformBlockIndexByName("u_fs_background"), -1) << ShaderPool::getShaderLangStr(backend);
        EXPECT_NE(data.getUniformBlockIndexByName("u_fs_postColor"), -1) << ShaderPool::getShaderLangStr(backend);
    }
}

// VFX R34, R47: the Visual Effects' screen pass, each combination of its parts, on every backend (no
// derivative, no texture fetch in its loop, the frame read only with the Impact Frame)
TEST(UberVariants, VfxScreenCompilesForEveryBackend) {
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    for (ShaderBackend backend : ShaderPool::getShaderBackends()) {
        for (uint32_t parts = 1; parts < 16u; parts++) {
            ShaderData data;
            std::string error, log;
            const std::string name = ShaderPool::getShaderStr(ShaderType::VFX_SCREEN, parts, 0) + " (" + ShaderPool::getShaderLangStr(backend) + ")";
            EXPECT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::VFX_SCREEN, parts), backend, nullptr, data, &error, &log))
                << name << ": " << error << "\n" << log;
            EXPECT_NE(data.getUniformBlockIndexByName("u_fs_vfxScreen"), -1) << name;
            // the Impact Frame bit alone samples the frame
            EXPECT_EQ(data.getTextureIndexByName("u_vfxFrame").first != -1, (parts & 2u) != 0) << name;
            EXPECT_EQ(ShaderVariantCompiler::checkResourceBudget(data), "") << name;
        }
    }
}

}  // namespace UberVariantsTest_cpp
