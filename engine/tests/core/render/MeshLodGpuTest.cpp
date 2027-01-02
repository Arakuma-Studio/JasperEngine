// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Mesh detail levels through the renderer (spec S54): builds that cannot stick pending (R4, AC4),
// a cooked model's baked levels (R3, AC5), and the dithered cross-fade (R6, AC2; lod-crossfade.md
// §5 tests 9-11): complementary levels, the mid-fade golden, the fade variant only while fading.

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Model.h"
#include "object/Primitive.h"
#include "pool/MeshLodPool.h"
#include "pool/ShaderPool.h"
#include "render/LightingTiers.h"
#include "render/SystemRender.h"
#include "shader/RuntimeShaderCompiler.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderVariantCompiler.h"
#include "device/QualityResolver.h"
#include "device/DeviceSettings.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TempDir.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <tuple>

namespace MeshLodGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class MeshLodGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            scene.setBackgroundColor(0.05f, 0.05f, 0.25f, 1.0f);
            scene.setMeshLodEnabled(true);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 6.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            Engine::setScene(&scene);
            Engine::setFixedDeltatime(1.0 / 60.0);
        }

        void TearDown() override{
            Engine::setFixedDeltatime(0.0);
            Engine::removeScene(&scene);
        }

        RenderSystem& render(){
            return *scene.getSystem<RenderSystem>();
        }

        bool settle(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded();
            });
        }

        // draws frames until no mesh waits for its levels (false after maxFrames)
        bool settleLevels(int maxFrames){
            for (int i = 0; i < maxFrames; i++){
                GpuEnvironment::drawFrames(1);
                if (!render().hasPendingMeshLods())
                    return true;
            }
            return false;
        }
    };

    std::vector<uint8_t> readMeshLodTarget(){
        Framebuffer& target = GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
        return rgba;
    }
}

// R4, AC4: a source the builder refuses (an index past the vertices) settles to no levels
// (red before S54: the submesh stayed pending, rebuilt its source every frame)
TEST_F(MeshLodGpu, ARefusedSourceSettlesWithoutLevels){
    JASPER_REQUIRE_GPU();
    scene.setMeshLodEnabled(false);
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 32, 16);
    ASSERT_TRUE(settle());

    // the GPU keeps the valid indices it was given; the CPU copy the levels are built from breaks
    MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    Attribute* index = mesh.indices.getAttribute(AttributeType::INDEX);
    ASSERT_NE(index, nullptr);
    const uint16_t past = 0xFFFE;
    std::memcpy(mesh.indices.getData() + index->getOffset() + 2 * sizeof(uint16_t), &past, sizeof(past));
    scene.setMeshLodEnabled(true);

    EXPECT_TRUE(settleLevels(120)) << "the refused source stayed pending";
    EXPECT_EQ(mesh.numLods, 1u);
}

// R4, AC4: a build the editor's pool sweep (MeshLodPool::clearUnused) dropped after it finished
// and before the submesh took it is started again (red before S54: pending forever)
TEST_F(MeshLodGpu, ABuildDroppedBeforeItWasTakenIsBuiltAgain){
    JASPER_REQUIRE_GPU();
    Primitive sphere(&scene);
    sphere.createSphere(1.0f, 40, 20);
    sphere.setPosition(0.0f, 0.0f, -0.25f);   // geometry of its own (not another test's pool entry)
    MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    // loads it, and submits the build
    for (int i = 0; i < 300 && mesh.submeshes[0].lodKey == 0; i++)
        GpuEnvironment::drawFrames(1);
    const uint64_t key = mesh.submeshes[0].lodKey;
    ASSERT_NE(key, 0u);
    if (!mesh.submeshes[0].lodData){
        // the build finishes without the submesh polling it, then the sweep drops it
        ASSERT_TRUE(MeshLodPool::wait(key));
        ASSERT_TRUE(MeshLodPool::get(key));
        MeshLodPool::clearUnused();
        ASSERT_FALSE(MeshLodPool::has(key));
    }
    EXPECT_TRUE(settleLevels(600)) << "the dropped build stayed pending";
    EXPECT_GT(mesh.numLods, 1u);
}

namespace {
    // the data type of a submesh's attribute, of its own or of a buffer it reads (as the level
    // builder finds it); false when it has none
    bool attributeTypeOf(MeshComponent& mesh, unsigned int submesh, AttributeType type, AttributeDataType& out){
        auto own = mesh.submeshes[submesh].attributes.find(type);
        if (own != mesh.submeshes[submesh].attributes.end()){
            out = own->second.getDataType();
            return true;
        }
        for (int b = 0; b < mesh.numExternalBuffers; b++){
            if (Attribute* attribute = mesh.eBuffers[b].getAttribute(type)){
                out = attribute->getDataType();
                return true;
            }
        }
        if (Attribute* attribute = mesh.buffer.getAttribute(type)){
            out = attribute->getDataType();
            return true;
        }
        return false;
    }

