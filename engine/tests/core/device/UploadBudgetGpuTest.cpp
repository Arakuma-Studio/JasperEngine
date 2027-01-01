// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Upload pacing on the real queue (spec S56 R8, AC3): queued textures larger than the budget are
// created over several frames, the readiness token completes once the last one ran, the
// cleanups of their data wait for them, and Engine::areScenesLoaded waits for the queue. A
// synchronous load on the main thread keeps to the same budget, in bytes and in time (#1365): the
// textures and the buffers of its meshes, its UI images, the files it decodes. The UI those images
// are of appears whole. A queued command
// owns the bytes it uploads (#1439).

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "component/UIComponent.h"
#include "object/Camera.h"
#include "object/GameObject.h"
#include "object/Primitive.h"
#include "object/Sprite.h"
#include "object/ui/Image.h"
#include "pool/ShaderPool.h"
#include "pool/TextureDataPool.h"
#include "render/SystemRender.h"
#include "shader/RuntimeShaderCompiler.h"
#include "sokol/SokolCmdQueue.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"

#include "../support/TestTempDir.h"
#include "GpuEnvironment.h"
#include "Readback.h"

#include "sokol_gfx.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace jasperengine {
    struct QueuedDataTestAccess {
        static const SokolRenderCommand& last(){ return SokolCmdQueue::m_commands[SokolCmdQueue::m_pending_commands_index].back(); }
    };
}

namespace UploadBudgetGpuTest_cpp {

using namespace jasperengine;

namespace {

    constexpr int kUploadGpuSide = 512;
    constexpr uint64_t kUploadGpuBytes = (uint64_t)kUploadGpuSide * kUploadGpuSide * 4;

    class UploadBudgetScope {
    public:
        explicit UploadBudgetScope(uint64_t bytes): previous(SystemRender::getUploadBudget()){ SystemRender::setUploadBudget(bytes); }
        ~UploadBudgetScope(){ SystemRender::setUploadBudget(previous); }
    private:
        uint64_t previous;
    };

    // Loads a scene of 512x512 tiles on the main thread under a budget of one and a half of them, and
    // checks that no frame's budget made more than one. The textures setScene's own load made
    size_t expectOneTextureABudget(){
        EXPECT_FALSE(Engine::isAsyncLoading());
        // a frame first: the engine's first frame applies the device tier's budget over a test's
        test::GpuEnvironment::drawFrames(1);
        UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
        constexpr size_t TILES = 4;
        std::vector<std::vector<uint8_t>> pixels(TILES, std::vector<uint8_t>(kUploadGpuBytes, 0x80));
        Scene scene;
        Camera camera(&scene);
        camera.setPosition(0.0f, 0.0f, 6.0f);
        camera.setTarget(0.0f, 0.0f, 0.0f);
        camera.activate();
        std::vector<std::unique_ptr<Primitive>> tiles;
        for (size_t i = 0; i < TILES; i++){
            tiles.push_back(std::make_unique<Primitive>(&scene));
            tiles.back()->createPlane(1.0f, 1.0f);
            tiles.back()->setPosition((float)i * 1.2f - 1.8f, 0.0f, 0.0f);
            tiles.back()->setTexture("upload-budget-" + std::to_string(i),
                                     TextureData(kUploadGpuSide, kUploadGpuSide, (unsigned int)kUploadGpuBytes, ColorFormat::RGBA, 4, pixels[i].data()));
        }
        Engine::setScene(&scene);
        auto ready = [&](){
            size_t count = 0;
            for (const auto& tile : tiles)
                count += scene.getComponent<MeshComponent>(tile->getEntity()).submeshes[0].material.baseColorTexture.isReady() ? 1 : 0;
            return count;
        };
        // setScene's load ran in the budget of the frame before it, the next frame's starts anew: what it
        // made (one when a variant was ready, else none) is a step of its own, not the first frame's
        const size_t bySetScene = ready();
        size_t made = bySetScene;
        size_t most = bySetScene;
        for (int frame = 0; frame < 300 && made < TILES; frame++){
            test::GpuEnvironment::drawFrames(1);
            const size_t now = ready();
            most = std::max(most, now - made);
            made = now;
        }
        EXPECT_EQ(SystemRender::getUploadBudget(), kUploadGpuBytes + kUploadGpuBytes / 2) << "the test's budget held";
        EXPECT_EQ(made, TILES) << "every texture made";
        EXPECT_EQ(most, 1u) << "one texture a frame past the budget";
        Scene* current = &scene;
        EXPECT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
        Engine::removeScene(&scene);
        return bySetScene;
    }

    // a device so slow that any one upload or decode takes the frame's time for them
    class SlowUploads {
    public:
        SlowUploads(): frameMs(SokolCmdQueue::get_frame_upload_ms()), firstUIMs(SokolCmdQueue::get_first_ui_upload_ms()){
            SokolCmdQueue::set_frame_upload_ms(1e-6);
            SokolCmdQueue::set_first_ui_upload_ms(0.0);
        }
        ~SlowUploads(){
            SokolCmdQueue::set_frame_upload_ms(frameMs);
            SokolCmdQueue::set_first_ui_upload_ms(firstUIMs);
        }
    private:
        double frameMs, firstUIMs;
    };

    // The time the UI a scene starts with has in a frame: enough for all of a test's images, or for one
    class FirstUITime {
    public:
        enum class Time { ALL, ONE_IMAGE };
        explicit FirstUITime(Time time){ SokolCmdQueue::set_first_ui_upload_ms(time == Time::ALL ? 1e9 : 0.0); }
        ~FirstUITime(){ SokolCmdQueue::set_first_ui_upload_ms(SokolCmdQueue::FIRST_UI_UPLOAD_MS); }
    };

    // The scene of a main-thread load: `fill` adds what loads, `ready` counts what is made of it.
    // Returns the most one frame (or the scene being set) made of `count`, which all come
    size_t mostAFrame(uint64_t budgetBytes, size_t count, const std::function<void(Scene&)>& fill, const std::function<size_t(Scene&)>& ready){
        EXPECT_FALSE(Engine::isAsyncLoading());
        EXPECT_LE(Engine::getFixedDeltatime(), 0.0);
        test::GpuEnvironment::drawFrames(1);
        UploadBudgetScope budget(budgetBytes);
        Scene scene;
        Camera camera(&scene);
        camera.setPosition(0.0f, 0.0f, 6.0f);
        camera.setTarget(0.0f, 0.0f, 0.0f);
        camera.activate();
        fill(scene);
        Engine::setScene(&scene);
        size_t made = ready(scene);
        size_t most = made;
        for (int frame = 0; frame < 300 && made < count; frame++){
            test::GpuEnvironment::drawFrames(1);
            const size_t now = ready(scene);
            most = std::max(most, now - made);
            made = now;
        }
        EXPECT_EQ(made, count) << "everything loads";
        Scene* current = &scene;
        EXPECT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
        Engine::removeScene(&scene);
        return most;
    }

