// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The CLI's word on an attached editor whose connection closed (#706): a crashing editor's socket
// can close while its crash handler still writes the report, so the probe gives the process
// kLostEditorExitWait to exit before it says the editor still runs.

#include "mcp/McpInstances.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#ifndef _WIN32
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace McpInstancesTest_cpp {

namespace mcp = jasperengine::editor::mcp;
using Clock = std::chrono::steady_clock;

#ifndef _WIN32

// A process that exits `exitAfterMs` after it starts (the editor that is still dying when the
// connection closes)
pid_t childExitingAfter(int exitAfterMs) {
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::usleep(static_cast<useconds_t>(exitAfterMs) * 1000);
        ::_exit(0);
    }
    return pid;
}

void reap(pid_t pid) {
    int status = 0;
    ::waitpid(pid, &status, 0);
}

TEST(McpInstances, ALostEditorThatExitsSoonIsNoLongerRunning) {
    const std::filesystem::path log = std::filesystem::temp_directory_path() / ("je-lost-editor-" + std::to_string(::getpid()) + ".log");
    std::ofstream(log) << "FATAL: SIGSEGV (invalid memory access)\nbacktrace:\n#0 libjasperengine.so+0x15145e4\n";
    const pid_t pid = childExitingAfter(400);
    ASSERT_GT(pid, 0);
    const Clock::time_point started = Clock::now();
    const std::string text = mcp::lostEditorState(static_cast<int>(pid), log);
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    reap(pid);
    std::filesystem::remove(log);
    EXPECT_NE(text.find("is no longer running"), std::string::npos) << text;
    EXPECT_NE(text.find("FATAL: SIGSEGV"), std::string::npos) << "the log's end: " << text;
    EXPECT_LT(took, mcp::kLostEditorExitWait) << "it returned as the process exited";
}

TEST(McpInstances, ALostEditorThatOutlivesTheWaitIsStillRunning) {
    const pid_t pid = childExitingAfter(30000);
    ASSERT_GT(pid, 0);
    const Clock::time_point started = Clock::now();
    const std::string text = mcp::lostEditorState(static_cast<int>(pid), {}, std::chrono::milliseconds(500));
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    ::kill(pid, SIGKILL);
    reap(pid);
    EXPECT_NE(text.find("is still running"), std::string::npos) << text;
    EXPECT_GE(took, std::chrono::milliseconds(500));
    EXPECT_LT(took, std::chrono::milliseconds(5000)) << "a live editor is reported within the wait";
}

TEST(McpInstances, ATimedOutCallIsNotWaitedFor) {
    const pid_t pid = childExitingAfter(30000);
    ASSERT_GT(pid, 0);
    const Clock::time_point started = Clock::now();
    const std::string text = mcp::lostEditorState(static_cast<int>(pid), {}, std::chrono::milliseconds(0));
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    ::kill(pid, SIGKILL);
    reap(pid);
    EXPECT_EQ(text, "\nthe editor (pid " + std::to_string(pid) + ") is still running");
    EXPECT_LT(took, std::chrono::milliseconds(1000));
}

#endif

}  // namespace McpInstancesTest_cpp
