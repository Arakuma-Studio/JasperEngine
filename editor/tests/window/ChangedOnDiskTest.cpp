// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The windows that write an asset at every edit do it from the document they read, and look at the
// file for another program's change (a pull, an agent, a text editor) only every half second: an edit
// made in between wrote the old document over that change (#1639). Each edit now looks first: it goes
// on the file as it is now, or is refused and the file read again.

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include "Backend.h"
#include "DocumentFile.h"
#include "Project.h"
#include "Scene.h"
#include "Stream.h"
#include "support/JobsTestUtil.h"
#include "audio/AudioMixerDocument.h"
#include "audio/AudioMixerIO.h"
#include "buildprofile/BuildProfile.h"
#include "command/CommandHistory.h"
#include "command/type/DeleteEntityCmd.h"
#include "command/type/DuplicateEntityCmd.h"
#include "command/type/ParticleEffectAssetCmd.h"
#include "command/type/UnlinkMaterialCmd.h"
#include "component/MeshComponent.h"
#include "input/InputActions.h"
#include "io/watch/FileWatchService.h"
#include "particles/ParticleEffectCodec.h"
#include "particles/ParticleEffectLibrary.h"
#include "pixelart/Palette.h"
#include "reload/HotReloadService.h"
#include "tilemap/TileRules.h"
#include "tilemap/TileRulesWindow.h"
#include "tilemap/Tileset.h"
#include "tilemap/TilesetEditorWindow.h"
#include "util/AssetDatabase.h"
#include "window/AudioMixerWindow.h"
#include "window/InputActionsWindow.h"
#include "window/InspectorWindow.h"
#include "window/PaletteWindow.h"
#include "window/ProjectWindow.h"
#include "window/dialog/BuildProfilesPane.h"

#include "imgui.h"
#include "project/ProjectModels.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
    #include <unistd.h>
#endif

namespace jasperengine::editor {
    struct ChangedOnDiskTestAccess {
        static bool commit(InputActionsWindow& window, const InputJson& edit) { return window.commit(edit); }

        static const AudioMixerDef& load(AudioMixerWindow& window) {
            window.resolveFile();
            window.reload(true);
            return window.def;
        }
        static bool write(AudioMixerWindow& window, const AudioMixerDef& next) { return window.write(next); }

        static bool edit(tilemap::TilesetEditorWindow& window, const std::function<void(TilesetData&)>& change) { return window.edit("Edit", change); }
        static bool edit(tilemap::TileRulesWindow& window, const std::function<void(TileRulesData&)>& change) { return window.edit("Edit", change); }

        static bool write(PaletteWindow& window, const std::function<void(jasperengine::pixelart::Palette&)>& change, const std::string& mergeKey) {
            jasperengine::pixelart::Palette next = window.palette;
            change(next);
            return window.writePalette(next, "Edit", mergeKey);
        }

        static void load(BuildProfilesPane& pane, const BuildProfile& profile) { pane.load(profile); }
        static bool commit(BuildProfilesPane& pane, Project* project, const std::function<void(BuildProfile&)>& change, const std::string& key) {
            BuildProfile next = pane.working;
            change(next);
            return pane.commit(project, next, key);
        }

        static void materialEdited(InspectorWindow& window, uint32_t sceneId, Entity entity, const std::string& file) {
            window.markMaterialDirty(sceneId, entity, 0, file);
        }
        static void flush(InspectorWindow& window, uint32_t sceneId) { window.flushDirtyMaterialsForScene(sceneId); }

        // the material's own Inspector: the file's rows, an edit of them and its release
        static void inspect(InspectorWindow& window, const fs::path& file) {
            window.createMaterialAsset();
            window.readMaterialAsset(file);
        }
        static void editInspected(InspectorWindow& window, float metallic) {
            InspectorWindow::MaterialAssetView& view = *window.materialAsset;
            Material& edited = view.host.scene->getComponent<MeshComponent>(view.entity).submeshes[0].material;
            edited.metallicFactor = metallic;
            window.project->models().applyLinkedMaterialFile(view.inFile.name, edited, false);
            window.writeMaterialAsset();
        }

        // A frame's look at the disk; `later`: half a second after the last one
        template<class Window>
        static void poll(Window& window, bool later) {
            if (later) window.lastDiskCheck = -1.0;
            window.pollDisk();
        }
        static bool isLoaded(const tilemap::TileRulesWindow& window) { return window.loaded; }

