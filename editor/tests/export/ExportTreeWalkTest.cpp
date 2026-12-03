// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The linked-folder walk of the assets, Lua and shader sources (Exporter::walkTree, S68): a folder
// it cannot list fails the export, named (export-pipeline 5.2), never a folder shipped in part;
// a missing assets folder ships none.

#include "Exporter.h"
#include "Project.h"

#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace ExportTreeWalkTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

TEST(ExportTreeWalk, ASubfolderItCannotListFailsTheWalk) {
    TestTempDir dir("export-tree-walk");
    TestTempDir::write(dir / "assets/a/one.png", "png");
    TestTempDir::write(dir / "assets/b/two.png", "png");
    Exporter exporter;
    std::vector<std::string> visited;
    std::error_code ec;
    ExporterTestAccess::walkTree(exporter, dir / "assets",
        [&](const fs::directory_entry&, const fs::path& relPath, bool isDirectory, const fs::path&) {
            visited.push_back(relPath.generic_string());
            // listed, then a file put in its place before it is entered: ENOTDIR
            if (isDirectory && relPath == "a") {
                fs::remove_all(dir / "assets/a");
                TestTempDir::write(dir / "assets/a", "now a file");
            }
            return ExporterTestAccess::TreeStep::Enter;
        }, ec);
    EXPECT_TRUE(ec) << "the walk failed";
    EXPECT_EQ(ExporterTestAccess::treeListFailure(exporter).filename(), "a");
    ASSERT_FALSE(visited.empty());
    EXPECT_EQ(visited.back(), "a") << "nothing is visited after the folder it could not list";
}

// Git keeps no empty folder: a clone of a project whose assets folder held nothing has none
// (tools/fixtures/html-ui). Its build ships no assets instead of failing (red: "Assets directory
// does not exist").
TEST(ExportTreeWalk, AMissingAssetsFolderShipsNoAssets) {
    TestTempDir dir("export-tree-walk-no-assets");
    TestTempDir::write(dir / "game/project.yaml", "name: NoAssets\nassetsDir: assets\nluaDir: scripts\n");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    ASSERT_FALSE(fs::exists(dir / "game/assets"));
    Exporter exporter;
    std::string error;
    EXPECT_TRUE(ExporterTestAccess::copyAssets(exporter, &project, dir / "export", error)) << error;
    EXPECT_TRUE(fs::is_directory(dir / "export/project/assets"));
    EXPECT_TRUE(fs::is_empty(dir / "export/project/assets"));
    EXPECT_FALSE(fs::exists(dir / "game/assets")) << "the export writes nothing into the project";
}

}  // namespace ExportTreeWalkTest_cpp
