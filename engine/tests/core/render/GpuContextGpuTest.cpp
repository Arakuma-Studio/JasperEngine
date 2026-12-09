// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A view loss (an Android window or EGL context, a lost WebGL context) ends sokol and starts it
// again: its pools restart, and each slot's generation counter with them, so an object of the new
// context can get the very id an object of the lost one had. A wrapper still holding the old id
// (a scene kept off the engine at the loss, a script's texture) must not take the new object for
// its own: not created, and its destroy leaves the new object alone (#347).

#include "Engine.h"
#include "Scene.h"
#include "component/PointsComponent.h"
#include "object/Camera.h"
#include "object/Points.h"
#include "object/Primitive.h"
#include "render/BufferRender.h"
#include "render/FramebufferRender.h"
#include "render/SystemRender.h"
#include "render/TextureRender.h"
#include "subsystem/RenderSystem.h"

#include "GpuEnvironment.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

namespace GpuContextGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    void loseTheView(){
        Engine::systemViewDestroyed();
        Engine::systemViewLoaded();
        Engine::systemViewChanged();
    }

    // Makes objects of the current context until one gets `id`: sokol hands a pool's free slots out
    // last-freed first, and each make of a slot raises its generation, so objects in other slots are
    // kept and the one in the old id's slot is made again until its generation reaches the old one.
    // The kept ones are returned with the match last (none when the pool never gave the id).
    template <typename T>
    std::vector<std::unique_ptr<T>> makeUntilId(uint32_t id, const std::function<bool(T&)>& make,
                                                const std::function<uint32_t(T&)>& idOf, const std::function<void(T&)>& destroy){
        std::vector<std::unique_ptr<T>> kept;
        const uint32_t slot = id & 0xFFFFu;
        for (int attempt = 0; attempt < 200000; attempt++){
            auto object = std::make_unique<T>();
            if (!make(*object))
                break;
            const uint32_t made = idOf(*object);
            if (made == id){
                kept.push_back(std::move(object));
                return kept;
            }
            if ((made & 0xFFFFu) == slot){
                // past the old generation: the id cannot come back
                if ((made >> 16) > (id >> 16))
                    break;
                destroy(*object);
            }else{
                kept.push_back(std::move(object));
            }
        }
        for (auto& object : kept)
            destroy(*object);
        kept.clear();
        return kept;
    }


    bool makeBuffer(BufferRender& buffer){
        std::vector<uint8_t> bytes(256, 7);
        return buffer.createBuffer((unsigned int)bytes.size(), bytes.data(), BufferType::VERTEX_BUFFER, BufferUsage::IMMUTABLE);
    }

    bool makeTexture(TextureRender& texture){
        uint8_t pixel[4] = {200, 40, 30, 255};
        void* data[1] = {pixel};
        size_t size[1] = {sizeof(pixel)};
        return texture.createTexture("GpuContextGpu|texture", 1, 1, ColorFormat::RGBA, TextureType::TEXTURE_2D, 1, data, size,
                                     TextureFilter::NEAREST, TextureFilter::NEAREST, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE);
    }

}

TEST(GpuContextGpu, ABufferOfTheLostContextIsNotTheNewOneWithItsId){
    JASPER_REQUIRE_GPU();
    BufferRender old;
    ASSERT_TRUE(makeBuffer(old));
    ASSERT_TRUE(old.isCreated());
    const uint32_t id = old.backend.get().id;

    loseTheView();
    auto made = makeUntilId<BufferRender>(id, makeBuffer, [](BufferRender& b){ return b.backend.get().id; },
                                          [](BufferRender& b){ b.destroyBuffer(); });
    ASSERT_FALSE(made.empty()) << "no buffer of the new context got the old id " << id;
    BufferRender& fresh = *made.back();
    ASSERT_EQ(fresh.backend.get().id, id);

    EXPECT_FALSE(old.isCreated()) << "a buffer of the lost context took the new buffer with its id for its own";
    old.destroyBuffer();
    EXPECT_TRUE(fresh.isCreated()) << "destroying a buffer of the lost context destroyed the new buffer with its id";

    for (auto& buffer : made)
        buffer->destroyBuffer();
}

TEST(GpuContextGpu, ATextureOfTheLostContextIsNotTheNewOneWithItsId){
    JASPER_REQUIRE_GPU();
    TextureRender old;
    ASSERT_TRUE(makeTexture(old));
    SystemRender::commitQueue();
    SystemRender::executeQueue();
    ASSERT_TRUE(old.isCreated());
    const uint32_t id = old.backend.get().id;

    loseTheView();
    auto made = makeUntilId<TextureRender>(id, makeTexture, [](TextureRender& t){ return t.backend.get().id; },
                                           [](TextureRender& t){ t.destroyTexture(); });
    ASSERT_FALSE(made.empty()) << "no texture of the new context got the old id " << id;
    TextureRender& fresh = *made.back();
    ASSERT_EQ(fresh.backend.get().id, id);

    EXPECT_FALSE(old.isCreated()) << "a texture of the lost context took the new texture with its id for its own";
    old.destroyTexture();
    EXPECT_TRUE(fresh.isCreated()) << "destroying a texture of the lost context destroyed the new texture with its id";

    for (auto& texture : made)
        texture->destroyTexture();
}

