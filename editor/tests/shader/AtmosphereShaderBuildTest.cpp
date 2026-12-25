// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// AC11 (docs/specs/S12-atmosphere.md): every atmosphere program and the fogged mesh variants
// (which carry the height fog) compile for every backend (GLSL 410, GLSL 300 es, HLSL 5, MSL 2.1 macOS and iOS,
// SPIR-V) with the engine's own shader compiler, and the HLSL build of the marches stays
// within the 10 s budget. An editor test: the editor's build has every back end (a standalone
// engine build only its own API's).

#include "shader/ShaderVariantCollector.h"

#include "Scene.h"
#include "object/Light.h"
#include "object/Outline.h"
#include "object/ParticleSystem.h"
#include "object/Primitive.h"
#include "object/TextMesh.h"
#include "object/environment/Fog.h"
#include "pool/ShaderPool.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"

#include "support/EditorTestSupport.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace AtmosphereShaderBuildTest_cpp {

using namespace jasperengine;

namespace {
    // the programs AtmosphereRenderer draws (each one variant: the tier is a uniform)
    const ShaderType ATMOSPHERE_TYPES[] = {
        ShaderType::ATMOSPHERE_DEPTH, ShaderType::VOLUMETRIC_FOG, ShaderType::ATMOSPHERE_DENOISE,
        ShaderType::VOLUMETRIC_CLOUDS, ShaderType::SKY_COMPOSITE, ShaderType::VOLUMETRIC_COMPOSITE
    };

    std::vector<ShaderKey> atmosphereKeys(){
        std::vector<ShaderKey> keys;
        for (ShaderType type : ATMOSPHERE_TYPES)
            keys.push_back(ShaderPool::getShaderKey(type, 0));
        // the fog's 'Pnt' variant: a shadowed point fog light (docs/specs/S101-vapor.md R14)
        keys.push_back(ShaderPool::getShaderKey(ShaderType::VOLUMETRIC_FOG, 1));
        // a lit PBR mesh (punctual, shadows, normals, fog, IBL) and an unlit one: the fog carries the height fog
        const uint64_t lit = ShaderPool::getMeshProperties(false, true, false, true, true, true, false, false, false, false, false,
                                                           true, false, false, false, false, false, false, true, false, false, false, false,
                                                           false, false, false, false, false, 8);
        const uint64_t unlit = ShaderPool::getMeshProperties(true, true, false, false, false, false, false, false, false, false, false,
                                                             true, false, false, false, false, false, false, false, false, false, false, false,
                                                             false, false, false, false, false, 8);
        keys.push_back(ShaderPool::getShaderKey(ShaderType::MESH, lit));
        keys.push_back(ShaderPool::getShaderKey(ShaderType::MESH, lit | ShaderPool::getShadowsHQProperty()));
        keys.push_back(ShaderPool::getShaderKey(ShaderType::MESH, unlit));
        return keys;
    }
}

TEST(AtmosphereShaderBuild, EveryProgramEveryBackend){
    if (!ShaderVariantCompiler::isAvailable())
        GTEST_SKIP() << "this build has no shader compiler";
    for (ShaderBackend backend : ShaderPool::getShaderBackends()){
        for (ShaderKey key : atmosphereKeys()){
            const std::string name = ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(key), ShaderPool::getPropertiesFromKey(key));
            ShaderData data;
            std::string error, log;
            const auto start = std::chrono::steady_clock::now();
            const bool ok = ShaderVariantCompiler::compile(key, backend, nullptr, data, &error, &log);
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            EXPECT_TRUE(ok) << name << " (" << ShaderPool::getShaderLangStr(backend) << "): " << error << "\n" << log;
            // the marches' HLSL build (R18: <= 10 s)
            const ShaderType type = ShaderPool::getShaderTypeFromKey(key);
            if (backend == ShaderBackend::D3D11 && (type == ShaderType::VOLUMETRIC_FOG || type == ShaderType::VOLUMETRIC_CLOUDS)){
                EXPECT_LE(seconds, 10.0) << name << " HLSL build took " << seconds << " s";
            }
        }
    }
}

