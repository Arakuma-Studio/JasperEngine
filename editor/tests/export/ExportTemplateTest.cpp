// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What every exported project builds with (engine/CMakeLists.txt, the Android Studio template):
// the project's sources globbed again at each build (S98 REQ-6, AC7), and game.json with the cooked
// scenes and prefabs (the export's project/content) at each platform's content root, beside
// assets/ and lua/ (S98 D1). The web pages a compiled and a prebuilt game load in.

#include "Exporter.h"
#include "Project.h"
#include "bundle/BundleExport.h"
#include "pool/ShaderPool.h"
#include "util/Sha256.h"
#include "util/ShaderHeaderBuilder.h"

#include "support/ExporterTestAccess.h"
#include "support/TestTempDir.h"

#include <gtest/gtest.h>
#include "yaml-cpp/yaml.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace ExportTemplateTest_cpp {

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;
using jasperengine::test::TestTempDir;

namespace {

    std::string repoText(const char* relative) {
        std::ifstream in(fs::path(JASPER_TEST_REPO_DIR) / relative, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // the names of the files in `dir` with that extension
    std::set<std::string> filesWith(const fs::path& dir, const std::string& extension) {
        std::set<std::string> names;
        std::error_code ec;
        for (const fs::directory_entry& entry : fs::directory_iterator(dir, ec))
            if (entry.path().extension() == extension) names.insert(entry.path().filename().string());
        return names;
    }

    // the standalone block of the engine's CMakeLists.txt: what an exported project compiles
    std::string standaloneBlock() {
        const std::string text = repoText("engine/CMakeLists.txt");
        const size_t at = text.find("if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)");
        return at == std::string::npos ? std::string() : text.substr(at);
    }

}

TEST(ExportTemplate, ProjectGlobConfigureDepends) {
    const std::string block = standaloneBlock();
    ASSERT_FALSE(block.empty());
    // an incremental Gradle .cxx or CMake tree compiles a C++ script added since its configure
    EXPECT_NE(block.find("file(GLOB_RECURSE PROJECT_SOURCE CONFIGURE_DEPENDS ${PROJECT_ROOT_GLOB}/*.cpp)"), std::string::npos);
}

TEST(ExportTemplate, CookedContentReachesEveryContentRoot) {
    const std::string cmake = repoText("engine/CMakeLists.txt");
    // the web's preload bundle mounts it at the root, as it mounts assets/ and lua/
    EXPECT_NE(cmake.find("--preload-file \\\"${EM_PRELOAD_ROOT}/content@/\\\""), std::string::npos);
    EXPECT_NE(cmake.find("foreach(preloadDir assets lua content protected)"), std::string::npos) << "an edited cooked scene (or protected pack) relinks the page";
    // desktop builds copy it beside the executable (and install it), Apple bundles into their resources
    const std::string block = standaloneBlock();
    EXPECT_NE(block.find("COMMAND \"${CMAKE_COMMAND}\" -E copy_directory ${PROJECT_ROOT}/content ${CONTENT_DEST_DIR}"), std::string::npos);
    EXPECT_NE(block.find("install(DIRECTORY ${PROJECT_ROOT}/content/ DESTINATION bin)"), std::string::npos);
    EXPECT_NE(block.find("COMMAND \"${CMAKE_COMMAND}\" -E copy_directory ${PROJECT_ROOT}/content ${BUNDLE_RESOURCES_DIR}"), std::string::npos);
    // Android merges it into the APK's assets root
    const std::string gradle = repoText("engine/workspaces/androidstudio/app/build.gradle");
    EXPECT_NE(gradle.find("from(projectSourceRootAbs + '/content')"), std::string::npos);
}

// red before the engine's own page: a compiled web game linked Emscripten's default shell (its
// logo, "powered by emscripten"). Both pages show the page's icon while the game loads (the
// favicon: Web > Favicon, else the Player icon, else the JasperEngine logo), and only a page that
// links one asks for it (a 404 is an error in the browser's console)
TEST(ExportTemplate, WebPagesShowTheGamesIconWhileLoading) {
    EXPECT_NE(repoText("engine/CMakeLists.txt").find("--shell-file \\\"${PLATFORM_ROOT}/web/shell.html\\\""), std::string::npos);
    const std::string shell = repoText("engine/platform/emscripten/web/shell.html");
    EXPECT_NE(shell.find("{{{ SCRIPT }}}"), std::string::npos);
    for (const std::string& page : {shell, repoText("engine/platform/emscripten/web/player.html")}) {
        ASSERT_FALSE(page.empty());
        EXPECT_EQ(page.find("emscripten.org"), std::string::npos);
        EXPECT_NE(page.find("document.querySelector('link[rel=\"icon\"]')"), std::string::npos) << page;
        EXPECT_NE(page.find("<div id=\"loading\"><div id=\"status\"></div></div>"), std::string::npos) << page;
        EXPECT_EQ(page.find("src=\"favicon.png\""), std::string::npos) << page;
    }
    // a prebuilt page links the favicon; Hide Emscripten UI hides the logo with the status
    const std::string composed = editor::Exporter::composeWebPage(repoText("engine/platform/emscripten/web/player.html"), "Game", "",
                                                                 false, true, true, 960, 540, false);
    EXPECT_NE(composed.find("<link rel=\"icon\" href=\"favicon.png\">"), std::string::npos);
    EXPECT_NE(composed.find("#loading { display: none !important; }"), std::string::npos) << composed;
}

// Web > Transparent Canvas is kept with the project and reaches the engine through the page's head
TEST(ExportTemplate, WebSettingsReachThePage) {
    WebProjectSettings web;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "<script>window.jasperengineWeb = {wheelNotch: 4};</script>\n")
        << "a project older than the wheel's setting keeps its strength";
    web.oneStepPerWheelNotch = true;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "") << "a new project: nothing for the page to carry";
    web.transparentCanvas = true;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "<script>window.jasperengineWeb = {transparentCanvas: true};</script>\n");
    web.transparentCanvas = false;
    web.maxPixelRatio = 1.0f;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "") << "the page's pixels, what the engine does by itself";
    web.maxPixelRatio = 1.5f;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "<script>window.jasperengineWeb = {maxPixelRatio: 1.5};</script>\n");
    web.maxPixelRatio = 1.0f;
    web.canvasAntialiasing = false;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "<script>window.jasperengineWeb = {antialias: false};</script>\n");
    web.memoryBudgetMB = 512;
    EXPECT_EQ(editor::Exporter::webSettingsScript(web), "<script>window.jasperengineWeb = {antialias: false, memoryBudgetMB: 512};</script>\n");

    TestTempDir dir("web-settings");
    TestTempDir::write(dir / "game/project.yaml", "name: WebSettings\nassetsDir: assets\nluaDir: scripts\nweb:\n  transparentCanvas: true\n  memoryBudgetMB: 512\n");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    EXPECT_EQ(project.settings().getWebProjectSettings().transparentCanvas, std::optional<bool>(true));
    ASSERT_TRUE(project.saveProjectFile());
    EXPECT_NE(TestTempDir::read(dir / "game/project.yaml").find("transparentCanvas: true"), std::string::npos);
    EXPECT_EQ(project.settings().getWebProjectSettings().memoryBudgetMB, 512u);
    EXPECT_NE(TestTempDir::read(dir / "game/project.yaml").find("memoryBudgetMB: 512"), std::string::npos);

    // a project older than a setting stays without it when saved; a new one has it chosen
    TestTempDir::write(dir / "older/project.yaml", "name: Older\nassetsDir: assets\nluaDir: scripts\n");
    Project older;
    older.setSkipProjectLock(true);
    ASSERT_TRUE(older.loadProject(dir / "older", false));
    ASSERT_TRUE(older.saveProjectFile());
    EXPECT_EQ(TestTempDir::read(dir / "older/project.yaml").find("transparentCanvas"), std::string::npos);
    EXPECT_EQ(TestTempDir::read(dir / "older/project.yaml").find("oneStepPerWheelNotch"), std::string::npos);
    EXPECT_EQ(TestTempDir::read(dir / "older/project.yaml").find("maxPixelRatio"), std::string::npos);
    Project created;
    created.setSkipProjectLock(true);
    ASSERT_TRUE(created.createProjectAt(dir / "created", "Created"));
    ASSERT_TRUE(created.saveProjectFile());
    EXPECT_NE(TestTempDir::read(dir / "created/project.yaml").find("transparentCanvas: false"), std::string::npos);
    EXPECT_NE(TestTempDir::read(dir / "created/project.yaml").find("oneStepPerWheelNotch: true"), std::string::npos);
    EXPECT_NE(TestTempDir::read(dir / "created/project.yaml").find("maxPixelRatio: 2"), std::string::npos);
    EXPECT_NE(TestTempDir::read(dir / "created/project.yaml").find("canvasAntialiasing: false"), std::string::npos);
}

