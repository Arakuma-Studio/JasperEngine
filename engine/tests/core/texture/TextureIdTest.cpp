// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A texture's id names its pool entry: a file with the alpha border fix is another entry than
// the same file without it, and a texture with no file has no id at all (Doriax 454d43ae5). A float
// image read as the file's values is another entry than the display-encoded one (#1466).

#include "Engine.h"
#include "pool/TextureDataPool.h"
#include "render/SystemRender.h"
#include "texture/CookedTextures.h"
#include "texture/Ktx2.h"
#include "texture/Texture.h"
#include "texture/TexturePrepare.h"

#include "LogCapture.h"
#include "TestPack.h"

#include <gtest/gtest.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace TextureIdTest_cpp {

using namespace jasperengine;

namespace {

    // a 4x4 Radiance image of one colour: red 0.25 (16 / 256 * 4), green 2, blue 0
    std::string idTestHdr() {
        std::string bytes = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 4\n";
        for (int i = 0; i < 16; i++) bytes += std::string("\x10\x80\x00\x82", 4);
        return bytes;
    }

    // a cooked RGBA16F file whose texels are all `value`
    std::string idTestCook(float value) {
        std::vector<uint16_t> texels(4 * 4 * 4, floatToHalf(value));
        Ktx2::WriteDesc desc;
        desc.format = GpuTextureFormat::RGBA16F;
        desc.width = desc.height = 4;
        desc.levels = {std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(texels.data()), texels.size() * 2)};
        std::vector<uint8_t> out;
        std::string error;
        EXPECT_TRUE(Ktx2::write(desc, out, error)) << error;
        return std::string(out.begin(), out.end());
    }

    // the first texel's red, as the pool holds it
    float idTestRed(Texture& texture) {
        const TextureLoadResult result = texture.load();
        // float pixels are GPU levels, never the 8-bit getData()
        if (!result || !result.data || result.data->at(0).getLevels().empty()) return -1.0f;
        EXPECT_EQ(result.data->at(0).getGpuFormat(), GpuTextureFormat::RGBA16F);
        uint16_t half;
        std::memcpy(&half, result.data->at(0).getLevels()[0].data, 2);
        return halfToFloat(half);
    }

    struct IdTestSync {
        bool async = Engine::isAsyncLoading();
        bool hadOverride = SystemRender::hasTextureFormatSupportOverride();
        TextureFormatSupport original = SystemRender::getTextureFormatSupport();
        IdTestSync() {
            // with no device started none is supported, and a cooked float image loads as RGBA8
            TextureFormatSupport support = original;
            support.set(GpuTextureFormat::RGBA16F, true);
            SystemRender::setTextureFormatSupportOverride(&support);
            Engine::setAsyncLoading(false);
            CookedTextures::setProvider(nullptr, CookedTextures::defaultFamily());
            CookedTextures::reset();
        }
        ~IdTestSync() {
            Engine::setAsyncLoading(async);
            CookedTextures::reset();
            SystemRender::setTextureFormatSupportOverride(hadOverride ? &original : nullptr);
        }
    };

}

TEST(TextureId, EmptyPathWithAlphaBorderHasNoId) {
    Texture texture;
    texture.setAlphaBorder(TextureAlphaBorder::FIX);
    texture.setPath("");
    EXPECT_EQ(texture.getId(), "");
    texture.setAlphaBorderAuto(true);
    texture.setAlphaBorder(TextureAlphaBorder::AUTO);
    EXPECT_EQ(texture.getId(), "");
}

TEST(TextureId, PathWithAlphaBorderKeepsItsSuffix) {
    Texture texture;
    texture.setPath("sprites/ship.png");
    EXPECT_EQ(texture.getId(), "sprites/ship.png");
    texture.setAlphaBorder(TextureAlphaBorder::FIX);
    EXPECT_EQ(texture.getId(), "sprites/ship.png|alphaborder");
    EXPECT_EQ(texture.getPath(0), "sprites/ship.png");
}