        // A written material asks for its thumbnail, whose job waits for a main loop that no unit test
        // runs: the end of the process would wait for the job
        static void pauseThumbnails() {
            if (ProjectWindow* window = Backend::getApp().getProjectWindow()) window->thumbnailWorkPaused = true;
        }
        static void dropThumbnails() {
            ProjectWindow* window = Backend::getApp().getProjectWindow();
            if (!window) return;
            {
                std::lock_guard<std::mutex> lock(window->thumbnailMutex);
                window->thumbnailQueue = {};
                window->pendingThumbnailRequests.clear();
            }
            window->thumbnailWorkPaused = false;
        }
        // the Project window shows this project (the one of the unit tests' App has none open)
        static Project* showProject(Project* project) {
            ProjectWindow* window = Backend::getApp().getProjectWindow();
            return window ? std::exchange(window->project, project) : nullptr;
        }
        // what a drawing of the material leaves behind: its picture, or (`givenUp`) none
        static void drawn(const std::filesystem::path& material, const std::filesystem::path& thumbnail, bool givenUp) {
            ProjectWindow* window = Backend::getApp().getProjectWindow();
            const std::string key = ProjectWindow::thumbnailRequestKey(material);
            std::lock_guard<std::mutex> lock(window->thumbnailMutex);
            window->drawnMaterials[key] = {DocumentFiles::fileSha1(material), givenUp ? std::filesystem::path() : thumbnail};
            if (givenUp) {
                window->abandonedMaterialThumbnails[key] = std::filesystem::last_write_time(material);
            } else {
                std::filesystem::create_directories(thumbnail.parent_path());
                std::ofstream(thumbnail) << "picture";
            }
            window->thumbnailQueue = {};
            window->pendingThumbnailRequests.clear();
        }
        // whether a drawing of it was asked for since
        static bool isAskedFor(const std::filesystem::path& material) {
            ProjectWindow* window = Backend::getApp().getProjectWindow();
            std::lock_guard<std::mutex> lock(window->thumbnailMutex);
            return window->pendingThumbnailRequests.count(ProjectWindow::thumbnailRequestKey(material)) != 0;
        }
        // what the hot reload tells it of a file written again, by the editor too
        static void changed(const std::filesystem::path& material) {
            FileChange change;
            change.kind = FileChangeKind::Modified;
            change.path = material;
            Backend::getApp().getProjectWindow()->onFilesChanged(std::span<const FileChange>(&change, 1));
        }
        static void request(const std::filesystem::path& material) {
            Backend::getApp().getProjectWindow()->requestThumbnailGeneration(material);
        }
        static void forgetDrawn() {
            ProjectWindow* window = Backend::getApp().getProjectWindow();
            std::lock_guard<std::mutex> lock(window->thumbnailMutex);
            window->drawnMaterials.clear();
            window->abandonedMaterialThumbnails.clear();
        }
    };
}

namespace ChangedOnDiskTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;
using Access = ChangedOnDiskTestAccess;

namespace {

    class ChangedOnDisk : public ::testing::Test {
    protected:
        jasperengine::test::TestTempDir dir{"changed-on-disk"};
        std::unique_ptr<Project> project;
        ImGuiContext* previous = nullptr;
        ImGuiContext* context = nullptr;

        void SetUp() override {
            previous = ImGui::GetCurrentContext();
            context = ImGui::CreateContext();
            ImGui::SetCurrentContext(context);
            ImGui::GetIO().IniFilename = nullptr;
            dir.write(dir.path() / "project.yaml", "name: changedondisk\nassetsDir: assets\n");
            fs::create_directories(dir.path() / "assets");
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            editor::test::useProjectPaths(project.get());
            Engine::setAsyncLoading(false);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
        }

