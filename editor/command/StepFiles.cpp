// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "command/StepFiles.h"

#include "DocumentFile.h"
#include "asset/AssetFileWrite.h"
#include "io/watch/SharedFileReader.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>
#include <unordered_map>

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

bool editor::readStepText(const fs::path& file, std::optional<std::string>& text, std::string& error) {
    text.reset();
    std::error_code ec;
    if (fs::status(file, ec).type() == fs::file_type::not_found) return true;
    std::string bytes;
    if (!SharedFileReader::readAll(file, bytes)) {
        error = FileUtils::pathToGenericUtf8(file) + " cannot be read whole, so it is left as it is";
        return false;
    }
    text = std::move(bytes);
    return true;
}

std::vector<fs::path> editor::changedStepFiles(const std::vector<StepFile>& files) {
    std::vector<fs::path> changed;
    // the entries of each file, in the steps' order (a copied folder can list thousands)
    std::unordered_map<std::string, std::vector<const StepFile*>> entries;
    for (size_t i = 0; i < files.size(); i++) {
        const StepFile& file = files[i];
        std::vector<const StepFile*>& same = entries[foldedStepPath(file.path) + '\n' + file.part];
        const auto isThis = [&file](const StepFile* other) { return sameStepFile(other->path, file.path); };
        const bool first = std::none_of(same.begin(), same.end(), isThis);
        same.push_back(&file);
        if (!first) continue;
        std::error_code ec;
        if (file.changed == false) continue;
        // (a link to nothing or to a folder is no file to compare, but one a command calls changed would be lost)
        if (!fs::is_regular_file(file.path, ec) && !(file.changed && fs::is_symlink(file.path, ec))) continue;
        bool another = file.changed.has_value();
        if (!another) {
            std::ifstream in(file.path, std::ios::binary);
            // (one that can't be read can't be compared: the write says what is wrong with it)
            if (!in) continue;
            const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            const auto isAnyText = [&](const auto& is) {
                return is(file.left) || std::any_of(files.begin() + static_cast<std::ptrdiff_t>(i), files.end(), [&](const StepFile& other) {
                    return is(other.next) && isThis(&other);
                });
            };
            another = !isAnyText([&bytes](const auto& text) { return holdsStepText(bytes, text); });
            if (another) {
                const std::string now = DocumentFiles::sha1(bytes);
                another = !isAnyText([&now](const auto& text) {
                    return assetio::madeByOwnWrites(now, text ? DocumentFiles::sha1(std::string(*text)) : std::string());
                });
            }
        }
        if (another && std::find(changed.begin(), changed.end(), file.path) == changed.end()) changed.push_back(file.path);
    }
    return changed;
}
