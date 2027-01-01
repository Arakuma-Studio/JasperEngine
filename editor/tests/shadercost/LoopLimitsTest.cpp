// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S108: which loops of a shader a cost counts at their maximum, read from the SPIR-V that is translated for the compiler.

#include "shader/ShaderVariantCompiler.h"
#include "shadercost/LoopLimits.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace LoopLimitsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor::shadercost;

namespace {

    std::vector<uint32_t> compiled(const std::string& functions, const std::string& body) {
        const std::string source = R"(#version 450
in vec2 v_uv;
out vec4 g_finalColor;
uniform u_fs_scene {
    vec4 count;       // x, y: how many
    ivec4 counts[2];
    vec4 values[64];
} scene;
uniform texture2D u_map;
uniform sampler u_map_smp;
)" + functions + "\nvoid main() {\n    float sum = 0.0;\n" + body + "\n    g_finalColor = vec4(sum);\n}\n";
        std::vector<uint32_t> spirv;
        std::string error, log;
        EXPECT_TRUE(ShaderVariantCompiler::compileFragmentToSpirv(source, spirv, &error, &log)) << error << log << source;
        return spirv;
    }

    std::vector<ShaderLoop> loopsOf(const std::string& functions, const std::string& body) {
        const std::optional<std::vector<ShaderLoop>> loops = shaderLoops(compiled(functions, body));
        EXPECT_TRUE(loops.has_value());
        std::vector<ShaderLoop> found = loops.value_or(std::vector<ShaderLoop>());
        for (ShaderLoop& loop : found) {
            EXPECT_NE(loop.end, 0u);
            loop.end = 0;   // ALoopIsStillTheSameOne has it
        }
        return found;
    }

    using Loops = std::vector<ShaderLoop>;

    std::string described(const Loops& loops) {
        const char* names[] = {"constant", "pixel", "pixel count", "uniform", "unknown"};
        std::string text;
        for (const ShaderLoop& loop : loops) text += std::string(names[static_cast<int>(loop.count)]) + " " + (loop.maximum ? std::to_string(*loop.maximum) : "-") + "; ";
        return text;
    }

    struct LoopCase {
        const char* name;
        const char* functions;
        const char* body;
        Loops loops;
    };

    const char* kAdd = " sum += scene.values[i].x; ";

    std::string withAdd(std::string text) {
        for (size_t at = text.find("ADD"); at != std::string::npos; at = text.find("ADD", at)) text.replace(at, 3, kAdd);
        return text;
    }

}