    // spheres of different sizes: buffers of their own (the same bytes would share one), and
    // `mostAFrame`'s count of the ones made
    constexpr size_t SPHERES = 4;
    constexpr unsigned int SPHERE_DETAIL = 48;

    struct Spheres {
        std::vector<std::unique_ptr<Primitive>> made;

        void fill(Scene& scene){
            for (size_t i = 0; i < SPHERES; i++){
                made.push_back(std::make_unique<Primitive>(&scene));
                made.back()->createSphere(0.4f + 0.01f * (float)i, SPHERE_DETAIL, SPHERE_DETAIL);
                made.back()->setPosition((float)i * 1.2f - 1.8f, 0.0f, 0.0f);
            }
        }
        MeshComponent& mesh(Scene& scene, size_t i) const{ return scene.getComponent<MeshComponent>(made[i]->getEntity()); }
        // the ones with every buffer made
        size_t ready(Scene& scene) const{
            size_t count = 0;
            for (size_t i = 0; i < made.size(); i++)
                count += mesh(scene, i).buffer.getRender()->isCreated() && mesh(scene, i).indices.getRender()->isCreated() ? 1 : 0;
            return count;
        }
        uint64_t bytes(Scene& scene) const{ return mesh(scene, 0).buffer.getSize() + mesh(scene, 0).indices.getSize(); }
    };

    uint64_t sphereBytes(){
        Scene scene;
        Spheres spheres;
        spheres.fill(scene);
        return spheres.bytes(scene);
    }

    // an uncompressed TGA of one colour
    void writeTga(const std::filesystem::path& path, int side, const std::array<uint8_t, 4>& bgra){
        std::vector<uint8_t> file(18 + (size_t)side * side * 4);
        for (size_t i = 18; i < file.size(); i++)
            file[i] = bgra[(i - 18) % 4];
        const uint8_t header[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, (uint8_t)(side & 0xFF), (uint8_t)(side >> 8),
                                    (uint8_t)(side & 0xFF), (uint8_t)(side >> 8), 32, 0x28};
        std::copy(header, header + 18, file.begin());
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), (std::streamsize)file.size());
    }

    void writeTga(const std::filesystem::path& path, int side, uint8_t value){
        writeTga(path, side, std::array<uint8_t, 4>{value, value, value, value});
    }

    // Colours a UI under test shows, one each, over a black background
    using UIColor = std::array<uint8_t, 3>;
    constexpr UIColor UI_RED{255, 0, 0}, UI_GREEN{0, 255, 0}, UI_BLUE{0, 0, 255}, UI_YELLOW{255, 255, 0}, UI_MAGENTA{255, 0, 255},
                      UI_CYAN{0, 255, 255};

    // the colours the last frame shows of `colors`, a bit each
    unsigned int shownColors(const std::vector<UIColor>& colors){
        Framebuffer& target = test::GpuEnvironment::target();
        std::vector<uint8_t> rgba;
        EXPECT_TRUE(test::readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba));
        unsigned int shown = 0;
        for (size_t c = 0; c < colors.size(); c++){
            size_t count = 0;
            for (size_t i = 0; i + 3 < rgba.size(); i += 4)
                count += std::abs(rgba[i] - colors[c][0]) < 9 && std::abs(rgba[i + 1] - colors[c][1]) < 9 && std::abs(rgba[i + 2] - colors[c][2]) < 9 ? 1 : 0;
            if (count > 500)
                shown |= 1u << c;
        }
        return shown;
    }

    // A UI scene: black, its elements side by side
    class UIStage {
    public:
        Scene scene;
        Camera camera{&scene};

        UIStage(){
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            camera.setType(CameraType::CAMERA_UI);
            camera.activate();
        }
        ~UIStage(){ Engine::removeScene(&scene); }

        Image& image(Image* parent = nullptr){
            images.push_back(std::make_unique<Image>(&scene));
            Image& made = *images.back();
            made.setSize(64, 64);
            if (parent){
                parent->addChild(&made);
                made.setIgnoreScissor(true);   // it lies below its parent
                made.setPosition(0.0f, (float)(++children) * 70.0f);
            }else{
                made.setPosition((float)(slots++ % 8) * 70.0f, 0.0f);
            }
            return made;
        }
        // an image larger than half of the tests' budget
        Image& image(UIColor color, Image* parent = nullptr){
            Image& made = image(parent);
            paint(made, color);
            return made;
        }
        void paint(Image& image, UIColor color){
            painted.emplace_back(kUploadGpuBytes);
            std::vector<uint8_t>& pixels = painted.back();
            for (size_t i = 0; i < pixels.size(); i += 4){
                pixels[i] = color[0];
                pixels[i + 1] = color[1];
                pixels[i + 2] = color[2];
                pixels[i + 3] = 255;
            }
            static int serial = 0;
            image.setTexture("upload-budget-stage-" + std::to_string(serial++),
                             TextureData(kUploadGpuSide, kUploadGpuSide, (unsigned int)kUploadGpuBytes, ColorFormat::RGBA, 4, pixels.data()));
        }
        // one without a texture
        Image& panel(UIColor color){
            Image& made = image();
            made.setColor(color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f);
            return made;
        }

        // every frame's shownColors until `all` are shown, 100 frames at most
        std::vector<unsigned int> play(const std::vector<UIColor>& colors, unsigned int all){
            std::vector<unsigned int> frames;
            do {
                test::GpuEnvironment::drawFrames(1);
                frames.push_back(shownColors(colors));
            } while (frames.back() != all && frames.size() < 100);
            EXPECT_EQ(frames.back(), all) << "the UI never appeared";
            return frames;
        }

    private:
        std::vector<std::vector<uint8_t>> painted;
        std::vector<std::unique_ptr<Image>> images;
        int slots = 0, children = 0;
    };

    // While one lives the shaders of what a UIStage draws are ready: what a test's first frame leaves out waits
    // for something else
    class WarmUIStage {
    public:
        WarmUIStage(){
            stage.image(UI_RED);
            stage.panel(UI_GREEN);
            sprite.setSize(64, 64);
            sprite.setPosition(0.0f, 100.0f, 0.0f);
            Engine::setScene(&stage.scene);
            Scene* current = &stage.scene;
            EXPECT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
        }

    private:
        UIStage stage;
        Sprite sprite{&stage.scene};
    };

    // `load` on a loading thread, its batch run by this one
    template<class Load> void onALoadingThread(Load load){
        std::atomic<bool> done{false};
        std::thread loading([&](){
            {
                Engine::AsyncThreadScope scope;
                load();
            }
            done.store(true);
        });
        while (!done.load())
            SystemRender::executeQueue();
        loading.join();
        for (int frame = 0; frame < 4 || SystemRender::getDeferredUploadCount() > 0; frame++)
            SystemRender::executeQueue();
    }

}

