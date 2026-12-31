// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <thread>
#include <utility>

namespace jaspertest {

    // Runs body on a thread of its own and waits for it: vcs::runProcess refuses the main thread
    template <typename F> void offMain(F&& body) {
        std::thread(std::forward<F>(body)).join();
    }

}
