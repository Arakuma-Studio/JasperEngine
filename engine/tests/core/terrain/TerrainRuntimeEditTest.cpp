// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A game's terrain writes (T1 R68, R75, R78, DC9): the op tables Lua and edit_terrain share, the
// maps a runtime write detaches, and what an upload takes of them.

#include "TerrainTestSupport.h"

#include "Scene.h"
#include "component/TerrainComponent.h"
#include "component/Transform.h"
#include "object/TerrainEdit.h"
#include "pool/TextureDataPool.h"
#include "object/TerrainOpsJson.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace TerrainRuntimeEditTest_cpp {

using namespace terraintest;
using nlohmann::json;

namespace {

    constexpr int RUNTIME_MAP_SIZE = 16;

    void runtimeGiveHeight(Texture& texture, const std::string& id, uint8_t fill) {
        const size_t bytes = static_cast<size_t>(RUNTIME_MAP_SIZE) * RUNTIME_MAP_SIZE * 2;
        unsigned char* raw = static_cast<unsigned char*>(std::malloc(bytes));
        std::memset(raw, fill, bytes);
        TextureData data(RUNTIME_MAP_SIZE, RUNTIME_MAP_SIZE, static_cast<unsigned int>(bytes), ColorFormat::RED16, 1, raw);
        data.setDataOwned(false);
        texture.setData(id, data);
        texture.getData().setDataOwned(true);
    }

    // shareWith: the new terrain uses that one's image, as two terrains on one file do
    Entity runtimeTerrain(Scene& scene, const std::string& heightId, const Texture* shareWith = nullptr) {
        const Entity entity = scene.createEntity();
        scene.addComponent<Transform>(entity, {});
        TerrainComponent component;
        component.terrainSize = static_cast<float>(RUNTIME_MAP_SIZE);
        component.maxHeight = 8.0f;
        scene.addComponent<TerrainComponent>(entity, component);
        if (shareWith) scene.getComponent<TerrainComponent>(entity).heightMap = *shareWith;
        else runtimeGiveHeight(scene.getComponent<TerrainComponent>(entity).heightMap, heightId, 0x40);
        return entity;
    }

    Op runtimeCircle(OpType type, float radius) {
        Op op = circleOp(type, 0.0f, 0.0f, radius);
        op.delta = 1.0f;
        return op;
    }

    terraincore::OpSpace runtimeSpace(const Vector3& position, const Vector3& scale) {
        Matrix4 model = Matrix4::translateMatrix(position) * Matrix4::scaleMatrix(scale);
        return terraincore::OpSpace::of(model, position, scale, false, true);
    }

}

// R68, R75: world numbers become terrain-local ones, and a bad field is named by its path
TEST(TerrainOpsJson, ReadsWorldSpaceAndNamesTheBadField) {
    const terraincore::OpSpace space = runtimeSpace(Vector3(10.0f, 5.0f, -4.0f), Vector3(2.0f, 4.0f, 2.0f));
    terraincore::OpJsonParser parser(space, {});
    std::vector<Op> ops;
    const json list = json::parse(R"([
        {"op": "raise", "delta": 8, "shape": {"type": "circle", "center": [14, 0], "radius": 6}},
        {"op": "set_height", "height": 13, "filter": {"slope": [0, 30]}}
    ])");
    ASSERT_TRUE(parser.parseList(list, ops)) << parser.error;
    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[0].type, OpType::Raise);
    ASSERT_TRUE(ops[0].delta.has_value());
    EXPECT_FLOAT_EQ(*ops[0].delta, 2.0f) << "a world delta over the Y scale";
    EXPECT_FLOAT_EQ(ops[0].shape.center.x, 2.0f);
    EXPECT_FLOAT_EQ(ops[0].shape.center.y, 2.0f);
    EXPECT_FLOAT_EQ(ops[0].shape.radius, 3.0f);
    ASSERT_TRUE(ops[1].height.has_value());
    EXPECT_FLOAT_EQ(*ops[1].height, 2.0f) << "a world height less the origin, over the Y scale";
    ASSERT_TRUE(ops[1].filter.slope.has_value());

    std::vector<Op> bad;
    EXPECT_FALSE(parser.parseList(json::parse(R"([{"op": "raise", "delta": 1}, {"op": "lower", "shape": {"type": "circle", "radius": 2, "size": 1, "colour": 1}}])"), bad));
    EXPECT_EQ(parser.error.rfind("ops[1].shape.colour:", 0), 0u) << parser.error;
    EXPECT_FALSE(parser.parseList(json::parse(R"([{"op": "rise"}])"), bad));
    EXPECT_NE(parser.error.find("raise"), std::string::npos) << "the valid names are listed: " << parser.error;
}

