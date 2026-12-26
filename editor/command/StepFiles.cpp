// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "command/StepFiles.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    std::string foldedStepPath(const fs::path& path) {
        std::string text = path.lexically_normal().generic_string();
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // (a rename that only changes the letter case is one file on some filesystems)
    bool sameStepFile(const fs::path& a, const fs::path& b) {
        if (a.lexically_normal() == b.lexically_normal()) return true;
        std::error_code ec;
        return foldedStepPath(a) == foldedStepPath(b) && fs::equivalent(a, b, ec);
    }

    bool holdsStepText(const std::string& bytes, const std::optional<std::string_view>& text) {
        return text && *text == bytes;
    }

}

std::vector<fs::path> editor::changedStepFiles(const std::vector<StepFile>& files) {
    std::vector<fs::path> changed;
    for (size_t i = 0; i < files.size(); i++) {
        const StepFile& file = files[i];
        const auto isThis = [&file](const StepFile& other) { return sameStepFile(other.path, file.path); };
        if (std::any_of(files.begin(), files.begin() + static_cast<std::ptrdiff_t>(i), isThis)) continue;
        std::error_code ec;
        if (!fs::is_regular_file(file.path, ec)) continue;
        bool another = file.changed;
        if (!another) {
            std::ifstream in(file.path, std::ios::binary);
            // (one that can't be read can't be compared: the write says what is wrong with it)
            if (!in) continue;
            const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            another = !holdsStepText(bytes, file.left) && std::none_of(files.begin() + static_cast<std::ptrdiff_t>(i), files.end(), [&](const StepFile& other) {
                return holdsStepText(bytes, other.next) && isThis(other);
            });
        }
        if (another) changed.push_back(file.path);
    }
    return changed;
}
