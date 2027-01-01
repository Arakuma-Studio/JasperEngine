// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// W-TEXTURE-SIZE of animation data: a Vertex Animation or a skin whose texture is larger than many
// phones and browsers take stands still or is missing there, so the build that ships it says so.

#include <gtest/gtest.h>

#include "Project.h"

#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <string>
#include <vector>

namespace DeviceTextureLimitsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

namespace {

    std::string vat(int width, int height) {
        return "{\"format\": \"jasperengine.vat\", \"version\": 1, \"layout\": {\"width\": " + std::to_string(width) + ", \"height\": " + std::to_string(height) + "}}";
    }

    std::string skinned(int joints) {
        std::string list;
        for (int i = 0; i < joints; i++) list += (i ? "," : "") + std::to_string(i);
        return "{\"asset\":{\"version\":\"2.0\"},\"skins\":[{\"joints\":[0]},{\"joints\":[" + list + "]}]}";
    }

    std::string glb(std::string json) {
        while (json.size() % 4) json += ' ';
        const auto word = [](uint32_t value) {
            return std::string{(char)value, (char)(value >> 8), (char)(value >> 16), (char)(value >> 24)};
        };
        return "glTF" + word(2) + word((uint32_t)json.size() + 20) + word((uint32_t)json.size()) + "JSON" + json;
    }

}

TEST(DeviceTextureLimits, ABuildForPhonesOrBrowsersNamesTheAnimationsTheyCannotTake) {
    TestTempDir dir("animation-textures");
    TestTempDir::write(dir / "assets/vat/crowd.vat", vat(256, 6000));
    TestTempDir::write(dir / "assets/vat/fits.vat", vat(256, 4096));
    TestTempDir::write(dir / "assets/je-cooked/models/0a1b.glb", glb(skinned(5000)));
    TestTempDir::write(dir / "assets/je-cooked/models/2c3d.glb", glb(skinned(4096)));
    TestTempDir::write(dir / "assets/models/raw.gltf", skinned(4097));
    TestTempDir::write(dir / "assets/models/tool.GLB", glb(skinned(4098)));
    TestTempDir::write(dir / "assets/models/broken.glb", "glTF");
    Project project;
    const auto warnings = [&](BuildPlatform platform) {
        return ExporterTestAccess::animationTextureWarnings(&project, platform, dir / "assets",
                                                            {{"assets/je-cooked/models/0a1b.glb", {"models/crowd.fbx", 1}}});
    };

    for (const BuildPlatform platform : {BuildPlatform::Android, BuildPlatform::Web}) {
        const std::vector<BuildWarning> found = warnings(platform);
        ASSERT_EQ(found.size(), 2u);
        EXPECT_EQ(found[0].code, "W-TEXTURE-SIZE");
        EXPECT_NE(found[0].message.find("rest pose: vat/crowd.vat (256 x 6000). Bake them again"), std::string::npos) << found[0].message;
        EXPECT_EQ(found[1].code, "W-TEXTURE-SIZE");
        EXPECT_NE(found[1].message.find("a row: models/crowd.fbx (5000 joints), models/raw.gltf (4097 joints), models/tool.GLB (4098 joints). Give"), std::string::npos) << found[1].message;
    }
    // their graphics hold textures of 8192 and more
    EXPECT_TRUE(warnings(BuildPlatform::Windows).empty());
    EXPECT_TRUE(warnings(BuildPlatform::IOS).empty());
}

}  // namespace DeviceTextureLimitsTest_cpp
