// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T6 R33, R37: a generated volume opened again holds what it held. A preset's base is rebuilt from the
// file's description; a base no description rebuilds goes in the file whole.

#include "VoxelTestScene.h"

#include "support/QueuedEditorHost.h"
#include "command/UndoTimeline.h"
#include "command/type/VoxelEditCmd.h"
#include "component/TerrainComponent.h"
#include "pool/TextureDataPool.h"
#include "voxel/VoxelGeneration.h"
#include "voxel/VoxelGenerationTask.h"
#include "voxel/VoxelVolumeOps.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace VoxelGenerationTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::voxeltest;

namespace {

    // An editor's host that counts the main-thread tasks asked of it: each wakes a sleeping editor
    class CountingHost : public EditorHost {
    public:
        std::atomic<int> tasks{0};
        void enqueueMainThreadTask(std::function<void()> task) override {
            {
                std::lock_guard<std::mutex> lock(mutex);
                tasks++;
            }
            asked.notify_all();
            EditorHost::enqueueMainThreadTask(std::move(task));
        }
        // the task's worker asks for its wake only once it has ended: then the next poll finishes it
        bool waitForTask() {
            std::unique_lock<std::mutex> lock(mutex);
            return asked.wait_for(lock, std::chrono::seconds(60), [this]() { return tasks.load() > 0; });
        }

    private:
        std::mutex mutex;
        std::condition_variable asked;
    };

    class VoxelGenerate : public VoxelSceneTest {
    protected:
        // The poll that finishes the task. A wake does not say whose it is: the file watcher asks for one too
        // when it sees the volume's new file, and a poll taken then finds the worker still running
        static bool pollUntilFinished(VoxelGenerationTask& task, VoxelGenerateResult& result) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            while (!task.poll(result)) {
                if (std::chrono::steady_clock::now() > deadline) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return true;
        }

        // Generates on the fixture's volume, saves it, and reads the file back as a new asset
        std::shared_ptr<VoxelAsset> generateAndReopen(const VoxelGenerateRequest& request, uint64_t& generated) {
            VoxelGenerateResult result;
            const std::shared_ptr<VoxelGeneration> generation = VoxelGeneration::prepare(sceneProject->scene, owner, request, result);
            EXPECT_TRUE(generation && result.ok) << result.error << ": " << result.message;
            if (!generation) return nullptr;
            generation->run(nullptr, nullptr);
            EXPECT_TRUE(generation->finish(sceneProject->scene, nullptr).ok);
            generated = hash();
            std::string error;
            EXPECT_TRUE(saveVoxelAsset(*asset, &error)) << error;
            VoxelAssets::forget(assetPath);
            return VoxelAssets::acquire(assetPath);
        }
    };

}

TEST_F(VoxelGenerate, ReopenedPresetIsTheSame) {
    addVolume();
    for (const char* preset : {"caves", "overhangs"}) {
        VoxelGenerateRequest request;
        request.source = "preset";
        request.preset = preset;
        request.seed = 7;
        request.sizeScale = 0.75;
        request.keepEdits = false;
        uint64_t generated = 0;
        const std::shared_ptr<VoxelAsset> reopened = generateAndReopen(request, generated);
        ASSERT_NE(reopened, nullptr) << preset;
        ASSERT_NE(reopened->store, nullptr) << preset;
        EXPECT_TRUE(reopened->baseResolved) << preset;
        EXPECT_EQ(voxel::contentHash(*reopened->store), generated) << preset;
        // the next round works on the asset the system holds
        system->update(0.0);
        asset = system->getAsset(owner);
    }
}