    // a grid with core glTF's normalized 16-bit UVs (u = x / n, v = y / n) and no texture transform,
    // which would bake them to floats
    std::string writeNormalizedUvGrid(TempDir& dir, int n){
        std::vector<float> positions;
        std::vector<uint16_t> uvs;
        for (int y = 0; y <= n; y++){
            for (int x = 0; x <= n; x++){
                positions.insert(positions.end(), {-1.0f + 2.0f * x / n, -1.0f + 2.0f * y / n, 0.0f});
                uvs.insert(uvs.end(), {(uint16_t)(65535 * x / n), (uint16_t)(65535 * y / n)});
            }
        }
        std::vector<uint16_t> indices;
        for (int y = 0; y < n; y++){
            for (int x = 0; x < n; x++){
                const uint16_t a = (uint16_t)(y * (n + 1) + x), b = (uint16_t)(a + n + 1);
                indices.insert(indices.end(), {a, (uint16_t)(a + 1), b, b, (uint16_t)(a + 1), (uint16_t)(b + 1)});
            }
        }
        const size_t positionBytes = positions.size() * 4, uvBytes = uvs.size() * 2, indexBytes = indices.size() * 2;
        {
            std::ofstream out(dir.file("uvgrid.bin"), std::ios::binary);
            out.write(reinterpret_cast<const char*>(positions.data()), (std::streamsize)positionBytes);
            out.write(reinterpret_cast<const char*>(uvs.data()), (std::streamsize)uvBytes);
            out.write(reinterpret_cast<const char*>(indices.data()), (std::streamsize)indexBytes);
        }
        const int vertices = (n + 1) * (n + 1);
        std::ofstream(dir.file("uvgrid.gltf")) << R"({
"asset": {"version": "2.0"},
"scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
"meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2}]}],
"buffers": [{"uri": "uvgrid.bin", "byteLength": )" << positionBytes + uvBytes + indexBytes << R"(}],
"bufferViews": [
  {"buffer": 0, "byteOffset": 0, "byteLength": )" << positionBytes << R"(},
  {"buffer": 0, "byteOffset": )" << positionBytes << R"(, "byteLength": )" << uvBytes << R"(, "byteStride": 4},
  {"buffer": 0, "byteOffset": )" << positionBytes + uvBytes << R"(, "byteLength": )" << indexBytes << R"(}],
"accessors": [
  {"bufferView": 0, "componentType": 5126, "count": )" << vertices << R"(, "type": "VEC3", "min": [-1, -1, 0], "max": [1, 1, 0]},
  {"bufferView": 1, "componentType": 5123, "normalized": true, "count": )" << vertices << R"(, "type": "VEC2"},
  {"bufferView": 2, "componentType": 5123, "count": )" << indices.size() << R"(, "type": "SCALAR"}]
})";
        return dir.file("uvgrid.gltf").generic_string();
    }
}

// R2: a quantized model's 8-bit normals (S53 keeps them normalized on the GPU) guide the
// simplification like float ones (red before: the builder left them out). This gltfpack file's
// 16-bit UVs reach the mesh as floats: its base colour texture has a KHR_texture_transform, which
// the loader bakes into them; the next test covers normalized UVs
TEST_F(MeshLodGpu, AQuantizedModelsAttributesGuideItsLevels){
    JASPER_REQUIRE_GPU();
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(JASPER_TEST_SOURCE_DIR "/fixtures/gltf/s41/quantized.glb"));
    ASSERT_TRUE(settle());
    bool found = false;
    for (Entity entity : scene.getEntityList()){
        MeshComponent* mesh = scene.findComponent<MeshComponent>(entity);
        if (!mesh)
            continue;
        for (unsigned int s = 0; s < mesh->numSubmeshes; s++){
            AttributeDataType normalType, uvType;
            if (!attributeTypeOf(*mesh, s, AttributeType::NORMAL, normalType) || normalType != AttributeDataType::BYTE ||
                    !attributeTypeOf(*mesh, s, AttributeType::TEXCOORD1, uvType))
                continue;
            found = true;
            MeshLodSource source;
            ASSERT_TRUE(RenderSystem::readSubmeshLodSource(*mesh, s, source));
            const size_t vertices = source.positions.size() / 3;
            ASSERT_EQ(source.normals.size(), vertices * 3) << "the 8-bit normals guide the collapses";
            ASSERT_EQ(source.uvs.size(), vertices * 2) << "the UVs guide the collapses";
            for (size_t v = 0; v < vertices; v++){
                const float* n = &source.normals[v * 3];
                EXPECT_NEAR(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1.0f, 0.03f) << "vertex " << v;
            }
            EXPECT_EQ(MeshLodPool::buildLevels(source, MeshLodRecipe::runtime())->numLevels > 1, mesh->numLods > 1);
        }
    }
    EXPECT_TRUE(found) << "the fixture's textured mesh keeps its 8-bit normals";
}

// R2: normalized 16-bit UVs are decoded for the simplifier, to the values the shader reads
TEST_F(MeshLodGpu, NormalizedUvsGuideTheLevels){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    const int n = 8;
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(writeNormalizedUvGrid(dir, n)));
    ASSERT_TRUE(settle());
    MeshComponent& mesh = model.getComponent<MeshComponent>();
    AttributeDataType uvType;
    ASSERT_TRUE(attributeTypeOf(mesh, 0, AttributeType::TEXCOORD1, uvType));
    ASSERT_EQ(uvType, AttributeDataType::UNSIGNED_SHORT) << "the loader keeps them normalized";
    MeshLodSource source;
    ASSERT_TRUE(RenderSystem::readSubmeshLodSource(mesh, 0, source));
    const size_t vertices = source.positions.size() / 3;
    ASSERT_EQ(vertices, (size_t)((n + 1) * (n + 1)));
    ASSERT_EQ(source.uvs.size(), vertices * 2) << "the 16-bit UVs guide the collapses";
    for (size_t v = 0; v < vertices; v++){
        EXPECT_NEAR(source.uvs[v * 2], (source.positions[v * 3] + 1.0f) * 0.5f, 1e-3f) << "vertex " << v;
        EXPECT_NEAR(source.uvs[v * 2 + 1], (source.positions[v * 3 + 1] + 1.0f) * 0.5f, 1e-3f) << "vertex " << v;
    }
}

