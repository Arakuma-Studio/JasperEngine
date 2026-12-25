// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Inspector's importers keep the selected file's settings until Apply; another program (a pull)
// may change the file meanwhile (#1639)

#include <gtest/gtest.h>

#include "support/EditorTestSupport.h"
#include "support/TestTempDir.h"

#include "Project.h"
#include "command/type/SetAssetMetaCmd.h"
#include "sprite/SpriteAtlasDocument.h"
#include "texture/TextureImportSettings.h"
#include "util/PngWriter.h"
#include "window/EditorModal.h"
#include "window/ImporterFields.h"
#include "window/SpriteAtlasInspector.h"
#include "window/TextureImporterView.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace jasperengine::editor {
    struct ImportInspectorsTestAccess {
        static void select(TextureImporterView& view, const std::string& file) { view.select({file}); }
        static void set(TextureImporterView& view, const std::string& key, const YAML::Node& value) { view.setWorking(key, value); }
        static void apply(TextureImporterView& view) { view.apply(); }

        static void select(SpriteAtlasInspector& view, const std::string& file) { view.select(file); }
        static void exclude(SpriteAtlasInspector& view, const std::string& member) {
            view.working.exclude.push_back(member);
            view.dirty = true;
        }
        static void apply(SpriteAtlasInspector& view) { view.apply(); }
        static void revert(SpriteAtlasInspector& view) { view.revert(); }
        static std::string notice(const SpriteAtlasInspector& view) { return view.changeNotice(); }
    };
}

namespace ImportInspectorsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;
using Access = ImportInspectorsTestAccess;

namespace {

    class ImportInspectors : public ::testing::Test {
    protected:
        jasperengine::test::TestTempDir dir{"import-inspectors"};
        std::unique_ptr<Project> project;

        void SetUp() override {
            dir.write(dir.path() / "project.yaml", "name: importinspectors\nassetsDir: assets\n");
            fs::create_directories(dir.path() / "assets");
            project = std::make_unique<Project>();
            project->setSkipProjectLock(true);
            ASSERT_TRUE(project->loadProject(dir.path(), false));
        }

        void TearDown() override {
            if (project) editor::test::closeProject(*project);
        }
    };

    // The "Unapplied Import Settings" prompt on an ImGui context of its own, no GPU
    struct PromptContext {
        static constexpr const char* title = "Unapplied Import Settings##importer_prompt";
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();

        PromptContext() {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1200, 800);
            unsigned char* pixels;
            int w, h;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
        }

        ~PromptContext() {
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        void frame() {
            ImGui::NewFrame();
            ImporterPrompt::draw();
            EditorModal::endFrame();
            ImGui::Render();
        }

        bool isOpen() {
            const ImGuiWindow* window = ImGui::FindWindowByName(title);
            return window && window->Active;
        }

        void press(const char* button) {
            ImGuiWindow* window = ImGui::FindWindowByName(title);
            ASSERT_NE(window, nullptr);
            ImGui::ActivateItemByID(window->GetID(button));
            frame();
        }
    };

}

TEST_F(ImportInspectors, ATextureKeepsTheKeysAnotherProgramChanged) {
    const fs::path file = project->getAssetsPath() / "crate.png";
    const std::vector<unsigned char> pixels(16 * 16 * 2, 0x40);
    ASSERT_TRUE(writeGray16Png(file, 16, 16, pixels.data(), pixels.size()));
    TextureImportSettings ours;
    ours.maxSize = 1024;
    ASSERT_TRUE(SetAssetMetaCmd(project.get(), "assets/crate.png", TextureImportSettings::metaKey, ours.serialize()).execute());

    TextureImporterView view(project.get());
    Access::select(view, "assets/crate.png");
    Access::set(view, "maxSize", YAML::Node(512));
    YAML::Node theirs = ours.serialize();
    theirs["mipmaps"] = false;
    theirs["maxSize"] = 256;
    ASSERT_TRUE(SetAssetMetaCmd(project.get(), "assets/crate.png", TextureImportSettings::metaKey, theirs).execute());
    Access::apply(view);

    TextureImportSettings now;
    ASSERT_TRUE(TextureImportSettings::load(file.string(), now));
    EXPECT_EQ(now.maxSize, 512) << "the edited key";
    TextureImportSettings expected;
    ASSERT_TRUE(TextureImportSettings::parse(theirs, expected));
    expected.maxSize = 512;
    EXPECT_TRUE(now == expected) << "a key the user did not touch went back";
}

