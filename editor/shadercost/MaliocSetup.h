// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Setting up Mali Offline Compiler on this computer (docs/specs/S108-shader-cost.md R56-R60): the steps, as data for
// the dialog, the CLI and an agent, and unpacking the package a user downloaded from Arm. The editor never downloads
// or ships any of it: Arm's licence does not allow that, and accepting it is the user's decision.

#include "json.hpp"
#include "shadercost/MaliocLocator.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    inline constexpr const char* kMaliocDownloadPage = "https://developer.arm.com/tools-and-software/arm-performance-studio";
    inline constexpr const char* kMaliocLicenceUrl = "https://developer.arm.com/documentation/109779/latest";

    struct HostPlatform {
        std::string os;     // "windows" "macos" "linux"
        std::string arch;   // "x86_64" "arm64"

        static HostPlatform current();   // the computer's: an Intel build on an Apple silicon Mac is arm64
        std::string text() const;        // "Linux x86_64", "macOS on Apple silicon"
    };

    // The folders and programs the steps name, all absolute
    struct SetupPlaces {
        std::filesystem::path downloads;            // the user's download folder
        std::filesystem::path editor;               // the command line editor, for the steps that run it
        std::filesystem::path toolFolder;           // maliocToolFolder()
        std::filesystem::path downloadedPackage;    // Arm's package for this computer, already in `downloads` ("" = none)

        static SetupPlaces fromSystem(const HostPlatform& platform);
    };

    struct SetupStep {
        std::string id;         // "download" "install" "find" "check"
        std::string title;
        std::string text;
        std::string command;    // a shell line that does it with no display ("" when there is none)
        std::string url;
        bool done = false;
    };

    struct SetupInfo {
        HostPlatform platform;
        bool ready = false;                 // malioc is installed and runs
        bool supported = true;              // Arm has a package for this computer
        std::string message;                // what is wrong, or the install found
        std::string downloadPage = kMaliocDownloadPage;
        std::string licenceUrl = kMaliocLicenceUrl;
        std::string package;                // the file to download, "" when there is none
        int packageMegabytes = 0;           // about
        std::filesystem::path downloaded;   // the package found on this computer ("" = none)
        bool archive = false;               // the editor unpacks the package itself (Use Downloaded File...)
        std::vector<SetupStep> steps;       // empty when ready, unsupported or turned off
        std::vector<std::string> searched;
        std::string next;                   // the single next thing to do
    };

    SetupInfo maliocSetup(const HostPlatform& platform, const SetupPlaces& places, const ToolDetection& detection);
    // {platform, ready, supported, message, download_page, licence_url, package, steps, searched, next}
    nlohmann::json toJson(const SetupInfo& setup);

    // Arm's package for `platform` in `folder`, the newest ("" = none)
    std::filesystem::path findDownloadedPackage(const std::filesystem::path& folder, const HostPlatform& platform);

    // One argument in a line for the shell of `os`
    std::string shellArgument(const std::string& text, const std::string& os);

    struct PackageInstall {
        std::filesystem::path toolFolder;           // replaced as a whole once the new one runs
        const std::atomic<bool>* cancel = nullptr;
        std::function<void(const std::string& step, uint64_t done, uint64_t total)> progress;
        MaliocConfirm confirm = confirmMalioc;
    };
    // R57: checks the package against Arm's .sha256 when that file lies beside it, unpacks malioc and its licence into a
    // temporary folder, runs it, and only then puts the folder in place. Any failure or a cancel leaves what was there.
    bool installMaliocPackage(const std::filesystem::path& package, const PackageInstall& options, ToolInstall& install, std::string& error);

}
