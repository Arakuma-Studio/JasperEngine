// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A steady drawn frame of a small 2D and a small 3D game allocates nothing on the main thread: what
// it works with every frame keeps its storage. A list built anew in a frame path shows up here first.

#include "Engine.h"
#include "Scene.h"
#include "component/Rigidbody2DComponent.h"
#include "component/RigidbodyComponent.h"
#include "component/Transform.h"
#include "component/VideoPlayerComponent.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Primitive.h"
#include "object/Sprite.h"
#include "object/VideoPlayer.h"
#include "object/ui/Button.h"
#include "object/ui/Image.h"
#include "object/ui/Text.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"

#include "GpuEnvironment.h"
#include "support/AllocationCounter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace FrameAllocationsGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    class FrameAllocationsGpu : public ::testing::Test {
    protected:
        // a physics step in every frame, however fast the machine draws
        void SetUp() override { Engine::setFixedDeltatime(1.0 / 60.0); }
        void TearDown() override {
            Engine::removeScene(&scene);
            Engine::setFixedDeltatime(0.0);
        }

        // the least of some frames: the monitors a few times a second and a container that grows
        // now and then are not what every frame costs
        uint64_t steadyFrame(const std::function<void(int)>& move){
            Scene* drawn = &scene;
            EXPECT_TRUE(GpuEnvironment::runFrames([drawn]{ return drawn->getSystem<RenderSystem>()->isAllLoaded(); }))
                << "the scene never finished loading";
            GpuEnvironment::drawRecorderTurn(move);
            uint64_t least = UINT64_MAX;
            for (int i = 0; i < 40; i++){
                move(i);
                testsupport::OwnAllocationCount allocations;   // not the driver's
                Engine::systemDraw();
                const uint64_t made = allocations.count();
                if (i >= 20)
                    least = std::min(least, made);
            }
            return testsupport::countsAllocations() ? least : 0;
        }

        Entity at(float x, float y){
            const Entity entity = scene.createEntity();
            Transform transform;
            transform.position = Vector3(x, y, 0.0f);
            scene.addComponent<Transform>(entity, transform);
            return entity;
        }

        Scene scene;
    };

}

TEST_F(FrameAllocationsGpu, ASteady3DFrameAllocatesNothing){
    JASPER_REQUIRE_GPU();
    Camera camera(&scene);
    camera.setPosition(0, 2, 10);
    camera.setTarget(0, 0, 0);
    camera.activate();
    Engine::setScene(&scene);
    Primitive ground(&scene), box(&scene), ball(&scene);
    ground.createPlane(20, 20);
    box.createBox(1, 1, 1);
    ball.createSphere(1);
    ball.setPosition(2, 1, 0);
    Light sun(&scene), lamp(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(0, -1, -1);
    sun.setShadows(true);
    lamp.setType(LightType::POINT);
    lamp.setPosition(0, 3, 2);
    lamp.setRange(10);
    lamp.setShadows(true);
    Text score(&scene);
    score.setText("Score 10");
    Button button(&scene);
    button.setSize(50, 20);
    auto body = [&](Entity entity, BodyType type, float width){
        RigidbodyComponent rigidbody;
        rigidbody.type = type;
        rigidbody.colliders.resize(1);
        rigidbody.colliders[0].type = Collider3DType::BOX;
        rigidbody.colliders[0].width = width;
        rigidbody.colliders[0].height = 1.0f;
        rigidbody.colliders[0].depth = width;
        scene.addComponent<RigidbodyComponent>(entity, rigidbody);
    };
    body(at(0.0f, -10.0f), BodyType::STATIC, 20.0f);
    for (int i = 0; i < 8; i++)
        body(at(i * 2.0f - 8.0f, -8.9f), BodyType::DYNAMIC, 1.0f);

    // the box and the camera move, so the shadows are drawn again every frame
    EXPECT_EQ(steadyFrame([&](int i){
        box.setPosition(-2.0f + 0.01f * i, 0.5f, 0.0f);
        camera.setPosition(0.01f * i, 2, 10);
    }), 0u);
}

TEST_F(FrameAllocationsGpu, ASteady2DFrameAllocatesNothing){
    JASPER_REQUIRE_GPU();
    std::vector<uint8_t> grey(16 * 16 * 4, 200);
    const TextureData texture(16, 16, 16 * 16 * 4, ColorFormat::RGBA, 4, (void*)grey.data());
    Camera camera(&scene);
    camera.setType(CameraType::CAMERA_UI);
    camera.activate();
    Engine::setScene(&scene);
    std::vector<std::unique_ptr<Sprite>> sprites;
    for (int i = 0; i < 6; i++){
        sprites.push_back(std::make_unique<Sprite>(&scene));
        sprites[i]->setTexture("frame-allocations|grey", texture);
        sprites[i]->setSize(16, 16);
        sprites[i]->setPosition(20.0f * i, 40.0f, 0.0f);
    }
    Image panel(&scene);
    panel.setTexture("frame-allocations|grey", texture);
    panel.setSize(48, 32);
    panel.setPatchMargin(4);
    Text score(&scene);
    score.setText("Score 10");
    auto body = [&](Entity entity, BodyType type, float radius){
        Rigidbody2DComponent rigidbody;
        rigidbody.type = type;
        rigidbody.colliders.resize(1);
        rigidbody.colliders[0].type = Collider2DType::CIRCLE;
        rigidbody.colliders[0].radius = radius;
        scene.addComponent<Rigidbody2DComponent>(entity, rigidbody);
    };
    body(at(0.0f, 0.0f), BodyType::STATIC, 30.0f);
    body(at(0.0f, 41.0f), BodyType::DYNAMIC, 10.0f);

    EXPECT_EQ(steadyFrame([&](int i){ sprites[0]->setPosition((float)i, 40.0f, 0.0f); }), 0u);
}

TEST_F(FrameAllocationsGpu, APlayingVideoPlayerAllocatesNothing){
    JASPER_REQUIRE_GPU();
    Camera camera(&scene);
    camera.activate();
    Engine::setScene(&scene);
    const Entity screen = at(0.0f, 0.0f);
    scene.addComponent<VideoPlayerComponent>(screen, {});
    VideoPlayer player(&scene, screen);
    player.setAudioOutputMode(VideoAudioOutputMode::NONE);
    player.setLooping(true);
    player.setClip(std::string(JASPER_TEST_REPO_DIR) + "/engine/tests/htmlui/fixtures/video/testcard-noaudio.webm");
    player.play();
    ASSERT_TRUE(GpuEnvironment::runFrames([&]{ return player.getFrame() > 0; })) << "the video never showed a frame";

    EXPECT_EQ(steadyFrame([](int){}), 0u);
    EXPECT_TRUE(player.isPlaying());
}

}
