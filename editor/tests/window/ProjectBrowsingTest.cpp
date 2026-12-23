// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The Project window's Back and Forward (window/FolderHistory.h) and where an asset's name breaks
// on its tile (widget/TileName.h)

#include "widget/TileName.h"
#include "window/FolderHistory.h"

#include <gtest/gtest.h>

#include <string>

namespace ProjectBrowsingTest_cpp {

using namespace jasperengine::editor;

TEST(FolderHistory, GoesBackAndForwardLikeABrowser) {
    FolderHistory history;
    EXPECT_FALSE(history.canGo(-1));
    EXPECT_FALSE(history.canGo(1));
    EXPECT_TRUE(history.go(-1).empty());

    history.visit("/p");
    history.visit("/p/assets");
    history.visit("/p/assets");             // the same folder listed again is no visit
    history.visit("/p/assets/tiles");
    EXPECT_EQ(history.all().size(), 3u);
    EXPECT_EQ(history.go(-1), "/p/assets");
    history.visit("/p/assets");             // the listing going back causes
    EXPECT_TRUE(history.canGo(1)) << "going back keeps what is ahead";
    EXPECT_EQ(history.go(1), "/p/assets/tiles");
    EXPECT_EQ(history.go(-2), "/p");
    EXPECT_FALSE(history.canGo(-1));

    history.visit("/p/scenes");             // a new folder drops what was ahead
    EXPECT_FALSE(history.canGo(1));
    EXPECT_EQ(history.all().size(), 2u);
    history.clear();
    EXPECT_TRUE(history.all().empty());
}

TEST(FolderHistory, KeepsTheNewestAndForgetsDeletedFolders) {
    FolderHistory history;
    for (size_t i = 0; i < FolderHistory::MAX_FOLDERS + 5; i++) history.visit("/p/" + std::to_string(i));
    EXPECT_EQ(history.all().size(), FolderHistory::MAX_FOLDERS);
    EXPECT_EQ(history.all().front(), "/p/5");
    EXPECT_EQ(history.current(), FolderHistory::MAX_FOLDERS - 1);

    FolderHistory short_;
    for (const char* folder : {"/a", "/b", "/a", "/c"}) short_.visit(folder);
    EXPECT_EQ(short_.go(-2), "/b");
    short_.drop("/b");                      // gone: /a on both sides of it is one visit
    ASSERT_EQ(short_.all().size(), 2u);
    EXPECT_EQ(short_.all()[short_.current()], "/a");
    EXPECT_EQ(short_.go(1), "/c");
}

TEST(TileName, BreaksAtTheJointsOfAFileName) {
    auto first = [](const std::string& name, size_t fitting) { return name.substr(0, tileNameBreak(name, fitting)); };
    EXPECT_EQ(first("T_StoneWall_Albedo", 14), "T_StoneWall_");
    EXPECT_EQ(first("props-variation-039", 10), "props-");
    EXPECT_EQ(first("EnemyPatrolController", 14), "EnemyPatrol");
    EXPECT_EQ(first("Big Level Name", 11), "Big Level ");
    EXPECT_EQ(first("short", 14), "short");
    // no joint, or one that leaves a stub of a line: the line is filled
    EXPECT_EQ(first("abcdefghijklmnop", 9), "abcdefghi");
    EXPECT_EQ(first("T_abcdefghijklmnop", 12), "T_abcdefghij");
    // never inside a UTF-8 character
    EXPECT_EQ(first("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 5), "\xC3\xA9\xC3\xA9");
    EXPECT_EQ(tileNameBreak("abc", 0), 0u);
}

}  // namespace ProjectBrowsingTest_cpp