// docs/specs/S101-vapor.md R19: on GLES3 (and WebGL2) the fog pass with the point lights' shadows fits
// the 16 fragment texture units and the 224 fragment uniform vectors every device has; without
// a shadowed point light (the plain variant) it declares neither the point block nor its atlas
TEST(AtmosphereShaderBuild, FogPointShadowsFitGles3Limits){
    if (!ShaderVariantCompiler::isAvailable())
        GTEST_SKIP() << "this build has no shader compiler";
    auto fragmentStage = [](const ShaderData& data) -> const ShaderStage*{
        for (const ShaderStage& stage : data.stages){
            if (stage.type == ShaderStageType::FRAGMENT)
                return &stage;
        }
        return nullptr;
    };
    auto hasPair = [](const ShaderStage& stage, const std::string& texture){
        for (const ShaderTextureSamplerPair& pair : stage.textureSamplerPairs){
            if (pair.textureName == texture)
                return true;
        }
        return false;
    };
    for (uint64_t properties : {uint64_t(0), uint64_t(1)}){
        ShaderData data;
        std::string error, log;
        ASSERT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::VOLUMETRIC_FOG, properties), ShaderBackend::GLES3,
                                                   nullptr, data, &error, &log)) << error << "\n" << log;
        const ShaderStage* fragment = fragmentStage(data);
        ASSERT_NE(fragment, nullptr);
        // GLES3: each texture-sampler pair is a texture unit
        const size_t units = fragment->textureSamplerPairs.size();
        unsigned int uniformBytes = 0;
        for (const ShaderUniformBlock& block : fragment->uniformblocks)
            uniformBytes += block.sizeBytes;
        const unsigned int vectors = uniformBytes / 16;
        std::printf("[atmosphere] volumetric fog %s on GLES3: %zu texture units, %u uniform vectors\n",
                    properties ? "Pnt" : "plain", units, vectors);
        EXPECT_LE(units, 16u);
        EXPECT_LE(vectors, 224u);
        EXPECT_EQ(hasPair(*fragment, "u_shadowPointAtlas"), properties != 0);
        EXPECT_TRUE(hasPair(*fragment, "u_shadowAtlas"));
        bool pointBlock = false;
        for (const ShaderUniformBlock& block : fragment->uniformblocks)
            pointBlock = pointBlock || block.name == "u_fs_point_shadow_data";
        EXPECT_EQ(pointBlock, properties != 0);
    }
}

namespace {
    // a transparent pane of the built-in Lit after a volumetric fog: heavy, with all a scene and a
    // material add textures for
    SubmeshShaderVariant paneVariant(bool heavy){
        SubmeshShaderInputs inputs;
        inputs.texCoord1 = inputs.normal = inputs.tangent = true;
        inputs.baseColorTexture = inputs.normalTexture = true;
        inputs.lighting = MaterialLighting::PIXEL;
        inputs.transparentQueue = true;
        MeshShaderEnvironment environment;
        environment.lights = environment.shadows = environment.fog = environment.fogSlices = true;
        if (heavy){
            inputs.metallicRoughnessTexture = inputs.occlusionTexture = inputs.emissiveTexture = true;
            environment.shadowsHQ = environment.ibl = environment.ssao = environment.postColor = environment.reflectionProbes = true;
            environment.capsuleShadows = environment.contactShadows = environment.lights2D = environment.shadows2D = true;
        }
        return RenderSystem::getSubmeshShaderVariant(environment, inputs);
    }
}

// What draws after the volumetric fog reads its slices (S12, FOG_SLICES) within the 16 samplers and 16
// fragment textures of every backend; a variant with no unit left is built without them and says so
TEST(AtmosphereShaderBuild, TheFogSlicesFitEveryBackend){
    if (!ShaderVariantCompiler::isAvailable())
        GTEST_SKIP() << "this build has no shader compiler";
    const std::string lit = ShaderReference::withFeatures(ShaderReference::BUILTIN_LIT, {"FOG_SLICES"});
    const SubmeshShaderVariant pane = paneVariant(false), heavy = paneVariant(true);
    ASSERT_NE(std::find(pane.litDefines.begin(), pane.litDefines.end(), "FOG_SLICES"), pane.litDefines.end());
    ParticlesShaderFlags smoke;
    smoke.fog = smoke.fogSlices = true;
    const uint64_t text = ShaderPool::getUIProperties(false, true, false, false, true) | ShaderPool::getUIWorldFogProperty() |
                          ShaderPool::getFogSlicesProperty(ShaderType::UI);
    struct Reader { ShaderType type; uint64_t properties; std::string reference; bool fits; };
    const Reader readers[] = {
        {ShaderType::MESH, pane.properties, lit, true},
        {ShaderType::MESH, heavy.properties, ShaderReference::withFeatures(ShaderReference::BUILTIN_LIT, heavy.litDefines), false},
        {ShaderType::MESH, ShaderPool::getMeshProperties(true, true, false, false, false, true, false, false, false, false, false, true, false, false,
                                                         false, false, false, false, false, false, false, false, false, false, false, false, false,
                                                         false, 8), RenderSystem::getOutlineReference(OutlineWidthUnits::PIXELS, true), true},
        {ShaderType::PARTICLES, ShaderPool::getParticlesProperties(smoke), "", true},
        {ShaderType::UI, text, "", true},
    };
    for (ShaderBackend backend : ShaderPool::getShaderBackends()){
        for (const Reader& reader : readers){
            const uint16_t id = ShaderPool::registerCustomShader(reader.reference);
            const std::string name = ShaderPool::getShaderStr(reader.type, reader.properties, id) + " (" + ShaderPool::getShaderLangStr(backend) + ")";
            const CustomShaderSources sources = reader.reference.empty() ? CustomShaderSources() :
                                                ShaderVariantCompiler::resolveCustomShaderSources(reader.reference, nullptr, reader.type);
            ShaderData data;
            std::string error, log;
            ASSERT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(reader.type, reader.properties, id), backend,
                                                       reader.reference.empty() ? nullptr : &sources, data, &error, &log)) << name << ": " << error << "\n" << log;
            EXPECT_EQ(ShaderVariantCompiler::checkResourceBudget(data), "") << name;
            EXPECT_EQ(data.getTextureIndexByName("u_fogSlices").first >= 0, reader.fits) << name;
            EXPECT_EQ(log.find(ShaderVariantCompiler::FOG_SLICES_LEFT_OUT) != std::string::npos, !reader.fits) << name;
        }
    }
}

