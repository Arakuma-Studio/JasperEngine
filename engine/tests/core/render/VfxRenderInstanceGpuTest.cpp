// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A Visual Effect instance drawn by RenderSystem (engine/core/vfx/VfxInstance.h;
// docs/specs/VFX-visual-effects.md R11, R19, R37, R50, AC7, AC22, AC26, AC54) on the headless
// device, through a test VfxQueueSource that updates the instance once a frame: the reference
// slash and blast at three times each against goldens, a Particles layer's Path shape drawing
// along its path, an Occluder hiding a Ribbon, the Baked quad matching the Live frame, one draw
// per layer of each kind, a Lettering layer whose title has no bake rendering in Realtime at two
// animation times (R16, Risk 5), and a video Media card showing the frame of its time, frame-exact
// on a fixed time step (R20, R49). The built-in patterns are stood in for by a generated tileable
// noise under their paths. Named to run after VfxRenderGpuTest.cpp, whose first test needs no
// Visual Effect variant requested before it in the process. Goldens: glcore, matched on Vulkan.

#include "Engine.h"
#include "Scene.h"
#include "object/Camera.h"
#include "subsystem/RenderSystem.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"
#include "vfx/VfxCodec.h"
#include "vfx/VfxEffectAsset.h"
#include "vfx/VfxInstance.h"
#include "vfx/VfxLayerFields.h"
#include "vfx/VfxRandom.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace VfxRenderInstanceGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;
namespace fs = std::filesystem;

namespace {

    constexpr int VIEW = 128;

    // the owner of one instance: updated once a frame when RenderSystem first asks for the
    // items, at a fixed time (a scrub), its queue item while it has something to draw
    class InstanceSource : public vfx::VfxQueueSource {
    public:
        std::unique_ptr<vfx::VfxInstance> instance = vfx::VfxInstance::create();
        vfx::VfxUpdate step;
        double time = 0.0;
        bool show = true;

        const std::vector<vfx::VfxQueueItem>& vfxQueueItems() const override{
            const uint64_t frame = Engine::getFrameIndex();
            if (frame != updatedFrame){
                updatedFrame = frame;
                items.clear();
                if (show){
                    instance->setTime(time);
                    instance->update(step);
                    if (instance->hasDraws()){
                        vfx::VfxQueueItem item;
                        instance->fillQueueItem(item);
                        items.push_back(item);
                    }
                }
            }
            return items;
        }

    private:
        mutable std::vector<vfx::VfxQueueItem> items;
        mutable uint64_t updatedFrame = UINT64_MAX;
    };

    std::vector<uint8_t> readTarget(){
        Framebuffer& target = GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
        return rgba;
    }

    // a pixel at world (x, y) of the orthographic view: one unit a pixel, centred on the origin
    const uint8_t* pixelAt(const std::vector<uint8_t>& rgba, float x, float y){
        const int column = std::min(std::max((int)std::floor(x + VIEW * 0.5f), 0), VIEW - 1);
        const int row = std::min(std::max((int)std::floor(VIEW * 0.5f - y), 0), VIEW - 1);
        return &rgba[((size_t)row * VIEW + (size_t)column) * 4];
    }

