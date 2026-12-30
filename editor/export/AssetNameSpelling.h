// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A file named in the wrong upper or lower case ("sprites/Hero.PNG" for sprites/hero.png). The disks of
// Windows and macOS find it; Android, iOS, Linux, the web and every content pack do not, so it works
// in the editor and is missing in the game. The editor warns once per path when something loads one,
// and an export lists those its scenes, scripts and documents name (W-ASSET-NAME-SPELLING). So is an
// accented name stored in another Unicode form, which macOS alone takes for the same.

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace jasperengine::editor {

    class Project;

    // The names below a folder as the disk spells them: a directory is listed once, and again when it changed. Any thread
    class NameSpellingLookup {
    public:
        explicit NameSpellingLookup(std::filesystem::path root): root(std::move(root)) {}
        // The file's real path when `relative` (generic, below the root) differs from it only in letter
        // case; "" when it is spelled right or names nothing. The same answer on every kind of disk
        std::string realName(const std::string& relative);

    private:
        struct Directory {
            std::filesystem::file_time_type time;
            std::unordered_set<std::string> names;
            std::map<std::u32string, std::string> byFolded;
        };
        const Directory& list(const std::string& relative);

        std::filesystem::path root;
        std::mutex mutex;
        std::unordered_map<std::string, Directory> directories;
    };

    namespace assetnames {
        // The warning of both the editor and the export
        std::string message(const std::string& named, const std::string& real);

        // Every content file the engine opens from now on is checked, until unwatch or another watch
        void watch(const std::filesystem::path& projectPath);
        void unwatch(const std::filesystem::path& projectPath);
        // At Play start: a file renamed since it was loaded is looked at again. One warning per path all the same
        void recheck();

        // A string of what a build ships that may name a file: `source` holds it
        struct Named {
            std::string source;
            std::string path;       // project-relative, as written
            std::string real;
            bool operator==(const Named&) const = default;
        };
        // Those in the wrong case among the strings of the cooked scenes and prefabs (source -> strings) and what the
        // scripts, data files and documents name; `ships` says whether a source is in the build. Main thread
        std::vector<Named> findIn(Project& project, const std::vector<std::pair<std::string, std::vector<std::string>>>& cooked,
                                  const std::function<bool(const std::string&)>& ships);
    }

}
