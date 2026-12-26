// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S24 R17-R21: the one Ctrl+Z timeline over a scene's history and the project's, linked steps
// and the undo routing.

#include "UndoFakeCommand.h"

#include "command/type/WriteFilesCmd.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace UndoTimelineTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::test;

namespace {

    constexpr uint32_t SCENE_A = 9101;
    constexpr uint32_t SCENE_B = 9102;

    class UndoTimelineTests : public ::testing::Test {
    protected:
        UndoStatics statics;
        FakeState state;
        CommandHistory project{0};
        CommandHistory* a = nullptr;
        CommandHistory* b = nullptr;
        uint32_t selected = SCENE_A;
        std::vector<std::string> warnings;

        void SetUp() override {
            UndoTimeline::setProjectHistory(&project);
            UndoTimeline::selectedScene = [this]() { return selected; };
            UndoTimeline::warn = [this](const std::string& message) { warnings.push_back(message); };
            UndoTimeline::historyName = [](uint32_t sceneId) -> std::string {
                if (sceneId == 0) return "Project";
                return sceneId == SCENE_A ? "Scene 'A'" : "Scene 'B'";
            };
            a = CommandHandle::get(SCENE_A);
            b = CommandHandle::get(SCENE_B);
        }
        void TearDown() override {
            CommandHandle::remove(SCENE_A);
            CommandHandle::remove(SCENE_B);
        }

        UndoFake* make(const std::string& name, int value) {
            return new UndoFake(state, name, value);
        }
        std::string undoName(uint32_t sceneId) {
            std::vector<UndoTimeline::Step> steps;
            if (!UndoTimeline::undo(sceneId, nullptr, &steps)) return "-";
            std::string names;
            for (const UndoTimeline::Step& step : steps) names += (names.empty() ? "" : "+") + step.name;
            return names;
        }
        std::string redoName(uint32_t sceneId) {
            std::vector<UndoTimeline::Step> steps;
            if (!UndoTimeline::redo(sceneId, nullptr, &steps)) return "-";
            std::string names;
            for (const UndoTimeline::Step& step : steps) names += (names.empty() ? "" : "+") + step.name;
            return names;
        }
    };

}

TEST_F(UndoTimelineTests, Interleave) {
    a->addCommand(make("A1", 1));
    project.addCommand(make("P2", 2));
    b->addCommand(make("B3", 3));

    // in B: B3, then P2, then nothing (A1 is another scene's)
    EXPECT_EQ(UndoTimeline::undoLabel(SCENE_B), "Undo B3");
    EXPECT_EQ(undoName(SCENE_B), "B3");
    EXPECT_EQ(undoName(SCENE_B), "P2");
    EXPECT_EQ(undoName(SCENE_B), "-");
    EXPECT_EQ(UndoTimeline::undoLabel(SCENE_B), "Undo");

    // in A: A1; redo gives A1 then P2
    EXPECT_EQ(undoName(SCENE_A), "A1");
    EXPECT_EQ(redoName(SCENE_A), "A1");
    EXPECT_EQ(redoName(SCENE_A), "P2");
    EXPECT_EQ(redoName(SCENE_A), "-");

    // a new step in A frees P's redo tail and leaves B's alone
    project.undo();
    ASSERT_TRUE(project.canRedo());
    ASSERT_TRUE(b->canRedo());
    a->addCommand(make("A4", 4));
    EXPECT_FALSE(project.canRedo());
    EXPECT_TRUE(b->canRedo());

    // a step of P frees the selected scene's redo tail (A), not B's
    a->undo();
    ASSERT_TRUE(a->canRedo());
    selected = SCENE_A;
    project.addCommand(make("P5", 5));
    EXPECT_FALSE(a->canRedo());
    EXPECT_TRUE(b->canRedo());
}

TEST_F(UndoTimelineTests, LinkedBatch) {
    a->addCommand(make("A batch", 1));
    project.addCommand(make("P batch", 2));
    UndoTimeline::link({a, &project});

    // one call undoes both, one redo redoes both
    EXPECT_EQ(undoName(SCENE_A), "P batch+A batch");
    EXPECT_FALSE(a->canUndo());
    EXPECT_FALSE(project.canUndo());
    EXPECT_EQ(redoName(SCENE_A), "A batch+P batch");
    EXPECT_TRUE(warnings.empty());

    // a newer asset step is undone first, then the batch as a whole
    project.addCommand(make("P newer", 3));
    EXPECT_EQ(undoName(SCENE_A), "P newer");
    EXPECT_EQ(undoName(SCENE_A), "P batch+A batch");
    EXPECT_TRUE(warnings.empty());
}

