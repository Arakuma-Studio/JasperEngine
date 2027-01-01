// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "harness/RecordingRenderInterface.h"

#include "HtmlUI.h"
#include "Log.h"
#include "RmlSystem.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/MeshUtilities.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::test;

namespace {
    const char* emptyDocument = "<rml><head></head><body style=\"display: block; width: 100px; height: 50px;\"></body></rml>";

    // a context on the CPU-only renderer proves RmlUi is usable
    bool loadDocumentInContext(RecordingRenderInterface& recording, const char* name){
        Rml::Context* context = Rml::CreateContext(name, Rml::Vector2i(320, 200), &recording);
        if (!context)
            return false;
        Rml::ElementDocument* document = context->LoadDocumentFromMemory(emptyDocument, name);
        const bool loaded = document != nullptr;
        if (document){
            document->Show();
            context->Update();
            context->Render();
        }
        Rml::RemoveContext(name);
        return loaded;
    }

    // counts what RmlUi holds of it, filters and shaders too
    class CountingRenderInterface : public RecordingRenderInterface {
    public:
        size_t effects = 0;
        size_t live() const{ return getLiveGeometryCount() + getLiveTextureCount() + effects; }
        Rml::CompiledFilterHandle CompileFilter(const Rml::String&, const Rml::Dictionary&) override{ return ++effects, ++lastHandle; }
        void ReleaseFilter(Rml::CompiledFilterHandle) override{ effects--; }
        Rml::CompiledShaderHandle CompileShader(const Rml::String&, const Rml::Dictionary&) override{ return ++effects, ++lastHandle; }
        void ReleaseShader(Rml::CompiledShaderHandle) override{ effects--; }
    private:
        uintptr_t lastHandle = 0;
    };

    // the log lines with a text, while it lives
    class LogLines {
    public:
        explicit LogLines(const std::string& text) : listener(Log::addListener([this, text](const LogEntry& entry){
            if (entry.message.find(text) != std::string::npos)
                lines.push_back(entry.message);
        })){}
        ~LogLines(){ Log::removeListener(listener); }
        std::vector<std::string> lines;
    private:
        LogListenerId listener;
    };
}


TEST(HtmlUILifecycleTest, ReinitialiseAfterRelease){
    RecordingRenderInterface recording;

    ASSERT_TRUE(HtmlUI::acquire());
    EXPECT_TRUE(loadDocumentInContext(recording, "first"));
    HtmlUI::release();
    ASSERT_FALSE(HtmlUI::isInitialized());

    HtmlUI::getSystemInterface().resetCounters();
    ASSERT_TRUE(HtmlUI::acquire());
    EXPECT_TRUE(loadDocumentInContext(recording, "second"));
    EXPECT_EQ(HtmlUI::getSystemInterface().getErrorCount(), 0u);
    HtmlUI::release();
    ASSERT_FALSE(HtmlUI::isInitialized());

    EXPECT_EQ(recording.getLiveGeometryCount(), 0u);
    EXPECT_EQ(recording.getLiveTextureCount(), 0u);
}

