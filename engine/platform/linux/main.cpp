// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "JasperEngineLinux.h"
#include "../common/PlatformDefaults.h"
#include "player/PlayerLaunch.h"
#include "player/StartError.h"

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <string>

extern char** environ;

namespace {
    // Why the game did not start, to a player who has no terminal; code: the process exit code. X11
    // has no message box: the desktop's own (GNOME's zenity, KDE's kdialog), where one is installed
    int endStart(int code, const char* program) {
        std::string text = jasperengine::player::StartError::message();
        if (text.empty() || isatty(STDERR_FILENO)) return code;
        std::string title = std::filesystem::path(program ? program : "Game").filename().string();
        std::string zenity[] = {"zenity", "--error", "--no-markup", "--title=" + title, "--text=" + text};
        std::string kdialog[] = {"kdialog", "--title", title, "--error", text};
        for (std::string* command : {zenity, kdialog}) {
            char* args[] = {command[0].data(), command[1].data(), command[2].data(), command[3].data(), command[4].data(), nullptr};
            pid_t child = 0;
            int status = 0;
            if (posix_spawnp(&child, args[0], nullptr, nullptr, args, environ) != 0) continue;
            // 127: a C library whose posix_spawnp only finds out in the child that there is none
            if (waitpid(child, &status, 0) == child && !(WIFEXITED(status) && WEXITSTATUS(status) == 127)) break;
        }
        return code;
    }
}

int main(int argc, char* argv[]) {
    // The log goes to stdout: line by line even into a pipe (a launcher reading it, a
    // player killed before exit), instead of in 4 KB blocks lost at a crash
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    // the build's window settings, then the launch options (and a player's game.json) over them
    jasperengine::applyPlatformDefaults();
    const int launched = jasperengine::player::launch(argc, argv);
    if (launched >= 0)
        return endStart(launched, argv[0]);
    return endStart(JasperEngineLinux::init(argc, argv), argv[0]);
}
