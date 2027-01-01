// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// userfiles::read: what cannot be read answers false, as a file that is not there, and never throws.

#include <gtest/gtest.h>

#include "TempDir.h"

#include "util/UserFiles.h"

namespace UserFilesTest_cpp {

using namespace jasperengine::editor;

TEST(UserFiles, ReadsTheWholeFile) {
    const jasperengine::test::TempDir dir;
    // more than one block, and no byte is special
    std::string content;
    for (int i = 0; i < 40000; i++) content += static_cast<char>(i % 256);
    std::string text = "before";
    EXPECT_TRUE(userfiles::read(dir.write("large.yaml", content), text));
    EXPECT_TRUE(text == content) << text.size() << " of " << content.size() << " bytes";
    EXPECT_TRUE(userfiles::read(dir.write("empty.yaml", ""), text));
    EXPECT_EQ(text, "");
}

TEST(UserFiles, AFolderIsAFileThatCannotBeRead) {
    const jasperengine::test::TempDir dir;
    const std::filesystem::path folder = dir.path() / "folder.layout.yaml";
    std::filesystem::create_directory(folder);
    for (const std::filesystem::path& path : {folder, dir.path() / "missing.yaml", std::filesystem::path()}) {
        std::string text = "before";
        EXPECT_NO_THROW(EXPECT_FALSE(userfiles::read(path, text))) << path;
        EXPECT_EQ(text, "") << path;
    }
}

#ifdef __linux__
// A file that opens and then fails to read: nothing is mapped at address 0
TEST(UserFiles, AReadErrorIsAFileThatCannotBeRead) {
    std::string text = "before";
    EXPECT_NO_THROW(EXPECT_FALSE(userfiles::read("/proc/self/mem", text)));
    EXPECT_EQ(text, "");
}
#endif

}  // namespace UserFilesTest_cpp
