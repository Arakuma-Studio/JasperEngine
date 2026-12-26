// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "CreateDirCmd.h"

#include "Out.h"
#include "util/FileUtils.h"
#include "util/SafeWrite.h"

using namespace jasperengine;

editor::CreateDirCmd::CreateDirCmd(std::string dirName, std::string dirPath){
    this->directory = fs::path(dirPath) / fs::path(dirName);
}

std::vector<editor::Command::Touched> editor::CreateDirCmd::touchedPaths(bool) const{
    return {{directory, true}};
}

bool editor::CreateDirCmd::execute(){
    try {
        std::error_code ec;
        made = made || !fs::exists(directory, ec);
        safewrite::createDirOrThrow(rootFor(directory), directory);
        FileUtils::reportWritten(directory);
    } catch (const fs::filesystem_error& e) {
        printf("Error: Creating directory %s: %s\n", FileUtils::pathToGenericUtf8(directory).c_str(), e.what());
        return false;
    }

    return true;
}

void editor::CreateDirCmd::undo(){
    std::error_code ec;
    if (!made || !fs::is_directory(fs::symlink_status(directory, ec))) return;
    if (!fs::is_empty(directory, ec) && !ec) {
        Out::info("Folder \"%s\" kept: it holds files the step did not make", FileUtils::pathToGenericUtf8(directory).c_str());
        return;
    }
    // beneath a root: one removal beneath it, never following a link (a parent swapped for a
    // link since the check: refused, nothing outside removed)
    std::string error;
    const fs::path root = rootFor(directory);
    if (root.empty()) {
        fs::remove(directory, ec);
        if (ec) error = ec.message();
    } else {
        safewrite::removeEmptyDirResolvedBeneath(root, directory, error);
    }
    if (!error.empty()) {
        printf("Error: Undo creating directory %s: %s\n", FileUtils::pathToGenericUtf8(directory).c_str(), error.c_str());
        undoProblem = error;
        return;
    }
    FileUtils::reportRemoved(directory);
}
