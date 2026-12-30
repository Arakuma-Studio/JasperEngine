// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S26 R36 (AC20): the Scene view's workspace.yaml keys. An older entry loads with today's
// behaviour (the fly speed offset migrated), unknown keys survive a save, and GameObjects that
// are gone are not written back. A 2D view saved turned (Pixel Zoom moved its camera without what it
// looks at, #1763) opens straight, and a bookmark of such a view recalls straight.

#include "Workspace.h"
#include "sceneview/SceneViewController.h"
#include "sceneview/SceneViewState.h"
#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include "Scene.h"
#include "component/CameraComponent.h"
#include "object/Camera.h"
#include "render/SceneRender2D.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace SceneViewStateTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

TEST(Workspace, LoadsLegacyWithoutViewKeys) {
    // what an editor before S26 wrote: display settings and the editor camera (walkSpeed = the
    // offset from the default speed 10)
    const YAML::Node node = YAML::Load(
        "showGrid3D: false\n"
        "editorCamera:\n"
        "  type: perspective\n"
        "  position: [1, 2, 3]\n"
        "  target: [0, 0, 0]\n"
        "  yfov: 1.0471975512\n"
        "  nearClip: 0.5\n"
        "  farClip: 2000\n"
        "  walkSpeed: 5\n");
    const Workspace::SceneState state = Workspace::decodeSceneEntry(node);

    EXPECT_FLOAT_EQ(state.viewState.camera.speed, 15.0f) << "Camera Speed is 10 + the legacy offset";
    EXPECT_NEAR(state.viewState.camera.fieldOfView, 60.0f, 1e-3f);
    EXPECT_FLOAT_EQ(state.viewState.camera.nearClip, 0.5f);
    EXPECT_FLOAT_EQ(state.viewState.camera.farClip, 2000.0f);
    EXPECT_TRUE(state.viewState.camera.easing);
    EXPECT_TRUE(state.viewState.camera.acceleration);
    EXPECT_FALSE(state.editorCamera["walkSpeed"].IsDefined()) << "the offset is not read twice";
    EXPECT_TRUE(state.editorCamera["position"].IsDefined());

    // everything else as before S26
    EXPECT_EQ(state.viewState.layout, SceneViewLayout::SINGLE);
    EXPECT_FALSE(state.viewState.orthographic);
    EXPECT_EQ(state.viewState.layerFilter.visible, LAYER_MASK_EVERYTHING);
    EXPECT_EQ(state.viewState.layerFilter.pickable, LAYER_MASK_EVERYTHING);
    EXPECT_TRUE(state.viewState.hiddenEntities.empty());
    EXPECT_TRUE(state.viewState.measures.empty());
    for (const CameraBookmark& bookmark : state.viewState.bookmarks) {
        EXPECT_FALSE(bookmark.defined);
    }
    EXPECT_TRUE(!state.viewState.unknownKeys.IsMap() || state.viewState.unknownKeys.size() == 0)
        << "display settings and the editor camera are known keys: " << YAML::Dump(state.viewState.unknownKeys);
}

TEST(Workspace, PreservesUnknownKeys) {
    const YAML::Node node = YAML::Load(
        "futureFeature:\n"
        "  level: 3\n"
        "  names: [a, b]\n"
        "cameraSettings:\n"
        "  speed: 25\n"
        "  futureSetting: true\n");
    const Workspace::SceneState state = Workspace::decodeSceneEntry(node);
    EXPECT_FLOAT_EQ(state.viewState.camera.speed, 25.0f);

    YAML::Node out;
    SceneViewStateStream::encode(state.viewState, out);
    ASSERT_TRUE(out["futureFeature"].IsMap()) << YAML::Dump(out);
    EXPECT_EQ(out["futureFeature"]["level"].as<int>(), 3);
    EXPECT_EQ(out["futureFeature"]["names"][1].as<std::string>(), "b");
    EXPECT_FLOAT_EQ(out["cameraSettings"]["speed"].as<float>(), 25.0f);
}

TEST(Workspace, DropsDeadEntityIds) {
    editor::test::ensureEngine();
    Scene scene;
    const Entity alive = scene.createEntity();
    const Entity gone = scene.createEntity();
    scene.destroyEntity(gone);

    SceneProject sceneProject;
    sceneProject.scene = &scene;
    sceneProject.sceneType = SceneType::SCENE_3D;
    sceneProject.viewState.hiddenEntities = {alive, gone, 999999};
    sceneProject.viewState.pickLockedEntities = {gone};

    const YAML::Node node = Workspace::encodeSceneEntry(sceneProject);
    sceneProject.scene = nullptr;

    ASSERT_TRUE(node["hiddenEntities"].IsSequence()) << YAML::Dump(node);
    ASSERT_EQ(node["hiddenEntities"].size(), 1u);
    EXPECT_EQ(node["hiddenEntities"][0].as<Entity>(), alive);
    EXPECT_TRUE(!node["pickLockedEntities"].IsDefined() || node["pickLockedEntities"].size() == 0);
}

