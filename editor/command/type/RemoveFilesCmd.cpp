// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "RemoveFilesCmd.h"
#include "Out.h"
#include "io/watch/SharedFileReader.h"
#include "util/FileUtils.h"

#include <cstdio>

using namespace jasperengine;

namespace fs = std::filesystem;

namespace {

// the removed file (or link) back, a file written the atomic way (S03)
bool putBack(const fs::path& path, const std::string& content, const fs::path& link) {
    std::error_code ec;
    editor::FileUtils::createDirectories(path.parent_path(), ec);
    if (!link.empty()) {
        fs::create_symlink(link, path, ec);
        return !ec;
    }
    return editor::FileUtils::writeFileReplacing(path, content);
}

}

editor::RemoveFilesCmd::RemoveFilesCmd(std::vector<fs::path> files, std::function<void(const std::vector<fs::path>&)> afterChange)
    : files(std::move(files))
    , afterChange(std::move(afterChange)) {
}

bool editor::RemoveFilesCmd::execute() {
    // read everything first: a missing or unreadable file removes nothing
    contents.clear();
    links.clear();
    for (const fs::path& file : files) {
        std::error_code ec;
        std::string& content = contents.emplace_back();
        fs::path& link = links.emplace_back();
        if (fs::is_symlink(file, ec) && fs::status(file, ec).type() == fs::file_type::not_found) {
            link = fs::read_symlink(file, ec);
            if (link.empty()) return false;
            continue;
        }
        if (!fs::is_regular_file(file, ec)) return false;
        if (!SharedFileReader::readAll(file, content)) return false;
    }
    for (size_t i = 0; i < files.size(); i++) {
        std::error_code ec;
        if (!editor::FileUtils::removePath(files[i], ec) || ec) {
            // all or nothing: the files already removed come back
            for (size_t j = 0; j < i; j++) putBack(files[j], contents[j], links[j]);
            if (afterChange && i > 0) afterChange(files);
            return false;
        }
    }
    if (afterChange) afterChange(files);
    return true;
}

void editor::RemoveFilesCmd::undo() {
    bool failed = false;
    for (size_t i = 0; i < files.size() && i < contents.size(); i++) {
        if (!putBack(files[i], contents[i], links[i])) {
            failed = true;
            undoProblem += (undoProblem.empty() ? "" : "; ") + std::string("could not put back ") + editor::FileUtils::pathToGenericUtf8(files[i]);
        }
    }
    if (failed) {
        // Command::undo cannot fail; the history step stays (a redo removes what came back)
        Out::error("Restoring a removed file failed (permissions or a full disk)");
    }
    if (afterChange) afterChange(files);
}

std::vector<editor::Command::Touched> editor::RemoveFilesCmd::touchedPaths(bool undo) const {
    std::vector<Touched> out;
    // an undo writes them back, a redo removes the entries
    for (const fs::path& file : files) out.push_back({file, !undo});
    return out;
}

std::vector<editor::StepFile> editor::RemoveFilesCmd::stepFiles(bool undo) const {
    // (a redo reads each file again before it removes it, so its undo gives that version back)
    std::vector<StepFile> out;
    for (size_t i = 0; undo && i < files.size() && i < contents.size(); i++) out.push_back({files[i], std::nullopt, stepText(contents[i], links[i].empty())});
    return out;
}
