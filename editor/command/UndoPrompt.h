// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The user's undo and redo (Ctrl+Z, the Undo History window, the windows' own Undo buttons). A step that
// writes a file another program changed since is not taken before the user chooses (#1640): Undo Anyway,
// Skip This Step (the file stays, and the older steps can be reached) or Cancel. A step that only wrote
// files leaves the history when skipped. One that edited the scene too is taken but for its files, as the
// steps around it were made on the scene it left. A terrain stroke or import can't be skipped.
// An agent's undo is refused instead, with the file's name (CommandHistory::undo).

#pragma once

#include "command/CommandHistory.h"

#include <cstdint>
#include <functional>
#include <string>

namespace jasperengine::editor::UndoPrompt {

    struct Question {
        std::string title;
        std::string message;            // names every file
        std::string anyway;             // the buttons' labels; the third is Cancel, the default
        std::string skip;               // "": the step can't be skipped
        std::function<void()> onAnyway;
        std::function<void()> onSkip;
    };
    // Shows it (App); unset, or for an agent's call, the step is refused with why
    extern std::function<void(Question question)> ask;

    // Runs `take`, which undoes or redoes and says why when it stopped. True when it did, or when a
    // question is open: an answer runs `take` again (after Skip This Step only with `goOn`: steps up to
    // one the user picked, not one Ctrl+Z).
    bool run(std::function<bool(std::string* why)> take, bool goOn, std::string* why = nullptr);

    // UndoTimeline's, asking
    bool undo(uint32_t sceneId, std::string* why = nullptr);
    bool redo(uint32_t sceneId, std::string* why = nullptr);
    bool jumpTo(uint32_t sceneId, uint64_t entryId, std::string* why = nullptr);

}
