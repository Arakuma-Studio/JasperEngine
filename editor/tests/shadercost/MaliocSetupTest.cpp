// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Setting up malioc (docs/specs/S108-shader-cost.md R56-R59, AC27): the steps of each system as data, and unpacking a
// downloaded package, where whatever goes wrong leaves nothing that would be found. The packages are written here.

#include "shadercost/MaliocSetup.h"

#include "TempDir.h"
#include "support/OffMain.h"
#include "support/TestArchive.h"
#include "util/FileUtils.h"
#include "util/Sha256.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace MaliocSetupTest_cpp {

using namespace jasperengine::editor::shadercost;
using jasperengine::editor::FileUtils;
using namespace jaspertest::archive;
using jasperengine::test::TempDir;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

    SetupPlaces placesOf() {
        SetupPlaces places;
        places.downloads = "/home/ana/My Downloads";
        places.editor = "/opt/jasper/jasperengine-editor";
        places.toolFolder = "/home/ana/.cache/malioc";
        return places;
    }

    ToolDetection missing() {
        ToolDetection detection;
        detection.problem = "Mali Offline Compiler is not installed on this computer";
        detection.searched = {"/opt/somewhere/malioc"};
        return detection;
    }

    const SetupStep& stepOf(const SetupInfo& setup, const std::string& id) {
        for (const SetupStep& step : setup.steps)
            if (step.id == id) return step;
        ADD_FAILURE() << "no step " << id;
        static const SetupStep none;
        return none;
    }

    // Arm's layout: malioc among other tools, in a folder named by the release
    std::vector<Entry> packageEntries() {
        const std::string top = "Arm_Performance_Studio_2026.7/";
        return {{top, "", '5'},
                {top + "streamline/streamline", "another tool", '0', "", 0755},
                {top + "mali_offline_compiler/", "", '5'},
                {top + "mali_offline_compiler/malioc", "#!/bin/sh\necho 'Mali Offline Compiler v2026.7.0 (Build 39474b)'\n", '0', "", 0755},
                {top + "mali_offline_compiler/external/libone.so.1", "library", '0', "", 0644},
                {top + "mali_offline_compiler/external/libone.so", "", '2', "libone.so.1"},
                {top + "mali_offline_compiler/samples/a.frag", "sample"},
                {top + "license_terms/license_agreement.txt", "the licence"}};
    }

    std::string packed(const std::vector<Entry>& entries) {
        return gzip(tar(entries));
    }

    std::vector<std::string> filesBelow(const fs::path& root) {
        std::vector<std::string> out;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(root, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
            if (!it->is_directory()) out.push_back(it->path().lexically_relative(root).generic_string());
        std::sort(out.begin(), out.end());
        return out;
    }

    struct Attempt {
        bool ok = false;
        ToolInstall install;
        std::string error;
    };

    Attempt installFrom(const fs::path& package, const fs::path& toolFolder, const std::atomic<bool>* cancel = nullptr,
                        std::function<void(const std::string&, uint64_t, uint64_t)> progress = {}) {
        PackageInstall options;
        options.toolFolder = toolFolder;
        options.cancel = cancel;
        options.progress = std::move(progress);
        Attempt attempt;
        // it runs the malioc it unpacked
        jaspertest::offMain([&]() { attempt.ok = installMaliocPackage(package, options, attempt.install, attempt.error); });
        return attempt;
    }

}

TEST(MaliocSetup, StepsOfEachSystem) {
    struct Case { const char* os; const char* arch; const char* package; const char* before; const char* after; };
    for (const Case& c : {Case{"windows", "x86_64", "Arm_Performance_Studio_2026.7_windows_x86-64.msi", "msiexec /i \"", "\" /passive EULA=1"},
                          Case{"macos", "arm64", "Arm_Performance_Studio_2026.7_macos_arm64.dmg", "hdiutil attach '", "'"},
                          Case{"linux", "x86_64", "Arm_Performance_Studio_2026.7_linux_x86-64.tgz", "/opt/jasper/jasperengine-editor shader-cost setup --package '", "'"}}) {
        // the separators of the computer the test runs on
        const std::string command = c.before + FileUtils::pathToUtf8(placesOf().downloads / c.package) + c.after;
        const SetupInfo setup = maliocSetup({c.os, c.arch}, placesOf(), missing());
        EXPECT_FALSE(setup.ready);
        EXPECT_TRUE(setup.supported);
        EXPECT_EQ(setup.package, c.package);
        ASSERT_EQ(setup.steps.size(), 4u) << c.os;
        const SetupStep& download = stepOf(setup, "download");
        EXPECT_EQ(download.url, kMaliocDownloadPage);
        EXPECT_FALSE(download.done);
        EXPECT_NE(download.command.find(std::string("https://artifacts.tools.arm.com/arm-performance-studio/2026.7/") + c.package), std::string::npos) << download.command;
        EXPECT_NE(stepOf(setup, "install").command.find(command), std::string::npos) << stepOf(setup, "install").command;
        EXPECT_EQ(stepOf(setup, "check").command, "/opt/jasper/jasperengine-editor shader-cost setup");
        // the user decides on the licence, before any step
        EXPECT_NE(setup.next.find("Ask the user"), std::string::npos) << setup.next;
        EXPECT_NE(setup.next.find(kMaliocLicenceUrl), std::string::npos) << setup.next;
        const json data = toJson(setup);
        for (const char* key : {"platform", "supported", "download_page", "licence_url", "package", "steps", "searched", "next"}) EXPECT_TRUE(data.contains(key)) << key;
        EXPECT_EQ(data["searched"], json::array({"/opt/somewhere/malioc"}));
    }
}