        void TearDown() override {
            if (project) editor::test::closeProject(*project);
            project.reset();
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        fs::path asset(const std::string& name) { return project->getAssetsPath() / name; }
        CommandHistory* history() { return project->getProjectCommandHistory(); }
    };

}

// It opens as a file does on Linux and macOS, and fails at the first read
TEST_F(ChangedOnDisk, AFolderInAFilesPlaceIsNotRead) {
    std::string bytes = "before";
    EXPECT_FALSE(DocumentFiles::readBytes(dir.path(), bytes));
    EXPECT_EQ(bytes, "before");
    EXPECT_EQ(DocumentFiles::fileSha1(dir.path()), "");
}

#ifdef __linux__
// Nothing is mapped at 0: the file opens and its first read fails, as on a disk error
TEST_F(ChangedOnDisk, AReadErrorIsNotTheEndOfTheFile) {
    std::string bytes = "before";
    EXPECT_FALSE(DocumentFiles::readBytes("/proc/self/mem", bytes));
    EXPECT_EQ(bytes, "before");
}
#endif

#ifndef _WIN32
// Written to but not read: the mode a writer does not refuse by itself (no write permission: read-only)
class UnreadableOnDisk : public ChangedOnDisk {
protected:
    void SetUp() override {
        ChangedOnDisk::SetUp();
        if (::geteuid() == 0) GTEST_SKIP() << "root reads every file";
    }
    static void forbidReading(const fs::path& file) { fs::permissions(file, fs::perms::owner_write); }
    static std::string readAgain(const fs::path& file) {
        fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
        return jasperengine::test::TestTempDir::read(file);
    }
};

TEST_F(UnreadableOnDisk, AProjectsSaveLeavesItsFileAndAsks) {
    const fs::path file = dir.path() / "project.yaml";
    HotReloadService& bar = HotReloadService::get();
    bar.startWatching(*project);
    ASSERT_TRUE(project->saveProjectFile());
    const std::string theirs = jasperengine::test::TestTempDir::read(file) + "aLaterSetting: 5\n";
    dir.write(file, theirs);
    forbidReading(file);
    EXPECT_FALSE(project->saveProjectFile());
    EXPECT_TRUE(bar.hasProjectFileChange());
    EXPECT_EQ(readAgain(file), theirs);

    // Keep Mine writes over it, and one that is gone is written again
    bar.keepMineProjectFile();
    EXPECT_TRUE(project->saveProjectFile());
    fs::remove(file);
    EXPECT_TRUE(project->saveProjectFile());
    EXPECT_TRUE(fs::exists(file));
}

TEST_F(UnreadableOnDisk, AMaterialsSaveLeavesItsFile) {
    const fs::path file = asset("Rock.material");
    const std::string theirs = "formatVersion: 1\nmetallicFactor: 0.5\n";
    dir.write(file, theirs);
    forbidReading(file);
    const YAML::Node ours = Stream::encodeMaterial(Material());
    std::string error;
    EXPECT_EQ(DocumentFiles::saveMaterial(file, ours, DegradedSavePolicy::Refuse, &error), SaveResult::Failed);
    EXPECT_NE(error.find("cannot be read"), std::string::npos) << error;
    EXPECT_EQ(readAgain(file), theirs);
    EXPECT_EQ(DocumentFiles::saveMaterial(file, ours, DegradedSavePolicy::Refuse, &error), SaveResult::Saved) << error;
}
#endif

TEST_F(ChangedOnDisk, AParticleEffectIsReadAgain) {
    const auto write = [](float duration) {
        particles::ParticleEffectDocument document;
        document.duration = duration;
        return particles::ParticleEffectCodec::write(document);
    };
    const fs::path file = asset("smoke.particles");
    dir.write(file, write(1.0f));
    particles::ParticleEffectLibrary::reload("smoke.particles");
    dir.write(file, write(7.0f));
    EXPECT_FALSE(history()->addCommand(new ParticleEffectAssetCmd(project.get(), "smoke.particles", write(1.0f), write(2.0f))));
    EXPECT_EQ(dir.read(file), write(7.0f)) << "their effect was written over";
    ASSERT_TRUE(particles::ParticleEffectLibrary::get("smoke.particles").document);
    EXPECT_FLOAT_EQ(particles::ParticleEffectLibrary::get("smoke.particles").document->duration, 7.0f) << "the editor shows their effect now";
    EXPECT_TRUE(history()->addCommand(new ParticleEffectAssetCmd(project.get(), "smoke.particles", write(7.0f), write(2.0f))));
    EXPECT_EQ(dir.read(file), write(2.0f));
    // nor does an undo write over it (#1640)
    dir.write(file, write(9.0f));
    EXPECT_FALSE(history()->undo());
    EXPECT_EQ(dir.read(file), write(9.0f)) << "their effect was written over";
}

TEST_F(ChangedOnDisk, AnInputActionsEditGoesOnTheNewFile) {
    const auto withMaps = [](const std::vector<std::string>& names) {
        InputActionAssetDesc desc;
        for (const std::string& name : names) {
            InputActionMapDesc map;
            map.name = name;
            desc.maps.push_back(map);
        }
        return desc.save();
    };
    const fs::path file = asset("Input.inputactions");
    dir.write(file, withMaps({"Gameplay"}));
    InputActionsWindow window(project.get());
    window.openFile(file);
    dir.write(file, withMaps({"Gameplay", "Theirs"}));
    EXPECT_TRUE(Access::commit(window, {{"op", "add_map"}, {"name", "Ours"}}));
    InputActionAssetDesc now;
    std::string error;
    ASSERT_TRUE(InputActionAssetDesc::parse(dir.read(file), now, error)) << error;
    EXPECT_TRUE(now.findMap("Theirs")) << "their map was written over";
    EXPECT_TRUE(now.findMap("Ours"));
    ASSERT_TRUE(history()->undo());
    ASSERT_TRUE(InputActionAssetDesc::parse(dir.read(file), now, error)) << error;
    EXPECT_TRUE(now.findMap("Theirs")) << "undoing the edit took their map back";
    EXPECT_FALSE(now.findMap("Ours"));
}

TEST_F(ChangedOnDisk, AMixerIsReadAgain) {
    const fs::path file = asset("Main.mixer");
    AudioMixerDef def = AudioMixerDocument::newProjectMixer();
    dir.write(file, AudioMixerIO::write(def));
    AudioMixerWindow window(project.get());
    window.open(file);
    AudioMixerDef ours = Access::load(window);
    ASSERT_FALSE(ours.groups.empty());
    def.groups.front().volumeDb = -12.0f;
    const std::string theirs = AudioMixerIO::write(def);
    dir.write(file, theirs);
    ours.groups.front().mute = true;
    EXPECT_FALSE(Access::write(window, ours));
    EXPECT_EQ(dir.read(file), theirs) << "their mixer was written over";
    ours = Access::load(window);
    EXPECT_FLOAT_EQ(ours.groups.front().volumeDb, -12.0f);
    ours.groups.front().mute = true;
    EXPECT_TRUE(Access::write(window, ours));
}

TEST_F(ChangedOnDisk, ATilesetIsReadAgain) {
    const fs::path file = asset("ground.tileset");
    TilesetData data;
    data.name = "Ground";
    dir.write(file, tileset::write(data));
    tilemap::TilesetEditorWindow window(project.get());
    window.open(file);
    data.nextId = 40;
    const std::string theirs = tileset::write(data);
    dir.write(file, theirs);
    const auto rename = [](TilesetData& next) { next.name = "Ours"; };
    EXPECT_FALSE(Access::edit(window, rename));
    EXPECT_EQ(dir.read(file), theirs) << "their tileset was written over";
    EXPECT_TRUE(Access::edit(window, rename)) << "the edit made again";
    TilesetData now;
    std::vector<TilesetProblem> problems;
    ASSERT_TRUE(tileset::parse(dir.read(file), now, problems));
    EXPECT_EQ(now.name, "Ours");
    EXPECT_EQ(now.nextId, 40);
}

TEST_F(ChangedOnDisk, TileRulesAreReadAgain) {
    const fs::path file = asset("walls.tilerules");
    TileRulesData data;
    data.name = "Walls";
    dir.write(file, tilerules::write(data));
    tilemap::TileRulesWindow window(project.get());
    window.open(file);
    data.nextId = 40;
    const std::string theirs = tilerules::write(data);
    dir.write(file, theirs);
    const auto rename = [](TileRulesData& next) { next.name = "Ours"; };
    EXPECT_FALSE(Access::edit(window, rename));
    EXPECT_EQ(dir.read(file), theirs) << "their rules were written over";
    EXPECT_TRUE(Access::edit(window, rename)) << "the edit made again";
    TileRulesData now;
    std::vector<TilesetProblem> problems;
    ASSERT_TRUE(tilerules::parse(dir.read(file), now, problems));
    EXPECT_EQ(now.name, "Ours");
    EXPECT_EQ(now.nextId, 40);
}

// a merge's conflict markers, say: the window has nothing to edit until the file parses again
TEST_F(ChangedOnDisk, TileRulesThatDoNotParseAreNotWrittenOver) {
    const fs::path file = asset("walls.tilerules");
    TileRulesData data;
    data.name = "Walls";
    dir.write(file, tilerules::write(data));
    tilemap::TileRulesWindow window(project.get());
    window.open(file);
    const auto rename = [](TileRulesData& next) { next.name = "Ours"; };
    const std::string broken = "<<<<<<< HEAD\n" + tilerules::write(data);
    // found by the edit, then by the window's own look at the disk
    for (const bool polled : {false, true}) {
        dir.write(file, broken);
        if (polled) Access::poll(window, true);
        EXPECT_FALSE(Access::edit(window, rename));
        EXPECT_FALSE(Access::edit(window, rename)) << "the edit made again";
        EXPECT_FALSE(Access::isLoaded(window));
        EXPECT_EQ(dir.read(file), broken) << "written over, polled " << polled;

        dir.write(file, tilerules::write(data));
        Access::poll(window, true);
        EXPECT_TRUE(Access::isLoaded(window));
    }
    EXPECT_TRUE(Access::edit(window, rename));
    EXPECT_NE(dir.read(file).find("Ours"), std::string::npos);
}

// An undo writes the file: the edit right after it is on what the undo wrote
TEST_F(ChangedOnDisk, ATileEditRightAfterAnUndoIsTaken) {
    const fs::path tilesetFile = asset("ground.tileset"), rulesFile = asset("walls.tilerules");
    TilesetData tiles;
    tiles.name = "Ground";
    dir.write(tilesetFile, tileset::write(tiles));
    TileRulesData rules;
    rules.name = "Walls";
    dir.write(rulesFile, tilerules::write(rules));
    tilemap::TilesetEditorWindow tilesetWindow(project.get());
    tilesetWindow.open(tilesetFile);
    tilemap::TileRulesWindow rulesWindow(project.get());
    rulesWindow.open(rulesFile);
    const auto check = [&](auto& window, const fs::path& file, const auto& rename) {
        Access::poll(window, true);
        ASSERT_TRUE(Access::edit(window, rename));
        Access::poll(window, false);
        const fs::file_time_type written = fs::last_write_time(file);
        ASSERT_TRUE(history()->undo());
        // both writes in one tick of the file's clock, as on a system where it is coarse
        fs::last_write_time(file, written);
        Access::poll(window, false);
        EXPECT_TRUE(Access::edit(window, rename)) << file.filename() << ": refused as another program's change";
        EXPECT_NE(dir.read(file).find("Ours"), std::string::npos) << file.filename();
    };
    check(tilesetWindow, tilesetFile, [](TilesetData& next) { next.name = "Ours"; });
    check(rulesWindow, rulesFile, [](TileRulesData& next) { next.name = "Ours"; });
}

// a drag writes at every step, merged into one: the steps after their change are a step of their own,
// so undoing them does not take it back
TEST_F(ChangedOnDisk, APaletteIsReadAgainInTheMiddleOfADrag) {
    const fs::path file = asset("sky.palette");
    jasperengine::pixelart::Palette palette;
    palette.name = "Sky";
    palette.colors = {jasperengine::pixelart::Rgba8{0, 0, 0, 255}, jasperengine::pixelart::Rgba8{255, 255, 255, 255}};
    dir.write(file, jasperengine::pixelart::PaletteCodec::write(palette));
    PaletteWindow window(project.get(), nullptr, nullptr);
    window.open(file);
    const auto columns = [](int count) { return [count](jasperengine::pixelart::Palette& next) { next.columns = count; }; };
    ASSERT_TRUE(Access::write(window, columns(9), "drag"));
    ASSERT_TRUE(jasperengine::pixelart::PaletteCodec::write(palette) != dir.read(file));
    palette.columns = 9;
    palette.author = "Theirs";
    const std::string theirs = jasperengine::pixelart::PaletteCodec::write(palette);
    dir.write(file, theirs);
    EXPECT_FALSE(Access::write(window, columns(10), "drag"));
    EXPECT_EQ(dir.read(file), theirs) << "their palette was written over";
    EXPECT_TRUE(Access::write(window, columns(11), "drag"));
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(dir.read(file), theirs) << "undoing the drag took their change back";
}

TEST_F(ChangedOnDisk, ABuildProfileEditGoesOnTheNewFile) {
    const fs::path file = BuildProfileFile::pathOf(project->getProjectPath(), "Demo");
    fs::create_directories(file.parent_path());
    BuildProfile profile;
    profile.name = "Demo";
    profile.productName = "Box";
    profile.overrides["player.company_name"] = "Before";
    dir.write(file, BuildProfileFile::encode(profile));
    BuildProfilesPane pane;
    Access::load(pane, profile);
    const auto typed = [](const char* text) { return [text](BuildProfile& next) { next.productName = text; }; };
    ASSERT_TRUE(Access::commit(pane, project.get(), typed("Box D"), "productName"));

    profile.productName = "Box D";
    profile.identifier = "com.theirs.box";
    profile.overrides["player.company_name"] = "Theirs";
    const std::string theirs = BuildProfileFile::encode(profile);
    dir.write(file, theirs);
    EXPECT_TRUE(Access::commit(pane, project.get(), typed("Box De"), "productName"));
    BuildProfile now;
    std::string error;
    ASSERT_TRUE(BuildProfileFile::read(file, now, error)) << error;
    EXPECT_EQ(now.productName, "Box De");
    EXPECT_EQ(now.identifier, "com.theirs.box") << "their identifier was written over";
    EXPECT_EQ(now.overrides["player.company_name"], "Theirs");
    ASSERT_TRUE(history()->undo());
    EXPECT_EQ(dir.read(file), theirs) << "undoing the typing took their change back";
}

// a mesh's linked .material is written a moment after the edit
namespace {

