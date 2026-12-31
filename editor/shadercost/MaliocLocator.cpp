// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/MaliocLocator.h"

#include "toolchains/Toolchains.h"
#include "util/FileUtils.h"
#include "util/ShellEnv.h"
#include "vcs/ProcessExec.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <system_error>
#include <utility>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace jasperengine::editor::shadercost {

namespace {

    constexpr const char* kProgramSays = "Mali Offline Compiler";

    std::string maliocFolded(std::string text) {
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

    bool foldedPaths(const std::string& os) {
        return os != "linux";   // case-insensitive file systems
    }

    std::string pathKey(const fs::path& path, const std::string& os) {
        const std::string text = FileUtils::pathToUtf8(path.lexically_normal());
        return foldedPaths(os) ? maliocFolded(text) : text;
    }

    bool insideFolder(const fs::path& path, const fs::path& folder, const std::string& os) {
        if (folder.empty()) return false;
        std::string base = pathKey(folder, os);
        while (base.size() > 1 && (base.back() == '/' || base.back() == '\\')) base.pop_back();
        const std::string text = pathKey(path, os);
        return text.rfind(base, 0) == 0 && (text.size() == base.size() || text[base.size()] == '/' || text[base.size()] == '\\' || base == "/");
    }

    class CandidateList {
    public:
        CandidateList(const MaliocEnvironment& env, MaliocCandidates& out): env(env), out(out) {}

        // true when it is a program that may run
        bool add(const fs::path& program, const char* source) {
            // a relative path would run whatever the working directory holds
            if (program.empty() || !program.is_absolute()) return false;
            if (insideProject(program)) return false;
            place(program);
            if (!env.isExecutable || !env.isExecutable(program)) return false;
            if (seen.insert(pathKey(program, env.os)).second) out.found.push_back({program, source});
            return true;
        }

        void place(const fs::path& path) {
            const std::string text = FileUtils::pathToUtf8(path);
            if (std::find(out.searched.begin(), out.searched.end(), text) == out.searched.end()) out.searched.push_back(text);
        }

        // a project may come from anyone: nothing in it runs, whatever name or link leads there
        bool insideProject(const fs::path& path) const {
            if (env.projectDir.empty()) return false;
            if (insideFolder(path, env.projectDir, env.os)) return true;
            return env.canonical && insideFolder(env.canonical(path), env.canonical(env.projectDir), env.os);
        }

    private:
        const MaliocEnvironment& env;
        MaliocCandidates& out;
        std::set<std::string> seen;
    };

    std::string environmentText(const MaliocEnvironment& env, const char* name) {
        const std::optional<std::string> value = env.env ? env.env(name) : std::nullopt;
        return value.value_or(std::string());
    }

    bool armStudioFolder(const std::string& name) {
        std::string text = maliocFolded(name);
        std::replace(text.begin(), text.end(), '_', ' ');
        return text.rfind("arm performance studio", 0) == 0 || text.rfind("arm mobile studio", 0) == 0;
    }

    // malioc in the Arm Performance Studio folders of `parent`, newest first
    void addStudios(const MaliocEnvironment& env, CandidateList& list, const fs::path& parent) {
        if (parent.empty() || !parent.is_absolute() || list.insideProject(parent)) return;
        std::vector<std::string> studios;
        if (env.folders)
            for (const std::string& name : env.folders(parent))
                if (armStudioFolder(name)) studios.push_back(name);
        if (studios.empty()) {
            list.place(parent / (env.os == "linux" ? "Arm_Performance_Studio_*" : "Arm Performance Studio *") / maliocRelativeProgram(env.os));
            return;
        }
        std::sort(studios.begin(), studios.end(), [](const std::string& a, const std::string& b) {
            if (toolchains::versionLess(b, a)) return true;
            return !toolchains::versionLess(a, b) && a < b;
        });
        for (const std::string& name : studios) list.add(parent / FileUtils::pathFromUtf8(name) / maliocRelativeProgram(env.os), "install_folder");
    }

    void addPathEntries(const MaliocEnvironment& env, CandidateList& list) {
        const char separator = env.os == "windows" ? ';' : ':';
        const std::string value = environmentText(env, "PATH") + separator;
        std::string entry;
        for (char c : value) {
            if (c != separator) {
                entry += c;
                continue;
            }
            // Windows allows quotes round an entry
            if (entry.size() > 1 && entry.front() == '"' && entry.back() == '"') entry = entry.substr(1, entry.size() - 2);
            if (!entry.empty()) list.add(FileUtils::pathFromUtf8(entry) / (env.os == "windows" ? "malioc.exe" : "malioc"), "path");
            entry.clear();
        }
    }

    std::optional<std::string> maliocSystemVariable(const std::string& name) {
#if defined(_WIN32)
        // the wide variant: a user name with non-ASCII letters is in PATH
        const wchar_t* value = _wgetenv(FileUtils::pathFromUtf8(name).wstring().c_str());
        if (!value) return std::nullopt;
        return FileUtils::pathToUtf8(fs::path(value));
#else
        const char* value = std::getenv(name.c_str());
        if (!value) return std::nullopt;
        return std::string(value);
#endif
    }

    bool maliocCanRun(const fs::path& path) {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) return false;
#if defined(_WIN32)
        return true;
#else
        return access(path.c_str(), X_OK) == 0;
#endif
    }

