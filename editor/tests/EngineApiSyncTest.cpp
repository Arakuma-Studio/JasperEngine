// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The engine API snapshot a project opens with (#503): the second sync of unchanged files reads
// none of them; a changed source, a copy edited by hand or a missing manifest is read again, and
// only changed contents are written. And what it holds: of the vendored libraries only those a
// script has an include directory for, unless the project names another one (#1447).

#include "Generator.h"
#include "SymlinkSupport.h"
#include "support/TestTempDir.h"
#include "util/EngineApiSync.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace EngineApiSyncTest_cpp {

namespace fs = std::filesystem;
namespace engineapi = jasperengine::editor::engineapi;

namespace {

    void writeText(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string readText(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    class EngineApiSync : public ::testing::Test {
    protected:
        fs::path root;
        fs::path source;
        fs::path dest;
        fs::path manifest;

        void SetUp() override {
            root = fs::temp_directory_path() / ("jasper-engine-api-sync-" + std::to_string(JASPER_TEST_GETPID()));
            fs::remove_all(root);
            source = root / "engine";
            dest = root / "project" / "engine-api";
            manifest = root / "project" / "engine-api.sync";
            writeText(source / "core" / "Engine.h", "// engine\n");
            writeText(source / "core" / "Scene.h", "// scene\n");
            writeText(source / "shaders" / "mesh.glsl", "// glsl\n");
            writeText(source / "core" / "Engine.cpp", "// not API\n");
            writeText(source / "Apple.framework" / "Inner.h", "// skipped bundle\n");
        }
        void TearDown() override {
            std::error_code ec;
            fs::remove_all(root, ec);
        }

        engineapi::SyncStats run() {
            return engineapi::sync(source, dest, manifest,
                                   [](const fs::path& dir) { return dir.extension() == ".framework"; },
                                   [](const fs::path& relative) { return relative.extension() != ".cpp"; }, {});
        }
    };

}

TEST_F(EngineApiSync, CopiesTheWantedFilesOnce) {
    const engineapi::SyncStats first = run();
    EXPECT_EQ(first.read, 3);
    EXPECT_EQ(first.updated, 3);
    EXPECT_EQ(readText(dest / "core" / "Scene.h"), "// scene\n");
    EXPECT_FALSE(fs::exists(dest / "core" / "Engine.cpp"));
    EXPECT_FALSE(fs::exists(dest / "Apple.framework"));

    // reopened, nothing changed: no file is read
    const engineapi::SyncStats second = run();
    EXPECT_EQ(second.read, 0);
    EXPECT_EQ(second.skipped, 3);
    EXPECT_EQ(second.updated, 0);
}

TEST_F(EngineApiSync, ReadsWhatChangedOnEitherSide) {
    run();
    // a newer editor's header, and a copy someone edited
    writeText(source / "core" / "Engine.h", "// engine, newer and longer\n");
    const auto copy = dest / "core" / "Scene.h";
    const auto stamp = fs::last_write_time(copy);
    writeText(copy, "// Scene\n");
    fs::last_write_time(copy, stamp - std::chrono::seconds(2));
    const engineapi::SyncStats stats = run();
    EXPECT_EQ(stats.read, 2);
    EXPECT_EQ(stats.updated, 2);
    EXPECT_EQ(stats.skipped, 1);
    EXPECT_EQ(readText(dest / "core" / "Engine.h"), "// engine, newer and longer\n");
    EXPECT_EQ(readText(dest / "core" / "Scene.h"), "// scene\n");
}

TEST_F(EngineApiSync, WithoutTheManifestEveryFileIsReadAndNoneRewritten) {
    run();
    const auto stamp = fs::last_write_time(dest / "core" / "Engine.h");
    fs::remove(manifest);
    const engineapi::SyncStats stats = run();
    EXPECT_EQ(stats.read, 3);
    EXPECT_EQ(stats.updated, 0);
    // the same contents: the copy keeps its time, so a game's C++ does not rebuild
    // compared as counts: gtest printing a time_point needs std::format, missing at the macOS deployment target
    EXPECT_EQ(static_cast<long long>(fs::last_write_time(dest / "core" / "Engine.h").time_since_epoch().count()),
              static_cast<long long>(stamp.time_since_epoch().count()));
}

// a project that had every library: only the copies the sync wrote, as it wrote them, go
TEST_F(EngineApiSync, DeletesItsOwnCopiesThatAreNoLongerWanted) {
    writeText(source / "libs" / "json" / "json.hpp", "// json\n");
    writeText(source / "libs" / "stb" / "stb_image.h", "// stb\n");
    writeText(source / "libs" / "lua" / "src" / "lua.h", "// lua\n");
    const auto syncLibraries = [&](const std::set<std::string>* libraries) {
        return engineapi::sync(source, dest, manifest, {},
                               [&](const fs::path& relative) { return engineapi::isApiFile(relative, libraries); }, {});
    };
    EXPECT_EQ(syncLibraries(nullptr).removed, 0);
    ASSERT_TRUE(fs::exists(dest / "libs" / "stb" / "stb_image.h"));
    writeText(dest / "libs" / "lua" / "src" / "lua.h", "// lua, edited by hand\n");
    writeText(dest / "libs" / "mine" / "mine.h", "// added by hand\n");
    // a manifest is a file of the project: a line that leaves the copy deletes nothing
    const fs::path outside = root / "project" / "outside.h";
    writeText(outside, "// outside\n");
    const std::string stamp = std::to_string(fs::file_size(outside)) + " " +
                              std::to_string(static_cast<long long>(fs::last_write_time(outside).time_since_epoch().count()));
    std::ofstream(manifest, std::ios::binary | std::ios::app) << stamp << " " << stamp << " libs/../../outside.h\n";

    const std::set<std::string> json = {"json"};
    EXPECT_EQ(syncLibraries(&json).removed, 1);
    EXPECT_FALSE(fs::exists(dest / "libs" / "stb"));
    EXPECT_EQ(readText(dest / "libs" / "json" / "json.hpp"), "// json\n");
    EXPECT_EQ(readText(dest / "libs" / "lua" / "src" / "lua.h"), "// lua, edited by hand\n");
    EXPECT_TRUE(fs::exists(dest / "libs" / "mine" / "mine.h"));
    EXPECT_TRUE(fs::exists(outside));

    // and they come back when the project needs them
    EXPECT_EQ(syncLibraries(nullptr).updated, 2);
    EXPECT_EQ(readText(dest / "libs" / "stb" / "stb_image.h"), "// stb\n");
}

TEST_F(EngineApiSync, FindsTheOtherLibrariesAProjectNames) {
    for (const char* library : {"json", "stb", "rmlui"}) fs::create_directories(source / "libs" / library);
    const std::set<std::string> libraries = {"json"};
    const auto names = [&](const std::string& text) { return engineapi::namesOtherLibrary(text, source, libraries); };
    EXPECT_TRUE(names("#include \"libs/stb/stb_image.h\"\n"));
    EXPECT_TRUE(names("#include \"..\\Libs\\STB\\stb_image.h\"\n"));
    EXPECT_TRUE(names("target_include_directories(game PRIVATE ${JASPERENGINE_API_DIR}/libs/rmlui/Include)\n"));
    EXPECT_TRUE(names("include_directories(.jasperengine/engine-api/${LIB})\n"));
    EXPECT_FALSE(names("#include \"Engine.h\"\n#include \"libs/json/json.hpp\"\n"));
    EXPECT_FALSE(names("#include \"libs/mine/mine.h\"\n"));

    const fs::path project = root / "game";
    const auto projectNames = [&]() {
        return engineapi::projectNamesOtherLibrary({project}, project / "CMakeLists.txt", source, libraries);
    };
    // what the editor writes names engine-api itself
    writeText(project / "CMakeLists.txt", "set(JASPERENGINE_API_DIR .jasperengine/engine-api)\n");
    writeText(project / ".jasperengine" / "engine-api" / "Any.h", "#include \"libs/stb/stb_image.h\"\n");
    writeText(project / "cpp" / "Player.cpp", "#include \"Engine.h\"\n");
    EXPECT_FALSE(projectNames());
    writeText(project / "ProjectBuild.cmake", "include(cmake/Ui.cmake)\n");
    writeText(project / "cmake" / "Ui.cmake", "include_directories(${JASPERENGINE_API_DIR}/libs/rmlui/Include)\n");
    EXPECT_TRUE(projectNames());
    fs::remove(project / "cmake" / "Ui.cmake");
    writeText(project / "cpp" / "Player.cpp", "#include \"libs/stb/stb_image.h\"\n");
    EXPECT_TRUE(projectNames());
}

// The engine's own files: a build of a project's scripts finds every header it did with all the
// libraries, and no library is there that no include directory reaches
TEST(EngineApiSnapshot, HoldsWhatAProjectCanIncludeAndNoOtherLibrary) {
    const fs::path engine = fs::path(JASPER_TEST_REPO_DIR) / "engine";
    std::vector<std::string> includeDirs = jasperengine::editor::Generator::engineApiIncludeDirs();
    const std::set<std::string> libraries = engineapi::includedLibraries(includeDirs);

    std::set<std::string> all;
    std::set<std::string> snapshot;
    for (auto it = fs::recursive_directory_iterator(engine); it != fs::recursive_directory_iterator(); ++it) {
        const fs::path relative = it->path().lexically_relative(engine);
        // not in an editor's engine folder (CopyEditorEngine.cmake)
        if (it->is_directory() && (relative == "tests" || relative.filename() == "build")) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file()) continue;
        if (engineapi::isApiFile(relative, nullptr)) all.insert(relative.generic_string());
        if (engineapi::isApiFile(relative, &libraries)) snapshot.insert(relative.generic_string());
    }
    ASSERT_TRUE(snapshot.count("core/JasperEngine.h"));

    std::set<std::string> unreached;
    for (const std::string& file : snapshot) {
        if (file.rfind("libs/", 0) != 0) continue;
        const std::string library = file.substr(0, file.find('/', 5));
        bool reached = false;
        for (const std::string& dir : includeDirs) reached = reached || dir == library || dir.rfind(library + "/", 0) == 0;
        if (!reached) unreached.insert(library);
    }
    EXPECT_TRUE(unreached.empty()) << "copied into every project for nothing: " << *unreached.begin();

    // Generator::getPlatformCMakeConfig: the native backends' own include directories
    for (const char* dir : {"win", "linux", "mac", "apple", "common"}) includeDirs.push_back(std::string("platform/") + dir);
    // (a scan by hand: std::regex takes most of a minute over these files)
    const auto includedName = [](const std::string& line) {
        const char* const blanks = " \t";
        size_t at = line.find_first_not_of(blanks);
        if (at == std::string::npos || line[at] != '#') return std::string();
        at = line.find_first_not_of(blanks, at + 1);
        if (at == std::string::npos || (line.compare(at, 7, "include") != 0 && line.compare(at, 6, "import") != 0)) return std::string();
        at = line.find_first_of("\"<", at);
        const size_t end = at == std::string::npos ? at : line.find_first_of("\">", at + 1);
        return end == std::string::npos ? std::string() : line.substr(at + 1, end - at - 1);
    };
    const auto missingFrom = [&](const std::string& text, const std::string& folder) {
        std::string missing;
        std::istringstream lines(text);
        for (std::string line; std::getline(lines, line);) {
            const std::string name = includedName(line);
            if (name.empty()) continue;
            std::vector<std::string> folders = {folder};
            folders.insert(folders.end(), includeDirs.begin(), includeDirs.end());
            for (const std::string& dir : folders) {
                std::string found = dir.empty() ? name : dir + "/" + name;
                if (found.find("./") != std::string::npos) found = fs::path(found).lexically_normal().generic_string();
                if (all.count(found) == 0) continue;
                if (snapshot.count(found) == 0) missing += " " + found;
                break;
            }
        }
        return missing;
    };
    for (const std::string& file : snapshot) {
        const std::string missing = missingFrom(readText(engine / file), fs::path(file).parent_path().generic_string());
        EXPECT_TRUE(missing.empty()) << file << " includes, but a project does not get:" << missing;
    }

    // and what the editor generates into the project
    jasperengine::test::TestTempDir dir("engine-api-generated");
    fs::create_directories(dir / ".jasperengine" / "generated");
    jasperengine::editor::Generator generator;
    generator.configure("test", {}, dir.path(), dir / ".jasperengine", dir / "assets", dir / "lua", {}, 20, true, {});
    for (const char* file : {"generated/main.cpp", "scene_scripts.cpp"}) {
        const std::string text = readText(dir / ".jasperengine" / file);
        EXPECT_NE(text.find("JasperEngine.h"), std::string::npos) << file;
        const std::string missing = missingFrom(text, "");
        EXPECT_TRUE(missing.empty()) << file << " includes, but a project does not get:" << missing;
    }
}

}  // namespace EngineApiSyncTest_cpp
