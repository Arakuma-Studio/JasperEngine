// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// userfiles: what cannot be read answers false and never throws, and is not written over: the next write
// sets it aside.

#include <gtest/gtest.h>

#include "TempDir.h"

#include "AppSettings.h"
#include "organisation/Organisation.h"
#include "util/UserFiles.h"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace UserFilesTest_cpp {

using namespace jasperengine::editor;
namespace fs = std::filesystem;

// the files set aside for `file`, their bytes
std::vector<std::string> setAside(const jasperengine::test::TempDir& dir, const fs::path& file) {
    std::vector<std::string> out;
    for (const fs::directory_entry& entry : fs::directory_iterator(file.parent_path())) {
        if (entry.path().filename().string().rfind(file.filename().string() + ".corrupt-", 0) != 0) continue;
        fs::permissions(entry.path(), fs::perms::owner_all);
        out.push_back(dir.read(fs::relative(entry.path(), dir.path()).generic_string()));
    }
    return out;
}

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

#ifndef _WIN32
// Written to but not read: the mode a writer does not refuse by itself (no write permission: read-only)
class UserFilesUnreadable : public ::testing::Test {
protected:
    void SetUp() override {
        if (::geteuid() == 0) GTEST_SKIP() << "root reads every file";
    }
    static void forbidReading(const fs::path& file) { fs::permissions(file, fs::perms::owner_write); }
    jasperengine::test::TempDir dir;
};

TEST_F(UserFilesUnreadable, TheNextWriteSetsItAside) {
    const fs::path file = dir.write("bookmarks.yaml", "old");
    forbidReading(file);
    std::string text;
    EXPECT_FALSE(userfiles::read(file, text));
    std::string error;
    EXPECT_TRUE(userfiles::write(file, "new", &error)) << error;
    EXPECT_EQ(dir.read("bookmarks.yaml"), "new");
    EXPECT_EQ(setAside(dir, file), std::vector<std::string>{"old"});
    EXPECT_TRUE(userfiles::write(file, "newer"));
    EXPECT_EQ(setAside(dir, file).size(), 1u) << "once";
}

// what the caller started with came from the failed read, whatever the file is by the time it saves
TEST_F(UserFilesUnreadable, AlsoWhenItIsReadableAgainByThen) {
    const fs::path file = dir.write("bookmarks.yaml", "old");
    forbidReading(file);
    std::string text;
    EXPECT_FALSE(userfiles::read(file, text));
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_TRUE(userfiles::write(file, "new"));
    EXPECT_EQ(setAside(dir, file), std::vector<std::string>{"old"});
}

TEST_F(UserFilesUnreadable, ReadAfterAllItIsWrittenOver) {
    const fs::path file = dir.write("bookmarks.yaml", "old");
    forbidReading(file);
    std::string text;
    EXPECT_FALSE(userfiles::read(file, text));
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_TRUE(userfiles::read(file, text));
    EXPECT_TRUE(userfiles::write(file, "new"));
    EXPECT_TRUE(setAside(dir, file).empty());
}

// the editor settings have a writer of their own, which merges with what the file holds
TEST_F(UserFilesUnreadable, TheEditorSettingsAreSetAsideToo) {
    const fs::path file = dir.write("settings.yaml", "window:\n  width: 1111\n");
    forbidReading(file);
    AppSettings::initializeWithFile(file);
    EXPECT_TRUE(AppSettings::saveSettings());
    EXPECT_EQ(setAside(dir, file), std::vector<std::string>{"window:\n  width: 1111\n"});
}
#endif

#ifndef _WIN32
// The name has room for the save's temporary file, not for ".corrupt-<date>": only the set-aside fails
TEST(UserFiles, DamagedSettingsThatCannotBeSetAsideAreNotWrittenOver) {
    const jasperengine::test::TempDir dir;
    const std::string name(232, 's');
    const std::string damaged = "window: [unclosed\n  : :\n";
    const fs::path file = dir.write(name, damaged);
    AppSettings::initializeWithFile(file);
    EXPECT_FALSE(AppSettings::saveSettings());
    EXPECT_EQ(dir.read(name), damaged);
    // and a name with room saves: the length is no obstacle by itself
    const fs::path fresh = dir.path() / std::string(232, 'f');
    AppSettings::initializeWithFile(fresh);
    EXPECT_TRUE(AppSettings::saveSettings());
}
#endif

TEST(UserFiles, DamagedBookmarksAreSetAside) {
    const jasperengine::test::TempDir dir;
    Organisation organisation;
    organisation.open(dir.path());
    std::string error;
    ASSERT_TRUE(organisation.save(&error)) << error;
    const fs::path file = organisation.file();
    const std::string damaged = "bookmarks: [unclosed\n  : :\n";
    dir.write(fs::relative(file, dir.path()).generic_string(), damaged);
    organisation.open(dir.path());
    ASSERT_TRUE(organisation.save(&error)) << error;
    EXPECT_EQ(setAside(dir, file), std::vector<std::string>{damaged});
}

TEST(UserFiles, AMissingFileIsJustWritten) {
    const jasperengine::test::TempDir dir;
    const fs::path file = dir.path() / "new.yaml";
    std::string text;
    EXPECT_FALSE(userfiles::read(file, text));
    EXPECT_TRUE(userfiles::write(file, "new"));
    EXPECT_TRUE(setAside(dir, file).empty());
}

}  // namespace UserFilesTest_cpp
