// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// jasperengine-editor-cmd.exe: the editor for a command line. A shell waits for a console program and
// gives it its console, and jasperengine-editor.exe is a GUI one; so this small console program starts
// the jasperengine-editor.exe beside it with the same arguments, folder, environment and standard
// handles, waits, and returns its exit code. The editor joins this console first of all
// (editor/util/ConsoleLauncher.h): from there on it is what a console build of it would be.
// It links nothing of the engine.

#include "util/ConsoleLauncher.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace {

    HANDLE editorProcess = nullptr;
    DWORD editorId = 0;

    int fail(const char* what, const std::wstring& path) {
        const DWORD error = GetLastError();
        std::string text(path.size() * 3 + 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, text.data(), static_cast<int>(text.size()), nullptr, nullptr);
        std::fprintf(stderr, "jasperengine-editor-cmd: %s %s (error %lu)\n", what, text.c_str(), error);
        return 1;
    }

    std::wstring editorPath() {
        std::vector<wchar_t> buffer(MAX_PATH);
        for (;;) {
            const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (length < buffer.size()) {
                const std::wstring own(buffer.data(), length);
                return own.substr(0, own.find_last_of(L"\\/") + 1) + L"jasperengine-editor.exe";
            }
            buffer.resize(buffer.size() * 2);
        }
    }

    bool editorIsOnThisConsole() {
        std::vector<DWORD> ids(64);
        DWORD count = GetConsoleProcessList(ids.data(), static_cast<DWORD>(ids.size()));
        if (count > ids.size()) {
            ids.resize(count);
            count = GetConsoleProcessList(ids.data(), static_cast<DWORD>(ids.size()));
        }
        for (DWORD i = 0; i < count && i < ids.size(); i++) {
            if (ids[i] == editorId) return true;
        }
        return false;
    }

    // Ctrl+C, Ctrl+Break and closing the console reach the editor too, which decides what they do: this
    // program only has to outlive it, for its exit code
    BOOL WINAPI onConsoleControl(DWORD type) {
        // not on the console yet: nothing told it
        if (!editorIsOnThisConsole()) TerminateProcess(editorProcess, static_cast<UINT>(STATUS_CONTROL_C_EXIT));
        // Windows ends this program as soon as this returns for these, and the editor with it
        if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) WaitForSingleObject(editorProcess, INFINITE);
        return TRUE;
    }

    // The editor ends when this program does, however that happens. What the editor starts itself (a
    // game, a browser, a compiler server) is not tied to either, as before.
    HANDLE jobThatEndsWithThisProgram() {
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        if (!job) return nullptr;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return job;
        CloseHandle(job);
        return nullptr;
    }

    // In the job from its first instruction on: no moment in which this program can end without it
    bool start(const std::wstring& editor, STARTUPINFOW& startup, HANDLE& job, PROCESS_INFORMATION& created) {
        std::wstring commandLine = GetCommandLineW();
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<char> storage(size);
        const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (job && InitializeProcThreadAttributeList(attributes, 1, 0, &size)) {
            STARTUPINFOEXW extended{};
            extended.StartupInfo = startup;
            extended.StartupInfo.cb = sizeof(extended);
            extended.lpAttributeList = attributes;
            const bool started = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr) &&
                CreateProcessW(editor.c_str(), commandLine.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                               &extended.StartupInfo, &created);
            DeleteProcThreadAttributeList(attributes);
            if (started) return true;
        }
        // a job this program itself runs in may refuse another
        if (job) CloseHandle(job);
        job = nullptr;
        commandLine = GetCommandLineW();
        return CreateProcessW(editor.c_str(), commandLine.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &created) != FALSE;
    }

}

int main() {
    const std::wstring editor = editorPath();
    wchar_t id[16];
    swprintf(id, std::size(id), L"%lu", GetCurrentProcessId());
    SetEnvironmentVariableW(jasperengine::editor::CONSOLE_LAUNCHER_VARIABLE, id);

    // everything this program was started with, the standard handles named even when they are the console's:
    // Windows gives a GUI program none otherwise
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    GetStartupInfoW(&startup);
    startup.dwFlags |= STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);

    HANDLE job = jobThatEndsWithThisProgram();
    PROCESS_INFORMATION created{};
    if (!start(editor, startup, job, created)) return fail("can't start", editor);
    CloseHandle(created.hThread);
    editorId = created.dwProcessId;
    editorProcess = created.hProcess;
    // the editor's window comes to the front as this program's own would
    AllowSetForegroundWindow(editorId);
    // until here Ctrl+C ended this program, and the editor with it
    SetConsoleCtrlHandler(onConsoleControl, TRUE);
    // a client that closes its end, or waits for the other one to close, must meet the editor's handles only
    for (const DWORD which : {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        const HANDLE handle = GetStdHandle(which);
        DWORD mode = 0;
        if (handle && handle != INVALID_HANDLE_VALUE && !GetConsoleMode(handle, &mode)) CloseHandle(handle);
    }

    WaitForSingleObject(created.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(created.hProcess, &code);
    if (job) CloseHandle(job);
    ExitProcess(code);
}