    std::vector<std::string> maliocFolders(const fs::path& path) {
        std::vector<std::string> out;
        std::error_code ec;
        fs::directory_iterator it(path, fs::directory_options::skip_permission_denied, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
            std::error_code entryError;
            if (it->is_directory(entryError)) out.push_back(FileUtils::pathToUtf8(it->path().filename()));
        }
        return out;
    }

    fs::path maliocCanonical(const fs::path& path) {
        std::error_code ec;
        const fs::path resolved = fs::weakly_canonical(path, ec);
        return ec ? path.lexically_normal() : resolved;
    }

    std::string firstLine(const std::string& text) {
        const size_t begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) return "";
        return text.substr(begin, std::min(text.find_first_of("\r\n", begin) - begin, size_t(200)));
    }

}

std::string maliocHostOs() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

fs::path maliocRelativeProgram(const std::string& os) {
    return fs::path("mali_offline_compiler") / (os == "windows" ? "malioc.exe" : "malioc");
}

fs::path maliocToolFolder() {
    return toolchains::toolchainsRoot() / "malioc";
}

MaliocEnvironment MaliocEnvironment::fromSystem(const ToolSearch& search) {
    MaliocEnvironment env;
    env.os = maliocHostOs();
    env.preferencePath = search.preferencePath;
    env.projectDir = search.projectDir;
    env.toolFolder = maliocToolFolder();
    env.home = ShellEnv::homeDirectory();
    env.env = maliocSystemVariable;
    env.isExecutable = maliocCanRun;
    env.folders = maliocFolders;
    env.canonical = maliocCanonical;
    return env;
}

std::vector<fs::path> maliocPrograms(const fs::path& fileOrFolder, const std::string& os) {
    const fs::path program = maliocRelativeProgram(os);
    return {fileOrFolder, fileOrFolder / program.filename(), fileOrFolder / program};
}

MaliocCandidates maliocCandidates(const MaliocEnvironment& env) {
    MaliocCandidates out;
    const std::optional<std::string> variable = env.env ? env.env("JASPER_MALIOC") : std::nullopt;
    if (variable && variable->empty()) {
        out.disabled = true;
        return out;
    }
    CandidateList list(env, out);
    if (!env.preferencePath.empty()) {
        const fs::path path = FileUtils::pathFromUtf8(env.preferencePath);
        const std::vector<fs::path> programs = maliocPrograms(path, env.os);
        if (!path.is_absolute()) out.preferenceProblem = "the path in Preferences (" + env.preferencePath + ") is not absolute";
        else if (list.insideProject(path)) out.preferenceProblem = "the path in Preferences (" + env.preferencePath + ") is inside the project; nothing in a project folder runs";
        else if (!std::any_of(programs.begin(), programs.end(), [&](const fs::path& p) { return list.add(p, "preference"); }))
            out.preferenceProblem = "the path in Preferences (" + env.preferencePath + ") is neither malioc nor a folder that holds it";
    }
    if (variable) {
        for (const fs::path& program : maliocPrograms(FileUtils::pathFromUtf8(*variable), env.os))
            if (list.add(program, "JASPER_MALIOC")) break;
    }
    if (!env.toolFolder.empty()) list.add(env.toolFolder / maliocRelativeProgram(env.os), "tool_folder");
    if (env.os == "windows") {
        // the same folder twice in a 64-bit program; another one when a 32-bit parent started it
        std::set<std::string> parents;
        for (const char* name : {"ProgramFiles", "ProgramW6432"}) {
            const std::string folder = environmentText(env, name);
            if (!folder.empty() && parents.insert(maliocFolded(folder)).second) addStudios(env, list, FileUtils::pathFromUtf8(folder) / "Arm");
        }
    } else if (env.os == "macos") {
        addStudios(env, list, "/Applications");
        if (!env.home.empty()) addStudios(env, list, env.home / "Applications");
    } else {
        // Arm names no folder for Linux: where people unpack one
        if (!env.home.empty()) addStudios(env, list, env.home);
        for (const char* parent : {"/opt", "/opt/arm", "/usr/local"}) addStudios(env, list, parent);
    }
    addPathEntries(env, list);
    return out;
}

