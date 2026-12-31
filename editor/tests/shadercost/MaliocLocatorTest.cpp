// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Finding malioc (docs/specs/S108-shader-cost.md R7, R60, AC6): every place of each system in order, the empty
// JASPER_MALIOC, and nothing a project holds. The machine is described, never read, so any host tests all three.

#include "shadercost/MaliocLocator.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace MaliocLocatorTest_cpp {

using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

// the described machine has POSIX paths, which are absolute on a POSIX host only
#ifndef _WIN32

namespace {

    struct Machine {
        std::string os;
        std::set<std::string> programs;                         // files that can run
        std::map<std::string, std::vector<std::string>> folders;
        std::map<std::string, std::string> variables;
        std::map<std::string, std::string> links;               // path -> what it resolves to
        std::string preference;
        std::string project;

        MaliocEnvironment environment() const {
            MaliocEnvironment env;
            env.os = os;
            env.preferencePath = preference;
            env.projectDir = project;
            env.toolFolder = "/cache/toolchains/malioc";
            env.home = "/home/ana";
            env.env = [this](const std::string& name) -> std::optional<std::string> {
                const auto it = variables.find(name);
                return it == variables.end() ? std::nullopt : std::optional<std::string>(it->second);
            };
            env.isExecutable = [this](const fs::path& path) { return programs.count(path.generic_string()) != 0; };
            env.folders = [this](const fs::path& path) {
                const auto it = folders.find(path.generic_string());
                return it == folders.end() ? std::vector<std::string>() : it->second;
            };
            env.canonical = [this](const fs::path& path) {
                const auto it = links.find(path.generic_string());
                return it == links.end() ? path : fs::path(it->second);
            };
            return env;
        }

        std::vector<std::string> found() const {
            std::vector<std::string> out;
            for (const MaliocCandidate& candidate : maliocCandidates(environment()).found) out.push_back(candidate.source + " " + candidate.executable.generic_string());
            return out;
        }
    };

    using Paths = std::vector<std::string>;

}

TEST(MaliocLocator, PlacesInOrder) {
    Machine ubuntu;
    ubuntu.os = "linux";
    ubuntu.preference = "/mine";
    ubuntu.variables = {{"JASPER_MALIOC", "/env/malioc"}, {"PATH", "/usr/bin:relative:/opt/tools"}};
    ubuntu.folders = {{"/opt", {"other", "Arm_Performance_Studio_2025.10", "Arm_Performance_Studio_2026.7", "Arm_Performance_Studio_2026.2"}}};
    ubuntu.programs = {"/mine/malioc", "/env/malioc", "/cache/toolchains/malioc/mali_offline_compiler/malioc", "/opt/tools/malioc",
                      "/opt/Arm_Performance_Studio_2025.10/mali_offline_compiler/malioc", "/opt/Arm_Performance_Studio_2026.7/mali_offline_compiler/malioc",
                      "/opt/Arm_Performance_Studio_2026.2/mali_offline_compiler/malioc"};
    EXPECT_EQ(ubuntu.found(), (Paths{"preference /mine/malioc", "JASPER_MALIOC /env/malioc",
                                    "tool_folder /cache/toolchains/malioc/mali_offline_compiler/malioc",
                                    "install_folder /opt/Arm_Performance_Studio_2026.7/mali_offline_compiler/malioc",
                                    "install_folder /opt/Arm_Performance_Studio_2026.2/mali_offline_compiler/malioc",
                                    "install_folder /opt/Arm_Performance_Studio_2025.10/mali_offline_compiler/malioc",
                                    "path /opt/tools/malioc"}));

    Machine windows;
    windows.os = "windows";
    windows.variables = {{"ProgramFiles", "/Program Files"}, {"PATH", "\"/Tools Dir\";.;/bin"}};
    windows.folders = {{"/Program Files/Arm", {"Arm Performance Studio 2026.7", "GNU Toolchain"}}};
    windows.programs = {"/Program Files/Arm/Arm Performance Studio 2026.7/mali_offline_compiler/malioc.exe", "/Tools Dir/malioc.exe"};
    EXPECT_EQ(windows.found(), (Paths{"install_folder /Program Files/Arm/Arm Performance Studio 2026.7/mali_offline_compiler/malioc.exe",
                                      "path /Tools Dir/malioc.exe"}));

    Machine mac;
    mac.os = "macos";
    mac.folders = {{"/Applications", {"Arm Performance Studio 2026.7"}}, {"/home/ana/Applications", {"Arm Performance Studio 2026.5"}}};
    mac.programs = {"/Applications/Arm Performance Studio 2026.7/mali_offline_compiler/malioc", "/home/ana/Applications/Arm Performance Studio 2026.5/mali_offline_compiler/malioc"};
    EXPECT_EQ(mac.found(), (Paths{"install_folder /Applications/Arm Performance Studio 2026.7/mali_offline_compiler/malioc",
                                  "install_folder /home/ana/Applications/Arm Performance Studio 2026.5/mali_offline_compiler/malioc"}));
}