namespace {
    // a flat grid of quads with a baked JE_mesh_lods level of two triangles (exact: error 0)
    std::string writeBakedGrid(TempDir& dir, int recipe){
        const int n = 8;
        std::vector<float> positions;
        std::vector<float> normals;
        for (int y = 0; y <= n; y++){
            for (int x = 0; x <= n; x++){
                positions.insert(positions.end(), {-1.0f + 2.0f * x / n, -1.0f + 2.0f * y / n, 0.0f});
                normals.insert(normals.end(), {0.0f, 0.0f, 1.0f});
            }
        }
        std::vector<uint16_t> indices;
        for (int y = 0; y < n; y++){
            for (int x = 0; x < n; x++){
                const uint16_t a = (uint16_t)(y * (n + 1) + x), b = (uint16_t)(a + n + 1);
                indices.insert(indices.end(), {a, (uint16_t)(a + 1), b, b, (uint16_t)(a + 1), (uint16_t)(b + 1)});
            }
        }
        const uint16_t corner = (uint16_t)n, top = (uint16_t)(n * (n + 1)), last = (uint16_t)((n + 1) * (n + 1) - 1);
        const std::vector<uint16_t> level = {0, corner, top, top, corner, last};
        const size_t positionBytes = positions.size() * 4, normalBytes = normals.size() * 4;
        const size_t indexBytes = indices.size() * 2, levelBytes = level.size() * 2;
        {
            std::ofstream out(dir.file("grid.bin"), std::ios::binary);
            out.write(reinterpret_cast<const char*>(positions.data()), (std::streamsize)positionBytes);
            out.write(reinterpret_cast<const char*>(normals.data()), (std::streamsize)normalBytes);
            out.write(reinterpret_cast<const char*>(indices.data()), (std::streamsize)indexBytes);
            out.write(reinterpret_cast<const char*>(level.data()), (std::streamsize)levelBytes);
        }
        const int vertices = (n + 1) * (n + 1);
        std::ofstream(dir.file("grid.gltf")) << R"({
"asset": {"version": "2.0"},
"extensionsUsed": ["JE_mesh_lods"],
"scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
"meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2,
  "extensions": {"JE_mesh_lods": {"recipe": )" << recipe << R"(, "levels": [{"indices": 3, "error": 0.0}]}}}]}],
"buffers": [{"uri": "grid.bin", "byteLength": )" << positionBytes + normalBytes + indexBytes + levelBytes << R"(}],
"bufferViews": [
  {"buffer": 0, "byteOffset": 0, "byteLength": )" << positionBytes << R"(},
  {"buffer": 0, "byteOffset": )" << positionBytes << R"(, "byteLength": )" << normalBytes << R"(},
  {"buffer": 0, "byteOffset": )" << positionBytes + normalBytes << R"(, "byteLength": )" << indexBytes << R"(},
  {"buffer": 0, "byteOffset": )" << positionBytes + normalBytes + indexBytes << R"(, "byteLength": )" << levelBytes << R"(}],
"accessors": [
  {"bufferView": 0, "componentType": 5126, "count": )" << vertices << R"(, "type": "VEC3", "min": [-1, -1, 0], "max": [1, 1, 0]},
  {"bufferView": 1, "componentType": 5126, "count": )" << vertices << R"(, "type": "VEC3"},
  {"bufferView": 2, "componentType": 5123, "count": )" << indices.size() << R"(, "type": "SCALAR"},
  {"bufferView": 3, "componentType": 5123, "count": )" << level.size() << R"(, "type": "SCALAR"}]
})";
        return dir.file("grid.gltf").generic_string();
    }
}

// R3, AC5: a cooked model's baked levels of this builder's recipe fill the pool: no simplify job
TEST_F(MeshLodGpu, ACookedModelsBakedLevelsNeedNoBuild){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    const std::string file = writeBakedGrid(dir, kMeshLodRecipe);
    const uint64_t builds = MeshLodPool::getBuildCount();
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(file));
    ASSERT_TRUE(settle());
    MeshComponent& mesh = model.getComponent<MeshComponent>();
    ASSERT_TRUE(mesh.submeshes[0].lodData);
    EXPECT_TRUE(mesh.submeshes[0].lodData->baked);
    EXPECT_EQ(mesh.numLods, 2u);
    EXPECT_EQ(mesh.submeshes[0].lodData->levels[1].indexCount, 6u);
    EXPECT_EQ(MeshLodPool::getBuildCount(), builds) << "a simplify job ran for a cooked model";
    EXPECT_NO_ENGINE_ERRORS();
}