// (fork patch FX-RMOUTLIVED) What is made with a context's render manager and held longer is released into that render manager,
// however late: after it was destroyed, after its render interface, after RmlUi (ASan: into freed memory before)
TEST(HtmlUILifecycleTest, ResourcesOutliveTheirRenderManager){
    for (const bool shutdown : {false, true}){
        SCOPED_TRACE(shutdown ? "shutdown" : "context removed");
        ASSERT_TRUE(HtmlUI::acquire());
        auto recording = std::make_unique<CountingRenderInterface>();
        Rml::Context* context = Rml::CreateContext("outlived", Rml::Vector2i(320, 200), recording.get());
        ASSERT_NE(context, nullptr);
        Rml::RenderManager& manager = context->GetRenderManager();
        Rml::Mesh mesh;
        Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0, 0), Rml::Vector2f(10, 10), Rml::ColourbPremultiplied(255));
        Rml::Geometry geometry = manager.MakeGeometry(std::move(mesh));
        Rml::CallbackTexture texture = manager.MakeCallbackTexture([](const Rml::CallbackTextureInterface& target){
            const Rml::byte pixel[4] = {255, 255, 255, 255};
            return target.GenerateTexture(Rml::Span<const Rml::byte>(pixel, 4), Rml::Vector2i(1, 1));
        });
        Rml::CompiledFilter filter = manager.CompileFilter("blur", Rml::Dictionary());
        Rml::CompiledShader shader = manager.CompileShader("linear-gradient", Rml::Dictionary());
        geometry.Render(Rml::Vector2f(0, 0), texture);
        ASSERT_EQ(recording->live(), 4u);

        LogLines leaking("Leaking");
        if (shutdown){
            HtmlUI::release();
            ASSERT_FALSE(HtmlUI::isInitialized());
        }else{
            ASSERT_TRUE(Rml::RemoveContext("outlived"));
            Rml::ReleaseRenderManagers();
        }
        EXPECT_EQ(leaking.lines.size(), 4u) << "one for each kind";
        EXPECT_EQ(recording->live(), 0u) << "given back while the render interface is there";
        EXPECT_EQ(Rml::RenderManager::GetNumOutlived(), 1);
        recording.reset();

        // its address is not given to the next one
        RecordingRenderInterface next;
        if (!shutdown){
            Rml::Context* other = Rml::CreateContext("next", Rml::Vector2i(320, 200), &next);
            ASSERT_NE(other, nullptr);
            EXPECT_NE(&other->GetRenderManager(), &manager);
        }

        // draws nothing, and no size of a texture
        geometry.Render(Rml::Vector2f(0, 0), texture);
        EXPECT_EQ(((Rml::Texture)texture).GetDimensions(), Rml::Vector2i(0, 0));

        LogLines late("released after its render manager was destroyed");
        EXPECT_EQ(geometry.Release().vertices.size(), 4u);
        filter.Release();
        shader.Release();
        EXPECT_EQ(Rml::RenderManager::GetNumOutlived(), 1);
        texture.Release();
        EXPECT_EQ(Rml::RenderManager::GetNumOutlived(), 0) << "goes with the last of its resources";
        if (!shutdown){
            // (without RmlUi there is no engine log to write to)
            ASSERT_EQ(late.lines.size(), 1u) << "once";
            EXPECT_NE(late.lines[0].find("Geometry"), std::string::npos) << late.lines[0];
            Rml::RemoveContext("next");
            HtmlUI::release();
        }
        ASSERT_FALSE(HtmlUI::isInitialized());
    }
}

// ... and none stays behind: documents loaded and dropped, each time with a geometry held longer and an element that moved on to
// another context (which itself holds nothing of the first one, fork patch FX-MOVED)
TEST(HtmlUILifecycleTest, OutlivedRenderManagersDoNotPileUp){
    const char* drawn = "<rml><head></head><body style=\"display: block; width: 100px; height: 50px;\">"
                        "<div id=\"moved\" style=\"display: block; width: 40px; height: 20px; border: 3px #ff0000; border-radius: 4px; "
                        "background-color: #00ff00; decorator: linear-gradient(#ffff00, #00ff00); filter: blur(2px);\"></div></body></rml>";
    ASSERT_TRUE(HtmlUI::acquire());
    RecordingRenderInterface staysInterface;
    Rml::Context* stays = Rml::CreateContext("stays", Rml::Vector2i(320, 200), &staysInterface);
    ASSERT_NE(stays, nullptr);
    Rml::ElementDocument* host = stays->LoadDocumentFromMemory(emptyDocument, "host.rml");
    ASSERT_NE(host, nullptr);
    host->Show();
    for (int i = 0; i < 1000; i++){
        CountingRenderInterface recording;
        Rml::Context* context = Rml::CreateContext("goes", Rml::Vector2i(320, 200), &recording);
        ASSERT_NE(context, nullptr);
        Rml::ElementDocument* document = context->LoadDocumentFromMemory(drawn, "goes.rml");
        ASSERT_NE(document, nullptr);
        document->Show();
        context->Update();
        context->Render();
        ASSERT_GT(recording.live(), 0u);
        Rml::Element* moved = document->GetElementById("moved");
        Rml::Element* child = host->AppendChild(moved->GetParentNode()->RemoveChild(moved));
        Rml::Mesh mesh;
        Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0, 0), Rml::Vector2f(10, 10), Rml::ColourbPremultiplied(255));
        Rml::Geometry held;
        if (i % 2)
            held = context->GetRenderManager().MakeGeometry(std::move(mesh));
        Rml::RemoveContext("goes");
        Rml::ReleaseRenderManagers();
        ASSERT_EQ(recording.live(), 0u);
        ASSERT_EQ(Rml::RenderManager::GetNumOutlived(), i % 2);
        stays->Update();
        stays->Render();
        host->RemoveChild(child);
        held.Release();
        ASSERT_EQ(Rml::RenderManager::GetNumOutlived(), 0) << "visit " << i;
    }
    Rml::RemoveContext("stays");
    HtmlUI::release();
    ASSERT_FALSE(HtmlUI::isInitialized());
}

