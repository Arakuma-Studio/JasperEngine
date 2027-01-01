// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
//
// The editor's thumbnail strand (ProjectWindow::thumbnailStep, a Background SerialQueue), and a
// game's loading thread (Engine.startAsyncThread), load models next to the main thread's frames:
// MeshSystem::loadGLTFTexture looks images up in TextureDataPool and registers new ones there, a
// Texture naming one looks its GPU texture up in TexturePool, and the pixels they let go and the
// GPU uploads they ask for go through SokolCmdQueue's cleanups and commands. The main thread does
// the same every frame. These runs have no expectation of their own beyond finishing: under
// SANITIZE=thread (docs/testing.md, Sanitizers) a race among them stops the run with its report.
// Without a sanitizer two threads writing one std::map take the process down sooner or later.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "object/Camera.h"
#include "object/Light.h"
#include "object/Model.h"
#include "object/Primitive.h"
#include "pool/ShaderPool.h"
#include "pool/TextureDataPool.h"
#include "pool/TexturePool.h"
#include "render/SystemRender.h"
#include "render/TextureRender.h"
#include "subsystem/MeshSystem.h"
#include "subsystem/RenderSystem.h"
#include "texture/Material.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"

#include "AssetIORetryClock.h"
#include "AsyncReceipts.h"
#include "BackgroundSlots.h"
#include "GpuEnvironment.h"
#include "JobsTestUtil.h"
#include "LogCapture.h"
#include "TestTempDir.h"
#include "TextureLoadTestAccess.h"
#include "io/AssetIOService.h"
#include "jobs/JobSystem.h"
#include "jobs/Primitives.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace TexturePoolThreadsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // (six images, embedded, and few enough submeshes for a preview's one mesh)
    const char* const TEXTURE_PREVIEW_MODEL = JASPER_TEST_REPO_DIR "/engine/tests/render/assets/khronos/AnisotropyRotationTest/glTF-Binary/AnisotropyRotationTest.glb";

    const char* const UNCLAIMED_IMAGE = JASPER_TEST_REPO_DIR "/engine/tests/core/fixtures/particles/textures/spark.png";

    // a one-face image whose pixels the pool's copy owns
    std::shared_ptr<std::array<TextureData, 6>> onePixelImage(uint8_t value){
        unsigned char* pixels = static_cast<unsigned char*>(std::malloc(4));
        pixels[0] = pixels[1] = pixels[2] = value;
        pixels[3] = 255;
        auto faces = std::make_shared<std::array<TextureData, 6>>();
        faces->at(0) = TextureData(1, 1, 4, ColorFormat::RGBA, 4, pixels);
        faces->at(0).setDataOwned(true);
        return faces;
    }

    void registerOnePixel(const std::string& id, uint8_t value){
        TextureDataPool::setGenerator(id, [value]() -> TextureData {
            unsigned char* pixels = static_cast<unsigned char*>(std::malloc(4));
            if (!pixels)
                return TextureData();
            pixels[0] = pixels[1] = pixels[2] = value;
            pixels[3] = 255;
            // not owned: the pool's copy owns the pixels
            return TextureData(1, 1, 4, ColorFormat::RGBA, 4, pixels);
        });
    }

    // every call of the pool a model's load makes off the main thread, on ids of its own
    void poolLoadCalls(const std::string& prefix, int iterations){
        for (int i = 0; i < iterations; i++){
            const std::string id = prefix + std::to_string(i % 16);
            // as MeshSystem::loadGLTFTexture: the pool's copy takes the pixels
            unsigned char* pixels = static_cast<unsigned char*>(std::malloc(4));
            pixels[0] = pixels[1] = pixels[2] = (uint8_t)i;
            pixels[3] = 255;
            Texture texture;
            texture.setData(id, TextureData(1, 1, 4, ColorFormat::RGBA, 4, pixels));
            TextureData& pooled = texture.getData();
            if (pooled.getData() == pixels)
                pooled.setDataOwned(true);
            else
                std::free(pixels);
            EXPECT_NE(TextureDataPool::get(id), nullptr);
            (void)TextureDataPool::generation(id);
            TextureSource source;
            (void)TextureDataPool::getSource(id, source);
            Texture named;
            named.setId(id);
            pooled.releaseImageData();
            TextureDataPool::replace(id, onePixelImage((uint8_t)i));
            TextureDataPool::invalidate(id);
            TextureDataPool::remove(id);
        }
    }

}

