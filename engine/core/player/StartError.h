// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Why a game could not start, for the player: a desktop game started with a double click has no
// console, so the reasons that go to stderr are shown in a system message box before it closes.
// A run nobody watches (--headless, --quit-after, a test run...) gets none.

#include "Export.h"
#include "player/LaunchOptions.h"

#include <string>

namespace jasperengine::player::StartError {

    // One reason, to stderr (logcat on Android) as it always was, and kept for the box until the
    // game runs
    JASPERENGINE_API void add(const std::string& reason);
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    JASPERENGINE_API void addf(const char* format, ...);
    // What the player can do about it, over the reasons ("Install the game again."); the first stays
    JASPERENGINE_API void setAdvice(const std::string& advice);
    // The first frame is near: what is reported from now on is no start error
    JASPERENGINE_API void started();

    // Set by launch(): a person started this run and waits for its window
    JASPERENGINE_API bool isWatched(const LaunchOptions& options);
    JASPERENGINE_API void setWatched(bool watched);

    // The box's text, "" when there is nothing to show
    JASPERENGINE_API std::string message();

    JASPERENGINE_API void reset();

}