    vfx::VfxDocument readFixture(const char* file){
        const fs::path path = fs::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/vfx" / file;
        std::ifstream in(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        vfx::VfxDocument doc;
        std::vector<vfx::Issue> issues;
        EXPECT_TRUE(vfx::VfxCodec::read(text, doc, issues)) << file;
        return doc;
    }

    vfx::Layer makeLayer(const std::string& id, vfx::LayerType type, int order){
        vfx::Layer layer;
        layer.id = id;
        layer.name = id;
        layer.type = type;
        layer.order = order;
        layer.duration = vfx::layerDefaultDuration(type);
        return layer;
    }

    void set(vfx::Layer& layer, const char* key, const vfx::Value& value){
        const vfx::FieldSetResult result = vfx::setValue(layer, key, value);
        ASSERT_TRUE(result.ok) << key << ": " << result.error;
    }

    vfx::Path linePath(const Vector3& a, const Vector3& b){
        vfx::Path path;
        path.spline.setType(spline::SplineType::Linear);
        std::vector<spline::SplineKnot> knots(2);
        knots[0].position = a;
        knots[1].position = b;
        path.spline.setKnots(knots);
        return path;
    }

    Gradient solid(float r, float g, float b){
        Gradient gradient;
        gradient.colorKeys = {GradientColorKey{0.0f, Vector3(r, g, b)}, GradientColorKey{1.0f, Vector3(r, g, b)}};
        return gradient;
    }

    Curve flatCurve(){
        Curve curve;
        curve.addKey(0.0f, 1.0f);
        curve.addKey(1.0f, 1.0f);
        return curve;
    }

    // a surface showing its gradient whole: no pattern, nothing eroded, no boost, no core
    void solidSurface(vfx::Layer& layer, const Gradient& gradient){
        set(layer, "pattern", vfx::tokenValue("none"));
        set(layer, "cutoff", vfx::numberValue(0.0f));
        set(layer, "fill", vfx::numberValue(1.0f));
        set(layer, "edgeBoost", vfx::numberValue(0.0f));
        set(layer, "core", vfx::numberValue(0.0f));
        set(layer, "intensity", vfx::numberValue(1.0f));
        set(layer, "additive", vfx::numberValue(0.0f));
        set(layer, "gradientSource", vfx::tokenValue("life"));
        set(layer, "gradient", vfx::gradientValue(gradient));
    }

    // a tileable value noise (an 8 x 8 lattice, bilinear) for a built-in pattern's path
    std::vector<uint8_t> noisePixels(uint32_t seed){
        const int size = 64;
        const int cells = 8;
        std::vector<uint8_t> pixels((size_t)size * size);
        for (int y = 0; y < size; y++){
            for (int x = 0; x < size; x++){
                const float fx = (float)x * cells / size;
                const float fy = (float)y * cells / size;
                const int ix = (int)fx;
                const int iy = (int)fy;
                const float tx = fx - (float)ix;
                const float ty = fy - (float)iy;
                auto at = [&](int cx, int cy){
                    return vfx::hashFloat(seed, 0u, (uint32_t)((cy % cells) * cells + (cx % cells)), 0u);
                };
                const float top = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * tx;
                const float bottom = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * tx;
                pixels[(size_t)y * size + (size_t)x] = (uint8_t)std::lround((top + (bottom - top) * ty) * 255.0f);
            }
        }
        return pixels;
    }

    // Frames until the view shows a picture other than `before` and holds it for a few frames: a
    // Realtime title's render and a decoded video frame land frames after they are asked for.
    // Empty when none did within the time a title render may take on a software device.
    std::vector<uint8_t> vfxMediaSettledAfter(const std::vector<uint8_t>& before){
        std::vector<uint8_t> last;
        int same = 0;
        const auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < std::chrono::minutes(3)){
            GpuEnvironment::drawFrames(1);
            std::vector<uint8_t> now = readTarget();
            if (now == before){
                same = 0;
                last.clear();
                continue;
            }
            same = now == last ? same + 1 : 0;
            last = std::move(now);
            if (same >= 3)
                return last;
        }
        return std::vector<uint8_t>();
    }

    size_t vfxMediaLitPixels(const std::vector<uint8_t>& rgba){
        size_t lit = 0;
        for (size_t i = 0; i < rgba.size(); i += 4){
            if (rgba[i] > 60)
                lit++;
        }
        return lit;
    }

    class VfxInstanceGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        InstanceSource source;
        std::vector<std::vector<uint8_t>> patternPixels;

        void SetUp() override{
            GpuEnvironment::setView(VIEW, VIEW, VIEW, VIEW, Scaling::STRETCH);
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            ortho();
            camera.activate();
            Engine::setScene(&scene);
            vfx::ScreenCollector::instance().clear();
            // the built-in patterns the effects name, generated here (the editor's job in a project)
            const char* names[] = {"clouds", "flames"};
            for (uint32_t i = 0; i < 2; i++){
                patternPixels.push_back(noisePixels(i + 1));
                std::vector<uint8_t>& pixels = patternPixels.back();
                const std::string id = std::string("vfx-test-pattern-") + names[i];
                vfx::PatternCache::put(vfx::builtinPatternPath(names[i]),
                                       Texture(id, TextureData(64, 64, (unsigned int)pixels.size(), ColorFormat::RED, 1, pixels.data())));
            }
        }