// what the pool is asked by two threads at once, on ids of each one's own: a map shared by both
TEST(TextureDataPoolThreads, TwoThreadsLoadImagesAtOnce){
    std::thread other([](){ poolLoadCalls("bf17-other-", 2000); });
    poolLoadCalls("bf17-main-", 2000);
    other.join();
    EXPECT_NO_ENGINE_ERRORS();
}

// the GPU textures' pool, on ids of each thread's own (no GPU texture is made: only the entries)
TEST(TextureDataPoolThreads, TwoThreadsAskForGpuTexturesAtOnce){
    const auto calls = [](const std::string& prefix){
        for (int i = 0; i < 4000; i++){
            const std::string id = prefix + std::to_string(i % 16);
            TexturePool::add(id, std::make_shared<TextureRender>());
            (void)TexturePool::get(id);
            (void)TexturePool::getKept(id);
            (void)TexturePool::holds(id, nullptr);
            TexturePool::invalidate(id);
            TexturePool::remove(id);
        }
    };
    std::thread other(calls, "bf17-other-gpu-");
    calls("bf17-main-gpu-");
    other.join();
    EXPECT_NO_ENGINE_ERRORS();
}

// What a thumbnail's model load asks the pools off the main thread (MeshSystem::loadGLTFTexture,
// Texture::setData, Texture::setId), next to the main thread's own
TEST(TextureDataPoolThreads, AModelLoadingOnItsThreadSharesThePoolsWithTheMainThread){
    std::atomic<bool> done{false};
    std::mutex uploadedMutex;
    struct Upload {
        std::shared_ptr<std::array<TextureData, 6>> images;
        std::string id;
    };
    std::vector<Upload> uploaded;
    std::thread strand([&done, &uploadedMutex, &uploaded](){
        for (int i = 0; i < 3; i++){
            Scene preview(EntityPool::System);
            Model model(&preview);
            MeshSystem::setImageDecodeMaxDimension(256);
            EXPECT_TRUE(preview.getSystem<MeshSystem>()->loadGLTF(model.getEntity(), TEXTURE_PREVIEW_MODEL, false, false, false));
            MeshSystem::setImageDecodeMaxDimension(0);
            // this preview's images, as its GPU upload holds them: their cleanups come next to
            // the next preview's load, which finds the same ones in the pool
            auto meshes = preview.getComponentArray<MeshComponent>();
            std::lock_guard<std::mutex> lock(uploadedMutex);
            for (size_t m = 0; m < meshes->size(); m++){
                MeshComponent& mesh = meshes->getComponentFromIndex(m);
                for (unsigned int s = 0; s < mesh.numSubmeshes; s++){
                    const std::string& id = mesh.submeshes[s].material.baseColorTexture.getId();
                    if (std::shared_ptr<std::array<TextureData, 6>> pooled = id.empty() ? nullptr : TextureDataPool::get(id))
                        uploaded.push_back({pooled, id});
                }
            }
        }
        done.store(true);
    });
    bool sawUpload = false;
    for (int i = 0; ; i++){
        // After the strand finishes, drain even the last uploads it queued during a frame.
        const bool finished = done.load();
        // What the cleanup after a preview's GPU upload does on the main thread (Texture::findRender).
        {
            std::lock_guard<std::mutex> lock(uploadedMutex);
            for (const Upload& upload : uploaded){
                TextureDataPool::releasePixels(upload.images, 0, upload.id);
                sawUpload = true;
            }
            uploaded.clear();
        }
        const std::string id = "bf17-main-" + std::to_string(i % 16);
        TextureDataPool::replace(id, onePixelImage((uint8_t)i));
        EXPECT_NE(TextureDataPool::get(id), nullptr);
        // a GPU texture made and let go (none is made here: only the pool's entry)
        TexturePool::add(id, std::make_shared<TextureRender>());
        (void)TexturePool::get(id);
        (void)TexturePool::holds(id, nullptr);
        TexturePool::remove(id);
        TextureDataPool::invalidate(id);
        if (finished) break;
    }
    strand.join();
    EXPECT_TRUE(sawUpload) << "the model supplied no image for the main thread to release";
    EXPECT_NO_ENGINE_ERRORS();
}