    // a mesh whose first submesh is linked to assets/stone.material
    class LinkedMaterialOnDisk : public ChangedOnDisk {
    protected:
        fs::path file;
        Material material;
        SceneProject* scene = nullptr;
        Entity entity = NULL_ENTITY;
        std::unique_ptr<InspectorWindow> window;

        void SetUp() override {
            ChangedOnDisk::SetUp();
            Access::pauseThumbnails();
            file = asset("stone.material");
            material.name = "assets/stone.material";
            ASSERT_EQ(project->models().writeMaterialFile("assets/stone.material", material), SaveResult::Saved);
            project->createNewScene("Stones", SceneType::SCENE_3D);
            scene = project->getScene(project->getSelectedSceneId());
            ASSERT_TRUE(scene && scene->scene);
            entity = scene->scene->createEntity();
            scene->scene->addComponent<MeshComponent>(entity, {});
            scene->entities.push_back(entity);
            MeshComponent& mesh = scene->scene->getComponent<MeshComponent>(entity);
            mesh.numSubmeshes = 1;
            mesh.submeshes[0].material = material;
            project->models().linkMaterialFile(scene->id, entity, 0, "assets/stone.material");
            window = std::make_unique<InspectorWindow>(project.get());
        }

        void TearDown() override {
            if (scene) scene->isModified = false;
            window.reset();
            Access::dropThumbnails();
            ChangedOnDisk::TearDown();
        }

