// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The user's Lua breakpoints (editor/util/ScriptBreakpoints.h, docs/specs/script-debugging.md AC16,
// R26, R27, R41): set on a line with code or refused naming the nearest one, chunk names under the
// Lua root, toggle, the engine's list, and the workspace file's round trip (per user, omitted when
// there are none).

#include "Workspace.h"
#include "script/LuaBreakpoints.h"
#include "util/ScriptBreakpoints.h"

#include "TempDir.h"

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <fstream>
#include <string>

namespace ScriptBreakpointsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    const char* const PLAYER =
        "local Player = {}\n"            // 1
        "\n"                             // 2
        "function Player:update(dt)\n"   // 3
        "    -- move\n"                  // 4
        "    self.x = self.x + dt\n"     // 5
        "end\n"                          // 6
        "\n"                             // 7
        "return Player\n";               // 8

    struct Fixture {
        jasperengine::test::TempDir dir;
        ScriptBreakpoints::Roots roots;
        Fixture() {
            dir.write("scripts/Player.lua", PLAYER);
            dir.write("lua/util.lua", "return {}\n");
            roots.project = dir.path();
            roots.lua = dir.path();
        }
    };

}

TEST(ScriptBreakpoints, ALineWithCodeIsSetAndOneWithoutNamesTheNearest) {
    Fixture f;
    ScriptBreakpoints breakpoints;
    std::string error;
    ScriptBreakpoint wanted;
    wanted.file = "scripts/Player.lua";
    wanted.line = 4;
    EXPECT_FALSE(breakpoints.set(f.roots, wanted, error));
    EXPECT_EQ(error, "line 4 of scripts/Player.lua has no code; the nearest line with code is 5");
    EXPECT_TRUE(breakpoints.list().empty());

    wanted.line = 5;
    wanted.condition = "dt > 1";
    ScriptBreakpoint stored;
    ASSERT_TRUE(breakpoints.set(f.roots, wanted, error, &stored)) << error;
    EXPECT_EQ(stored.id, 1u);
    EXPECT_TRUE(breakpoints.verified(f.roots, stored));
    ASSERT_EQ(LuaBreakpoints::list().size(), 1u);
    EXPECT_EQ(LuaBreakpoints::list()[0].line, 5);
    EXPECT_EQ(LuaBreakpoints::list()[0].sources, (std::vector<std::string>{"@scripts/Player.lua"}));

    // the same file and line again updates it
    wanted.condition.clear();
    wanted.logMessage = "dt {dt}";
    ASSERT_TRUE(breakpoints.set(f.roots, wanted, error, &stored)) << error;
    ASSERT_EQ(breakpoints.list().size(), 1u);
    EXPECT_EQ(breakpoints.list()[0].logMessage, "dt {dt}");
    EXPECT_EQ(stored.id, 1u);

    // refusals name the fix
    wanted.file = "scripts/Missing.lua";
    EXPECT_FALSE(breakpoints.set(f.roots, wanted, error));
    EXPECT_NE(error.find("cannot read scripts/Missing.lua"), std::string::npos) << error;
    wanted.file = "../outside.lua";
    EXPECT_FALSE(breakpoints.set(f.roots, wanted, error));
    EXPECT_NE(error.find("is not in the project"), std::string::npos) << error;
    f.dir.write("scripts/notes.txt", "x\n");
    wanted.file = "scripts/notes.txt";
    wanted.line = 1;
    EXPECT_FALSE(breakpoints.set(f.roots, wanted, error));
    EXPECT_NE(error.find("not a Lua script"), std::string::npos) << error;
    wanted.file = "scripts/Player.lua";
    wanted.line = 5;
    wanted.condition = "dt >";
    EXPECT_FALSE(breakpoints.set(f.roots, wanted, error));
    EXPECT_NE(error.find("condition: not a Lua expression"), std::string::npos) << error;

    breakpoints.clear();
    breakpoints.apply(f.roots);
    EXPECT_TRUE(LuaBreakpoints::list().empty());
}

