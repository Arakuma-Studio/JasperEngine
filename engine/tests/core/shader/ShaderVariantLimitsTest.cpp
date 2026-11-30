// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S104's baked receiver variants against GLES3/WebGL2's guarantees (docs/specs/S104-baked-dynamic-
// lighting.md AC18, R53-R57): the baked lighting takes one fragment texture and one sampler (R54)
// and its per-light vectors keep the heaviest Lit within 224 fragment uniform vectors (R56); a
// variant still past the bind limits is built without it, after every other fallback (R55). Each
// case prints what the GLES3 fragment stage costs ([baked-gles] lines).

#include "pool/ShaderPool.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"
#include "texture/MaterialPbr.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

namespace ShaderVariantLimitsTest_cpp {

using namespace jasperengine;

namespace {

    struct LimitsCompiled {
        ShaderData data;
        std::string log;
        std::string name;
    };

    struct LimitsCase {
        uint64_t properties = 0;
        std::string reference;   // the builtin:lit reference with the variant's defines ("": none)
    };

    // a textured, normal-mapped baked receiver (masks and bounce) under shadowing point and spot
    // lights at a High-filter tier, with what takes fragment textures (IBL, SSAO, the post colour)
    LimitsCase heavyBakedLit(int lightCapacity, bool tiled, const std::vector<std::string>& extraDefines = {}, bool receiver = true){
        SubmeshShaderInputs inputs;
        inputs.texCoord1 = true;
        inputs.texCoord2 = true;
        inputs.normal = true;
        inputs.tangent = true;
        inputs.baseColorTexture = true;
        inputs.normalTexture = true;
        inputs.bakedLighting = receiver ? (uint8_t)ShaderPool::BakedLighting::MASKS_AND_BOUNCE : 0;
        MeshShaderEnvironment environment;
        // (a scene with depth tiles and a patterned light: 'Lpt' on every lit variant, field 1 on the
        // meshes that are not receivers)
        environment.bakedDepthTiles = true;
        environment.lightPatterns = true;
        environment.lights = true;
        environment.lightCapacity = lightCapacity;
        environment.shadows = true;
        environment.shadowsHQ = true;
        environment.ibl = true;
        environment.ssao = true;
        environment.postColor = true;
        environment.fog = true;
        environment.tiledLights = tiled;
        const SubmeshShaderVariant variant = RenderSystem::getSubmeshShaderVariant(environment, inputs);
        LimitsCase out;
        out.properties = variant.properties;
        std::vector<std::string> defines = variant.litDefines;
        defines.insert(defines.end(), extraDefines.begin(), extraDefines.end());
        if (!defines.empty())
            out.reference = ShaderReference::withFeatures(ShaderReference::BUILTIN_LIT, defines);
        return out;
    }

    LimitsCompiled limitsCompile(const LimitsCase& variant, ShaderBackend backend){
        LimitsCompiled out;
        uint16_t customId = 0;
        CustomShaderSources sources;
        if (!variant.reference.empty()){
            customId = ShaderPool::registerCustomShader(variant.reference);
            sources = ShaderVariantCompiler::resolveCustomShaderSources(variant.reference, nullptr);
            EXPECT_TRUE(sources.valid) << sources.error;
        }
        out.name = ShaderPool::getShaderStr(ShaderType::MESH, variant.properties, customId) + " " + variant.reference +
                   " (" + ShaderPool::getShaderLangStr(backend) + ")";
        std::string error;
        EXPECT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::MESH, variant.properties, customId), backend,
                                                   variant.reference.empty() ? nullptr : &sources, out.data, &error, &out.log))
            << out.name << ": " << error << "\n" << out.log;
        return out;
    }

    const ShaderStage* limitsFragmentOf(const ShaderData& data){
        for (const ShaderStage& stage : data.stages){
            if (stage.type == ShaderStageType::FRAGMENT)
                return &stage;
        }
        return nullptr;
    }

    bool hasBakedTexture(const LimitsCompiled& compiled){
        ShaderData data = compiled.data;
        return data.getTextureIndexByName("u_bakedLighting").first >= 0;
    }

    // the GLES3 fragment stage within 16 textures, 16 samplers over both stages and 224 vectors
    void expectWithinGles3(const LimitsCompiled& compiled){
        const ShaderStage* fragment = limitsFragmentOf(compiled.data);
        ASSERT_NE(fragment, nullptr) << compiled.name;
        size_t vectors = 0;
        for (const ShaderUniformBlock& block : fragment->uniformblocks)
            vectors += (block.sizeBytes + 15) / 16;
        size_t samplers = 0;
        for (const ShaderStage& stage : compiled.data.stages)
            samplers += stage.samplers.size();
        EXPECT_LE(fragment->textures.size(), 16u) << compiled.name;
        EXPECT_LE(samplers, 16u) << compiled.name;
        EXPECT_LE(vectors, 224u) << compiled.name;
        EXPECT_LE(fragment->uniformblocks.size(), 8u) << compiled.name;
        std::printf("[baked-gles] %s: %zu textures, %zu samplers (both stages), %zu uniform vectors in %zu blocks, baked lighting %s\n",
                    compiled.name.c_str(), fragment->textures.size(), samplers, vectors, fragment->uniformblocks.size(),
                    hasBakedTexture(compiled) ? "on" : "left out");
    }

}

