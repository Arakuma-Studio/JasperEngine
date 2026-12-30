// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// W-LUA-FILE-LOST: the lines of a script that write a file by a plain path with Lua's io, and what
// must not warn: a read, a comment, a string, a path the script computes.

#include <gtest/gtest.h>

#include "export/LuaFileWrites.h"

#include <vector>

namespace LuaFileWritesTest_cpp {

using namespace jasperengine::editor;

TEST(LuaFileWrites, AWriteToAPlainPathIsFoundWithItsLine) {
    EXPECT_EQ(findLuaFileWrites("local f = io.open(\"save.txt\", \"w\")\n"
                                "f:write(1)\n"
                                "io . open ( 'saves/' .. slot, 'a+b' )\n"
                                "io.output(\"log.txt\")\n"
                                "io.open(\"data://x\", \"r+\")\n"),
              (std::vector<LuaFileWrite>{{1, "save.txt"}, {3, "saves/"}, {4, "log.txt"}, {5, "data://x"}}));
}

TEST(LuaFileWrites, ReadsCommentsStringsAndComputedPathsDoNotCount) {
    EXPECT_TRUE(findLuaFileWrites("io.open(\"levels.txt\")\n"
                                  "io.open(\"levels.txt\", \"rb\")\n"
                                  "-- io.open(\"save.txt\", \"w\")\n"
                                  "--[==[\nio.open(\"save.txt\", \"w\") ]]\n]==]\n"
                                  "print('\\'io.open(\"save.txt\", \"w\")')\n"
                                  "local help = [[ io.open(\"save.txt\", \"w\") ]]\n"
                                  "io.open(FileData.getSystemPath(\"data://save.txt\"), \"w\")\n"
                                  "studio.open(\"door\", \"wa\")\n"
                                  "io.output()\n").empty());
}

}
