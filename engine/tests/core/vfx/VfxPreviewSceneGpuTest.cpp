// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Visual Effect preview's private scene (editor/vfx/VfxPreviewScene.h, docs/specs/
// VFX-visual-effects.md D11, R43, AC29, AC30) on the headless device, with the reference blast: a
// frame seeked to again gives the same bytes; the blast covers pixels while it is live and none
// before its impact; drawn on black and on white without its Screen layers, its alpha is zero in
// the corners and not zero over the effect; and the engine's scenes and screen pass are untouched
// while it draws its own flash. The editor's renderer (VfxPreviewRender.cpp) composes these draws;
// what it adds (Project, undo) is the MCP suite's (test_vfx.py).

#include "../../../../editor/vfx/VfxPreviewMath.h"
#include "../../../../editor/vfx/VfxPreviewScene.h"

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "subsystem/RenderSystem.h"
#include "vfx/VfxCodec.h"
#include "vfx/VfxEvaluator.h"
#include "vfx/VfxInstance.h"
#include "vfx/VfxRender.h"

#include "GpuEnvironment.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace VfxPreviewSceneGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor::vfxedit;
using namespace jasperengine::test;
namespace fs = std::filesystem;

namespace {

    // editor/render/RenderUtil.h's VFX_PREVIEW_VIEW_ID
    constexpr uint32_t PREVIEW_VIEW = 8;
    constexpr int SIZE = 96;

    std::shared_ptr<vfx::VfxEffectAsset> blastEffect(){
        const fs::path path = fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/vfx/reference_blast.vfx";
        std::ifstream in(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        vfx::VfxDocument document;
        std::vector<vfx::Issue> issues;
        EXPECT_TRUE(vfx::VfxCodec::read(text, document, issues)) << path;
        return vfx::VfxEffectAsset::fromDocument(document);
    }

    // the blast framed once from its whole run, from the front
    void stageBlast(VfxPreviewScene& scene){
        std::shared_ptr<vfx::VfxEffectAsset> effect = blastEffect();
        ASSERT_TRUE(effect);
        scene.setEffect(effect);
        vfx::EvalContext base;
        base.seed = effect->compiled().seed;
        scene.setCamera(vfxFrameBounds(vfx::boundsOverRun(effect->compiled(), 33, &base), "front", 1.0f));
    }

    // the draw once everything it draws is ready (shaders, pipelines, patterns), an engine
    // frame between the tries as the editor's frames would be
    bool drawReady(VfxPreviewScene& scene, VfxSceneBackground background, VfxPixels& out){
        scene.setBackground(background);
        std::string waiting;
        for (int attempt = 0; attempt < 600; attempt++){
            if (scene.draw(SIZE, SIZE, &out, waiting) == VfxPreviewScene::Status::Done)
                return true;
            GpuEnvironment::drawFrames(1);
        }
        ADD_FAILURE() << "still waiting for " << waiting;
        return false;
    }

    class VfxPreviewSceneGpu : public ::testing::Test {
    protected:
        void SetUp() override{
            VfxPreviewScene::setInEditorFrame(true);
            // what an earlier test's frames submitted lasts until a frame updates
            vfx::ScreenCollector::instance().clear();
        }

        void TearDown() override{
            VfxPreviewScene::setInEditorFrame(false);
            vfx::ScreenCollector::instance().clear();
        }
    };

}

// AC29: the same document, seed and time give the same bytes, also after the scene went elsewhere
TEST_F(VfxPreviewSceneGpu, TheSameFrameGivesTheSameBytes){
    JASPER_REQUIRE_GPU();
    VfxPreviewScene scene(PREVIEW_VIEW);
    stageBlast(scene);
    scene.seek(0.3);
    VfxPixels first;
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, first));
    scene.seek(1.2);
    VfxPixels other;
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, other));
    scene.seek(0.3);
    VfxPixels again;
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, again));
    EXPECT_EQ(vfxPixelHash(first), vfxPixelHash(again));
    EXPECT_NE(vfxPixelHash(first), vfxPixelHash(other)) << "another time is another frame";
}