// A build without the video module (docs/specs/S34-player-size.md R1) makes <video> a plain element
// that draws nothing and says so once per document, naming the module and the remedy. Registered
// here over the full build's own instancer, which the next acquire() puts back.
TEST(HtmlUIVideoStubTest, LogsOncePerDocument){
    RecordingRenderInterface recording;
    ASSERT_TRUE(HtmlUI::acquire());
    HtmlUI::registerVideoStubInstancer();
    std::vector<std::string> warnings;
    const LogListenerId listener = Log::addListener([&](const LogEntry& entry) {
        if (entry.level == LogLevel::Warn && entry.message.find("video module is not compiled") != std::string::npos) warnings.push_back(entry.message);
    });
    const char* twoVideos = "<rml><head></head><body><video src=\"a.webm\"></video><div><video src=\"b.webm\"></video></div></body></rml>";
    Rml::Context* context = Rml::CreateContext("video-stub", Rml::Vector2i(320, 200), &recording);
    EXPECT_NE(context, nullptr);
    if (context) {
        Rml::ElementDocument* menu = context->LoadDocumentFromMemory(twoVideos, "menu.rml");
        Rml::ElementDocument* hud = context->LoadDocumentFromMemory(twoVideos, "hud.rml");
        EXPECT_NE(menu, nullptr);
        EXPECT_NE(hud, nullptr);
        EXPECT_EQ(warnings.size(), 2u) << "one per document, whatever its <video> count";
        // a script's createElement: no document yet, said once for all of them
        if (menu) {
            Rml::ElementPtr made = menu->CreateElement("video");
            EXPECT_TRUE(made != nullptr);
        }
        if (hud) {
            Rml::ElementPtr made = hud->CreateElement("VIDEO");
            EXPECT_TRUE(made != nullptr);
        }
        context->Update();
        Rml::RemoveContext("video-stub");
    }
    Log::removeListener(listener);
    HtmlUI::release();
    ASSERT_EQ(warnings.size(), 3u);
    EXPECT_NE(warnings[0].find("menu.rml"), std::string::npos) << warnings[0];
    EXPECT_NE(warnings[1].find("hud.rml"), std::string::npos) << warnings[1];
    EXPECT_NE(warnings[2].find("a script created"), std::string::npos) << warnings[2];
    for (const std::string& warning : warnings) {
        EXPECT_NE(warning.find("JASPERENGINE_VIDEO"), std::string::npos) << warning;
        EXPECT_NE(warning.find("draws nothing"), std::string::npos) << warning;
        EXPECT_NE(warning.find("Always Include Modules > Video"), std::string::npos) << warning;
        EXPECT_NE(warning.find("Strip Engine Code"), std::string::npos) << warning;
    }
}