TEST(LoopLimits, WhatEndsALoop) {
    const auto constant = LoopCount::Constant, uniform = LoopCount::Uniform, pixel = LoopCount::Pixel, pixelCount = LoopCount::PixelCount;
    const LoopCase cases[] = {
        // the engine's idiom, at a limit a compiler unrolls and at one it does not
        {"uniform, 4 turns", "", "for (int i = 0; i < 4; i++) { if (i >= int(scene.count.x)) break; ADD }", {{uniform, 4}}},
        {"uniform, 64 turns", "", "for (int i = 0; i < 64; i++) { if (i >= int(scene.count.x)) break; ADD }", {{uniform, 64}}},
        {"in the loop's own condition", "", "for (int i = 0; i < 8 && i < int(scene.count.x); i++) { ADD }", {{uniform, 8}}},
        {"in variables", "", "for (int i = 0; ; i++) { bool all = i >= 8, enough = i >= int(scene.count.x), hit = sum > v_uv.x; if (all || enough || hit) break; ADD }", {{uniform, 8}}},
        {"no limit but the uniform", "", "for (int i = 0; i < int(scene.count.x); i++) { ADD }", {{uniform, std::nullopt}}},
        {"downwards from a uniform", "", "for (int i = int(scene.count.x); i > 0; i--) { ADD }", {{uniform, std::nullopt}}},
        {"a step of a uniform's size", "", "for (float t = 0.0; t < 1.0; t += scene.count.x) { sum += t; }", {{uniform, std::nullopt}}},
        {"a flag of the scene", "", "for (int i = 0; i < 8; i++) { if (scene.count.y > 0.5) break; ADD }", {{uniform, 8}}},
        {"the counter in a while", "", "int i = 0; while (i < 8) { if (float(i) >= scene.count.x) break; ADD i++; }", {{uniform, 8}}},
        // nested, each its own answer
        {"uniform around constant", "", "for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x)) break; for (int j = 0; j < 3; j++) { sum += float(j); } }", {{uniform, 8}, {constant, 3}}},
        {"constant around uniform", "", "for (int j = 0; j < 3; j++) { for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x)) break; ADD } }", {{constant, 3}, {uniform, 8}}},
        {"the inner one ends at the outer's turn", "", "for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x)) break; for (int j = 0; j < i; j++) { ADD } }", {{uniform, 8}, {uniform, std::nullopt}}},
        // one exit with a uniform and the pixel's data
        {"uniform or pixel", "", "for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x) || sum > v_uv.x) break; ADD }", {{uniform, 8}}},
        {"uniform or a texel", "", "for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x) || texture(sampler2D(u_map, u_map_smp), v_uv + float(i)).x > 0.5) break; ADD }", {{uniform, 8}}},
        // through a function's parameter: one of two calls gives a uniform
        {"parameter", "float add(int n) { float sum = 0.0; for (int i = 0; i < 8; i++) { if (i >= n) break; ADD } return sum; }", "sum = add(3) + add(int(scene.count.x));", {{uniform, 8}}},
        {"parameter, constants alone", "float add(int n) { float sum = 0.0; for (int i = 0; i < 8; i++) { if (i >= n) break; ADD } return sum; }", "sum = add(3) + add(5);", {{constant, 8}}},
        {"parameter by value", "float add(const int n) { float sum = 0.0; for (int i = 0; i < 8; i++) { if (i >= n) break; ADD } return sum; }", "sum = add(int(scene.count.x)) + add(3);", {{uniform, 8}}},
        {"a function's result", "int howMany() { return int(scene.count.x); }", "for (int i = 0; i < 8; i++) { if (i >= howMany()) break; ADD }", {{uniform, 8}}},
        {"an out parameter", "void howMany(out int n) { n = int(scene.count.x); }", "int n; howMany(n); for (int i = 0; i < 8; i++) { if (i >= n) break; ADD }", {{uniform, 8}}},
        // through a variable
        {"variable and ternary", "", "int n = scene.count.y > 0.5 ? int(scene.count.x) : 2; for (int i = 0; i < 8; i++) { if (i >= n) break; ADD }", {{uniform, 8}}},
        {"constants a uniform picks", "", "int n = 2; if (scene.count.y > 0.5) n = 6; for (int i = 0; i < 8; i++) { if (i >= n) break; ADD }", {{uniform, 8}}},
        {"an array of the block", "", "for (int k = 0; k < 2; k++) for (int i = 0; i < 8; i++) { if (i >= scene.counts[k].y) break; ADD }", {{constant, 2}, {uniform, 8}}},
        {"a texel every pixel reads", "", "for (int i = 0; i < 8; i++) { if (i >= int(texelFetch(sampler2D(u_map, u_map_smp), ivec2(3, 0), 0).x)) break; ADD }", {{uniform, 8}}},
        // the lights of the pixel's tile (includes/tiled_lights.glsl)
        {"a count the pixel reads", "", "int n = int(texelFetch(sampler2D(u_map, u_map_smp), ivec2(gl_FragCoord.xy) / 16, 0).x); for (int i = 0; i < 32; i++) { if (i >= n) break; ADD }", {{pixelCount, 32}}},
        // the count is the real one
        {"constant", "", "for (int i = 0; i < 6; i++) { ADD }", {{constant, 6}}},
        {"constant, a step of 2, an end included", "", "for (int i = -2; i <= 2; i += 2) { sum += float(i); }", {{constant, 3}}},
        {"constant, downwards", "", "for (int i = 5; i >= 0; --i) { ADD }", {{constant, 6}}},
        {"constant, in a uniform's branch", "", "if (scene.count.x > 0.5) { int n = 6; for (int i = 0; i < n; i++) { ADD } }", {{constant, std::nullopt}}},
        // the composite's upsampling (volumetric_composite.frag): the 9 turns more are an edge's
        {"constant with a pixel's early exit", "", "for (int i = 0; i < 13; i++) { if (i == 4 && (sum > v_uv.x || scene.count.x > 0.5)) break; ADD }", {{pixel, 13}}},
        {"a pixel's march", "", "float t = 0.0; while (t < scene.count.x) { t += texture(sampler2D(u_map, u_map_smp), v_uv * t).x; } sum = t;", {{pixel, std::nullopt}}},
        // how a constant end can be written
        {"constant, not equal", "", "for (int i = 0; i != 6; i++) { ADD }", {{constant, 6}}},
        {"constant, never equal", "", "for (int i = 0; i != 7; i += 2) { ADD }", {{constant, std::nullopt}}},
        {"constant, equal", "", "for (int i = 0; ; i++) { if (i == 5) break; ADD }", {{constant, 5}}},
        {"constant, while equal", "", "for (int i = 0; i == 0; i++) { ADD }", {{constant, std::nullopt}}},
        {"constant, greater", "", "for (int i = 5; i > 0; i--) { ADD }", {{constant, 5}}},
        {"constant, the limit first", "", "for (int i = 0; 6 > i; i++) { ADD }", {{constant, 6}}},
        {"constant, in floats", "", "for (float t = 0.0; t < 1.0; t += 0.25) { sum += t; }", {{constant, 4}}},
        // a counter in a sum, and one behind too many to follow
        {"the counter and one more", "", "for (int i = 0; i < 8; i++) { if (i + 1 >= int(scene.count.x)) break; ADD }", {{uniform, 8}}},
        {"one more than the counter", "", "for (int i = 0; i < 8; i++) { if (1 + i >= int(scene.count.x)) break; ADD }", {{uniform, 8}}},
        {"the counter and a uniform", "", "for (int i = 0; i < 8; i++) { if (i + int(scene.count.x) >= 9) break; ADD }", {{uniform, 8}}},
        {"many sums", "", "for (int i = 0; i < 8; i++) { if (i + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 > 20) break; ADD }", {{constant, 8}}},
        // an exit inside a selection, whose condition decides too
        {"in a uniform's branch", "", "for (int i = 0; i < 8; i++) { if (scene.count.y > 0.5) { if (i >= 3) break; } ADD }", {{uniform, 8}}},
        {"beside a switch", "", "for (int i = 0; i < 8; i++) { switch (int(scene.count.y)) { case 1: sum += 1.0; break; case 2: sum += 2.0; break; } if (i >= int(scene.count.x)) break; ADD }", {{uniform, 8}}},
        // a && that was compiled to branches, in a value
        {"a number out of an and", "", "int n = int(scene.count.y > 0.5 && texture(sampler2D(u_map, u_map_smp), v_uv).x > 0.5); for (int i = 0; i < 8; i++) { if (i >= n) break; ADD }", {{uniform, 8}}},
        // the limit of this reader, which its header states (atmosphere_denoise.frag)
        {"turns a uniform skips", "", "for (int i = 0; i < 5; i++) { if (i > int(scene.count.x)) continue; ADD }", {{constant, 5}}},
    };
    for (const LoopCase& c : cases) {
        SCOPED_TRACE(c.name);
        EXPECT_EQ(described(loopsOf(withAdd(c.functions), withAdd(c.body))), described(c.loops));
    }
}