TEST(MaliocLocator, EmptyVariableTurnsItOff) {
    Machine machine;
    machine.os = "linux";
    machine.preference = "/mine/malioc";
    machine.programs = {"/mine/malioc"};
    machine.variables = {{"JASPER_MALIOC", ""}};
    const ToolDetection off = findMalioc(machine.environment(), [](const fs::path&, ToolInstall&, std::string&) {
        ADD_FAILURE() << "nothing runs while it is off";
        return true;
    });
    EXPECT_TRUE(off.disabled);
    EXPECT_FALSE(off.install);
    EXPECT_NE(off.problem.find("JASPER_MALIOC"), std::string::npos);
}

// AC6: a project may come from anyone
TEST(MaliocLocator, NothingInTheProjectRuns) {
    Machine machine;
    machine.os = "linux";
    machine.project = "/work/game";
    const std::string planted = "/work/game/tools/malioc";
    machine.programs = {planted, "/links/malioc", "/work/game2/malioc"};
    machine.links = {{"/links/malioc", planted}};
    for (const std::string& path : Paths{planted, "/work/game/tools", "/work/other/../game/tools/malioc", "/links/malioc"}) {
        machine.preference = path;
        const MaliocCandidates candidates = maliocCandidates(machine.environment());
        EXPECT_TRUE(candidates.found.empty()) << path;
        EXPECT_NE(candidates.preferenceProblem.find("inside the project"), std::string::npos) << path << ": " << candidates.preferenceProblem;
    }
    machine.preference.clear();
    machine.variables = {{"JASPER_MALIOC", planted}, {"PATH", "/work/game/tools:tools:.:/links"}};
    EXPECT_EQ(machine.found(), Paths{});
    // a neighbour whose name only starts the same is another folder
    machine.variables = {{"PATH", "/work/game2"}};
    EXPECT_EQ(machine.found(), Paths{"path /work/game2/malioc"});
}

// R60: a bad path in Preferences says why, and does not hide the install elsewhere
TEST(MaliocLocator, BadPreferenceDoesNotHideAnInstall) {
    Machine machine;
    machine.os = "linux";
    machine.programs = {"/usr/bin/malioc", "/mine/broken"};
    machine.variables = {{"PATH", "/usr/bin"}};
    auto confirm = [](const fs::path& path, ToolInstall& install, std::string& error) {
        error = "it does not run";
        install.version = "2026.7.0";
        return path.filename() == "malioc";
    };
    machine.preference = "/nowhere";
    ToolDetection found = findMalioc(machine.environment(), confirm);
    ASSERT_TRUE(found.install);
    EXPECT_EQ(found.install->source, "path");
    EXPECT_NE(found.preferenceProblem.find("neither malioc nor a folder"), std::string::npos) << found.preferenceProblem;

    machine.preference = "/mine/broken";
    found = findMalioc(machine.environment(), confirm);
    ASSERT_TRUE(found.install);
    EXPECT_NE(found.preferenceProblem.find("it does not run"), std::string::npos) << found.preferenceProblem;

    machine.programs.clear();
    machine.preference.clear();
    found = findMalioc(machine.environment(), confirm);
    EXPECT_FALSE(found.install);
    EXPECT_NE(found.problem.find("not installed"), std::string::npos);
    const std::vector<std::string>& places = found.searched;
    EXPECT_NE(std::find(places.begin(), places.end(), fs::path("/usr/bin/malioc").string()), places.end()) << "every place looked at is listed";
}

#endif

TEST(MaliocLocator, VersionText) {
    std::string version, build;
    EXPECT_TRUE(parseMaliocVersion("Mali Offline Compiler v2026.7.0 (Build 39474b)\nCopyright (c)", version, build));
    EXPECT_EQ(version, "2026.7.0");
    EXPECT_EQ(build, "39474b");
    EXPECT_FALSE(parseMaliocVersion("another program v1.2", version, build));
    EXPECT_FALSE(parseMaliocVersion("Mali Offline Compiler", version, build));
    EXPECT_FALSE(parseMaliocVersion("", version, build));
}

}