// A project made from a built-in template is a new one: it has what an older project is asked about
TEST(ExportTemplate, TheProjectTemplatesHaveTheWebSettingsOfANewProject) {
    size_t templates = 0;
    for (const auto& entry : fs::directory_iterator(fs::path(JASPER_TEST_REPO_DIR) / "editor/resources/templates")) {
        const fs::path file = entry.path() / "project.yaml";
        if (!fs::exists(file)) continue;
        templates++;
        const YAML::Node web = YAML::LoadFile(file.string())["web"];
        for (const char* key : {"transparentCanvas", "oneStepPerWheelNotch", "maxPixelRatio", "canvasAntialiasing"}) EXPECT_TRUE(web && web[key]) << file << ": run tools/templates/make_project_templates.py, " << key;
    }
    EXPECT_GE(templates, 4u);
}

// A web build says that the page no longer shows through a scene made see-through, until the setting is on
TEST(ExportTemplate, ASolidWebCanvasIsSaidForSeeThroughScenes) {
    WebProjectSettings web;
    EXPECT_EQ(editor::Exporter::webSolidCanvasNotice(web, {}), "") << "opaque scenes look as they did";
    const std::string notice = editor::Exporter::webSolidCanvasNotice(web, {"Menu", "Level 1", "Level 2", "Level 3"});
    EXPECT_NE(notice.find("'Menu', 'Level 1', 'Level 2', +1 more"), std::string::npos) << notice;
    EXPECT_NE(notice.find("Transparent Canvas (web.transparent_canvas)"), std::string::npos) << notice;
    web.transparentCanvas = true;
    EXPECT_EQ(editor::Exporter::webSolidCanvasNotice(web, {"Menu"}), "");
}