TEST_F(UndoTimelineTests, LinkedStepUnderNewerEditsStaysWithAWarning) {
    // a batch over scenes A and B, then a newer edit in B
    b->addCommand(make("B part", 1));
    a->addCommand(make("A part", 2));
    UndoTimeline::link({a, b});
    b->addCommand(make("B newer", 3));

    // undo in A takes A's part; B's part is under B's newer edit and stays applied
    std::vector<UndoTimeline::Step> steps;
    ASSERT_TRUE(UndoTimeline::undo(SCENE_A, nullptr, &steps));
    ASSERT_EQ(steps.size(), 1u);
    EXPECT_EQ(steps[0].name, "A part");
    EXPECT_TRUE(b->isApplied(b->entries()[0]->info.id));
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_EQ(warnings[0], "Batch step partly undone: Scene 'B' has newer edits");

    // B's newer edit undone, B's part is on top again: undoing it in B takes it alone (A's
    // part is undone already)
    warnings.clear();
    EXPECT_EQ(undoName(SCENE_B), "B newer");
    EXPECT_EQ(undoName(SCENE_B), "B part");
    EXPECT_TRUE(warnings.empty());

    // redo in A brings both parts back once both are next in their histories
    EXPECT_EQ(redoName(SCENE_A), "A part+B part");
}

TEST_F(UndoTimelineTests, JumpToAndLabels) {
    a->addCommand(make("A1", 1));
    project.addCommand(make("P2", 2));
    a->addCommand(make("A3", 3));
    const uint64_t first = a->entries()[0]->info.id;
    EXPECT_EQ(UndoTimeline::undoLabel(SCENE_A), "Undo A3");
    ASSERT_TRUE(UndoTimeline::jumpTo(SCENE_A, first));
    EXPECT_EQ(state.value, 1);
    EXPECT_EQ(UndoTimeline::redoLabel(SCENE_A), "Redo P2");
    ASSERT_TRUE(UndoTimeline::jumpTo(SCENE_A, a->entries()[1]->info.id));
    EXPECT_EQ(state.value, 3);
    ASSERT_TRUE(UndoTimeline::jumpTo(SCENE_A, 0));
    EXPECT_FALSE(UndoTimeline::canUndo(SCENE_A));
    std::string why;
    EXPECT_FALSE(UndoTimeline::jumpTo(SCENE_A, 999999, &why));
    EXPECT_FALSE(why.empty());

    // entries: T(A) by id, applied flags
    UndoTimeline::redo(SCENE_A);
    const std::vector<UndoTimeline::EntryView> views = UndoTimeline::entries(SCENE_A, false);
    ASSERT_EQ(views.size(), 3u);
    EXPECT_TRUE(views[0].applied);
    EXPECT_FALSE(views[1].applied);
    EXPECT_TRUE(views[1].project);
}

TEST_F(UndoTimelineTests, PlayHidesTheEditTimeAssetSteps) {
    project.addCommand(make("P before", 1));
    a->beginPlaySession();
    EXPECT_FALSE(UndoTimeline::canUndo(SCENE_A));
    a->addCommand(make("A play", 2));
    EXPECT_EQ(undoName(SCENE_A), "A play");
    EXPECT_EQ(undoName(SCENE_A), "-");
    a->endPlaySession(true);
    EXPECT_EQ(undoName(SCENE_A), "P before");
}

TEST_F(UndoTimelineTests, RoutingIgnoresWindowFocus) {
    using UndoTimeline::FocusedWindow;
    using UndoTimeline::Target;
    for (FocusedWindow window : {FocusedWindow::Resources, FocusedWindow::Scene, FocusedWindow::Hierarchy,
                                 FocusedWindow::Inspector, FocusedWindow::Console, FocusedWindow::None}) {
        EXPECT_EQ(UndoTimeline::resolveTarget(false, false, window), Target::Timeline);
    }
    EXPECT_EQ(UndoTimeline::resolveTarget(true, false, FocusedWindow::Resources), Target::TextField);
    EXPECT_EQ(UndoTimeline::resolveTarget(false, true, FocusedWindow::Scene), Target::CodeEditor);
    EXPECT_EQ(UndoTimeline::resolveTarget(false, false, FocusedWindow::Code), Target::CodeEditor);
    EXPECT_EQ(UndoTimeline::resolveTarget(true, true, FocusedWindow::Code), Target::TextField);
}

// a locked Inspector's rows push on the selected scene and record in the scene they edit; the rows of
// a material drawn inside it go to the material's own history, and the lock's holds again after them
TEST_F(UndoTimelineTests, RedirectsNest) {
    constexpr uint32_t SCENE_M = 9103;
    {
        CommandHandle::Redirect locked(SCENE_A, SCENE_B);
        EXPECT_EQ(CommandHandle::get(SCENE_A), b);
        EXPECT_EQ(CommandHandle::resolve(SCENE_A), SCENE_B);
        {
            CommandHandle::Redirect material(SCENE_A, SCENE_M);
            EXPECT_EQ(CommandHandle::resolve(SCENE_A), SCENE_M);
        }
        EXPECT_EQ(CommandHandle::get(SCENE_A), b);
        EXPECT_EQ(CommandHandle::get(SCENE_B), b);
    }
    EXPECT_EQ(CommandHandle::get(SCENE_A), a);
}

