// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// ProjectChecks::checkLuaScript, what `check --lua` and check_script report for a Lua script: a
// property named like a method of the script hides it (#402).

#include "util/ProjectChecks.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

namespace ProjectChecksLuaTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    ProjectChecks::LuaScriptCheck check(const std::string& code) {
        lua_State* L = ProjectChecks::newIsolatedLuaState(std::filesystem::path(), ProjectChecks::engineLuaGlobals());
        ProjectChecks::LuaScriptCheck result = ProjectChecks::checkLuaScript(code, "scripts/HCar.lua", L);
        ProjectChecks::closeIsolatedLuaState(L);
        return result;
    }

}

TEST(ProjectChecksLua, WarnsWhenAPropertyHidesAMethod) {
    const ProjectChecks::LuaScriptCheck result = check(
        "local Base = {}\n"
        "function Base:stunts() return 0 end\n"
        "local HCar = setmetatable({\n"
        "    properties = { { name = 'speed', type = 'number', default = 4 }, { name = 'stunts', type = 'integer' },\n"
        "                   { name = 'grip', type = 'number' } },\n"
        "}, { __index = Base })\n"
        "function HCar:init() end\n"
        "function HCar:speed()\n"
        "    return self.speed * 2\n"
        "end\n"
        "HCar.grip = 0.5\n"
        "return HCar\n");
    EXPECT_TRUE(result.findings.empty()) << "a warning, not an error: the script still loads";
    ASSERT_EQ(result.properties.size(), 3u);
    ASSERT_EQ(result.warnings.size(), 2u);
    const ProjectChecks::Finding* speed = nullptr;
    const ProjectChecks::Finding* stunts = nullptr;
    for (const ProjectChecks::Finding& warning : result.warnings) {
        EXPECT_EQ(warning.severity, "warning");
        EXPECT_EQ(warning.path, "scripts/HCar.lua");
        if (warning.message.find("property 'speed' hides the method 'speed'") != std::string::npos) speed = &warning;
        if (warning.message.find("property 'stunts' hides the method 'stunts'") != std::string::npos) stunts = &warning;
    }
    ASSERT_NE(speed, nullptr) << result.warnings[0].message;
    EXPECT_EQ(speed->line, 8) << "the method's line";
    // one the class inherits through __index
    ASSERT_NE(stunts, nullptr) << result.warnings[1].message;
    EXPECT_EQ(stunts->line, 2);
}

TEST(ProjectChecksLua, NoWarningWithoutACollision) {
    const ProjectChecks::LuaScriptCheck result = check(
        "local HCar = { properties = { { name = 'speed', type = 'number', default = 4 } } }\n"
        "function HCar:vx() return self.speed end\n"
        "return HCar\n");
    EXPECT_TRUE(result.findings.empty());
    EXPECT_TRUE(result.warnings.empty());
}

}  // namespace ProjectChecksLuaTest_cpp
