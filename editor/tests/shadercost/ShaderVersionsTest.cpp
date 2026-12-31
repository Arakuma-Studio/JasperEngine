// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The versions of a project shader (docs/specs/S108-shader-cost.md R27, R28, R35): snapshots, what a fork was copied
// from, and putting one back as one undo step.

#include "shadercost/ShaderVersions.h"

#include "Project.h"
#include "TempDir.h"
#include "command/CommandHistory.h"
#include "shader/ShaderSourceOverrides.h"
#include "shader/ShaderVariantCompiler.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

namespace ShaderVersionsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::shadercost;
namespace fs = std::filesystem;

namespace {

    ShaderVersion version(const std::string& body) {
        ShaderVersion out;
        out.shader = "shaders/water";
        out.vertFile = "shaders/water.vert";
        out.fragFile = "shaders/water.frag";
        out.files = {{out.vertFile, "#version 450\nvoid main() {}\n"}, {out.fragFile, body}, {"shaders/waves.glsl", "float wave;\n"}};
        return out;
    }

    std::string text(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream out;
        out << file.rdbuf();
        return out.str();
    }

    const std::string& engineFile(const std::string& name) { return ShaderVariantCompiler::getLibrarySources().at(name); }

}

TEST(ShaderVersions, ASnapshotComesBackWhole) {
    jasperengine::test::TempDir dir;
    const fs::path folder = dir.path() / "snapshots";
    std::string error;
    const ShaderVersion saved = version("void main() { /* \"quotes\" \xc3\xa9 */ }\n");
    const std::string id = ShaderVersions::save(folder, saved, error);
    ASSERT_FALSE(id.empty()) << error;
    EXPECT_EQ(ShaderVersions::save(folder, saved, error), id) << "the same sources are one snapshot";
    EXPECT_NE(ShaderVersions::save(folder, version("other"), error), id);
    ShaderVersion loaded;
    ASSERT_TRUE(ShaderVersions::load(folder, id, loaded, error)) << error;
    EXPECT_TRUE(loaded.sameSources(saved));
    EXPECT_EQ(loaded.shader, saved.shader);
    EXPECT_EQ(loaded.fragFile, saved.fragFile);

    EXPECT_FALSE(ShaderVersions::load(folder, "../../etc/passwd", loaded, error)) << "an id is never a path";
    dir.write("snapshots/s0123456789ab.json", "{\"format\": \"jasperengine.shader_snapshot\", \"files\": 3}");
    EXPECT_FALSE(ShaderVersions::load(folder, "s0123456789ab", loaded, error));
    EXPECT_NE(error.find("damaged"), std::string::npos) << error;
}

TEST(ShaderVersions, TheLast32AreKept) {
    jasperengine::test::TempDir dir;
    std::string error;
    const std::string first = ShaderVersions::save(dir.path(), version("0"), error);
    fs::last_write_time(dir.path() / (first + ".json"), fs::file_time_type::clock::now() - std::chrono::hours(2));
    const std::string second = ShaderVersions::save(dir.path(), version("1"), error);
    fs::last_write_time(dir.path() / (second + ".json"), fs::file_time_type::clock::now() - std::chrono::hours(1));
    // measured again: used last, though it is the oldest
    EXPECT_EQ(ShaderVersions::save(dir.path(), version("0"), error), first);
    for (size_t i = 2; i <= kSnapshotLimit; i++) ASSERT_FALSE(ShaderVersions::save(dir.path(), version(std::to_string(i)), error).empty()) << error;
    EXPECT_EQ(ShaderVersions::list(dir.path()).size(), kSnapshotLimit);
    ShaderVersion loaded;
    EXPECT_TRUE(ShaderVersions::load(dir.path(), first, loaded, error)) << error;
    EXPECT_FALSE(ShaderVersions::load(dir.path(), second, loaded, error)) << "the longest unused one goes";
}

TEST(ShaderVersions, EngineFindsWhatAForkWasCopiedFrom) {
    ShaderVersion fork = version(engineFile("mesh.frag") + "\n// my change\nfloat extra() { return 1.0; }\n");
    ShaderVersion origin;
    std::string name, error;
    ASSERT_TRUE(ShaderVersions::engine(fork, origin, name, error)) << error;
    EXPECT_EQ(name, "mesh.frag");
    EXPECT_EQ(origin.files.at(origin.fragFile), engineFile("mesh.frag"));
    EXPECT_EQ(origin.files.at(origin.vertFile), engineFile("mesh.vert"));
    EXPECT_FALSE(ShaderVersions::engine(version("void main() { nothing_like_it(); }\n"), origin, name, error));
    EXPECT_NE(error.find("snapshot"), std::string::npos) << error;
}

TEST(ShaderVersions, AVersionDrawsUnderAnotherName) {
    const ShaderVersion water = version("body");
    const std::string alias = ShaderVersions::aliasOf(water.shader, "before");
    const std::shared_ptr<ShaderSourceOverride> sources = ShaderVersions::as(water, alias);
    std::string content;
    EXPECT_TRUE(sources->read(alias + ".frag", content));
    EXPECT_EQ(content, "body");
    EXPECT_TRUE(sources->read("shaders/waves.glsl", content)) << "its includes keep their names";
    EXPECT_FALSE(sources->read("shaders/water.frag", content));

    ShaderSourceOverrides::set(alias, sources);
    EXPECT_EQ(ShaderSourceOverrides::find(alias + "#RIM"), sources);
    EXPECT_EQ(ShaderSourceOverrides::find("shaders/water"), nullptr);
    ShaderSourceOverrides::set(alias, nullptr);
    EXPECT_EQ(ShaderSourceOverrides::count(), 0u);
}

TEST(ShaderVersions, RestoreIsOneUndoStep) {
    jasperengine::test::TempDir dir;
    fs::create_directories(dir.path() / "game" / "assets");
    dir.write("game/project.yaml", "name: versions\nassetsDir: assets\n");
    const fs::path vert = dir.write("game/shaders/water.vert", "#version 450\n#include \"includes/surface_vs.glsl\"\n");
    const fs::path frag = dir.write("game/shaders/water.frag", "#version 450\n#include \"shaders/waves.glsl\"\nvoid main() {}\n");
    const fs::path include = dir.write("game/shaders/waves.glsl", "float wave;\n");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir.path() / "game", false));
    ShaderVersion before;
    std::string error;
    ASSERT_TRUE(ShaderVersions::current(&project, "shaders/water", ShaderType::MESH, before, error)) << error;
    EXPECT_EQ(before.files.count("shaders/waves.glsl"), 1u) << "with the project's includes";
    bool changed = true;
    EXPECT_TRUE(ShaderVersions::restore(&project, before, error, &changed)) << error;
    EXPECT_FALSE(changed) << "nothing to put back";
    EXPECT_FALSE(project.getProjectCommandHistory()->canUndo()) << "and no step for it";

    dir.write("game/shaders/water.frag", "#version 450\nbroken\n");
    dir.write("game/shaders/waves.glsl", "float other;\n");
    ASSERT_TRUE(ShaderVersions::restore(&project, before, error, &changed)) << error;
    EXPECT_TRUE(changed);
    EXPECT_EQ(text(frag), before.files.at("shaders/water.frag"));
    EXPECT_EQ(text(include), "float wave;\n");
    project.getProjectCommandHistory()->undo();
    EXPECT_EQ(text(frag), "#version 450\nbroken\n");
    EXPECT_EQ(text(include), "float other;\n") << "both files in one step";
}

}