TEST_F(UndoTimelineTests, ClosingASceneUnlinksTheProjectSteps) {
    a->addCommand(make("A part", 1));
    project.addCommand(make("P part", 2));
    const uint64_t link = UndoTimeline::link({a, &project});
    ASSERT_EQ(project.top()->info.linkId, link);
    CommandHandle::remove(SCENE_A);
    a = nullptr;
    EXPECT_EQ(project.top()->info.linkId, 0u);
    CommandHandle::get(SCENE_A);
}

// #1640: the user's Ctrl+Z asks before a step writes over another program's change
class UndoPromptTests : public UndoTimelineTests {
protected:
    jasperengine::test::TestTempDir dir{"undo-prompt"};
    std::vector<UndoPrompt::Question> questions;

    void SetUp() override {
        UndoTimelineTests::SetUp();
        UndoPrompt::ask = [this](UndoPrompt::Question question) { questions.push_back(std::move(question)); };
        CommandHistory::fileName = [](const std::filesystem::path& file) { return file.filename().string(); };
    }
    std::filesystem::path file(const std::string& name) { return dir.path() / name; }
    // a step that takes the file from "before" to "after", and then another program's change
    void changedStep(CommandHistory& history, const std::string& name) {
        dir.write(file(name), "before");
        WriteFilesCmd* write = new WriteFilesCmd({{file(name), "after"}}, nullptr);
        write->setName("Write " + name);
        ASSERT_TRUE(history.addCommandNoMerge(write));
        dir.write(file(name), "theirs");
    }
};

TEST_F(UndoPromptTests, UndoAnyway) {
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "a.txt"));
    std::string why;
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A, &why)) << why;
    ASSERT_EQ(questions.size(), 1u);
    EXPECT_EQ(questions[0].title, "File Changed on Disk");
    EXPECT_NE(questions[0].message.find("\"a.txt\" changed on disk after the step \"Write a.txt\"."), std::string::npos) << questions[0].message;
    EXPECT_EQ(questions[0].anyway, "Undo Anyway");
    EXPECT_EQ(questions[0].skip, "Skip This Step");
    // Cancel is no answer: nothing happened, and the next Ctrl+Z asks again
    EXPECT_EQ(dir.read(file("a.txt")), "theirs");
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    ASSERT_EQ(questions.size(), 2u);
    questions[1].onAnyway();
    EXPECT_EQ(dir.read(file("a.txt")), "before");
    EXPECT_EQ(questions.size(), 2u);

    dir.write(file("a.txt"), "theirs");
    EXPECT_TRUE(UndoPrompt::redo(SCENE_A));
    ASSERT_EQ(questions.size(), 3u);
    EXPECT_EQ(questions[2].anyway, "Redo Anyway");
    EXPECT_EQ(dir.read(file("a.txt")), "theirs");
    questions[2].onAnyway();
    EXPECT_EQ(dir.read(file("a.txt")), "after");
}

TEST_F(UndoPromptTests, SkipThisStepReachesTheOlderOnes) {
    a->addCommand(make("A1", 1));
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "a.txt"));
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    ASSERT_EQ(questions.size(), 1u);
    questions[0].onSkip();
    EXPECT_EQ(dir.read(file("a.txt")), "theirs");
    EXPECT_TRUE(project.entries().empty()) << "the step is still there";
    EXPECT_EQ(state.value, 1) << "one Ctrl+Z took a second step";
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    EXPECT_EQ(state.value, 0);
    EXPECT_EQ(questions.size(), 1u);
}

TEST_F(UndoPromptTests, AJumpGoesOnAfterTheAnswer) {
    a->addCommand(make("A1", 1));
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "a.txt"));
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "b.txt"));
    a->addCommand(make("A4", 4));
    EXPECT_TRUE(UndoPrompt::jumpTo(SCENE_A, 0));
    ASSERT_EQ(questions.size(), 1u);
    EXPECT_NE(questions[0].message.find("b.txt"), std::string::npos) << questions[0].message;
    EXPECT_EQ(state.value, 1) << "the newer step is undone, the older ones wait";
    questions[0].onSkip();
    ASSERT_EQ(questions.size(), 2u);
    EXPECT_NE(questions[1].message.find("a.txt"), std::string::npos) << questions[1].message;
    questions[1].onAnyway();
    EXPECT_EQ(state.value, 0);
    EXPECT_FALSE(UndoTimeline::canUndo(SCENE_A));
    EXPECT_EQ(dir.read(file("a.txt")), "before");
    EXPECT_EQ(dir.read(file("b.txt")), "theirs");
}