        void TearDown() override{
            renderSystem()->setVfxQueueSource(nullptr);
            source.instance.reset();
            vfx::ScreenCollector::instance().clear();
            vfx::PatternCache::clear();
            Engine::removeScene(&scene);
            GpuEnvironment::resetView();
        }

        RenderSystem* renderSystem(){
            return scene.getSystem<RenderSystem>().get();
        }

        // one world unit is one pixel, looking down -Z
        void ortho(){
            camera.setType(CameraType::CAMERA_ORTHO);
            camera.setOrtho(-64.0f, 64.0f, -64.0f, 64.0f, 1.0f, 300.0f);
            camera.setPosition(0.0f, 0.0f, 100.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            aimStep(Vector3(0.0f, 0.0f, 100.0f), Vector3(0.0f, 0.0f, 0.0f));
        }

        // a perspective view of an effect at its preview distance
        void perspective(const Vector3& eye, const Vector3& target){
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setNearClip(0.1f);
            camera.setFarClip(100.0f);
            camera.setPosition(eye.x, eye.y, eye.z);
            camera.setTarget(target.x, target.y, target.z);
            aimStep(eye, target);
        }

        void aimStep(const Vector3& eye, const Vector3& target){
            const Vector3 d = target - eye;
            const Vector3 forward = d * (1.0f / std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z));
            Vector3 right(forward.y * 0.0f - forward.z * 1.0f, forward.z * 0.0f - forward.x * 0.0f, forward.x * 1.0f - forward.y * 0.0f);
            right = right * (1.0f / std::sqrt(right.x * right.x + right.y * right.y + right.z * right.z));
            const Vector3 up(right.y * forward.z - right.z * forward.y, right.z * forward.x - right.x * forward.z, right.x * forward.y - right.y * forward.x);
            source.step.cameraPosition = eye;
            source.step.cameraForward = forward;
            source.step.cameraRight = right;
            source.step.cameraUp = up;
            source.step.viewportAspect = 1.0f;
        }

        void play(const vfx::VfxDocument& doc, double time){
            source.instance->setEffect(vfx::VfxEffectAsset::fromDocument(doc));
            source.instance->setSeed(1);
            source.time = time;
            source.show = true;
            renderSystem()->setVfxQueueSource(&source);
        }

        // frames until everything loaded and the frame's draws held for a few frames, at least `least`
        bool settle(uint32_t least){
            uint32_t last = UINT32_MAX;
            int steady = 0;
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current, least, &last, &steady](){
                const uint32_t draws = Engine::getFrameStats().drawCalls;
                steady = draws == last ? steady + 1 : 0;
                last = draws;
                return current->getSystem<RenderSystem>()->isAllLoaded() && draws >= least && steady >= 3;
            }, 600);
        }

        // the frame's draws with the instance away
        uint32_t baselineDraws(){
            source.show = false;
            renderSystem()->setVfxQueueSource(&source);
            EXPECT_TRUE(settle(0));
            GpuEnvironment::drawFrames(1);
            return Engine::getFrameStats().drawCalls;
        }
    };

}