// the slot's word on a .hdr or .exr: another pool entry, never another path or another reference
TEST(TextureId, FileValuesNameAnotherEntryOfAFloatImage) {
    for (const char* path : {"sky/noon.hdr", "data/position.EXR"}) {
        Texture texture(path);
        const Texture reference = texture;
        texture.setFileValues(true);
        EXPECT_EQ(texture.getId(), std::string(path) + "?fileValues");
        EXPECT_EQ(texture.getPath(), path);
        EXPECT_TRUE(texture == reference) << "the same reference";
        const Texture copy = texture;
        EXPECT_EQ(copy.getId(), texture.getId());
        texture.setPath("sky/dusk.hdr");
        EXPECT_EQ(texture.getId(), "sky/dusk.hdr?fileValues");
        EXPECT_FALSE(texture == copy);
        texture.setFileValues(false);
        EXPECT_EQ(texture.getId(), "sky/dusk.hdr");
    }
    Texture png("masks/noise.png");
    png.setFileValues(true);
    EXPECT_EQ(png.getId(), "masks/noise.png") << "an 8-bit image has one version";
    Texture cube;
    cube.setCubeMap("sky/cross.hdr");
    cube.setFileValues(true);
    EXPECT_EQ(cube.getId(), "cube|sky/cross.hdr?fileValues");
    // what a path says is never the version
    EXPECT_EQ(Texture("sky/noon.hdr?fileValues").getId(), "sky/noon.hdr");
}

TEST(TextureId, FileValuesLoadWhatTheFileHas) {
    IdTestSync sync;
    testsupport::ScopedContentPack pack(testsupport::ScopedContentPack::Files{{"assets/idtest/flat.hdr", idTestHdr()}});
    Texture encoded("idtest/flat.hdr"), values("idtest/flat.hdr");
    values.setFileValues(true);
    // 0x10 / 256 * 2^2 = 0.25; encoded 0.25^(1/2.2)
    EXPECT_NEAR(idTestRed(encoded), 0.5325f, 0.002f);
    EXPECT_NEAR(idTestRed(values), 0.25f, 0.0005f);
    EXPECT_NE(encoded.getData().getFlags() & TEXTURE_FLAG_DISPLAY_ENCODED, 0u);
    EXPECT_EQ(values.getData().getFlags() & TEXTURE_FLAG_DISPLAY_ENCODED, 0u);
    encoded.destroy();
    EXPECT_NEAR(idTestRed(values), 0.25f, 0.0005f) << "unloading one version leaves the other";
}

// A build: each version is an entry of the cooked index. With one of them alone, that one shows, and
// the log says so as it loads, once: every kind of object that draws it loads it the same way
TEST(TextureId, ABuildsVersionsOfAFloatImage) {
    IdTestSync sync;
    const std::string dir = "assets/je-cooked/" + CookedTextures::defaultFamily() + "/";
    auto entry = [](const char* file, const char* flags) {
        return std::string("{\"file\": \"") + file + "\", \"width\": 4, \"height\": 4, \"format\": \"RGBA16F\", \"flags\": [" + flags + "]}";
    };
    const std::string encodedEntry = entry("e.ktx2", "\"displayEncoded\""), valuesEntry = entry("v.ktx2", "");
    const struct { const char* what; std::string textures; float encoded, values; size_t tooLight, tooDark; } cases[] = {
        {"both", "\"b/both.hdr\": " + encodedEntry + ", \"b/both.hdr?fileValues\": " + valuesEntry, 0.5f, 0.25f, 0, 0},
        {"encoded", "\"b/encoded.hdr\": " + encodedEntry, 0.5f, 0.5f, 1, 0},
        {"values", "\"b/values.hdr?fileValues\": " + valuesEntry, 0.25f, 0.25f, 0, 1},
    };
    for (const auto& c : cases) {
        testsupport::ScopedContentPack pack(testsupport::ScopedContentPack::Files{
            {dir + "index.json", "{\"textures\": {" + c.textures + "}}"}, {dir + "e.ktx2", idTestCook(0.5f)}, {dir + "v.ktx2", idTestCook(0.25f)}});
        const std::string path = std::string("b/") + c.what + ".hdr";
        Texture encoded(path), values(path);
        values.setFileValues(true);
        EXPECT_NEAR(idTestRed(encoded), c.encoded, 0.001f) << c.what;
        EXPECT_NEAR(idTestRed(values), c.values, 0.001f) << c.what;
        values.destroy();
        EXPECT_NEAR(idTestRed(values), c.values, 0.001f) << c.what << ", loaded again";
        const jasperengine::test::LogCapture log = jasperengine::test::LogCapture::sinceTestStart();
        EXPECT_EQ(log.count(D_LOG_WARN, path + ": a shader's linear slot reads its file values"), c.tooLight) << c.what;
        EXPECT_EQ(log.count(D_LOG_WARN, path + ": the build has only its file values"), c.tooDark) << c.what;
    }
}