        Material& shown(Entity mesh) { return scene->scene->getComponent<MeshComponent>(mesh).submeshes[0].material; }
        Material& shown() { return shown(entity); }
        void edit(Entity mesh, float metallic) {
            // (the Inspector draws the material's row before anybody edits it)
            EXPECT_TRUE(project->models().isMaterialFileLinked(scene->id, mesh, 0));
            shown(mesh).metallicFactor = metallic;
            Access::materialEdited(*window, scene->id, mesh, project->normalizeToProjectRelative(file).generic_string());
        }
        void edit(float metallic) { edit(entity, metallic); }
        Entity duplicated() {
            DuplicateEntityCmd duplicate(project.get(), scene->id, {entity});
            EXPECT_TRUE(duplicate.execute());
            return duplicate.getCreatedRoots().empty() ? NULL_ENTITY : duplicate.getCreatedRoots()[0];
        }
        // another program's version: no save of the editor's
        std::string theyWrite(float roughness) {
            Material theirs = material;
            theirs.roughnessFactor = roughness;
            const std::string text = project->models().materialFileText(file, theirs);
            dir.write(file, text);
            return text;
        }
        void expectTheirs(const std::string& theirs, float roughness) {
            EXPECT_EQ(dir.read(file), theirs) << "their material was written over";
            EXPECT_FLOAT_EQ(shown().roughnessFactor, roughness) << "the mesh shows the file";
        }
    };

}

TEST_F(LinkedMaterialOnDisk, AChangeDuringAnEditStays) {
    edit(0.25f);
    const std::string theirs = theyWrite(0.125f);
    Access::flush(*window, scene->id);
    expectTheirs(theirs, 0.125f);
}

// the file changed before the edit, and the hot reload has not brought it yet
TEST_F(LinkedMaterialOnDisk, AChangeBeforeAnEditStays) {
    const std::string theirs = theyWrite(0.125f);
    edit(0.25f);
    Access::flush(*window, scene->id);
    expectTheirs(theirs, 0.125f);

    // the edit made again is on their version, and so is the one after it
    for (const float metallic : {0.25f, 0.75f}) {
        edit(metallic);
        Access::flush(*window, scene->id);
        const Material written = Stream::decodeMaterial(DocumentFiles::read(file, DocumentKind::Material).root);
        EXPECT_FLOAT_EQ(written.metallicFactor, metallic);
        EXPECT_FLOAT_EQ(written.roughnessFactor, 0.125f);
    }
}

// The material's own Inspector refuses an edit too, and the mesh goes back to what it showed: that is
// not their version, so an edit through the mesh is refused as well
TEST_F(LinkedMaterialOnDisk, AnEditRefusedInItsInspectorKeepsTheLinksVersion) {
    Access::inspect(*window, file);
    const std::string theirs = theyWrite(0.125f);
    Access::editInspected(*window, 0.5f);
    EXPECT_EQ(dir.read(file), theirs);
    EXPECT_FLOAT_EQ(shown().metallicFactor, material.metallicFactor);
    edit(0.25f);
    Access::flush(*window, scene->id);
    expectTheirs(theirs, 0.125f);
}

// Undo of an unlink brings back the material as the submesh had it, not as the file is by then
TEST_F(LinkedMaterialOnDisk, AnUndoneUnlinkKeepsItsVersion) {
    UnlinkMaterialCmd unlink(project.get(), scene->id, ComponentType::MeshComponent, "submeshes[0].material", 0, {entity});
    ASSERT_TRUE(unlink.execute());
    const std::string theirs = theyWrite(0.125f);
    unlink.undo();
    edit(0.25f);
    Access::flush(*window, scene->id);
    expectTheirs(theirs, 0.125f);
}

// #1654: a copy follows the file too, with its source and once it is the only one that names the file
TEST_F(LinkedMaterialOnDisk, ACopyFollowsTheFile) {
    const Entity copy = duplicated();
    ASSERT_NE(copy, NULL_ENTITY);
    theyWrite(0.125f);
    project->models().reapplyLinkedMaterialFiles();
    EXPECT_FLOAT_EQ(shown().roughnessFactor, 0.125f);
    EXPECT_FLOAT_EQ(shown(copy).roughnessFactor, 0.125f);

    const Entity last = duplicated();
    ASSERT_NE(last, NULL_ENTITY);
    UnlinkMaterialCmd unlink(project.get(), scene->id, ComponentType::MeshComponent, "submeshes[0].material", 0, {entity, copy});
    ASSERT_TRUE(unlink.execute());
    theyWrite(0.5f);
    project->models().reapplyLinkedMaterialFiles();
    EXPECT_FLOAT_EQ(shown(copy).roughnessFactor, 0.125f) << "unlinked";
    EXPECT_FALSE(project->models().isMaterialFileLinked(scene->id, copy, 0));
    EXPECT_FLOAT_EQ(shown(last).roughnessFactor, 0.5f);
}

// A copy shows its source's version of the file, not the one the file has when the copy is first edited
TEST_F(LinkedMaterialOnDisk, AnEditOfACopyStaysOffTheirs) {
    const Entity copy = duplicated();
    ASSERT_NE(copy, NULL_ENTITY);
    const std::string theirs = theyWrite(0.125f);
    edit(copy, 0.25f);
    Access::flush(*window, scene->id);
    expectTheirs(theirs, 0.125f);
    EXPECT_FLOAT_EQ(shown(copy).roughnessFactor, 0.125f);
    edit(copy, 0.25f);
    Access::flush(*window, scene->id);
    EXPECT_FLOAT_EQ(Stream::decodeMaterial(DocumentFiles::read(file, DocumentKind::Material).root).metallicFactor, 0.25f) << "made again on theirs";
}

// The mesh comes back with the values it had, which no version of the file on the disk has
TEST_F(LinkedMaterialOnDisk, AnEditAfterAnUndoneDeleteStaysOffTheirs) {
    DeleteEntityCmd remove(project.get(), scene->id, std::vector<Entity>{entity});
    ASSERT_TRUE(remove.execute());
    const std::string theirs = theyWrite(0.125f);
    project->models().reapplyLinkedMaterialFiles();
    remove.undo();
    edit(0.25f);
    Access::flush(*window, scene->id);
    expectTheirs(theirs, 0.125f);
}

// A .material another program just made: the editor puts its GUID in once the file has kept still for two
// seconds (#1708). What was linked or shown before that is no edit of an older version
namespace {