// A web build tells a project older than a web setting once what it changes; one that chose, either way, hears nothing
TEST(ExportTemplate, AWebBuildRaisesTheNoticesOfSettingsNeverChosen) {
    using Ids = std::vector<std::string>;
    WebProjectSettings web;
    EXPECT_EQ(editor::Exporter::webNoticesToRaise(web, true), (Ids{"web-canvas-solid", "web-wheel-strength", "web-pixel-ratio"}));
    EXPECT_EQ(editor::Exporter::webNoticesToRaise(web, false), (Ids{"web-wheel-strength", "web-pixel-ratio"})) << "opaque scenes look as they did";
    web.transparentCanvas = false;
    web.oneStepPerWheelNotch = false;
    web.maxPixelRatio = 1.0f;
    EXPECT_EQ(editor::Exporter::webNoticesToRaise(web, true), Ids{});
}

// An Android Compile build ships its shaders as the prebuilt player's .sdat files, at the assets'
// shaders/ (shader://), and its library embeds none (a library's read-only data is stored
// uncompressed in the package, once per ABI). The tree holds one export's shaders whichever came
// first: an Android build after a Header build gets the empty header, a Header build after it its
// full header and none of the files (red before: every compile build embedded them, and the
// Android build's header kept them).
TEST(ExportTemplate, AndroidCompileShipsItsShadersAsFiles) {
    TestTempDir dir("compile-shaders");
    TestTempDir::write(dir / "game/project.yaml", "name: CompileShaders\nassetsDir: assets\nluaDir: scripts\n");
    TestTempDir::write(dir / "game/assets/readme.txt", "assets");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    const fs::path tree = dir / "tree";
    const fs::path header = tree / "shaders/glsl300es.h";
    const fs::path assets = tree / "project/assets/shaders";
    const std::set<ShaderKey> keys = {ShaderPool::getShaderKey(ShaderType::MESH, 0)};
    std::string error;
    ASSERT_TRUE(ShaderHeaderBuilder::writeShaderHeader(dir / "empty/glsl300es.h", "glsl300es", {}, error)) << error;
    const std::string emptyHeader = TestTempDir::read(dir / "empty/glsl300es.h");

    auto build = [&](bool android) {
        Exporter exporter;
        std::string buildError;
        EXPECT_TRUE(ExporterTestAccess::buildShaders(exporter, &project, tree, {ShaderBackend::GLES3}, keys, android, buildError)) << buildError;
    };

    // an earlier Header build's tree (the web's, or a compile build before this one)
    build(false);
    ASSERT_NE(TestTempDir::read(header), emptyHeader) << "a Header build embeds its shaders";
    EXPECT_TRUE(filesWith(assets, ".sdat").empty());

    build(true);
    EXPECT_EQ(TestTempDir::read(header), emptyHeader) << "the Android build's library embeds no shader";
    const std::set<std::string> built = filesWith(tree / "shaders", ".sdat");
    ASSERT_FALSE(built.empty()) << "the Android build makes the .sdat files";
    EXPECT_EQ(filesWith(assets, ".sdat"), built) << "at the assets' shaders/, where shader:// reads them";

    build(false);
    EXPECT_NE(TestTempDir::read(header), emptyHeader) << "a Header build after it embeds them again";
    EXPECT_TRUE(filesWith(tree / "shaders", ".sdat").empty());
    EXPECT_TRUE(filesWith(assets, ".sdat").empty()) << "and ships none of the Android build's files";
}