// A build nobody takes: its job ended with pixels nobody owns yet, and the id is invalidated or
// removed before a load comes for them. They go with it: under SANITIZE=address a leak of them
// fails the run at its end (a generator's pixels, a decoded file's).
TEST(TextureDataPoolThreads, ABuildNobodyTakesFreesItsPixels){
    const bool wasAsync = Engine::isAsyncLoading();
    Engine::setAsyncLoading(true);
    for (int round = 0; round < 4; round++){
        const std::string id = "bf18-unclaimed-" + std::to_string(round);
        registerOnePixel(id, (uint8_t)round);
        EXPECT_EQ(TextureDataPool::loadGenerated(id).state, ResourceLoadState::Loading);
        TextureLoadTestAccess::wait(id);
        EXPECT_EQ(TextureDataPool::getLoadingCount(), 0u);
        if (round % 2)
            TextureDataPool::invalidate(id);
        else
            TextureDataPool::remove(id);

        const std::string fileId = "bf18-unclaimed-file-" + std::to_string(round);
        std::array<std::string, 6> paths;
        paths[0] = UNCLAIMED_IMAGE;
        EXPECT_EQ(TextureDataPool::loadFromFile(fileId, paths, 1).state, ResourceLoadState::Loading);
        TextureLoadTestAccess::wait(fileId);
        EXPECT_EQ(TextureDataPool::getLoadingCount(), 0u);
        if (round % 2)
            TextureDataPool::invalidate(fileId);
        else
            TextureDataPool::remove(fileId);
    }
    Engine::setAsyncLoading(wasAsync);
    EXPECT_NO_ENGINE_ERRORS();
}

// Async loading turned off (Play starts with the project's setting off) while an image still loads in
// the background: the call loads it, and the load nobody takes leaves nothing behind
TEST(TextureDataPoolThreads, ALoadInTheCallEndsTheBackgroundOneOfItsFile){
    const bool wasAsync = Engine::isAsyncLoading();
    const std::string id = "sync-after-async";
    std::array<std::string, 6> paths;
    paths[0] = UNCLAIMED_IMAGE;
    Engine::setAsyncLoading(true);
    EXPECT_EQ(TextureDataPool::loadFromFile(id, paths, 1).state, ResourceLoadState::Loading);
    EXPECT_TRUE(TextureLoadTestAccess::pending(id));
    Engine::setAsyncLoading(false);
    EXPECT_EQ(TextureDataPool::loadFromFile(id, paths, 1).state, ResourceLoadState::Finished);
    EXPECT_FALSE(TextureLoadTestAccess::pending(id));
    EXPECT_FALSE(TextureDataPool::isLoading(id));
    while (TextureLoadTestAccess::stoppingCount() > 0){
        TextureDataPool::update();
        std::this_thread::yield();
    }
    TextureDataPool::remove(id);
    Engine::setAsyncLoading(wasAsync);
    EXPECT_NO_ENGINE_ERRORS();
}

