// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T6 R25 (AC24): navigation collects level 0, whatever the volume draws

#include "VoxelTestSupport.h"

#include "Scene.h"
#include "component/NavMeshSurfaceComponent.h"
#include "component/Transform.h"
#include "component/VoxelVolumeComponent.h"
#include "navigation/NavTypes.h"
#include "object/navigation/NavMeshSurface.h"
#include "subsystem/NavigationSystem.h"
#include "subsystem/VoxelSystem.h"
#include "../ecs/EcsTestUtil.h"
#include "support/JobsTestUtil.h"

#include <gtest/gtest.h>

#include <chrono>
#include <span>
#include <thread>

namespace VoxelNavTest_cpp {

using namespace jasperengine;
using namespace voxeltest;

namespace {

    class VoxelNav : public ::testing::Test {
    protected:
        std::unique_ptr<Scene> scene;
        std::shared_ptr<VoxelSystem> system;
        std::shared_ptr<VoxelAsset> asset;

        void SetUp() override {
            scene = std::make_unique<Scene>();
            test::disableSubSystems(*scene);
            scene->getScheduler().setEnabled("VoxelSystem", true);
            system = scene->getSystem<VoxelSystem>();
        }
        void TearDown() override {
            system.reset();
            scene.reset();
            asset.reset();
        }
        Entity ground(const std::string& name, const Vector3& focusAt) {
            GeneratorDesc generator;
            generator.kind = "solid_ground";
            generator.height = 32.0;
            asset = VoxelAssets::create(name, desc(128, 64, 128, 3), generator, 1);
            const Entity focus = scene->createEntity();
            scene->addComponent<Transform>(focus, {});
            scene->getComponent<Transform>(focus).worldPosition = focusAt;
            const Entity entity = scene->createEntity();
            scene->addComponent<Transform>(entity, {});
            VoxelVolumeComponent component;
            component.volumeData.path = name;
            component.focus = focus;
            component.collision = false;
            scene->addComponent<VoxelVolumeComponent>(entity, component);
            scene->update(1.0 / 60.0);
            return entity;
        }
    };

}

TEST_F(VoxelNav, CollectsLevelZeroNotDrawn) {
    const AABB bounds(0.0f, 0.0f, 0.0f, 128.0f, 64.0f, 128.0f);
    std::vector<Vector3> nearVertices, farVertices;
    std::vector<uint32_t> nearIndices, farIndices;
    ground("mem://nav-near", Vector3(64.0f, 34.0f, 64.0f));
    system->finishPendingWork();
    system->appendNavTriangles(bounds, nearVertices, nearIndices);
    TearDown();
    SetUp();
    ground("mem://nav-far", Vector3(4.0f, 60.0f, 4.0f));
    system->finishPendingWork();
    system->appendNavTriangles(bounds, farVertices, farIndices);
    ASSERT_GT(nearIndices.size(), 0u);
    ASSERT_EQ(nearIndices.size(), farIndices.size());
    ASSERT_EQ(nearVertices.size(), farVertices.size());
    for (size_t i = 0; i < nearVertices.size(); i++) {
        EXPECT_EQ(nearVertices[i].x, farVertices[i].x);
        EXPECT_EQ(nearVertices[i].y, farVertices[i].y);
        EXPECT_EQ(nearVertices[i].z, farVertices[i].z);
    }
    // Level-0 cells: a triangle's edge is at most one voxel's diagonal
    for (size_t i = 0; i + 2 < nearIndices.size(); i += 3) {
        const Vector3 d = nearVertices[nearIndices[i]] - nearVertices[nearIndices[i + 1]];
        EXPECT_LE(d.length(), 1.8f);
    }
}

// R25: an edit reaches each surface once, though one of them bakes when it is due
TEST_F(VoxelNav, AnEditUpdatesEachSurfaceOnce) {
    if (jobs::system().isSingleThreaded()) return;
    const Entity volume = ground("mem://nav-edit", Vector3(64.0f, 34.0f, 64.0f));
    system->finishPendingWork();
    const std::shared_ptr<NavigationSystem> nav = scene->getSystem<NavigationSystem>();
    int completed[2] = {0, 0};
    Entity surfaces[2];
    for (int i = 0; i < 2; i++) {
        surfaces[i] = scene->createEntity();
        scene->addComponent<Transform>(surfaces[i], {});
        NavMeshSurfaceComponent surface;
        surface.overrideCellSize = surface.overrideTileSize = true;
        surface.cellSize = 0.5f;
        surface.tileSize = 32;
        surface.collectObjects = NavCollectObjects::VOLUME;
        surface.volumeCenter = Vector3(64.0f, 32.0f, 64.0f);
        surface.volumeSize = Vector3(40.0f, 20.0f, 40.0f);
        scene->addComponent<NavMeshSurfaceComponent>(surfaces[i], surface);
        ASSERT_TRUE(nav->bakeNow(surfaces[i], NavBakeMode::FULL).ok);
        scene->getComponent<NavMeshSurfaceComponent>(surfaces[i]).onBakeCompleted = [&completed, i](NavMeshSurface) { completed[i]++; };
    }
    nav::NavHit hit;
    ASSERT_TRUE(nav->samplePosition(Vector3(64.0f, 32.0f, 64.0f), 2.0f, hit));

    // the first surface's bake waits behind a job; the second bakes on the other lane
    {
        testsupport::SingleBackgroundSlot background;
        jobs::Event entered, release;
        jobs::Task<void> held = jobs::submit([&] {
            entered.set();
            release.wait();
        }, {jobs::Lane::Background, jobs::GateClass::Heavy, "hold-nav-tiles"});
        entered.wait();
        std::string error;
        nav->setBakeInBackground(true);
        ASSERT_TRUE(nav->bake(surfaces[0], NavBakeMode::FULL, error)) << error;
        nav->setBakeInBackground(false);

        const EditOp op = digOp(sphereShape(64.0, 32.0, 64.0, 6.0));
        ASSERT_TRUE(system->edit(volume, std::span<const EditOp>(&op, 1), EditOptions{}).ok);
        system->finishPendingWork();
        for (int tick = 0; tick < 200; tick++) {
            scene->update(0.1);
            nav->processBakes(0.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        EXPECT_EQ(completed[0], 0);
        EXPECT_EQ(completed[1], 1);
        release.set();
        held.wait();
    }
    for (int tick = 0; tick < 60 * 60 && completed[0] < 2; tick++) {
        scene->update(0.1);
        nav->processBakes(0.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int tick = 0; tick < 50; tick++) {
        scene->update(0.1);
        nav->processBakes(0.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(completed[0], 2) << "the bake that ran, and one for the edit";
    EXPECT_EQ(completed[1], 1);
    EXPECT_FALSE(nav->samplePosition(Vector3(64.0f, 32.0f, 64.0f), 2.0f, hit));
}

}  // namespace VoxelNavTest_cpp
