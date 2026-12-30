// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ConsoleLauncher.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>

#include <cstdio>
#include <cwchar>
#include <iterator>

namespace jasperengine::editor {

    void joinLauncherConsole() {
        wchar_t text[16];
        const DWORD length = GetEnvironmentVariableW(CONSOLE_LAUNCHER_VARIABLE, text, static_cast<DWORD>(std::size(text)));
        if (length == 0) return;
        // not for the programs this editor starts
        SetEnvironmentVariableW(CONSOLE_LAUNCHER_VARIABLE, nullptr);
        if (length >= std::size(text)) return;
        struct Stream {
            DWORD name;
            FILE* file;
            const char* console;
            const char* mode;
            HANDLE given = nullptr;
            bool redirected = false;
        };
        Stream streams[] = {{STD_INPUT_HANDLE, stdin, "CONIN$", "r"},
                            {STD_OUTPUT_HANDLE, stdout, "CONOUT$", "w"},
                            {STD_ERROR_HANDLE, stderr, "CONOUT$", "w"}};
        for (Stream& stream : streams) {
            stream.given = GetStdHandle(stream.name);
            // a pipe, a file or NUL: a console's handle is of no use to a program not on that console
            DWORD mode = 0;
            const DWORD type = stream.given && stream.given != INVALID_HANDLE_VALUE ? GetFileType(stream.given) : FILE_TYPE_UNKNOWN;
            stream.redirected = type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK || (type == FILE_TYPE_CHAR && !GetConsoleMode(stream.given, &mode));
        }
        // fails for a launcher without a console (started by a program with none): the streams it was given do
        if (!AttachConsole(static_cast<DWORD>(std::wcstoul(text, nullptr, 10)))) return;
        for (Stream& stream : streams) {
            DWORD mode = 0;
            if (stream.redirected && !GetConsoleMode(stream.given, &mode)) {
                SetStdHandle(stream.name, stream.given);
            } else {
                // the C runtime opened its streams before there was a console
                FILE* reopened = nullptr;
                if (freopen_s(&reopened, stream.console, stream.mode, stream.file) == 0) {
                    SetStdHandle(stream.name, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream.file))));
                }
            }
        }
    }

}

#else

void jasperengine::editor::joinLauncherConsole() {}

#endif