// A file changed while its first load runs (or before anything took it): the reload's image is the
// one that stays. The load it overtook has no taker left: it is not waited for, it frees its pixels,
// and a later read of the released image (a CPU reader after the upload) gets the new file.
TEST(TextureDataPoolThreads, AReloadDuringALoadKeepsTheNewImage){
    struct AsyncLoads {
        const bool was = Engine::isAsyncLoading();
        AsyncLoads(){ Engine::setAsyncLoading(true); }
        ~AsyncLoads(){
            setTextureDecodeHook(nullptr);
            Engine::setAsyncLoading(was);
        }
    } asyncLoads;
    TestTempDir dir("reload_during_load");
    // an uncompressed 1x1 BGR TGA
    const auto write = [](const std::string& file, uint8_t red, uint8_t green){
        const uint8_t bytes[] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 24, 0, 0, green, red};
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    };
    const auto pixel = [](const TextureLoadResult& loaded, int channel){
        return loaded.data ? (int)static_cast<unsigned char*>(loaded.data->at(0).getData())[channel] : -1;
    };
    for (const bool decoding : {true, false}){
        SCOPED_TRACE(decoding ? "the load's decode is running" : "the load is finished and not taken");
        const std::string file = (dir.path() / (decoding ? "running.tga" : "finished.tga")).generic_string();
        const std::string other = (dir.path() / (decoding ? "other1.tga" : "other2.tga")).generic_string();
        const std::array<std::string, 6> paths = {file, "", "", "", "", ""};
        const std::array<std::string, 6> otherPaths = {other, "", "", "", "", ""};
        write(file, 255, 0);
        write(other, 255, 0);
        struct Gate {
            jobs::Event started, go;
            std::atomic<bool> gaveUp{false};
        };
        auto gate = std::make_shared<Gate>();
        if (!decoding)
            gate->go.set();
        setTextureDecodeHook([gate, file](const std::string& decoded){
            if (decoded != file)
                return;
            gate->started.set();
            if (!gate->go.waitFor(20000))
                gate->gaveUp = true;
        });
        ASSERT_EQ(TextureDataPool::loadFromFile(file, paths, 1).state, ResourceLoadState::Loading);
        ASSERT_EQ(TextureDataPool::loadFromFile(other, otherPaths, 1).state, ResourceLoadState::Loading);
        const jobs::TaskRef overtaken = TextureLoadTestAccess::pending(file);
        ASSERT_TRUE(overtaken);
        // (its bytes are read by now, the old file's)
        ASSERT_TRUE(gate->started.waitFor(20000));
        if (!decoding)
            overtaken.wait();

        write(file, 0, 255);
        TextureSource source;
        ASSERT_TRUE(TextureDataPool::getSource(file, source));
        auto reloaded = TextureDataPool::shareDecoded(TextureDataPool::decode(file, source));
        // until the new image is there the load counts (a screenshot waits for it), and not after: who
        // sees nothing loading finds the image
        std::atomic<bool> watching{false}, nothingThere{false};
        std::thread watcher;
        if (decoding){
            EXPECT_TRUE(TextureDataPool::isLoading(file));
            EXPECT_EQ(TextureDataPool::get(file), nullptr);
            watcher = std::thread([&]{
                do{
                    watching = true;
                }while (TextureDataPool::isLoading(file));
                const auto shown = TextureDataPool::get(file);
                nothingThere = !shown || !shown->at(0).getData();
            });
            while (!watching)
                std::this_thread::yield();
        }
        TextureDataPool::replace(file, reloaded);
        if (watcher.joinable())
            watcher.join();
        EXPECT_FALSE(nothingThere) << "nothing loads and there is no image";
        EXPECT_FALSE(gate->gaveUp) << "the reload waited for the decode it overtook";
        EXPECT_FALSE(TextureLoadTestAccess::pending(file)) << "the overtaken load still waits for a taker";
        EXPECT_FALSE(TextureDataPool::isLoading(file));
        TextureLoadResult shown = TextureDataPool::loadFromFile(file, paths, 1);
        ASSERT_EQ(shown.state, ResourceLoadState::Finished);
        EXPECT_EQ(pixel(shown, 1), 255);

        gate->go.set();
        overtaken.wait();
        TextureDataPool::update();
        EXPECT_EQ(TextureLoadTestAccess::stoppingCount(), 0u) << "the overtaken load keeps its pixels";

        // what an upload does with pixels nobody reads, then a reader of them
        shown.data->at(0).releaseImageData();
        TextureLoadResult again = TextureDataPool::loadFromFile(file, paths, 1);
        if (again.state == ResourceLoadState::Loading){
            TextureLoadTestAccess::wait(file);
            again = TextureDataPool::loadFromFile(file, paths, 1);
        }
        ASSERT_EQ(again.state, ResourceLoadState::Finished);
        EXPECT_EQ(pixel(again, 0), 0) << "the old file's red";
        EXPECT_EQ(pixel(again, 1), 255) << "not the new file's green";

        // a load no reload touched ends as ever
        TextureLoadTestAccess::wait(other);
        const TextureLoadResult untouched = TextureDataPool::loadFromFile(other, otherPaths, 1);
        ASSERT_EQ(untouched.state, ResourceLoadState::Finished);
        EXPECT_EQ(pixel(untouched, 0), 255);
        setTextureDecodeHook(nullptr);
        shown.data.reset();
        again.data.reset();
        TextureDataPool::remove(file);
        TextureDataPool::remove(other);
    }
    EXPECT_NO_ENGINE_ERRORS();
}