TEST(MaliocSetup, ComputersArmHasNoPackageFor) {
    for (const HostPlatform& platform : {HostPlatform{"linux", "arm64"}, HostPlatform{"macos", "x86_64"}}) {
        const SetupInfo setup = maliocSetup(platform, placesOf(), missing());
        EXPECT_FALSE(setup.supported) << platform.text();
        EXPECT_TRUE(setup.steps.empty()) << "nothing to run that cannot work";
        EXPECT_TRUE(setup.package.empty());
        EXPECT_NE(setup.message.find(platform.text()), std::string::npos) << setup.message;
        EXPECT_FALSE(setup.next.empty());
        EXPECT_TRUE(toJson(setup)["package"].is_null());
    }
}

TEST(MaliocSetup, ReadyAndTurnedOff) {
    ToolDetection detection;
    detection.install = ToolInstall{"/opt/malioc", "path", "2026.7.0", "39474b"};
    const SetupInfo ready = maliocSetup({"linux", "arm64"}, placesOf(), detection);
    EXPECT_TRUE(ready.ready) << "an install that runs needs no package";
    EXPECT_TRUE(ready.steps.empty());
    ToolDetection off;
    off.disabled = true;
    off.problem = "off";
    const SetupInfo disabled = maliocSetup({"linux", "x86_64"}, placesOf(), off);
    EXPECT_TRUE(disabled.steps.empty());
    EXPECT_NE(disabled.next.find("JASPER_MALIOC"), std::string::npos);
}

TEST(MaliocSetup, FindsTheDownloadedPackage) {
    TempDir dir;
    dir.write("Arm_Performance_Studio_2025.10_linux_x86-64.tgz", "old");
    const fs::path newest = dir.write("Arm_Performance_Studio_2026.7_linux_x86-64.tgz", "new");
    dir.write("Arm_Performance_Studio_2026.9_linux_x86-64.tgz.part", "half");
    dir.write("Arm_Performance_Studio_2026.9_macos_arm64.dmg", "another system's");
    EXPECT_EQ(findDownloadedPackage(dir.path(), {"linux", "x86_64"}), newest);
    EXPECT_TRUE(findDownloadedPackage(dir.path(), {"linux", "arm64"}).empty());
    SetupPlaces places = placesOf();
    places.downloadedPackage = newest;
    const SetupInfo setup = maliocSetup({"linux", "x86_64"}, places, missing());
    EXPECT_TRUE(stepOf(setup, "download").done);
    EXPECT_TRUE(stepOf(setup, "download").command.empty()) << "it is not downloaded twice";
    EXPECT_NE(stepOf(setup, "install").command.find("Arm_Performance_Studio_2026.7"), std::string::npos);
}

TEST(MaliocSetup, ShellArguments) {
    EXPECT_EQ(shellArgument("/opt/a-b_c.1", "linux"), "/opt/a-b_c.1");
    EXPECT_EQ(shellArgument("/home/ana's $(files)", "linux"), "'/home/ana'\\''s $(files)'");
    EXPECT_EQ(shellArgument("C:\\Program Files\\a.exe", "windows"), "\"C:\\Program Files\\a.exe\"");
    EXPECT_EQ(shellArgument("C:\\editor\\a.exe", "windows"), "C:\\editor\\a.exe");
}

// the fake malioc in the packages is a shell script
#ifndef _WIN32

