// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// W-LUA-FILE-LOST: the lines of a script that write a file by a plain path with Lua's io, and what
// must not warn: a read, a comment, a string, a path the script computes.

#include <gtest/gtest.h>

#include "ShippingTypes.h"
#include "export/LuaFileWrites.h"
#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <set>
#include <string>
#include <vector>

namespace LuaFileWritesTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

TEST(LuaFileWrites, AWriteToAPlainPathIsFoundWithItsLine) {
    EXPECT_EQ(findLuaFileWrites("local f = io.open(\"save.txt\", \"w\")\n"
                                "f:write(1)\n"
                                "io . open ( 'saves/' .. slot, 'a+b' )\n"
                                "io.output(\"log.txt\")\n"
                                "io.open(\"data://x\", \"r+\")\n"),
              (std::vector<LuaFileWrite>{{1, "save.txt"}, {3, "saves/"}, {4, "log.txt"}, {5, "data://x"}}));
}

TEST(LuaFileWrites, ReadsCommentsStringsAndComputedPathsDoNotCount) {
    EXPECT_TRUE(findLuaFileWrites("io.open(\"levels.txt\")\n"
                                  "io.open(\"levels.txt\", \"rb\")\n"
                                  "-- io.open(\"save.txt\", \"w\")\n"
                                  "--[==[\nio.open(\"save.txt\", \"w\") ]]\n]==]\n"
                                  "print('\\'io.open(\"save.txt\", \"w\")')\n"
                                  "local help = [[ io.open(\"save.txt\", \"w\") ]]\n"
                                  "io.open(FileData.getSystemPath(\"data://save.txt\"), \"w\")\n"
                                  "studio.open(\"door\", \"wa\")\n"
                                  "io.output()\n").empty());
}

TEST(LuaFileWrites, OnlyAnExportThatCanLoseTheFileWarns) {
    const TestTempDir dir("lua-file-writes");
    auto warned = [&](ExportMode mode, BuildPlatform platform, const std::set<ShaderBackend>& backends = {}) {
        const std::vector<BuildWarning> warnings =
            ExporterTestAccess::luaFileWriteWarnings(dir.path(), "io.open(\"save.txt\", \"w\")\n", mode, platform, backends);
        return warnings.size() == 1 && warnings[0].code == "W-LUA-FILE-LOST" && warnings[0].message.find("save.lua:1 (\"save.txt\")") != std::string::npos;
    };
    for (const BuildPlatform platform : {BuildPlatform::Web, BuildPlatform::Android, BuildPlatform::IOS})
        EXPECT_TRUE(warned(ExportMode::Player, platform)) << buildPlatformName(platform);
    for (const BuildPlatform platform : {BuildPlatform::Windows, BuildPlatform::Linux, BuildPlatform::MacOS})
        EXPECT_FALSE(warned(ExportMode::Player, platform)) << buildPlatformName(platform) << " keeps the file";
    EXPECT_TRUE(warned(ExportMode::Web, BuildPlatform::Web));
    EXPECT_FALSE(warned(ExportMode::Desktop, hostBuildPlatform()));
    // a source export is every platform's its shaders are for
    EXPECT_TRUE(warned(ExportMode::SourceCode, hostBuildPlatform()));
    EXPECT_TRUE(warned(ExportMode::SourceCode, hostBuildPlatform(), {ShaderBackend::GLCore, ShaderBackend::MetalIOS}));
    EXPECT_FALSE(warned(ExportMode::SourceCode, hostBuildPlatform(), {ShaderBackend::GLCore, ShaderBackend::D3D11, ShaderBackend::MetalMacOS}));
}

// "sesión.txt" in a script saved as Latin-1: the warning goes into the build report, which is JSON
TEST(LuaFileWrites, APathThatIsNoUtf8IsRepairedInTheWarning) {
    const TestTempDir dir("lua-file-writes");
    const std::vector<BuildWarning> warnings =
        ExporterTestAccess::luaFileWriteWarnings(dir.path(), "io.open(\"sesi\xF3n.txt\", \"w\")\n", ExportMode::Web, BuildPlatform::Web);
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_NE(warnings[0].message.find("(\"sesi\xEF\xBF\xBDn.txt\")"), std::string::npos) << warnings[0].message;
}

}
