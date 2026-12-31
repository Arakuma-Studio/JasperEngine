// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// malioc as a process (docs/specs/S108-shader-cost.md R8, R57, R60, AC8 and the command line of AC28), with a shell
// script in its place that answers with saved reports.

#ifndef _WIN32

#include "TempDir.h"
#include "json.hpp"
#include "shadercost/MaliocProvider.h"
#include "shadercost/MaliocSetup.h"
#include "support/TestArchive.h"
#include "vcs/ProcessExec.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace MaliocToolTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

    // Writes down its arguments and its input, and answers a saved report of the sprite shader
    std::string fakeMalioc(const fs::path& log) {
        const std::string fixtures = (fs::path(JASPER_TEST_FIXTURES_DIR) / "shadercost").string();
        return "#!/bin/sh\n"
               "for argument in \"$@\"; do echo \"[$argument]\" >> '" + log.string() + "'; done\n"
               "case \"$1\" in\n"
               "--version) echo 'Mali Offline Compiler v2026.7.0 (Build 39474b)' ;;\n"
               "--list) echo '{\"schema\":{\"name\":\"list\",\"version\":0},\"cores\":[{\"core\":\"Mali-G57\",\"apis\":[\"OpenGL ES\"]}]}' ;;\n"
               "*) cat > '" + log.string() + ".stdin'\n"
               "   [ \"$5\" = hang ] && exec sleep 60\n"
               "   cat '" + fixtures + "/sprite.'\"${3#--}.$5.json\" ;;\n"
               "esac\n";
    }

    fs::path executable(const fs::path& file) {
        fs::permissions(file, fs::perms::owner_all);
        return file;
    }

    // off the main thread, where processes run
    template <typename F> void offMain(F body) {
        std::thread(body).join();
    }

    vcs::ProcessResult runEditor(const jasperengine::test::TempDir& dir, const std::vector<std::string>& arguments, const std::string& malioc = "") {
        vcs::ProcessSpec spec;
        spec.exe = JASPER_TEST_EDITOR_BINARY;
        spec.args = {"shader-cost"};
        spec.args.insert(spec.args.end(), arguments.begin(), arguments.end());
        spec.timeoutMs = 300000;
        spec.unsetEnv = {"DISPLAY", "WAYLAND_DISPLAY"};
        // nothing of this computer's own: neither its settings nor a malioc it has
        spec.env = {{"HOME", dir.str()}, {"XDG_CONFIG_HOME", (dir.path() / "config").string()}, {"XDG_CACHE_HOME", (dir.path() / "cache").string()},
                    {"JASPER_TOOLCHAINS_DIR", (dir.path() / "toolchains").string()}, {"PATH", "/usr/bin:/bin"}};
        if (malioc.empty()) spec.unsetEnv.push_back("JASPER_MALIOC");
        else spec.env.emplace_back("JASPER_MALIOC", malioc);
        const char* asan = std::getenv("ASAN_OPTIONS");
        spec.env.emplace_back("ASAN_OPTIONS", std::string(asan ? asan : "") + (asan && *asan ? ":" : "") + "detect_leaks=0");
        vcs::ProcessResult result;
        offMain([&]() { result = vcs::runProcess(spec); });
        EXPECT_FALSE(result.spawnFailed || result.timedOut) << result.message();
        return result;
    }

}

TEST(MaliocTool, ShaderByStdinAndPlainArguments) {
    jasperengine::test::TempDir dir;
    const fs::path log = dir.path() / "log";
    const fs::path program = executable(dir.write("My Tools/malioc", fakeMalioc(log)));
    offMain([&]() {
        ToolInstall install;
        std::string error;
        ASSERT_TRUE(confirmMalioc(program, install, error)) << error;
        EXPECT_EQ(install.version, "2026.7.0");
        MaliocProvider provider;
        std::vector<std::string> gpus;
        CostError listError;
        ASSERT_TRUE(provider.listGpus(install, gpus, listError)) << listError.message;
        EXPECT_EQ(gpus, std::vector<std::string>{"Mali-G57"});

        fs::remove(log);
        const std::string hostile = "#version 310 es\n// $(touch " + (dir.path() / "ran").string() + ") -D X --vulkan\n";
        ShaderStageCost cost;
        CostError runError;
        EXPECT_TRUE(provider.analyze(install, CostStage::Fragment, hostile, "Mali-G57", nullptr, cost, runError)) << runError.message;
        EXPECT_EQ(cost.cost(), 1.5);
        EXPECT_EQ(dir.read("log"), "[--format]\n[json]\n[--fragment]\n[-c]\n[Mali-G57]\n[-]\n") << "no text of the shader, no path";
        EXPECT_EQ(dir.read("log.stdin"), hostile);
        EXPECT_FALSE(dir.exists("ran"));

        jobs::CancelToken cancel;
        std::thread stop([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            cancel.cancel();
        });
        EXPECT_FALSE(provider.analyze(install, CostStage::Fragment, hostile, "hang", &cancel, cost, runError));
        stop.join();
        EXPECT_EQ(runError.kind, CostErrorKind::Cancelled);
    });
}

// AC28 at the command line: missing with the steps, installed from a package, then ready
TEST(MaliocTool, SetupCommand) {
    jasperengine::test::TempDir dir;
    vcs::ProcessResult result = runEditor(dir, {"setup", "--json"});
    EXPECT_EQ(result.exitCode, 1) << result.err;
    json data = json::parse(result.out, nullptr, false);
    ASSERT_TRUE(data.is_object()) << "only the answer goes to stdout: " << result.out;
    EXPECT_EQ(data["ready"], false);
    EXPECT_EQ(data["setup"]["licence_url"], kMaliocLicenceUrl);
    EXPECT_FALSE(data["setup"]["searched"].empty());

    const std::string script = fakeMalioc(dir.path() / "log");
    using jaspertest::archive::Entry;
    const std::string top = "Arm_Performance_Studio_2026.7/mali_offline_compiler/";
    const fs::path package = dir.write("Downloads/Arm_Performance_Studio_2026.7_linux_x86-64.tgz",
                                       jaspertest::archive::gzip(jaspertest::archive::tar({Entry(top + "malioc", script, '0', "", 0755)})));
    const fs::path wrong = dir.write("wrong.tgz", "not an archive");
    result = runEditor(dir, {"setup", "--package", wrong.string(), "--json"});
    EXPECT_EQ(result.exitCode, 1);
    data = json::parse(result.out, nullptr, false);
    ASSERT_TRUE(data.is_object()) << result.out;
    EXPECT_NE(data["error"].get<std::string>().find("gzip"), std::string::npos) << data["error"];
    EXPECT_FALSE(dir.exists("toolchains/malioc"));

    result = runEditor(dir, {"setup", "--package", package.string(), "--json"});
    ASSERT_EQ(result.exitCode, 0) << result.out << result.err;
    data = json::parse(result.out, nullptr, false);
    ASSERT_TRUE(data.is_object()) << result.out;
    EXPECT_EQ(data["ready"], true);
    EXPECT_EQ(data["tool"]["source"], "tool_folder");
    EXPECT_EQ(data["check"]["cycles"], 1.5);
    EXPECT_FALSE(data.contains("setup"));

    result = runEditor(dir, {"setup"});
    EXPECT_EQ(result.exitCode, 0) << result.err;
    EXPECT_NE(result.out.find("Mali-G57: 1.50 cycles"), std::string::npos) << result.out;
    EXPECT_EQ(runEditor(dir, {"setup", "--unknown"}).exitCode, 2);
}

}

#endif