TEST(Workspace, RoundTripsViewState) {
    SceneViewState state;
    state.setLayout(SceneViewLayout::QUAD);
    state.activePane = 2;
    state.orthographic = true;
    state.orthoSize = 7.5f;
    state.panes[1].shading = PaneShading::SHADED_SHADOWS;
    state.panes[0].pose.position = Vector3(4, 5, 6);
    state.panes[0].posed = true;
    state.camera.fieldOfView = 45.0f;
    state.camera.easing = false;
    state.camera.speed = 3.5f;
    state.bookmarks[3].defined = true;
    state.bookmarks[3].name = "Gate";
    state.bookmarks[3].pose.position = Vector3(1, 2, 3);
    state.bookmarks[3].pose.orthographic = true;
    state.bookmarks[3].pose.orthoSize = 4.0f;
    state.measures.push_back({7, Vector3(0, 0, 0), Vector3(4, 0, 0)});
    state.nextMeasureId = 8;
    state.layerFilter.visible = 0xFFFFFFF0u;
    state.layerFilter.pickable = 0x0000000Fu;
    state.hiddenEntities = {3, 9};
    state.pickLockedEntities = {4};

    YAML::Node node;
    SceneViewStateStream::encode(state, node);
    const SceneViewState loaded = SceneViewStateStream::decode(YAML::Load(YAML::Dump(node)));

    EXPECT_EQ(loaded.layout, SceneViewLayout::QUAD);
    EXPECT_EQ(loaded.activePane, 2);
    EXPECT_TRUE(loaded.orthographic);
    EXPECT_FLOAT_EQ(loaded.orthoSize, 7.5f);
    EXPECT_EQ(loaded.panes[1].shading, PaneShading::SHADED_SHADOWS);
    EXPECT_EQ(loaded.panes[1].axis, SceneViewAxis::TOP);
    EXPECT_EQ(loaded.panes[2].axis, SceneViewAxis::FRONT);
    EXPECT_EQ(loaded.panes[3].axis, SceneViewAxis::RIGHT);
    EXPECT_TRUE(loaded.panes[0].posed) << "the free pane's pose is kept while another pane is active";
    EXPECT_FLOAT_EQ(loaded.panes[0].pose.position.y, 5.0f);
    EXPECT_FLOAT_EQ(loaded.camera.fieldOfView, 45.0f);
    EXPECT_FALSE(loaded.camera.easing);
    EXPECT_FLOAT_EQ(loaded.camera.speed, 3.5f);
    ASSERT_TRUE(loaded.bookmarks[3].defined);
    EXPECT_EQ(loaded.bookmarks[3].name, "Gate");
    EXPECT_FLOAT_EQ(loaded.bookmarks[3].pose.position.z, 3.0f);
    EXPECT_TRUE(loaded.bookmarks[3].pose.orthographic);
    EXPECT_FLOAT_EQ(loaded.bookmarks[3].pose.orthoSize, 4.0f);
    EXPECT_FALSE(loaded.bookmarks[2].defined);
    ASSERT_EQ(loaded.measures.size(), 1u);
    EXPECT_EQ(loaded.measures[0].id, 7u);
    EXPECT_FLOAT_EQ(loaded.measures[0].to.x, 4.0f);
    EXPECT_EQ(loaded.nextMeasureId, 8u);
    EXPECT_EQ(loaded.layerFilter.visible, 0xFFFFFFF0u);
    EXPECT_EQ(loaded.layerFilter.pickable, 0x0000000Fu);
    EXPECT_EQ(loaded.hiddenEntities, (std::set<Entity>{3, 9}));
    EXPECT_EQ(loaded.pickLockedEntities, (std::set<Entity>{4}));
}

