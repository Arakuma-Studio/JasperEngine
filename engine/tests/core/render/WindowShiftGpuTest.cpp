// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Keyboard Avoidance draws the window's image higher (SystemRender::setWindowShift), and a fragment
// shader then sees gl_FragCoord of the place it is drawn at. Whatever a shader looks up by its place on
// the screen has to move too: the frame with the shift is the frame without it, that many rows higher.

#include "Engine.h"
#include "Scene.h"
#include "SceneSettings.h"
#include "component/MeshComponent.h"
#include "object/Camera.h"
#include "object/Primitive.h"
#include "object/ui/Image.h"
#include "render/SystemRender.h"
#include "shader/ShaderManifest.h"
#include "subsystem/RenderSystem.h"
#include "texture/Material.h"

#include "GpuEnvironment.h"
#include "LogCapture.h"
#include "TestSystem.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

// (not on Windows, whose GL headers declare GL 1.1 alone: sokol loads the rest itself)
#if defined(SOKOL_GLCORE) && !defined(_WIN32)
    #define GL_GLEXT_PROTOTYPES
    #include <GL/gl.h>
    #include <GL/glext.h>
    #define JASPER_WINDOW_SHIFT_TEST_GL 1
#elif defined(SOKOL_GLES3)
    #include <GLES3/gl3.h>
    #define JASPER_WINDOW_SHIFT_TEST_GL 1
#endif

namespace WindowShiftGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

// The headless Vulkan and Metal devices have no window to draw into: their builds have no such test (a skip
// fails the unit gate, which allows none)
#if defined(JASPER_WINDOW_SHIFT_TEST_GL)
namespace {

    constexpr int WIDTH = 640, HEIGHT = 360, SHIFT = 48;

    // its place on the screen as red and green, the opaque scene's depth there as blue
    bool readScreenPlace(const std::string& path, std::string& content){
        if (path == "shaders/ScreenPlace.vert"){
            content = "#version 450\n#include \"includes/surface_vs.glsl\"\n";
            return true;
        }
        if (path != "shaders/ScreenPlace.frag")
            return false;
        content = "#version 450\n// @shader mesh\n// @lighting none\n// @require position scenedepth\n"
                  "// @state blend=alpha zwrite=off cull=off shadows=off\n"
                  "in vec3 v_position;\nout vec4 g_finalColor;\n"
                  "#include \"includes/scene.glsl\"\n#include \"includes/output.glsl\"\n"
                  "void main(){ g_finalColor = finalizeColor(vec4(screenUV(), sceneLinearDepth(screenUV()) < 8.0 ? 1.0 : 0.0, 1.0) + vec4(v_position * 0.0, 0.0)); }\n";
        return true;
    }

    // frames drawn into the window, as a game draws them: a framebuffer object stands for it
    class WindowShiftGpu : public ::testing::Test {
    protected:
        Scene scene;
        Camera camera{&scene};
        Primitive box{&scene};
        Framebuffer* target = nullptr;
        GLuint framebuffer = 0, colour = 0, depth = 0;

