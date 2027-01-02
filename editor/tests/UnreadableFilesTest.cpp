// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A disk error in the middle of a file the editor reads to write it again, or to keep it for undo: the step
// fails, and every file stays as it was; an export makes no pack of the part that was read. An std::ifstream
// does not reliably tell such a read from the end of the file, so these go through SharedFileReader, whose
// reads the test makes fail.

#include "Project.h"
#include "bundle/BundleKeys.h"
#include "command/type/RemoveFilesCmd.h"
#include "command/type/SaveSlotCmd.h"
#include "command/type/WriteFilesCmd.h"
#include "cook/JPakWriter.h"
#include "htmlui/HtmlUiImportMaintenance.h"
#include "htmlui/ImportManifestWriter.h"
#include "io/watch/SharedFileReader.h"
#include "jobs/JobSystem.h"
#include "mcp/tools/SpriteNormalsSheetWrite.h"
#include "save/SaveGameStore.h"
#include "util/SafeWrite.h"
#include "util/ZipArchive.h"
#include "vat/VatAssetFiles.h"

#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace UnreadableFilesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

namespace {

    // More than one read, so that what comes before the error looks like a whole file
    constexpr size_t LENGTH = static_cast<size_t>(kFaultChunkSize) * 2 + 100;

    std::map<std::string, std::string> filesIn(const fs::path& dir) {
        std::map<std::string, std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(dir))
            if (entry.is_regular_file()) files[entry.path().generic_string()] = TestTempDir::read(entry.path());
        return files;
    }

    std::string littleEndian(uint32_t value) {
        std::string out;
        for (int i = 0; i < 4; i++) out += static_cast<char>(value >> (8 * i));
        return out;
    }

    // A binary glTF: the JSON chunk, then a BIN chunk that goes on past the first read
    std::string glb() {
        const std::string json = "{\"asset\":{\"version\":\"2.0\"}} ";
        const std::string chunks = littleEndian(static_cast<uint32_t>(json.size())) + "JSON" + json +
                                   littleEndian(static_cast<uint32_t>(LENGTH)) + std::string("BIN\0", 4) + std::string(LENGTH, '\x07');
        return "glTF" + littleEndian(2) + littleEndian(static_cast<uint32_t>(12 + chunks.size())) + chunks;
    }

    jasperengine::htmlui::compat::ImportEntry htmluiImport(const std::string& name) {
        jasperengine::htmlui::compat::ImportEntry entry;
        entry.url = "https://images.example.com/" + name;
        entry.kind = "image";
        entry.path = "htmlui-imports/images/" + name;
        return entry;
    }

    struct Row {
        const char* what;
        const char* file;       // the one whose second read fails
        std::string bytes;
        std::function<bool(const fs::path& root)> step;     // whether it says it succeeded
    };

    std::vector<Row> rows() {
        const auto write = [](const fs::path& file) {
            return WriteFilesCmd(std::vector<WriteFilesCmd::Item>{{file, "new"}}, [](const std::vector<fs::path>&) {}).execute();
        };
        return {
            {"Write Files keeps the old text for undo", "notes.txt", std::string(LENGTH, 'n'),
             [write](const fs::path& root) { return write(root / "notes.txt"); }},
            {"Remove Files keeps the files for undo", "b.txt", std::string(LENGTH, 'b'),
             [](const fs::path& root) { return RemoveFilesCmd(std::vector<fs::path>{root / "a.txt", root / "b.txt"}, nullptr).execute(); }},
            {"Delete Save Slot keeps the slot for undo", "saves/hero.g1.jsave", std::string(LENGTH, 's'),
             [](const fs::path& root) {
                 savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
                 store.setFolder(root / "saves");
                 const bool done = SaveSlotCmd(SaveSlotCmd::Action::Delete, "hero").execute();
                 store.flush();
                 jobs::drainMainQueue();
                 store.setFolder({});
                 return done;
             }},
            {"a Vertex Animation's mesh gets new JSON", "hero.vat.glb", glb(),
             [](const fs::path& root) { return editor::vat::writeGlbJson(root / "hero.vat.glb", "{\"asset\":{\"version\":\"2.0\"}}"); }},
            {"a copy", "image.png", std::string(LENGTH, 'i'),
             [](const fs::path& root) {
                 std::string error;
                 return safewrite::copyResolvedBeneath(root, root / "image.png", root / "copy.png", false, error);
             }},
            {"a copy over another file", "image.png", std::string(LENGTH, 'i'),
             [](const fs::path& root) {
                 std::string error;
                 return safewrite::copyResolvedBeneath(root, root / "image.png", root / "a.txt", true, error);
             }},
            {"a game's content pack", "content/music.ogg", std::string(LENGTH, 'm'),
             [](const fs::path& root) {
                 cook::JPakStats stats;
                 std::string error;
                 return cook::writeJPak(root / "content", root / "game.jpak", {}, stats, error);
             }},
            {"an Android package", "lib/libgame.so", std::string(LENGTH, 'l'),
             [](const fs::path& root) {
                 const TestTempDir out("unreadable-files");
                 ZipWriter package;
                 std::string error;
                 return package.open(out / "game.apk", error) && package.addFile("lib/arm64-v8a/libgame.so", root / "lib/libgame.so", true, error) &&
                        package.finish(error);
             }},
            {"a new contact sheet over the old one", "sheet.png", std::string(LENGTH, 'o'),
             [](const fs::path& root) {
                 mcp::SheetWrite sheet;
                 std::string error;
                 if (!sheet.write(root, root / "sheet.png", {1, 2, 3}, error)) return false;
                 sheet.commit();
                 return true;
             }},
            {"the HTML UI imports get another entry", "htmlui-imports/manifest.json", "{\"version\": 1, \"entries\": []}" + std::string(LENGTH, '\n'),
             [](const fs::path& root) { return editor::htmlui::ImportManifestWriter(root).add({htmluiImport("b.png")}); }},
            // (cut at a line's end it still parses, as a shorter list)
            {"the public bundle keys", "EditorSettings/BundleSigning.yaml", "formatVersion: 1\n" + std::string(LENGTH, '\n') + "future: 1\n",
             [](const fs::path& root) {
                 BundleSigningFile keys;
                 std::string error;
                 return bundlekeys::read(root, keys, error);
             }},
        };
    }

    // `fail`: the second read of the row's file fails
    bool run(const Row& row, const fs::path& root, bool fail) {
        TestTempDir::write(root / "a.txt", "a");
        TestTempDir::write(root / row.file, row.bytes);
        const fs::path file = root / row.file;
        setReadFaultInjector([file, fail](const fs::path& path, uint64_t offset) {
            return fail && offset == kFaultChunkSize && path.filename() == file.filename();
        });
        const bool done = row.step(root);
        setReadFaultInjector(nullptr);
        return done;
    }

}