TEST_F(VoxelGenerate, BaseNoDescriptionRebuildsIsStoredWhole) {
    addVolume();
    // a blend with a Terrain the volume is not attached to: nothing but the blocks can say what it was
    Scene* scene = sceneProject->scene;
    const Entity terrainEntity = scene->createEntity();
    scene->addComponent<Transform>(terrainEntity, {});
    Transform& transform = scene->getComponent<Transform>(terrainEntity);
    transform.position = Vector3(32.0f, 0.0f, 32.0f);
    transform.worldPosition = transform.position;
    transform.modelMatrix = Matrix4::translateMatrix(transform.position);
    std::vector<unsigned char> heights(64 * 64);
    for (size_t i = 0; i < heights.size(); i++) heights[i] = static_cast<unsigned char>(100 + (i * 7) % 40);
    TerrainComponent terrain;
    terrain.terrainSize = 64.0f;
    terrain.maxHeight = 60.0f;
    terrain.heightMap.setData("voxel-generate-height", TextureData(64, 64, static_cast<unsigned int>(heights.size()), ColorFormat::RED, 1, heights.data()));
    terrain.heightMap.setReleaseDataAfterLoad(false);
    scene->addComponent<TerrainComponent>(terrainEntity, terrain);

    VoxelGenerateRequest request;
    request.source = "terrain";
    request.terrain = terrainEntity;
    request.keepEdits = false;
    const uint64_t before = hash();
    uint64_t generated = 0;
    const std::shared_ptr<VoxelAsset> reopened = generateAndReopen(request, generated);
    EXPECT_NE(generated, before) << "the terrain's shape, not the solid ground it replaced";
    ASSERT_NE(reopened, nullptr);
    ASSERT_NE(reopened->store, nullptr);
    EXPECT_EQ(reopened->generator.kind, "baked");
    EXPECT_EQ(reopened->generator.otherKind, "terrain");
    EXPECT_TRUE(reopened->baseResolved);
    EXPECT_EQ(voxel::contentHash(*reopened->store), generated);
    TextureDataPool::remove("voxel-generate-height");
}

// The panel polls the task in its frames, which an idle editor does not draw: the finished worker asks
// for one
TEST_F(VoxelGenerate, FinishedTaskWakesAnIdleEditor) {
    addVolume();
    system->finishPendingWork();
    editor::test::QueuedEditorHost host;
    editor::test::HostScope scope(host);
    VoxelGenerationTask task;
    VoxelGenerateRequest request;
    request.source = "preset";
    request.preset = "caves";
    request.seed = 3;
    std::string error;
    ASSERT_TRUE(task.start(project.get(), sceneProject->id, owner, request, false, error)) << error;
    ASSERT_TRUE(host.waitForTask());
    host.processMainThreadTasks();
    VoxelGenerateResult result;
    ASSERT_TRUE(pollUntilFinished(task, result));
    EXPECT_TRUE(result.ok) << result.error;
}

// A Cancel after the worker ended but before the poll that finishes it wins: the volume, its version,
// its saved state and the undo history stay as they were, and the result says cancelled
TEST_F(VoxelGenerate, CancelBeforeThePollAppliesNothing) {
    addVolume();
    system->finishPendingWork();
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    ASSERT_NE(history, nullptr);
    CountingHost host;
    EditorHost& previous = getEditorHost();
    setEditorHost(&host);
    const uint64_t hashBefore = hash();
    const uint64_t versionBefore = asset->store->version();
    const bool dirtyBefore = asset->dirty;
    const size_t stepsBefore = history->position();

    VoxelGenerationTask task;
    VoxelGenerateRequest request;
    request.source = "preset";
    request.preset = "caves";
    request.seed = 3;
    std::string error;
    ASSERT_TRUE(task.start(project.get(), sceneProject->id, owner, request, true, error)) << error;
    const bool ended = host.waitForTask();
    task.cancel();
    VoxelGenerateResult result;
    const bool finished = pollUntilFinished(task, result);
    setEditorHost(&previous);

    ASSERT_TRUE(ended) << "the worker never asked for the poll that finishes it";
    ASSERT_TRUE(finished);
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(result.error, "cancelled");
    EXPECT_EQ(hash(), hashBefore) << "a cancelled generation changed the volume";
    EXPECT_EQ(asset->store->version(), versionBefore) << "a cancelled generation bumped the store's version";
    EXPECT_EQ(asset->dirty, dirtyBefore) << "a cancelled generation marked the volume unsaved";
    EXPECT_EQ(history->position(), stepsBefore) << "a cancelled generation added an undo step";
}

