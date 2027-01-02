// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T3 R16 (AC21): which slices an export cooks for the project's terrains, at which size, and the rule it
// leaves a layer's source file out by

#include "terrain/TerrainProjectFixture.h"

#include "players/ModuleUsage.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "support/SystemTestAccess.h"
#include "texture/TerrainDetailBuilder.h"
#include "texture/TerrainSliceCook.h"
#include "texture/TextureExport.h"
#include "util/FileUtils.h"
#include "util/PngWriter.h"

#include <algorithm>
#include <map>
#include <set>

namespace TerrainSliceCookTest_cpp {

using namespace terrainprojecttest;

namespace {

    class AssetsSystem : public jasperengine::test::TestSystem {
    public:
        std::string assets;
        std::string getAssetPath() override { return assets; }
    };

}

class TerrainSliceCookTest : public TerrainProjectFixture {
protected:
    AssetsSystem system;
    System* previousSystem = nullptr;
    std::map<std::string, TextureCookInputs> inputs;
    TerrainSliceCook cook;

    void SetUp() override {
        TerrainProjectFixture::SetUp();
        ASSERT_NE(scene, nullptr);
        system.assets = project->getAssetsPath().string();
        previousSystem = SystemTestAccess::swap(&system);
        project->settings().setCompressTerrainLayers(true);
    }

    void TearDown() override {
        SystemTestAccess::swap(previousSystem);
        TerrainProjectFixture::TearDown();
    }

    std::string map(const std::string& name, int size) {
        const std::string path = "layers/" + name + ".png";
        fs::create_directories(project->getAssetsPath() / "layers");
        const std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4, 200);
        EXPECT_TRUE(writePng(project->getAssetsPath() / path, size, size, 4, rgba.data(), size * 4, io::Durability::Cache));
        return path;
    }

    void setLayers(Entity entity, const std::vector<std::string>& colors) {
        TerrainComponent& component = scene->scene->getComponent<TerrainComponent>(entity);
        component.surfaceLayers.assign(colors.size(), {});
        for (size_t i = 0; i < colors.size(); i++) component.surfaceLayers[i].colorTexture.setPath(colors[i]);
    }

    // what an export has read of each source: a terrain's layer and nothing else
    void addSource(const std::string& path, const std::string& where = "TerrainComponent.surfaceLayers[0].colorTexture of Main.scene") {
        TextureCookInputs in;
        in.assetPath = path;
        in.inference.uses.push_back({TextureSlot::SourceFile, where, -1});
        inputs[path] = std::move(in);
    }

    void gather(const std::vector<Entity>& entities, const std::set<std::string>& scriptSources = {}, bool ships = true,
                const Project* settings = nullptr) {
        TerrainLayerArrays arrays;
        arrays.collect({"scene Main Scene", scene->scene, entities}, ships);
        std::string error;
        ASSERT_TRUE(gatherTerrainSliceInputs(*project, arrays, scriptSources, inputs, cook, error, settings)) << error;
    }

    static std::string slice(const std::string& path) { return terraincore::cookedSliceIndexKey(path); }

    int widthOf(const std::string& key) {
        TextureData data;
        EXPECT_TRUE(data.loadTextureFromFile(inputs.at(key).absolute.string().c_str()));
        data.setDataOwned(true);
        return data.getWidth();
    }
};

TEST_F(TerrainSliceCookTest, ASourceGoesOnlyWithEverySliceThatReplacesIt) {
    const std::string a = map("a", 8), b = map("b", 8), c = map("c", 8);
    for (const std::string& path : {a, b, c}) addSource(path);
    setLayers(terrainEntity, {a, b, c});
    gather({terrainEntity});

    std::set<std::string> cooked;
    for (const std::string& path : {a, b, c}) {
        EXPECT_EQ(inputs.count(slice(path)), 1u) << path;
        cooked.insert(slice(path));
    }
    EXPECT_EQ(replacedTerrainSources(cook, cooked), (std::set<std::string>{a, b, c}));
    // the player takes an array whole: with one slice missing it reads every source
    cooked.erase(slice(b));
    EXPECT_TRUE(replacedTerrainSources(cook, cooked).empty());
    EXPECT_TRUE(replacedTerrainSources(cook, {}).empty());
}

TEST_F(TerrainSliceCookTest, TerrainsThatShareALayerCookAtOneSize) {
    const std::string shared = map("shared", 8), small1 = map("small1", 8), small2 = map("small2", 8);
    const std::string large1 = map("large1", 32), large2 = map("large2", 16), alone = map("alone", 8);
    const Entity second = addTerrain();
    const Entity third = addTerrain();
    setLayers(terrainEntity, {shared, small1, small2});
    setLayers(second, {large1, large2, shared});
    setLayers(third, {alone, alone, alone});
    gather({terrainEntity, second, third});

    for (const std::string& path : {shared, small1, small2, large1, large2}) EXPECT_EQ(widthOf(slice(path)), 32) << path;
    EXPECT_EQ(widthOf(slice(alone)), 8);
}

