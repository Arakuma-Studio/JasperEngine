// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace jasperengine::editor {

    // Test hook (JASPER_TEST_JOB_HOLD=<project-relative file>): a VAT bake, a texture synthesis or a
    // sprite atlas build does not finish while that file exists in its project, so a test cancels it
    // while it runs, or sees it still running past a timeout, however fast the machine. Unset: never.
    inline bool testJobHeld(const std::filesystem::path& projectRoot) {
        static const char* const file = std::getenv("JASPER_TEST_JOB_HOLD");
        if (!file || !*file || projectRoot.empty()) return false;
        std::error_code ec;
        return std::filesystem::exists(projectRoot / file, ec);
    }

}