TEST(UploadBudgetGpu, QueuedTexturesSpreadAndTheTokenCompletes){
    JASPER_REQUIRE_GPU();
    // what an earlier test left queued runs first
    SystemRender::commitQueue();
    SystemRender::executeQueue();
    while (SystemRender::getDeferredUploadCount() > 0)
        SystemRender::executeQueue();

    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    std::vector<std::vector<uint8_t>> pixels(4, std::vector<uint8_t>(kUploadGpuBytes, 0x80));
    std::vector<sg_image> images;
    int cleanups = 0;
    for (auto& data : pixels){
        sg_image_desc desc = {};
        desc.width = kUploadGpuSide;
        desc.height = kUploadGpuSide;
        desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        desc.data.mip_levels[0] = {data.data(), data.size()};
        images.push_back(SokolCmdQueue::add_command_make_image(desc));
    }
    // a cleanup queued after them (TexturePool frees the pixels so): runs once they all exist
    SokolCmdQueue::schedule_cleanup([](void* counter){ (*static_cast<int*>(counter))++; }, &cleanups);
    const uint64_t token = SystemRender::getUploadToken();
    EXPECT_FALSE(SystemRender::isUploadTokenComplete(token));

    SystemRender::commitQueue();
    SystemRender::executeQueue();
    EXPECT_EQ(sg_query_image_state(images[0]), SG_RESOURCESTATE_VALID);
    EXPECT_EQ(sg_query_image_state(images[1]), SG_RESOURCESTATE_ALLOC) << "over the budget: the next frame";
    EXPECT_EQ(SystemRender::getUploadBytesLastFrame(), kUploadGpuBytes);
    EXPECT_EQ(SystemRender::getDeferredUploadCount(), 3u);
    EXPECT_FALSE(SystemRender::isUploadTokenComplete(token));

    int frames = 1;
    while (SystemRender::getDeferredUploadCount() > 0 && frames < 10){
        EXPECT_EQ(cleanups, 0) << "the cleanup waits for the creations before it";
        SystemRender::executeQueue();
        EXPECT_LE(SystemRender::getUploadBytesLastFrame(), kUploadGpuBytes + kUploadGpuBytes / 2);
        frames++;
    }
    EXPECT_EQ(frames, 4) << "one texture a frame";
    for (sg_image image : images)
        EXPECT_EQ(sg_query_image_state(image), SG_RESOURCESTATE_VALID);
    EXPECT_TRUE(SystemRender::isUploadTokenComplete(token));
    EXPECT_EQ(cleanups, 1) << "the frame of the last creation ran it";

    for (sg_image image : images)
        sg_destroy_image(image);
}

// A scene's first frame, loaded on the main thread (Async Loading off, the players' default), made
// every mesh's textures in that one frame: hundreds of megabytes in one long frame on a phone
// or the emulator, which a surface teardown then waited for (#1365). Past the frame's budget a
// mesh's load waits for the next frame, as for a texture still loading
TEST(UploadBudgetGpu, AMainThreadLoadSpreadsItsTexturesPastTheBudget){
    JASPER_REQUIRE_GPU();
    expectOneTextureABudget();
}

