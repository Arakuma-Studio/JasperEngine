// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "JasperEngineWin.h"
#include "WindowWin.h"
#include "../common/PlatformDefaults.h"
#include "player/PlayerLaunch.h"
#include "player/StartError.h"

#include <filesystem>
#include <iterator>

namespace {
    // Why the game did not start, to a player who has no console; code: the process exit code
    int endStart(int code) {
        const std::string text = jasperengine::player::StartError::message();
        if (text.empty()) return code;
        // the destroyed window left a WM_QUIT, which would close the box at once
        MSG quit{};
        while (PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
        wchar_t path[1024];
        const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
        const std::wstring name = length > 0 && length < std::size(path) ? std::filesystem::path(path).stem().wstring() : std::wstring(L"Game");
        MessageBoxW(nullptr, jasperengine::winUtf8ToWide(text).c_str(), name.c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        return code;
    }
}

int main(int argc, char* argv[]) {
    // the build's window settings, then the launch options (and a player's game.json) over them
    jasperengine::applyPlatformDefaults();
    const int launched = jasperengine::player::launch(argc, argv);
    if (launched >= 0)
        return endStart(launched);
    return endStart(JasperEngineWin::init(argc, argv));
}