TEST(MaliocSetup, UnpacksOnlyMaliocAndItsLicence) {
    TempDir dir;
    const std::string bytes = packed(packageEntries());
    const fs::path package = dir.write("Arm_Performance_Studio_2026.7_linux_x86-64.tgz", bytes);
    dir.write("Arm_Performance_Studio_2026.7_linux_x86-64.tgz.sha256", jasperengine::sha256Hex(bytes) + "\n");
    const fs::path tools = dir.path() / "toolchains" / "malioc";
    const Attempt attempt = installFrom(package, tools);
    ASSERT_TRUE(attempt.ok) << attempt.error;
    EXPECT_EQ(attempt.install.version, "2026.7.0");
    EXPECT_EQ(attempt.install.executable, tools / "mali_offline_compiler" / "malioc");
    EXPECT_EQ(filesBelow(tools.parent_path()), (std::vector<std::string>{"malioc/license_terms/license_agreement.txt", "malioc/mali_offline_compiler/external/libone.so",
                                                                         "malioc/mali_offline_compiler/external/libone.so.1", "malioc/mali_offline_compiler/malioc"}));

    // the locator finds it there with nothing configured
    MaliocEnvironment env = MaliocEnvironment::fromSystem({});
    env.toolFolder = tools;
    env.env = [](const std::string&) { return std::optional<std::string>(); };
    env.home.clear();
    const MaliocCandidates candidates = maliocCandidates(env);
    ASSERT_FALSE(candidates.found.empty());
    EXPECT_EQ(candidates.found.front().source, "tool_folder");

    // a newer package replaces it whole
    std::vector<Entry> newer = packageEntries();
    newer.erase(newer.begin() + 4, newer.begin() + 6);
    newer[3].bytes = "#!/bin/sh\necho 'Mali Offline Compiler v2027.1.0 (Build abc)'\n";
    const Attempt update = installFrom(dir.write("newer.tgz", packed(newer)), tools);
    ASSERT_TRUE(update.ok) << update.error;
    EXPECT_EQ(update.install.version, "2027.1.0");
    EXPECT_EQ(filesBelow(tools).size(), 2u) << "nothing of the old one stays";
}

// AC27: nothing that the locator would find is left, and an install that worked stays
TEST(MaliocSetup, RefusedPackagesLeaveWhatWasThere) {
    TempDir dir;
    const std::string good = packed(packageEntries());
    auto withEntry = [](const Entry& entry) {
        std::vector<Entry> entries = packageEntries();
        entries.push_back(entry);
        return packed(entries);
    };
    std::vector<Entry> noProgram = packageEntries();
    noProgram.erase(noProgram.begin() + 3);
    std::vector<Entry> another = packageEntries();
    another[3].bytes = "#!/bin/sh\necho 'something else'\n";
    struct Case { const char* name; std::string bytes; const char* error; std::string sha; };
    const std::vector<Case> cases = {
        {"dots.tgz", withEntry({"Arm_Performance_Studio_2026.7/mali_offline_compiler/../../../escaped", "x"}), "refused", ""},
        {"absolute.tgz", withEntry({"/tmp/escaped", "x"}), "refused", ""},
        // also where the entry itself would be left out
        {"skipped.tgz", withEntry({"Arm_Performance_Studio_2026.7/streamline/../../escaped", "x"}), "refused", ""},
        {"link.tgz", withEntry({"Arm_Performance_Studio_2026.7/mali_offline_compiler/out", "", '2', "../../../../etc"}), "refused", ""},
        {"cut.tgz", good.substr(0, good.size() / 2), "", ""},
        {"sum.tgz", good, "does not match", std::string(64, 'a')},
        {"badsum.tgz", good, "not a SHA-256", "<html>403</html>"},
        {"empty.tgz", packed(noProgram), "no malioc", ""},
        {"other.tgz", packed(another), "not Mali Offline Compiler", ""},
        {"studio.msi", "MSI", "installer", ""},
        {"studio.dmg", "DMG", "disk image", ""},
        {"notes.pdf", "PDF", "not Arm's package", ""}};
    for (const bool installed : {false, true}) {
        const fs::path tools = dir.path() / (installed ? "installed" : "fresh") / "malioc";
        if (installed) {
            ASSERT_TRUE(installFrom(dir.write("good.tgz", good), tools).ok);
        }
        const std::vector<std::string> before = filesBelow(tools.parent_path());
        for (const Case& c : cases) {
            const fs::path package = dir.write(c.name, c.bytes);
            if (!c.sha.empty()) dir.write(std::string(c.name) + ".sha256", c.sha);
            const Attempt attempt = installFrom(package, tools);
            EXPECT_FALSE(attempt.ok) << c.name;
            EXPECT_FALSE(attempt.error.empty()) << c.name;
            EXPECT_NE(attempt.error.find(c.error), std::string::npos) << c.name << ": " << attempt.error;
            EXPECT_EQ(filesBelow(tools.parent_path()), before) << c.name;
        }
        EXPECT_FALSE(installFrom(dir.path() / "nothing.tgz", tools).ok);

        // interrupted while it checks, and while it unpacks
        const fs::path package = dir.write("interrupted.tgz", good);
        dir.write("interrupted.tgz.sha256", jasperengine::sha256Hex(good));
        for (const char* step : {"Checking the package", "Unpacking malioc", "Starting malioc"}) {
            std::atomic<bool> cancel{false};
            const Attempt attempt = installFrom(package, tools, &cancel, [&](const std::string& now, uint64_t, uint64_t) { if (now == step) cancel = true; });
            EXPECT_FALSE(attempt.ok) << step;
            EXPECT_EQ(attempt.error, "cancelled") << step;
            EXPECT_EQ(filesBelow(tools.parent_path()), before) << step;
        }
    }
    EXPECT_FALSE(fs::exists(dir.path() / "escaped"));
    EXPECT_FALSE(fs::exists("/tmp/escaped"));
}

#endif

}
