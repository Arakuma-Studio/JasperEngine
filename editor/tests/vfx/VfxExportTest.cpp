// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// VFX R105, AC53: what an export ships of a .vfx. The reference slash (tools/fixtures/vfx) has a
// `preview`; with a `library` entry added, the shipped text has neither and keeps everything else as
// the document reads it. Its bake files are its siblings named after its stem.

#include "vfx/VfxCodec.h"
#include "vfx/VfxDocument.h"
#include "vfx/VfxExport.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace VfxExportTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

std::string readFixture(const char* name) {
    std::ifstream file(std::filesystem::path(JASPER_TEST_REPO_DIR) / "tools" / "fixtures" / "vfx" / name, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

TEST(VfxExport, ShipsNoPreviewOrLibrary) {
    const std::string fixture = readFixture("reference_slash.vfx");
    ASSERT_FALSE(fixture.empty());
    vfx::Json root = vfx::Json::parse(fixture);
    ASSERT_TRUE(root.contains("preview")) << "the fixture has a preview to strip";
    root["library"] = {{"id", "slash/test"}, {"name", {{"en", "Test"}}}, {"tags", vfx::Json::array({"slash"})}};
    const std::string withLibrary = vfx::VfxCodec::canonicalText(root) + "\n";

    std::string shipped;
    ASSERT_TRUE(vfxedit::strippedForExport(withLibrary, shipped));
    const vfx::Json out = vfx::Json::parse(shipped);
    EXPECT_FALSE(out.contains("preview")) << shipped;
    EXPECT_FALSE(out.contains("library")) << shipped;

    // the rest is the document as it reads
    vfx::VfxDocument before;
    vfx::VfxDocument after;
    std::vector<vfx::Issue> issues;
    ASSERT_TRUE(vfx::VfxCodec::read(withLibrary, before, issues));
    ASSERT_TRUE(vfx::VfxCodec::read(shipped, after, issues));
    vfx::Json expected = vfx::VfxCodec::toJson(before);
    expected.erase("preview");
    expected.erase("library");
    EXPECT_EQ(vfx::VfxCodec::canonicalText(vfx::VfxCodec::toJson(after)), vfx::VfxCodec::canonicalText(expected));

    // a text that does not read ships as it is
    std::string untouched = "kept";
    EXPECT_FALSE(vfxedit::strippedForExport("{not json", untouched));
    EXPECT_EQ(untouched, "kept");
}

TEST(VfxExport, BakeFilesAreNamedAfterTheEffect) {
    EXPECT_EQ(vfxedit::bakeFileNames("Effects/slash.vfx"), (std::vector<std::string>{"slash.vfxbake.png", "slash.vfxbake.json"}));
}

}  // namespace VfxExportTest_cpp
