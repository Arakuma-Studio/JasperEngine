// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// S94 F27, F28 (AC28): an orthographic camera's Orthographic Size centres its bounds, +-size up and
// down and +-size x aspect sideways, and follows each canvas (1920 x 1080, then 1080 x 1920) ahead
// of Auto Resize; 0 leaves the bounds to Auto Resize as before; a bound set by hand turns both off
// (Camera's setters, R46). Pixel Perfect precedence is CameraGpu's (it needs the renderer's frame).
//
// The display camera (no-camera spec): a scene without a camera of its own draws through its default
// camera, which draws no world; the editor's Game view switches to it and back without making it again.

#include "Scene.h"
#include "component/CameraComponent.h"
#include "object/Camera.h"
#include "subsystem/RenderSystem.h"

#include <gtest/gtest.h>

namespace CameraTest_cpp {

using namespace jasperengine;

namespace {

    class CameraTest : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};

        void SetUp() override{
            camera.setType(CameraType::CAMERA_ORTHO);
        }

        CameraComponent& component(){ return scene.getComponent<CameraComponent>(camera.getEntity()); }

        void canvas(float width, float height){
            scene.getSystem<RenderSystem>()->updateCameraSizeForCanvas(camera.getEntity(), width, height);
        }
    };

}

TEST_F(CameraTest, OrthographicSizeFollowsAspect){
    camera.setOrthographicSize(5.0f);
    canvas(1920.0f, 1080.0f);
    const CameraComponent& c = component();
    EXPECT_FLOAT_EQ(c.topClip, 5.0f);
    EXPECT_FLOAT_EQ(c.bottomClip, -5.0f);
    EXPECT_FLOAT_EQ(c.rightClip, 5.0f * 1920.0f / 1080.0f);
    EXPECT_FLOAT_EQ(c.leftClip, -5.0f * 1920.0f / 1080.0f);
    EXPECT_TRUE(c.needUpdate);

    canvas(1080.0f, 1920.0f);
    EXPECT_FLOAT_EQ(c.topClip, 5.0f);
    EXPECT_FLOAT_EQ(c.rightClip, 5.0f * 1080.0f / 1920.0f);
    EXPECT_FLOAT_EQ(c.leftClip, -5.0f * 1080.0f / 1920.0f);

    // without Auto Resize too: the Size follows the aspect, as Unity's
    camera.setAutoResize(false);
    canvas(1000.0f, 500.0f);
    EXPECT_FLOAT_EQ(c.rightClip, 10.0f);
    EXPECT_FLOAT_EQ(c.topClip, 5.0f);

    // off: Auto Resize's pixel bounds of before
    camera.setAutoResize(true);
    camera.setOrthographicSize(0.0f);
    canvas(320.0f, 180.0f);
    EXPECT_FLOAT_EQ(c.leftClip, 0.0f);
    EXPECT_FLOAT_EQ(c.rightClip, 320.0f);
    EXPECT_FLOAT_EQ(c.topClip, 180.0f);
}

// a perspective or UI camera keeps its bounds: the Size is an orthographic camera's
TEST_F(CameraTest, OrthographicSizeIsOrthographicOnly){
    camera.setType(CameraType::CAMERA_UI);
    camera.setOrthographicSize(5.0f);
    canvas(320.0f, 180.0f);
    EXPECT_FLOAT_EQ(component().rightClip, 320.0f);
    EXPECT_FLOAT_EQ(component().topClip, 180.0f);
}

// R46: a bound set by hand stays (Auto Resize and the Size go off), a negative Size is refused
TEST_F(CameraTest, ClipSetterTurnsSizeAndAutoResizeOff){
    camera.setOrthographicSize(5.0f);
    canvas(200.0f, 100.0f);
    camera.setTopClip(3.0f);
    EXPECT_FLOAT_EQ(camera.getOrthographicSize(), 0.0f);
    EXPECT_FALSE(camera.isAutoResize());
    canvas(100.0f, 200.0f);
    EXPECT_FLOAT_EQ(component().topClip, 3.0f);
    EXPECT_FLOAT_EQ(component().rightClip, 10.0f);

    camera.setOrthographicSize(-1.0f);
    EXPECT_FLOAT_EQ(camera.getOrthographicSize(), 0.0f);
}

TEST(DisplayCamera, OwnCameraElseTheDefaultWhichDrawsNoWorld){
    Scene scene;
    const Entity fallback = scene.resolveDisplayCamera(NULL_ENTITY);
    ASSERT_NE(fallback, NULL_ENTITY);
    EXPECT_TRUE(scene.isDefaultCamera(fallback));
    EXPECT_FALSE(scene.drawsWorldThrough(fallback));
    EXPECT_EQ(scene.getComponent<CameraComponent>(fallback).type, CameraType::CAMERA_UI);
    EXPECT_EQ(scene.resolveDisplayCamera(NULL_ENTITY), fallback) << "made once";
    EXPECT_EQ(scene.getCamera(), NULL_ENTITY) << "resolving does not set the scene's camera";

    Camera own(&scene);
    EXPECT_EQ(scene.resolveDisplayCamera(own.getEntity()), own.getEntity());
    EXPECT_TRUE(scene.drawsWorldThrough(own.getEntity()));
    EXPECT_TRUE(scene.drawsWorldThrough(NULL_ENTITY)) << "a view's own camera";
    const Entity plain = scene.createEntity();
    EXPECT_EQ(scene.resolveDisplayCamera(plain), fallback) << "a GameObject without a Camera is none";

    // a view alternating between the default camera and its own keeps it
    scene.switchCamera(fallback);
    scene.switchCamera(own.getEntity());
    EXPECT_TRUE(scene.isEntityCreated(fallback));
    EXPECT_EQ(scene.resolveDisplayCamera(NULL_ENTITY), fallback);
    // a game setting a camera of its own frees it, as before
    scene.setCamera(fallback);
    EXPECT_EQ(scene.getCamera(), fallback);
    scene.setCamera(own.getEntity());
    EXPECT_FALSE(scene.isEntityCreated(fallback));
    EXPECT_FALSE(scene.isDefaultCamera(fallback));
}

// A camera that is off (its component disabled, or its GameObject inactive) renders nothing: the
// display falls back to the default camera, the scene keeps its camera (scripts turn it on again)
TEST(DisplayCamera, ACameraThatIsOffLeavesTheDisplayToTheDefaultCamera){
    Scene scene;
    Camera own(&scene);
    scene.setCamera(own.getEntity());
    EXPECT_EQ(scene.getDisplayCamera(), own.getEntity());
    EXPECT_TRUE(own.isRendering());

    own.setEnabled(false);
    EXPECT_FALSE(scene.drawsWorldThrough(own.getEntity()));
    EXPECT_FALSE(own.isRendering());
    const Entity display = scene.getDisplayCamera();
    EXPECT_TRUE(scene.isDefaultCamera(display)) << "the default camera draws the display";
    EXPECT_EQ(scene.getCamera(), own.getEntity()) << "the scene keeps its camera";

    own.setEnabled(true);
    EXPECT_EQ(scene.getDisplayCamera(), own.getEntity());
    own.setActive(false);
    EXPECT_TRUE(scene.isDefaultCamera(scene.getDisplayCamera())) << "an inactive GameObject's camera renders nothing";
    own.setActive(true);
    EXPECT_EQ(scene.getDisplayCamera(), own.getEntity());
}

}  // namespace CameraTest_cpp