// An export of a scene whose height fog is volumetric ships what draws after it with the slices and
// without (a lower quality, the volumetric fog switched off by a script); a scene without that fog ships
// no variant for it, nor does a shader that does not apply the scene's fog
TEST(AtmosphereShaderBuild, AnExportShipsTheFogSlicesOnlyForAVolumetricFog){
    editor::test::ensureEngine();
    ShaderManifests::setForkReader([](const std::string& path, std::string& content){
        const std::string fragment = "#version 450\nout vec4 frag_color;\n";
        if (path == "shaders/Plain.vert" || path == "shaders/Fogged.vert") { content = "#version 450\nvoid main(){}\n"; return true; }
        if (path == "shaders/Plain.frag") { content = fragment + "void main(){}\n"; return true; }
        if (path == "shaders/Fogged.frag") { content = fragment + "#include \"own.glsl\"\nvoid main(){}\n"; return true; }
        if (path == "shaders/own.glsl") { content = "#include \"includes/fog.glsl\"\n"; return true; }
        return false;
    });
    struct Shipped { size_t slices = 0, meshes = 0, outlines = 0, particles = 0, texts = 0, plainShader = 0, foggedShader = 0; std::set<ShaderKey> keys; };
    auto collect = [](FogType type, bool volumetric){
        Scene scene;
        Light sun(&scene);
        sun.setType(LightType::DIRECTIONAL);
        sun.setShadows(true);
        Fog fog(&scene);
        fog.setType(type);
        fog.setVolumetric(volumetric);
        std::vector<std::unique_ptr<Primitive>> panes;
        for (const char* shader : {"", "shaders/Plain", "shaders/Fogged"}){
            panes.push_back(std::make_unique<Primitive>(&scene));
            panes.back()->createBox(1.0f, 1.0f, 1.0f);
            panes.back()->setColor(1.0f, 1.0f, 1.0f, 0.5f);
            panes.back()->setTransparent(true);
            panes.back()->setCustomShader(shader);
        }
        Primitive crate(&scene);
        crate.createBox(1.0f, 1.0f, 1.0f);
        Outline outline(&scene, crate.getEntity());
        ParticleSystem smoke(&scene);
        EXPECT_TRUE(smoke.setInlineEffect(R"({"version": 1, "modules": [{"type": "renderer", "renderMode": "billboard"}]})"));
        TextMesh text(&scene);
        text.setText("text");
        editor::ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        Shipped shipped;
        editor::ShaderVariantCollector::collectScene(&scene, content, {}, shipped.keys);
        for (const ShaderKey& key : shipped.keys){
            const ShaderKey without = ShaderPool::getKeyWithoutFogSlices(key);
            if (without == key)
                continue;
            shipped.slices++;
            const std::string name = ShaderPool::getCustomShaderName(key.customId);
            shipped.meshes += ShaderReference::isBuiltin(name);
            shipped.outlines += name.find("outline") != std::string::npos;
            shipped.particles += key.type == (uint16_t)ShaderType::PARTICLES;
            shipped.texts += key.type == (uint16_t)ShaderType::UI;
            shipped.plainShader += ShaderReference::getBase(name) == "shaders/Plain";
            shipped.foggedShader += ShaderReference::getBase(name) == "shaders/Fogged";
            EXPECT_EQ(shipped.keys.count(without), 1u) << name << ": the variant without the slices ships too";
        }
        std::printf("[atmosphere] fog type %d, volumetric %d: %zu variants, %zu of them read the fog slices\n", (int)type, (int)volumetric,
                    shipped.keys.size(), shipped.slices);
        return shipped;
    };
    const Shipped volumetric = collect(FogType::HEIGHT, true);
    EXPECT_GT(volumetric.meshes, 0u);
    EXPECT_GT(volumetric.outlines, 0u);
    EXPECT_GT(volumetric.particles, 0u);
    EXPECT_GT(volumetric.texts, 0u);
    EXPECT_GT(volumetric.foggedShader, 0u) << "reaches the fog through an include of its own";
    EXPECT_EQ(volumetric.plainShader, 0u) << "it would be the same program twice";
    EXPECT_EQ(collect(FogType::HEIGHT, false).slices, 0u);
    EXPECT_EQ(collect(FogType::EXPONENTIAL, true).slices, 0u);
    ShaderManifests::setForkReader(nullptr);
}

}  // namespace AtmosphereShaderBuildTest_cpp