// ...and with a mesh variant ready to draw for the tiles' own (another scene's plane, without a
// texture): setScene's load then makes a texture already, before the first frame (#1455)
TEST(UploadBudgetGpu, AMainThreadLoadSpreadsItsTexturesWithAVariantReady){
    JASPER_REQUIRE_GPU();
    Scene other;
    Camera camera(&other);
    camera.setPosition(0.0f, 0.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    Primitive plain(&other);
    plain.createPlane(1.0f, 1.0f);
    Engine::setScene(&other);
    Scene* current = &other;
    ASSERT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    EXPECT_EQ(expectOneTextureABudget(), 1u) << "the scene's own load made the first texture";
    Engine::removeScene(&other);
}

// The buffers of a scene's meshes went up in its first frame, before any shader was ready (#1365)
TEST(UploadBudgetGpu, AMainThreadLoadSpreadsItsBuffersPastTheBudget){
    JASPER_REQUIRE_GPU();
    const uint64_t bytes = sphereBytes();
    ASSERT_GT(bytes, 0u);
    Spheres spheres;
    EXPECT_EQ(mostAFrame(bytes + bytes / 4, SPHERES, [&](Scene& scene){ spheres.fill(scene); }, [&](Scene& scene){ return spheres.ready(scene); }), 1u);
}

// ...and its UI images, each a texture of its own
TEST(UploadBudgetGpu, AMainThreadLoadSpreadsItsUIImagesPastTheBudget){
    JASPER_REQUIRE_GPU();
    const FirstUITime firstUI(FirstUITime::Time::ONE_IMAGE);
    std::vector<uint8_t> pixels(kUploadGpuBytes, 0x80);
    std::vector<std::unique_ptr<Image>> images;
    const auto fill = [&](Scene& scene){
        for (int i = 0; i < 4; i++){
            images.push_back(std::make_unique<Image>(&scene));
            images.back()->setSize(64, 64);
            images.back()->setPosition((float)i * 70.0f, 0.0f);
            images.back()->setTexture("upload-budget-ui-" + std::to_string(i),
                                      TextureData(kUploadGpuSide, kUploadGpuSide, (unsigned int)kUploadGpuBytes, ColorFormat::RGBA, 4, pixels.data()));
        }
    };
    const auto ready = [&](Scene& scene){
        size_t count = 0;
        for (const auto& image : images)
            count += scene.getComponent<UIComponent>(image->getEntity()).texture.isReady() ? 1 : 0;
        return count;
    };
    EXPECT_EQ(mostAFrame(kUploadGpuBytes + kUploadGpuBytes / 2, 4, fill, ready), 1u);
}

// Spread over frames, a menu would build up in the player's sight, where the one long frame before showed
// it whole: nothing of it is drawn until the images it started with are uploaded, also while the game's time stands
// still. The rest of the scene does not wait. Drawn once, it stays: an image a script sets later comes
// when it is uploaded
TEST(UploadBudgetGpu, AScenesUIAppearsWhole){
    JASPER_REQUIRE_GPU();
    const FirstUITime firstUI(FirstUITime::Time::ONE_IMAGE);
    const WarmUIStage warm;
    const float timeScale = Engine::getTimeScale();
    for (const float scale : {1.0f, 0.0f}){
        SCOPED_TRACE("time scale " + std::to_string(scale));
        UIStage stage;
        Sprite sprite(&stage.scene);
        sprite.setSize(64, 64);
        sprite.setPosition(0.0f, 100.0f, 0.0f);
        sprite.setColor(0.0f, 1.0f, 1.0f);
        stage.panel(UI_MAGENTA);
        Image& first = stage.image(UI_RED);
        stage.image(UI_GREEN);
        stage.image(UI_BLUE);
        stage.image(UI_YELLOW);
        const std::vector<UIColor> colors{UI_MAGENTA, UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW, UI_CYAN};
        const unsigned int ui = 0x1F, world = 0x20;

        UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
        Engine::setTimeScale(scale);
        Engine::setScene(&stage.scene);
        const std::vector<unsigned int> frames = stage.play(colors, ui | world);
        EXPECT_GE(frames.size(), 3u) << "the images were not spread over frames";
        for (size_t frame = 0; frame + 1 < frames.size(); frame++)
            EXPECT_EQ(frames[frame], world) << "frame " << frame;

        stage.paint(first, UI_GREEN);
        stage.image(UI_RED);
        for (const unsigned int shown : stage.play(colors, ui | world))
            EXPECT_EQ(shown & ~0x2u, (ui | world) & ~0x2u);
        Engine::setTimeScale(timeScale);
    }
}

// ...also when the shader of its images is not there in the first frame. The images that frame put off, for the time
// their files took, had waited from then on and the others only from the shader's frame: the menu's first images were
// drawn a frame or two before the rest. They showed up together, so they appear together
TEST(UploadBudgetGpu, AUIAppearsWholeWhenItsShaderComesLate){
    JASPER_REQUIRE_GPU();
    const FirstUITime firstUI(FirstUITime::Time::ONE_IMAGE);
    const std::vector<UIColor> colors{UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW, UI_MAGENTA};
    for (const bool inPlay : {false, true}){
        SCOPED_TRACE(inPlay ? "a UI shown in play" : "the UI a scene starts with");
        { const WarmUIStage warm; }
        test::TestTempDir dir;
        UIStage stage;
        if (inPlay){
            Engine::setScene(&stage.scene);
            stage.panel(UI_MAGENTA);
            stage.play(colors, 0x10u);
        }

        const ShaderKey late = ShaderPool::getShaderKey(ShaderType::UI, ShaderPool::getUIProperties(true, false, false, true));
        ShaderPool::remove(ShaderType::UI, late.properties);
        ASSERT_FALSE(ShaderPool::isShaderReady(ShaderType::UI, late.properties)) << "something still draws with it";
        bool held = true;
        ShaderBuildResult built;
        ShaderPool::setShaderBuilder([&held, &built, late](ShaderKey key){
            if (!(key == late))
                return RuntimeShaderCompiler::request(key);
            if (!built)
                built = RuntimeShaderCompiler::request(key);
            return held ? ShaderBuildResult({}, ResourceLoadState::Loading) : built;
        });
        struct BuilderReset{ ~BuilderReset(){ ShaderPool::setShaderBuilder(nullptr); } } reset;

        Image* window = inPlay ? &stage.image() : nullptr;
        if (window)
            window->setColor(1.0f, 1.0f, 1.0f, 0.0f);
        std::vector<Image*> images;
        for (size_t i = 0; i < 4; i++){
            const std::string path = (std::filesystem::path(dir.path()) / ("late" + std::to_string(inPlay) + std::to_string(i) + ".tga")).string();
            writeTga(path, kUploadGpuSide, {colors[i][2], colors[i][1], colors[i][0], 255});
            images.push_back(&stage.image(window));
            images.back()->setTexture(path);
        }
        const auto filesRead = [&](){
            return std::count_if(images.begin(), images.end(), [&](Image* image){ return stage.scene.getComponent<UIComponent>(image->getEntity()).texture.getWidth() > 0; });
        };
        const unsigned int before = inPlay ? 0x10u : 0u;
        UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
        {
            // the first frame has the time for some of the files
            const SlowUploads slow;
            if (!inPlay)
                Engine::setScene(&stage.scene);
            test::GpuEnvironment::drawFrames(1);
            EXPECT_GT(filesRead(), 0);
            EXPECT_LT(filesRead(), 4);
            EXPECT_EQ(shownColors(colors), before);
        }
        // the next ones read the others, then the shader comes
        ASSERT_TRUE(test::GpuEnvironment::runFrames([&](){ return filesRead() == 4 && (bool)built; }));
        EXPECT_EQ(shownColors(colors), before);
        held = false;
        const std::vector<unsigned int> frames = stage.play(colors, before | 0xFu);
        EXPECT_GE(frames.size(), 4u) << "the images were not spread over frames";
        for (size_t frame = 0; frame + 1 < frames.size(); frame++)
            EXPECT_EQ(frames[frame], before) << "frame " << frame;
    }
}

// Until the UI a scene starts with is there nothing useful is on screen: its images load for longer than a frame of
// play gives them, whatever their bytes. The rest of the scene keeps to the budget, in the same frames too
TEST(UploadBudgetGpu, TheUIASceneStartsWithComesInFewerFrames){
    JASPER_REQUIRE_GPU();
    const WarmUIStage warm;
    const FirstUITime firstUI(FirstUITime::Time::ALL);
    UIStage stage;
    std::vector<uint8_t> pixels(kUploadGpuBytes, 0x80);
    std::vector<std::unique_ptr<Sprite>> sprites;
    for (int i = 0; i < 3; i++){
        sprites.push_back(std::make_unique<Sprite>(&stage.scene));
        sprites.back()->setSize(64, 64);
        sprites.back()->setPosition((float)i * 70.0f, 100.0f, 0.0f);
        sprites.back()->setTexture("upload-budget-first-ui-" + std::to_string(i),
                                   TextureData(kUploadGpuSide, kUploadGpuSide, (unsigned int)kUploadGpuBytes, ColorFormat::RGBA, 4, pixels.data()));
    }
    const auto spritesReady = [&](){
        return std::count_if(sprites.begin(), sprites.end(), [&](const auto& sprite){
            return stage.scene.getComponent<MeshComponent>(sprite->getEntity()).submeshes[0].material.baseColorTexture.isReady();
        });
    };
    for (const UIColor color : {UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW})
        stage.image(color);
    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    Engine::setScene(&stage.scene);
    std::ptrdiff_t made = spritesReady();
    EXPECT_LE(made, 1);
    EXPECT_EQ(stage.play({UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW}, 0xFu).size(), 1u) << "the menu came later than its first frame";
    for (int frame = 0; frame < 100 && made < 3; frame++){
        const std::ptrdiff_t now = spritesReady();
        EXPECT_LE(now - made, 1) << "frame " << frame << ": more than the budget of a frame";
        made = now;
        test::GpuEnvironment::drawFrames(1);
    }
    EXPECT_EQ(made, 3);
}

// A driver may wait for the GPU's last frame in one of a frame's uploads: the frame has that wait anyway, so the first
// UI's others still go in it. In play such a frame uploads no more
TEST(UploadBudgetGpu, OneLongUploadDoesNotSpreadTheFirstUI){
    JASPER_REQUIRE_GPU();
    for (const bool firstUI : {true, false}){
        SCOPED_TRACE(firstUI ? "the first UI" : "in play");
        test::GpuEnvironment::drawFrames(1);
        const SystemRender::FirstUIUploads scope(firstUI);
        ASSERT_TRUE(SystemRender::takeFrameUploadBudget(4));
        SokolCmdQueue::add_frame_upload_ms(SokolCmdQueue::FIRST_UI_UPLOAD_MS * 4.0);
        EXPECT_EQ(SystemRender::takeFrameUploadBudget(4), firstUI);
        SokolCmdQueue::add_frame_upload_ms(SokolCmdQueue::FIRST_UI_UPLOAD_MS);
        EXPECT_FALSE(SystemRender::takeFrameUploadBudget(4)) << "its time has no end";
    }
    test::GpuEnvironment::drawFrames(1);
}

// ...and once it is drawn the budget is the one of every frame again
TEST(UploadBudgetGpu, AfterTheFirstUITheBudgetIsBack){
    JASPER_REQUIRE_GPU();
    const WarmUIStage warm;
    const FirstUITime firstUI(FirstUITime::Time::ALL);
    const std::vector<UIColor> colors{UI_MAGENTA, UI_CYAN, UI_RED, UI_GREEN, UI_BLUE};
    UIStage stage;
    stage.image(UI_MAGENTA);
    stage.image(UI_CYAN);
    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    Engine::setScene(&stage.scene);
    EXPECT_EQ(stage.play(colors, 3u).size(), 1u) << "the first UI kept to the budget";

    Image& window = stage.image(UI_RED);
    stage.image(UI_GREEN, &window);
    stage.image(UI_BLUE, &window);
    EXPECT_GE(stage.play(colors, 0x1Fu).size(), 3u) << "a UI shown in play did not";
}

// ...nor does a scene that goes, or an app that pauses, before that UI is whole leave more than the budget to what
// loads next
TEST(UploadBudgetGpu, AFirstUIThatIsNotReachedLeavesTheBudgetAsItIs){
    JASPER_REQUIRE_GPU();
    const WarmUIStage warm;
    const std::vector<UIColor> colors{UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW, UI_MAGENTA};
    const auto fill = [](UIStage& stage){
        for (const UIColor color : {UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW})
            stage.image(color);
    };
    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    const auto begin = [&](UIStage& stage){
        const FirstUITime firstUI(FirstUITime::Time::ONE_IMAGE);
        Engine::setScene(&stage.scene);
        test::GpuEnvironment::drawFrames(1);
        EXPECT_EQ(shownColors(colors), 0u);
    };
    {
        SCOPED_TRACE("the scene is unloaded");
        UIStage next;
        next.panel(UI_MAGENTA);
        {
            UIStage gone;
            fill(gone);
            begin(gone);
        }
        const FirstUITime firstUI(FirstUITime::Time::ALL);
        Engine::setScene(&next.scene);
        next.play(colors, 0x10u);
        Image& window = next.image();
        window.setColor(1.0f, 1.0f, 1.0f, 0.0f);
        for (const UIColor color : {UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW})
            next.image(color, &window);
        EXPECT_GE(next.play(colors, 0x1Fu).size(), 4u);
    }
    {
        SCOPED_TRACE("the app pauses");
        UIStage stage;
        fill(stage);
        begin(stage);
        Engine::systemPause();
        test::GpuEnvironment::drawFrames(3);
        const unsigned int before = shownColors(colors);
        EXPECT_NE(before, 0xFu);
        Engine::systemResume();
        const FirstUITime firstUI(FirstUITime::Time::ALL);
        EXPECT_GE(stage.play(colors, 0xFu).size(), 2u);
    }
}

// What fits in one frame's budget is drawn in the frame it always was
TEST(UploadBudgetGpu, AUIWithinTheBudgetAppearsInItsFirstFrame){
    JASPER_REQUIRE_GPU();
    const WarmUIStage warm;
    UIStage stage;
    stage.panel(UI_MAGENTA);
    stage.image(UI_RED);
    stage.image(UI_GREEN);
    UploadBudgetScope budget(kUploadGpuBytes * 2);
    Engine::setScene(&stage.scene);
    EXPECT_EQ(stage.play({UI_MAGENTA, UI_RED, UI_GREEN}, 7u).size(), 1u);
}

// A UI shown in play appears whole too. It waits for its own images only, not for those of another UI under the
// same ordinary parent, and what is on screen stays
TEST(UploadBudgetGpu, AUIShownInPlayWaitsForItsOwnImages){
    JASPER_REQUIRE_GPU();
    const WarmUIStage warm;
    const std::vector<UIColor> colors{UI_MAGENTA, UI_CYAN, UI_RED, UI_GREEN, UI_BLUE};
    UIStage stage;
    GameObject parent(&stage.scene);
    stage.panel(UI_MAGENTA);
    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    Engine::setScene(&stage.scene);
    stage.play(colors, 1u);

    Image& window = stage.image(UI_RED);
    stage.image(UI_GREEN, &window);
    stage.image(UI_BLUE, &window);
    parent.addChild(&window);
    parent.addChild(&stage.panel(UI_CYAN));
    const std::vector<unsigned int> frames = stage.play(colors, 0x1Fu);
    EXPECT_GE(frames.size(), 3u);
    for (size_t frame = 0; frame + 1 < frames.size(); frame++)
        EXPECT_EQ(frames[frame], 3u) << "frame " << frame;
}

// A paused app loads nothing: its UI is drawn with what it has rather than not at all. The resume brings the rest,
// and hides nothing that was drawn
TEST(UploadBudgetGpu, APausedAppShowsTheUIItHas){
    JASPER_REQUIRE_GPU();
    const FirstUITime firstUI(FirstUITime::Time::ONE_IMAGE);
    const WarmUIStage warm;
    const std::vector<UIColor> colors{UI_MAGENTA, UI_RED, UI_GREEN, UI_BLUE, UI_YELLOW};
    UIStage stage;
    stage.panel(UI_MAGENTA);
    stage.image(UI_RED);
    stage.image(UI_GREEN);
    stage.image(UI_BLUE);
    stage.image(UI_YELLOW);
    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    Engine::setScene(&stage.scene);
    test::GpuEnvironment::drawFrames(1);
    EXPECT_EQ(shownColors(colors), 0u);

    Engine::systemPause();
    test::GpuEnvironment::drawFrames(3);
    unsigned int before = shownColors(colors);
    EXPECT_EQ(before & 1u, 1u);
    EXPECT_NE(before, 0x1Fu);
    Engine::systemResume();
    for (const unsigned int shown : stage.play(colors, 0x1Fu)){
        EXPECT_EQ(shown & before, before) << "hidden again";
        before = shown;
    }
}

// Nothing waits for an image that does not come, nor for one that is not shown, was changed or is gone
TEST(UploadBudgetGpu, AUIDoesNotWaitForAnImageThatDoesNotCome){
    JASPER_REQUIRE_GPU();
    const FirstUITime firstUI(FirstUITime::Time::ONE_IMAGE);
    const WarmUIStage warm;
    const std::vector<UIColor> colors{UI_MAGENTA, UI_RED, UI_GREEN};
    UIStage stage;
    stage.panel(UI_MAGENTA);
    stage.image().setTexture("upload-budget-no-such-file.png");
    stage.image(UI_RED);
    for (int i = 0; i < 8; i++)
        stage.image(UI_BLUE).setVisible(false);
    stage.image(UI_GREEN);
    Image& changed = stage.image(UI_BLUE);
    auto removed = std::make_unique<Image>(&stage.scene);
    removed->setSize(64, 64);
    stage.paint(*removed, UI_BLUE);

    UploadBudgetScope budget(kUploadGpuBytes + kUploadGpuBytes / 2);
    Engine::setScene(&stage.scene);
    test::GpuEnvironment::drawFrames(1);
    EXPECT_EQ(shownColors(colors), 0u);
    changed.setTexture("upload-budget-no-such-file-either.png");
    removed.reset();
    const std::vector<unsigned int> frames = stage.play(colors, 7u);
    for (size_t frame = 0; frame + 1 < frames.size(); frame++)
        EXPECT_EQ(frames[frame], 0u) << "frame " << frame;
}

// With Async Loading off a texture's file is read and decoded in the frame that uploads it: past
// the budget the next ones wait with their files unread. One is decoded, found too large for what
// is left, and kept for the next frame
TEST(UploadBudgetGpu, AMainThreadLoadDecodesNoFilesPastTheBudget){
    JASPER_REQUIRE_GPU();
    constexpr size_t FILES = 6;
    test::TestTempDir dir;
    std::vector<std::string> paths;
    for (size_t i = 0; i < FILES; i++){
        paths.push_back((std::filesystem::path(dir.path()) / ("budget" + std::to_string(i) + ".tga")).string());
        writeTga(paths.back(), kUploadGpuSide, (uint8_t)(40 + i));
    }
    std::vector<std::unique_ptr<Primitive>> tiles;
    const auto texture = [&](Scene& scene, size_t i) -> Texture& {
        return scene.getComponent<MeshComponent>(tiles[i]->getEntity()).submeshes[0].material.baseColorTexture;
    };
    std::vector<bool> decoded(FILES, false);
    const auto fill = [&](Scene& scene){
        for (size_t i = 0; i < FILES; i++){
            tiles.push_back(std::make_unique<Primitive>(&scene));
            tiles.back()->createPlane(1.0f, 1.0f);
            tiles.back()->setPosition((float)i * 1.2f - 3.0f, 0.0f, 0.0f);
            tiles.back()->setTexture(paths[i]);
        }
    };
    const auto ready = [&](Scene& scene){
        for (size_t i = 0; i < FILES; i++)
            decoded[i] = decoded[i] || TextureDataPool::get(texture(scene, i).getId()) != nullptr;
        return (size_t)std::count(decoded.begin(), decoded.end(), true);
    };
    EXPECT_LE(mostAFrame(kUploadGpuBytes + kUploadGpuBytes / 2, FILES, fill, ready), 2u);
}

// An Image needs its file's size for its patches, before its texture is uploaded: on a slow device the
// time ends those decodes too. A frame's upload may decode one more
TEST(UploadBudgetGpu, AMainThreadLoadStopsDecodingUIImagesAtTheFramesUploadTime){
    JASPER_REQUIRE_GPU();
    const SlowUploads slow;
    constexpr size_t FILES = 6;
    test::TestTempDir dir;
    std::vector<std::unique_ptr<Image>> images;
    const auto fill = [&](Scene& scene){
        for (size_t i = 0; i < FILES; i++){
            const std::string path = (std::filesystem::path(dir.path()) / ("ui" + std::to_string(i) + ".tga")).string();
            writeTga(path, kUploadGpuSide, (uint8_t)(40 + i));
            images.push_back(std::make_unique<Image>(&scene));
            images.back()->setSize(64, 64);
            images.back()->setPosition((float)i * 70.0f, 0.0f);
            images.back()->setTexture(path);
        }
    };
    // (its size is known once decoded, and stays so when the pixels go)
    const auto ready = [&](Scene& scene){
        size_t count = 0;
        for (const auto& image : images)
            count += scene.getComponent<UIComponent>(image->getEntity()).texture.getWidth() > 0 ? 1 : 0;
        return count;
    };
    EXPECT_LE(mostAFrame(1ull << 30, FILES, fill, ready), 2u);
}

// On a slow device the time ends a frame's uploads before the bytes do: one buffer a frame
TEST(UploadBudgetGpu, AMainThreadLoadStopsAtTheFramesUploadTime){
    JASPER_REQUIRE_GPU();
    const SlowUploads slow;
    Spheres spheres;
    const auto buffers = [&](Scene& scene){
        size_t count = 0;
        for (size_t i = 0; i < spheres.made.size(); i++){
            count += spheres.mesh(scene, i).buffer.getRender()->isCreated() ? 1 : 0;
            count += spheres.mesh(scene, i).indices.getRender()->isCreated() ? 1 : 0;
        }
        return count;
    };
    // (every sphere has the same indices: one shared buffer)
    EXPECT_LE(mostAFrame(1ull << 30, SPHERES * 2, [&](Scene& scene){ spheres.fill(scene); }, buffers), 2u);
}

// ...in the queue of a loading thread too; what waits keeps its order
TEST(UploadBudgetGpu, QueuedTexturesStopAtTheFramesUploadTime){
    JASPER_REQUIRE_GPU();
    SystemRender::commitQueue();
    SystemRender::executeQueue();
    while (SystemRender::getDeferredUploadCount() > 0)
        SystemRender::executeQueue();
    UploadBudgetScope budget(1ull << 30);
    const SlowUploads slow;
    const std::vector<uint8_t> pixels(16 * 16 * 4, 0x80);
    std::vector<sg_image> images;
    std::vector<sg_view> views;
    for (int i = 0; i < 3; i++){
        sg_image_desc desc = {};
        desc.width = 16;
        desc.height = 16;
        desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        desc.data.mip_levels[0] = {pixels.data(), pixels.size()};
        images.push_back(SokolCmdQueue::add_command_make_image(desc));
        sg_view_desc view = {};
        view.texture.image = images.back();
        views.push_back(SokolCmdQueue::add_command_make_view(view));
    }
    const uint64_t token = SystemRender::getUploadToken();
    SystemRender::commitQueue();
    for (size_t frame = 0; frame < images.size(); frame++){
        SystemRender::executeQueue();
        for (size_t i = 0; i < images.size(); i++){
            EXPECT_EQ(sg_query_image_state(images[i]), i <= frame ? SG_RESOURCESTATE_VALID : SG_RESOURCESTATE_ALLOC) << "image " << i << ", frame " << frame;
            EXPECT_EQ(sg_query_view_state(views[i]), i <= frame ? SG_RESOURCESTATE_VALID : SG_RESOURCESTATE_ALLOC) << "view " << i << ", frame " << frame;
        }
        EXPECT_EQ(SystemRender::isUploadTokenComplete(token), frame + 1 == images.size());
    }
    for (sg_view view : views)
        sg_destroy_view(view);
    for (sg_image image : images)
        sg_destroy_image(image);
}

// Something streams for seconds with the whole budget of each frame, in bytes or in time: a mesh and an Image
// spawned meanwhile load all the same, the main thread's own upload a frame
TEST(UploadBudgetGpu, AFullBacklogLeavesTheMainThreadAnUploadAFrame){
    JASPER_REQUIRE_GPU();
    test::TestTempDir dir;
    const std::vector<uint8_t> pixels(16 * 16 * 4, 0x80);
    for (const bool slow : {false, true}){
        SCOPED_TRACE(slow ? "the queue takes the frame's time" : "the queue takes the frame's bytes");
        const std::string run = slow ? "slow" : "bytes";
        Scene scene;
        Camera camera(&scene);
        camera.setPosition(0.0f, 0.0f, 6.0f);
        camera.setTarget(0.0f, 0.0f, 0.0f);
        camera.activate();
        std::vector<std::unique_ptr<Primitive>> spheres;
        std::vector<std::unique_ptr<Image>> images;
        // (the first of each has the shaders made)
        const auto spawn = [&](){
            const std::string name = run + std::to_string(spheres.size());
            spheres.push_back(std::make_unique<Primitive>(&scene));
            spheres.back()->createSphere(0.5f + 0.1f * (float)spheres.size(), 8, 8);
            spheres.back()->setTexture("backlog-" + name, TextureData(16, 16, (unsigned int)pixels.size(), ColorFormat::RGBA, 4, const_cast<uint8_t*>(pixels.data())));
            const std::string path = (std::filesystem::path(dir.path()) / (name + ".tga")).string();
            writeTga(path, 16, (uint8_t)(slow ? 60 + spheres.size() : 40 + spheres.size()));
            images.push_back(std::make_unique<Image>(&scene));
            images.back()->setSize(64, 64);
            images.back()->setTexture(path);
        };
        const auto loaded = [&](){
            return scene.getComponent<MeshComponent>(spheres.back()->getEntity()).loaded && scene.getComponent<UIComponent>(images.back()->getEntity()).loaded;
        };
        spawn();
        Engine::setScene(&scene);
        Scene* current = &scene;
        ASSERT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));

        UploadBudgetScope budget(slow ? 1ull << 30 : 1);
        std::optional<SlowUploads> slowUploads;
        if (slow)
            slowUploads.emplace();
        std::vector<sg_image> backlog;
        for (int i = 0; i < 64; i++){
            sg_image_desc desc = {};
            desc.width = 16;
            desc.height = 16;
            desc.pixel_format = SG_PIXELFORMAT_RGBA8;
            desc.data.mip_levels[0] = {pixels.data(), pixels.size()};
            backlog.push_back(SokolCmdQueue::add_command_make_image(desc));
        }
        SystemRender::commitQueue();
        spawn();
        int frames = 0;
        while (!loaded() && frames < 200){
            test::GpuEnvironment::drawFrames(1);
            frames++;
        }
        EXPECT_TRUE(loaded());
        EXPECT_GT(SystemRender::getDeferredUploadCount(), 0u) << "loaded only once the backlog was done, after " << frames << " frames";
        while (SystemRender::getDeferredUploadCount() > 0)
            SystemRender::executeQueue();
        for (sg_image image : backlog)
            sg_destroy_image(image);
        Engine::removeScene(&scene);
    }
}

