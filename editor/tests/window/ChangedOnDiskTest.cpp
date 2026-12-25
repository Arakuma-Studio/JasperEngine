// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The windows that write an asset at every edit do it from the document they read, and look at the
// file for another program's change (a pull, an agent, a text editor) only every half second: an edit
// made in between wrote the old document over that change (#1639). Each edit now looks first: it goes
// on the file as it is now, or is refused and the file read again.

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include "DocumentFile.h"
#include "Project.h"
#include "Scene.h"
#include "Stream.h"
#include "audio/AudioMixerDocument.h"
#include "audio/AudioMixerIO.h"
#include "buildprofile/BuildProfile.h"
#include "command/CommandHistory.h"
#include "command/type/ParticleEffectAssetCmd.h"
#include "component/MeshComponent.h"
#include "input/InputActions.h"
#include "particles/ParticleEffectCodec.h"
#include "particles/ParticleEffectLibrary.h"
#include "pixelart/Palette.h"
#include "tilemap/TileRules.h"
#include "tilemap/TileRulesWindow.h"
#include "tilemap/Tileset.h"
#include "tilemap/TilesetEditorWindow.h"
#include "window/AudioMixerWindow.h"
#include "window/InputActionsWindow.h"
#include "window/InspectorWindow.h"
#include "window/PaletteWindow.h"
#include "window/dialog/BuildProfilesPane.h"

#include "imgui.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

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
TEST_F(ChangedOnDisk, ALinkedMaterialKeepsTheirFile) {
    const fs::path file = asset("stone.material");
    Material material;
    material.name = "assets/stone.material";
    ASSERT_EQ(project->writeMaterialFile("assets/stone.material", material), SaveResult::Saved);
    project->createNewScene("Materials", SceneType::SCENE_3D);
    SceneProject* sceneProject = project->getScene(project->getSelectedSceneId());
    ASSERT_TRUE(sceneProject && sceneProject->scene);
    const Entity entity = sceneProject->scene->createEntity();
    sceneProject->scene->addComponent<MeshComponent>(entity, {});
    sceneProject->entities.push_back(entity);
    MeshComponent& mesh = sceneProject->scene->getComponent<MeshComponent>(entity);
    mesh.numSubmeshes = 1;
    mesh.submeshes[0].material = material;
    project->linkMaterialFile(sceneProject->id, entity, 0, "assets/stone.material");

    InspectorWindow window(project.get());
    mesh.submeshes[0].material.metallicFactor = 0.25f;
    Access::materialEdited(window, sceneProject->id, entity, "assets/stone.material");
    material.roughnessFactor = 0.125f;
    ASSERT_EQ(project->writeMaterialFile("assets/stone.material", material), SaveResult::Saved);
    const std::string theirs = dir.read(file);
    Access::flush(window, sceneProject->id);
    EXPECT_EQ(dir.read(file), theirs) << "their material was written over";
    const Material& shown = sceneProject->scene->getComponent<MeshComponent>(entity).submeshes[0].material;
    EXPECT_FLOAT_EQ(shown.roughnessFactor, 0.125f) << "the mesh shows the file";
    sceneProject->isModified = false;
}

}  // namespace ChangedOnDiskTest_cpp