// An Android build with the ETC2 fallback: a lookup before the view exists (a script's init) must not decide
// that the device has no ASTC, nor leave its caller without an image
TEST(TextureId, AndroidChoosesItsTextureSetOnceTheDeviceIsKnown) {
    IdTestSync sync;
    // (the GPU suites of this process leave their view loaded)
    struct WithoutView {
        const bool loaded = Engine::isViewLoaded();
        WithoutView() {
            if (!loaded) return;
            Engine::systemViewDestroyed();
            TextureDataPool::cancelShutdown();      // a start before the first view loads textures
        }
        ~WithoutView() {
            if (!loaded) return;
            Engine::systemViewLoaded();
            Engine::systemViewChanged();
        }
    } withoutView;
    // one ASTC block of a single colour (a void extent), and an ETC1 block of a grey
    const std::string astcRed("\xFC\xFD\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x00\x00\x00\x00\xFF\xFF", 16);
    const std::string etcGrey("\x88\x88\x88\x00\x00\x00\x00\x00", 8);
    auto cook = [](GpuTextureFormat format, const std::string& block) {
        Ktx2::WriteDesc desc;
        desc.format = format;
        desc.width = desc.height = 4;
        desc.levels = {std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(block.data()), block.size())};
        std::vector<uint8_t> out;
        std::string error;
        EXPECT_TRUE(Ktx2::write(desc, out, error)) << error;
        return std::string(out.begin(), out.end());
    };
    auto index = [](const char* format) {
        return std::string("{\"textures\": {\"a/red.png\": {\"file\": \"red.ktx2\", \"width\": 4, \"height\": 4, \"format\": \"") + format + "\"}}}";
    };
    const std::string mobile = "assets/je-cooked/mobile/", etc2 = "assets/je-cooked/android_etc2/";
    testsupport::ScopedContentPack pack(testsupport::ScopedContentPack::Files{
        {mobile + "index.json", index("ASTC_4x4")}, {mobile + "red.ktx2", cook(GpuTextureFormat::ASTC_4x4, astcRed)},
        {etc2 + "index.json", index("ETC2_RGB8")}, {etc2 + "red.ktx2", cook(GpuTextureFormat::ETC2_RGB8, etcGrey)}});
    struct AndroidFamilies {
        AndroidFamilies() { CookedTextures::setAndroidFamiliesForTesting(true); }
        ~AndroidFamilies() { CookedTextures::setAndroidFamiliesForTesting(CookedTextures::defaultFamily() == "mobile"); }
    } android;

    for (const bool astc : {true, false}) {
        SCOPED_TRACE(astc ? "a device with ASTC" : "a device without ASTC");
        CookedTextures::reset();
        SystemRender::setTextureFormatSupportOverride(nullptr);     // no view yet: nothing reads as supported
        const jasperengine::test::LogCapture log;
        CookedTextureEntry early;
        ASSERT_TRUE(CookedTextures::find("a/red.png", early));
        Texture texture("a/red.png");
        const TextureLoadResult loaded = texture.load();
        ASSERT_TRUE(loaded && loaded.data && !loaded.data->at(0).getLevels().empty()) << "the texture asked for early is missing";
        EXPECT_EQ(loaded.data->at(0).getGpuFormat(), GpuTextureFormat::RGBA8);
        EXPECT_EQ(loaded.data->at(0).getLevels()[0].data[0], 255);
        EXPECT_EQ(loaded.data->at(0).getLevels()[0].data[1], 0);
        EXPECT_FALSE(log.contains("has no ASTC")) << "said before anybody knows";

        TextureFormatSupport support;
        support.set(GpuTextureFormat::RGBA8, true);
        support.set(GpuTextureFormat::ETC2_RGB8, true);
        support.set(GpuTextureFormat::ASTC_4x4, astc);
        SystemRender::setTextureFormatSupportOverride(&support);
        CookedTextureEntry entry;
        ASSERT_TRUE(CookedTextures::find("a/red.png", entry));
        EXPECT_EQ(entry.format, astc ? "ASTC_4x4" : "ETC2_RGB8");
        EXPECT_EQ(CookedTextures::activeFamily(), astc ? "mobile" : "android_etc2");
        // a lost view does not change it
        SystemRender::setTextureFormatSupportOverride(nullptr);
        ASSERT_TRUE(CookedTextures::find("a/red.png", entry));
        EXPECT_EQ(entry.format, astc ? "ASTC_4x4" : "ETC2_RGB8");
        EXPECT_EQ(CookedTextures::activeFamily(), astc ? "mobile" : "android_etc2");
        EXPECT_EQ(log.contains("has no ASTC"), !astc);
        texture.destroy();
    }
}

}  // namespace TextureIdTest_cpp