TEST_F(UndoPromptTests, LinkedStepsAreOneQuestion) {
    ASSERT_NO_FATAL_FAILURE(changedStep(*a, "a.txt"));
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "b.txt"));
    UndoTimeline::link({a, &project});
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    ASSERT_EQ(questions.size(), 1u);
    EXPECT_EQ(questions[0].title, "Files Changed on Disk");
    EXPECT_NE(questions[0].message.find("\n- b.txt\n- a.txt\n"), std::string::npos) << questions[0].message;
    EXPECT_EQ(dir.read(file("b.txt")), "theirs") << "the first step was taken before the answer";
    questions[0].onAnyway();
    EXPECT_EQ(questions.size(), 1u);
    EXPECT_EQ(dir.read(file("a.txt")), "before");
    EXPECT_EQ(dir.read(file("b.txt")), "before");
    EXPECT_TRUE(warnings.empty());

    // both skipped at once
    dir.write(file("a.txt"), "theirs");
    EXPECT_TRUE(UndoPrompt::redo(SCENE_A));
    ASSERT_EQ(questions.size(), 2u);
    questions[1].onSkip();
    EXPECT_TRUE(a->entries().empty());
    EXPECT_TRUE(project.entries().empty());
    EXPECT_EQ(dir.read(file("b.txt")), "before");
}

// A step that only wrote files goes; the one linked to it, which edited the scene, is undone
TEST_F(UndoPromptTests, ASkippedFileLeavesItsLinkedStep) {
    a->addCommand(make("A1", 1));
    a->addCommand(make("A2", 2));
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "a.txt"));
    UndoTimeline::link({a, &project});
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    ASSERT_EQ(questions.size(), 1u);
    questions[0].onSkip();
    EXPECT_EQ(state.value, 1);
    EXPECT_EQ(dir.read(file("a.txt")), "theirs");
    EXPECT_TRUE(project.entries().empty());
    EXPECT_TRUE(UndoPrompt::redo(SCENE_A));
    EXPECT_EQ(state.value, 2);
    EXPECT_EQ(questions.size(), 1u);
}

// What the steps around it build on (a terrain stroke) is not left out of the history
TEST_F(UndoPromptTests, AnEditWithAFileOfItsOwnCantBeSkipped) {
    struct Stroke : Command {
        std::filesystem::path tile;
        int* undone;
        bool execute() override { return true; }
        void undo() override { ++*undone; }
        std::vector<StepFile> stepFiles(bool) const override {
            StepFile file;
            file.path = tile;
            file.changed = true;
            return {file};
        }
        std::string describe() const override { return "Sculpt"; }
        const char* typeName() const override { return "Stroke"; }
    };
    int undone = 0;
    dir.write(file("tile"), "theirs");
    auto* stroke = new Stroke;
    stroke->tile = file("tile");
    stroke->undone = &undone;
    ASSERT_TRUE(a->addCommandNoMerge(stroke));
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    ASSERT_EQ(questions.size(), 1u);
    EXPECT_EQ(questions[0].skip, "");
    EXPECT_NE(questions[0].message.find("can't be skipped"), std::string::npos) << questions[0].message;
    EXPECT_EQ(undone, 0);
    questions[0].onAnyway();
    EXPECT_EQ(undone, 1);
}

TEST_F(UndoPromptTests, AnAgentIsRefused) {
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "a.txt"));
    UndoOrigin agent;
    agent.kind = UndoOriginKind::Agent;
    const UndoOriginScope scope(agent);
    std::string why;
    EXPECT_FALSE(UndoPrompt::undo(SCENE_A, &why));
    EXPECT_TRUE(questions.empty());
    EXPECT_NE(why.find("\"a.txt\" changed on disk"), std::string::npos) << why;
    EXPECT_EQ(dir.read(file("a.txt")), "theirs");
    EXPECT_TRUE(project.canUndo());
}

TEST_F(UndoPromptTests, AnAnswerToAnOlderQuestionTakesNothing) {
    ASSERT_NO_FATAL_FAILURE(changedStep(project, "a.txt"));
    EXPECT_TRUE(UndoPrompt::undo(SCENE_A));
    ASSERT_EQ(questions.size(), 1u);
    project.addCommand(make("newer", 5));
    questions[0].onAnyway();
    EXPECT_EQ(state.value, 5);
    EXPECT_EQ(dir.read(file("a.txt")), "theirs");
}

}  // namespace UndoTimelineTest_cpp