// R54: the heaviest Lit a baked receiver draws with (no extension maps) keeps its array texture on
// GLES3, at one texture and one sampler more than without it
TEST(ShaderVariantLimitsTest, BakedLitFitsGles3Units){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    const LimitsCase baked = heavyBakedLit(8, false);
    ASSERT_EQ(ShaderPool::getBakedLighting(baked.properties), ShaderPool::BakedLighting::MASKS_AND_BOUNCE);
    LimitsCase plain = baked;
    plain.properties &= ~ShaderPool::getBakedLightingMask();

    const LimitsCompiled withBake = limitsCompile(baked, ShaderBackend::GLES3);
    const LimitsCompiled without = limitsCompile(plain, ShaderBackend::GLES3);
    EXPECT_TRUE(hasBakedTexture(withBake)) << withBake.log;
    EXPECT_EQ(withBake.log.find(ShaderVariantCompiler::BAKED_LIGHTING_LEFT_OUT), std::string::npos) << withBake.log;
    expectWithinGles3(withBake);
    // what the bake adds: its one texture and one sampler (a fallback the variant then takes, PCSS's
    // raw view, only removes)
    const ShaderStage* a = limitsFragmentOf(withBake.data);
    const ShaderStage* b = limitsFragmentOf(without.data);
    ASSERT_TRUE(a && b);
    std::vector<std::string> added;
    for (const ShaderTexture& texture : a->textures){
        bool before = false;
        for (const ShaderTexture& other : b->textures)
            before = before || other.name == texture.name;
        if (!before)
            added.push_back(texture.name);
    }
    for (const ShaderSampler& sampler : a->samplers){
        bool before = false;
        for (const ShaderSampler& other : b->samplers)
            before = before || other.name == sampler.name;
        if (!before)
            added.push_back(sampler.name);
    }
    ASSERT_EQ(added.size(), 2u) << withBake.name;
    EXPECT_EQ(added[0], "u_bakedLighting");
    EXPECT_NE(added[1].find("bakedLighting"), std::string::npos) << added[1];
}

// R56: the per-light vectors keep the heaviest variant (16 lights) within GLES3's 224 vectors (the
// block form, else the records form, whichever its blocks fit); every form of the lights' block
// builds with the baked members, and Vulkan builds the same program
TEST(ShaderVariantLimitsTest, BakedLitFitsGles3UniformVectors){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    for (int capacity : {4, 16}){
        const LimitsCompiled compiled = limitsCompile(heavyBakedLit(capacity, false), ShaderBackend::GLES3);
        EXPECT_TRUE(hasBakedTexture(compiled)) << compiled.log;
        expectWithinGles3(compiled);
    }
    LimitsCompiled tiled = limitsCompile(heavyBakedLit(16, true), ShaderBackend::GLES3);
    EXPECT_NE(tiled.data.getTextureIndexByName("u_tiledLights").first, -1) << tiled.name;
    expectWithinGles3(tiled);
    const LimitsCompiled vulkan = limitsCompile(heavyBakedLit(16, false), ShaderBackend::Vulkan);
    EXPECT_TRUE(hasBakedTexture(vulkan)) << vulkan.log;
    // R38, R54: a mesh that is not a receiver reads the depth atlas instead (one texture, one sampler),
    // with the second per-light vector of the depth tiles and the patterns
    for (int capacity : {4, 16}){
        const LimitsCase depth = heavyBakedLit(capacity, false, {}, false);
        ASSERT_EQ(ShaderPool::getBakedLighting(depth.properties), ShaderPool::BakedLighting::DEPTH_TILES);
        ASSERT_NE(depth.properties & ShaderPool::getLightPatternsProperty(), 0u);
        LimitsCompiled compiled = limitsCompile(depth, ShaderBackend::GLES3);
        EXPECT_GE(compiled.data.getTextureIndexByName("u_bakedDepth").first, 0) << compiled.log;
        EXPECT_FALSE(hasBakedTexture(compiled));
        expectWithinGles3(compiled);
    }
    LimitsCompiled tiledDepth = limitsCompile(heavyBakedLit(16, true, {}, false), ShaderBackend::GLES3);
    EXPECT_GE(tiledDepth.data.getTextureIndexByName("u_bakedDepth").first, 0) << tiledDepth.log;
    expectWithinGles3(tiledDepth);
}

// R55: a variant past the bind limits gives up PCSS's raw view and the light profiles first, and its
// baked lighting only last; built without it, it is within the limits and says so
TEST(ShaderVariantLimitsTest, FallbackDropsBakedLightingLast){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    // three extension maps (the most a variant binds) and IES Profiles
    const LimitsCase heaviest = heavyBakedLit(8, false, {"PBR_CLEARCOAT", "PBR_CLEARCOAT_MAP", "PBR_SHEEN", "PBR_SHEEN_MAP",
                                                         "PBR_SPECULAR", "PBR_SPECULAR_MAP", MaterialPbr::IES_DEFINE});
    const LimitsCompiled compiled = limitsCompile(heaviest, ShaderBackend::GLES3);
    const size_t pcss = compiled.log.find(ShaderVariantCompiler::PCSS_LEFT_OUT);
    const size_t profiles = compiled.log.find(ShaderVariantCompiler::LIGHT_PROFILES_LEFT_OUT);
    const size_t baked = compiled.log.find(ShaderVariantCompiler::BAKED_LIGHTING_LEFT_OUT);
    ASSERT_NE(baked, std::string::npos) << compiled.log;
    EXPECT_NE(pcss, std::string::npos) << compiled.log;
    EXPECT_NE(profiles, std::string::npos) << compiled.log;
    EXPECT_LT(pcss, baked);
    EXPECT_LT(profiles, baked);
    EXPECT_FALSE(hasBakedTexture(compiled));
    expectWithinGles3(compiled);
    // what the renderer says of it (the variant_without_baked_lighting finding names the material)
    ShaderData data = compiled.data;
    EXPECT_NE(RenderSystem::describeLeftOutLighting(heaviest.properties, data).find("no baked lighting"), std::string::npos);
}

}  // namespace ShaderVariantLimitsTest_cpp
