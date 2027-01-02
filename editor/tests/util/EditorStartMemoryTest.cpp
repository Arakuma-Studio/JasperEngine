// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What the editor keeps in memory for as long as it runs: the Lua API is not kept parsed, the agent
// documents are not copied, and an icon that is not drawn is not decoded

#include "mcp/McpRegistry.h"
#include "mcp/tools/McpTools.h"
#include "pool/TextureDataPool.h"
#include "support/JobsTestUtil.h"
#include "util/EmbeddedIcon.h"
#include "util/LuaApiData.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(__linux__) && defined(__GLIBC__)
    #include <malloc.h>
#endif

// ProjectWindow.cpp's
extern unsigned char folder_icon_png[];
extern unsigned int folder_icon_png_len;

namespace EditorStartMemoryTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

#if defined(__linux__) && defined(__GLIBC__) && !JE_TEST_SANITIZED
namespace {

    // The bytes allocated now, in the heap and in mappings of their own
    int64_t allocatedBytes(){
        const struct mallinfo2 info = mallinfo2();
        return static_cast<int64_t>(info.uordblks + info.hblkhd);
    }

    [[noreturn]] void endChild(){
        std::fflush(nullptr);
        std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
    }

    void useTheLuaApi(){
        const int64_t before = allocatedBytes();
        EXPECT_GT(LuaApiData::jsonText().size(), 100000u);
        EXPECT_TRUE(LuaApiData::findClass("GameObject").is_object());
        EXPECT_LT(allocatedBytes() - before, 2 << 20);
        endChild();
    }

    void registerTheAgentDocuments(){
        const int64_t before = allocatedBytes();
        mcp::McpRegistry registry;
        mcp::registerDocsTools(registry);
        // the resources' names and titles, and the Lua API reference joined once
        EXPECT_LT(allocatedBytes() - before, 4 << 20);
        endChild();
    }

}

// What is kept is kept from its first use on, and another test may have been that: these two run in a
// process of their own (a threadsafe death test re-runs only this test)
TEST(EditorStartMemory, TheLuaApiIsNotKeptParsed){
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(useTheLuaApi(), ::testing::ExitedWithCode(0), "");
}

TEST(EditorStartMemory, TheAgentDocumentsAreNotCopied){
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(registerTheAgentDocuments(), ::testing::ExitedWithCode(0), "");
}
#endif

// The sections are views of the document: together with what comes before them they are all of it
TEST(EditorStartMemory, TheSectionsAreTheWholeDocument){
    mcp::McpRegistry registry;
    mcp::registerDocsTools(registry);
    const std::string main = "jasper://docs/lua-api-reference";
    std::string text;
    int sections = 0;
    for (const mcp::ResourceDef& resource : registry.resources()) {
        if (resource.uri != main && resource.uri.rfind(main + "/", 0) != 0) continue;
        const mcp::ResourceResult read = resource.read(resource.uri);
        ASSERT_TRUE(read.ok) << resource.uri;
        ASSERT_EQ(read.contents.size(), 1u) << resource.uri;
        const std::string& part = read.contents[0].text;
        if (resource.uri == main) {
            text = part.substr(0, part.find("\n## Sections\n"));
        } else {
            sections++;
            text += part;
        }
    }
    EXPECT_GT(sections, 10);
    EXPECT_TRUE(text == LuaApiData::markdown()) << text.size() << " of " << LuaApiData::markdown().size() << " bytes";
}

TEST(EditorStartMemory, AnIconIsDecodedWhenItIsDrawn){
    EmbeddedIcon icon;
    icon.set("test:start_memory_icon", folder_icon_png, folder_icon_png_len);
    EXPECT_EQ(TextureDataPool::get("test:start_memory_icon"), nullptr);
}

}  // namespace EditorStartMemoryTest_cpp
