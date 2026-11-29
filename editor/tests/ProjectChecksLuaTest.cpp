// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Lua warnings of check --lua and check_script (ProjectChecks::luaScriptWarnings): #383's
// Quaternion(x, y, z, RotationOrder.*), which LuaBridge takes as Quaternion(w, x, y, z), is named
// with its fix, Quaternion.euler; what is not that call is left alone.

#include "util/ProjectChecks.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace ProjectChecksLuaTest_cpp {

using namespace jasperengine;
using jasperengine::editor::ProjectChecks;

TEST(ProjectChecksLua, QuaternionWithARotationOrderIsAWarning) {
    const std::string code =
        "local M = {}\n"
        "function M:init()\n"
        "    self.a = Quaternion(10, math.rad(45), f(1, 2), RotationOrder.YXZ)\n"
        "    self.b = Quaternion( 1, 2, 3,\n"
        "        RotationOrder . ZXY )\n"
        "end\n"
        "return M\n";
    const std::vector<ProjectChecks::Finding> warnings = ProjectChecks::luaScriptWarnings(code, "scripts/a.lua");
    ASSERT_EQ(warnings.size(), 2u);
    EXPECT_EQ(warnings[0].severity, "warning");
    EXPECT_EQ(warnings[0].line, 3);
    EXPECT_EQ(warnings[0].path, "scripts/a.lua");
    EXPECT_NE(warnings[0].message.find("is Quaternion(w, x, y, z)"), std::string::npos) << warnings[0].message;
    EXPECT_EQ(warnings[0].suggestion, "Quaternion.euler(x, y, z, RotationOrder.YXZ)");
    EXPECT_EQ(warnings[1].line, 4);
    EXPECT_EQ(warnings[1].suggestion, "Quaternion.euler(x, y, z, RotationOrder.ZXY)");

    // checkLuaScript carries them once the script parses (no state: syntax only)
    const ProjectChecks::LuaScriptCheck check = ProjectChecks::checkLuaScript(code, "scripts/a.lua", nullptr);
    EXPECT_TRUE(check.findings.empty());
    EXPECT_EQ(check.warnings.size(), 2u);
}

TEST(ProjectChecksLua, OtherQuaternionCallsAreLeftAlone) {
    const std::string code =
        "local a = Quaternion.euler(10, 45, 0, RotationOrder.YXZ)\n"   // the factory
        "local b = Quaternion(1, 0, 0, 0)\n"                              // w, x, y, z
        "local c = Quaternion(10, 45, 0)\n"                               // Euler, default order
        "local d = MyQuaternion(1, 2, 3, RotationOrder.YXZ)\n"            // another function
        "local e = q:Quaternion(1, 2, 3, RotationOrder.YXZ)\n"            // a method
        "-- Quaternion(1, 2, 3, RotationOrder.YXZ) in a comment\n"
        "local f = \"Quaternion(1, 2, 3, RotationOrder.YXZ)\"\n"
        "local g = Quaternion(1, 2, {3, RotationOrder.YXZ})\n";           // three arguments
    EXPECT_TRUE(ProjectChecks::luaScriptWarnings(code, "b.lua").empty());
}

}  // namespace ProjectChecksLuaTest_cpp
