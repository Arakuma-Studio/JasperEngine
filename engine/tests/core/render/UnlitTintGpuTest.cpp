// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// A texture an unlit draw only tints is multiplied display-encoded, without its decode
// (includes/srgb_tint.glsl; docs/specs/S108-shader-cost.md R1, R2, R5, AC2, AC5): every such draw
// (a sprite, an unlit mesh, a UI image, a textured line, a textured point) shows what the reference
// formula, decode, tint, encode, written out in a fork of its shader, shows within 1/255, for tints
// from 0 to over 1, for a gradient and at every texel value and alpha. The meshes also match a fork
// of mesh.frag made before (tools/fixtures/runtime-shaders), which calls getBaseColor() and encodes
// the result itself. glcore and Vulkan. (ShaderZeroCost.UnlitTintSkipsTheTextureDecode counts what
// the programs compute.)

#include "Engine.h"
#include "Scene.h"
#include "component/LineRendererComponent.h"
#include "component/MeshComponent.h"
#include "component/PointsComponent.h"
#include "component/PolygonComponent.h"
#include "component/UIComponent.h"
#include "object/Camera.h"
#include "object/LineRenderer.h"
#include "object/Mesh.h"
#include "object/Points.h"
#include "object/Sprite.h"
#include "object/ui/Image.h"
#include "object/ui/Polygon.h"
#include "pool/ShaderPool.h"
#include "pool/TextureDataPool.h"
#include "shader/ShaderVariantCompiler.h"
#include "subsystem/RenderSystem.h"
#include "texture/TextureData.h"
#include "util/Color.h"

#include "GpuEnvironment.h"
#include "ImageCompare.h"
#include "LogCapture.h"
#include "Readback.h"
#include "TempDir.h"
#include "TestSystem.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