// R75: what a caller does not take is refused before anything runs, saying what to use
TEST(TerrainOpsJson, RefusesWhatTheCallerDoesNotTake) {
    const terraincore::OpSpace space = runtimeSpace(Vector3(0.0f), Vector3(1.0f));
    terraincore::OpJsonHooks hooks;
    hooks.refused = {{OpType::RemapLayers, "is for the editor only."}};
    terraincore::OpJsonParser parser(space, hooks);
    std::vector<Op> ops;
    EXPECT_FALSE(parser.parseList(json::parse(R"([{"op": "remap_layers", "order": [1, 0]}])"), ops));
    EXPECT_EQ(parser.error, "ops[0].op: remap_layers is for the editor only.");
    EXPECT_FALSE(parser.parseList(json::parse(R"([{"op": "import_heightmap", "path": "a.r16"}])"), ops));
    EXPECT_NE(parser.error.find("editor only"), std::string::npos) << parser.error;
    EXPECT_FALSE(parser.parseList(json::parse(R"([{"op": "raise", "delta": 1, "shape": {"type": "mask", "path": "m.png", "size": [4, 4]}}])"), ops));
    EXPECT_EQ(parser.error.rfind("ops[0].shape.path:", 0), 0u) << parser.error;
}

// The result has the edit_terrain shape, in the caller's space
TEST(TerrainOpsJson, ResultInTheCallersSpace) {
    RawMapStore store(16.0f, 8.0f);
    addFlatHeight(store, 17, 0.25f);
    const terraincore::OpSpace space = runtimeSpace(Vector3(0.0f, 1.0f, 0.0f), Vector3(1.0f, 2.0f, 1.0f));
    terraincore::OpJsonParser parser(space, {});
    std::vector<Op> ops;
    ASSERT_TRUE(parser.parseList(json::parse(R"([{"op": "raise", "delta": 2, "shape": {"type": "circle", "center": [0, 0], "radius": 3}}])"), ops));
    const TerrainOpResult result = applyOps(store, ops);
    ASSERT_TRUE(result.ok) << result.error;
    const json out = terraincore::opResultJson(result, space, ops);
    ASSERT_EQ(out["changed"].size(), 1u);
    EXPECT_EQ(out["changed"][0]["map"], "height");
    EXPECT_GT(out["changed"][0]["texels"].get<int64_t>(), 0);
    EXPECT_EQ(out["ops"][0]["op"], "raise");
    EXPECT_NEAR(out["stats"]["max_delta"].get<double>(), 2.0, 1e-3) << "a world delta again";
    EXPECT_NEAR(out["stats"]["height_min_before"].get<double>(), 1.0 + 0.25 * 8.0 * 2.0, 1e-3);
}

// AC33 (R78): a game's write moves the maps under private ids first, so the file's pixels and a
// second terrain on the same file stay as authored. Red without the detach: both read the write.
TEST(TerrainRuntimeEdit, WriteDetachesFromTheSharedMap) {
    Scene scene;
    const std::string shared = "t1-runtime-shared-height";
    const Entity edited = runtimeTerrain(scene, shared);
    const Texture first = scene.getComponent<TerrainComponent>(edited).heightMap;
    const Entity other = runtimeTerrain(scene, shared, &first);
    TerrainComponent& terrain = scene.getComponent<TerrainComponent>(edited);
    ASSERT_EQ(terrain.heightMap.getData().getData(), scene.getComponent<TerrainComponent>(other).heightMap.getData().getData())
        << "the two terrains start on one image";

    ASSERT_TRUE(detachTerrainMapsForRuntime(terrain, edited));
    EXPECT_EQ(terrain.heightMap.getId().rfind("__terrain_runtime_", 0), 0u) << terrain.heightMap.getId();
    const void* privatePixels = terrain.heightMap.getData().getData();
    ASSERT_TRUE(detachTerrainMapsForRuntime(terrain, edited));
    EXPECT_EQ(terrain.heightMap.getData().getData(), privatePixels) << "once per terrain";

    TerrainComponentStore store(&scene, edited, terrain);
    ASSERT_TRUE(apply(store, runtimeCircle(OpType::Raise, 4.0f)).ok);

    TerrainComponentStore otherStore(&scene, other, scene.getComponent<TerrainComponent>(other));
    const std::vector<float> untouched = readHeights(otherStore);
    for (float value : untouched) {
        ASSERT_FLOAT_EQ(value, static_cast<float>(0x4040) / 65535.0f);
    }
    auto pooled = TextureDataPool::get(shared);
    ASSERT_TRUE(pooled);
    const uint8_t* bytes = static_cast<const uint8_t*>(pooled->at(0).getData());
    for (size_t i = 0; i < static_cast<size_t>(RUNTIME_MAP_SIZE) * RUNTIME_MAP_SIZE * 2; i++) {
        ASSERT_EQ(bytes[i], 0x40);
    }
    EXPECT_NE(readHeights(store), untouched);
}