// the control: levels baked by another builder version are rebuilt at runtime
TEST_F(MeshLodGpu, BakedLevelsOfAnotherRecipeAreRebuilt){
    JASPER_REQUIRE_GPU();
    TempDir dir;
    const std::string file = writeBakedGrid(dir, kMeshLodRecipe + 1000);
    const uint64_t builds = MeshLodPool::getBuildCount();
    Model model(&scene);
    ASSERT_TRUE(model.loadModel(file));
    ASSERT_TRUE(settle());
    MeshComponent& mesh = model.getComponent<MeshComponent>();
    ASSERT_TRUE(mesh.submeshes[0].lodData);
    EXPECT_FALSE(mesh.submeshes[0].lodData->baked);
    EXPECT_GT(MeshLodPool::getBuildCount(), builds);
}

namespace {

    // A sphere whose level changes once by a step of its LOD Bias under 2x (a bigger jump in a
    // frame is a camera cut, which snaps), the fade clock at 1/60 s a frame
    class LodFadeGpu : public MeshLodGpu {
    protected:
        Primitive sphere{&scene};
        Light sun{&scene};
        float biasFine = 1.0f;
        float biasCoarse = 1.0f;

        // waitForFade: until the fade variant is made (a test holding its build passes false)
        void build(bool lit, bool waitForFade = true){
            scene.setMeshLodCrossFade(true);
            scene.setMeshLodCrossFadeDuration(0.5f);
            sphere.createSphere(1.5f, 48, 24);
            sphere.setColor(0.85f, 0.55f, 0.2f);
            sphere.setReceiveLights(lit);
            sun.setType(LightType::DIRECTIONAL);
            sun.setDirection(-0.4f, -1.0f, -0.6f);
            sun.setIntensity(1.5f);
            sun.setShadows(false);
            // a cold cache: what the sphere draws with builds in the background, its fade variant
            // too, whose program a later ShaderPool::get makes (waited for, not a count of frames)
            struct AsyncCompile{
                bool before = ShaderPool::isAsyncCompilation();
                AsyncCompile(){ ShaderPool::setAsyncCompilation(true); }
                ~AsyncCompile(){ ShaderPool::setAsyncCompilation(before); }
            } asyncCompile;
            ASSERT_TRUE(settle());

            // the budget the main view gives the sphere: threshold x pixel size at its distance
            MeshComponent& mesh = sphere.getComponent<MeshComponent>();
            ASSERT_GT(mesh.numLods, 2u);
            const CameraComponent& cameraComponent = camera.getComponent<CameraComponent>();
            const float viewHeight = (float)GpuEnvironment::target().getHeight();
            const float distance = mesh.worldAABB.distance(Vector3(0.0f, 0.0f, 6.0f));
            const float budget = scene.getMeshLodThreshold() * 2.0f * std::tan(cameraComponent.yfov * 0.5f) / viewHeight * distance;
            const float e1 = mesh.lodError[1], e2 = mesh.lodError[2];
            ASSERT_GT(e2, 1.6f * e1) << "the step must reach level 1 and stay there";
            biasFine = budget / (0.8f * e1);
            biasCoarse = budget / (1.25f * e1);
            sphere.setLodBias(biasFine);
            if (waitForFade){
                ASSERT_TRUE(waitForFadeVariant()) << "the fade variant was never made";
            }else{
                GpuEnvironment::drawFrames(2);
            }
            ASSERT_EQ(sphere.getCurrentLod(), 0);
        }

        bool waitForFadeVariant(){
            MeshComponent* fading = &sphere.getComponent<MeshComponent>();
            return GpuEnvironment::runFrames([fading](){ return fading->lodFadeReady; }, 600);
        }

        uint32_t appliedPipeline(){
            return sphere.getComponent<MeshComponent>().submeshes[0].render.getAppliedPipelineId();
        }

        // the frame without the sphere and with each level, against which an image counts its
        // pixels both levels cover and its holes among them: those it drew neither level on
        struct Coverage{
            std::vector<uint8_t> background, fine, coarse;
        };
        struct Holes{
            size_t both = 0, holes = 0;
        };

        Coverage levelCoverage(){
            Coverage coverage;
            sphere.setVisible(false);
            GpuEnvironment::drawFrames(2);
            coverage.background = readMeshLodTarget();
            sphere.setVisible(true);
            auto level = [&](int forced){
                sphere.forceLod(forced);
                GpuEnvironment::drawFrames(2);
                sphere.forceLod(-1);
                return readMeshLodTarget();
            };
            coverage.fine = level(0);
            coverage.coarse = level(1);
            return coverage;
        }

        static Holes countHoles(const std::vector<uint8_t>& image, const Coverage& coverage){
            auto covered = [&](const std::vector<uint8_t>& drawn, size_t p){
                return std::abs((int)drawn[p] - (int)coverage.background[p]) > 8 ||
                       std::abs((int)drawn[p + 2] - (int)coverage.background[p + 2]) > 8;
            };
            Holes result;
            for (size_t p = 0; p + 3 < image.size(); p += 4){
                if (covered(coverage.fine, p) && covered(coverage.coarse, p)){
                    result.both++;
                    if (!covered(image, p))
                        result.holes++;
                }
            }
            return result;
        }
    };
}