// A spawned copy of a loaded model uploads nothing (its buffers are found by their source, MeshBufferPool):
// it shows in its first frame, also when the frame's budget is spent
TEST(UploadBudgetGpu, ACopyOfALoadedModelLoadsPastTheBudget){
    JASPER_REQUIRE_GPU();
    Scene scene;
    Camera camera(&scene);
    camera.setPosition(0.0f, 0.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    const std::shared_ptr<const void> source = std::make_shared<int>(0);
    std::vector<std::unique_ptr<Primitive>> spheres;
    const auto spawn = [&](float radius, bool ofTheModel) -> MeshComponent& {
        spheres.push_back(std::make_unique<Primitive>(&scene));
        spheres.back()->createSphere(radius, 8, 8);
        MeshComponent& mesh = scene.getComponent<MeshComponent>(spheres.back()->getEntity());
        if (ofTheModel){
            mesh.buffer.setShareSource(source, 1);
            mesh.indices.setShareSource(source, 2);
        }
        return mesh;
    };
    spawn(0.5f, true);
    Engine::setScene(&scene);
    Scene* current = &scene;
    ASSERT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));

    UploadBudgetScope budget(1);
    spawn(0.6f, false);
    spawn(0.7f, false);
    spawn(0.5f, true);
    test::GpuEnvironment::drawFrames(1);
    const auto loaded = [&](size_t i){ return scene.getComponent<MeshComponent>(spheres[i]->getEntity()).loaded; };
    EXPECT_FALSE(loaded(2)) << "the budget is spent";
    EXPECT_TRUE(loaded(3)) << "the copy";
    EXPECT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    Engine::removeScene(&scene);
}

