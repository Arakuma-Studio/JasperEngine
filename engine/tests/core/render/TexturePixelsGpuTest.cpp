// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Texture pixel writes on the GPU (#1059, docs/specs/texture-pixel-writes.md AC2, AC4): a Sprite
// showing a texture a script writes, 4 x 4 texels drawn 16 x 16 pixels each into the headless
// target (glcore; Vulkan on lavapipe with GRAPHIC_BACKEND=vulkan) and read back. A write shows only
// after apply(), whose upload keeps the texture's sampler, holds level 0 only (a file's mip chain
// is not sampled stale), and happens only when something was written since the last one. A file
// texture imported with Read/Write keeps its pixels after its first draw. Driven through Lua: the
// view loss case is GpuContextGpu.AWrittenTextureKeepsItsPixelsAcrossAViewLoss.

#include "Engine.h"
#include "Scene.h"
#include "component/MeshComponent.h"
#include "object/Camera.h"
#include "object/Mesh.h"
#include "object/Sprite.h"
#include "pool/TextureDataPool.h"
#include "render/TextureRender.h"
#include "script/LuaBinding.h"
#include "subsystem/RenderSystem.h"
#include "texture/Texture.h"
#include "texture/TextureData.h"
#include "texture/TexturePrepare.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TempDir.h"

#include "stb_image_write.h"

#include "lua.hpp"
#include "LuaBridge.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace TexturePixelsGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    constexpr int kTexels = 4;
    constexpr int kScale = 16;

    struct Shown {
        uint8_t r, g, b;
        bool is(uint8_t wr, uint8_t wg, uint8_t wb) const{
            // (a Sprite showing a file samples it linearly: a texel's centre block takes a little of
            // its neighbours, 8,239,8 for a green texel beside blue ones)
            auto within = [](uint8_t a, uint8_t b){ return a > b ? a - b <= 32 : b - a <= 32; };
            return within(r, wr) && within(g, wg) && within(b, wb);
        }
    };

    class TexturePixelsGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Sprite sprite{&scene};
        lua_State* L = nullptr;

        void SetUp() override{
            JASPER_REQUIRE_GPU();
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            camera.setOrtho(-320.0f, 320.0f, -180.0f, 180.0f, -100.0f, 100.0f);
            camera.setPosition(0.0f, 0.0f, 10.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.activate();
            sprite.setSize(kTexels * kScale, kTexels * kScale);
            sprite.setPivotPreset(PivotPreset::CENTER);
            sprite.setPosition(0.0f, 0.0f, 0.0f);
            Engine::setScene(&scene);
            L = LuaBinding::getLuaState();
            ASSERT_NE(L, nullptr);
            luabridge::setGlobal(L, static_cast<Mesh*>(&sprite), "pixelsGpuSprite");
        }

        void TearDown() override{
            if (L)
                run("pixelsGpuSprite = nil pixelsGpuTex = nil pixelsGpuFile = nil pixelsGpuKept = nil collectgarbage() collectgarbage()");
            TextureDataPool::setProcessingProvider(nullptr);
            Engine::removeScene(&scene);
        }

        std::string run(const std::string& code){
            if (luaL_loadstring(L, code.c_str()) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK){
                std::string error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(error)";
                lua_pop(L, 1);
                return error;
            }
            return std::string();
        }

        bool settle(){
            Scene* current = &scene;
            return GpuEnvironment::runFrames([current](){
                if (!current->getSystem<RenderSystem>()->isAllLoaded())
                    return false;
                auto meshes = current->getComponentArray<MeshComponent>();
                for (size_t i = 0; i < meshes->size(); i++){
                    const MeshComponent& each = meshes->getComponentFromIndex(i);
                    if (!each.loaded || each.needReload || each.submeshes[0].needUpdateTexture)
                        return false;
                }
                return true;
            }, 600);
        }

        // the drawn texel (x, y) of a sprite at (offset, 0), (0, 0) its bottom-left: the centre of
        // its block (the target shows the 640 x 360 view one pixel a unit)
        std::vector<Shown> drawn(int offset = 0){
            Framebuffer& target = GpuEnvironment::target();
            const int width = int(target.getWidth()), height = int(target.getHeight());
            std::vector<uint8_t> rgba;
            EXPECT_TRUE(readTexture(target.getRender().getColorTexture(), width, height, rgba));
            std::vector<Shown> texels;
            const int left = width / 2 + offset - kTexels * kScale / 2, top = height / 2 - kTexels * kScale / 2;
            for (int y = 0; y < kTexels; y++){
                for (int x = 0; x < kTexels; x++){
                    const int px = left + x * kScale + kScale / 2, py = top + (kTexels - 1 - y) * kScale + kScale / 2;
                    const uint8_t* p = rgba.empty() ? nullptr : &rgba[(size_t(py) * width + px) * 4];
                    texels.push_back(p ? Shown{p[0], p[1], p[2]} : Shown{0, 0, 0});
                }
            }
            return texels;
        }

        Texture* luaTexture(const char* global){
            return luabridge::getGlobal(L, global).unsafe_cast<Texture*>();
        }
    };

    // a 4 x 4 PNG: its top two rows red, its bottom two blue
    std::string halvesPng(TempDir& dir, const std::string& name){
        std::vector<uint8_t> rgba(kTexels * kTexels * 4);
        for (int i = 0; i < kTexels * kTexels; i++){
            const bool top = i < kTexels * kTexels / 2;
            rgba[i * 4 + 0] = top ? 255 : 0;
            rgba[i * 4 + 1] = 0;
            rgba[i * 4 + 2] = top ? 0 : 255;
            rgba[i * 4 + 3] = 255;
        }
        const std::string path = dir.file(name + ".png").generic_string();
        stbi_write_png(path.c_str(), kTexels, kTexels, 4, rgba.data(), kTexels * 4);
        return path;
    }

}