TEST_F(ImportInspectors, AnAtlasAsksBeforeItWritesOverAChange) {
    const fs::path file = project->getAssetsPath() / "ui.spriteatlas";
    sprite::SpriteAtlasDocument document;
    dir.write(file, sprite::writeSpriteAtlas(document));
    SpriteAtlasInspector view(project.get());
    Access::select(view, "assets/ui.spriteatlas");
    Access::exclude(view, "ours.png");

    document.exclude = {"theirs.png"};
    const std::string theirs = sprite::writeSpriteAtlas(document);
    dir.write(file, theirs);
    Access::apply(view);
    EXPECT_EQ(dir.read(file), theirs) << "their atlas was written over";
    EXPECT_TRUE(view.hasPendingEdits());
    // said once: a second Apply is the user's answer
    Access::apply(view);
    EXPECT_FALSE(view.hasPendingEdits());
    EXPECT_NE(dir.read(file).find("ours.png"), std::string::npos);
}

TEST_F(ImportInspectors, AnAtlasThatCannotBeReadIsNotWrittenOver) {
    const fs::path file = project->getAssetsPath() / "ui.spriteatlas";
    sprite::SpriteAtlasDocument document;
    dir.write(file, sprite::writeSpriteAtlas(document));
    SpriteAtlasInspector view(project.get());
    Access::select(view, "assets/ui.spriteatlas");
    Access::exclude(view, "ours.png");

    const std::string broken = "<<<<<<< HEAD\n{";
    dir.write(file, broken);
    for (int press = 0; press < 2; press++) {
        Access::apply(view);
        EXPECT_EQ(dir.read(file), broken) << "Apply " << press + 1;
        EXPECT_TRUE(view.hasPendingEdits());
        EXPECT_NE(Access::notice(view).find("cannot be read"), std::string::npos) << Access::notice(view);
    }

    // repaired: it is another version still, asked about once
    document.exclude = {"theirs.png"};
    const std::string theirs = sprite::writeSpriteAtlas(document);
    dir.write(file, theirs);
    Access::apply(view);
    EXPECT_EQ(dir.read(file), theirs);
    Access::revert(view);
    EXPECT_FALSE(view.hasPendingEdits());
    Access::exclude(view, "more.png");
    Access::apply(view);
    EXPECT_NE(dir.read(file).find("theirs.png"), std::string::npos) << "Revert did not take their version";
}

TEST_F(ImportInspectors, ThePromptStaysWhenAnApplyIsRefused) {
    const fs::path file = project->getAssetsPath() / "ui.spriteatlas";
    sprite::SpriteAtlasDocument document;
    dir.write(file, sprite::writeSpriteAtlas(document));
    SpriteAtlasInspector view(project.get());
    Access::select(view, "assets/ui.spriteatlas");
    Access::exclude(view, "ours.png");
    document.exclude = {"theirs.png"};
    const std::string theirs = sprite::writeSpriteAtlas(document);
    dir.write(file, theirs);

    PromptContext prompt;
    bool wentOn = false;
    ASSERT_TRUE(ImporterPrompt::guard([&wentOn]() { wentOn = true; }));
    prompt.frame();
    prompt.frame();
    ASSERT_TRUE(prompt.isOpen());
    prompt.press("Apply");
    EXPECT_EQ(dir.read(file), theirs) << "Apply wrote over it unasked";
    EXPECT_FALSE(wentOn) << "the selection moved on with the edits not applied";
    EXPECT_FALSE(Access::notice(view).empty());
    prompt.frame();
    ASSERT_TRUE(prompt.isOpen());
    prompt.press("Apply");
    EXPECT_NE(dir.read(file).find("ours.png"), std::string::npos);
    EXPECT_TRUE(wentOn);
    prompt.frame();
    EXPECT_FALSE(prompt.isOpen());
}

}  // namespace ImportInspectorsTest_cpp