// What holds a load's decode in a test holds the decode of a reload or a cook's swap too: with only the
// load held, the swap brings the image and the test holds nothing. A decode the main thread waits for
// is not held
TEST(TextureDataPoolThreads, AReloadsDecodeOnAWorkerIsHeldAsALoadsIs){
    TestTempDir dir("held_reload");
    const std::string file = (dir.path() / "held.tga").generic_string();
    const uint8_t bytes[] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 24, 0, 0, 255, 0};
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    TextureSource source;
    source.paths[0] = file;
    source.numFaces = 1;
    struct HookScope { ~HookScope(){ setTextureDecodeHook(nullptr); } } hookScope;
    auto held = std::make_shared<std::atomic<int>>(0);
    setTextureDecodeHook([held, file](const std::string& decoded){
        if (decoded == file) ++*held;
    });
    TextureDataPool::decode(file, source);
    EXPECT_EQ(*held, 0);
    auto started = std::make_shared<jobs::Event>();
    const auto reload = jobs::submit([file, source, started]{
        TextureDataPool::decode(file, source);
        started->set();
    });
    // (not reload.wait(): this thread would run the job itself)
    ASSERT_TRUE(started->waitFor(20000));
    reload.wait();
    EXPECT_EQ(*held, 1);
}

// A wait that gives up names each texture load's state and age, so one occurrence tells a stuck
// load from a slow one: its read queued (no slot), its read running (here held in the missing
// file's retry), its decode not run yet (every worker busy)
TEST(TextureDataPoolThreads, AStalledLoadSaysItsState){
    const bool wasAsync = Engine::isAsyncLoading();
    Engine::setAsyncLoading(true);
    TestTempDir dir("load_state");
    const std::string file = (dir.path() / "stalled.png").string();
    const std::array<std::string, 6> paths = {file, "", "", "", "", ""};
    auto describes = [](const std::string& words){
        const std::string text = Engine::describeNotLoaded();
        EXPECT_NE(text.find("stalled.png (" + words), std::string::npos) << text;
    };

    // Follow one load from its queued read to its queued decode. The missing file
    // holds the reader between attempts until the test supplies the image.
    jobs::Event reading, retry;
    AssetIORetryClock clock([&](const std::string& attempted){
        if (attempted == file){
            reading.set();
            retry.wait();
        }
    });
    // (the load of the test before this one may be ready with its slot not given back yet)
    OnlyBackgroundSlot slot(testsupport::hangGuardSeconds());
    EXPECT_EQ(TextureDataPool::loadFromFile(file, paths, 1).state, ResourceLoadState::Loading);
    describes("file read queued");
    slot.release();
    reading.wait();
    describes("file read running");

    jobs::Event go;
    jobs::Semaphore started;
    std::vector<jobs::Task<void>> busy;
    const int workers = jobs::system().getWorkerCount();
    for (int i = 0; i < workers; i++){
        busy.push_back(jobs::submit([&]{
            started.release();
            go.wait();
        }, {jobs::Lane::High, jobs::GateClass::Default, "hold-worker"}));
    }
    for (int i = 0; i < workers; i++) started.acquire();
    auto& io = AssetIOService::instance();
    const int readers = io.stats().readers;
    std::error_code ec;
    std::filesystem::copy_file(UNCLAIMED_IMAGE, file, ec);
    EXPECT_FALSE(ec) << ec.message();
    retry.set();
    // Joining the reader hands its claimed read to the still-busy workers.
    io.stop();
    describes("decoding (waiting on 1 input(s))");
    io.start(readers);
    go.set();
    for (auto& task : busy) task.wait();
    TextureLoadTestAccess::wait(file);
    EXPECT_EQ(TextureDataPool::loadFromFile(file, paths, 1).state, ResourceLoadState::Finished);
    TextureDataPool::remove(file);
    Engine::setAsyncLoading(wasAsync);
}