// tests 10 and 11, AC2: mid-fade and done goldens; the fade variant only while fading, the steady
// draws on their own pipeline (no discard), and no fade draw in a still scene
TEST_F(LodFadeGpu, ALevelChangeCrossFades){
    JASPER_REQUIRE_GPU();
    build(true);
    const uint32_t steady = appliedPipeline();
    EXPECT_EQ(render().getLodStats().fadeDraws, 0u);
    const MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    EXPECT_EQ(mesh.submeshes[0].shaderProperties & ShaderPool::getLodFadeProperty(), 0u) << "the steady variant has no dither";

    sphere.setLodBias(biasCoarse);
    GpuEnvironment::drawFrames(15);
    // the dither's phase is the backend's: GL counts pixels from the bottom left, the others from
    // the top left (lod-crossfade.md §4.1), so the mid-fade image is compared per 8x8 tile, which
    // holds every rank of the pattern once on every backend
    CompareOptions tiles;
    tiles.blockSize = 8;
    EXPECT_GOLDEN_OPTIONS("lod_crossfade_mid", tiles);
    EXPECT_NE(appliedPipeline(), steady) << "a fading draw uses the fade variant";
    EXPECT_EQ(render().getLodStats().fading, 1u);
    EXPECT_EQ(render().getLodStats().fadeDraws, 2u) << "one extra draw per fading submesh";
    EXPECT_NE(mesh.submeshes[0].lodFadeShaderProperties & ShaderPool::getLodFadeProperty(), 0u);

    GpuEnvironment::drawFrames(17);
    EXPECT_EQ(sphere.getCurrentLod(), 1);
    EXPECT_EQ(appliedPipeline(), steady) << "back on the steady pipeline after the fade";
    const std::vector<uint8_t> done = readMeshLodTarget();
    EXPECT_GOLDEN("lod_crossfade_done");
    GpuEnvironment::drawFrames(1);
    EXPECT_EQ(render().getLodStats().fadeDraws, 0u);

    // the end of a fade is the level drawn alone, pixel for pixel
    sphere.forceLod(1);
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(readMeshLodTarget(), done);
    EXPECT_NO_ENGINE_ERRORS();
}

// test 9: mid-fade, every pixel both levels cover is drawn by one of them (no hole); red control:
// both sides keeping the same ranks leaves holes
TEST_F(LodFadeGpu, TheTwoLevelsOfAFadeLeaveNoHole){
    JASPER_REQUIRE_GPU();
    build(false);
    MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    const Coverage coverage = levelCoverage();
    // back on level 0 (a fade from the forced level), then the step
    GpuEnvironment::drawFrames(40);
    ASSERT_EQ(sphere.getCurrentLod(), 0);
    ASSERT_FALSE(mesh.lodFade.plan.fading());
    sphere.setLodBias(biasCoarse);
    GpuEnvironment::drawFrames(15);
    ASSERT_TRUE(mesh.lodFade.plan.fading());
    const std::vector<uint8_t> mid = readMeshLodTarget();

    const Holes holes = countHoles(mid, coverage);
    ASSERT_GT(holes.both, 1000u);
    EXPECT_EQ(holes.holes, 0u) << "pixels both levels cover that neither drew";
}

// C4: the device tier's LOD Bias (QualityResolver, S56) multiplies into the selection once
TEST_F(LodFadeGpu, TheDeviceTiersLodBiasReachesTheSelection){
    JASPER_REQUIRE_GPU();
    build(true);
    struct Restore{ ~Restore(){ QualityResolver::reset(); } } restore;
    // a tier (Ultra: otherwise the project) halving the LOD Bias: twice the error is hidden, so the
    // sphere drops to LOD 1
    DeviceSettings settings;
    settings.tier(QualityResolver::getPlatformGroup(), DeviceTier::Ultra).set(DeviceOverride::LodBias, 0.5f);
    QualityResolver::setSettings(settings);
    QualityResolver::setTier(DeviceTier::Ultra);
    ASSERT_FLOAT_EQ(QualityResolver::lodBias(), 0.5f);
    GpuEnvironment::drawFrames(40);   // (past a fade)
    EXPECT_EQ(sphere.getCurrentLod(), 1) << "the tier's bias reached the selection";
    // the project's own LOD Bias multiplies with it: 2 x 0.5 is the sphere's LOD 0 again
    settings.lodBias = 2.0f;
    QualityResolver::setSettings(settings);
    GpuEnvironment::drawFrames(40);   // (past a fade)
    EXPECT_EQ(sphere.getCurrentLod(), 0) << "one multiplication of both biases, not two";
}

