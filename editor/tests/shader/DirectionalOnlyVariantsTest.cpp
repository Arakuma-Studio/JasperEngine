// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The directional-only Lit variant (MESH bit 44 'Dlo', draw-perf spec 6.5):
// - it compiles for every backend an export targets within the resource budget, without the spot
//   mask atlas, the point shadow atlas and their block;
// - an export of a scene whose lights are all directional ships each 'Dlo' variant with its
//   general twin (a script may add a point light: the scene then draws the general one), and a
//   scene with a point or spot light, or a fork without LIT_DIRECTIONAL_VARIANT, ships none;
// - a fork with that line (every fork made of today's mesh.frag) gets what the built-in Lit gets.

#include "shader/ShaderVariantCollector.h"

#include "Scene.h"
#include "component/MeshComponent.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "pool/ShaderPool.h"
#include "render/LightingTiers.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace DirectionalOnlyVariantsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    // MESH 'Dlo', by its number
    constexpr uint64_t DIRECTIONAL_ONLY_BIT = 1ull << 44;

}

TEST(DirectionalOnlyVariants, CompileForEveryBackendWithoutPointAndSpotResources){
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    // Uv1, Puc, Shw, Nor, Fog, Ibl, SSAO; then vertex lights, terrain PBR, and both with the High
    // filters and the post-processing colour ('Shq', 'Pcl': PCSS's raw-depth view, the LUT)
    const uint64_t lit = shaderPropertyBit(1) | shaderPropertyBit(3) | shaderPropertyBit(4) | shaderPropertyBit(6) |
                         shaderPropertyBit(12) | shaderPropertyBit(19) | shaderPropertyBit(21);
    const uint64_t highFilters = ShaderPool::getShadowsHQProperty() | shaderPropertyBit(31);
    const std::vector<uint64_t> bases = {
        lit,
        lit | shaderPropertyBit(28),
        lit | shaderPropertyBit(17) | shaderPropertyBit(27),
        lit | highFilters,
        lit | shaderPropertyBit(17) | shaderPropertyBit(27) | highFilters,
    };
    for (ShaderBackend backend : ShaderPool::getShaderBackends()){
        for (uint64_t base : bases){
            const uint64_t directional = base | DIRECTIONAL_ONLY_BIT;
            const std::string name = ShaderPool::getShaderStr(ShaderType::MESH, directional, 0) + " (" + ShaderPool::getShaderLangStr(backend) + ")";
            ShaderData data;
            std::string error, log;
            ASSERT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::MESH, directional), backend, nullptr, data, &error, &log))
                << name << ": " << error << "\n" << log;
            EXPECT_EQ(ShaderVariantCompiler::checkResourceBudget(data), "") << name;
            EXPECT_EQ(data.getTextureIndex(TextureShaderType::SPOTMASKATLAS).first, -1) << name << " binds the spot mask atlas";
            EXPECT_EQ(data.getTextureIndex(TextureShaderType::SHADOWPOINTATLAS).first, -1) << name << " binds the point shadow atlas";
            EXPECT_EQ(data.getUniformBlockIndexByName("u_fs_point_shadow_data"), -1) << name << " has the point shadow block";
            EXPECT_NE(data.getTextureIndex(TextureShaderType::SHADOWATLAS).first, -1) << name << " lost the sun's shadow atlas";
            if (base & highFilters){
                EXPECT_NE(data.getTextureIndex(TextureShaderType::SHADOWATLASRAW).first, -1) << name << " has no PCSS";
            }
        }
    }
}

namespace {

    class DirectionalOnlyVariantKeys : public ::testing::Test {
    protected:
        static void SetUpTestSuite(){
            editor::test::ensureEngine();
        }
    };

    // the scene's export MESH keys with the bit, and whether each has its twin
    struct DirectionalOnlyVariantsKeys {
        size_t directional = 0;
        size_t withoutTwin = 0;
        size_t lit = 0;
        std::string names;
    };

    DirectionalOnlyVariantsKeys directionalOnlyVariantsCollect(Scene& scene){
        ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, content, {}, keys);
        DirectionalOnlyVariantsKeys out;
        for (ShaderKey key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH)
                continue;
            const uint64_t properties = ShaderPool::getPropertiesFromKey(key);
            out.names += " " + ShaderPool::getShaderStr(ShaderType::MESH, properties, 0);
            if (properties & shaderPropertyBit(3))
                out.lit++;
            if (!(properties & DIRECTIONAL_ONLY_BIT))
                continue;
            out.directional++;
            ShaderKey twin = key;
            twin.properties &= ~DIRECTIONAL_ONLY_BIT;
            if (!keys.count(twin))
                out.withoutTwin++;
        }
        return out;
    }

}

