// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <filesystem>

namespace jasperengine::editor::assetio {

    // What a file was when it was read (taken before reading it)
    struct ReadStamp {
        bool exists = false;
        std::uintmax_t size = 0;
        std::filesystem::file_time_type modified{};
        bool operator==(const ReadStamp&) const = default;
    };

}
