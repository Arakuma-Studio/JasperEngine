// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The ground drawn is the ground the height map holds, on every device. A GLES3 or WebGL2 device that
// cannot filter 32-bit floats got the heights as half floats, which step by 1/2048 of Max Height in the
// upper half of the range: terraces, and a ground up to 1/4096 of Max Height off its collision. Its
// vertex shader reads the exact heights and interpolates them itself (RenderFeatures::unfilteredHeights).
// Such a device for real: MESA_EXTENSION_OVERRIDE in docs/testing.md, "Unit tests".

#include "TerrainGpuFixture.h"

#include "LogCapture.h"
#include "sokol/SokolSystem.h"

namespace TerrainHeightsGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // (the simulated device ends with the test, whatever ends it)
    struct UnfilteredHeights {
        explicit UnfilteredHeights(bool simulate){ SokolSystem::simulateUnfilteredHeights(simulate); }
        ~UnfilteredHeights(){ SokolSystem::simulateUnfilteredHeights(false); }
    };

    // what the frame shows of the terrain: each reads the heights in another shader
    enum class Pass { Lit, Shadows, AmbientOcclusion, Normals };

    class TerrainHeightsGpu : public TerrainGpuFixture {
    protected:
        static constexpr float MAX_HEIGHT = 2000.0f;   // a half float steps by 1 m up there
        static constexpr unsigned HIGH = 58982;        // 0.9 of the range

        // hills of 4 m from `base` of the map's 65535 steps up, moved so that they stand at the same
        // place whatever the base: near 0 a half float is exact enough to be the reference
        void makeHills(unsigned base){
            terrain = std::make_unique<Terrain>(&scene);
            terrain->setSize(TERRAIN_SIZE);
            terrain->setMaxHeight(MAX_HEIGHT);
            terrain->setColor(0.8f, 0.8f, 0.8f);
            terrain->setPosition(0.0f, -MAX_HEIGHT * static_cast<float>(base) / 65535.0f, 0.0f);
            std::vector<unsigned char> pixels(static_cast<size_t>(HEIGHT_RESOLUTION) * HEIGHT_RESOLUTION * 2);
            for (int j = 0; j < HEIGHT_RESOLUTION; j++){
                for (int i = 0; i < HEIGHT_RESOLUTION; i++){
                    const unsigned q = base + static_cast<unsigned>(std::lround(66.0 * (2.0 + std::sin(i * 0.11) + std::cos(j * 0.09))));
                    const size_t at = (static_cast<size_t>(j) * HEIGHT_RESOLUTION + i) * 2;
                    pixels[at] = static_cast<unsigned char>(q & 0xFF);
                    pixels[at + 1] = static_cast<unsigned char>(q >> 8);
                }
            }
            memory.push_back(std::move(pixels));
            const std::vector<unsigned char>& kept = memory.back();
            component().heightMap.setData(poolId("height-" + std::to_string(poolIds.size())),
                                          TextureData(HEIGHT_RESOLUTION, HEIGHT_RESOLUTION, static_cast<unsigned int>(kept.size()), ColorFormat::RED16, 1,
                                                      const_cast<unsigned char*>(kept.data())));
            component().heightMap.setReleaseDataAfterLoad(false);
        }

        std::vector<uint8_t> frameOf(unsigned base, Pass pass){
            camera.setPosition(0.0f, 20.0f, 60.0f);
            camera.setTarget(0.0f, 2.0f, 10.0f);
            sun.setDirection(-1.0f, -0.35f, -0.4f);
            sun.setShadows(pass == Pass::Shadows);
            scene.setSSAOEnabled(pass == Pass::AmbientOcclusion);
            scene.setSSAODebug(pass == Pass::AmbientOcclusion);
            scene.setSSREnabled(pass == Pass::Normals);
            scene.setSSRDebugMode(pass == Pass::Normals ? 5 : 0);
            terrain.reset();
            makeHills(base);
            EXPECT_TRUE(render());
            std::vector<uint8_t> frame;
            EXPECT_TRUE(readFrame(frame));
            return frame;
        }

        static double difference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
            if (a.size() != b.size() || a.empty())
                return 255.0;
            double sum = 0.0;
            for (size_t i = 0; i < a.size(); i++) sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
            return sum / static_cast<double>(a.size() / 4 * 3);
        }
    };

}

TEST_F(TerrainHeightsGpu, HighGroundIsAsSmoothAsLowGround){
    JASPER_REQUIRE_GPU();
    const std::pair<Pass, const char*> passes[] = {
        {Pass::Lit, "lit"}, {Pass::Shadows, "shadows"}, {Pass::AmbientOcclusion, "ambient occlusion"}, {Pass::Normals, "normals"}};
    for (const auto& [pass, name] : passes){
        std::vector<uint8_t> device;
        for (const bool simulate : {false, true}){
            SCOPED_TRACE(std::string(name) + (simulate ? ", a device that cannot filter heights" : ", this device"));
            const UnfilteredHeights unfiltered(simulate);
            const std::vector<uint8_t> low = frameOf(0, pass);
            const std::vector<uint8_t> high = frameOf(HIGH, pass);
            const double off = difference(high, low);
            std::printf("[gpu] %s%s: high ground differs from low by %.3f\n", name, simulate ? " (simulated)" : "", off);
            const std::string file = getOutputDirectory() + "/terrain_heights_" + std::to_string(static_cast<int>(pass)) + (simulate ? "_simulated" : "");
            writePng(file + "_low.png", low, FRAME_WIDTH, FRAME_HEIGHT);
            writePng(file + "_high.png", high, FRAME_WIDTH, FRAME_HEIGHT);
            EXPECT_LT(off, 0.5) << "the same hills, drawn from the upper part of the height range";
            if (simulate){
                EXPECT_LT(difference(high, device), 0.5) << "the shader's interpolation is the sampler's";
            }
            device = high;
        }
    }
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace TerrainHeightsGpuTest_cpp
