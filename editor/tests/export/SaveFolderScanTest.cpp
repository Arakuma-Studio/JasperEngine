// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The scripts whose files of the data folder the engine cannot follow (export/SaveFolderScan.h)

#include "export/SaveFolderScan.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace export_SaveFolderScanTest_cpp {

using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

TEST(SaveFolderScan, NamesTheScriptAndLineOnlyWithLuasOwnFileFunctions) {
    TestTempDir dir("savefolderscan");
    TestTempDir::write(dir / "ui/Video.lua", "-- System.getUserDataPath()\nlocal vp = VideoPlayer()\nvp.url = System.getUserDataPath() .. '/ad.mp4'\n");
    TestTempDir::write(dir / "Menu.lua", "File.writeText('data://a.json', '{}') print('io.open')\n");
    EXPECT_TRUE(saveFolderRawUses(dir.path()).empty()) << "a path only the engine gets is followed";
    EXPECT_EQ(saveFolderWarning({}), "");

    TestTempDir::write(dir / "Save.lua", "local M = {}\nfunction M.load()\n  local f = io.open(M.path, 'r')\nend\nM.path = System.getUserDataPath() .. '/s.dat'\nreturn M\n");
    TestTempDir::write(dir / "notes.txt", "System.getUserDataPath()");
    const std::vector<std::string> uses = saveFolderRawUses(dir.path());
    EXPECT_EQ(uses, (std::vector<std::string>{"Save.lua:5", "ui/Video.lua:3"}));
    const std::string warning = saveFolderWarning(uses);
    EXPECT_NE(warning.find("(Save.lua:5, ui/Video.lua:3)"), std::string::npos) << warning;
    EXPECT_NE(warning.find("\"data://\""), std::string::npos) << warning;
}

TEST(SaveFolderScan, AShadowingLocalIsNotTheLibrary) {
    EXPECT_FALSE(scanSaveFolderUse("local io = require('myio')\nio.open('x')").rawFiles);
    EXPECT_TRUE(scanSaveFolderUse("System.getUserDataPath()\nos.remove('x')").rawFiles);
    EXPECT_TRUE(scanSaveFolderUse("local System = {}\nSystem.getUserDataPath()").folderLines.empty());
    EXPECT_TRUE(scanSaveFolderUse("this is not lua (").folderLines.empty());
}

}  // namespace export_SaveFolderScanTest_cpp