namespace UnlitTintGpuTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // the draw's quad: one column per 8-bit texel value
    constexpr int QUAD_WIDTH = 256;
    constexpr int QUAD_HEIGHT = 128;
    constexpr float QUAD_X = 192.0f;
    constexpr float QUAD_Y = 116.0f;

    // linear tints
    constexpr float TINTS[] = {0.0f, 0.25f, 0.5f, 1.0f, 2.0f};

    // the picture the shaders must show: on its own, so that no change of the library reaches it
    const char* REFERENCE_FORMULA =
        "vec4 reference(vec4 texel, vec4 tint){\n"
        "    vec3 linear = pow(texel.rgb, vec3(2.2)) * tint.rgb;\n"
        "    return vec4(pow(linear, vec3(1.0 / 2.2)), texel.a * tint.a);\n"
        "}\n";

    const char* MESH_REFERENCE =
        "#ifdef HAS_TEXTURERECT\n"
        "    centroid in vec2 v_uv1;\n"
        "#else\n"
        "    in vec2 v_uv1;\n"
        "#endif\n"
        "#ifdef HAS_VERTEX_COLOR_VEC4\n"
        "    in vec4 v_color;\n"
        "#else\n"
        "    const vec4 v_color = vec4(1.0);\n"
        "#endif\n"
        "uniform texture2D u_baseColorTexture;\n"
        "uniform sampler u_baseColor_smp;\n"
        "uniform u_fs_pbrParams { vec4 baseColorFactor; } pbrParams;\n"
        "void main(){\n"
        "    g_finalColor = reference(texture(sampler2D(u_baseColorTexture, u_baseColor_smp), v_uv1), pbrParams.baseColorFactor * v_color);\n"
        "}\n";

    const char* UI_REFERENCE =
        "#ifdef HAS_VERTEX_COLOR_VEC4\n"
        "    in vec4 v_color;\n"
        "#else\n"
        "    const vec4 v_color = vec4(1.0);\n"
        "#endif\n"
        "in vec2 v_uv1;\n"
        "uniform texture2D u_uiTexture;\n"
        "uniform sampler u_ui_smp;\n"
        "uniform u_fs_uiParams { vec4 color; } uiParams;\n"
        "void main(){\n"
        "    g_finalColor = reference(texture(sampler2D(u_uiTexture, u_ui_smp), v_uv1), uiParams.color * v_color);\n"
        "}\n";

    const char* LINES_REFERENCE =
        "in vec4 v_color;\n"
        "in vec2 v_uv1;\n"
        "uniform texture2D u_baseTexture;\n"
        "uniform sampler u_base_smp;\n"
        "void main(){\n"
        "    g_finalColor = reference(texture(sampler2D(u_baseTexture, u_base_smp), v_uv1), v_color);\n"
        "}\n";

    // (the points of the test do not turn: gl_PointCoord is the texture coordinate)
    const char* POINTS_REFERENCE =
        "in float v_pointrotation;\n"
        "in vec4 v_color;\n"
        "uniform texture2D u_pointsTexture;\n"
        "uniform sampler u_points_smp;\n"
        "void main(){\n"
        "    g_finalColor = reference(texture(sampler2D(u_pointsTexture, u_points_smp), gl_PointCoord), v_color) + vec4(0.0 * v_pointrotation);\n"
        "}\n";

    class UnlitTintGpu : public ::testing::Test {
    protected:
        TempDir dir;
        Scene scene;
        Camera camera{&scene};
        std::vector<uint8_t> pixels;

        void SetUp() override{
            TestSystem::get().setAssetPath(dir.str());
            // no tint and no texel of the test shows this colour all over
            scene.setBackgroundColor(0.35f, 0.6f, 0.2f, 1.0f);
            // one unit a pixel of the 640 x 360 view
            camera.setType(CameraType::CAMERA_ORTHO);
            camera.setOrtho(0.0f, 640.0f, 0.0f, 360.0f, -100.0f, 100.0f);
            camera.setPosition(0.0f, 0.0f, 10.0f);
            camera.setTarget(0.0f, 0.0f, 0.0f);
            camera.setDepthTest(false);
            camera.activate();
            Engine::setScene(&scene);

            // red every value rising, green falling, blue in another order; the lower half's alpha
            // runs down the rows
            pixels.resize((size_t)QUAD_WIDTH * QUAD_HEIGHT * 4);
            for (int y = 0; y < QUAD_HEIGHT; y++){
                for (int x = 0; x < QUAD_WIDTH; x++){
                    uint8_t* p = &pixels[((size_t)y * QUAD_WIDTH + x) * 4];
                    p[0] = (uint8_t)x;
                    p[1] = (uint8_t)(255 - x);
                    p[2] = (uint8_t)(x * 7);
                    p[3] = (uint8_t)(y < QUAD_HEIGHT / 2 ? 255 : 2 * (QUAD_HEIGHT - y));
                }
            }
        }

        void TearDown() override{
            Engine::removeScene(&scene);
            TestSystem::get().setAssetPath("");
        }

        TextureData ramps(){
            return TextureData(QUAD_WIDTH, QUAD_HEIGHT, (unsigned int)pixels.size(), ColorFormat::RGBA, 4, pixels.data());
        }

        // a project fork: the engine's vertex stage and the reference formula
        std::string reference(const std::string& name, const std::string& engineVertex, const std::string& body){
            const std::string fork = "shaders/" + name;
            dir.write(fork + ".vert", ShaderVariantCompiler::getLibrarySources().at(engineVertex));
            dir.write(fork + ".frag", std::string("#version 450\nout vec4 g_finalColor;\n") + REFERENCE_FORMULA + body);
            return fork;
        }

        // a fork of mesh.vert and mesh.frag a project made before (it colours only its lit result)
        std::string oldMeshFork(){
            const std::filesystem::path shaders = std::filesystem::path(JASPER_TEST_REPO_DIR) / "tools/fixtures/runtime-shaders/assets/shaders";
            for (const char* name : {"tinted.vert", "tinted.frag"}){
                std::ifstream file(shaders / name, std::ios::binary);
                const std::string source{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
                EXPECT_FALSE(source.empty()) << name;
                dir.write(std::string("shaders/") + name, source);
            }
            return "shaders/tinted";
        }

        std::vector<uint8_t> picture(){
            Scene* current = &scene;
            EXPECT_TRUE(GpuEnvironment::runFrames([current](){
                return current->getSystem<RenderSystem>()->isAllLoaded() && TextureDataPool::getLoadingCount() == 0;
            })) << "the scene never finished loading";
            GpuEnvironment::drawFrames(2);
            Framebuffer& target = GpuEnvironment::target();
            std::vector<uint8_t> rgba;
            readTexture(target.getRender().getColorTexture(), (int)target.getWidth(), (int)target.getHeight(), rgba);
            return rgba;
        }

        static int largestDifference(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b){
            if (a.size() != b.size() || a.empty())
                return 255;
            int largest = 0;
            for (size_t i = 0; i < a.size(); i++)
                largest = std::max(largest, std::abs((int)a[i] - (int)b[i]));
            return largest;
        }

        // the pixels that do not show the background (the picture's corner)
        static size_t drawnPixels(const std::vector<uint8_t>& rgba){
            size_t count = 0;
            for (size_t i = 0; i + 3 < rgba.size(); i += 4)
                count += std::equal(rgba.begin(), rgba.begin() + 3, rgba.begin() + (std::ptrdiff_t)i) ? 0 : 1;
            return count;
        }

        // what the renderer took for the last picture: the custom shader (0: the built-in) and the variant
        struct Drawn {
            uint16_t customShaderId;
            std::string variant;
        };

        // the pictures of every tint (setTint) with the built-in shader's variant, then with each
        // fork: at most 1/255 apart
        void expectMatches(const std::string& variant, const std::vector<std::string>& forks, const std::vector<std::function<void()>>& tints,
                           const std::function<void(const std::string&)>& setShader, const std::function<Drawn()>& drawn){
            auto pictures = [&](const std::string& shader){
                setShader(shader);
                std::vector<std::vector<uint8_t>> all;
                for (const std::function<void()>& setTint : tints){
                    setTint();
                    all.push_back(picture());
                }
                return all;
            };
            const std::vector<std::vector<uint8_t>> builtin = pictures("");
            ASSERT_EQ(drawn().customShaderId, 0u);
            ASSERT_EQ(drawn().variant, variant) << "not the variant this case is about";
            for (size_t i = 0; i < builtin.size(); i++){
                EXPECT_GT(drawnPixels(builtin[i]), (size_t)QUAD_WIDTH * QUAD_HEIGHT * 9 / 10) << "tint " << i << " draws nothing";
                if (i > 0){
                    EXPECT_GT(largestDifference(builtin[i], builtin[i - 1]), 20) << "tint " << i << " shows as the one before";
                }
            }
            for (const std::string& fork : forks){
                const std::vector<std::vector<uint8_t>> expected = pictures(fork);
                ASSERT_NE(drawn().customShaderId, 0u) << fork << " is not drawn";
                for (size_t i = 0; i < builtin.size(); i++)
                    EXPECT_LE(largestDifference(builtin[i], expected[i]), 1) << fork << ", tint " << i;
            }
            EXPECT_NO_ENGINE_ERRORS();
        }

        // the uniform tints, through what sets a linear colour
        static std::vector<std::function<void()>> uniformTints(const std::function<void(const Vector4&)>& setLinear){
            std::vector<std::function<void()>> tints;
            for (float tint : TINTS)
                tints.push_back([setLinear, tint](){ setLinear(Vector4(tint, tint, tint, 1.0f)); });
            return tints;
        }

        static Drawn drawnMesh(Mesh& mesh){
            const Submesh& submesh = mesh.getComponent<MeshComponent>().submeshes[0];
            return {submesh.customShaderId, ShaderPool::getShaderStr(ShaderType::MESH, submesh.shaderProperties)};
        }

        // the quad as a mesh, the corners' linear colours when there are any
        void makeQuad(Mesh& mesh, const std::vector<Vector4>& colors){
            const float right = QUAD_X + QUAD_WIDTH, top = QUAD_Y + QUAD_HEIGHT;
            std::string error;
            ASSERT_TRUE(mesh.setGeometry({Vector3(QUAD_X, QUAD_Y, 0.0f), Vector3(right, QUAD_Y, 0.0f), Vector3(right, top, 0.0f), Vector3(QUAD_X, top, 0.0f)},
                                         {}, {Vector2(0.0f, 0.0f), Vector2(1.0f, 0.0f), Vector2(1.0f, 1.0f), Vector2(0.0f, 1.0f)},
                                         colors, {0, 1, 2, 0, 2, 3}, false, error)) << error;
            mesh.setTexture("unlit-tint-ramps", ramps());
            mesh.setReceiveLights(false);
        }
    };

    // the canvas the UI draws in
    void useUiCamera(Camera& camera){
        camera.setType(CameraType::CAMERA_UI);
        camera.setPosition(0.0f, 0.0f, 1.0f);
        camera.setTarget(0.0f, 0.0f, 0.0f);
    }

    // corner tints of the gradients: 0 to over 1, another way in each channel
    const std::vector<Vector4> GRADIENT = {Vector4(0.0f, 1.0f, 0.25f, 1.0f), Vector4(2.0f, 0.0f, 0.5f, 1.0f),
                                           Vector4(1.0f, 0.5f, 2.0f, 1.0f), Vector4(0.25f, 2.0f, 0.0f, 0.5f)};

}