// R95: the stats a filmstrip reports: the blast covers pixels while it is live, none before its impact
TEST_F(VfxPreviewSceneGpu, TheBlastCoversPixelsWhileLive){
    JASPER_REQUIRE_GPU();
    VfxPreviewScene scene(PREVIEW_VIEW);
    stageBlast(scene);
    scene.seek(0.3);
    VfxPixels black, white;
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, black));
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::White, white));
    const VfxPixelMeasure live = vfxMeasurePixels(black, white);
    EXPECT_GT(live.coveragePixels, 0u);
    EXPECT_FALSE(live.empty);
    EXPECT_GT(live.maxLuma, 0.0f);
    ASSERT_NE(scene.frame(), nullptr);
    EXPECT_GT(scene.frame()->totals.liveLayers, 0u);

    // every layer starts at the impact (0.1 s)
    scene.seek(0.05);
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, black));
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::White, white));
    EXPECT_EQ(vfxMeasurePixels(black, white).coveragePixels, 0u);
}

// R43, R45: a capture's alpha, from the draws on black and on white without the Screen layers:
// nothing in the corners, something over the effect
TEST_F(VfxPreviewSceneGpu, AlphaIsZeroOutsideTheEffectAndNotInside){
    JASPER_REQUIRE_GPU();
    VfxPreviewScene scene(PREVIEW_VIEW);
    stageBlast(scene);
    scene.setScreenEffects(false);
    // the sparks fly past the run's bounds (which hold their emitter's point only): the corners
    // are the surfaces' to keep clear
    const int32_t sparks = scene.getEffect()->compiled().findLayer("sparks");
    ASSERT_GE(sparks, 0);
    scene.setLayerHidden((uint32_t)sparks, true);
    scene.seek(0.3);
    VfxPixels black, white;
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, black));
    ASSERT_TRUE(drawReady(scene, VfxSceneBackground::White, white));
    for (const int corner : {0, 1, 2, 3}){
        const int x = (corner & 1) ? SIZE - 1 : 0;
        const int y = (corner & 2) ? SIZE - 1 : 0;
        EXPECT_FALSE(vfxPixelDrawn(black.at(x, y), white.at(x, y))) << "corner " << corner;
        EXPECT_EQ(vfxCoverageAlpha(black.at(x, y), white.at(x, y)), 0) << "corner " << corner;
    }
    int drawn = 0;
    for (int y = 0; y < SIZE; y++){
        for (int x = 0; x < SIZE; x++)
            drawn += vfxPixelDrawn(black.at(x, y), white.at(x, y)) ? 1 : 0;
    }
    EXPECT_GT(drawn, 0) << "the blast's rings and spikes are over the middle";
}

// AC30: the preview reads and writes nothing of the engine's scenes: a live scene keeps its queue
// slot empty, the scene list is the same, and the preview's flash (the blast's Hit at 0.2 s)
// never reaches the screen pass the game's main camera draws
TEST_F(VfxPreviewSceneGpu, LeavesTheEngineScenesAlone){
    JASPER_REQUIRE_GPU();
    Scene live;
    Camera camera(&live);
    camera.activate();
    Engine::setScene(&live);
    const std::vector<Scene*> before = Engine::getScenesSnapshot();
    {
        VfxPreviewScene scene(PREVIEW_VIEW);
        stageBlast(scene);
        scene.seek(0.2);
        VfxPixels black, white;
        ASSERT_TRUE(drawReady(scene, VfxSceneBackground::Black, black));
        ASSERT_TRUE(drawReady(scene, VfxSceneBackground::White, white));
        // the flash is in the preview's own frame: every pixel is lit
        EXPECT_EQ(vfxMeasurePixels(black, white).coveragePixels, (uint64_t)SIZE * SIZE);
        EXPECT_EQ(vfx::ScreenCollector::instance().getFlash(), nullptr);
        EXPECT_FALSE(vfx::ScreenCollector::instance().anyLive());
        EXPECT_EQ(live.getSystem<RenderSystem>()->getVfxQueueSource(), nullptr);
        EXPECT_EQ(Engine::getScenesSnapshot(), before);
    }
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(live.getSystem<RenderSystem>()->getVfxScreenDraws(), 0u);
    Engine::removeScene(&live);
}

}