TEST(LoopLimits, AUniformIsNotHiddenByAnUnknown) {
    EXPECT_EQ(shaderLoopCount(std::nullopt), LoopCount::Unknown);
    EXPECT_EQ(shaderLoopCount(Loops{}), LoopCount::Constant);
    EXPECT_EQ(shaderLoopCount(Loops{{LoopCount::Pixel, 13}, {LoopCount::Constant, 4}}), LoopCount::Pixel);
    EXPECT_EQ(shaderLoopCount(Loops{{LoopCount::Pixel, 13}, {LoopCount::Unknown, {}}}), LoopCount::Unknown);
    EXPECT_EQ(shaderLoopCount(Loops{{LoopCount::PixelCount, 32}, {LoopCount::Unknown, {}}}), LoopCount::PixelCount);
    EXPECT_EQ(shaderLoopCount(Loops{{LoopCount::PixelCount, 32}, {LoopCount::Uniform, 4}}), LoopCount::Uniform);
    EXPECT_EQ(shaderLoopCount(Loops{{LoopCount::Uniform, 8}, {LoopCount::Unknown, {}}}), LoopCount::Uniform);
}

// What the reader does not follow is unknown, never constant
TEST(LoopLimits, AnInstructionItDoesNotKnowIsUnknown) {
    for (const char* end : {"i >= int(scene.count.x)", "i + int(scene.count.x) >= 9"}) {
        SCOPED_TRACE(end);
        std::vector<uint32_t> spirv = compiled("", withAdd("for (int i = 0; i < 8; i++) { if (" + std::string(end) + ") break; ADD }"));
        ASSERT_EQ(shaderLoopCount(shaderLoops(spirv)), LoopCount::Uniform);
        size_t changed = 0;
        for (size_t at = 5; at < spirv.size() && (spirv[at] >> 16) != 0; at += spirv[at] >> 16) {
            constexpr uint32_t kConvertFToS = 110, kAtomicLoad = 227;
            if ((spirv[at] & 0xffff) != kConvertFToS) continue;
            spirv[at] = (spirv[at] & 0xffff0000u) | kAtomicLoad;
            changed++;
        }
        ASSERT_EQ(changed, 1u);
        const std::optional<Loops> loops = shaderLoops(spirv);
        ASSERT_TRUE(loops && loops->size() == 1);
        EXPECT_EQ(loops->front().count, LoopCount::Unknown);
        EXPECT_EQ(loops->front().maximum, 8u);
    }
}