// A Cancel after the poll applied it is too late: the result stays ok, and its one undo step puts the
// volume back
TEST_F(VoxelGenerate, CancelAfterThePollKeepsItsUndoStep) {
    addVolume();
    system->finishPendingWork();
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    ASSERT_NE(history, nullptr);
    CountingHost host;
    EditorHost& previous = getEditorHost();
    setEditorHost(&host);
    const uint64_t hashBefore = hash();
    const size_t stepsBefore = history->position();

    VoxelGenerationTask task;
    VoxelGenerateRequest request;
    request.source = "preset";
    request.preset = "caves";
    request.seed = 3;
    std::string error;
    ASSERT_TRUE(task.start(project.get(), sceneProject->id, owner, request, true, error)) << error;
    const bool ended = host.waitForTask();
    VoxelGenerateResult result;
    const bool finished = pollUntilFinished(task, result);
    task.cancel();
    setEditorHost(&previous);

    ASSERT_TRUE(ended) << "the worker never asked for the poll that finishes it";
    ASSERT_TRUE(finished);
    EXPECT_TRUE(result.ok) << result.error << ": " << result.message;
    EXPECT_NE(hash(), hashBefore) << "the caves are not the solid ground they replaced";
    ASSERT_EQ(history->position(), stepsBefore + 1) << "the applied generation has no undo step";
    const uint64_t generated = hash();
    const std::string generator = voxel::generatorToJson(asset->generator);
    EXPECT_TRUE(history->undo());
    EXPECT_EQ(hash(), hashBefore);
    EXPECT_TRUE(history->redo());
    EXPECT_EQ(hash(), generated);
    EXPECT_EQ(voxel::generatorToJson(asset->generator), generator) << "what the file says its base is";
}

// The steps of a content another program's file replaced go with it: undone, they would write the old
// blocks over the new ones
TEST_F(VoxelGenerate, StepsGoWhenTheFileIsReadAgain) {
    addVolume();
    system->finishPendingWork();
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    ASSERT_NE(history, nullptr);
    history->clear();
    const std::string theirs = jasperengine::test::TestTempDir::read(assetFile());

    editor::test::QueuedEditorHost host;
    editor::test::HostScope scope(host);
    VoxelGenerationTask task;
    VoxelGenerateRequest request;
    request.source = "preset";
    request.preset = "caves";
    request.seed = 3;
    std::string error;
    ASSERT_TRUE(task.start(project.get(), sceneProject->id, owner, request, true, error)) << error;
    ASSERT_TRUE(host.waitForTask());
    VoxelGenerateResult result;
    ASSERT_TRUE(pollUntilFinished(task, result));
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(history->entries().size(), 1u);
    ASSERT_TRUE(saveVoxelAsset(*asset, &error)) << error;

    jasperengine::test::TestTempDir::write(assetFile(), theirs);
    ASSERT_TRUE(reloadVoxelVolumeFile(*project, assetPath));
    system->update(0.0);
    asset = system->getAsset(owner);
    ASSERT_NE(asset, nullptr);
    const uint64_t read = hash();
    EXPECT_TRUE(history->entries().empty());
    history->undo();
    EXPECT_EQ(hash(), read);
    EXPECT_FALSE(asset->dirty);

    // Apply to Voxel Size, a step of two commands: the Scale's stays, the volume's has nothing to act on.
    // The step before it is of the content Apply to Voxel Size replaced, and goes too
    ASSERT_TRUE(history->addCommandNoMerge(new VoxelEditCmd(project.get(), sceneProject->id, owner, "Dig Sphere", edit(1))));
    sceneProject->scene->getComponent<Transform>(owner).scale = Vector3(2.0f, 2.0f, 2.0f);
    ASSERT_TRUE(applyScaleToVoxelSize(project.get(), sceneProject->id, owner, &error)) << error;
    system->update(0.0);
    ASSERT_EQ(history->entries().size(), 2u);
    ASSERT_TRUE(reloadVoxelVolumeFile(*project, assetPath));
    EXPECT_EQ(history->entries().size(), 1u) << "a step of a content nothing shows any more stayed";
    system->update(0.0);
    asset = system->getAsset(owner);
    ASSERT_NE(asset, nullptr);
    history->undo();
    system->update(0.0);
    EXPECT_EQ(system->getAsset(owner), asset) << "the step put its own bytes over what was read";
    EXPECT_FALSE(system->getAsset(owner)->dirty);
}

