// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// World Marker (docs/specs/indicators-camera-avoidance-stick-response.md R8-R13, AC6, AC8): a UI
// scene's marker over a GameObject of a 3D gameplay scene. In view its pivot is on the target's
// screen point; off screen it clamps to the Safe Area's edge (or its ellipse) less Padding with the
// Arrow turned toward the target, a target behind the camera on its own side; Hide hides it; the
// distance fade drives a Canvas Group; Lifetime destroys it; a perspective UI scene warns once. Lua
// reads and writes it and spawns timed pings.

#include <gtest/gtest.h>

#include "Engine.h"
#include "Screen.h"
#include "Scene.h"
#include "component/CameraComponent.h"
#include "component/CanvasGroupComponent.h"
#include "component/RectTransformComponent.h"
#include "component/Transform.h"
#include "component/WorldMarkerComponent.h"
#include "manager/ObjectManager.h"
#include "object/ui/WorldMarker.h"
#include "script/LuaBinding.h"
#include "subsystem/UISystem.h"

#include "TestSystem.h"

#include "lua.hpp"
#include "LuaBridge.h"

#include <cmath>
#include <string>

namespace WorldMarkerTest_cpp {

using namespace jasperengine;

namespace {

    constexpr float MARKER_DT = 1.0f / 60.0f;

    class WorldMarkerTest : public ::testing::Test {
    protected:
        Scene world;
        Scene hud;
        Entity eye = NULL_ENTITY;
        Entity target = NULL_ENTITY;
        Entity marker = NULL_ENTITY;
        Entity arrow = NULL_ENTITY;
        int previousWidth = 0, previousHeight = 0;

        static Entity camera(Scene& scene, CameraType type, Vector3 position){
            const Entity entity = scene.createEntity();
            Transform transform;
            transform.position = position;
            scene.addComponent<Transform>(entity, transform);
            CameraComponent component;
            component.type = type;
            component.useTarget = false;
            scene.addComponent<CameraComponent>(entity, component);
            scene.setCamera(entity);
            scene.updateCameraSize();
            return entity;
        }

        static Entity element(Scene& scene, unsigned int size, Vector2 pivot, Entity parent = NULL_ENTITY){
            const Entity entity = scene.createEntity();
            scene.addComponent<Transform>(entity, Transform());
            RectTransformComponent layout;
            layout.width = size;
            layout.height = size;
            layout.pivot = pivot;
            scene.addComponent<RectTransformComponent>(entity, layout);
            if (parent != NULL_ENTITY) scene.addEntityChild(parent, entity, false);
            return entity;
        }

        void SetUp() override{
            previousWidth = Engine::getPreferredCanvasWidth();
            previousHeight = Engine::getPreferredCanvasHeight();
            test::TestSystem::get().setScreenSize(800, 600);
            Engine::setCanvasSize(800, 600);
            Engine::setScalingMode(Scaling::FITWIDTH);
            Engine::systemViewChanged();
            Screen::setPlatformSafeArea(EdgeInsets());
            // the gameplay scene (a perspective camera at z = 10 looking down -z) and its HUD
            Engine::setScene(&world);
            Engine::addSceneLayer(&hud);
            eye = camera(world, CameraType::CAMERA_PERSPECTIVE, Vector3(0, 0, 10));
            world.getComponent<CameraComponent>(eye).aspect = 800.0f / 600.0f;
            target = world.createEntity();
            world.addComponent<Transform>(target, Transform());
            camera(hud, CameraType::CAMERA_UI, Vector3(0, 0, 0));
            marker = element(hud, 48, Vector2(0.5f, 0.5f));
            arrow = element(hud, 24, Vector2(0.5f, 1.5f), marker);
            WorldMarkerComponent component;
            component.arrow = arrow;
            hud.addComponent<WorldMarkerComponent>(marker, component);
            WorldMarker(&hud, marker).setTarget(&world, target);
        }

        void TearDown() override{
            Engine::removeScene(&hud);
            Engine::removeScene(&world);
            Engine::setCanvasSize(previousWidth, previousHeight);
            Engine::systemViewChanged();
        }

        void step(float dt = MARKER_DT){
            hud.getSystem<UISystem>()->updateWorldMarkers(dt);
        }

        WorldMarkerComponent& state(){ return hud.getComponent<WorldMarkerComponent>(marker); }
        Transform& place(Entity entity){ return hud.getComponent<Transform>(entity); }
        void moveTarget(Vector3 position){
            world.getComponent<Transform>(target).position = position;
            world.getComponent<Transform>(target).needUpdate = true;
        }
    };