TEST(LoopLimits, ADamagedModuleHasNoAnswer) {
    const std::vector<uint32_t> spirv = compiled("", withAdd("for (int i = 0; i < 8; i++) { if (i >= int(scene.count.x)) break; ADD }"));
    EXPECT_FALSE(shaderLoops({}).has_value());
    EXPECT_FALSE(shaderLoops({1, 2, 3, 4, 5, 6}).has_value());
    // cut anywhere, it is refused or read, and never past its end
    size_t refused = 0;
    for (size_t words = 0; words < spirv.size(); words++)
        refused += !shaderLoops(std::vector<uint32_t>(spirv.begin(), spirv.begin() + static_cast<ptrdiff_t>(words))).has_value();
    EXPECT_GT(refused, spirv.size() / 2);
    // a pointer into itself leads nowhere
    std::vector<uint32_t> circle = spirv;
    for (size_t at = 5; at < circle.size(); at += circle[at] >> 16) {
        constexpr uint32_t kAccessChain = 65;
        if ((circle[at] & 0xffff) == kAccessChain) circle[at + 3] = circle[at + 2];
    }
    EXPECT_EQ(shaderLoopCount(shaderLoops(circle)), LoopCount::Unknown);
    // any word lost or changed: an answer or none, but it returns
    for (size_t word = 5; word < spirv.size(); word++) {
        std::vector<uint32_t> damaged = spirv;
        damaged[word] ^= 0x15u;
        shaderLoops(damaged);
    }
}