TEST_F(DirectionalOnlyVariantKeys, SunOnlySceneShipsBothVariants){
    Scene scene;
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setShadows(true);
    Primitive box(&scene);
    box.createBox(1.0f, 1.0f, 1.0f);

    const DirectionalOnlyVariantsKeys keys = directionalOnlyVariantsCollect(scene);
    EXPECT_GT(keys.directional, 0u) << "no 'Dlo' variant for a sun-only scene:" << keys.names;
    EXPECT_EQ(keys.withoutTwin, 0u) << "a 'Dlo' variant without its general twin:" << keys.names;
}

TEST_F(DirectionalOnlyVariantKeys, PointOrSpotLightShipsNone){
    for (LightType type : {LightType::POINT, LightType::SPOT}){
        Scene scene;
        Light sun(&scene);
        sun.setType(LightType::DIRECTIONAL);
        Light local(&scene);
        local.setType(type);
        Primitive box(&scene);
        box.createBox(1.0f, 1.0f, 1.0f);
        const DirectionalOnlyVariantsKeys keys = directionalOnlyVariantsCollect(scene);
        EXPECT_GT(keys.lit, 0u);
        EXPECT_EQ(keys.directional, 0u) << "a scene with a point or spot light ships 'Dlo':" << keys.names;
    }
}

// a scene of one light without shadows ships the lit variants of one light ('Lim'), each with the ones a
// light added at run time needs; one of two lights, or whose light casts shadows, keeps the keys it had. A
// prefab that brings a second light ships the variants of a scene that has it
TEST_F(DirectionalOnlyVariantKeys, OneLightShipsItsVariantsWithTheirTwins){
    const uint64_t one = ShaderPool::getSingleLightProperty();
    const auto collect = [](Scene& scene, const std::vector<Scene*>& prefabs){
        const auto contentOf = [](Scene& of){
            ShaderVariantContent content;
            content.registry = &of;
            content.entities = of.getEntityList();
            return content;
        };
        std::vector<ShaderVariantContent> spawned;
        for (Scene* prefab : prefabs)
            spawned.push_back(contentOf(*prefab));
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, contentOf(scene), spawned, keys);
        return keys;
    };
    const auto singles = [](const std::set<ShaderKey>& keys){
        return std::count_if(keys.begin(), keys.end(), [](const ShaderKey& key){
            return ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH && ShaderPool::isSingleLight(key.properties); });
    };
    for (LightType type : {LightType::DIRECTIONAL, LightType::POINT}){
        Scene scene;
        Light light(&scene);
        light.setType(type);
        light.setShadows(false);
        Primitive box(&scene);
        box.createBox(1.0f, 1.0f, 1.0f);
        const std::set<ShaderKey> keys = collect(scene, {});
        EXPECT_GT(singles(keys), 0) << "no variant of one light, light type " << (int)type;
        for (ShaderKey key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH || !ShaderPool::isSingleLight(key.properties))
                continue;
            ShaderKey twin = key;
            twin.properties &= ~one;
            EXPECT_TRUE(keys.count(twin)) << ShaderPool::getShaderStr(ShaderType::MESH, twin.properties, 0) << " (a second light of its kind)";
            twin.properties &= ~DIRECTIONAL_ONLY_BIT;
            EXPECT_TRUE(keys.count(twin)) << ShaderPool::getShaderStr(ShaderType::MESH, twin.properties, 0) << " (a point light)";
        }

        Scene lamp;
        Light bulb(&lamp);
        bulb.setType(LightType::POINT);
        bulb.setShadows(false);
        const std::set<ShaderKey> withPrefab = collect(scene, {&lamp});
        Light second(&scene);
        second.setType(LightType::POINT);
        second.setShadows(false);
        const std::set<ShaderKey> two = collect(scene, {});
        EXPECT_EQ(singles(two), 0) << "a scene of two lights gets other keys than before";
        for (const ShaderKey& key : two)
            EXPECT_TRUE(withPrefab.count(key)) << ShaderPool::getShaderStr(ShaderPool::getShaderTypeFromKey(key), key.properties, 0)
                                               << " is not shipped for the prefab's light";
    }
    Scene shadowed;
    Light sun(&shadowed);
    sun.setType(LightType::DIRECTIONAL);
    sun.setShadows(true);
    Primitive box(&shadowed);
    box.createBox(1.0f, 1.0f, 1.0f);
    EXPECT_EQ(singles(collect(shadowed, {})), 0) << "a shadowed scene's objects get more keys";
}

namespace {