TEST(UnreadableFiles, AFailedReadChangesNoFile) {
    for (const Row& row : rows()) {
        const TestTempDir good("unreadable-files"), bad("unreadable-files");
        EXPECT_TRUE(run(row, good.path(), false)) << row.what << ": the step itself";

        TestTempDir::write(bad / "a.txt", "a");
        TestTempDir::write(bad / row.file, row.bytes);
        const auto before = filesIn(bad.path());
        EXPECT_FALSE(run(row, bad.path(), true)) << row.what;
        EXPECT_TRUE(filesIn(bad.path()) == before) << row.what;
    }
}

// A page that cannot be read whole may use any of the imports, and this deletion has no undo
TEST(UnreadableFiles, RemoveUnusedDeletesNothingWhenAPageIsNotRead) {
    const TestTempDir dir("unreadable-files");
    editor::htmlui::ImportTarget target;
    target.projectRoot = target.assetsDir = dir.path();
    ASSERT_TRUE(editor::htmlui::ImportManifestWriter(dir.path()).add({htmluiImport("used.png"), htmluiImport("unused.png")}));
    TestTempDir::write(dir / "htmlui-imports/images/used.png", "u");
    TestTempDir::write(dir / "htmlui-imports/images/unused.png", "n");
    TestTempDir::write(dir / "page.html", "<html><body>" + std::string(LENGTH, '\n') + "<img src=\"https://images.example.com/used.png\"></body></html>");
    const auto before = filesIn(dir.path());

    setReadFaultInjector([](const fs::path& path, uint64_t offset) { return path.filename() == "page.html" && offset == kFaultChunkSize; });
    editor::htmlui::RemoveUnusedResult result = editor::htmlui::removeUnusedImports(target);
    setReadFaultInjector(nullptr);
    EXPECT_NE(result.error.find("page.html"), std::string::npos) << result.error;
    EXPECT_TRUE(result.removedUrls.empty());
    EXPECT_TRUE(filesIn(dir.path()) == before);

    result = editor::htmlui::removeUnusedImports(target);
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.deletedFiles, std::vector<std::string>{"htmlui-imports/images/unused.png"});
}

