// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The launch arguments an Android property cannot carry (player/LaunchArgsFile.h): a Development player takes them once
// from a file only its own user can read or write, and a release player never looks.

#include "player/LaunchArgsFile.h"

#include "TempDir.h"
#include "profiler/EngineProfiling.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace LaunchArgsFileTest_cpp {

using namespace jasperengine::player;
namespace fs = std::filesystem;

// The engine reads some options by itself (the profiler's, --log-level): on Android it started without any, so
// --profile-capture recorded nothing there
TEST(LaunchArgsFile, TheEngineGetsItsOwnOptionsInADevelopmentPlayer) {
    const std::vector<std::string> launched = {"--scene", "Boss Fight", "--profile-capture", "/data/data/com.example.game/files/run.json", "--profile-frames", "120"};
    const jasperengine::profiler::CommandLineOptions options = jasperengine::profiler::parseCommandLine(engineArgsFor<true>(launched));
    EXPECT_EQ(options.capturePath, launched[3]);
    EXPECT_EQ(options.captureFrames, 120u);
    EXPECT_TRUE(engineArgsFor<false>(launched).empty()) << "a release player starts as it always did";

    // no test runs Android's own start: at least its source hands them over
    std::ifstream file(JASPER_TEST_SOURCE_DIR "/../../platform/android/NativeEngine.cpp", std::ios::binary);
    const std::string source((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    ASSERT_FALSE(source.empty());
    EXPECT_NE(source.find("player::engineArgs(launchArgs)"), std::string::npos);
    EXPECT_NE(source.find("Engine::systemInit((int)engineArgv.size(), engineArgv.data()"), std::string::npos);
}

#if !defined(_WIN32)

namespace {

    struct ArgsFile {
        jasperengine::test::TempDir dir;
        std::string path = (dir.path() / LAUNCH_ARGS_FILE).string();

        void write(const std::string& text, fs::perms mode = fs::perms::owner_read | fs::perms::owner_write) const {
            std::ofstream(path, std::ios::binary) << text;
            fs::permissions(path, mode, fs::perm_options::replace);
        }
        bool there() const { return fs::exists(fs::symlink_status(path)); }
    };

    constexpr const char* kLongArgs = R"(["--input-script","asset://a folder/boss fight.input.json","--screenshot","/data/data/com.example.game/files/shot.png","--fixed-fps","60"])";

}

TEST(LaunchArgsFile, TakenOnceWithBlanksAndAnyLength) {
    const ArgsFile file;
    std::vector<std::string> args;
    std::string problem;
    EXPECT_FALSE(takeLaunchArgsFor<true>(file.path, args, problem));
    EXPECT_TRUE(problem.empty()) << "no file: a launch from the phone's home screen";

    file.write(kLongArgs);
    ASSERT_TRUE(takeLaunchArgsFor<true>(file.path, args, problem)) << problem;
    ASSERT_EQ(args.size(), 6u);
    EXPECT_EQ(args[1], "asset://a folder/boss fight.input.json");
    EXPECT_FALSE(file.there()) << "the next launch runs without them";
    EXPECT_FALSE(takeLaunchArgsFor<true>(file.path, args, problem));
}

TEST(LaunchArgsFile, AReleasePlayerIgnoresIt) {
    const ArgsFile file;
    file.write(kLongArgs);
    std::vector<std::string> args;
    std::string problem;
    EXPECT_FALSE(takeLaunchArgsFor<false>(file.path, args, problem));
    EXPECT_TRUE(args.empty());
    EXPECT_TRUE(problem.empty());
    EXPECT_TRUE(file.there()) << "not even opened";
}

TEST(LaunchArgsFile, RefusedAndDeletedWhenAnotherAppCouldTouchIt) {
    const ArgsFile file;
    for (const fs::perms open : {fs::perms::others_read, fs::perms::others_write, fs::perms::group_read, fs::perms::group_write}) {
        file.write(kLongArgs, fs::perms::owner_read | fs::perms::owner_write | open);
        std::vector<std::string> args;
        std::string problem;
        EXPECT_FALSE(takeLaunchArgsFor<true>(file.path, args, problem)) << static_cast<int>(open);
        EXPECT_NE(problem.find("may be read by others"), std::string::npos) << problem;
        EXPECT_TRUE(args.empty());
        EXPECT_FALSE(file.there());
    }
}

// the cable came out between the file and the start: the next start from the home screen is a normal one
TEST(LaunchArgsFile, RefusedWhenAnEarlierLaunchLeftIt) {
    const ArgsFile file;
    file.write(kLongArgs);
    fs::last_write_time(file.path, fs::file_time_type::clock::now() - std::chrono::minutes(5));
    std::vector<std::string> args;
    std::string problem;
    EXPECT_FALSE(takeLaunchArgsFor<true>(file.path, args, problem));
    EXPECT_NE(problem.find("earlier launch"), std::string::npos) << problem;
    EXPECT_TRUE(args.empty());
    EXPECT_FALSE(file.there());
}

TEST(LaunchArgsFile, RefusedWhenItIsNoListOfStrings) {
    const ArgsFile file;
    const std::string tooLong = "[\"" + std::string(LAUNCH_ARGS_MAX_BYTES, 'x') + "\"]";
    for (const std::string& text : {std::string("--quit-after 60"), std::string("{}"), std::string("[60]"), std::string(), tooLong}) {
        file.write(text);
        std::vector<std::string> args;
        std::string problem;
        EXPECT_FALSE(takeLaunchArgsFor<true>(file.path, args, problem)) << text.substr(0, 40);
        EXPECT_FALSE(problem.empty()) << text.substr(0, 40);
        EXPECT_FALSE(file.there());
    }
    // a link is not followed: what it names stays
    const fs::path other = file.dir.path() / "other";
    std::ofstream(other) << kLongArgs;
    fs::create_symlink(other, file.path);
    std::vector<std::string> args;
    std::string problem;
    EXPECT_FALSE(takeLaunchArgsFor<true>(file.path, args, problem));
    EXPECT_FALSE(file.there());
    EXPECT_TRUE(fs::exists(other));
}

#endif

}
