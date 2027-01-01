// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "GpuEnvironment.h"
#include "render/SystemRender.h"
#include "sokol/SokolPassRecorder.h"
#include "Engine.h"
#include "Scene.h"
#include "subsystem/RenderSystem.h"

#include "HeadlessContext.h"
#include "TestSystem.h"

#include "pool/ShaderPool.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

using namespace jasperengine;

namespace jasperengine::test {

namespace {
    bool engineInitialised = false;
    bool viewLoaded = false;
    bool failed = false;

    TestSystem* testSystem = nullptr;
    Framebuffer* framebuffer = nullptr;

    const int defaultWidth = 640;
    const int defaultHeight = 360;
}

void GpuEnvironment::initEngine(int argc, char** argv){
    if (engineInitialised)
        return;

    // owned by the engine for the whole process, like the platform backends' System
    testSystem = new TestSystem();
    testSystem->setScreenSize(defaultWidth, defaultHeight);
    Engine::systemInit(argc, argv, testSystem);
    Engine::setCanvasSize(defaultWidth, defaultHeight);
    Engine::setScalingMode(Scaling::FITWIDTH);

    engineInitialised = true;
}

bool GpuEnvironment::ensure(){
    if (viewLoaded)
        return true;
    if (failed || !engineInitialised)
        return false;

#if defined(JASPER_TEST_HAS_GPU)
    if (!HeadlessContext::create(defaultWidth, defaultHeight)){
        failed = true;
        return false;
    }

    // every scene draws into this target instead of a swapchain
    framebuffer = new Framebuffer();
    framebuffer->setWidth(testSystem->getScreenWidth());
    framebuffer->setHeight(testSystem->getScreenHeight());
    Engine::setFramebuffer(framebuffer);

    Engine::systemViewLoaded();
    Engine::systemViewChanged();

    // shaders compile on the calling thread, so a frame waits for them instead of skipping draws
    ShaderPool::setAsyncCompilation(false);

    viewLoaded = true;
    std::printf("[tests] headless %s device ready\n", HeadlessContext::getBackendName());
    return true;
#else
    std::fprintf(stderr, "GpuEnvironment: %s\n", unavailableReason());
    failed = true;
    return false;
#endif
}

bool GpuEnvironment::isReady(){
    return viewLoaded;
}

const char* GpuEnvironment::unavailableReason(){
#if defined(JASPER_TEST_HAS_GPU)
    if (!engineInitialised)
        return "the engine is not initialised (GpuEnvironment::initEngine)";
#if defined(__APPLE__)
    return "no headless GPU context (no Metal device)";
#else
    return "no headless GPU context (needs an X display: run under xvfb-run)";
#endif
#else
    return "this test binary has no headless GPU context: GPU suites run in the standalone engine tree on Linux and macOS";
#endif
}

void GpuEnvironment::setView(int screenWidth, int screenHeight, int canvasWidth, int canvasHeight, Scaling scaling){
    testSystem->setScreenSize(screenWidth, screenHeight);
    Engine::setCanvasSize(canvasWidth, canvasHeight);
    Engine::setScalingMode(scaling);
    // recomputes the canvas and view rect and resizes the target
    Engine::systemViewChanged();
}

void GpuEnvironment::resetView(){
    setView(defaultWidth, defaultHeight, defaultWidth, defaultHeight, Scaling::FITWIDTH);
}

void GpuViewReset::OnTestStart(const ::testing::TestInfo&){
    if (!viewLoaded)
        return;
    // most tests leave the view as they found it: the target is not resized for them
    if (testSystem->getScreenWidth() == defaultWidth && testSystem->getScreenHeight() == defaultHeight
        && Engine::getPreferredCanvasWidth() == defaultWidth && Engine::getPreferredCanvasHeight() == defaultHeight
        && Engine::getScalingMode() == Scaling::FITWIDTH && (int)framebuffer->getWidth() == defaultWidth
        && (int)framebuffer->getHeight() == defaultHeight)
        return;
    GpuEnvironment::resetView();
}

namespace {
    // a mesh's detail levels still being built (Mesh LOD is on in a new Scene): a frame drawn now
    // shows its finest level, and a later one its own
    bool meshLodsPending(){
        for (Scene* scene : Engine::getSceneLayers()){
            std::shared_ptr<RenderSystem> render = scene ? scene->getSystem<RenderSystem>() : nullptr;
            if (render && render->hasPendingMeshLods())
                return true;
        }
        return false;
    }
}

bool GpuEnvironment::runFrames(std::function<bool()> ready, int maxFrames){
    // frames of a small scene are short: variants compiled and created off the render thread
    // (spec S32) get a minute whatever the frame count, counted from the last one that finished
    // (llvmpipe through Vulkan took over a minute for 18 on a busy machine), ten at most
    using Clock = std::chrono::steady_clock;
    constexpr Clock::duration WITHOUT_PROGRESS = std::chrono::seconds(60);
    constexpr Clock::duration IN_ALL = std::chrono::minutes(10);
    const auto start = Clock::now();
    auto progress = start;
    uint64_t created = 0;
    for (int i = 1;; i++){
        Engine::systemDraw();
        const GpuCreationStats creation = SystemRender::getGpuCreationStats();
        if (creation.createdShaders + creation.createdPipelines + creation.warmDraws > created){
            created = creation.createdShaders + creation.createdPipelines + creation.warmDraws;
            progress = Clock::now();
        }
        // and nothing still being created off the render thread (spec S32): what is pending
        // is not drawn yet
        const bool creating = !SystemRender::isGpuCreationIdle();
        if ((!ready || ready()) && !creating && !meshLodsPending()){
            drawFrames(2);
            return true;
        }
        const Clock::duration waited = Clock::now() - progress;
        if ((creating || i >= maxFrames) && (waited >= WITHOUT_PROGRESS || Clock::now() - start >= IN_ALL))
            break;
        // Mesa's software Vulkan queue holds a lock for all it draws, and a creation takes the same one: frame
        // after frame, one waited over a minute. The longer it waits, the longer this pause, until the queue
        // runs empty. Where creation is synchronous nothing is pending, so nothing pauses
        if (creating)
            std::this_thread::sleep_for(std::min(waited / 2, WITHOUT_PROGRESS - waited));
    }
    // a caller's own assertion says which view; this says what it waited for
    const GpuCreationStats creation = SystemRender::getGpuCreationStats();
    const auto seconds = [](Clock::duration time){ return std::chrono::duration<double>(time).count(); };
    std::fprintf(stderr, "[gpu] runFrames gave up after %.0f s: ready() %s, %zu shaders, %zu pipelines and %zu warm draws pending, "
                         "%llu made, the last %.0f s ago%s\n",
                 seconds(Clock::now() - start), !ready || ready() ? "held" : "did not hold", creation.pendingShaders,
                 creation.pendingPipelines, creation.pendingWarmDraws, (unsigned long long)created,
                 seconds(Clock::now() - progress), meshLodsPending() ? ", mesh detail levels pending" : "");
    return false;
}

void GpuEnvironment::drawFrames(int count){
    for (int i = 0; i < count; i++){
        Engine::systemDraw();
    }
}

void GpuEnvironment::drawRecorderTurn(const std::function<void(int)>& beforeFrame){
    // the ring's and the one being recorded
    for (int i = 0; i < (int)SokolPassRecorder::COMMIT_RING + 1; i++){
        if (beforeFrame)
            beforeFrame(i);
        drawFrames(1);
    }
}

Framebuffer& GpuEnvironment::target(){
    return *framebuffer;
}

bool GpuEnvironment::isReferenceRenderer(){
#if defined(JASPER_TEST_HAS_GPU)
    const char* renderer = HeadlessContext::getRendererName();
    return !renderer || renderer[0] == '\0' || std::strstr(renderer, "llvmpipe") != nullptr;
#else
    return true;   // no device: nothing is compared
#endif
}

void GpuEnvironment::shutdown(){
    if (viewLoaded){
        Engine::systemViewDestroyed();
        viewLoaded = false;
    }
    if (engineInitialised){
        Engine::systemShutdown();
        Engine::setFramebuffer(nullptr);
    }
    delete framebuffer;
    framebuffer = nullptr;
#if defined(JASPER_TEST_HAS_GPU)
    HeadlessContext::destroy();
#endif
}

void GpuTestEnvironment::TearDown(){
    GpuEnvironment::shutdown();
}

}  // namespace jasperengine::test