#ifndef _WIN32
// Nor does it when a folder cannot be opened: the page in it is never seen
TEST(UnreadableFiles, RemoveUnusedDeletesNothingWhenAFolderCannotBeOpened) {
    if (::geteuid() == 0) GTEST_SKIP() << "root opens every folder";
    const TestTempDir dir("unreadable-files");
    editor::htmlui::ImportTarget target;
    target.projectRoot = target.assetsDir = dir.path();
    ASSERT_TRUE(editor::htmlui::ImportManifestWriter(dir.path()).add({htmluiImport("used.png"), htmluiImport("unused.png")}));
    TestTempDir::write(dir / "htmlui-imports/images/used.png", "u");
    TestTempDir::write(dir / "htmlui-imports/images/unused.png", "n");
    TestTempDir::write(dir / "pages/page.html", "<html><body><img src=\"https://images.example.com/used.png\"></body></html>");
    const auto before = filesIn(dir.path());

    fs::permissions(dir / "pages", fs::perms::none);
    editor::htmlui::RemoveUnusedResult result = editor::htmlui::removeUnusedImports(target);
    const size_t withoutError = editor::htmlui::findProjectDocuments(target).size();
    fs::permissions(dir / "pages", fs::perms::owner_all);
    EXPECT_NE(result.error.find("pages"), std::string::npos) << result.error;
    EXPECT_TRUE(result.deletedFiles.empty());
    EXPECT_TRUE(filesIn(dir.path()) == before);
    EXPECT_EQ(withoutError, 0u) << "a caller that does not ask gets the pages it can read";

    result = editor::htmlui::removeUnusedImports(target);
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.deletedFiles, std::vector<std::string>{"htmlui-imports/images/unused.png"});
}
#endif

// A page in a folder linked into the assets is a page of the project
TEST(UnreadableFiles, RemoveUnusedKeepsWhatAPageInALinkedFolderUses) {
    const TestTempDir dir("unreadable-files"), elsewhere("unreadable-files");
    std::error_code noLinks;   // (Windows makes them only for some accounts)
    fs::create_directory_symlink(elsewhere.path(), dir / "linked", noLinks);
    if (noLinks) GTEST_SKIP() << "no links here: " << noLinks.message();
    editor::htmlui::ImportTarget target;
    target.projectRoot = target.assetsDir = dir.path();
    ASSERT_TRUE(editor::htmlui::ImportManifestWriter(dir.path()).add({htmluiImport("used.png"), htmluiImport("unused.png")}));
    TestTempDir::write(dir / "htmlui-imports/images/used.png", "u");
    TestTempDir::write(dir / "htmlui-imports/images/unused.png", "n");
    TestTempDir::write(elsewhere / "page.html", "<html><body><img src=\"https://images.example.com/used.png\"></body></html>");
    fs::create_directory_symlink(dir.path(), elsewhere / "back", noLinks);   // no endless walk

    const editor::htmlui::RemoveUnusedResult result = editor::htmlui::removeUnusedImports(target);
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.deletedFiles, std::vector<std::string>{"htmlui-imports/images/unused.png"});
}

// The project's own lines below the editor's block of .gitignore are kept when the block is brought up to date
TEST(UnreadableFiles, AGitignoreThatIsNotReadWholeIsLeftAlone) {
    const TestTempDir dir("unreadable-files");
    TestTempDir::write(dir / "project.yaml", "name: ignore\nassetsDir: assets\n");
    fs::create_directories(dir / "assets");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir.path(), false));
    ASSERT_TRUE(project.writeVersionControlMetadata());
    const fs::path file = dir / ".gitignore";
    // an older block: one line of it is another
    std::string text = TestTempDir::read(file);
    const size_t line = text.find('\n', text.find('\n') + 1);
    ASSERT_NE(line, std::string::npos);
    text.insert(line + 1, "an-older-line/\n");
    text += std::string(LENGTH, '\n') + "the-projects-own/\n";
    TestTempDir::write(file, text);

    setReadFaultInjector([](const fs::path& path, uint64_t offset) { return path.filename() == ".gitignore" && offset == kFaultChunkSize; });
    EXPECT_FALSE(project.writeVersionControlMetadata());
    setReadFaultInjector(nullptr);
    EXPECT_TRUE(TestTempDir::read(file) == text);

    EXPECT_TRUE(project.writeVersionControlMetadata());
    const std::string refreshed = TestTempDir::read(file);
    EXPECT_EQ(refreshed.find("an-older-line/"), std::string::npos);
    EXPECT_NE(refreshed.find("the-projects-own/"), std::string::npos);
}

}