TEST_F(TexturePixelsGpu, WrittenPixelsShowAfterApply){
    LogCapture log;
    const uint64_t repeats = TextureRender::getRepeatedUpdateCount();
    ASSERT_EQ(run(R"lua(
        pixelsGpuTex = Texture.create(4, 4)
        pixelsGpuTex.minFilter = TextureFilter.NEAREST
        pixelsGpuTex.magFilter = TextureFilter.NEAREST
        pixelsGpuTex:fillRect(0, 0, 4, 4, 1, 0, 0, 1)
        pixelsGpuSprite:setTexture(pixelsGpuTex)
    )lua"), "");
    ASSERT_TRUE(settle());
    for (const Shown& texel : drawn())
        ASSERT_TRUE(texel.is(255, 0, 0)) << "the created texture's pixels on its first draw";

    ASSERT_EQ(run("pixelsGpuTex:setPixel(0, 0, 0, 1, 0, 1)"), "");
    GpuEnvironment::drawFrames(3);
    EXPECT_TRUE(drawn()[0].is(255, 0, 0)) << "a write is not shown before apply()";

    ASSERT_EQ(run("pixelsGpuTex:apply() pixelsGpuTex:apply()"), "");
    GpuEnvironment::drawFrames(2);
    std::vector<Shown> texels = drawn();
    EXPECT_TRUE(texels[0].is(0, 255, 0)) << "(0, 0), the bottom-left texel, after apply()";
    EXPECT_TRUE(texels[1].is(255, 0, 0)) << "(1, 0): nearest filtering kept by the stream image";
    EXPECT_TRUE(texels[kTexels].is(255, 0, 0)) << "(0, 1)";
    Texture* texture = luaTexture("pixelsGpuTex");
    ASSERT_NE(texture, nullptr);
    TextureRender* render = texture->getRender();
    ASSERT_NE(render, nullptr);
    EXPECT_TRUE(render->isDynamicMap()) << "applied through a stream image";
    EXPECT_EQ(render->getLevelCount(), 1);

    // bytes changed behind the pixel calls' back: apply() has nothing written to upload
    uint8_t* bytes = static_cast<uint8_t*>(texture->getData().getData());
    ASSERT_NE(bytes, nullptr);
    bytes[(0 * kTexels + 3) * 4 + 0] = 0;
    bytes[(0 * kTexels + 3) * 4 + 2] = 255;
    ASSERT_EQ(run("pixelsGpuTex:apply()"), "");
    GpuEnvironment::drawFrames(2);
    EXPECT_TRUE(drawn()[kTexels * kTexels - 1].is(255, 0, 0)) << "an apply() with no write since the last uploaded something";

    // a write after apply() arms the next one, which takes the whole image
    ASSERT_EQ(run("pixelsGpuTex:setPixel(3, 0, Vector4(0, 0, 1, 1)) pixelsGpuTex:apply()"), "");
    GpuEnvironment::drawFrames(2);
    texels = drawn();
    EXPECT_TRUE(texels[3].is(0, 0, 255)) << "(3, 0), written after the last apply()";
    EXPECT_TRUE(texels[kTexels * kTexels - 1].is(0, 0, 255)) << "(3, 3): the upload is the whole image";
    EXPECT_TRUE(texels[0].is(0, 255, 0)) << "(0, 0) keeps its earlier write";
    // (two apply() in one frame: one update of the stream image, sokol's rule)
    EXPECT_EQ(TextureRender::getRepeatedUpdateCount() - repeats, 0u) << "a texture updated twice in one frame";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// AC4, D7: Read/Write keeps a file texture's pixels after its first draw, and its write shows from
// level 0 alone (its mip chain is not sampled stale)
TEST_F(TexturePixelsGpu, AReadWriteFileTextureKeepsItsPixelsAndShowsWrites){
    LogCapture log;
    TempDir dir;
    const std::string path = halvesPng(dir, "gpu-readwrite");
    TextureDataPool::setProcessingProvider([](const std::string& source, TextureProcessing& out){
        if (source.find("gpu-readwrite") == std::string::npos)
            return false;
        out = TextureProcessing();
        out.keepSourceChannels = true;
        return true;
    });
    luabridge::setGlobal(L, path, "pixelsGpuPath");
    ASSERT_EQ(run(R"lua(
        pixelsGpuFile = Texture(pixelsGpuPath)
        pixelsGpuFile.minFilter = TextureFilter.NEAREST
        pixelsGpuFile.magFilter = TextureFilter.NEAREST
        -- loaded first: a Read/Write texture keeps its identity on the Sprite (no alpha-border copy)
        pixelsGpuFile:load()
        pixelsGpuSprite:setTexture(pixelsGpuFile)
        assert(pixelsGpuSprite:getTexture():getId() == pixelsGpuFile:getId(), "the Sprite shows this texture")
    )lua"), "");
    ASSERT_TRUE(settle());
    std::vector<Shown> texels = drawn();
    EXPECT_TRUE(texels[0].is(0, 0, 255)) << "the PNG's bottom rows";
    EXPECT_TRUE(texels[kTexels * kTexels - 1].is(255, 0, 0)) << "its top rows";
    Texture* texture = luaTexture("pixelsGpuFile");
    ASSERT_NE(texture, nullptr);
    // a file texture loaded and made into a GPU texture by itself (a path no one drew yet): one
    // that releases its pixels after the upload (releaseDataAfterLoad, a file's default) frees
    // them as it makes it
    const std::string keptPath = halvesPng(dir, "gpu-readwrite-kept");
    luabridge::setGlobal(L, keptPath, "pixelsGpuKeptPath");
    ASSERT_EQ(run(R"lua(
        pixelsGpuKept = Texture(pixelsGpuKeptPath)
        pixelsGpuKept:load()
        assert(pixelsGpuKept:getRender(TextureRender()) ~= nil, "its GPU texture")
    )lua"), "");
    Texture* kept = luaTexture("pixelsGpuKept");
    ASSERT_NE(kept, nullptr);
    ASSERT_TRUE(kept->isReleaseDataAfterLoad());
    ASSERT_TRUE(kept->hasData());
    EXPECT_TRUE(kept->getData().getFlags() & TEXTURE_FLAG_CPU_READABLE);
    EXPECT_TRUE(kept->getData().hasPixels()) << "Read/Write: the pixels stay on the CPU after the first upload";
    TextureRender* render = texture->getRender();
    ASSERT_NE(render, nullptr);
    EXPECT_GT(render->getLevelCount(), 1) << "the file's mip chain was uploaded";

    ASSERT_EQ(run("pixelsGpuFile:setPixel(0, 0, 0, 1, 0, 1) pixelsGpuFile:apply()"), "");
    GpuEnvironment::drawFrames(2);
    texels = drawn();
    EXPECT_TRUE(texels[0].is(0, 255, 0)) << "the write, after apply()";
    EXPECT_TRUE(texels[1].is(0, 0, 255)) << "the rest of the image as it was";
    EXPECT_TRUE(texels[kTexels * kTexels - 1].is(255, 0, 0));
    render = texture->getRender();
    ASSERT_NE(render, nullptr);
    EXPECT_EQ(render->getLevelCount(), 1) << "a written texture samples level 0 only";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// #1059's case: a Sprite showing a Read/Write file (set by its path, as the editor does) draws its
// own entry of the file, alpha border fixed (MeshSystem::createSprite sets AUTO's fix: another pool
// id, Texture::buildPathTextureId). A script writes what it shows through sprite:getTexture()
TEST_F(TexturePixelsGpu, WritesThroughGetTextureShowOnASpriteShowingAFile){
    LogCapture log;
    TempDir dir;
    const std::string path = halvesPng(dir, "gpu-shown");
    TextureDataPool::setProcessingProvider([](const std::string& source, TextureProcessing& out){
        if (source.find("gpu-shown") == std::string::npos)
            return false;
        out = TextureProcessing();
        out.keepSourceChannels = true;
        return true;
    });
    luabridge::setGlobal(L, path, "pixelsGpuPath");
    // and a second Sprite of the same file: they share the entry, so a write shows on both
    Sprite other(&scene);
    other.setSize(kTexels * kScale, kTexels * kScale);
    other.setPivotPreset(PivotPreset::CENTER);
    other.setPosition(128.0f, 0.0f, 0.0f);
    other.setTexture(path);
    ASSERT_EQ(run("pixelsGpuSprite:setTexture(pixelsGpuPath)"), "");
    ASSERT_TRUE(settle());
    std::vector<Shown> texels = drawn();
    ASSERT_TRUE(texels[0].is(0, 0, 255)) << "the PNG's bottom rows";
    ASSERT_TRUE(drawn(128)[0].is(0, 0, 255)) << "the other Sprite";
    ASSERT_EQ(run(R"lua(
        pixelsGpuFile = pixelsGpuSprite:getTexture()
        assert(pixelsGpuFile.writable, "the file the Sprite shows, imported with Read/Write")
        pixelsGpuFile:setPixel(0, 0, 0, 1, 0, 1)
        pixelsGpuFile:apply()
    )lua"), "");
    GpuEnvironment::drawFrames(2);
    texels = drawn();
    // what the write went into against what the Sprite draws (read when this fails)
    std::string seen;
    {
        Texture* written = luaTexture("pixelsGpuFile");
        const MeshComponent& mesh = sprite.getComponent<MeshComponent>();
        const Texture& base = mesh.submeshes[0].material.baseColorTexture;
        TextureRender* writtenRender = written ? written->getRender() : nullptr;
        seen = "written id '" + (written ? written->getRenderId() : std::string("?")) + "', base colour '" + base.getRenderId() + "', " +
               std::to_string(mesh.submeshes[0].material.shaderTextures.size()) + " shader textures, written render " +
               (writtenRender ? (writtenRender->isDynamicMap() ? "a stream image" : "not a stream image") : "none") +
               (writtenRender && writtenRender == base.peekRender() ? " (the base colour's)" : " (not the base colour's)") +
               ", same pixels " + (written && written->hasData() && base.hasData() && &written->getData() == &base.getData() ? "yes" : "no") +
               ", base has pixels " + (base.hasData() ? "yes" : "no") + ", drawn (0, 0) " + std::to_string(texels[0].r) + "," +
               std::to_string(texels[0].g) + "," + std::to_string(texels[0].b);
        std::vector<uint8_t> gpu;
        if (writtenRender && writtenRender->isDynamicMap() && readTextureRaw(*writtenRender, kTexels, kTexels, ColorFormat::RGBA, gpu) && gpu.size() >= 16){
            // rows top first: (0, 0) is the first texel of the last row
            const size_t at = (size_t)(kTexels - 1) * kTexels * 4;
            seen += ", its stream image's (0, 0) " + std::to_string(gpu[at]) + "," + std::to_string(gpu[at + 1]) + "," + std::to_string(gpu[at + 2]);
        }
        if (written && written->hasData() && written->getData().getData()){
            const uint8_t* cpu = static_cast<const uint8_t*>(written->getData().getData()) + (size_t)(kTexels - 1) * kTexels * 4;
            seen += ", written pixels' (0, 0) " + std::to_string(cpu[0]) + "," + std::to_string(cpu[1]) + "," + std::to_string(cpu[2]);
        }
    }
    EXPECT_TRUE(texels[0].is(0, 255, 0)) << "the write, on the Sprite showing the file: " << seen;
    EXPECT_TRUE(texels[1].is(0, 0, 255)) << "the rest of the image as it was";
    EXPECT_TRUE(texels[kTexels * kTexels - 1].is(255, 0, 0));
    EXPECT_TRUE(drawn(128)[0].is(0, 255, 0)) << "the other Sprite of the file shows the write too";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// The written pixels of a file a Sprite shows survive a view loss: the image made again after it
// is made of the id's one buffer, the written one, and the next apply() goes up again
TEST_F(TexturePixelsGpu, AWrittenFileASpriteShowsKeepsItsWritesAcrossAViewLoss){
    LogCapture log;
    TempDir dir;
    const std::string path = halvesPng(dir, "gpu-lost");
    TextureDataPool::setProcessingProvider([](const std::string& source, TextureProcessing& out){
        if (source.find("gpu-lost") == std::string::npos)
            return false;
        out = TextureProcessing();
        out.keepSourceChannels = true;
        return true;
    });
    luabridge::setGlobal(L, path, "pixelsGpuPath");
    ASSERT_EQ(run("pixelsGpuSprite:setTexture(pixelsGpuPath)"), "");
    ASSERT_TRUE(settle());
    ASSERT_EQ(run(R"lua(
        pixelsGpuFile = pixelsGpuSprite:getTexture()
        pixelsGpuFile:setPixel(0, 0, 0, 1, 0, 1)
        pixelsGpuFile:apply()
    )lua"), "");
    GpuEnvironment::drawFrames(2);
    ASSERT_TRUE(drawn()[0].is(0, 255, 0)) << "the write, before the view loss";

    Engine::systemViewDestroyed();
    Engine::systemViewLoaded();
    Engine::systemViewChanged();
    ASSERT_TRUE(settle());
    std::vector<Shown> texels = drawn();
    EXPECT_TRUE(texels[0].is(0, 255, 0)) << "the written texel, drawn after the view loss";
    EXPECT_TRUE(texels[1].is(0, 0, 255)) << "the rest of the image";
    ASSERT_EQ(run("pixelsGpuFile:setPixel(1, 0, 0, 1, 0, 1) pixelsGpuFile:apply()"), "");
    GpuEnvironment::drawFrames(2);
    EXPECT_TRUE(drawn()[1].is(0, 255, 0)) << "an apply() after the view loss";
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// Old content draws the same: a file Texture given to a Sprite without its pixels loaded Read/Write
// goes to the alpha-border-fixed entry, as it did before pixel writes existed
TEST_F(TexturePixelsGpu, AFileTextureNotLoadedReadWriteShowsTheBorderFixedEntryAsBefore){
    LogCapture log;
    TempDir dir;
    luabridge::setGlobal(L, halvesPng(dir, "gpu-plain"), "pixelsGpuPath");
    ASSERT_EQ(run(R"lua(
        pixelsGpuFile = Texture(pixelsGpuPath)
        pixelsGpuSprite:setTexture(pixelsGpuFile)
    )lua"), "");
    ASSERT_TRUE(settle());
    EXPECT_EQ(run(R"lua(
        local shown = pixelsGpuSprite:getTexture():getId()
        assert(shown == pixelsGpuPath .. "|alphaborder", "shown: " .. shown)
    )lua"), "");
    EXPECT_TRUE(drawn()[0].is(0, 0, 255));
    EXPECT_TRUE(log.errors().empty()) << log.describeErrors();
}

// A Read/Write file Texture given to a Sprite before its pixels were loaded: the Sprite shows the
// alpha-border-fixed entry, so writes into the script's texture do not show there. Not silent: its
// apply() warns, naming getTexture()
TEST_F(TexturePixelsGpu, WritesTheSpriteDoesNotShowAreWarnedAbout){
    LogCapture log;
    TempDir dir;
    const std::string path = halvesPng(dir, "gpu-late");
    TextureDataPool::setProcessingProvider([](const std::string& source, TextureProcessing& out){
        if (source.find("gpu-late") == std::string::npos)
            return false;
        out = TextureProcessing();
        out.keepSourceChannels = true;
        return true;
    });
    luabridge::setGlobal(L, path, "pixelsGpuPath");
    ASSERT_EQ(run(R"lua(
        pixelsGpuFile = Texture(pixelsGpuPath)
        pixelsGpuSprite:setTexture(pixelsGpuFile)
    )lua"), "");
    ASSERT_TRUE(settle());
    ASSERT_EQ(run("pixelsGpuFile:setPixel(0, 0, 0, 1, 0, 1) pixelsGpuFile:apply()"), "");
    GpuEnvironment::drawFrames(2);
    EXPECT_TRUE(drawn()[0].is(0, 0, 255)) << "the Sprite shows the fixed entry, not the script's texture";
    size_t warned = 0;
    for (const auto& entry : log.warnings())
        warned += entry.message.find("sprite:getTexture()") != std::string::npos ? 1 : 0;
    EXPECT_EQ(warned, 1u) << "apply() says where the writes do not show and what to write instead";
}

// The other order: a script writes and applies a Read/Write file first, then a Sprite shows the file
// (by its path) and loads its alpha-border-fixed copy. Its load warns, naming getTexture(); a later
// apply() of the same texture does not warn again
TEST_F(TexturePixelsGpu, ASpriteLoadingAFileAScriptWroteIsWarnedAboutOnce){
    LogCapture log;
    TempDir dir;
    const std::string path = halvesPng(dir, "gpu-early");
    TextureDataPool::setProcessingProvider([](const std::string& source, TextureProcessing& out){
        if (source.find("gpu-early") == std::string::npos)
            return false;
        out = TextureProcessing();
        out.keepSourceChannels = true;
        return true;
    });
    luabridge::setGlobal(L, path, "pixelsGpuPath");
    auto warnings = [&log](){
        size_t count = 0;
        for (const auto& entry : log.warnings())
            count += entry.message.find("sprite:getTexture()") != std::string::npos ? 1 : 0;
        return count;
    };
    ASSERT_EQ(run(R"lua(
        pixelsGpuFile = Texture(pixelsGpuPath)
        pixelsGpuFile:setPixel(0, 0, 0, 1, 0, 1)
        pixelsGpuFile:apply()
    )lua"), "");
    GpuEnvironment::drawFrames(1);
    EXPECT_EQ(warnings(), 0u) << "nothing shows the file yet";
    ASSERT_EQ(run("pixelsGpuSprite:setTexture(pixelsGpuPath)"), "");
    ASSERT_TRUE(settle());
    EXPECT_TRUE(drawn()[0].is(0, 0, 255)) << "the Sprite shows the file's fixed copy, without the script's write";
    EXPECT_EQ(warnings(), 1u) << "the fixed copy's load says where the writes do not show";
    ASSERT_EQ(run("pixelsGpuFile:setPixel(1, 0, 0, 1, 0, 1) pixelsGpuFile:apply()"), "");
    GpuEnvironment::drawFrames(2);
    EXPECT_EQ(warnings(), 1u) << "once per texture, whichever order came first";
}

}  // namespace TexturePixelsGpuTest_cpp