// AC20: opening and saving a scene never touches its file (the view state is the workspace's)
TEST(Workspace, SceneFileBytesUnchanged) {
    editor::test::ensureEngine();
    const std::filesystem::path directory = editor::test::fixture("scenes");
    int checked = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() != ".scene") {
            continue;
        }
        editor::test::DecodedScene decoded = editor::test::decodeSceneFile(entry.path());
        ASSERT_TRUE(decoded.scene) << entry.path();
        // what the Scene view keeps for it, as a user would leave it
        decoded.scene->viewState.setLayout(SceneViewLayout::QUAD);
        decoded.scene->viewState.bookmarks[1].defined = true;
        decoded.scene->viewState.measures.push_back({1, Vector3(0, 0, 0), Vector3(1, 0, 0)});
        decoded.scene->viewState.hiddenEntities.insert(1);
        const std::string saved = editor::test::encodeSceneText(decoded);
        for (const char* key : {"cameraSettings", "bookmarks", "measures", "layerFilter", "hiddenEntities", "pickLockedEntities"}) {
            EXPECT_EQ(saved.find(std::string(key) + ":"), std::string::npos) << key << " written into " << entry.path();
        }
        editor::test::DecodedScene again = editor::test::decodeSceneText(saved, entry.path().filename().string());
        EXPECT_EQ(editor::test::encodeSceneText(again), saved) << entry.path() << ": a second save differs";
        checked++;
    }
    EXPECT_GT(checked, 0);
}

namespace {

    // the view looks straight at the scene plane, its corner at x, y and the plane inside its clips
    void expectStraight(const SceneProject& scene, float x, float y, const char* when) {
        const Camera* camera = scene.sceneRender->getCamera();
        const Vector3 position = camera->getPosition();
        const Vector3 target = camera->getTarget();
        EXPECT_FLOAT_EQ(position.x, x) << when;
        EXPECT_FLOAT_EQ(position.y, y) << when;
        EXPECT_FLOAT_EQ(target.x, position.x) << when << ": the view is turned";
        EXPECT_FLOAT_EQ(target.y, position.y) << when << ": the view is turned";
        EXPECT_GT(position.z, target.z) << when;
        EXPECT_LT(std::abs(position.z), camera->getFarClip()) << when << ": the scene plane is past the clip planes";
        EXPECT_FLOAT_EQ(camera->getUp().y, 1.0f) << when;
    }

}

TEST(Workspace, ATurned2DViewOpensStraight) {
    jasperengine::test::TestTempDir dir("turned-2d-view");
    std::filesystem::create_directories(Workspace::getUserDirectory(dir.path()));
    std::ofstream(dir.path() / "project.yaml") << "name: Turned\nscenes:\n  - filepath: Main.scene\n";
    std::ofstream(dir.path() / "Main.scene") << "id: 77\nname: Main\nsceneType: scene_2d\nscene:\n  backgroundColor: [0, 0, 0, 1]\nentities: []\n";
    // what a few wheel notches with Pixel Zoom saved: x, y off the target's, z slid along the tilt
    std::ofstream(Workspace::getUserDirectory(dir.path()) / "workspace.yaml") <<
        "scenes:\n"
        "  Main.scene:\n"
        "    cameraSettings:\n"
        "      easing: false\n"
        "    editorCamera:\n"
        "      type: ortho\n"
        "      position: [-3168, -1760, -12661]\n"
        "      target: [-3169.2, -1764.8, -12662]\n"
        "      up: [0, 1, 0]\n"
        "      nearClip: -10000\n"
        "      farClip: 10000\n"
        "      zoom: 8\n";

    Project project;
    editor::test::useProjectPaths(&project);
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir.path(), false));
    ASSERT_FALSE(project.getScenes().empty());
    SceneProject& scene = project.getScenes().front();
    ASSERT_TRUE(scene.sceneRender);
    ASSERT_EQ(scene.sceneType, SceneType::SCENE_2D);
    EXPECT_FLOAT_EQ(static_cast<SceneRender2D*>(scene.sceneRender)->getZoom(), 8.0f) << "the workspace entry was read";
    expectStraight(scene, -3168.0f, -1760.0f, "opened");

    SceneViewController view(&project);
    CameraBookmark& bookmark = scene.viewState.bookmarks[1];
    bookmark.defined = true;
    bookmark.pose.position = Vector3(40.0f, 24.0f, -12661.0f);
    bookmark.pose.target = Vector3(43.0f, 20.0f, -12662.0f);
    bookmark.pose.orthographic = true;
    bookmark.pose.orthoSize = 0.5f;
    std::string error;
    ASSERT_TRUE(view.recallBookmark(scene, 1, error)) << error;
    expectStraight(scene, 40.0f, 24.0f, "recalled");
    EXPECT_FLOAT_EQ(static_cast<SceneRender2D*>(scene.sceneRender)->getZoom(), 0.5f);

    editor::test::closeProject(project);
}

}  // namespace SceneViewStateTest_cpp