TEST_F(UnlitTintGpu, Sprite){
    JASPER_REQUIRE_GPU();
    Sprite sprite(&scene);
    sprite.setTexture("unlit-tint-ramps", ramps());
    sprite.setSize(QUAD_WIDTH, QUAD_HEIGHT);
    sprite.setPosition(QUAD_X, QUAD_Y, 0.0f);
    expectMatches("mesh_UltUv1Vc4Txr", {reference("Reference", "mesh.vert", MESH_REFERENCE), oldMeshFork()},
                  uniformTints([&](const Vector4& tint){ sprite.setColor(Color::linearTosRGB(tint)); }),
                  [&](const std::string& shader){ sprite.setCustomShader(shader); }, [&](){ return drawnMesh(sprite); });
}

TEST_F(UnlitTintGpu, UnlitMesh){
    JASPER_REQUIRE_GPU();
    Mesh mesh(&scene);
    makeQuad(mesh, {});
    ASSERT_FALSE(HasFatalFailure());
    expectMatches("mesh_UltUv1Vc4", {reference("Reference", "mesh.vert", MESH_REFERENCE), oldMeshFork()},
                  uniformTints([&](const Vector4& tint){ mesh.setColor(Color::linearTosRGB(tint)); }),
                  [&](const std::string& shader){ mesh.setCustomShader(shader); }, [&](){ return drawnMesh(mesh); });
}

