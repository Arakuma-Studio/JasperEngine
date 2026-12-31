// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/MaliocSetup.h"

#include "toolchains/ToolchainArchive.h"
#include "toolchains/Toolchains.h"
#include "util/FileUtils.h"
#include "util/Sha256.h"
#include "util/ShellEnv.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <system_error>
#include <utility>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace fs = std::filesystem;
using nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    // The release the steps name. A newer one installs and is found the same way.
    constexpr const char* kStudioRelease = "2026.7";
    constexpr const char* kStudioFiles = "https://artifacts.tools.arm.com/arm-performance-studio/";
    constexpr const char* kStudioFolder = "Arm Performance Studio";

    struct StudioPackage {
        const char* os;
        const char* arch;     // the computer's
        const char* suffix;   // after Arm_Performance_Studio_<version>_
        int megabytes;
    };
    constexpr StudioPackage kStudioPackages[] = {
        {"windows", "", "windows_x86-64.msi", 720},     // an Arm PC runs x86-64 programs
        {"macos", "arm64", "macos_arm64.dmg", 970},
        {"linux", "x86_64", "linux_x86-64.tgz", 820},
    };

    const StudioPackage* studioPackage(const HostPlatform& platform) {
        for (const StudioPackage& package : kStudioPackages)
            if (platform.os == package.os && (!*package.arch || platform.arch == package.arch)) return &package;
        return nullptr;
    }

    std::string studioFileName(const StudioPackage& package) {
        return std::string("Arm_Performance_Studio_") + kStudioRelease + "_" + package.suffix;
    }

    std::string pathArgument(const fs::path& path, const std::string& os) {
        return shellArgument(FileUtils::pathToUtf8(path), os);
    }

    std::string editorCommand(const SetupPlaces& places, const std::string& os, const std::string& arguments) {
        return pathArgument(places.editor, os) + " shader-cost setup" + arguments;
    }

    std::string downloadCommand(const std::string& file, const SetupPlaces& places, const HostPlatform& platform, bool checksum) {
        const std::string url = std::string(kStudioFiles) + kStudioRelease + "/" + file;
        // PowerShell's own curl is another command
        std::string command = platform.os == "windows" ? "curl.exe" : "curl";
        command += " --fail --location --create-dirs --output " + pathArgument(places.downloads / file, platform.os) + " " + url;
        if (checksum) command += " && curl --fail --location --output " + pathArgument(places.downloads / (file + ".sha256"), platform.os) + " " + url + ".sha256";
        return command;
    }

    SetupStep installStep(const fs::path& package, bool downloaded, const SetupPlaces& places, const HostPlatform& platform) {
        SetupStep step;
        step.id = "install";
        step.title = "Install it";
        const std::string file = pathArgument(package, platform.os);
        if (platform.os == "windows") {
            step.text = "Open the downloaded installer, accept the licence and keep the folder it offers. The command does the same: "
                        "EULA=1 accepts Arm's licence, Windows asks for permission, and it is done when the installer's window closes.";
            step.command = "msiexec /i " + file + " /passive EULA=1";
        } else if (platform.os == "macos") {
            const std::string mount = "/tmp/arm-performance-studio";
            step.text = "Open the downloaded disk image and drag the Arm Performance Studio folder to Applications. If macOS blocks "
                        "malioc, allow it in System Settings > Privacy & Security.";
            step.command = "mkdir -p " + mount + " && hdiutil attach " + file + " -nobrowse -readonly -mountpoint " + mount + " && cp -R " +
                           mount + "/Arm\\ Performance\\ Studio\\ * /Applications/ && hdiutil detach " + mount;
        } else {
            step.text = std::string("Press Use Downloaded File... in the editor's setup window (Preferences > External Tools), or run the "
                                    "command. It unpacks only malioc and its licence into ") +
                        FileUtils::pathToUtf8(places.toolFolder) + "; nothing else changes and you can delete the package afterwards.";
            step.command = editorCommand(places, platform.os, " --package " + file);
        }
        if (!downloaded) step.text += " A newer version works the same way.";
        return step;
    }

    std::string trimmedText(const std::string& text) {
        const size_t begin = text.find_first_not_of(" \t\r\n");
        return begin == std::string::npos ? std::string() : text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1);
    }

    bool installCancelled(const PackageInstall& options) {
        return options.cancel && options.cancel->load();
    }

    // The digest of Arm's file: 64 hex digits, alone or before a file name
    bool readPackageDigest(const fs::path& file, std::string& digest, std::string& error) {
        std::ifstream in(file, std::ios::binary);
        std::string text(4096, '\0');
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0)));
        text = trimmedText(text);
        digest = text.substr(0, text.find_first_of(" \t\r\n"));
        for (char& c : digest) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (digest.size() == 64 && digest.find_first_not_of("0123456789abcdef") == std::string::npos) return true;
        error = FileUtils::pathToUtf8(file) + " is not a SHA-256 checksum. Download it again, or delete it to install without the check";
        return false;
    }

    bool checkPackageDigest(const fs::path& package, const PackageInstall& options, std::string& error) {
        const fs::path file = FileUtils::pathFromUtf8(FileUtils::pathToUtf8(package) + ".sha256");
        std::error_code ec;
        if (!fs::exists(file, ec)) return true;
        std::string expected;
        if (!readPackageDigest(file, expected, error)) return false;
        const uint64_t total = fs::file_size(package, ec);
        std::ifstream in(package, std::ios::binary);
        Sha256 hash;
        std::vector<char> buffer(size_t(1) << 20);
        uint64_t done = 0;
        while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0) {
            if (installCancelled(options)) {
                error = "cancelled";
                return false;
            }
            hash.update(buffer.data(), static_cast<size_t>(in.gcount()));
            done += static_cast<uint64_t>(in.gcount());
            if (options.progress) options.progress("Checking the package", done, total);
        }
        if (ec || done != total) {
            error = "cannot read " + FileUtils::pathToUtf8(package);
            return false;
        }
        if (hash.finishHex() == expected) return true;
        error = FileUtils::pathToUtf8(package) + " does not match Arm's checksum beside it: the download is damaged or incomplete. Download it again";
        return false;
    }

    // malioc and the licence texts out of the whole studio: "<top>/mali_offline_compiler/..." without its samples
    std::string placeStudioEntry(const std::string& name) {
        const size_t slash = name.find('/');
        const std::string below = name.rfind("mali_offline_compiler", 0) == 0 ? name : slash == std::string::npos ? "" : name.substr(slash + 1);
        const std::string top = below.substr(0, below.find('/'));
        if (top != "mali_offline_compiler" && top != "license_terms") return "";
        if (below == "mali_offline_compiler/samples" || below.rfind("mali_offline_compiler/samples/", 0) == 0) return "";
        return below;
    }

}