    // shaders/newLit: a fork of today's Lit as fork_shader copies it; shaders/oldLit: the same made
    // before the line that takes 'Dlo'
    bool readLitFork(const std::string& path, std::string& content){
        const bool old = path.rfind("shaders/oldLit.", 0) == 0;
        if (!old && path.rfind("shaders/newLit.", 0) != 0)
            return false;
        const auto& sources = ShaderVariantCompiler::getLibrarySources();
        const auto source = sources.find("mesh" + path.substr(path.rfind('.')));
        if (source == sources.end())
            return false;
        content = source->second;
        const std::string line = "\n#define LIT_DIRECTIONAL_VARIANT\n";
        if (const size_t at = content.find(line); old && at != std::string::npos)
            content.erase(at, line.size() - 1);
        return true;
    }

    class DirectionalOnlyForks : public DirectionalOnlyVariantKeys {
    protected:
        void SetUp() override{
            ShaderManifests::setForkReader(readLitFork);
        }
        void TearDown() override{
            ShaderManifests::setForkReader(nullptr);
        }

        // the MESH keys (properties only) a sphere drawn with `shader` under a sun ships, with a point
        // light too
        static std::set<uint64_t> shipped(const std::string& shader, bool pointLight){
            Scene scene;
            Light sun(&scene);
            sun.setType(LightType::DIRECTIONAL);
            sun.setShadows(true);
            std::unique_ptr<Light> bulb;
            if (pointLight){
                bulb = std::make_unique<Light>(&scene);
                bulb->setType(LightType::POINT);
            }
            // (more vertices than dynamic batching takes: a box of the built-in Lit has no instanced variant, a fork's has)
            Primitive sphere(&scene);
            sphere.createSphere(1.0f, 24, 12);
            sphere.setCustomShader(shader);
            ShaderVariantContent content;
            content.registry = &scene;
            content.entities = scene.getEntityList();
            std::set<ShaderKey> keys;
            ShaderVariantCollector::collectScene(&scene, content, {}, keys);
            std::set<uint64_t> properties;
            for (const ShaderKey& key : keys){
                if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH)
                    properties.insert(key.properties);
            }
            return properties;
        }

        static std::string fragmentOf(const std::string& shader, uint64_t properties, ShaderBackend backend){
            CustomShaderSources sources;
            uint16_t customId = 0;
            if (!shader.empty()){
                customId = ShaderPool::registerCustomShader(shader);
                sources = ShaderVariantCompiler::resolveCustomShaderSources(shader, readLitFork, ShaderType::MESH);
            }
            ShaderData data;
            std::string error, log;
            EXPECT_TRUE(ShaderVariantCompiler::compile(ShaderPool::getShaderKey(ShaderType::MESH, properties, customId), backend,
                                                       shader.empty() ? nullptr : &sources, data, &error, &log)) << error << "\n" << log;
            for (const ShaderStage& stage : data.stages){
                if (stage.type == ShaderStageType::FRAGMENT)
                    return stage.source;
            }
            return {};
        }
    };

}

TEST_F(DirectionalOnlyForks, AForkOfTodaysLitShipsWhatTheBuiltinLitShips){
    const std::set<uint64_t> builtin = shipped("", false);
    ASSERT_GT(std::count_if(builtin.begin(), builtin.end(), [](uint64_t p){ return (p & DIRECTIONAL_ONLY_BIT) != 0; }), 0);
    EXPECT_EQ(shipped("shaders/newLit", false), builtin) << "a fork of today's Lit in a scene with one sun";
    EXPECT_EQ(shipped("shaders/newLit", true), shipped("", true)) << "and with a point light";
    ASSERT_TRUE(ShaderVariantCompiler::isAvailable()) << "this build has no shader compiler";
    for (uint64_t properties : builtin){
        if (properties & DIRECTIONAL_ONLY_BIT){
            const std::string fragment = fragmentOf("shaders/newLit", properties, ShaderBackend::GLES3);
            EXPECT_FALSE(fragment.empty());
            EXPECT_EQ(fragment, fragmentOf("", properties, ShaderBackend::GLES3)) << "the fork's program is not the built-in Lit's";
            break;
        }
    }
}

