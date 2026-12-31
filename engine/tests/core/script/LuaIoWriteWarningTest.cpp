// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Lua's own io.open and io.output write outside data://, which the web forgets and phones refuse:
// the editor's Play warns once a run, at the script's line; the functions work as the library's.

#include "script/LuaBinding.h"
#include "LogCapture.h"
#include "TestSystem.h"
#include "support/TestTempDir.h"

#include "lua.hpp"

#include <gtest/gtest.h>

#include <string>

namespace LuaIoWriteWarningTest_cpp {

using namespace jasperengine;

namespace {

    class LuaIoWriteWarning : public ::testing::Test {
    protected:
        test::TestTempDir dir{"lua-io-writes"};
        test::LogCapture log;

        void SetUp() override {
            test::TestSystem::get().setUserDataPath((dir / "data").string());
            test::TestTempDir::write(dir / "data/kept.txt", "kept");
            test::TestSystem::get().editorPlay = true;
            LuaBinding::recreateLuaState();
        }
        void TearDown() override {
            test::TestSystem::get().editorPlay = false;
            test::TestSystem::get().setUserDataPath("");
            LuaBinding::recreateLuaState();
        }
        // "" or the error; FOLDER is the test's own
        std::string run(const std::string& code) {
            lua_State* L = LuaBinding::getLuaState();
            const std::string text = "local FOLDER = '" + dir.path().generic_string() + "'\n" + code;
            std::string error;
            if (luaL_loadbuffer(L, text.data(), text.size(), "=save.lua") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK)
                error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error)";
            lua_settop(L, 0);
            return error;
        }
        size_t warned() { return log.count(D_LOG_WARN, "writes outside data://"); }
    };

}

TEST_F(LuaIoWriteWarning, TheFirstWriteOutsideDataWarnsWithItsLine) {
    EXPECT_EQ(run("local f = io.open(FOLDER .. '/save.txt', 'w'); f:write('1'); f:close()\n"
                  "f = io.open(FOLDER .. '/save.txt', 'a'); f:write('2'); f:close()\n"
                  "f = io.open(FOLDER .. '/save.txt'); assert(f:read('a') == '12', 'the file is written'); f:close()\n"), "");
    EXPECT_EQ(warned(), 1u) << "once a run";
    EXPECT_EQ(log.count(D_LOG_WARN, "save.lua:2: io.open("), 1u);
    LuaBinding::recreateLuaState();
    EXPECT_EQ(run("io.output(FOLDER .. '/log.txt'); io.write('x'); io.close(); io.output(io.stdout)"), "");
    EXPECT_EQ(warned(), 2u) << "the next run warns again";
}

TEST_F(LuaIoWriteWarning, ReadsAndWritesInDataDoNotWarn) {
    EXPECT_EQ(run("local path = FileData.getSystemPath('data://kept.txt')\n"
                  "local f = io.open(path, 'a'); f:write('!'); f:close()\n"
                  "f = io.open(path); assert(f:read('a') == 'kept!'); f:close()\n"
                  "assert(io.open(FOLDER .. '/none.txt') == nil)\n"
                  "assert(io.output() == io.stdout)\n"), "");
    EXPECT_EQ(warned(), 0u);
    test::TestSystem::get().editorPlay = false;
    EXPECT_EQ(run("io.open(FOLDER .. '/save.txt', 'w'):close()"), "");
    EXPECT_EQ(warned(), 0u) << "an exported desktop game keeps the file";
}

// "sesión.txt" in a script saved as Latin-1. On Windows such a path cannot be converted, which threw out of io.open
TEST_F(LuaIoWriteWarning, APathThatIsNoUtf8OpensAsBeforeWithoutAWarning) {
    const std::string error = run("local f, why = io.open(FOLDER .. '/sesi\xF3n.txt', 'w'); if f then f:write('1'); f:close() end\n"
                                  "assert(f or type(why) == 'string')\n");
    EXPECT_EQ(error, "");
    EXPECT_EQ(warned(), 0u);
}

TEST_F(LuaIoWriteWarning, ErrorsStillNameTheScriptsLine) {
    EXPECT_EQ(run("io.open(FOLDER .. '/save.txt', 'what')"), "save.lua:2: bad argument #2 to 'open' (invalid mode)");
}

}