// A thumbnail's preview on its strand next to the frames, every step as ProjectWindow takes it
// (thumbnailStep off the main thread, processModelThumbnails on it), several times over: the
// strand loads the model into a preview scene of its own and asks the main thread to draw it. The
// main thread draws frames and, between them, makes and replaces images as a hot reload does; it
// frees a preview after it was drawn, while the strand waits for that. (It keeps its GPU objects
// between frames: the strand's Engine::executeSceneOnce takes the frames' semaphore for its GPU
// work, what the main thread frees outside a frame is another matter.)
TEST(TextureDataPoolThreadsGpu, APreviewOnItsStrandSharesThePoolsWithTheFrames){
    JASPER_REQUIRE_GPU();
    // (what the frames leave made goes with them below: the suites after this one make their own)
    struct LeavesNoShaders {
        ~LeavesNoShaders(){
            GpuEnvironment::drawFrames(2);
            ShaderPool::clearUnused();
        }
    } leavesNoShaders;
    Scene scene;
    Camera camera(&scene);
    camera.setType(CameraType::CAMERA_PERSPECTIVE);
    camera.setPosition(0.0f, 2.2f, 2.6f);
    camera.setTarget(0.0f, 0.0f, 0.0f);
    camera.activate();
    Light sun(&scene);
    sun.setType(LightType::DIRECTIONAL);
    sun.setDirection(-0.5f, -1.0f, -0.3f);
    sun.setShadows(false);
    Primitive plane(&scene);
    plane.createPlane(1.0f, 1.0f);
    Engine::setScene(&scene);

    struct Preview {
        Scene scene{EntityPool::System};
        Camera camera{&scene};
        Light light{&scene};
        Model model{&scene};
    };
    constexpr int previews = 3;
    std::atomic<Preview*> drawn{nullptr};
    std::atomic<bool> strandDone{false};
    jobs::Semaphore released;
    std::thread strand([&](){
        for (int i = 0; i < previews; i++){
            Preview* preview = nullptr;
            {
                Engine::AsyncThreadScope loadScope;
                MeshSystem::setImageDecodeMaxDimension(256);
                preview = new Preview();
                preview->scene.setCamera(&preview->camera);
                preview->camera.setType(CameraType::CAMERA_PERSPECTIVE);
                preview->camera.setFramebufferSize(64, 64);
                preview->camera.setRenderToTexture(true);
                preview->light.setType(LightType::DIRECTIONAL);
                const bool loaded = preview->model.loadModel(TEXTURE_PREVIEW_MODEL);
                MeshSystem::setImageDecodeMaxDimension(0);
                EXPECT_TRUE(loaded);
                {
                    Engine::AsyncThreadScope drawScope;
                    Engine::executeSceneOnce(&preview->scene);
                }
            }
            drawn.store(preview);
            released.acquire();
        }
        strandDone.store(true);
    });

    // the frames, until the strand is done (a commit of its queue waits for one, so it never
    // finishes without them)
    int frame = 0;
    while (!strandDone.load()){
        const std::string id = "bf17-frame-" + std::to_string(frame % 8);
        frame++;
        registerOnePixel(id, (uint8_t)frame);
        Material material;
        Texture named;
        named.setId(id);
        material.baseColorTexture = named;
        plane.setMaterial(material);
        GpuEnvironment::drawFrames(1);
        TextureDataPool::replace(id, onePixelImage((uint8_t)frame));
        TexturePool::invalidate(id);
        GpuEnvironment::drawFrames(1);

        Preview* preview = drawn.load();
        if (preview && !Engine::isSceneRunning(&preview->scene)){
            Engine::removeScene(&preview->scene);
            delete preview;
            drawn.store(nullptr);
            released.release();
        }
    }
    strand.join();
    GpuEnvironment::drawFrames(2);
    Engine::removeScene(&scene);
    // The last frames' replacements leave generated loads that no frame claimed. A later scene
    // switch would stop them as the next test's own.
    for (int i = 0; i < 8; i++)
        TextureDataPool::remove("bf17-frame-" + std::to_string(i));
    EXPECT_NO_ENGINE_ERRORS();
}

