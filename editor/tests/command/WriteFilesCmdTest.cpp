// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The editor's project-history file write (editor/command/type/WriteFilesCmd), which the pose
// animation document commits through: undo/redo, merge keys (drags) and all-or-nothing writes.
// Compiled into this executable with CommandHistory (the editor has no googletest target).

#include "command/CommandHistory.h"
#include "command/CommandGroup.h"
#include "command/type/EditBuildProfileCmd.h"
#include "command/type/EditBundleCmd.h"
#include "command/type/GraphEditCmd.h"
#include "command/type/InputActionsEditCmd.h"
#include "command/type/RemoveFilesCmd.h"
#include "command/type/WriteFilesCmd.h"
#include "localization/StringTableEditCmd.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace WriteFilesCmdTest_cpp {

using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    struct TempDir {
        fs::path path;
        TempDir(){
            static std::atomic<int> counter{0};
            path = fs::temp_directory_path() / ("jasper-writefiles-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(counter++));
            fs::create_directories(path);
        }
        ~TempDir(){
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    };

    std::string writeFilesCmdRead(const fs::path& path){
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    void writeFilesCmdWrite(const fs::path& path, const std::string& text){
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    }

    WriteFilesCmd* command(std::vector<WriteFilesCmd::Item> items, const std::string& key, int* notified = nullptr){
        auto* cmd = new WriteFilesCmd(std::move(items), [notified](const std::vector<fs::path>&){
            if (notified) (*notified)++;
        });
        if (key.empty()) cmd->setNoMerge();
        else cmd->setMergeKey(key);
        return cmd;
    }

}

TEST(WriteFilesCmd, UndoRedoCreatesAndRemovesFilesAndDirectories){
    TempDir dir;
    CommandHistory history;
    const fs::path a = dir.path / "anim" / "deep" / "walk.poseanim";
    const fs::path b = dir.path / "existing.humanoid";
    writeFilesCmdWrite(b, "old");
    int notified = 0;
    ASSERT_TRUE(history.addCommand(command({{a, "A"}, {b, "B"}}, "", &notified)));
    EXPECT_EQ(writeFilesCmdRead(a), "A");
    EXPECT_EQ(writeFilesCmdRead(b), "B");
    EXPECT_EQ(notified, 1);
    history.undo();
    EXPECT_FALSE(fs::exists(a));
    EXPECT_FALSE(fs::exists(dir.path / "anim"));   // the directories it created go too
    EXPECT_EQ(writeFilesCmdRead(b), "old");
    EXPECT_EQ(notified, 2);
    history.redo();
    EXPECT_EQ(writeFilesCmdRead(a), "A");
    EXPECT_EQ(writeFilesCmdRead(b), "B");
    EXPECT_EQ(notified, 3);
}

TEST(WriteFilesCmd, ABlockedMetaOnRedoLeavesTheOtherFilesAlone){
    TempDir dir;
    CommandHistory history;
    const fs::path file = dir.path / "walk.poseanim";
    const fs::path meta = dir.path / "walk.poseanim.meta";
    const fs::path first = dir.path / "run.poseanim";
    const fs::path firstMeta = dir.path / "run.poseanim.meta";
    const fs::path other = dir.path / "existing.humanoid";
    writeFilesCmdWrite(other, "old");
    auto* write = command({{other, "new"}, {first, "run"}, {file, "walk"}}, "");
    ASSERT_TRUE(history.addCommand(write));
    writeFilesCmdWrite(firstMeta, "run identity");
    writeFilesCmdWrite(meta, "original identity");
    ASSERT_TRUE(history.undo());
    ASSERT_FALSE(fs::exists(meta));
    writeFilesCmdWrite(other, "external edit");
    writeFilesCmdWrite(meta, "someone else's file");
    EXPECT_FALSE(history.redo());
    EXPECT_FALSE(fs::exists(file));
    EXPECT_FALSE(fs::exists(first));
    EXPECT_FALSE(fs::exists(firstMeta));
    EXPECT_EQ(writeFilesCmdRead(other), "external edit");
    EXPECT_EQ(writeFilesCmdRead(meta), "someone else's file");

    writeFilesCmdWrite(file, "replacement");
    EXPECT_FALSE(history.redo());
    EXPECT_EQ(writeFilesCmdRead(file), "replacement");
    EXPECT_EQ(writeFilesCmdRead(meta), "someone else's file");
    EXPECT_EQ(writeFilesCmdRead(other), "external edit");

    // A replacement may not have its own meta yet. Direct execution must refuse it too.
    ASSERT_TRUE(fs::remove(meta));
    writeFilesCmdWrite(file, "replacement without a meta");
    EXPECT_FALSE(write->execute());
    EXPECT_EQ(writeFilesCmdRead(file), "replacement without a meta");
    EXPECT_FALSE(fs::exists(meta));
    EXPECT_EQ(writeFilesCmdRead(other), "external edit");
    EXPECT_FALSE(fs::exists(first));
    EXPECT_FALSE(fs::exists(firstMeta));

    // (and the redo writes over nobody's edit, #1640)
    ASSERT_TRUE(fs::remove(file));
    EXPECT_FALSE(history.redo());
    EXPECT_EQ(writeFilesCmdRead(other), "external edit");
    writeFilesCmdWrite(other, "old");
    ASSERT_TRUE(history.redo());
    EXPECT_EQ(writeFilesCmdRead(firstMeta), "run identity");
    EXPECT_EQ(writeFilesCmdRead(meta), "original identity");
}

TEST(WriteFilesCmd, SameMergeKeyIsOneUndoStep){
    TempDir dir;
    CommandHistory history;
    const fs::path file = dir.path / "drag.poseanim";
    writeFilesCmdWrite(file, "start");
    ASSERT_TRUE(history.addCommand(command({{file, "1"}}, "drag pose 0")));
    ASSERT_TRUE(history.addCommand(command({{file, "2"}}, "drag pose 0")));
    ASSERT_TRUE(history.addCommand(command({{file, "3"}}, "drag pose 0")));
    EXPECT_EQ(writeFilesCmdRead(file), "3");
    EXPECT_EQ(history.position(), 1u);
    history.undo();
    EXPECT_EQ(writeFilesCmdRead(file), "start");     // back to before the first edit of the run
    EXPECT_FALSE(history.canUndo());
    history.redo();
    EXPECT_EQ(writeFilesCmdRead(file), "3");
}

TEST(WriteFilesCmd, OtherKeysOrNoKeyAreSeparateSteps){
    TempDir dir;
    CommandHistory history;
    const fs::path file = dir.path / "a.poseanim";
    writeFilesCmdWrite(file, "0");
    ASSERT_TRUE(history.addCommand(command({{file, "1"}}, "drag pose 0")));
    ASSERT_TRUE(history.addCommand(command({{file, "2"}}, "drag pose 1")));
    ASSERT_TRUE(history.addCommand(command({{file, "3"}}, "")));
    ASSERT_TRUE(history.addCommand(command({{file, "4"}}, "")));
    EXPECT_EQ(history.position(), 4u);
    history.undo();
    EXPECT_EQ(writeFilesCmdRead(file), "3");
    history.undo();
    EXPECT_EQ(writeFilesCmdRead(file), "2");
    history.undo();
    EXPECT_EQ(writeFilesCmdRead(file), "1");
    history.undo();
    EXPECT_EQ(writeFilesCmdRead(file), "0");
    // a key does not merge across other files
    const fs::path other = dir.path / "b.poseanim";
    CommandHistory second;
    ASSERT_TRUE(second.addCommand(command({{file, "x"}}, "k")));
    ASSERT_TRUE(second.addCommand(command({{other, "y"}}, "k")));
    EXPECT_EQ(second.position(), 2u);
}

TEST(WriteFilesCmd, AFailedWriteRestoresWhatTheCommandWrote){
    TempDir dir;
    CommandHistory history;
    const fs::path first = dir.path / "walk.poseanim";
    const fs::path created = dir.path / "new.poseanim";
    writeFilesCmdWrite(first, "before");
    const fs::path blocker = dir.path / "blocker";
    writeFilesCmdWrite(blocker, "a file, not a directory");
    int notified = 0;
    // the third file's parent is a regular file: the write fails
    EXPECT_FALSE(history.addCommand(command({{first, "after"}, {created, "new"}, {blocker / "x.humanoid", "z"}}, "", &notified)));
    EXPECT_EQ(writeFilesCmdRead(first), "before");
    EXPECT_FALSE(fs::exists(created));
    EXPECT_EQ(notified, 0);
    EXPECT_FALSE(history.canUndo());
}

// The import after a step gives a clip with no GUID one, in the file: not another program's change
TEST(WriteFilesCmd, WhatItsOwnImportWroteIsNoChange){
    TempDir dir;
    CommandHistory history;
    const fs::path file = dir.path / "walk.anim";
    writeFilesCmdWrite(file, "before");
    const auto import = [](const std::vector<fs::path>& changed){
        const std::string text = writeFilesCmdRead(changed.front());
        if (text.find("guid") == std::string::npos) writeFilesCmdWrite(changed.front(), text + " guid");
    };
    ASSERT_TRUE(history.addCommandNoMerge(new WriteFilesCmd({{file, "after"}}, import)));
    ASSERT_EQ(writeFilesCmdRead(file), "after guid");
    for (int round = 0; round < 2; round++){
        ASSERT_TRUE(history.undo()) << history.lastRefusal();
        EXPECT_EQ(writeFilesCmdRead(file), "before guid");
        ASSERT_TRUE(history.redo()) << history.lastRefusal();
        EXPECT_EQ(writeFilesCmdRead(file), "after guid");
    }
    writeFilesCmdWrite(file, "theirs");
    EXPECT_FALSE(history.undo());
    EXPECT_EQ(writeFilesCmdRead(file), "theirs");
}

// #1640: a step holds whole files, and undoing or redoing it would put them over what another program
// wrote there since
TEST(WriteFilesCmd, AStepLeavesAnotherProgramsChange){
    struct Row {
        const char* name;
        Command* (*make)(const fs::path& file);     // "before" becomes "after"
    };
    const Row rows[] = {
        {"WriteFilesCmd", [](const fs::path& file) -> Command* { return command({{file, "after"}}, ""); }},
        {"GraphEditCmd", [](const fs::path& file) -> Command* { return new GraphEditCmd(file, "before", "after", "Edit"); }},
        {"InputActionsEditCmd", [](const fs::path& file) -> Command* { return new InputActionsEditCmd(file, "before", "after", "Edit"); }},
        {"EditBundleCmd", [](const fs::path& file) -> Command* { return new EditBundleCmd("Edit", {{file, "before", "after"}}); }},
        {"EditBuildProfileCmd", [](const fs::path& file) -> Command* { return new EditBuildProfileCmd("Edit", {{file, "before", "after"}}); }},
        {"StringTableEditCmd", [](const fs::path& file) -> Command* { return new StringTableEditCmd({{file, "before", "after"}}, "Edit"); }},
    };
    for (const Row& row : rows){
        SCOPED_TRACE(row.name);
        TempDir dir;
        CommandHistory history;
        const fs::path file = dir.path / "document.txt";
        writeFilesCmdWrite(file, "before");
        ASSERT_TRUE(history.addCommandNoMerge(row.make(file)));
        ASSERT_EQ(writeFilesCmdRead(file), "after");
        const uint64_t step = history.top()->info.id;

        writeFilesCmdWrite(file, "theirs");
        EXPECT_FALSE(history.undo());
        EXPECT_EQ(writeFilesCmdRead(file), "theirs");
        EXPECT_NE(history.lastRefusal().find("document.txt"), std::string::npos) << history.lastRefusal();
        EXPECT_EQ(CommandHistory::lastChangedFiles().steps, std::vector<uint64_t>{step});
        EXPECT_EQ(CommandHistory::lastChangedFiles().files, std::vector<fs::path>{file});
        ASSERT_TRUE(history.canUndo()) << "the step stays";
        {
            const CommandHistory::AnsweredScope overwrite({{step}, false});
            EXPECT_TRUE(history.undo());
        }
        EXPECT_EQ(writeFilesCmdRead(file), "before");
        EXPECT_FALSE(CommandHistory::lastChangedFiles());

        writeFilesCmdWrite(file, "theirs");
        EXPECT_FALSE(history.redo());
        EXPECT_EQ(writeFilesCmdRead(file), "theirs");
        EXPECT_NE(history.lastRefusal().find("document.txt"), std::string::npos) << history.lastRefusal();

        // what the step is about to write, or no file: nothing is lost
        writeFilesCmdWrite(file, "after");
        EXPECT_TRUE(history.redo());
        ASSERT_TRUE(fs::remove(file));
        EXPECT_TRUE(history.undo());
        EXPECT_EQ(writeFilesCmdRead(file), "before");
    }
}

TEST(WriteFilesCmd, AFileMadeAgainStaysWhenItsRemovalIsUndone){
    TempDir dir;
    CommandHistory history;
    const fs::path file = dir.path / "document.txt";
    writeFilesCmdWrite(file, "before");
    ASSERT_TRUE(history.addCommand(new RemoveFilesCmd({file}, nullptr)));
    writeFilesCmdWrite(file, "theirs");
    EXPECT_FALSE(history.undo());
    EXPECT_EQ(writeFilesCmdRead(file), "theirs");
    ASSERT_TRUE(fs::remove(file));
    EXPECT_TRUE(history.undo());
    EXPECT_EQ(writeFilesCmdRead(file), "before");
    // a redo reads the file again, so its undo gives this version back
    writeFilesCmdWrite(file, "theirs");
    EXPECT_TRUE(history.redo());
    EXPECT_TRUE(history.undo());
    EXPECT_EQ(writeFilesCmdRead(file), "theirs");
}

TEST(WriteFilesCmd, AGroupThatWritesAFileTwiceIsNotAnotherPrograms){
    TempDir dir;
    CommandHistory history;
    const fs::path twice = dir.path / "twice.txt";
    const fs::path once = dir.path / "once.txt";
    writeFilesCmdWrite(twice, "0");
    std::vector<std::unique_ptr<Command>> steps;
    steps.emplace_back(command({{twice, "1"}}, ""));
    steps.emplace_back(command({{twice, "2"}, {once, "made"}}, ""));
    ASSERT_TRUE(history.addCommandNoMerge(new CommandGroup(std::move(steps), "Both", false)));
    ASSERT_TRUE(history.undo());
    EXPECT_EQ(writeFilesCmdRead(twice), "0");
    EXPECT_FALSE(fs::exists(once));
    ASSERT_TRUE(history.redo());
    EXPECT_EQ(writeFilesCmdRead(twice), "2");

    writeFilesCmdWrite(twice, "theirs");
    writeFilesCmdWrite(once, "theirs");
    EXPECT_FALSE(history.undo());
    EXPECT_EQ(CommandHistory::lastChangedFiles().files.size(), 2u) << "each file once";
    EXPECT_EQ(writeFilesCmdRead(twice), "theirs");
    EXPECT_EQ(writeFilesCmdRead(once), "theirs");
}

}  // namespace WriteFilesCmdTest_cpp