TEST_F(UnlitTintGpu, UnlitMeshWithAVertexColorGradient){
    JASPER_REQUIRE_GPU();
    Mesh mesh(&scene);
    makeQuad(mesh, GRADIENT);
    ASSERT_FALSE(HasFatalFailure());
    expectMatches("mesh_UltUv1Vc4", {reference("Reference", "mesh.vert", MESH_REFERENCE), oldMeshFork()},
                  uniformTints([&](const Vector4& tint){ mesh.setColor(Color::linearTosRGB(Vector4(1.0f - 0.4f * tint.x, 0.2f + 0.4f * tint.x, 1.0f, 1.0f))); }),
                  [&](const std::string& shader){ mesh.setCustomShader(shader); }, [&](){ return drawnMesh(mesh); });
}

TEST_F(UnlitTintGpu, UiImage){
    JASPER_REQUIRE_GPU();
    useUiCamera(camera);
    Image image(&scene);
    image.setTexture("unlit-tint-ramps", ramps());
    image.setSize(QUAD_WIDTH, QUAD_HEIGHT);
    image.setPosition(QUAD_X, QUAD_Y, 0.0f);
    UIComponent& ui = image.getComponent<UIComponent>();
    expectMatches("ui_TexVc4", {reference("Reference", "ui.vert", UI_REFERENCE)},
                  uniformTints([&](const Vector4& tint){ image.setColor(Color::linearTosRGB(tint)); }),
                  [&](const std::string& shader){ image.setCustomShader(shader); },
                  [&](){ return Drawn{ui.customShaderId, ShaderPool::getShaderStr(ShaderType::UI, ui.shaderProperties)}; });
}