TEST(ScriptBreakpoints, ChunkNamesFollowTheLuaRoot) {
    Fixture f;
    EXPECT_EQ(ScriptBreakpoints::chunkNames(f.roots, "scripts/Player.lua"), (std::vector<std::string>{"@scripts/Player.lua"}));
    ScriptBreakpoints::Roots underLua = f.roots;
    underLua.lua = f.dir.path() / "scripts";
    EXPECT_EQ(ScriptBreakpoints::chunkNames(underLua, "scripts/Player.lua"),
              (std::vector<std::string>{"@Player.lua", "@scripts/Player.lua"}));
    EXPECT_EQ(ScriptBreakpoints::normalizeFile(f.roots, (f.dir.path() / "scripts" / "Player.lua").string()), "scripts/Player.lua");
    EXPECT_EQ(ScriptBreakpoints::normalizeFile(f.roots, "./scripts/../scripts/Player.lua"), "scripts/Player.lua");
}

TEST(ScriptBreakpoints, ToggleAddsThenRemoves) {
    Fixture f;
    ScriptBreakpoints breakpoints;
    std::string error;
    ASSERT_TRUE(breakpoints.toggle(f.roots, "scripts/Player.lua", 3, error)) << error;
    EXPECT_NE(breakpoints.find("scripts/Player.lua", 3), nullptr);
    ASSERT_TRUE(breakpoints.toggle(f.roots, "scripts/Player.lua", 3, error)) << error;
    EXPECT_EQ(breakpoints.find("scripts/Player.lua", 3), nullptr);
    EXPECT_FALSE(breakpoints.toggle(f.roots, "scripts/Player.lua", 7, error));
    EXPECT_NE(error.find("nearest line with code is"), std::string::npos) << error;
    breakpoints.apply(f.roots);
}

TEST(ScriptBreakpoints, AFileThatChangedLeavesItUnverified) {
    Fixture f;
    ScriptBreakpoints breakpoints;
    std::string error;
    ScriptBreakpoint wanted;
    wanted.file = "scripts/Player.lua";
    wanted.line = 5;
    ScriptBreakpoint stored;
    ASSERT_TRUE(breakpoints.set(f.roots, wanted, error, &stored)) << error;
    f.dir.write("scripts/Player.lua", "return {}\n");
    EXPECT_FALSE(breakpoints.verified(f.roots, stored));
    breakpoints.clear();
    breakpoints.apply(f.roots);
}

// R27: per user, in .jasperengine/user/workspace.yaml, read back; none writes no key
TEST(ScriptBreakpoints, WorkspaceRoundTrip) {
    std::vector<ScriptBreakpoint> list(2);
    list[0].file = "scripts/Player.lua";
    list[0].line = 5;
    list[0].condition = "self.x > 2";
    list[0].hitCount = 3;
    list[1].file = "scripts/Player.lua";
    list[1].line = 8;
    list[1].logMessage = "x {self.x}";
    list[1].enabled = false;
    const YAML::Node node = ScriptBreakpoints::encode(list);
    EXPECT_FALSE(node[0]["enabled"]) << "enabled is the default";
    EXPECT_FALSE(node[0]["logMessage"]);
    const std::vector<ScriptBreakpoint> read = ScriptBreakpoints::decode(YAML::Load(YAML::Dump(node)));
    ASSERT_EQ(read.size(), 2u);
    EXPECT_EQ(read[0].condition, "self.x > 2");
    EXPECT_EQ(read[0].hitCount, 3);
    EXPECT_TRUE(read[0].enabled);
    EXPECT_EQ(read[1].logMessage, "x {self.x}");
    EXPECT_FALSE(read[1].enabled);

    jasperengine::test::TempDir dir;
    std::filesystem::create_directories(Workspace::getUserDirectory(dir.path()));
    {
        std::ofstream file(Workspace::getUserDirectory(dir.path()) / "workspace.yaml");
        file << "selectedScene: 1\nbreakpoints:\n" << YAML::Dump(node) << "\n";
    }
    Workspace workspace;
    workspace.load(dir.path());
    ASSERT_EQ(workspace.getBreakpoints().size(), 2u);
    EXPECT_EQ(workspace.getBreakpoints()[1].line, 8);
    {
        std::ofstream file(Workspace::getUserDirectory(dir.path()) / "workspace.yaml");
        file << "selectedScene: 1\n";
    }
    workspace.load(dir.path());
    EXPECT_TRUE(workspace.getBreakpoints().empty());
}

}  // namespace ScriptBreakpointsTest_cpp
