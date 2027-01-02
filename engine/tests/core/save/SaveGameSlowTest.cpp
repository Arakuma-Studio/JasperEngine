// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The SaveGame tests that take seconds (docs/specs/savegame.md R13, R15; AC11, AC15's limit): a
// write stuck past the 2 s flush limit, and a process killed while it writes a 4 MiB slot.

#include "Engine.h"
#include "Log.h"
#include "io/AtomicFile.h"
#include "jobs/JobSystem.h"
#include "jobs/Primitives.h"
#include "save/SaveFormat.h"
#include "save/SaveGameStore.h"

#include "LogCapture.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <random>
#include <string>

#if !defined(_WIN32)
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace SaveGameSlowTest_cpp {

using namespace jasperengine;
using jasperengine::test::LogCapture;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

// The app is paused while a worker is stuck with slot1: the pause waits its 2 s, then still writes the other
// slots, as no frame comes and the system may end the app
TEST(SaveGameStoreSlow, FlushPastTheLimitLogsAbandoned){
    TestTempDir dir("savegame-slow");
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    store.setFolder(dir.path() / "saves");
    auto entered = std::make_shared<jobs::Event>();
    auto release = std::make_shared<jobs::Event>();
    // A fatal assertion must not leave the next test's flush waiting on this writer.
    struct Cleanup {
        savegame::SaveGameStore& store;
        jobs::Event& release;
        ~Cleanup(){
            release.set();
            io::setAtomicFileFaultInjector(nullptr);
            store.setFolder({});
            jobs::drainMainQueue();
        }
    } cleanup{store, *release};
    io::setAtomicFileFaultInjector([entered, release](std::string_view step, const fs::path& path) -> std::error_code {
        if (step == "write" && path.string().find("slot1.") != std::string::npos){
            entered->set();
            release->wait();
        }
        return {};
    });
    std::string payload;
    savegame::SaveError error;
    ASSERT_TRUE(savegame::fromJson(nlohmann::json::parse(R"({"a":1})"), payload, error));
    ASSERT_TRUE(store.write("slot1", "main", payload, savegame::WriteOptions(), nullptr).ok());
    ASSERT_TRUE(entered->waitFor(10000.0)) << "the worker started the write";
    for (const char* slot : {"slot2", "slot3"})
        ASSERT_TRUE(store.write(slot, "main", payload, savegame::WriteOptions(), nullptr).ok());

    LogCapture log;
    const auto started = std::chrono::steady_clock::now();
    Engine::systemPause();
    const double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    Engine::systemResume();
    // the pause took the focus: back, as a platform gives it on return
    Engine::systemFocusChanged(true);
    Engine::systemFocus(true);
    EXPECT_EQ(log.count(D_LOG_WARN, "SaveGame: \"slot1\" was not written before the app paused (2 s)"), 1u);
    EXPECT_GE(waited, 1.9);
    EXPECT_TRUE(fs::exists(dir.path() / "saves" / "slot2.g1.jsave"));
    EXPECT_TRUE(fs::exists(dir.path() / "saves" / "slot3.g1.jsave"));

    release->set();
    EXPECT_TRUE(store.flush("slot1").ok());
    EXPECT_TRUE(fs::exists(dir.path() / "saves" / "slot1.g1.jsave"));
}

#if !defined(_WIN32)
namespace {

    pid_t spawnSaveLoop(const fs::path& out, const std::string& stopAt){
        const std::string binary = JASPER_TEST_CRASH_TEST_BINARY;
        const std::string outText = out.string();
        char* argv[] = {const_cast<char*>(binary.c_str()), const_cast<char*>("--mode"), const_cast<char*>("savegame_loop"),
                        const_cast<char*>("--out"), const_cast<char*>(outText.c_str()),
                        const_cast<char*>("--stop-at"), const_cast<char*>(stopAt.c_str()), nullptr};
        pid_t pid = 0;
        if (posix_spawn(&pid, binary.c_str(), nullptr, nullptr, argv, environ) != 0) return 0;
        return pid;
    }

    pid_t waitForSaveLoop(pid_t child, int& status, int flags){
        pid_t result;
        do {
            result = waitpid(child, &status, flags);
        } while (result == -1 && errno == EINTR);
        return result;
    }

    // Why the writer is not stopped at its cut, and the files it left
    std::string endedEarly(int status, const fs::path& saves){
        std::ostringstream text;
        if (WIFEXITED(status)) text << "it exited with " << WEXITSTATUS(status) << " (its reason is on stderr)";
        else if (WIFSIGNALED(status)) text << "signal " << WTERMSIG(status) << " ended it";
        else text << "wait status " << status;
        text << "; " << saves.string() << " holds:";
        std::error_code ec;
        for (const fs::directory_entry& entry : fs::directory_iterator(saves, ec)){
            std::ifstream stream(entry.path(), std::ios::binary);
            const std::string bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
            savegame::SaveFile file;
            savegame::SaveError error;
            text << "\n  " << entry.path().filename().string() << ", " << bytes.size() << " bytes, "
                 << (savegame::parseSaveFile(bytes, file, error) ? "whole" : error.message);
        }
        if (ec) text << " nothing readable (" << ec.message() << ")";
        return text.str();
    }

}

TEST(SaveGameKillSlow, KillDuringWritesLeavesAReadableSlot){
    TestTempDir dir("savegame-kill");
    const fs::path saves = dir.path() / "saves";
    savegame::SaveGameStore& store = savegame::SaveGameStore::instance();
    std::mt19937 random(12345);
    std::uniform_int_distribution<int> chunk(2, 4 * 1024 * 1024 / io::kWriteChunkSize);
    std::vector<std::string> cuts{"open", "sync", "rename", "published"};
    while (cuts.size() < 20) cuts.push_back(std::to_string(chunk(random)));
    std::shuffle(cuts.begin(), cuts.end(), random);
    for (const std::string& cut : cuts){
        SCOPED_TRACE("kill before " + cut);
        const pid_t pid = spawnSaveLoop(dir.path(), cut);
        ASSERT_GT(pid, 0);
        int status = 0;
        ASSERT_EQ(waitForSaveLoop(pid, status, WUNTRACED), pid);
        ASSERT_TRUE(WIFSTOPPED(status)) << "the writer ended before reaching " << cut << ": " << endedEarly(status, saves);
        EXPECT_EQ(WSTOPSIG(status), SIGSTOP);
        ASSERT_EQ(::kill(pid, SIGKILL), 0);
        ASSERT_EQ(waitForSaveLoop(pid, status, 0), pid);
        ASSERT_TRUE(WIFSIGNALED(status)) << "the loop ran until it was killed";

        store.setFolder(saves);
        savegame::SlotData data;
        const savegame::SaveError error = store.readSlot("slot1", data);
        ASSERT_TRUE(error.ok()) << error.message;
        ASSERT_EQ(data.sections.size(), 1u);
        nlohmann::json json;
        savegame::SaveError decode;
        ASSERT_TRUE(savegame::toJson(*data.sections[0].payload, json, decode)) << decode.message;
        const int64_t i = json["i"].get<int64_t>();
        const std::string& blob = json["blob"].get_ref<const std::string&>();
        ASSERT_EQ(blob.size(), 4u * 1024u * 1024u);
        EXPECT_EQ(blob.find_first_not_of(static_cast<char>('a' + i % 26)), std::string::npos) << "a whole snapshot";
    }
    store.setFolder({});
}
#endif

}  // namespace SaveGameSlowTest_cpp