// AC7, D16: the reference slash and blast at their start, peak and fade, through a perspective
// camera at their preview framing (their spark layers too)
TEST_F(VfxInstanceGpu, ReferenceEffectsAtThreeTimes){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    struct Case {
        const char* file;
        const char* name;
        Vector3 eye;
        Vector3 target;
        double times[3];
    };
    const Case cases[] = {
        {"reference_slash.vfx", "slash", Vector3(1.6f, 6.3f, 6.0f), Vector3(0.0f, 1.1f, 0.0f), {0.18, 0.36, 0.72}},
        {"reference_blast.vfx", "blast", Vector3(4.8f, 5.2f, 8.7f), Vector3(0.0f, 1.4f, 0.0f), {0.16, 0.4, 0.9}},
    };
    for (const Case& c : cases){
        SCOPED_TRACE(c.file);
        perspective(c.eye, c.target);
        play(readFixture(c.file), c.times[0]);
        for (int i = 0; i < 3; i++){
            source.time = c.times[i];
            ASSERT_TRUE(settle(1));
            EXPECT_TRUE(source.instance->hasDraws());
            EXPECT_GOLDEN(std::string("vfx_instance_") + c.name + "_" + std::to_string(i));
        }
    }
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// R11: a Particles layer whose emitter has the Path shape emits along the layer's path, bound
// into the emitter's space by the instance
TEST_F(VfxInstanceGpu, PathShapeDrawsAlongThePath){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    vfx::VfxDocument doc;
    doc.duration = 4.0f;
    doc.paths.set("line", linePath(Vector3(-40.0f, 0.0f, 0.0f), Vector3(40.0f, 0.0f, 0.0f)));
    vfx::Layer sparks = makeLayer("p", vfx::LayerType::Particles, 0);
    sparks.start.seconds = 0.0f;
    sparks.hasDuration = false;
    sparks.inlineEmitter = vfx::Json::parse(R"({"version": 1, "duration": 1, "looping": true, "simulationMode": "analytic",
        "maxParticles": 1024, "modules": [
          {"type": "main", "startLifetime": 5, "startSpeed": 0, "startSize": 3, "startColor": [1, 1, 1, 1]},
          {"type": "emission", "rateOverTime": 400},
          {"type": "shape", "shape": "path"},
          {"type": "renderer", "renderMode": "billboard", "blend": "additive"}
        ]})");
    set(sparks, "path", vfx::tokenValue("line"));
    doc.layers.set("p", sparks);

    const uint32_t baseline = baselineDraws();
    play(doc, 2.0);
    ASSERT_TRUE(settle(baseline + 1));
    EXPECT_GT(source.instance->particleCount(), 300u);
    const std::vector<uint8_t> rgba = readTarget();
    size_t onPath = 0;
    size_t offPath = 0;
    float left = 100.0f;
    float right = -100.0f;
    for (int y = -60; y <= 60; y++){
        for (int x = -60; x <= 60; x++){
            if (pixelAt(rgba, (float)x + 0.5f, (float)y + 0.5f)[0] < 60)
                continue;
            if (std::abs(y) <= 4){
                onPath++;
                left = std::min(left, (float)x);
                right = std::max(right, (float)x);
            }else if (std::abs(y) > 8){
                offPath++;
            }
        }
    }
    EXPECT_GT(onPath, 150u) << "the particles lie along the path";
    EXPECT_EQ(offPath, 0u) << "and nowhere else";
    EXPECT_LT(left, -30.0f) << "from its start";
    EXPECT_GT(right, 30.0f) << "to its end";
    EXPECT_GOLDEN("vfx_instance_path_shape");
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// R19, AC22: an Occluder drawn first hides the part of the instance's Ribbon behind it
TEST_F(VfxInstanceGpu, OccluderHidesARibbon){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    vfx::VfxDocument doc;
    doc.duration = 1.0f;
    doc.paths.set("line", linePath(Vector3(-50.0f, 0.0f, 0.0f), Vector3(50.0f, 0.0f, 0.0f)));
    vfx::Layer ribbon = makeLayer("r", vfx::LayerType::Ribbon, 1);
    ribbon.start.seconds = 0.0f;
    ribbon.duration = 1.0f;
    ribbon.hasPlacement = true;
    ribbon.placement.path = "line";
    set(ribbon, "mode", vfx::tokenValue("full"));
    set(ribbon, "width", vfx::numberValue(30.0f));
    set(ribbon, "widthCurve", vfx::curveValue(flatCurve()));
    set(ribbon, "tailErode", vfx::numberValue(0.0f));
    set(ribbon, "edgePower", vfx::numberValue(8.0f));
    set(ribbon, "segments", vfx::numberValue(16.0f));
    solidSurface(ribbon, solid(1.0f, 0.0f, 0.0f));
    doc.layers.set("r", ribbon);
    vfx::Layer occluder = makeLayer("o", vfx::LayerType::Occluder, 0);
    occluder.start.seconds = 0.0f;
    occluder.duration = 1.0f;
    occluder.hasPlacement = true;
    // the left half of the view, in front of the ribbon
    occluder.placement.position = Vector3(-32.0f, -64.0f, 10.0f);
    set(occluder, "shape", vfx::tokenValue("wall"));
    set(occluder, "size", vfx::vector3Value(Vector3(64.0f, 128.0f, 1.0f)));
    doc.layers.set("o", occluder);

    const uint32_t baseline = baselineDraws();
    play(doc, 0.5);
    ASSERT_TRUE(settle(baseline + 2));
    const std::vector<uint8_t> rgba = readTarget();
    EXPECT_LT(pixelAt(rgba, -20.0f, 0.0f)[0], 10) << "hidden behind the occluder";
    EXPECT_GT(pixelAt(rgba, 20.0f, 0.0f)[0], 150) << "drawn beside it";
    EXPECT_LT(pixelAt(rgba, 20.0f, 30.0f)[0], 10) << "nothing past its width";
    EXPECT_GOLDEN("vfx_instance_occluder_ribbon");
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// R37, AC26: the Baked mode's one camera-facing quad of a sheet frame matches the Live frame it
// was taken from (a synthetic sheet: the Live frame itself, one frame, one cell)
TEST_F(VfxInstanceGpu, BakedMatchesLive){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    vfx::VfxDocument doc;
    doc.duration = 1.0f;
    vfx::Layer disc = makeLayer("d", vfx::LayerType::Mesh, 0);
    disc.start.seconds = 0.0f;
    disc.duration = 1.0f;
    disc.hasPlacement = true;
    // the floor disc turned to face the camera
    disc.placement.rotation = Vector3(90.0f, 0.0f, 0.0f);
    set(disc, "shape", vfx::tokenValue("disc"));
    set(disc, "size", vfx::vector3Value(Vector3(40.0f, 40.0f, 40.0f)));
    set(disc, "fadeStart", vfx::numberValue(0.0f));
    set(disc, "fadeEnd", vfx::numberValue(0.0f));
    set(disc, "visibilityCurve", vfx::curveValue(flatCurve()));
    set(disc, "sizeCurve", vfx::curveValue(flatCurve()));
    solidSurface(disc, solid(0.2f, 0.9f, 0.3f));
    doc.layers.set("d", disc);

    const uint32_t baseline = baselineDraws();
    play(doc, 0.5);
    ASSERT_TRUE(settle(baseline + 1));
    std::vector<uint8_t> live = readTarget();
    EXPECT_GT(pixelAt(live, 0.0f, 0.0f)[1], 150) << "the live disc";
    EXPECT_LT(pixelAt(live, 60.0f, 60.0f)[1], 10);

    // the sheet: the live frame (a disc centred in it: the same either way up), the effect's
    // origin at its centre, the view's width in world units
    vfx::BakedSheet sheet;
    sheet.image = "vfx-test-baked.png";
    sheet.width = VIEW;
    sheet.height = VIEW;
    sheet.cellWidth = VIEW;
    sheet.cellHeight = VIEW;
    sheet.sourceWidth = VIEW;
    sheet.sourceHeight = VIEW;
    sheet.worldSize = (float)VIEW;
    sheet.cells.push_back({0, 0, VIEW, VIEW});
    sheet.frames.push_back(0);
    std::vector<uint8_t> pixels = live;
    std::shared_ptr<Texture> image = std::make_shared<Texture>("vfx-test-baked",
        TextureData(VIEW, VIEW, (unsigned int)pixels.size(), ColorFormat::RGBA, 4, pixels.data()));
    vfx::VfxEffectData* data = dynamic_cast<vfx::VfxEffectData*>(source.instance->effect().get());
    ASSERT_NE(data, nullptr);
    data->setBakedSheet(sheet, image);
    ASSERT_TRUE(data->hasCurrentBake());
    source.instance->setRenderMode(vfx::RenderMode::Baked);
    EXPECT_EQ(source.instance->resolvedRenderMode(), vfx::RenderMode::Baked);
    GpuEnvironment::drawFrames(1);
    ASSERT_TRUE(settle(baseline + 1));
    EXPECT_EQ(Engine::getFrameStats().drawCalls, baseline + 1) << "Baked: one quad";

    const std::vector<uint8_t> baked = readTarget();
    ASSERT_EQ(baked.size(), live.size());
    double total = 0.0;
    size_t far = 0;
    for (size_t i = 0; i < baked.size(); i += 4){
        for (size_t k = 0; k < 3; k++){
            const int d = std::abs((int)baked[i + k] - (int)live[i + k]);
            total += d;
            if (d > 24)
                far++;
        }
    }
    const double mean = total / (double)(baked.size() / 4 * 3);
    EXPECT_LT(mean, 2.0) << "the baked frame is the live one (mean channel difference)";
    EXPECT_LT(far, (size_t)(VIEW * 4)) << "only the disc's rim may differ by filtering";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// R50, AC54: each layer of the reference effects, soloed while it plays, costs one draw: a
// Ribbon all its strands, a Mesh, a Particles layer's emitter, a Screen layer the screen pass's
// fullscreen draw
TEST_F(VfxInstanceGpu, DrawCounts){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    for (const char* file : {"reference_slash.vfx", "reference_blast.vfx"}){
        SCOPED_TRACE(file);
        ortho();
        const uint32_t baseline = baselineDraws();
        const vfx::VfxDocument doc = readFixture(file);
        play(doc, 0.0);
        const vfx::CompiledEffect& compiled = source.instance->effect()->compiled();
        ASSERT_FALSE(compiled.layers.empty());
        for (size_t i = 0; i < compiled.layers.size(); i++){
            const vfx::CompiledLayer& layer = compiled.layers[i];
            SCOPED_TRACE(layer.id);
            source.instance->setSoloLayer((int32_t)i);
            source.time = layer.start + 0.05;
            ASSERT_TRUE(settle(baseline + 1)) << vfx::layerTypeKey(layer.type) << " never drew";
            EXPECT_EQ(Engine::getFrameStats().drawCalls, baseline + 1) << vfx::layerTypeKey(layer.type) << ": one draw";
        }
        source.instance->setSoloLayer(-1);
    }
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

#if JASPERENGINE_TITLE_ART
// R16, Risk 5: a title with no bake renders through the Title Art runtime's Realtime path into a
// texture the Lettering layer's source owns, and the animation's time drives it: a disc whose size
// a re-render track animates is drawn larger later in the animation
TEST_F(VfxInstanceGpu, RealtimeLetteringFollowsItsAnimation){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    const test::TempDir dir;
    const std::string title = dir.write("grow.titleart", R"({"format": "jasperengine.titleart", "version": 1,
        "guid": "0123456789abcdef0123456789abcdef",
        "canvas": {"width": 256, "height": 128, "background": {"transparent": true, "color": "#000000"}},
        "layers": [{"id": "00000001", "type": "shape", "name": "Disc", "shape": "ellipse", "size": 20,
                    "style": {"face": {"fill": {"kind": "solid", "color": "#ffffff"}}, "rims": []}}],
        "animation": {"fps": 30, "default": "Grow", "animations": [{"id": "0000a001", "name": "Grow", "duration": 1,
            "tracks": [{"layer": "00000001", "field": "size", "keys": [[0, 20], [1, 120]]}]}]}})").generic_string();

    vfx::VfxDocument doc;
    doc.duration = 2.0f;
    vfx::Layer word = makeLayer("w", vfx::LayerType::Lettering, 0);
    word.start.seconds = 0.0f;
    word.duration = 2.0f;
    set(word, "title", vfx::tokenValue(title));
    set(word, "animation", vfx::tokenValue("Grow"));
    set(word, "facing", vfx::tokenValue("none"));
    // a card 100 units (pixels) high, whole for the clip, still
    set(word, "scale", vfx::numberValue(100.0f));
    set(word, "sizeCurve", vfx::curveValue(flatCurve()));
    set(word, "visibilityCurve", vfx::curveValue(flatCurve()));
    set(word, "jitterAmount", vfx::numberValue(0.0f));
    doc.layers.set("w", word);

    baselineDraws();
    const std::vector<uint8_t> empty = readTarget();
    play(doc, 0.2);
    const std::vector<uint8_t> early = vfxMediaSettledAfter(empty);
    ASSERT_FALSE(early.empty()) << "the title never rendered";
    for (const vfx::Issue& issue : source.instance->effect()->issues())
        EXPECT_NE(issue.layer, "w") << issue.code << ": " << issue.message;

    source.time = 0.8;
    const std::vector<uint8_t> late = vfxMediaSettledAfter(early);
    ASSERT_FALSE(late.empty()) << "the title did not render again at the later time";
    const size_t earlyLit = vfxMediaLitPixels(early);
    const size_t lateLit = vfxMediaLitPixels(late);
    EXPECT_GT(earlyLit, 200u) << "the disc at 0.2 s";
    EXPECT_GT(lateLit, earlyLit * 3) << "the disc at 0.8 s is far larger (40 px across, then 100)";
    EXPECT_GT(pixelAt(late, 0.0f, 0.0f)[0], 150) << "drawn at the card's centre";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}
#endif

#if JASPERENGINE_VIDEO
// R20, R49: a Media card plays its video through a source the instance owns, and on a fixed time
// step shows exactly the frame of its time: the test card's frame index (eight blocks under its
// bars, white for a set bit) read off the drawn card at 0.21 s and 1.21 s of a 30 fps clip
TEST_F(VfxInstanceGpu, VideoCardShowsTheFrameOfItsTime){
    JASPER_REQUIRE_GPU();
    const LogCapture log;
    struct FixedStep {
        FixedStep(){ Engine::setFixedDeltatime(1.0 / 60.0); }
        ~FixedStep(){ Engine::setFixedDeltatime(0.0); }
    } fixed;
    const std::string clip = (fs::path(JASPER_TEST_REPO_DIR) / "engine/tests/htmlui/fixtures/video/testcard-noaudio.webm").lexically_normal().generic_string();

    vfx::VfxDocument doc;
    doc.duration = 2.0f;
    vfx::Layer card = makeLayer("v", vfx::LayerType::Media, 0);
    card.start.seconds = 0.0f;
    card.duration = 2.0f;
    set(card, "source", vfx::tokenValue(clip));
    set(card, "facing", vfx::tokenValue("none"));
    // 320 x 180 at 0.4: the card 128 x 72 units, the view's width
    set(card, "scale", vfx::numberValue(72.0f));
    doc.layers.set("v", card);

    // the frame index of a test card drawn 128 x 72 about the origin (top row at y = 36)
    auto cardIndex = [](const std::vector<uint8_t>& rgba){
        int value = 0;
        for (int bit = 0; bit < 8; bit++){
            const float u = (16.0f + 36.0f * (float)bit + 16.0f) / 320.0f;
            const float v = (124.0f + 16.0f) / 180.0f;
            value = (value << 1) | (pixelAt(rgba, -64.0f + u * 128.0f, 36.0f - v * 72.0f)[1] > 128 ? 1 : 0);
        }
        return value;
    };

    baselineDraws();
    const std::vector<uint8_t> empty = readTarget();
    play(doc, 0.21);
    const std::vector<uint8_t> early = vfxMediaSettledAfter(empty);
    ASSERT_FALSE(early.empty()) << "the card never showed a frame";
    EXPECT_EQ(cardIndex(early), 6) << "0.21 s of a 30 fps clip";

    source.time = 1.21;
    const std::vector<uint8_t> late = vfxMediaSettledAfter(early);
    ASSERT_FALSE(late.empty()) << "the card did not change frame";
    EXPECT_EQ(cardIndex(late), 36) << "1.21 s of a 30 fps clip";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}
#endif

}  // namespace VfxRenderInstanceGpuTest_cpp