// S54 with S57: under Tiled lights a fading mesh draws with its fade variant, on the 'Til' variant
// it steadily draws with, and keeps its lights: the sphere is as lit mid-fade as after it
TEST_F(LodFadeGpu, AFadingMeshUnderTiledLightsKeepsItsLighting){
    JASPER_REQUIRE_GPU();
    struct Restore{ ~Restore(){ LightingTiers::setLightMode(LightMode::AUTOMATIC); } } restore;
    LightingTiers::setLightMode(LightMode::TILED);
    Light lamp(&scene);
    lamp.setType(LightType::POINT);
    lamp.setPosition(0.0f, 0.0f, 3.5f);
    lamp.setRange(8.0f);
    lamp.setIntensity(8.0f);
    lamp.setShadows(false);
    build(true);

    MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    const uint64_t tiled = ShaderPool::getLightingProperty(ShaderPool::LightingFeature::TILED_LIGHTS);
    ASSERT_NE(mesh.submeshes[0].shaderProperties & tiled, 0u) << "the sphere draws with screen-tile lights";
    ASSERT_NE(mesh.submeshes[0].lodFadeShaderProperties & tiled, 0u);
    EXPECT_NE(mesh.submeshes[0].lodFadeShaderProperties & ShaderPool::getLodFadeProperty(), 0u);
    const uint32_t steady = appliedPipeline();

    sphere.setLodBias(biasCoarse);
    GpuEnvironment::drawFrames(15);
    ASSERT_TRUE(mesh.lodFade.plan.fading());
    EXPECT_NE(appliedPipeline(), steady) << "a fading draw uses the fade variant";
    const std::vector<uint8_t> mid = readMeshLodTarget();
    GpuEnvironment::drawFrames(17);
    ASSERT_FALSE(mesh.lodFade.plan.fading());
    const std::vector<uint8_t> done = readMeshLodTarget();

    // the mean over the middle of the sphere, where the levels differ least: as bright mid-fade
    const int width = (int)GpuEnvironment::target().getWidth(), height = (int)GpuEnvironment::target().getHeight();
    auto brightness = [&](const std::vector<uint8_t>& image){
        double sum = 0.0;
        int count = 0;
        for (int y = height / 2 - 16; y < height / 2 + 16; y++){
            for (int x = width / 2 - 16; x < width / 2 + 16; x++){
                const uint8_t* p = &image[((size_t)y * width + x) * 4];
                sum += p[0] + p[1] + p[2];
                count += 3;
            }
        }
        return sum / count;
    };
    EXPECT_GT(brightness(done), 40.0) << "the lamp lights the sphere";
    EXPECT_NEAR(brightness(mid), brightness(done), 6.0) << "the fade variant takes the tile lights";
    EXPECT_NO_ENGINE_ERRORS();
}

// C2, the cold cache: the first ShaderPool::get of a fade variant the runtime compiler builds in
// the background finds it building, and only a later get makes its program. The builder holds it
// "building" (the hook AsyncCreateTest uses), so the first get cannot find it done. While held a
// level change snaps, whole; once it can build, the variant is asked for again and the next level
// change fades on it. Red control: asking for the variant once
TEST_F(LodFadeGpu, ALevelChangeSnapsUntilItsFadeVariantIsBuilt){
    JASPER_REQUIRE_GPU();
    std::atomic<bool> held{true};
    std::atomic<int> heldAsks{0};
    const uint64_t fadeBit = ShaderPool::getLodFadeProperty();
    ShaderPool::setShaderBuilder([&held, &heldAsks, fadeBit](ShaderKey key){
        const bool fadeProgram = ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH &&
                                 (ShaderPool::getPropertiesFromKey(key) & fadeBit);
        if (fadeProgram && held.load()){
            heldAsks.fetch_add(1);
            return ShaderBuildResult({}, ResourceLoadState::Loading);
        }
        return RuntimeShaderCompiler::request(key);
    });
    struct BuilderReset{ ~BuilderReset(){ ShaderPool::setShaderBuilder(nullptr); } } reset;

    ASSERT_NO_FATAL_FAILURE(build(false, false));
    MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    EXPECT_GT(heldAsks.load(), 0) << "the fade variant was never asked for (or was already built)";
    EXPECT_FALSE(mesh.lodFadeReady);
    const uint32_t steady = appliedPipeline();
    const Coverage coverage = levelCoverage();
    GpuEnvironment::drawFrames(2);
    ASSERT_EQ(sphere.getCurrentLod(), 0);

    sphere.setLodBias(biasCoarse);
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(sphere.getCurrentLod(), 1) << "the level changes at once";
    EXPECT_FALSE(mesh.lodFade.plan.fading()) << "a fade started with its variant still building";
    EXPECT_EQ(render().getLodStats().fadeDraws, 0u);
    EXPECT_EQ(appliedPipeline(), steady);
    const Holes holes = countHoles(readMeshLodTarget(), coverage);
    ASSERT_GT(holes.both, 1000u);
    EXPECT_EQ(holes.holes, 0u) << "pixels both levels cover that the snap left empty";

    held.store(false);
    ASSERT_TRUE(waitForFadeVariant()) << "the fade variant was never made once it could build";
    ASSERT_EQ(sphere.getCurrentLod(), 1);

    sphere.setLodBias(biasFine);
    GpuEnvironment::drawFrames(15);
    ASSERT_TRUE(mesh.lodFade.plan.fading()) << "the first level change after the build does not fade";
    EXPECT_NE(appliedPipeline(), steady) << "a fading draw uses the fade variant";
    EXPECT_EQ(render().getLodStats().fading, 1u);
    EXPECT_EQ(render().getLodStats().fadeDraws, 2u);
    EXPECT_NO_ENGINE_ERRORS();
}

namespace {

    // The first start of a game that compiles its shaders on several threads: every mesh shader is
    // held "building", a thread has nothing to do (or not), and the fade variants asked for are counted
    class LodFadeEarlyGpu : public LodFadeGpu {
    protected:
        std::atomic<bool> held{true};
        std::atomic<int> fadeAsks{0};

        void SetUp() override{
            LodFadeGpu::SetUp();
            // what other tests made would be there at once, whatever is held
            ShaderPool::clearUnused();
            const uint64_t fadeBit = ShaderPool::getLodFadeProperty();
            ShaderPool::setShaderBuilder([this, fadeBit](ShaderKey key){
                if (ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH){
                    if (ShaderPool::getPropertiesFromKey(key) & fadeBit)
                        fadeAsks.fetch_add(1);
                    if (held.load())
                        return ShaderBuildResult({}, ResourceLoadState::Loading);
                }
                return RuntimeShaderCompiler::request(key);
            });
            scene.setMeshLodCrossFade(true);
            sun.setType(LightType::DIRECTIONAL);
            sun.setShadows(false);
        }