HostPlatform HostPlatform::current() {
    HostPlatform platform;
    platform.os = maliocHostOs();
#if defined(__aarch64__) || defined(_M_ARM64)
    platform.arch = "arm64";
#else
    platform.arch = "x86_64";
#endif
#if defined(__APPLE__)
    int appleSilicon = 0;
    size_t size = sizeof(appleSilicon);
    if (sysctlbyname("hw.optional.arm64", &appleSilicon, &size, nullptr, 0) == 0 && appleSilicon) platform.arch = "arm64";
#endif
    return platform;
}

std::string HostPlatform::text() const {
    if (os == "macos") return arch == "arm64" ? "macOS on Apple silicon" : "macOS on an Intel Mac";
    return (os == "windows" ? "Windows " : "Linux ") + arch;
}

SetupPlaces SetupPlaces::fromSystem(const HostPlatform& platform) {
    SetupPlaces places;
    places.downloads = ShellEnv::homeDirectory() / "Downloads";
    places.editor = FileUtils::getExecutablePath();
    if (platform.os == "windows") {
        // the console twin: a shell waits for it and sees what it prints
        const fs::path console = places.editor.parent_path() / "jasperengine-editor-cmd.exe";
        std::error_code ec;
        if (fs::exists(console, ec)) places.editor = console;
    }
    places.toolFolder = maliocToolFolder();
    places.downloadedPackage = findDownloadedPackage(places.downloads, platform);
    return places;
}