TEST_F(DirectionalOnlyForks, AForkWithoutTheLineKeepsItsKeys){
    // what it shipped before the line existed: the general variants, whatever the lights
    std::set<uint64_t> general;
    for (uint64_t properties : shipped("", false)){
        if (!(properties & DIRECTIONAL_ONLY_BIT))
            general.insert(properties);
    }
    std::set<uint64_t> old = shipped("shaders/oldLit", false);
    EXPECT_FALSE(old.empty());
    EXPECT_EQ(std::count_if(old.begin(), old.end(), [](uint64_t p){ return (p & DIRECTIONAL_ONLY_BIT) != 0; }), 0);
    // (the built-in Lit's tiled twins are for a point light a script adds: the fork's own come with it)
    for (uint64_t properties : old)
        EXPECT_EQ(general.count(properties), 1u) << ShaderPool::getShaderStr(ShaderType::MESH, properties, 0);
}

TEST_F(DirectionalOnlyVariantKeys, TwinsCoverLightModeTiled){
    // a point light arriving under Automatic or Tiled draws the general variant's tiled form
    // ('Til'): each 'Dlo' variant ships it too; Per Object only the plain twin
    const uint64_t tiledBit = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS);
    for (LightMode mode : {LightMode::AUTOMATIC, LightMode::TILED, LightMode::PER_OBJECT}){
        LightingTiers::setLightMode(mode);
        Scene scene;
        Light sun(&scene);
        sun.setType(LightType::DIRECTIONAL);
        Primitive box(&scene);
        box.createBox(1.0f, 1.0f, 1.0f);
        ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, content, {}, keys);
        size_t directional = 0, withoutTiledTwin = 0;
        for (ShaderKey key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH || !(key.properties & DIRECTIONAL_ONLY_BIT))
                continue;
            directional++;
            ShaderKey twin = key;
            twin.properties = (twin.properties & ~DIRECTIONAL_ONLY_BIT) | tiledBit;
            // (a light that arrives is the second: the tiled twin is the one for several)
            if (ShaderPool::isSingleLight(key.properties))
                twin.properties &= ~ShaderPool::getSingleLightProperty();
            if (!keys.count(twin))
                withoutTiledTwin++;
        }
        EXPECT_GT(directional, 0u) << LightingTiers::getModeName(mode);
        if (mode == LightMode::PER_OBJECT)
            EXPECT_EQ(withoutTiledTwin, directional) << "Per Object ships no tiled twin";
        else
            EXPECT_EQ(withoutTiledTwin, 0u) << LightingTiers::getModeName(mode) << ": a 'Dlo' variant without its tiled twin";
    }
    LightingTiers::setLightMode(LightMode::AUTOMATIC);
}

namespace {

    // S99 R42: the builtin:lit references of a scene's export MESH keys that name a define
    size_t areaLightsVariantsWith(Scene& scene, const char* define){
        ShaderVariantContent content;
        content.registry = &scene;
        content.entities = scene.getEntityList();
        std::set<ShaderKey> keys;
        ShaderVariantCollector::collectScene(&scene, content, {}, keys);
        size_t count = 0;
        for (ShaderKey key : keys){
            if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH || ShaderPool::getCustomIdFromKey(key) == 0)
                continue;
            if (ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key)).find(define) != std::string::npos)
                count++;
        }
        return count;
    }

}

// S99 R41, R42: a scene with an Area Light ships the Lit's USE_AREA_LIGHTS variants, one with an IES
// Profile its USE_IES ones, and a scene of point and spot lights neither
TEST_F(DirectionalOnlyVariantKeys, AreaLightsAndIesProfilesShipTheirVariants){
    {
        Scene scene;
        Light area(&scene);
        area.setType(LightType::AREA);
        Primitive box(&scene);
        box.createBox(1.0f, 1.0f, 1.0f);
        EXPECT_GT(areaLightsVariantsWith(scene, "USE_AREA_LIGHTS"), 0u);
        EXPECT_EQ(areaLightsVariantsWith(scene, "USE_IES"), 0u);
    }
    {
        Scene scene;
        Light spot(&scene);
        spot.setType(LightType::SPOT);
        spot.setIesProfile("lights/beam.ies");
        Primitive box(&scene);
        box.createBox(1.0f, 1.0f, 1.0f);
        EXPECT_GT(areaLightsVariantsWith(scene, "USE_IES"), 0u);
        EXPECT_EQ(areaLightsVariantsWith(scene, "USE_AREA_LIGHTS"), 0u);
    }
    {
        Scene scene;
        Light point(&scene);
        point.setType(LightType::POINT);
        Light spot(&scene);
        spot.setType(LightType::SPOT);
        Primitive box(&scene);
        box.createBox(1.0f, 1.0f, 1.0f);
        EXPECT_EQ(areaLightsVariantsWith(scene, "USE_AREA_LIGHTS"), 0u);
        EXPECT_EQ(areaLightsVariantsWith(scene, "USE_IES"), 0u);
    }
}

}  // namespace DirectionalOnlyVariantsTest_cpp