        void TearDown() override{
            SystemRender::setIdleShaderCompilerForTesting(std::nullopt);
            ShaderPool::setShaderBuilder(nullptr);
            LodFadeGpu::TearDown();
        }

        // draws frames with the shaders held until the sphere's levels are known, then some more
        void drawWhileHeld(bool untilLevels){
            Submesh* submesh = &sphere.getComponent<MeshComponent>().submeshes[0];
            if (untilLevels){
                ASSERT_TRUE(GpuEnvironment::runFrames([submesh](){ return submesh->lodData != nullptr; }, 600)) << "no levels while the shaders build";
            }
            GpuEnvironment::drawFrames(5);
            ASSERT_FALSE(sphere.getComponent<MeshComponent>().loaded) << "the mesh's own shaders were not held";
        }
    };
}

// The fade variant of a large Lit takes as long to compile as the shader itself: with a compile
// thread free it starts beside it, not after it. Red control: asking for it only once the mesh draws
TEST_F(LodFadeEarlyGpu, AFreeCompilerStartsTheFadeVariantWhileTheMeshLoads){
    JASPER_REQUIRE_GPU();
    SystemRender::setIdleShaderCompilerForTesting(true);
    sphere.createSphere(1.5f, 48, 24);
    ASSERT_NO_FATAL_FAILURE(drawWhileHeld(true));
    EXPECT_GT(fadeAsks.load(), 0) << "the fade variant waits for the mesh's own shaders";

    held.store(false);
    ASSERT_TRUE(settle());
    ASSERT_TRUE(waitForFadeVariant()) << "the variant asked for early was never made";
    EXPECT_NO_ENGINE_ERRORS();
}

// Nor does a mesh that never fades cost a compile, or one be put before a shader that is waited for
TEST_F(LodFadeEarlyGpu, AMeshThatNeverFadesAsksForNoVariant){
    JASPER_REQUIRE_GPU();
    struct Case{ const char* name; bool idle, lods, crossFade, cube, levels; LodFadeMode mode; };
    const Case cases[] = {
        {"no compiler is free", false, true, true, false, false, LodFadeMode::CROSS_FADE},
        {"the scene has no mesh LODs", true, false, true, false, false, LodFadeMode::CROSS_FADE},
        {"the scene does not cross-fade", true, true, false, false, false, LodFadeMode::CROSS_FADE},
        {"the mesh snaps", true, true, true, false, false, LodFadeMode::NONE},
        {"a cube has no levels", true, true, true, true, true, LodFadeMode::CROSS_FADE},
    };
    for (const Case& c : cases){
        SCOPED_TRACE(c.name);
        SystemRender::setIdleShaderCompilerForTesting(c.idle);
        scene.setMeshLodEnabled(c.lods);
        scene.setMeshLodCrossFade(c.crossFade);
        sphere.setLodFadeMode(c.mode);
        if (c.cube)
            sphere.createBox(1.0f, 1.0f, 1.0f);
        else
            sphere.createSphere(1.5f, 48, 24);
        ASSERT_NO_FATAL_FAILURE(drawWhileHeld(c.levels));
        EXPECT_EQ(fadeAsks.load(), 0);
    }
}

namespace {

    // The LOD sphere drawn with forks of today's Lit: "shaders/fork" as fork_shader copies it, and
    // "shaders/moved" whose .vert moves the vertices, and "shaders/skinned/moved" with an edited copy
    // of an include
    class LodForkGpu : public LodFadeGpu {
    protected:
        static bool readFork(const std::string& path, std::string& content){
            const auto& library = ShaderVariantCompiler::getLibrarySources();
            const std::string name = path.substr(0, path.rfind('.'));
            if (name == "shaders/fork" || name == "shaders/moved" || name == "shaders/skinned/moved"){
                content = library.at("mesh" + path.substr(path.rfind('.')));
                if (path == "shaders/moved.vert"){
                    const size_t main = content.find("gl_Position = ");
                    content.insert(content.find(';', main) + 1, " gl_Position.x += 0.25 * gl_Position.w;");
                }
                return true;
            }
            if (name == "shaders/forkDepth"){
                content = library.at("depth" + path.substr(path.rfind('.')));
                return true;
            }
            if (path == "shaders/skinned/includes/skinning.glsl"){
                content = library.at("includes/skinning.glsl") + "\n// wider\n";
                return true;
            }
            return false;
        }

        void SetUp() override{
            LodFadeGpu::SetUp();
            ShaderManifests::setForkReader(readFork);
            ShaderManifests::clearForks();
        }

        void TearDown() override{
            ShaderManifests::setCookedVertexStages(std::nullopt);
            ShaderManifests::setForkReader(nullptr);
            ShaderManifests::clearForks();
            LodFadeGpu::TearDown();
        }

        // a frame's image and its passes (the shadow maps' too): what each drew
        struct Frame {
            int level = 0;
            std::vector<uint8_t> image;
            std::vector<std::tuple<std::string, uint32_t, uint64_t>> passes;   // label, draws, triangles
        };