// A jump in the Undo History window takes several steps with no update between them: an Apply to Voxel
// Size on the way leaves the volume showing nothing yet, and the steps beyond it are taken all the same
TEST_F(VoxelGenerate, JumpOverApplyToVoxelSize) {
    addVolume();
    system->finishPendingWork();
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    ASSERT_NE(history, nullptr);
    history->clear();
    const auto content = [&]() {
        system->update(0.0);
        const std::shared_ptr<VoxelAsset> shown = system->getAsset(owner);
        if (!shown || !shown->store) return std::string("nothing");
        return std::to_string(voxel::contentHash(*shown->store)) + " " + std::to_string(shown->store->desc().voxelSize) + " " +
               voxel::generatorToJson(shown->generator);
    };
    const auto dig = [&](int index) {
        return history->addCommandNoMerge(new VoxelEditCmd(project.get(), sceneProject->id, owner, "Dig Sphere", edit(index)));
    };

    std::vector<std::string> states{content()};
    ASSERT_TRUE(dig(1));
    states.push_back(content());
    editor::test::QueuedEditorHost host;
    editor::test::HostScope scope(host);
    VoxelGenerationTask task;
    VoxelGenerateRequest request;
    request.source = "preset";
    request.preset = "caves";
    request.seed = 3;
    std::string error;
    ASSERT_TRUE(task.start(project.get(), sceneProject->id, owner, request, true, error)) << error;
    ASSERT_TRUE(host.waitForTask());
    VoxelGenerateResult result;
    ASSERT_TRUE(pollUntilFinished(task, result));
    ASSERT_TRUE(result.ok) << result.error;
    states.push_back(content());
    sceneProject->scene->getComponent<Transform>(owner).scale = Vector3(2.0f, 2.0f, 2.0f);
    ASSERT_TRUE(applyScaleToVoxelSize(project.get(), sceneProject->id, owner, &error)) << error;
    states.push_back(content());
    ASSERT_TRUE(dig(3));
    states.push_back(content());
    ASSERT_EQ(history->entries().size(), 4u);
    std::vector<uint64_t> ids{0};
    for (const UndoEntry* entry : history->entries()) ids.push_back(entry->info.id);
    for (size_t i = 1; i < states.size(); i++) ASSERT_NE(states[i - 1], states[i]) << "step " << i << " changes nothing";

    std::string why;
    for (size_t i = 0; i + 1 < states.size(); i++) {
        ASSERT_TRUE(UndoTimeline::jumpTo(sceneProject->id, ids[i], &why)) << why;
        EXPECT_EQ(content(), states[i]) << "undone to state " << i;
        ASSERT_TRUE(UndoTimeline::jumpTo(sceneProject->id, ids.back(), &why)) << why;
        EXPECT_EQ(content(), states.back()) << "redone from state " << i;
    }
}

// A generation still running when the file is read again ends on a content nothing shows: it says so, and
// neither the new content nor the history gets anything of it
TEST_F(VoxelGenerate, FileReadAgainWhileItRunsAppliesNothing) {
    addVolume();
    system->finishPendingWork();
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    ASSERT_NE(history, nullptr);
    history->clear();

    editor::test::QueuedEditorHost host;
    editor::test::HostScope scope(host);
    VoxelGenerationTask task;
    VoxelGenerateRequest request;
    request.source = "preset";
    request.preset = "caves";
    request.seed = 3;
    std::string error;
    ASSERT_TRUE(task.start(project.get(), sceneProject->id, owner, request, true, error)) << error;
    ASSERT_TRUE(reloadVoxelVolumeFile(*project, assetPath));
    system->update(0.0);
    asset = system->getAsset(owner);
    ASSERT_NE(asset, nullptr);
    const uint64_t read = hash();
    ASSERT_TRUE(host.waitForTask());
    VoxelGenerateResult result;
    ASSERT_TRUE(pollUntilFinished(task, result));
    EXPECT_FALSE(result.ok) << "it says it generated what the volume does not show";
    EXPECT_EQ(result.error, "volume_changed");
    EXPECT_TRUE(history->entries().empty());
    EXPECT_EQ(hash(), read);
    EXPECT_FALSE(asset->dirty);
}

}  // namespace VoxelGenerationTest_cpp