TEST_F(UnlitTintGpu, UiPolygonWithAGradient){
    JASPER_REQUIRE_GPU();
    useUiCamera(camera);
    Polygon polygon(&scene);
    polygon.addVertex(0.0f, 0.0f);
    polygon.addVertex((float)QUAD_WIDTH, 0.0f);
    polygon.addVertex(0.0f, (float)QUAD_HEIGHT);
    polygon.addVertex((float)QUAD_WIDTH, (float)QUAD_HEIGHT);
    PolygonComponent& shape = polygon.getComponent<PolygonComponent>();
    for (size_t i = 0; i < shape.points.size(); i++)
        shape.points[i].color = GRADIENT[i];
    polygon.setTexture("unlit-tint-ramps", ramps());
    polygon.setPosition(QUAD_X, QUAD_Y, 0.0f);
    UIComponent& ui = polygon.getComponent<UIComponent>();
    expectMatches("ui_TexVc4", {reference("Reference", "ui.vert", UI_REFERENCE)}, {[](){}},
                  [&](const std::string& shader){ polygon.setCustomShader(shader); },
                  [&](){ return Drawn{ui.customShaderId, ShaderPool::getShaderStr(ShaderType::UI, ui.shaderProperties)}; });
}

TEST_F(UnlitTintGpu, TexturedLine){
    JASPER_REQUIRE_GPU();
    LineRenderer line(&scene);
    const float middle = QUAD_Y + QUAD_HEIGHT * 0.5f;
    line.addLine(Vector3(QUAD_X, middle, 0.0f), Vector3(QUAD_X + QUAD_WIDTH, middle, 0.0f));
    line.setWidthMultiplier(QUAD_HEIGHT);
    // (a line takes its texture from a file only)
    ASSERT_TRUE(writePng(dir.file("ramps.png").string(), pixels, QUAD_WIDTH, QUAD_HEIGHT));
    line.setTexture("ramps.png");
    LineRendererComponent& lines = line.getComponent<LineRendererComponent>();
    std::vector<std::function<void()>> tints = uniformTints([&](const Vector4& tint){ line.updateLine(0, tint); });
    tints.push_back([&](){ line.updateLine(0, GRADIENT[0], GRADIENT[1]); });
    expectMatches("lines_Vc4RibTex", {reference("Reference", "lines.vert", LINES_REFERENCE)}, tints,
                  [&](const std::string& shader){ line.setCustomShader(shader); },
                  [&](){ return Drawn{lines.customShaderId, ShaderPool::getShaderStr(ShaderType::LINES, lines.shaderProperties)}; });
}

// (a point has one colour: the gradient's four corners are four points)
TEST_F(UnlitTintGpu, TexturedPoints){
    JASPER_REQUIRE_GPU();
    Points points(&scene);
    const float size = (float)QUAD_HEIGHT;
    for (int i = 0; i < 4; i++)
        points.addPoint(Vector3(100.0f + 140.0f * (float)i, 180.0f, 0.0f), Vector4(1.0f, 1.0f, 1.0f, 1.0f), size);
    points.setTexture("unlit-tint-ramps", ramps());
    PointsComponent& component = points.getComponent<PointsComponent>();
    auto setColors = [&](const std::function<Vector4(size_t)>& color){
        for (size_t i = 0; i < 4; i++)
            points.updatePoint(i, Vector3(100.0f + 140.0f * (float)i, 180.0f, 0.0f), color(i));
    };
    std::vector<std::function<void()>> tints = uniformTints([&](const Vector4& tint){ setColors([&](size_t){ return tint; }); });
    tints.push_back([&](){ setColors([](size_t i){ return GRADIENT[i]; }); });
    expectMatches("points_TexVc4", {reference("Reference", "points.vert", POINTS_REFERENCE)}, tints,
                  [&](const std::string& shader){ points.setCustomShader(shader); },
                  [&](){ return Drawn{component.customShaderId, ShaderPool::getShaderStr(ShaderType::POINTS, component.shaderProperties)}; });
}

}  // namespace UnlitTintGpuTest_cpp