TEST(ExportTemplate, AndroidCompileIndexesTheShadersOfItsEmbeddedBundles) {
    TestTempDir dir("embedded-shaders");
    TestTempDir::write(dir / "game/project.yaml", "name: EmbeddedShaders\nassetsDir: assets\nluaDir: scripts\n");
    TestTempDir::write(dir / "game/assets/readme.txt", "assets");
    Project project;
    project.setSkipProjectLock(true);
    ASSERT_TRUE(project.loadProject(dir / "game", false));
    const fs::path tree = dir / "tree";
    const std::set<ShaderKey> keys = {ShaderPool::getShaderKey(ShaderType::MESH, 0)};
    std::string error;
    Exporter control;
    ASSERT_TRUE(ExporterTestAccess::buildShaders(control, &project, dir / "plain", {ShaderBackend::GLES3}, keys, true, error)) << error;
    const auto files = filesWith(dir / "plain/project/assets/shaders", ".sdat");
    ASSERT_FALSE(files.empty());

    // The individual cook supplies the names. The manifest must hash the final build's copy.
    std::vector<CookedBundle> embedded(1);
    embedded[0].manifest.name = "base";
    embedded[0].manifest.base = true;
    embedded[0].manifest.shaderLanguage = "glsl300es";
    embedded[0].contentDir = dir / "individual";
    for (const std::string& name : files)
        TestTempDir::write(embedded[0].contentDir / "assets/shaders" / name, "individual cook");
    auto combined = std::make_shared<BundleCook>();
    combined->base = true;
    combined->bundleOnly = false;
    combined->names = {"base"};
    Exporter exporter;
    ASSERT_TRUE(ExporterTestAccess::buildShaders(exporter, &project, tree, {ShaderBackend::GLES3}, keys, true, error, combined, &embedded)) << error;
    EXPECT_EQ(TestTempDir::read(tree / "shaders/glsl300es.h"), TestTempDir::read(dir / "plain/shaders/glsl300es.h"));
    EXPECT_EQ(filesWith(tree / "project/assets/shaders", ".sdat"), files);
    const auto manifest = nlohmann::json::parse(TestTempDir::read(tree / "project/content/bundles/base.json"));
    EXPECT_EQ(manifest.at("shaderLanguage"), "glsl300es");
    for (const std::string& name : files) {
        const std::string path = "assets/shaders/" + name;
        ASSERT_TRUE(manifest.at("files").contains(path)) << path;
        std::string sha;
        ASSERT_TRUE(sha256File(tree / "project" / path, sha));
        EXPECT_EQ(manifest.at("files").at(path).at("sha256"), sha);
    }
}

// Web > Viewport Fit Cover and the Linux launcher settings reach a prebuilt build as they reach a
// compiled one (red before: the page had no viewport-fit, the entry the window title and "Game")
TEST(ExportTemplate, PrebuiltPagesAndLaunchersUseTheProjectsSettings) {
    auto page = [](const std::string& source, bool cover) {
        return editor::Exporter::composeWebPage(source, "Game", "", true, false, true, 960, 540, false, "", cover);
    };
    const std::string player = repoText("engine/platform/emscripten/web/player.html");
    EXPECT_NE(page(player, true).find("<meta name=\"viewport\" content=\"viewport-fit=cover, width=device-width, initial-scale=1\">"), std::string::npos);
    EXPECT_EQ(page(player, false).find("viewport-fit"), std::string::npos);
    // a custom shell's own value stays; one without the tag gets it
    const std::string own = "<head><meta name='viewport' content='viewport-fit=contain'></head>";
    EXPECT_NE(page(own, true).find("<meta name='viewport' content='viewport-fit=contain'>"), std::string::npos);
    EXPECT_NE(page("<head></head>", true).find("viewport-fit=cover\">\n</head>"), std::string::npos);

    EXPECT_EQ(editor::Exporter::composeDesktopEntry("My Game", "Dig\nand build", "Game;Simulation;", "My_Game", true),
              "[Desktop Entry]\nType=Application\nName=My Game\nComment=Dig and build\nExec=My_Game\nStartupWMClass=My_Game\n"
              "Icon=icon\nCategories=Game;Simulation;\nTerminal=false\n");
    EXPECT_EQ(editor::Exporter::composeDesktopEntry("My Game", "", "Game;", "My_Game", false),
              "[Desktop Entry]\nType=Application\nName=My Game\nExec=My_Game\nStartupWMClass=My_Game\nCategories=Game;\nTerminal=false\n");
}

}  // namespace ExportTemplateTest_cpp
