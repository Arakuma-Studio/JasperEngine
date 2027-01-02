// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// T6 R61, R77 (AC49): identity, writes, reloads and recovery of a .voxelvolume in a project

#include "VoxelTestScene.h"

#include "AppSettings.h"
#include "DocumentFile.h"
#include "SceneBackup.h"
#include "asset/AssetIndex.h"
#include "asset/AssetTypes.h"
#include "asset/EditedAssetFiles.h"
#include "command/type/VoxelEditCmd.h"
#include "cook/VoxelVolumeCook.h"
#include "device/Device.h"
#include "io/AtomicFile.h"
#include "jobs/JobSystem.h"
#include "players/ModuleUsage.h"
#include "reload/HotReloadService.h"
#include "reload/handlers/ReloadHandlers.h"
#include "support/QueuedEditorHost.h"
#include "texture/TerrainDetailBuilder.h"
#include "texture/TerrainSliceCook.h"
#include "util/PngWriter.h"
#include "voxel/VoxelFile.h"

#include "json.hpp"
#include "asset/AssetRefSchema.h"
#include "project/ProjectSettings.h"

#include <fstream>
#include <functional>
#include <set>
#include <utility>

#if !defined(_WIN32)
    #include <sys/wait.h>
    #include <unistd.h>
#endif

namespace voxel_asset_test {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::voxeltest;


    using jasperengine::test::TestTempDir;

    // a process that is gone, as a crashed session's backup names
    int64_t deadPid() {
#if defined(_WIN32)
        return 4294966;
#else
        const pid_t child = ::fork();
        if (child == 0) ::_exit(0);
        int status = 0;
        ::waitpid(child, &status, 0);
        return static_cast<int64_t>(child);
#endif
    }

    void setBackupPid(const fs::path& backup, int64_t pid) {
        const fs::path sidecar = SceneBackups::sidecarPath(backup);
        nlohmann::json json = nlohmann::json::parse(TestTempDir::read(sidecar));
        json["pid"] = pid;
        TestTempDir::write(sidecar, json.dump(2));
    }

    class VoxelAssetTest : public VoxelSceneTest {};

