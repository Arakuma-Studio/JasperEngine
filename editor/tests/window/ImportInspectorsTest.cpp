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
#include "window/SpriteAtlasInspector.h"
#include "window/TextureImporterView.h"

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

}  // namespace ImportInspectorsTest_cpp
