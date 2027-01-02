// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The built-in Lit's directional-only variant (MESH bit 44 'Dlo', draw-perf spec 6.5): named, given
// up first when a build lacks it (the general variant draws the same scene), and compiled without
// the spot mask atlas, the point shadow block and the point shadow atlas (two textures and a block
// fewer to bind). A lit variant without the bit is untouched (ShaderZeroCost holds its hashes).
// And the variant for a scene of one light ('Lim') over the lights' blocks of a fork.

#include "pool/ShaderPool.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace DirectionalOnlyShaderTest_cpp {

using namespace jasperengine;

namespace {

    // MESH 'Dlo', by its number
    constexpr uint64_t DIRECTIONAL_ONLY_SHADER_DIRECTIONAL_ONLY_BIT = 1ull << 44;

    // a lit, shadowed built-in Lit variant
    uint64_t litShadowed(){
        SubmeshShaderInputs inputs;
        inputs.texCoord1 = true;
        inputs.normal = true;
        inputs.tangent = true;
        inputs.baseColorTexture = true;
        MeshShaderEnvironment environment;
        environment.lights = true;
        environment.shadows = true;
        return RenderSystem::getSubmeshShaderVariant(environment, inputs).properties;
    }

    std::string directionalOnlyShaderFragmentOf(uint64_t properties, ShaderBackend backend){
        std::string vertex, fragment, error;
        EXPECT_TRUE(ShaderVariantCompiler::preprocess(ShaderPool::getShaderKey(ShaderType::MESH, properties, 0), backend, nullptr,
                                                      vertex, fragment, &error)) << error;
        return fragment;
    }

}

TEST(DirectionalOnlyShader, IsMeshBit44){
    EXPECT_EQ(ShaderPool::getShaderPropertyName(ShaderType::MESH, 44), "Dlo");
    EXPECT_EQ(ShaderPool::getShaderPropertyName(ShaderType::MESH, 44, false), "Directional Lights Only");
    EXPECT_EQ(ShaderPool::normalizeKey(ShaderPool::getShaderKey(ShaderType::MESH, DIRECTIONAL_ONLY_SHADER_DIRECTIONAL_ONLY_BIT | 8u)).properties,
              DIRECTIONAL_ONLY_SHADER_DIRECTIONAL_ONLY_BIT | 8u) << "the bit is a property a key keeps";
}

TEST(DirectionalOnlyShader, FallbackGivesItUpFirst){
    const uint64_t properties = litShadowed() | DIRECTIONAL_ONLY_SHADER_DIRECTIONAL_ONLY_BIT;
    const std::vector<uint64_t> candidates = ShaderPool::getFallbackProperties(ShaderType::MESH, properties);
    ASSERT_FALSE(candidates.empty());
    EXPECT_EQ(candidates.front(), properties & ~DIRECTIONAL_ONLY_SHADER_DIRECTIONAL_ONLY_BIT);
}

TEST(DirectionalOnlyShader, LeavesOutPointAndSpotResources){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no embedded shader library";
    const uint64_t general = litShadowed();
    for (ShaderBackend backend : {ShaderBackend::GLCore, ShaderBackend::GLES3}){
        const std::string withAll = directionalOnlyShaderFragmentOf(general, backend);
        const std::string directional = directionalOnlyShaderFragmentOf(general | DIRECTIONAL_ONLY_SHADER_DIRECTIONAL_ONLY_BIT, backend);
        for (const char* name : {"u_spotMaskAtlas", "u_shadowPointAtlas", "pointShadowData"}){
            EXPECT_NE(withAll.find(name), std::string::npos) << name << " in the general variant";
            EXPECT_EQ(directional.find(name), std::string::npos) << name << " in the 'Dlo' variant";
        }
    }
}

// The renderer fills the lights' blocks at the variant's capacity. A fork whose own lights.glsl is older than
// LIGHT_BLOCK_CAPACITY, or that declares the blocks itself, sizes them by LIGHT_CAPACITY: its variant for a
// scene of one light is the one for several. Any other fork's loops turn once, as the built-in Lit's
TEST(DirectionalOnlyShader, AForksOwnLightBlocksKeepTheirSizeForOneLight){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no embedded shader library";
    const auto& library = ShaderVariantCompiler::getLibrarySources();
    std::ifstream in(JASPER_TEST_SOURCE_DIR "/fixtures/shader/old_lights_fork/includes/lights.glsl");
    ASSERT_TRUE(in) << "the fixture is missing";
    const std::string oldLights((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::string ownBlock = "#version 450\n"
                                 "uniform u_fs_objectLights {\n    vec4 counts;\n    vec4 position_type[LIGHT_CAPACITY];\n} objectLights;\n"
                                 "out vec4 g_finalColor;\n"
                                 "void main(){\n    g_finalColor = objectLights.position_type[0];\n}\n";
    struct Case {
        const char* name;
        std::map<std::string, std::string> files;   // over today's mesh.vert and mesh.frag
        bool keepsSize;
    };
    const Case cases[] = {
        {"entry points alone", {}, false},
        {"today's includes", {{"includes/lights.glsl", library.at("includes/lights.glsl")},
                              {"includes/tiled_lights.glsl", library.at("includes/tiled_lights.glsl")}}, false},
        {"an older lights.glsl", {{"includes/lights.glsl", oldLights}}, true},
        {"a block of its own", {{"fork.frag", ownBlock}}, true},
    };
    const uint64_t pixelLights = shaderPropertyBit(3) | shaderPropertyBit(6);
    const uint64_t vertexLights = shaderPropertyBit(28) | shaderPropertyBit(6);
    const uint64_t one = ShaderPool::getSingleLightProperty();
    for (const Case& fork : cases){
        const std::string path = "forks/fork";
        const CustomShaderSources sources = ShaderVariantCompiler::resolveCustomShaderSources(path, [&](const std::string& file, std::string& content){
            if (file.rfind("forks/", 0) != 0)
                return false;
            const std::string name = file.substr(6);
            auto own = fork.files.find(name);
            if (own != fork.files.end())
                content = own->second;
            else if (name == "fork.vert" || name == "fork.frag")
                content = library.at("mesh" + name.substr(4));
            else
                return false;
            return true;
        });
        ASSERT_TRUE(sources.valid) << fork.name << ": " << sources.error;
        const uint16_t id = ShaderPool::registerCustomShader(path);
        // both stages, as the compiler sees them
        const auto text = [&](uint64_t properties, bool builtin){
            std::string vertex, fragment, error;
            EXPECT_TRUE(ShaderVariantCompiler::preprocess(ShaderPool::getShaderKey(ShaderType::MESH, properties, builtin ? 0 : id), ShaderBackend::GLES3,
                                                          builtin ? nullptr : &sources, vertex, fragment, &error)) << fork.name << ": " << error;
            return ShaderVariantCompiler::normalizePreprocessed(vertex) + ShaderVariantCompiler::normalizePreprocessed(fragment);
        };
        for (uint64_t lit : {pixelLights, vertexLights}){
            if (fork.keepsSize){
                EXPECT_TRUE(text(lit | one, false) == text(lit, false)) << fork.name << ": another block or loop for one light, variant " << lit;
            }else{
                EXPECT_TRUE(text(lit | one, false) == text(lit | one, true)) << fork.name << ": not the built-in Lit's variant for one light, " << lit;
            }
        }
        EXPECT_FALSE(text(pixelLights | one, true) == text(pixelLights, true));
    }
}

}  // namespace DirectionalOnlyShaderTest_cpp