// Two versions of a shader: whether their cycles were counted at the same turns
TEST(LoopLimits, WhatTwoVersionsAreCountedAt) {
    const auto uniform = LoopCount::Uniform, pixelCount = LoopCount::PixelCount, unknown = LoopCount::Unknown;
    const std::optional<uint32_t> none;
    struct TurnsCase {
        const char* name;
        std::optional<Loops> before, after;
        LoopTurns turns;
    };
    const TurnsCase cases[] = {
        {"no loops", Loops{}, Loops{}, LoopTurns::Same},
        {"constant loops are what they cost", Loops{{LoopCount::Constant, 8}, {LoopCount::Pixel, 9}}, Loops{{LoopCount::Constant, 2}}, LoopTurns::Same},
        {"another order", Loops{{uniform, 8}, {pixelCount, 32}, {uniform, 4}}, Loops{{uniform, 4}, {uniform, 8}, {pixelCount, 32}}, LoopTurns::Same},
        {"lower", Loops{{uniform, 8}}, Loops{{uniform, 1}}, LoopTurns::Fewer},
        {"higher", Loops{{uniform, 8}}, Loops{{uniform, 16}}, LoopTurns::More},
        {"one of two lower", Loops{{uniform, 8}, {uniform, 4}}, Loops{{uniform, 8}, {uniform, 2}}, LoopTurns::Fewer},
        {"a loop less", Loops{{uniform, 8}, {uniform, 4}}, Loops{{uniform, 8}}, LoopTurns::Fewer},
        {"a loop more", Loops{}, Loops{{uniform, 8}}, LoopTurns::More},
        {"one lower, one higher", Loops{{uniform, 8}, {uniform, 4}}, Loops{{uniform, 16}, {uniform, 2}}, LoopTurns::Other},
        {"another kind of end", Loops{{uniform, 8}}, Loops{{pixelCount, 8}}, LoopTurns::Other},
        {"a maximum nobody knows, in one", Loops{{uniform, 8}}, Loops{{uniform, none, 7}}, LoopTurns::Other},
        {"in both, the same loop", Loops{{unknown, none, 7}}, Loops{{unknown, none, 7}}, LoopTurns::Same},
        {"in both, another loop", Loops{{unknown, none, 7}}, Loops{{unknown, none, 8}}, LoopTurns::Other},
        {"in both, and no fingerprint", Loops{{unknown, none}}, Loops{{unknown, none}}, LoopTurns::Other},
        {"a shader nobody read", std::nullopt, Loops{}, LoopTurns::Other},
    };
    for (const TurnsCase& c : cases) EXPECT_EQ(compareLoopTurns(c.before, c.after), c.turns) << c.name;

    EXPECT_EQ(loopTurnsText({}), "no such loop");
    EXPECT_EQ(loopTurnsText({{uniform, 1}}), "1 turn");
    EXPECT_EQ(loopTurnsText({{uniform, 4}, {uniform, 32}, {uniform, 4}, {uniform, 8}}), "32, 8 and 4 turns");
    EXPECT_EQ(loopTurnsText({{uniform, none}}), "a maximum that is not known");
    EXPECT_EQ(loopTurnsText({{uniform, 8}, {uniform, none}}), "8 turns and a maximum that is not known");
}

// The fingerprint is of what ends the loop: another edit of the shader leaves it, a change of the limit does not
TEST(LoopLimits, ALoopIsStillTheSameOne) {
    const auto end = [](const std::string& functions, const std::string& body) {
        const std::optional<Loops> loops = shaderLoops(compiled(functions, withAdd(body)));
        EXPECT_TRUE(loops && !loops->empty());
        return loops && !loops->empty() ? loops->back().end : 0;
    };
    const uint64_t first = end("", "for (int i = 0; i < int(scene.count.x); i++) { ADD }");
    EXPECT_EQ(end("float twice(float x) { return x * 2.0; }", "sum = twice(v_uv.x); for (int i = 0; i < int(scene.count.x); i++) { sum += 3.0; }"), first);
    const char* others[] = {
        "for (int i = 0; i < int(scene.count.y); i++) { ADD }",         // another value
        "for (int i = 0; i < int(scene.count.x) + 1; i++) { ADD }",
        "for (int i = 0; i <= int(scene.count.x); i++) { ADD }",
        "for (int i = 1; i < int(scene.count.x); i++) { ADD }",         // where it starts
        "for (int i = 0; i < int(scene.count.x); i += 2) { ADD }",      // its step
        "for (int i = 0; i < min(int(scene.count.x), 4); i++) { ADD }",
    };
    for (const char* other : others) EXPECT_NE(end("", other), first) << other;
}

}