bool parseMaliocVersion(const std::string& text, std::string& version, std::string& build) {
    version.clear();
    build.clear();
    // "Mali Offline Compiler v2026.7.0 (Build 39474b)"
    size_t at = text.find(kProgramSays);
    if (at == std::string::npos) return false;
    at = text.find('v', at + std::char_traits<char>::length(kProgramSays));
    if (at == std::string::npos) return false;
    for (at++; at < text.size() && (std::isdigit(static_cast<unsigned char>(text[at])) || text[at] == '.'); at++) version += text[at];
    if (version.empty() || !std::isdigit(static_cast<unsigned char>(version.front()))) return false;
    const std::string mark = "(Build ";
    const size_t open = text.find(mark, at);
    if (open != std::string::npos) {
        for (size_t i = open + mark.size(); i < text.size() && std::isalnum(static_cast<unsigned char>(text[i])); i++) build += text[i];
    }
    return true;
}

bool confirmMalioc(const fs::path& executable, ToolInstall& install, std::string& error) {
    vcs::ProcessSpec spec;
    spec.exe = executable;
    spec.args = {"--version"};
    spec.timeoutMs = 20000;   // a first start may wait for a virus scanner or macOS's check of the program
    spec.maxOutputBytes = size_t(64) << 10;
    const vcs::ProcessResult result = vcs::runProcess(spec);
    if (!result.ok()) {
        const std::string said = firstLine(result.message());
        error = "it does not run: " + (said.empty() ? "it ended with code " + std::to_string(result.exitCode) : said);
        if (maliocHostOs() == "macos") error += ". If macOS blocked it, allow it in System Settings > Privacy & Security";
        return false;
    }
    install.executable = executable;
    if (!parseMaliocVersion(result.out, install.version, install.build)) {
        error = "it is not Mali Offline Compiler (its --version says \"" + firstLine(result.out) + "\")";
        return false;
    }
    return true;
}

ToolDetection findMalioc(const MaliocEnvironment& env, const MaliocConfirm& confirm) {
    ToolDetection out;
    const MaliocCandidates candidates = maliocCandidates(env);
    out.disabled = candidates.disabled;
    out.searched = candidates.searched;
    out.preferenceProblem = candidates.preferenceProblem;
    if (out.disabled) {
        out.problem = "Mali Offline Compiler is turned off: JASPER_MALIOC is set to nothing";
        return out;
    }
    std::string firstProblem;
    for (const MaliocCandidate& candidate : candidates.found) {
        ToolInstall install;
        std::string error;
        if (confirm(candidate.executable, install, error)) {
            install.executable = candidate.executable;
            install.source = candidate.source;
            out.install = std::move(install);
            return out;
        }
        const std::string why = FileUtils::pathToUtf8(candidate.executable) + ": " + error;
        if (candidate.source == "preference") out.preferenceProblem = "the path in Preferences does not work: " + why;
        if (firstProblem.empty()) firstProblem = why;
    }
    if (!firstProblem.empty()) out.problem = "Mali Offline Compiler was found but cannot be used: " + firstProblem;
    else out.problem = "Mali Offline Compiler is not installed on this computer";
    return out;
}

}
