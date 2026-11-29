// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The shader compiler's log as check_shader and hot reload report it (#98): a call to a function
// of an engine include the shader did not include names the include to add.

#include "util/ProjectChecks.h"

#include <gtest/gtest.h>

#include <string>

namespace ProjectChecksShaderLogTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

TEST(ProjectChecksShaderLog, MissingIncludeNamesTheInclude){
    const nlohmann::json errors = ProjectChecks::parseShaderLog(
        "ERROR: shaders/toonish.frag:41: 'decodeNormalMap' : no matching overloaded function found\n"
        "ERROR: shaders/toonish.frag:52: 'undefinedThing' : undeclared identifier\n");
    ASSERT_EQ(errors.size(), 2u);
    const std::string first = errors[0].value("message", std::string());
    EXPECT_NE(first.find("no matching overloaded function found"), std::string::npos) << first;
    EXPECT_NE(first.find("#include \"includes/normal_map.glsl\""), std::string::npos) << first;
    EXPECT_EQ(errors[0].value("line", 0), 41);
    // a name no include defines keeps the compiler's text alone
    EXPECT_EQ(errors[1].value("message", std::string()), "'undefinedThing' : undeclared identifier");
}

}  // namespace ProjectChecksShaderLogTest_cpp