fs::path findDownloadedPackage(const fs::path& folder, const HostPlatform& platform) {
    const StudioPackage* package = studioPackage(platform);
    if (!package || folder.empty()) return {};
    const std::string prefix = "Arm_Performance_Studio_";
    const std::string suffix = std::string("_") + package->suffix;
    fs::path best;
    std::string bestName;
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = FileUtils::pathToUtf8(it->path().filename());
        if (name.size() <= prefix.size() + suffix.size() || name.rfind(prefix, 0) != 0 || name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
        std::error_code entryError;
        if (!it->is_regular_file(entryError)) continue;
        if (best.empty() || toolchains::versionLess(bestName, name)) {
            best = it->path();
            bestName = name;
        }
    }
    return best;
}

std::string shellArgument(const std::string& text, const std::string& os) {
    const bool plain = !text.empty() && std::all_of(text.begin(), text.end(), [&](unsigned char c) {
        return std::isalnum(c) || c == '/' || c == '.' || c == '_' || c == '-' || (os == "windows" && (c == '\\' || c == ':'));
    });
    if (plain) return text;
    if (os == "windows") return "\"" + text + "\"";   // a Windows path has no quotes
    std::string out = "'";
    for (char c : text) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

SetupInfo maliocSetup(const HostPlatform& platform, const SetupPlaces& places, const ToolDetection& detection) {
    SetupInfo setup;
    setup.platform = platform;
    setup.searched = detection.searched;
    const StudioPackage* package = studioPackage(platform);
    setup.supported = package != nullptr;
    if (detection.install) {
        setup.ready = true;
        setup.message = "Mali Offline Compiler " + detection.install->version + " at " + FileUtils::pathToUtf8(detection.install->executable);
        if (!detection.preferenceProblem.empty()) setup.message += " (" + detection.preferenceProblem + ")";
        return setup;
    }
    setup.message = detection.problem;
    if (!detection.preferenceProblem.empty()) setup.message += "; " + detection.preferenceProblem;
    if (detection.disabled) {
        setup.next = "Remove the environment variable JASPER_MALIOC, or set it to malioc's path, and start the editor again";
        return setup;
    }
    if (!package) {
        setup.message = "Arm has no Mali Offline Compiler for this computer (" + platform.text() + ")";
        setup.next = "Shader costs need the editor on Windows, on Linux x86-64 or on a Mac with Apple silicon; everything else works here";
        return setup;
    }
    setup.package = studioFileName(*package);
    setup.packageMegabytes = package->megabytes;
    setup.downloaded = places.downloadedPackage;
    setup.archive = !toolchains::archiveKind(setup.package).empty();
    const bool downloaded = !setup.downloaded.empty();

    SetupStep download;
    download.id = "download";
    download.title = "Download it from Arm";
    download.url = kMaliocDownloadPage;
    download.done = downloaded;
    if (downloaded) {
        download.text = "Already downloaded: " + FileUtils::pathToUtf8(setup.downloaded);
    } else {
        download.text = "Mali Offline Compiler is part of Arm Performance Studio: free, no account. Download " + setup.package + " (about " +
                        std::to_string(setup.packageMegabytes) + " MB) from Arm's page. Installing it means you accept Arm's licence.";
        download.command = downloadCommand(setup.package, places, platform, setup.archive);
    }
    setup.steps.push_back(std::move(download));
    setup.steps.push_back(installStep(downloaded ? setup.downloaded : places.downloads / setup.package, downloaded, places, platform));

    SetupStep find;
    find.id = "find";
    find.title = "The editor finds it";
    find.text = std::string("Nothing to do and no restart. ") +
                (platform.os == "linux" ? "If you unpacked it somewhere else" : "If you installed it somewhere else") +
                ", choose malioc or its folder in Preferences > External Tools > Mali Offline Compiler, or set JASPER_MALIOC to it.";
    setup.steps.push_back(std::move(find));

    SetupStep check;
    check.id = "check";
    check.title = "Check it";
    check.text = "Shows the version found and what the engine's sprite shader costs. The command ends with 0 when it works.";
    check.command = editorCommand(places, platform.os, "");
    if (platform.os == "windows" && check.command.front() == '"') check.text += " In PowerShell, put & before it.";
    setup.steps.push_back(std::move(check));

    setup.next = std::string("Ask the user to read and accept Arm's licence (") + kMaliocLicenceUrl +
                 ") before any step: only they can. After a yes, run the steps in order";
    return setup;
}

json toJson(const SetupInfo& setup) {
    json steps = json::array();
    for (const SetupStep& step : setup.steps) {
        json item = {{"id", step.id}, {"text", step.text}};
        if (!step.command.empty()) item["command"] = step.command;
        if (!step.url.empty()) item["url"] = step.url;
        if (step.done) item["done"] = true;
        steps.push_back(std::move(item));
    }
    json out = {{"platform", setup.platform.text()}, {"ready", setup.ready}, {"supported", setup.supported}, {"message", setup.message},
                {"download_page", setup.downloadPage}, {"licence_url", setup.licenceUrl}, {"steps", std::move(steps)}, {"searched", setup.searched}};
    out["package"] = setup.package.empty() ? json(nullptr) : json(setup.package);
    if (!setup.next.empty()) out["next"] = setup.next;
    return out;
}

bool installMaliocPackage(const fs::path& package, const PackageInstall& options, ToolInstall& install, std::string& error) {
    install = ToolInstall();
    error.clear();
    std::error_code ec;
    if (!fs::is_regular_file(package, ec)) {
        error = FileUtils::pathToUtf8(package) + " is not a file";
        return false;
    }
    const std::string kind = toolchains::archiveKind(FileUtils::pathToUtf8(package.filename()));
    if (kind.empty()) {
        const std::string extension = FileUtils::pathToUtf8(package.extension());
        if (extension == ".msi") error = "this is an installer: open it, and the editor finds malioc afterwards";
        else if (extension == ".dmg") error = "this is a disk image: open it and drag the Arm Performance Studio folder to Applications, and the editor finds malioc afterwards";
        else error = FileUtils::pathToUtf8(package.filename()) + " is not Arm's package: choose the .tgz file downloaded from Arm";
        return false;
    }
    if (!checkPackageDigest(package, options, error)) return false;

    toolchains::sweepLeftovers(options.toolFolder.parent_path());
    const fs::path program = maliocRelativeProgram(maliocHostOs());
    const bool ok = toolchains::installDirectory(options.toolFolder, [&](const fs::path& temporary, std::string& why) {
        toolchains::UnpackOptions unpack;
        unpack.place = placeStudioEntry;
        unpack.cancel = options.cancel;
        if (options.progress) unpack.progress = [&](uint64_t done, uint64_t total) { options.progress("Unpacking malioc", done, total); };
        if (!toolchains::unpackArchive(package, kind, temporary, unpack, why)) return false;
        std::error_code missing;
        if (!fs::is_regular_file(temporary / program, missing)) {
            why = FileUtils::pathToUtf8(package.filename()) + " holds no malioc for this computer: choose Arm Performance Studio's package for " +
                  HostPlatform::current().text();
            return false;
        }
        if (options.progress) options.progress("Starting malioc", 0, 0);
        if (!options.confirm(temporary / program, install, why)) {
            why = "malioc from this package does not work: " + why;
            return false;
        }
        if (installCancelled(options)) {
            why = "cancelled";
            return false;
        }
        return true;
    }, error);
    if (!ok) {
        install = ToolInstall();
        return false;
    }
    install.executable = options.toolFolder / program;
    install.source = "tool_folder";
    return true;
}

}