// AC36 (R64, DC9): an edit goes up as the 64 x 64 squares it touches, joined, within the frame's
// budget, and no square waits for ever while others are edited again
TEST(TerrainRuntimeEdit, ChangedSquaresAreTakenWithinTheBudget) {
    constexpr int side = 4097;
    constexpr size_t square = 64 * 64 * 2;
    TerrainDirtyBlocks dirty;
    EXPECT_TRUE(dirty.take(2, 1 << 20).empty());

    dirty.mark(terraincore::TexelRect{60, 60, 8, 8}, side, side);
    EXPECT_EQ(dirty.take(2, 1 << 20), (std::vector<terraincore::TexelRect>{{0, 0, 128, 128}})) << "an edit across the corner of four squares takes all four";
    EXPECT_TRUE(dirty.empty());

    dirty.mark(terraincore::TexelRect{4090, 4090, 50, 50}, side, side);
    std::vector<terraincore::TexelRect> rects = dirty.take(2, 1);
    ASSERT_EQ(rects.size(), 1u) << "a budget under one square still takes one";
    EXPECT_FALSE(dirty.empty());
    rects = dirty.take(2, 1 << 20);
    int64_t texels = 0;
    for (const terraincore::TexelRect& rect : rects) {
        EXPECT_TRUE((terraincore::TexelRect{0, 0, side, side}.contains(rect)));
        texels += rect.area();
    }
    EXPECT_EQ(texels, 64 + 64 + 1) << "the last column and row are one texel wide";
    EXPECT_TRUE(dirty.empty());

    // the whole map edited, and one square of it again every frame: 4225 squares, 256 a frame
    dirty.mark(terraincore::TexelRect{0, 0, side, side}, side, side);
    std::vector<uint8_t> seen(65 * 65, 0);
    for (int frame = 0; frame < 17; frame++) {
        int64_t bytes = 0;
        for (const terraincore::TexelRect& rect : dirty.take(2, 256 * square)) {
            bytes += rect.area() * 2;
            for (int y = rect.y / 64; y * 64 < rect.bottom(); y++) {
                for (int x = rect.x / 64; x * 64 < rect.right(); x++) seen[static_cast<size_t>(y) * 65 + x] = 1;
            }
        }
        EXPECT_LE(bytes, static_cast<int64_t>(256 * square));
        dirty.mark(terraincore::TexelRect{0, 0, 1, 1}, side, side);
    }
    EXPECT_EQ(std::count(seen.begin(), seen.end(), 1), 65 * 65) << "every square went, whatever was edited meanwhile";

    // another map in its place: nothing of it went up yet
    dirty.clear();
    dirty.mark(terraincore::TexelRect{0, 0, 1, 1}, 100, 70);
    EXPECT_EQ(dirty.take(2, 1 << 20), (std::vector<terraincore::TexelRect>{{0, 0, 100, 70}}));
}

// R45: an upload holds the changed rectangles only, as floats where 16-bit heights do not filter
TEST(TerrainRuntimeEdit, ChangedRectanglesArePacked) {
    std::vector<uint16_t> heights(16, 0);
    heights[5] = 65535;
    heights[6] = 32768;
    heights[15] = 1000;
    const std::vector<terraincore::TexelRect> rects = {{1, 1, 2, 1}, {3, 3, 1, 1}};
    std::vector<uint8_t> packed;
    std::vector<TextureRegion> regions;

    packTerrainMapRects(heights.data(), 4, ColorFormat::RED16, ColorFormat::RED16, rects, packed, regions);
    ASSERT_EQ(regions.size(), 2u);
    EXPECT_EQ(regions[1].x, 3);
    EXPECT_EQ(regions[1].offset, 16u) << "each rectangle at the next multiple of 16";
    uint16_t texel = 0;
    std::memcpy(&texel, packed.data() + 2, 2);
    EXPECT_EQ(texel, 32768);
    std::memcpy(&texel, packed.data() + regions[1].offset, 2);
    EXPECT_EQ(texel, 1000);

    packTerrainMapRects(heights.data(), 4, ColorFormat::RED16, ColorFormat::R32F, rects, packed, regions);
    float value = 0.0f;
    std::memcpy(&value, packed.data(), 4);
    EXPECT_FLOAT_EQ(value, 1.0f);
    std::memcpy(&value, packed.data() + 4, 4);
    EXPECT_NEAR(value, 0.5f, 1e-4f);

    packTerrainMapRects(heights.data(), 4, ColorFormat::RED16, ColorFormat::R16F, rects, packed, regions);
    std::memcpy(&texel, packed.data(), 2);
    EXPECT_EQ(texel, 0x3C00) << "1.0 as an IEEE half";
}

}  // namespace TerrainRuntimeEditTest_cpp