// the array's colours come in threes, and a layer may have a Tint alone: one white slice stands for what has no map
TEST_F(TerrainSliceCookTest, AnyNumberOfLayersCooks) {
    const std::string a = map("a", 16), b = map("b", 8), c = map("c", 8), d = map("d", 8);
    for (const std::string& path : {a, b, c, d}) addSource(path);
    const Entity second = addTerrain();
    setLayers(terrainEntity, {a, b, "", c});
    setLayers(second, {d});
    gather({terrainEntity, second});

    EXPECT_TRUE(cook.uncooked.empty());
    std::set<std::string> cooked;
    for (const auto& [path, in] : inputs) {
        if (path.find("__terrain_slices/") == 0) cooked.insert(path);
    }
    EXPECT_EQ(cooked.size(), 6u) << "four maps, and a white slice for each array";
    EXPECT_EQ(replacedTerrainSources(cook, cooked), (std::set<std::string>{a, b, c, d}));
    for (const auto& [entity, size] : {std::pair<Entity, int>{terrainEntity, 16}, {second, 8}}) {
        const terraincore::DetailPlan plan = terraincore::planDetailArray(scene->scene->getComponent<TerrainComponent>(entity));
        std::set<std::string> white;
        for (const std::string& key : terraincore::cookedSliceKeys(plan)) {
            ASSERT_EQ(cooked.count(slice(key)), 1u) << key << ": the player finds no slice";
            EXPECT_EQ(widthOf(slice(key)), size) << key;
            if (std::find(plan.sliceKeys.begin(), plan.sliceKeys.end(), key) == plan.sliceKeys.end()) white.insert(key);
        }
        ASSERT_EQ(white.size(), 1u);
        TextureData data;
        ASSERT_TRUE(data.loadTextureFromFile(inputs.at(slice(*white.begin())).absolute.string().c_str()));
        data.setDataOwned(true);
        const auto* bytes = static_cast<const uint8_t*>(data.getData());
        EXPECT_TRUE(std::all_of(bytes, bytes + data.getSize(), [](uint8_t value) { return value == 255; }));
        // without it the player reads every source
        cooked.erase(slice(*white.begin()));
    }
    EXPECT_TRUE(replacedTerrainSources(cook, cooked).empty());
}

TEST_F(TerrainSliceCookTest, ASourceSomethingElseReadsStays) {
    const std::string a = map("a", 8), b = map("b", 8), c = map("c", 8), d = map("d", 8);
    addSource(a);
    addSource(b);
    addSource(c, "MeshComponent.submeshes[0].material.baseColorTexture of Main.scene");
    addSource(d);
    setLayers(terrainEntity, {a, b, c});
    // with a map that cannot be read a terrain is not cooked: its maps ship, whatever terrain also reads them
    const Entity raw = addTerrain();
    scene->scene->setEntityName(raw, "Raw");
    setLayers(raw, {d, "layers/lost.png", a});
    gather({terrainEntity, raw}, {b});

    std::set<std::string> cooked;
    for (const auto& [path, in] : inputs) cooked.insert(path);
    EXPECT_TRUE(replacedTerrainSources(cook, cooked).empty());
    ASSERT_EQ(cook.uncooked.size(), 1u);
    EXPECT_EQ(cook.uncooked[0], "Raw in scene Main Scene: layers/lost.png cannot be read");
}

// content-bundles: base cooks beside a bundle whose terrain reads the same map from its file
TEST_F(TerrainSliceCookTest, ATerrainOfAnotherBundleCooksNothingHere) {
    const std::string a = map("a", 8), b = map("b", 8), c = map("c", 8);
    setLayers(terrainEntity, {a, b, c});
    gather({terrainEntity}, {}, false);
    EXPECT_TRUE(inputs.empty());
    EXPECT_TRUE(cook.uncooked.empty());
}

TEST_F(TerrainSliceCookTest, ScriptsKeepTheMapsTheyName) {
    const std::string a = map("a", 8), b = map("b", 8), c = map("c", 8);
    setLayers(terrainEntity, {a, b, c});
    jasperengine::test::TestTempDir::write(project->getLuaPath() / "Swap.lua", "local t = Texture(\"layers/b.png\")\n");
    project->refreshAssetDatabase(true);
    TerrainLayerArrays arrays;
    arrays.collect({"scene Main Scene", scene->scene, {terrainEntity}}, true);
    EXPECT_EQ(terrainSourcesOfScripts(*project, arrays), std::set<std::string>{b});
    // and a Build Profile's own Always Include
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(*project);
    AssetStrippingSettings stripping = project->settings().getAssetStripping();
    stripping.alwaysInclude = {FileUtils::pathToGenericUtf8(project->normalizeToProjectRelative(project->getAssetsPath() / c))};
    profile->settings().setAssetStripping(stripping);
    EXPECT_EQ(terrainSourcesOfScripts(*project, arrays, profile.get()), (std::set<std::string>{b, c}));
}

TEST_F(TerrainSliceCookTest, TheSettingOffCooksNothing) {
    const std::string a = map("a", 8);
    setLayers(terrainEntity, {a, a, a});
    project->settings().setCompressTerrainLayers(false);
    gather({terrainEntity});
    EXPECT_TRUE(inputs.empty());
    EXPECT_TRUE(cook.replacements.empty());
    // a Build Profile that turns it on cooks them (red before: the project's was asked, and the game's maps shipped raw)
    const std::shared_ptr<Project> profile = Project::makeSettingsSnapshot(*project);
    profile->settings().setCompressTerrainLayers(true);
    gather({terrainEntity}, {}, true, profile.get());
    EXPECT_EQ(inputs.count(slice(a)), 1u);
}

}  // namespace TerrainSliceCookTest_cpp