// The cleanups of the render queue: a thread working under Engine::AsyncThreadScope queues them (the
// release of an upload's pixels, an entry's last reference on the strand: shareDecoded's deleter)
// while the main thread runs the batch it committed (SokolCmdQueue::process_cleanups)
TEST(TextureDataPoolThreadsGpu, TheRenderQueuesCleanupsComeFromAnotherThreadDuringItsExecution){
    JASPER_REQUIRE_GPU();
    std::atomic<int> ran{0};
    std::atomic<bool> done{false};
    std::thread strand([&ran, &done](){
        {
            Engine::AsyncThreadScope scope;
            for (int batch = 0; batch < 200; batch++){
                for (int i = 0; i < 32; i++)
                    SystemRender::scheduleCleanup([](void* counter){ static_cast<std::atomic<int>*>(counter)->fetch_add(1); }, &ran);
                Engine::commitThreadQueue();
            }
        }
        // (the scope's end commits once more, and waits for the batch before: the main thread
        // executes them until here)
        done.store(true);
    });
    while (!done.load())
        SystemRender::executeQueue();
    strand.join();
    for (int frame = 0; frame < 8; frame++)
        SystemRender::executeQueue();
    EXPECT_EQ(ran.load(), 200 * 32);
    EXPECT_NO_ENGINE_ERRORS();
}