        Frame frame(){
            Frame result;
            result.level = sphere.getCurrentLod();
            result.image = readMeshLodTarget();
            for (const PassRecord& pass : SystemRender::getPassList(SystemRender::FRAME_STATS_FRAME, false).passes){
                if (pass.executed)
                    result.passes.emplace_back(pass.label, pass.draws, pass.triangles);
            }
            return result;
        }

        // near (level 0), in the middle of the fade, and far (level 1)
        std::vector<Frame> draw(const std::string& shader){
            sphere.setCustomShader(shader);
            sphere.setLodBias(biasFine);
            EXPECT_TRUE(settle());
            EXPECT_TRUE(waitForFadeVariant()) << "'" << shader << "' never got its fade variant";
            GpuEnvironment::drawFrames(40);
            std::vector<Frame> frames = {frame()};
            sphere.setLodBias(biasCoarse);
            GpuEnvironment::drawFrames(15);
            frames.push_back(frame());
            GpuEnvironment::drawFrames(25);
            frames.push_back(frame());
            return frames;
        }
    };

}

// #1901: a fork that kept the engine's vertex shader draws the built-in Lit's levels, shadows and
// cross-fade: the same triangles, draws and image
TEST_F(LodForkGpu, AForkWithTheEnginesVertexShaderDrawsTheBuiltinsLevels){
    JASPER_REQUIRE_GPU();
    build(true);
    sun.setShadows(true);
    const std::vector<Frame> builtin = draw("");
    const std::vector<Frame> fork = draw("shaders/fork");
    EXPECT_EQ(builtin[0].level, 0);
    EXPECT_EQ(builtin[2].level, 1);
    EXPECT_NE(builtin[0].passes, builtin[2].passes) << "the levels draw as many triangles";
    for (size_t i = 0; i < builtin.size(); i++){
        EXPECT_EQ(fork[i].level, builtin[i].level) << i;
        EXPECT_EQ(fork[i].passes, builtin[i].passes) << i;
        ASSERT_EQ(fork[i].image.size(), builtin[i].image.size());
        int largest = 0;
        for (size_t p = 0; p < fork[i].image.size(); p++)
            largest = std::max(largest, std::abs((int)fork[i].image[p] - (int)builtin[i].image[p]));
        EXPECT_LE(largest, 1) << i;
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// a fork that may move the vertices, and one beside a Depth Shader, stay on level 0
TEST_F(LodForkGpu, AForkThatMayMoveTheVerticesHasNoLevels){
    JASPER_REQUIRE_GPU();
    build(true);
    const MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    const auto levels = [&](const std::string& shader, const std::string& depthShader){
        sphere.setCustomShader(shader);
        sphere.setCustomDepthShader(depthShader);
        sphere.setLodBias(biasCoarse);
        EXPECT_TRUE(settle());
        EXPECT_TRUE(settleLevels(600));
        GpuEnvironment::drawFrames(40);
        EXPECT_EQ(sphere.getCurrentLod(), mesh.numLods > 1 ? 1 : 0);
        return mesh.numLods;
    };
    EXPECT_GT(levels("shaders/fork", ""), 1u);
    EXPECT_EQ(levels("shaders/moved", ""), 1u) << "its .vert is edited";
    EXPECT_NE(RenderSystem::describeForkLimits(mesh, "").find("shaders/moved.vert is not the engine's"), std::string::npos)
        << RenderSystem::describeForkLimits(mesh, "");
    EXPECT_EQ(levels("shaders/skinned/moved", ""), 1u) << "an include it copied is edited";
    EXPECT_NE(RenderSystem::describeForkLimits(mesh, "").find("shaders/skinned/includes/skinning.glsl"), std::string::npos)
        << RenderSystem::describeForkLimits(mesh, "");
    EXPECT_GT(levels("shaders/fork", ""), 1u) << "the levels come back";
    EXPECT_EQ(RenderSystem::describeForkLimits(mesh, ""), "");
    EXPECT_EQ(levels("shaders/fork", "shaders/forkDepth"), 1u) << "a Depth Shader";
    EXPECT_NE(RenderSystem::describeForkLimits(mesh, "").find("Depth Shader"), std::string::npos);
}

// an exported game: the forks its export named have levels, another has none (an older game.json)
TEST_F(LodForkGpu, AGameDrawsTheLevelsItsExportAllowed){
    JASPER_REQUIRE_GPU();
    build(true);
    const MeshComponent& mesh = sphere.getComponent<MeshComponent>();
    const auto levels = [&](const std::map<std::string, ForkVertexStage>& cooked){
        ShaderManifests::setCookedVertexStages(cooked);
        sphere.setCustomShader("");
        EXPECT_TRUE(settle());
        sphere.setCustomShader("shaders/fork");
        EXPECT_TRUE(settle());
        EXPECT_TRUE(settleLevels(600));
        return mesh.numLods;
    };
    EXPECT_EQ(levels({}), 1u);
    ForkVertexStage engine;
    engine.engine = true;
    EXPECT_GT(levels({{"shaders/fork", engine}}), 1u);
    EXPECT_FALSE(mesh.lodFadeCapable) << "the export said no cross-fade";
    engine.lodFade = true;
    EXPECT_GT(levels({{"shaders/fork", engine}}), 1u);
    EXPECT_TRUE(mesh.lodFadeCapable);
}

}  // namespace MeshLodGpuTest_cpp
