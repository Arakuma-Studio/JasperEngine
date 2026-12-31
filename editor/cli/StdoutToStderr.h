// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdio>
#include <iostream>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace jasperengine::editor {

    // While a build runs, the engine's and exporter's log lines go to stderr: stdout carries only
    // the result (`key: value` lines or --json)
    class StdoutToStderr {
    public:
        StdoutToStderr() {
            std::cout.flush();
            std::fflush(stdout);
#if defined(_WIN32)
            saved = _dup(1);
            const int target = _dup(2);
            if (target >= 0) {
                _dup2(target, 1);
                _close(target);
            }
#else
            saved = dup(1);
            const int target = dup(2);
            if (target >= 0) {
                dup2(target, 1);
                close(target);
            }
#endif
        }
        ~StdoutToStderr() { restore(); }
        void restore() {
            std::cout.flush();
            std::fflush(stdout);
            if (saved < 0) return;
#if defined(_WIN32)
            _dup2(saved, 1);
            _close(saved);
#else
            dup2(saved, 1);
            close(saved);
#endif
            saved = -1;
        }
        StdoutToStderr(const StdoutToStderr&) = delete;
        StdoutToStderr& operator=(const StdoutToStderr&) = delete;

    private:
        int saved = -1;
    };

}