// An upload a thread queued under Engine::AsyncThreadScope reads the pool's pixels when the main thread
// runs it: a Texture of the same image the main thread makes meanwhile (another sampler, so a GPU
// texture of its own, made at once) keeps them until then, though it lets them go after its upload
// (releaseDataAfterLoad). It freed them at once: the queued upload read freed pixels (a Project window
// thumbnail's preview of a model whose image the scene's model drew too, nightly 50961662537).
TEST(TextureDataPoolThreadsGpu, AMainThreadUploadKeepsThePixelsAQueuedUploadOfTheImageReads){
    JASPER_REQUIRE_GPU();
    const std::string id = "fx-meshcolors-shared-image";
    {
        unsigned char* pixels = static_cast<unsigned char*>(std::malloc(16 * 16 * 4));
        for (int i = 0; i < 16 * 16 * 4; i++)
            pixels[i] = (unsigned char)i;
        Texture loaded;
        loaded.setData(id, TextureData(16, 16, 16 * 16 * 4, ColorFormat::RGBA, 4, pixels));
        TextureData& pooled = loaded.getData();
        if (pooled.getData() == pixels)
            pooled.setDataOwned(true);
        else
            std::free(pixels);
    }
    const auto pixelsKept = [&id]() {
        std::shared_ptr<std::array<TextureData, 6>> pooled = TextureDataPool::get(id);
        return pooled && pooled->at(0).hasPixels();
    };
    ASSERT_TRUE(pixelsKept());

    std::atomic<bool> queued{false};
    std::atomic<bool> commit{false};
    std::atomic<bool> done{false};
    Texture onStrand;
    std::thread strand([&]() {
        {
            Engine::AsyncThreadScope scope;
            onStrand.setId(id);
            onStrand.setMinFilter(TextureFilter::NEAREST);
            onStrand.setMagFilter(TextureFilter::NEAREST);
            EXPECT_NE(onStrand.getRender(nullptr), nullptr);
            queued.store(true);
            // the scope open: its upload waits uncommitted
            while (!commit.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        done.store(true);
    });
    while (!queued.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    Texture onMain;
    onMain.setId(id);
    TextureRender* made = onMain.getRender(nullptr);
    ASSERT_NE(made, nullptr);
    EXPECT_TRUE(made->isCreated()) << "the main thread makes its GPU texture at once";
    EXPECT_TRUE(pixelsKept()) << "the strand's queued upload has not run: the pixels it reads stay";

    commit.store(true);
    while (!done.load())
        SystemRender::executeQueue();
    strand.join();
    for (int frame = 0; frame < 4; frame++)
        SystemRender::executeQueue();
    TextureRender* strandMade = onStrand.getRender(nullptr);
    EXPECT_TRUE(strandMade && strandMade->isCreated()) << "the queued upload ran";
    EXPECT_FALSE(pixelsKept()) << "and the pixels went once it had";

    onStrand.destroy();
    onMain.destroy();
    TextureDataPool::remove(id);
    EXPECT_NO_ENGINE_ERRORS();
}

// A loading thread between its look at the pool's pixels and the queue's copy of them: the main thread's
// upload of the same image doesn't release them, and lets them go in a later frame (#1439)
TEST(TextureDataPoolThreadsGpu, AMainThreadUploadLeavesThePixelsALoadingThreadIsReading){
    JASPER_REQUIRE_GPU();
    const std::string id = "fx-asyncown-read-image";
    {
        unsigned char* pixels = static_cast<unsigned char*>(std::calloc(4, 1));
        Texture loaded;
        loaded.setData(id, TextureData(1, 1, 4, ColorFormat::RGBA, 4, pixels));
        TextureData& pooled = loaded.getData();
        if (pooled.getData() == pixels)
            pooled.setDataOwned(true);
        else
            std::free(pixels);
    }
    const auto pixelsKept = [&id]() {
        std::shared_ptr<std::array<TextureData, 6>> pooled = TextureDataPool::get(id);
        return pooled && pooled->at(0).hasPixels();
    };
    std::atomic<bool> reading{false};
    std::atomic<bool> finish{false};
    std::thread strand([&]() {
        TextureDataPool::PixelReadScope scope;
        reading.store(true);
        while (!finish.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });
    while (!reading.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    Texture onMain;
    onMain.setId(id);
    TextureRender* made = onMain.getRender(nullptr);
    EXPECT_TRUE(made && made->isCreated());
    // (no batch is committed: the frames of a game whose loading thread has ended)
    const auto frames = []() {
        for (int frame = 0; frame < 4; frame++)
            SystemRender::executeQueue();
    };
    frames();
    EXPECT_TRUE(pixelsKept()) << "the strand may be copying them";
    finish.store(true);
    strand.join();
    frames();
    EXPECT_FALSE(pixelsKept());

    onMain.destroy();
    TextureDataPool::remove(id);
    EXPECT_NO_ENGINE_ERRORS();
}

}  // namespace TexturePoolThreadsTest_cpp