// a render target's images (a post-process target, a shadow map, a script's Render Texture)
TEST(GpuContextGpu, AFramebufferOfTheLostContextLeavesTheNewImageWithItsIdAlone){
    JASPER_REQUIRE_GPU();
    FramebufferRender old;
    ASSERT_TRUE(old.createFramebuffer(TextureType::TEXTURE_2D, 8, 8, TextureFilter::NEAREST, TextureFilter::NEAREST,
                                      TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE, false));
    ASSERT_TRUE(old.isCreated());
    const uint32_t id = old.getColorTexture().backend.get().id;

    loseTheView();
    auto made = makeUntilId<TextureRender>(id, makeTexture, [](TextureRender& t){ return t.backend.get().id; },
                                           [](TextureRender& t){ t.destroyTexture(); });
    ASSERT_FALSE(made.empty()) << "no image of the new context got the old target's id " << id;
    TextureRender& fresh = *made.back();
    ASSERT_EQ(fresh.backend.get().id, id);

    EXPECT_FALSE(old.isCreated()) << "a target of the lost context counts as created";
    old.destroyFramebuffer();
    EXPECT_TRUE(fresh.isCreated()) << "destroying a target of the lost context destroyed the new image with its id";

    for (auto& texture : made)
        texture->destroyTexture();
}

// A scene a script or a transition keeps off the engine when the view goes, destroyed later (a
// scene change, Stop): its teardown must not destroy what the new context gave its old ids
TEST(GpuContextGpu, ASceneKeptOffTheEngineAcrossAViewLossDestroysNothingOfTheNewContext){
    JASPER_REQUIRE_GPU();
    auto kept = std::make_unique<Scene>();
    uint32_t id = 0;
    {
        Camera camera(kept.get());
        camera.setPosition(0.0f, 0.0f, 4.0f);
        camera.setTarget(0.0f, 0.0f, 0.0f);
        camera.activate();
        Points points(kept.get());
        points.addPoint(Vector3(0.0f, 0.0f, 0.0f), Vector4(1.0f, 0.5f, 0.2f, 1.0f), 1.0f);
        Engine::setScene(kept.get());
        Scene* current = kept.get();
        ASSERT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
        GpuEnvironment::drawFrames(2);
        // (its points buffer is its own: dynamic, never shared)
        id = points.getComponent<PointsComponent>().buffer.getRender()->backend.get().id;
        ASSERT_NE(id, 0u);
        Engine::removeScene(kept.get());
        // the entities stay with the scene
        camera.setEntityOwned(false);
        points.setEntityOwned(false);
    }

    loseTheView();
    auto made = makeUntilId<BufferRender>(id, makeBuffer, [](BufferRender& b){ return b.backend.get().id; },
                                          [](BufferRender& b){ b.destroyBuffer(); });
    ASSERT_FALSE(made.empty()) << "no buffer of the new context got the old id " << id;
    BufferRender& fresh = *made.back();

    kept.reset();
    EXPECT_TRUE(fresh.isCreated()) << "the teardown of a scene kept across the view loss destroyed a buffer of the new context";

    for (auto& buffer : made)
        buffer->destroyBuffer();
}

// What a handle fetch costs (opt-in: --gtest_also_run_disabled_tests): the handles a draw's
// bindings take (SokolObject), fetched 20 million times, and the frames of 1,500 boxes drawn one
// draw each (GPU Instancing off)
TEST(GpuContextGpu, DISABLED_BenchHandleFetch){
    JASPER_REQUIRE_GPU();
    BufferRender buffer;
    ASSERT_TRUE(makeBuffer(buffer));
    TextureRender texture;
    ASSERT_TRUE(makeTexture(texture));
    uint64_t sum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10000000; i++){
        sum += buffer.backend.get().id;
        sum += texture.backend.getView().id;
    }
    const double fetchNs = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / 20000000.0;

    Engine::setGpuInstancingEnabled(false);
    Scene scene;
    Camera camera(&scene);
    camera.setType(CameraType::CAMERA_PERSPECTIVE);
    camera.setPosition(0.0f, 0.0f, 40.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    std::vector<std::unique_ptr<Primitive>> boxes;
    for (int i = 0; i < 1500; i++){
        boxes.push_back(std::make_unique<Primitive>(&scene));
        boxes.back()->createBox(0.3f, 0.3f, 0.3f);
        boxes.back()->setReceiveLights(false);
        boxes.back()->setPosition(-15.0f + 0.6f * (float)(i % 50), -9.0f + 0.6f * (float)(i / 50), 0.0f);
    }
    Engine::setScene(&scene);
    Scene* current = &scene;
    ASSERT_TRUE(GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }, 600));
    GpuEnvironment::drawFrames(10);
    const auto frames = std::chrono::steady_clock::now();
    GpuEnvironment::drawFrames(200);
    const double frameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frames).count() / 200.0;
    std::printf("[bench] handle fetch %.2f ns, frame of 1500 draws %.3f ms (checksum %llu)\n", fetchNs, frameMs, (unsigned long long)(sum & 1));
    Engine::removeScene(&scene);
    boxes.clear();
    Engine::setGpuInstancingEnabled(true);
    buffer.destroyBuffer();
    texture.destroyTexture();
}

} // namespace GpuContextGpuTest_cpp