    // a file's bytes with the content of `index` digs
    std::string otherContent(int index) {
        voxel::Store store(smallDesc());
        store.setBase(voxel::makeSolidGroundBase(32.0, 1.0, 0));
        const std::vector<voxel::EditOp> ops = digAt(index);
        voxel::applyEdit(store, ops);
        voxel::SaveOptions options;
        options.slotCount = 1;
        options.generatorJson = voxel::generatorToJson(groundGenerator());
        const std::vector<uint8_t> bytes = voxel::saveVolumeFile(store, options);
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

}

namespace voxel_asset_test {

using namespace voxel_asset_test;

TEST_F(VoxelAssetTest, GuidSidecarAndRefs) {
    addVolume();
    AssetDatabase& database = project->getAssetDatabase();
    EXPECT_EQ(database.typeOf(assetFile()), AssetType::VoxelVolume);
    const Guid guid = database.getAssetGuid(assetFile());
    ASSERT_FALSE(guid.isNull());
    EXPECT_TRUE(fs::exists(AssetTypes::metaPathFor(assetFile())));

    // the scene holds it by GUID, with the path as the hint
    VoxelVolumeComponent& component = sceneProject->scene->getComponent<VoxelVolumeComponent>(owner);
    EXPECT_EQ(component.volumeData.path, assetPath);
    EXPECT_EQ(component.volumeData.guid, guid);
    bool visited = false;
    AssetRefSchema::forEachAssetRef(*sceneProject->scene, owner, [&](AssetRef& ref, const AssetRefSite& site) {
        if (site.component == "VoxelVolumeComponent" && site.field == "volumeData") {
            visited = ref.path == assetPath;
        }
    });
    EXPECT_TRUE(visited);

    // what its generator reads is a dependency of the asset (R77)
    asset->generator.kind = "mesh";
    asset->generator.sourceGuid = "";
    asset->generator.sourcePath = "models/rock.glb";
    std::string error;
    asset->dirty = true;
    ASSERT_TRUE(saveVoxelAsset(*asset, &error)) << error;
    AssetIndex::Roots roots;
    roots.assetsDir = project->getAssetsPath().lexically_relative(project->getProjectPath()).generic_string();
    const std::vector<DepEdge> edges = AssetIndex::extractFile(database, project->getProjectPath(), roots,
        (project->getAssetsPath() / assetPath).lexically_relative(project->getProjectPath()).generic_string(), AssetType::VoxelVolume, guid);
    bool edge = false;
    for (const DepEdge& candidate : edges) {
        edge = edge || (candidate.field == "generator.source" && candidate.expected == AssetType::Model &&
                        candidate.targetPath.find("models/rock.glb") != std::string::npos);
    }
    EXPECT_TRUE(edge);
    EXPECT_TRUE(AssetIndex::isReferrerType(AssetType::VoxelVolume, assetPath));

    // S29's pattern list
    ASSERT_TRUE(project->writeVersionControlMetadata());
    EXPECT_NE(TestTempDir::read(project->getProjectPath() / ".gitattributes").find("*.voxelvolume"), std::string::npos);
}

TEST_F(VoxelAssetTest, AtomicWriteOnFailure) {
    addVolume();
    const std::string saved = TestTempDir::read(assetFile());
    const std::vector<voxel::SlotChange> delta = edit(1);
    ASSERT_FALSE(delta.empty());
    ASSERT_TRUE(asset->dirty);

    // every step of the write fails in turn: the file keeps its bytes, the volume stays dirty
    for (const char* failing : {"open", "write", "sync", "rename"}) {
        io::setAtomicFileFaultInjector([failing](std::string_view step, const fs::path&) {
            return step == failing ? std::make_error_code(std::errc::io_error) : std::error_code();
        });
        std::string error;
        EXPECT_FALSE(saveVoxelAsset(*asset, &error)) << failing;
        EXPECT_FALSE(error.empty()) << failing;
        EXPECT_EQ(TestTempDir::read(assetFile()), saved) << failing;
        EXPECT_TRUE(asset->dirty) << failing;
    }
    io::setAtomicFileFaultInjector(nullptr);
    for (const fs::directory_entry& entry : fs::directory_iterator(assetFile().parent_path())) {
        EXPECT_FALSE(io::isTemporarySiblingName(entry.path().filename().string())) << entry.path();
    }

    std::string error;
    ASSERT_TRUE(saveVoxelAsset(*asset, &error)) << error;
    EXPECT_NE(TestTempDir::read(assetFile()), saved);
    EXPECT_FALSE(asset->dirty);
    // the same content again: the file is not touched
    const auto stamp = fs::last_write_time(assetFile());
    asset->dirty = true;
    ASSERT_TRUE(saveVoxelAsset(*asset, &error)) << error;
    // compared as ticks: gtest would print a time_point through libc++'s chrono formatter, which
    // Apple's libc++ ships only from macOS 13.3 (the editor targets 12.0)
    EXPECT_EQ(fs::last_write_time(assetFile()).time_since_epoch().count(), stamp.time_since_epoch().count());
}

// R61: what did not load is not written over, with the scene's save neither
TEST_F(VoxelAssetTest, FailedLoadRefusesToOverwrite) {
    addVolume();
    const std::string garbage = "not a voxel volume";
    TestTempDir::write(assetFile(), garbage);
    ASSERT_TRUE(reloadVoxelVolumeFile(*project, assetPath));
    asset.reset();
    system->update(0.0);
    const std::shared_ptr<VoxelAsset> failed = system->getAsset(owner);
    ASSERT_NE(failed, nullptr);
    EXPECT_NE(failed->error, voxel::FileError::None);
    EXPECT_FALSE(system->getError(owner).empty());

    std::string error;
    failed->dirty = true;
    EXPECT_FALSE(saveVoxelAsset(*failed, &error));
    EXPECT_NE(error.find(assetPath), std::string::npos) << error;
    saveSceneVoxelAssets(*project, *sceneProject);
    EXPECT_EQ(TestTempDir::read(assetFile()), garbage);
}

// A volume the open scene holds is loaded already, so Play as another platform asks before it takes its
// copy: too heavy for that game, it is not shown, with the text of the build's warning
TEST_F(VoxelAssetTest, PlayAsAPhoneLeavesOutWhatItsGameWould) {
    addVolume();
    fillWithNoise(*asset->store);
    VoxelProjectSettings settings;
    settings.cpuBudgetMB = 1;
    project->settings().setVoxelSettings(settings);
    system->update(0.0);
    system->finishPendingWork();
    ASSERT_FALSE(system->getGeneratedEntities(owner).empty());

    // as this computer, Play shows it
    system->setPaused(false);
    system->update(0.0);
    EXPECT_NE(system->getStore(owner), nullptr);
    EXPECT_EQ(system->getError(owner), "");
    system->setPaused(true);

    DeviceSimulation android;
    android.platform = jasperengine::Platform::Android;
    project->applyDeviceSimulation(android);
    system->setPaused(false);
    system->update(0.0);
    EXPECT_EQ(system->getStore(owner), nullptr);
    EXPECT_TRUE(system->getGeneratedEntities(owner).empty());
    EXPECT_FALSE(system->edit(owner, digAt(0), {}).ok);
    voxel::SaveOptions save;
    save.slotCount = 1;
    save.generatorJson = voxel::generatorToJson(asset->generator);
    cook::VoxelCookOptions options;
    options.hasTarget = true;
    options.target = BuildPlatform::Android;
    options.settings = settings;
    std::vector<uint8_t> cooked;
    std::string error, warning;
    ASSERT_TRUE(cook::cookVoxelVolume(voxel::saveVolumeFile(*asset->store, save), assetPath, options, cooked, error, &warning)) << error;
    EXPECT_NE(warning, "");
    EXPECT_EQ(system->getError(owner), warning);

    // Stop: edit mode has it again
    system->setPaused(true);
    project->applyDeviceSimulation({});
    system->update(0.0);
    EXPECT_EQ(system->getStore(owner), asset->store.get());
    EXPECT_EQ(system->getError(owner), "");

    // with the memory Android has by itself it is shown there
    project->settings().setVoxelSettings({});
    project->applyDeviceSimulation(android);
    system->setPaused(false);
    system->update(0.0);
    EXPECT_NE(system->getStore(owner), nullptr);
    system->setPaused(true);
    project->applyDeviceSimulation({});
}

// The refused volume's state is replaced by an empty one, whoever asks for it first in Play, while the
// volumes around it go on
TEST_F(VoxelAssetTest, ARefusedVolumeLeavesItsNeighboursAlone) {
    std::vector<Entity> owners;
    for (const bool heavy : {false, true, false}) {
        assetPath = "voxels/cave" + std::to_string(owners.size()) + ".voxelvolume";
        addVolume();
        if (heavy) fillWithNoise(*asset->store);
        owners.push_back(owner);
    }
    VoxelProjectSettings settings;
    settings.cpuBudgetMB = 1;
    project->settings().setVoxelSettings(settings);
    system->finishPendingWork();
    DeviceSimulation android;
    android.platform = jasperengine::Platform::Android;
    // the last: a script's On Edited of the first volume, in the middle of the update of them all
    bool digsRefused = false;
    VoxelVolumeComponent& first = sceneProject->scene->getComponent<VoxelVolumeComponent>(owners[0]);
    first.onEdited.add("test", [&](VoxelEditEvent) {
        if (!digsRefused) return;
        EXPECT_FALSE(system->edit(owners[1], digAt(0), {}).ok);
    });
    const std::vector<std::pair<const char*, std::function<void()>>> askers = {
        {"update", [&] { system->update(0.0); }},
        {"fixedUpdate", [&] { system->fixedUpdate(0.02); }},
        {"finishPendingWork", [&] { system->finishPendingWork(); }},
        {"edit", [&] { EXPECT_FALSE(system->edit(owners[1], digAt(0), {}).ok); }},
        {"onEdited", [&] {
             digsRefused = true;
             EXPECT_TRUE(system->edit(owners[0], digAt(1), {}).ok);
             system->update(0.0);
         }},
    };
    for (const auto& [name, ask] : askers) {
        SCOPED_TRACE(name);
        for (Entity volume : owners) ASSERT_FALSE(system->getGeneratedEntities(volume).empty());
        project->applyDeviceSimulation(android);
        system->setPaused(false);
        ask();
        EXPECT_NE(system->getError(owners[1]), "");
        system->update(0.0);
        system->finishPendingWork();
        EXPECT_NE(system->getStore(owners[0]), nullptr);
        EXPECT_EQ(system->getStore(owners[1]), nullptr);
        EXPECT_NE(system->getStore(owners[2]), nullptr);
        EXPECT_FALSE(system->getGeneratedEntities(owners[0]).empty());
        EXPECT_TRUE(system->getGeneratedEntities(owners[1]).empty());
        EXPECT_FALSE(system->getGeneratedEntities(owners[2]).empty());
        // the memory is the game's: neither the refused volume nor what edit mode holds is in it
        EXPECT_EQ(VoxelAssets::sharedBudget()->used(), system->getStore(owners[0])->memory().total() + system->getStore(owners[2])->memory().total());
        system->setPaused(true);
        project->applyDeviceSimulation({});
        system->update(0.0);
        system->finishPendingWork();
        EXPECT_NE(asset->store->budget(), nullptr);
    }
}

TEST_F(VoxelAssetTest, ExternalChangeReloads) {
    addVolume();
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    history->clear();
    ASSERT_TRUE(history->addCommandNoMerge(new VoxelEditCmd(project.get(), sceneProject->id, owner, "Dig Sphere", edit(1))));
    ASSERT_EQ(history->entries().size(), 1u);
    std::weak_ptr<VoxelAsset> old = asset;
    std::string error;
    ASSERT_TRUE(saveVoxelAsset(*asset, &error)) << error;

    // the kind apply() files it under, and the service reading another program's write
    EXPECT_EQ(reload::kindOf(assetFile()), "voxel");
    HotReloadService& service = HotReloadService::get();
    service.attach(*project);
    const std::string external = otherContent(3);
    TestTempDir::write(assetFile(), external);

    // the editor's own report of a write is the write arriving: nothing reloads
    ChangeSet own = ChangeSet::fromPaths({assetFile()});
    own.changes[0].origin = ChangeOrigin::Editor;
    service.apply(own, ApplyOptions());
    EXPECT_EQ(system->getAsset(owner), asset);
    EXPECT_EQ(history->entries().size(), 1u);

    // another program's
    service.apply(ChangeSet::fromPaths({assetFile()}), ApplyOptions());
    service.detach();
    asset.reset();
    EXPECT_TRUE(history->entries().empty());    // the undo steps of the old content are gone
    EXPECT_TRUE(old.expired());                 // and with them what they kept
    system->update(0.0);
    const std::shared_ptr<VoxelAsset> reloaded = system->getAsset(owner);
    ASSERT_NE(reloaded, nullptr);
    EXPECT_EQ(reloaded->error, voxel::FileError::None);
    EXPECT_FALSE(reloaded->dirty);

    voxel::Store expected(smallDesc());
    expected.setBase(voxel::makeSolidGroundBase(32.0, 1.0, 0));
    const std::vector<voxel::EditOp> ops = digAt(3);
    voxel::applyEdit(expected, ops);
    EXPECT_EQ(voxel::contentHash(*reloaded->store), voxel::contentHash(expected));
}

// #1632: another program changed the file under unsaved edits (the watcher has not said so yet)
TEST_F(VoxelAssetTest, SceneSaveLeavesAFileAnotherProgramChanged) {
    addVolume();
    ASSERT_FALSE(edit(1).empty());
    ASSERT_TRUE(asset->dirty);
    const std::string external = otherContent(3);
    TestTempDir::write(assetFile(), external);
    saveSceneVoxelAssets(*project, *sceneProject);
    EXPECT_TRUE(TestTempDir::read(assetFile()) == external) << "the other program's file is left";
    EXPECT_TRUE(asset->dirty) << "the edits stay unsaved";

    // the scene's save waits for the answer, and writes nothing
    const fs::path sceneFile = project->getProjectPath() / sceneProject->filepath;
    const std::string sceneText = TestTempDir::read(sceneFile);
    sceneProject->isModified = true;
    EXPECT_FALSE(project->saveSceneNow(sceneProject->id));
    EXPECT_TRUE(sceneProject->isModified);
    EXPECT_EQ(TestTempDir::read(sceneFile), sceneText);
    EditedAssetFiles& files = EditedAssetFiles::get();
    EXPECT_EQ(files.waiting(*project, *sceneProject), std::set<fs::path>{assetFile().lexically_normal()});

    // Keep Mine: the next save writes over it. A write of the editor's own asks nothing
    files.keepMine(*project, assetFile());
    EXPECT_TRUE(files.waiting().empty());
    EXPECT_TRUE(project->saveSceneNow(sceneProject->id));
    EXPECT_FALSE(asset->dirty);
    EXPECT_TRUE(TestTempDir::read(assetFile()) != external);
    ASSERT_FALSE(edit(2).empty());
    EXPECT_TRUE(project->saveSceneNow(sceneProject->id));

    // Reload takes the file
    ASSERT_FALSE(edit(4).empty());
    TestTempDir::write(assetFile(), external);
    EXPECT_FALSE(project->saveSceneNow(sceneProject->id));
    asset.reset();
    files.reload(*project, assetFile());
    EXPECT_TRUE(files.waiting().empty());
    system->update(0.0);
    asset = system->getAsset(owner);
    ASSERT_NE(asset, nullptr);
    EXPECT_FALSE(asset->dirty);
    EXPECT_TRUE(project->saveSceneNow(sceneProject->id));
    EXPECT_TRUE(TestTempDir::read(assetFile()) == external);
}

// #1638: the watcher's report of another program's write asks about a volume with unsaved edits
TEST_F(VoxelAssetTest, ExternalChangeAsksWhenThereAreUnsavedEdits) {
    addVolume();
    ASSERT_TRUE(project->saveSceneNow(sceneProject->id));
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    history->clear();
    const std::string asRead = TestTempDir::read(assetFile());
    ASSERT_TRUE(history->addCommandNoMerge(new VoxelEditCmd(project.get(), sceneProject->id, owner, "Dig Sphere", edit(1))));
    ASSERT_TRUE(asset->dirty);
    const uint64_t edited = hash();
    EditedAssetFiles& files = EditedAssetFiles::get();
    files.clear();
    const std::set<fs::path> waits{assetFile().lexically_normal()};
    HotReloadService& service = HotReloadService::get();
    service.attach(*project);
    const auto reported = [&](const std::string& content) {
        TestTempDir::write(assetFile(), content);
        ApplyOptions options;
        options.force = true;
        service.apply(ChangeSet::fromPaths({assetFile()}), options);
    };
    const auto untouched = [&]() {
        EXPECT_EQ(system->getAsset(owner), asset);
        EXPECT_TRUE(asset->dirty);
        EXPECT_EQ(hash(), edited);
        EXPECT_EQ(history->entries().size(), 1u);
    };

    // the bytes the edits were made on, written again: nothing to choose
    reported(asRead);
    EXPECT_TRUE(files.waiting().empty());
    untouched();

    const std::string external = otherContent(3);
    reported(external);
    EXPECT_EQ(files.waiting(*project, *sceneProject), waits);
    untouched();
    EXPECT_FALSE(project->saveSceneNow(sceneProject->id));
    EXPECT_TRUE(TestTempDir::read(assetFile()) == external);

    // Keep Mine answers for that version alone: the next one is asked about
    files.keepMine(*project, assetFile());
    EXPECT_TRUE(files.waiting().empty());
    untouched();
    const std::string later = otherContent(4);
    reported(later);
    EXPECT_EQ(files.waiting(), waits);
    untouched();

    // Reload takes the file, and with the edits their steps go
    asset.reset();
    files.reload(*project, assetFile());
    EXPECT_TRUE(files.waiting().empty());
    EXPECT_TRUE(history->entries().empty());
    system->update(0.0);
    asset = system->getAsset(owner);
    ASSERT_NE(asset, nullptr);
    EXPECT_FALSE(asset->dirty);
    EXPECT_NE(hash(), edited);

    // without unsaved edits it is read at once
    reported(external);
    service.detach();
    EXPECT_TRUE(files.waiting().empty());
    system->update(0.0);
    EXPECT_NE(system->getAsset(owner), asset);
}

// #1632: Save Anyway answers for the values the scene's file lost alone, not for the volume's file
TEST_F(VoxelAssetTest, SaveAnywayAsksAboutAFileAnotherProgramChangedFirst) {
    addVolume();
    ASSERT_TRUE(project->saveSceneNow(sceneProject->id));
    ASSERT_FALSE(edit(1).empty());
    LoadIssue lost;
    lost.fate = LoadIssueFate::Dropped;
    sceneProject->loadReport.issues.push_back(lost);
    sceneProject->isModified = true;
    const std::string external = otherContent(3);
    TestTempDir::write(assetFile(), external);

    jasperengine::editor::test::DegradedSaveHost host;
    jasperengine::editor::test::HostScope scope(host);
    const auto save = [&]() {
        auto result = std::make_shared<std::pair<bool, bool>>(false, false);
        project->saveScene(sceneProject->id, [result](bool success) { *result = {true, success}; });
        EXPECT_TRUE(host.runUntil(result->first));
        return result->second;
    };
    EditedAssetFiles& files = EditedAssetFiles::get();
    const std::set<fs::path> waits{assetFile().lexically_normal()};
    EXPECT_FALSE(save());
    EXPECT_EQ(host.asked, 0) << "no dialog before the answer about the file";
    EXPECT_EQ(files.waiting(), waits);
    EXPECT_TRUE(TestTempDir::read(assetFile()) == external);

    // Keep Mine, then the dialog. The file changes again while that is open
    files.keepMine(*project, assetFile());
    host.answer = DegradedSavePolicy::Refuse;
    EXPECT_FALSE(save());
    EXPECT_EQ(host.asked, 1);
    const std::string later = otherContent(4);
    TestTempDir::write(assetFile(), later);
    host.saveAnyway();
    EXPECT_EQ(files.waiting(), waits);
    EXPECT_TRUE(TestTempDir::read(assetFile()) == later);
    EXPECT_TRUE(sceneProject->isModified);

    files.keepMine(*project, assetFile());
    host.answer = DegradedSavePolicy::SaveAnyway;
    EXPECT_TRUE(save());
    EXPECT_EQ(host.asked, 2);
    EXPECT_TRUE(TestTempDir::read(assetFile()) != later);
    EXPECT_FALSE(asset->dirty);
}

// An agent's allow_data_loss answers for every file at once: the save refused before it names each
TEST_F(VoxelAssetTest, ARefusedSaveNamesEveryFileAnotherProgramChanged) {
    addVolume();
    ASSERT_TRUE(project->saveSceneNow(sceneProject->id));
    ASSERT_FALSE(edit(1).empty());
    sceneProject->isModified = true;
    const std::string external = otherContent(3);
    TestTempDir::write(assetFile(), external);
    const fs::path sceneFile = project->getProjectPath() / sceneProject->filepath;
    const std::string sceneText = TestTempDir::read(sceneFile) + "# theirs\n";
    EditedAssetFiles& files = EditedAssetFiles::get();
    const std::set<fs::path> waits{assetFile().lexically_normal()};
    const auto save = [&]() {
        SaveResult outcome = SaveResult::Saved;
        EXPECT_FALSE(project->saveSceneNow(sceneProject->id, {}, nullptr, DegradedSavePolicy::Refuse, &outcome));
        EXPECT_TRUE(TestTempDir::read(assetFile()) == external);
        return outcome;
    };

    // the scene's file changed too
    TestTempDir::write(sceneFile, sceneText);
    const uint64_t refusals = project->getRefusedChangedSaves();
    EXPECT_EQ(save(), SaveResult::Failed);
    EXPECT_EQ(project->getRefusedChangedSaves(), refusals + 1);
    EXPECT_EQ(files.waiting(), waits);
    EXPECT_EQ(TestTempDir::read(sceneFile), sceneText);

    // the scene did not load completely
    files.clear();
    LoadIssue lost;
    lost.fate = LoadIssueFate::Dropped;
    sceneProject->loadReport.issues.push_back(lost);
    EXPECT_EQ(save(), SaveResult::RefusedDegraded);
    EXPECT_EQ(project->getRefusedChangedSaves(), refusals + 2);
    EXPECT_EQ(files.waiting(), waits);
    EXPECT_EQ(TestTempDir::read(sceneFile), sceneText);

    EXPECT_TRUE(project->saveSceneNow(sceneProject->id, {}, nullptr, DegradedSavePolicy::SaveAnyway));
    EXPECT_TRUE(TestTempDir::read(assetFile()) != external);
    EXPECT_NE(TestTempDir::read(sceneFile), sceneText);
}

// A step that came before the reload, folded into a bigger step, acts on nothing
TEST_F(VoxelAssetTest, StepOfTheOldContentDoesNothing) {
    addVolume();
    auto stale = std::make_unique<VoxelEditCmd>(project.get(), sceneProject->id, owner, "Dig Sphere", edit(1));
    ASSERT_TRUE(stale->execute());
    TestTempDir::write(assetFile(), otherContent(3));
    ASSERT_TRUE(reloadVoxelVolumeFile(*project, assetPath));
    system->update(0.0);
    const std::shared_ptr<VoxelAsset> reloaded = system->getAsset(owner);
    ASSERT_NE(reloaded, nullptr);
    ASSERT_NE(reloaded, asset);
    const uint64_t before = voxel::contentHash(*reloaded->store);
    stale->undo();
    EXPECT_EQ(voxel::contentHash(*reloaded->store), before);
    EXPECT_FALSE(reloaded->dirty);
}

TEST_F(VoxelAssetTest, AutoSaveRecovery) {
    addVolume();
    const fs::path scenePath = sceneProject->filepath;
    const fs::path volumeSource = (project->getAssetsPath() / assetPath).lexically_relative(project->getProjectPath());
    // the scene is on disk as it is: a volume edit is all a backup has to protect
    ASSERT_TRUE(project->saveSceneToPath(sceneProject->id, sceneProject->filepath));
    const std::string savedVolume = TestTempDir::read(assetFile());
    const std::vector<voxel::SlotChange> delta = edit(4);
    ASSERT_FALSE(delta.empty());
    CommandHistory* history = CommandHandle::get(sceneProject->id);
    ASSERT_TRUE(history->addCommandNoMerge(new VoxelEditCmd(project.get(), sceneProject->id, owner, "Dig Sphere", delta)));
    const uint64_t edited = hash();

    // Auto Save's own path: the first tick starts the interval, the next one writes
    const bool autosave = AppSettings::isAutosaveEnabled();
    AppSettings::setAutosaveEnabled(true);
    const float interval = project->getAutosaveInterval(sceneProject->id);
    project->tickAutosave(interval + 2.0f, false);
    project->tickAutosave(interval + 2.0f, false);
    AppSettings::setAutosaveEnabled(autosave);
    const fs::path sceneBackup = SceneBackups::backupPath(project->getProjectPath(), BackupKind::Scene, scenePath);
    const fs::path volumeBackup = SceneBackups::backupPath(project->getProjectPath(), BackupKind::Voxel, volumeSource);
    // Auto Save writes the volume and the scene in order on the serial io-write channel.
    jobs::system().ioWriteChannel().submit([] {}).wait();
    ASSERT_TRUE(fs::exists(SceneBackups::sidecarPath(sceneBackup)));
    ASSERT_TRUE(fs::exists(SceneBackups::sidecarPath(volumeBackup)));
    // nothing of it reached the user's files, and no listing offers the volume on its own
    EXPECT_EQ(TestTempDir::read(assetFile()), savedVolume);
    for (const SceneBackupInfo& listed : project->listSceneBackups()) EXPECT_NE(listed.source, volumeSource);

    // a session that crashed: its pid is gone, and the file is as it was
    const int64_t pid = deadPid();
    setBackupPid(sceneBackup, pid);
    setBackupPid(volumeBackup, pid);
    system.reset();
    asset.reset();
    history->clear();
    const uint32_t sceneId = sceneProject->id;
    // a crash closes nothing: closing a modified scene would discard its backup (S03 R16)
    sceneProject->isModified = false;
    project->closeScene(sceneId, true);
    sceneProject = nullptr;

    // open_scene recovery: Restore brings both
    project->setNextRecoveryChoice(RecoveryChoice::Restore);
    ASSERT_TRUE(project->loadScene(project->getProjectPath() / scenePath, true, false, true));
    EXPECT_EQ(project->getLastRecovery().applied, RecoveryChoice::Restore);
    sceneProject = project->getScene(project->findSceneByPath(project->getProjectPath() / scenePath));
    ASSERT_NE(sceneProject, nullptr);
    ASSERT_EQ(sceneProject->restoredVoxelAssets.size(), 1u);
    asset = sceneProject->restoredVoxelAssets.front();
    EXPECT_TRUE(asset->dirty);
    EXPECT_EQ(hash(), edited);
    EXPECT_EQ(TestTempDir::read(assetFile()), savedVolume);
    // the scene's volume finds it
    EXPECT_EQ(VoxelAssets::acquire(assetPath), asset);

    // the save keeps it, and nothing is left to offer
    system = sceneProject->scene->getSystem<VoxelSystem>();
    system->update(0.0);
    ASSERT_TRUE(project->saveSceneToPath(sceneProject->id, sceneProject->filepath));
    EXPECT_FALSE(asset->dirty);
    EXPECT_NE(TestTempDir::read(assetFile()), savedVolume);
    EXPECT_FALSE(fs::exists(volumeBackup));
}

TEST_F(VoxelAssetTest, DiscardingRecoveryDiscardsTheVolumesCopy) {
    addVolume();
    const fs::path scenePath = sceneProject->filepath;
    const fs::path volumeSource = (project->getAssetsPath() / assetPath).lexically_relative(project->getProjectPath());
    ASSERT_TRUE(project->saveSceneToPath(sceneProject->id, sceneProject->filepath));
    const std::string sceneText = TestTempDir::read(project->getProjectPath() / scenePath);
    const std::vector<voxel::SlotChange> delta = edit(4);
    std::map<std::string, uint64_t> versions;
    const std::vector<VoxelBackup> backups = collectVoxelBackups(*project, *sceneProject, versions);
    ASSERT_EQ(backups.size(), 1u);
    writeVoxelBackups(project->getProjectPath(), backups);
    // a second look at the same version encodes nothing, and still names it
    const std::vector<VoxelBackup> again = collectVoxelBackups(*project, *sceneProject, versions);
    ASSERT_EQ(again.size(), 1u);
    EXPECT_TRUE(again[0].bytes.empty());
    const std::string marked = sceneText + voxelBackupMarkers(backups);
    ASSERT_TRUE(SceneBackups::write(project->getProjectPath(), BackupKind::Scene, scenePath, 0, marked, DocumentFiles::sha1(sceneText), 1));
    const int64_t pid = deadPid();
    const fs::path sceneBackup = SceneBackups::backupPath(project->getProjectPath(), BackupKind::Scene, scenePath);
    const fs::path volumeBackup = SceneBackups::backupPath(project->getProjectPath(), BackupKind::Voxel, volumeSource);
    setBackupPid(sceneBackup, pid);
    setBackupPid(volumeBackup, pid);

    system.reset();
    asset.reset();
    project->closeScene(sceneProject->id, true);
    project->setNextRecoveryChoice(RecoveryChoice::Discard);
    ASSERT_TRUE(project->loadScene(project->getProjectPath() / scenePath, true, false, true));
    EXPECT_FALSE(fs::exists(sceneBackup));
    EXPECT_FALSE(fs::exists(volumeBackup));
}

// T6 R50: with Compress Terrain Layers on, an export cooks a volume's slot slices as a terrain's,
// under the same keys, so the player loads the volume's array cooked
TEST_F(VoxelSceneTest, ExportCooksSlotSlices) {
    addVolume();
    const std::vector<uint8_t> rgba(16 * 16 * 4, 200);
    ASSERT_TRUE(writePng(project->getAssetsPath() / "voxels" / "rock.png", 16, 16, 4, rgba.data(), 16 * 4, io::Durability::Cache));
    VoxelVolumeComponent& component = sceneProject->scene->getComponent<VoxelVolumeComponent>(owner);
    component.materialSlots.resize(1);
    component.materialSlots[0].layer.colorTexture.setPath("voxels/rock.png");
    project->settings().setCompressTerrainLayers(true);

    std::map<std::string, TextureCookInputs> inputs;
    TerrainLayerArrays arrays;
    arrays.collect({"scene Main Scene", sceneProject->scene, sceneProject->entities}, true);
    TerrainSliceCook cook;
    std::string error;
    ASSERT_TRUE(gatherTerrainSliceInputs(*project, arrays, {}, inputs, cook, error)) << error;
    EXPECT_EQ(inputs.count(terraincore::cookedSliceIndexKey("voxels/rock.png")), 1u) << inputs.size() << " slices";
}

}  // namespace voxel_asset_test