    // the direction the Arrow's art (its up) points on a UI camera's screen (y down)
    Vector2 arrowScreenDirection(const Quaternion& rotation){
        const Vector3 up = rotation * Vector3(0, -1, 0);
        return Vector2(up.x, up.y);
    }

}

TEST_F(WorldMarkerTest, FollowsTheTargetInView){
    step();
    EXPECT_TRUE(state().resolved);
    EXPECT_TRUE(state().onScreen);
    EXPECT_FALSE(state().clamped);
    EXPECT_NEAR(state().screenPosition.x, 400.0f, 0.05f);
    EXPECT_NEAR(state().screenPosition.y, 300.0f, 0.05f);
    EXPECT_NEAR(state().distance, 10.0f, 1e-3f);
    // the pivot (the middle of 48 x 48) on the point: the UI camera's world is canvas px, y down
    EXPECT_NEAR(place(marker).position.x, 400.0f - 24.0f, 0.05f);
    EXPECT_NEAR(place(marker).position.y, 300.0f - 24.0f, 0.05f);
    EXPECT_TRUE(place(marker).visible);
    EXPECT_FALSE(place(arrow).visible) << "the Arrow shows only while clamped";
    // the target's World Offset: above it, higher on the screen
    state().worldOffset = Vector3(0, 2, 0);
    step();
    EXPECT_LT(state().screenPosition.y, 300.0f - 1.0f);
}

TEST_F(WorldMarkerTest, ClampsToTheEdgeWithTheArrowAndBehindToItsSide){
    moveTarget(Vector3(1000, 0, 0));
    step();
    EXPECT_FALSE(state().onScreen);
    EXPECT_TRUE(state().clamped);
    // the right edge less 32 UI units of Padding, level with the centre
    EXPECT_NEAR(state().screenPosition.x, 800.0f - 32.0f, 0.05f);
    EXPECT_NEAR(state().screenPosition.y, 300.0f, 0.05f);
    EXPECT_NEAR(state().arrowAngle, 90.0f, 0.05f);
    EXPECT_TRUE(place(marker).visible);
    EXPECT_TRUE(place(arrow).visible);
    const Vector2 pointing = arrowScreenDirection(place(arrow).rotation);
    EXPECT_NEAR(pointing.x, 1.0f, 1e-3f) << "the Arrow points right";
    EXPECT_NEAR(pointing.y, 0.0f, 1e-3f);

    // behind the camera and to its left: the left edge, the Arrow pointing left
    moveTarget(Vector3(-5, 0, 30));
    step();
    EXPECT_TRUE(state().behind);
    EXPECT_TRUE(state().clamped);
    EXPECT_NEAR(state().screenPosition.x, 32.0f, 0.05f);
    EXPECT_NEAR(state().arrowAngle, 270.0f, 0.05f);
    EXPECT_NEAR(arrowScreenDirection(place(arrow).rotation).x, -1.0f, 1e-3f);

    // the Safe Area counts: a notch on the right moves the edge in
    Screen::setPlatformSafeArea(EdgeInsets(0, 0, 60, 0));
    moveTarget(Vector3(1000, 0, 0));
    step();
    EXPECT_NEAR(state().screenPosition.x, 800.0f - 60.0f - 32.0f, 0.5f);
    Screen::setPlatformSafeArea(EdgeInsets());

    // Clamp to Ellipse: up and to the right, on the ellipse inside the padded rectangle
    state().offscreen = WorldMarkerOffscreen::ClampToEllipse;
    moveTarget(Vector3(1000, 1000, 0));
    step();
    const float a = 400.0f - 32.0f, b = 300.0f - 32.0f;
    const float dx = state().screenPosition.x - 400.0f, dy = state().screenPosition.y - 300.0f;
    EXPECT_NEAR(dx * dx / (a * a) + dy * dy / (b * b), 1.0f, 1e-3f);
    EXPECT_GT(dx, 0.0f);
    EXPECT_LT(dy, 0.0f);
}

TEST_F(WorldMarkerTest, HideFadeAndLifetime){
    // a nameplate: hidden off screen, shown again in view
    state().offscreen = WorldMarkerOffscreen::Hide;
    moveTarget(Vector3(1000, 0, 0));
    step();
    EXPECT_FALSE(state().onScreen);
    EXPECT_FALSE(state().clamped);
    EXPECT_FALSE(place(marker).visible);
    moveTarget(Vector3(0, 0, 0));
    step();
    EXPECT_TRUE(place(marker).visible);

    // the distance fade: half way between 5 and 15 at 10, through a Canvas Group made for it
    state().fadeByDistance = true;
    state().fadeStart = 5.0f;
    state().fadeEnd = 15.0f;
    step();
    EXPECT_NEAR(state().alpha, 0.5f, 1e-3f);
    ASSERT_NE(hud.findComponent<CanvasGroupComponent>(marker), nullptr);
    EXPECT_NEAR(hud.getComponent<CanvasGroupComponent>(marker).alpha, 0.5f, 1e-3f);

    // a ping: destroyed once its Lifetime of game time is over
    state().lifetime = 0.5f;
    step(0.3f);
    EXPECT_FALSE(state().expired);
    step(0.3f);
    ASSERT_TRUE(state().expired);
    ObjectManager::update(0.0);
    EXPECT_FALSE(hud.isEntityCreated(marker));
}

TEST_F(WorldMarkerTest, APerspectiveSceneIsNotTheScreen){
    Scene perspective;
    camera(perspective, CameraType::CAMERA_PERSPECTIVE, Vector3(0, 0, 10));
    const Entity plate = element(perspective, 48, Vector2(0.5f, 0.5f));
    perspective.addComponent<WorldMarkerComponent>(plate, {});
    WorldMarker(&perspective, plate).setTarget(&world, target);
    test::TestSystem::get().clearLogs();
    perspective.getSystem<UISystem>()->updateWorldMarkers(MARKER_DT);
    perspective.getSystem<UISystem>()->updateWorldMarkers(MARKER_DT);
    EXPECT_EQ(test::TestSystem::get().countLogs(D_LOG_WARN, "perspective camera"), 1u);
    EXPECT_FALSE(perspective.getComponent<WorldMarkerComponent>(plate).resolved);
}

TEST_F(WorldMarkerTest, LuaFieldsStateAndSpawn){
    step();
    lua_State* L = LuaBinding::getLuaState();
    ASSERT_NE(L, nullptr);
    luabridge::setGlobal(L, &hud, "markerScene");
    luabridge::setGlobal(L, &world, "worldScene");
    lua_pushinteger(L, marker);
    lua_setglobal(L, "MARKER");
    lua_pushinteger(L, target);
    lua_setglobal(L, "TARGET");
    ASSERT_EQ(luaL_dostring(L, R"(
        local m = GameObject(markerScene, MARKER):getWorldMarker()
        assert(m ~= nil)
        assert(m.isOnScreen and not m.isClamped, "on screen")
        assert(math.abs(m.screenPosition.x - 400) < 0.1 and math.abs(m.distance - 10) < 0.01)
        assert(m.target ~= nil and m.target.entity == TARGET, "the target of the gameplay scene")
        assert(m.offscreen == "clamp_to_edge")
        m.offscreen = "clamp_to_ellipse"
        assert(m.offscreen == "clamp_to_ellipse")
        local ok, message = pcall(function() m.offscreen = "edge" end)
        assert(not ok and message:find('"hide", "clamp_to_edge" or "clamp_to_ellipse"'), message)
        m.padding = 10
        m.offscreen = "clamp_to_edge"
        -- a ping at a point of the gameplay world, from the marker as its template
        local ping = WorldMarker.spawn(GameObject(markerScene, MARKER), Vector3(1000, 0, 0), {lifetime = 2, scene = worldScene})
        assert(ping ~= nil and ping.entity ~= MARKER, "a copy")
        assert(ping.target == nil and ping.lifetime == 2 and ping.targetPoint.x == 1000)
        PING = ping.entity
        ok, message = pcall(WorldMarker.spawn, GameObject(markerScene, MARKER), 5)
        assert(not ok and message:find("the world point"), message)
    )"), LUA_OK) << lua_tostring(L, -1);
    step();
    lua_getglobal(L, "PING");
    const Entity ping = (Entity)lua_tointeger(L, -1);
    lua_pop(L, 1);
    ASSERT_TRUE(hud.isEntityCreated(ping));
    const WorldMarkerComponent& copy = hud.getComponent<WorldMarkerComponent>(ping);
    EXPECT_TRUE(copy.clamped);
    EXPECT_NEAR(copy.screenPosition.x, 800.0f - 10.0f, 0.05f);
    EXPECT_NE(copy.arrow, arrow) << "the copy turns its own Arrow";
    EXPECT_TRUE(hud.isEntityCreated(copy.arrow));
    ASSERT_EQ(luaL_dostring(L, "markerScene = nil; worldScene = nil; PING = nil"), LUA_OK);
}

}  // namespace WorldMarkerTest_cpp