    class MaterialWaitingForItsGuid : public LinkedMaterialOnDisk {
    protected:
        HotReloadService& reload = HotReloadService::get();
        std::chrono::steady_clock::time_point now{std::chrono::hours(1)};
        std::string guid;

        void SetUp() override {
            LinkedMaterialOnDisk::SetUp();
            AssetDatabase::setSettling(AssetDatabase::SETTLE_TIME, [this]() { return now; });
            reload.startWatching(*project);
            ASSERT_TRUE(FileWatchService::get().isAttached());
        }
        void TearDown() override {
            reload.stopWatching();
            AssetDatabase::setSettling(std::chrono::milliseconds(0));
            LinkedMaterialOnDisk::TearDown();
        }

        // what the editor's frames do with the changes they hear of
        void hear() {
            EXPECT_TRUE(FileWatchService::get().flush(std::chrono::milliseconds(5000)));
            for (int i = 0; i < 10 && !reload.idle(); i++) {
                testsupport::SingleBackgroundSlot{}.drain();
                reload.update();
            }
            EXPECT_TRUE(reload.idle());
        }
        void arrivesAndIsLinked(const std::string& name) {
            file = asset(name + ".material");
            const std::string relative = project->normalizeToProjectRelative(file).generic_string();
            dir.write(file, "name: " + name + "\nroughnessFactor: 0.5\n");
            hear();
            project->refreshAssetDatabase(true);
            guid = project->getAssetDatabase().getGuid(relative);
            ASSERT_FALSE(guid.empty());
            ASSERT_EQ(dir.read(file).find("guid:"), std::string::npos) << "it waits";
            shown() = Stream::decodeMaterial(DocumentFiles::read(file, DocumentKind::Material).root);
            shown().name = relative;
            project->models().linkMaterialFile(scene->id, entity, 0, relative);
        }
        void getsItsGuid() {
            now += AssetDatabase::SETTLE_TIME;
            project->refreshAssetDatabase(true);
            ASSERT_NE(dir.read(file).find("guid: " + guid), std::string::npos);
        }
        void expectTheEditInTheFile() {
            const Material written = Stream::decodeMaterial(DocumentFiles::read(file, DocumentKind::Material).root);
            EXPECT_FLOAT_EQ(written.metallicFactor, 0.25f) << "the edit was lost";
            EXPECT_FLOAT_EQ(written.roughnessFactor, 0.5f);
            EXPECT_NE(dir.read(file).find("guid: " + guid), std::string::npos) << dir.read(file);
            EXPECT_EQ(project->getAssetDatabase().getGuid(project->normalizeToProjectRelative(file)), guid);
        }
    };

}

TEST_F(MaterialWaitingForItsGuid, AnEditOfItIsWritten) {
    const std::function<void()> theGuid = [this]() { getsItsGuid(); };
    const std::function<void()> theReload = [this]() { hear(); };
    const std::function<void()> theEdit = [this]() { edit(0.25f); };
    const std::function<void()> theWrite = [this]() { Access::flush(*window, scene->id); };
    const std::vector<std::pair<std::string, std::vector<std::function<void()>>>> orders = {
        {"made_after", {theGuid, theReload, theEdit, theWrite}},
        {"made_before_the_reload", {theGuid, theEdit, theReload, theWrite}},
        {"held_meanwhile", {theEdit, theGuid, theReload, theWrite}},
        {"written_before_the_reload", {theEdit, theGuid, theWrite, theReload}},
    };
    for (const auto& [name, steps] : orders) {
        SCOPED_TRACE(name);
        ASSERT_NO_FATAL_FAILURE(arrivesAndIsLinked(name));
        for (const std::function<void()>& step : steps) ASSERT_NO_FATAL_FAILURE(step());
        hear();
        expectTheEditInTheFile();
        EXPECT_FLOAT_EQ(shown().metallicFactor, 0.25f);
    }
}

TEST_F(MaterialWaitingForItsGuid, AnEditInItsOwnInspectorIsWritten) {
    ASSERT_NO_FATAL_FAILURE(arrivesAndIsLinked("inspected"));
    Access::inspect(*window, file);
    ASSERT_NO_FATAL_FAILURE(getsItsGuid());
    hear();
    Access::editInspected(*window, 0.25f);
    hear();
    expectTheEditInTheFile();
}

// (the GUID is the only thing an edit goes over)
TEST_F(MaterialWaitingForItsGuid, AnotherProgramsChangeAfterTheGuidStays) {
    ASSERT_NO_FATAL_FAILURE(arrivesAndIsLinked("theirs"));
    edit(0.25f);
    ASSERT_NO_FATAL_FAILURE(getsItsGuid());
    const std::string theirs = dir.read(file) + "alphaCutoff: 0.75\n";
    dir.write(file, theirs);
    Access::flush(*window, scene->id);
    EXPECT_EQ(dir.read(file), theirs);
    EXPECT_FLOAT_EQ(shown().alphaCutoff, 0.75f) << "the mesh shows the file";
}

// The GUID changes nothing in the picture: the material is not drawn again for it, nor asked again when its
// drawing was given up on (it never loads). A change of another program is
TEST_F(MaterialWaitingForItsGuid, IsNotDrawnAgainForItsGuid) {
    ASSERT_NE(Backend::getApp().getProjectWindow(), nullptr);
    Project* const before = Access::showProject(project.get());
    for (const bool givenUp : {false, true}) {
        SCOPED_TRACE(givenUp ? "given up on" : "drawn");
        ASSERT_NO_FATAL_FAILURE(arrivesAndIsLinked(givenUp ? "never" : "drawn"));
        Access::request(file);
        EXPECT_TRUE(Access::isAskedFor(file)) << "a new file is drawn";
        Access::drawn(file, project->getThumbnailPath(file), givenUp);
        ASSERT_NO_FATAL_FAILURE(getsItsGuid());
        Access::changed(file);
        EXPECT_FALSE(Access::isAskedFor(file)) << "the hot reload tells it of the GUID";
        Access::request(file);
        EXPECT_FALSE(Access::isAskedFor(file)) << "the folder is listed again";
        EXPECT_EQ(fs::exists(project->getThumbnailPath(file)), !givenUp) << "its picture goes by the file of now";

        dir.write(file, dir.read(file) + "alphaCutoff: 0.75\n");
        Access::changed(file);
        EXPECT_TRUE(Access::isAskedFor(file)) << "another program changed it";
    }
    Access::forgetDrawn();
    Access::showProject(before);
}

}  // namespace ChangedOnDiskTest_cpp