// What the scene shows and loads again (a setting that changes every variant) comes back in the frame it was
// released in, whatever the budget: the budget is for what was never shown
TEST(UploadBudgetGpu, AShownMeshLoadsAgainPastTheBudget){
    JASPER_REQUIRE_GPU();
    Scene scene;
    Camera camera(&scene);
    camera.setPosition(0.0f, 0.0f, 6.0f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    Spheres spheres;
    spheres.fill(scene);
    Engine::setScene(&scene);
    Scene* current = &scene;
    ASSERT_TRUE(test::GpuEnvironment::runFrames([current](){ return current->getSystem<RenderSystem>()->isAllLoaded(); }));
    UploadBudgetScope budget(1);
    for (size_t i = 0; i < SPHERES; i++)
        spheres.mesh(scene, i).needReload = true;
    test::GpuEnvironment::drawFrames(1);
    for (size_t i = 0; i < SPHERES; i++)
        EXPECT_TRUE(spheres.mesh(scene, i).loaded && !spheres.mesh(scene, i).needReload) << "sphere " << i;
    Engine::removeScene(&scene);
}

// A loading thread frees or changes what it queued before the main thread uploads it (a scene removed, a
// mesh rebuilt): the four commands with data hold their own copy, with every level of an image
TEST(UploadBudgetGpu, AQueuedCommandKeepsTheBytesItWasGiven){
    JASPER_REQUIRE_GPU();
    onALoadingThread([](){
        const std::vector<uint8_t> want(64 + 16, 0x5A);
        std::vector<uint8_t> bytes = want;
        const auto kept = [&](const std::vector<sg_range>& ranges){
            std::fill(bytes.begin(), bytes.end(), uint8_t(0));
            size_t at = 0;
            for (const sg_range& range : ranges){
                EXPECT_EQ(std::memcmp(range.ptr, want.data() + at, range.size), 0) << "level of " << range.size << " bytes";
                at += range.size;
            }
            bytes = want;
        };
        sg_buffer_desc bufferDesc = {};
        bufferDesc.size = 64;
        bufferDesc.usage.vertex_buffer = true;
        bufferDesc.usage.immutable = true;
        bufferDesc.data = {bytes.data(), 64};
        const sg_buffer still = SokolCmdQueue::add_command_make_buffer(bufferDesc);
        kept({QueuedDataTestAccess::last().make_buffer.desc.data});

        bufferDesc.usage.immutable = false;
        bufferDesc.usage.dynamic_update = true;
        bufferDesc.data = {};
        const sg_buffer dynamic = SokolCmdQueue::add_command_make_buffer(bufferDesc);
        EXPECT_EQ(QueuedDataTestAccess::last().data, nullptr) << "nothing to copy";
        SokolCmdQueue::add_command_update_buffer(dynamic, {bytes.data(), 64});
        kept({QueuedDataTestAccess::last().update_buffer.data});

        sg_image_desc imageDesc = {};
        imageDesc.width = 4;
        imageDesc.height = 4;
        imageDesc.num_mipmaps = 2;
        imageDesc.pixel_format = SG_PIXELFORMAT_RGBA8;
        imageDesc.data.mip_levels[0] = {bytes.data(), 64};
        imageDesc.data.mip_levels[1] = {bytes.data() + 64, 16};
        const sg_image levels = SokolCmdQueue::add_command_make_image(imageDesc);
        {
            const sg_range* queued = QueuedDataTestAccess::last().make_image.desc.data.mip_levels;
            kept({queued[0], queued[1]});
        }
        imageDesc.num_mipmaps = 1;
        imageDesc.usage.dynamic_update = true;
        imageDesc.data = {};
        const sg_image changing = SokolCmdQueue::add_command_make_image(imageDesc);
        sg_image_data data = {};
        data.mip_levels[0] = {bytes.data(), 64};
        SokolCmdQueue::add_command_update_image(changing, data);
        kept({QueuedDataTestAccess::last().update_image.data.mip_levels[0]});

        SokolCmdQueue::add_command_destroy_buffer(still);
        SokolCmdQueue::add_command_destroy_buffer(dynamic);
        SokolCmdQueue::add_command_destroy_image(levels);
        SokolCmdQueue::add_command_destroy_image(changing);
    });
}

// ...and the GPU has them: the pixels of a texture whose bytes the loading thread changed before its batch
// was committed
TEST(UploadBudgetGpu, ATexturesBytesChangedBeforeItsUploadArriveAsTheyWere){
    JASPER_REQUIRE_GPU();
    constexpr int side = 8;
    TextureRender texture;
    onALoadingThread([&texture](){
        std::vector<uint8_t> pixels(side * side * 4, 0xC0);
        void* data[1] = {pixels.data()};
        size_t size[1] = {pixels.size()};
        EXPECT_TRUE(texture.createTexture("upload-owned", side, side, ColorFormat::RGBA, TextureType::TEXTURE_2D, 1, data, size,
                                          TextureFilter::NEAREST, TextureFilter::NEAREST, TextureWrap::CLAMP_TO_EDGE, TextureWrap::CLAMP_TO_EDGE));
        std::fill(pixels.begin(), pixels.end(), uint8_t(0x11));
    });
    ASSERT_TRUE(texture.isCreated());
    std::vector<uint8_t> read;
    ASSERT_TRUE(test::readTexture(texture, side, side, read));
    EXPECT_EQ(read, std::vector<uint8_t>(side * side * 4, 0xC0));
    texture.destroyTexture();
}

}  // namespace UploadBudgetGpuTest_cpp
