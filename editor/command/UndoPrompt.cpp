// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "command/UndoPrompt.h"

#include "Out.h"
#include "command/UndoTimeline.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <utility>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;

std::function<void(UndoPrompt::Question)> editor::UndoPrompt::ask = nullptr;

namespace {

    // a dialog holds these; the Console names the others
    constexpr size_t QUESTION_FILES = 12;

    CommandHistory* historyOfStep(uint64_t id) {
        for (CommandHistory* history : CommandHistory::all()) {
            if (history->find(id)) return history;
        }
        return nullptr;
    }

    // The steps are still the ones their histories take next: an agent may have edited meanwhile
    bool stillNext(const CommandHistory::ChangedFiles& changed) {
        CommandHistory* history = historyOfStep(changed.steps.front());
        const UndoEntry* next = !history ? nullptr : changed.undoing ? history->top() : history->nextRedo();
        return next && next->info.id == changed.steps.front();
    }

    void dropAskedSteps(const std::vector<uint64_t>& steps) {
        for (const uint64_t id : steps) {
            CommandHistory* history = historyOfStep(id);
            if (!history) continue;
            const Command* step = history->find(id)->cmd.get();
            history->dropSteps([step](Command& command) { return &command == step; });
        }
    }

    UndoPrompt::Question questionFor(const CommandHistory::ChangedFiles& changed) {
        const bool one = changed.files.size() == 1;
        std::vector<std::string> names;
        for (const std::filesystem::path& file : changed.files) {
            names.push_back(CommandHistory::fileName ? CommandHistory::fileName(file) : FileUtils::pathToGenericUtf8(file));
        }
        UndoPrompt::Question question;
        question.title = one ? "File Changed on Disk" : "Files Changed on Disk";
        if (one) {
            question.message = "\"" + names.front() + "\" changed on disk after the step \"" + changed.name + "\".";
        } else {
            question.message = std::to_string(names.size()) + " files changed on disk after the step \"" + changed.name + "\":";
            const size_t shown = names.size() > QUESTION_FILES ? QUESTION_FILES - 1 : names.size();
            for (size_t i = 0; i < shown; i++) question.message += "\n- " + names[i];
            if (shown < names.size()) {
                question.message += "\n- and " + std::to_string(names.size() - shown) + " more, listed in the Console";
                std::string all;
                for (const std::string& name : names) all += "\n- " + name;
                Out::warning("Files changed on disk after the step \"%s\":%s", changed.name.c_str(), all.c_str());
            }
        }
        const std::string what = one ? "the file as it was " : "the files as they were ";
        question.message += "\n\n" + (changed.undoing ? "Undoing it puts " + what + "before the step" : "Redoing it puts " + what + "after the step") +
                            " and loses " + (one ? "that change." : "those changes.") + " Skipping it takes the step out of the undo history and leaves the file" +
                            (one ? "" : "s") + ".";
        question.anyway = changed.undoing ? "Undo Anyway" : "Redo Anyway";
        question.skip = "Skip This Step";
        return question;
    }

    // An answer's run: what stops it has no window left to say it in
    void goOnAfter(const std::function<bool(std::string*)>& take, bool goOn) {
        std::string why;
        if (!UndoPrompt::run(take, goOn, &why) && !why.empty()) Out::warning(why);
    }

}

bool editor::UndoPrompt::run(std::function<bool(std::string* why)> take, bool goOn, std::string* why) {
    std::string stopped;
    bool taken = false;
    {
        const CommandHistory::QuietChangedFiles quiet;
        taken = take(&stopped);
    }
    if (taken) return true;
    const CommandHistory::ChangedFiles changed = CommandHistory::lastChangedFiles();
    if (!changed || !ask || UndoOriginScope::current().kind == UndoOriginKind::Agent) {
        if (why) *why = std::move(stopped);
        return false;
    }
    Question question = questionFor(changed);
    question.onAnyway = [take, goOn, changed]() {
        if (!stillNext(changed)) {
            Out::warning("The undo history changed while the question was open: nothing was undone or redone.");
            return;
        }
        const CommandHistory::OverwriteScope overwrite(changed.steps);
        goOnAfter(take, goOn);
    };
    question.onSkip = [take, goOn, changed]() {
        dropAskedSteps(changed.steps);
        if (goOn) goOnAfter(take, goOn);
    };
    ask(std::move(question));
    return true;
}

bool editor::UndoPrompt::undo(uint32_t sceneId, std::string* why) {
    return run([sceneId](std::string* stopped) { return UndoTimeline::undo(sceneId, stopped); }, false, why);
}

bool editor::UndoPrompt::redo(uint32_t sceneId, std::string* why) {
    return run([sceneId](std::string* stopped) { return UndoTimeline::redo(sceneId, stopped); }, false, why);
}

bool editor::UndoPrompt::jumpTo(uint32_t sceneId, uint64_t entryId, std::string* why) {
    // (a step the user picked and then skipped is gone: the jump is over)
    const bool there = entryId != 0 && UndoTimeline::find(sceneId, entryId);
    return run([sceneId, entryId, there](std::string* stopped) {
        if (there && !UndoTimeline::find(sceneId, entryId)) return true;
        return UndoTimeline::jumpTo(sceneId, entryId, stopped);
    }, true, why);
}