        void SetUp() override{
            JASPER_REQUIRE_GPU();
            GpuEnvironment::resetView();
            GLint bound = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
            glGenRenderbuffers(1, &colour);
            glBindRenderbuffer(GL_RENDERBUFFER, colour);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, WIDTH, HEIGHT);
            glGenRenderbuffers(1, &depth);
            glBindRenderbuffer(GL_RENDERBUFFER, depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, WIDTH, HEIGHT);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glGenFramebuffers(1, &framebuffer);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
            const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)bound);
            ASSERT_EQ(status, (GLenum)GL_FRAMEBUFFER_COMPLETE);

            target = Engine::getFramebuffer();
            Engine::setFramebuffer(nullptr);
            TestSystem::get().windowFramebuffer = framebuffer;
            scene.setBackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
            camera.setType(CameraType::CAMERA_PERSPECTIVE);
            camera.setPosition(0.0f, 0.0f, 0.0f);
            camera.setTarget(0.0f, 0.0f, -1.0f);
            camera.activate();
            Material white;
            white.lighting = MaterialLighting::NONE;
            box.createBox(3.0f, 1.2f, 0.5f);
            box.setPosition(0.0f, 0.6f, -5.0f);
            box.setMaterial(white);
            Engine::setScene(&scene);
        }

        void TearDown() override{
            SystemRender::setWindowShift(0);
            Engine::removeScene(&scene);
            if (target)
                Engine::setFramebuffer(target);
            TestSystem::get().windowFramebuffer = 0;
            if (framebuffer)
                glDeleteFramebuffers(1, &framebuffer);
            if (colour)
                glDeleteRenderbuffers(1, &colour);
            if (depth)
                glDeleteRenderbuffers(1, &depth);
        }

        // the window's pixels, rows from the bottom
        std::vector<uint8_t> draw(int shift){
            SystemRender::setWindowShift(shift);
            EXPECT_TRUE(GpuEnvironment::runFrames([](){
                for (Scene* layer : Engine::getSceneLayers()){
                    if (!layer->getSystem<RenderSystem>()->isAllLoaded())
                        return false;
                }
                return true;
            }, 600));
            GpuEnvironment::drawFrames(3);
            std::vector<uint8_t> rgba((size_t)WIDTH * HEIGHT * 4);
            GLint bound = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)bound);
            return rgba;
        }

        // the pixels that differ between `higher` and `from` drawn `rows` higher
        static size_t differing(const std::vector<uint8_t>& from, const std::vector<uint8_t>& higher, int rows){
            size_t count = 0;
            for (int y = SHIFT; y < HEIGHT; y++){
                for (int x = 0; x < WIDTH; x++){
                    const uint8_t* a = &from[((size_t)(y - rows) * WIDTH + x) * 4];
                    const uint8_t* b = &higher[((size_t)y * WIDTH + x) * 4];
                    count += std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])}) > 3 ? 1 : 0;
                }
            }
            return count;
        }

        void expectTheImageMoves(){
            const std::vector<uint8_t> still = draw(0);
            const std::vector<uint8_t> higher = draw(SHIFT);
            EXPECT_GT(differing(still, higher, 0), 10000u) << "nothing moved: the picture shows nothing";
            EXPECT_EQ(differing(still, higher, SHIFT), 0u) << "pixels that are not the unmoved frame's";
            EXPECT_NO_ENGINE_ERRORS();
        }
    };

}

// A frosted panel of a HUD layer shows the blurred scene that is behind it
TEST_F(WindowShiftGpu, AFrostedPanelShowsWhatIsBehindIt){
    PostProcessingSettings settings;
    settings.blurEnabled = true;
    settings.blurIntensity = 0.0f;   // the texture alone
    settings.vignetteEnabled = true;
    settings.vignetteIntensity = 0.8f;
    scene.setPostProcessing(settings);
    Scene hud;
    Image panel(&hud);
    panel.setSize(WIDTH / 2, HEIGHT);   // the other half shows the scene itself
    panel.setCustomShader("library:frosted_panel");
    panel.setShaderUniform("tintAmount", 0.0f);
    Engine::addSceneLayer(&hud);
    expectTheImageMoves();
    Engine::removeScene(&hud);
}

// A project's shader that reads the scene behind it (soft particles, water, decals), without post-processing:
// the camera draws straight into the window
TEST_F(WindowShiftGpu, AShaderFindsTheSceneAtItsPlaceOnTheScreen){
    ShaderManifests::setForkReader(readScreenPlace);
    ShaderManifests::clearForks();
    {
        Primitive sheet(&scene);
        sheet.createBox(20.0f, 20.0f, 0.01f);
        sheet.setPosition(0.0f, 0.0f, -2.0f);
        Material material;
        material.shader = "shaders/ScreenPlace";
        sheet.setMaterial(material);
        expectTheImageMoves();
        EXPECT_NE(scene.getComponent<MeshComponent>(sheet.getEntity()).submeshes[0].customShaderId, 0u) << "the shader did not build";
    }
    ShaderManifests::setForkReader(nullptr);
    ShaderManifests::clearForks();
}
#endif

}  // namespace WindowShiftGpuTest_cpp
