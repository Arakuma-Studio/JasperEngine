// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

namespace jasperengine::editor {

    // Set by jasperengine-editor-cmd.exe (editor/launcher/ConsoleLauncherWin.cpp) to its process id for
    // the editor it starts
    inline constexpr const wchar_t* CONSOLE_LAUNCHER_VARIABLE = L"JASPERENGINE_CONSOLE_LAUNCHER";

    // Windows, first of all in main: an editor started by jasperengine-editor-cmd.exe joins that
    // program's console, so Ctrl+C reaches it, its output shows there and the programs it starts use
    // it, and the standard handles it was given stay. Otherwise, and elsewhere, nothing.
    void joinLauncherConsole();

}
